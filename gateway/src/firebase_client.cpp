#include "firebase_client.h"
#include "config.h"
#include "certs.h"
#include "ring_buffer.h"
#include "health.h"
#include "actuator.h"
#include "buzzer.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <esp_task_wdt.h>
#include <time.h>
#include <math.h>

static const char* EVT_NAMES[] = {"enter", "exit", "light_on", "light_off", "light_fail",
                                  "manual", "reboot", "reconnect", "backfill",
                                  "noise_alarm", "no_motion", "door_pass", "light_off_fail"};
static_assert(sizeof(EVT_NAMES) / sizeof(EVT_NAMES[0]) == EVT_LIGHT_OFF_FAIL + 1, "EVT_NAMES out of sync");

// Result of one RTDB request. The cloud task must never stall on a request that can never succeed.
enum DbResult : uint8_t {
  DB_OK,        // 2xx
  DB_NET,       // transport error (no route, TLS, timeout) -> link is down: buffer + backoff
  DB_RETRY,     // 5xx / 429 / auth refresh pending -> try again later, keep the item
  DB_REJECT,    // permanent 4xx (400, 403, 401 "Permission denied", ...) -> log and DROP the item
};

static QueueHandle_t s_evq = nullptr;
static WiFiClientSecure* s_dbTls = nullptr;     // kept alive between requests (HTTP keep-alive)
static HTTPClient s_http;
static String s_token;
static uint32_t s_tokenMs = 0;
static bool s_haveToken = false;
static bool s_tokenExpired = false;             // server said "Auth token is expired"
static uint32_t s_lastLoginMs = 0;
static bool s_loginTried = false;
static uint32_t s_backoffMs = 0, s_nextTryMs = 0;
static volatile bool s_wifiWasDown = false;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;   // guards s_outageFrom
static uint32_t s_outageFrom = 0;               // Unix s when the link went down (0 = no outage)
static volatile bool s_healthNow = false;      // cloud_request_health()
static bool s_haveLastCmd = false;              // executed at least one control command
static uint64_t s_lastCmdTsMs = 0;              // ts_ms of the last executed command
// backfill bookkeeping (one backfill event per outage, after the buffer is empty)
static uint16_t s_bfCount = 0;
static uint32_t s_bfFrom = 0, s_bfTo = 0;

uint32_t cloud_now() {
  time_t t = time(nullptr);
  return t > (time_t)NTP_VALID_AFTER ? (uint32_t)t : 0;
}
bool cloud_time_synced() { return cloud_now() != 0; }
void cloud_request_health() { s_healthNow = true; }

bool events_post(EventType type, const char* detail, const char* by, int32_t latency_ms, const char* reason,
                 int32_t cmd_latency_ms) {
  if (!s_evq) return false;
  Event e{};
  e.ts = cloud_now();
  e.type = type;
  if (detail) strlcpy(e.detail, detail, sizeof e.detail);
  if (by) strlcpy(e.by, by, sizeof e.by);
  e.latency_ms = latency_ms;
  if (reason) strlcpy(e.reason, reason, sizeof e.reason);
  e.cmd_latency_ms = cmd_latency_ms;
  bool ok = xQueueSend(s_evq, &e, 0) == pdTRUE;
  if (!ok) Serial.printf("[cloud] event queue full, dropped %s\n", EVT_NAMES[type]);
  return ok;
}

// ---------------------------------------------------------------- outage (shared with Wi-Fi event task)
static void markOutage() {
  const uint32_t now = cloud_now();             // time() outside the critical section
  portENTER_CRITICAL(&s_mux);
  if (!s_outageFrom) s_outageFrom = now ? now : 1;
  portEXIT_CRITICAL(&s_mux);
}
static uint32_t takeOutage() {                  // read + clear atomically
  portENTER_CRITICAL(&s_mux);
  const uint32_t v = s_outageFrom;
  s_outageFrom = 0;
  portEXIT_CRITICAL(&s_mux);
  return v;
}
static bool inOutage() {
  portENTER_CRITICAL(&s_mux);
  const bool v = s_outageFrom != 0;
  portEXIT_CRITICAL(&s_mux);
  return v;
}

