// RoomSense cam_node — OV7670 camera + on-board person detection, result sent to the gateway.
//
// Base: Cho's OV7670Live.ino (camera setup, detector task and USB streaming kept as they were), plus:
//   camTxTask: every CAM_TX_MS sends a CamPacket (firmware/shared/packets.h) to the gateway over ESP-NOW
//              person_count = 1 (person) / 0 (nobody) / -1 (no check finished yet), ai_conf = person score
//              ACK wait 300 ms, up to 3 retries with the same seq (PROTOCOL.md §3)
//   Wi-Fi: never joins a network. It scans for WIFI_SSID (secrets.h) only to learn its channel,
//          because ESP-NOW must run on the gateway's channel. Re-scans when ACKs stop.
// USB protocol for tools/camera_viewer/live.py is unchanged ('s' -> FRAME ... / DET ...). The tx task
// prints nothing, so it can never corrupt a frame on the serial line; send 'i' for tx statistics.
#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include "esp_camera.h"
#include "esp_log.h"
#include <esp_heap_caps.h>
#include "PersonDetector.h"
#include "packets.h"
#include "secrets.h"

// ---------------------------------------------------------------- config
static const uint8_t GATEWAY_MAC[6] = {0x08, 0xB6, 0x1F, 0x37, 0xB4, 0x94};   // gw-1 (boot banner)
constexpr uint8_t  CAM_ID          = 1;      // cam-A
constexpr uint8_t  FALLBACK_CH     = 6;      // used if the hotspot is not found by the scan
constexpr uint32_t CAM_TX_MS       = 500;    // gateway treats a count older than 2 s as missing
constexpr uint32_t RESCAN_AFTER_MS = 15000;  // no ACK this long -> scan for the hotspot channel again
// Memory: Wi-Fi/ESP-NOW add ~22 KB of static RAM, so the 38 KB frame copy of OV7670Live no longer
// fits next to the camera buffer. Instead the frame is shrunk to the model's 96x96 grayscale input
// (detector.prepare, a few ms) and the camera buffer is returned at once; inference runs in the task.

// ---------------------------------------------------------------- detector (from OV7670Live.ino)
PersonDetector detector(0.6f);
static volatile bool detBusy = false;        // inference running on the prepared 96x96 image
static uint32_t s_fbOk = 0, s_fbNull = 0, s_fbLen = 0, s_prepOk = 0;
static SemaphoreHandle_t detGo;
static volatile Detection lastDet = {0, 0, false, 0};
static volatile uint32_t detCount = 0;

void detectTask(void*) {
  for (;;) {
    xSemaphoreTake(detGo, portMAX_DELAY);
    Detection d = detector.infer();
    lastDet.person = d.person; lastDet.noPerson = d.noPerson; lastDet.isPerson = d.isPerson; lastDet.ms = d.ms;
    detCount++;
    detBusy = false;
  }
}

// ---------------------------------------------------------------- ESP-NOW sender
static TaskHandle_t s_txTask = nullptr;
static volatile uint32_t s_waitSeq = 0;
static volatile uint32_t s_sent = 0, s_ok = 0, s_fail = 0, s_retries = 0, s_lastAckMs = 0;
static volatile uint8_t s_channel = 0;
static volatile bool s_foundHotspot = false;

static void onRecv(const uint8_t* mac, const uint8_t* data, int len) {   // arduino-esp32 2.x signature
  if (len != sizeof(AckPacket) || data[0] != PKT_ACK) return;
  AckPacket a; memcpy(&a, data, sizeof a);
  if (a.src_type == PKT_CAM && a.src_id == CAM_ID && a.seq == s_waitSeq && s_txTask) xTaskNotifyGive(s_txTask);
}

static uint8_t findChannel() {
  const int n = WiFi.scanNetworks(false, true);
  uint8_t ch = 0;
  for (int i = 0; i < n; i++) if (WiFi.SSID(i) == WIFI_SSID) { ch = WiFi.channel(i); break; }
  WiFi.scanDelete();
  s_foundHotspot = ch != 0;
  return ch ? ch : FALLBACK_CH;
}

static void setChannel(uint8_t ch) {
  esp_wifi_set_promiscuous(true);
  esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
  esp_wifi_set_promiscuous(false);
  s_channel = ch;
}

static bool sendReliable(const CamPacket& p) {
  s_sent = s_sent + 1;
  s_waitSeq = p.seq;
  for (int attempt = 0; attempt <= ESPNOW_MAX_RETRIES; attempt++) {
    ulTaskNotifyTake(pdTRUE, 0);                 // clear stale notifications
    esp_now_send(GATEWAY_MAC, (const uint8_t*)&p, sizeof p);
    if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(ESPNOW_ACK_TIMEOUT_MS))) {
      s_ok = s_ok + 1; s_retries = s_retries + attempt; s_lastAckMs = millis();
      return true;
    }
  }
  s_fail = s_fail + 1;
  return false;
}

void camTxTask(void*) {
  s_txTask = xTaskGetCurrentTaskHandle();
  uint32_t seq = 0;
  TickType_t last = xTaskGetTickCount();
  for (;;) {
    vTaskDelayUntil(&last, pdMS_TO_TICKS(CAM_TX_MS));
    CamPacket p{};
    p.packet_type = PKT_CAM;
    p.cam_id = CAM_ID;
    p.seq = ++seq;
    p.ts = 0;                                    // not on Wi-Fi -> no NTP (allowed by PROTOCOL.md)
    if (detCount == 0) {
      p.person_count = -1;                       // no finished check yet: "no data", never fake a 0
      p.ai_conf = 0;
    } else {
      p.person_count = lastDet.isPerson ? 1 : 0;
      p.ai_conf = (uint8_t)constrain((int)lroundf(lastDet.person * 100.0f), 0, 100);
    }
    sendReliable(p);
    // gateway silent (moved channel / not powered): look for the hotspot channel again
    const uint32_t ref = s_lastAckMs ? s_lastAckMs : 0;
    if (millis() - ref > RESCAN_AFTER_MS && millis() > RESCAN_AFTER_MS) {
      setChannel(findChannel());
      s_lastAckMs = millis();                    // wait another period before the next scan
    }
  }
}

