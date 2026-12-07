# RoomSense — อธิบายโค้ดทั้งหมด (สำหรับเตรียมนำเสนอ)

> เอกสารนี้อธิบายว่า **โค้ดทุกส่วนทำงานอย่างไร** ตั้งแต่บอร์ดจนถึงเว็บ ให้ทุกคนในทีมเข้าใจทั้งระบบ
> (อาจารย์ให้ทุกคนต้องอธิบายได้ ไม่ใช่แค่ส่วนของตัวเอง)
> อ่านคู่กับ `SUMMARY.md` (ภาพรวม/อุปกรณ์/ทีม) และ `LOGIC.md` (ตัวเลข + บรรทัดโค้ด)

**สารบัญ**
0. เข้าใจทั้งระบบใน 1 นาที
1. พื้นฐานที่ต้องรู้ก่อนอ่านโค้ด
2. Gateway (บอร์ด 1) — `team/firmware/gateway/src/`
3. บอร์ดกล้อง (บอร์ด 2) — `team/firmware/cam_live/src/`
4. AI ทั้ง 3 ตัว (YOLO · AI บนบอร์ด · RandomForest)
5. Web — Dashboard + Worker แจ้งเตือน — `dashboard/dashboard/`
6. โค้ด C++ สำหรับทดสอบบอร์ด
7. เดินตามข้อมูลจริง 4 สถานการณ์ (end-to-end)
8. คำถามที่อาจารย์น่าจะถาม + คำตอบ
9. แต่ละคนควรอธิบายส่วนไหน

---

## 0. เข้าใจทั้งระบบใน 1 นาที

```
 [กล้อง OV7670] → บอร์ด 2 ──ภาพ (USB)──→ [โน้ตบุ๊ก: YOLO นับคน] ──"CAM 2 0.81"──→ บอร์ด 1
                  บอร์ด 2 ──สาย UART: "มีคน/ไม่มี + อุณหภูมิ"────────────────────→ บอร์ด 1
 [PIR, ประตู, Flame, เสียง, LDR, ปุ่ม] ───────────────────────────────────────────→ บอร์ด 1
                                                                                    │
     บอร์ด 1 (Gateway) ตัดสินใจทุก 0.5 วิ: เปิด/ปิด relay ไฟ+พัดลม, buzzer, ตัดไฟไหม้   │
                                                                                    ▼
                         Wi-Fi → Firebase (ฐานข้อมูลบน cloud) ← เว็บ (Dashboard) อ่าน/สั่ง
                                                             ← Worker (Node) → Discord
```

**ประโยคเดียว:** กล้องนับคน → บอร์ด 1 ตัดสินใจเปิด/ปิดไฟและพัดลม + ดูความปลอดภัย → ส่งข้อมูลขึ้น Firebase → เว็บแสดงผลและสั่งงานได้ → worker แจ้งเตือน Discord

**ทำไมแบ่งแบบนี้**
- **ตัดสินใจบนบอร์ด (edge):** เน็ตหลุดไฟก็ยังเปิด/ปิด/ตัดไฟไหม้ได้
- **YOLO บนโน้ตบุ๊ก:** ESP32 มี RAM แค่ ~300 KB · YOLO ต้องหลาย MB
- **สาย UART ระหว่างบอร์ด:** บอร์ดกล้องไม่มี RAM เหลือพอเปิด Wi-Fi

---

## 1. พื้นฐานที่ต้องรู้ก่อนอ่านโค้ด

| คำ | ความหมายในโปรเจคนี้ |
|---|---|
| **ESP32** | ไมโครคอนโทรลเลอร์ 2 คอร์ 240 MHz มี Wi-Fi · เขียนด้วย C++ (Arduino framework) |
| **Arduino `setup()` / `loop()`** | `setup()` รันครั้งเดียวตอนบูต · `loop()` รันวนไปเรื่อยๆ |
| **FreeRTOS task** | "โปรแกรมย่อย" ที่รันพร้อมกันบน ESP32 (เหมือน thread) · gateway แบ่งงานเป็น 6 task แทนการเขียนใน `loop()` อันเดียว |
| **Queue / Mutex** | ช่องส่งข้อมูลระหว่าง task อย่างปลอดภัย / ล็อกไม่ให้ 2 task แก้ข้อมูลเดียวกันพร้อมกัน |
| **Watchdog** | ถ้า task ค้างเกิน 60 วิ บอร์ดรีบูตเอง |
| **ISR (interrupt)** | ฟังก์ชันที่ฮาร์ดแวร์เรียกทันทีเมื่อขาเปลี่ยน (ใช้กับปุ่ม) |
| **GPIO** | ขาของบอร์ด (G13, G25 …) อ่าน/เขียน 0/1 |
| **ADC** | อ่านแรงดันแอนะล็อกเป็นตัวเลข 0–4095 (ใช้กับ LDR, KY-037) |
| **PWM** | สัญญาณเปิด-ปิดเร็วๆ (ใช้ขับ buzzer 2 kHz) |
| **UART / Serial** | สื่อสารทีละบิตผ่านสาย TX→RX · `Serial` = USB, `Serial2` = สายไปบอร์ดกล้อง · 115200 bit/s |
| **active-LOW** | ส่ง 0 (LOW) แล้วอุปกรณ์ทำงาน (relay, E18, flame) |
| **Firebase Realtime Database (RTDB)** | ฐานข้อมูล JSON บน cloud · บอร์ดเขียนผ่าน HTTPS REST · เว็บ/worker "ฟัง" การเปลี่ยนแปลงแบบ real-time |
| **PlatformIO** | เครื่องมือ build/upload โค้ด ESP32 (`pio run -t upload`) |
| **React** | library ทำหน้าเว็บ · หน้าเว็บ re-render เองเมื่อข้อมูลเปลี่ยน |
| **Node.js** | รัน JavaScript/TypeScript นอกเบราว์เซอร์ (ใช้ทำ worker) |

