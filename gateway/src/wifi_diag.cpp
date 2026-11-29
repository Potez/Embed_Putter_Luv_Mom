#include "wifi_diag.h"
#include "config.h"
#include <WiFi.h>

static volatile uint8_t s_lastReason = 0;   // last STA disconnect reason (wifi_err_reason_t)

static const char* statusName(wl_status_t s) {
  switch (s) {
    case WL_IDLE_STATUS:     return "IDLE";
    case WL_NO_SSID_AVAIL:   return "NO_SSID_AVAIL";
    case WL_SCAN_COMPLETED:  return "SCAN_COMPLETED";
    case WL_CONNECTED:       return "CONNECTED";
    case WL_CONNECT_FAILED:  return "CONNECT_FAILED";
    case WL_CONNECTION_LOST: return "CONNECTION_LOST";
    case WL_DISCONNECTED:    return "DISCONNECTED";
    default:                 return "?";
  }
}

static const char* authName(wifi_auth_mode_t a) {
  switch (a) {
    case WIFI_AUTH_OPEN:            return "OPEN";
    case WIFI_AUTH_WEP:             return "WEP";
    case WIFI_AUTH_WPA_PSK:         return "WPA";
    case WIFI_AUTH_WPA2_PSK:        return "WPA2";
    case WIFI_AUTH_WPA_WPA2_PSK:    return "WPA/WPA2";
    case WIFI_AUTH_WPA2_ENTERPRISE: return "WPA2-ENT";
    case WIFI_AUTH_WPA3_PSK:        return "WPA3";
    case WIFI_AUTH_WPA2_WPA3_PSK:   return "WPA2/WPA3";
    default:                        return "other";
  }
}

// Map the low-level reason to the hint the user cares about.
static const char* reasonHint(uint8_t r) {
  switch (r) {
    case 0:                                   return "-";
    case WIFI_REASON_NO_AP_FOUND:             return "NO_AP_FOUND (SSID not visible)";
    case WIFI_REASON_AUTH_FAIL:               return "AUTH_FAIL (WRONG_PASSWORD / security mismatch)";
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:  return "4WAY_HANDSHAKE_TIMEOUT (WRONG_PASSWORD)";
    case WIFI_REASON_HANDSHAKE_TIMEOUT:       return "HANDSHAKE_TIMEOUT (WRONG_PASSWORD)";
    case WIFI_REASON_ASSOC_FAIL:              return "ASSOC_FAIL";
    case WIFI_REASON_AUTH_EXPIRE:             return "AUTH_EXPIRE (weak signal?)";
    case WIFI_REASON_BEACON_TIMEOUT:          return "BEACON_TIMEOUT (weak signal)";
    default:                                  return WiFi.disconnectReasonName((wifi_err_reason_t)r);
  }
}

bool wifi_diag_connect() {
  WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t info) {
    s_lastReason = info.wifi_sta_disconnected.reason;
  }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.disconnect();
  delay(100);

  Serial.println("[wifi-diag] scanning ...");
  int n = WiFi.scanNetworks(false, true);
  bool seen = false;
  int seenCh = 0, seenRssi = 0;
  Serial.printf("[wifi-diag] %d networks:\n", n);
  for (int i = 0; i < n; i++) {
    String ssid = WiFi.SSID(i);
    bool match = ssid == WIFI_SSID;
    if (match) { seen = true; seenCh = WiFi.channel(i); seenRssi = WiFi.RSSI(i); }
    Serial.printf("[wifi-diag]   %-32s ch=%2ld rssi=%4ld %-9s%s\n",
                  ssid.length() ? ssid.c_str() : "(hidden)", (long)WiFi.channel(i), (long)WiFi.RSSI(i),
                  authName(WiFi.encryptionType(i)), match ? "  <== TARGET" : "");
  }
  WiFi.scanDelete();
  if (seen) Serial.printf("[wifi-diag] \"%s\" SEEN: channel %d, RSSI %d dBm%s\n", WIFI_SSID, seenCh, seenRssi,
                          seenRssi < -80 ? "  (WEAK: < -80, move closer)" : "");
  else      Serial.printf("[wifi-diag] \"%s\" NOT SEEN (2.4 GHz off / hotspot asleep / name differs)\n", WIFI_SSID);

  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  uint32_t t0 = millis(), lastPrint = 0;
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < WIFI_DIAG_WAIT_MS) {
    if (millis() - lastPrint >= 2000) {
      lastPrint = millis();
      Serial.printf("[wifi-diag] t=%2lus status=%s last_reason=%u %s\n", (unsigned long)((millis() - t0) / 1000),
                    statusName(WiFi.status()), s_lastReason, reasonHint(s_lastReason));
    }
    delay(100);
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("[wifi-diag] CONNECTED ip=%s rssi=%d ch=%ld\n", WiFi.localIP().toString().c_str(),
                  WiFi.RSSI(), (long)WiFi.channel());
    return true;
  }
  Serial.printf("[wifi-diag] FAILED after %lus: status=%s last_reason=%u %s\n",
                (unsigned long)(WIFI_DIAG_WAIT_MS / 1000), statusName(WiFi.status()), s_lastReason,
                reasonHint(s_lastReason));
  return false;
}
