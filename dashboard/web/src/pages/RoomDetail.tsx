import { useEffect, useMemo, useState, type ReactNode } from "react";
import { Link, useParams } from "react-router-dom";
import { ref, serverTimestamp, set } from "firebase/database";
import {
  ComposedChart, LineChart, Line, Area, AreaChart, XAxis, YAxis, Tooltip, CartesianGrid, ResponsiveContainer, Legend,
} from "recharts";
import {
  roomStatus, toMs, noiseLevel, roomIssues, gatewayForRoom, dash, liveAgeSec, liveModules, DEFAULTS,
  type ControlCmd, type ControlCommand, type Reading,
} from "@roomsense/shared";
import { auth, db } from "../firebase.ts";
import { useAlerts, useDevices, useEvents, useNow, useReadings, useRoomList, useValue } from "../hooks.ts";
import {
  Card, chartColor, Empty, fmtTime, Loading, SevBadge, StatusBadge, IssueList, ModuleGrid, ModuleSummary,
  StatTile, SoundBadge, eventText,
} from "../ui.tsx";

const RANGES = [{ h: 3, l: "3 ชม." }, { h: 12, l: "12 ชม." }, { h: 24, l: "24 ชม." }];

/** Average readings into fixed buckets so charts stay light. On/off series = 1 if on at any point. */
function bucketize(readings: Reading[], bucketSec: number) {
  const m = new Map<number, Reading[]>();
  for (const r of readings) {
    const k = Math.floor(toMs(r.ts) / 1000 / bucketSec) * bucketSec * 1000;
    (m.get(k) ?? m.set(k, []).get(k)!).push(r);
  }
  const avg = (xs: (number | null | undefined)[]) => {
    const v = xs.filter((x): x is number => typeof x === "number");
    return v.length ? Math.round((v.reduce((a, b) => a + b, 0) / v.length) * 10) / 10 : null;
  };
  const any = (xs: (boolean | null | undefined)[]) =>
    xs.some((x) => x === true) ? 1 : xs.some((x) => x === false) ? 0 : null;
  return [...m.entries()].sort((a, b) => a[0] - b[0]).map(([t, rs]) => ({
    t,
    people: avg(rs.map((r) => (r.people_ai ?? r.people_ir ?? null))),
    temp: avg(rs.map((r) => r.temp_c)),
    hum: avg(rs.map((r) => r.humidity)),
    sound: avg(rs.map((r) => r.sound_db)),
    ldr: avg(rs.map((r) => r.ldr)),
    light: any(rs.map((r) => r.light_on)),
    fan: any(rs.map((r) => r.fan_on)),
    pir: any(rs.map((r) => r.pir)),
  }));
}

