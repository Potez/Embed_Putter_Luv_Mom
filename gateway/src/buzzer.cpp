#include "buzzer.h"
#include "config.h"
#include <esp_timer.h>
#include <time.h>

static esp_timer_handle_t s_off = nullptr;
static volatile bool s_muted = false;
static volatile uint32_t s_beeps = 0, s_lastBeepS = 0;

static void offCb(void*) { digitalWrite(PIN_BUZZER, LOW); }

void buzzer_init() {
  pinMode(PIN_BUZZER, OUTPUT);
  digitalWrite(PIN_BUZZER, LOW);
  const esp_timer_create_args_t a = {.callback = offCb, .arg = nullptr, .dispatch_method = ESP_TIMER_TASK,
                                     .name = "buzzer_off", .skip_unhandled_events = true};
  esp_timer_create(&a, &s_off);
}

void buzzer_beep(uint32_t ms, const char* why) {
  if (s_muted || !s_off) return;
  esp_timer_stop(s_off);                 // a new beep restarts the off timer
  digitalWrite(PIN_BUZZER, HIGH);
  esp_timer_start_once(s_off, (uint64_t)ms * 1000ULL);
  s_beeps = s_beeps + 1;
  const time_t now = time(nullptr);
  s_lastBeepS = now > (time_t)NTP_VALID_AFTER ? (uint32_t)now : 0;
  Serial.printf("[buzzer] beep %lu ms (%s)\n", (unsigned long)ms, why ? why : "");
}

void buzzer_set_muted(bool muted) {
  s_muted = muted;
  if (muted) {
    if (s_off) esp_timer_stop(s_off);
    digitalWrite(PIN_BUZZER, LOW);
  }
}

bool buzzer_muted() { return s_muted; }
uint32_t buzzer_beeps() { return s_beeps; }
uint32_t buzzer_last_beep_s() { return s_lastBeepS; }
