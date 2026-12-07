#include "health.h"
#include "config.h"
#include "espnow_rx.h"
#include "ring_buffer.h"
#include "actuator.h"
#include <Preferences.h>
#include <WiFi.h>
#include <esp_system.h>
#include "sensors.h"
#include "sampler.h"
#include "buzzer.h"
#include "relay.h"
#include "door_counter.h"
#include "local_node.h"
#include "link_rx.h"

static uint32_t s_reboots = 0;
static uint32_t s_reconnects = 0;
static const char* s_reason = "unknown";

static const char* reasonStr(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON:   return "power_on";
    case ESP_RST_EXT:       return "external_pin";
    case ESP_RST_SW:        return "software";
    case ESP_RST_PANIC:     return "panic";
    case ESP_RST_INT_WDT:   return "int_watchdog";
    case ESP_RST_TASK_WDT:  return "task_watchdog";
    case ESP_RST_WDT:       return "other_watchdog";
    case ESP_RST_DEEPSLEEP: return "deep_sleep";
    case ESP_RST_BROWNOUT:  return "brownout";
    case ESP_RST_SDIO:      return "sdio";
    default:                return "unknown";
  }
}

void health_init() {
  s_reason = reasonStr(esp_reset_reason());
  Preferences p;
  p.begin("roomsense", false);
  s_reboots = p.getUInt("reboots", 0) + 1;
  p.putUInt("reboots", s_reboots);
  p.end();
  Serial.printf("[health] boot #%lu, reset reason: %s\n", (unsigned long)s_reboots, s_reason);
}

uint32_t health_reboots() { return s_reboots; }
const char* health_reset_reason() { return s_reason; }
void health_count_reconnect() { s_reconnects++; }
uint32_t health_reconnects() { return s_reconnects; }

static float pdr(const SenderStats& s) {
  uint32_t total = s.rx + s.lost;
  return total ? (float)s.rx / total : 1.0f;
}

// firebase-schema.md v0.1 + room_id, modules, pdr (docs/DASHBOARD_CHANGES.md). Rest -> Serial.
void health_build_gateway(JsonDocument& d, uint32_t now) {
  d["kind"] = "gateway";
  d["room_id"] = ROOM_ID;          // dashboard maps modules/{...} to this room
  d["online"] = true;
  d["rssi"] = WiFi.RSSI();
  d["uptime_s"] = (uint32_t)(millis() / 1000);
  d["heap_free"] = ESP.getFreeHeap();
  d["last_seen"] = now;
  d["reboots"] = s_reboots;
  d["reconnects"] = s_reconnects;
  d["buffer_depth"] = (uint32_t)ring_depth();
  // pdr = camera packets received / expected (by seq: rx / (rx + lost)) since boot. null = no camera yet.
  SenderStats cs{};
  if (espnow_get_stats(PKT_CAM, 0, &cs)) d["pdr"] = serialized(String(pdr(cs), 4));
  else d["pdr"] = nullptr;
  const float np = camnode_pdr();                    // camera board UART packets (seq)
  if (!isnan(np)) d["node_pdr"] = serialized(String(np, 4)); else d["node_pdr"] = nullptr;
  health_build_modules(d["modules"].to<JsonObject>(), now);
}

// ---------------------------------------------------------------- module status
// devices/gw-1/health/modules/{name} = { state: ok|warn|fail|off, msg: Thai text, ...values }
// ok = working, warn = works but looks wrong, fail = not working, off = disabled in config.h
static JsonObject mod(JsonObject m, const char* name, const char* state, const char* msg) {
  JsonObject o = m[name].to<JsonObject>();
  o["state"] = state;
  o["msg"] = msg;
  return o;
}

static void doorBeam(JsonObject m, const char* name, char which, bool enabled) {
  if (!enabled) { mod(m, name, "off", "ปิดใช้งานใน config.h"); return; }
  const uint32_t blocked = door_blocked_for_ms(which);
  JsonObject o = blocked >= DOOR_STUCK_MS ? mod(m, name, "fail", "ค้าง: เจอวัตถุตลอด (ปรับระยะ/เช็กสาย/pull-up)")
                                          : mod(m, name, "ok", blocked ? "มีวัตถุบังอยู่" : "ปกติ");
  o["blocked"] = door_beam_blocked(which);
  o["blocked_s"] = blocked / 1000;
}

