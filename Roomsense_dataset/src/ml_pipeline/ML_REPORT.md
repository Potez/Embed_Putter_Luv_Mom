# ML report: ทำนาย `power_on`

> ข้อมูลเป็น**ข้อมูลจำลอง (synthetic)** ตัวเลขและรูปทั้งหมดมาจากการรัน notebook ในโฟลเดอร์นี้

> **Schema ใหม่ (roomsense_sensor_6_dec):** `people_ai` แทน `person_count`, `people_ir > 0` แทน `(digital_do==0)|(analog_2_raw>1000)`, `ldr` แทน `analog_1_raw`, `flame` (bool) แทน `flame_do`, ไม่มี `mq2_raw` / `alarm` / `temp_f` / `heat_index`

## สรุป

- feature ที่ดีที่สุดคือ **window 10 s + ประวัติย้อนหลัง** (`03_window_history.ipynb`) โมเดลทุกตัวได้ F1 ≥ 0.968 บน test
- โมเดลที่ deploy คือ **RandomForest** (50 ต้น, ลึก 6) ได้ F1 leave-one-day-out **0.987** และบน test (วันที่ 4) ได้ F1 **0.975** recall **1.000** คือไม่เคยตัดไฟขณะมีคน ผิดเฉพาะไฟเปิดทิ้ง 34 window (5.7 นาที)
- อุณหภูมิ ความชื้น และ LDR (`04`) เพิ่ม F1 ของ CV แต่ไม่ช่วยบน test และ LDR เป็น leakage จึงไม่ใช้

## ปัญหาและข้อมูล

| หัวข้อ | ค่า |
| --- | --- |
| งาน | binary classification: `power_on` 1 = ควรจ่ายไฟ (มีคน หรือคนเพิ่งออกไม่เกิน 30 s) |
| train / test | วันที่ 1–3 / วันที่ 4 (แบ่งตามวัน วันที่ 4 มีแดดซึ่งไม่มีใน train) |
| Pipeline | `SimpleImputer(median) → StandardScaler → classifier` เหมือนกันทุกโมเดล |
| เลือกโมเดล | leave-one-day-out F1 บน train (`cv_f1`): เทรน 2 วัน ทดสอบวันที่เหลือ วน 3 รอบ ส่วน test ดูครั้งเดียว ไม่ใช้เลือก |
| โมเดลที่เทียบ | LogisticRegression, DecisionTree (depth 3), RandomForest (50 ต้น, depth 6), KNN (k = 15), GaussianNB, HistGradientBoosting (depth 4) |

## การ preprocess และ feature

### ขั้นที่ทุกวิธีทำเหมือนกัน

| ขั้น | ทำอะไร | เหตุผล |
| --- | --- | --- |
| ตัด warm-up | ทิ้ง 3 นาทีแรกของ session (360 แถว / 18 window) เฉพาะ `boot = 0` | เซนเซอร์ยังไม่นิ่ง และห้องว่างตาม protocol ทุกวัน หลังบอร์ดรีเซ็ตกลาง session ไม่ตัด |
| แยกตาม `(day, boot)` | คำนวณ window และ rolling แยกแต่ละช่วงบูต | `ts` เริ่มนับใหม่ตอนรีเซ็ต feature ย้อนหลังห้ามข้ามช่วง |
| `people_ai = -1` → NaN | กล้องไม่ส่งข้อมูล ไม่ใช่ "0 คน" | ถ้าปล่อยเป็น -1 โมเดลจะเข้าใจว่าเป็นตัวเลขจริง |
| `SimpleImputer(median)` | เติม NaN ด้วย median ของ train | อยู่ใน Pipeline จึงเรียนจาก fold ที่เทรนเท่านั้น |
| `StandardScaler` | ทำให้ทุก feature มี mean 0, sd 1 | จำเป็นกับ LogReg / KNN ส่วนโมเดลต้นไม้ไม่มีผล ใส่ไว้ให้ Pipeline เหมือนกันทุกตัว |
| สัญญาณประตู `door` | `door = (people_ir > 0)` | dual E18-D80NK beam counter เห็นคนหรือวัตถุผ่านประตู |

### 01 · แถวดิบ (2 Hz, 2 feature)

ทำนายทุกแถวจากค่า ณ ขณะนั้นเท่านั้น: `people_ai`, `people_ir` · label = `power_on` ของแถว เป็น baseline ที่ไม่มีความจำ

### 02 · สรุปทุก window 10 s (6 feature)

รวมทีละ 20 แถว ทิ้ง window สุดท้ายที่ไม่ครบ 20 แถว · label = `max(power_on)` ใน window

