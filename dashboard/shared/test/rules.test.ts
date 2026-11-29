import { describe, it, expect } from "vitest";
import { conditions, activeConditions, type Snapshot } from "../src/rules.ts";
import { roomStatus, packetDelivery, peopleOf, soundLevel, DEFAULTS } from "../src/logic.ts";
import type { Booking, Reading } from "../src/types.ts";

const NOW = Date.parse("2026-11-20T10:00:00Z");
const sec = (minAgo: number) => Math.floor((NOW - minAgo * 60_000) / 1000);
const ms = (minAgo: number) => NOW - minAgo * 60_000;

const live = (p: Partial<Reading> = {}): Reading => ({
  room_id: "room-A", ts: sec(0.1), people_ai: 0, pir: false, light_on: false,
  temp_c: 25, sound_db: 40, flame: false, ...p,
});
const booking = (p: Partial<Booking> = {}): Booking & { id: string } => ({
  id: "bk1", room_id: "room-A", booked_by: "Pasin", expected: 4,
  start_ms: ms(20), end_ms: ms(-40), ...p,
});
const snap = (p: Partial<Snapshot> = {}): Snapshot => ({
  nowMs: NOW,
  rooms: [{ id: "room-A", name: "ห้อง A", live: live() }],
  devices: [{ id: "gw-1", kind: "gateway", last_seen: sec(0.1) }],
  bookings: [], since: {}, ...p,
});
const types = (s: Snapshot) => activeConditions(s).map((c) => c.type).sort();

describe("alert rules", () => {
  it("quiet free room -> nothing", () => expect(types(snap())).toEqual([]));

  it("fire is critical and immediate", () => {
    const c = conditions(snap({ rooms: [{ id: "room-A", name: "ห้อง A", live: live({ flame: true }) }] }));
    expect(c.find((x) => x.type === "fire")?.severity).toBe("critical");
  });

  it("no-show after 15 min with nobody", () => {
    expect(types(snap({ bookings: [booking()] }))).toEqual(["no_show"]);
  });

  it("no no-show inside grace period", () => {
    expect(types(snap({ bookings: [booking({ start_ms: ms(10) })] }))).toEqual([]);
  });

  it("underused only after held 15 min", () => {
    const rooms = [{ id: "room-A", name: "ห้อง A", live: live({ people_ai: 1, light_on: true }) }];
    const b = [booking()];
    expect(types(snap({ rooms, bookings: b, since: { "underused:bk1": ms(5) } }))).toEqual([]);
    expect(types(snap({ rooms, bookings: b, since: { "underused:bk1": ms(16) } }))).toEqual(["underused"]);
  });

  it("2/4 people is not underused (exactly 50%)", () => {
    const rooms = [{ id: "room-A", name: "ห้อง A", live: live({ people_ai: 2 }) }];
    expect(conditions(snap({ rooms, bookings: [booking()] })).map((c) => c.type)).toEqual([]);
  });

  it("stale room -> offline only", () => {
    const rooms = [{ id: "room-A", name: "ห้อง A", live: live({ ts: sec(2), temp_c: 40 }) }];
    expect(types(snap({ rooms, bookings: [booking()] }))).toEqual(["offline"]);
  });

  it("device offline after 60 s", () => {
    expect(types(snap({ devices: [{ id: "gw-1", kind: "gateway", last_seen: sec(1.5) }] }))).toEqual(["offline"]);
  });

  it("light on in empty room after hold", () => {
    const rooms = [{ id: "room-A", name: "ห้อง A", live: live({ light_on: true }) }];
    expect(types(snap({ rooms, since: { "light_fail:room-A": ms(11) } }))).toEqual(["light_fail"]);
  });

  it("gateway light_fail event raises alert", () => {
    expect(types(snap({ lightFailEvents: { "room-A": ms(1) } }))).toEqual(["light_fail"]);
  });

  it("temp > 30 and sustained noise", () => {
    const rooms = [{ id: "room-A", name: "ห้อง A", live: live({ temp_c: 31, sound_db: 80, people_ai: 3 }) }];
    expect(types(snap({ rooms, since: { "noise_high:room-A": ms(6) } }))).toEqual(["noise_high", "temp_high"]);
  });
});

describe("room status", () => {
  it("covers each card state", () => {
    expect(roomStatus(live(), undefined, NOW)).toBe("free");
    expect(roomStatus(live({ people_ai: 3 }), undefined, NOW)).toBe("in_use");
    expect(roomStatus(live(), booking(), NOW)).toBe("no_show");
    expect(roomStatus(live({ people_ai: 1 }), booking(), NOW)).toBe("underused");
    expect(roomStatus(live({ ts: sec(5) }), undefined, NOW)).toBe("offline");
    expect(roomStatus(null, undefined, NOW)).toBe("offline");
    expect(roomStatus(live({ flame: true, ts: sec(5) }), undefined, NOW)).toBe("fire");
  });

  it("pir alone counts as in use", () => {
    expect(roomStatus(live({ pir: true }), undefined, NOW)).toBe("in_use");
  });
});

