#include "buzzer.h"
#include "config.h"
#include <esp_task_wdt.h>
#include <time.h>

struct BuzzReq {
  uint8_t  prio;
  uint8_t  count;
  uint16_t on_ms, off_ms;
  uint32_t at_ms;        // request time: stale requests (> BUZZ_STALE_MS) are dropped
  char     why[24];
};

static constexpr uint32_t BUZZ_STALE_MS = 1500;
static QueueHandle_t s_q = nullptr;
static volatile bool s_muted = false, s_fire = false, s_noise = false;
static volatile uint8_t s_playing = 0;           // prio of the sound playing now (0 = silent)
static volatile uint32_t s_beeps = 0, s_lastBeepS = 0;

// duty 0..100 % of a BUZZER_TONE_HZ square wave (buzzer task only)
static void out(bool on) {
  const uint32_t duty = on ? (uint32_t)BUZZER_VOLUME_PCT * 255 / 100 : 0;
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcWrite(PIN_BUZZER, duty);
#else
  ledcWrite(0, duty);
#endif
}

// 2026-12-06: muting is a hardware switch on the buzzer + line (no GPIO), so s_muted stays false.
static bool fireAudible() { return s_fire; }

static void started(const char* why) {
  s_beeps = s_beeps + 1;
  const time_t now = time(nullptr);
  s_lastBeepS = now > (time_t)NTP_VALID_AFTER ? (uint32_t)now : 0;
  Serial.printf("[buzzer] %s\n", why);
}

// Wait in 10 ms slices; false = cut by something more important (fire / higher request / mute).
static bool waitFor(uint32_t ms, uint8_t prio) {
  const uint32_t t0 = millis();
  while (millis() - t0 < ms) {
    esp_task_wdt_reset();
    if (prio < BZ_FIRE && fireAudible()) return false;
    if (prio < BZ_FIRE && s_muted) return false;
    if (prio == BZ_FIRE && !fireAudible()) return false;
    BuzzReq next;
    if (xQueuePeek(s_q, &next, 0) == pdTRUE && next.prio > prio) return false;
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  return true;
}

static void buzzerTask(void*) {
  esp_task_wdt_add(nullptr);
  bool fireWas = false;
  for (;;) {
    esp_task_wdt_reset();
    if (fireAudible()) {                         // fire rhythm until the flame is gone
      if (!fireWas) started("FIRE alarm");
      fireWas = true;
      s_playing = BZ_FIRE;
      out(true);
      const bool ok = waitFor(BEEP_FIRE_ON_MS, BZ_FIRE);
      out(false);
      if (ok) waitFor(BEEP_FIRE_OFF_MS, BZ_FIRE);
      BuzzReq drop;                              // lower sounds requested during the fire are dropped
      while (xQueueReceive(s_q, &drop, 0) == pdTRUE) {}
      continue;
    }
    fireWas = false;
    if (s_noise && !s_muted) {                   // 2026-12-07: noise level 3 rhythm until it is quiet again
      s_playing = BZ_NOISE;
      out(true);
      for (uint32_t t = 0; t < BEEP_NOISE_ALARM_ON_MS && s_noise && !s_fire; t += 10) { esp_task_wdt_reset(); vTaskDelay(pdMS_TO_TICKS(10)); }
      out(false);
      for (uint32_t t = 0; t < BEEP_NOISE_ALARM_OFF_MS && s_noise && !s_fire; t += 10) { esp_task_wdt_reset(); vTaskDelay(pdMS_TO_TICKS(10)); }
      BuzzReq drop;                              // door / remote beeps during the noise alarm are dropped
      while (xQueueReceive(s_q, &drop, 0) == pdTRUE) { if (drop.prio > BZ_NOISE) { xQueueSendToFront(s_q, &drop, 0); break; } }
      continue;
    }
    s_playing = 0;
    BuzzReq r;
    if (xQueueReceive(s_q, &r, pdMS_TO_TICKS(50)) != pdTRUE) continue;
    if (s_muted || millis() - r.at_ms > BUZZ_STALE_MS) continue;
    s_playing = r.prio;
    started(r.why);
    for (uint8_t i = 0; i < r.count; i++) {
      out(true);
      const bool ok = waitFor(r.on_ms, r.prio);
      out(false);
      if (!ok) break;
      if (i + 1 < r.count && !waitFor(r.off_ms, r.prio)) break;
    }
    s_playing = 0;
  }
}

void buzzer_init() {
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcAttach(PIN_BUZZER, BUZZER_TONE_HZ, 8);
#else
  ledcSetup(0, BUZZER_TONE_HZ, 8);
  ledcAttachPin(PIN_BUZZER, 0);
#endif
  out(false);
  s_q = xQueueCreate(4, sizeof(BuzzReq));
  xTaskCreatePinnedToCore(buzzerTask, "buzzer", 3072, nullptr, 2, nullptr, 1);
}

bool buzzer_play(BuzzPrio prio, uint8_t count, uint16_t on_ms, uint16_t off_ms, const char* why) {
  if (!s_q) return false;
  if (s_muted) { Serial.printf("[buzzer] (muted) %s\n", why ? why : ""); return false; }
  if (prio < BZ_FIRE && s_fire) return false;                 // fire is sounding
  if (s_playing > prio) { Serial.printf("[buzzer] (dropped, busy) %s\n", why ? why : ""); return false; }
  BuzzReq r{};
  r.prio = prio; r.count = count ? count : 1; r.on_ms = on_ms; r.off_ms = off_ms; r.at_ms = millis();
  strlcpy(r.why, why ? why : "", sizeof r.why);
  if (prio > BZ_DOOR) xQueueSendToFront(s_q, &r, 0);         // more important: play next
  else xQueueSend(s_q, &r, 0);
  return true;
}

void buzzer_fire(bool active) { s_fire = active; }
void buzzer_noise(bool active) { s_noise = active; }

bool buzzer_muted() { return s_muted; }
uint32_t buzzer_beeps() { return s_beeps; }
uint32_t buzzer_last_beep_s() { return s_lastBeepS; }
