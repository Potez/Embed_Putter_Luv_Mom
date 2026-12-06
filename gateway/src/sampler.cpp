#include "sampler.h"
#include "config.h"
#include "espnow_rx.h"
#include "predictor_glue.h"
#include "sensors.h"
#include "actuator.h"
#include "ring_buffer.h"
#include "firebase_client.h"
#include "buzzer.h"
#include "door_counter.h"
#include "local_node.h"
#include "relay.h"
#include "link_rx.h"
#include <esp_task_wdt.h>
#include <math.h>

// Room rules (2026-12-07, docs/LOGIC.md), evaluated every SAMPLE_MS (500 ms).
// The light and the fan always switch together (relay_set(light, fan) in the actuator).
// People source, first available wins:
//   1 YOLO on the laptop (USB "CAM" line, online = a line within CAM_OFFLINE_MS)   reasons camera / camera_empty
//   2 camera-board AI presence 0/1 (UART, online = packet within CAMNODE_OFFLINE_MS) reasons board_ai / board_empty
//   3 PIR only                                                                     reasons pir / pir_empty
//   source 1/2  ON : people >= 1
//               OFF: people = 0 for EMPTY_CHECK_MS (PIR ignored; people >= 1 cancels the timer;
//                    people unknown -> the timer is frozen)
//   source 3    ON : PIR = 1 · OFF: PIR = 0 continuously for PIR_EMPTY_OFF_MS
//   Never ON during a fire or while the automation is paused. The door (E18) only beeps and is counted.
// The 10 s window still feeds Flame's RandomForest (Reading.power_on) and produces one Reading.

// ---- window aggregates (reset every window)
static bool s_pirAny = false, s_flameAny = false;
static uint16_t s_soundMax = 0;
static uint8_t  s_windowSoundLevel = 1;
static uint16_t s_doorPasses = 0;
static uint32_t s_windows = 0;
static bool s_lastPower = false;             // model output of the last closed window

// ---- flame
static bool s_prevFlame = false;
static uint32_t s_fireGoneMs = 0;            // millis() when the flame disappeared (0 = no pending clear)

// ---- sound (rule 6)
static uint8_t  s_soundLevelNow = 0, s_soundDbNow = 0, s_lastAlertLvl = 0;
static uint32_t s_lastAlertMs = 0;
static bool     s_noiseAlarm = false;        // level 3 alarm running
static uint32_t s_noiseQuietSince = 0;       // millis() when it dropped below level 3 (0 = still loud)
static bool     s_noiseStartPush = false;     // push one reading right away when the alarm starts
static bool     s_alertEver = false;

// ---- light timers / requests
static uint32_t s_emptySince = 0;            // camera mode: start of the EMPTY_CHECK_MS timer (0 = off)
static uint32_t s_emptyFrozenAt = 0;         // camera mode: millis() when people_ai became unknown (0 = running)
static uint32_t s_pirLowSince = 0;           // PIR mode: start of the PIR-low run (0 = off)
static uint32_t s_lastOnReqMs = 0, s_lastOffReqMs = 0;
static bool     s_onReqEver = false, s_offReqEver = false;
static uint32_t s_tDetectMs = 0;             // latency start: first people_ai >= 1 (or PIR) while the light was off
static int32_t  s_emptyTimerS = -1;
static bool     s_occupied = false;
static uint8_t  s_prevSrc = 0;              // PeopleSrc of the previous sample

uint8_t sampler_sound_level() { return s_soundLevelNow; }
uint8_t sampler_sound_db() { return s_soundDbNow; }

void sampler_init() { predictor_init(); }

static uint8_t soundLevelOf(uint8_t db) {
  return db >= SOUND_RED_DB ? 3 : db >= SOUND_YELLOW_DB ? 2 : 1;
}

