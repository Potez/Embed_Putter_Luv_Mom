# RoomSense — Logic + Data path (ตามโค้ดจริง 2026-12-07)

ห้อง room-A · บอร์ด 1 = gateway gw-1 (`gateway/src/`) · บอร์ด 2 = บอร์ดกล้อง (`cam_live/src/`) ·
สคริปต์โน้ตบุ๊ก `cam_live/tools/yolo_link.py` · ตัวเลขทั้งหมดอยู่ใน `gateway/src/config.h`
ตารางเหตุการณ์แบบย่อ: `gateway/EVENTS_TABLE.md` · field ที่ dashboard ใช้: `DASHBOARD_CHANGES.md`

## 0. Data path

```
บอร์ด 2 (กล้อง OV7670, core 2.0.17)                       โน้ตบุ๊ก
  ├─ USB 921600: ภาพ RGB565 ──────────────────────────────▶ yolo_link.py ─ YOLOv8n person conf ≥ 0.4
  │                                                          median 5 เฟรม → "CAM <n> <conf> <seq>" ทุก 2 วิ
  │                                                                │ USB 115200
  └─ UART TX G17 ─▶ (สาย) ─▶ บอร์ด 1 RX G33 ◀───────────────────┘
     "N,1,<seq>,<presence>,<conf>,<temp>,<hum>*XX" ทุก 2 วิ        บอร์ด 1 (gateway, core 3.x, Wi-Fi)
     presence = AI บนบอร์ด (TFLite, 0/1) · DHT22 บน G4               ├─ PIR/E18/KY-037/LDR/Flame/ปุ่ม/relay
                                                                    └─ HTTPS ─▶ Firebase ─▶ dashboard
```

| ทาง | สาย / พอร์ต | รูปแบบ | โค้ด |
|---|---|---|---|
| ภาพ → โน้ตบุ๊ก | USB บอร์ด 2 (`usbserial-0001`) 921600 | `s` → `FRAME …` + `DET …` | `cam_live/src/main.cpp` (loop) |
| YOLO → gateway | USB บอร์ด 1 (`usbserial-4`) 115200 | `CAM <count> <conf 0..1> <seq>\n` ทุก 2 วิ | `yolo_link.py` → `link_rx.cpp:35` (`handleCam`) → `espnow_rx.cpp:159` (`espnow_inject_cam`) |
| บอร์ด 2 → gateway | UART: บอร์ด 2 **G17 (TX)** → บอร์ด 1 **G33 (RX)** + **GND ร่วม**, 115200 | `N,<id>,<seq>,<presence -1/0/1>,<conf>,<temp|nan>,<hum|nan>*XX\n` (XX = XOR ทุกไบต์ก่อน `*`) ทุก 2 วิ | `cam_live/src/main.cpp:69` (`sendLinkPacket`) → `link_rx.cpp:55` (`handleNode`) |
| DHT22 | บอร์ด 2 **G4** (+ 3V3, GND, 10k pull-up ถ้าโมดูลไม่มี) | ใน packet `N` | `cam_live/src/main.cpp:19` · บอร์ด 1 `USE_DHT 0` (`config.h:41`) |

**ทำไมเปลี่ยนจาก ESP-NOW เป็นสาย UART:** บอร์ดกล้องไม่มี PSRAM หลังจองบัฟเฟอร์ภาพ + TFLite arena (~81 KB)
เหลือ heap ~128 KB ซึ่งไม่พอสำหรับ Wi-Fi stack (ต้องใช้ ~50–100 KB + บัฟเฟอร์) เปิด Wi-Fi แล้วเสี่ยงกล้อง init ไม่ขึ้น
หรือรีบูตวน สาย UART ใช้ RAM แค่ไม่กี่ร้อยไบต์ และยังมี seq + checksum ให้วัด PDR ได้เหมือนเดิม
ส่วนจำนวนคนหลายคนต้องใช้ YOLO ซึ่งรันบน ESP32 ไม่ได้ จึงให้โน้ตบุ๊กนับแล้วส่งเข้า gateway ทาง USB

**ออนไลน์ / offline**
- YOLO online = ได้ `CAM` ภายใน 10 วิ (`CAM_OFFLINE_MS`, `config.h:134`) · ค่า `people_ai` ใช้ได้ถ้าไม่เก่ากว่า 5 วิ (`CAM_STALE_MS`, `config.h:154`)
- ขา RX: เดิมวางแผนใช้ G39 แต่ G36/G39 มี glitch LOW สั้นๆ ทุกครั้งที่อ่าน ADC (KY-037/LDR ~100 ครั้ง/วิ) จึงได้ noise ~400 ไบต์/วิ
  และอ่านไม่ได้เลย → ย้ายไป **G33** (ว่างเพราะ DHT ย้ายไปบอร์ดกล้อง · G16 ใช้ไม่ได้เพราะจมใต้บอร์ดบน breadboard)
