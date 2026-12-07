// relay.h — 2 relays: RELAY_LIGHT_PIN (LED light) and RELAY_FAN_PIN (5 V fan). Active level from
// RELAY_ACTIVE_LOW (jumper H = active-HIGH). relay_init_off() is the first thing setup() calls.
#pragma once
#include <Arduino.h>

void relay_init_off();               // both OFF, written before the pins become outputs (no boot click)
void relay_set(bool light, bool fan);
bool relay_light();                  // commanded state (the LDR tells whether the light really is on)
bool relay_fan();
uint32_t relay_switches();           // relay changes since boot (module status)