| feature | สูตร (ใน window) | จับอะไร |
| --- | --- | --- |
| `cam_max` | max ของ `people_ai` (NaN เมื่อไม่มีข้อมูล) | จำนวนคนสูงสุด ทนต่อการนับขาดชั่วขณะ |
| `cam_mean` | mean ของ `people_ai` | ระดับคนเฉลี่ย |
| `cam_pos_frac` | สัดส่วนแถวที่กล้องเห็น ≥ 1 คน | ความต่อเนื่องของการเห็นคน |
| `cam_missing_frac` | สัดส่วนแถวที่กล้องไม่ส่ง | บอกโมเดลว่าค่ากล้องเชื่อได้แค่ไหน |
| `door_any` | มี `door = 1` อย่างน้อย 1 แถว | มีการเข้า-ออกใน 10 s นี้ |
| `door_events` | จำนวนขอบขาขึ้นของ `door` | จำนวนครั้งที่มีวัตถุผ่านประตู |

### 03 · window + ประวัติย้อนหลัง (12 feature) ← ใช้ deploy

02 + 6 feature ที่มองย้อนหลังหลาย window (ใช้แค่อดีต จึงคำนวณ real-time บนบอร์ดได้)

| feature | สูตร | มองย้อน | จับอะไร |
| --- | --- | --- | --- |
| `cam_mean_roll3` | mean ของ `cam_mean` 3 window ล่าสุด | 30 s | ลด noise ของกล้อง |
| `cam_max_roll6` | max ของ `cam_max` (NaN = 0) 6 window ล่าสุด | 1 นาที | คนที่ถูกบังหรืออยู่มุมอับชั่วคราว |
| `door_recent_2m` | max ของ `door_any` 12 window ล่าสุด | 2 นาที | เพิ่งมีคนเข้า-ออก |
| `door_events_5m` | ผลรวม `door_events` 30 window ล่าสุด | 5 นาที | ความถี่การเข้า-ออก |
| `since_cam_s` | วินาทีนับจาก window ล่าสุดที่ `cam_max > 0` (เพดาน 900) | ไม่จำกัด | **ตัวสำคัญที่สุด** ตรงกับนิยาม label (เผื่อ 30 s หลังคนออก) |
| `since_door_s` | วินาทีนับจาก window ล่าสุดที่ `door_any = 1` (เพดาน 900) | ไม่จำกัด | ห้องนิ่งมานานแค่ไหน |

### 04 · ทุกเซนเซอร์ (17 feature)

03 + `temp` (mean `temp_c`), `hum` (mean `humidity`), `ldr` (mean `ldr`), `sound` (mean `sound_db`), `pir_any` (max `pir`) — ใส่เพื่อทดสอบว่าช่วยไหม ไม่ได้ตั้งใจใช้ deploy

**หมายเหตุ:** `ldr` สะท้อนไฟ LED ที่ผู้ทดลองเปิดตามจำนวนคน ซึ่งคือ label ที่รั่ว (leakage) และใช้ไม่ได้เมื่อระบบเป็นคนสั่งไฟเอง

## ผล

| โมเดล | 01 cv / test | 02 cv / test | 03 cv / test | 04 cv / test |
| --- | --- | --- | --- | --- |
| LogisticRegression | — | — | — | — |
| DecisionTree (depth 3) | — | — | — | — |
| RandomForest (50, depth 6) | — | — | **0.987 / 0.975** | — |
| KNN (k=15) | — | — | — | — |
| GaussianNB | — | — | — | — |
| HistGradientBoosting | — | — | — | — |

> รัน `05_compare.ipynb` เพื่อดูตารางครบทุกช่อง (ตัวเลขข้างบนจาก new schema; ค่าก่อนหน้าเป็น old schema)

### Confusion matrix — RandomForest 03 (test วันที่ 4)

แถว = ความจริง, คอลัมน์ = ที่ทำนาย · ช่องซ้ายล่าง = **ตัดไฟใส่คน (FN)** แย่ที่สุด · ช่องขวาบน = **ไฟเปิดทิ้ง (FP)** เปลืองไฟ

|  | pred 0 | pred 1 |
| --- | --- | --- |
| **true 0** (ห้องว่าง) | 369 (TN) | 34 (FP) |
| **true 1** (มีคน) | **0 (FN)** | 658 (TP) |

- **FN = 0**: ไม่เคยตัดไฟขณะมีคนเลยแม้แต่ window เดียว → recall = 1.000
- **FP = 34 window (5.7 นาที)**: ไฟเปิดทิ้งทั้งหมด ล้วนมาจากช่วงที่ลืมคีมไว้ในกล่อง (12:03–12:12 กล้องนับคีมเป็นคน) ซึ่ง feature จากกล้องแก้ไม่ได้
- precision = 0.951, F1 = 0.975

