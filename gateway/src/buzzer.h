// buzzer.h — active buzzer on PIN_BUZZER, non-blocking beeps (esp_timer turns it off).
#pragma once
#include <Arduino.h>

void     buzzer_init();
void     buzzer_beep(uint32_t ms, const char* why);   // ignored while muted (STOP latched)
void     buzzer_set_muted(bool muted);                // muting also silences a beep in progress
bool     buzzer_muted();
uint32_t buzzer_beeps();                              // number of beeps since boot
uint32_t buzzer_last_beep_s();                        // Unix s of the last beep (0 = never / no NTP)
