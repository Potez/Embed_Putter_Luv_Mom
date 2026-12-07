// RoomSense systest — board 1 full-hardware check driven by single-char serial commands.
// Build: pio run -e systest -t upload
//
// Stream line every 250 ms (toggle with 1/0):
//   A=<E18_A> B=<E18_B> cnt=<people> PIR=<0/1> FL=<flame DO> LDR=<raw> SND=<peak> STOP=<0/1>
// Commands:
//   1/0 stream on/off   c reset count   m MAC   h help
//   P PIR idle report (60 s)   F flame raw 10 s   L LDR 3 s avg   S sound 5 s stats
//   B buzzer 0.5 s   D DHT x5 (as DHT22 and DHT11)
//   l toggle relay LIGHT (G13)   n toggle relay FAN (G25)
// Board 1 pin map 2026-12-06: relays G13/G25, STOP button G32, E18_A GPIO39 (SN), E18_B GPIO36 (SP). No servo.
#include <Arduino.h>
#include <DHT.h>
#include <esp_mac.h>

constexpr int PIN_E18_A = 39, PIN_E18_B = 36, PIN_PIR = 26, PIN_FLAME = 27;
constexpr int PIN_SOUND = 34, PIN_LDR = 35, PIN_DHT = 33, PIN_STOP = 32, PIN_BUZZER = 14;
constexpr int PIN_RELAY_LIGHT = 13, PIN_RELAY_FAN = 25;   // active-HIGH
constexpr uint32_t PAIR_WINDOW_MS = 1500;   // second beam must break within this after the first

DHT dht22(PIN_DHT, DHT22);
DHT dht11(PIN_DHT, DHT11);
bool relayLight = false, relayFan = false;

bool streamOn = true;
uint32_t lastPrint = 0;

// ---- door counter (A outside, B inside: A->B = enter)
int people = 0;
int lastA = 1, lastB = 1;
char first = 0;            // 'A' or 'B' = which beam broke first
uint32_t firstMs = 0;
bool waitClear = false;    // after counting, wait until both beams clear


// ---- PIR idle report
bool pirRep = false; uint32_t pirStart = 0, pirHighMs = 0, pirLastHigh = 0, pirLastTick = 0;

uint16_t soundPeak() {
  uint16_t p = 0;
  for (int i = 0; i < 40; i++) { uint16_t v = analogRead(PIN_SOUND); if (v > p) p = v; delayMicroseconds(500); }
  return p;
}
uint16_t ldrAvg() { uint32_t s = 0; for (int i = 0; i < 8; i++) s += analogRead(PIN_LDR); return s / 8; }

void printMac() {
  uint8_t m[6]; esp_read_mac(m, ESP_MAC_WIFI_STA);
  Serial.printf("[mac] STA %02X:%02X:%02X:%02X:%02X:%02X\n", m[0], m[1], m[2], m[3], m[4], m[5]);
}
void help() {
  Serial.println("[help] 1/0 stream  c reset count  m MAC  P PIR60s  F flame10s  L LDR3s  S sound5s  B buzzer  D DHTx5");
  Serial.println("[help] relays: l LIGHT (G13)  n FAN (G25)");
}

void setRelays(bool light, bool fan) {
  relayLight = light; relayFan = fan;
  digitalWrite(PIN_RELAY_LIGHT, light ? HIGH : LOW);
  digitalWrite(PIN_RELAY_FAN, fan ? HIGH : LOW);
  Serial.printf("[relay] light=%s fan=%s\n", light ? "ON" : "OFF", fan ? "ON" : "OFF");
}

void doorUpdate() {
  const uint32_t now = millis();
  int a = digitalRead(PIN_E18_A), b = digitalRead(PIN_E18_B);
  if (a != lastA) { Serial.printf("[E18_A] %d->%d\n", lastA, a); lastA = a; }
  if (b != lastB) { Serial.printf("[E18_B] %d->%d\n", lastB, b); lastB = b; }
  if (waitClear) { if (a && b) waitClear = false; return; }
  if (first && now - firstMs > PAIR_WINDOW_MS) { Serial.printf("[count] %c only (timeout) -> no count\n", first); first = 0; waitClear = !(a && b); }
  if (!first) {
    if (!a && b) { first = 'A'; firstMs = now; }
    else if (!b && a) { first = 'B'; firstMs = now; }
    return;
  }
  if (first == 'A' && !b) { people++; Serial.printf("[count] A->B ENTER +1 => %d\n", people); first = 0; waitClear = true; }
  else if (first == 'B' && !a) {
    if (people > 0) { people--; Serial.printf("[count] B->A EXIT -1 => %d\n", people); }
    else Serial.println("[count] B->A EXIT but count already 0 -> stays 0");
    first = 0; waitClear = true;
  }
}

