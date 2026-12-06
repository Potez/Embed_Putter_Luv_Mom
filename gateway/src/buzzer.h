// buzzer.h — buzzer on PIN_BUZZER (BUZZER_TONE_HZ PWM at BUZZER_VOLUME_PCT), played by its own task.
// Priority: fire > noise > remote (dashboard "buzzer" cmd) > door. A higher sound cuts a lower one; a lower one requested while a
// higher one plays is dropped. Muting is a hardware switch in the buzzer + line (Panasonic), not a GPIO:
// while it is off nothing sounds, the fire alarm included.
#pragma once
#include <Arduino.h>

enum BuzzPrio : uint8_t { BZ_DOOR = 1, BZ_REMOTE = 2, BZ_NOISE = 3, BZ_FIRE = 4 };

void     buzzer_init();                               // creates the buzzer task
// count beeps of on_ms with off_ms gaps. Non-blocking; false = dropped (muted / busy with higher)
bool     buzzer_play(BuzzPrio prio, uint8_t count, uint16_t on_ms, uint16_t off_ms, const char* why);
void     buzzer_fire(bool active);                    // fire rhythm on/off (until the flame is gone)
void     buzzer_noise(bool active);                   // noise level 3 rhythm on/off (until it is quiet again)
bool     buzzer_muted();                              // always false (hardware switch, not readable)
uint32_t buzzer_beeps();                              // sounds started since boot
uint32_t buzzer_last_beep_s();                        // Unix s of the last sound (0 = never / no NTP)
