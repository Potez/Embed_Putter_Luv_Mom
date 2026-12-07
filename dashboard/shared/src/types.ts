// Firebase Realtime Database schema (see docs/firebase-schema.md).
// Times: device `ts` fields are Unix SECONDS (as in the spec); everything the
// dashboard/worker writes uses Unix MILLISECONDS and is suffixed `_ms`.

/** gateway -> cloud. Written to rooms/{roomId}/live (PUT) and rooms/{roomId}/readings/{ts} (PUT). */
export interface Reading {
  room_id: string;
  ts: number;               // gateway time, seconds
  node_ts?: number;         // node time, seconds (for sensor->cloud latency)
  server_ts?: number;       // ms, set by Firebase: {".sv":"timestamp"}
  people_ai?: number | null;
  ai_conf?: number | null;  // 0..1
  people_ir?: number | null; // null since 2026-12-06 (single door sensor, no counter)
  pir?: boolean | null;
  light_on?: boolean;
  ldr?: number | null;
  temp_c?: number | null;
  humidity?: number | null;
  sound_db?: number | null;
  flame?: boolean;
  status?: string;          // optional hint from gateway; dashboard derives its own
  node_seq?: number | null;
  buffered?: boolean;
  power_on?: boolean;       // RandomForest output (logged, no longer decides anything)
  // ---- added by the gateway 2026-11-29 (firmware/gateway/README.md §8)
  sound_level?: NoiseLevel | null; // 1 green / 2 yellow / 3 red, decided on the board (also drives the buzzer)
  stop?: boolean;           // cut-off button G32 latched (part of mode "paused")
  // ---- added by the gateway 2026-12-06 (firmware docs/DASHBOARD_CHANGES.md)
  fan_on?: boolean;         // fan relay (switched together with the light relay)
  empty_timer_s?: number | null; // camera sees nobody: seconds until the PIR check / light off (null = not timing)
  cam_online?: boolean;     // YOLO update within 10 s. Otherwise, the gateway prefers camera-board AI before PIR.
  door_pass?: number;       // people who passed the door sensor in this 10 s window
  mode?: "auto" | "paused"; // automation paused by the cut-off button or a dashboard command
  paused_left_s?: number;   // seconds left in the pause (0 in auto)
  // ---- 2026-12-07: people source chain YOLO (laptop) -> camera-board AI (UART, 0/1) -> PIR
  node_online?: boolean;    // camera board UART packet within 10 s
  people_src?: "yolo" | "board" | "pir" | null; // where people_ai came from (pir = no count)
  noise_alarm?: boolean;    // noise level 3 alarm running on the board (buzzer rhythm, like fire)
}

/** 1 = green (normal), 2 = yellow (loud), 3 = red (too loud -> buzzer on the board) */
export type NoiseLevel = 1 | 2 | 3;

export interface RoomMeta {
  name: string;
  capacity: number;
  order?: number;
}

export type EventType =
  | "enter" | "exit" | "light_on" | "light_off" | "light_fail"
  | "manual" | "reboot" | "reconnect" | "backfill"
  | "noise_alarm"           // sound reached level 3, buzzer beeped
  | "no_motion"             // (removed from the gateway 2026-12-06, old data only)
  | "door_pass"             // 2026-12-04: door sensor B only (A removed) - someone passed, direction unknown
  | "light_off_fail";       // 2026-12-06: light still bright after 2 OFF tries (LDR)

/** rooms/{roomId}/events/{pushId} */
export interface RoomEvent {
  ts: number;               // seconds
  type: EventType;
  detail?: string;
  by?: string;              // who pressed a manual control
  latency_ms?: number;      // light_on: people_ai >= 1 (or PIR) -> LDR confirmed on
  reason?: string;          // light_on/off: camera, camera_empty, pir, pir_empty, manual, fire
                            // manual: emergency_stop, resume_auto, remote_buzzer, light_on, light_off, servo_stop
  cmd_latency_ms?: number;  // manual from a dashboard command: done_ms - ts_ms
}

/** control/{roomId} — dashboard writes, gateway listens and clears/acks */
export interface ControlCommand {
  cmd: ControlCmd;
  by: string;
  ts_ms: number;            // server timestamp (written as serverTimestamp())
  duration_ms?: number;     // cmd "buzzer": 50..3000, default 1000
  done_ms?: number;         // gateway sets when executed (server timestamp)
  result?: ControlResult;   // gateway sets with done_ms
  cmd_latency_ms?: number | null; // gateway: done_ms - ts_ms
}
/** servo_stop = "ตัดไฟฉุกเฉิน" (relays off now + automation paused 10 min) */
export type ControlCmd = "light_on" | "light_off" | "servo_stop" | "buzzer";
export type ControlResult = "ok" | "rate_limited" | "too_old" | "unknown_cmd" | "refused_fire" | "busy";

export type Severity = "critical" | "high" | "medium" | "low" | "info";

/** alerts/{alertId} */
export interface Alert {
  key: string;              // dedupe key, e.g. "light_fail:room-A"
  type: AlertType;
  severity: Severity;
  room_id: string | null;
  message: string;
  value?: string;           // measured value, human readable
  created_ms: number;
  resolved_ms?: number;
  ack_by?: string;
  ack_ms?: number;
  channels?: string[];      // where it was sent: web, telegram, discord, email
}

export type AlertType =
  | "fire" | "light_fail" | "offline"
  | "temp_high" | "noise_high" | "recovered"
  | "module_fail";          // a sensor / actuator on a gateway reports state "fail"

/** devices/{deviceId}/health — gateway writes raw, worker adds derived metrics */
export interface DeviceHealth {
  kind: "gateway" | "node";
  room_id?: string;
  online?: boolean;
  rssi?: number;
  uptime_s?: number;
  heap_free?: number;
  last_seen?: number;       // seconds
  reboots?: number;
  reconnects?: number;
  buffer_depth?: number;
  pdr?: number | null;      // gateway: YOLO count lines received / expected · node: UART packets (0..1)
  node_pdr?: number | null; // gateway: camera-board UART packets received / expected (0..1)
  last_outage?: { from: number; to: number; backfilled: number }; // seconds
  local?: boolean;          // node: sensors are wired to the gateway itself
  modules?: Record<string, ModuleStatus>; // gateway: one entry per sensor / actuator
}

export type ModuleState = "ok" | "warn" | "fail" | "off";

/** devices/{gatewayId}/health/modules/{name} — e18_a, e18_b, counter, pir, flame, sound, ldr, dht11, servo, buzzer, button, camera, wifi */
export interface ModuleStatus {
  state: ModuleState;
  msg: string;              // Thai, written by the gateway
  [value: string]: unknown; // module specific values (ldr, db, people, rssi ...)
}

/** stats/{roomId}/hourly/{YYYYMMDDHH} — worker aggregates for Reports */
export interface HourStat {
  hour_ms: number;
  samples: number;
  occupied: number;         // samples with someone present
  people_sum: number;
  light_empty: number;      // samples with light on and nobody present
  sample_sec: number;       // median spacing between samples (to convert counts to time)
}
