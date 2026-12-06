// Gateway simulator — writes exactly what the real ESP32-S3 gateway should write.
// Jeen: use this as the reference for paths/payloads (see docs/firebase-schema.md).
//
//   npm run sim                 normal scenario
//   npm run sim -- --fire       room-A flame sensor trips after 30 s
//   npm run sim -- --outage     room-B goes offline for 90 s, then flushes its buffer
//
// Scenario (repeats every 10 min):
//   room-A: 4 people for ~4 min, then 1 person, then empty
//   room-B: nobody inside, lights stuck on (light_fail)
//   + gateway 2026-11-29 fields: sound_level 1/2/3 (room-A gets loud at 3:20-3:40 -> level 3 +
//     noise_alarm), stop/mode/fan_on/cam_online/door_pass, and devices/gw-*/health/modules (room-B: DHT11 broken)
import { ServerValue } from "firebase-admin/database";
import type { ControlCommand, ModuleStatus, Reading, RoomEvent } from "@roomsense/shared";
import { db } from "./fb.ts";

const FIRE = process.argv.includes("--fire");
const OUTAGE = process.argv.includes("--outage");
const ROOMS = ["room-A", "room-B"] as const;
type RoomId = (typeof ROOMS)[number];

const t0 = Date.now();
const nowSec = () => Math.floor(Date.now() / 1000);
const jitter = (n: number) => (Math.random() - 0.5) * n;
const state: Record<RoomId, { seq: number; ir: number; light: boolean; override?: boolean; temp: number; lastMove: number; red: boolean; stop: boolean }> = {
  "room-A": { seq: 0, ir: 0, light: false, temp: 25.5, lastMove: Date.now(), red: false, stop: false },
  "room-B": { seq: 0, ir: 0, light: true, temp: 26.2, lastMove: Date.now() - 20 * 60_000, red: false, stop: false },
};
// same thresholds as gateway config.h (SOUND_YELLOW_DB / SOUND_RED_DB)
const levelOf = (db: number): 1 | 2 | 3 => (db >= 82 ? 3 : db >= 72 ? 2 : 1);

function modules(roomId: RoomId, s: (typeof state)[RoomId], n: number, db: number, ldr: number): Record<string, ModuleStatus> {
  const lvl = levelOf(db);
  return {
    e18_a: { state: "ok", msg: "ปกติ", blocked: false, blocked_s: 0 },
    e18_b: { state: "ok", msg: "ปกติ", blocked: false, blocked_s: 0 },
    counter: { state: "ok", msg: "นับคนเข้า/ออก", people: n },
    pir: { state: "ok", msg: n ? "มีการเคลื่อนไหว" : "ไม่มีการเคลื่อนไหว", motion: n > 0 },
    flame: { state: "off", msg: "ปิดใช้งานใน config.h" },
    sound: lvl === 3 ? { state: "warn", msg: "ดังมาก (ระดับ 3)", level: 3, db } : { state: "ok", msg: lvl === 2 ? "ดัง (ระดับ 2)" : "ปกติ (ระดับ 1)", level: lvl, db },
    ldr: { state: "ok", msg: s.light ? "ไฟเปิด" : "ไฟปิด", ldr, threshold: 1500 },
    dht11: roomId === "room-B" ? { state: "fail", msg: "อ่านไม่ได้เลยตั้งแต่บูต (สาย/ขา/ตัวเสีย)", temp_c: null } : { state: "ok", msg: "ปกติ", temp_c: s.temp },
    servo: s.stop ? { state: "warn", msg: "หยุดฉุกเฉิน (STOP)" } : { state: "ok", msg: "พร้อม" },
    buzzer: s.stop ? { state: "off", msg: "ปิดเสียงระหว่าง STOP" } : { state: "ok", msg: "พร้อม" },
    button: s.stop ? { state: "warn", msg: "กด STOP อยู่: ปิดไฟ + หยุดอัตโนมัติ", stop: true } : { state: "ok", msg: "ปกติ", stop: false },
    camera: { state: "ok", msg: "ส่งข้อมูลอยู่", age_s: 0 },
    wifi: { state: "ok", msg: "ปกติ", rssi: -60 },
  };
}
const buffer: { roomId: RoomId; r: Reading }[] = [];
let outageUntil = 0;