---

## 2. Gateway (บอร์ด 1) — `team/firmware/gateway/src/`

### 2.1 แผนผังไฟล์
| ไฟล์ | บทบาท (เปรียบเทียบ) |
|---|---|
| `main.cpp` | **ปุ่มสตาร์ท** — เตรียมทุกอย่างแล้วปล่อย task ทำงาน |
| `config.h` | **แผงตั้งค่า** — ขา, เวลา, เกณฑ์ ทั้งหมดอยู่ที่นี่ |
| `sampler.cpp` | **สมอง** — อ่านเซนเซอร์ทุก 0.5 วิ ตัดสินใจ สร้างข้อมูลส่ง cloud |
| `actuator.cpp` | **มือ** — สั่ง relay + ตรวจด้วย LDR · ปุ่มฉุกเฉิน |
| `relay.cpp` | **สวิตช์** — ขับขา relay ระดับฮาร์ดแวร์ |
| `link_rx.cpp` | **หู** — ฟังข้อมูลจาก YOLO (USB) และบอร์ดกล้อง (UART) |
| `espnow_rx.cpp` | ที่เก็บค่ากล้อง (เดิมรับไร้สาย ESP-NOW · ตอนนี้ YOLO ถูกใส่เข้ามาที่นี่) |
| `local_node.cpp` | อ่าน PIR / Flame / เสียง / ประตู บนบอร์ดเอง |
| `door_counter.cpp` | อ่านเซนเซอร์ประตูทุก 5 ms |
| `sensors.cpp` | LDR · แปลงค่าเสียง · อุณหภูมิ |
| `buzzer.cpp` | **ปาก** — เล่นเสียงตามลำดับความสำคัญ |
| `firebase_client.cpp` | **ปากส่งข่าว** — คุยกับ Firebase (ส่งข้อมูล/อ่านคำสั่ง) |
| `health.cpp` | **ใบตรวจสุขภาพ** — สถานะทุกโมดูล |
| `ring_buffer.cpp` | **กล่องเก็บของ** — เก็บข้อมูลไว้ตอนเน็ตหลุด |
| `predictor_glue.cpp` | ต่อโมเดล RandomForest ของเฟลม |
| `certs.h` / `secrets.h` / `wifi_diag.cpp` | ใบรับรอง HTTPS / รหัสผ่าน / โหมดวิเคราะห์ Wi-Fi |

### 2.2 ลำดับการบูต — `main.cpp`
```cpp
void setup() {
  relay_init_off();      // 1) สำคัญสุด: ปิด relay ก่อนทำอะไร (ไฟไม่กระพริบตอนบูต)
  Serial.begin(115200);  // 2) USB log
  setupWatchdog();       // 3) ค้าง 60 วิ = รีบูต
  health_init(); ring_init(); sensors_init(); buzzer_init();
  local_node_init();     //    PIR/Flame/เสียง/ประตู
  actuator_init();       //    ปุ่ม G32 + interrupt
  sampler_init(); cloud_init();
  link_init();           //    เปิด Serial2 รับจากบอร์ดกล้อง (G33)
  WiFi.begin(...);       // 4) ต่อ Wi-Fi (hotspot 2.4 GHz)
  configTime(..., "pool.ntp.org");   // 5) ขอเวลาจริง (ใช้เป็น timestamp)
  espnow_init();
  xTaskCreatePinnedToCore(espnowTask,  ...);   // 6) ปล่อย task
  xTaskCreatePinnedToCore(sensorTask,  ...);
  xTaskCreatePinnedToCore(actuatorTask,...);
  xTaskCreatePinnedToCore(cloudTask,   ...);
  xTaskCreatePinnedToCore(linkTask,    ...);
}
void loop() { vTaskDelete(nullptr); }   // ไม่ใช้ loop — ทุกอย่างอยู่ใน task
```

### 2.3 Task ทั้งหมด (ทำงานพร้อมกัน)
| task | ไฟล์ | ความถี่ | หน้าที่ |
|---|---|---|---|
| `sensorTask` | sampler.cpp | ทุก 500 ms | อ่านทุกเซนเซอร์ → ตัดสินใจ → ส่งคำขอให้ actuator → ทุก 10 วิ สร้าง Reading |
| `actuatorTask` | actuator.cpp | รอคิว + เช็คปุ่มทุก 10 ms | สั่ง relay + ตรวจ LDR · จัดการปุ่ม |
| `cloudTask` | firebase_client.cpp | วนทุก 100 ms | ส่ง reading/event/health · อ่านคำสั่งจากเว็บ |
| `linkTask` | link_rx.cpp | ทุก 20 ms | อ่านบรรทัด `CAM` (USB) และ `N,…` (UART) |
| `buzzerTask` | buzzer.cpp | ตลอด | เล่นเสียงจากคิว / จังหวะไฟไหม้-เสียงดัง |
| `espnowTask` | espnow_rx.cpp | ตลอด | รับ packet ไร้สาย (สำรอง) |
| esp_timer `door` | door_counter.cpp | ทุก 5 ms | อ่าน E18 เร็วๆ (คนเดินผ่านเร็ว) |