export default function RoomDetail() {
  const { id = "" } = useParams();
  const now = useNow(1000);
  const [hours, setHours] = useState(3);
  const from = useMemo(() => Date.now() - hours * 3_600_000, [hours]);

  const rooms = useRoomList();
  const room = rooms?.find((r) => r.id === id);
  const live = useValue<Reading>(`rooms/${id}/live`, [id]);
  const readings = useReadings(id, from);
  const events = useEvents(id, Math.floor(from / 1000));
  const alertsSince = useMemo(() => Date.now() - 86_400_000, []);
  const alerts = useAlerts(alertsSince);
  const control = useValue<ControlCommand>(`control/${id}`, [id]);
  const devices = useDevices();
  const gateway = gatewayForRoom(devices, id);
  const modules = liveModules(gateway?.modules, live);   // fire shows on the flame card in real time

  const data = useMemo(() => bucketize(readings ?? [], Math.max(30, Math.round((hours * 3600) / 240))), [readings, hours]);
  const status = roomStatus(live, now);

  if (rooms && !room) return <Empty>ไม่พบห้อง {id}</Empty>;
  if (!room) return <Loading />;

  const timeline = [
    ...(events ?? []).map((e) => ({ t: toMs(e.ts), node: <>{eventText(e)}{e.by ? <span className="muted"> — {e.by}</span> : null}</>, key: e.id })),
    ...(alerts ?? []).filter((a) => a.room_id === id && a.created_ms >= from).map((a) => ({ t: a.created_ms, node: <><SevBadge sev={a.severity} /> {a.message}</>, key: a.id })),
  ].sort((a, b) => b.t - a.t).slice(0, 200);

  const axis = <XAxis dataKey="t" type="number" domain={[from, now]} scale="time" tickFormatter={fmtTime} fontSize={12} />;

  return (
    <div className="stack">
      <div className="page-head">
        <div className="row">
          <Link to="/" className="btn btn-sm">← ภาพรวม</Link>
          <h1>{room.name}</h1>
          <StatusBadge status={status} big />
        </div>
        <div className="row">
          {RANGES.map((r) => (
            <button key={r.h} className={`btn btn-sm ${hours === r.h ? "btn-primary" : ""}`} onClick={() => setHours(r.h)}>{r.l}</button>
          ))}
        </div>
      </div>

      <NowCard live={live} now={now} />

      <div className="grid grid-2">
        <Controls roomId={id} lightOn={!!live?.light_on} control={control} now={now} />
        <Card title="ปัญหาตอนนี้">
          <IssueList issues={roomIssues(live, modules, now)} />
        </Card>
      </div>

      <Card title="สถานะอุปกรณ์ทุกตัวในห้อง" actions={<span className="small muted">{gateway ? `${gateway.id} · ` : ""}<ModuleSummary modules={modules} /></span>}>
        <ModuleGrid modules={modules} />
      </Card>

      <Card title="จำนวนคน (กล้อง AI)">
        {readings === undefined ? <Loading /> : !data.length ? <Empty>ยังไม่มีข้อมูลในช่วงนี้</Empty> : (
          <ResponsiveContainer width="100%" height={240}>
            <ComposedChart data={data} margin={{ top: 8, right: 8, left: -16, bottom: 0 }}>
              <CartesianGrid stroke={chartColor("c-grid")} vertical={false} />
              {axis}
              <YAxis allowDecimals={false} fontSize={12} />
              <Tooltip labelFormatter={(t) => fmtTime(Number(t))} formatter={(v) => [`${v} คน`, "คน"]} />
              <Line type="stepAfter" dataKey="people" stroke={chartColor("c-people")} strokeWidth={2} dot={false} connectNulls={false} isAnimationActive={false} />
            </ComposedChart>
          </ResponsiveContainer>
        )}
      </Card>

      <Card title="ไฟ / พัดลม / PIR (เปิด–ปิด)">
        {readings === undefined ? <Loading /> : !data.length ? <Empty>ยังไม่มีข้อมูลในช่วงนี้</Empty> : (
          <div className="strips">
            <OnOffStrip data={data} k="light" label="💡 ไฟ" color="c-light" from={from} now={now} />
            <OnOffStrip data={data} k="fan" label="🌀 พัดลม" color="c-fan" from={from} now={now} />
            <OnOffStrip data={data} k="pir" label="🚶 PIR" color="c-pir" from={from} now={now} showAxis />
          </div>
        )}
      </Card>

      <div className="grid grid-2">
        <Card title="แสง (LDR)">
          <ResponsiveContainer width="100%" height={220}>
            <LineChart data={data} margin={{ top: 8, right: 8, left: -8, bottom: 0 }}>
              <CartesianGrid stroke={chartColor("c-grid")} vertical={false} />
              {axis}
              <YAxis fontSize={12} domain={["auto", "auto"]} />
              <Tooltip labelFormatter={(t) => fmtTime(Number(t))} formatter={(v) => [v, "LDR"]} />
              <Line name="LDR" dataKey="ldr" stroke={chartColor("c-ldr")} dot={false} isAnimationActive={false} />
            </LineChart>
          </ResponsiveContainer>
          <p className="small muted" style={{ margin: "6px 0 0" }}>ค่าสูง = สว่าง · บอร์ดถือว่าไฟติดเมื่อเกิน 1540</p>
        </Card>
        <Card title="อุณหภูมิ / ความชื้น">
          <ResponsiveContainer width="100%" height={220}>
            <LineChart data={data} margin={{ top: 8, right: 8, left: -16, bottom: 0 }}>
              <CartesianGrid stroke={chartColor("c-grid")} vertical={false} />
              {axis}
              <YAxis yAxisId="t" fontSize={12} domain={["auto", "auto"]} />
              <YAxis yAxisId="h" orientation="right" fontSize={12} domain={[0, 100]} />
              <Tooltip labelFormatter={(t) => fmtTime(Number(t))} />
              <Legend />
              <Line yAxisId="t" name="อุณหภูมิ °C" dataKey="temp" stroke={chartColor("c-temp")} dot={false} isAnimationActive={false} />
              <Line yAxisId="h" name="ความชื้น %" dataKey="hum" stroke={chartColor("c-hum")} dot={false} isAnimationActive={false} />
            </LineChart>
          </ResponsiveContainer>
        </Card>
        <Card title="ระดับเสียง">
          <ResponsiveContainer width="100%" height={220}>
            <ComposedChart data={data} margin={{ top: 8, right: 8, left: -16, bottom: 0 }}>
              <CartesianGrid stroke={chartColor("c-grid")} vertical={false} />
              {axis}
              <YAxis fontSize={12} domain={[20, 100]} />
              <Tooltip labelFormatter={(t) => fmtTime(Number(t))} formatter={(v) => [v, "เสียง (30–100)"]} />
              <Area dataKey="sound" stroke={chartColor("c-sound")} fill={chartColor("c-sound")} fillOpacity={0.15} isAnimationActive={false} />
            </ComposedChart>
          </ResponsiveContainer>
          <p className="small muted" style={{ margin: "6px 0 0" }}>≥ {DEFAULTS.NOISE_YELLOW_DB} ดัง · ≥ {DEFAULTS.NOISE_RED_DB} ดังมาก (ค่าเทียบจากเซนเซอร์ ไม่ใช่ dB จริง)</p>
        </Card>
      </div>

      <Card title="ไทม์ไลน์เหตุการณ์">
        {events === undefined ? <Loading /> : !timeline.length ? <Empty>ยังไม่มีเหตุการณ์</Empty> : (
          <ul className="timeline">
            {timeline.map((e) => (
              <li key={e.key}><time>{fmtTime(e.t)}</time><span>{e.node}</span></li>
            ))}
          </ul>
        )}
      </Card>
    </div>
  );
}