void health_build_modules(JsonObject m, uint32_t now) {
  const uint32_t ms = millis();
#if USE_REMOTE_NODE
  (void)ms;
  mod(m, "sensors", "ok", "เซนเซอร์อยู่บน node (ESP-NOW) ดู devices/node-A");
#else
  // ---- door beams + people counter
  if (USE_E18_A) doorBeam(m, "e18_a", 'A', USE_E18);   // A removed -> not reported at all
  doorBeam(m, "e18_b", 'B', USE_E18 && USE_E18_B);
  if (DOOR_COUNTING) {
    JsonObject o = mod(m, "counter", "ok", "นับคนเข้า/ออก");
    o["people"] = door_people(); o["enters"] = door_enters(); o["exits"] = door_exits();
  } else if (USE_E18_A) {
    mod(m, "counter", "off", "ต้องเปิด USE_E18 และ USE_E18_B");
  }   // B-only mode (A removed): no counter module; passes are in e18_b.passes
  if (!USE_E18_A && USE_E18 && USE_E18_B) {
    JsonObject b = m["e18_b"];
    b["passes"] = door_enters();
  }

  // ---- PIR
  {
    const uint32_t high = local_pir_high_for_ms();
    JsonObject o = high > 20UL * 60000UL ? mod(m, "pir", "warn", "HIGH ต่อเนื่องเกิน 20 นาที (ค้าง? ปรับ pot เวลา)")
                                         : mod(m, "pir", "ok", high ? "มีการเคลื่อนไหว" : "ไม่มีการเคลื่อนไหว");
    o["motion"] = high > 0;
    const uint32_t lm = local_last_motion_ms();
    if (lm) o["idle_s"] = (millis() - lm) / 1000; else o["idle_s"] = nullptr;   // since the last PIR HIGH
  }

  // ---- flame
  {
    const uint32_t low = local_flame_low_for_ms();
#if USE_FLAME
    JsonObject o = low > 60000UL ? mod(m, "flame", "warn", "ตรวจพบไฟต่อเนื่อง > 60 วิ (ไฟจริงหรือค้าง)")
                                 : mod(m, "flame", "ok", low ? "ตรวจพบไฟ!" : "ไม่พบไฟ");
#else
    JsonObject o = mod(m, "flame", "off", low > 60000UL ? "ปิดใช้งาน (ค่าดิบยังค้างที่ 'เจอไฟ')" : "ปิดใช้งานใน config.h");
#endif
    o["fire_raw"] = low > 0;
  }

  // ---- sound
  {
    const uint16_t raw = local_last_sound_raw(), dc = local_last_sound_dc();
    const uint8_t lvl = sampler_sound_level();
    JsonObject o = (dc <= 5 || dc >= 4090) ? mod(m, "sound", "warn", "ค่า AO ชนขอบ (สายหลุด? หรือหมุน pot)")
                 : lvl == 3 ? mod(m, "sound", "warn", "ดังมาก (ระดับ 3)")
                 : mod(m, "sound", "ok", lvl == 2 ? "ดัง (ระดับ 2)" : "ปกติ (ระดับ 1)");
    o["level"] = lvl; o["db"] = sampler_sound_db(); o["p2p"] = raw; o["dc"] = dc;
  }
#endif

  // ---- LDR
  {
    const uint16_t ldr = sensors_read_ldr();
    JsonObject o = (ldr <= 5 || ldr >= 4090) ? mod(m, "ldr", "warn", "ค่าชนขอบ 0/4095 (สายหลุด?)")
                                             : mod(m, "ldr", "ok", ldr > LDR_ON_THRESHOLD ? "ไฟเปิด" : "ไฟปิด");
    o["ldr"] = ldr; o["threshold"] = LDR_ON_THRESHOLD;
  }

  // ---- DHT (2026-12-07: DHT22 on the camera board, values via UART when USE_DHT 0)
#if !USE_DHT
  {
    const float t = sensors_temp_c(), h = sensors_humidity();
    JsonObject o = !camnode_online() ? mod(m, "dht11", "off", "DHT22 อยู่บอร์ดกล้อง: บอร์ดกล้อง offline")
                 : (isnan(t) || isnan(h)) ? mod(m, "dht11", "fail", "DHT22 บนบอร์ดกล้องอ่านไม่ได้")
                 : mod(m, "dht11", "ok", "DHT22 (บอร์ดกล้อง) ปกติ");
    if (!isnan(t)) o["temp_c"] = serialized(String(t, 1)); else o["temp_c"] = nullptr;
    if (!isnan(h)) o["humidity"] = (int)lroundf(h); else o["humidity"] = nullptr;
    o["type"] = 22;
  }
#else
  {
    const uint32_t ok = sensors_dht_ok_ms();
    JsonObject o = !ok ? mod(m, "dht11", "fail", "อ่านไม่ได้เลยตั้งแต่บูต (สาย/ขา/ตัวเสีย)")
                 : ms - ok > 60000UL ? mod(m, "dht11", "fail", "อ่านไม่ได้เกิน 60 วิ")
                 : mod(m, "dht11", "ok", "ปกติ");
    const float t = sensors_temp_c(), h = sensors_humidity();
    if (!isnan(t)) o["temp_c"] = serialized(String(t, 1)); else o["temp_c"] = nullptr;
    if (!isnan(h)) o["humidity"] = (int)lroundf(h); else o["humidity"] = nullptr;
    o["fails"] = sensors_dht_fails();
    o["type"] = sensors_dht_type();   // 22 / 11 (auto-detected)
  }
#endif

  // ---- light + fan relays (2026-12-06: no servo)
  {
    const uint32_t fail = actuator_last_fail_s();
    const bool failing = fail && now && now - fail < 600;
    JsonObject o = actuator_stop_latched() ? mod(m, "relay_light", "warn", "ตัดไฟด้วยปุ่ม G32 (พักอัตโนมัติ)")
                 : failing ? mod(m, "relay_light", "fail", "สั่ง relay แล้ว LDR ไม่เปลี่ยน (light_fail)")
                 : mod(m, "relay_light", "ok", SINGLE_RELAY ? (relay_light() ? "relay ไฟ + พัดลม ON (G25)" : "relay ไฟ + พัดลม OFF (G25)")
                                                            : (relay_light() ? "relay ไฟ ON" : "relay ไฟ OFF"));
    o["on"] = relay_light();
    o["switches"] = relay_switches();
    if (fail) o["last_fail"] = fail;
    o["override"] = actuator_override_active();
    o["paused_left_s"] = actuator_paused_left_s();
#if !SINGLE_RELAY
    JsonObject f = mod(m, "relay_fan", "ok", relay_fan() ? "relay พัดลม ON" : "relay พัดลม OFF");
    f["on"] = relay_fan();
#endif
  }

  // ---- buzzer (mute = hardware switch on the buzzer + line, not readable)
  {
    JsonObject o = mod(m, "buzzer", "ok", "พร้อม (สวิตช์ปิดเสียงเป็นฮาร์ดแวร์)");
    o["beeps"] = buzzer_beeps();
    o["volume"] = BUZZER_VOLUME_PCT;
    if (buzzer_last_beep_s()) o["last_beep"] = buzzer_last_beep_s();
  }

  // ---- cut-off button (G32, ZX-SWITCH01)
  {
    JsonObject o = actuator_stop_latched() ? mod(m, "button", "warn", "กดตัดไฟแล้ว: relay OFF + พักอัตโนมัติ (กดอีกครั้ง = กลับอัตโนมัติ)")
                                           : mod(m, "button", "ok", "ปุ่มตัดไฟ: ปกติ");
    o["pressed"] = digitalRead(STOP_BTN_PIN) == LOW;
    o["stop"] = actuator_stop_latched();
  }

  // ---- camera: YOLO count from the laptop (USB "CAM" line -> injected CamPacket)
  {
    SenderStats s;
    if (!espnow_get_stats(PKT_CAM, 0, &s)) {
      mod(m, "camera", "off", "YOLO บนโน้ตบุ๊กยังไม่ส่งจำนวนคนมา");
    } else {
      const uint32_t age = ms - s.last_rx_ms;
      JsonObject o = age > CAM_OFFLINE_MS ? mod(m, "camera", "fail", "YOLO เงียบเกิน 10 วิ (ใช้ AI บนบอร์ดกล้อง / PIR แทน)")
                                          : mod(m, "camera", "ok", "YOLO ส่งจำนวนคนอยู่");
      o["age_s"] = age / 1000; o["rx"] = s.rx; o["lost"] = s.lost;
    }
  }
  // ---- camera board (UART: on-board AI presence + DHT22)
  {
    CamNodeStats st; camnode_stats(&st);
    if (!st.ever) {
      JsonObject o = mod(m, "sensors", "off", "บอร์ดกล้องยังไม่ส่งข้อมูลทางสาย UART (G39)");
      o["bad"] = st.bad;
    } else {
      const uint32_t age = ms - st.last_rx_ms;
      JsonObject o = age > CAMNODE_OFFLINE_MS ? mod(m, "sensors", "fail", "บอร์ดกล้องเงียบเกิน 10 วิ")
                                              : mod(m, "sensors", "ok", camnode_presence() > 0 ? "AI บนบอร์ด: มีคน" : "AI บนบอร์ด: ไม่มีคน");
      o["age_s"] = age / 1000; o["rx"] = st.rx; o["lost"] = st.lost; o["bad"] = st.bad; o["resets"] = st.resets;
      const float p = camnode_pdr();
      if (!isnan(p)) o["pdr"] = serialized(String(p, 4));
    }
  }

  // ---- Wi-Fi
  {
    const int rssi = WiFi.RSSI();
    JsonObject o = rssi < -80 ? mod(m, "wifi", "warn", "สัญญาณอ่อน") : mod(m, "wifi", "ok", "ปกติ");
    o["rssi"] = rssi; o["channel"] = (int)WiFi.channel();
  }
}