**ทำไมแยก task:** งานบางอย่างช้า (ส่ง HTTPS ใช้ 0.3–3 วิ) ถ้าเขียนรวมกัน การอ่านเซนเซอร์และสั่งไฟจะค้างตาม · แยก task แล้วสมองยังทำงานทุก 0.5 วิ แม้เน็ตช้า

### 2.4 สมอง — `sampler.cpp` `sensorTask` (หัวใจของระบบ)
ทุก 0.5 วิ ทำตามลำดับ:
```cpp
espnow_take_sample(&snap);   // 1) ดึงค่าล่าสุด: จำนวนคน YOLO + PIR/Flame/เสียง (local_node_fill)
const bool camOnline  = espnow_cam_age_ms() <= CAM_OFFLINE_MS;   // YOLO ส่งมาใน 10 วิ?
const bool nodeOnline = camnode_online();                         // บอร์ดกล้องส่งมาใน 10 วิ?
const uint8_t src = camOnline ? SRC_YOLO : nodeOnline ? SRC_BOARD : SRC_PIR;   // 2) เลือกแหล่ง
const int16_t people = (src==SRC_YOLO) ? camPeople : (src==SRC_BOARD) ? camnode_presence() : -1;
if (door_take_pass()) s_doorPasses++;                              // 3) นับคนผ่านประตู
soundTick(snap.sound_max, now);                                    // 4) เสียง 3 ระดับ
if (fire != s_prevFlame) { ...ตัดไฟ + buzzer + ส่งทันที... }        // 5) ไฟไหม้ มาก่อนทุกอย่าง
if (src != SRC_PIR) cameraRules(people, ...); else pirRules(pir, ...);   // 6) กฎเปิด/ปิด
if (!predictor_add_row(...)) continue;                             // 7) โมเดล (ครบ 20 แถว = 10 วิ)
pushReading(buildReading(...));                                    // 8) สร้างข้อมูลส่ง cloud
```

**กฎเปิด/ปิดเมื่อมีกล้อง — `cameraRules()`**
```cpp
if (camPeople >= 1 && !lightOn && !blocked) requestOn("camera", now);   // เห็นคน → เปิด
if (!lightOn || blocked || camPeople >= 1) { s_emptySince = 0; return; } // มีคน → ยกเลิกนับถอยหลัง
if (camPeople < 0) { /* ไม่มีค่า → หยุดนาฬิกาไว้ */ return; }
if (!s_emptySince) s_emptySince = now;                                    // เริ่มนับถอยหลัง
if (now - s_emptySince < EMPTY_CHECK_MS) return;                          // ยังไม่ครบ 3 วิ
requestOff("camera_empty", now);                                          // ครบ → ปิด
```
- `requestOn/Off` **ไม่ได้สั่ง relay เอง** แต่ส่งคำขอเข้าคิวของ actuator (แยกสมองกับมือ)
- `blocked = fire || paused` — ไฟไหม้หรือหยุดอัตโนมัติ ห้ามเปิด

**เสียง — `soundTick()`:** ค่า p2p → แปลงเป็นระดับ 30–100 → ระดับ 1/2/3 · ระดับ 3 เปิด alarm ต่อเนื่อง (`buzzer_noise(true)`) + event `noise_alarm` + ส่งข้อมูลทันที · เงียบลง 3 วิ → ปิด alarm

**Reading (`ring_buffer.h` struct `Reading`):** ก้อนข้อมูล 1 ชิ้นต่อ 10 วิ — `people_ai`, `pir`, `light_on`, `fan_on`, `ldr`, `temp_c`, `humidity`, `sound_db`, `sound_level`, `noise_alarm`, `flame`, `door_pass`, `mode`, `cam_online`, `node_online`, `people_src` …

### 2.5 มือ — `actuator.cpp` + `relay.cpp`
```cpp
// คำขอจาก sampler หรือเว็บ → คิว → actuatorTask → ensureLight()
static void ensureLight(const ActuatorCmd& c) {
  if (want && s_fire) return;                              // ไฟไหม้: ห้ามเปิด
  if (relay_light() == want && relay_fan() == want) return; // อยู่สถานะนั้นแล้ว
  for (int attempt = 1; attempt <= 2; attempt++) {
    switchOnce(want, attempt);          // relay_set(want, want) = ไฟ + พัดลมพร้อมกัน
    waitAbortable(LIGHT_VERIFY_WAIT_MS);// รอ 1 วิ (ระหว่างรอ เช็คปุ่มทุก 10 ms)
    if (sensors_light_on() == want) {   // LDR ยืนยัน?
      events_post(want ? EVT_LIGHT_ON : EVT_LIGHT_OFF, ..., latency, reason);
      return;
    }
  }
  events_post(want ? EVT_LIGHT_FAIL : EVT_LIGHT_OFF_FAIL, ...);   // 2 ครั้งไม่ผ่าน
}
```
**ขับ relay (`relay.cpp`):**
```cpp
static void drive(uint8_t pin, bool on) {
  if (on) { digitalWrite(pin, LOW); pinMode(pin, OUTPUT); }  // เปิด = ดึงลง 0V
  else    { pinMode(pin, INPUT); }                           // ปิด = ปล่อยลอย → บอร์ด relay ดึงขึ้น 5V เอง
}
```
เหตุผล: บอร์ด relay ใช้ 5V แต่ ESP32 ส่งได้ 3.3V → ถ้าส่ง HIGH relay ไม่ปล่อย (ทดสอบแล้ว)

**ปุ่ม G32:** ISR จับขอบสัญญาณ → task ยืนยันว่ากดค้าง ≥ 50 ms (debounce) → กดครั้งแรก = ตัดไฟ + หยุดอัตโนมัติ 10 นาที · กดอีกครั้ง = กลับอัตโนมัติ