- บอร์ดกล้อง online = packet `N` ที่ checksum ถูกภายใน 10 วิ (`CAMNODE_OFFLINE_MS`, `config.h:53`)
- PDR: YOLO = จาก seq ของบรรทัด `CAM` (health `pdr`) · บอร์ดกล้อง = จาก seq ของ packet `N` (health `node_pdr`, `devices/node-A.pdr`)

## 1. แหล่งนับคน (เลือกตัวแรกที่ online) — `sampler.cpp:221`

| ลำดับ | แหล่ง | `people_ai` | `people_src` | reason เปิด / ปิด |
|---|---|---|---|---|
| 1 | YOLO บนโน้ตบุ๊ก | จำนวนคน (median 5 เฟรม) | `yolo` | `camera` / `camera_empty` |
| 2 | AI บนบอร์ดกล้อง (UART) | 0 / 1 (มี/ไม่มีคน) | `board` | `board_ai` / `board_empty` |
| 3 | PIR อย่างเดียว | null | `pir` | `pir` / `pir_empty` |

เปลี่ยนแหล่ง → ล้างตัวจับเวลาทั้งหมด

## 2. เปิด/ปิด ไฟ + พัดลม (relay 2 ตัวเปิด/ปิดพร้อมกันเสมอ)

**แหล่ง 1–2** — `cameraRules` (`sampler.cpp:162`)
- **เปิด:** `people_ai ≥ 1`
- **ปิด:** `people_ai = 0` → จับ 3 วิ (`EMPTY_CHECK_MS`, `config.h:135`)
  - ระหว่างจับ `people_ai ≥ 1` → ยกเลิก
  - ระหว่างจับ ค่าไม่มา (null) → หยุดนาฬิกา
  - ครบ 3 วิ → **ปิด** (ไม่ดู PIR แล้ว · 2026-12-07: PIR ใช้เฉพาะตอนกล้องทั้งสอง offline)
  - `empty_timer_s` = วินาทีที่เหลือ (null = ไม่ได้จับ)

**แหล่ง 3** — `pirRules` (`sampler.cpp:193`)
- **เปิด:** PIR = 1 · **ปิด:** PIR = 0 ต่อเนื่อง 3 วิ (`PIR_EMPTY_OFF_MS`, `config.h:136`)

ไม่เปิดถ้า: ไฟติดอยู่แล้ว / ไฟไหม้ / ช่วงพักอัตโนมัติ · สั่งเปิดซ้ำไม่ถี่กว่า 5 วิ (`config.h:137`), ปิดซ้ำ 3 วิ (`config.h:138`)
RandomForest ยังรันทุก 10 วิ (`sampler.cpp:283`) ส่ง `power_on` แต่ไม่ใช้ตัดสิน

## 3. Relay + LDR closed loop (2 ทาง) — `actuator.cpp:229` (`ensureLight`)

- relay **active-LOW** (จัมเปอร์ L): เปิดด้วย `OUTPUT LOW` และปิดด้วย `INPUT` (high impedance) ตาม `relay.cpp`
  `relay_init_off()` ตั้งทั้งสองขาเป็นสถานะปิดตั้งแต่คำสั่งแรกใน `setup()`
- **เปิด:** relay ON → รอ 1 วิ (`LIGHT_VERIFY_WAIT_MS`) → ค่า LDR หลังกลับทิศ > `LDR_ON_THRESHOLD` (1540) หรือไม่ ถ้ายังไม่ถึง ให้ปล่อย 300 ms แล้วเปิดใหม่ 1 ครั้ง ก่อนแจ้ง `light_fail`
- **ปิด:** relay OFF → รอ 1 วิ → LDR ≤ 1540? ไม่ → OFF ซ้ำ 1 ครั้ง → `light_off_fail` (`actuator.cpp:260`)
- เมื่อ LDR ยังอ่านสถานะไม่ตรงหลังตรวจสองครั้ง Gateway บันทึก `light_fail` หรือ `light_off_fail` ส่วนคำสั่งอัตโนมัติครั้งถัดไปยังใช้ช่วงเว้นตาม `AUTO_ON_RETRY_MS` และ `AUTO_OFF_RETRY_MS`
- `latency_ms` ของ `light_on` = จาก `people_ai ≥ 1` ครั้งแรก (แหล่ง 3: PIR) ตอนไฟดับ → LDR ยืนยัน (`sampler.cpp:257`)

