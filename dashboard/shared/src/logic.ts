import type { DeviceHealth, ModuleState, ModuleStatus, NoiseLevel, Reading } from "./types.ts";

export const DEFAULTS = {
  OFFLINE_SEC: 60,
  TEMP_HIGH_C: 30,
  NOISE_HIGH_DB: 70,
  NOISE_MIN: 5,
  LIGHT_EMPTY_MIN: 10,      // light still on with nobody for this long -> light_fail
  DEDUPE_MIN: 10,
  FIRE_RENOTIFY_MIN: 1,
  // noise levels when the gateway does not send sound_level (same numbers as gateway config.h)
  NOISE_YELLOW_DB: 72,
  NOISE_RED_DB: 82,
  MODULE_FAIL_HOLD_SEC: 60, // a module must report "fail" this long before an alert
};
export type Thresholds = typeof DEFAULTS;

/** Device timestamps may be seconds (spec) or ms; normalise to ms. */
export const toMs = (t: number | undefined | null): number =>
  !t ? 0 : t < 1e12 ? t * 1000 : t;

/** AI count is primary; IR in/out count is the fallback. */
export function peopleOf(r: Reading | null | undefined): number {
  if (!r) return 0;
  return Math.max(0, r.people_ai ?? r.people_ir ?? 0);
}

/** Number for display: null / undefined / NaN -> "–" (never show a missing value as 0). */
export function dash(v: number | null | undefined, digits = 0): string {
  return v === null || v === undefined || !Number.isFinite(v) ? "–" : v.toFixed(digits);
}

/** Seconds since the latest reading reached Firebase (server_ts), falling back to the gateway ts. */
export function liveAgeSec(r: Reading | null | undefined, nowMs: number): number | null {
  if (!r) return null;
  const t = r.server_ts ? r.server_ts : toMs(r.ts);
  return t ? Math.max(0, Math.round((nowMs - t) / 1000)) : null;
}

export function isOccupied(r: Reading | null | undefined): boolean {
  return !!r && (peopleOf(r) > 0 || r.pir === true);
}

export function isOffline(r: Reading | null | undefined, nowMs: number, offlineSec = DEFAULTS.OFFLINE_SEC) {
  return !r || nowMs - toMs(r.ts) > offlineSec * 1000;
}

export type SoundLevel = "quiet" | "talk" | "loud";
export function soundLevel(db: number | undefined | null): SoundLevel | null {
  if (db === undefined || db === null) return null;
  return db < 45 ? "quiet" : db < 65 ? "talk" : "loud";
}

/** 3-level noise: the gateway's own decision (sound_level) first, else from sound_db. */
export function noiseLevel(r: Reading | null | undefined, t: Thresholds = DEFAULTS): NoiseLevel | null {
  if (!r) return null;
  if (r.sound_level === 1 || r.sound_level === 2 || r.sound_level === 3) return r.sound_level;
  if (r.sound_db === undefined || r.sound_db === null) return null;
  return r.sound_db >= t.NOISE_RED_DB ? 3 : r.sound_db >= t.NOISE_YELLOW_DB ? 2 : 1;
}

/** Thai label + icon for every module the gateway reports (unknown names fall back to the key). */
export const MODULES: Record<string, { label: string; icon: string }> = {
  e18_a:   { label: "เซนเซอร์ประตู A (นอก)", icon: "🚪" },
  e18_b:   { label: "เซนเซอร์ประตู B (ใน)", icon: "🚪" },
  counter: { label: "ตัวนับคนเข้า/ออก", icon: "🔢" },
  pir:     { label: "PIR ตรวจการเคลื่อนไหว", icon: "🚶" },
  flame:   { label: "เซนเซอร์เปลวไฟ", icon: "🔥" },
  sound:   { label: "เซนเซอร์เสียง KY-037", icon: "🔊" },
  ldr:     { label: "LDR วัดแสง", icon: "💡" },
  dht11:   { label: "DHT11 อุณหภูมิ/ความชื้น", icon: "🌡️" },
  servo:   { label: "Servo กดสวิตช์ไฟ", icon: "🦾" },
  relay_light: { label: "Relay ไฟ LED (G13)", icon: "💡" },
  relay_fan:   { label: "Relay พัดลม (G25)", icon: "🌀" },
  buzzer:  { label: "ลำโพง (buzzer)", icon: "🔔" },
  button:  { label: "ปุ่มตัดไฟ (G32)", icon: "⏹" },
  camera:  { label: "กล้อง AI", icon: "📷" },
  wifi:    { label: "Wi-Fi", icon: "📶" },
  sensors: { label: "บอร์ดกล้อง (UART: AI + DHT22)", icon: "🔌" },
};
export const moduleLabel = (name: string) => MODULES[name]?.label ?? name;
export const moduleIcon = (name: string) => MODULES[name]?.icon ?? "•";

