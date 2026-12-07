# Gateway → Dashboard: สิ่งที่เปลี่ยน (2026-12-06)

สำหรับโช · logic เต็ม: `LOGIC.md` · ทุก field ที่อ่านไม่ได้ส่งเป็น `null` (ไม่ใช่ 0) → แสดง "–"

## 1. `rooms/{roomId}/live` และ `readings/{ts}` (ทุก 10 วิ)

| field | type | ความหมาย | ใหม่? |
|---|---|---|---|
| `people_ai` | int \| null | จำนวนคนจากกล้อง (null = กล้องไม่มีค่า) | |
| `ai_conf` | number 0..1 \| null | ความมั่นใจของกล้อง | |
| `cam_online` | bool | ได้ packet กล้องภายใน 30 วิ | **ใหม่** |
| `pir` | bool \| null | PIR จับการเคลื่อนไหวในรอบ 10 วิ | |
| `door_pass` | int | จำนวนคนผ่านประตู (E18) ในรอบ 10 วิ | **ใหม่** |
| `light_on` | bool | ไฟติดจริงตาม LDR | |
| `fan_on` | bool | relay พัดลม (ตามไฟเสมอ) | |
| `ldr` | int 0..4095 | ค่าแสง (สูง = สว่าง) | |
| `temp_c` | number \| null | °C | |
| `humidity` | int \| null | % | |
| `sound_db` | int 30..100 \| null | ระดับเสียงเทียบ (ไม่ใช่ dB จริง) | |
| `sound_level` | 1 \| 2 \| 3 \| null | 1 เขียว <72 · 2 เหลือง ≥72 · 3 แดง ≥82 | |
| `flame` | bool | ไฟไหม้ | |
| `mode` | `"auto"` \| `"paused"` | พักอัตโนมัติ (ปุ่ม G32 / คำสั่งจากเว็บ) | **ใหม่** |
| `paused_left_s` | int | วินาทีที่เหลือในช่วงพัก (0 เมื่อ auto) | **ใหม่** |
| `empty_timer_s` | int \| null | กล้องไม่เห็นคน: อีกกี่วิจะเช็ค PIR แล้วปิด (null = ไม่ได้จับ) · ตอนนี้จับ 3 วิ | ความหมายเปลี่ยน (เดิม 10 นาที) |
| `stop` | bool | กดปุ่มตัดไฟ G32 อยู่ (ส่วนหนึ่งของ `mode=paused`) | |
| `status` | `"in_use"` \| `"vacant"` | กล้อง online เห็นคน ≥ 1 (กล้อง offline: ไฟติดจาก PIR) | |
| `node_seq` | int \| null | ลำดับ sample | |
| `buffered` | bool | ส่งย้อนหลังหลังเน็ตหลุด | |
| `people_ir` | null | ไม่มีตัวนับแล้ว (E18 ตัวเดียว) ส่ง null เสมอ | เปลี่ยน |
| `power_on`, `ts`, `server_ts`, `node_ts`, `room_id` | | เหมือนเดิม | |

**เลิกส่ง:** `idle_off`, `idle_s` (ไม่มีกฎ no_motion แล้ว)

## 2. `control/{roomId}`

dashboard เขียนเหมือนเดิม `{cmd, by, ts_ms}` · gateway เขียนกลับ:

| field | ความหมาย |
|---|---|
| `done_ms` | server timestamp ตอน gateway รับคำสั่ง (เหมือนเดิม) |
| `result` | **ใหม่**: `ok` · `rate_limited` · `too_old` · `unknown_cmd` · `refused_fire` · `busy` |
| `cmd_latency_ms` | **ใหม่**: `done_ms − ts_ms` (null ถ้าไม่มี ts_ms) |

