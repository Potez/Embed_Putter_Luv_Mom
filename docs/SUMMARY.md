# RoomSense — เอกสารสรุประบบฉบับเต็ม

> สถานะ ณ **7 ธันวาคม 2026** · เขียนจากโค้ดที่รันจริงบนบอร์ด + ข้อมูลที่ทดสอบ/ตกลงกันระหว่างพัฒนา
> ใช้เป็นเอกสารส่งต่อ (handover) ให้ทุกคนในทีมทำงานต่อได้ทันที

**สารบัญ**
1. ข้อมูลโปรเจค
2. ระบบทำอะไรได้บ้าง (ฟีเจอร์ทั้งหมด)
3. สิ่งที่ต้องมี (ฮาร์ดแวร์ · เครือข่าย · บัญชี · ซอฟต์แวร์)
4. อุปกรณ์และเซนเซอร์ทุกตัว + การต่อขา
5. สถาปัตยกรรม + เส้นทางข้อมูล
6. Logic ทั้งหมด (ตัวเลขจริงจาก `config.h`)
7. ข้อมูลบน Firebase (data contract)
8. Dashboard (เว็บ)
9. ระบบแจ้งเตือน (Worker → Discord)
10. โครงสร้างโค้ดทุก repo · ทุกไฟล์ทำอะไร
11. ทีม · ใครทำอะไรมาแล้ว · ใครต้องทำอะไรต่อ
12. วิธีเปิดระบบ / หยุด / อัปโหลด
13. ผลการทดสอบ + ค่าที่วัดได้
14. ประวัติปัญหาที่เจอ + วิธีแก้ (บทเรียน)
15. ข้อจำกัด + สิ่งที่ยังค้าง
16. ไทม์ไลน์ + Git

---

## 1. ข้อมูลโปรเจค

| หัวข้อ | รายละเอียด |
|---|---|
| ชื่อระบบ | **RoomSense** — ระบบจัดการห้องประชุมอัจฉริยะ |
| ชื่อบนเว็บ | "RoomSense หอสมุดกลาง" |
| ห้องที่ติดตั้ง | **ห้องประชุมกลุ่ม A** (`room-A`) — ห้องจำลองในแล็บ |
| GitHub | `Potez/Embed_Putter_Luv_Mom` (repo ทีม) |
| Firebase project | `roomsense-b48d9` (Realtime Database + Authentication) |
| เป้าหมาย | ประหยัดไฟ (ไม่มีคน = ไฟ/พัดลมดับเอง) · ความปลอดภัย (ไฟไหม้ ตัดไฟ + เตือน) · ดูสถานะห้องจากระยะไกล · เก็บข้อมูลไว้วิเคราะห์ |
| หลักการ | นับคนด้วยกล้อง (YOLO) → ตัดสินใจบนบอร์ด (edge) → ข้อมูลขึ้น cloud → เว็บ + แจ้งเตือน · บอร์ดทำงานต่อได้แม้เน็ตหลุด |

---

## 2. ระบบทำอะไรได้บ้าง

| # | ฟีเจอร์ | ทำงานอย่างไร |
|---|---|---|
| 1 | **นับคนในห้องด้วยกล้อง** | YOLOv8n บนโน้ตบุ๊กนับจากภาพกล้อง OV7670 · สำรองด้วย AI บนบอร์ดกล้อง (มี/ไม่มีคน) · สำรองสุดท้ายด้วย PIR |
| 2 | **เปิด/ปิดไฟ + พัดลมอัตโนมัติ** | เห็นคน ≥ 1 → เปิด · ไม่เห็นคน 3 วิ → ปิด |
| 3 | **ยืนยันไฟติดจริงด้วย LDR** | สั่งแล้ววัดแสง ไม่ตรง → ลองใหม่ → แจ้ง `light_fail` / `light_off_fail` |
| 4 | **ตรวจไฟไหม้** | Flame sensor → ตัดไฟทันที + buzzer เตือนต่อเนื่อง + แถบแดงทุกหน้าเว็บ + ไซเรน + Discord |
| 5 | **วัดเสียง 3 ระดับ** | เขียว / เหลือง (ติ๊ด) / แดง (เตือนต่อเนื่องแบบไฟไหม้ + Discord) |
| 6 | **วัดอุณหภูมิ/ความชื้น** | DHT22 บนบอร์ดกล้อง |
| 7 | **นับคนผ่านประตู** | E18-D80NK ติ๊ดทุกครั้งที่มีคนผ่าน + นับต่อรอบ 10 วิ |
| 8 | **ปุ่มตัดไฟฉุกเฉินที่ห้อง** | กด = ตัดไฟ + หยุดอัตโนมัติ 10 นาที · กดอีกครั้ง = กลับอัตโนมัติ |
| 9 | **ควบคุมจากเว็บ** | เปิด/ปิดไฟ+พัดลม · 🔔 เรียกในห้อง (ลำโพงดัง) · ⛔ ตัดไฟฉุกเฉิน · บอกเวลาที่บอร์ดใช้ทำคำสั่ง |
| 10 | **Dashboard real-time** | สถานะห้อง, กราฟย้อนหลัง, ไทม์ไลน์เหตุการณ์ภาษาไทย, สถานะอุปกรณ์ทุกตัว, metrics |
| 11 | **แจ้งเตือน Discord** | ไฟไหม้, ไฟไม่ตอบสนอง, บอร์ด offline, เซนเซอร์เสีย, เสียงดังระดับ 3 |
| 12 | **ทนเน็ตหลุด** | เก็บข้อมูลในบอร์ด → ส่งย้อนหลังครบเมื่อเน็ตกลับมา · กฎทั้งหมดยังทำงานบนบอร์ด |
| 13 | **ตรวจสุขภาพระบบ** | uptime, สัญญาณ Wi-Fi, หน่วยความจำ, reconnect, buffer, PDR (packet delivery rate) |

---

## 3. สิ่งที่ต้องมี

### 3.1 เครือข่าย
| รายการ | ค่า |
|---|---|
| **Wi-Fi** | **2.4 GHz เท่านั้น** — ESP32 ไม่รองรับ 5 GHz |
| ที่ใช้อยู่ | Hotspot มือถือ `Febb222` (channel 6) · รหัสอยู่ใน `gateway/src/secrets.h` |
| iPhone | Personal Hotspot → เปิด **"Maximize Compatibility"** (บังคับ 2.4 GHz) · เปิดหน้าจอค้างไว้ (hotspot ปิดเองเมื่อไม่มีคนต่อ) |
| อินเทอร์เน็ต | ต้องออกเน็ตได้ (HTTPS ไป Firebase, NTP `pool.ntp.org` สำหรับเวลา) |
| บอร์ดกล้อง | **ไม่ใช้ Wi-Fi** (RAM ไม่พอ) |

### 3.2 บัญชี / ความลับ (อยู่ในเครื่องเท่านั้น — ไม่ขึ้น git · ต้องสำรองเอง)
| ไฟล์ | เก็บอะไร |
|---|---|
| `team/firmware/gateway/src/secrets.h` | Wi-Fi SSID/รหัส · Firebase API key · DB host · อีเมล/รหัสบัญชี gateway |
| `dashboard/dashboard/.env` | Firebase web config · `DISCORD_WEBHOOK_URL` · path ไป Firebase admin key |
| `dashboard/dashboard/roomsense-b48d9-firebase-adminsdk-*.json` | Firebase Admin key ของ worker |
| บัญชี gateway | `gateway@roomsense.dev` (uid อยู่ใน `roles/gateway`) — ใช้ทั้งบอร์ด และล็อกอินเว็บตอนทดสอบ |