function people(roomId: RoomId, phase: number): number {
  if (roomId === "room-B") return 0;
  return phase < 30 ? 0 : phase < 270 ? 4 : phase < 480 ? 1 : 0;
}

const event = (roomId: string, e: RoomEvent) => db.ref(`rooms/${roomId}/events`).push(e);

async function tick() {
  const phase = Math.floor((Date.now() - t0) / 1000) % 600;
  const elapsed = (Date.now() - t0) / 1000;

  for (const roomId of ROOMS) {
    const s = state[roomId];
    const n = people(roomId, phase);

    // IR in/out events
    if (n > s.ir) for (let i = s.ir; i < n; i++) await event(roomId, { ts: nowSec(), type: "enter", detail: `A->B -> ${i + 1}` });
    if (n < s.ir) for (let i = n; i < s.ir; i++) await event(roomId, { ts: nowSec(), type: "exit" });
    s.ir = n;

    // closed-loop light control (room-B is "stuck on" to demo light_fail)
    if (roomId === "room-A" && s.override === undefined) {
      const want = n > 0;
      if (want !== s.light) {
        s.light = want;
        await event(roomId, { ts: nowSec(), type: want ? "light_on" : "light_off", latency_ms: Math.round(900 + Math.random() * 600) });
      }
    }

    s.temp += n > 0 ? 0.01 : -0.005;
    if (n > 0) s.lastMove = Date.now();
    const loud = roomId === "room-A" && phase >= 200 && phase < 220;
    const soundDb = loud ? Math.round(86 + jitter(4)) : Math.round(n > 0 ? 50 + n * 3 + jitter(6) : 36 + jitter(4));
    const lvl = levelOf(soundDb);
    if (lvl === 3 && !s.red) await event(roomId, { ts: nowSec(), type: "noise_alarm", detail: `level 3, ${soundDb} (>= 82)` });
    s.red = lvl === 3;
    const r: Reading = {
      room_id: roomId,
      ts: nowSec(),
      node_ts: nowSec(),
      people_ai: n,
      ai_conf: n ? +(0.8 + Math.random() * 0.15).toFixed(2) : +(0.9 + Math.random() * 0.08).toFixed(2),
      people_ir: null,
      pir: n > 0,
      light_on: s.light,
      ldr: Math.round(s.light ? 800 + jitter(40) : 120 + jitter(20)),
      temp_c: +(s.temp + jitter(0.2)).toFixed(1),
      humidity: Math.round(58 + jitter(4)),
      sound_db: soundDb,
      sound_level: lvl,
      stop: s.stop,
      fan_on: s.light,
      cam_online: true,
      door_pass: n > 0 && Math.random() < 0.2 ? 1 : 0,
      mode: s.stop ? "paused" : "auto",
      paused_left_s: 0,
      empty_timer_s: null,
      flame: FIRE && roomId === "room-A" && elapsed > 30,
      node_seq: ++s.seq,
      buffered: false,
    };
    // simulate ~1% ESP-NOW packet loss (seq gap) for the PDR metric
    if (Math.random() < 0.01) continue;

    if (roomId === "room-B" && Date.now() < outageUntil) {
      buffer.push({ roomId, r: { ...r, buffered: true } });
      continue;
    }
    // flush buffer after outage (E4 store-and-forward)
    if (roomId === "room-B" && buffer.length) {
      const items = buffer.splice(0);
      const upd: Record<string, unknown> = {};
      for (const b of items) upd[`rooms/${b.roomId}/readings/${b.r.ts}`] = { ...b.r, server_ts: ServerValue.TIMESTAMP };
      await db.ref().update(upd);
      await db.ref(`rooms/${roomId}/events`).push({
        ts: nowSec(), type: "backfill", count: items.length, from: items[0].r.ts, to: items[items.length - 1].r.ts,
      });
      await db.ref("devices/node-B/health/last_outage").set({ from: items[0].r.ts, to: items[items.length - 1].r.ts, backfilled: items.length });
      console.log(`[sim] flushed ${items.length} buffered readings for ${roomId}`);
    }

    const withServerTs = { ...r, server_ts: ServerValue.TIMESTAMP };
    await db.ref().update({
      [`rooms/${roomId}/live`]: withServerTs,
      [`rooms/${roomId}/readings/${r.ts}`]: withServerTs,
      [`devices/node-${roomId.slice(-1)}/health`]: {
        kind: "node", room_id: roomId, online: true, rssi: Math.round(-55 + jitter(10)),
        uptime_s: Math.floor(elapsed), heap_free: 180_000 + Math.round(jitter(4000)), last_seen: r.ts,
        reboots: 0, reconnects: 0,
      },
      // one gateway per room with the per-module report (room-A -> gw-1, room-B -> gw-2)
      [`devices/gw-${roomId === "room-A" ? 1 : 2}/health/modules`]: modules(roomId, s, n, soundDb, r.ldr ?? 0),
      [`devices/gw-${roomId === "room-A" ? 1 : 2}/health/room_id`]: roomId,
    });
  }

  await db.ref("devices/gw-2/health").update({
    kind: "gateway", online: true, rssi: Math.round(-62 + jitter(8)), uptime_s: Math.floor(elapsed),
    heap_free: 150_000 + Math.round(jitter(5_000)), last_seen: nowSec(), buffer_depth: 0, reboots: 0, reconnects: 0,
  });
  await db.ref("devices/gw-1/health").update({
    kind: "gateway", online: true, rssi: Math.round(-60 + jitter(8)), uptime_s: Math.floor(elapsed),
    heap_free: 4_100_000 + Math.round(jitter(50_000)), last_seen: nowSec(), buffer_depth: buffer.length,
    reboots: 0, reconnects: 0,
  });
}

