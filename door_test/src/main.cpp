// RoomSense door_test — ทดสอบเซนเซอร์ประตู E18 สองตัว (ไม่นับคน)
//
// กติกา:
//   - ตัวไหนถูกบัง "ก่อน" -> buzzer ดังเบาๆ 0.3 วิ 1 ที และพิมพ์ว่า A (นอก) หรือ B (ใน) มาก่อน
//   - ระหว่างที่คนกำลังเดินผ่าน อีกตัวที่โดนตามมา "ไม่ทำงาน" (ไม่ดัง ไม่นับ)
//   - รอบใหม่เริ่มได้เมื่อทั้งสองตัวว่างติดกันอย่างน้อย CLEAR_MS
//   - ตัวที่ถูกบังค้างนานเกิน STUCK_MS ถือว่า "ค้าง" แล้วไม่สนใจตัวนั้น จนกว่าจะกลับมาว่าง
//
// คำสั่งทาง Serial (115200): b = ทดสอบเสียง, + / - = เสียงดังขึ้น/เบาลง, s = ดูสถานะ
#include <Arduino.h>

// ---------------------------------------------------------------- ขา (ตรงกับ gateway/src/config.h)
constexpr int PIN_E18_A  = 39;  // ด้านนอก (SN, 2026-12-06), active-low, input-only: 10k pull-up ภายนอก
constexpr int PIN_E18_B  = 36;  // ด้านใน, active-low, input-only: ต้องมี 10k pull-up ไป 3V3 ภายนอก
constexpr int PIN_BUZZER = 14;  // active buzzer, HIGH = ดัง

// ---------------------------------------------------------------- ค่าที่ปรับได้
constexpr uint32_t BEEP_MS     = 300;   // ความยาวเสียง 0.3 วิ
constexpr uint32_t DEBOUNCE_MS = 20;    // ต้องอ่านค่าเดิมติดกันเท่านี้ถึงจะเชื่อ (กันสัญญาณกระตุก)
constexpr uint32_t CLEAR_MS    = 700;   // ทั้งสองตัวต้องว่างติดกันเท่านี้ ถึงเริ่มรอบใหม่
constexpr uint32_t STUCK_MS    = 3000;  // ถูกบังค้างเกินนี้ = ค้าง (ไม่สนใจจนกว่าจะว่าง)
// ความดัง: active buzzer ปรับเสียงตรงๆ ไม่ได้ เลยใช้ PWM ความถี่สูงลดแรงดันเฉลี่ย
// 100 = ดังเต็มที่, ค่าน้อย = เบาลง (ถ้าต่ำเกินอาจไม่ดังเลย ลองปรับด้วย + / -)
constexpr uint32_t BUZZER_PWM_HZ = 20000;
int buzzerDuty = 100;                   // % เริ่มต้น (ทดสอบเต็มที่ก่อน แล้วค่อยลดด้วย -)

// ---------------------------------------------------------------- buzzer (non-blocking)
static bool rawMode = true;             // r = เปิด/ปิดค่าสด A/B (เปิดตั้งแต่บูต ใช้ระบุตัว + จูนระยะ)
static uint32_t beepOffAt = 0;
static bool beeping = false;

static void buzzerRaw(int pct) {
  const uint32_t duty = (uint32_t)constrain(pct, 0, 100) * 255 / 100;
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcWrite(PIN_BUZZER, duty);
#else
  ledcWrite(0, duty);
#endif
}

static void buzzerInit() {
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcAttach(PIN_BUZZER, BUZZER_PWM_HZ, 8);
#else
  ledcSetup(0, BUZZER_PWM_HZ, 8);
  ledcAttachPin(PIN_BUZZER, 0);
#endif
  buzzerRaw(0);
}

static void beep() {
  buzzerRaw(buzzerDuty);
  beeping = true;
  beepOffAt = millis() + BEEP_MS;
}

static void buzzerLoop() {
  if (beeping && (int32_t)(millis() - beepOffAt) >= 0) { buzzerRaw(0); beeping = false; }
}

