# RoomSense Gateway (ESP32-WROOM) — Jeen

รับ ESP-NOW จาก node (Pat) + ESP32-CAM (Flame) → ทำนาย `power_on` ด้วย RandomForest ของ Flame ทุก 10 s
→ เปิด/ปิด relay ไฟ LED + relay พัดลม แล้วยืนยันด้วย LDR → ส่งขึ้น Firebase Realtime Database (HTTPS + TLS verify)

```
[Node 2 Hz]──ESP-NOW+ACK──┐
[CAM ~3 Hz]──ESP-NOW+ACK──┤
                          ▼
 espnowTask ─► sensorTask (500 ms row → rules / RoomSensePredictor → 10 s window) ─► actuatorTask (relays + LDR)
                          │ Reading                                          │ events
                          ▼                                                  ▼
                   ring buffer (200) ──────────────► cloudTask (core 0) ─► Firebase RTDB
```

| task | core/prio | หน้าที่ |
|---|---|---|
| `espnowTask` | 1 / 4 | callback copy ลง queue → แยกประเภท → seq หาย/ซ้ำ/reset → ACK → state ล่าสุด, event enter/exit |
| `sensorTask` | 1 / 3 | ทุก 500 ms สร้างแถวดิบ `person_count, digital_do, analog_2_raw` → predictor; ครบ 20 แถว → closed loop + Reading |
| `actuatorTask` | 1 / 2 | relay ไฟ + พัดลม → รอ 1 s → อ่าน LDR → ลองอีก 1 ครั้ง → `light_fail`; ปุ่มตัดไฟ G32 (ISR → queue → debounce ใน task) |
| `cloudTask` | 0 / 1 | sign-in, readings/live, events, health, control poll, backfill, backoff |

ทุก task ลงทะเบียน task watchdog (60 s) และคุยกันผ่าน Queue / Mutex เท่านั้น

## 1. ตั้งค่า

```bash
cd firmware/gateway
cp src/secrets.example.h src/secrets.h      # secrets.h ถูก .gitignore แล้ว ห้าม commit (ไม่มีไฟล์นี้ = build #error)
```
แก้ `src/secrets.h`: `WIFI_SSID`, `WIFI_PASS`, `FIREBASE_API_KEY`, `FIREBASE_DB_HOST` (ไม่มี `https://`),
`FIREBASE_EMAIL`, `FIREBASE_PASSWORD` (user ที่ `roles/gateway/{uid} = true`)

ค่าอื่นอยู่ใน `src/config.h` (ขา, ROOM_ID, threshold, เวลา)

## 2. Build / flash

```bash
pio run                        # build
pio run -t upload -t monitor   # flash + serial 115200
```
ตอนบูตจะเห็น:
```
  Gateway MAC (give to Pat & Flame): 24:6F:28:AA:BB:CC
  Wi-Fi channel (ESP-NOW senders MUST use this): 6
  Model: RoomSensePredictor (RandomForest 50x d6, Flame)      ← หรือ FALLBACK ถ้าหา header ไม่เจอ
```

## 3. ทดสอบแบบ MOCK (ไม่ต่อวงจร)

`MOCK_SENSORS 1` (ค่าเริ่มต้น): DHT11/LDR สุ่ม, **LED บนบอร์ด (GPIO2) = ไฟห้อง** — ทุกครั้งที่ relay ไฟเปลี่ยนสถานะ ไฟจำลองจะสลับตาม
และ LDR จำลองอ่านตามนั้น closed loop จึงทำงานครบ