**cmd ใหม่ `buzzer`**: `{cmd:"buzzer", duration_ms?:number, by, ts_ms}`
- `duration_ms` ไม่ใส่ = 1000 · บีบให้อยู่ 50–3000
- ห่างจากครั้งก่อน < 5 วิ → ไม่ดัง แต่ยังเขียน `done_ms` + `result:"rate_limited"`
- ไม่พักอัตโนมัติ ไม่ยุ่ง relay
- `busy` = ไฟไหม้/เสียงดังกำลังดังอยู่ หรือสวิตช์ตัดไฟ buzzer ปิด

cmd เดิม: `light_on`, `light_off`, `servo_stop` (= ตัดไฟฉุกเฉิน: relay OFF ทันที + พัก 10 นาที)

## 3. events (`events/{roomId}/...`)

| type | ใหม่? | field |
|---|---|---|
| `door_pass` | (มีแล้ว) | detail |
| `light_off_fail` | **ใหม่** | สั่งปิด 2 ครั้งแล้ว LDR ยังสว่าง · reason, by |
| `light_on` | | `latency_ms` = จาก `people_ai ≥ 1` ครั้งแรก (กล้อง offline: PIR) → LDR ยืนยัน · reason `camera` / `pir` / `manual` |
| `light_off` | | reason `camera_empty` / `pir_empty` / `manual` / `fire` |
| `manual` | **เพิ่ม** | gateway ส่ง **ทุกคำสั่งจากเว็บ** แล้ว: reason = `remote_buzzer` / `light_on` / `light_off` / `servo_stop` + `cmd_latency_ms` + `by` · ปุ่ม G32: reason `emergency_stop` / `resume_auto` |

**เลิกส่ง:** `no_motion` · reason `door`, `door_empty`, `no_motion`

> ถ้าเว็บเคย push event `manual` เองตอนกดปุ่ม ตอนนี้จะซ้ำกับของ gateway — ควรเลิกส่งฝั่งเว็บ หรือกรองตาม reason

## 4. `devices/gw-1/health` (ทุก 30 วิ)

มีอยู่แล้ว: `uptime_s`, `rssi`, `heap_free`, `reconnects`, `buffer_depth`, `reboots`, `room_id`, `modules`
**ใหม่:** `pdr` = packet กล้องที่ได้ / ที่ควรได้ (0..1, 4 ตำแหน่ง) · `null` ถ้ายังไม่เคยได้ packet กล้อง
modules: `pir.idle_s` = วินาทีตั้งแต่ PIR ล่าสุด (null = ยังไม่เคย) · `relay_light.paused_left_s` แทน `idle_off`

## 5. เพิ่ม 2026-12-07 (YOLO + บอร์ดกล้องทางสาย UART)

| ที่ | field | ความหมาย |
|---|---|---|
| live / readings | `people_src` | `"yolo"` (นับจาก YOLO บนโน้ตบุ๊ก) · `"board"` (AI บนบอร์ดกล้อง: `people_ai` = 0/1) · `"pir"` (ไม่มีกล้อง, `people_ai` = null) |
| live / readings | `node_online` | บอร์ดกล้องส่ง packet UART ภายใน 10 วิ |
| live / readings | `cam_online` | ตอนนี้ = YOLO บนโน้ตบุ๊กส่งจำนวนคนภายใน 10 วิ |
| live / readings | `temp_c`, `humidity` | มาจาก DHT22 บนบอร์ดกล้อง (null ถ้าบอร์ดกล้อง offline) |
| events | reason ใหม่ | `light_on` reason `board_ai` · `light_off` reason `board_empty` |
| devices/gw-1/health | `pdr` / `node_pdr` | PDR ของบรรทัด YOLO / PDR ของ packet บอร์ดกล้อง |
| devices/node-A/health | `online`, `last_seen`, `pdr`, `rx`, `lost`, `bad`, `link:"uart"` | บอร์ดกล้อง (ไม่มี rssi เพราะเป็นสาย) |
| modules | `sensors` | สถานะบอร์ดกล้อง (UART) · `camera` = YOLO · `dht11` = DHT22 บนบอร์ดกล้อง |