void cmd(char c) {
  switch (c) {
    case '1': streamOn = true; break;
    case '0': streamOn = false; Serial.println("[stream] off"); break;
    case 'c': people = 0; Serial.println("[count] reset 0"); break;
    case 'm': printMac(); break;
    case 'h': help(); break;
    case 'P': pirRep = true; pirStart = pirLastTick = millis(); pirHighMs = 0; pirLastHigh = 0;
              Serial.println("[pir] 60 s idle report started"); break;
    case 'F': {
      uint32_t lo = 0, n = 0, t0 = millis();
      while (millis() - t0 < 10000) { if (digitalRead(PIN_FLAME) == LOW) lo++; n++; delay(20); }
      Serial.printf("[flame] 10 s: LOW(fire) %lu/%lu = %.0f%%\n", lo, n, 100.0 * lo / n); break; }
    case 'L': {
      uint32_t s = 0, n = 0, mn = 4095, mx = 0, t0 = millis();
      while (millis() - t0 < 3000) { uint16_t v = ldrAvg(); s += v; n++; mn = min<uint32_t>(mn, v); mx = max<uint32_t>(mx, v); delay(50); }
      Serial.printf("[ldr] 3 s: avg=%lu min=%lu max=%lu\n", s / n, mn, mx); break; }
    case 'S': {
      uint32_t s = 0, n = 0, mn = 4095, mx = 0, t0 = millis();
      while (millis() - t0 < 5000) { uint16_t v = soundPeak(); s += v; n++; mn = min<uint32_t>(mn, v); mx = max<uint32_t>(mx, v); }
      Serial.printf("[sound] 5 s peak/20ms: avg=%lu min=%lu max=%lu\n", s / n, mn, mx); break; }
    case 'B': digitalWrite(PIN_BUZZER, HIGH); delay(500); digitalWrite(PIN_BUZZER, LOW); Serial.println("[buzzer] beeped 0.5 s"); break;
    case 'D':
      for (int i = 1; i <= 5; i++) {
        delay(2100);
        float h = dht22.readHumidity(true), t = dht22.readTemperature();
        delay(2100);
        float h1 = dht11.readHumidity(true), t1 = dht11.readTemperature();
        Serial.printf("[dht] #%d as DHT22 t=%.1f h=%.1f | as DHT11 t=%.1f h=%.1f\n", i, t, h, t1, h1);
      }
      break;
    case 'l': setRelays(!relayLight, relayFan); break;
    case 'n': setRelays(relayLight, !relayFan); break;
    default: break;
  }
}

void setup() {
  digitalWrite(PIN_RELAY_LIGHT, LOW); pinMode(PIN_RELAY_LIGHT, OUTPUT);   // relays OFF first
  digitalWrite(PIN_RELAY_FAN, LOW);   pinMode(PIN_RELAY_FAN, OUTPUT);
  Serial.begin(115200);
  delay(300);
  pinMode(PIN_E18_A, INPUT);          // GPIO39: input-only, needs external pull-up
  pinMode(PIN_E18_B, INPUT);          // GPIO36: input-only, needs external pull-up
  pinMode(PIN_PIR, INPUT);
  pinMode(PIN_FLAME, INPUT);
  pinMode(PIN_STOP, INPUT_PULLUP);
  pinMode(PIN_BUZZER, OUTPUT); digitalWrite(PIN_BUZZER, LOW);
  analogReadResolution(12);
  analogSetPinAttenuation(PIN_SOUND, ADC_11db);
  analogSetPinAttenuation(PIN_LDR, ADC_11db);
  dht22.begin();
  dht11.begin();
  Serial.println("\n===== RoomSense systest =====");
  printMac();
  help();
}

void loop() {
  while (Serial.available()) cmd((char)Serial.read());
  doorUpdate();
  const uint32_t now = millis();
  if (pirRep) {
    if (digitalRead(PIN_PIR) == HIGH) { pirHighMs += now - pirLastTick; pirLastHigh = now; }
    pirLastTick = now;
    if (now - pirStart >= 60000) {
      pirRep = false;
      Serial.printf("[pir] 60 s: HIGH %.0f%% of time, last HIGH %s, now=%d\n", pirHighMs / 600.0,
                    pirLastHigh ? String((now - pirLastHigh) / 1000.0, 1).c_str() : "never", digitalRead(PIN_PIR));
    }
  }
  if (streamOn && now - lastPrint >= 250) {
    lastPrint = now;
    Serial.printf("A=%d B=%d cnt=%d PIR=%d FL=%d LDR=%u SND=%u STOP=%d LIGHT=%d FAN=%d\n", digitalRead(PIN_E18_A), digitalRead(PIN_E18_B),
                  people, digitalRead(PIN_PIR), digitalRead(PIN_FLAME), ldrAvg(), soundPeak(), digitalRead(PIN_STOP), relayLight, relayFan);
  }
  delay(5);
}
