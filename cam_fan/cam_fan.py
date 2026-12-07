# cam_fan.py — real-time people counting from the OV7670 camera (board 2) -> fan relay on board 1.
#   people >= 1            -> fan ON  at once  (sends 'F' to board 1)
#   people == 0 for OFF_S  -> fan OFF          (sends 'f' to board 1)
# Prints one line per frame in the terminal, and shows the live picture at http://localhost:8765
#
# Run with the camera viewer's venv (it has ultralytics/opencv):
#   CAM_PORT=/dev/cu.usbserial-X FAN_PORT=/dev/cu.usbserial-Y \
#   ../sensor_test/Embed_Putter_Luv_Mom/tools/camera_viewer/.venv/bin/python cam_fan.py
# Board 2 runs OV7670Live (cam_live), board 1 runs fan_relay.
import os, sys, time, termios, fcntl, struct, threading, json
import numpy as np, cv2
from ultralytics import YOLO
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

CAM_PORT = os.environ.get('CAM_PORT', '/dev/cu.usbserial-0001')
FAN_PORT = os.environ.get('FAN_PORT', '/dev/cu.usbserial-4')
OFF_S = float(os.environ.get('OFF_S', '2'))        # seconds with 0 people before the fan turns off
CONF = float(os.environ.get('CONF', '0.35'))       # YOLO person confidence
KEEPALIVE_S = 2.0                                  # resend the state (board 1 turns the fan off after 10 s silence)

VIEWER = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'sensor_test', 'Embed_Putter_Luv_Mom',
                      'tools', 'camera_viewer', 'yolov8n.pt')
model = YOLO(VIEWER if os.path.exists(VIEWER) else 'yolov8n.pt')
L, WD, SCALE = 319, 159, 4
state = {'jpg': b'', 'people': 0, 'fan': False, 'fps': 0.0, 'n': 0, 'zero_for': 0.0}

