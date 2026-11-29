import type { ReactNode } from "react";
import {
  moduleCounts, moduleIcon, moduleLabel, moduleList,
  type Issue, type ModuleState, type ModuleStatus, type NoiseLevel, type RoomStatus, type Severity, type SoundLevel,
} from "@roomsense/shared";

// Colour + icon + text together, never colour alone (spec §5).
export const STATUS: Record<RoomStatus, { label: string; icon: string; cls: string }> = {
  free:      { label: "ว่าง",       icon: "🟢", cls: "st-free" },
  in_use:    { label: "ใช้งาน",     icon: "🔵", cls: "st-inuse" },
  underused: { label: "ใช้ไม่คุ้ม",  icon: "🟡", cls: "st-under" },
  no_show:   { label: "No-show",   icon: "🔴", cls: "st-noshow" },
  offline:   { label: "Offline",   icon: "⚫", cls: "st-offline" },
  fire:      { label: "ตรวจพบไฟ!", icon: "🔥", cls: "st-fire" },
};

export const SEVERITY: Record<Severity, { label: string; cls: string }> = {
  critical: { label: "วิกฤต", cls: "sev-critical" },
  high:     { label: "สูง",   cls: "sev-high" },
  medium:   { label: "กลาง",  cls: "sev-medium" },
  low:      { label: "ต่ำ",   cls: "sev-low" },
  info:     { label: "ข้อมูล", cls: "sev-info" },
};

export const SOUND: Record<SoundLevel, string> = { quiet: "🤫 เงียบ", talk: "💬 พูดคุย", loud: "📢 ดัง" };

export function StatusBadge({ status, big }: { status: RoomStatus; big?: boolean }) {
  const s = STATUS[status];
  return <span className={`badge ${s.cls} ${big ? "badge-big" : ""}`}><span aria-hidden>{s.icon}</span> {s.label}</span>;
}

export function SevBadge({ sev }: { sev: Severity }) {
  return <span className={`badge ${SEVERITY[sev].cls}`}>{SEVERITY[sev].label}</span>;
}

export function ago(ms: number, now: number): string {
  const s = Math.max(0, Math.round((now - ms) / 1000));
  if (s < 60) return `${s} วินาทีที่แล้ว`;
  if (s < 3600) return `${Math.floor(s / 60)} นาทีที่แล้ว`;
  if (s < 86400) return `${Math.floor(s / 3600)} ชม.ที่แล้ว`;
  return `${Math.floor(s / 86400)} วันที่แล้ว`;
}

export const fmtTime = (ms: number) => new Date(ms).toLocaleTimeString("th-TH", { hour: "2-digit", minute: "2-digit" });
export const fmtDate = (ms: number) => new Date(ms).toLocaleDateString("th-TH", { day: "numeric", month: "short" });
export const fmtDateTime = (ms: number) => `${fmtDate(ms)} ${fmtTime(ms)}`;

export function minsLeft(endMs: number, now: number) {
  const m = Math.max(0, Math.round((endMs - now) / 60000));
  return m >= 60 ? `${Math.floor(m / 60)} ชม. ${m % 60} นาที` : `${m} นาที`;
}

export function Card({ title, children, actions }: { title?: ReactNode; children: ReactNode; actions?: ReactNode }) {
  return (
    <section className="panel">
      {(title || actions) && <header className="panel-head"><h2>{title}</h2>{actions}</header>}
      {children}
    </section>
  );
}

export function Loading() {
  return <div className="muted pad">กำลังโหลด…</div>;
}

export function Empty({ children }: { children: ReactNode }) {
  return <div className="muted pad center">{children}</div>;
}

