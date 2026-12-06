// ตัวอย่างใช้ RoomSensePredictor บน ESP32: อ่านเซนเซอร์ทุก 500 ms แล้วได้ power 0/1
// Schema ใหม่ (roomsense_sensor_6_dec):
//   people_ai  = จำนวนคนจากบอร์ดกล้อง (ส่งมาทาง ESP-NOW หรือ UART)
//   people_ir  = จำนวนจาก dual E18-D80NK beam counter (อ่านจาก firmware counter โดยตรง)
// gateway เอา power ไปเขียน firebase เป็น status: power ? "in_use" : "vacant"
#include "RoomSensePredictor.h"

// แก้ให้ตรงกับ GPIO ที่ต่อจริงบนบอร์ด
// E18-D80NK: ต่อขา OUT ของ beam A และ beam B เข้า GPIO พร้อม pull-up 10 kΩ
// firmware นับ enter/exit แล้วส่งค่า people_ir ผ่าน Serial2 (หรืออ่านจาก global variable ถ้าอยู่บอร์ดเดียวกัน)

RoomSensePredictor predictor;
int people_ai = -1;    // ค่าล่าสุดจากบอร์ดกล้อง (ESP-NOW / UART), -1 = ยังไม่ได้รับ
int people_ir = 0;     // ค่าล่าสุดจาก beam counter firmware

void setup() {
  Serial.begin(115200);
  Serial2.begin(115200);   // UART จากบอร์ดกล้อง: 1 บรรทัด = "AI:<count>"
  // Serial3 หรือ Wire สำหรับ beam counter ถ้าแยกบอร์ด (แก้ตามสถาปัตยกรรมจริง)
}

void loop() {
  static unsigned long next = 0, lastCam = 0;

  // อัปเดต people_ai จาก UART กล้อง
  while (Serial2.available()) {
    String line = Serial2.readStringUntil('\n');
    if (line.startsWith("AI:")) { people_ai = line.substring(3).toInt(); lastCam = millis(); }
  }
  if (millis() - lastCam > 2000) people_ai = -1;   // กล้องเงียบเกิน 2 s = ไม่มีข้อมูล

  // people_ir อัปเดตโดย ISR ของ beam counter (ตัวอย่างง่าย: อ่านจาก global ที่ firmware นับไว้)
  // extern volatile int g_people_ir;  people_ir = g_people_ir;

  if (millis() >= next) {
    next += 500;
    int power = predictor.update(people_ai, people_ir);
    Serial.println(power);
  }
}