// ---------------------------------------------------------------- เซนเซอร์ + debounce + ค้าง
struct Beam {
  const char* name;
  int pin;
  bool blocked = false;       // ค่าที่ผ่าน debounce แล้ว
  bool rawPrev = false;
  uint32_t rawSince = 0;
  uint32_t blockedSince = 0;
  bool stuck = false;

  // คืนค่า true ถ้าเพิ่ง "เริ่มถูกบัง" (ขอบขาขึ้น) และไม่ได้ค้าง
  bool update(uint32_t now) {
    const bool raw = digitalRead(pin) == LOW;
    if (raw != rawPrev) { rawPrev = raw; rawSince = now; }
    bool edge = false;
    if (raw != blocked && now - rawSince >= DEBOUNCE_MS) {
      blocked = raw;
      if (blocked) { blockedSince = now; edge = !stuck; }
      else if (stuck) { stuck = false; Serial.printf("[%s] กลับมาว่างแล้ว ใช้งานได้ต่อ\n", name); }
    }
    if (blocked && !stuck && now - blockedSince >= STUCK_MS) {
      stuck = true;
      Serial.printf("[%s] ⚠️ ถูกบังค้างเกิน %lu วิ = ค้าง (ไม่สนใจตัวนี้จนกว่าจะว่าง) เช็คระยะ/สิ่งกีดขวาง%s\n",
                    name, (unsigned long)(STUCK_MS / 1000), pin == 36 ? "/pull-up 10k ที่ G36" : "");
    }
    return edge;
  }
  bool clearOrIgnored() const { return !blocked || stuck; }

  // เริ่มจากค่าปัจจุบัน: ตัวที่ถูกบังอยู่แล้วตอนบูตจะไม่นับเป็น "ถูกบังก่อน" (ต้องว่างก่อนแล้วบังใหม่)
  void begin(uint32_t now) {
    blocked = rawPrev = digitalRead(pin) == LOW;
    rawSince = blockedSince = now;
  }
};

Beam A{"A นอก", PIN_E18_A};
Beam B{"B ใน", PIN_E18_B};

// ---------------------------------------------------------------- สถานะรอบ
enum State { IDLE, PASSING };
State state = IDLE;
char first = 0;
uint32_t passStart = 0, clearSince = 0, passes = 0, ignored = 0;

static void printStatus() {
  Serial.printf("[สถานะ] A=%s%s B=%s%s | รอบ=%s | ผ่านแล้ว %lu ครั้ง, ตัวที่สองถูกข้าม %lu ครั้ง | เสียง %d%%\n",
                A.blocked ? "บัง" : "ว่าง", A.stuck ? "(ค้าง)" : "", B.blocked ? "บัง" : "ว่าง", B.stuck ? "(ค้าง)" : "",
                state == IDLE ? "รอ" : "กำลังผ่าน", (unsigned long)passes, (unsigned long)ignored, buzzerDuty);
}

void setup() {
  digitalWrite(13, LOW); pinMode(13, OUTPUT);   // 2026-12-06: G13 = relay light, G25 = relay fan -> keep OFF
  digitalWrite(25, LOW); pinMode(25, OUTPUT);
  Serial.begin(115200);
  delay(300);
  pinMode(PIN_E18_A, INPUT);         // GPIO39 ไม่มี pull-up ในชิป
  pinMode(PIN_E18_B, INPUT);          // G36 ไม่มี pull-up ในชิป
  buzzerInit();
  Serial.println("\n===== RoomSense door_test: ตัวไหนบังก่อน -> ปี๊บ 0.3 วิ (ไม่นับคน) =====");
  Serial.println("คำสั่ง: b = ทดสอบเสียง, + / - = ดังขึ้น/เบาลง, s = สถานะ, r = ค่าสด A/B (จูนระยะ)");
  // เตือนตั้งแต่บูตถ้าตัวไหนถูกบังอยู่แล้ว (เช่น G36 ไม่มี pull-up จะอ่านเป็น 0)
  if (digitalRead(PIN_E18_A) == LOW) Serial.println("⚠️ ตอนบูต A ถูกบังอยู่ (ถ้าไม่มีอะไรบัง = เช็คระยะ/สาย)");
  if (digitalRead(PIN_E18_B) == LOW) Serial.println("⚠️ ตอนบูต B ถูกบังอยู่ (ถ้าไม่มีอะไรบัง = ต่อ 10k จาก G36 ไป 3V3 / เช็คระยะ)");
  A.begin(millis());
  B.begin(millis());
  printStatus();
}

