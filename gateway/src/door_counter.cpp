#include "door_counter.h"
#include "config.h"
#include "buzzer.h"
#include "firebase_client.h"   // events_post()
#include <esp_timer.h>

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;   // guards the shared fields below
static int16_t  s_people = 0;
static bool     s_activity = false;
static uint32_t s_lastActivityMs = 0;
static uint32_t s_enters = 0, s_exits = 0;
static uint32_t s_blockedSinceA = 0, s_blockedSinceB = 0;   // 0 = clear

// state machine (timer task only)
static char     s_first = 0;          // 'A' / 'B' = beam that broke first
static uint32_t s_firstMs = 0;
static bool     s_waitClear = false;
static bool     s_prevA = false, s_prevB = false;

static esp_timer_handle_t s_timer = nullptr;

static bool readA() {   // active-low: LOW = object
#if USE_E18_A
  return digitalRead(PIN_E18_A) == LOW;
#else
  return false;
#endif
}
static bool readB() {
#if USE_E18_B
  return digitalRead(PIN_E18_B) == LOW;
#else
  return false;
#endif
}

static void counted(bool enter) {
  int16_t n;
  portENTER_CRITICAL(&s_mux);
  if (enter) { s_people++; s_enters++; }
  else if (s_people > 0) { s_people--; s_exits++; }
  n = s_people;
  portEXIT_CRITICAL(&s_mux);
  char d[24];
  snprintf(d, sizeof d, "%s -> %d", enter ? "A->B" : "B->A", n);
  Serial.printf("[door] %s %s\n", enter ? "ENTER" : "EXIT", d);
  events_post(enter ? EVT_ENTER : EVT_EXIT, d);
  // enter = 1 beep, exit = 2 beeps (lowest priority: dropped while noise / fire is sounding)
  buzzer_play(BZ_DOOR, enter ? 1 : 2, BEEP_DOOR_MS, BEEP_DOOR_GAP_MS, enter ? "enter (1 beep)" : "exit (2 beeps)");
}

// ---- B-only mode (USE_E18_A 0): B starts being blocked -> someone passed (direction unknown).
static bool     s_passArmed = false;   // starts disarmed: a beam blocked at boot does not count
static uint32_t s_bBlockedMs = 0, s_bClearMs = 0;
static volatile bool s_passed = false; // latched for the sampler (door_take_pass)

static void passTick(bool b, uint32_t now) {
  if (b) {
    s_bClearMs = 0;
    if (!s_bBlockedMs) s_bBlockedMs = now;
    if (s_passArmed && now - s_bBlockedMs >= DOOR_PASS_BLOCK_MS) {
      s_passArmed = false;
      portENTER_CRITICAL(&s_mux);
      s_enters++;                      // = number of passes in this mode
      portEXIT_CRITICAL(&s_mux);
      s_passed = true;
      Serial.println("[door] B: someone passed");
      events_post(EVT_DOOR_PASS, "B (direction unknown)");
      buzzer_play(BZ_DOOR, 1, BEEP_DOOR_MS, 0, "door pass (1 beep)");
    }
  } else {
    s_bBlockedMs = 0;
    if (!s_bClearMs) s_bClearMs = now;
    if (!s_passArmed && now - s_bClearMs >= DOOR_PASS_REARM_MS) s_passArmed = true;
  }
}

// GPIO36/39 (E18 B/A) can show short false LOW glitches while Wi-Fi / ADC run (ESP32 errata), so a
// beam state only counts after DOOR_STABLE_POLLS identical polls (2 x 5 ms = 10 ms; a person takes 300+ ms).
static constexpr int DOOR_STABLE_POLLS = 2;
static bool s_rawA = false, s_rawB = false, s_stA = false, s_stB = false;
static int s_cntA = 0, s_cntB = 0;
static bool stable(bool raw, bool& last, bool& st, int& cnt) {
  if (raw == last) { if (cnt < DOOR_STABLE_POLLS) cnt++; } else { last = raw; cnt = 1; }
  if (cnt >= DOOR_STABLE_POLLS) st = raw;
  return st;
}

