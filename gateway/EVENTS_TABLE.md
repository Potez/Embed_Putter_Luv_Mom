# RoomSense Gateway — เหตุการณ์ → ระบบทำอะไร

บอร์ด gw-1 / room-A · firmware `gateway/` · อัปเดต 2026-12-06 (logic ใหม่: เปิด/ปิดตามกล้อง + PIR, ประตูแค่นับ)
relay ไฟ G13 + พัดลม G25 (เปิด/ปิดพร้อมกันเสมอ) · ปุ่มตัดไฟ G32 · E18_B G36 · ไม่มี servo · รายละเอียด + บรรทัดโค้ด: `../docs/LOGIC.md`

## แหล่งนับคน (2026-12-07)

1. **YOLO บนโน้ตบุ๊ก** (USB บอร์ด 1, `CAM` ทุก 2 วิ) → `people_ai` = จำนวนคน · reason `camera` / `camera_empty`
2. YOLO เงียบ > 10 วิ → **AI บนบอร์ดกล้อง** (สาย UART G17→G33) → `people_ai` = 0/1 · reason `board_ai` / `board_empty`
3. ทั้งคู่เงียบ > 10 วิ → **PIR อย่างเดียว** · reason `pir` / `pir_empty`

ในตารางด้านล่าง "กล้อง online" = แหล่ง 1 หรือ 2 · "กล้อง offline" = แหล่ง 3 · temp/humidity มาจาก DHT22 บนบอร์ดกล้อง

## ประตู (E18 ตัวเดียว GPIO36 · ไม่นับจำนวนคน · ไม่เปิดไฟ)

| # | เหตุการณ์ | ระบบทำอะไร | Buzzer | ส่งขึ้น cloud |
|---|---|---|---|---|
| 1 | มีคนผ่าน (บัง ≥ 30 ms) | นับเข้า `door_pass` ของรอบ 10 วิ · **ไม่เปิดไฟ** | ติ๊ด 0.2 วิ | event `door_pass` · reading `door_pass` |
| 2 | ยืนบังค้าง | ไม่นับซ้ำ ต้องว่าง ≥ 0.5 วิ ก่อน | — | — |
| 3 | บังค้าง > 30 วิ | สถานะโมดูล "ค้าง" | — | health `modules.e18_b = fail` |

## เปิดไฟ + พัดลม

| # | เหตุการณ์ | ระบบทำอะไร | ส่งขึ้น cloud |
|---|---|---|---|
| 4 | กล้อง online + `people_ai ≥ 1` | relay ON → รอ 1 วิ → LDR เช็ค (ไม่สว่าง → ลองอีก 1 ครั้ง) | `light_on` reason=`camera` + `latency_ms` |
| 5 | กล้อง offline (> 30 วิไม่มี packet) + PIR = 1 | เหมือนข้อ 4 | `light_on` reason=`pir` + `latency_ms` |
| — | ไม่เปิดถ้า | ไฟติดอยู่แล้ว / ไฟไหม้ / อยู่ในช่วงพักอัตโนมัติ (`mode = paused`) | — |

## ปิดไฟ + พัดลม

| # | เหตุการณ์ | ระบบทำอะไร | ส่งขึ้น cloud |
|---|---|---|---|
| 6 | กล้อง online + `people_ai = 0` | เริ่มจับ 3 วิ (`empty_timer_s` นับถอยหลัง) | live `empty_timer_s` |
| 7 | ระหว่างจับ `people_ai ≥ 1` | ยกเลิก | `empty_timer_s = null` |
| 8 | ระหว่างจับ กล้องไม่มีค่า (`people_ai = null`) | หยุดนาฬิกาไว้ (ไม่ยกเลิก ไม่นับต่อ) | — |
| 9 | ครบ 3 วิ (ไม่ดู PIR) | ปิด | `light_off` reason=`camera_empty` |
| 10 | ครบ 30 วิ + PIR = 1 | ไม่ปิด · จับ 3 วิใหม่ (วนไปเรื่อยๆ) | — |
| 11 | กล้อง offline + PIR = 0 ต่อเนื่อง 3 วิ | ปิด | `light_off` reason=`pir_empty` |

## Relay + LDR (closed loop 2 ทาง)

| # | เหตุการณ์ | ระบบทำอะไร | ส่งขึ้น cloud |
|---|---|---|---|
| 12 | เปิด: LDR สว่างภายใน 1 วิ | จบ | `light_on` + reason + attempt |
| 13 | เปิด: 2 ครั้งแล้วยังไม่สว่าง | relay ค้าง ON · ไม่ลองเองอีก 60 วิ | `light_fail` |
| 14 | ปิด: LDR มืดภายใน 1 วิ | จบ | `light_off` + reason + attempt |
| 15 | ปิด: 2 ครั้งแล้วยังสว่าง | relay ค้าง OFF · ไม่ลองเองอีก 60 วิ | **`light_off_fail`** |

