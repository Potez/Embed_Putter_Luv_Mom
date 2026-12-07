# RoomSense — Firebase data contract (v0.1)

For **Jeen (Gateway/Cloud)** and **Cho (Dashboard)**. Firebase **Realtime Database**.
`worker/src/sim.ts` is a working reference implementation of everything the gateway must write.

> Why RTDB (not Firestore): the ESP32 can write with one plain HTTPS `PUT`, and
> the dashboard gets real-time listeners. `ts` from devices = Unix **seconds**
> (as in the spec); values written by the dashboard/worker end in `_ms`.

## Tree

```
room_list/{roomId}               { name, capacity, order }            ← staff (seed)
rooms/{roomId}/live              Reading (latest)                      ← gateway PUT
rooms/{roomId}/readings/{ts}     Reading (raw, every sample — M5)      ← gateway PUT
rooms/{roomId}/events/{pushId}   { ts, type, detail?, by?, latency_ms? } ← gateway POST
devices/{deviceId}/health        DeviceHealth                          ← gateway PUT/PATCH
control/{roomId}                 { cmd, by, ts_ms, done_ms? }          ← dashboard writes, gateway executes + sets done_ms
alerts/{alertId}                 written by worker; staff may set ack_by / ack_ms
stats/{roomId}/hourly/{YYYYMMDDHH}  worker aggregates for Reports
roles/gateway/{uid}: true        which Firebase Auth account is the gateway
```

`roomId` = `room-A`, `room-B`, … Adding a room = add `room_list/{id}` + a node. The dashboard renders one card per entry (Scalability).

## Reading (gateway → cloud) — same as spec §4, plus 2 optional fields

```json
{
  "room_id": "room-A",
  "ts": 1733650002,
  "node_ts": 1733650001,
  "server_ts": { ".sv": "timestamp" },
  "people_ai": 2, "ai_conf": 0.87, "people_ir": 2, "pir": true,
  "light_on": true, "ldr": 812, "temp_c": 26.4, "humidity": 58,
  "sound_db": 52, "flame": false, "status": "in_use",
  "node_seq": 1042, "buffered": false
}
```
- `node_ts` (node clock, seconds) + `server_ts` (Firebase fills it in) → **sensor→cloud latency** on the Health page. Both clocks need NTP.
- `node_seq` → **packet delivery rate** (gaps = lost packets; seq resetting after reboot is handled).
- Write the same object to **both** `rooms/{id}/live` and `rooms/{id}/readings/{ts}`. Keying readings by `ts` makes buffered replays idempotent: re-sending the same reading overwrites, never duplicates (E4).
- `status` is optional; the dashboard derives the status itself from the live reading.

## Events

`type` ∈ `enter` `exit` `light_on` `light_off` `light_fail` `manual` `reboot` `reconnect` `backfill`
- `light_on` → include `latency_ms` (person detected → LDR confirms light). Shown as "คนเข้า → ไฟติด".
- `light_fail` → servo pressed, LDR didn't change after the retry. Worker sends Telegram + Discord.
- `backfill` → after flushing the buffer: `{ "ts", "type": "backfill", "count": 18, "from": <ts>, "to": <ts> }`.
  The worker posts a "sent buffered data" notice and recomputes the hourly report stats.

## Device health

```json
devices/gw-1/health  { "kind": "gateway", "online": true, "rssi": -61, "uptime_s": 3600,
                       "heap_free": 4100000, "last_seen": 1733650002, "reboots": 0,
                       "reconnects": 1, "buffer_depth": 0 }
devices/node-A/health { "kind": "node", "room_id": "room-A", ... same fields ... }
devices/node-B/health/last_outage { "from": <ts>, "to": <ts>, "backfilled": 18 }
```
No update for 60 s → offline alert (Telegram + Discord). The gateway may write node health on the nodes' behalf.

## Manual control (dashboard → gateway)

Gateway listens to `control/{roomId}` (RTDB REST streaming: `GET …/control.json` with
`Accept: text/event-stream`, or poll every 2–5 s). On a new command without `done_ms`:
execute (`light_on` / `light_off` / `servo_stop`) and `PUT control/{roomId}/done_ms = {".sv":"timestamp"}`.
The dashboard shows "⏳ waiting for gateway" until then.

## Gateway authentication (ESP32)

1. In the Firebase console, create user `gateway@…` (Email/Password) and set `roles/gateway/{thatUid} = true`.
2. On boot (and every ~55 min), sign in:
   `POST https://identitytoolkit.googleapis.com/v1/accounts:signInWithPassword?key=<WEB_API_KEY>`
   body `{"email":"…","password":"…","returnSecureToken":true}` → `idToken`
3. Write: `PUT https://<db>.firebasedatabase.app/rooms/room-A/live.json?auth=<idToken>`
4. Keep the gateway password in a `secrets.h` that is git-ignored.