// Gateway side of manual control: listen on control/{room}, execute, ack.
for (const roomId of ROOMS) {
  db.ref(`control/${roomId}`).on("value", async (snap) => {
    const c = snap.val() as ControlCommand | null;
    if (!c || c.done_ms) return;
    const s = state[roomId];
    if (c.cmd === "servo_stop") { s.override = s.light; s.stop = true; }
    else if (c.cmd === "light_on" || c.cmd === "light_off") { s.light = c.cmd === "light_on"; s.override = s.light; }
    const done = Date.now();
    const lat = c.ts_ms ? done - c.ts_ms : null;
    if (c.cmd === "light_on" || c.cmd === "light_off") await event(roomId, { ts: nowSec(), type: c.cmd, reason: "manual", by: c.by });
    await event(roomId, { ts: nowSec(), type: "manual", detail: `cmd ${c.cmd}: ok`, by: c.by,
      reason: c.cmd === "buzzer" ? "remote_buzzer" : c.cmd, ...(lat !== null ? { cmd_latency_ms: lat } : {}) });
    await db.ref(`control/${roomId}`).update({ done_ms: done, result: "ok", cmd_latency_ms: lat });
    console.log(`[sim] ${roomId} executed ${c.cmd} from ${c.by}`);
  });
}

if (OUTAGE) {
  setTimeout(() => { outageUntil = Date.now() + 90_000; console.log("[sim] room-B outage for 90 s"); }, 20_000);
}

console.log(`[sim] gateway simulator running${FIRE ? " (fire in 30 s)" : ""}${OUTAGE ? " (outage at 20 s)" : ""}`);
setInterval(() => tick().catch((e) => console.error("[sim]", e.message)), 5000);
