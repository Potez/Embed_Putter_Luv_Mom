// RoomSense sensor_test — เมนูเทสทีละตัว (บอร์ด 1 / gateway, ESP32-WROOM-32 38 ขา) ขาตาม gateway/src/config.h
// ผังขา 2026-12-06: relay ไฟ G13, relay พัดลม G25, ปุ่มตัดไฟ G32, E18 ตัวเดียว = E18_B GPIO36 (SP) · ไม่มี E18_A
// ไม่มี servo แล้ว · สวิตช์เปิด/ปิดเสียง buzzer เป็นฮาร์ดแวร์ (ไม่มีขา GPIO) · G12 ว่าง ห้ามใช้
// พิมพ์ตัวอักษร (ไม่ต้อง Enter ก็ได้): 1-4, 6-9, 0, r, f, s, m
#include <Arduino.h>
#include <DHT.h>
#include <esp_mac.h>

// ---------- ขา (ตรงกับ gateway/src/config.h) ----------
constexpr int PIN_RELAY_LIGHT = 13;  // relay 1 -> ไฟ LED, active-HIGH (จัมเปอร์ H)
constexpr int PIN_RELAY_FAN   = 25;  // relay 2 -> พัดลม 5V, active-HIGH (จัมเปอร์ H)
constexpr int PIN_STOP   = 32;  // ZX-SWITCH01 ปุ่มตัดไฟ, INPUT_PULLUP, กด = 0
constexpr int PIN_FLAME  = 27;  // IR Flame DO, active-low, INPUT_PULLUP
constexpr int PIN_LDR    = 35;  // KY-018 (ADC1)
constexpr int PIN_SOUND  = 34;  // KY-037 AO (ADC1)
constexpr int PIN_PIR    = 26;  // HC-SR501, HIGH = มีการเคลื่อนไหว
constexpr int PIN_E18_B  = 36;  // E18-D80NK ตัวเดียว (SP), active-low, input-only: 10k pull-up ภายนอก
constexpr int PIN_DHT    = 33;  // DHT (ตรวจรุ่นเอง: DHT22 หรือ DHT11)
constexpr int PIN_BUZZER = 14;  // active buzzer, HIGH = ดัง (มีสวิตช์ตัดไฟ + ของ buzzer แยก)

constexpr uint32_t PRINT_MS = 200;
constexpr uint32_t PASS_REARM_MS = 500;    // B ต้องว่างเท่านี้ก่อนนับคนผ่านครั้งถัดไป (เหมือน gateway)
constexpr uint32_t PASS_BLOCK_MS = 30;     // ต้องบังต่อเนื่องเท่านี้ถึงนับ (เหมือน gateway DOOR_PASS_BLOCK_MS)
constexpr uint32_t PASS_BEEP_MS  = 200;    // คนผ่าน = ติ๊ด 0.2 วิ (เหมือน gateway BEEP_DOOR_MS)

DHT dht22(PIN_DHT, DHT22);
DHT dht11(PIN_DHT, DHT11);

char mode = 'm';
uint32_t lastPrint = 0;
bool relayLight = false, relayFan = false;

// ---------- นับคนผ่าน B (ตัวเดียว: รู้แค่ว่ามีคนผ่าน ไม่รู้ทิศ) ----------
int passes = 0;
bool passArmed = false;    // เริ่มที่ false: ถ้าบูตมาแล้วถูกบังอยู่ ไม่นับ
uint32_t clearSince = 0, blockedSince = 0, beepOffAt = 0;
bool beeping = false;

// ---------- DHT ----------
uint32_t lastDht = 0;
int dhtTry = 0;

uint16_t ldrRead() { uint32_t s = 0; for (int i = 0; i < 8; i++) s += analogRead(PIN_LDR); return s / 8; }
uint16_t soundPeak() {   // peak ~20 ms
  uint16_t p = 0;
  for (int i = 0; i < 40; i++) { uint16_t v = analogRead(PIN_SOUND); if (v > p) p = v; delayMicroseconds(500); }
  return p;
}

void setRelays(bool light, bool fan) {   // active-HIGH
  relayLight = light; relayFan = fan;
  digitalWrite(PIN_RELAY_LIGHT, light ? HIGH : LOW);
  digitalWrite(PIN_RELAY_FAN, fan ? HIGH : LOW);
  Serial.printf("[relay] ไฟ(G13)=%s  พัดลม(G25)=%s\n", light ? "ON" : "OFF", fan ? "ON" : "OFF");
}

void printMac() {
  uint8_t m[6]; esp_read_mac(m, ESP_MAC_WIFI_STA);
  Serial.printf("MAC (STA) = %02X:%02X:%02X:%02X:%02X:%02X\n", m[0], m[1], m[2], m[3], m[4], m[5]);
}

