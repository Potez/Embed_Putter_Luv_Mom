// RoomSense buzzer_test — วนลอง 4 แบบ แบบละ 1.5 วิ (เงียบคั่น 1 วิ) ฟังว่าดังตอนไหน
//   1 HIGH ค้าง     -> ดัง = active buzzer (HIGH = ดัง)
//   2 LOW ค้าง      -> ดัง = โมดูล low-level trigger (LOW = ดัง)
//   3 tone 2000 Hz  -> ดัง (แต่ 1 ไม่ดัง) = passive buzzer
//   4 tone 1000 Hz  -> เทียบเสียง
#include <Arduino.h>

constexpr int PIN_BUZZER = 14;

static void quiet() {
  noTone(PIN_BUZZER);
  pinMode(PIN_BUZZER, INPUT);   // ปล่อยขาลอย = ไม่สั่งทั้ง HIGH และ LOW ระหว่างช่วงเงียบ
}

static void step(int n, const char* what) {
  Serial.printf(">>> แบบที่ %d: %s\n", n, what);
}

void setup() {
  Serial.begin(115200);
  delay(300);
  quiet();
  Serial.println("\n===== buzzer_test G14: ฟังว่าดังตอนแบบที่เท่าไหร่ =====");
}

void loop() {
  step(1, "HIGH ค้าง (active buzzer)");
  pinMode(PIN_BUZZER, OUTPUT); digitalWrite(PIN_BUZZER, HIGH); delay(1500);
  quiet(); Serial.println("    (เงียบ)"); delay(1000);

  step(2, "LOW ค้าง (โมดูลที่ดังตอน LOW)");
  pinMode(PIN_BUZZER, OUTPUT); digitalWrite(PIN_BUZZER, LOW); delay(1500);
  quiet(); Serial.println("    (เงียบ)"); delay(1000);

  step(3, "tone 2000 Hz (passive buzzer)");
  tone(PIN_BUZZER, 2000); delay(1500);
  quiet(); Serial.println("    (เงียบ)"); delay(1000);

  step(4, "tone 1000 Hz (passive buzzer)");
  tone(PIN_BUZZER, 1000); delay(1500);
  quiet(); Serial.println("    (เงียบ) --- วนรอบใหม่ ---\n"); delay(2000);
}