const MODULE_ORDER = Object.keys(MODULES);
/** Modules sorted in a fixed order (known first), as [name, status] pairs. */
export function moduleList(mods: Record<string, ModuleStatus> | undefined): [string, ModuleStatus][] {
  const rank = (n: string) => { const i = MODULE_ORDER.indexOf(n); return i < 0 ? 999 : i; };
  return Object.entries(mods ?? {}).sort((a, b) => rank(a[0]) - rank(b[0]) || a[0].localeCompare(b[0]));
}

/**
 * Modules as the gateway last reported them (every 30 s), with the real-time `live` reading applied on
 * top: a fire shows on the flame card at the same moment as the red banner (live.flame is pushed at once).
 */
export function liveModules(
  mods: Record<string, ModuleStatus> | undefined,
  live: Reading | null | undefined,
): Record<string, ModuleStatus> | undefined {
  if (!mods || !live) return mods;
  const out = { ...mods };
  // The sensor is WORKING when it sees a fire: keep its state (ok, like the gateway reports it) and only
  // change the text + mark the card with `alert` (red card, badge stays "ปกติ").
  if (live.flame === true)
    out.flame = { ...(mods.flame ?? { state: "ok" }), msg: "🔥 ตรวจพบไฟ!", fire_raw: true, alert: true };
  else if (live.flame === false && mods.flame?.fire_raw === true)
    out.flame = { ...mods.flame, msg: "ไม่พบไฟ", fire_raw: false, alert: false };
  return out;
}

export function moduleCounts(mods: Record<string, ModuleStatus> | undefined): Record<ModuleState, number> {
  const c: Record<ModuleState, number> = { ok: 0, warn: 0, fail: 0, off: 0 };
  for (const m of Object.values(mods ?? {})) if (m && m.state in c) c[m.state]++;
  return c;
}

/**
 * The gateway whose modules belong to a room: room_id match first; if no gateway says which
 * room it serves and there is exactly one gateway with modules, use it.
 */
export function gatewayForRoom<T extends DeviceHealth & { id: string }>(devices: T[] | undefined, roomId: string): T | undefined {
  const gws = (devices ?? []).filter((d) => d.kind === "gateway" && d.modules);
  return gws.find((d) => d.room_id === roomId) ?? (gws.length === 1 && !gws[0].room_id ? gws[0] : undefined);
}

export type IssueLevel = "critical" | "high" | "medium" | "low" | "info";
export interface Issue { level: IssueLevel; text: string }

