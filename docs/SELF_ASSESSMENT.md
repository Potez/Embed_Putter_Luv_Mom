# RoomSense — คำตอบแบบประเมินตนเอง (เรียงตามเลขข้อในฟอร์ม)

> ⚠️ = ทีมต้องตรวจ/เลือกเองก่อนส่ง · ข้อมูลจากระบบจริง + Firebase (ตั้งแต่ 7 ธ.ค. 2026) + Git

---

## ข้อกำหนดขั้นต่ำ (M1–M8)

**19. M1 — sensor ≥ 5 ชนิด (≥2 ที่ node, ≥2 ที่ gateway)** → **ผ่าน**
7 ชนิด · node (บอร์ดกล้อง): กล้อง OV7670, DHT22 · gateway: PIR, E18-D80NK, IR Flame, KY-037, LDR

**20. M2 — actuator ≥ 1** → **ผ่าน**
Relay 5V สั่งพัดลม 5V + ไฟ (`gateway/src/relay.cpp`, `actuator.cpp`)

**21. M3 — node → gateway** → **ผ่าน**
สาย UART บอร์ดกล้อง G17 → gateway G33 ทุก 2 วิ มี seq + checksum (`cam_live/src/main.cpp`, `gateway/src/link_rx.cpp`)

**22. M4 — AI สั่ง actuator (closed loop)** → **ผ่าน**
YOLOv8 นับคน → gateway สั่ง relay → LDR ยืนยัน · สำรองด้วย TFLite บน MCU (`sampler.cpp`, `actuator.cpp`, `yolo_link.py`)

**23. M5 — raw data ขึ้น cloud + dashboard** → **ผ่าน**
Firebase RTDB `rooms/room-A/readings/{ts}` ทุก 10 วิ + Dashboard React

**24. M6 — ระบบแจ้งเตือน** → **ผ่าน**
Discord (ส่งจริง 262 ครั้ง) (`worker/src/notify.ts`, `alerts.ts`)

**25. M7 — safety หัวข้อ 4.3** → **ผ่าน ⚠️**
ใช้ไฟ 5V ทั้งระบบ ไม่มีไฟบ้าน 220V ในวงจร · ⚠️ เทียบกับข้อความหัวข้อ 4.3 จริงอีกครั้ง

**26. M8 — Git เข้าถึงได้ + ทุกคนมี commit** → **⚠️ ไม่ผ่าน (ตอนนี้)**
Repo public แล้ว · มี commit: จีน, โช, เฟลม, เต้ · **พัตยังไม่มี commit** → ให้พัต commit ก่อนส่งแล้วเปลี่ยนเป็น "ผ่าน"

---

## I. Problem Definition

**27. Relevance and Impact (3)** → **3** ⚠️ (เลือก 2 ถ้ารายงานไม่มีตัวเลขผลกระทบ)

**28. Evidence and Detail (2)** → **2** ⚠️ (มี dataset 4 วัน 86,384 แถว · เลือก 1 ถ้ารายงานไม่ได้อ้าง)

---

## II. Architecture and Scalability

**29. Architecture and Data Flow (2)** → **2**

**30. Scalability (3)** → **1 – รองรับหลาย node ในโค้ด** ⚠️ (มี sim 2 ห้องใน `worker/src/sim.ts` ถ้านับเป็น simulated nodes อาจได้ 2)

---

## II′. Embedded Engineering Depth

**31. E1 RTOS multitasking** → **2 – ทำได้ครบ**

**32. E2 Interrupt-driven I/O** → **2 – ทำได้ครบ**

**33. E3 Low power** → **0 – ไม่ได้ทำ**

**34. E4 Reliable communication** → **2 – ทำได้ครบ** ⚠️

**35. E5 Security** → **1 – ทำได้บางส่วน** ⚠️ (เป็น 2 ได้ถ้าลบ webhook เก่าใน Discord แล้ว)

**36. E6 OTA** → **0 – ไม่ได้ทำ**

**37. E7 On-device AI บน MCU** → **2 – ทำได้ครบ**

**38. E8 Low-level driver / mesh** → **1 – ทำได้บางส่วน**

