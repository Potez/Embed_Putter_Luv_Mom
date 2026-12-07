import { Link } from "react-router-dom";
import {
  peopleOf, roomStatus, toMs, isOffline, noiseLevel, roomIssues, gatewayForRoom, dash, liveModules,
  type DeviceHealth, type Reading, type RoomMeta, type RoomStatus,
} from "@roomsense/shared";
import { useDevices, useLives, useNow, useRoomList, type WithId } from "../hooks.ts";
import { ago, Loading, STATUS, StatusBadge, NoiseMeter, IssueList, ModuleSummary, SoundBadge } from "../ui.tsx";

export default function Overview() {
  const now = useNow(1000);
  const rooms = useRoomList();
  const lives = useLives(rooms?.map((r) => r.id) ?? []);
  const devices = useDevices();

  if (!rooms) return <Loading />;

  const statuses = rooms.map((r) => roomStatus(lives[r.id], now));
  const count = (s: RoomStatus) => statuses.filter((x) => x === s).length;
  const peopleNow = rooms.reduce((a, r) => a + (isOffline(lives[r.id], now) ? 0 : peopleOf(lives[r.id])), 0);
  const nodes = devices ?? [];
  const nodesOnline = nodes.filter((d) => d.last_seen && now - toMs(d.last_seen) < 60_000).length;

  return (
    <>
      <div className="summary">
        <Kpi v={count("free")} l={`${STATUS.free.icon} ห้องว่าง`} />
        <Kpi v={count("in_use")} l={`${STATUS.in_use.icon} ใช้งานอยู่`} />
        <Kpi v={peopleNow} l="👥 คนในห้องตอนนี้" />
        <Kpi v={`${nodesOnline}/${nodes.length}`} l="📡 อุปกรณ์ออนไลน์" />
      </div>

      <div className="rooms">
        {rooms.map((r, i) => (
          <RoomCard key={r.id} room={r} live={lives[r.id]} status={statuses[i]} now={now}
            gateway={gatewayForRoom(devices, r.id)} />
        ))}
      </div>

      <p className="privacy">🔒 ระบบไม่บันทึกหรือส่งภาพจากกล้อง — ส่งขึ้นเฉพาะจำนวนคนที่ AI นับได้บนอุปกรณ์ และวัดเสียงเป็น dB เท่านั้น</p>
    </>
  );
}

function Kpi({ v, l }: { v: number | string; l: string }) {
  return <div className="kpi"><div className="v num">{v}</div><div className="l">{l}</div></div>;
}

function RoomCard({ room, live, status, now, gateway }: {
  room: WithId<RoomMeta>; live: Reading | null | undefined; status: RoomStatus; now: number;
  gateway: (DeviceHealth & { id: string }) | undefined;
}) {
  const people = peopleOf(live);
  const stale = isOffline(live, now);
  const noise = noiseLevel(live);
  const mods = liveModules(gateway?.modules, live);
  const issues = roomIssues(live, mods, now);
  const src = live?.people_ai !== undefined && live?.people_ai !== null ? "กล้อง AI"
    : live?.people_ir !== undefined && live?.people_ir !== null ? "ตัวนับที่ประตู" : null;

  return (
    <Link to={`/room/${room.id}`} className={`room ${STATUS[status].cls}`} aria-label={`${room.name}: ${STATUS[status].label}`}>
      <div className="room-head">
        <div>
          <h2>{room.name}</h2>
          <div className="small muted">ความจุ {room.capacity} ที่นั่ง</div>
        </div>
        <StatusBadge status={status} big />
      </div>

      <div className="people" title="จำนวนคนจริง (AI) / ความจุห้อง">
        <span className="now num">{live && (live.people_ai ?? live.people_ir) != null ? people : "–"}</span>
        <span className="of num">/ {room.capacity}</span>
        <span className="unit">คน (จริง / ความจุ)</span>
      </div>
      {src && <div className="people-src">นับจาก{src}</div>}

      <IssueList issues={issues} max={4} />

      <div className="icons" aria-label="สถานะย่อ">
        <span className={`chip ${live?.fan_on ? "chip-on" : ""}`} title="พัดลม">🌀 {live?.fan_on === undefined ? "–" : live.fan_on ? "เปิด" : "ปิด"}</span>
        <span className={`chip ${live?.cam_online ? "chip-on" : live?.cam_online === false ? "chip-warn" : ""}`} title="กล้อง AI">
          📷 {live?.cam_online === undefined ? "–" : live.cam_online ? "online" : "offline"}
        </span>
        <SoundBadge level={noise} />
      </div>

      <div className="facts">
        <div>{live?.light_on ? "💡 ไฟเปิด" : "🌑 ไฟปิด"}<span className="muted">LDR {dash(live?.ldr)}</span></div>
        <div>🌡️ {dash(live?.temp_c, 1)}°C · 💧 {dash(live?.humidity)}%</div>
        <div>{live?.pir == null ? "🚶 PIR –" : live.pir ? "🚶 PIR ตรวจพบ" : "· PIR ไม่พบ"}</div>
        <div>🚪 ผ่านประตู {dash(live?.door_pass)}</div>
        <div>{live?.stop ? "⛔ ตัดไฟฉุกเฉิน" : live?.mode === "paused" ? `⏸ พักอัตโนมัติ ${dash(live.paused_left_s)} วิ` : live?.mode ? "⚙️ อัตโนมัติ" : "⚙️ –"}</div>
      </div>
      <NoiseMeter level={noise} db={live?.sound_db} />
      <ModuleSummary modules={mods} />

      <div className="updated" style={stale ? { color: "var(--noshow)" } : undefined}>
        {live ? `อัปเดตล่าสุด ${ago(toMs(live.ts), now)}` : "ยังไม่เคยได้รับข้อมูล"}
        {live?.buffered ? " · ข้อมูลจาก buffer" : ""}
      </div>
    </Link>
  );
}