// Link is down: everything still waiting was "not delivered because the network was down".
static void networkDown() {
  markOutage();
  ring_mark_all_buffered();
}

// ---------------------------------------------------------------- Wi-Fi events (reconnect counting)
static void onWifiEvent(WiFiEvent_t ev, WiFiEventInfo_t) {
  if (ev == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
    if (!s_wifiWasDown) Serial.println("[wifi] DISCONNECTED - buffering readings");
    s_wifiWasDown = true;
    markOutage();
  } else if (ev == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
    if (s_wifiWasDown) {
      s_wifiWasDown = false;
      health_count_reconnect();
      char d[40];
      snprintf(d, sizeof d, "channel %d, rssi %d", (int)WiFi.channel(), (int)WiFi.RSSI());
      events_post(EVT_RECONNECT, d);
      Serial.printf("[wifi] RECONNECTED ip=%s %s (ESP-NOW senders must use this channel)\n",
                    WiFi.localIP().toString().c_str(), d);
    }
  }
}

void cloud_init() {
  s_evq = xQueueCreate(EVENT_QUEUE_LEN, sizeof(Event));
  WiFi.onEvent(onWifiEvent);
}

// ---------------------------------------------------------------- backoff
static void backoff(DbResult why) {
  s_backoffMs = s_backoffMs ? min<uint32_t>(s_backoffMs * 2, BACKOFF_MAX_MS) : BACKOFF_MIN_MS;
  s_nextTryMs = millis() + s_backoffMs;
  if (why == DB_NET) {
    networkDown();
    s_http.end();                               // drop the TLS session; it is probably dead
    if (s_dbTls) s_dbTls->stop();
  }
  Serial.printf("[cloud] %s -> backoff %lu ms\n", why == DB_NET ? "network error" : "server busy/auth",
                (unsigned long)s_backoffMs);
  esp_task_wdt_reset();
}
static void succeed() { s_backoffMs = 0; }
static bool backingOff() { return s_backoffMs && (int32_t)(millis() - s_nextTryMs) < 0; }

// ---------------------------------------------------------------- auth
// Rate-limited: at most one sign-in attempt per LOGIN_MIN_GAP_MS (30 s).
static bool login() {
  if (s_loginTried && millis() - s_lastLoginMs < LOGIN_MIN_GAP_MS) return false;
  s_loginTried = true;
  s_lastLoginMs = millis();
  esp_task_wdt_reset();
  WiFiClientSecure tls;
  tls.setCACert(GOOGLE_ROOT_CA_BUNDLE);         // E5: verify, never setInsecure()
  tls.setHandshakeTimeout(TLS_HANDSHAKE_TIMEOUT_S);
  HTTPClient http;
  String url = "https://identitytoolkit.googleapis.com/v1/accounts:signInWithPassword?key=";
  url += FIREBASE_API_KEY;
  if (!http.begin(tls, url)) { Serial.println("[cloud] sign-in: http.begin failed"); return false; }
  Serial.println("[cloud] signing in ...");
  http.setTimeout(HTTP_TIMEOUT_MS);
  http.setConnectTimeout(HTTP_TIMEOUT_MS);
  http.addHeader("Content-Type", "application/json");
  JsonDocument body;
  body["email"] = FIREBASE_EMAIL;
  body["password"] = FIREBASE_PASSWORD;
  body["returnSecureToken"] = true;
  String b; serializeJson(body, b);
  esp_task_wdt_reset();
  int code = http.POST(b);
  esp_task_wdt_reset();
  bool ok = false;
  if (code == 200) {
    JsonDocument filter; filter["idToken"] = true;
    JsonDocument resp;
    // getString() de-chunks the body (getStream() would feed raw chunk-size lines to the parser)
    const String raw = http.getString();
    DeserializationError err = deserializeJson(resp, raw, DeserializationOption::Filter(filter));
    if (err || !resp["idToken"].is<const char*>())
      Serial.printf("[cloud] sign-in: HTTP 200 but no idToken (%s, %u bytes)\n", err.c_str(), raw.length());
    if (!err && resp["idToken"].is<const char*>()) {
      s_token = resp["idToken"].as<const char*>();
      s_tokenMs = millis();
      s_haveToken = true;
      s_tokenExpired = false;
      ok = true;
      Serial.println("[cloud] signed in (idToken ok)");
    }
  } else {
    Serial.printf("[cloud] sign-in failed: HTTP %d %s (next attempt in >= %lu s)\n", code,
                  code > 0 ? http.getString().c_str() : http.errorToString(code).c_str(),
                  (unsigned long)(LOGIN_MIN_GAP_MS / 1000));
  }
  http.end();
  esp_task_wdt_reset();
  return ok;
}