// Rule 6: yellow -> 0.5 s, red -> 1 s + noise_alarm. One alert per cooldown, except yellow -> red.
static void soundTick(uint16_t raw, uint32_t now) {
  const uint8_t db = sound_raw_to_db(raw);
  const uint8_t lvl = soundLevelOf(db);
  s_soundDbNow = db;
  s_soundLevelNow = lvl;
  if (lvl > s_windowSoundLevel) s_windowSoundLevel = lvl;
  // level 3: continuous alarm (like fire) until below level 3 for NOISE_CLEAR_MS
  if (lvl == 3) {
    s_noiseQuietSince = 0;
    if (!s_noiseAlarm) {
      s_noiseAlarm = true;
      s_noiseStartPush = true;
      buzzer_noise(true);
      char d[32];
      snprintf(d, sizeof d, "level 3, %u (>= %d)", db, SOUND_RED_DB);
      events_post(EVT_NOISE_ALARM, d);
      Serial.printf("[rule] !!! NOISE level 3 (%u) -> alarm ON\n", db);
    }
    return;
  }
  if (s_noiseAlarm) {
    if (!s_noiseQuietSince) s_noiseQuietSince = now ? now : 1;
    if (now - s_noiseQuietSince >= NOISE_CLEAR_MS) {
      s_noiseAlarm = false; s_noiseQuietSince = 0;
      buzzer_noise(false);
      Serial.println("[rule] quiet again -> noise alarm OFF");
    }
    return;                                     // no yellow beeps while the alarm winds down
  }
  if (lvl < 2) return;
  const bool cooled = !s_alertEver || now - s_lastAlertMs >= SOUND_ALARM_COOLDOWN_MS;
  const bool escalate = s_alertEver && lvl > s_lastAlertLvl;
  if (!cooled && !escalate) return;
  s_alertEver = true;
  s_lastAlertMs = now;
  s_lastAlertLvl = lvl;
  buzzer_play(BZ_NOISE, 1, BEEP_NOISE_YELLOW_MS, 0, "noise YELLOW (0.5 s)");   // level 2: one beep
}

static void requestOn(const char* reason, uint32_t now) {
  if (s_onReqEver && now - s_lastOnReqMs < AUTO_ON_RETRY_MS) return;
  s_onReqEver = true;
  s_lastOnReqMs = now;
  Serial.printf("[rule] light+fan ON (reason %s)\n", reason);
  actuator_request_auto(true, s_tDetectMs, reason);
}

// false = a request was sent too recently (try again on a later sample)
static bool requestOff(const char* reason, uint32_t now) {
  if (s_offReqEver && now - s_lastOffReqMs < AUTO_OFF_RETRY_MS) return false;
  s_offReqEver = true;
  s_lastOffReqMs = now;
  Serial.printf("[rule] light+fan OFF (reason %s)\n", reason);
  actuator_request_auto(false, 0, reason);
  return true;
}

enum PeopleSrc : uint8_t { SRC_NONE = 0, SRC_YOLO = 1, SRC_BOARD = 2, SRC_PIR = 3 };

static Reading buildReading(const RxSnapshot& s, bool powerOn, bool camOnline) {
  Reading r{};
  const bool nodeOnline = camnode_online();
  r.ts = cloud_now();
  r.node_valid = s.node_fresh;
  r.node_ts = s.node.node_ts;
  r.node_seq = s.node.node_seq;
  if (camOnline && s.cam_fresh && s.person_count >= 0) {        // YOLO count
    r.people_ai = s.person_count; r.ai_conf = min<uint8_t>(s.ai_conf, 100); r.people_src = SRC_YOLO;
  } else if (!camOnline && nodeOnline && camnode_presence() >= 0) {   // camera-board AI: 0 / 1
    r.people_ai = camnode_presence(); r.ai_conf = camnode_conf(); r.people_src = SRC_BOARD;
  } else {
    r.people_ai = -1; r.ai_conf = 255; r.people_src = (!camOnline && !nodeOnline) ? SRC_PIR : SRC_NONE;
  }
  r.node_online = nodeOnline;
  r.people_ir = -1;                          // no people counter (single E18) -> null
  r.pir = s_pirAny;
  r.ldr = sensors_read_ldr();
  r.light_on = r.ldr > LDR_ON_THRESHOLD;     // real state, not the commanded one
  r.temp_c = sensors_temp_c();
  r.humidity = sensors_humidity();
  r.sound_db = sound_raw_to_db(s_soundMax);
  r.flame = s_flameAny || s.flame_now;
  r.power_on = powerOn;
  r.buffered = false;
  r.sound_level = s_windowSoundLevel;
  r.stop = actuator_stop_latched();
  r.occupied = s_occupied;
  r.empty_timer_s = s_emptyTimerS;
  r.fan_on = relay_fan();
  r.door_pass = s_doorPasses;
  r.paused = actuator_override_active();
  r.paused_left_s = actuator_paused_left_s();
  r.cam_online = camOnline;
  r.noise_alarm = s_noiseAlarm;
  return r;
}

