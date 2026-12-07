// fan_relay — board 1. The laptop (cam_fan.py) counts people with the camera and sends:
//   'F' = fan ON, 'f' = fan OFF, '?' = status.  Each command is answered with "FAN=1" / "FAN=0".
// Safety: if no command arrives for LINK_TIMEOUT_MS (laptop script stopped), the fan turns OFF.
// Fan relay: G25. FAN_ACTIVE_LOW selects the polarity (this relay/fan wiring needs LOW = ON).
#include <Arduino.h>

#define PIN_RELAY_FAN   25
#define PIN_RELAY_LIGHT 13    // kept OFF here
#define PIN_BUZZER      14    // kept OFF here
#define LINK_TIMEOUT_MS 10000
#define FAN_ACTIVE_LOW  1     // 1 = relay turns the fan ON with LOW (jumper L / fan on NC). Tested 2026-12-06: it was inverted
#define FAN_PIN_ON      (FAN_ACTIVE_LOW ? LOW : HIGH)
#define FAN_PIN_OFF     (FAN_ACTIVE_LOW ? HIGH : LOW)

bool fan = false;
uint32_t lastCmd = 0;

void setFan(bool on, const char* why) {
  fan = on;
  digitalWrite(PIN_RELAY_FAN, on ? FAN_PIN_ON : FAN_PIN_OFF);
  Serial.printf("FAN=%d  (%s)\n", on ? 1 : 0, why);
}

void setup() {
  digitalWrite(PIN_RELAY_FAN, FAN_PIN_OFF); pinMode(PIN_RELAY_FAN, OUTPUT);   // fan OFF from the first moment
  digitalWrite(PIN_RELAY_LIGHT, LOW); pinMode(PIN_RELAY_LIGHT, OUTPUT);
  digitalWrite(PIN_BUZZER, LOW);      pinMode(PIN_BUZZER, OUTPUT);
  Serial.begin(115200); delay(200);
  Serial.println("\n[fan_relay] ready: F = fan on, f = fan off, ? = status (fan relay G25)");
  setFan(false, "boot");
}

void loop() {
  while (Serial.available()) {
    const char c = Serial.read();
    if (c == 'F') { lastCmd = millis(); if (!fan) setFan(true, "people >= 1"); else Serial.println("FAN=1"); }
    else if (c == 'f') { lastCmd = millis(); if (fan) setFan(false, "no people"); else Serial.println("FAN=0"); }
    else if (c == '?') { lastCmd = millis(); Serial.printf("FAN=%d\n", fan ? 1 : 0); }
  }
  if (fan && lastCmd && millis() - lastCmd > LINK_TIMEOUT_MS) setFan(false, "no command for 10 s - laptop stopped?");
}
