# วันเดโม — เปิดระบบ RoomSense

## ครั้งเดียวก่อนวันเดโม
- Service account ของ Firebase: Firebase console → Project settings → Service accounts → **Generate new private key**
  → บันทึกเป็น `~/Desktop/embed/roomsense/dashboard/dashboard/service-account.json`
  → ใน `dashboard/.env`: `GOOGLE_APPLICATION_CREDENTIALS=../service-account.json` (path เทียบกับโฟลเดอร์ `worker/`)
  (ไฟล์ `*.json` ของ key ห้าม commit — เช็คด้วย `git check-ignore -v service-account.json`)
- `dashboard/.env` ต้องมี `DISCORD_WEBHOOK_URL=` (git-ignored · `.env.example` เว้นว่างไว้)

## เปิดระบบ (ตามลำดับ)
1. เปิด hotspot `Febb222` (2.4 GHz / Maximize Compatibility) · เสียบ USB บอร์ด 1 + บอร์ดกล้อง
2. เช็คพอร์ต: `ls /dev/cu.usbserial-*` (บอร์ด 1 MAC 08:B6:1F:37:B4:94 · บอร์ดกล้อง 30:76:F5:BA:12:1C)
3. **YOLO** (Terminal 1):
   ```
   cd ~/Desktop/embed/roomsense/team/firmware/cam_live/tools && CAM_PORT=/dev/cu.usbserial-3 GW_PORT=/dev/cu.usbserial-0001 ~/Desktop/embed/roomsense/team/firmware/sensor_test/Embed_Putter_Luv_Mom/tools/camera_viewer/.venv/bin/python yolo_link.py
   ```
   ภาพ: http://localhost:8765
4. **Worker แจ้งเตือน (Discord / Telegram / Email)** — คำสั่งเดียว (Terminal 2):
   ```
   cd ~/Desktop/embed/roomsense/dashboard/dashboard && npm run worker
   ```
   ต้องขึ้น `[worker] running — telegram:false discord:true email:false`
5. **Dashboard** (Terminal 3): `cd ~/Desktop/embed/roomsense/dashboard/dashboard && npm run dev` → http://localhost:5173
   (หรือใช้เว็บที่ deploy แล้ว)

## หยุด / รันใหม่
- หยุด: `Ctrl+C` ใน Terminal นั้น · หรือ `pkill -f yolo_link.py` / `pkill -f "roomsense/dashboard/dashboard/node_modules/.bin/tsx"` / `pkill -f vite`
- รันใหม่: คำสั่งเดิมในข้อ 3–5
- ก่อนอัปโหลดโค้ดลงบอร์ด 1 ต้องหยุด `yolo_link.py` ก่อนเสมอ (ใช้พอร์ตเดียวกัน)

## แจ้งเตือนที่ worker ส่ง (`shared/src/rules.ts`)
| แจ้งเตือน | เกิดเมื่อ | Discord |
|---|---|---|
| fire | `live.flame = true` | ✅ (+ Telegram + Email) ทันที |
| light_fail | event `light_fail` / `light_off_fail` หรือไฟติดค้างทั้งที่ไม่มีคน | ✅ |
| offline | gateway/node เงียบเกิน 60 วิ | ✅ |
| module_fail | module รายงาน `fail` ค้าง 60 วิ | ✅ |
| noise_high | `sound_level = 3` (event `noise_alarm`) | ❌ เว็บอย่างเดียว |
| temp_high | อุณหภูมิ > 30 °C | ❌ เว็บอย่างเดียว |
