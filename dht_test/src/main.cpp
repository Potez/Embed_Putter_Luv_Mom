// RoomSense dht_test — DHT DATA on G33 (same as gateway PIN_DHT11).
// Every 2.5 s: read as DHT11 and as DHT22, print both. Also checks the idle level of DATA:
// HIGH with INPUT (no internal pull-up) = the module / a 10k resistor pulls it up (needed).
#include <Arduino.h>
#include <DHT.h>

constexpr int PIN = 33;
DHT d11(PIN, DHT11);
DHT d22(PIN, DHT22);

static void lineCheck() {
  pinMode(PIN, INPUT);
  delay(5);
  int hi = 0;
  for (int i = 0; i < 20; i++) { hi += digitalRead(PIN); delayMicroseconds(200); }
  Serial.printf("[line] DATA idle HIGH %d/20 -> %s\n", hi,
                hi == 20 ? "OK (pull-up present)" : hi == 0 ? "stuck LOW (short to GND / no power / wrong pin)"
                                                             : "floating (no pull-up: add 10k DATA->3V3)");
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\n===== dht_test G33: DHT11 vs DHT22 =====");
  lineCheck();
  d11.begin();
  d22.begin();
}

void loop() {
  static int n = 0;
  delay(2500);
  const float t11 = d11.readTemperature(true) , h11 = d11.readHumidity();   // force a fresh read
  delay(2500);
  const float t22 = d22.readTemperature(true), h22 = d22.readHumidity();
  // readTemperature(true) = Fahrenheit; convert to C for display
  auto c = [](float f) { return isnan(f) ? NAN : (f - 32.0f) / 1.8f; };
  Serial.printf("#%d  as DHT11: t=%.1f C h=%.1f %%  %s | as DHT22: t=%.1f C h=%.1f %%  %s\n", ++n,
                c(t11), h11, isnan(t11) || isnan(h11) ? "FAIL" : "OK",
                c(t22), h22, isnan(t22) || isnan(h22) ? "FAIL" : "OK");
  if (n % 4 == 0) lineCheck();
}
