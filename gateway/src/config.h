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
// Board 1 pin map 2026-12-06 (hole a7..a19). G12 = free, DO NOT USE (strapping pin).
// No servo any more. The buzzer mute is a hardware switch (Panasonic, in the buzzer + line): no GPIO.
// 2026-12-08: ONE relay on G25 now switches the light AND the fan together (relay on G13 removed).
// To go back to two relays: RELAY_LIGHT_PIN 13 and SINGLE_RELAY 0.
#define SINGLE_RELAY    1
#define RELAY_LIGHT_PIN 25  // (was 13) relay -> light + fan, OUTPUT, jumper L = active-LOW
#define RELAY_FAN_PIN   25  // same relay (SINGLE_RELAY 1)
#define RELAY_ACTIVE_LOW 1  // Jumper L: OUTPUT LOW turns the relay on. INPUT (high impedance) is off at boot and at runtime.
#define STOP_BTN_PIN    32  // ZX-SWITCH01 cut-off button (a15), INPUT_PULLUP, active-low, interrupt
#define PIN_DHT11     33   // DHT (a14) - only if USE_DHT 1. G33 is now LINK_RX_PIN (camera board UART)
// 2026-12-07: the DHT22 moved to the camera board; temp/humidity arrive in its UART packet.
#define USE_DHT       0

// ---- links into this board (2026-12-07, docs/LOGIC.md "data path")
// 1) laptop YOLO over USB (Serial, 115200): "CAM <count> <conf> [seq]\n" every 2 s
//    -> injected as a CamPacket (same rules as a real ESP-NOW camera)
// 2) camera board over a UART wire (Serial2 RX = GPIO33, GND shared, 115200):
//    "N,<node_id>,<seq>,<presence 0/1>,<conf 0..100>,<temp_c|nan>,<humidity|nan>*<XX>\n" every 2 s
//    XX = hex XOR of every byte before '*'. ESP-NOW was dropped: the camera board has ~128 KB RAM
//    left after the frame buffer + TFLite arena, not enough for the Wi-Fi stack.
#define LINK_RX_PIN        33     // 2026-12-07: G39 picks up ADC glitches (ESP32 errata) -> unreadable; G33 is free (DHT moved)
#if USE_DHT && (PIN_DHT11 == LINK_RX_PIN)
#  error "G33 is the camera-board UART RX: set USE_DHT 0 or move the DHT"
#endif
#define LINK_BAUD          115200
#define CAMNODE_ID         1
#define CAMNODE_OFFLINE_MS 10000UL  // no valid UART packet this long = camera board offline
#define PIN_LDR       35   // (a16) must be ADC1 (ADC2 does not work while Wi-Fi is on)
#define PIN_LED       2
#define PIN_E18_A     39   // NOT USED (E18_A removed)
#define PIN_E18_B     36   // SP (a19): E18 inside,  active-low, input-only: 10k pull-up to 3V3 (a40)
#define USE_SERVO     0    // 0 = relays switch the light (servo code kept under #if USE_SERVO)
#define PIN_SERVO     -1   // no servo connected (G12 must stay free)
#define PIN_PIR       26   // HC-SR501, HIGH = motion
#define PIN_FLAME     27   // IR flame DO, active-low
#define PIN_KY037     34   // KY-037 AO (ADC1)
#define PIN_BUZZER    14   // active buzzer, HIGH = on

// 0 = read E18/PIR/flame/KY-037 on THIS board (no ESP-NOW node). 1 = take them from NodePacket.
#ifndef USE_REMOTE_NODE
#define USE_REMOTE_NODE 0
#endif
#define USE_E18_A   0      // A removed (only one E18, on GPIO36 = B) -> B-only "someone passed" mode, no counting
#define USE_E18_B   1      // B inside the door (GPIO36). Needs 10k pull-up -> 3V3. A+B = people counting
#define USE_E18     1      // 0 = door sensors ignored (door=0, no counting)
// B-only mode: B blocked >= DOOR_PASS_BLOCK_MS -> "someone passed": 1 beep + light on (reason door) +
// event "door_pass". Standing in the beam does not repeat it; B must be clear DOOR_PASS_REARM_MS first.
#define DOOR_PASS_BLOCK_MS   30
#define DOOR_PASS_REARM_MS   500
#define DOOR_COUNTING        (USE_E18 && USE_E18_A && USE_E18_B)
#if USE_E18_A && (PIN_E18_A == LINK_RX_PIN)
#  error "GPIO39 is the camera-board UART RX: E18_A cannot use it"
#endif
#define USE_FLAME   1      // 2026-12-07: ON (pot tuned, G27 tested with flame_scan)
#define FIRE_CLEAR_MS 5000 // flame gone this long -> relay_light status back to "ok" (fire cut-off is not a relay fault)

