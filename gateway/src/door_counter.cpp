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

static bool readA() { return digitalRead(PIN_E18_A) == LOW; }   // active-low: LOW = object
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
  if (enter) buzzer_beep(BUZZER_ENTER_MS, "enter");
}

static void poll(void*) {
  const uint32_t now = millis();
  const bool a = readA(), b = readB();

  portENTER_CRITICAL(&s_mux);
  if (a && !s_prevA) { s_activity = true; s_lastActivityMs = now; }
  if (b && !s_prevB) { s_activity = true; s_lastActivityMs = now; }
  s_blockedSinceA = a ? (s_blockedSinceA ? s_blockedSinceA : now) : 0;
  s_blockedSinceB = b ? (s_blockedSinceB ? s_blockedSinceB : now) : 0;
  portEXIT_CRITICAL(&s_mux);
  s_prevA = a; s_prevB = b;

#if USE_E18_B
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
  pinMode(PIN_E18_A, INPUT_PULLUP);
  pinMode(PIN_E18_B, INPUT);   // GPIO36: no internal pull-up
  const esp_timer_create_args_t args = {.callback = poll, .arg = nullptr, .dispatch_method = ESP_TIMER_TASK,
                                        .name = "door", .skip_unhandled_events = true};
  esp_timer_create(&args, &s_timer);
  esp_timer_start_periodic(s_timer, DOOR_POLL_MS * 1000ULL);
  Serial.printf("[door] counter %s (A=G%d outside, B=G%d inside, poll %d ms)\n",
                USE_E18_B ? "ON" : "OFF (USE_E18_B=0: door activity only)", PIN_E18_A, PIN_E18_B, DOOR_POLL_MS);
#else
  Serial.println("[door] E18 disabled (USE_E18=0)");
#endif
}

int16_t door_people() {
#if USE_E18 && USE_E18_B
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