### 3.3 ซอฟต์แวร์บนโน้ตบุ๊ก
| ส่วน | เครื่องมือ |
|---|---|
| เฟิร์มแวร์ | PlatformIO (`~/.platformio/penv/bin/pio`) · gateway = espressif32 (Arduino core 3.x) · กล้อง = **espressif32@6.9.0 (core 2.0.17)** |
| Library บอร์ด | ESP32Servo, Adafruit DHT + Unified Sensor, ArduinoJson 7, TensorFlowLite_ESP32 1.0.0 |
| YOLO | Python venv ที่ `sensor_test/Embed_Putter_Luv_Mom/tools/camera_viewer/.venv` (ultralytics YOLOv8n, opencv, numpy) + pyserial (ยืมจาก PlatformIO) |
| เว็บ | Node + npm workspaces: React 19, Vite 8, Firebase JS 13, Recharts 3 · worker: firebase-admin 14 · test: vitest |

---

## 4. อุปกรณ์และเซนเซอร์ทุกตัว

### 4.1 รายการอุปกรณ์
| อุปกรณ์ | รุ่น | ใช้ทำอะไร | อยู่บอร์ด |
|---|---|---|---|
| ไมโครคอนโทรลเลอร์ (gateway) | **ESP32 DevKit 38 ขา** (ESP32-WROOM) | สมองหลัก · Wi-Fi · ตัดสินใจ | 1 |
| ไมโครคอนโทรลเลอร์ (กล้อง) | **ESP32 DevKit (ไม่มี PSRAM)** | ถ่ายภาพ + AI บนบอร์ด + DHT22 | 2 |
| กล้อง | **OV7670** (ไม่มี FIFO) · 160×120 RGB565 | ภาพสำหรับนับคน | 2 |
| เซนเซอร์อุณหภูมิ/ความชื้น | **DHT22 (AM2302)** | `temp_c`, `humidity` | 2 |
| เซนเซอร์ตรวจการเคลื่อนไหว | **HC-SR501 PIR** | สำรองเมื่อกล้องใช้ไม่ได้ | 1 |
| เซนเซอร์ประตู | **E18-D80NK** (IR สะท้อน, NPN) | ติ๊ด + นับคนผ่าน | 1 |
| เซนเซอร์เปลวไฟ | **IR Flame sensor module** (ขา DO) | ตรวจไฟไหม้ | 1 |
| เซนเซอร์เสียง | **KY-037** (ขา AO) | วัดระดับเสียง | 1 |
| เซนเซอร์แสง | **KY-018 LDR** | ยืนยันไฟติด/ดับ | 1 |
| Relay | **โมดูล relay 2 ช่อง 5V** (จัมเปอร์ H/L ตั้ง **L**) | ช่อง 1 = ไฟ LED · ช่อง 2 = พัดลม 5V | 1 |
| ลำโพง | **Buzzer** (ขับด้วย PWM 2 kHz, 50%) | เสียงเตือน | 1 |
| สวิตช์ตัดเสียง buzzer | **สวิตช์ Panasonic** ในสายไฟ + ของ buzzer | ปิดเสียงด้วยมือ (บอร์ดอ่านไม่ได้) | 1 |
| ปุ่มตัดไฟ | **ZX-SWITCH01** | ตัดไฟฉุกเฉิน | 1 |
| โหลด | หลอด LED + พัดลม 5V | ของที่เปิด/ปิด | relay |
| คอมพิวเตอร์ | MacBook | YOLO + เว็บ + worker + จ่ายไฟ USB ทั้ง 2 บอร์ด | — |

### 4.2 บอร์ด 1 — Gateway (MAC `08:B6:1F:37:B4:94` · พอร์ตล่าสุด `/dev/cu.usbserial-0001`)
| ขา | อุปกรณ์ | โหมด / หมายเหตุ |
|---|---|---|
| **G13** | Relay ช่อง 1 (ไฟ LED) | active-LOW · ปิด = ปล่อยขาลอย |
| **G25** | Relay ช่อง 2 (พัดลม) | เหมือน G13 · สั่งพร้อมกันเสมอ |
| **G32** | ปุ่ม ZX-SWITCH01 | INPUT_PULLUP · กด = LOW · interrupt |
| **G36 (SP)** | E18-D80NK | input-only · ต้องมี R 10k pull-up ไป 3V3 |
| **G26** | HC-SR501 PIR | HIGH = มีการเคลื่อนไหว |
| **G27** | Flame DO | INPUT_PULLUP · LOW = เจอไฟ · ปรับ pot แล้ว |
| **G34** | KY-037 AO | ADC1 · ปรับ pot แล้ว (แรงดันกลาง ≈ 1890/4095) |
| **G35** | KY-018 LDR | ADC1 · ค่าถูกกลับด้าน (สูง = สว่าง) |
| **G14** | Buzzer | PWM |
| **G33** | **UART RX ← บอร์ดกล้อง G17** | 115200 · **GND ร่วม** |
| G12 | ห้ามใช้ | strapping pin (มีผลตอนบูต) |
| G39 (SN) | ห้ามใช้เป็น UART | glitch ทุกครั้งที่อ่าน ADC (errata ESP32) |
| G16 | ใช้ไม่ได้ | จมใต้บอร์ดบน breadboard |
| USB | โน้ตบุ๊ก | ไฟเลี้ยง + log + รับ `CAM` จาก YOLO |

### 4.3 บอร์ด 2 — กล้อง (MAC `30:76:F5:BA:12:1C` · พอร์ตล่าสุด `/dev/cu.usbserial-3`)
| ขา | อุปกรณ์ |
|---|---|
| 14 (RESET), 32 (XCLK 20 MHz), 21 (SDA), 22 (SCL), 36/39/18/19/23/25/26/27 (D0–D7), 34 (VSYNC), 35 (HREF), 33 (PCLK) | OV7670 — **ห้ามแตะ** |
| **G17** | **UART TX → บอร์ด 1 G33** |
| **G4** | DHT22 DATA (+ 3V3 + GND · ใส่ 10k ถ้าเป็นแบบ 4 ขาไม่มีแผ่น) |
| GND | ต่อร่วมกับบอร์ด 1 |
| USB | โน้ตบุ๊ก 921600 (ส่งภาพ) |

> พอร์ต USB อาจสลับเลขเมื่อถอดเสียบ — เช็คด้วย `ls /dev/cu.usbserial-*` และยืนยันด้วย MAC
> (`~/.platformio/penv/bin/python ~/.platformio/packages/tool-esptoolpy/esptool.py --port <port> read_mac`)

---

## 5. สถาปัตยกรรม + เส้นทางข้อมูล

```
 ┌──────────── บอร์ด 2: กล้อง (OV7670 + ESP32, core 2.0.17) ────────────┐
 │  ภาพ 160×120 ──USB 921600──────────────────────┐                      │
 │  AI บนบอร์ด (TFLite มี/ไม่มีคน) + DHT22 ─UART─┐ │                      │
 └──────────────────────────────────────────────┼─┼──────────────────────┘
                      G17 ──สาย UART 115200──▶ G33 ▼
 ┌──────── บอร์ด 1: Gateway (ESP32, core 3.x) ───────┐   โน้ตบุ๊ก: yolo_link.py
 │ PIR · E18 · Flame · KY-037 · LDR · ปุ่ม · Buzzer   │◀─USB── YOLOv8n นับคน
 │ Relay ไฟ + พัดลม · ตัดสินใจทุกอย่างทุก 0.5 วิ       │        "CAM <n> <conf> <seq>" ทุก 2 วิ
 └──────────────────┬─────────────────────────────────┘
                    │ Wi-Fi 2.4 GHz · HTTPS REST
                    ▼
          Firebase Realtime Database (roomsense-b48d9)
            │                          │
            ▼                          ▼
   Dashboard (React, ทุกเบราว์เซอร์)   Worker (Node, firebase-admin) ─▶ Discord webhook
```