static uint32_t s_lastPushTs = 0;
static bool s_lastPushFlame = false;

// flame + window in the same second -> one reading, flame=true wins. ring_push() merges while the
// first one is still queued; this also covers the case where it was already uploaded (same key).
static void pushReading(Reading r, const char* why) {
  if (!r.ts) { Serial.printf("[sampler] %s reading skipped: NTP not synced yet\n", why); return; }
  if (r.ts == s_lastPushTs && s_lastPushFlame) r.flame = true;
  s_lastPushFlame = (r.ts == s_lastPushTs ? s_lastPushFlame : false) || r.flame;
  s_lastPushTs = r.ts;
  if (!ring_push(r)) Serial.println("[sampler] ring buffer full - oldest reading dropped");
}

// YOLO / camera-board AI: ON on people >= 1; OFF after people = 0 for EMPTY_CHECK_MS (PIR not used).
static void cameraRules(int16_t camPeople, bool pir, bool lightOn, bool blocked, uint32_t now,
                        const char* onReason, const char* offReason) {
  // ON
  if (camPeople >= 1 && !lightOn && !blocked) requestOn(onReason, now);
  // OFF timer (only while the light is on and nothing blocks automation)
  if (!lightOn || blocked || camPeople >= 1) {                 // >= 1 cancels
    s_emptySince = 0; s_emptyFrozenAt = 0;
    return;
  }
  if (camPeople < 0) {                                         // unknown: freeze
    if (s_emptySince && !s_emptyFrozenAt) s_emptyFrozenAt = now;
    return;
  }
  if (s_emptyFrozenAt) {                                       // value is back: shift the start by the pause
    s_emptySince += now - s_emptyFrozenAt;
    s_emptyFrozenAt = 0;
  }
  if (!s_emptySince) {
    s_emptySince = now;
    Serial.printf("[rule] camera sees 0 -> empty check in %lu s\n", (unsigned long)(EMPTY_CHECK_MS / 1000));
  }
  if (now - s_emptySince < EMPTY_CHECK_MS) return;
  // 2026-12-07: the camera decides alone. PIR no longer keeps the light on (it is only used when
  // both cameras are offline).
  (void)pir;
  if (requestOff(offReason, now)) s_emptySince = 0;
}

// Camera offline: PIR only.
static void pirRules(bool pir, bool lightOn, bool blocked, uint32_t now) {
  if (pir) {
    s_pirLowSince = 0;
    if (!lightOn && !blocked) requestOn("pir", now);
    return;
  }
  if (!lightOn || blocked) { s_pirLowSince = 0; return; }
  if (!s_pirLowSince) s_pirLowSince = now;
  if (now - s_pirLowSince >= PIR_EMPTY_OFF_MS && requestOff("pir_empty", now)) s_pirLowSince = 0;
}