void printMenu() {
  Serial.println();
  Serial.println("========== RoomSense sensor test (บอร์ด 1) ==========");
  printMac();
  Serial.println(" 1  IR Flame          G27  (0 = เจอไฟ)");
  Serial.println(" 2  LDR KY-018        G35  (สั่ง r เปิด/ปิดไฟ แล้วดูว่าค่าขึ้นหรือลง)");
  Serial.println(" 3  KY-037 เสียง      G34");
  Serial.println(" 4  PIR               G26  (1 = มีการเคลื่อนไหว)");
   Serial.println(" 6  E18_B ประตู       G36 (SP)  (0 = เจอวัตถุ, ต้องมี 10k pull-up)");
  Serial.println(" 7  คนผ่าน B          (บัง 1 ครั้ง = ติ๊ด 0.2 วิ + นับครั้ง, ไม่รู้ทิศเข้า/ออก)");
  Serial.println(" 8  DHT               G33  (ลอง DHT22 และ DHT11)");
  Serial.println(" 9  Buzzer            G14  (ดัง 0.5 วิ · ถ้าไม่ดัง เช็คสวิตช์ตัดไฟ buzzer)");
  Serial.println(" r  สลับ relay ไฟ     G13");
  Serial.println(" f  สลับ relay พัดลม  G25");
  Serial.println(" s  ปุ่มตัดไฟ         G32  (กด = 0)");
  Serial.println(" 0  ทุกตัวบรรทัดเดียว");
  Serial.println(" m  กลับเมนู");
  Serial.printf("relay ตอนนี้: ไฟ=%s พัดลม=%s\n", relayLight ? "ON" : "OFF", relayFan ? "ON" : "OFF");
}

// ---------- นับคนผ่าน B (รันตลอดทุกโหมด) ----------
void doorUpdate(bool verbose) {
  const uint32_t now = millis();
  const bool b = digitalRead(PIN_E18_B) == LOW;   // true = ถูกบัง
  if (b) {
    clearSince = 0;
    if (!blockedSince) blockedSince = now;
    if (passArmed && now - blockedSince >= PASS_BLOCK_MS) {
      passArmed = false; passes++;
      digitalWrite(PIN_BUZZER, HIGH); beeping = true; beepOffAt = now + PASS_BEEP_MS;   // ติ๊ด 0.2 วิ
      if (verbose) Serial.printf("[ผ่าน] มีคนผ่าน B -> ติ๊ด  (รวม %d ครั้ง)\n", passes);
    }
  } else {
    blockedSince = 0;
    if (!clearSince) clearSince = now;
    if (!passArmed && now - clearSince >= PASS_REARM_MS) passArmed = true;
  }
}

void enterMode(char m) {
  digitalWrite(PIN_BUZZER, LOW);
  switch (m) {   // relay toggles: stay in the current mode
    case 'r': setRelays(!relayLight, relayFan); return;
    case 'f': setRelays(relayLight, !relayFan); return;
  }
  mode = m;
  switch (m) {
    case 'm': printMenu(); return;
    case '1': Serial.println("\n--- 1 IR Flame G27: 0 = เจอไฟ, 1 = ไม่เจอ ---"); break;
    case '2': Serial.println("\n--- 2 LDR G35: กด r เปิด/ปิดไฟ LED หรือเอามือปิด แล้วดูทิศของค่า ---"); break;
    case '3': Serial.println("\n--- 3 KY-037 G34: peak ใน 20 ms (เงียบ vs ปรบมือ) ---"); break;
    case '4': Serial.println("\n--- 4 PIR G26: 1 = มีการเคลื่อนไหว (นิ่ง ~60 วิ ควรกลับเป็น 0) ---"); break;
    case '6': Serial.println("\n--- 6 E18_B G36: 0 = เจอวัตถุ, 1 = ว่าง (ถ้า 0 ตลอด: ไม่มี 10k pull-up) ---"); break;
    case '7': Serial.printf("\n--- 7 คนผ่าน B: บัง 1 ครั้ง = ติ๊ด 0.2 วิ (ยืนบังค้างไม่ดังซ้ำ) · ผ่านแล้ว %d ครั้ง, c = รีเซ็ต ---\n", passes); break;
    case '8': Serial.println("\n--- 8 DHT G33: อ่าน 5 ครั้ง ห่างกัน 2.5 วิ (แบบ DHT22 และ DHT11) ---"); dhtTry = 0; lastDht = 0; break;
    case '9':
      Serial.println("\n--- 9 Buzzer G14: ดัง 0.5 วิ ---");
      digitalWrite(PIN_BUZZER, HIGH); delay(500); digitalWrite(PIN_BUZZER, LOW);
      Serial.println("ดังแล้ว (ได้ยินไหม? ถ้าไม่ดัง เช็คสวิตช์ตัดไฟ buzzer) กด 9 อีกครั้งเพื่อดังซ้ำ, m = เมนู");
      return;
    case 's': Serial.println("\n--- s ปุ่มตัดไฟ G32: 1 = ไม่กด, 0 = กด ---"); break;
    case '0': Serial.println("\n--- 0 ทุกตัว ---"); break;
  }
}

