// servo_raw — smooth servo test on G12 (plain LEDC PWM, no library).
// Keys: 1 = 100 deg, 0 = 0 deg, s = sweep 0<->100, + / - = move time +/-50 ms.
// Anti-shake:
//  * smooth ease-in/ease-out motion (no instant jump -> no jerk, lower current spike)
//  * 16-bit PWM -> ~0.3 us steps (finer than the servo's deadband)
//  * HOLD_MS > 0 turns the pulse OFF after arriving (0 = keep it on: no snap when moving again)
//  * the G12 pad level is read back and printed
#include <Arduino.h>
#include <driver/gpio.h>
#include <math.h>

#define PIN_SERVO 12
#define PIN_BUZZER 14     // keep the buzzer OFF
#define ANGLE_1   100
#define ANGLE_0   0
#define US_MIN    600
#define US_MAX    2400
#define HOLD_MS   0       // 0 = never release (re-attaching made the arm snap)
#define BITS      16

int moveMs = 300;         // time for a full move (adjust with + / -)
float pos = 0;            // current commanded angle
float from = 0, to = 0;
uint32_t moveStart = 0, arrivedAt = 0, lastPrint = 0;
bool moving = false, driving = false, sweep = false;

uint32_t usFor(float a) { return US_MIN + (uint32_t)lroundf(a * (US_MAX - US_MIN) / 180.0f); }
void out(float a) {
  ledcWrite(PIN_SERVO, (uint32_t)((uint64_t)usFor(a) * ((1UL << BITS) - 1) / 20000UL));
  driving = true;
}
void release() { ledcWrite(PIN_SERVO, 0); driving = false; }

void startMove(int target) {
  from = pos; to = target; moveStart = millis(); moving = true;
  Serial.printf("[cmd] %d -> %d deg in %d ms (smooth)\n", (int)from, target, moveMs);
}

void setup() {
  Serial.begin(115200); delay(300);
  pinMode(PIN_BUZZER, OUTPUT); digitalWrite(PIN_BUZZER, LOW);
  ledcAttach(PIN_SERVO, 50, BITS);
  gpio_input_enable(GPIO_NUM_12);
  Serial.printf("\n[servo_raw] G12 smooth | 1=%d 0=%d s=sweep +/-=speed | move %d ms\n", ANGLE_1, ANGLE_0, moveMs);
  pos = ANGLE_0; out(pos); arrivedAt = millis();
}

void loop() {
  if (Serial.available()) {
    const char c = Serial.read();
    if (c == '1') { sweep = false; startMove(ANGLE_1); }
    else if (c == '0') { sweep = false; startMove(ANGLE_0); }
    else if (c == 's') { sweep = !sweep; Serial.printf("[cmd] sweep %s\n", sweep ? "ON" : "OFF"); if (sweep && !moving) startMove(pos > 70 ? ANGLE_0 : ANGLE_1); }
    else if (c == '+') { moveMs += 50; Serial.printf("[cfg] move %d ms\n", moveMs); }
    else if (c == '-') { moveMs = max(0, moveMs - 50); Serial.printf("[cfg] move %d ms\n", moveMs); }
  }
  const uint32_t now = millis();
  if (moving) {
    float t = moveMs ? (float)(int32_t)(now - moveStart) / moveMs : 1.0f;   // signed: moveStart may be in the future (sweep pause)
    if (t < 0) t = 0;                                   // sweep pause before the next move
    if (t >= 1) { t = 1; moving = false; arrivedAt = now; }
    const float e = t * t * (3.0f - 2.0f * t);          // smoothstep: soft start + soft stop, no snap
    pos = from + (to - from) * e;
    out(pos);
    if (!moving && sweep) { Serial.printf("[servo] arrived %d deg\n", (int)lroundf(pos)); moveStart = now + 400; from = pos; to = pos > 50 ? ANGLE_0 : ANGLE_1; moving = true; }
    else if (!moving) Serial.printf("[servo] arrived %d deg (pulse %lu us)\n", (int)lroundf(pos), (unsigned long)usFor(pos));
  } else if (HOLD_MS && driving && now - arrivedAt >= HOLD_MS) {
    release();
    Serial.printf("[servo] released at %d deg (no pulse -> no buzzing)\n", (int)lroundf(pos));
    if (sweep) { delay(400); startMove(pos > 70 ? ANGLE_0 : ANGLE_1); }
  }
  if (now - lastPrint >= 1000 && !moving) {
    lastPrint = now;
    const unsigned long pr = pulseIn(PIN_SERVO, HIGH, 25000);   // measured on the G12 pad itself
    Serial.printf("[hold] %d deg  signal=%s  G12 pad pulse=%lu us\n", (int)lroundf(pos), driving ? "ON" : "off", pr);
  }
}