void sensorTask(void*) {
  esp_task_wdt_add(nullptr);
  TickType_t last = xTaskGetTickCount();
  RxSnapshot snap;
  WindowResult res;
  for (;;) {
    vTaskDelayUntil(&last, pdMS_TO_TICKS(SAMPLE_MS));
    esp_task_wdt_reset();
    const uint32_t now = millis();

    espnow_take_sample(&snap);
    sensors_poll();                                   // DHT internally limited to every 2 s

    // ---- inputs
    const int16_t camPeople = snap.cam_fresh ? snap.person_count : -1;   // -1 = unknown right now
    const bool camOnline = espnow_cam_age_ms() <= CAM_OFFLINE_MS;        // YOLO (laptop) alive
    const bool nodeOnline = camnode_online();                            // camera board (UART) alive
    const uint8_t src = camOnline ? SRC_YOLO : nodeOnline ? SRC_BOARD : SRC_PIR;
    const int16_t people = src == SRC_YOLO ? camPeople : src == SRC_BOARD ? camnode_presence() : -1;
    const bool pir = snap.pir_seen;
    if (door_take_pass()) s_doorPasses++;             // E18: counted only (beep is in door_counter)
    const bool fire = snap.flame_now;
    // Rules need "is the light on?". Relays: the commanded relay state is certain (the LDR verifies
    // it in the actuator's closed loop). Servo: the switch state is unknown -> LDR.
#if USE_SERVO
    const bool lightOn = sensors_light_on();
#else
    const bool lightOn = relay_light();
#endif
    const bool paused = actuator_override_active();
    const bool blocked = fire || paused;

    // ---- window aggregates for the Reading
    s_pirAny |= pir;
    s_flameAny |= fire;
    if (snap.sound_max > s_soundMax) s_soundMax = snap.sound_max;
    if (snap.node_fresh) soundTick(snap.sound_max, now);

    if (s_noiseStartPush) {                            // dashboard banner right away, not in 10 s
      s_noiseStartPush = false;
      pushReading(buildReading(snap, s_lastPower, camOnline), "noise");
    }

    // ---- fire above everything (immediate upload, alarm, light+fan off, no light-on)
    if (fire != s_prevFlame) {
      actuator_set_fire(fire);
      buzzer_fire(fire);
      if (fire) {
        Serial.println("[rule] !!! FIRE -> immediate reading, alarm, light+fan OFF, light-on blocked");
        pushReading(buildReading(snap, s_lastPower, camOnline), "flame");
        actuator_request_safety_off("fire");
      } else {
        Serial.println("[rule] fire gone -> alarm off, normal rules again");
        s_fireGoneMs = now ? now : 1;
      }
      s_prevFlame = fire;
    }
    if (fire) s_fireGoneMs = 0;
    else if (s_fireGoneMs && now - s_fireGoneMs >= FIRE_CLEAR_MS) {   // 5 s after the flame: back to normal
      s_fireGoneMs = 0;
      actuator_clear_fail();
      cloud_request_health();
      Serial.printf("[rule] no flame for %lu s -> relay status reset to ok\n", (unsigned long)(FIRE_CLEAR_MS / 1000));
    }

    // ---- latency start (light_on event latency_ms): first "someone" while the light is off
    const bool someone = src == SRC_PIR ? pir : people >= 1;
    if (lightOn) s_tDetectMs = 0;
    else if (someone && !s_tDetectMs) s_tDetectMs = now;
    else if (!someone && !blocked && s_tDetectMs && now - s_tDetectMs > 60000UL) s_tDetectMs = 0;   // stale

    // ---- light + fan rules
    if (src != s_prevSrc) {
      static const char* const NAMES[] = {"-", "YOLO (laptop)", "camera-board AI (UART)", "PIR only"};
      Serial.printf("[rule] people source -> %s\n", NAMES[src]);
      s_emptySince = 0; s_emptyFrozenAt = 0; s_pirLowSince = 0;
      s_prevSrc = src;
    }
    if (src == SRC_YOLO) cameraRules(people, pir, lightOn, blocked, now, "camera", "camera_empty");
    else if (src == SRC_BOARD) cameraRules(people, pir, lightOn, blocked, now, "board_ai", "board_empty");
    else pirRules(pir, lightOn, blocked, now);

    s_occupied = src == SRC_PIR ? lightOn : people >= 1;
    if (s_emptySince) {
      const uint32_t ran = (s_emptyFrozenAt ? s_emptyFrozenAt : now) - s_emptySince;
      s_emptyTimerS = ran >= EMPTY_CHECK_MS ? 0 : (int32_t)((EMPTY_CHECK_MS - ran + 999) / 1000);
    } else {
      s_emptyTimerS = -1;
    }

    // ---- Flame's RandomForest (input rows exactly like the training dataset). Runs, decides nothing.
    // model schema 2026-12-06: update(people_ai, people_ir) — no counter -> people_ir fed as 0
    if (!predictor_add_row(camPeople, 0, &res)) continue;

    // ================= window complete (every 10 s) =================
    s_lastPower = res.power_on;
    Serial.printf("[window %lu] src=%u people=%d node=%d cam=%d cam_online=%d pir=%d light=%d fan=%d empty_timer=%lds pir_low=%lus "
                  "door_pass=%u fire=%d paused=%d (%lus) model=%d(unused)\n",
                  (unsigned long)s_windows, src, people, nodeOnline, camPeople, camOnline, s_pirAny, lightOn, relay_fan(), (long)s_emptyTimerS,
                  (unsigned long)(s_pirLowSince ? (now - s_pirLowSince) / 1000 : 0), s_doorPasses, fire, paused,
                  (unsigned long)actuator_paused_left_s(), res.power_on);

    if (s_windows % UPLOAD_EVERY_WINDOWS == 0) pushReading(buildReading(snap, res.power_on, camOnline), "window");
    s_windows++;
    s_pirAny = false; s_flameAny = false; s_soundMax = 0; s_windowSoundLevel = 1; s_doorPasses = 0;
  }
}