static bool tokenTooOld() { return millis() - s_tokenMs > TOKEN_REFRESH_MS; }

// ---------------------------------------------------------------- RTDB request
// path like "/rooms/room-A/live.json".
static DbResult db(const char* method, const String& path, const String& body, String* resp = nullptr,
                   bool retried = false) {
  if (!s_dbTls) {
    s_dbTls = new WiFiClientSecure();
    s_dbTls->setCACert(GOOGLE_ROOT_CA_BUNDLE);   // E5: verify server certificate
    s_dbTls->setHandshakeTimeout(TLS_HANDSHAKE_TIMEOUT_S);
  }
  String url = "https://" FIREBASE_DB_HOST;
  url += path;
  url += "?auth=";
  url += s_token;
  if (!resp) url += "&print=silent";            // 204, no body to download
  esp_task_wdt_reset();
  s_http.setReuse(true);
  if (!s_http.begin(*s_dbTls, url)) { esp_task_wdt_reset(); return DB_NET; }
  s_http.setTimeout(HTTP_TIMEOUT_MS);
  s_http.setConnectTimeout(HTTP_TIMEOUT_MS);
  if (body.length()) s_http.addHeader("Content-Type", "application/json");
  const int code = s_http.sendRequest(method, body);
  esp_task_wdt_reset();
  String err;
  if (resp && code == 200) *resp = s_http.getString();
  else if (code >= 400) err = s_http.getString();
  s_http.end();
  esp_task_wdt_reset();

  if (code >= 200 && code < 300) return DB_OK;
  if (code < 0) {
    Serial.printf("[cloud] %s %s -> %s\n", method, path.c_str(), HTTPClient::errorToString(code).c_str());
    return DB_NET;
  }
  Serial.printf("[cloud] %s %s -> %d %s\n", method, path.c_str(), code, err.c_str());
  if (code == 401) {
    // Re-login ONLY for an expired token. "Permission denied" (rules) is permanent: no login spam.
    const bool expired = err.indexOf("expired") >= 0 || tokenTooOld();
    if (!expired) return DB_REJECT;
    s_tokenExpired = true;
    if (!retried && login()) return db(method, path, body, resp, true);
    return DB_RETRY;                             // login rate-limited / failed: keep the item
  }
  if (code == 429 || code >= 500) return DB_RETRY;
  return DB_REJECT;                              // 400, 403, 404, 413 ... retrying cannot help
}