// 1 = scan + verbose Wi-Fi status at boot (see wifi_diag.cpp). 0 = plain WiFi.begin().
#define WIFI_DIAG   1
#define WIFI_DIAG_WAIT_MS 20000UL

// ================================================================ ROOM BEHAVIOUR (tune on the real board)
// ---- people counter: E18_A outside, E18_B inside. A then B = enter (+1), B then A = exit (-1), never < 0
#define DOOR_POLL_MS         5        // door sensors are polled this often (a person crosses in ~0.3-1 s)
#define DOOR_PAIR_WINDOW_MS  1500     // 2nd beam must break within this after the 1st, else no count
#define DOOR_STUCK_MS        30000UL  // a beam blocked longer than this = sensor stuck (module status)


// ---- buzzer on PIN_BUZZER, driven by a BUZZER_TONE_HZ PWM signal at BUZZER_VOLUME_PCT duty.
// 2 kHz sounds on both an active buzzer (chopped) and a passive one (a 2 kHz tone); lower duty = quieter.
// Priority when sounds collide: fire > noise > remote_buzzer (dashboard) > door. A higher one cuts a lower one; a lower one
// requested while a higher one plays is dropped (not queued).
#define BUZZER_TONE_HZ       2000
#define BUZZER_VOLUME_PCT    50
#define BEEP_DOOR_MS         200      // enter = 1 beep, exit = 2 beeps
#define BEEP_DOOR_GAP_MS     200
#define BEEP_NOISE_YELLOW_MS 500      // noise level 2
#define BEEP_NOISE_RED_MS    1000     // (unused since 2026-12-07: level 3 = continuous alarm below)
// noise level 3 alarm (2026-12-07, "like the fire alarm"): rhythm until it is quiet again, live.noise_alarm=true,
// immediate reading + event noise_alarm once per episode. Lights / fan are NOT cut. Fire still wins.
#define BEEP_NOISE_ALARM_ON_MS  300
#define BEEP_NOISE_ALARM_OFF_MS 300
#define NOISE_CLEAR_MS          3000  // below level 3 this long -> alarm over
#define BEEP_FIRE_ON_MS      500      // fire: on/off rhythm until the flame is gone
#define BEEP_FIRE_OFF_MS     500
// dashboard cmd "buzzer" (control/{roomId}): duration_ms optional, clamped; never more often than the gap
#define REMOTE_BUZZ_DEFAULT_MS 1000
#define REMOTE_BUZZ_MIN_MS     50
#define REMOTE_BUZZ_MAX_MS     3000
#define REMOTE_BUZZ_MIN_GAP_MS 5000UL  // closer -> not played, control.result = "rate_limited"

// ---- noise: 3 levels from the KY-037 relative level (sound_db, 30..100 scale, NOT real dB)
//   level 1 green : sound_db <  SOUND_YELLOW_DB
//   level 2 yellow: sound_db >= SOUND_YELLOW_DB
//   level 2 yellow -> buzzer BEEP_NOISE_YELLOW_MS
//   level 3 red    -> buzzer BEEP_NOISE_RED_MS + event "noise_alarm"
//   at most one alert per SOUND_ALARM_COOLDOWN_MS, except yellow -> red escalation (alerts at once)
// Quiet room read ~66 on 2026-11-19 -> calibrate with sensor_test mode 3 (quiet / talk / clap).
#define SOUND_SAMPLES        100      // KY-037: 100 x 0.5 ms = 50 ms window, loudness = max - min
#define SOUND_DEBUG          1        // print "[sound] dc= p2p= level=" every 1 s (calibration)
#define SOUND_YELLOW_DB      72
#define SOUND_RED_DB         82
#define SOUND_ALARM_COOLDOWN_MS 30000UL

