#include "actuator.h"
#include "config.h"
#include "sensors.h"
#include "firebase_client.h"
#include "buzzer.h"
#include "relay.h"
#include <esp_task_wdt.h>
#if USE_SERVO && !MOCK_SENSORS
#include <ESP32Servo.h>
static Servo s_servo;
#endif

// 2026-12-06: the light is switched by RELAY_LIGHT_PIN (+ the fan by RELAY_FAN_PIN, always together).
// The servo path (USE_SERVO 1) is kept below but not compiled in.

static QueueHandle_t s_q = nullptr;
static QueueHandle_t s_btnQ = nullptr;           // ISR -> task: tick of each falling edge on STOP_BTN_PIN
static TaskHandle_t s_task = nullptr;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;   // guards override + stop latch

static volatile bool s_abort = false;            // stop the current switching NOW (button / servo_stop)
static volatile bool s_stopLatched = false;      // cut-off button pressed: paused until resumed / pause ends
static volatile bool s_btnPending = false;       // confirmed button press, handled by the task
static volatile bool s_fire = false;             // flame alarm: no light-on from any source
static uint32_t s_overrideUntil = 0;             // guarded by s_mux
static bool s_overrideActive = false;            // guarded by s_mux

// button debounce state (ISR only queues the edge; the task confirms LOW >= STOP_DEBOUNCE_MS)
static bool s_btnCandidate = false;
static uint32_t s_btnLowSinceMs = 0;
static bool s_btnArmed = true;                   // must see the button released before the next press
static uint32_t s_btnHighSinceMs = 0;

// module status
static volatile uint32_t s_presses = 0, s_lastFailS = 0, s_lastOkS = 0;
static volatile bool s_busy = false;

// ---------------------------------------------------------------- cut-off button ISR (E2)
static void IRAM_ATTR onButtonIsr() {
  const TickType_t t = xTaskGetTickCountFromISR();
  BaseType_t woken = pdFALSE;
  if (s_btnQ) xQueueSendFromISR(s_btnQ, &t, &woken);
  portYIELD_FROM_ISR(woken);
}

// Called every <= 10 ms from the actuator task (also inside waits). Debounce happens here, not in the ISR.
static void pollButton() {
  TickType_t t;
  while (s_btnQ && xQueueReceive(s_btnQ, &t, 0) == pdTRUE) s_btnCandidate = true;   // edges from the ISR
  const uint32_t now = millis();
  const bool low = digitalRead(STOP_BTN_PIN) == LOW;
  if (!low) {
    s_btnCandidate = false;
    s_btnLowSinceMs = 0;
    if (!s_btnHighSinceMs) s_btnHighSinceMs = now;
    if (!s_btnArmed && now - s_btnHighSinceMs >= STOP_DEBOUNCE_MS) s_btnArmed = true;  // released
    return;
  }
  s_btnHighSinceMs = 0;
  if (!s_btnCandidate && !s_btnLowSinceMs) return;          // no edge seen yet
  if (!s_btnLowSinceMs) s_btnLowSinceMs = now;
  if (s_btnArmed && now - s_btnLowSinceMs >= STOP_DEBOUNCE_MS) {   // confirmed press
    s_btnArmed = false;
    s_btnCandidate = false;
    s_btnPending = true;
    s_abort = true;                                          // stop a switching in progress at once
  }
}

static void setOverride(bool on) {
  const uint32_t until = millis() + MANUAL_OVERRIDE_MIN * 60UL * 1000UL;
  portENTER_CRITICAL(&s_mux);
  s_overrideUntil = until;
  s_overrideActive = on;
  portEXIT_CRITICAL(&s_mux);
}

void actuator_init() {
  s_q = xQueueCreate(6, sizeof(ActuatorCmd));
  s_btnQ = xQueueCreate(8, sizeof(TickType_t));
  pinMode(STOP_BTN_PIN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(STOP_BTN_PIN), onButtonIsr, FALLING);
#if USE_SERVO && !MOCK_SENSORS
  ESP32PWM::allocateTimer(0);
  s_servo.setPeriodHertz(50);
#endif
}

bool actuator_override_active() {
  const uint32_t now = millis();
  portENTER_CRITICAL(&s_mux);
  if (s_overrideActive && (int32_t)(now - s_overrideUntil) >= 0) s_overrideActive = false;
  const bool a = s_overrideActive;
  portEXIT_CRITICAL(&s_mux);
  return a;
}

uint32_t actuator_paused_left_s() {
  const uint32_t now = millis();
  portENTER_CRITICAL(&s_mux);
  const bool a = s_overrideActive && (int32_t)(now - s_overrideUntil) < 0;
  const uint32_t left = a ? (s_overrideUntil - now + 999) / 1000 : 0;
  portEXIT_CRITICAL(&s_mux);
  return left;
}

