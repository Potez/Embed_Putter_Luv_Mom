// config.h — RoomSense gateway (ESP32-WROOM / esp32dev) configuration.
#pragma once

// ---------------------------------------------------------------- build mode
// 1 = no wiring needed: DHT11/LDR are simulated and the on-board LED stands in for the servo.
//     The simulated LDR follows a simulated wall switch that the "servo" toggles, so the
//     closed loop (press -> verify via LDR) works end-to-end on a bare board.
// 0 = real sensors and servo.
#ifndef MOCK_SENSORS
#define MOCK_SENSORS 0
#endif

// 1 = use Flame's RoomSensePredictor (Roomsense_dataset/src/predictor_class/RoomSensePredictor).
// 0 = built-in fallback rule.
// Auto-enabled when RoomSensePredictor.h is on the include path (see platformio.ini).
// 1 = build fails (#error) if RoomSensePredictor.h is not found. Use 1 for the real build.
#ifndef REQUIRE_PREDICTOR
#define REQUIRE_PREDICTOR 0
#endif

#ifndef USE_FLAME_PREDICTOR
#  if __has_include("RoomSensePredictor.h")
#    define USE_FLAME_PREDICTOR 1
#  else
#    define USE_FLAME_PREDICTOR 0
#  endif
#endif
#if REQUIRE_PREDICTOR && !__has_include("RoomSensePredictor.h")
#  error "REQUIRE_PREDICTOR=1 but RoomSensePredictor.h not found - check -I paths in platformio.ini"
#endif

// ---------------------------------------------------------------- pins (board 1, real wiring)
#define PIN_DHT11     33
#define PIN_LDR       35   // must be ADC1 (ADC2 does not work while Wi-Fi is on)
#define PIN_SERVO     32
#define PIN_STOP_BTN  13   // INPUT_PULLUP, button to GND
#define PIN_LED       2
#define PIN_E18_A     25   // E18-D80NK door, active-low, INPUT_PULLUP
#define PIN_E18_B     36   // E18 inside the door (input-only, no internal pull-up: 10k to 3V3)
#define PIN_PIR       26   // HC-SR501, HIGH = motion
#define PIN_FLAME     27   // IR flame DO, active-low
#define PIN_KY037     34   // KY-037 AO (ADC1)
#define PIN_BUZZER    14   // active buzzer, HIGH = on

// 0 = read E18/PIR/flame/KY-037 on THIS board (no ESP-NOW node). 1 = take them from NodePacket.
#ifndef USE_REMOTE_NODE
#define USE_REMOTE_NODE 0
#endif
#define USE_E18_B   1      // 1 = 2 door sensors (A outside, B inside) -> people counting. Needs 10k pull-up G36->3V3
#define USE_E18     1      // 0 = door sensors ignored (door=0, no counting)
#define USE_FLAME   0      // TEMP OFF: flame DO reads "fire" all the time. Set 1 after tuning its pot.

// 1 = scan + verbose Wi-Fi status at boot (see wifi_diag.cpp). 0 = plain WiFi.begin().
#define WIFI_DIAG   0
#define WIFI_DIAG_WAIT_MS 20000UL

// ================================================================ ROOM BEHAVIOUR (tune on the real board)
// ---- people counter: E18_A outside, E18_B inside. A then B = enter (+1), B then A = exit (-1), never < 0
#define DOOR_POLL_MS         5        // door sensors are polled this often (a person crosses in ~0.3-1 s)
#define DOOR_PAIR_WINDOW_MS  1500     // 2nd beam must break within this after the 1st, else no count
#define DOOR_STUCK_MS        30000UL  // a beam blocked longer than this = sensor stuck (module status)

// ---- buzzer (active buzzer on PIN_BUZZER, HIGH = sound)
#define BUZZER_ENTER_MS      200      // someone entered -> 1 short beep
#define BUZZER_NOISE_MS      500      // noise reached level 3 (red) -> 1 beep of 500 ms

// ---- noise: 3 levels from the KY-037 relative level (sound_db, 30..100 scale, NOT real dB)
//   level 1 green : sound_db <  SOUND_YELLOW_DB
//   level 2 yellow: sound_db >= SOUND_YELLOW_DB
//   level 3 red   : sound_db >= SOUND_RED_DB   -> buzzer BUZZER_NOISE_MS + event "noise_alarm"
// Quiet room read ~66 on 2026-11-19 -> calibrate with sensor_test mode 3 (quiet / talk / clap).
#define SOUND_YELLOW_DB      72
#define SOUND_RED_DB         82
#define SOUND_ALARM_COOLDOWN_MS 30000UL  // while it stays red, beep again at most this often