void setup() {
  // relay ทั้ง 2 = OFF ก่อนอย่างอื่น (เขียน LOW ก่อนตั้งเป็น OUTPUT จะได้ไม่ดีดตอนบูต)
  digitalWrite(PIN_RELAY_LIGHT, LOW); pinMode(PIN_RELAY_LIGHT, OUTPUT);
  digitalWrite(PIN_RELAY_FAN, LOW);   pinMode(PIN_RELAY_FAN, OUTPUT);
  Serial.begin(115200);
  delay(300);
  pinMode(PIN_FLAME, INPUT_PULLUP);
  pinMode(PIN_E18_B, INPUT);          // GPIO36 ไม่มี pull-up ในชิป (10k ภายนอก)
  pinMode(PIN_PIR, INPUT);
  pinMode(PIN_STOP, INPUT_PULLUP);
  pinMode(PIN_BUZZER, OUTPUT);
  digitalWrite(PIN_BUZZER, LOW);
  analogReadResolution(12);
  analogSetPinAttenuation(PIN_LDR, ADC_11db);
  analogSetPinAttenuation(PIN_SOUND, ADC_11db);
  dht22.begin();
  dht11.begin();
  printMenu();
}

void loop() {
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\r' || c == '\n' || c == ' ') continue;
    if (mode == '7' && c == 'c') { passes = 0; Serial.println("[นับ] รีเซ็ตเป็น 0"); continue; }
    if (strchr("012346789rfsm", c)) enterMode(c);
  }

  doorUpdate(mode == '7' || mode == '0' || mode == '6');
  if (beeping && (int32_t)(millis() - beepOffAt) >= 0) { digitalWrite(PIN_BUZZER, LOW); beeping = false; }

  const uint32_t now = millis();
  if (mode == '8') {   // DHT ต้องเว้น >= 2 วิ
    if (dhtTry < 5 && (lastDht == 0 || now - lastDht >= 2500)) {
      lastDht = now; dhtTry++;
      const float h22 = dht22.readHumidity(true), t22 = dht22.readTemperature();
      delay(2100);
      const float h11 = dht11.readHumidity(true), t11 = dht11.readTemperature();
      const bool ok22 = !isnan(h22) && !isnan(t22) && h22 >= 0 && h22 <= 100 && t22 > -20 && t22 < 70;
      const bool ok11 = !isnan(h11) && !isnan(t11) && h11 >= 0 && h11 <= 100 && t11 > 0 && t11 < 60;
      Serial.printf("DHT #%d  เป็น DHT22: t=%.1f h=%.1f %s | เป็น DHT11: t=%.1f h=%.1f %s\n", dhtTry, t22, h22,
                    ok22 ? "ok" : "FAIL", t11, h11, ok11 ? "ok" : "FAIL");
      if (dhtTry == 5) Serial.println("ครบ 5 ครั้ง (ตัวที่ ok และค่าสมเหตุสมผล = รุ่นจริง · กด 8 = อ่านใหม่, m = เมนู)");
    }
    return;
  }
  if (now - lastPrint < PRINT_MS) return;
  lastPrint = now;

  switch (mode) {
    case '1': { int v = digitalRead(PIN_FLAME); Serial.printf("Flame=%d  %s\n", v, v ? "ไม่เจอไฟ" : "เจอไฟ (ถ้าไม่มีไฟจริง = ค้าง/ปรับ pot)"); break; }
    case '2': Serial.printf("LDR=%4u   (relay ไฟ=%s)\n", ldrRead(), relayLight ? "ON" : "OFF"); break;
    case '3': Serial.printf("เสียง peak=%4u\n", soundPeak()); break;
    case '4': { int v = digitalRead(PIN_PIR); Serial.printf("PIR=%d  %s\n", v, v ? "มีการเคลื่อนไหว" : "นิ่ง"); break; }
    case '6': { int v = digitalRead(PIN_E18_B); Serial.printf("E18_B=%d  %s\n", v, v ? "ว่าง" : "เจอวัตถุ"); break; }
    case '7': Serial.printf("B=%d  ผ่านแล้ว=%d  %s\n", digitalRead(PIN_E18_B), passes, passArmed ? "(พร้อม)" : "(รอว่าง)"); break;
    case 's': { int v = digitalRead(PIN_STOP); Serial.printf("STOP(G32)=%d  %s\n", v, v ? "ไม่กด" : "กดอยู่"); break; }
    case '0':
      Serial.printf("Flame=%d LDR=%4u เสียง=%4u PIR=%d B=%d ผ่าน=%d STOP=%d ไฟ=%d พัดลม=%d\n", digitalRead(PIN_FLAME),
                    ldrRead(), soundPeak(), digitalRead(PIN_PIR), digitalRead(PIN_E18_B), passes,
                    digitalRead(PIN_STOP), relayLight, relayFan);
      break;
    default: break;
  }
}