## โมเดลที่ deploy — RandomForest (50 trees, depth 6)

### เหตุผลที่เลือก

กติกาใน `export_model.ipynb`: เลือก cv_f1 สูงสุด ถ้าต่างกัน ≤ 0.002 เลือกโมเดลที่ง่ายกว่า (DecisionTree < LogisticRegression < RandomForest)

| โมเดล | cv_f1 |
| --- | --- |
| DecisionTree (depth 3) | 0.980 |
| LogisticRegression | 0.973 |
| **RandomForest (50, depth 6)** | **0.987 ← เลือก** |

### Hyperparameters

| Parameter | ค่า |
| --- | --- |
| n_estimators | 50 |
| max_depth | 6 |
| min_samples_leaf | 5 |
| class_weight | balanced |
| random_state | 0 |
| Imputer | SimpleImputer(strategy="median") |
| Scaler | StandardScaler() |

### Feature importances (Gini)

| อันดับ | Feature | Importance |
| --- | --- | --- |
| 1 | `since_cam_s` | 0.295 |
| 2 | `cam_mean_roll3` | 0.279 |
| 3 | `cam_max` | 0.124 |
| 4 | `cam_max_roll6` | 0.101 |
| 5 | `cam_pos_frac` | 0.093 |
| 6 | `cam_mean` | 0.078 |
| 7 | `since_door_s` | 0.023 |
| 8–12 | door features รวม | 0.006 |
| 12 | `cam_missing_frac` | 0.000 |

Feature ที่สำคัญที่สุดคือ `since_cam_s` (วินาทีนับจากที่กล้องเห็นคนครั้งล่าสุด) ซึ่งตรงกับนิยาม label: `power_on = 1` ต่อเนื่อง 30 s หลังคนออก Feature จากกล้องรวมกัน (~87%) มีน้ำหนักมากกว่า door features (~6%) มาก

### C++ verification

เปิด `RoomSensePredictor.h` ด้วย g++ ป้อนแถวดิบทีละแถว (ฟิลด์ `people_ai`, `people_ir`) แล้วเทียบกับ Python ทุก window:

| Split | ตรงกัน | F1 |
| --- | --- | --- |
| train (วัน 1–3) | 3,182 / 3,182 | 0.993 |
| test (วัน 4) | 1,061 / 1,061 | 0.975 |

### ไฟล์ที่ export

| ไฟล์ | เนื้อหา |
| --- | --- |
| `model.joblib` | Pipeline สมบูรณ์ (imputer + scaler + RF) สำหรับ Python |
| `RoomSensePredictor/model_weights.h` | C array ขนาด 70.2 KB ใช้กับ `RoomSensePredictor.h` บน ESP32 |
| `RoomSensePredictor/RoomSensePredictor.h` | C++ class รับ `update(people_ai, people_ir)` ทุก 500 ms |
| `RoomSensePredictor/RoomSensePredictor.ino` | ตัวอย่าง Arduino sketch |

### door signal ใน C++ (สำคัญ)

```cpp
// RoomSensePredictor.h — update() signature ใหม่
int update(int people_ai, int people_ir) {
    bool door = people_ir > 0;   // dual E18 beam counter แทน (door_ir==0 || gray>1000)
    ...
}
```

### Safety rule (แยกจากโมเดล)

```cpp
relay = power && !alarm;   // alarm = flame sensor trigger; ไม่ได้อยู่ในโมเดล
```

## ข้อจำกัด

- ข้อมูลจำลอง ต้องยืนยันด้วยข้อมูลจริง
- test มีแค่ 1 วัน
- ยังไม่ได้วัดเวลาและหน่วยความจำบน ESP32 จริง (ตรวจแค่ด้วย g++ บนเครื่อง)
- alarm ไฟไหม้ไม่อยู่ในโมเดล ต้องเป็น hard rule แยก
- `people_ir` ใน synthetic data สร้างจาก `people_ai` + `digital_do`/`analog_2_raw` เดิม ไม่ใช่ข้อมูล beam counter จริง

## รันซ้ำ

```bash
# วิ่งทุก notebook ใหม่ด้วย pasin_env
cd src/ml_pipeline
jupyter nbconvert --to notebook --execute --inplace 0*.ipynb

# export model
cd ../predictor_class
jupyter nbconvert --to notebook --execute --inplace export_model.ipynb
```

ต้องใช้ numpy, pandas, scikit-learn, matplotlib, joblib และ g++ (สำหรับเช็ก C++)
