// flame_scan — is the flame DO really reaching G27? Prints G27 every 0.5 s, and ANY change on
// any input pin (so a DO wire plugged into the wrong pin shows up by name).
#include <Arduino.h>
const int PINS[] = {27, 4, 5, 13, 15, 16, 17, 18, 19, 21, 22, 23, 25, 26, 32, 33, 34, 35, 36, 39};
const int N = sizeof(PINS) / sizeof(PINS[0]);
int last[40];
uint32_t lastPrint = 0, fireCount = 0;

void setup() {
  Serial.begin(115200); delay(300);
  pinMode(14, OUTPUT); digitalWrite(14, LOW);   // buzzer off
  for (int i = 0; i < N; i++) {
    const int p = PINS[i];
    pinMode(p, p >= 34 ? INPUT : INPUT_PULLUP);  // 34..39 have no internal pull-up
    last[p] = digitalRead(p);
  }
  Serial.println("\n[flame_scan] G27 = flame DO (0 = FIRE). Any pin that changes is printed.");
}

void loop() {
  for (int i = 0; i < N; i++) {
    const int p = PINS[i], v = digitalRead(p);
    if (v != last[p]) {
      last[p] = v;
      Serial.printf("[change] G%d -> %d%s\n", p, v, p == 27 ? (v ? "  (G27 no fire)" : "  (G27 FIRE!)") : "");
      if (p == 27 && v == 0) fireCount++;
    }
  }
  if (millis() - lastPrint >= 500) {
    lastPrint = millis();
    Serial.printf("[G27] %d  %s   fire events=%lu\n", last[27], last[27] ? "no fire" : "FIRE", (unsigned long)fireCount);
  }
  delay(5);
}
