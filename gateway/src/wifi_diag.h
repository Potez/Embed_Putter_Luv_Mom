// wifi_diag.h — WIFI_DIAG 1: scan + verbose connect at boot (prints every SSID, status every 2 s).
#pragma once

// Sets STA mode, scans, then WiFi.begin() and waits up to WIFI_DIAG_WAIT_MS. Returns true if connected.
bool wifi_diag_connect();
