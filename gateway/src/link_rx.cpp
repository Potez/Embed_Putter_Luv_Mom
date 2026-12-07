#include "link_rx.h"
#include "config.h"
#include "espnow_rx.h"
#include <esp_task_wdt.h>
#include <driver/gpio.h>
#include <math.h>

// ---------------------------------------------------------------- camera board state (guarded)
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static CamNodeStats s_st{};
static int8_t  s_presence = -1;
static uint8_t s_conf = 0;
static float   s_temp = NAN, s_hum = NAN;

static volatile uint32_t s_camLines = 0, s_camBad = 0;
static uint32_t s_camSeq = 0;               // used when the laptop does not send a seq
static volatile uint32_t s_uartBytes = 0;    // raw bytes seen on the camera-board UART (wiring check)

void link_init() {
  Serial2.setRxBufferSize(512);
  Serial2.begin(LINK_BAUD, SERIAL_8N1, LINK_RX_PIN, -1);   // RX only
  Serial.printf("[link] camera board UART RX on G%d @ %d · laptop YOLO on USB (\"CAM <n> <conf>\")\n",
                LINK_RX_PIN, LINK_BAUD);
}

// ---------------------------------------------------------------- parsers
static bool parseFloat(const char* s, float* out) {        // "nan" / "-" / "" -> NAN (valid)
  if (!s || !*s || (*s == '-' && !s[1]) || !strcasecmp(s, "nan")) { *out = NAN; return true; }
  char* end = nullptr;
  const float v = strtof(s, &end);
  if (end == s) return false;
  *out = v;
  return true;
}

// "CAM <count> <conf> [seq]" — conf as 0..1 or 0..100
static void handleCam(char* line) {
  char* save = nullptr;
  strtok_r(line, " \t", &save);                               // "CAM"
  const char* a = strtok_r(nullptr, " \t", &save);
  const char* b = strtok_r(nullptr, " \t", &save);
  const char* c = strtok_r(nullptr, " \t", &save);
  if (!a) { s_camBad = s_camBad + 1; return; }
  char* end = nullptr;
  const long n = strtol(a, &end, 10);
  if (end == a || n < -1 || n > 100) { s_camBad = s_camBad + 1; return; }
  float conf = 0;
  if (b && !parseFloat(b, &conf)) { s_camBad = s_camBad + 1; return; }
  if (isnan(conf)) conf = 0;
  if (conf <= 1.0f) conf *= 100.0f;
  const uint32_t seq = c ? (uint32_t)strtoul(c, nullptr, 10) : ++s_camSeq;
  espnow_inject_cam((int8_t)n, (uint8_t)constrain((int)lroundf(conf), 0, 100), seq);
  s_camLines = s_camLines + 1;
}

// "N,<id>,<seq>,<presence>,<conf>,<temp>,<hum>*XX"
static void handleNode(char* line) {
  char* star = strrchr(line, '*');
  if (!star || strlen(star) < 3) { portENTER_CRITICAL(&s_mux); s_st.bad++; portEXIT_CRITICAL(&s_mux); return; }
  uint8_t x = 0;
  for (char* p = line; p < star; p++) x ^= (uint8_t)*p;
  if (strtoul(star + 1, nullptr, 16) != x) {
    portENTER_CRITICAL(&s_mux); s_st.bad++; portEXIT_CRITICAL(&s_mux);
    return;
  }
  *star = 0;
  char* f[8] = {};
  int n = 0;
  char* save = nullptr;
  for (char* t = strtok_r(line, ",", &save); t && n < 8; t = strtok_r(nullptr, ",", &save)) f[n++] = t;
  float temp = NAN, hum = NAN;
  if (n != 7 || strcmp(f[0], "N") || atoi(f[1]) != CAMNODE_ID || !parseFloat(f[5], &temp) || !parseFloat(f[6], &hum)) {
    portENTER_CRITICAL(&s_mux); s_st.bad++; portEXIT_CRITICAL(&s_mux);
    return;
  }
  const uint32_t seq = strtoul(f[2], nullptr, 10);
  const int pres = atoi(f[3]);
  const int conf = atoi(f[4]);
  const uint32_t now = millis();

  portENTER_CRITICAL(&s_mux);
  bool fresh = true;
  if (!s_st.ever || s_st.rx == 0) { s_st.ever = true; s_st.rx = 1; }
  else if (seq == s_st.last_seq) { s_st.dup++; fresh = false; }
  else if (seq > s_st.last_seq) { s_st.lost += seq - s_st.last_seq - 1; s_st.rx++; }
  else { s_st.resets++; s_st.rx++; }                          // seq restarted: camera board rebooted
  if (fresh) {
    s_st.last_seq = seq;
    s_st.last_rx_ms = now;
    s_presence = pres < 0 ? -1 : pres > 0 ? 1 : 0;
    s_conf = (uint8_t)constrain(conf, 0, 100);
    s_temp = temp; s_hum = hum;
  }
  portEXIT_CRITICAL(&s_mux);
}

// Line assembler per port (no String, no heap)
struct LineBuf { char b[112]; uint8_t n = 0; bool overflow = false; };