/** One 0/1 step band (light / fan / PIR). */
function OnOffStrip({ data, k, label, color, from, now, showAxis }: {
  data: Record<string, number | null>[]; k: string; label: string; color: string; from: number; now: number; showAxis?: boolean;
}) {
  return (
    <div className="strip">
      <span className="strip-label small">{label}</span>
      <ResponsiveContainer width="100%" height={showAxis ? 52 : 30}>
        <AreaChart data={data} margin={{ top: 2, right: 8, left: 0, bottom: 0 }}>
          <XAxis dataKey="t" type="number" domain={[from, now]} scale="time" tickFormatter={fmtTime} fontSize={11} hide={!showAxis} />
          <YAxis domain={[0, 1]} hide />
          <Tooltip labelFormatter={(t) => fmtTime(Number(t))} formatter={(v) => [v === 1 ? "เปิด / มี" : v === 0 ? "ปิด / ไม่มี" : "–", label]} />
          <Area type="stepAfter" dataKey={k} stroke={chartColor(color)} fill={chartColor(color)} fillOpacity={0.5} connectNulls={false} isAnimationActive={false} />
        </AreaChart>
      </ResponsiveContainer>
    </div>
  );
}

/** Big "right now" card from rooms/{id}/live. Missing values show "–", never 0. */
function NowCard({ live, now }: { live: Reading | null | undefined; now: number }) {
  if (live === undefined) return <Card title="สถานะตอนนี้"><Loading /></Card>;
  const age = liveAgeSec(live, now);
  const offline = age === null || age > DEFAULTS.OFFLINE_SEC;
  const conf = typeof live?.ai_conf === "number" ? `ความมั่นใจ ${Math.round(live.ai_conf * 100)}%` : null;
  const camOnline = live?.cam_online;
  const SRC: Record<string, string> = { yolo: "นับจาก YOLO", board: "AI บนบอร์ดกล้อง (มี/ไม่มีคน)", pir: "ไม่มีกล้อง ใช้ PIR" };
  const src = live?.people_src ? SRC[live.people_src] : null;
  const lvl = noiseLevel(live);
  const paused = live?.mode === "paused";
  const has = (v: unknown) => v !== undefined && v !== null;

  return (
    <Card title="สถานะตอนนี้" actions={
      <span className={`small ${offline ? "offline-note" : "muted"}`}>
        {age === null ? "ยังไม่เคยได้รับข้อมูล" : `อัปเดตล่าสุด ${age} วิที่แล้ว`}{offline && age !== null ? " · ⚫ บอร์ด offline" : ""}
      </span>}>
      {live?.flame && <div className="fire-banner" role="alert">🔥 แจ้งเตือนไฟไหม้! ตัดไฟ + พัดลมแล้ว</div>}
      {!live?.flame && live?.noise_alarm && <div className="fire-banner" role="alert">🔊 เสียงดังมาก! ลำโพงในห้องกำลังเตือนจนกว่าจะเงียบ</div>}
      {has(live?.empty_timer_s) && (
        <div className="empty-timer">👀 ไม่เห็นคน จะปิดไฟในอีก <strong className="num">{live!.empty_timer_s}</strong> วิ</div>
      )}
      <div className={`stats ${offline ? "stats-stale" : ""}`}>
        <StatTile icon="👥" label="คนในห้อง" value={dash(live?.people_ai)} unit="คน"
          sub={<>{src ?? "–"} · {conf ?? "–"}<br />📷 YOLO {camOnline === undefined ? "–" : camOnline ? "online" : "offline"} · 🔌 บอร์ดกล้อง {live?.node_online === undefined ? "–" : live.node_online ? "online" : "offline"}</>}
          tone={live?.people_src === "pir" ? "warn" : undefined} />
        <StatTile icon="💡" label="ไฟ" value={live ? (live.light_on ? "เปิด" : "ปิด") : "–"} sub={`LDR ${dash(live?.ldr)}`}
          tone={live?.light_on ? "ok" : "off"} />
        <StatTile icon="🌀" label="พัดลม" value={has(live?.fan_on) ? (live!.fan_on ? "เปิด" : "ปิด") : "–"}
          tone={live?.fan_on ? "ok" : "off"} />
        <StatTile icon="🌡️" label="อุณหภูมิ" value={dash(live?.temp_c, 1)} unit="°C" />
        <StatTile icon="💧" label="ความชื้น" value={dash(live?.humidity)} unit="%" />
        <StatTile icon="🔊" label="เสียง" value={dash(live?.sound_db)} sub={<SoundBadge level={live?.noise_alarm ? 3 : lvl} />}
          tone={live?.noise_alarm || lvl === 3 ? "bad" : lvl === 2 ? "warn" : undefined} />
        <StatTile icon="🚶" label="PIR" value={has(live?.pir) ? (live!.pir ? "มีการเคลื่อนไหว" : "ไม่มี") : "–"} />
        <StatTile icon="🚪" label="คนผ่านประตู (10 วิล่าสุด)" value={dash(live?.door_pass)} unit="ครั้ง" />
        <StatTile icon="🔥" label="ไฟไหม้" value={live ? (live.flame ? "แจ้งเตือน!" : "ปกติ") : "–"} tone={live?.flame ? "bad" : "ok"} />
        <StatTile icon={paused ? "⏸" : "⚙️"} label="โหมด"
          value={!live?.mode ? "–" : paused ? "พักอัตโนมัติ" : "อัตโนมัติ"}
          sub={paused ? <>อีก <span className="num">{dash(live?.paused_left_s)}</span> วิ{live?.stop ? " · ตัดไฟฉุกเฉินที่บอร์ด" : ""}</> : undefined}
          tone={paused ? "warn" : undefined} />
      </div>
    </Card>
  );
}