**39. หลักฐาน E1–E8**
```
E1 (2): gateway มี 6 FreeRTOS task (espnow, sensor, actuator, cloud, link, buzzer) + queue (ActuatorCmd, Event, BuzzReq, RxItem, ปุ่ม) + mutex/spinlock — gateway/src/main.cpp:86-90, actuator.cpp:79-80, firebase_client.cpp:119, buzzer.cpp:108-109, espnow_rx.cpp:44-45, ring_buffer.cpp:10
E2 (2): ปุ่ม G32 attachInterrupt → ISR (IRAM_ATTR onButtonIsr) ส่ง tick เข้า queue → actuatorTask debounce 50 ms แล้วสั่งงาน (deferred) — gateway/src/actuator.cpp:39-82 · callback ESP-NOW copy เข้า queue — espnow_rx.cpp (onRecv)
E3 (0): ไม่ได้ทำ (ใช้ไฟ USB ตลอด)
E4 (2): ACK — gateway ตอบ AckPacket ทุก packet ESP-NOW (espnow_rx.cpp sendAck, PROTOCOL.md) · HTTP retry + exponential backoff 1→30 s (firebase_client.cpp backoff) · คำสั่งเว็บ ack ด้วย done_ms/result · UART มี seq+checksum (PDR 100%) · Store-and-forward: ring buffer + ส่งย้อนหลัง buffered:true + event backfill (ทดสอบจริง 14 ครั้ง) — ring_buffer.cpp, firebase_client.cpp (uploadReadings, finishOutageIfDone)
E5 (1): HTTPS/TLS ตรวจ root CA (gateway/src/certs.h) · auth บัญชี gateway + token 55 นาที · database rules ให้เฉพาะ uid gateway เขียนข้อมูล (dashboard/dashboard/database.rules.json) · secret อยู่ใน secrets.h/.env ที่ git-ignore · หัก: webhook Discord เก่าเคย commit ใน .env.example (commit 44737cd) ลบแล้ว+เปลี่ยนใหม่ · ใช้ HTTPS REST แทน MQTT
E6 (0): ไม่ได้ทำ (อัปโหลดผ่าน USB)
E7 (2): ESP32 บอร์ดกล้องรัน TensorFlow Lite Micro person detection (MobileNet 96x96 int8, arena 81 KB) ผลใช้สั่ง relay เมื่อ YOLO ไม่ทำงาน — cam_live/src/PersonDetector.cpp · ESP32 gateway รัน RandomForest 50 ต้นทุก 0.5 s — gateway/src/predictor_glue.cpp, Roomsense_dataset/src/predictor_class/
E8 (1): แก้ driver esp32-camera ให้ใช้ OV7670 ไม่มี FIFO (319 ไบต์/บรรทัด, หา offset บรรทัด) — cam_live/src/cam/, PersonDetector.cpp (preprocess) · protocol UART เอง (ASCII + seq + XOR checksum) — link_rx.cpp · ขับ relay open-drain — relay.cpp · ไม่มี mesh ≥3 nodes
```

---

## III. Implementation

**40. Functionality (8)** → **7** ⚠️ (LDR ยืนยันผลยังผิดบ่อย, นับหลายคนต้องใช้โน้ตบุ๊ก)

**41. รายการ core feature และสถานะ**
```
1. นับคนด้วยกล้อง (YOLO) — ทำงานได้ (ต้องเปิดโน้ตบุ๊ก)
2. เปิด/ปิดไฟ+พัดลมอัตโนมัติตามคน — ทำงานได้ (เปิดเฉลี่ย 1.15 s, สำเร็จครั้งแรก 98%)
3. ยืนยันไฟติด/ดับด้วย LDR (closed loop) — บางส่วน (ต้องติด LDR หันเข้าหลอด)
4. ตรวจไฟไหม้ → ตัดไฟ + buzzer + แจ้งเตือน — ทำงานได้
5. วัดเสียง 3 ระดับ + เตือน — ทำงานได้ (เกณฑ์ยังไม่ calibrate ละเอียด)
6. อุณหภูมิ/ความชื้น (DHT22) — ทำงานได้
7. นับคนผ่านประตู (E18) — ทำงานได้ (ไม่รู้ทิศ)
8. ปุ่มตัดไฟฉุกเฉิน — ทำงานได้
9. Dashboard real-time + กราฟ + ประวัติ — ทำงานได้
10. ควบคุมจากเว็บ (เปิด/ปิด, เรียกในห้อง, ตัดไฟฉุกเฉิน) — ทำงานได้ (มัธยฐาน 1.87 s)
11. แจ้งเตือน Discord — ทำงานได้
12. ทนเน็ตหลุด (store-and-forward) — ทำงานได้
13. โมเดล ML บนบอร์ด — บางส่วน (รันจริง F1 0.975 แต่ไม่ได้ใช้ตัดสิน)
14. ระบบจองห้อง — ยังไม่ได้/ตัดออก ⚠️ (ถ้าอยู่ใน proposal)
```