export function downloadCsv(filename: string, rows: (string | number | boolean | null | undefined)[][]) {
  const esc = (v: unknown) => {
    const s = v === null || v === undefined ? "" : String(v);
    return /[",\n]/.test(s) ? `"${s.replace(/"/g, '""')}"` : s;
  };
  // BOM so Excel opens Thai text correctly
  const blob = new Blob(["﻿" + rows.map((r) => r.map(esc).join(",")).join("\n")], { type: "text/csv;charset=utf-8" });
  const a = document.createElement("a");
  a.href = URL.createObjectURL(blob);
  a.download = filename;
  a.click();
  URL.revokeObjectURL(a.href);
}

/** Recharts colours read from CSS tokens so charts follow light/dark theme. */
export const chartColor = (name: string) =>
  getComputedStyle(document.documentElement).getPropertyValue(`--${name}`).trim() || "#888";

// ---------- noise: 3 levels (gateway sound_level) ----------
export const NOISE: Record<NoiseLevel, { label: string; cls: string }> = {
  1: { label: "ระดับ 1 · ปกติ", cls: "noise-1" },
  2: { label: "ระดับ 2 · ดัง", cls: "noise-2" },
  3: { label: "ระดับ 3 · ดังมาก!", cls: "noise-3" },
};

/** Three segments that light up green / yellow / red, plus the text (never colour alone). */
export function NoiseMeter({ level, db }: { level: NoiseLevel | null; db?: number }) {
  return (
    <div className={`noise ${level ? NOISE[level].cls : ""}`} role="meter" aria-valuemin={1} aria-valuemax={3}
      aria-valuenow={level ?? undefined} aria-label={level ? `เสียง ${NOISE[level].label}` : "เสียง: ไม่มีข้อมูล"}>
      <span className="noise-bars" aria-hidden>
        {[1, 2, 3].map((i) => <i key={i} className={level && i <= level ? `on n${i}` : ""} />)}
      </span>
      <span>🔊 {level ? NOISE[level].label : "–"}</span>
      {db !== undefined && <span className="muted small num">({Math.round(db)})</span>}
    </div>
  );
}

// ---------- problems right now ----------
const ISSUE_CLS: Record<Issue["level"], string> = {
  critical: "sev-critical", high: "sev-high", medium: "sev-medium", low: "sev-low", info: "sev-info",
};

export function IssueList({ issues, max }: { issues: Issue[]; max?: number }) {
  if (!issues.length) return <div className="issues ok">✅ ทุกอย่างปกติ</div>;
  const shown = max ? issues.slice(0, max) : issues;
  return (
    <ul className="issues">
      {shown.map((i, k) => <li key={k} className={ISSUE_CLS[i.level]}>{i.text}</li>)}
      {max && issues.length > max && <li className="muted small">และอีก {issues.length - max} รายการ</li>}
    </ul>
  );
}

// ---------- module status ----------
export const MODULE_STATE: Record<ModuleState, { label: string; icon: string; cls: string }> = {
  ok:   { label: "ปกติ", icon: "🟢", cls: "st-free" },
  warn: { label: "เตือน", icon: "🟡", cls: "st-under" },
  fail: { label: "เสีย", icon: "🔴", cls: "st-noshow" },
  off:  { label: "ปิดอยู่", icon: "⚪", cls: "st-offline" },
};

/** "11 ปกติ · 1 เตือน · 1 เสีย" */
export function ModuleSummary({ modules }: { modules?: Record<string, ModuleStatus> }) {
  if (!modules) return <span className="muted small">โมดูล: ยังไม่มีรายงาน</span>;
  const c = moduleCounts(modules);
  return (
    <span className="small">
      โมดูล: {(["ok", "warn", "fail", "off"] as ModuleState[]).filter((k) => c[k]).map((k) => (
        <span key={k} className="mod-count">{MODULE_STATE[k].icon} {c[k]} {MODULE_STATE[k].label}</span>
      ))}
    </span>
  );
}

const SKIP_KEYS = new Set(["state", "msg"]);
const fmtVal = (v: unknown) =>
  v === null || v === undefined ? "–" : typeof v === "boolean" ? (v ? "ใช่" : "ไม่") : String(v);

export function ModuleGrid({ modules }: { modules?: Record<string, ModuleStatus> }) {
  const list = moduleList(modules);
  if (!list.length) return <Empty>gateway ยังไม่ได้รายงานสถานะโมดูล</Empty>;
  return (
    <div className="modules">
      {list.map(([name, m]) => {
        const st = MODULE_STATE[m.state] ?? MODULE_STATE.off;
        const vals = Object.entries(m).filter(([k]) => !SKIP_KEYS.has(k));
        return (
          <div key={name} className={`module mod-${m.state}`}>
            <div className="module-head">
              <strong>{moduleIcon(name)} {moduleLabel(name)}</strong>
              <span className={`badge ${st.cls}`}>{st.icon} {st.label}</span>
            </div>
            <div className="small">{m.msg}</div>
            {vals.length > 0 && (
              <div className="small muted num">{vals.map(([k, v]) => `${k} ${fmtVal(v)}`).join(" · ")}</div>
            )}
          </div>
        );
      })}
    </div>
  );
}