### 2.6 หู — `link_rx.cpp`
- อ่าน **2 พอร์ตพร้อมกัน** ทีละตัวอักษร ประกอบเป็นบรรทัด (ไม่ใช้ `String` เพื่อไม่ให้ heap แตก)
- **USB (`Serial`)**: บรรทัด `CAM 2 0.81 57` → `handleCam()` → `espnow_inject_cam(2, 81, 57)` = เก็บเหมือนกล้องไร้สาย
- **UART (`Serial2` ขา G33)**: `N,1,57,1,66,25.8,76.0*7A` → `handleNode()`:
  1. ตรวจ **checksum** (XOR ทุกตัวอักษรก่อน `*` ต้องเท่ากับเลขหลัง `*`) — ผิด = ทิ้ง นับ `bad`
  2. แยกด้วยจุลภาค → node_id, seq, presence, conf, temp, hum
  3. ตรวจ **seq**: เลขกระโดด = packet หาย (`lost`) · ซ้ำ = `dup` · ลดลง = บอร์ดกล้องรีบูต
  4. เก็บค่า + เวลาที่ได้ → `camnode_online()` = ได้ภายใน 10 วิ
- **PDR** = ได้ ÷ (ได้ + หาย) → ส่งขึ้น health

### 2.7 ปากส่งข่าว — `firebase_client.cpp` `cloudTask`
```cpp
for (;;) {
  if (WiFi.status() != WL_CONNECTED) { networkDown(); continue; }  // เน็ตหลุด → จำเวลาเริ่มหลุด
  if (!cloud_time_synced()) continue;            // ยังไม่ได้เวลาจริงจาก NTP ห้ามส่ง
  if (!s_haveToken || tokenTooOld()) login();    // ล็อกอิน Firebase (อีเมล/รหัส) ได้ token 1 ชม.
  if (ครบ 30 วิ) uploadHealth();                 // สุขภาพ + โมดูล
  uploadReadings();                              // ดึงจาก ring buffer ส่งทีละก้อน (PATCH ทั้ง live + readings/{ts})
  if (ครบ 3 วิ) pollControl();                   // อ่านคำสั่งจากเว็บ
  uploadEvents();                                // ส่ง event ในคิว
}
```
- **ring buffer:** sampler ใส่ข้อมูลไว้ก่อน · ส่งสำเร็จค่อยลบ → เน็ตหลุดข้อมูลไม่หาย · กลับมาแล้วส่งย้อนหลัง (`buffered: true`) + event `backfill`
- **backoff:** ส่งไม่ได้ → รอ 1, 2, 4 … สูงสุด 30 วิ ก่อนลองใหม่ (ไม่ถล่ม server)
- **pollControl():** อ่าน `control/room-A` → ถ้ามีคำสั่งใหม่ (ยังไม่มี `done_ms`) → ทำ → เขียน `{done_ms, result}` ครั้งเดียว → อ่าน `done_ms` กลับ → `cmd_latency_ms = done_ms − ts_ms` → event `manual`

### 2.8 อื่นๆ
- **`local_node.cpp`**: อ่าน PIR, Flame, ประตู · เสียง: อ่าน KY-037 100 ครั้งใน 50 ms หา **max − min** (ความดัง)
- **`door_counter.cpp`**: esp_timer ทุก 5 ms · บังลำแสง ≥ 30 ms = คนผ่าน → ติ๊ด + นับ · ต้องว่าง 0.5 วิก่อนนับต่อ
- **`buzzer.cpp`**: คิวเสียง + ลำดับ ไฟไหม้ (4) > เสียงดัง (3) > เรียกจากเว็บ (2) > ประตู (1) · เสียงสำคัญกว่าตัดเสียงที่น้อยกว่า
- **`health.cpp`**: สร้างรายงานทุกโมดูล `{state: ok/warn/fail/off, msg}` เช่น ประตูบังค้าง > 30 วิ = fail
- **`predictor_glue.cpp`**: ส่ง `(people_ai, people_ir)` ให้ `RoomSensePredictor.update()` ทุก 0.5 วิ → ได้ `power_on` ทุก 10 วิ (บันทึกอย่างเดียว)

---

## 3. บอร์ดกล้อง (บอร์ด 2) — `team/firmware/cam_live/src/main.cpp`

**พื้นฐาน:** โค้ดกล้องของโช (`OV7670Live`) + ส่วนที่จีนเพิ่ม (UART + DHT22) · ต้อง build ด้วย **Arduino core 2.0.17** (core 3 คุยกับ OV7670 ไม่ได้)