// ---- light + fan rules (2026-12-06, see docs/LOGIC.md). The door (E18) never switches the light.
// Camera ONLINE (a CamPacket within CAM_OFFLINE_MS):
//   ON : people_ai >= 1                                    (reason "camera")
//   OFF: people_ai = 0 -> EMPTY_CHECK_MS timer; people_ai >= 1 cancels it; when it runs out:
//        PIR = 0 -> OFF (reason "camera_empty") · PIR = 1 -> start the timer again
//        people_ai unknown (no fresh CamPacket) -> the timer is frozen (not cancelled, not counting)
// Camera OFFLINE: PIR only
//   ON : PIR = 1                                           (reason "pir")
//   OFF: PIR = 0 continuously for PIR_EMPTY_OFF_MS         (reason "pir_empty")
// Never ON while there is a fire or the automation is paused (button / dashboard command).
// RandomForest still runs (Reading.power_on) but no longer decides anything.
#define USE_MODEL_WHEN_CAM_ONLINE 0
#define CAM_OFFLINE_MS       10000UL  // no YOLO count (CAM line / CamPacket) this long = YOLO offline -> board AI / PIR
#define EMPTY_CHECK_MS       3000UL   // 2026-12-07: camera sees 0 people this long -> off (PIR ignored while a camera is online)
#define PIR_EMPTY_OFF_MS     3000UL   // 2026-12-07: 3 s (was 30). camera offline: PIR LOW this long -> off
#define AUTO_ON_RETRY_MS     5000     // auto light-on request at most this often
#define AUTO_OFF_RETRY_MS    3000     // auto light-off request at most this often (was 10 s)

// ---- cut-off button (STOP_BTN_PIN, ISR -> queue, debounced in the actuator task)
// Press -> both relays OFF at once + automation paused MANUAL_OVERRIDE_MIN + event manual reason=emergency_stop
// Press again during that pause -> automation back on + event manual reason=resume_auto
#define STOP_DEBOUNCE_MS     50       // button must read LOW this long (and be released before the next press)

// ---------------------------------------------------------------- identity
#define ROOM_ID     "room-A"
#define GATEWAY_ID  "gw-1"
#define NODE_ID     "node-A"   // devices/{NODE_ID}/health
#define NODE_NUM_ID 1          // NodePacket.node_id that belongs to this room

// ---------------------------------------------------------------- sampling / model
#define SAMPLE_MS        500
#define WINDOW_ROWS      20     // 20 x 500 ms = 10 s window (same as Flame's training)
#define CAM_STALE_MS     5000   // older CAM value -> person_count = -1 (laptop sends every 2 s)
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
// Calibrated 2026-12-06 with sensor_test: raw ~2620 light OFF, ~2490 light ON (brighter = LOWER raw).
// After LDR_INVERT the value is 4095-raw: OFF ~1475, ON ~1605 -> threshold in the middle (1540).
// Margin is small (~65 each side, noise ~20): point the LDR at the LED and re-measure if possible.
#define LDR_ON_THRESHOLD       1540   // (after invert) above this = light is on
#define LDR_INVERT             1      // this KY-018 wiring reads LOWER when brighter
#define LDR_SAMPLES            8
// Servo: find the angles with sensor_test mode v (o / f / r / + / -).
// Rocker switch: ON and OFF are pressed at different angles. Toggle switch: set both the same.
#define SERVO_ON_ANGLE         100    // angle that presses the switch to ON
#define SERVO_OFF_ANGLE        100    // angle that presses the switch to OFF
#define SERVO_REST_ANGLE       0      // arm away from the switch
#define SERVO_MOVE_MS          450    // time to reach an angle
#define SERVO_MIN_GAP_MS       3000   // never press more often than this
#if USE_SERVO
#define LIGHT_VERIFY_WAIT_MS   2000   // wait after a servo press before reading the LDR
#else
#define LIGHT_VERIFY_WAIT_MS   1000   // relay switched -> wait 1 s -> LDR must agree (else retry once -> light_fail)
#endif
#define LIGHT_FAIL_COOLDOWN_MS 0      // 2026-12-07: unused (a light_fail no longer blocks switching)
#define SERVO_STOP_REST_MS     300    // on servo_stop: move to rest, wait this long, then detach

// ---------------------------------------------------------------- DHT11
#define DHT_MIN_INTERVAL_MS 2000      // DHT11 / DHT22 must not be read faster than this
// 2026-12-06: sensor replaced by a DHT22 on the same pin (G33). Reading a DHT22 as DHT11 gives
// garbage (~0.5 C / 19 %), so the type must match the part. Health module key stays "dht11".
// DHT_AUTO: read as DHT22; if that is missing or implausible, read as DHT11 (and remember which works).
// Table says DHT11, the part tested on 2026-12-06 was a DHT22 -> auto-detect covers both.
#define DHT_AUTO 0          // value for DHT_TYPE: auto-detect
#define DHT_TYPE DHT_AUTO   // or DHT11 / DHT22 to force one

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