// ---------------------------------------------------------------- JSON builders
static void readingFill(JsonObject d, const Reading& r) {
  d["room_id"] = ROOM_ID;
  d["ts"] = r.ts;
  if (r.node_valid && r.node_ts > NTP_VALID_AFTER) d["node_ts"] = r.node_ts; else d["node_ts"] = nullptr;
  d["server_ts"][".sv"] = "timestamp";
  if (r.people_ai >= 0) {
    d["people_ai"] = r.people_ai;
    d["ai_conf"] = serialized(String(r.ai_conf / 100.0f, 2));   // 0..1
  } else {
    d["people_ai"] = nullptr;
    d["ai_conf"] = nullptr;
  }
  if (r.node_valid && r.people_ir >= 0) d["people_ir"] = r.people_ir; else d["people_ir"] = nullptr;   // no counter -> null
  if (r.node_valid) d["pir"] = r.pir; else d["pir"] = nullptr;
  d["light_on"] = r.light_on;                    // REAL state from the LDR
  d["ldr"] = r.ldr;
  if (!isnan(r.temp_c)) d["temp_c"] = serialized(String(r.temp_c, 1)); else d["temp_c"] = nullptr;
  if (!isnan(r.humidity)) d["humidity"] = (int)lroundf(r.humidity); else d["humidity"] = nullptr;
  if (r.node_valid) d["sound_db"] = r.sound_db; else d["sound_db"] = nullptr;
  d["flame"] = r.node_valid ? r.flame : false;   // always a boolean (null would delete the key)
  d["status"] = r.occupied ? "in_use" : "vacant";   // people counter >= 1 or camera (online) >= 1
  if (r.node_valid) d["node_seq"] = r.node_seq; else d["node_seq"] = nullptr;
  d["buffered"] = r.buffered;
  // extra fields (Jeen, 2026-11-29) — not in schema v0.1 yet; dashboard ignores unknown keys
  if (r.node_valid) d["sound_level"] = r.sound_level; else d["sound_level"] = nullptr;  // 1 green / 2 yellow / 3 red
  d["stop"] = r.stop;                            // cut-off button G32 pressed: relays off, automation paused
  // 2026-12-04: seconds until the camera-empty rule turns the light off (null = timer not running)
  if (r.empty_timer_s >= 0) d["empty_timer_s"] = r.empty_timer_s; else d["empty_timer_s"] = nullptr;
  d["fan_on"] = r.fan_on;                        // 2026-12-06: fan relay (follows the light)
  // 2026-12-06 (docs/DASHBOARD_CHANGES.md)
  d["door_pass"] = r.door_pass;                  // E18 passes in this 10 s window
  d["mode"] = r.paused ? "paused" : "auto";      // automation paused by the button / a dashboard command
  d["paused_left_s"] = r.paused ? r.paused_left_s : 0;
  d["cam_online"] = r.cam_online;                // YOLO (laptop) count within CAM_OFFLINE_MS
  // 2026-12-07
  d["node_online"] = r.node_online;              // camera board UART packet within CAMNODE_OFFLINE_MS
  static const char* const SRC[] = {nullptr, "yolo", "board", "pir"};
  if (r.people_src >= 1 && r.people_src <= 3) d["people_src"] = SRC[r.people_src]; else d["people_src"] = nullptr;
  d["noise_alarm"] = r.noise_alarm;              // noise level 3 alarm running (like the fire alarm)
}

static void eventJson(const Event& e, String& out) {
  JsonDocument d;
  d["ts"] = e.ts ? e.ts : cloud_now();
  d["type"] = EVT_NAMES[e.type];
  if (e.type == EVT_BACKFILL) {
    d["count"] = e.count; d["from"] = e.from; d["to"] = e.to;
  } else {
    if (e.detail[0]) d["detail"] = e.detail;
    if (e.by[0]) d["by"] = e.by;
    if (e.latency_ms >= 0) d["latency_ms"] = e.latency_ms;
    if (e.reason[0]) d["reason"] = e.reason;
    if (e.cmd_latency_ms >= 0) d["cmd_latency_ms"] = e.cmd_latency_ms;
  }
  serializeJson(d, out);
}

// ---------------------------------------------------------------- jobs
// After an outage, once the buffer is empty: ONE backfill event + last_outage.
static void finishOutageIfDone() {
  if (ring_depth() != 0 || !inOutage()) return;
  const uint32_t now = cloud_now();
  const uint32_t from = takeOutage();
  if (s_bfCount) {
    Event e{}; e.ts = now; e.type = EVT_BACKFILL; e.count = s_bfCount; e.from = s_bfFrom; e.to = s_bfTo;
    xQueueSend(s_evq, &e, 0);
  }
  JsonDocument d;
  d["from"] = from > 1 ? from : (s_bfFrom ? s_bfFrom : now);
  d["to"] = now;
  d["backfilled"] = s_bfCount;
  String b; serializeJson(d, b);
  db("PUT", "/devices/" GATEWAY_ID "/health/last_outage.json", b);
  db("PUT", "/devices/" NODE_ID "/health/last_outage.json", b);
  Serial.printf("[cloud] outage over: backfilled %u readings\n", s_bfCount);
  s_bfCount = 0; s_bfFrom = s_bfTo = 0;
}