void loop() {
  const uint32_t now = millis();
  const bool edgeA = A.update(now);
  const bool edgeB = B.update(now);

  if (state == IDLE) {
    if (edgeA || edgeB) {
      first = edgeA ? 'A' : 'B';      // บังพร้อมกันใน 1 รอบอ่าน (ไม่ถึง 1 ms) -> ให้ A ชนะ
      state = PASSING;
      passStart = now;
      clearSince = 0;
      passes++;
      beep();
      Serial.printf(">>> %s ก่อน -> ปี๊บ  (%s)%s\n", first == 'A' ? "A (นอก)" : "B (ใน)",
                    first == 'A' ? "ทิศเข้าห้อง" : "ทิศออกจากห้อง", (edgeA && edgeB) ? "  [บังพร้อมกัน]" : "");
    }
  } else {  // PASSING: ตัวที่สองที่โดนตามมาไม่ทำงาน
    if ((first == 'A' && edgeB) || (first == 'B' && edgeA)) {
      ignored++;
      Serial.printf("    %s โดนตามมา %lu ms -> ข้าม (ไม่ดัง)\n", first == 'A' ? "B (ใน)" : "A (นอก)",
                    (unsigned long)(now - passStart));
    }
    if (A.clearOrIgnored() && B.clearOrIgnored()) {
      if (!clearSince) clearSince = now;
      if (now - clearSince >= CLEAR_MS) {
        state = IDLE;
        Serial.printf("    ว่างแล้ว พร้อมรอบใหม่ (รอบนี้ใช้ %lu ms)\n", (unsigned long)(now - passStart));
      }
    } else {
      clearSince = 0;
    }
  }

  buzzerLoop();

  while (Serial.available()) {
    const char c = Serial.read();
    if (c == 'b') { beep(); Serial.printf("ทดสอบเสียง %d%%\n", buzzerDuty); }
    else if (c == '+') { buzzerDuty = min(100, buzzerDuty + 10); beep(); Serial.printf("เสียง %d%%\n", buzzerDuty); }
    else if (c == '-') { buzzerDuty = max(10, buzzerDuty - 10); beep(); Serial.printf("เสียง %d%%\n", buzzerDuty); }
    else if (c == 's') printStatus();
    else if (c == 'r') { rawMode = !rawMode; Serial.printf("โหมดค่าสด %s\n", rawMode ? "เปิด (กด r อีกครั้งเพื่อปิด)" : "ปิด"); }
  }

  // ค่าสด: พิมพ์ทันทีที่ตัวไหนเปลี่ยน (บอกว่าตัวไหนเปลี่ยน) + ทุก 1 วิ (0 = เจอวัตถุ, 1 = ว่าง)
  static uint32_t lastRaw = 0;
  static int prevA = -1, prevB = -1;
  if (rawMode) {
    const int a = digitalRead(PIN_E18_A), b = digitalRead(PIN_E18_B);
    const bool changed = a != prevA || b != prevB;
    if (changed || now - lastRaw >= 1000) {
      lastRaw = now;
      Serial.printf("A(นอก,G25)=%d %-6s | B(ใน,G36)=%d %-6s%s%s\n", a, a ? "ว่าง" : "■ บัง", b, b ? "ว่าง" : "■ บัง",
                    (prevA >= 0 && a != prevA) ? "   <- A เปลี่ยน" : "", (prevB >= 0 && b != prevB) ? "   <- B เปลี่ยน" : "");
      prevA = a; prevB = b;
    }
  }
  delay(1);
}