**42. Field Testing (3)** → **1 – ทดสอบน้อยในสภาพแวดล้อมตัวเอง** ⚠️ (ไม่ได้รันต่อเนื่อง ≥24 ชม.)

**43. Robustness (3)** → **2 – ทำงานได้เกือบตลอด**

**44. Build Quality (3)** → **1 – prototype ที่ทำงานได้** ⚠️ (เลือก 2 ถ้าใส่กล่อง/โมเดลแล้ว)

**45. User Experience (3)** → **3 – ใช้ง่าย สวยงาม แจ้งเตือนชัดเจน** ⚠️

---

## IV. Testing and Analysis

**46. Test Plan and Procedure (3)** → **3 – รวม failure condition** ⚠️ (Wi-Fi หลุด, กล้อง/YOLO ล่ม, sensor หลุด, รีบูต · ต้องมี test plan ในรายงาน)

**47. Quantitative Metrics (4)** → **4**

**48. รายการ metric ที่วัดได้**
```
1. เวลาเปิดไฟ (ตรวจพบคน → LDR ยืนยัน) | latency_ms ใน event light_on | n=96 | เฉลี่ย 1.15 s, มัธยฐาน 1.06 s, ช่วง 1.02–2.59 s
2. สั่ง relay สำเร็จครั้งแรก | นับ attempt 1/2 | n=100 | 98%
3. คำสั่งเว็บ → บอร์ดทำ | done_ms − ts_ms (เวลา server) | n=27 | มัธยฐาน 1.87 s, เฉลี่ย 2.6 s, ช่วง 0.13–26 s
4. เวลาส่งขึ้น cloud | server_ts − ts ของ reading | n=2,278 | มัธยฐาน 0.63 s, เฉลี่ย 0.73 s, ช่วง 0.1–18 s
5. รอบส่งข้อมูล | ระยะห่าง reading | n=2,286 | เฉลี่ย 10 s
6. PDR UART node→gateway | seq ได้/ควรได้ + checksum | 158 packet | 100% (lost 0, bad 0)
7. PDR ค่านับคน YOLO | seq บรรทัด CAM | ต่อเนื่อง | 100%
8. Store-and-forward | event backfill / reading buffered | 14 / 13 | ข้อมูลไม่หาย
9. ระบบสำรองแหล่งนับคน | สัดส่วน people_src | n=2,291 | YOLO 70%, AI บนบอร์ด 17%, PIR 12%
10. ปิดไฟอัตโนมัติ | event light_off camera_empty/board_empty | n=61 | ตั้ง 3 s (ผู้ใช้เห็น ~4–7 s)
11. ตัดไฟเมื่อไฟไหม้ | event light_off reason fire | n=4 | ≤ ~1 s, สำเร็จ 4/4
12. แจ้งเตือน Discord | ทดสอบตรง + นับ alert | 1 / 262 | 0.65 s, ส่งสำเร็จ 262 ครั้ง
13. ความเร็วภาพกล้อง | นับเฟรม/วินาที | ต่อเนื่อง | ~1.8 fps (160x120)
14. ความแม่นยำโมเดล ML | ทดสอบวันที่ 4 | 1 ชุด | F1 0.975, recall 1.000, LODO F1 0.987
15. อุณหภูมิ/ความชื้น | DHT22 ทุก 10 s | n=1,517 | 26 °C (25.5–28.3), 76 %
16. สัญญาณ Wi-Fi | RSSI ทุก 30 s | ต่อเนื่อง | −49 ถึง −80 dBm
```

**49. Analysis and Comparison (3)** → **3 – ทั้งสองอย่างพร้อม metric**
```
เทียบวัตถุประสงค์: เปิด/ปิดอัตโนมัติตามคน (เปิดเฉลี่ย 1.15 s, สำเร็จครั้งแรก 98%, ปิดเอง 61 ครั้ง) ✓ · ไม่ตัดไฟขณะมีคน (recall 1.000, กล้องแทน PIR) ✓ · ไฟไหม้ตัดไฟ 4/4 + Discord 0.65 s ✓ · ติดตามระยะไกล (cloud มัธยฐาน 0.63 s, PDR 100%, ไม่หายเมื่อเน็ตหลุด) ✓ · ยืนยันด้วย LDR บางส่วน
เทียบระบบที่มีอยู่: สวิตช์ธรรมดาต้องปิดเอง · PIR ทั่วไปปิดตามเวลาหน่วง (มักหลายนาที) ปิดผิดเมื่อคนนั่งนิ่ง ไม่นับคน ไม่มี dashboard/แจ้งเตือน · RoomSense ปิดใน ~4–7 s ไม่ปิดขณะมีคน นับคนได้ ยืนยันด้วย LDR มี dashboard+Discord ทำงานต่อเมื่อเน็ตหลุด · ข้อเสีย: ต้องใช้โน้ตบุ๊กรัน YOLO, ภาพ 1.8 fps, ต้นทุนสูงกว่า PIR สำเร็จรูป
```