# ---------------------------------------------------------------- camera (same protocol as live.py)
def open_cam():
    fd = os.open(CAM_PORT, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    a = termios.tcgetattr(fd); a[0] = 0; a[1] = 0; a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL; a[3] = 0
    a[4] = a[5] = termios.B230400
    termios.tcsetattr(fd, termios.TCSANOW, a); fcntl.ioctl(fd, 0x80045402, struct.pack('L', 921600))
    return fd

def grab(fd):
    try:
        while os.read(fd, 65536): pass
    except BlockingIOError: pass
    os.write(fd, b's'); buf = b''; t = time.time() + 2
    while time.time() < t:
        try: buf += os.read(fd, 65536)
        except BlockingIOError: time.sleep(0.003)
        i = buf.find(b'FRAME ')
        if i < 0: continue
        he = buf.find(b'\n', i)
        if he < 0: continue
        try: n = int(buf[i + 6:he].split()[0])
        except (ValueError, IndexError): return None
        end = he + 1 + n
        if len(buf) < end: continue
        return buf[he + 1:end]
    return None

def decode(raw):
    a = np.frombuffer(raw, np.uint8)
    def rows(K):
        H = (len(a) - K) // L
        return a[K:K + H * L].reshape(H, L)[:, :2 * WD]
    def score(K):
        r = rows(K)[3::10].astype(np.int32)
        g = (((r[:, 0::2] << 8) | r[:, 1::2]) >> 5) & 63
        return np.abs(np.diff(g[:, ::2], axis=1)).sum()
    K = min(range(L), key=score)
    r = rows(K).astype(np.uint16)
    p = (r[:, 0::2] << 8) | r[:, 1::2]
    rgb = np.stack([((p >> 11) & 31) * 255 // 31, ((p >> 5) & 63) * 255 // 63, (p & 31) * 255 // 31], -1).astype(np.uint8)
    return np.ascontiguousarray(np.rot90(rgb, 1))

# ---------------------------------------------------------------- fan board (115200, plain termios)
def open_fan():
    fd = os.open(FAN_PORT, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    a = termios.tcgetattr(fd); a[0] = 0; a[1] = 0; a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL; a[3] = 0
    a[4] = a[5] = termios.B115200
    termios.tcsetattr(fd, termios.TCSANOW, a)
    return fd

def fan_send(fd, on):
    os.write(fd, b'F' if on else b'f')

def fan_reply(fd):
    try: return os.read(fd, 4096).decode(errors='replace')
    except BlockingIOError: return ''

# ---------------------------------------------------------------- main loop
def loop():
    cam, fan = open_cam(), open_fan()
    time.sleep(0.3); fan_reply(fan)
    fan_send(fan, False)
    last, zero_since, last_send = time.time(), time.time(), 0.0
    print(f'[cam_fan] camera {CAM_PORT} -> fan {FAN_PORT} | ON when people >= 1, OFF after {OFF_S:g} s with 0 people', flush=True)
    while True:
        try:
            raw = grab(cam)
            if raw is None or len(raw) < L * 60: continue
            big = cv2.resize(decode(raw), None, fx=SCALE, fy=SCALE, interpolation=cv2.INTER_NEAREST)
            bgr = cv2.cvtColor(big, cv2.COLOR_RGB2BGR)
            res = model.predict(bgr, imgsz=320, classes=[0], conf=CONF, verbose=False)[0]
            confs = []
            for b in res.boxes:
                x1, y1, x2, y2 = map(int, b.xyxy[0].tolist()); c = float(b.conf[0]); confs.append(c)
                cv2.rectangle(bgr, (x1, y1), (x2, y2), (0, 255, 0), 2)
                cv2.putText(bgr, f'person {c:.2f}', (x1 + 3, max(y1 - 6, 14)), cv2.FONT_HERSHEY_SIMPLEX, 0.5, (0, 255, 0), 1)
            people, now = len(confs), time.time()

            # rule: >=1 -> ON now ; 0 for OFF_S -> OFF
            if people >= 1: zero_since = now
            want = state['fan']
            if people >= 1: want = True
            elif now - zero_since >= OFF_S: want = False
            changed = want != state['fan']
            if changed or now - last_send >= KEEPALIVE_S:
                fan_send(fan, want); last_send = now
            state['fan'] = want
            reply = fan_reply(fan).strip().replace('\r', ' ').replace('\n', ' | ')

            cv2.putText(bgr, f'people={people}  fan={"ON" if want else "OFF"}', (6, 22), cv2.FONT_HERSHEY_SIMPLEX, 0.7,
                        (0, 255, 255), 2)
            ok, jpg = cv2.imencode('.jpg', bgr, [cv2.IMWRITE_JPEG_QUALITY, 85])
            state.update(jpg=jpg.tobytes(), people=people, n=state['n'] + 1, zero_for=round(now - zero_since, 1),
                         fps=0.7 * state['fps'] + 0.3 / max(now - last, 1e-3)); last = now

            zero_note = f'  (0 people for {now - zero_since:.1f}/{OFF_S:g} s)' if people == 0 and want else ''
            conf_s = ' '.join(f'{c:.2f}' for c in confs)
            print(f'{time.strftime("%H:%M:%S")}  people={people}{" [" + conf_s + "]" if conf_s else ""}  '
                  f'fan={"ON " if want else "OFF"}{"  <-- CHANGED" if changed else ""}{zero_note}'
                  f'{"   board1: " + reply if reply else ""}', flush=True)
        except Exception as e:
            print('error:', repr(e), flush=True); time.sleep(0.3)

PAGE = b'''<!doctype html><meta charset=utf-8><meta name=viewport content="width=device-width,initial-scale=1"><title>Camera Fan</title>
<style>body{margin:0;background:#111;color:#ddd;font:16px system-ui;display:flex;flex-direction:column;align-items:center;gap:12px;padding:16px}
img{height:min(70vh,640px);max-width:100%;border-radius:8px;background:#000}.big{font-size:28px;font-weight:700}.on{color:#4ade80}.off{color:#9ca3af}</style>
<img id=v><div><span class=big id=p>-</span> &nbsp; <span class=big id=f>-</span></div><div id=s style="color:#888;font-size:13px"></div>
<script>const $=i=>document.getElementById(i);async function t(){try{const r=await fetch('/frame.jpg?'+Date.now());if(r.ok){const u=URL.createObjectURL(await r.blob());const o=$('v').src;$('v').src=u;if(o.startsWith('blob:'))URL.revokeObjectURL(o);}
const s=await(await fetch('/stat')).json();$('p').textContent=s.people+' people';$('f').textContent='fan '+(s.fan?'ON':'OFF');$('f').className='big '+(s.fan?'on':'off');
$('s').textContent='frame #'+s.n+' \\u00b7 ~'+s.fps.toFixed(1)+' fps \\u00b7 0 people for '+s.zero_for+' s';}catch(e){}setTimeout(t,150)}t();</script>'''

class H(BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def do_GET(self):
        if self.path.startswith('/frame.jpg'):
            if not state['jpg']: self.send_response(503); self.end_headers(); return
            body, ct = state['jpg'], 'image/jpeg'
        elif self.path.startswith('/stat'):
            body, ct = json.dumps({k: state[k] for k in ('people', 'fan', 'fps', 'n', 'zero_for')}).encode(), 'application/json'
        else: body, ct = PAGE, 'text/html; charset=utf-8'
        self.send_response(200); self.send_header('Content-Type', ct); self.send_header('Cache-Control', 'no-store')
        self.end_headers(); self.wfile.write(body)

if __name__ == '__main__':
    threading.Thread(target=loop, daemon=True).start()
    print('live view: http://localhost:8765', flush=True)
    try: ThreadingHTTPServer(('127.0.0.1', 8765), H).serve_forever()
    except KeyboardInterrupt:
        try: fd = open_fan(); fan_send(fd, False); os.close(fd); print('\n[cam_fan] stopped - fan OFF')
        except Exception: pass