| ทาง | จาก → ถึง | รูปแบบ / ความถี่ |
|---|---|---|
| ภาพ | บอร์ด 2 → โน้ตบุ๊ก (USB 921600) | โน้ตบุ๊กส่ง `s` → บอร์ดตอบ `FRAME <len> 160 120` + ภาพ 34,560 ไบต์ + `DET …` · ~1.8 เฟรม/วิ |
| จำนวนคน (YOLO) | โน้ตบุ๊ก → บอร์ด 1 (USB 115200) | `CAM <count> <conf 0..1> <seq>` ทุก 2 วิ · YOLO conf ≥ 0.4 · ค่ากลาง (median) 5 เฟรม |
| AI บนบอร์ด + อุณหภูมิ | บอร์ด 2 → บอร์ด 1 (UART) | `N,1,<seq>,<presence -1/0/1>,<conf 0..100>,<temp|nan>,<hum|nan>*XX` ทุก 2 วิ · XX = XOR checksum |
| ขึ้น cloud | บอร์ด 1 → Firebase | reading ทุก 10 วิ · health ทุก 30 วิ · event ทันที · ไฟไหม้/เสียงดัง ส่งทันที |
| คำสั่งจากเว็บ | Firebase → บอร์ด 1 | บอร์ดอ่าน `control/room-A` ทุก 3 วิ |
| แจ้งเตือน | Firebase → Worker → Discord | ทันทีที่เข้าเงื่อนไข |

### เหตุผลการออกแบบ (ตัดสินใจระหว่างพัฒนา)
- **ไม่ใช้ ESP-NOW (ไร้สาย) ระหว่างบอร์ด:** บอร์ดกล้องไม่มี PSRAM เหลือ RAM ~126 KB หลังจองภาพ + โมเดล — ไม่พอ Wi-Fi stack → ใช้สาย UART (ใช้ RAM ไม่กี่ร้อยไบต์ · มี seq + checksum วัด PDR ได้เหมือนเดิม)
- **นับคนบนโน้ตบุ๊ก:** YOLO ใช้ RAM หลาย MB รันบน ESP32 ไม่ได้ · AI บนบอร์ด (MobileNet 96×96) บอกได้แค่มี/ไม่มีคน
- **กล้องใช้ core 2.0.17:** core 3.x สื่อสาร SCCB แบบ repeated-start ที่ OV7670 ไม่ตอบ
- **UART ใช้ G33 ไม่ใช่ G39:** ทดสอบแล้ว G39 ได้ noise ~400 ไบต์/วิ เพราะ glitch จาก ADC
- **ตัดสินใจบนบอร์ด (edge):** ไฟเปิด/ปิด/ตัดไฟไหม้ได้แม้เน็ตหลุด

---

## 6. Logic ทั้งหมด (ค่าจริงใน `gateway/src/config.h`)

บอร์ด 1 ประมวลผลทุก **0.5 วิ** (`SAMPLE_MS 500`) · รวมเป็น 1 reading ทุก **10 วิ** (`WINDOW_ROWS 20`)
**Relay ไฟ + พัดลมสั่งพร้อมกันเสมอ**

### 6.1 แหล่งนับคน (เลือกตัวแรกที่ online) — `sampler.cpp`
| ลำดับ | แหล่ง | online เมื่อ | `people_ai` | `people_src` | reason เปิด / ปิด |
|---|---|---|---|---|---|
| 1 | YOLO (โน้ตบุ๊ก) | ได้ `CAM` ภายใน **10 วิ** (`CAM_OFFLINE_MS`) | จำนวนคน | `yolo` | `camera` / `camera_empty` |
| 2 | AI บนบอร์ดกล้อง | packet UART ภายใน **10 วิ** (`CAMNODE_OFFLINE_MS`) | 0 / 1 | `board` | `board_ai` / `board_empty` |
| 3 | PIR | 1 และ 2 offline | null | `pir` | `pir` / `pir_empty` |
- ค่า YOLO ใช้ได้ถ้าไม่เก่ากว่า **5 วิ** (`CAM_STALE_MS`) · เปลี่ยนแหล่ง → ล้างตัวจับเวลาทั้งหมด

### 6.2 เปิด / ปิด ไฟ + พัดลม
| | แหล่ง 1–2 (กล้อง) | แหล่ง 3 (PIR) |
|---|---|---|
| **เปิด** | คน ≥ 1 | PIR = 1 |
| **ปิด** | คน = 0 ต่อเนื่อง **3 วิ** (`EMPTY_CHECK_MS`) · **ไม่ดู PIR** | PIR = 0 ต่อเนื่อง **3 วิ** (`PIR_EMPTY_OFF_MS`) |
| ระหว่างนับถอยหลัง | เห็นคน → ยกเลิก · ค่าไม่มา → หยุดนาฬิกา | PIR = 1 → รีเซ็ต |
- **ไม่เปิดถ้า:** มีไฟไหม้ / ช่วงหยุดอัตโนมัติ (ตัดไฟฉุกเฉิน)
- สั่งเปิดซ้ำไม่ถี่กว่า **5 วิ** · ปิดซ้ำไม่ถี่กว่า **3 วิ**
- ผู้ใช้จะเห็น: เดินเข้า → ไฟติด **~2–4 วิ** · เดินออก → ไฟดับ **~4–7 วิ**
- `empty_timer_s` = วินาทีที่เหลือก่อนปิด (null = ไม่ได้จับเวลา)
- โมเดล RandomForest (ของ Flame) ยังรันทุก 10 วิ ส่งค่า `power_on` ขึ้น cloud **แต่ไม่ใช้ตัดสินแล้ว** (`USE_MODEL_WHEN_CAM_ONLINE 0`)

### 6.3 LDR ยืนยัน (closed loop ทั้งเปิดและปิด) — `actuator.cpp` `ensureLight`
1. สั่ง relay → รอ **1 วิ** (`LIGHT_VERIFY_WAIT_MS`) → อ่าน LDR · เกณฑ์ **1540** (`LDR_ON_THRESHOLD`, ค่าหลังกลับด้าน สูง = สว่าง)
2. ไม่ตรง → สั่งซ้ำ 1 ครั้ง (ตอนเปิด: ปล่อย 300 ms แล้วสั่งใหม่) → ยังไม่ตรง → event **`light_fail`** (เปิด) / **`light_off_fail`** (ปิด)
3. **ไม่บล็อก**การสั่งครั้งถัดไป · ถ้า relay อยู่สถานะที่ต้องการแล้วไม่สั่งซ้ำ
4. ค่าที่วัดได้จริงเมื่อ LDR หันเข้าหลอด: **เปิด ≈ 3390 · ปิด ≈ 1280**
5. `latency_ms` ของ event `light_on` = จากบอร์ดรู้ว่ามีคนครั้งแรก → LDR ยืนยันติด

### 6.4 การขับ relay — `relay.cpp`
- บอร์ด relay ใช้ไฟ 5V จัมเปอร์ **L** (`RELAY_ACTIVE_LOW 1`)
- **เปิด** = ขา output LOW · **ปิด** = ปล่อยขาลอย (INPUT) ให้บอร์ด relay ดึงขึ้น 5V เอง
- เหตุผล: ESP32 HIGH = 3.3V → ต่าง 1.7V จาก 5V พอให้ opto ในบอร์ด relay ติดอยู่ → relay **ค้างเปิด** (ทดสอบแล้ว)
- บูต: ปล่อยลอยเป็นคำสั่งแรกใน `setup()` → relay ไม่กระตุก

