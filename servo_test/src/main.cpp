// servo_test — type in the serial monitor:  1 = 140 degrees, 0 = 0 degrees
// Anti-jitter version:
//  * the servo is NOT driven at boot (no jump / no load while the board starts)
//  * on a key press the pulse is sent immediately, then the signal is turned OFF after
//    HOLD_MS, so the servo stops hunting/buzzing (a plain SG90 holds its position unpowered)
//  * pulse range 600..2400 us keeps it away from the mechanical end stop at 0 deg
//  * the reset reason is printed at boot: "BROWNOUT" = the servo pulled the 5V down
// NOTE: no feedback wire -> the angle shown is the angle COMMANDED by the ESP32.
// Wiring: signal -> G12, red -> 5V (VIN or separate 5V supply), brown/black -> GND (shared)
#include <Arduino.h>
#include <ESP32Servo.h>
#include <esp_system.h>

#define PIN_SERVO 12
#define ANGLE_1   140
#define ANGLE_0   0
#define PULSE_MIN 600     // us at 0 deg   (500 can push some SG90 into the end stop -> buzz)
#define PULSE_MAX 2400    // us at 180 deg
#define HOLD_MS   500
#define PIN_PROBE 34      // optional self-test: jumper G12 -> G34, the board measures its own pulse     // keep driving this long after a command, then release

Servo servo;
int cur = -1;             // -1 = unknown (not driven yet)
uint32_t releaseAt = 0, lastPrint = 0;
bool sweep = false; uint32_t nextSweep = 0;   // 's' = 0<->140 every 1 s, signal kept ON (for checking the wiring)

const char* resetName() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:  return "power on";
    case ESP_RST_BROWNOUT: return "BROWNOUT (5V dropped - servo power problem!)";
    case ESP_RST_PANIC:    return "crash";
    case ESP_RST_EXT:      return "EN button";
    case ESP_RST_SW:       return "software";
    default:               return "other";
  }
}

void show(const char* tag) {
  const unsigned long probe = pulseIn(PIN_PROBE, HIGH, 25000);   // 0 = no pulse seen on G34
  Serial.printf("[probe G34] %s  ", probe ? (String(probe) + " us").c_str() : "no pulse");
  if (cur < 0) Serial.printf("[servo] %-8s angle=  ? (not driven yet)\n", tag);
  else Serial.printf("[servo] %-8s angle=%3d deg  signal=%s\n", tag, cur, servo.attached() ? "ON" : "off (released)");
}

void go(int a, char key) {
  if (!servo.attached()) { servo.setPeriodHertz(50); servo.attach(PIN_SERVO, PULSE_MIN, PULSE_MAX); }
  cur = a;
  servo.write(a);
  releaseAt = millis() + HOLD_MS;
  Serial.printf("[cmd] %c -> %d deg\n", key, a);
  show("set"); lastPrint = millis();
}

void setup() {
  Serial.begin(115200);
  delay(300);
  pinMode(PIN_PROBE, INPUT);
  Serial.printf("\n[servo_test] G12 | 1 = %d deg, 0 = %d deg, s = sweep | reset reason: %s\n", ANGLE_1, ANGLE_0, resetName());
  show("start");
}

void loop() {
  if (Serial.available()) {
    const char c = Serial.read();
    if (c == '1') go(ANGLE_1, c);
    else if (c == '0') go(ANGLE_0, c);
    else if (c == 's') { sweep = !sweep; Serial.printf("[cmd] s -> sweep %s\n", sweep ? "ON (0<->140 every 1 s, signal stays ON)" : "OFF"); nextSweep = millis(); }
    if (c == '1' || c == '0') sweep = false;
  }
  if (sweep && (int32_t)(millis() - nextSweep) >= 0) {
    go(cur == ANGLE_1 ? ANGLE_0 : ANGLE_1, 's');
    releaseAt = 0;                                    // keep driving while sweeping
    nextSweep = millis() + 1000;
  }
  if (releaseAt && (int32_t)(millis() - releaseAt) >= 0) {
    servo.detach(); releaseAt = 0;
    show("release");
  }
  if (millis() - lastPrint >= 1000) { show("hold"); lastPrint = millis(); }
}