```cpp
void setup() {
  Serial.begin(921600);                 // USB เร็วสุดเพื่อส่งภาพ
  detector.begin();                     // โหลดโมเดล AI (จอง RAM 81 KB ก่อน — ต้องจองก่อนกล้อง)
  detBuf = malloc(160*120*2);           // ที่เก็บภาพสำเนาให้ AI
  esp_camera_init(&c);                  // กล้อง QQVGA 160×120 RGB565, XCLK 20 MHz
  xTaskCreatePinnedToCore(detectTask, ...);   // task AI แยก (ใช้เวลา ~5 วิ/ภาพ)
  Serial2.begin(115200, SERIAL_8N1, -1, 17);  // UART TX ขา 17 → บอร์ด 1
  dht.begin();                                // DHT22 ขา 4
}
void loop() {
  if (ครบ 2 วิ) sendLinkPacket();       // ส่งสถานะให้บอร์ด 1
  if (Serial.read() == 's') {           // โน้ตบุ๊กขอภาพ
    fb = esp_camera_fb_get();
    Serial.printf("FRAME %u %u %u\n", ...); Serial.write(fb->buf, fb->len);
    Serial.printf("DET %.3f ...\n", ...);    // ผล AI บนบอร์ดแนบท้าย
  }
  // ถ้า AI ว่าง: ส่งภาพล่าสุดให้ detectTask
}
static void sendLinkPacket() {
  t = dht.readTemperature(); h = dht.readHumidity();
  presence = detCount ? (lastDet.isPerson ? 1 : 0) : -1;     // ยังไม่เคยวิเคราะห์ = -1
  snprintf(body, "N,%d,%lu,%d,%d,%s,%s", NODE_ID, ++linkSeq, presence, conf, ts, hs);
  x = XOR ทุกตัวอักษร;  Serial2.printf("%s*%02X\n", body, x);
}
```
- **ไม่เปิด Wi-Fi** เพราะ RAM เหลือ ~126 KB
- driver กล้องใน `src/cam/` เป็นของโชที่แก้ให้รับภาพ OV7670 (บรรทัดละ 319 ไบต์ เพราะ ESP32 ทำหาย 1 ไบต์/บรรทัด)

---

## 4. AI ทั้ง 3 ตัว

### 4.1 YOLO บนโน้ตบุ๊ก — `cam_live/tools/yolo_link.py` (ตัวหลักที่นับคน)
```
camera_loop (thread 1)                         gateway_loop (thread 2)
  ส่ง 's' → อ่าน FRAME 34,560 ไบต์               ทุก 2 วิ:
  decode RGB565 → RGB → หมุน 90° → ขยาย 4×         count = median(5 เฟรมล่าสุด)
  YOLOv8n.predict(class=person, conf≥0.4)         เขียน "CAM <count> <conf> <seq>" ไปบอร์ด 1
  เก็บจำนวนกล่องลง window (5 เฟรม)                เงียบ 15 วิ (บอร์ดรีเซ็ต) → ต่อพอร์ตใหม่
  วาดกรอบ → เว็บ http://localhost:8765           ไม่มีภาพใหม่ 5 วิ → หยุดส่ง (บอร์ดจะสลับไป AI บนบอร์ด)
```
- **YOLOv8n** = โมเดลตรวจจับวัตถุ (รุ่นเล็กสุด n = nano) ฝึกมาจาก COCO 80 คลาส · เราใช้แค่คลาส 0 = person
- **ทำไม median 5 เฟรม:** กันนับผิดแวบเดียว (เช่นเฟรมเดียวเห็นเงาเป็นคน)
- **decode:** ภาพ RGB565 = 2 ไบต์/พิกเซล (แดง 5 บิต เขียว 6 บิต น้ำเงิน 5 บิต) · หา offset บรรทัดที่ภาพเนียนที่สุด (เพราะไบต์หาย)
- เปิดพอร์ตบอร์ด 1 แบบ **ไม่รีเซ็ตบอร์ด** (`dtr=False, rts=False`) · กันรันซ้อน 2 ตัว

### 4.2 AI บนบอร์ดกล้อง — `PersonDetector.cpp` (ตัวสำรอง)
1. **preprocess:** หาจุดเริ่มบรรทัด → ตัดกลางภาพเป็นสี่เหลี่ยมจัตุรัส → ย่อเป็น **96×96 ขาวดำ**
2. **TensorFlow Lite Micro:** โมเดล person_detection (MobileNet v1 0.25, int8) ใช้ RAM 81 KB
3. ได้ 2 ค่า: ความน่าจะเป็น "มีคน" / "ไม่มีคน" · **มีคน ≥ 0.6 → presence = 1**
4. ใช้เวลา ~5 วิต่อภาพ → บอกได้แค่ **มี/ไม่มีคน** (นับจำนวนไม่ได้)

### 4.3 RandomForest ของเฟลม — `Roomsense_dataset/` + `predictor_glue.cpp`
- **ข้อมูล:** ห้องจำลอง 4 วัน 86,384 แถว (2 Hz) · ตุ๊กตากระดาษ 0–6 ตัว · label `power_on` จาก log ผู้ทดลอง
- **feature 12 ตัว ต่อ window 10 วิ:** จำนวนคนสูงสุด/เฉลี่ย, สัดส่วนเวลาที่เห็นคน, กล้องหาย, ประตู, ค่าย้อนหลัง (rolling) เช่น `cam_max_roll6`, `since_cam_s`
- **โมเดล:** RandomForest 50 ต้น ลึก 6 · F1 leave-one-day-out 0.987 · test วันที่ 4 F1 0.975 recall 1.000 (ไม่เคยตัดไฟขณะมีคน)
- **บนบอร์ด:** แปลงเป็นโค้ด C++ (`RoomSensePredictor.h` + `model_weights.h`) รันทุก 0.5 วิ
- **สถานะ:** รันจริงและบันทึก `power_on` แต่ทีมเลือกใช้ **กฎจากกล้อง** ตัดสินแทน (ตอบสนองเร็วกว่า เข้าใจง่าย กล้อง YOLO แม่นพอ)

---

## 5. Web — `dashboard/dashboard/`

### 5.1 โครงสร้าง (npm workspaces 3 ส่วน)
| ส่วน | ภาษา | หน้าที่ |
|---|---|---|
| `shared/` | TypeScript | **โค้ดกลาง** — type ข้อมูล, logic คำนวณ, กฎแจ้งเตือน (web + worker ใช้ร่วม → เงื่อนไขตรงกันเสมอ) |
| `web/` | React + Vite | หน้าเว็บในเบราว์เซอร์ |
| `worker/` | Node + firebase-admin | โปรแกรมเบื้องหลัง: แจ้งเตือน + สถิติ |