// true while the cut-off button pause is running (Reading.stop / dashboard "STOP")
bool actuator_stop_latched() {
  if (s_stopLatched && !actuator_override_active()) s_stopLatched = false;   // 10 min pause is over
  return s_stopLatched;
}
void actuator_set_fire(bool fire) { s_fire = fire; }
bool actuator_fire() { return s_fire; }

void actuator_request_auto(bool want_on, uint32_t t_detect_ms, const char* reason) {
  ActuatorCmd c{};
  c.source = SRC_AUTO; c.action = ACT_SET_LIGHT; c.want_on = want_on; c.t_detect_ms = t_detect_ms;
  strlcpy(c.reason, reason ? reason : "", sizeof c.reason);
  xQueueSend(s_q, &c, 0);   // never block the sampler; a full queue just skips this request
}

void actuator_request_safety_off(const char* reason) {
  ActuatorCmd c{};
  c.source = SRC_SAFETY; c.action = ACT_SET_LIGHT; c.want_on = false;
  strlcpy(c.reason, reason ? reason : "fire", sizeof c.reason);
  xQueueSendToFront(s_q, &c, pdMS_TO_TICKS(100));
  if (s_task) xTaskNotifyGive(s_task);
}

bool actuator_request_manual(CtrlAction action, bool want_on, const char* by) {
  ActuatorCmd c{};
  c.source = SRC_MANUAL; c.action = action; c.want_on = want_on;
  strlcpy(c.by, by ? by : "", sizeof c.by);
  strlcpy(c.reason, "manual", sizeof c.reason);
  if (action == ACT_SET_LIGHT && want_on && s_fire) {      // fire: nothing may turn on
    Serial.printf("[act] light_on by %s refused: FIRE\n", by ? by : "?");
    return true;                                 // handled (mark done), not executed
  }
  if (action == ACT_SERVO_STOP) {                // dashboard "หยุด": both relays off now + pause auto
    s_abort = true;
#if !USE_SERVO
    relay_set(false, false);
    Serial.printf("[act] servo_stop by %s -> relays OFF, automation paused %d min\n", by ? by : "?", MANUAL_OVERRIDE_MIN);
#endif
  } else if (xQueueSend(s_q, &c, pdMS_TO_TICKS(100)) != pdTRUE) {
    return false;                                // caller retries on the next control poll
  }
  // 2026-12-07: light_on / light_off from the web run once and do NOT pause the automation
  // (the camera / PIR rules keep going). Only the emergency cut (servo_stop) pauses, like button G32.
  if (action == ACT_SERVO_STOP) setOverride(true);
  if (s_task) xTaskNotifyGive(s_task);
  return true;
}

// ---------------------------------------------------------------- helpers
// Sleep in 10 ms slices while watching the button; returns false if aborted.
static bool waitAbortable(uint32_t ms) {
  const uint32_t start = millis();
  while (millis() - start < ms) {
    pollButton();
    if (s_abort) return false;
    esp_task_wdt_reset();
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(10));
  }
  pollButton();
  return !s_abort;
}

#if USE_SERVO
static uint32_t s_lastPressMs = 0;
static bool s_havePressed = false;

// Abort path: go back to the rest angle first (so the arm does not stay pressing the switch).
static void servoToRestAndRelease() {
#if MOCK_SENSORS
  Serial.println("[act] (mock) servo -> rest, detach");
#else
  if (!s_servo.attached()) s_servo.attach(PIN_SERVO, 500, 2400);
  s_servo.write(SERVO_REST_ANGLE);
  vTaskDelay(pdMS_TO_TICKS(SERVO_STOP_REST_MS));
  esp_task_wdt_reset();
  s_servo.detach();
#endif
}

// One press of the wall switch. Servo is attached only during the press.
static bool pressSwitch(bool wantOn) {
  if (s_havePressed && millis() - s_lastPressMs < SERVO_MIN_GAP_MS) {
    if (!waitAbortable(SERVO_MIN_GAP_MS - (millis() - s_lastPressMs))) return false;
  }
  s_lastPressMs = millis();
  s_havePressed = true;
#if MOCK_SENSORS
  Serial.println("[act] (mock) servo press");
  if (!waitAbortable(SERVO_MOVE_MS)) return false;
  sensors_mock_press_switch();
  return waitAbortable(SERVO_MOVE_MS);
#else
  s_servo.attach(PIN_SERVO, 500, 2400);
  s_servo.write(wantOn ? SERVO_ON_ANGLE : SERVO_OFF_ANGLE);
  s_presses = s_presses + 1;
  if (!waitAbortable(SERVO_MOVE_MS)) return false;
  s_servo.write(SERVO_REST_ANGLE);
  if (!waitAbortable(SERVO_MOVE_MS)) return false;
  s_servo.detach();
  return true;
#endif
}
#endif