/** Everything wrong with a room right now, worst first (for the room card / detail page). */
export function roomIssues(
  live: Reading | null | undefined,
  modules: Record<string, ModuleStatus> | undefined,
  nowMs: number,
  t: Thresholds = DEFAULTS,
): Issue[] {
  const out: Issue[] = [];
  if (live?.flame) out.push({ level: "critical", text: "🔥 ตรวจพบไฟ!" });
  if (isOffline(live, nowMs, t.OFFLINE_SEC)) {
    out.push({ level: "high", text: live ? `ไม่มีข้อมูลเกิน ${t.OFFLINE_SEC} วินาที` : "ยังไม่เคยได้รับข้อมูล" });
    return out; // stale data: the rest is unknown
  }
  const r = live!;
  if (r.stop) out.push({ level: "high", text: "⛔ ตัดไฟฉุกเฉิน (ปุ่ม G32) — ปิดไฟ + พัดลม และพักระบบอัตโนมัติ" });
  else if (r.mode === "paused") out.push({ level: "info", text: `⏸ หยุดอัตโนมัติ (ตัดไฟฉุกเฉินจากเว็บ) อีก ${r.paused_left_s ?? "–"} วินาที` });
  if (r.cam_online === false && r.node_online === false) out.push({ level: "low", text: "📷 กล้อง + บอร์ดกล้อง offline — ใช้ PIR อย่างเดียว" });
  else if (r.cam_online === false && r.node_online === true) out.push({ level: "info", text: "📷 YOLO offline — ใช้ AI บนบอร์ดกล้อง (มี/ไม่มีคน)" });
  else if (r.cam_online === false && r.node_online === undefined) out.push({ level: "low", text: "📷 กล้อง offline — ใช้ PIR อย่างเดียว" });
  const nl = noiseLevel(r, t);
  if (r.noise_alarm || nl === 3) out.push({ level: "high", text: "🔊 เสียงดังมาก (ระดับ 3) — ลำโพงในห้องกำลังเตือน" });
  else if (nl === 2) out.push({ level: "medium", text: "🟡 เสียงเริ่มดัง (ระดับ 2)" });
  for (const [name, m] of moduleList(modules)) {
    if (m.state === "fail")
      out.push({ level: "medium", text: `${moduleIcon(name)} ${moduleLabel(name)}: ${m.msg}` });
  }
  for (const [name, m] of moduleList(modules)) {
    if (m.state === "warn" && !(name === "sound" && nl) && !(name === "button" && r.stop) && !(name === "servo" && r.stop))
      out.push({ level: "low", text: `${moduleIcon(name)} ${moduleLabel(name)}: ${m.msg}` });
  }
  return out;
}

export type RoomStatus = "fire" | "offline" | "in_use" | "free";

/** Instantaneous status for a room card. */
export function roomStatus(
  live: Reading | null | undefined,
  nowMs: number,
  t: Thresholds = DEFAULTS,
): RoomStatus {
  if (live?.flame) return "fire";
  if (isOffline(live, nowMs, t.OFFLINE_SEC)) return "offline";
  return isOccupied(live) ? "in_use" : "free";
}

// ---------- Metrics (System Health) ----------

/** Packet delivery rate from node_seq values (handles node reboots: seq going backwards starts a new run). */
export function packetDelivery(seqs: number[]): { received: number; expected: number; pdr: number | null } {
  if (seqs.length === 0) return { received: 0, expected: 0, pdr: null };
  let expected = 0;
  const seen = new Set<string>();
  let run = 0, runMin = seqs[0], runMax = seqs[0], prev = seqs[0];
  const closeRun = () => { expected += runMax - runMin + 1; };
  for (const s of seqs) {
    if (s < prev - 5) { closeRun(); run++; runMin = s; runMax = s; } // reboot / reset
    runMin = Math.min(runMin, s);
    runMax = Math.max(runMax, s);
    seen.add(`${run}:${s}`);
    prev = s;
  }
  closeRun();
  return { received: seen.size, expected, pdr: expected ? seen.size / expected : null };
}

export function stats(values: number[]): { mean: number; min: number; max: number; n: number } | null {
  const v = values.filter((x) => Number.isFinite(x));
  if (!v.length) return null;
  return { mean: v.reduce((a, b) => a + b, 0) / v.length, min: Math.min(...v), max: Math.max(...v), n: v.length };
}

/** sensor -> cloud latency per reading, ms (needs node_ts and server_ts). */
export function sensorToCloudMs(r: Reading): number | null {
  if (!r.node_ts || !r.server_ts) return null;
  const d = r.server_ts - toMs(r.node_ts);
  return d >= 0 && d < 10 * 60_000 ? d : null; // ignore clock garbage
}

export function hourKey(ms: number): string {
  const d = new Date(ms);
  const p = (n: number) => String(n).padStart(2, "0");
  return `${d.getFullYear()}${p(d.getMonth() + 1)}${p(d.getDate())}${p(d.getHours())}`;
}