## 4. ประตู (E18 ตัวเดียว G36) — ติ๊ด + นับเท่านั้น

บัง ≥ 30 ms (`config.h:74`) → buzzer 0.2 วิ (`config.h:99`, `door_counter.cpp:69`) + event `door_pass` ·
ว่าง 0.5 วิ (`config.h:75`) ก่อนนับครั้งถัดไป · นับต่อรอบ 10 วิเป็น `door_pass` (`sampler.cpp:224`) · ไม่เปิดไฟ ไม่นับคน

## 5. เสียง (KY-037 G34) — `soundTick` (`sampler.cpp:68`)

< 72 เขียว · ≥ 72 เหลือง buzzer 0.5 วิ · ≥ 82 แดง buzzer 1 วิ + `noise_alarm` (`config.h:118-120`, `101-102`) ·
ไม่ถี่กว่า 30 วิ ยกเว้นเหลือง → แดง

## 6. ไฟไหม้ — `sampler.cpp:243`

เซนเซอร์ Flame เปิดใช้งานด้วย `USE_FLAME 1` และอ่าน `DO` แบบ active-low ที่ G27
เมื่อตรวจพบ จะส่ง reading ทันที สั่งปิดรีเลย์ไฟกับพัดลม และส่งเสียง buzzer ทั้งในโหมด auto และ paused

## 7. ปุ่มตัดไฟ G32 — `handleButton` (`actuator.cpp:268`)

กด → relay OFF + พัก 10 นาที (`config.h:177`) `manual/emergency_stop` · กดซ้ำระหว่างพัก → `manual/resume_auto` ·
`mode` / `paused_left_s` จาก `actuator_paused_left_s()` (`actuator.cpp:100`)

## 8. คำสั่งจาก dashboard — `pollControl` (`firebase_client.cpp:407`) ทุก 3 วิ

| cmd | ผล | พักอัตโนมัติ |
|---|---|---|
| `light_on` / `light_off` | relay ทำตาม 1 ครั้ง (`actuator.cpp:132`) · กฎกล้อง/PIR ทำงานต่อทันที | **ไม่พัก** (แก้ 2026-12-07) |
| `servo_stop` (ตัดไฟฉุกเฉิน) | relay OFF ทันที | 10 นาที |
| `buzzer` | `remoteBuzzer` (`firebase_client.cpp:388`) ดัง `duration_ms` (ค่าเริ่ม 1000, 50–3000) · ถี่กว่า 5 วิ → `rate_limited` | ไม่พัก ไม่ยุ่ง relay |

PATCH `{done_ms, result}` ครั้งเดียว (`firebase_client.cpp:459`) → `cmd_latency_ms = done_ms − ts_ms` (นาฬิกา server ทั้งคู่) ·
event `manual` ทุกคำสั่ง (`firebase_client.cpp:478`) · ลำดับ buzzer: ไฟไหม้ > เสียงดัง > remote > ประตู

## 9. ส่งขึ้น cloud

- reading ทุก 10 วิ → `rooms/room-A/live` + `readings/{ts}` — `readingFill` (`firebase_client.cpp:239`) · ค่าที่อ่านไม่ได้ = `null`
- health ทุก 30 วิ (`config.h:162`): `devices/gw-1/health` (uptime_s, rssi, heap_free, reconnects, buffer_depth,
  `pdr` YOLO (`health.cpp:71`), `node_pdr` บอร์ดกล้อง (`health.cpp:74`), modules) · `devices/node-A/health` = บอร์ดกล้อง
  (online, last_seen, `pdr` (`health.cpp:267`), rx/lost/bad, `link: "uart"`)

## 10. ขาทั้งหมด

| บอร์ด | ขา | ใช้กับ |
|---|---|---|
| 1 | G13 / G25 | relay ไฟ / พัดลม (จัมเปอร์ L) |
| 1 | G32 | ปุ่มตัดไฟ |
| 1 | G36 | E18 (ประตู) |
| 1 | **G33** | **UART RX จากบอร์ดกล้อง** |
| 1 | G39 (SN) | ห้ามใช้เป็น UART: ได้ glitch จาก ADC (ESP32 errata) ทดสอบแล้วอ่านไม่ได้ |
| 1 | G26 / G27 / G34 / G35 / G14 | PIR / Flame / KY-037 / LDR / buzzer |
| 2 | **G17** | **UART TX → บอร์ด 1 G33** |
| 2 | **G4** | **DHT22 data** |
| 2 | 14, 32, 21, 22, 36, 39, 18, 19, 23, 25, 26, 27, 34, 35, 33 | กล้อง OV7670 (ห้ามใช้) |
| 1 ↔ 2 | GND | ต้องต่อร่วม |