// ---- no motion -> light off
// No PIR motion and no door activity for this long -> servo turns the light OFF (only the light),
// people count is reset to 0, event "no_motion". Light comes back on by itself on new activity.
#define NO_MOTION_OFF_MIN    15

// ---- STOP / emergency button (PIN_STOP_BTN)
// Press  -> servo turns the light OFF, then everything automatic stops (no auto light, no buzzer,
//           dashboard light_on refused). Event "manual" by stop_button.
// Press again -> back to normal.
#define STOP_TURNS_LIGHT_OFF 1

// ---------------------------------------------------------------- identity
#define ROOM_ID     "room-A"
#define GATEWAY_ID  "gw-1"
#define NODE_ID     "node-A"   // devices/{NODE_ID}/health
#define NODE_NUM_ID 1          // NodePacket.node_id that belongs to this room

// ---------------------------------------------------------------- sampling / model
#define SAMPLE_MS        500
#define WINDOW_ROWS      20     // 20 x 500 ms = 10 s window (same as Flame's training)
#define CAM_STALE_MS     2000   // older CAM value -> person_count = -1
#define NODE_STALE_MS    2000   // older node value -> digital_do = 1 (no object)
// The model was trained with door = (digital_do == 0) || (analog_2_raw > 1000).
// We have no TCRT5000 gray sensor, so feed 0 -> door comes from the E18 only.
#define ANALOG_2_RAW_DEFAULT 0

// ---------------------------------------------------------------- cloud timing
#define UPLOAD_EVERY_WINDOWS   1          // 1 reading per 10 s window
#define HEALTH_MS              30000UL
#define CONTROL_POLL_MS        3000UL
#define TOKEN_REFRESH_MS       (55UL * 60UL * 1000UL)
#define NODE_OFFLINE_MS        60000UL
#define HTTP_TIMEOUT_MS        5000
#define TLS_HANDSHAKE_TIMEOUT_S 10
#define BACKOFF_MIN_MS         1000UL
#define BACKOFF_MAX_MS         30000UL
#define LOGIN_MIN_GAP_MS       30000UL    // never call signInWithPassword more often than this
#define CONTROL_MAX_AGE_MS     (5UL * 60UL * 1000UL)   // older control commands: mark done, don't run
#define WIFI_CONNECT_WAIT_MS   15000UL
#define NTP_SERVER             "pool.ntp.org"
#define NTP_VALID_AFTER        1700000000UL   // time() above this = synced

// ---------------------------------------------------------------- actuator / closed loop
#define MANUAL_OVERRIDE_MIN    10
// LDR: measure lamp ON vs OFF with sensor_test mode 2, put the midpoint here.
#define LDR_ON_THRESHOLD       1500   // raw ADC (0..4095) above this = light is on (calibrate!)
#define LDR_INVERT             0      // 1 if your KY-018 wiring reads LOWER when brighter
#define LDR_SAMPLES            8
// Servo: find the angles with sensor_test mode v (o / f / r / + / -).
// Rocker switch: ON and OFF are pressed at different angles. Toggle switch: set both the same.
#define SERVO_ON_ANGLE         60     // angle that presses the switch to ON
#define SERVO_OFF_ANGLE        60     // angle that presses the switch to OFF
#define SERVO_REST_ANGLE       0      // arm away from the switch
#define SERVO_MOVE_MS          350    // time to reach an angle
#define SERVO_MIN_GAP_MS       3000   // never press more often than this
#define LIGHT_VERIFY_WAIT_MS   2000   // wait after a press before reading the LDR
#define LIGHT_FAIL_COOLDOWN_MS 60000  // after light_fail, don't auto-retry the same state for 60 s
#define STOP_DEBOUNCE_LOW_MS   50     // STOP must read LOW continuously this long (and be released before the next press)
#define SERVO_STOP_REST_MS     300    // on STOP: move to rest, wait this long, then detach

// ---------------------------------------------------------------- DHT11
#define DHT_MIN_INTERVAL_MS 2000      // DHT11 must not be read faster than this

// ---------------------------------------------------------------- buffers / RTOS
#define RING_CAPACITY      200        // readings kept in RAM while offline
#define EVENT_QUEUE_LEN    24
#define ESPNOW_QUEUE_LEN   32
#define WDT_TIMEOUT_MS     60000
#define MAX_SENDERS        8          // seq trackers (node + cam ids)
#define SEQ_RESET_MAX      16         // seq below this after going backwards ...
#define SEQ_RESET_SILENT_MS 2000      // ... and sender silent longer than this = sender rebooted

// ---------------------------------------------------------------- secrets
#if __has_include("secrets.h")
#  include "secrets.h"
#else
#  error "src/secrets.h not found - copy src/secrets.example.h to src/secrets.h and fill it in"
#endif