### 6.5 ไฟไหม้ (เหนือทุกกฎ) — `USE_FLAME 1`
- เจอไฟ (DO = LOW) → ส่ง reading **ทันที** · **ตัด relay** (แม้ช่วงหยุดอัตโนมัติ) · buzzer **0.5 วิ ดัง / 0.5 วิ เงียบ ต่อเนื่อง** · ห้ามเปิดไฟทุกทาง (เว็บสั่งเปิด = `refused_fire`)
- ไฟหาย → buzzer หยุด กลับกฎปกติ · **5 วิหลังไฟหาย** สถานะ relay บนเว็บกลับเป็น "ปกติ" (`FIRE_CLEAR_MS`) + ส่ง health ทันที
- เจอไฟค้างเกิน 60 วิ → โมดูล flame ขึ้น "เตือน" (อาจค้าง)

### 6.6 เสียง (KY-037) — `local_node.cpp` + `sampler.cpp` `soundTick`
- วัด **ระยะสวิง (max − min) ใน 50 ms** (`SOUND_SAMPLES 100` × 0.5 ms) → แปลงเป็นค่า 30–100 (สูตร log, **ไม่ใช่ dB จริง**)
| ระดับ | ค่า | ผล |
|---|---|---|
| 1 เขียว | < **72** | — |
| 2 เหลือง | ≥ **72** | buzzer 0.5 วิ ครั้งเดียว (ไม่ถี่กว่า 30 วิ) |
| 3 แดง | ≥ **82** | **alarm แบบไฟไหม้**: buzzer 0.3/0.3 วิ จนเงียบลงต่อเนื่อง **3 วิ** · `live.noise_alarm = true` ส่งทันที · แถบแดง + ไซเรนทุกหน้าเว็บ · Discord · **ไม่ตัดไฟ** |
- ค่าที่วัดได้ตอนห้องเงียบ (หลังปรับ pot): ระดับ ≈ 57 · `p2p` ≈ 199
- ⚠️ เกณฑ์ 72/82 **ยังไม่ได้ปรับ**ตามค่าคุย/ตะโกนจริง (ต้องให้ p2p ≈ 610 → 72, ≈ 1230 → 82)
- `SOUND_DEBUG 1` พิมพ์ `[sound] dc= p2p= level=` ทุก 1 วิทาง USB (ใช้ตอนปรับ)

### 6.7 ประตู (E18 ตัวเดียว)
- บัง ≥ **30 ms** → buzzer ติ๊ด **0.2 วิ** + event `door_pass` · ต้องว่าง **0.5 วิ** ก่อนนับครั้งถัดไป
- นับเป็น `door_pass` ต่อรอบ 10 วิ · **ไม่เปิดไฟ ไม่นับคนในห้อง** (ไม่รู้ทิศเข้า/ออก)
- บังค้าง > 30 วิ → โมดูล e18_b "เสีย"

### 6.8 ปุ่ม + คำสั่งจากเว็บ
| ที่มา | ผล | หยุดอัตโนมัติ |
|---|---|---|
| ปุ่ม G32 กดครั้งแรก | ตัด relay ทันที · `manual/emergency_stop` | **10 นาที** |
| ปุ่ม G32 กดระหว่างหยุด | กลับอัตโนมัติ · `manual/resume_auto` | — |
| เว็บ ⛔ ตัดไฟฉุกเฉิน (`servo_stop`) | ตัด relay ทันที | **10 นาที** |
| เว็บ 💡 เปิด / 🌑 ปิด | ทำ 1 ครั้ง | **ไม่หยุด** (กฎกล้องทำงานต่อทันที) |
| เว็บ 🔔 เรียกในห้อง (`buzzer`) | ลำโพงดัง `duration_ms` (ค่าเริ่ม 1000, 50–3000) · ถี่กว่า 5 วิ → `rate_limited` | ไม่หยุด · ไม่ยุ่ง relay |
- ทุกคำสั่ง: บอร์ดเขียน `done_ms` + `result` พร้อมกัน → `cmd_latency_ms = done_ms − ts_ms` (นาฬิกา server ทั้งคู่) + event `manual`
- `result`: `ok` · `rate_limited` · `too_old` (> 5 นาที) · `unknown_cmd` · `refused_fire` · `busy`
- **ลำดับ buzzer:** ไฟไหม้ > เสียงดัง > เรียกจากเว็บ > ประตู · สวิตช์ Panasonic ปิด = ไม่ดังทุกกรณี

### 6.9 เครือข่าย + ความทนทาน
- reading เก็บใน ring buffer → เน็ตหลุดก็เก็บไว้ · กลับมาส่งย้อนหลังครบ (`buffered: true`) + event `reconnect`, `backfill`
- watchdog 60 วิ · นับจำนวนรีบูตใน NVS · บูตแล้ว relay ปิดเป็นอย่างแรก
- คำสั่ง control ที่ทำไปแล้วไม่ทำซ้ำ (จำ `ts_ms`)

---

## 7. ข้อมูลบน Firebase (data contract)

| path | เขียนโดย | เนื้อหา |
|---|---|---|
| `rooms/room-A/live` | บอร์ด 1 | reading ล่าสุด (ทับทุก 10 วิ / ทันทีเมื่อไฟไหม้-เสียงดัง) |
| `rooms/room-A/readings/{ts}` | บอร์ด 1 | ประวัติทุก 10 วิ |
| `rooms/room-A/events/{id}` | บอร์ด 1 | เหตุการณ์ |
| `devices/gw-1/health` | บอร์ด 1 | สุขภาพ gateway + modules ทุก 30 วิ |
| `devices/node-A/health` | บอร์ด 1 | สุขภาพบอร์ดกล้อง (ผ่าน UART) |
| `control/room-A` | เว็บ → บอร์ด | คำสั่ง + ผล |
| `alerts/{id}` | worker | แจ้งเตือน |
| `room_list/room-A` | เว็บ | ชื่อห้อง + ความจุ |
| `roles/gateway/{uid}` | admin | uid ที่เขียนข้อมูลบอร์ดได้ |
| `worker/heartbeat_ms` | worker | worker ยังทำงานอยู่ไหม |

**Reading (live / readings):** `room_id`, `ts` (วินาที), `server_ts` (ms), `people_ai`, `ai_conf` (0..1), `people_src`, `cam_online`, `node_online`, `people_ir` (null), `pir`, `door_pass`, `light_on` (จาก LDR), `fan_on` (สถานะ relay), `ldr`, `temp_c`, `humidity`, `sound_db`, `sound_level`, `noise_alarm`, `flame`, `mode` (`auto`/`paused`), `paused_left_s`, `empty_timer_s`, `stop`, `status` (`in_use`/`vacant`), `power_on`, `node_seq`, `node_ts`, `buffered` · **ค่าที่อ่านไม่ได้ = `null` ไม่ใช่ 0**

**Events:** `light_on` (+`latency_ms`, reason), `light_off` (reason), `light_fail`, `light_off_fail`, `door_pass`, `noise_alarm`, `manual` (+reason, `by`, `cmd_latency_ms`), `reboot`, `reconnect`, `backfill`

**Health gw-1:** `uptime_s`, `rssi`, `heap_free`, `reboots`, `reconnects`, `buffer_depth`, `pdr` (YOLO), `node_pdr` (UART), `last_seen`, `last_outage`, `modules.{e18_b, pir, flame, sound, ldr, dht11, relay_light, relay_fan, buzzer, button, camera, sensors, wifi}` = `{state: ok|warn|fail|off, msg, ...ค่า}`