The security rules (`database.rules.json`) only allow this account to write sensor data;
staff accounts cannot forge readings or alerts (verified against the emulator).

## Additions 2026-11-29 (gateway firmware/gateway/README.md §8)

`rooms/{roomId}/live` + `readings/{ts}` — new optional keys
| key | type | meaning |
|---|---|---|
| `people_ir` | int | now a real count from the 2-beam door counter (A→B enter, B→A exit, never < 0) |
| `sound_level` | 1 \| 2 \| 3 | noise level decided on the board: 1 green, 2 yellow, 3 red (board beeps the buzzer). Dashboard prefers it over `sound_db` |
| `stop` | bool | emergency STOP latched (button or `servo_stop`): light off, automation + buzzer disabled, `light_on` refused |
| `idle_off` | bool | nobody moved for 15 min → servo turned the light off, count reset to 0 |
| `idle_s` | int | seconds since the last motion / door activity |

`rooms/{roomId}/events` — new `type` values: `noise_alarm` (level 3), `no_motion` (15 min idle → light off)

`devices/{gatewayId}/health` — new keys: `room_id` (room it serves), `modules/{name}`:
```json
"modules": {
  "dht11": { "state": "fail", "msg": "อ่านไม่ได้เลยตั้งแต่บูต (สาย/ขา/ตัวเสีย)", "temp_c": null, "fails": 12 },
  "sound": { "state": "ok", "msg": "ปกติ (ระดับ 1)", "level": 1, "db": 66, "raw": 410 }
}
```
`state`: `ok` working · `warn` works but looks wrong · `fail` not working (worker alert `module_fail` after 60 s) · `off` disabled in config.
Names: `e18_a e18_b counter pir flame sound ldr dht11 servo buzzer button camera wifi`.

`devices/node-A/health` has `local: true` and is always online while the gateway reads the sensors itself (`USE_REMOTE_NODE=0`).

## Gateway logic v2 (updated 2026-12-07 — firmware `docs/LOGIC.md`)

Light and fan switch together. The gateway uses laptop YOLO first, then person detection from the camera board over UART, then PIR.
With either camera source, a person turns the relays on and three seconds of known zero occupancy turns them off. An unknown count pauses the timer.
With PIR as the active source, motion turns the relays on and three seconds of continuous `LOW` turns them off. E18 passes are counted separately.
Missing values are `null` (never 0).

**Reading** (`live`, `readings/{ts}`) — new / changed:

| field | type | meaning |
|---|---|---|
| `cam_online` | bool | laptop YOLO `CAM` packet within 10 s |
| `node_online` | bool | valid camera-board UART packet within 10 s |
| `people_src` | `"yolo"` \| `"board"` \| `"pir"` \| null | source of occupancy detection. `people_ai` is null in PIR mode |
| `door_pass` | int | door passes in this 10 s window |
| `mode` | `"auto"` \| `"paused"` | G32 or the dashboard `servo_stop` command pauses automation for 10 min |
| `paused_left_s` | int | seconds left in the pause (0 in auto) |
| `fan_on` | bool | fan relay (follows the light) |
| `empty_timer_s` | int \| null | seconds remaining in the camera empty-room timer (null when idle) |
| `people_ir` | null | no counter any more |
| `pir`, `ldr`, `temp_c`, `humidity`, `sound_db`, `sound_level`, `node_seq` | … \| null | null when not readable |

Removed: `idle_off`, `idle_s`.

**control/{roomId}**: `ts_ms` is written as `serverTimestamp()`. New cmd `buzzer` with optional `duration_ms`
(default 1000, 50–3000, at most every 5 s, no pause, no relays). The gateway adds `result`
(`ok` · `rate_limited` · `too_old` · `unknown_cmd` · `refused_fire` · `busy`) and `cmd_latency_ms = done_ms − ts_ms`.
`servo_stop` = "ตัดไฟฉุกเฉิน" (relays off now + pause 10 min). The dashboard no longer pushes its own `manual`
event — the gateway writes one per command (`reason` = `remote_buzzer` or the cmd name, plus `cmd_latency_ms`).

**Events**: `light_off_fail` means the LDR still reads bright after two OFF attempts. `light_on.latency_ms` measures from the first person or PIR detection to LDR confirmation. `light_on/off.reason`: `camera`, `camera_empty`, `board_ai`, `board_empty`, `pir`, `pir_empty`,
`manual`, `fire`. `manual.reason`: `emergency_stop`, `resume_auto` (button), `remote_buzzer`, `light_on`,
`light_off`, `servo_stop` (web). No more `no_motion`.

**devices/gw-1/health**: new `pdr` (camera packets received / expected, 0..1, null = no camera packet yet).