### 5.2 เว็บรับข้อมูล real-time — `web/src/hooks.ts`
```ts
export function useValue<T>(path) {            // "ฟัง" path ใน Firebase
  const [val, setVal] = useState<T>();
  useEffect(() => onValue(ref(db, path), (s) => setVal(s.val())), [path]);
  return val;                                  // ค่าเปลี่ยน → React วาดหน้าใหม่เอง
}
// useLives(rooms)  → rooms/{id}/live  ทุกห้อง
// useReadings(id)  → rooms/{id}/readings ช่วงเวลา (กราฟ)
// useEvents(id)    → rooms/{id}/events (ไทม์ไลน์)
// useDevices()     → devices/*/health (สถานะระบบ)
```
**ไม่ต้องกด refresh** — บอร์ดเขียน Firebase → Firebase ดันค่าใหม่มาที่เบราว์เซอร์ทันที

### 5.3 หน้าเว็บ — `web/src/`
| ไฟล์ | หน้า / ส่วน |
|---|---|
| `App.tsx` | เมนู · ล็อกอิน · เส้นทาง (`/`, `/room/:id`, `/reports`, `/alerts`, `/health`) · **แถบแดง + ไซเรน** ไฟไหม้/เสียงดัง (ใช้ Web Audio สร้างเสียง) |
| `pages/Overview.tsx` | การ์ดทุกห้อง |
| `pages/RoomDetail.tsx` | `NowCard` (สถานะตอนนี้) · `Controls` (ปุ่ม) · กราฟ (Recharts) · `OnOffStrip` · ไทม์ไลน์ |
| `pages/Health.tsx` | ตารางอุปกรณ์ + PDR + โมดูล |
| `pages/Alerts.tsx` · `Reports.tsx` | แจ้งเตือน · สถิติรายชั่วโมง |
| `ui.tsx` | ชิ้นส่วน: `StatTile`, `SoundBadge`, `NoiseMeter`, `ModuleGrid`, `eventText()` (แปล event เป็นภาษาไทย) |
| `shared/src/logic.ts` | `roomStatus()` (ว่าง/ใช้งาน/offline/ไฟไหม้), `noiseLevel()`, `roomIssues()` (ปัญหาตอนนี้), `liveModules()` (ซ้อนค่าไฟไหม้ real-time ลงการ์ดโมดูล), `dash()` (null → "–") |

### 5.4 กดปุ่มบนเว็บ → บอร์ดทำ (round-trip)
```ts
// RoomDetail.tsx Controls
await set(ref(db, `control/${roomId}`), {
  cmd, by: email, ts_ms: serverTimestamp(),     // เวลา server (ไม่ใช่นาฬิกาเครื่องผู้ใช้)
  ...(cmd === "buzzer" ? { duration_ms: 1000 } : {}),
});
```
1. เว็บเขียน `control/room-A` → สถานะ "⏳ กำลังส่ง…"
2. บอร์ดอ่านทุก 3 วิ (`pollControl`) → ทำ → เขียน `done_ms` + `result`
3. เว็บเห็น `done_ms` → "✅ ทำแล้ว (x.x วิ)" หรือ "กดถี่เกินไป"
4. บอร์ดเขียน event `manual` → ขึ้นไทม์ไลน์

### 5.5 Worker แจ้งเตือน — `worker/src/`
```
index.ts   : เริ่ม → ฟัง room_list, live, devices, events → ทุก 10 วิ alertCycle() · ทุก 60 วิ สถิติ · heartbeat ทุก 30 วิ
alerts.ts  : alertCycle():
               1. snapshot ข้อมูลล่าสุด
               2. conditions(snapshot)  ← จาก shared/rules.ts (ไฟไหม้? ไฟไม่ตอบสนอง? offline? โมดูลเสีย? เสียงดัง?)
               3. เงื่อนไขต้องค้างนานพอ (hold) เช่น module_fail 60 วิ
               4. ใหม่ → เขียน alerts/{id} → notify()
               5. หายแล้ว → resolved_ms · offline หาย → "กลับมาออนไลน์แล้ว"
notify.ts  : ดู CHANNELS[type] → sendDiscord() (POST ไป webhook) / Telegram / Email
             กันส่งซ้ำ 10 นาที (ไฟไหม้ส่งซ้ำทุก 1 นาทีจนกว่าจะหาย)
```
- worker ใช้ **Admin key** (ข้ามกฎความปลอดภัย) · เว็บใช้บัญชีผู้ใช้ (ต้องผ่าน `database.rules.json`)

### 5.6 ความปลอดภัย — `database.rules.json`
อ่านได้เมื่อล็อกอิน · ข้อมูลบอร์ด (`live`, `readings`, `devices`) เขียนได้เฉพาะ uid ใน `roles/gateway` · คำสั่ง `control` เขียนได้ทุกคนที่ล็อกอิน · event ผู้ใช้เขียนได้แค่ type `manual`

---

## 6. โค้ด C++ สำหรับทดสอบบอร์ด (ใช้ตอนต่อวงจร/หาปัญหา)