**Rules (`database.rules.json`):** อ่านได้เมื่อล็อกอิน · `live`/`readings`/`devices` เขียนได้เฉพาะ uid ใน `roles/gateway` · `control/$room` เขียนได้ทุกคนที่ล็อกอิน (ต้องมี `cmd`, `by` เป็น string) · `events` คนทั่วไปเขียนได้เฉพาะ type `manual`

---

## 8. Dashboard (เว็บ)

เปิด: `npm run dev` → http://localhost:5173 · ล็อกอินด้วยบัญชี Firebase Auth

| หน้า | มีอะไร |
|---|---|
| **ภาพรวม** | KPI (ห้องว่าง/ใช้งาน/คนตอนนี้/อุปกรณ์ออนไลน์) · การ์ดห้อง: จำนวนคน/ความจุ, แหล่งนับ, ปัญหา, ชิป 🌀 พัดลม 📷 กล้อง ป้ายเสียง, ไฟ/LDR, อุณหภูมิ/ความชื้น, PIR, ประตู, โหมด, สรุปโมดูล |
| **หน้าห้อง** | การ์ด **สถานะตอนนี้** 10 ช่อง (คน+แหล่ง+ความมั่นใจ+สถานะ YOLO/บอร์ดกล้อง · ไฟ+LDR · พัดลม · อุณหภูมิ · ความชื้น · เสียง+ป้ายสี · PIR · คนผ่านประตู · ไฟไหม้ · โหมด) · แถบแดงไฟไหม้/เสียงดัง · แถบนับถอยหลังก่อนปิด · "บอร์ด offline" ถ้าไม่มีข้อมูล > 60 วิ · ค่า null แสดง "–" · **ควบคุม** 4 ปุ่ม + สถานะ "กำลังส่ง… → ทำแล้ว (x.x วิ) / กดถี่เกินไป" · ปัญหาตอนนี้ · โมดูลทุกตัว (real-time) · กราฟ: คน, ไฟ/พัดลม/PIR เปิด-ปิด, LDR, อุณหภูมิ/ความชื้น, เสียง · ไทม์ไลน์ภาษาไทย |
| **แจ้งเตือน** | รายการ alerts จาก worker + ack |
| **รายงาน** | สถิติรายชั่วโมง (จาก worker) |
| **สถานะระบบ** | ตารางอุปกรณ์ (RSSI, uptime, heap, reboot/reconnect, buffer, **PDR กล้อง + บอร์ดกล้อง**, เห็นล่าสุด) · สถานะ worker · โมดูล · metrics + ดาวน์โหลด CSV |
| **ทุกหน้า** | แถบแดงด้านบน + ไซเรนในเบราว์เซอร์ เมื่อไฟไหม้หรือเสียงดังระดับ 3 (ปุ่ม 🔇 ปิดเสียง) |

---

## 9. ระบบแจ้งเตือน (Worker → Discord)

รัน: `cd ~/Desktop/embed/roomsense/dashboard/dashboard && npm run worker` → ต้องขึ้น `discord:true` · `watching 1 rooms`

| แจ้งเตือน | เงื่อนไข (`shared/src/rules.ts`) | ช่องทาง |
|---|---|---|
| **fire** | `live.flame = true` | web + Discord + Telegram + Email (ตั้งค่าไว้แค่ Discord) |
| **light_fail** | event `light_fail` / `light_off_fail` หรือไฟติดค้างขณะไม่มีคน | web + Discord |
| **offline** | gateway/node เงียบ > 60 วิ | web + Discord |
| **module_fail** | โมดูลรายงาน `fail` ค้าง 60 วิ | web + Discord |
| **noise_high** | `sound_level = 3` หรือ `noise_alarm` | web + Discord (เพิ่ม 7 ธ.ค.) |
| temp_high | > 30 °C | web |
- ข้อความ Discord: ชื่อผู้ส่ง "RoomSense" · ไม่ ping @everyone · กันส่งซ้ำ (dedupe 10 นาที)

---

## 10. โครงสร้างโค้ดทุก repo

### 10.1 `team/firmware/` (Git: `Potez/Embed_Putter_Luv_Mom` branch **`gateway`**)
```
team/firmware/
├── PROTOCOL.md               สัญญา ESP-NOW v1 (NodePacket/CamPacket/Ack) — ยุคก่อน UART
├── shared/packets.h          struct packet ที่ทุกบอร์ดใช้ร่วม (static_assert ขนาด)
├── gateway/                  ★ เฟิร์มแวร์บอร์ด 1 (PlatformIO env: gateway)
│   ├── platformio.ini        board esp32dev · libs · include predictor ของ Flame
│   ├── README.md             คู่มือเดิม (§8 บางส่วนเก่า — ดู docs/LOGIC.md แทน)
│   ├── EVENTS_TABLE.md       ตาราง เหตุการณ์ → ระบบทำอะไร
│   └── src/
│       ├── main.cpp          setup(): relay ปิดก่อน → health/ring/sensors/buzzer/local/actuator/sampler/cloud/link → Wi-Fi → NTP → ESP-NOW → สร้าง task (espnow, sensor, actuator, cloud, link)
│       ├── config.h          ★ ค่าทั้งหมด: ขา · ฟีเจอร์ on/off · เวลา · เกณฑ์ (แก้ที่นี่ที่เดียว)
│       ├── secrets.h         (ignore) Wi-Fi + Firebase · ตัวอย่างใน secrets.example.h
│       ├── certs.h           root CA ของ Google สำหรับ HTTPS
│       ├── sampler.cpp/.h    ★ sensorTask ทุก 0.5 วิ: เลือกแหล่งนับคน · กฎเปิด/ปิด · เสียง · ไฟไหม้ · สร้าง Reading ทุก 10 วิ
│       ├── actuator.cpp/.h   ★ actuatorTask: สั่ง relay + ตรวจ LDR (ensureLight) · ปุ่ม G32 (ISR+debounce) · คำสั่ง manual · หยุดอัตโนมัติ
│       ├── relay.cpp/.h      ขับ relay active-LOW แบบ open-drain · relay_init_off()
│       ├── link_rx.cpp/.h    ★ linkTask: อ่าน `CAM` จาก USB (YOLO) + packet `N,…` จาก UART G33 (บอร์ดกล้อง) · seq/PDR · checksum
│       ├── espnow_rx.cpp/.h  ตัวรับ ESP-NOW + สถานะกล้อง (`espnow_inject_cam` รับค่า YOLO เข้ามาเป็น CamPacket)
│       ├── local_node.cpp/.h อ่าน PIR / Flame / KY-037 (p2p) / ประตู บนบอร์ด 1 แทน node ไร้สาย (USE_REMOTE_NODE 0)
│       ├── door_counter.cpp/.h E18 poll ทุก 5 ms · ติ๊ด + door_pass (โหมด B อย่างเดียว)
│       ├── sensors.cpp/.h    LDR · แปลงเสียง · DHT (ปิดอยู่ — อุณหภูมิมาจากบอร์ดกล้อง)
│       ├── buzzer.cpp/.h     buzzerTask: ลำดับความสำคัญ · จังหวะไฟไหม้ · จังหวะเสียงดัง
│       ├── firebase_client.cpp/.h ★ cloudTask: sign-in · ส่ง reading/event/health · อ่าน control · backfill · Discord-ready result/latency
│       ├── health.cpp/.h     สร้าง devices/*/health + modules ทุกตัว
│       ├── ring_buffer.cpp/.h buffer reading (struct Reading)
│       ├── predictor_glue.*  เชื่อม RoomSensePredictor (RandomForest ของ Flame)
│       └── wifi_diag.*       โหมดวินิจฉัย Wi-Fi (WIFI_DIAG)
├── cam_live/                 ★ เฟิร์มแวร์บอร์ด 2 (espressif32@6.9.0 = core 2.0.17)
│   ├── src/main.cpp          สำเนา OV7670Live ของโช + UART TX G17 + DHT22 G4 + packet ทุก 2 วิ (ไม่มี Wi-Fi)
│   ├── src/PersonDetector.*  TFLite person detection 96×96 (โช)
│   ├── src/cam/              driver esp32-camera ที่โชแก้ให้ OV7670 (เฟรม 319 ไบต์/บรรทัด)
│   └── tools/yolo_link.py    ★ YOLO บนโน้ตบุ๊ก → `CAM` เข้าบอร์ด 1 · ภาพสด http://localhost:8765 · reconnect เอง · กันรันซ้อน
├── docs/
│   ├── SUMMARY.md            ไฟล์นี้
│   ├── LOGIC.md              logic + data path + บรรทัดโค้ด
│   ├── DEMO.md               เปิดระบบวันเดโม
│   └── DASHBOARD_CHANGES.md  field ใหม่สำหรับเว็บ (ส่งโช)
├── sensor_test/              เมนูทดสอบเซนเซอร์ทีละตัว (1 flame, 2 LDR, 3 เสียง, 4 PIR, 6 E18, 7 นับ, 8 DHT, 9 buzzer, r/f relay, s ปุ่ม, 0 ทั้งหมด)
│   └── Embed_Putter_Luv_Mom/ (ignore) repo ของโช: Arduino/OV7670Live, tools/camera_viewer (live.py + venv)
├── servo_test/ servo_raw/    ทดสอบ servo (เลิกใช้ servo แล้ว — เปลี่ยนเป็น relay)
├── fan_relay/ + cam_fan/     ทดสอบกล้องนับคน → เปิด/ปิดพัดลมผ่าน relay
├── flame_scan/               ตรวจว่าสาย flame เข้าขาไหน
├── cam_node/ b_test/ buzzer_test/ dht_test/ door_test/ pin_probe/   โปรแกรมทดสอบอื่นๆ
├── mock_sender/              ส่ง packet จำลอง (ยุค ESP-NOW)
└── cam_test/                 (ignore) การทดลองกล้องบน core 3.x ที่ไม่สำเร็จ
```

