// sampler.h — sensorTask: every 500 ms build one raw row (same columns as Flame's dataset), feed
// the predictor, and every 10 s window run the closed loop + produce one Reading for the cloud.
#pragma once
#include <Arduino.h>

void sampler_init();
void sensorTask(void* arg);

// room behaviour state (module status / dashboard)
uint8_t  sampler_sound_level();   // 1 green / 2 yellow / 3 red of the latest sample (0 = no data yet)
uint8_t  sampler_sound_db();      // relative level 30..100 of the latest sample
bool     sampler_idle_off();      // no-motion timeout active (light forced off)
uint32_t sampler_idle_s();        // seconds since the last motion / door activity