static void feed(LineBuf& lb, int c, void (*onLine)(char*)) {
  if (c == '\r') return;
  if (c == '\n') {
    if (!lb.overflow && lb.n) { lb.b[lb.n] = 0; onLine(lb.b); }
    lb.n = 0; lb.overflow = false;
    return;
  }
  if (lb.n < sizeof(lb.b) - 1) lb.b[lb.n++] = (char)c;
  else lb.overflow = true;
}

static void onUsbLine(char* l) {
  if (!strncmp(l, "CAM ", 4) || !strcmp(l, "CAM")) handleCam(l);   // anything else from USB is ignored
}
static void onUartLine(char* l) {
  if (l[0] == 'N' && l[1] == ',') handleNode(l);
  else { portENTER_CRITICAL(&s_mux); s_st.bad++; portEXIT_CRITICAL(&s_mux); }
}

void linkTask(void*) {
  esp_task_wdt_add(nullptr);
  static LineBuf usb, uart;
  uint32_t lastLog = 0;
  for (;;) {
    esp_task_wdt_reset();
    while (Serial.available()) feed(usb, Serial.read(), onUsbLine);
    while (Serial2.available()) {
      const int c = Serial2.read();
      static uint8_t dump[48]; static uint8_t dn = 0; static bool dumped = false;   // wiring check: first 48 bytes
      if (!dumped && s_uartBytes >= 64) {
        if (dn < sizeof dump) dump[dn++] = (uint8_t)c;
        if (dn == sizeof dump) {
          dumped = true;
          Serial.print("[link] raw: ");
          for (uint8_t i = 0; i < dn; i++) Serial.printf("%02X ", dump[i]);
          Serial.print(" | ");
          for (uint8_t i = 0; i < dn; i++) Serial.print(dump[i] >= 32 && dump[i] < 127 ? (char)dump[i] : '.');
          Serial.println();
        }
      }
      s_uartBytes = s_uartBytes + 1;
      feed(uart, c, onUartLine);
    }
    const uint32_t now = millis();
    if (now - lastLog >= 10000) {
      lastLog = now;
      CamNodeStats st; camnode_stats(&st);
      // wiring check: pull G33 DOWN for 10 ms. Wired to an idle TX pin -> still HIGH; open wire -> LOW.
      gpio_pullup_dis((gpio_num_t)LINK_RX_PIN);
      gpio_pulldown_en((gpio_num_t)LINK_RX_PIN);
      delayMicroseconds(200);
      int high = 0;
      for (int i = 0; i < 200; i++) { high += gpio_get_level((gpio_num_t)LINK_RX_PIN); delayMicroseconds(50); }
      gpio_pulldown_dis((gpio_num_t)LINK_RX_PIN);
      gpio_pullup_en((gpio_num_t)LINK_RX_PIN);
      Serial.printf("[link] G%d with pull-DOWN: HIGH %d%% (wire to camera G17 = ~100%%, open wire = 0%%)\n",
                    LINK_RX_PIN, high / 2);
      Serial.printf("[link] yolo lines=%lu bad=%lu | camboard %s bytes=%lu rx=%lu lost=%lu bad=%lu presence=%d temp=%.1f hum=%.0f\n",
                    (unsigned long)s_camLines, (unsigned long)s_camBad, camnode_online() ? "ONLINE" : "offline", (unsigned long)s_uartBytes,
                    (unsigned long)st.rx, (unsigned long)st.lost, (unsigned long)st.bad, camnode_presence(),
                    camnode_temp_c(), camnode_humidity());
    }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

// ---------------------------------------------------------------- getters
bool camnode_online() {
  portENTER_CRITICAL(&s_mux);
  const bool on = s_st.ever && millis() - s_st.last_rx_ms <= CAMNODE_OFFLINE_MS;
  portEXIT_CRITICAL(&s_mux);
  return on;
}
int8_t camnode_presence() {
  if (!camnode_online()) return -1;
  portENTER_CRITICAL(&s_mux); const int8_t v = s_presence; portEXIT_CRITICAL(&s_mux);
  return v;
}
uint8_t camnode_conf() { portENTER_CRITICAL(&s_mux); const uint8_t v = s_conf; portEXIT_CRITICAL(&s_mux); return v; }
float camnode_temp_c() {
  if (!camnode_online()) return NAN;
  portENTER_CRITICAL(&s_mux); const float v = s_temp; portEXIT_CRITICAL(&s_mux);
  return v;
}
float camnode_humidity() {
  if (!camnode_online()) return NAN;
  portENTER_CRITICAL(&s_mux); const float v = s_hum; portEXIT_CRITICAL(&s_mux);
  return v;
}
void camnode_stats(CamNodeStats* out) { portENTER_CRITICAL(&s_mux); *out = s_st; portEXIT_CRITICAL(&s_mux); }
float camnode_pdr() {
  CamNodeStats st; camnode_stats(&st);
  const uint32_t total = st.rx + st.lost;
  return total ? (float)st.rx / total : NAN;
}
uint32_t link_cam_lines() { return s_camLines; }
uint32_t link_cam_bad() { return s_camBad; }
