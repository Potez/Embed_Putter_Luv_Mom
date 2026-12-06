// ring_buffer.h — store-and-forward buffer for readings (E4). Thread-safe (mutex).
#pragma once
#include <Arduino.h>

// One reading = one object in rooms/{roomId}/readings/{ts}. Nullable fields use sentinels.
struct Reading {
  uint32_t ts;          // gateway Unix s (key in readings/)
  uint32_t node_ts;     // 0 -> null
  uint32_t node_seq;
  bool     node_valid;  // false -> node_ts/node_seq/pir/people_ir/sound_db/flame = null
  int8_t   people_ai;   // -1 -> null (CAM silent / could not count)
  uint8_t  ai_conf;     // 0..100, 255 -> null
  int16_t  people_ir;   // -1 -> null
  bool     pir;
  bool     light_on;    // REAL state from the LDR
  uint16_t ldr;
  float    temp_c;      // NAN -> null
  float    humidity;    // NAN -> null
  uint8_t  sound_db;
  bool     flame;
  bool     power_on;    // model output for this window (extra field, debug)
  bool     buffered;    // set when the reading was not delivered on the first try
  uint8_t  sound_level; // 1 green / 2 yellow / 3 red (see SOUND_*_DB)
  bool     stop;        // emergency STOP latched
  bool     occupied;    // camera online sees >= 1 (camera offline: PIR-mode light on) -> status in_use
  int32_t  empty_timer_s; // seconds left on the camera-empty timer, -1 -> null
  bool     fan_on;      // fan relay state (no sensor: commanded state)
  // 2026-12-06
  uint16_t door_pass;   // E18 passes during this 10 s window
  bool     paused;      // automation paused (cut-off button / dashboard command) -> mode "paused"
  uint32_t paused_left_s; // seconds left in the pause (0 when mode = "auto")
  bool     cam_online;  // YOLO count (laptop CAM line / CamPacket) within CAM_OFFLINE_MS
  // 2026-12-07
  bool     node_online; // camera-board UART packet within CAMNODE_OFFLINE_MS
  uint8_t  people_src;  // 0 none / 1 yolo / 2 board (AI 0/1) / 3 pir (no people count)
  bool     noise_alarm; // noise level 3 alarm running (buzzer rhythm)
};

void   ring_init();
// Merges into the newest entry if it has the same ts (flame=true wins); otherwise appends.
// Overwrites the oldest when full (returns false then).
bool   ring_push(const Reading& r);
bool   ring_peek_oldest(Reading* out);
bool   ring_peek_newest(Reading* out);
void   ring_pop_oldest();
void   ring_mark_all_buffered();
size_t ring_depth();
uint32_t ring_dropped();                       // readings lost because the buffer overflowed