bool health_build_node(JsonDocument& d, uint32_t now) {
#if !USE_REMOTE_NODE
  // 2026-12-07: devices/node-A = the camera board on the UART wire (AI presence + DHT22).
  // PIR / flame / sound / door stay on the gateway itself.
  {
    CamNodeStats st; camnode_stats(&st);
    const bool online = camnode_online();
    d["kind"] = "node";
    d["room_id"] = ROOM_ID;
    d["online"] = online;
    if (st.ever) d["last_seen"] = now - (millis() - st.last_rx_ms) / 1000; else d["last_seen"] = nullptr;
    d["rssi"] = nullptr;          // wired, no radio
    d["uptime_s"] = nullptr;
    d["heap_free"] = nullptr;
    d["link"] = "uart";
    const float p = camnode_pdr();
    if (!isnan(p)) d["pdr"] = serialized(String(p, 4)); else d["pdr"] = nullptr;
    d["rx"] = st.rx; d["lost"] = st.lost; d["bad"] = st.bad;
    return online;
  }
#endif
  SenderStats s;
  bool seen = espnow_get_stats(PKT_NODE, NODE_NUM_ID, &s);
  uint32_t age = seen ? millis() - s.last_rx_ms : UINT32_MAX;
  bool online = seen && age <= NODE_OFFLINE_MS;
  d["kind"] = "node";
  d["room_id"] = ROOM_ID;
  d["online"] = online;
  if (seen) { d["last_seen"] = now - age / 1000; d["rssi"] = s.rssi; }
  else      { d["last_seen"] = nullptr;          d["rssi"] = nullptr; }
  d["uptime_s"] = nullptr;    // not known by the gateway (not in NodePacket)
  d["heap_free"] = nullptr;
  return online;
}

