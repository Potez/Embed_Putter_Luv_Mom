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
  people_ir?: number | null;
  pir?: boolean;
  light_on?: boolean;
  ldr?: number;
  temp_c?: number;
  humidity?: number;
  sound_db?: number;
  flame?: boolean;
  status?: string;          // optional hint from gateway; dashboard derives its own
  node_seq?: number;
  buffered?: boolean;
  // ---- added by the gateway 2026-11-29 (firmware/gateway/README.md §8)
  sound_level?: NoiseLevel; // 1 green / 2 yellow / 3 red, decided on the board (also drives the buzzer)
  stop?: boolean;           // emergency STOP latched: light off, automation + buzzer disabled
  idle_off?: boolean;       // nobody moved for 15 min -> light turned off by the servo
  idle_s?: number;          // seconds since the last motion / door activity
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
  | "no_motion";            // no motion for 15 min, light turned off, count reset

/** rooms/{roomId}/events/{pushId} */
export interface RoomEvent {
  ts: number;               // seconds
  type: EventType;
  detail?: string;
  by?: string;              // who pressed a manual control
  latency_ms?: number;      // e.g. person detected -> light confirmed on
}

/** control/{roomId} — dashboard writes, gateway listens and clears/acks */
export interface ControlCommand {
  cmd: "light_on" | "light_off" | "servo_stop";
  by: string;
  ts_ms: number;
  done_ms?: number;         // gateway sets when executed
}

/** bookings/{bookingId} */
export interface Booking {
  room_id: string;
  booked_by: string;
  title?: string;
  expected: number;
  start_ms: number;
  end_ms: number;
  created_by?: string;
  created_ms?: number;
  result?: BookingResult;   // written by worker after the booking ends
}

export interface BookingResult {
  peak: number;
  avg: number;              // avg people across the booking
  util_pct: number;         // avg / expected * 100
  no_show: boolean;
  computed_ms: number;
}

export type Severity = "critical" | "high" | "medium" | "low" | "info";

/** alerts/{alertId} */
export interface Alert {
  key: string;              // dedupe key, e.g. "no_show:-Nbk123"
  type: AlertType;
  severity: Severity;
  room_id: string | null;
  message: string;
  value?: string;           // measured value, human readable
  created_ms: number;
  resolved_ms?: number;
  ack_by?: string;
  ack_ms?: number;
  channels?: string[];      // where it was sent: web, telegram, email
}

export type AlertType =
  | "fire" | "no_show" | "underused" | "light_fail" | "offline"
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
