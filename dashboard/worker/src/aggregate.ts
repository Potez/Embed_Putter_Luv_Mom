// Hourly stats for the Reports page.
import {
  hourKey, isOccupied, peopleOf, toMs,
  type HourStat, type Reading,
} from "@roomsense/shared";
import { db } from "./fb.ts";
import { cache } from "./alerts.ts";

async function readingsBetween(roomId: string, fromMs: number, toMs_: number): Promise<Reading[]> {
  const s = await db.ref(`rooms/${roomId}/readings`)
    .orderByKey()
    .startAt(String(Math.floor(fromMs / 1000)))
    .endAt(String(Math.floor(toMs_ / 1000)))
    .get();
  return Object.values((s.val() ?? {}) as Record<string, Reading>);
}

export function hourStat(hourMs: number, readings: Reading[]): HourStat {
  const ts = readings.map((r) => toMs(r.ts)).sort((a, b) => a - b);
  const gaps = ts.slice(1).map((t, i) => (t - ts[i]) / 1000).filter((g) => g > 0 && g < 300).sort((a, b) => a - b);
  return {
    hour_ms: hourMs,
    samples: readings.length,
    occupied: readings.filter(isOccupied).length,
    people_sum: readings.reduce((a, r) => a + peopleOf(r), 0),
    light_empty: readings.filter((r) => r.light_on && !isOccupied(r)).length,
    sample_sec: gaps.length ? gaps[Math.floor(gaps.length / 2)] : 5,
  };
}

export async function aggregateHour(roomId: string, anyMsInHour: number) {
  const d = new Date(anyMsInHour);
  d.setMinutes(0, 0, 0);
  const start = d.getTime();
  const readings = await readingsBetween(roomId, start, start + 3_600_000 - 1);
  if (!readings.length) return;
  await db.ref(`stats/${roomId}/hourly/${hourKey(start)}`).set(hourStat(start, readings));
}

/** Recompute the current and previous hour for every room (idempotent). */
export async function aggregateRecent(now = Date.now()) {
  for (const roomId of Object.keys(cache.meta)) {
    await aggregateHour(roomId, now);
    await aggregateHour(roomId, now - 3_600_000);
  }
}

/** After a buffer flush, re-aggregate every hour the backfilled data touched. */
export async function aggregateRange(roomId: string, fromSec: number, toSec: number) {
  for (let t = toMs(fromSec); t <= toMs(toSec) + 3_600_000; t += 3_600_000) await aggregateHour(roomId, t);
}
