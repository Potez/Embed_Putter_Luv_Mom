#include "local_node.h"
#include "config.h"
#include "door_counter.h"
#include <time.h>

static uint32_t s_seq = 0;
static volatile uint32_t s_pirHighSince = 0, s_lastMotionMs = 0, s_flameLowSince = 0;
static volatile uint16_t s_lastSoundRaw = 0;

void local_node_init() {
#if !USE_REMOTE_NODE
  door_init();
  pinMode(PIN_PIR, INPUT);
  pinMode(PIN_FLAME, INPUT_PULLUP);
  analogSetPinAttenuation(PIN_KY037, ADC_11db);
  Serial.printf("[local] sensors on this board (USE_REMOTE_NODE=0): E18=%s counter=%s FLAME=%s PIR=on KY-037=on\n",
                USE_E18 ? "on" : "OFF", (USE_E18 && USE_E18_B) ? "on" : "OFF", USE_FLAME ? "on" : "OFF");
#endif
}

void local_node_fill(RxSnapshot* o) {
  const uint32_t ms = millis();
#if USE_E18
  const bool door = door_take_activity();   // any beam break since the last 500 ms sample (latched)
#else
  const bool door = false;
#endif
  // KY-037: peak raw ADC over ~20 ms (NodePacket.sound_raw semantics)
  uint16_t peak = 0;
  for (int i = 0; i < 40; i++) {
    uint16_t v = analogRead(PIN_KY037);
    if (v > peak) peak = v;
    delayMicroseconds(500);
  }
  s_lastSoundRaw = peak;
  const bool pir = digitalRead(PIN_PIR) == HIGH;
  if (pir) { s_lastMotionMs = ms; if (!s_pirHighSince) s_pirHighSince = ms; } else s_pirHighSince = 0;
  const bool flameRaw = digitalRead(PIN_FLAME) == LOW;
  if (flameRaw) { if (!s_flameLowSince) s_flameLowSince = ms; } else s_flameLowSince = 0;
#if USE_FLAME
  const bool flame = flameRaw;
#else
  const bool flame = false;  // flame disabled -> alarm=0
#endif
  const time_t now = time(nullptr);

  o->node_ever = true;
  o->node_fresh = true;
  o->node.node_seq = ++s_seq;
  o->node.node_ts = now > (time_t)NTP_VALID_AFTER ? (uint32_t)now : 0;
  o->node.door_do = door ? 0 : 1;
  o->node.pir = pir ? 1 : 0;
  o->node.people_ir = door_people();   // -1 when the 2-beam counter is off
  o->node.sound_raw = peak;
  o->node.flame_do = flame ? 0 : 1;
  o->door_seen = door;
  o->pir_seen = pir;
  o->flame_now = flame;
  o->sound_max = peak;
}

uint32_t local_pir_high_for_ms() { const uint32_t s = s_pirHighSince; return s ? millis() - s : 0; }
uint32_t local_last_motion_ms() { return s_lastMotionMs; }
uint32_t local_flame_low_for_ms() { const uint32_t s = s_flameLowSince; return s ? millis() - s : 0; }
uint16_t local_last_sound_raw() { return s_lastSoundRaw; }