| โปรเจค | ทำอะไร | ใช้เมื่อ |
|---|---|---|
| `sensor_test/` | **เมนูทดสอบทีละตัว** ทาง Serial: `1` Flame · `2` LDR · `3` เสียง · `4` PIR · `6` E18 · `7` นับคนผ่าน · `8` DHT (ตรวจรุ่นเอง) · `9` buzzer · `r`/`f` relay · `s` ปุ่ม · `0` ทุกตัว · `m` เมนู | ต่อเซนเซอร์ใหม่ / ก่อนเดโม |
| `flame_scan/` | อ่านทุกขาพร้อมกัน บอกว่าขาไหนเปลี่ยนตอนจุดไฟ | ไม่รู้ว่าสาย DO เข้าขาไหน |
| `fan_relay/` + `cam_fan/cam_fan.py` | กล้องนับคน → เปิด/ปิด relay พัดลม (ต้นแบบก่อนรวมใน gateway) | ทดสอบ relay + กล้องแยก |
| `servo_test/`, `servo_raw/` | หมุน servo 0°/100° (`servo_raw` สร้าง PWM เอง + อ่านขากลับ) | สมัยใช้ servo กดสวิตช์ (เลิกใช้แล้ว) |
| `door_test/`, `b_test/` | ทดสอบ E18 | ปรับเซนเซอร์ประตู |
| `dht_test/` | ทดสอบ DHT | อุณหภูมิอ่านไม่ได้ |
| `buzzer_test/` | ทดสอบเสียง buzzer | |
| `pin_probe/` | ตรวจขา | หาขาที่ใช้ได้ |
| `cam_node/` | ต้นแบบบอร์ดกล้องแบบ node | อ้างอิง |
| `mock_sender/` | ส่ง packet ปลอม (ยุค ESP-NOW) | ทดสอบ gateway โดยไม่มีเซนเซอร์ |

---

## 7. เดินตามข้อมูลจริง 4 สถานการณ์

### A. คนเดินเข้าห้อง
1. **บอร์ดกล้อง** จับภาพ → โน้ตบุ๊กขอ (`s`) → ได้ภาพ
2. **yolo_link.py** YOLO เจอคน 1 กล่อง → median 5 เฟรม = 1 → ส่ง `CAM 1 0.78 120`
3. **link_rx.cpp** ได้บรรทัด → `espnow_inject_cam(1, 78, 120)`
4. **sampler.cpp** (รอบ 0.5 วิถัดไป) แหล่ง = YOLO, people = 1 → `cameraRules` → `requestOn("camera")`
5. **actuator.cpp** รับคำขอ → `relay_set(true,true)` → G13/G25 = LOW → relay ติด → ไฟ + พัดลมทำงาน
6. รอ 1 วิ → **LDR** สว่าง > 1540 → event `light_on` (`latency_ms ≈ 1000`)
7. **firebase_client.cpp** ส่ง event · รอบ 10 วิ ส่ง reading (`people_ai: 1`, `fan_on: true`)
8. **เว็บ** เห็น `live` เปลี่ยน → 👥 1 คน · ไฟเปิด · ไทม์ไลน์ "💡 เปิดไฟ + พัดลม · กล้องเห็นคน · ตอบสนอง 1.0 วิ"

### B. ไฟไหม้
1. Flame DO = LOW → `local_node` บอก `flame_now`
2. **sampler** เห็น fire เปลี่ยน → `actuator_set_fire(true)` (ห้ามเปิด) + `buzzer_fire(true)` + ส่ง reading **ทันที** + `actuator_request_safety_off("fire")` (เข้าหน้าคิว)
3. relay ตัด · buzzer 0.5/0.5 วิ
4. Firebase `live.flame = true` → **เว็บ** แถบแดงทุกหน้า + ไซเรน · การ์ดโมดูลเปลวไฟ "🔥 ตรวจพบไฟ!"
5. **worker** รอบ 10 วิ → `fire` → Discord 🔥 (ซ้ำทุก 1 นาทีจนหาย)
6. ไฟหาย → buzzer หยุด · 5 วิต่อมา สถานะ relay กลับ "ปกติ"

### C. กดปุ่ม "🔔 เรียกในห้อง" บนเว็บ
เว็บเขียน `{cmd:"buzzer", duration_ms:1000, ts_ms:<server>}` → บอร์ดอ่าน (≤3 วิ) → `remoteBuzzer()` เช็คห่างครั้งก่อน ≥ 5 วิ → `buzzer_play(BZ_REMOTE, 1000 ms)` → เขียน `done_ms`, `result:"ok"`, `cmd_latency_ms` → เว็บ "✅ ทำแล้ว (1.7 วิ)"

### D. เน็ตหลุด 30 วิ
`cloudTask` เห็น Wi-Fi หลุด → จำเวลา · sampler ยังสร้าง reading ใส่ ring buffer ตามปกติ (ไฟยังเปิด/ปิดตามกล้อง) → เน็ตกลับ → ส่งทีละก้อน (`buffered: true`) → event `reconnect` + `backfill` → เว็บกราฟเติมช่องว่างครบ

---

## 8. คำถามที่อาจารย์น่าจะถาม + คำตอบ