---

## VI. Video and Documentation  ⚠️ (ทีมเลือกตามจริง — ผมไม่เห็นวิดีโอ/รายงาน)

**50. Video: Content (2)** → **2** ⚠️ (ถ้าครบตาม `docs/DEMO.md`)

**51. Video: Quality (2)** → ⚠️ ทีมประเมินเอง

**52. Report: Introduction and problem** → **1** ⚠️ ถ้ามี

**53. Report: Related work** → **1** ⚠️ ถ้ามี

**54. Report: System design** → **1** (เนื้อหาพร้อมใน `docs/SUMMARY.md`, `LOGIC.md`)

**55. Report: Test results and metrics** → **1** (ใช้ข้อ 48)

**56. Report: Discussion and conclusion** → **1** ⚠️ ถ้ามี

**57. Report: Roles, Git repo, AI declaration** → **1** ⚠️ ถ้ามี (ใช้ `SUMMARY.md` §11 + ข้อ 59)

**58. Milestones (Proposal 30 ต.ค., Checkpoint 20 พ.ย.)** → ⚠️ ทีมเลือกตามจริง

---

**59. AI tools declaration**
```
- Claude Code (Anthropic, Claude Opus): ช่วยเขียน/แก้เฟิร์มแวร์ gateway (logic, relay, UART link, alarms), เฟิร์มแวร์บอร์ดกล้องส่วน UART+DHT22, สคริปต์ yolo_link.py, ปรับ dashboard/worker + Discord, debug ฮาร์ดแวร์, เอกสาร docs/* — อธิบายได้: จีน (gateway/integration), โช (dashboard/worker)
- YOLOv8n (Ultralytics, pretrained COCO): นับคนจากภาพบนโน้ตบุ๊ก (ไม่ได้เทรนเอง) — อธิบายได้: จีน, โช
- TensorFlow Lite Micro person detection (Google, pretrained): AI บนบอร์ดกล้อง — อธิบายได้: โช
- RandomForest (scikit-learn, เทรนเองจาก dataset ทีม): ทำนาย power_on — อธิบายได้: เฟลม
- ⚠️ เครื่องมือ AI อื่นที่สมาชิกใช้ (เช่น ChatGPT สำหรับรายงาน/notebook) — ให้แต่ละคนเพิ่มเอง
```

**60. ข้อมูลเพิ่มเติมถึงอาจารย์**
```
เปลี่ยนการเชื่อม sensor node → gateway จาก ESP-NOW เป็นสาย UART เพราะบอร์ดกล้อง OV7670 (ESP32 ไม่มี PSRAM) เหลือ RAM ~126 KB ไม่พอสำหรับ Wi-Fi · นับคนหลายคนใช้ YOLOv8 บนโน้ตบุ๊กเพราะเกินความสามารถ MCU โดยมี TFLite บนบอร์ดเป็นสำรอง · ระบบตัดสินใจบนบอร์ด (edge) จึงยังเปิด/ปิดไฟและตัดไฟไหม้ได้แม้เน็ตหลุด · เอกสารระบบ/โค้ดอยู่ใน team/firmware/docs/ (SUMMARY.md, LOGIC.md, CODE_EXPLAINED.md) บน branch gateway
```

---

## ⚠️ ต้องทำก่อนส่ง
1. **พัต commit อย่างน้อย 1 ครั้ง** → ข้อ 26 จะผ่าน (ไม่งั้นหัก 2)
2. ลบ Discord webhook เก่าใน Discord → ข้อ 35 อาจได้ 2
3. เช็คข้อ 25 กับหัวข้อ 4.3
4. เลือกข้อ 50–58 ตามจริง
5. เพิ่ม AI tools ของแต่ละคนในข้อ 59
6. push `docs/` ขึ้น GitHub