static void poll(void*) {
  const uint32_t now = millis();
  const bool a = stable(readA(), s_rawA, s_stA, s_cntA), b = stable(readB(), s_rawB, s_stB, s_cntB);

  portENTER_CRITICAL(&s_mux);
  if (a && !s_prevA) { s_activity = true; s_lastActivityMs = now; }
  if (b && !s_prevB) { s_activity = true; s_lastActivityMs = now; }
  s_blockedSinceA = a ? (s_blockedSinceA ? s_blockedSinceA : now) : 0;
  s_blockedSinceB = b ? (s_blockedSinceB ? s_blockedSinceB : now) : 0;
  portEXIT_CRITICAL(&s_mux);
  s_prevA = a; s_prevB = b;

#if USE_E18_B && !USE_E18_A
  passTick(b, now);
#elif USE_E18_B
  if (s_waitClear) { if (!a && !b) s_waitClear = false; return; }
  if (s_first && now - s_firstMs > DOOR_PAIR_WINDOW_MS) {   // only one beam broke: no count
    s_first = 0;
    s_waitClear = a || b;
    return;
  }
  if (!s_first) {
    if (a && !b) { s_first = 'A'; s_firstMs = now; }
    else if (b && !a) { s_first = 'B'; s_firstMs = now; }
    return;
  }
  if (s_first == 'A' && b) { counted(true);  s_first = 0; s_waitClear = true; }
  else if (s_first == 'B' && a) { counted(false); s_first = 0; s_waitClear = true; }
#endif
}

void door_init() {
#if USE_E18
#if USE_E18_A
  pinMode(PIN_E18_A, INPUT);   // GPIO39: input-only, no internal pull-up (10k external)
#endif
  pinMode(PIN_E18_B, INPUT);   // GPIO36: no internal pull-up
  const esp_timer_create_args_t args = {.callback = poll, .arg = nullptr, .dispatch_method = ESP_TIMER_TASK,
                                        .name = "door", .skip_unhandled_events = true};
  esp_timer_create(&args, &s_timer);
  esp_timer_start_periodic(s_timer, DOOR_POLL_MS * 1000ULL);
  Serial.printf("[door] %s (B=G%d, poll %d ms)\n",
                DOOR_COUNTING ? "people counter ON (A+B)" : USE_E18_A ? "A only: door activity" :
                "B only: 1 beep per pass, no counting (A removed)", PIN_E18_B, DOOR_POLL_MS);
#else
  Serial.println("[door] E18 disabled (USE_E18=0)");
#endif
}

int16_t door_people() {
#if DOOR_COUNTING
  portENTER_CRITICAL(&s_mux);
  const int16_t n = s_people;
  portEXIT_CRITICAL(&s_mux);
  return n;
#else
  return -1;
#endif
}

void door_reset(const char* why) {
  portENTER_CRITICAL(&s_mux);
  const int16_t was = s_people;
  s_people = 0;
  portEXIT_CRITICAL(&s_mux);
  if (was) Serial.printf("[door] count %d -> 0 (%s)\n", was, why);
}

bool door_take_activity() {
  portENTER_CRITICAL(&s_mux);
  const bool v = s_activity;
  s_activity = false;
  portEXIT_CRITICAL(&s_mux);
  return v;
}

uint32_t door_last_activity_ms() { return s_lastActivityMs; }

bool door_take_pass() {
  const bool v = s_passed;
  s_passed = false;
  return v;
}

bool door_beam_blocked(char which) {
#if USE_E18
  return which == 'A' ? readA() : readB();
#else
  return false;
#endif
}

uint32_t door_blocked_for_ms(char which) {
  portENTER_CRITICAL(&s_mux);
  const uint32_t since = which == 'A' ? s_blockedSinceA : s_blockedSinceB;
  portEXIT_CRITICAL(&s_mux);
  return since ? millis() - since : 0;
}

uint32_t door_enters() { return s_enters; }
uint32_t door_exits() { return s_exits; }