| คำถาม | คำตอบสั้น |
|---|---|
| ทำไมไม่รัน YOLO บน ESP32? | YOLO ใช้ RAM หลาย MB · ESP32 มี ~300 KB · บนบอร์ดเลยใช้โมเดลเล็ก (มี/ไม่มีคน) เป็นสำรอง |
| ทำไมสองบอร์ดคุยกันด้วยสาย ไม่ใช่ไร้สาย? | บอร์ดกล้องไม่มี PSRAM เหลือ RAM ~126 KB ไม่พอเปิด Wi-Fi · UART ใช้ RAM น้อย และยังมี seq/checksum วัดความน่าเชื่อถือได้ |
| ถ้าโน้ตบุ๊กดับ/YOLO ล่ม? | 10 วิ → สลับไป AI บนบอร์ดกล้อง (มี/ไม่มีคน) · บอร์ดกล้องหลุดด้วย → ใช้ PIR |
| ถ้าเน็ตหลุด? | บอร์ดยังตัดสินใจเอง (edge) · ข้อมูลเก็บใน ring buffer แล้วส่งย้อนหลัง |
| รู้ได้ยังไงว่าไฟติดจริง? | LDR วัดแสงหลังสั่ง 1 วิ · ไม่ตรง → ลองใหม่ → แจ้ง `light_fail` (closed loop) |
| ทำไมใช้ FreeRTOS task? | งานส่ง cloud ช้า (HTTPS) ถ้ารวมกัน การอ่านเซนเซอร์/สั่งไฟจะค้าง · แยก task = ตอบสนองทุก 0.5 วิเสมอ |
| ทำไมเปิดไฟเร็วแต่ปิดต้องรอ 3 วิ? | กันไฟกะพริบเมื่อกล้องพลาดแวบเดียว · รวม median 5 เฟรม ทำให้เสถียร |
| ป้องกันข้อมูลเสียระหว่างบอร์ดอย่างไร? | checksum XOR ทุกบรรทัด + seq ตรวจหาย/ซ้ำ/รีบูต → PDR |
| PDR คืออะไร? | packet ที่ได้ ÷ ที่ควรได้ (จาก seq) · วัดได้ 100% |
| ทำไม relay ปิดด้วยการปล่อยขาลอย? | relay 5V active-LOW · ESP32 HIGH = 3.3V ไม่พอให้ปล่อย · ปล่อยลอยให้บอร์ด relay ดึงขึ้น 5V เอง |
| ทำไมใช้ขา G33 ไม่ใช่ G39? | G36/G39 มี glitch ตอนอ่าน ADC (errata ESP32) ทดสอบแล้วอ่าน UART ไม่ได้ |
| ค่าเสียงเป็น dB จริงไหม? | ไม่ใช่ เป็นค่าเทียบ 30–100 จากระยะสวิงของสัญญาณ (KY-037 ไม่ได้ calibrate) |
| ไฟไหม้ทำอะไรบ้าง? | ตัดไฟทันทีแม้ระบบพัก · buzzer ต่อเนื่อง · ห้ามเปิดทุกทาง · เว็บแถบแดง + ไซเรน · Discord ทุก 1 นาที |
| โมเดล ML ใช้ทำอะไร? | RandomForest ทำนาย power_on (F1 0.975) รันบนบอร์ดจริง แต่ทีมเลือกใช้กฎกล้องตัดสินเพราะเร็วกว่าและอธิบายได้ — โมเดลเป็นข้อมูลเปรียบเทียบ |
| เว็บ real-time ได้ยังไง? | Firebase RTDB ดันการเปลี่ยนแปลงมาที่ `onValue` → React วาดใหม่เอง |
| วัด latency คำสั่งยังไง? | `ts_ms` และ `done_ms` เป็นเวลา server ทั้งคู่ → `cmd_latency_ms = done_ms − ts_ms` ไม่โดนนาฬิกาเครื่องคลาด |
| ความปลอดภัยของข้อมูล? | rules: บอร์ดเท่านั้นเขียนข้อมูลเซนเซอร์ · HTTPS + root CA · รหัสผ่าน/key ไม่อยู่ใน git |

---

## 9. แต่ละคนควรอธิบายส่วนไหน (และต้องเข้าใจภาพรวมทุกส่วน)

| คน | ส่วนหลักที่ต้องอธิบายลึก | ไฟล์ที่ควรเปิดให้ดู |
|---|---|---|
| **จีน** | Gateway ทั้งหมด: task, sampler (กฎ), actuator (LDR loop, relay), link_rx (UART + checksum + PDR), firebase_client (ring buffer, backfill, control), yolo_link | `sampler.cpp`, `actuator.cpp`, `relay.cpp`, `link_rx.cpp`, `firebase_client.cpp`, `yolo_link.py` |
| **โช** | Web + Worker: hooks real-time, หน้าห้อง, ปุ่มควบคุม round-trip, alertCycle, Discord · กล้อง OV7670 + AI บนบอร์ด | `RoomDetail.tsx`, `hooks.ts`, `shared/rules.ts`, `worker/alerts.ts`, `notify.ts`, `PersonDetector.cpp` |
| **เฟลม** | Dataset + ML: การเก็บข้อมูล, feature 12 ตัว, เลือกโมเดล, F1, การแปลงเป็น C++ | `Roomsense_dataset/src/ml_pipeline/*.ipynb`, `ML_REPORT.md`, `RoomSensePredictor.h`, `predictor_glue.cpp` |
| **พัต** | ฮาร์ดแวร์: เซนเซอร์แต่ละตัวทำงานยังไง, ต่อขาไหน, active-LOW, pull-up, ปรับ pot, `sensor_test` | `config.h` (ส่วนขา), `local_node.cpp`, `door_counter.cpp`, `sensor_test/src/main.cpp` |
| **เต้** | ภาพรวมระบบ + การต่อวงจร + เอกสาร/ผลทดสอบ: data path, เหตุผลการออกแบบ, ตารางผลทดสอบ | `SUMMARY.md`, `LOGIC.md`, หัวข้อ 0 และ 7 ของไฟล์นี้, `cam_live/src/main.cpp` (UART) |

**ทางลัดเตรียมตัว (ทุกคน):** อ่านหัวข้อ **0 → 7 → 8** ของไฟล์นี้ก่อน แล้วค่อยลงรายละเอียดส่วนของตัวเอง
