// firebase_client.h — Firebase Realtime Database over REST/HTTPS + cloudTask.
// Paths and objects follow firebase-schema.md (data contract v0.1).
#pragma once
#include <Arduino.h>

enum EventType : uint8_t {
  EVT_ENTER, EVT_EXIT, EVT_LIGHT_ON, EVT_LIGHT_OFF, EVT_LIGHT_FAIL,
  EVT_MANUAL, EVT_REBOOT, EVT_RECONNECT, EVT_BACKFILL,
  EVT_NOISE_ALARM,   // sound reached level 3 (red) -> buzzer
  EVT_NO_MOTION,     // (removed 2026-12-06, kept so the names below stay aligned)
  EVT_DOOR_PASS,     // B-only mode: someone passed the door (direction unknown)
  EVT_LIGHT_OFF_FAIL,// light still bright after 2 OFF tries (LDR)
};

struct Event {
  uint32_t ts;           // Unix s; 0 = fill in at upload time
  uint8_t  type;         // EventType
  char     detail[48];
  char     by[32];
  int32_t  latency_ms;   // -1 = omit
  char     reason[16];   // light_on/off: camera, camera_empty, pir, pir_empty, manual, fire · manual: emergency_stop, resume_auto, remote_buzzer, <cmd>
  uint16_t count;        // backfill only
  uint32_t from, to;     // backfill only
  int32_t  cmd_latency_ms; // manual from a dashboard command: done_ms - ts_ms (-1 = omit)
};

void cloud_request_health();       // upload devices/*/health at the next cloud loop (not in 30 s)
void cloud_init();                 // queues + Wi-Fi event hooks (call before starting tasks)
void cloudTask(void* arg);
bool cloud_time_synced();
uint32_t cloud_now();              // Unix seconds (0 if not synced)

// Thread-safe, non-blocking. Events wait in a queue until they are uploaded.
bool events_post(EventType type, const char* detail = nullptr, const char* by = nullptr,
                 int32_t latency_ms = -1, const char* reason = nullptr, int32_t cmd_latency_ms = -1);