// Newest reading -> live + readings/{ts} in ONE multi-path PATCH at the root (same object, atomic).
// Older ones (backlog) -> readings/{ts} only. ts key = idempotent replays.
// While a backlog drains, the first PATCH of each call also sets live = newest reading, so the
// dashboard/worker (offline if live.ts > 60 s old) see the room as online right after reconnect.
static DbResult uploadReadings() {
  bool liveSent = false;
  for (int i = 0; i < 10; i++) {                 // budget per loop so control stays responsive
    Reading r;
    if (!ring_peek_oldest(&r)) break;
    const bool newest = ring_depth() == 1;
    const String key = "rooms/" ROOM_ID "/readings/" + String(r.ts);
    JsonDocument doc;
    readingFill(doc[key].to<JsonObject>(), r);
    if (newest) doc["rooms/" ROOM_ID "/live"] = doc[key];
    else if (!liveSent) {
      Reading n;
      if (ring_peek_newest(&n)) readingFill(doc["rooms/" ROOM_ID "/live"].to<JsonObject>(), n);
    }
    String body; serializeJson(doc, body);
    esp_task_wdt_reset();
    const DbResult res = db("PATCH", "/.json", body);
    if (res == DB_NET || res == DB_RETRY) return res;   // keep it, retry after backoff
    ring_pop_oldest();
    if (res == DB_OK) liveSent = true;
    if (res == DB_REJECT) {                       // permanent: drop, never block the queue
      Serial.printf("[cloud] reading %lu REJECTED by server - dropped\n", (unsigned long)r.ts);
      continue;
    }
    succeed();
    if (r.buffered) {
      if (!s_bfCount || r.ts < s_bfFrom) s_bfFrom = r.ts;
      if (r.ts > s_bfTo) s_bfTo = r.ts;
      s_bfCount++;
    }
    Serial.printf("[cloud] reading %lu uploaded%s (depth %u)\n", (unsigned long)r.ts,
                  r.buffered ? " [buffered]" : "", (unsigned)ring_depth());
  }
  finishOutageIfDone();
  return DB_OK;
}

static DbResult uploadEvents() {
  Event e;
  while (xQueuePeek(s_evq, &e, 0) == pdTRUE) {
    String b; eventJson(e, b);
    const DbResult res = db("POST", "/rooms/" ROOM_ID "/events.json", b);
    if (res == DB_NET || res == DB_RETRY) return res;
    xQueueReceive(s_evq, &e, 0);                  // remove after success or permanent reject
    if (res == DB_REJECT) Serial.printf("[cloud] event REJECTED - dropped: %s\n", b.c_str());
    else { succeed(); Serial.printf("[cloud] event %s\n", b.c_str()); }
  }
  return DB_OK;
}

// Runs on its own 30 s timer, independent of readings/control/events results.
static void uploadHealth() {
  const uint32_t now = cloud_now();
  String b;
  { JsonDocument d; health_build_gateway(d, now); serializeJson(d, b); }
  // PATCH (not PUT) so devices/*/health/last_outage survives
  DbResult r1 = db("PATCH", "/devices/" GATEWAY_ID "/health.json", b);
  b = "";
  { JsonDocument d; health_build_node(d, now); serializeJson(d, b); }
  DbResult r2 = db("PATCH", "/devices/" NODE_ID "/health.json", b);
  health_print_serial();
  if (r1 == DB_NET || r2 == DB_NET) networkDown();
  if (r1 != DB_OK || r2 != DB_OK) Serial.printf("[cloud] health upload: gw=%d node=%d\n", r1, r2);
}