const CMD_LABEL: Record<ControlCmd, string> = {
  light_on: "เปิดไฟ + พัดลม", light_off: "ปิดไฟ + พัดลม", servo_stop: "ตัดไฟฉุกเฉิน", buzzer: "เรียกในห้อง",
};
const RESULT_TEXT: Record<string, string> = {
  rate_limited: "⚠️ กดถี่เกินไป (ต้องเว้น 5 วิ)", too_old: "⚠️ คำสั่งเก่าเกิน 5 นาที ไม่ได้ทำ",
  unknown_cmd: "⚠️ gateway ไม่รู้จักคำสั่งนี้", refused_fire: "⛔ ไม่เปิดไฟเพราะไฟไหม้", busy: "⚠️ ลำโพงกำลังเตือนอย่างอื่นอยู่",
};
const BUZZ_COOLDOWN_MS = 5000;

function Controls({ roomId, lightOn, control, now }: {
  roomId: string; lightOn: boolean; control: ControlCommand | null | undefined; now: number;
}) {
  const [busy, setBusy] = useState(false);
  const [buzzUntil, setBuzzUntil] = useState(0);
  const [error, setError] = useState<string | null>(null);
  const who = auth.currentUser?.email ?? "staff";

  const send = async (cmd: ControlCmd) => {
    if (cmd === "servo_stop" && !confirm("ยืนยัน: ตัดไฟฉุกเฉิน?\nไฟ + พัดลมจะดับทันที และระบบอัตโนมัติจะหยุด 10 นาที")) return;
    setBusy(true);
    setError(null);
    if (cmd === "buzzer") setBuzzUntil(Date.now() + BUZZ_COOLDOWN_MS);
    try {
      // ts_ms = server time, so cmd_latency_ms (done_ms - ts_ms) is measured on one clock.
      // The gateway writes the "manual" event itself (with cmd_latency_ms), so none is pushed here.
      await set(ref(db, `control/${roomId}`), {
        cmd, by: who, ts_ms: serverTimestamp(), ...(cmd === "buzzer" ? { duration_ms: 1000 } : {}),
      });
    } catch (e) {
      setError(`ส่งคำสั่งไม่สำเร็จ: ${(e as Error).message}`);
    } finally { setBusy(false); }
  };

  // re-render when the buzzer cooldown ends
  const [, tick] = useState(0);
  useEffect(() => {
    if (buzzUntil <= Date.now()) return;
    const t = setTimeout(() => tick((x) => x + 1), buzzUntil - Date.now() + 50);
    return () => clearTimeout(t);
  }, [buzzUntil]);
  const buzzLeft = Math.max(0, Math.ceil((buzzUntil - now) / 1000));
  const buzzDisabled = busy || buzzUntil > Date.now();

  let state: ReactNode = null;
  if (control) {
    const label = CMD_LABEL[control.cmd] ?? control.cmd;
    if (!control.done_ms) state = <>⏳ กำลังส่ง… <strong>{label}</strong></>;
    else {
      const lat = typeof control.cmd_latency_ms === "number" ? control.cmd_latency_ms
        : typeof control.ts_ms === "number" ? control.done_ms - control.ts_ms : null;
      const bad = control.result && control.result !== "ok" ? RESULT_TEXT[control.result] ?? control.result : null;
      state = bad
        ? <>{bad} — <strong>{label}</strong></>
        : <>✅ ทำแล้ว{lat !== null && lat >= 0 ? ` (${(lat / 1000).toFixed(1)} วิ)` : ""} — <strong>{label}</strong></>;
    }
  }

  return (
    <Card title="ควบคุมด้วยมือ" actions={<span className="small muted">{lightOn ? "💡 ไฟเปิดอยู่" : "🌑 ไฟปิดอยู่"}</span>}>
      <div className="row controls">
        <button className="btn" disabled={busy} onClick={() => send("light_on")}>💡 เปิดไฟ + พัดลม</button>
        <button className="btn" disabled={busy} onClick={() => send("light_off")}>🌑 ปิดไฟ + พัดลม</button>
        <button className="btn" disabled={buzzDisabled} onClick={() => send("buzzer")}>
          🔔 เรียกในห้อง{buzzLeft > 0 ? ` (${buzzLeft})` : ""}
        </button>
        <button className="btn btn-emergency" disabled={busy} onClick={() => send("servo_stop")}>⛔ ตัดไฟฉุกเฉิน</button>
      </div>
      <p className="small muted" style={{ margin: "8px 0 0" }}>เปิด/ปิด = สั่งครั้งเดียว ระบบอัตโนมัติ (กล้อง/PIR) ทำงานต่อ · ตัดไฟฉุกเฉิน = ปิดทันที + หยุดอัตโนมัติ 10 นาที · เรียกในห้อง = ลำโพงดัง 1 วิ</p>
      {error && <p className="small error" style={{ margin: "8px 0 0" }}>{error}</p>}
      {state && (
        <p className="small" style={{ margin: "8px 0 0" }} aria-live="polite">
          {state} <span className="muted">· โดย {control!.by}</span>
        </p>
      )}
    </Card>
  );
}