1. Flash gateway → จด MAC + channel
2. แก้ `firmware/mock_sender/src/config.h`: `GATEWAY_MAC`, `WIFI_CHANNEL` (หรือ `cp src/secrets.example.h src/secrets.h` ใน mock_sender แล้วใส่ `MOCK_WIFI_SSID`/`MOCK_WIFI_PASS` ให้ต่อ hotspot เดียวกัน → ได้ NTP ด้วย; **ห้ามใส่รหัสใน config.h**)
3. Flash mock_sender ลง ESP32 ตัวที่ 2: `cd ../mock_sender && pio run -t upload -t monitor`
4. คาดว่าจะเห็น (รอบจำลอง ~4 นาที: ว่าง → 1 → 2 → 4 → 3 → 1 → ว่าง):
   - gateway: `[window N] ... -> power_on=1 ... want_light=1` → `[act] light ON confirmed by LDR (latency xxxx ms)` → LED ติด
   - หลังคนออก ~30–40 s → `light OFF` → LED ดับ
   - ทุก ~2 นาที flame 10 s → `!!! FLAME` + reading ทันที + ไฟถูกปิด
   - Firebase console: `rooms/room-A/live` เปลี่ยนทุก 10 s, `events` มี `reboot`, `enter`, `exit`, `light_on`, `light_off`
   - mock: `delivery=100.0%` / gateway `devices/node-A/health.pdr`
5. ปุ่มตัดไฟ (G32 → GND): กด = relay ทั้ง 2 OFF + พักอัตโนมัติ 10 นาที (event `manual` reason `emergency_stop`), กดอีกครั้งระหว่างพัก = กลับอัตโนมัติ (`resume_auto`)
6. Dashboard ส่ง `control/room-A = {cmd:"light_on", by:"cho", ts_ms:...}` → ภายใน 3 s มี `done_ms` และ auto ถูกพัก 10 นาที; หลัง LDR ยืนยันจะมี event `light_on` ที่มี `by` (dashboard เขียน event `manual` เอง, gateway เขียน `manual` เฉพาะ `servo_stop` — เหมือน `worker/src/sim.ts`)

## 4. ทดสอบ backfill (E4)

1. รัน gateway + mock ให้ส่งขึ้น cloud ปกติ
2. **ปิด hotspot 1 นาที** → serial: `[wifi] DISCONNECTED - buffering readings`, `buffer_depth` เพิ่ม ~6 แถว/นาที
3. **เปิด hotspot** → `[wifi] RECONNECTED` → `reading ... uploaded [buffered]` × N → `outage over: backfilled N readings`
4. ตรวจใน Firebase:
   - `rooms/room-A/readings/{ts}` ช่วงที่หลุดมีครบ และ `buffered: true`
   - `events`: `reconnect` และ `backfill {count, from, to}`
   - `devices/gw-1/health/last_outage {from, to, backfilled}` และ `reconnects` +1
   - ส่งซ้ำไม่เบิ้ล: key = `ts` เดิม (PUT ทับ)
5. Buffer เก็บ 200 readings (= 33 นาที) ถ้าเกินจะทิ้งอันเก่าสุด

## 5. เปลี่ยนเป็นเซนเซอร์จริง

1. `src/config.h`: `#define MOCK_SENSORS 0` (หรือ `build_flags = -DMOCK_SENSORS=0`)
2. ต่อสาย:

| อุปกรณ์ | ขา ESP32 | รู | หมายเหตุ |
|---|---|---|---|
| Relay 1 → ไฟ LED | G13 | a7 | OUTPUT, จัมเปอร์ H = active-HIGH (`RELAY_ACTIVE_LOW 0`) · OFF ตั้งแต่บรรทัดแรกของ `setup()` |
| (ว่าง) | G12 | a9 | **ห้ามใช้** (strapping pin) |
| Buzzer (S) | G14 | a10 | PWM 2 kHz · สวิตช์ Panasonic: ราง + → สวิตช์ → + ของ buzzer (ปิดเสียงด้วยฮาร์ดแวร์ ไม่มี GPIO) |
| Flame DO | G27 | a11 | active-low · ตอนนี้ `USE_FLAME 0` (ค้าง "เจอไฟ" ต้องจูน pot) |
| PIR | G26 | a12 | HIGH = มีการเคลื่อนไหว |
| Relay 2 → พัดลม 5 V | G25 | a13 | OUTPUT, active-HIGH · เปิด/ปิดพร้อมไฟ |
| DHT (DHT22 / DHT11) | G33 | a14 | ตรวจรุ่นเอง (`DHT_TYPE DHT_AUTO`) |
| ปุ่ม ZX-SWITCH01 (ตัดไฟ) | G32 | a15 | INPUT_PULLUP, active-low, interrupt FALLING |
| LDR | G35 | a16 | ADC1 · calibrate แล้ว: ไฟติดค่า raw ลดลง → `LDR_INVERT 1`, เกณฑ์ 1540 |
| ไมค์ KY-037 AO | G34 | a17 | ADC1 |
| (E18_A ฝั่งนอก) | GPIO39 (SN) | a18 | **ถอดออกแล้ว** — มี E18 ตัวเดียว (`USE_E18_A 0`) |
| E18_B (ตัวเดียวที่ประตู) | GPIO36 (SP) | a19 ← a40 | input-only, **10k pull-up ภายนอก** · บัง 1 ครั้ง = มีคนผ่าน (ไม่นับจำนวน/ไม่รู้ทิศ) |

