// door_counter.h — people counter from 2 E18-D80NK beams across the door (A outside, B inside).
// Polled every DOOR_POLL_MS by an esp_timer (500 ms sampling is too slow for a person walking by).
//   A breaks, then B within DOOR_PAIR_WINDOW_MS -> enter: count +1, 1 beep, event "enter"
//   B breaks, then A within DOOR_PAIR_WINDOW_MS -> exit:  count -1 (never below 0), 2 beeps, event "exit"
// After a count, both beams must be clear before the next one starts.
#pragma once
#include <Arduino.h>

void     door_init();
int16_t  door_people();                 // current count (0..), -1 if counting is disabled
void     door_reset(const char* why);   // count -> 0 (no-motion timeout)
bool     door_take_activity();          // any beam broken since the last call (read + clear)
bool     door_take_pass();              // B-only mode: someone passed since the last call (read + clear)
uint32_t door_last_activity_ms();       // millis() of the last beam break (0 = never)

// module status
bool     door_beam_blocked(char which);   // 'A' / 'B' right now
uint32_t door_blocked_for_ms(char which); // how long it has been blocked continuously (0 = clear)
uint32_t door_enters();                   // B-only mode: number of passes
uint32_t door_exits();
