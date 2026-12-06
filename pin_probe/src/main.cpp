// RoomSense pin_probe — gateway board (pins from gateway/src/config.h). Only drives the two relay pins (OFF).
// 1) float test: read with internal pull-up and pull-down. Follows both = floating (nothing driving it).
// 2) DHT handshake on G33, analog levels on G34/G35.
// 3) watch 30 s: print every change (digital) / big change (analog) -> which pin reacts to what.
#include <Arduino.h>
#include <DHT.h>

struct P { int pin; const char* dev; bool pulls; };
static const P DIG[] = {   // 2026-12-06 pin map. Relays G13/G25 are outputs: held OFF, never probed.
  {36, "E18 B (door inside)", false}, {39, "E18 A (door outside)", false}, {26, "PIR HC-SR501", true},
  {27, "Flame", true},                {32, "Cut-off button G32", true},
  {12, "G12 (must be free)", true},   {14, "Buzzer (output)", true},
};
DHT dht(33, DHT22);

static int avgRead(int pin) { int s = 0; for (int i = 0; i < 10; i++) { s += digitalRead(pin); delayMicroseconds(100); } return s; }

static void floatTest(const P& p) {
  if (!p.pulls) {
    pinMode(p.pin, INPUT); delay(2);
    const int v = avgRead(p.pin);
    Serial.printf("G%-2d %-24s no internal pulls | level %s\n", p.pin, p.dev,
                  v == 10 ? "HIGH (pulled up / driven)" : v == 0 ? "LOW (driven low = object? or no pull-up)" : "FLICKERING (floating)");
    return;
  }
  pinMode(p.pin, INPUT_PULLUP); delay(2); const int up = avgRead(p.pin);
  pinMode(p.pin, INPUT_PULLDOWN); delay(2); const int dn = avgRead(p.pin);
  pinMode(p.pin, INPUT);
  const char* v = (up == 10 && dn == 0) ? "FLOATING - nothing driving it (unplugged / open-collector idle / output pin)"
                : (up == 10 && dn == 10) ? "driven HIGH - device connected"
                : (up == 0 && dn == 0) ? "driven LOW - device connected (or shorted to GND)"
                : "unstable";
  Serial.printf("G%-2d %-24s pullup=%2d/10 pulldown=%2d/10 -> %s\n", p.pin, p.dev, up, dn, v);
}

static void analogInfo(int pin, const char* dev, int* mn, int* mx, int* avg) {
  long s = 0; *mn = 4095; *mx = 0;
  for (int i = 0; i < 100; i++) { int v = analogRead(pin); s += v; *mn = min(*mn, v); *mx = max(*mx, v); delayMicroseconds(500); }
  *avg = s / 100;
}

void setup() {
  digitalWrite(13, LOW); pinMode(13, OUTPUT);   // 2026-12-06: G13 = relay light, G25 = relay fan -> keep OFF
  digitalWrite(25, LOW); pinMode(25, OUTPUT);
  Serial.begin(115200);
  delay(400);
  analogReadResolution(12);
  analogSetPinAttenuation(34, ADC_11db); analogSetPinAttenuation(35, ADC_11db);
  Serial.println("\n===== pin_probe (gateway board) =====");
  for (auto& p : DIG) floatTest(p);
  int mn, mx, avg;
  analogInfo(34, "KY-037 mic", &mn, &mx, &avg);
  Serial.printf("G34 %-24s avg=%4d min=%4d max=%4d -> %s\n", "KY-037 mic (analog)", avg, mn, mx,
                (avg < 5 && mx < 20) ? "~0 V: unplugged / no power" : avg > 4080 ? "stuck at 3.3 V" : "signal present");
  analogInfo(35, "LDR", &mn, &mx, &avg);
  Serial.printf("G35 %-24s avg=%4d min=%4d max=%4d -> %s\n", "LDR (analog)", avg, mn, mx,
                (avg < 5) ? "~0 V: unplugged / dark+wrong divider" : avg > 4080 ? "stuck at 3.3 V" : "signal present");
  dht.begin(); delay(2100);
  const float t = dht.readTemperature(), h = dht.readHumidity();
  Serial.printf("G33 %-24s %s t=%.1f C h=%.1f %%\n", "DHT22", isnan(t) || isnan(h) ? "NO RESPONSE" : "OK", t, h);
  Serial.println("----- watching 30 s: wave at PIR, block E18 B, press G13, light on/off, clap -----");
}

void loop() {
  static uint32_t t0 = millis();
  static int prev[7] = {-1, -1, -1, -1, -1, -1, -1};
  static int pa34 = -1, pa35 = -1;
  static int changes[7] = {0};
  static bool done = false;
  if (done) { delay(1000); return; }
  for (int i = 0; i < 5; i++) {                           // inputs only (not servo/buzzer)
    pinMode(DIG[i].pin, INPUT);
    const int v = digitalRead(DIG[i].pin);
    if (prev[i] >= 0 && v != prev[i]) { changes[i]++; Serial.printf("  %5lu ms  G%-2d %-20s %d -> %d\n", millis() - t0, DIG[i].pin, DIG[i].dev, prev[i], v); }
    prev[i] = v;
  }
  int mx = 0; for (int i = 0; i < 20; i++) mx = max(mx, (int)analogRead(34));   // mic peak
  const int l = analogRead(35);
  if (pa34 >= 0 && abs(mx - pa34) > 300) Serial.printf("  %5lu ms  G34 mic peak %d -> %d\n", millis() - t0, pa34, mx);
  if (pa35 >= 0 && abs(l - pa35) > 300) Serial.printf("  %5lu ms  G35 LDR %d -> %d\n", millis() - t0, pa35, l);
  pa34 = mx; pa35 = l;
  if (millis() - t0 > 30000) {
    Serial.print("----- changes in 30 s:");
    for (int i = 0; i < 5; i++) Serial.printf(" G%d=%d", DIG[i].pin, changes[i]);
    Serial.println(" -----");
    done = true;
  }
  delay(20);
}
