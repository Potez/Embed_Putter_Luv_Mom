# yolo_link.py — RoomSense M4: real people counting with YOLO on the laptop.
#   camera board (OV7670Live / cam_live, USB 921600) --frames--> YOLOv8n (person, conf >= CONF)
#   -> median of the last MEDIAN_N frame counts -> "CAM <count> <conf> <seq>\n" to board 1 (gateway)
#      over USB every SEND_S seconds -> gateway uses it as people_ai (see ../../docs/LOGIC.md).
# Live picture with boxes: http://localhost:8765 · both ports reconnect by themselves.
#
# Run (one command, from team/firmware/cam_live/tools):
#   ../../sensor_test/Embed_Putter_Luv_Mom/tools/camera_viewer/.venv/bin/python yolo_link.py
# Env overrides: CAM_PORT (default /dev/cu.usbserial-0001), GW_PORT (/dev/cu.usbserial-4), CONF (0.4)
# Uses the camera viewer's venv (ultralytics / opencv) without changing any team file.
import os, sys, time, json, threading, statistics, termios, fcntl, struct
import numpy as np, cv2
from ultralytics import YOLO
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

try:
    import serial                                      # pyserial (pure Python)
except ImportError:                                    # borrow it from PlatformIO's Python, do not install anything
    sys.path.append(os.path.expanduser('~/.platformio/penv/lib/python3.11/site-packages'))
    import serial

CAM_PORT = os.environ.get('CAM_PORT', '/dev/cu.usbserial-0001')
GW_PORT = os.environ.get('GW_PORT', '/dev/cu.usbserial-4')
CONF = float(os.environ.get('CONF', '0.4'))
MEDIAN_N = 5
SEND_S = 2.0
STALE_S = 5.0        # no new frame this long -> stop sending CAM (gateway falls back to the board AI)
REOPEN_S = 20.0      # no new frame this long -> reopen the camera port (the board needs ~10 s to boot after a reset)
HTTP_PORT = 8765

HERE = os.path.dirname(os.path.abspath(__file__))
WEIGHTS = os.path.join(HERE, '..', '..', 'sensor_test', 'Embed_Putter_Luv_Mom', 'tools', 'camera_viewer', 'yolov8n.pt')
model = YOLO(WEIGHTS if os.path.exists(WEIGHTS) else 'yolov8n.pt')
L, WD, SCALE = 319, 159, 4

state = {'last_frame_t': 0.0, 'jpg': b'', 'frames': 0, 'fps': 0.0, 'now': 0, 'median': None, 'sent': None, 'seq': 0,
         'cam': 'connecting', 'gw': 'connecting', 'last_send_ms': 0}
window = []                                            # (count, best_conf) of the last MEDIAN_N frames
lock = threading.Lock()

def log(*a): print(time.strftime('%H:%M:%S'), *a, flush=True)