// One switching attempt. Relay: light + fan together (retry = OFF 300 ms then ON again).
static bool switchOnce(bool want, int attempt) {
#if USE_SERVO
  (void)attempt;
  if (!pressSwitch(want)) { servoToRestAndRelease(); return false; }
  return true;
#else
  if (attempt > 1 && want) {                     // retry ON: release the contact, then close it again
    relay_set(false, false);
    if (!waitAbortable(300)) return false;
  }
  relay_set(want, want);
  s_presses = s_presses + 1;
  return true;
#endif
}

// Switch until the LDR shows the wanted state: switch -> LIGHT_VERIFY_WAIT_MS -> check -> retry once -> fail.
static void ensureLight(const ActuatorCmd& c) {
  const bool want = c.want_on;
  if (want && s_fire) { Serial.println("[act] light ON refused: FIRE"); return; }
#if USE_SERVO
  if (sensors_light_on() == want) return;
#else
  if (relay_light() == want && relay_fan() == want) return;   // relay already there (LDR is checked on changes only)
#endif
  // 2026-12-07: a light_fail no longer blocks later automatic switching (it used to for
  // LIGHT_FAIL_COOLDOWN_MS): with a badly placed LDR that kept the light off while people were seen.

  s_abort = false;
  for (int attempt = 1; attempt <= 2; attempt++) {
    if (c.source == SRC_AUTO && (actuator_stop_latched() || actuator_override_active())) return;
    if (!switchOnce(want, attempt) || !waitAbortable(LIGHT_VERIFY_WAIT_MS)) {
      Serial.println("[act] switching aborted (button / servo_stop)");
      return;
    }
    if (sensors_light_on() == want) {
      int32_t lat = -1;
      if (want && c.t_detect_ms) lat = (int32_t)(millis() - c.t_detect_ms);
      char d[32];
      snprintf(d, sizeof d, "%s, attempt %d", c.source == SRC_AUTO ? "auto" : c.source == SRC_SAFETY ? "safety" : "manual", attempt);
      events_post(want ? EVT_LIGHT_ON : EVT_LIGHT_OFF, d, c.source == SRC_MANUAL ? c.by : nullptr, lat, c.reason);
      Serial.printf("[act] light %s (+fan) confirmed by LDR (reason %s, latency %ld ms)\n", want ? "ON" : "OFF", c.reason, (long)lat);
      s_lastOkS = cloud_now();
      return;
    }
  }
  // 2 tries, LDR still disagrees: ON -> light_fail, OFF -> light_off_fail (still bright after 2 OFFs)
  char d[40];
  snprintf(d, sizeof d, "want=%s ldr=%u after 2 tries", want ? "on" : "off", sensors_read_ldr());
  events_post(want ? EVT_LIGHT_FAIL : EVT_LIGHT_OFF_FAIL, d, c.source == SRC_MANUAL ? c.by : nullptr, -1, c.reason);
  Serial.printf("[act] %s: %s (relay stays %s)\n", want ? "LIGHT FAIL" : "LIGHT OFF FAIL", d, want ? "ON" : "OFF");
  s_lastFailS = cloud_now();
}

// Cut-off button: first press = emergency stop, press again during the pause = resume.
static void handleButton() {
  if (actuator_stop_latched()) {
    s_stopLatched = false;
    setOverride(false);
    Serial.println("[act] button -> RESUME automation");
    events_post(EVT_MANUAL, "resume_auto", "stop_button", -1, "resume_auto");
    return;
  }
#if USE_SERVO
  servoToRestAndRelease();
#else
  relay_set(false, false);                       // both relays off immediately
#endif
  setOverride(true);
  s_stopLatched = true;
  Serial.printf("[act] button -> EMERGENCY STOP: relays OFF, automation paused %d min\n", MANUAL_OVERRIDE_MIN);
  events_post(EVT_MANUAL, "emergency_stop", "stop_button", -1, "emergency_stop");
}

// ---------------------------------------------------------------- task
void actuatorTask(void*) {
  s_task = xTaskGetCurrentTaskHandle();
  esp_task_wdt_add(nullptr);
  ActuatorCmd c;
  for (;;) {
    esp_task_wdt_reset();
    pollButton();
    if (s_btnPending) { s_btnPending = false; handleButton(); }
    // short timeout so the button is polled every 10 ms
    if (xQueueReceive(s_q, &c, pdMS_TO_TICKS(10)) != pdTRUE) continue;

    s_busy = true;
    if (c.source == SRC_MANUAL || c.source == SRC_SAFETY) {
      ensureLight(c);
    } else if (!actuator_stop_latched() && !actuator_override_active()) {
      ensureLight(c);
    }
    s_busy = false;
    if (s_btnPending) { s_btnPending = false; handleButton(); }   // pressed during a switching
  }
}

uint32_t actuator_presses() { return s_presses; }
uint32_t actuator_last_fail_s() { return s_lastFailS; }
void actuator_clear_fail() { s_lastFailS = 0; }   // relay_light module back to "ok"
uint32_t actuator_last_ok_s() { return s_lastOkS; }
bool actuator_busy() { return s_busy; }
