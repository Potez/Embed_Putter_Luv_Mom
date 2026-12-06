// link_rx.h — wired inputs into the gateway (2026-12-07, docs/LOGIC.md "data path"):
//   Serial  (USB, laptop) : "CAM <count> <conf> [seq]"  -> espnow_inject_cam() = people_ai (YOLO)
//   Serial2 (GPIO33 RX)   : "N,<id>,<seq>,<presence>,<conf>,<temp>,<hum>*XX" from the camera board
//                           = on-board AI presence (0/1) + DHT22 temperature / humidity
#pragma once
#include <Arduino.h>

void link_init();             // Serial2 on LINK_RX_PIN (call after Serial.begin)
void linkTask(void* arg);     // reads both ports line by line

// camera board (UART) — all thread-safe
struct CamNodeStats {
  bool     ever;              // at least one valid packet since boot
  uint32_t last_rx_ms;        // millis() of the last valid packet
  uint32_t last_seq;
  uint32_t rx, lost, dup, resets, bad;   // bad = checksum / format errors
};
bool     camnode_online();    // valid packet within CAMNODE_OFFLINE_MS
int8_t   camnode_presence();  // 0 / 1 from the on-board AI, -1 = offline / unknown
uint8_t  camnode_conf();      // 0..100 (valid if presence >= 0)
float    camnode_temp_c();    // NAN = offline / DHT22 read failed
float    camnode_humidity();  // NAN = offline / DHT22 read failed
void     camnode_stats(CamNodeStats* out);
float    camnode_pdr();       // rx / (rx + lost), NAN = no packet yet

// laptop YOLO line (USB)
uint32_t link_cam_lines();    // valid CAM lines since boot
uint32_t link_cam_bad();      // malformed CAM lines