ไม่มี servo แล้ว (โค้ดเก็บไว้ใต้ `USE_SERVO 0`) · relay module ใช้ไฟ 5 V และ GND ร่วมกับ ESP32

3. Calibrate LDR: ดู `ldr` ใน reading ตอนไฟปิด/เปิด → ตั้ง `LDR_ON_THRESHOLD` ตรงกลาง; ถ้าสว่างแล้วค่าลด ให้ `LDR_INVERT 1`
4. ทดสอบ relay ด้วย sensor_test: `r` = สลับ relay ไฟ, `f` = สลับ relay พัดลม แล้วดู LDR (`2`) ว่าค่าเปลี่ยนตามไฟ

## 6. วัด metrics

| metric | วิธีวัด | ที่มา |
|---|---|---|
| **latency node → cloud** | `server_ts − node_ts × 1000` (ms) ของแต่ละ reading (เฉพาะ `buffered:false`) | `rooms/room-A/readings` — node และ gateway ต้อง sync NTP; รวมเวลารอ window 10 s ด้วย ถ้าอยากได้เฉพาะ transport ใช้ `server_ts − ts × 1000` |
| **latency คนเข้า → ไฟติด** | `latency_ms` ใน event `light_on` = จากแถวแรกที่ `person_count > 0` หลังห้องว่าง ถึงตอน LDR ยืนยัน | `rooms/room-A/events` — รวมเวลารอครบ window (≤10 s) + relay + รอ 1 s |
| **packet delivery rate** | `pdr = rx / (rx + lost)` จาก seq, แยก `dup`, `seq_resets` | `devices/node-A/health`, CAM: `devices/gw-1/health.cam_pdr`; ฝั่งผู้ส่ง: สถิติ mock_sender |
| **uptime** | `uptime_s`, `reboots` (NVS), `reconnects`, event `reboot` (detail = reset reason) | `devices/gw-1/health` |

ตัวอย่างดึงค่า (Firebase REST):
```bash
curl "https://<db>/rooms/room-A/readings.json?orderBy=\"\$key\"&limitToLast=360&auth=<token>" > readings.json
python3 -c "import json;d=json.load(open('readings.json'));l=[r['server_ts']-r['node_ts']*1000 for r in d.values() if r.get('node_ts') and not r.get('buffered')];print(len(l),min(l),sum(l)/len(l),max(l))"
```

## 7. Predictor (Flame)

- `platformio.ini` อ้าง `../../Roomsense_dataset/src/predictor_class/RoomSensePredictor` (ไม่ copy, ไม่แก้ไฟล์ Flame)
  และตั้ง `-DREQUIRE_PREDICTOR=1` → ถ้าหา `RoomSensePredictor.h` ไม่เจอ build จะ `#error` (ไม่ fallback เงียบๆ)
- API จริง: `int update(int people_ai, int door_ir, int gray)` เรียกทุก 500 ms, `windows` เพิ่มเมื่อปิด window 10 s,
  `x[12]` = feature ล่าสุด (พิมพ์ใน Serial ทุก window) — glue อยู่ที่ `src/predictor_glue.cpp`
- ป้อน `update(people_ai, people_ir)` ตาม schema ใหม่ของโมเดล (ml:update_schema 2026-12-06): จำนวนคนจากกล้อง (-1 ถ้ากล้องเงียบ > 2 s) และจำนวนคนจากตัวนับประตู — **ไม่ป้อน LDR / DHT** (LDR = leakage)
- `alarm = flame` เป็น hard rule นอกโมเดล: `want_light = power_on && !alarm && !stop_latched && !manual_override`
- reading มี `status`: `power_on ? "in_use" : "vacant"` (ตาม RoomSensePredictor.ino; dashboard คำนวณสถานะละเอียดเองจาก bookings)