describe("helpers", () => {
  it("AI count first, IR fallback", () => {
    expect(peopleOf(live({ people_ai: 2, people_ir: 5 }))).toBe(2);
    expect(peopleOf(live({ people_ai: null, people_ir: 5 }))).toBe(5);
  });

  it("sound levels", () => {
    expect([soundLevel(40), soundLevel(55), soundLevel(70)]).toEqual(["quiet", "talk", "loud"]);
  });

  it("PDR counts gaps and survives reboot", () => {
    expect(packetDelivery([1, 2, 3, 5]).pdr).toBeCloseTo(4 / 5);
    expect(packetDelivery([10, 11, 12, 0, 1, 2]).pdr).toBe(1);
    expect(packetDelivery([1, 1, 2]).received).toBe(2);
  });

  it("defaults match spec", () => {
    expect(DEFAULTS.OFFLINE_SEC).toBe(60);
    expect(DEFAULTS.NO_SHOW_GRACE_MIN).toBe(15);
    expect(DEFAULTS.TEMP_HIGH_C).toBe(30);
  });
});

describe("outage dedupe", () => {
  it("room offline is suppressed when its node is already offline", () => {
    const s = snap({
      rooms: [{ id: "room-A", name: "ห้อง A", live: live({ ts: sec(3) }) }],
      devices: [{ id: "node-A", kind: "node", room_id: "room-A", last_seen: sec(3) }],
    });
    expect(conditions(s).map((c) => c.key)).toEqual(["offline:node-A"]);
  });
});

// ---------- gateway 2026-11-29: noise levels, module status, room issues ----------
import { noiseLevel, roomIssues, gatewayForRoom, moduleCounts } from "../src/logic.ts";
import type { ModuleStatus } from "../src/types.ts";

const mods = (p: Record<string, ModuleStatus> = {}): Record<string, ModuleStatus> => ({
  pir: { state: "ok", msg: "ปกติ" },
  dht11: { state: "ok", msg: "ปกติ" },
  flame: { state: "off", msg: "ปิดใช้งานใน config.h" },
  ...p,
});

describe("noise levels (3 levels)", () => {
  it("gateway sound_level wins over sound_db", () => {
    expect(noiseLevel(live({ sound_level: 3, sound_db: 40 }))).toBe(3);
  });
  it("falls back to sound_db with the gateway thresholds", () => {
    expect([40, 72, 82].map((db) => noiseLevel(live({ sound_db: db })))).toEqual([1, 2, 3]);
    expect(noiseLevel(null)).toBeNull();
  });
  it("level 3 from the gateway alerts at once (no 5 min hold)", () => {
    const rooms = [{ id: "room-A", name: "ห้อง A", live: live({ sound_level: 3, sound_db: 85 }) }];
    expect(types(snap({ rooms }))).toEqual(["noise_high"]);
  });
  it("level 2 is not an alert", () => {
    const rooms = [{ id: "room-A", name: "ห้อง A", live: live({ sound_level: 2, sound_db: 75 }) }];
    expect(types(snap({ rooms, since: { "noise_high:room-A": ms(10) } }))).toEqual([]);
  });
});

describe("module status", () => {
  const gw = (m: Record<string, ModuleStatus>, last = sec(0.1)) =>
    [{ id: "gw-1", kind: "gateway" as const, room_id: "room-A", last_seen: last, modules: m }];

  it("a failed module alerts after it is held 60 s", () => {
    const devices = gw(mods({ dht11: { state: "fail", msg: "อ่านไม่ได้" } }));
    expect(types(snap({ devices }))).toEqual([]);
    expect(types(snap({ devices, since: { "module_fail:gw-1:dht11": ms(2) } }))).toEqual(["module_fail"]);
  });
  it("off / warn modules do not alert", () => {
    const devices = gw(mods({ pir: { state: "warn", msg: "ค้าง?" } }));
    expect(conditions(snap({ devices })).map((c) => c.type)).toEqual([]);
  });
  it("offline gateway: only the offline alert, not its stale modules", () => {
    const devices = gw(mods({ dht11: { state: "fail", msg: "x" } }), sec(5));
    expect(conditions(snap({ devices })).map((c) => c.type)).toEqual(["offline"]);
  });
  it("counts and finds the room's gateway", () => {
    expect(moduleCounts(mods())).toEqual({ ok: 2, warn: 0, fail: 0, off: 1 });
    const ds = [{ id: "gw-1", kind: "gateway" as const, modules: mods() }];
    expect(gatewayForRoom(ds, "room-A")?.id).toBe("gw-1");             // single gateway without room_id
    expect(gatewayForRoom([{ ...ds[0], room_id: "room-B" }], "room-A")).toBeUndefined();
  });
});

describe("room issues", () => {
  it("nothing wrong -> empty", () => expect(roomIssues(live({ sound_level: 1 }), mods(), NOW)).toEqual([]));
  it("lists stop, loud noise and broken modules, worst first", () => {
    const i = roomIssues(live({ stop: true, sound_level: 3 }), mods({ dht11: { state: "fail", msg: "อ่านไม่ได้" } }), NOW);
    expect(i.map((x) => x.level)).toEqual(["high", "high", "medium"]);
    expect(i[2].text).toContain("DHT11");
  });
  it("offline room -> only the offline issue", () => {
    expect(roomIssues(live({ ts: sec(5), sound_level: 3 }), mods(), NOW).map((x) => x.level)).toEqual(["high"]);
  });
  it("idle_off is shown as info", () => {
    expect(roomIssues(live({ idle_off: true }), undefined, NOW)).toEqual([
      { level: "info", text: "💤 ไม่มีการเคลื่อนไหวเกิน 15 นาที — ปิดไฟแล้ว" },
    ]);
  });
});