# ---------------------------------------------------------------- camera board (same protocol as live.py)
def open_cam():
    fd = os.open(CAM_PORT, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    a = termios.tcgetattr(fd); a[0] = 0; a[1] = 0; a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL; a[3] = 0
    a[2] &= ~termios.HUPCL                              # closing the port must not drop DTR (= reset the board)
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

def camera_loop():
    fd, last = None, time.time()
    while True:
        try:
            if fd is None:
                fd = open_cam(); state['cam'] = 'online'; log(f'[cam] opened {CAM_PORT}')
            raw = grab(fd)
            if raw is None or len(raw) < L * 60:
                # a hung-up tty (board reset, port closed by another program) keeps returning nothing
                # without an exception: reopen when frames stop
                if state['last_frame_t'] and time.time() - state['last_frame_t'] > REOPEN_S:
                    raise OSError('no frame for %.0f s' % (time.time() - state['last_frame_t']))
                continue
            big = cv2.resize(decode(raw), None, fx=SCALE, fy=SCALE, interpolation=cv2.INTER_NEAREST)
            bgr = cv2.cvtColor(big, cv2.COLOR_RGB2BGR)
            res = model.predict(bgr, imgsz=320, classes=[0], conf=CONF, verbose=False)[0]
            confs = []
            for b in res.boxes:
                x1, y1, x2, y2 = map(int, b.xyxy[0].tolist()); c = float(b.conf[0]); confs.append(c)
                cv2.rectangle(bgr, (x1, y1), (x2, y2), (0, 255, 0), 2)
                cv2.putText(bgr, f'person {c:.2f}', (x1 + 3, max(y1 - 6, 14)), cv2.FONT_HERSHEY_SIMPLEX, 0.5, (0, 255, 0), 1)
            with lock:
                window.append((len(confs), max(confs) if confs else 0.0))
                del window[:-MEDIAN_N]
                med = int(statistics.median_low([c for c, _ in window]))
            cv2.putText(bgr, f'now={len(confs)}  median{MEDIAN_N}={med}  sent={state["sent"]}', (6, 22),
                        cv2.FONT_HERSHEY_SIMPLEX, 0.6, (0, 255, 255), 2)
            ok, jpg = cv2.imencode('.jpg', bgr, [cv2.IMWRITE_JPEG_QUALITY, 85])
            now = time.time()
            state.update(last_frame_t=now, jpg=jpg.tobytes(), frames=state['frames'] + 1, now=len(confs), median=med,
                         fps=0.7 * state['fps'] + 0.3 / max(now - last, 1e-3)); last = now
        except OSError as e:                           # unplugged / port gone -> reopen
            state['cam'] = 'reconnecting'; log(f'[cam] {e!r} -> reconnect in 2 s')
            try: os.close(fd)
            except Exception: pass
            fd = None; state['last_frame_t'] = time.time(); time.sleep(2)   # give the reopen STALE_S again
        except Exception as e:
            log('[cam] error', repr(e)); time.sleep(0.3)

# ---------------------------------------------------------------- gateway (board 1)
def open_gw():
    s = serial.Serial()
    s.port, s.baudrate, s.timeout, s.write_timeout = GW_PORT, 115200, 0, 1
    s.dtr = False; s.rts = False                       # do NOT reset the gateway when opening
    s.open()
    return s

GW_SILENT_S = 15.0   # the gateway logs every 10 s; nothing back this long = dead handle (upload / reset) -> reopen

def gateway_loop():
    gw, last_rx = None, 0.0
    while True:
        try:
            if gw is None:
                gw = open_gw(); state['gw'] = 'online'; last_rx = time.time(); log(f'[gw] opened {GW_PORT}')
            time.sleep(SEND_S)
            if gw.in_waiting: gw.read(gw.in_waiting); last_rx = time.time()   # gateway log output = it is alive
            if time.time() - last_rx > GW_SILENT_S:
                raise serial.SerialException(f'no output from the gateway for {GW_SILENT_S:.0f} s')
            if time.time() - state['last_frame_t'] > STALE_S:      # camera stalled: say nothing (gateway -> board AI)
                with lock: window.clear()
                state['sent'] = None
                continue
            with lock:
                if not window: continue
                med = int(statistics.median_low([c for c, _ in window]))
                confs = [cf for c, cf in window if c > 0]
            conf = round(statistics.mean(confs), 2) if med > 0 and confs else 0.0
            state['seq'] += 1
            line = f'CAM {med} {conf:.2f} {state["seq"]}\n'
            gw.write(line.encode())
            state['sent'] = med; state['last_send_ms'] = int(time.time() * 1000)
            log(f'people={med} (frames {[c for c, _ in window]})  conf={conf:.2f}  -> {line.strip()}')
        except (OSError, serial.SerialException) as e:
            state['gw'] = 'reconnecting'; log(f'[gw] {e!r} -> reconnect in 2 s')
            try: gw.close()
            except Exception: pass
            gw = None; time.sleep(2)

# ---------------------------------------------------------------- live page
PAGE = b'''<!doctype html><meta charset=utf-8><meta name=viewport content="width=device-width,initial-scale=1"><title>YOLO Link</title>
<style>body{margin:0;background:#111;color:#ddd;font:16px system-ui;display:flex;flex-direction:column;align-items:center;gap:12px;padding:16px}
img{height:min(70vh,640px);max-width:100%;border-radius:8px;background:#000}.big{font-size:28px;font-weight:700}.muted{color:#888;font-size:13px}</style>
<img id=v><div class=big id=p>-</div><div class=muted id=s></div>
<script>const $=i=>document.getElementById(i);async function t(){try{const r=await fetch('/frame.jpg?'+Date.now());if(r.ok){const u=URL.createObjectURL(await r.blob());const o=$('v').src;$('v').src=u;if(o.startsWith('blob:'))URL.revokeObjectURL(o);}
const s=await(await fetch('/stat')).json();$('p').textContent=(s.sent??'-')+' people sent to gateway';
$('s').textContent='now '+s.now+' \\u00b7 median '+s.median+' \\u00b7 frame #'+s.frames+' \\u00b7 ~'+s.fps.toFixed(1)+' fps \\u00b7 camera '+s.cam+' \\u00b7 gateway '+s.gw+' \\u00b7 seq '+s.seq;}catch(e){}setTimeout(t,150)}t();</script>'''

class H(BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def do_GET(self):
        if self.path.startswith('/frame.jpg'):
            if not state['jpg']: self.send_response(503); self.end_headers(); return
            body, ct = state['jpg'], 'image/jpeg'
        elif self.path.startswith('/stat'):
            body, ct = json.dumps({k: v for k, v in state.items() if k != 'jpg'}).encode(), 'application/json'
        else: body, ct = PAGE, 'text/html; charset=utf-8'
        self.send_response(200); self.send_header('Content-Type', ct); self.send_header('Cache-Control', 'no-store')
        self.end_headers(); self.wfile.write(body)

def already_running():
    import socket
    with socket.socket() as so:
        return so.connect_ex(('127.0.0.1', HTTP_PORT)) == 0

if __name__ == '__main__':
    if already_running():                              # a 2nd copy would share (and hang) the camera port
        sys.exit(f'yolo_link already running (port {HTTP_PORT} in use) - stop it first: pkill -f yolo_link.py')
    log(f'[yolo_link] camera {CAM_PORT} -> YOLO conf>={CONF} median{MEDIAN_N} -> gateway {GW_PORT} every {SEND_S:g} s')
    threading.Thread(target=camera_loop, daemon=True).start()
    threading.Thread(target=gateway_loop, daemon=True).start()
    log(f'live view: http://localhost:{HTTP_PORT}')
    try: ThreadingHTTPServer(('127.0.0.1', HTTP_PORT), H).serve_forever()
    except KeyboardInterrupt: log('[yolo_link] stopped')