## 8. พฤติกรรมห้อง + ข้อมูลใหม่ที่ส่งขึ้น Firebase (2026-11-29)

ค่าที่ต้องปรับตอนต่อบอร์ดจริงอยู่ใน `src/config.h` หัวข้อ `ROOM BEHAVIOUR` ทั้งหมด

| พฤติกรรม | ทำงานยังไง | ค่าใน config.h |
|---|---|---|
| นับคนเข้า/ออก | E18_A (นอก) แล้ว E18_B (ใน) ภายใน 1.5 วิ = เข้า +1, กลับกัน = ออก −1, ไม่ติดลบ, บังค้าง > 30 วิ = แจ้งเซนเซอร์ค้าง | `USE_E18`, `USE_E18_B`, `DOOR_PAIR_WINDOW_MS`, `DOOR_STUCK_MS` |
| buzzer | เข้า = ติ๊ด 0.2 วิ 1 ครั้ง, ออก = 2 ครั้ง, เสียงดังเหลือง 0.5 วิ / แดง 1 วิ, ไฟไหม้ = ติ๊ดเป็นจังหวะจนไฟหาย ลำดับ: ไฟไหม้ > เสียงดัง > เข้า-ออก (เสียงต่ำกว่าที่ขอระหว่างเสียงสูงกว่าดัง = ทิ้ง) PWM 2 kHz ที่ 50% | `BEEP_*`, `BUZZER_TONE_HZ`, `BUZZER_VOLUME_PCT` |
| เปิดไฟ + พัดลม | ตัวนับ ≥ 1 (`door`) หรือ กล้อง online เห็นคน ≥ 1 (`camera`) หรือ กล้อง online + RandomForest บอกว่าใช้ห้อง (`camera`) และไม่มีไฟไหม้ / ไม่พักอัตโนมัติ / ไม่ติดล็อก no-motion · **กล้อง offline โมเดลไม่ถูกใช้** | `USE_MODEL_WHEN_CAM_ONLINE`, `CAM_OFFLINE_MS` |
| ปิดไฟ: กล้องไม่เห็นคน | ไฟติด + กล้อง online เห็น 0 คน 10 นาที → ปิดไฟ + ตัวนับ 0 (`camera_empty`) รีเซ็ตเมื่อกล้องเห็นคน / มีคนเข้า A→B / PIR · กล้อง offline (> 30 วิ) = หยุดจับเวลา · ส่ง `empty_timer_s` ขึ้น live | `NO_PERSON_OFF_MS` |
| ปิดไฟ: ตัวนับ 0 | ไฟติด + ตัวนับ = 0 + PIR ไม่จับ 10 นาที (และกล้องไม่เห็นคน) → ปิดไฟ (`door_empty`) PIR รีเซ็ตเวลา | `DOOR_EMPTY_OFF_MS` |
| ปิดไฟ: ไม่มีคนขยับ | ไม่มี PIR + ไม่มีใครผ่านประตู + กล้องไม่เห็นคน 15 นาที → ปิดไฟ + ตัวนับ 0 + event `no_motion` (`no_motion`) ล็อกไม่ให้เปิดเองจนมีการเคลื่อนไหวใหม่ | `NO_MOTION_OFF_MS` |
| Relay + LDR | relay ไฟ + พัดลม ON → รอ 1 วิ → เช็ค LDR → ลองอีก 1 ครั้ง (OFF 0.3 วิ → ON) → `light_fail` + พัก 60 วิ, วัด `latency_ms` | `RELAY_*`, `LIGHT_VERIFY_WAIT_MS`, `LDR_*` |
| เสียง 3 ระดับ | 🟢 < 72 เงียบ · 🟡 ≥ 72 ติ๊ด 0.5 วิ · 🔴 ≥ 82 ติ๊ด 1 วิ + event `noise_alarm` · เตือนห่างกัน ≥ 30 วิ ยกเว้นเหลือง→แดงเตือนทันที | `SOUND_YELLOW_DB`, `SOUND_RED_DB`, `SOUND_ALARM_COOLDOWN_MS` |
| ไฟไหม้ | ส่ง cloud ทันที + เสียงไฟไหม้ + ปิดไฟ (`fire`, ไม่สนการพักอัตโนมัติ) + ห้ามเปิดไฟทุกทาง (รวม dashboard) จนไฟหาย · ตอนนี้ `USE_FLAME 0` | `USE_FLAME`, `FIRE_BYPASS_MUTE` |
| ปุ่มตัดไฟ (G32, interrupt → queue) | กด = relay ทั้ง 2 OFF ทันที + พักอัตโนมัติ 10 นาที + `manual` reason=`emergency_stop` · กดอีกครั้งระหว่างพัก = กลับอัตโนมัติ (`resume_auto`) · ปิดเสียง buzzer = สวิตช์ฮาร์ดแวร์ (ไม่มี GPIO) | `STOP_BTN_PIN`, `STOP_DEBOUNCE_MS` |
| คำสั่ง dashboard | `light_on` / `light_off` = relay ไฟ + พัดลม · `servo_stop` = ตัด relay ทั้ง 2 · ทั้งหมดพักอัตโนมัติ 10 นาที · คำสั่งเก่า > 5 นาทีไม่ทำ · `light_on` ถูกปฏิเสธระหว่างไฟไหม้ | `MANUAL_OVERRIDE_MIN`, `CONTROL_MAX_AGE_MS` |
| DEMO_MODE | `1` = camera_empty 30 วิ, door_empty 30 วิ, no_motion 60 วิ (สำหรับพรีเซนต์) | `DEMO_MODE` |

