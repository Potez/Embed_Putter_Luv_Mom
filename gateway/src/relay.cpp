#include "relay.h"
#include "config.h"
#include "sensors.h"

static volatile bool s_light = false, s_fan = false;
static volatile uint32_t s_switches = 0;

static inline uint8_t level(bool on) { return (on ^ (bool)RELAY_ACTIVE_LOW) ? HIGH : LOW; }

// 2026-12-07: the relay board runs on 5 V with the jumpers on L (LOW = ON). An ESP32 "HIGH" is only
// 3.3 V, which leaves ~1.7 V across the board's opto LED, so the relay never released. Active-LOW:
//   ON  = OUTPUT LOW            (pulls IN down -> relay on)
//   OFF = INPUT (high impedance) (the relay board pulls IN up to its own VCC -> relay really off)
static void drive(uint8_t pin, bool on) {
#if RELAY_ACTIVE_LOW
  if (on) { digitalWrite(pin, LOW); pinMode(pin, OUTPUT); }
  else    { pinMode(pin, INPUT); }
#else
  digitalWrite(pin, level(on)); pinMode(pin, OUTPUT);
#endif
}

void relay_init_off() {
  drive(RELAY_LIGHT_PIN, false);   // first thing in setup(): relay(s) OFF, no ON pulse at boot
#if !SINGLE_RELAY
  drive(RELAY_FAN_PIN, false);
#endif
}

void relay_set(bool light, bool fan) {
  if (light != s_light || fan != s_fan) s_switches = s_switches + 1;
#if MOCK_SENSORS
  if (light != s_light) sensors_mock_press_switch();   // simulated LDR follows the light relay
#endif
  s_light = light;
  s_fan = fan;
#if SINGLE_RELAY
  drive(RELAY_LIGHT_PIN, light || fan);   // one relay on G25 switches both
#else
  drive(RELAY_LIGHT_PIN, light);
  drive(RELAY_FAN_PIN, fan);
#endif
}

bool relay_light() { return s_light; }
bool relay_fan() { return s_fan; }
uint32_t relay_switches() { return s_switches; }