void health_print_serial() {
  Serial.printf("[health] ch=%d rssi=%d heap=%lu buf=%u dropped=%lu auto=%s override=%s espnow_ovf=%lu\n",
                (int)WiFi.channel(), (int)WiFi.RSSI(), (unsigned long)ESP.getFreeHeap(),
                (unsigned)ring_depth(), (unsigned long)ring_dropped(),
                actuator_stop_latched() ? "OFF(stop)" : "on", actuator_override_active() ? "yes" : "no",
                (unsigned long)espnow_queue_overflows());
  SenderStats s;
  if (espnow_get_stats(PKT_NODE, NODE_NUM_ID, &s))
    Serial.printf("[health] node id=%u seq=%lu rx=%lu lost=%lu dup=%lu resets=%lu pdr=%.4f rssi=%d age=%lus\n",
                  s.id, (unsigned long)s.last_seq, (unsigned long)s.rx, (unsigned long)s.lost,
                  (unsigned long)s.dup, (unsigned long)s.resets, pdr(s), s.rssi,
                  (unsigned long)((millis() - s.last_rx_ms) / 1000));
  if (espnow_get_stats(PKT_CAM, 0, &s))
    Serial.printf("[health] cam  id=%u seq=%lu rx=%lu lost=%lu dup=%lu resets=%lu pdr=%.4f rssi=%d\n",
                  s.id, (unsigned long)s.last_seq, (unsigned long)s.rx, (unsigned long)s.lost,
                  (unsigned long)s.dup, (unsigned long)s.resets, pdr(s), s.rssi);
}
