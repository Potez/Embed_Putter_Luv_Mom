// actuator.h — servo that presses the wall light switch, verified by the LDR (closed loop).
#pragma once
#include <Arduino.h>

// SRC_SAFETY = fire: runs even during a manual pause, never sets one
enum CtrlSource : uint8_t { SRC_AUTO = 0, SRC_MANUAL = 1, SRC_SAFETY = 2 };
enum CtrlAction : uint8_t { ACT_SET_LIGHT = 0, ACT_SERVO_STOP = 1 };

struct ActuatorCmd {
  uint8_t  source;        // CtrlSource
  uint8_t  action;        // CtrlAction
  bool     want_on;       // for ACT_SET_LIGHT
  uint32_t t_detect_ms;   // millis() of first person row after an empty room (0 = unknown)
  char     by[32];        // who sent a manual command
  char     reason[16];    // event reason: camera, camera_empty, pir, pir_empty, manual, fire
};

void actuator_init();                                     // pins, mute-button interrupt, queue
void actuatorTask(void* arg);
void actuator_request_auto(bool want_on, uint32_t t_detect_ms, const char* reason);
void actuator_request_safety_off(const char* reason);      // fire: light off, ignores the manual pause
void actuator_set_fire(bool fire);                        // while true nothing may turn the light on
bool actuator_fire();                                     // fire alarm active (dashboard light_on -> refused_fire)
// false = actuator queue full -> do NOT mark the command done, retry on the next poll
bool actuator_request_manual(CtrlAction action, bool want_on, const char* by);
bool actuator_stop_latched();                             // cut-off button (G32) pause running
bool actuator_override_active();                          // manual command within MANUAL_OVERRIDE_MIN
uint32_t actuator_paused_left_s();                        // seconds left in that pause (0 = automation running)

// module status
uint32_t actuator_presses();        // servo presses since boot
uint32_t actuator_last_fail_s();    // Unix s of the last light_fail (0 = none)
void     actuator_clear_fail();     // forget it (module status back to ok), e.g. after a fire is over
uint32_t actuator_last_ok_s();      // Unix s of the last LDR-confirmed change (0 = none)
bool     actuator_busy();           // a press / verification is running now