### 10.2 `dashboard/dashboard/` (Git: branch **`feat/dashboard`**)
```
dashboard/dashboard/
├── package.json              npm workspaces: shared, web, worker · scripts: dev, worker, build, test, typecheck, sim, seed
├── database.rules.json       Firebase security rules
├── firebase.json             hosting/emulator config
├── .env (ignore) / .env.example   config + Discord webhook (example เว้นว่าง)
├── docs/firebase-schema.md   data contract (มีหัวข้อ additions 2026-12-06/07)
├── shared/                   โค้ดกลางที่ web + worker ใช้
│   ├── src/types.ts          ★ type ของ Reading, RoomEvent, ControlCommand, DeviceHealth, Alert
│   ├── src/logic.ts          ★ peopleOf, roomStatus, noiseLevel, roomIssues, liveModules, dash, liveAgeSec, MODULES
│   ├── src/rules.ts          ★ เงื่อนไขแจ้งเตือน + CHANNELS (ไป Discord/Telegram/Email)
│   └── test/rules.test.ts    vitest 27 tests
├── web/                      React + Vite
│   ├── src/App.tsx           layout, ล็อกอิน, แถบแดงไฟไหม้/เสียงดัง + ไซเรน
│   ├── src/pages/Overview.tsx   ภาพรวม
│   ├── src/pages/RoomDetail.tsx ★ หน้าห้อง (สถานะตอนนี้, ควบคุม, กราฟ, ไทม์ไลน์)
│   ├── src/pages/Health.tsx     สถานะระบบ
│   ├── src/pages/Alerts.tsx · Reports.tsx
│   ├── src/ui.tsx            component: StatTile, SoundBadge, NoiseMeter, ModuleGrid, eventText (ข้อความไทย)
│   ├── src/hooks.ts · firebase.ts · styles.css (โทนสว่าง/มืด)
└── worker/                   Node (firebase-admin)
    ├── src/index.ts          เริ่มทำงาน, ฟัง events
    ├── src/alerts.ts         สร้าง/ปิด alert ตาม rules
    ├── src/notify.ts         ส่ง Discord / Telegram / Email
    ├── src/aggregate.ts      สถิติรายชั่วโมง
    └── src/sim.ts · seed.ts  ตัวจำลอง gateway / ใส่ข้อมูลตัวอย่าง (ห้ามรันกับ Firebase จริงตอนเดโม)
```

### 10.3 `team/Roomsense_dataset/` (ML — Flame)
- ข้อมูลห้องจำลอง 4 วัน (86,384 แถว, 2 Hz) · `data/train.csv`, `test.csv`, `roomsense_schema.csv`
- `src/ml_pipeline/01–05*.ipynb` + `ML_REPORT.md` · `src/predictor_class/RoomSensePredictor` (C++ สำหรับ ESP32)
- โมเดล: **RandomForest 50 ต้น ลึก 6** · feature window 10 วิ + ประวัติย้อนหลัง (12 feature) · F1 leave-one-day-out **0.987** · test (วันที่ 4) F1 **0.975**, recall **1.000**
- สถานะตอนนี้: ฝังในเฟิร์มแวร์ รันจริง แต่ไม่ได้ใช้ตัดสิน (เปลี่ยนเป็นกฎจากกล้องตามที่ทีมตกลง)

---

## 11. ทีม — ใครทำอะไรมาแล้ว / ใครต้องทำอะไรต่อ

> ชื่อ GitHub ↔ คน: `Verawood Langvong` = **จีน** · `ShokulSet` / `sh0kul` = **โช** · `pasin-buakhaw` = **เฟลม (Flame)** · `Potez` = **เต้** (เจ้าของ repo) · **พัต** = ยังไม่มี commit ใน repo
> ⚠️ งาน "ต่อ" ของ **เต้** และ **พัต** ด้านล่างเขียนตามที่คุยกันในทีม — ให้ทั้งสองคนตรวจ/ยืนยันอีกครั้ง

### จีน — Gateway / Integration (บอร์ด 1 + การเชื่อมทุกส่วน)
**ทำแล้ว**
- เฟิร์มแวร์ gateway ทั้งหมด (`team/firmware/gateway/`): Wi-Fi, Firebase REST + sign-in, ring buffer/backfill, health/modules, ปุ่ม, buzzer, relay + LDR closed loop, กฎเปิด/ปิด, ไฟไหม้, เสียง, ประตู, คำสั่งจากเว็บ
- สายเชื่อมบอร์ดกล้อง ↔ gateway (UART G17→G33) + `link_rx` · ดัดแปลงเฟิร์มแวร์กล้องใน `cam_live/` (UART + DHT22)
- สคริปต์ `yolo_link.py` (YOLO → gateway) · แก้ปัญหาฮาร์ดแวร์ (relay 5V/3.3V, G39 glitch, pot เสียง/flame)
- ปรับ dashboard ของโชให้รับข้อมูลใหม่ทั้งหมด + ตั้ง Discord worker · เอกสาร `docs/*`
**ต่อ**
- ปรับเกณฑ์เสียง 72/82 ตามค่าจริง · ลบโค้ดตรวจสายชั่วคราว · ช่วยทุกคน integrate