## เสียง (KY-037 ค่าเทียบ 30–100)

| # | ระดับ | Buzzer | ส่งขึ้น cloud |
|---|---|---|---|
| 16 | 🟢 < 72 | — | `sound_level` 1 |
| 17 | 🟡 ≥ 72 | 0.5 วิ (ไม่ถี่กว่าทุก 30 วิ) | `sound_level` 2 |
| 18 | 🔴 ≥ 82 | 1 วิ (เหลือง→แดง เตือนทันที) | `sound_level` 3 + event `noise_alarm` |

## ไฟไหม้ (เหนือทุกกฎ · ตอนนี้ `USE_FLAME 0` = ปิดไว้)

| # | เหตุการณ์ | ระบบทำอะไร | Buzzer | ส่งขึ้น cloud |
|---|---|---|---|---|
| 19 | Flame เจอไฟ | ส่ง reading ทันที · relay OFF (แม้ช่วงพัก) · ห้ามเปิดทุกทาง | 0.5/0.5 วิ ต่อเนื่อง ตัดเสียงอื่น | `flame: true` · `light_off` reason=`fire` |
| 20 | ไฟหาย | กลับกฎปกติ | หยุด | `flame: false` |

## ปุ่มและคำสั่ง dashboard (`control/room-A`)

| # | เหตุการณ์ | ระบบทำอะไร | ส่งขึ้น cloud |
|---|---|---|---|
| 21 | กดปุ่ม G32 | relay OFF ทันที + พัก 10 นาที | event `manual` reason=`emergency_stop` · `mode=paused` |
| 22 | กด G32 อีกครั้งระหว่างพัก | กลับโหมดอัตโนมัติ | event `manual` reason=`resume_auto` |
| 23 | `light_on` / `light_off` | relay ทำตาม 1 ครั้ง · **ไม่พัก** กฎกล้อง/PIR ทำงานต่อ (ไฟไหม้ → `light_on` = `refused_fire`) | `light_on`/`light_off` reason=`manual` · event `manual` reason=cmd |
| 24 | `servo_stop` (ตัดไฟฉุกเฉิน) | relay OFF ทันที + พัก 10 นาที | event `manual` reason=`servo_stop` |
| 25 | **`buzzer`** (`duration_ms` 50–3000, ค่าเริ่ม 1000) | ดังตามเวลา · **ไม่พัก ไม่ยุ่ง relay** · ถี่กว่า 5 วิ → ไม่ดัง | event `manual` reason=`remote_buzzer` · `result` = `ok`/`rate_limited`/`busy` |
| 26 | คำสั่งเก่ากว่า 5 นาที | ไม่ทำ | `result: too_old` |
| — | ทุกคำสั่ง | เขียน `done_ms` (server) แล้ว `cmd_latency_ms = done_ms − ts_ms` | `control.result`, `control.cmd_latency_ms`, event `cmd_latency_ms` |

ลำดับ buzzer: ไฟไหม้ > เสียงดัง > remote_buzzer > ประตู

## ระบบและเครือข่าย

| # | เหตุการณ์ | ระบบทำอะไร | ส่งขึ้น cloud |
|---|---|---|---|
| 27 | ทุก 10 วิ | ส่ง reading (ดู `../docs/DASHBOARD_CHANGES.md`) | `rooms/room-A/live` + `readings/{ts}` |
| 28 | ทุก 30 วิ | สถานะบอร์ด + โมดูล + `pdr` กล้อง | `devices/gw-1/health` |
| 29 | Wi-Fi / cloud หลุด | เก็บ reading ในเครื่อง · กฎทั้งหมดยังทำงานบนบอร์ด | — |
| 30 | เน็ตกลับมา | ส่งย้อนหลังครบ ไม่ซ้ำ (`buffered: true`) | event `reconnect`, `backfill` |
| 31 | บอร์ดรีบูต / watchdog | บูตใหม่ นับรีบูต | event `reboot` |
| 32 | บูต | relay ไฟ + พัดลม OFF เป็นอย่างแรก | — |
| 33 | สวิตช์ Panasonic ตัดไฟ buzzer | ไม่ดังทุกกรณี (firmware อ่านไม่ได้) | — |

**เลิกใช้แล้ว (2026-12-06):** เปิดไฟจากประตู, `door_empty`, `no_motion` 15 นาที, RandomForest ตัดสินเปิดไฟ (ยังคำนวณ `power_on` อยู่), `DEMO_MODE`, ฟิลด์ `idle_off`/`idle_s`