// Remote buzzer (cmd "buzzer"): BZ_REMOTE priority, no pause, no relays, at most every REMOTE_BUZZ_MIN_GAP_MS.
static uint32_t s_lastRemoteBuzzMs = 0;
static bool s_remoteBuzzEver = false;
static const char* remoteBuzzer(JsonDocument& d) {
  const uint32_t now = millis();
  if (s_remoteBuzzEver && now - s_lastRemoteBuzzMs < REMOTE_BUZZ_MIN_GAP_MS) return "rate_limited";
  long ms = d["duration_ms"] | (long)REMOTE_BUZZ_DEFAULT_MS;
  ms = constrain(ms, (long)REMOTE_BUZZ_MIN_MS, (long)REMOTE_BUZZ_MAX_MS);
  s_remoteBuzzEver = true;
  s_lastRemoteBuzzMs = now;
  char why[32];
  snprintf(why, sizeof why, "remote_buzzer %ld ms", ms);
  if (!buzzer_play(BZ_REMOTE, 1, (uint16_t)ms, 0, why)) return "busy";   // fire / noise sounding
  return "ok";
}

// Pending acknowledgement: kept until done_ms is written, so a failed PUT is retried without
// executing the command again (same ts_ms).
static bool s_ackPending = false;
static const char* s_ackResult = "ok";
static char s_ackCmd[16] = "", s_ackBy[32] = "";

static DbResult pollControl() {
  String resp;
  DbResult res = db("GET", "/control/" ROOM_ID ".json", "", &resp);
  if (res != DB_OK) return res;
  JsonDocument d;
  if (deserializeJson(d, resp) || d.isNull() || !d["cmd"].is<const char*>()) return DB_OK;
  if (!d["done_ms"].isNull()) return DB_OK;      // already executed

  const bool hasTs = !d["ts_ms"].isNull();
  const uint64_t tsMs = d["ts_ms"] | (uint64_t)0;
  const char* cmd = d["cmd"];
  const char* by = d["by"] | "dashboard";
  const bool isNew = !s_haveLastCmd || tsMs != s_lastCmdTsMs;
  if (isNew) {
    const uint64_t nowMs = (uint64_t)cloud_now() * 1000ULL;
    const bool tooOld = hasTs && nowMs > tsMs && nowMs - tsMs > CONTROL_MAX_AGE_MS;
    const char* result = "ok";
    if (tooOld) {
      Serial.printf("[cloud] control '%s' by %s is %llu s old (> %lu s) - NOT executed, marking done\n",
                    cmd, by, (unsigned long long)((nowMs - tsMs) / 1000), (unsigned long)(CONTROL_MAX_AGE_MS / 1000));
      result = "too_old";
    } else if (!strcmp(cmd, "buzzer")) {
      result = remoteBuzzer(d);                  // never pauses the automation, never touches the relays
      Serial.printf("[cloud] control: buzzer by %s -> %s\n", by, result);
    } else {
      bool queued = true;
      bool known = true;
      if (!strcmp(cmd, "light_on")) {
        if (actuator_fire()) result = "refused_fire";
        queued = actuator_request_manual(ACT_SET_LIGHT, true, by);
      }
      else if (!strcmp(cmd, "light_off"))  queued = actuator_request_manual(ACT_SET_LIGHT, false, by);
      else if (!strcmp(cmd, "servo_stop")) queued = actuator_request_manual(ACT_SERVO_STOP, false, by);
      else { known = false; result = "unknown_cmd"; Serial.printf("[cloud] unknown control cmd '%s' (marked done)\n", cmd); }
      if (!queued) {                              // actuator busy: no done_ms, retry next poll
        Serial.printf("[cloud] actuator queue full - '%s' retried on next poll\n", cmd);
        return DB_OK;
      }
      if (known) Serial.printf("[cloud] control: %s by %s%s\n", cmd, by, !strcmp(cmd, "servo_stop") ? " -> automation paused" : " (no pause)");
    }
    s_haveLastCmd = true;
    s_lastCmdTsMs = tsMs;
    s_ackPending = true;
    s_ackResult = result;
    strlcpy(s_ackCmd, cmd, sizeof s_ackCmd);
    strlcpy(s_ackBy, by, sizeof s_ackBy);
  }
  // acknowledge: done_ms (server timestamp) + result in ONE write, so the dashboard never sees
  // "done" without its result. If it fails, the next poll retries it without executing again.
  {
    JsonDocument a;
    a["done_ms"][".sv"] = "timestamp";
    a["result"] = s_ackPending ? s_ackResult : "ok";
    String body; serializeJson(a, body);
    if (db("PATCH", "/control/" ROOM_ID ".json", body) != DB_OK) return DB_OK;
  }
  if (!s_ackPending) return DB_OK;
  s_ackPending = false;
  // cmd_latency_ms = done_ms - ts_ms, both on the server clock (read the resolved done_ms back).
  // The dashboard computes the same value itself if this second write is missing.
  int32_t lat = -1;
  String doneResp;
  if (hasTs && db("GET", "/control/" ROOM_ID "/done_ms.json", "", &doneResp) == DB_OK) {
    const uint64_t doneMs = strtoull(doneResp.c_str(), nullptr, 10);
    if (doneMs >= tsMs) lat = (int32_t)min<uint64_t>(doneMs - tsMs, INT32_MAX);
  }
  if (lat >= 0) db("PATCH", "/control/" ROOM_ID ".json", String("{\"cmd_latency_ms\":") + lat + "}");
  // one "manual" event per dashboard command (reason = remote_buzzer / the cmd name)
  const bool buzz = !strcmp(s_ackCmd, "buzzer");
  char det[40];
  snprintf(det, sizeof det, "cmd %s: %s", s_ackCmd, s_ackResult);
  events_post(EVT_MANUAL, det, s_ackBy, -1, buzz ? "remote_buzzer" : s_ackCmd, lat);
  Serial.printf("[cloud] control '%s' done: result=%s cmd_latency=%ld ms\n", s_ackCmd, s_ackResult, (long)lat);
  return DB_OK;
}