event `light_on` / `light_off` / `light_fail` มี `reason`: `door`, `camera`, `camera_empty`, `door_empty`, `no_motion`, `manual`, `fire`

**ฟิลด์ใหม่ใน `rooms/{room}/live` และ `readings/{ts}`** (เพิ่มจาก schema v0.1, dashboard เดิมไม่สนใจ key ที่ไม่รู้จัก)

| key | ค่า |
|---|---|
| `people_ir` | จำนวนคนจากตัวนับประตู (ตอนนี้เป็นตัวเลขจริงแล้ว ไม่ใช่ null) |
| `sound_level` | 1 เขียว / 2 เหลือง / 3 แดง (สูงสุดในรอบ 10 วิ) |
| `stop` | `true` = กดปุ่มตัดไฟ G32 แล้ว อยู่ในช่วงพักอัตโนมัติ (2026-12-06) |
| `fan_on` | สถานะ relay พัดลม (2026-12-06) |
| `empty_timer_s` | วินาทีที่เหลือก่อนกฎ camera_empty ปิดไฟ, `null` = ไม่ได้จับเวลา (2026-12-04) |
| `status` | `in_use` เมื่อตัวนับ ≥ 1 หรือกล้อง online เห็นคน ≥ 1 (เดิมมาจากโมเดล) |
| `idle_off` | `true` = ไม่มีการเคลื่อนไหวเกิน 15 นาที ไฟถูกปิดอยู่ |
| `idle_s` | วินาทีตั้งแต่การเคลื่อนไหว/คนผ่านประตูครั้งล่าสุด |

**event ใหม่** ใน `rooms/{room}/events`: `noise_alarm`, `no_motion` (เดิมมี `enter`/`exit` อยู่แล้ว ตอนนี้ส่งจริง) · field `reason` ใน `light_on`/`light_off`/`light_fail`

**สถานะทุก module** ใน `devices/gw-1/health/modules/{name}` อัปเดตทุก 30 วิ:
```json
{ "state": "ok | warn | fail | off", "msg": "ข้อความภาษาไทย", ...ค่าของ module }
```
module: `e18_a`, `e18_b`, `counter`, `pir`, `flame`, `sound`, `ldr`, `dht11` (+`type` 22/11), `relay_light`, `relay_fan`, `buzzer`, `button` (ปุ่มตัดไฟ G32), `camera`, `wifi`

`devices/node-A/health` ตอน `USE_REMOTE_NODE=0` จะรายงาน `online: true, local: true` (เซนเซอร์อยู่บน gw-1) เพื่อไม่ให้ worker แจ้ง offline หลอก
