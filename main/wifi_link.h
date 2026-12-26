#pragma once

#include "esp_err.h"

// Phone link: Wi-Fi SoftAP (WIFI_AP_SSID, 192.168.4.1), HTTP server serving the
// embedded web app at GET /, and the pilot WebSocket at /ws.
//
// Only one WebSocket client is the pilot at a time. Its packets are validated
// and passed to flight_state as FLIGHT_SOURCE_PHONE; telemetry is pushed back
// every TELEMETRY_PERIOD_MS. This module never touches the motors.
esp_err_t wifi_link_start(void);