static bool espnowStart() {
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);                          // modem sleep makes ESP-NOW miss ACKs
  WiFi.disconnect();
  setChannel(findChannel());
  if (esp_now_init() != ESP_OK) return false;
  esp_now_register_recv_cb(onRecv);
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, GATEWAY_MAC, 6);
  peer.channel = 0;                              // = current channel
  peer.ifidx = WIFI_IF_STA;
  peer.encrypt = false;
  return esp_now_add_peer(&peer) == ESP_OK;
}

// ---------------------------------------------------------------- setup / loop
void setup() {
  Serial.begin(921600);
  esp_log_level_set("*", ESP_LOG_NONE);
  // Allocate biggest blocks first, before the heap fragments: model arena (81KB), frame copy (38KB), then camera.
  bool ok = detector.begin();
  // Order: model arena -> camera (no 38 KB frame copy any more). A 38 KB placeholder before the camera
  // made esp_camera_init fail once Wi-Fi/ESP-NOW were linked in (2026-12-06 test).
  camera_config_t c = {};
  c.pin_pwdn = -1; c.pin_reset = 14; c.pin_xclk = 32;
  c.pin_sccb_sda = 21; c.pin_sccb_scl = 22;
  c.pin_d0 = 36; c.pin_d1 = 39; c.pin_d2 = 18; c.pin_d3 = 19;
  c.pin_d4 = 23; c.pin_d5 = 25; c.pin_d6 = 26; c.pin_d7 = 27;
  c.pin_vsync = 34; c.pin_href = 35; c.pin_pclk = 33;
  c.xclk_freq_hz = 20000000;
  c.ledc_timer = LEDC_TIMER_0; c.ledc_channel = LEDC_CHANNEL_0;
  c.pixel_format = PIXFORMAT_RGB565; c.frame_size = FRAMESIZE_QQVGA;
  c.fb_count = 1; c.fb_location = CAMERA_FB_IN_DRAM; c.grab_mode = CAMERA_GRAB_LATEST;
  esp_err_t err = esp_camera_init(&c);
  detGo = xSemaphoreCreateBinary();
  xTaskCreatePinnedToCore(detectTask, "detect", 8192, nullptr, 1, nullptr, 1);  // core 1, same priority as loop(): they time-slice, camera driver keeps core 0
  Serial.printf("\nINIT camera=%s detector=%s heap=%u detBuf=OK\n", err == ESP_OK ? "OK" : "FAIL", ok ? "OK" : "FAIL", ESP.getFreeHeap());
  if (err != ESP_OK) Serial.printf("MEM camera err=0x%x largest_free=%u\n", (unsigned)err,
                                   (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));

  // Wi-Fi radio only after the camera + model have their memory
#ifndef NO_ESPNOW
  const bool now_ok = espnowStart();
#else
  const bool now_ok = false;
#endif
  Serial.printf("ESPNOW %s ch=%u (%s) gateway=%02X:%02X:%02X:%02X:%02X:%02X cam_id=%u heap=%u\n",
                now_ok ? "OK" : "FAIL", s_channel, s_foundHotspot ? "hotspot found" : "hotspot NOT found, fallback",
                GATEWAY_MAC[0], GATEWAY_MAC[1], GATEWAY_MAC[2], GATEWAY_MAC[3], GATEWAY_MAC[4], GATEWAY_MAC[5],
                CAM_ID, ESP.getFreeHeap());
  if (now_ok) xTaskCreatePinnedToCore(camTxTask, "camtx", 4096, nullptr, 1, nullptr, 0);
}

void loop() {
  int cmd = Serial.read();
  if (cmd == 'i') {                              // tx statistics (only on request: keeps the stream clean)
    Serial.printf("\nTX sent=%u ack=%u fail=%u retries=%u ch=%u last_ack=%ums ago det=%u person=%.2f is=%d "
                  "fb_ok=%u fb_null=%u fb_len=%u prep=%u busy=%d\n",
                  s_sent, s_ok, s_fail, s_retries, s_channel, s_lastAckMs ? millis() - s_lastAckMs : 0,
                  detCount, lastDet.person, lastDet.isPerson ? 1 : 0, s_fbOk, s_fbNull, s_fbLen, s_prepOk, detBusy);
    return;
  }
  bool wantFrame = (cmd == 's');
  if (!wantFrame && detBusy) { delay(2); return; }

  camera_fb_t* fb = esp_camera_fb_get();
  if (!fb) { s_fbNull++; delay(10); return; }
  s_fbOk++; s_fbLen = fb->len;

  if (!detBusy && detector.prepare(fb->buf, fb->len)) {    // newest frame -> 96x96, then infer in the task
    s_prepOk++;
    detBusy = true; xSemaphoreGive(detGo);
  }
  if (wantFrame) {
    Serial.printf("FRAME %u %u %u\n", fb->len, fb->width, fb->height);
    Serial.write(fb->buf, fb->len);
    Serial.printf("\nDET %.3f %.3f %d %u %u\n", lastDet.person, lastDet.noPerson, lastDet.isPerson ? 1 : 0, lastDet.ms, detCount);
  }
  esp_camera_fb_return(fb);
}
