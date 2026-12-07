// OV7670 live stream + always-on person detection. Board: ESP32 Dev Module, core esp32 2.0.17.
// cam_live copy of Cho's Arduino/OV7670Live (team files untouched). Added 2026-12-07:
//   * UART link to the gateway (board 1): Serial2 TX = GPIO17 -> gateway GPIO33, 115200, GND shared.
//     Every 2 s: "N,<node_id>,<seq>,<presence -1/0/1>,<conf 0..100>,<temp_c|nan>,<humidity|nan>*XX\n"
//     XX = hex XOR of every byte before '*'. presence = on-board PersonDetector (-1 = no result yet).
//   * DHT22 on GPIO4 (read every 2 s, at most once per packet).
//   * NO Wi-Fi / ESP-NOW: ~128 KB RAM is left after the frame buffer + TFLite arena; the Wi-Fi stack
//     does not fit (that is why the link is a wire).
// Core 1 (loop): streams frames over USB when the PC sends 's'.
// Core 1 (detectTask): continuously runs PersonDetector on the newest frame (~5 s each).
#include "esp_camera.h"
#include "esp_log.h"
#include "PersonDetector.h"
#include <DHT.h>
#include <driver/gpio.h>

#define LINK_TX_PIN   17      // -> gateway GPIO33 (G39 picked up ADC glitches)
#define LINK_BAUD     115200
#define NODE_ID       1
#define DHT_PIN       4
#define PACKET_MS     2000

static DHT dht(DHT_PIN, DHT22);
static uint32_t linkSeq = 0, lastPacketMs = 0;
static float lastTemp = NAN, lastHum = NAN;

PersonDetector detector(0.6f);
static uint8_t* detBuf = nullptr;            // frame copy owned by the detector task
static size_t detLen = 0;
static volatile bool detBusy = false;
static SemaphoreHandle_t detGo;
static volatile Detection lastDet = {0, 0, false, 0};
static volatile uint32_t detCount = 0;

void detectTask(void*) {
  for (;;) {
    xSemaphoreTake(detGo, portMAX_DELAY);
    Detection d = detector.detect(detBuf, detLen);
    lastDet.person = d.person; lastDet.noPerson = d.noPerson; lastDet.isPerson = d.isPerson; lastDet.ms = d.ms;
    detCount++;
    detBusy = false;
  }
}

void setup() {
  Serial.begin(921600);
  esp_log_level_set("*", ESP_LOG_NONE);
  // Allocate biggest blocks first, before the heap fragments: model arena (81KB), frame copy (38KB), then camera.
  bool ok = detector.begin();
  detBuf = (uint8_t*)malloc(160 * 120 * 2);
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
  Serial2.begin(LINK_BAUD, SERIAL_8N1, -1, LINK_TX_PIN);    // TX only
  PIN_INPUT_ENABLE(GPIO_PIN_MUX_REG[LINK_TX_PIN]);           // lets the firmware read back its own TX pad
  dht.begin();
  Serial.printf("\nINIT camera=%s detector=%s heap=%u detBuf=%s\n", err == ESP_OK ? "OK" : "FAIL", ok ? "OK" : "FAIL", ESP.getFreeHeap(), detBuf ? "OK" : "FAIL");
}

// One UART packet to the gateway (also reads the DHT22: ~5 ms, at most every PACKET_MS).
static void sendLinkPacket() {
  const float t = dht.readTemperature(), h = dht.readHumidity();
  lastTemp = (isnan(t) || t < -20 || t > 70) ? NAN : t;
  lastHum = (isnan(h) || h < 0 || h > 100) ? NAN : h;
  const int presence = detCount ? (lastDet.isPerson ? 1 : 0) : -1;
  const int conf = detCount ? (int)lroundf(lastDet.person * 100.0f) : 0;
  char ts[12], hs[12], body[80];
  if (isnan(lastTemp)) strcpy(ts, "nan"); else snprintf(ts, sizeof ts, "%.1f", lastTemp);
  if (isnan(lastHum)) strcpy(hs, "nan"); else snprintf(hs, sizeof hs, "%.1f", lastHum);
  const int n = snprintf(body, sizeof body, "N,%d,%lu,%d,%d,%s,%s", NODE_ID, (unsigned long)++linkSeq, presence, conf, ts, hs);
  uint8_t x = 0;
  for (int i = 0; i < n; i++) x ^= (uint8_t)body[i];
  Serial2.printf("%s*%02X\n", body, x);
  int lows = 0;                                   // pad readback of G17 while the line is being sent (wire check)
  for (int i = 0; i < 400; i++) { lows += !gpio_get_level((gpio_num_t)LINK_TX_PIN); delayMicroseconds(10); }
  Serial.printf("LINK %s*%02X G%d_lows=%d/400\n", body, x, LINK_TX_PIN, lows);   // viewers only parse FRAME/DET
}

void loop() {
  if (millis() - lastPacketMs >= PACKET_MS) { lastPacketMs = millis(); sendLinkPacket(); }
  int cmd = Serial.read();
  bool wantFrame = (cmd == 's');
  if (!wantFrame && detBusy) { delay(2); return; }

  camera_fb_t* fb = esp_camera_fb_get();
  if (!fb) { delay(10); return; }

  if (!detBusy && detBuf && fb->len <= 160 * 120 * 2) {   // hand newest frame to the detector
    memcpy(detBuf, fb->buf, fb->len); detLen = fb->len;
    detBusy = true; xSemaphoreGive(detGo);
  }
  if (wantFrame) {
    Serial.printf("FRAME %u %u %u\n", fb->len, fb->width, fb->height);
    Serial.write(fb->buf, fb->len);
    Serial.printf("\nDET %.3f %.3f %d %u %u\n", lastDet.person, lastDet.noPerson, lastDet.isPerson ? 1 : 0, lastDet.ms, detCount);
  }
  esp_camera_fb_return(fb);
}