### โช — Dashboard / Cloud / กล้อง
**ทำแล้ว**
- Dashboard ทั้งระบบ (React, Vite, `web/` `shared/` `worker/`), Firebase setup + rules, alert worker, Telegram/Email/**Discord** (`notify.ts`), ตัวจำลอง (`sim.ts`), test
- กล้อง OV7670 ใช้งานได้จริง: driver ที่แก้แล้ว (`src/cam`), `OV7670Live` (stream + person detection บนบอร์ด), `tools/camera_viewer/live.py` (YOLO บนโน้ตบุ๊ก)
**ต่อ**
- ลบ Discord webhook เก่าใน Discord (หลุดใน commit `44737cd`)
- ตัดสินใจเรื่อง `package-lock.json` · ตรวจหน้าเว็บที่จีนแก้ (commit `dccae84`) · deploy hosting (ถ้าจะใช้)
- (ถ้าต้องการ) หน้าเว็บแสดงภาพกล้อง/กราฟ PDR ระยะยาว

### เฟลม (Flame, `pasin-buakhaw`) — ML / Dataset / camera_board
**ทำแล้ว**
- เก็บ dataset ห้องจำลอง 4 วัน · EDA · ML pipeline 5 ขั้น · ML_REPORT · `RoomSensePredictor` (RandomForest บน ESP32) · อัปเดต schema `update(people_ai, people_ir)` (commit `ml:update_schema`)
- `camera_board` (17 พ.ย.) — โค้ดบอร์ดกล้องรุ่นแรก
**ต่อ**
- (ถ้ามีเวลา) เทรนใหม่ด้วยข้อมูลจริงจาก Firebase `readings` (มี `people_ai`, `pir`, `door_pass`, `sound_db`, `temp_c`) เพื่อใช้ร่วมกับกฎกล้อง · เขียนส่วน ML ในรายงาน

### พัต — ฮาร์ดแวร์ / การต่อวงจร (เดิมรับผิดชอบ Node เซนเซอร์ตาม PROTOCOL.md · ยังไม่มี commit ใน repo)
**ทำแล้ว (ตามแผนเดิม)**
- Node เซนเซอร์ PIR / E18 / KY-037 / Flame (ตอนนี้ย้ายมาต่อตรงบนบอร์ด 1 แทน node ไร้สาย)
**ต่อ — งานต่อวงจร + โค้ดทดสอบ**
- ต่อและจัดสายให้แน่น/เป็นระเบียบตามตารางขา (หัวข้อ 4) · ต่อหลอด LED กลับเข้า relay + **ติด LDR หันเข้าหลอดและกันแสงห้อง**
- ใช้ `sensor_test` ทดสอบเซนเซอร์ทีละตัวก่อนเดโม · ปรับ pot: Flame (ระยะจับไฟ), KY-037 (dc ≈ 1500–2500), PIR (Time ต่ำสุด)
- โค้ดที่ต้องดูแล: `sensor_test/src/main.cpp`, ค่าขาและเกณฑ์ใน `gateway/src/config.h` (`LDR_ON_THRESHOLD`, `SOUND_*`), โปรแกรมทดสอบ `flame_scan`, `door_test`, `dht_test`

### เต้ (`Potez`) — เอกสาร + ช่วยต่อวงจร
**ทำแล้ว**
- สร้าง repo ทีม `Potez/Embed_Putter_Luv_Mom` (initial commit 15 พ.ย.) · เป็นเจ้าของ repo (จัดการสิทธิ์/branch)
- เอกสารของโปรเจค (ตามที่ทีมแบ่งไว้)
**ต่อ — ร่วมกับพัตเรื่องต่อวงจร + เอกสาร**
- ช่วยต่อ/ตรวจสาย (โดยเฉพาะ UART G17→G33 + GND ร่วม, DHT22, relay, LDR) และถ่ายรูปการต่อสายไว้ใช้ในรายงาน
- รายงาน: ใช้ไฟล์นี้ + `LOGIC.md` + ผลทดสอบ (หัวข้อ 13) · วาดแผนภาพวงจร/pinout · ตาราง Testing
- อัดคลิปเดโมตามขั้นตอน (หัวข้อ 12.4)

---

## 12. วิธีเปิดระบบ / หยุด / อัปโหลด

### 12.1 เปิด (ลำดับสำคัญ)
1. เปิด hotspot `Febb222` (2.4 GHz) ค้างหน้าจอไว้
2. เสียบ USB บอร์ด 1 + บอร์ดกล้อง → `ls /dev/cu.usbserial-*` (ยืนยัน MAC ถ้าสลับ)
3. **YOLO** (Terminal 1):
   ```
   cd ~/Desktop/embed/roomsense/team/firmware/cam_live/tools && CAM_PORT=/dev/cu.usbserial-3 GW_PORT=/dev/cu.usbserial-0001 ~/Desktop/embed/roomsense/team/firmware/sensor_test/Embed_Putter_Luv_Mom/tools/camera_viewer/.venv/bin/python yolo_link.py
   ```
   ภาพสด: http://localhost:8765
4. **Worker แจ้งเตือน** (Terminal 2): `cd ~/Desktop/embed/roomsense/dashboard/dashboard && npm run worker`
5. **Dashboard** (Terminal 3): `cd ~/Desktop/embed/roomsense/dashboard/dashboard && npm run dev` → http://localhost:5173

### 12.2 หยุด
`pkill -f yolo_link.py; pkill -f "roomsense/dashboard/dashboard/node_modules/.bin/tsx"; pkill -f vite`

### 12.3 อัปโหลดเฟิร์มแวร์
- **ต้องหยุด `yolo_link.py` ก่อนอัปโหลดบอร์ด 1 ทุกครั้ง** (ใช้พอร์ตเดียวกัน)
- gateway: `cd ~/Desktop/embed/roomsense/team/firmware/gateway && ~/.platformio/penv/bin/pio run -t upload --upload-port /dev/cu.usbserial-0001`
- กล้อง: `cd ~/Desktop/embed/roomsense/team/firmware/cam_live && ~/.platformio/penv/bin/pio run -t upload --upload-port /dev/cu.usbserial-3`
- ดู log: `~/.platformio/penv/bin/pio device monitor -b 115200 -p /dev/cu.usbserial-0001` (ต้องรันใน Terminal จริง)

### 12.4 ลำดับคลิปเดโม
1. แนะนำอุปกรณ์ + แผนผัง → 2. ห้องว่าง (0 คน ไฟดับ) → 3. คนเข้า (กรอบเขียว ไฟติด เว็บ 1 คน) → 4. คนที่ 2 →
5. ทุกคนออก (3 วิ ไฟดับ) → 6. ผ่านประตู (ติ๊ด) → 7. เสียงดัง (alarm + Discord) → 8. ควบคุมจากเว็บ (เปิด/ปิด, เรียกในห้อง, ตัดไฟฉุกเฉิน, ปุ่ม G32) →
9. ไฟไหม้ (ตัดไฟ + buzzer + แถบแดง + Discord 🔥 → หาย 5 วิกลับปกติ) → 10. ปิด YOLO (สลับไป AI บนบอร์ด) → 11. ปิด hotspot 30 วิ (backfill) → 12. หน้าสถานะระบบ

---

## 13. ผลการทดสอบ + ค่าที่วัดได้

| รายการ | ผล |
|---|---|
| กล้อง init | `camera=OK detector=OK` · heap 126 KB |
| เฟรมกล้อง | ~1.8 เฟรม/วิ (จำกัดด้วย USB-serial 921600) |
| YOLO เห็นคน → `CAM 1` | conf ~0.6–0.8 ที่ระยะ 1–2 ม. |
| ตรวจคน → LDR ยืนยันไฟติด (`latency_ms`) | **~1.0 วิ** |
| เดินเข้า → ไฟติด | ~2–4 วิ |
| เดินออก → ไฟดับ | ~4–7 วิ |
| LDR เปิด / ปิด | ~3390 / ~1280 (เกณฑ์ 1540) |
| คำสั่งเว็บ → บอร์ดทำ (`cmd_latency_ms`) | 0.3–3 วิ |
| PDR YOLO / UART บอร์ดกล้อง | **100% / 100%** (lost 0, bad 0) |
| Firebase upload | ทุก 10 วิ · reconnect + backfill ทำงาน |
| Flame | ตรวจจับได้ทันที (`live.flame=true` → `light_off reason=fire` ภายใน ~1 วิ) |
| Discord | ส่งทดสอบสำเร็จ (HTTP 204, 0.65 วิ) · worker ส่ง `module_fail` จริงสำเร็จ |
| DHT22 | 25–26 °C / 74–77 % |
| เสียงห้องเงียบ | ระดับ ~57 (p2p ~199) |
| Wi-Fi | RSSI −55 ถึง −80 dBm (hotspot) |
| Test เว็บ | typecheck ผ่าน · vitest 27/27 · build ผ่าน |

---

## 14. ปัญหาที่เจอ + วิธีแก้ (บทเรียน)

| # | ปัญหา | สาเหตุ | วิธีแก้ |
|---|---|---|---|
| 1 | OV7670 ไม่ตอบบน core 3.x | SCCB repeated-start | ใช้ core 2.0.17 + driver ที่โชแก้ |
| 2 | ESP-NOW บนบอร์ดกล้องไม่ได้ | RAM ไม่พอ Wi-Fi | สาย UART |
| 3 | UART ที่ G39 อ่านไม่ได้ | glitch จาก ADC (errata) | ย้ายไป G33 |
| 4 | สาย UART "ต่อแล้ว" แต่ไม่มีข้อมูล | สายไม่ถึงขา | ทดสอบด้วย pull-down + อ่านขาตัวเอง → ต่อใหม่ |
| 5 | relay ไม่ปล่อย | 3.3V ไม่พอ relay 5V active-LOW | ปิดด้วยการปล่อยขาลอย |
| 6 | ไฟ/พัดลมกลับด้าน | สายโหลดอยู่ NC | ย้ายไป NO |
| 7 | relay "เสีย" ตลอด | LDR ไม่เห็นหลอด / เห็นแสงห้อง | หัน LDR เข้าหลอด · ล้างสถานะหลังไฟไหม้ 5 วิ |
| 8 | ไฟไม่เปิดหลัง light_fail | กฎเดิมบล็อก 60 วิ | เลิกบล็อก |
| 9 | กดเว็บแล้วระบบ "พัก" 10 นาที | กฎเดิมของทีม | เอาออก (เหลือแค่ตัดไฟฉุกเฉิน) |
| 10 | ไม่มีคนแต่ไฟไม่ดับ | PIR จับคนนอกภาพกล้อง | กล้องตัดสินคนเดียว 3 วิ |
| 11 | ตะโกนแล้วค่าเสียงไม่ขยับ | วัดค่าสูงสุด (DC) + pot ต่ำ | วัดระยะสวิง + ปรับ pot |
| 12 | Flame ค้าง "เจอไฟ" | pot ไวเกิน | ปรับ pot · ทดสอบด้วย `flame_scan` |
| 13 | กล้องค้าง / บอร์ดรีเซ็ตวน | รันสคริปต์ซ้อน · ปิดพอร์ตแล้ว drop DTR | กันรันซ้อน · ไม่ drop DTR · รอบูต 20 วิ |
| 14 | หลังอัปโหลด YOLO ไม่ถึงบอร์ด | handle พอร์ตตายเงียบ | ตรวจ log บอร์ด เงียบ 15 วิ → ต่อใหม่ |
| 15 | Wi-Fi ไม่ติด | hotspot ปิดเอง / 5 GHz | เปิดค้าง + Maximize Compatibility |
| 16 | Discord webhook หลุด | อยู่ใน `.env.example` | ย้ายไป `.env` + webhook ใหม่ + ignore key |
| 17 | การ์ดโมดูลไม่ตรงแถบไฟไหม้ | health ส่งทุก 30 วิ | เว็บซ้อนค่า live real-time |

---

## 15. ข้อจำกัด + สิ่งที่ยังค้าง

**ข้อจำกัด**
- ต้องมีโน้ตบุ๊กเปิดตลอดสำหรับ YOLO (ถ้าปิด ระบบสลับไป AI บนบอร์ด → นับได้แค่มี/ไม่มีคน)
- ภาพ 160×120 ~1.8 fps · คนไกลเกิน ~3 ม. หรือเห็นไม่เต็มตัว YOLO อาจไม่จับ
- ค่าเสียงเป็นค่าเทียบ ไม่ใช่ dB จริง · E18 ตัวเดียวรู้แค่ "มีคนผ่าน"
- ไม่มีการเข้ารหัสสาย UART (สายสั้นในห้องเดียว)

**ค้าง (เรียงตามความสำคัญ)**
1. ต่อหลอด LED กับ relay + ติด LDR หันเข้าหลอด (ตอนนี้มีแต่ relay พัดลม → `light_fail` ทุกครั้งที่เปิด) — **พัต / เต้**
2. ปรับเกณฑ์เสียง 72/82 ตามค่าคุย/ตะโกนจริง — **จีน + พัต**
3. ทดสอบไฟไหม้ → Discord แบบจับเวลา — **จีน**
4. ลบ Discord webhook เก่าใน Discord — **โช**
5. ลบโค้ดตรวจสายชั่วคราว (raw dump, pull-down check, `LINK …` echo, `SOUND_DEBUG`) — **จีน**
6. เอา `gateway/.pio/` ออกจาก git tracking · ตัดสินใจ `package-lock.json` — **จีน / โช**
7. สำรองไฟล์ความลับ (หัวข้อ 3.2) ไว้ที่ปลอดภัย — **ทุกคน**
8. (อนาคต) กล้องที่มี PSRAM เช่น ESP32-CAM → ส่งภาพผ่าน Wi-Fi ได้ ไม่ต้องใช้สาย/โน้ตบุ๊ก

---

## 16. ไทม์ไลน์ + Git

| วันที่ | เหตุการณ์ (commit) |
|---|---|
| 15 พ.ย. | สร้าง repo (เต้ · `Potez`) |
| 16 พ.ย. | dataset + ML pipeline (เฟลม) · dashboard + worker + Firebase (โช) |
| 17 พ.ย. | gateway แรก (จีน) · camera_board (เฟลม) |
| 19 พ.ย. | กล้อง OV7670 ใช้ได้: live stream + person detection (โช, PR #2) |
| 29 พ.ย. | gateway: เซนเซอร์บนบอร์ด, นับคน, buzzer, กฎห้อง, module status · dashboard รับ module status (จีน) |
| 6 ธ.ค. | ตัดระบบจองห้อง · Discord alerts (โช) · ml update_schema (เฟลม) |
| 7 ธ.ค. | **gateway v2** (`65e01c6`): YOLO + UART, logic ใหม่, relay fix, alarms · **dashboard** (`dccae84`): สถานะตอนนี้, ควบคุม, ไฟไหม้/เสียงดัง (จีน) |

| repo / branch | commit ล่าสุด |
|---|---|
| `Potez/Embed_Putter_Luv_Mom` → `gateway` (firmware) | `65e01c6` (+ ไฟล์นี้ยังไม่ push) |
| `Potez/Embed_Putter_Luv_Mom` → `feat/dashboard` | `dccae84` |
| `Potez/Embed_Putter_Luv_Mom` → `main` | กล้องของโช (merge PR #2) |
| `Potez/Embed_Putter_Luv_Mom` → `feat/camera-ov7670` | branch กล้องของโช |

ก่อนแก้โค้ดต่อ: `git pull` ทุกครั้ง · ห้าม commit ไฟล์ความลับ (หัวข้อ 3.2)
