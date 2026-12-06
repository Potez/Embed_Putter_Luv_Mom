// RoomSense b_test — E18_B (ด้านใน, G36) แบบกริ่งประตูเซเว่น
//   - B เริ่มถูกบัง -> buzzer ดัง 1 วิ ครั้งเดียว (ยืนบังนานแค่ไหนก็ไม่ดังซ้ำ)
//   - ต้องว่างติดกัน >= REARM_MS ก่อน ถึงจะดังได้อีกครั้ง
//   - ปุ่ม G13 หรือพิมพ์ m = เปิด/ปิดเสียง
//   - พิมพ์ค่า B ทุก 200 ms และทันทีที่เปลี่ยน
// E18 เป็น active-low: 0 = ถูกบัง, 1 = ว่าง
#include <Arduino.h>

constexpr int PIN_E18_B   = 36;   // input-only: ต้องมี 10k pull-up จาก G36 ไป 3V3
constexpr int PIN_BUZZER  = 14;
constexpr int PIN_MUTE    = 32;   // 2026-12-06: ปุ่ม ZX-SWITCH01 ย้ายมา G32 (G13 = relay ไฟ), INPUT_PULLUP, กด = 0
constexpr int VOLUME_PCT  = 50;   // ความดัง (duty ของสัญญาณ 2 kHz)
constexpr uint32_t TONE_HZ     = 2000;  // ดังได้ทั้ง active buzzer (ตัด-ต่อเร็ว) และ passive buzzer (เป็นเสียง 2 kHz)
constexpr uint32_t BEEP_MS     = 1000;  // ดัง 1 วิ
constexpr uint32_t BLOCK_MS    = 30;    // ต้องบังต่อเนื่องเท่านี้ถึงนับว่าบังจริง (กันสัญญาณกระตุก)
constexpr uint32_t REARM_MS    = 500;   // ต้องว่างต่อเนื่องเท่านี้ ถึงพร้อมดังครั้งใหม่
constexpr uint32_t PRINT_MS    = 200;
constexpr uint32_t DEBOUNCE_MS = 50;

static bool muted = false;
static bool beeping = false;
static uint32_t beepStart = 0, beeps = 0;

static void buzzer(bool on) {
  const uint32_t duty = on ? (uint32_t)VOLUME_PCT * 255 / 100 : 0;
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcWrite(PIN_BUZZER, duty);
#else
  ledcWrite(0, duty);
#endif
}

static void toggleMute(const char* by) {
  muted = !muted;
  if (muted && beeping) { buzzer(false); beeping = false; }
  Serial.printf(">>> เสียง %s (%s)\n", muted ? "ปิด 🔇" : "เปิด 🔔", by);
}

void setup() {
  digitalWrite(13, LOW); pinMode(13, OUTPUT);   // 2026-12-06: G13 = relay light, G25 = relay fan -> keep OFF
  digitalWrite(25, LOW); pinMode(25, OUTPUT);
  Serial.begin(115200);
  delay(300);
  pinMode(PIN_E18_B, INPUT);
  pinMode(PIN_MUTE, INPUT_PULLUP);
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcAttach(PIN_BUZZER, TONE_HZ, 8);
#else
  ledcSetup(0, TONE_HZ, 8);
  ledcAttachPin(PIN_BUZZER, 0);
#endif
  buzzer(false);
  Serial.printf("\n===== b_test (กริ่งเซเว่น): B ถูกบัง -> ดัง %lu วิ ครั้งเดียว, เสียง %d%% | ปุ่ม G13 หรือ m = เปิด/ปิดเสียง =====\n",
                (unsigned long)(BEEP_MS / 1000), VOLUME_PCT);
}

void loop() {
  const uint32_t now = millis();

  // ---- ปุ่มเปิด/ปิดเสียง
  static bool btnArmed = true;
  static uint32_t btnLowSince = 0;
  if (digitalRead(PIN_MUTE) == LOW) {
    if (!btnLowSince) btnLowSince = now;
    if (btnArmed && now - btnLowSince >= DEBOUNCE_MS) { btnArmed = false; toggleMute("ปุ่ม G13"); }
  } else {
    btnLowSince = 0;
    btnArmed = true;
  }
  while (Serial.available()) if (Serial.read() == 'm') toggleMute("คีย์ m");

  // ---- B: ดังครั้งเดียวตอนเริ่มถูกบัง
  const int b = digitalRead(PIN_E18_B);
  static bool armed = false;          // เริ่มที่ false: ถ้าบูตมาแล้วถูกบังอยู่ ไม่ดัง ต้องว่างก่อน
  static uint32_t blockedSince = 0, clearSince = 0;
  if (b == 0) {
    clearSince = 0;
    if (!blockedSince) blockedSince = now;
    if (armed && now - blockedSince >= BLOCK_MS) {
      armed = false;
      beeps++;
      if (!muted) { buzzer(true); beeping = true; beepStart = now; }
      Serial.printf(">>> มีคนผ่าน #%lu -> %s\n", (unsigned long)beeps, muted ? "ไม่ดัง (ปิดเสียงอยู่)" : "ดัง 1 วิ 🔔");
    }
  } else {
    blockedSince = 0;
    if (!clearSince) clearSince = now;
    if (!armed && now - clearSince >= REARM_MS) armed = true;
  }

  // ---- ปิดเสียงเมื่อครบ 1 วิ (ไม่ขึ้นกับว่ายังยืนบังอยู่ไหม)
  if (beeping && now - beepStart >= BEEP_MS) { buzzer(false); beeping = false; }

  // ---- พิมพ์ค่า
  static int prev = -1;
  static uint32_t lastPrint = 0;
  if (b != prev || now - lastPrint >= PRINT_MS) {
    Serial.printf("B(G36)=%d %-6s | เสียง=%-4s | buzzer=%s | %s%s\n", b, b ? "ว่าง" : "■ บัง", muted ? "ปิด" : "เปิด",
                  beeping ? "ดัง" : "เงียบ", armed ? "พร้อม" : "รอว่าง", (prev >= 0 && b != prev) ? "   <- เปลี่ยน" : "");
    prev = b;
    lastPrint = now;
  }
  delay(5);
}
