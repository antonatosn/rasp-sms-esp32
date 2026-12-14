#pragma once

// ============================================================================
// LILYGO TTGO T-Call ESP32 SIM800L/C Configuration Defaults
// (All values can be changed at runtime via the On-Device Web UI and are
//  persisted in ESP32 NVS Flash without reflashing!)
// ============================================================================

// 1. Wi-Fi Credentials (if blank or unreachable, SoftAP "LILYGO-TCALL-<node_id>" starts at 192.168.4.1)
#define WIFI_SSID                ""
#define WIFI_PASSWORD            ""

// 2. Central FastAPI Server Endpoints (Supports ws://, wss://, http://, and https://)
#define SERVER_WS_URL            "wss://your-server.example.com/api/esp32/ws"
#define SERVER_HTTP_BASE         "https://your-server.example.com"
#define TLS_INSECURE_SKIP_VERIFY 1   // 1 = allow self-signed / any TLS cert, 0 = strict verify

// 3. Node Identity & Shared Secret
#define TCALL_NODE_ID            "tcall-1"
#define TCALL_API_KEY            ""
#define OTA_ADMIN_PASSWORD       ""  // Optional password for ArduinoOTA
#define WEB_ADMIN_PASSWORD       ""  // Optional HTTP Basic Auth password for LAN Web UI (username: admin; blank = open)

// 4. Optional SIM Card PIN (leave empty "" if SIM has no PIN)
#define SIM_PIN_CODE             ""

// 5. NTP Time Sync Configuration
#define NTP_SERVER_1             "pool.ntp.org"
#define NTP_SERVER_2             "time.cloudflare.com"
// POSIX TZ string (e.g. "UTC0" or "CET-1CEST,M3.5.0,M10.5.0/3")
#define NTP_TZ_STRING            "UTC0"

// 6. LILYGO T-Call Hardware Revision:
//    13 = T-Call v1.3 (IP5306 I2C Power Management IC)
//    14 = T-Call v1.4 (AXP192 I2C Power Management IC)
#define TCALL_BOARD_REV          13

// 7. Timing Intervals (ms)
#define HEARTBEAT_INTERVAL_MS    15000
#define SMS_POLL_INTERVAL_MS     8000
#define WS_RECONNECT_INTERVAL_MS 5000