// ---------------------------------------------------------------- task
void cloudTask(void*) {
  esp_task_wdt_add(nullptr);
  uint32_t lastHealth = 0, lastControl = 0, lastWifiKick = 0;
  bool healthEver = false, rebootPosted = false;
  for (;;) {
    esp_task_wdt_reset();
    vTaskDelay(pdMS_TO_TICKS(100));
#if WIFI_DIAG
    static uint32_t s_lastDiag = 0;            // cloud state every 10 s (debug)
    if (millis() - s_lastDiag >= 10000) {
      s_lastDiag = millis();
      Serial.printf("[cloud-diag] wifi=%d time=%lu synced=%d token=%d backoff=%lu ring=%u heap=%lu\n",
                    WiFi.status() == WL_CONNECTED, (unsigned long)time(nullptr), cloud_time_synced(),
                    s_haveToken, (unsigned long)s_backoffMs, (unsigned)ring_depth(), (unsigned long)ESP.getFreeHeap());
    }
#endif

    if (WiFi.status() != WL_CONNECTED) {
      networkDown();
      if (millis() - lastWifiKick > 20000) {      // auto-reconnect is on; kick it if it stalls
        lastWifiKick = millis();
        WiFi.reconnect();
      }
      continue;
    }
    if (!cloud_time_synced()) continue;           // never upload before NTP sync
    if (!rebootPosted) {
      events_post(EVT_REBOOT, health_reset_reason());
      rebootPosted = true;
    }

    // token: first sign-in, proactive refresh at 55 min, or after "Auth token is expired"
    if (!s_haveToken || s_tokenExpired || tokenTooOld()) {
      esp_task_wdt_reset();
      if (!login() && !s_haveToken) continue;     // rate-limited inside login()
    }

    // health: own 30 s timer, never blocked by the jobs below
    if (!healthEver || s_healthNow || millis() - lastHealth >= HEALTH_MS) {
      s_healthNow = false;
      lastHealth = millis();
      healthEver = true;
      uploadHealth();
      esp_task_wdt_reset();
    }

    if (backingOff()) continue;

    DbResult r = uploadReadings();
    if (r == DB_NET || r == DB_RETRY) { backoff(r); continue; }
    if (millis() - lastControl >= CONTROL_POLL_MS) {
      lastControl = millis();
      r = pollControl();
      if (r == DB_NET || r == DB_RETRY) { backoff(r); continue; }
      if (r == DB_REJECT) Serial.println("[cloud] control read rejected (rules?) - skipping");
    }
    r = uploadEvents();
    if (r == DB_NET || r == DB_RETRY) { backoff(r); continue; }
  }
}
