/**
 * LILYGO TTGO T-Call ESP32 (4MB Flash + SIM800L/SIM800C)
 * Remote SIM SMS Relay Firmware for rasp_sms
 *
 * Features:
 *  - Secure & Plain Transport:
 *      * Supports both ws:// and wss:// (TLS WebSocket via WiFiClientSecure)
 *      * Supports both http:// and https:// (TLS HTTP fallback & remote OTA pull)
 *  - Triple OTA Firmware Update Support:
 *      * 1. Web UI Direct .bin File Upload (/api/ota/upload) with live progress bar
 *      * 2. HTTP / HTTPS URL Pull OTA (/api/ota/pull & Server WS 'ota_update' command)
 *      * 3. ArduinoOTA (mDNS <node_id>.local:3232 for wireless IDE flashing)
 *  - NTP + Cellular Time Synchronization:
 *      * Dual NTP servers + POSIX Timezone persisted in NVS (configTzTime)
 *      * SIM800 NITZ Network Time (AT+CLTS=1 / AT+CCLK?) fallback
 *      * ISO-8601 UTC & Local timestamps attached to SMS & Heartbeat events
 *  - On-Device Web UI (Port 80 + SoftAP Rescue Portal 192.168.4.1):
 *      * Wi-Fi Scanner & Configuration, Server WS/WSS & HTTP/HTTPS URLs, NTP, OTA
 *      * Interactive SIM800 & Hardware Diagnostics (Full Suite, Raw AT, Test SMS, USSD)
 *  - 4-Layer Watchdog & Self-Healing System:
 *      * Layer 1: ESP32 Hardware Task Watchdog (esp_task_wdt, 30s panic reboot if MCU/TCP hangs)
 *      * Layer 2: SIM800 UART Liveness Watchdog (PWKEY pulse -> GPIO Power-Cycle -> ESP restart)
 *      * Layer 3: Cellular Registration Watchdog (AT+CFUN=1,1 / GPIO hard reset if stuck unregistered)
 *      * Layer 4: Wi-Fi & Server WebSocket Watchdog (ping/pong dead-socket detection + AP fallback)
 */

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include <WiFiUdp.h>
#include <HTTPClient.h>
#include <HTTPUpdate.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <Update.h>
#include <ArduinoOTA.h>
#include <Wire.h>
#include <ArduinoJson.h>
#include <time.h>
#include <sys/time.h>
#include <esp_sntp.h>
#include <esp_task_wdt.h>
#include <esp_system.h>
#include <esp_ota_ops.h>
#include <bootloader_random.h>
#include <nvs.h>
#include <memory>
#include <new>
#include <lwip/sockets.h>
#include <lwip/netdb.h>
#include <lwip/dns.h>
#include "mbedtls/base64.h"
#include "mbedtls/sha1.h"
#include "mbedtls/sha256.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/error.h"

#if defined(UPDATE_SIGN)
  #if !__has_include("ota_public_key.h")
    #error "UPDATE_SIGN is defined but ota_public_key.h is missing"
  #endif
  #include <SHA2Builder.h>
  #include "ota_public_key.h"
  #define SIGNED_OTA_ENABLED 1
#else
  #define SIGNED_OTA_ENABLED 0
#endif

#if __has_include("config.h")
  #include "config.h"
#else
  #include "config.example.h"
#endif
#include "pdu_core.h"

#ifndef WEB_ADMIN_PASSWORD
  #define WEB_ADMIN_PASSWORD ""
#endif

#if __has_include("version.h")
  #include "version.h"
#else
  #define FIRMWARE_VERSION   "0.0.0-local"
#endif
#ifndef FIRMWARE_VERSION_SEQ
  #define FIRMWARE_VERSION_SEQ 20915UL
#endif

// U6: Fixed-offset firmware version descriptor placed in .rodata_custom_desc (image offset 0x120)
// immediately after esp_app_desc_t. Authenticated by ECDSA-P256 verification on signed OTA builds.
extern const pdu_core::OtaVersionDesc g_otaVersionDesc
    __attribute__((section(".rodata_custom_desc"), used, aligned(4))) = {
  pdu_core::kOtaCustomDescMagic,
  (uint32_t)FIRMWARE_VERSION_SEQ,
  (uint32_t)FIRMWARE_VERSION_SEQ,
  FIRMWARE_VERSION
};

// ============================================================================
// Built-in Public Root CA Bundle (Let's Encrypt ISRG X1, X2 & Root YE, GTS R1, DigiCert G2)
// ============================================================================
static const char BUILTIN_ROOT_CA_BUNDLE[] PROGMEM = R"EOF(
-----BEGIN CERTIFICATE-----
MIIB2TCCAWCgAwIBAgIRAKQCa6LvbHwg1AR+XmWmk4AwCgYIKoZIzj0EAwMwLjEL
MAkGA1UEBhMCVVMxDTALBgNVBAoTBElTUkcxEDAOBgNVBAMTB1Jvb3QgWUUwHhcN
MjUwOTAzMDAwMDAwWhcNNDUwOTAyMjM1OTU5WjAuMQswCQYDVQQGEwJVUzENMAsG
A1UEChMESVNSRzEQMA4GA1UEAxMHUm9vdCBZRTB2MBAGByqGSM49AgEGBSuBBAAi
A2IABDwS/6vhrcVqcbBo+wgdI3fwn9x7DNJJOY/lTOti0vkwuRN87RhEhTH17E7X
yFjWsPYhIPt/wzOqxTd2b+4ZJNy9ID04YywF9U5zasDVyGSNErVNtz8uSGh5izW8
7j77GaNCMEAwDgYDVR0PAQH/BAQDAgEGMA8GA1UdEwEB/wQFMAMBAf8wHQYDVR0O
BBYEFKPIJlqOoUzQNWP8myPIOq5W809WMAoGCCqGSM49BAMDA2cAMGQCMHhMr8N9
LdL1VQKs9BdV81r76eXRB6mtjuNjzk6/lBsPNToWLTDzGYgtQKO1jl63uAIwGV7m
onyF377c+MM1oqVNs17sgu7F9YKZwgLmVbeOMDbKAXHtKMDLbiGllCcs8f47
-----END CERTIFICATE-----
-----BEGIN CERTIFICATE-----
MIIFazCCA1OgAwIBAgIRAIIQz7DSQONZRGPgu2OCiwAwDQYJKoZIhvcNAQELBQAw
TzELMAkGA1UEBhMCVVMxKTAnBgNVBAoTIEludGVybmV0IFNlY3VyaXR5IFJlc2Vh
cmNoIEdyb3VwMRUwEwYDVQQDEwxJU1JHIFJvb3QgWDEwHhcNMTUwNjA0MTEwNDM4
WhcNMzUwNjA0MTEwNDM4WjBPMQswCQYDVQQGEwJVUzEpMCcGA1UEChMgSW50ZXJu
ZXQgU2VjdXJpdHkgUmVzZWFyY2ggR3JvdXAxFTATBgNVBAMTDElTUkcgUm9vdCBY
MTCCAiIwDQYJKoZIhvcNAQEBBQADggIPADCCAgoCggIBAK3oJHP0FDfzm54rVygc
h77ct984kIxuPOZXoHj3dcKi/vVqbvYATyjb3miGbESTtrFj/RQSa78f0uoxmyF+
0TM8ukj13Xnfs7j/EvEhmkvBioZxaUpmZmyPfjxwv60pIgbz5MDmgK7iS4+3mX6U
A5/TR5d8mUgjU+g4rk8Kb4Mu0UlXjIB0ttov0DiNewNwIRt18jA8+o+u3dpjq+sW
T8KOEUt+zwvo/7V3LvSye0rgTBIlDHCNAymg4VMk7BPZ7hm/ELNKjD+Jo2FR3qyH
B5T0Y3HsLuJvW5iB4YlcNHlsdu87kGJ55tukmi8mxdAQ4Q7e2RCOFvu396j3x+UC
B5iPNgiV5+I3lg02dZ77DnKxHZu8A/lJBdiB3QW0KtZB6awBdpUKD9jf1b0SHzUv
KBds0pjBqAlkd25HN7rOrFleaJ1/ctaJxQZBKT5ZPt0m9STJEadao0xAH0ahmbWn
OlFuhjuefXKnEgV4We0+UXgVCwOPjdAvBbI+e0ocS3MFEvzG6uBQE3xDk3SzynTn
jh8BCNAw1FtxNrQHusEwMFxIt4I7mKZ9YIqioymCzLq9gwQbooMDQaHWBfEbwrbw
qHyGO0aoSCqI3Haadr8faqU9GY/rOPNk3sgrDQoo//fb4hVC1CLQJ13hef4Y53CI
rU7m2Ys6xt0nUW7/vGT1M0NPAgMBAAGjQjBAMA4GA1UdDwEB/wQEAwIBBjAPBgNV
HRMBAf8EBTADAQH/MB0GA1UdDgQWBBR5tFnme7bl5AFzgAiIyBpY9umbbjANBgkq
hkiG9w0BAQsFAAOCAgEAVR9YqbyyqFDQDLHYGmkgJykIrGF1XIpu+ILlaS/V9lZL
ubhzEFnTIZd+50xx+7LSYK05qAvqFyFWhfFQDlnrzuBZ6brJFe+GnY+EgPbk6ZGQ
3BebYhtF8GaV0nxvwuo77x/Py9auJ/GpsMiu/X1+mvoiBOv/2X/qkSsisRcOj/KK
NFtY2PwByVS5uCbMiogziUwthDyC3+6WVwW6LLv3xLfHTjuCvjHIInNzktHCgKQ5
ORAzI4JMPJ+GslWYHb4phowim57iaztXOoJwTdwJx4nLCgdNbOhdjsnvzqvHu7Ur
TkXWStAmzOVyyghqpZXjFaH3pO3JLF+l+/+sKAIuvtd7u+Nxe5AW0wdeRlN8NwdC
jNPElpzVmbUq4JUagEiuTDkHzsxHpFKVK7q4+63SM1N95R1NbdWhscdCb+ZAJzVc
oyi3B43njTOQ5yOf+1CceWxG1bQVs5ZufpsMljq4Ui0/1lvh+wjChP4kqKOJ2qxq
4RgqsahDYVvTH9w7jXbyLeiNdd8XM2w9U/t7y0Ff/9yi0GE44Za4rF2LN9d11TPA
mRGunUHBcnWEvgJBQl9nJEiU0Zsnvgc/ubhPgXRR4Xq37Z0j4r7g1SgEEzwxA57d
emyPxgcYxn/eR44/KJ4EBs+lVDR3veyJm+kXQ99b21/+jh5Xos1AnX5iItreGCc=
-----END CERTIFICATE-----
-----BEGIN CERTIFICATE-----
MIICGzCCAaGgAwIBAgIQQdKd0XLq7qeAwSxs6S+HUjAKBggqhkjOPQQDAzBPMQsw
CQYDVQQGEwJVUzEpMCcGA1UEChMgSW50ZXJuZXQgU2VjdXJpdHkgUmVzZWFyY2gg
R3JvdXAxFTATBgNVBAMTDElTUkcgUm9vdCBYMjAeFw0yMDA5MDQwMDAwMDBaFw00
MDA5MTcxNjAwMDBaME8xCzAJBgNVBAYTAlVTMSkwJwYDVQQKEyBJbnRlcm5ldCBT
ZWN1cml0eSBSZXNlYXJjaCBHcm91cDEVMBMGA1UEAxMMSVNSRyBSb290IFgyMHYw
EAYHKoZIzj0CAQYFK4EEACIDYgAEzZvVn4CDCuwJSvMWSj5cz3es3mcFDR0HttwW
+1qLFNvicWDEukWVEYmO6gbf9yoWHKS5xcUy4APgHoIYOIvXRdgKam7mAHf7AlF9
ItgKbppbd9/w+kHsOdx1ymgHDB/qo0IwQDAOBgNVHQ8BAf8EBAMCAQYwDwYDVR0T
AQH/BAUwAwEB/zAdBgNVHQ4EFgQUfEKWrt5LSDv6kviejM9ti6lyN5UwCgYIKoZI
zj0EAwMDaAAwZQIwe3lORlCEwkSHRhtFcP9Ymd70/aTSVaYgLXTWNLxBo1BfASdW
tL4ndQavEi51mI38AjEAi/V3bNTIZargCyzuFJ0nN6T5U6VR5CmD1/iQMVtCnwr1
/q4AaOeMSQ+2b1tbFfLn
-----END CERTIFICATE-----
-----BEGIN CERTIFICATE-----
MIIFVzCCAz+gAwIBAgINAgPlk28xsBNJiGuiFzANBgkqhkiG9w0BAQwFADBHMQsw
CQYDVQQGEwJVUzEiMCAGA1UEChMZR29vZ2xlIFRydXN0IFNlcnZpY2VzIExMQzEU
MBIGA1UEAxMLR1RTIFJvb3QgUjEwHhcNMTYwNjIyMDAwMDAwWhcNMzYwNjIyMDAw
MDAwWjBHMQswCQYDVQQGEwJVUzEiMCAGA1UEChMZR29vZ2xlIFRydXN0IFNlcnZp
Y2VzIExMQzEUMBIGA1UEAxMLR1RTIFJvb3QgUjEwggIiMA0GCSqGSIb3DQEBAQUA
A4ICDwAwggIKAoICAQC2EQKLHuOhd5s73L+UPreVp0A8of2C+X0yBoJx9vaMf/vo
27xqLpeXo4xL+Sv2sfnOhB2x+cWX3u+58qPpvBKJXqeqUqv4IyfLpLGcY9vXmX7w
Cl7raKb0xlpHDU0QM+NOsROjyBhsS+z8CZDfnWQpJSMHobTSPS5g4M/SCYe7zUjw
TcLCeoiKu7rPWRnWr4+wB7CeMfGCwcDfLqZtbBkOtdh+JhpFAz2weaSUKK0Pfybl
qAj+lug8aJRT7oM6iCsVlgmy4HqMLnXWnOunVmSPlk9orj2XwoSPwLxAwAtcvfaH
szVsrBhQf4TgTM2S0yDpM7xSma8ytSmzJSq0SPly4cpk9+aCEI3oncKKiPo4Zor8
Y/kB+Xj9e1x3+naH+uzfsQ55lVe0vSbv1gHR6xYKu44LtcXFilWr06zqkUspzBmk
MiVOKvFlRNACzqrOSbTqn3yDsEB750Orp2yjj32JgfpMpf/VjsPOS+C12LOORc92
wO1AK/1TD7Cn1TsNsYqiA94xrcx36m97PtbfkSIS5r762DL8EGMUUXLeXdYWk70p
aDPvOmbsB4om3xPXV2V4J95eSRQAogB/mqghtqmxlbCluQ0WEdrHbEg8QOB+DVrN
VjzRlwW5y0vtOUucxD/SVRNuJLDWcfr0wbrM7Rv1/oFB2ACYPTrIrnqYNxgFlQID
AQABo0IwQDAOBgNVHQ8BAf8EBAMCAYYwDwYDVR0TAQH/BAUwAwEB/zAdBgNVHQ4E
FgQU5K8rJnEaK0gnhS9SZizv8IkTcT4wDQYJKoZIhvcNAQEMBQADggIBAJ+qQibb
C5u+/x6Wki4+omVKapi6Ist9wTrYggoGxval3sBOh2Z5ofmmWJyq+bXmYOfg6LEe
QkEzCzc9zolwFcq1JKjPa7XSQCGYzyI0zzvFIoTgxQ6KfF2I5DUkzps+GlQebtuy
h6f88/qBVRRiClmpIgUxPoLW7ttXNLwzldMXG+gnoot7TiYaelpkttGsN/H9oPM4
7HLwEXWdyzRSjeZ2axfG34arJ45JK3VmgRAhpuo+9K4l/3wV3s6MJT/KYnAK9y8J
ZgfIPxz88NtFMN9iiMG1D53Dn0reWVlHxYciNuaCp+0KueIHoI17eko8cdLiA6Ef
MgfdG+RCzgwARWGAtQsgWSl4vflVy2PFPEz0tv/bal8xa5meLMFrUKTX5hgUvYU/
Z6tGn6D/Qqc6f1zLXbBwHSs09dR2CQzreExZBfMzQsNhFRAbd03OIozUhfJFfbdT
6u9AWpQKXCBfTkBdYiJ23//OYb2MI3jSNwLgjt7RETeJ9r/tSQdirpLsQBqvFAnZ
0E6yove+7u7Y/9waLd64NnHi/Hm3lCXRSHNboTXns5lndcEZOitHTtNCjv0xyBZm
2tIMPNuzjsmhDYAPexZ3FL//2wmUspO8IFgV6dtxQ/PeEMMA3KgqlbbC1j+Qa3bb
bP6MvPJwNQzcmRk13NfIRmPVNnGuV/u3gm3c
-----END CERTIFICATE-----
-----BEGIN CERTIFICATE-----
MIIDjjCCAnagAwIBAgIQAzrx5qcRqaC7KGSxHQn65TANBgkqhkiG9w0BAQsFADBh
MQswCQYDVQQGEwJVUzEVMBMGA1UEChMMRGlnaUNlcnQgSW5jMRkwFwYDVQQLExB3
d3cuZGlnaWNlcnQuY29tMSAwHgYDVQQDExdEaWdpQ2VydCBHbG9iYWwgUm9vdCBH
MjAeFw0xMzA4MDExMjAwMDBaFw0zODAxMTUxMjAwMDBaMGExCzAJBgNVBAYTAlVT
MRUwEwYDVQQKEwxEaWdpQ2VydCBJbmMxGTAXBgNVBAsTEHd3dy5kaWdpY2VydC5j
b20xIDAeBgNVBAMTF0RpZ2lDZXJ0IEdsb2JhbCBSb290IEcyMIIBIjANBgkqhkiG
9w0BAQEFAAOCAQ8AMIIBCgKCAQEAuzfNNNx7a8myaJCtSnX/RrohCgiN9RlUyfuI
2/Ou8jqJkTx65qsGGmvPrC3oXgkkRLpimn7Wo6h+4FR1IAWsULecYxpsMNzaHxmx
1x7e/dfgy5SDN67sH0NO3Xss0r0upS/kqbitOtSZpLYl6ZtrAGCSYP9PIUkY92eQ
q2EGnI/yuum06ZIya7XzV+hdG82MHauVBJVJ8zUtluNJbd134/tJS7SsVQepj5Wz
tCO7TG1F8PapspUwtP1MVYwnSlcUfIKdzXOS0xZKBgyMUNGPHgm+F6HmIcr9g+UQ
vIOlCsRnKPZzFBQ9RnbDhxSJITRNrw9FDKZJobq7nMWxM4MphQIDAQABo0IwQDAP
BgNVHRMBAf8EBTADAQH/MA4GA1UdDwEB/wQEAwIBhjAdBgNVHQ4EFgQUTiJUIBiV
5uNu5g/6+rkS7QYXjzkwDQYJKoZIhvcNAQELBQADggEBAGBnKJRvDkhj6zHd6mcY
1Yl9PMWLSn/pvtsrF9+wX3N3KjITOYFnQoQj8kVnNeyIv/iPsGEMNKSuIEyExtv4
NeF22d+mQrvHRAiGfzZ0JFrabA0UWTW98kndth/Jsw1HKj2ZL7tcu7XUIOGZX1NG
Fdtom/DzMNU+MeKNhJ7jitralj41E6Vf8PlwUHBHQRFXGU7Aj64GxJUTFy8bJZ91
8rGOmaFvE7FBcf6IKshPECBV1/MUReXgRPTqh5Uykw7+U0b6LJ3/iyK5S9kJRaTe
pLiaWN0bfVKfjllDiIGknibVb63dDcY3fe0Dkhvld1927jyNxF1WW6LZZm6zNTfl
MrY=
-----END CERTIFICATE-----
)EOF";

// ============================================================================
// LILYGO T-Call v1.3 / v1.4 Hardware Pin Definitions
// ============================================================================
#define MODEM_RST            5
#define MODEM_PWKEY          4
#define MODEM_POWER_ON       23
#define MODEM_TX             27
#define MODEM_RX             26
#define I2C_SDA              21
#define I2C_SCL              22
#define LED_GPIO             13
#define BAT_ADC_PIN          35

#define IP5306_ADDR          0x75
#define IP5306_REG_SYS_CTL0  0x00
#define IP5306_REG_SYS_CTL1  0x01
#define IP5306_REG_SYS_CTL2  0x02
#define IP5306_REG_CHG_CTL0  0x20
#define IP5306_REG_CHG_CTL2  0x22
#define IP5306_REG_READ0     0x70
#define IP5306_REG_READ1     0x71
#define IP5306_REG_READ2     0x72
#define IP5306_REG_READ4     0x78
#define AXP192_ADDR          0x34

#define PMU_POLL_INTERVAL_MS 2000UL

#define SerialAT             Serial1

// Watchdog thresholds
#define HW_WDT_TIMEOUT_MS         30000UL
#define AT_FAIL_PWKEY_THRESHOLD   3
#define AT_FAIL_HARDRESET_THRESH  5
#define MAX_HARDRESETS_BEFORE_MCU 3
#define CELL_UNREG_RESET_MS       180000UL  // 3 min unregistered -> radio reset
#define WS_STALE_TIMEOUT_MS       65000UL   // 65s without server frame -> reconnect
#define NTP_RESYNC_INTERVAL_MS    3600000UL // Re-check NTP every 1h
#define RESCUE_AP_IDLE_OFF_MS     60000UL   // Turn off Rescue SoftAP 60s after STA connects (if 0 AP clients)
#define RESCUE_AP_RESTORE_MS      180000UL  // Re-enable Rescue SoftAP if STA disconnected >3m (survives 80-120s router reboots in pure STA)
#define WIFI_RETRY_INTERVAL_MS    20000UL   // Escalating STA reconnect interval while offline
#define WIFI_AP_PAUSE_SCAN_MS     15000UL   // Pause SoftAP briefly during full-channel STA scan
#define WIFI_OFFLINE_REBOOT_MS    300000UL  // 5 min without Wi-Fi (0 AP clients) -> clean reboot
#define SERVER_OFFLINE_REBOOT_MS  600000UL  // 10 min without WS/HTTP contact (0 AP clients) -> clean reboot
#define WS_BACKOFF_MAX_MS         60000UL   // Max WebSocket reconnect backoff (60s + jitter)

// ============================================================================
// Runtime Configuration (Persisted in NVS Preferences)
// ============================================================================
struct RuntimeConfig {
  String wifiSsid;
  String wifiPass;
  String staticIp;
  String gateway;
  String subnet;
  String dns1;
  String dns2;
  String serverWsUrl;
  String serverHttpBase;
  String nodeId;
  String apiKey;
  String otaPass;
  String webPass;
  String apPass;
  String simPin;
  String ntpServer1;
  String ntpServer2;
  String ntpTz;
  String customCaPem;
  bool   tlsInsecure;
  bool   enableIpv6;
  int    boardRev;
  String pmuMode;
};

static Preferences      g_prefs;
static RuntimeConfig    g_cfg;
static String           g_activeCaPemBundle;
static WebServer        g_webServer(80);
static DNSServer        g_dnsServer;
static bool             g_apActive = false;
static bool             g_arduinoOtaActive = false;
static bool             g_otaInProgress = false;
static bool             g_otaUploadAuthed = false;
static String           g_otaUploadError = "";
static bool             g_otaPendingVerify = false;
static bool             g_otaRollbackPossible = false;
static bool             g_autoRollbackAttempted = false;
static bool             g_serverConfirmedOnce = false;
static bool             g_smsPollCompletedOnce = false;
static bool             g_cmglSucceededOnce = false;
static unsigned long    g_lastCmglFailLogMs = 0;
static unsigned long    g_firstLoopMs = 0;
static unsigned long    g_modemRollbackClockStartMs = 0;
static bool             g_preOtaRecordPresent = false;
static bool             g_preOtaHadWifi = false;
static bool             g_preOtaHadModemSim = false;
static uint32_t         g_preOtaFromSeq = 0;
static uint32_t         g_otaUploadIncSeq = 0;
static void             confirmRunningOtaValid(const char* reason);
static void             initArduinoOTA();
static uint8_t          g_otaUploadHdrBuf[pdu_core::kOtaHeaderCheckBytes];
static size_t           g_otaUploadHdrLen = 0;
static bool             g_otaUploadHdrChecked = false;
static bool             g_otaUploadAllowDowngrade = false;

// ============================================================================
// Circular Debug & Connection Event Log Ring Buffer (P6: fixed arrays, zero heap allocs)
// ============================================================================
#define LOG_RING_SIZE   60
struct DebugLogEntry {
  uint32_t seq;
  char     timeStr[20];
  char     tag[12];
  char     msg[192];
};
static DebugLogEntry    g_logRing[LOG_RING_SIZE];
static int              g_logHead = 0;
static int              g_logCount = 0;
static uint32_t         g_logSeq = 0;
static String           g_lastWsError = "None";

// M10: Change flags returned by unified applyConfigJson() (defined before first function for arduino-builder)
struct ConfigChangeFlags {
  bool wifiChanged   = false;
  bool wsChanged     = false;
  bool ntpChanged    = false;
  bool dnsChanged    = false;
  bool otaChanged    = false;
  bool apPassRotated = false;
  bool simPinChanged = false;
  bool pmuChanged    = false;
};

// R1: Per-slot SMS rejection state tied to PDU hash with hourly retry (compact 12 B/slot)
struct SlotReject {
  uint32_t pduHash      = 0;
  uint32_t lastRejectMs = 0;
  int16_t  lastHttpCode = 0;
  uint8_t  count        = 0;
};

// R9: Cached compact cmd_result replies so retried duplicate cmd_ids get a response
struct CachedCmdResult {
  String cmdId;
  String json;
};

// R11: Metadata from sendSmsPdu() for server cmd_result telemetry
struct SmsSendMeta {
  size_t plannedParts = 0;
  bool   useGsm7      = false;
};

// ============================================================================
// Modem & Watchdog Telemetry State
// ============================================================================
struct ModemTelemetry {
  bool   modemReady     = false;
  String cpinStatus     = "UNKNOWN";
  String imsi           = "";
  String imei           = "";
  String iccid          = "";
  String carrier        = "";
  String cregRaw        = "";
  String modemClock     = "";
  bool   cellRegistered = false;
  int    csq            = 99;
  int    dbm            = -113;
  int    simUsed        = 0;
  int    simTotal       = 0;
  int    batteryMv      = 0;
  int    batteryPct     = 0;
  bool   charging       = false;
  bool   usbPower       = true;
  bool   batteryFull    = false;
  bool   batteryPresent = false;
  int    vbusMv         = 0;
  int    batteryMa      = 0;
  int    simVbatMv      = 0;
  int    adcBatMv       = 0;
  bool   adcBatValid    = false;
  String i2cFound       = "";
  String powerSource    = "Unknown";
  String pmuType        = "unknown";
  bool   pmuI2cOk       = false;
  int    detectedRev    = 0;
  uint8_t ip5306Ctl0    = 0;
  uint8_t ip5306Ctl1    = 0;
  uint8_t ip5306Read0   = 0;
  uint8_t ip5306Read1   = 0;
  uint8_t ip5306Read4   = 0;
};

static ModemTelemetry   g_state;
static WiFiClient       g_wsPlainClient;
static WiFiClientSecure g_wsSecureClient;
static Client*          g_wsStream               = nullptr;
static bool             g_wsIsSecure             = false;
static bool             g_wsConnected            = false;
static String           g_wsRemoteIp             = "";
static bool             g_gotGlobalIpv6Logged    = false;

static unsigned long    g_lastWsAttemptMs        = 0;
static uint32_t         g_wsBackoffMs            = WS_RECONNECT_INTERVAL_MS;
static unsigned long    g_lastServerContactMs    = 0;
static unsigned long    g_lastHeartbeatMs        = 0;
static unsigned long    g_lastSmsPollMs          = 0;
static unsigned long    g_lastPmuPollMs          = 0;
static unsigned long    g_lastPmuReprobeMs       = 0;
static unsigned long    g_lastIp5306VinProbeMs   = 0;
static unsigned long    g_lastIp5306NoBatReprobeMs = 0;
static unsigned long    g_lastIp5306Cap80ToggleMs  = 0;
static unsigned long    g_lastIp5306OcvCheckMs     = 0;
static bool             g_ip5306NoBatteryDetected= false;
static bool             g_ip5306ChargerDesired   = true;
static bool             g_ip5306WantBoostAfterVin= true;
static bool             g_ip5306ChgRegsModified  = false;
static bool             g_ip5306ChgLoweredUnknownOrig = false;
static bool             g_ip5306PmuNvsLoaded     = false;
static bool             g_ip5306AdcSeen          = false;
static uint8_t          g_ip5306OrigChg0         = 0;
static uint8_t          g_ip5306OrigChg2         = 0;
static bool             g_ip5306ProbeDone        = false;
static int              g_ip5306ProbeOnMv        = 0;
static int              g_ip5306ProbeOffMv       = 0;
static uint8_t          g_ip5306ProbeR4          = 0;
static bool             g_prevPowerStateInit     = false;
static bool             g_prevUsbPower           = true;
static bool             g_prevCharging           = false;
static uint8_t          g_adcUsbLowStreak        = 0;
static uint8_t          g_adcUsbHighStreak       = 0;
static unsigned long    g_lastWsRxMs             = 0;
static unsigned long    g_lastWsPingMs           = 0;
static unsigned long    g_ipv6CooldownUntilMs    = 0;
static unsigned long    g_lastSoftWifiRefreshMs  = 0;
static unsigned long    g_lastWifiRetryMs        = 0;
static uint32_t         g_wifiRetryCount         = 0;
static unsigned long    g_apPausedUntilMs        = 0;
static unsigned long    g_wifiStaConnectedMs     = 0;
static unsigned long    g_wifiStaDisconnectedMs  = 0;
static bool             g_pendingWifiReconnect   = false;
static unsigned long    g_pendingWifiReconnectAt = 0;
static unsigned long    g_lastNtpSyncMs          = 0;
static bool             g_ntpSynced              = false;
static volatile bool    g_sntpSyncEvent          = false;
static bool             g_sntpConfigured         = false;
static bool             g_simSmsConfigured       = false;
static String           g_cachedHostSuffix       = "";
static uint8_t          g_multipartRef           = 1;
static String           g_pendingSmsAckId        = "";
static bool             g_pendingSmsAcked        = false;
static bool             g_pendingSmsAckOk        = false;
static bool             g_pollingSms             = false;
static uint32_t         g_smsPollBackoffMs       = SMS_POLL_INTERVAL_MS;
static unsigned long    g_httpsCircuitOpenUntilMs= 0;
static int              g_httpsConsecFailures    = 0;
static uint32_t         g_undecodableSmsCount    = 0;

// N1 & R1: Per-slot SMS rejection state (tied to PDU hash, hourly retry, cleared on config/WS reconnect)
#define SMS_SLOT_TRACK_MAX  64
#define SMS_REJECT_QUARANTINE_THRESH 3
#define SMS_QUARANTINE_RETRY_MS 3600000UL
static SlotReject       g_slotRejects[SMS_SLOT_TRACK_MAX];
static String           g_lastSmsConfigError     = "";
static int              g_lastSmsHttpCode        = 0;

// P3 / Section 6: Random per-boot ID returned by /api/logs so hidden tabs reset cleanly across reboots
static uint32_t         g_bootId                 = 1;

// N3: RTC-persisted offline reboot backoff counter (survives ESP.restart())
static const uint32_t   RTC_OFFLINE_MAGIC        = 0x0FF1A9E5u;
RTC_NOINIT_ATTR static uint32_t s_rtcOfflineMagic;
RTC_NOINIT_ATTR static uint32_t s_rtcOfflineReboots;
static unsigned long    g_lastWebUiRequestMs     = 0;

// M4, N14 & R9: Defer non-ACK/ping WS commands while an SMS batch is active + dedup & reply cache
static bool             g_deferCommands          = false;
static String           g_deferredCmds[4];
static String           g_deferredCmdIds[4];
static int              g_deferredCmdCount       = 0;
#define RECENT_CMD_ID_RING 16
static String           g_recentCmdIds[RECENT_CMD_ID_RING];
static int              g_recentCmdHead          = 0;
#define CACHED_CMD_RESULT_RING 8
static CachedCmdResult  g_cachedCmdResults[CACHED_CMD_RESULT_RING];
static uint8_t          g_cachedCmdResultPos     = 0;

// M7: WebSocket fragmented-message reassembly state (capped at 8 KB)
#define WS_MAX_MESSAGE_BYTES 8192U
static String           g_wsFragBuf              = "";
static uint8_t          g_wsFragOpcode           = 0;
static bool             g_wsFragActive           = false;

// M1 & N7: Line-based URC queue + timeout resynchronization
#define URC_QUEUE_SIZE  16
static String           g_urcQueue[URC_QUEUE_SIZE];
static int              g_urcHead                = 0;
static int              g_urcCount               = 0;
static String           g_urcPartialLine         = "";
static bool             g_atDesynced             = false;
static bool             g_modemRestartPending    = false;
static unsigned long    g_lastModemInitDoneMs    = 0;
static bool             g_newSmsUrcPending       = false;
static bool             g_cpinChangedAlert       = false;
static String           g_lastReportedCpin       = "";

// N11 & R7: Per-kind rate-limiting for SIM800 power/voltage URCs (never suppresses POWER DOWN)
static unsigned long    g_lastPowerUrcByKindMs[3]     = {0, 0, 0}; // 0=UNDER, 1=OVER, 2=OTHER
static uint32_t         g_suppressedPowerUrcsByKind[3]= {0, 0, 0};
static String           g_lastPowerUrcByKindLine[3];
static String           g_lastPowerUrcLine            = "";

// H3, N5, N17: SIM-not-READY watchdog, deterministic PWRKEY polarity, cellular backoff
static unsigned long    g_simNotReadySinceMs     = 0;
static uint32_t         g_simResetBackoffMs      = 180000UL;
static uint32_t         g_cellResetBackoffMs     = CELL_UNREG_RESET_MS;
static bool             g_pinTriedThisEpisode    = false;
static bool             g_pwkeyInverted          = true;   // T-Call v1.3/v1.4 NPN inverter: LOW->HIGH->LOW

// Watchdog counters & timestamps
static int              g_atFailStreak           = 0;
static int              g_consecutiveHardResets  = 0;
static uint32_t         g_totalHardResets        = 0;
static uint32_t         g_totalCellResets        = 0;

// Physical board identification / Locate LED beacon (GPIO 13 + AXP192 CHGLED on v1.4)
static bool             g_locateActive           = false;
static unsigned long    g_locateUntilMs          = 0;
static unsigned long    g_locateLastToggleMs     = 0;
static bool             g_locateLedState         = false;
static const unsigned long LOCATE_BLINK_STEP_MS  = 120UL;
static const uint32_t   LOCATE_DEFAULT_SEC       = 20;
static const uint32_t   LOCATE_MAX_SEC           = 120;

// v2.9.11: Timed SIM800 cool-down / RF-off pause (suspends watchdogs & auto-resumes via PWRKEY)
static bool             g_modemCooldownActive    = false;
static unsigned long    g_modemCooldownUntilMs   = 0;
static const uint32_t   MODEM_COOLDOWN_DEFAULT_SEC = 300;
static const uint32_t   MODEM_COOLDOWN_MAX_SEC     = 1800;

static unsigned long    g_lastModemOkMs          = 0;
static unsigned long    g_lastCellRegMs          = 0;
static String           g_lastWatchdogEvent      = "None (Healthy)";
static String           g_bootResetReason        = "Unknown";

// Phase 0 performance & boot milestone telemetry
static uint32_t         g_bootHttpReadyMs        = 0;
static uint32_t         g_bootNtpSyncMs          = 0;
static uint32_t         g_bootWsReadyMs          = 0;
static uint32_t         g_lastWsConnectMs        = 0;
static uint32_t         g_lastWsDnsMs            = 0;
static uint32_t         g_wsConnectCount         = 0;
static uint32_t         g_lastHeartbeatDurMs     = 0;
static uint32_t         g_loopMaxMs              = 0;
static uint32_t         g_lastLoopMs             = 0;

// Forward declarations
void initSim800Modem();
void hardResetSim800(const String& reason);
void pulseSim800Pwkey();
static uint32_t getModemCooldownRemainingSec();
static String startModemCooldown(uint32_t durationSec, const char* source);
static String resumeModemFromCooldown(const char* source);
static void ensureCopsAutoModeIfStuck(const char* context);
void pulseSim800PwkeyPolarity(bool inverted);
void refreshModemTelemetry(bool full = true);
void pollSimSmsMessages();
bool sendSmsPdu(const String& recipient, const String& text, String& outError,
                JsonArray* outTpmrs = nullptr, SmsSendMeta* outMeta = nullptr);
void configureNtpTime(bool waitForSync = false);
bool performHttpUrlOta(const String& binUrl, String& outError, const String& expectedSha256 = "", bool allowDowngrade = false);
static bool isSystemTimeValid();
static void logEvent(const char* tag, const char* fmt, ...);
static void reportModemEventToServer(const String& eventName, const String& detail);
static void handleServerMessage(const String& payload);
static void replayDeferredServerCommands();
static void wsPollIncoming();

static void clearSmsRejectState() {
  for (int i = 0; i < SMS_SLOT_TRACK_MAX; i++) {
    g_slotRejects[i] = SlotReject{};
  }
  g_lastSmsConfigError = "";
  g_lastSmsHttpCode = 0;
}

static uint32_t countQuarantinedSms() {
  uint32_t n = 0;
  for (int i = 0; i < SMS_SLOT_TRACK_MAX; i++) {
    if (g_slotRejects[i].count >= SMS_REJECT_QUARANTINE_THRESH) n++;
  }
  return n;
}

static void initRtcOfflineBackoff() {
  if (s_rtcOfflineMagic != RTC_OFFLINE_MAGIC) {
    s_rtcOfflineMagic = RTC_OFFLINE_MAGIC;
    s_rtcOfflineReboots = 0;
  }
}

static uint32_t offlineRebootDelayMs(uint32_t baseMs) {
  initRtcOfflineBackoff();
  static const uint8_t kFactor[] = {1, 3, 6, 12}; // e.g. Wi-Fi: 5, 15, 30, 60m; Server: 10, 30, 60, 120m
  uint32_t idx = (s_rtcOfflineReboots < 3u) ? s_rtcOfflineReboots : 3u;
  return baseMs * (uint32_t)kFactor[idx];
}

static String sha256HexStr(const String& input) {
  unsigned char h[32];
  mbedtls_sha256((const unsigned char*)input.c_str(), input.length(), h, 0);
  char out[65];
  for (int i = 0; i < 32; i++) snprintf(out + i * 2, 3, "%02x", h[i]);
  return String(out);
}

// ============================================================================
// Circular Event Logger Implementation (P6: zero dynamic heap allocations)
// ============================================================================
static void getShortLogTimestamp(char* out, size_t outSize) {
  if (isSystemTimeValid()) {
    time_t now = time(nullptr);
    struct tm tmLocal;
    localtime_r(&now, &tmLocal);
    strftime(out, outSize, "%H:%M:%S", &tmLocal);
    return;
  }
  snprintf(out, outSize, "+%lus", millis() / 1000UL);
}

static void logEvent(const char* tag, const char* fmt, ...) {
  char buf[192];
  va_list args;
  va_start(args, fmt);
  vsnprintf(buf, sizeof(buf), fmt, args);
  va_end(args);

  Serial.printf("[%s] %s\n", tag, buf);

  int idx = g_logHead;
  g_logHead = (g_logHead + 1) % LOG_RING_SIZE;
  if (g_logCount < LOG_RING_SIZE) g_logCount++;

  g_logRing[idx].seq = ++g_logSeq;
  getShortLogTimestamp(g_logRing[idx].timeStr, sizeof(g_logRing[idx].timeStr));
  strlcpy(g_logRing[idx].tag, tag ? tag : "LOG", sizeof(g_logRing[idx].tag));
  strlcpy(g_logRing[idx].msg, buf, sizeof(g_logRing[idx].msg));
}

// P4: Zero-copy built-in CA bundle from flash unless a custom CA is configured
static void rebuildActiveCaBundle() {
  if (g_cfg.customCaPem.length() > 32 && g_cfg.customCaPem.indexOf("BEGIN CERTIFICATE") >= 0) {
    g_activeCaPemBundle = String(FPSTR(BUILTIN_ROOT_CA_BUNDLE));
    g_activeCaPemBundle += "\n";
    g_activeCaPemBundle += g_cfg.customCaPem;
    g_activeCaPemBundle += "\n";
  } else {
    g_activeCaPemBundle = String(); // Free heap; use BUILTIN_ROOT_CA_BUNDLE directly from flash
  }
}

static const char* getActiveCaBundlePtr() {
  return g_activeCaPemBundle.length() > 0 ? g_activeCaPemBundle.c_str() : BUILTIN_ROOT_CA_BUNDLE;
}

static size_t getActiveCaBundleLen() {
  return g_activeCaPemBundle.length() > 0 ? g_activeCaPemBundle.length() : (sizeof(BUILTIN_ROOT_CA_BUNDLE) - 1);
}

static void configureTlsClient(WiFiClientSecure& client) {
  if (g_cfg.tlsInsecure) {
    client.setInsecure();
  } else {
    client.setCACert(getActiveCaBundlePtr());
  }
}

// ============================================================================
// Hardware Watchdog Helper
// ============================================================================
static void initHardwareWatchdog() {
  esp_reset_reason_t reason = esp_reset_reason();
  switch (reason) {
    case ESP_RST_POWERON:  g_bootResetReason = "Power-On Reset"; break;
    case ESP_RST_SW:       g_bootResetReason = "Software Restart / OTA"; break;
    case ESP_RST_PANIC:    g_bootResetReason = "Exception / Panic"; break;
    case ESP_RST_INT_WDT:  g_bootResetReason = "Interrupt Watchdog"; break;
    case ESP_RST_TASK_WDT: g_bootResetReason = "Task Watchdog Timeout"; break;
    case ESP_RST_WDT:      g_bootResetReason = "Other Watchdog"; break;
    case ESP_RST_BROWNOUT: g_bootResetReason = "Brownout Reset (Check 5V/2A Power)"; break;
    default:               g_bootResetReason = "Reset Code " + String((int)reason); break;
  }

  esp_task_wdt_config_t twdt_config = {
    .timeout_ms = HW_WDT_TIMEOUT_MS,
    .idle_core_mask = (1 << portNUM_PROCESSORS) - 1,
    .trigger_panic = true,
  };
  if (esp_task_wdt_reconfigure(&twdt_config) != ESP_OK) {
    esp_task_wdt_init(&twdt_config);
  }
  esp_task_wdt_add(NULL);
  logEvent("BOOT", "FW %s booted (%s)", FIRMWARE_VERSION, g_bootResetReason.c_str());
}

static inline void feedWatchdog() {
  esp_task_wdt_reset();
  yield();
}

// ============================================================================
// NVS Configuration Load / Save
// ============================================================================
static String generateRandomApPass(bool enableBootloaderEntropy = false) {
  // 12-char unambiguous alphanumeric WPA2-PSK passphrase (~70 bits entropy).
  // N8: When called at first boot before Wi-Fi starts, enable hardware SAR-ADC entropy.
  static const char kAlphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz23456789";
  constexpr size_t kAlphaLen = sizeof(kAlphabet) - 1;
  if (enableBootloaderEntropy) {
    bootloader_random_enable();
  }
  String out;
  out.reserve(12);
  for (int i = 0; i < 12; i++) {
    out += kAlphabet[esp_random() % kAlphaLen];
  }
  if (enableBootloaderEntropy) {
    bootloader_random_disable();
  }
  return out;
}

static void loadRuntimeConfig() {
  g_prefs.begin("tcall_cfg", true);
  bool hasStoredNodeId = g_prefs.isKey("node_id");
  bool bootedBefore    = g_prefs.isKey("ap_pass"); // R3: present on every device that ever ran 2.8.0+
  bool hasStoredNtp2   = g_prefs.isKey("ntp_2");
  g_cfg.wifiSsid       = g_prefs.getString("wifi_ssid", WIFI_SSID);
  g_cfg.wifiPass       = g_prefs.getString("wifi_pass", WIFI_PASSWORD);
  g_cfg.staticIp       = g_prefs.getString("static_ip", "");
  g_cfg.gateway        = g_prefs.getString("gateway",   "");
  g_cfg.subnet         = g_prefs.getString("subnet",    "");
  g_cfg.dns1           = g_prefs.getString("dns1",      "");
  g_cfg.dns2           = g_prefs.getString("dns2",      "");
  g_cfg.serverWsUrl    = g_prefs.getString("ws_url",    SERVER_WS_URL);
  g_cfg.serverHttpBase = g_prefs.getString("http_base", SERVER_HTTP_BASE);
  g_cfg.nodeId         = g_prefs.getString("node_id",   TCALL_NODE_ID);
  g_cfg.apiKey         = g_prefs.getString("api_key",   TCALL_API_KEY);
  g_cfg.otaPass        = g_prefs.getString("ota_pass",  OTA_ADMIN_PASSWORD);
  g_cfg.webPass        = g_prefs.getString("web_pass",  WEB_ADMIN_PASSWORD);
  g_cfg.apPass         = g_prefs.getString("ap_pass",   "");
  g_cfg.simPin         = g_prefs.getString("sim_pin",   SIM_PIN_CODE);
  g_cfg.ntpServer1     = g_prefs.getString("ntp_1",     NTP_SERVER_1);
  g_cfg.ntpServer2     = g_prefs.getString("ntp_2",     NTP_SERVER_2);
  g_cfg.ntpTz          = g_prefs.getString("ntp_tz",    NTP_TZ_STRING);
  g_cfg.tlsInsecure    = g_prefs.getBool("tls_insec",   TLS_INSECURE_SKIP_VERIFY != 0);
  g_cfg.enableIpv6     = g_prefs.getBool("ipv6_en",     true);
  g_cfg.boardRev       = g_prefs.getInt("board_rev",    TCALL_BOARD_REV);
  g_cfg.pmuMode        = g_prefs.getString("pmu_mode",  "auto");
  g_cachedHostSuffix   = g_prefs.getString("host_sfx",  "");
  g_prefs.end();

  // L10: Load custom CA from NVS blob (supports multi-cert PEM > 4000 B), falling back to legacy ca_pem string
  g_prefs.begin("tcall_ca", true);
  size_t blobLen = g_prefs.getBytesLength("ca_blob");
  if (blobLen > 0 && blobLen <= 16384) {
    std::string tmp(blobLen, '\0');
    size_t got = g_prefs.getBytes("ca_blob", &tmp[0], blobLen);
    g_cfg.customCaPem = (got > 0) ? String(tmp.c_str()) : "";
  } else {
    g_cfg.customCaPem = g_prefs.getString("ca_pem", "");
  }
  g_prefs.end();

  if (g_cfg.wifiSsid == "YOUR_WIFI_SSID") g_cfg.wifiSsid = "";
  // I6 & R3: Derive a unique MAC-based ID ("tcall-xxxxxx") ONLY on fresh devices that have never booted
  // 2.8.0+ before, and persist the active node_id to NVS so future OTAs can never silently rename a node.
  if (!hasStoredNodeId && !bootedBefore && (g_cfg.nodeId.isEmpty() || g_cfg.nodeId == "tcall-1")) {
    uint64_t efuseMac = ESP.getEfuseMac();
    char macId[20];
    snprintf(macId, sizeof(macId), "tcall-%02x%02x%02x",
             (unsigned)((efuseMac >> 24) & 0xFF),
             (unsigned)((efuseMac >> 32) & 0xFF),
             (unsigned)((efuseMac >> 40) & 0xFF));
    g_cfg.nodeId = String(macId);
  }
  if (g_cfg.nodeId.isEmpty() || !pdu_core::isValidNodeId(std::string(g_cfg.nodeId.c_str(), g_cfg.nodeId.length()))) {
    g_cfg.nodeId = "tcall-1";
  }
  if (!hasStoredNodeId) {
    g_prefs.begin("tcall_cfg", false);
    g_prefs.putString("node_id", g_cfg.nodeId);
    g_prefs.end();
  }
  if (g_cfg.boardRev != 13 && g_cfg.boardRev != 14) g_cfg.boardRev = 13;
  if (!pdu_core::isValidPmuMode(std::string(g_cfg.pmuMode.c_str(), g_cfg.pmuMode.length()))) {
    g_cfg.pmuMode = "auto";
  }
  // N5: Deterministic PWRKEY polarity (both T-Call v1.3 & v1.4 use an NPN inverter on GPIO4)
  g_pwkeyInverted = true;
  if (g_cfg.ntpServer1.isEmpty())                    g_cfg.ntpServer1 = "pool.ntp.org";
  if (!hasStoredNtp2 && g_cfg.ntpServer2.isEmpty())  g_cfg.ntpServer2 = "time.cloudflare.com";
  if (g_cfg.ntpTz.isEmpty())                         g_cfg.ntpTz = "UTC0";

  if (g_cfg.apPass.length() < 8) {
    g_cfg.apPass = generateRandomApPass(true);
    g_prefs.begin("tcall_cfg", false);
    g_prefs.putString("ap_pass", g_cfg.apPass);
    g_prefs.end();
  }

  rebuildActiveCaBundle();
}

static size_t estimateCfgWriteEntries(const RuntimeConfig& cfg, const RuntimeConfig& prev) {
  size_t need = 0;
  auto addStr = [&](const String& nextVal, const String& prevVal) {
    if (nextVal != prevVal) need += pdu_core::estimateNvsStringEntries(nextVal.length());
  };
  addStr(cfg.wifiSsid,       prev.wifiSsid);
  addStr(cfg.wifiPass,       prev.wifiPass);
  addStr(cfg.staticIp,       prev.staticIp);
  addStr(cfg.gateway,        prev.gateway);
  addStr(cfg.subnet,         prev.subnet);
  addStr(cfg.dns1,           prev.dns1);
  addStr(cfg.dns2,           prev.dns2);
  addStr(cfg.serverWsUrl,    prev.serverWsUrl);
  addStr(cfg.serverHttpBase, prev.serverHttpBase);
  addStr(cfg.nodeId,         prev.nodeId);
  addStr(cfg.apiKey,         prev.apiKey);
  addStr(cfg.otaPass,        prev.otaPass);
  addStr(cfg.webPass,        prev.webPass);
  addStr(cfg.apPass,         prev.apPass);
  addStr(cfg.simPin,         prev.simPin);
  addStr(cfg.ntpServer1,     prev.ntpServer1);
  addStr(cfg.ntpServer2,     prev.ntpServer2);
  addStr(cfg.ntpTz,          prev.ntpTz);
  addStr(cfg.pmuMode,        prev.pmuMode);
  if (cfg.tlsInsecure != prev.tlsInsecure) need += 1U;
  if (cfg.enableIpv6  != prev.enableIpv6)  need += 1U;
  if (cfg.boardRev    != prev.boardRev)    need += 1U;
  return need + 24U; // Headroom for metadata and first-time keys on fresh NVS
}

static bool writeTcallCfgToNvs(const RuntimeConfig& cfg, const char** outFailedKey, esp_err_t* outNvsErr) {
  nvs_handle_t cfgHandle = 0;
  esp_err_t nvsErr = nvs_open("tcall_cfg", NVS_READWRITE, &cfgHandle);
  if (nvsErr != ESP_OK) {
    if (outFailedKey) *outFailedKey = "open";
    if (outNvsErr) *outNvsErr = nvsErr;
    return false;
  }

  const char* failedKey = nullptr;
  auto setStr = [&](const char* k, const String& v) -> bool {
    if (nvsErr != ESP_OK) return false;
    nvsErr = nvs_set_str(cfgHandle, k, v.c_str());
    if (nvsErr != ESP_OK) { failedKey = k; return false; }
    return true;
  };
  auto setU8 = [&](const char* k, bool v) -> bool {
    if (nvsErr != ESP_OK) return false;
    nvsErr = nvs_set_u8(cfgHandle, k, v ? 1 : 0);
    if (nvsErr != ESP_OK) { failedKey = k; return false; }
    return true;
  };
  auto setI32 = [&](const char* k, int32_t v) -> bool {
    if (nvsErr != ESP_OK) return false;
    nvsErr = nvs_set_i32(cfgHandle, k, v);
    if (nvsErr != ESP_OK) { failedKey = k; return false; }
    return true;
  };

  setStr("wifi_ssid", cfg.wifiSsid);
  setStr("wifi_pass", cfg.wifiPass);
  setStr("static_ip", cfg.staticIp);
  setStr("gateway",   cfg.gateway);
  setStr("subnet",    cfg.subnet);
  setStr("dns1",      cfg.dns1);
  setStr("dns2",      cfg.dns2);
  setStr("ws_url",    cfg.serverWsUrl);
  setStr("http_base", cfg.serverHttpBase);
  setStr("node_id",   cfg.nodeId);
  setStr("api_key",   cfg.apiKey);
  setStr("ota_pass",  cfg.otaPass);
  setStr("web_pass",  cfg.webPass);
  setStr("ap_pass",   cfg.apPass);
  setStr("sim_pin",   cfg.simPin);
  setStr("ntp_1",     cfg.ntpServer1);
  setStr("ntp_2",     cfg.ntpServer2);
  setStr("ntp_tz",    cfg.ntpTz);
  setU8("tls_insec",  cfg.tlsInsecure);
  setU8("ipv6_en",    cfg.enableIpv6);
  setI32("board_rev", cfg.boardRev);
  setStr("pmu_mode",  cfg.pmuMode);
  if (nvsErr == ESP_OK && g_cachedHostSuffix.length() == 4) {
    setStr("host_sfx", g_cachedHostSuffix);
  }
  if (nvsErr == ESP_OK) {
    nvsErr = nvs_commit(cfgHandle);
    if (nvsErr != ESP_OK) failedKey = "commit";
  }
  nvs_close(cfgHandle);

  if (outFailedKey) *outFailedKey = failedKey;
  if (outNvsErr) *outNvsErr = nvsErr;
  return (nvsErr == ESP_OK);
}

static bool saveRuntimeConfig(const RuntimeConfig& cfg, String* outErr = nullptr) {
  // U5: Pre-check combined NVS available_entries for both custom CA (if growing/changing) and
  // changed tcall_cfg keys BEFORE modifying flash, and best-effort rollback on any mid-write failure.
  const size_t cfgNeededEntries = estimateCfgWriteEntries(cfg, g_cfg);
  bool caModified = false;

  bool caOk = true;
  if (!g_prefs.begin("tcall_ca", false)) {
    if (outErr) *outErr = "Failed to open NVS namespace 'tcall_ca'";
    logEvent("CFG", "ERROR: Failed to open NVS namespace 'tcall_ca'");
    return false;
  }
  if (cfg.customCaPem.isEmpty()) {
    if (!g_cfg.customCaPem.isEmpty() || g_prefs.getBytesLength("ca_blob") > 0) {
      g_prefs.remove("ca_blob");
      g_prefs.remove("ca_pem");
      caModified = true;
    }
  } else {
    size_t wantLen = cfg.customCaPem.length();
    bool caChanged = (cfg.customCaPem != g_cfg.customCaPem) || (g_prefs.getBytesLength("ca_blob") != wantLen);
    if (caChanged) {
      nvs_stats_t nvsStats;
      if (nvs_get_stats(NULL, &nvsStats) == ESP_OK) {
        // S5 & U5: Use available_entries (excludes the 126-entry GC reserve page) and include cfg headroom.
        size_t neededEntries = (wantLen + 31U) / 32U + 4U + cfgNeededEntries;
        if (nvsStats.available_entries < neededEntries) {
          caOk = false;
          if (outErr) {
            *outErr = String("Insufficient NVS flash space for custom CA (need ") +
                      String((unsigned)neededEntries) + " entries, available " +
                      String((unsigned)nvsStats.available_entries) + ")";
            if (g_cfg.customCaPem.length() > 0) {
              *outErr += " - clear the current custom CA first from the local Web UI";
            }
          }
          logEvent("CFG", "ERROR: NVS available_entries=%u < needed=%u for %u B CA blob",
                   (unsigned)nvsStats.available_entries, (unsigned)neededEntries, (unsigned)wantLen);
        }
      }
      if (caOk) {
        size_t wrote = g_prefs.putBytes("ca_blob", cfg.customCaPem.c_str(), wantLen);
        if (wrote != wantLen) {
          caOk = false;
          if (outErr) {
            *outErr = "Failed to write custom CA blob to NVS flash";
            if (g_cfg.customCaPem.length() > 0) {
              *outErr += " - clear the current custom CA first from the local Web UI";
            }
          }
          logEvent("CFG", "ERROR: Failed to persist custom CA blob (%u/%u B) to NVS",
                   (unsigned)wrote, (unsigned)wantLen);
        } else {
          // Drop legacy key ONLY after ca_blob is safely persisted
          g_prefs.remove("ca_pem");
          caModified = true;
        }
      }
    }
  }
  g_prefs.end();
  if (!caOk) {
    return false;
  }

  // U5: Pre-check NVS space for tcall_cfg keys before writing
  nvs_stats_t cfgStats;
  if (nvs_get_stats(NULL, &cfgStats) == ESP_OK && cfgStats.available_entries < cfgNeededEntries) {
    bool caRestored = true;
    if (caModified) {
      if (g_prefs.begin("tcall_ca", false)) {
        if (g_cfg.customCaPem.isEmpty()) {
          g_prefs.remove("ca_blob");
        } else {
          caRestored = (g_prefs.putBytes("ca_blob", g_cfg.customCaPem.c_str(), g_cfg.customCaPem.length()) == g_cfg.customCaPem.length());
        }
        g_prefs.end();
      } else {
        caRestored = false;
      }
    }
    if (outErr) {
      *outErr = String("Insufficient NVS flash space for config (need ") +
                String((unsigned)cfgNeededEntries) + " entries, available " +
                String((unsigned)cfgStats.available_entries) + ")";
    }
    logEvent("CFG", "ERROR: NVS available_entries=%u < needed=%u for tcall_cfg (ca_restored=%d)",
             (unsigned)cfgStats.available_entries, (unsigned)cfgNeededEntries, caRestored ? 1 : 0);
    return false;
  }

  // T5 & U5: Write all keys via ESP-IDF NVS APIs directly; on any failure, best-effort restore g_cfg
  // and previous customCaPem so NVS does not remain half-old / half-new across reboots.
  const char* failedKey = nullptr;
  esp_err_t nvsErr = ESP_OK;
  if (!writeTcallCfgToNvs(cfg, &failedKey, &nvsErr)) {
    bool cfgRestored = writeTcallCfgToNvs(g_cfg, nullptr, nullptr);
    bool caRestored = true;
    if (caModified) {
      if (g_prefs.begin("tcall_ca", false)) {
        if (g_cfg.customCaPem.isEmpty()) {
          g_prefs.remove("ca_blob");
        } else {
          caRestored = (g_prefs.putBytes("ca_blob", g_cfg.customCaPem.c_str(), g_cfg.customCaPem.length()) == g_cfg.customCaPem.length());
        }
        g_prefs.end();
      } else {
        caRestored = false;
      }
    }
    if (outErr) {
      *outErr = String("Failed to save config to NVS flash (") +
                (failedKey ? failedKey : "unknown") + ", err=" + String((int)nvsErr) + ")";
    }
    logEvent("CFG", "ERROR: NVS save failed at '%s' (err=%d) - rollback restore %s",
             failedKey ? failedKey : "unknown", (int)nvsErr,
             (cfgRestored && caRestored) ? "succeeded" : "partially failed");
    return false;
  }

  g_cfg = cfg;
  rebuildActiveCaBundle();
  return true;
}

static void applyCustomDnsServers() {
  if (g_cfg.dns1.length() > 0) {
    IPAddress d1;
    if (d1.fromString(g_cfg.dns1)) {
      ip_addr_t addr;
      IP_ADDR4(&addr, d1[0], d1[1], d1[2], d1[3]);
      dns_setserver(0, &addr);
      logEvent("DNS", "Applied custom Primary DNS: %s", d1.toString().c_str());
    }
  }
  if (g_cfg.dns2.length() > 0) {
    IPAddress d2;
    if (d2.fromString(g_cfg.dns2)) {
      ip_addr_t addr;
      IP_ADDR4(&addr, d2[0], d2[1], d2[2], d2[3]);
      dns_setserver(1, &addr);
      logEvent("DNS", "Applied custom Secondary DNS: %s", d2.toString().c_str());
    }
  }
}

// M9: Detect when a DHCP lease renewal overwrites custom DNS servers and re-apply them
static void ensureCustomDnsServers() {
  if (WiFi.status() != WL_CONNECTED) return;
  bool replaced = false;
  IPAddress want;
  if (g_cfg.dns1.length() > 0 && want.fromString(g_cfg.dns1) && WiFi.dnsIP(0) != want) {
    replaced = true;
  }
  if (g_cfg.dns2.length() > 0 && want.fromString(g_cfg.dns2) && WiFi.dnsIP(1) != want) {
    replaced = true;
  }
  if (replaced) {
    applyCustomDnsServers();
    logEvent("DNS", "Custom DNS servers replaced (DHCP renewal?) -> re-applied");
  }
}

static bool g_staticIpApplied = false;
static String g_activeDhcpHostname = "";

static void persistHostSuffixIfChanged(const String& sfx) {
  if (sfx.length() == 4 && sfx != g_cachedHostSuffix) {
    g_cachedHostSuffix = sfx;
    g_prefs.begin("tcall_cfg", false);
    g_prefs.putString("host_sfx", g_cachedHostSuffix);
    g_prefs.end();
    logEvent("CFG", "Persisted sticky hostname suffix '%s' to NVS", g_cachedHostSuffix.c_str());
  }
}

static String getDhcpHostname() {
  String digits;
  for (size_t i = 0; i < g_state.imsi.length(); i++) {
    char c = g_state.imsi[i];
    if (c >= '0' && c <= '9') digits += c;
  }
  if (g_state.cpinStatus == "READY" && digits.length() >= 4) {
    String sfx = digits.substring(digits.length() - 4);
    persistHostSuffixIfChanged(sfx);
    return "t-call-" + sfx;
  }
  if (g_cachedHostSuffix.length() == 4) {
    return "t-call-" + g_cachedHostSuffix;
  }
  uint64_t efuseMac = ESP.getEfuseMac();
  char macSfx[6];
  snprintf(macSfx, sizeof(macSfx), "%02x%02x",
           (unsigned)((efuseMac >> 32) & 0xFF),
           (unsigned)((efuseMac >> 40) & 0xFF));
  return String("t-call-") + String(macSfx);
}

static void applyDhcpHostname(bool allowReconnect = false) {
  String host = getDhcpHostname();
  bool changed = (host != g_activeDhcpHostname);
  g_activeDhcpHostname = host;
  WiFi.setHostname(host.c_str());
  if (changed) {
    Serial.printf("[WIFI] DHCP Hostname set to '%s'\n", host.c_str());
    logEvent("WIFI", "DHCP Hostname set to '%s'", host.c_str());
    if (allowReconnect && WiFi.status() == WL_CONNECTED && !g_staticIpApplied) {
      ArduinoOTA.setHostname(host.c_str());
      WiFi.reconnect();
    }
  }
}

static String getGlobalIpv6Str() {
#if CONFIG_LWIP_IPV6
  if (!g_cfg.enableIpv6 || WiFi.status() != WL_CONNECTED) return "";
  IPAddress ip = WiFi.globalIPv6();
  if (ip.type() != IPv6) return "";
  String s = ip.toString();
  if (s.length() <= 2 || s == "::" || s == "::0" || s == "0.0.0.0" || s.startsWith("fe80:") || s.startsWith("FE80:")) {
    return "";
  }
  return s;
#else
  return "";
#endif
}

static String getLinkLocalIpv6Str() {
#if CONFIG_LWIP_IPV6
  if (!g_cfg.enableIpv6 || WiFi.status() != WL_CONNECTED) return "";
  IPAddress ip = WiFi.linkLocalIPv6();
  if (ip.type() != IPv6) return "";
  String s = ip.toString();
  if (s.length() <= 2 || s == "::" || s == "::0" || s == "0.0.0.0") return "";
  return s;
#else
  return "";
#endif
}

static bool hasGlobalIpv6() {
  return getGlobalIpv6Str().length() > 0;
}

static bool resolveHostFamily(const String& host, int af, IPAddress& outIp) {
  if (host.isEmpty()) return false;
  if (af == AF_INET && host.indexOf(':') < 0) {
    IPAddress lit;
    if (lit.fromString(host) && lit.type() == IPv4) {
      outIp = lit;
      return true;
    }
  }
#if CONFIG_LWIP_IPV6
  if (af == AF_INET6 && host.indexOf(':') >= 0) {
    IPAddress lit;
    if (lit.fromString(host) && lit.type() == IPv6) {
      outIp = lit;
      return true;
    }
  }
#endif
  struct addrinfo hints = {};
  hints.ai_family = af;
  hints.ai_socktype = SOCK_STREAM;
  struct addrinfo* res = nullptr;
  int err = lwip_getaddrinfo(host.c_str(), nullptr, &hints, &res);
  if (err != 0 || !res) {
    return false;
  }
  bool ok = false;
  if (res->ai_family == AF_INET && res->ai_addr) {
    struct sockaddr_in* ipv4 = (struct sockaddr_in*)res->ai_addr;
    outIp = IPAddress(ipv4->sin_addr.s_addr);
    ok = true;
  }
#if CONFIG_LWIP_IPV6
  else if (res->ai_family == AF_INET6 && res->ai_addr) {
    struct sockaddr_in6* ipv6 = (struct sockaddr_in6*)res->ai_addr;
    outIp = IPAddress(IPv6, ipv6->sin6_addr.s6_addr);
    ok = true;
  }
#endif
  lwip_freeaddrinfo(res);
  return ok;
}

static bool resolveHostDualStack(const String& host, IPAddress& outPrimary, IPAddress& outFallback, bool& hasFallback) {
  hasFallback = false;
  feedWatchdog();
#if CONFIG_LWIP_IPV6
  if (host.indexOf(':') >= 0) {
    return resolveHostFamily(host, AF_INET6, outPrimary);
  }
  if (g_cfg.enableIpv6 && hasGlobalIpv6()) {
    IPAddress v6, v4;
    bool ok6 = resolveHostFamily(host, AF_INET6, v6);
    feedWatchdog();
    bool ok4 = resolveHostFamily(host, AF_INET, v4);
    feedWatchdog();
    const bool ipv6Cooldown = (g_ipv6CooldownUntilMs != 0 && (long)(millis() - g_ipv6CooldownUntilMs) < 0);
    if (ipv6Cooldown && ok4) {
      outPrimary = v4;
      if (ok6) {
        outFallback = v6;
        hasFallback = true;
      }
      return true;
    }
    if (ok6) {
      outPrimary = v6;
      if (ok4) {
        outFallback = v4;
        hasFallback = true;
      }
      return true;
    }
    if (ok4) {
      outPrimary = v4;
      return true;
    }
    return false;
  }
#endif
  return resolveHostFamily(host, AF_INET, outPrimary);
}

static void applyTlsTimeouts(WiFiClientSecure& client, uint32_t ioTimeoutMs, uint32_t handshakeSec) {
  client.setConnectionTimeout(ioTimeoutMs); // NetworkClient::_timeout: TCP connect, socket I/O, TLS write spin
  client.setHandshakeTimeout(handshakeSec); // mbedTLS handshake loop timeout (seconds)
  client.setTimeout(ioTimeoutMs);           // Stream helpers such as readBytes()
}

static bool connectTlsToIp(WiFiClientSecure& client, const IPAddress& ip, uint16_t port,
                           const String& sniHost, bool insecure, uint32_t timeoutMs) {
  applyTlsTimeouts(client, timeoutMs, 10);
  const char* caPtr = nullptr;
  if (insecure) {
    client.setInsecure();
  } else {
    caPtr = getActiveCaBundlePtr();
    client.setCACert(caPtr);
  }
  feedWatchdog();
  bool ok = client.connect(ip, port, sniHost.c_str(), caPtr, nullptr, nullptr) != 0;
  feedWatchdog();
  return ok;
}

static bool isValidSimPin(const String& pin) {
  return pdu_core::isValidSimPin(std::string(pin.c_str(), pin.length()));
}

static void applyWifiStationConfig() {
  applyDhcpHostname(false);
#if CONFIG_LWIP_IPV6
  WiFi.enableIPv6(g_cfg.enableIpv6);
#endif
  IPAddress ip(0, 0, 0, 0), gw(0, 0, 0, 0), sn(0, 0, 0, 0), d1(0, 0, 0, 0), d2(0, 0, 0, 0);
  bool hasStatic = (g_cfg.staticIp.length() > 0 && ip.fromString(g_cfg.staticIp) &&
                    g_cfg.gateway.length() > 0  && gw.fromString(g_cfg.gateway));
  if (hasStatic) {
    if (g_cfg.subnet.length() == 0 || !sn.fromString(g_cfg.subnet)) {
      sn = IPAddress(255, 255, 255, 0);
    }
    if (g_cfg.dns1.length() == 0 || !d1.fromString(g_cfg.dns1)) {
      d1 = gw;
    }
    if (g_cfg.dns2.length() == 0 || !d2.fromString(g_cfg.dns2)) {
      d2 = IPAddress(1, 1, 1, 1);
    }
    WiFi.config(ip, gw, sn, d1, d2);
    g_staticIpApplied = true;
    logEvent("WIFI", "Configured Static IP=%s GW=%s SN=%s DNS1=%s DNS2=%s",
             ip.toString().c_str(), gw.toString().c_str(), sn.toString().c_str(),
             d1.toString().c_str(), d2.toString().c_str());
  } else if (g_staticIpApplied) {
    IPAddress zeroIp(0, 0, 0, 0);
    WiFi.config(zeroIp, zeroIp, zeroIp);
    g_staticIpApplied = false;
    logEvent("WIFI", "Reverted from Static IP to DHCP");
  }
}

// ============================================================================
// NTP Time Synchronization & HTTP Date Header Fallback
// ============================================================================
static bool isSystemTimeValid() {
  time_t now = time(nullptr);
  return (now > 1700000000); // > Nov 2023
}

static bool syncClockFromHttpDateHeader(const String& headers) {
  if (isSystemTimeValid()) return true;
  int idx = headers.indexOf("Date:");
  if (idx < 0) idx = headers.indexOf("date:");
  if (idx < 0) return false;
  int lineEnd = headers.indexOf('\n', idx);
  if (lineEnd < 0) return false;
  String dateStr = headers.substring(idx + 5, lineEnd);
  dateStr.trim();
  // Format: "Mon, 19 Oct 2026 12:51:13 GMT"
  int comma = dateStr.indexOf(',');
  if (comma >= 0) dateStr = dateStr.substring(comma + 1);
  dateStr.trim();

  int day = 0, year = 0, hr = 0, mn = 0, sc = 0;
  char monStr[8] = {0};
  if (sscanf(dateStr.c_str(), "%d %3s %d %d:%d:%d", &day, monStr, &year, &hr, &mn, &sc) == 6 && year >= 2024) {
    const char* months[] = {"Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec"};
    int mon = -1;
    for (int i = 0; i < 12; i++) {
      if (strncasecmp(monStr, months[i], 3) == 0) { mon = i; break; }
    }
    if (mon >= 0) {
      struct tm t = {};
      t.tm_year = year - 1900;
      t.tm_mon  = mon;
      t.tm_mday = day;
      t.tm_hour = hr;
      t.tm_min  = mn;
      t.tm_sec  = sc;
      // Convert UTC struct tm to epoch
      char prevTz[64] = {0};
      const char* curTz = getenv("TZ");
      if (curTz) strncpy(prevTz, curTz, sizeof(prevTz) - 1);
      setenv("TZ", "UTC0", 1);
      tzset();
      time_t epoch = mktime(&t);
      if (prevTz[0]) setenv("TZ", prevTz, 1);
      else setenv("TZ", g_cfg.ntpTz.c_str(), 1);
      tzset();
      if (epoch > 1700000000) {
        struct timeval tv = { .tv_sec = epoch, .tv_usec = 0 };
        settimeofday(&tv, nullptr);
        g_ntpSynced = true;
        if (g_bootNtpSyncMs == 0) g_bootNtpSyncMs = millis();
        logEvent("NTP", "Clock synced via HTTPS Date header (UDP/123 fallback): %s", dateStr.c_str());
        return true;
      }
    }
  }
  return false;
}

// L7: Cellular NITZ RTC fallback — set system clock from SIM800 AT+CCLK? when SNTP has not synced yet.
// Expected format: "YY/MM/DD,hh:mm:ss+zz" or "YY/MM/DD,hh:mm:ss-zz" where zz is quarter-hours from UTC.
static bool syncClockFromModemCclk(const String& cclk) {
  if (isSystemTimeValid()) return false;
  if (cclk.length() < 17) return false;
  int yy = 0, mo = 0, dd = 0, hh = 0, mi = 0, ss = 0;
  char tzSign = '+';
  int tzQuarters = 0;
  int matched = sscanf(cclk.c_str(), "%d/%d/%d,%d:%d:%d%c%d",
                       &yy, &mo, &dd, &hh, &mi, &ss, &tzSign, &tzQuarters);
  if (matched < 6) return false;
  if (yy < 24 || yy > 89 || mo < 1 || mo > 12 || dd < 1 || dd > 31 ||
      hh < 0 || hh > 23 || mi < 0 || mi > 59 || ss < 0 || ss > 59) {
    return false;
  }
  struct tm t = {};
  t.tm_year = (2000 + yy) - 1900;
  t.tm_mon  = mo - 1;
  t.tm_mday = dd;
  t.tm_hour = hh;
  t.tm_min  = mi;
  t.tm_sec  = ss;
  char prevTz[64] = {0};
  const char* curTz = getenv("TZ");
  if (curTz) strncpy(prevTz, curTz, sizeof(prevTz) - 1);
  setenv("TZ", "UTC0", 1);
  tzset();
  time_t localAsUtc = mktime(&t);
  if (prevTz[0]) setenv("TZ", prevTz, 1);
  else setenv("TZ", g_cfg.ntpTz.c_str(), 1);
  tzset();
  if (localAsUtc <= 1700000000) return false;
  int offsetSec = 0;
  if (matched >= 8 && (tzSign == '+' || tzSign == '-') && tzQuarters >= 0 && tzQuarters <= 56) {
    offsetSec = tzQuarters * 900 * ((tzSign == '-') ? -1 : 1);
  }
  time_t utcEpoch = localAsUtc - offsetSec;
  if (utcEpoch <= 1700000000) return false;
  struct timeval tv = { .tv_sec = utcEpoch, .tv_usec = 0 };
  settimeofday(&tv, nullptr);
  logEvent("NTP", "Clock synced via SIM800 NITZ (AT+CCLK?): %s", cclk.c_str());
  return true;
}

static void onSntpTimeSync(struct timeval* tv) {
  (void)tv;
  g_sntpSyncEvent = true;
}

void configureNtpTime(bool waitForSync) {
  if (WiFi.status() != WL_CONNECTED) return;
  logEvent("NTP", "Configuring SNTP: primary='%s', secondary='%s'", g_cfg.ntpServer1.c_str(), g_cfg.ntpServer2.c_str());
  sntp_set_time_sync_notification_cb(onSntpTimeSync);
  configTzTime(g_cfg.ntpTz.c_str(),
               g_cfg.ntpServer1.c_str(),
               g_cfg.ntpServer2.c_str(),
               "time.google.com");
  g_sntpConfigured = true;
  g_lastNtpSyncMs = millis();

  if (waitForSync && !isSystemTimeValid()) {
    unsigned long start = millis();
    while (!isSystemTimeValid() && (millis() - start < 2000)) {
      feedWatchdog();
      delay(50);
    }
  }

  g_ntpSynced = isSystemTimeValid();
  if (g_ntpSynced) {
    g_sntpSyncEvent = false;
    if (g_bootNtpSyncMs == 0) g_bootNtpSyncMs = millis();
    time_t now = time(nullptr);
    struct tm tmLocal;
    localtime_r(&now, &tmLocal);
    char buf[40];
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S %Z", &tmLocal);
    logEvent("NTP", "Time synchronized: %s", buf);
  } else {
    logEvent("NTP", "SNTP UDP/123 started asynchronously (HTTPS Date fallback active)");
  }
}

static String getIsoTimestampUtc() {
  if (isSystemTimeValid()) {
    g_ntpSynced = true;
    time_t now = time(nullptr);
    struct tm tmUtc;
    gmtime_r(&now, &tmUtc);
    char buf[32];
    strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tmUtc);
    return String(buf);
  }
  return "";
}

static String getLocalTimeFormatted() {
  if (isSystemTimeValid()) {
    g_ntpSynced = true;
    time_t now = time(nullptr);
    struct tm tmLocal;
    localtime_r(&now, &tmLocal);
    char buf[40];
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S %Z", &tmLocal);
    return String(buf);
  }
  if (g_state.modemClock.length() > 0) {
    return "Cellular RTC: " + g_state.modemClock;
  }
  return "Unsynchronized (Waiting for NTP)";
}

// ============================================================================
// PMU Power Management & Battery UPS (IP5306 on v1.3 / AXP192 on v1.4)
// ============================================================================
static bool i2cDevicePresent(uint8_t addr) {
  Wire.beginTransmission(addr);
  return (Wire.endTransmission() == 0);
}

// AC1: Track transient I2C transfer retries and terminal failures for diagnostics visibility
static uint32_t g_i2cRetryCount = 0;
static uint32_t g_i2cFailCount  = 0;

static bool writeI2CReg(uint8_t addr, uint8_t reg, uint8_t val) {
  for (int attempt = 0; attempt < 3; attempt++) {
    if (attempt > 0) {
      g_i2cRetryCount++;
      delay(2);
    }
    Wire.beginTransmission(addr);
    Wire.write(reg);
    Wire.write(val);
    if (Wire.endTransmission() == 0) {
      return true;
    }
  }
  g_i2cFailCount++;
  return false;
}

static bool readI2CRegSafe(uint8_t addr, uint8_t reg, uint8_t& outVal) {
  for (int attempt = 0; attempt < 3; attempt++) {
    if (attempt > 0) {
      g_i2cRetryCount++;
      delay(2);
    }
    Wire.beginTransmission(addr);
    Wire.write(reg);
    if (Wire.endTransmission(false) == 0 && Wire.requestFrom(addr, (uint8_t)1) >= 1) {
      outVal = Wire.read();
      return true;
    }
  }
  g_i2cFailCount++;
  return false;
}

static int lipoMvToPct(int mv) {
  static const int kMv[]  = { 3300, 3450, 3600, 3700, 3750, 3790, 3820, 3870, 3950, 4020, 4110, 4150, 4200 };
  static const int kPct[] = {    0,    5,   10,   20,   30,   40,   50,   60,   70,   80,   90,   95,  100 };
  constexpr int kN = (int)(sizeof(kMv) / sizeof(kMv[0]));
  if (mv <= kMv[0]) return 0;
  if (mv >= kMv[kN - 1]) return 100;
  for (int i = 1; i < kN; i++) {
    if (mv <= kMv[i]) {
      int dm = kMv[i] - kMv[i - 1];
      int dp = kPct[i] - kPct[i - 1];
      return kPct[i - 1] + ((mv - kMv[i - 1]) * dp) / dm;
    }
  }
  return 100;
}

static int readBatteryAdcMv();

// Z3, AA2 & AA4: Persist IP5306 original CHG_CTL0/CHG_CTL2 registers and GPIO35 divider presence
// in NVS ("tcall_pmu") so warm reboots never lose the no-battery divider flag or overwrite true originals.
static void loadIp5306PmuNvs() {
  if (g_ip5306PmuNvsLoaded) return;
  g_ip5306PmuNvsLoaded = true;
  nvs_handle_t h = 0;
  if (nvs_open("tcall_pmu", NVS_READONLY, &h) == ESP_OK) {
    uint8_t adcSeen = 0;
    if (nvs_get_u8(h, "adc_seen", &adcSeen) == ESP_OK && adcSeen == 1U) {
      g_ip5306AdcSeen = true;
    }
    uint8_t mod = 0, c0 = 0, c2 = 0;
    if (nvs_get_u8(h, "orig_set", &mod) == ESP_OK) {
      if (mod == 1U &&
          nvs_get_u8(h, "orig_c0", &c0) == ESP_OK &&
          nvs_get_u8(h, "orig_c2", &c2) == ESP_OK) {
        if (pdu_core::isIp5306ChgRegsAlreadyLowered(c0, c2)) {
          // AA4: Guard against a 2.9.12 NVS record that captured already-lowered 00/00 bits
          g_ip5306ChgRegsModified = false;
          g_ip5306ChgLoweredUnknownOrig = true;
        } else {
          g_ip5306ChgRegsModified = true;
          g_ip5306ChgLoweredUnknownOrig = false;
          g_ip5306OrigChg0 = c0;
          g_ip5306OrigChg2 = c2;
        }
      } else if (mod == 2U) {
        g_ip5306ChgRegsModified = false;
        g_ip5306ChgLoweredUnknownOrig = true;
      }
    }
    nvs_close(h);
  }
}

static void saveIp5306AdcSeenToNvs() {
  if (g_ip5306AdcSeen) return;
  g_ip5306AdcSeen = true;
  nvs_handle_t h = 0;
  if (nvs_open("tcall_pmu", NVS_READWRITE, &h) == ESP_OK) {
    nvs_set_u8(h, "adc_seen", 1U);
    nvs_commit(h);
    nvs_close(h);
  }
}

static void saveIp5306ChgOrigToNvs(uint8_t c0, uint8_t c2) {
  nvs_handle_t h = 0;
  if (nvs_open("tcall_pmu", NVS_READWRITE, &h) == ESP_OK) {
    nvs_set_u8(h, "orig_set", 1U);
    nvs_set_u8(h, "orig_c0", c0);
    nvs_set_u8(h, "orig_c2", c2);
    nvs_commit(h);
    nvs_close(h);
  }
}

static void saveIp5306ChgLoweredUnknownToNvs() {
  nvs_handle_t h = 0;
  if (nvs_open("tcall_pmu", NVS_READWRITE, &h) == ESP_OK) {
    nvs_set_u8(h, "orig_set", 2U);
    nvs_erase_key(h, "orig_c0");
    nvs_erase_key(h, "orig_c2");
    nvs_commit(h);
    nvs_close(h);
  }
}

static void clearIp5306ChgOrigInNvs() {
  nvs_handle_t h = 0;
  if (nvs_open("tcall_pmu", NVS_READWRITE, &h) == ESP_OK) {
    nvs_erase_key(h, "orig_set");
    nvs_erase_key(h, "orig_c0");
    nvs_erase_key(h, "orig_c2");
    nvs_commit(h);
    nvs_close(h);
  }
}

static bool configureIP5306Ups(bool runNoBatProbe = false) {
  uint8_t ctl0 = 0, ctl1 = 0, ctl2 = 0;
  if (!readI2CRegSafe(IP5306_ADDR, IP5306_REG_SYS_CTL0, ctl0)) return false;
  if (!readI2CRegSafe(IP5306_ADDR, IP5306_REG_SYS_CTL1, ctl1)) return false;
  if (!readI2CRegSafe(IP5306_ADDR, IP5306_REG_SYS_CTL2, ctl2)) return false;

  loadIp5306PmuNvs();
  const String& mode = g_cfg.pmuMode;
  const bool isNoBatMode = (mode == "no_battery");
  const bool isAutoMode  = (mode == "auto" || mode.isEmpty());
  const bool isCap80     = (mode == "ups_80" || mode == "ups_80_cold_reset");
  const bool isColdReset = (mode == "ups_80_cold_reset" || isNoBatMode);

  if (g_state.adcBatValid && !g_ip5306AdcSeen) {
    saveIp5306AdcSeenToNvs();
  }

  int adcRef = g_state.adcBatValid ? readBatteryAdcMv() : 0;
  const bool chargerWasOff = ((ctl0 & 0x10U) == 0U);

  if (isNoBatMode) {
    g_ip5306NoBatteryDetected = true;
  } else if (mode == "ups_100") {
    g_ip5306NoBatteryDetected = false;
  } else if (runNoBatProbe) {
    // AA2: After a warm reboot, modem hard reset, or cooldown resume in no-battery state, the charger
    // is already OFF and the floating rail can sit below 2600 mV. Always verify GPIO35 with the charger
    // ON when the divider was seen before or the charger was off, so no-battery state is preserved.
    const bool shouldProbe = g_state.adcBatValid || g_ip5306AdcSeen || chargerWasOff;
    if (shouldProbe) {
      // Y2: Idempotent floating-connector probe: turn charger ON for 200ms (read adcOn), then OFF for 350ms
      // (read adcOff + READ4). Only a floating empty pin (>=4100 mV ON, >=600 mV drop OFF, R4=0xF0) counts as
      // no battery; a deeply discharged real LiPo never floats >=4100 mV and stays on charge.
      writeI2CReg(IP5306_ADDR, IP5306_REG_SYS_CTL0, ctl0 | 0x37U);
      for (int i = 0; i < 4; i++) {
        feedWatchdog();
        delay(50);
      }
      int adcOn = readBatteryAdcMv();

      if (adcOn >= 2600 && adcOn <= 4500) {
        g_state.adcBatValid = true;
        g_state.adcBatMv    = adcOn;
        if (!g_ip5306AdcSeen) {
          saveIp5306AdcSeenToNvs();
        }
        uint8_t probeCtl0 = (ctl0 | 0x27U) & (uint8_t)~0x10U;
        writeI2CReg(IP5306_ADDR, IP5306_REG_SYS_CTL0, probeCtl0);
        for (int i = 0; i < 7; i++) {
          feedWatchdog();
          delay(50);
        }
        int adcOff = readBatteryAdcMv();
        g_state.adcBatMv = adcOff;
        uint8_t r78Off = 0;
        readI2CRegSafe(IP5306_ADDR, IP5306_REG_READ4, r78Off);

        bool noBat = pdu_core::isIp5306FloatingNoBattery(adcOn, adcOff, r78Off);
        g_ip5306NoBatteryDetected = noBat;
        g_ip5306ProbeDone         = true;
        g_ip5306ProbeOnMv         = adcOn;
        g_ip5306ProbeOffMv        = adcOff;
        g_ip5306ProbeR4           = r78Off;
        g_lastIp5306NoBatReprobeMs = millis();
        if (!noBat) adcRef = adcOff;
        logEvent("PMU", "IP5306 battery probe (mode=%s): on=%dmV off=%dmV R4=0x%02X -> %s",
                 mode.c_str(), adcOn, adcOff, r78Off,
                 noBat ? "NO BATTERY (charger off)" : "BATTERY PRESENT");
      } else {
        // Y5: Even with charger ON, GPIO35 is out of range -> no battery divider populated on this board
        g_state.adcBatValid       = false;
        g_ip5306NoBatteryDetected = false;
        logEvent("PMU", "IP5306 charger-on ADC check out of range (%dmV) -> no GPIO35 divider", adcOn);
      }
    } else {
      // Y5: Charger was already ON and GPIO35 was out of range (and never seen in NVS)
      g_ip5306NoBatteryDetected = false;
    }
  } else if (!g_state.adcBatValid && !g_ip5306AdcSeen && !chargerWasOff) {
    // Y5: Clear stale no-battery flag only on boards without GPIO35 ADC while charger is on
    g_ip5306NoBatteryDetected = false;
  }

  bool wantCharger = true;
  bool wantBoostAfterVin = !isColdReset;

  if (g_ip5306NoBatteryDetected && (isNoBatMode || isAutoMode || isCap80)) {
    wantCharger = false;
    wantBoostAfterVin = false;
  } else if (isCap80) {
    // Y6, Z3, AA4 & AB3: Save original chip CHG_CTL0/CHG_CTL2 values once to NVS before clearing
    // bits 1:0 (4.14 V full-stop level, 0 mV CV boost -> ~4.20 V CV charge; software OCV cap stops at 4.02 V).
    // If bits 1:0 are already 0 (prior 80% mode), do not store them as originals; if a later power loss
    // resets the chip to non-zero power-on bits while still in 80% mode, capture those true originals.
    uint8_t chg0 = 0, chg2 = 0;
    bool ok0 = readI2CRegSafe(IP5306_ADDR, IP5306_REG_CHG_CTL0, chg0);
    bool ok2 = readI2CRegSafe(IP5306_ADDR, IP5306_REG_CHG_CTL2, chg2);
    uint8_t low0 = chg0 & (uint8_t)~0x03U;
    uint8_t low2 = chg2 & (uint8_t)~0x03U;
    if (!g_ip5306ChgRegsModified && ok0 && ok2) {
      if (pdu_core::isIp5306ChgRegsAlreadyLowered(chg0, chg2)) {
        if (!g_ip5306ChgLoweredUnknownOrig) {
          g_ip5306ChgLoweredUnknownOrig = true;
          saveIp5306ChgLoweredUnknownToNvs();
          logEvent("PMU", "WARN: IP5306 CHG regs already lowered (CTL0=0x%02X CTL2=0x%02X); not saving as originals (power-cycle USB+battery after leaving 80%% mode for factory reset)",
                   chg0, chg2);
        }
      } else {
        g_ip5306OrigChg0 = chg0;
        g_ip5306OrigChg2 = chg2;
        g_ip5306ChgRegsModified = true;
        g_ip5306ChgLoweredUnknownOrig = false;
        saveIp5306ChgOrigToNvs(chg0, chg2);
        logEvent("PMU", "IP5306 saved original CHG regs to NVS (CTL0=0x%02X CTL2=0x%02X -> 0x%02X/0x%02X)",
                 chg0, chg2, low0, low2);
      }
    }
    if (ok0) writeI2CReg(IP5306_ADDR, IP5306_REG_CHG_CTL0, low0);
    if (ok2) writeI2CReg(IP5306_ADDR, IP5306_REG_CHG_CTL2, low2);
    if (ok0 && ok2) {
      uint8_t rb0 = 0, rb2 = 0;
      if (!readI2CRegSafe(IP5306_ADDR, IP5306_REG_CHG_CTL0, rb0) ||
          !readI2CRegSafe(IP5306_ADDR, IP5306_REG_CHG_CTL2, rb2) ||
          (rb0 & 0x03U) != 0U || (rb2 & 0x03U) != 0U) {
        logEvent("PMU", "WARN: IP5306 CHG reg verify mismatch (wrote 0x%02X/0x%02X, read 0x%02X/0x%02X)",
                 low0, low2, rb0, rb2);
      }
    }
    // Z4: Only evaluate initial charger state on a resting-OCV probe (boot/mode change);
    // during periodic self-heal (runNoBatProbe=false), preserve readPMUBattery()'s decision.
    if (!g_state.adcBatValid) {
      wantCharger = true;
    } else if (runNoBatProbe) {
      wantCharger = pdu_core::ip5306NextChargerState(g_ip5306ChargerDesired, adcRef, true);
    } else {
      wantCharger = g_ip5306ChargerDesired;
    }
  } else {
    // Y6, Z3, AA4 & AB3: Leave CHG_CTL0/CHG_CTL2 untouched in auto/ups_100 unless an 80% mode modified them earlier
    if (g_ip5306ChgRegsModified) {
      writeI2CReg(IP5306_ADDR, IP5306_REG_CHG_CTL0, g_ip5306OrigChg0);
      writeI2CReg(IP5306_ADDR, IP5306_REG_CHG_CTL2, g_ip5306OrigChg2);
      g_ip5306ChgRegsModified = false;
      g_ip5306ChgLoweredUnknownOrig = false;
      clearIp5306ChgOrigInNvs();
      logEvent("PMU", "IP5306 restored original CHG regs from NVS (CTL0=0x%02X CTL2=0x%02X)",
               g_ip5306OrigChg0, g_ip5306OrigChg2);
    } else if (g_ip5306ChgLoweredUnknownOrig) {
      uint8_t cur0 = 0, cur2 = 0;
      if (readI2CRegSafe(IP5306_ADDR, IP5306_REG_CHG_CTL0, cur0) &&
          readI2CRegSafe(IP5306_ADDR, IP5306_REG_CHG_CTL2, cur2)) {
        uint8_t def0 = 0, def2 = 0;
        pdu_core::ip5306ApplyDefaultChgBits(cur0, cur2, def0, def2);
        writeI2CReg(IP5306_ADDR, IP5306_REG_CHG_CTL0, def0);
        writeI2CReg(IP5306_ADDR, IP5306_REG_CHG_CTL2, def2);
        g_ip5306ChgLoweredUnknownOrig = false;
        clearIp5306ChgOrigInNvs();
        logEvent("PMU", "IP5306 restored power-on reset CHG bits (CTL0=0x%02X CTL2=0x%02X; 4.185V/+14mV)",
                 def0, def2);
      }
    }
    wantCharger = true;
  }

  g_ip5306ChargerDesired    = wantCharger;
  g_ip5306WantBoostAfterVin = wantBoostAfterVin;

  // SYS_CTL0 (0x00): Bit5=BoostEn, Bit4=ChargerEn, Bit2=LoadAutoOn, Bit1=BoostAlwaysOn, Bit0=KeyOff
  uint8_t newCtl0 = (ctl0 | 0x27U);
  if (wantCharger) newCtl0 |= 0x10U;
  else             newCtl0 &= (uint8_t)~0x10U;
  writeI2CReg(IP5306_ADDR, IP5306_REG_SYS_CTL0, newCtl0);

  // SYS_CTL1 (0x01): Bit2=BoostAfterVin (1=UPS failover, 0=cold-reset on USB cut), Bit0=LowBatShutdown
  uint8_t newCtl1 = (ctl1 | 0x01U);
  if (wantBoostAfterVin) newCtl1 |= 0x04U;
  else                   newCtl1 &= (uint8_t)~0x04U;
  writeI2CReg(IP5306_ADDR, IP5306_REG_SYS_CTL1, newCtl1);

  // SYS_CTL2 (0x02): Bits 3:2 = 11 (0x0C): Max 64s light-load timer backup
  uint8_t newCtl2 = ctl2 | 0x0CU;
  writeI2CReg(IP5306_ADDR, IP5306_REG_SYS_CTL2, newCtl2);

  readI2CRegSafe(IP5306_ADDR, IP5306_REG_SYS_CTL0, g_state.ip5306Ctl0);
  readI2CRegSafe(IP5306_ADDR, IP5306_REG_SYS_CTL1, g_state.ip5306Ctl1);
  return true;
}

static int readBatteryAdcMv() {
  analogReadResolution(12);
  analogSetPinAttenuation(BAT_ADC_PIN, ADC_11db);
  constexpr int kSamples = 15;
  int samples[kSamples];
  for (int i = 0; i < kSamples; i++) {
    samples[i] = (int)analogReadMilliVolts(BAT_ADC_PIN);
    delay(2);
  }
  // Insertion sort and average the middle 5 samples (trimmed median rejects 577us GSM TX dips)
  for (int i = 1; i < kSamples; i++) {
    int key = samples[i];
    int j = i - 1;
    while (j >= 0 && samples[j] > key) {
      samples[j + 1] = samples[j];
      j--;
    }
    samples[j + 1] = key;
  }
  uint32_t midSum = 0;
  for (int i = 5; i < 10; i++) {
    midSum += samples[i];
  }
  int pinMv = (int)(midSum / 5);
  // Standard T-Call 1:2 resistive divider (100k/100k) -> battery mV = pinMv * 2
  return pinMv * 2;
}

static bool recoverI2CBus() {
  pinMode(I2C_SDA, INPUT_PULLUP);
  pinMode(I2C_SCL, INPUT_PULLUP);
  delayMicroseconds(10);
  if (digitalRead(I2C_SDA) == LOW) {
    pinMode(I2C_SCL, OUTPUT);
    for (int i = 0; i < 9; i++) {
      digitalWrite(I2C_SCL, LOW);
      delayMicroseconds(10);
      digitalWrite(I2C_SCL, HIGH);
      delayMicroseconds(10);
    }
    pinMode(I2C_SDA, OUTPUT);
    digitalWrite(I2C_SDA, LOW);
    delayMicroseconds(10);
    digitalWrite(I2C_SCL, HIGH);
    delayMicroseconds(10);
    digitalWrite(I2C_SDA, HIGH);
    delayMicroseconds(10);
    pinMode(I2C_SDA, INPUT_PULLUP);
    pinMode(I2C_SCL, INPUT_PULLUP);
    delayMicroseconds(10);
  }
  return (digitalRead(I2C_SDA) == HIGH && digitalRead(I2C_SCL) == HIGH);
}

static String scanI2CBus() {
  String found;
  for (uint8_t addr = 0x08; addr <= 0x77; addr++) {
    feedWatchdog();
    if (i2cDevicePresent(addr)) {
      if (found.length() > 0) found += ", ";
      char buf[8];
      snprintf(buf, sizeof(buf), "0x%02X", addr);
      found += buf;
    }
  }
  return found.length() ? found : "none";
}

static bool readPMUBattery(bool trackTransitions = true);

static bool probeAndInitI2cPmu(int maxAttempts) {
  for (int attempt = 0; attempt < maxAttempts; attempt++) {
    feedWatchdog();
    if (attempt > 0) {
      Wire.end();
      recoverI2CBus();
      Wire.begin(I2C_SDA, I2C_SCL);
      Wire.setClock(100000);
      Wire.setTimeOut(15);
      delay(25);
    }
    if (i2cDevicePresent(AXP192_ADDR)) {
      g_state.pmuType = "AXP192 (v1.4)";
      g_state.pmuI2cOk = true;
      g_state.detectedRev = 14;
      // NOTE: On LilyGO T-Call v1.4, DCDC3 supplies the ESP32 3.3V rail (leave reg 0x27 at hardware 3.3V!).
      uint8_t reg12 = 0, reg33 = 0, reg82 = 0;
      if (readI2CRegSafe(AXP192_ADDR, 0x12, reg12)) {
        writeI2CReg(AXP192_ADDR, 0x12, reg12 | 0x02); // Ensure DCDC3 stays ON
      }
      if (readI2CRegSafe(AXP192_ADDR, 0x33, reg33)) {
        writeI2CReg(AXP192_ADDR, 0x33, reg33 | 0x80); // Ensure LiPo charger is enabled
      }
      if (readI2CRegSafe(AXP192_ADDR, 0x82, reg82)) {
        writeI2CReg(AXP192_ADDR, 0x82, reg82 | 0xCC); // Enable Bat V/I + VBUS V/I ADCs
      }
      delay(20);
      readPMUBattery(false);
      logEvent("PMU", "AXP192 (v1.4) ready: %s | Bat=%dmV (%d%%, %dmA) VBUS=%dmV",
               g_state.powerSource.c_str(), g_state.batteryMv, g_state.batteryPct,
               g_state.batteryMa, g_state.vbusMv);
      return true;
    }
    if (i2cDevicePresent(IP5306_ADDR)) {
      g_state.pmuType = "IP5306 (v1.3)";
      g_state.pmuI2cOk = true;
      g_state.detectedRev = 13;
      configureIP5306Ups(true);
      delay(20);
      readPMUBattery(false);
      logEvent("PMU", "IP5306 (v1.3) ready (mode=%s CTL0=0x%02X CTL1=0x%02X R0=0x%02X R1=0x%02X R4=0x%02X) | %s %d%%",
               g_cfg.pmuMode.c_str(), g_state.ip5306Ctl0, g_state.ip5306Ctl1, g_state.ip5306Read0,
               g_state.ip5306Read1, g_state.ip5306Read4,
               g_state.powerSource.c_str(), g_state.batteryPct);
      return true;
    }
  }
  return false;
}

static void initPMU() {
  const bool busIdle = recoverI2CBus();
  Wire.begin(I2C_SDA, I2C_SCL);
  Wire.setClock(100000); // 100 kHz recommended for IP5306-I2C stability
  Wire.setTimeOut(15);   // Cap I2C transaction timeout at 15ms to avoid 5.6s scan stalls
  delay(50);
  if (busIdle) {
    g_state.i2cFound = scanI2CBus();
  } else {
    g_state.i2cFound = "bus-low (SDA/SCL held LOW)";
  }
  logEvent("I2C", "Bus scan (SDA=%d SCL=%d): %s", I2C_SDA, I2C_SCL, g_state.i2cFound.c_str());

  // Probe GPIO 35 battery ADC divider (populated on T-Call v1.4 IP5306-20200811 / SIM800C / external divider)
  int adcMv = readBatteryAdcMv();
  g_state.adcBatMv = adcMv;
  g_state.adcBatValid = (adcMv >= 2600 && adcMv <= 4500);
  logEvent("ADC", "GPIO %d battery divider probe: %d mV (pin=%d mV, valid=%d)",
           BAT_ADC_PIN, adcMv, adcMv / 2, g_state.adcBatValid ? 1 : 0);

  if (probeAndInitI2cPmu(busIdle ? 3 : 1)) {
    return;
  }

  g_state.pmuType = g_state.adcBatValid ? "IP5306/Direct (ADC GPIO35)" : "Direct / SIM800 VBAT";
  g_state.pmuI2cOk = false;
  g_state.detectedRev = 0;
  if (g_state.adcBatValid) {
    g_state.batteryMv = adcMv;
    g_state.batteryPct = lipoMvToPct(adcMv);
    g_state.batteryPresent = true;
    g_state.usbPower = (adcMv >= 4160);
    g_state.batteryFull = g_state.usbPower && (adcMv >= 4210);
    g_state.charging = g_state.usbPower && !g_state.batteryFull;
    g_state.powerSource = g_state.batteryFull ? "USB (Full)" : (g_state.usbPower ? "USB (Charging)" : "Battery / Direct");
  } else {
    g_state.powerSource = "Battery / Direct";
  }
  logEvent("PMU", "No I2C PMU on 0x34/0x75 -> using %s", g_state.pmuType.c_str());
}

static bool readPMUBattery(bool trackTransitions) {
  bool readOk = false;

  if (g_state.pmuType.startsWith("AXP192")) {
    uint8_t r00 = 0, r01 = 0;
    if (readI2CRegSafe(AXP192_ADDR, 0x00, r00) && readI2CRegSafe(AXP192_ADDR, 0x01, r01)) {
      readOk = true;
      bool vbusPres = (r00 & 0x20) != 0;
      bool acinPres = (r00 & 0x80) != 0;
      g_state.usbPower       = vbusPres || acinPres;
      g_state.batteryPresent = (r01 & 0x20) != 0;
      g_state.charging       = (r01 & 0x40) != 0;

      uint8_t hi = 0, lo = 0;
      if (readI2CRegSafe(AXP192_ADDR, 0x78, hi) && readI2CRegSafe(AXP192_ADDR, 0x79, lo)) {
        uint16_t raw = ((uint16_t)hi << 4) | (lo & 0x0F);
        int mv = (int)(raw * 1.1f);
        if (g_state.batteryPresent && mv > 2400 && mv < 4500) {
          g_state.batteryMv  = mv;
          g_state.batteryPct = lipoMvToPct(mv);
        } else if (!g_state.batteryPresent) {
          g_state.batteryMv  = 0;
          g_state.batteryPct = 0;
        }
      }

      if (readI2CRegSafe(AXP192_ADDR, 0x5A, hi) && readI2CRegSafe(AXP192_ADDR, 0x5B, lo)) {
        uint16_t rawVbus = ((uint16_t)hi << 4) | (lo & 0x0F);
        g_state.vbusMv = (int)(rawVbus * 1.7f);
      }

      int chgMa = 0, disMa = 0;
      if (readI2CRegSafe(AXP192_ADDR, 0x7A, hi) && readI2CRegSafe(AXP192_ADDR, 0x7B, lo)) {
        uint16_t rawI = ((uint16_t)hi << 5) | (lo & 0x1F);
        chgMa = (int)(rawI * 0.5f);
      }
      if (readI2CRegSafe(AXP192_ADDR, 0x7C, hi) && readI2CRegSafe(AXP192_ADDR, 0x7D, lo)) {
        uint16_t rawI = ((uint16_t)hi << 5) | (lo & 0x1F);
        disMa = (int)(rawI * 0.5f);
      }
      g_state.batteryMa = chgMa - disMa;

      g_state.batteryFull = (g_state.usbPower && g_state.batteryPresent && !g_state.charging && g_state.batteryMv >= 4100);
      if (!g_state.batteryPresent) {
        g_state.powerSource = g_state.usbPower ? "USB Mains (No Battery)" : "Unknown";
      } else if (g_state.charging) {
        g_state.powerSource = "USB (Charging)";
      } else if (g_state.batteryFull) {
        g_state.powerSource = "USB (Full)";
      } else if (g_state.usbPower) {
        g_state.powerSource = "USB Mains";
      } else {
        g_state.powerSource = "Battery";
      }
    }
  } else if (g_state.pmuType.startsWith("IP5306 (v1.3)")) {
    uint8_t r70 = 0, r71 = 0, r78 = 0;
    if (readI2CRegSafe(IP5306_ADDR, IP5306_REG_READ0, r70) &&
        readI2CRegSafe(IP5306_ADDR, IP5306_REG_READ1, r71) &&
        readI2CRegSafe(IP5306_ADDR, IP5306_REG_READ4, r78)) {
      readOk = true;
      g_state.ip5306Read0 = r70;
      g_state.ip5306Read1 = r71;
      g_state.ip5306Read4 = r78;

      // Self-heal IP5306 control registers against expected active pmu_mode bits
      uint8_t ctl0 = 0, ctl1 = 0;
      const uint8_t expCtl0 = g_ip5306ChargerDesired ? 0x37U : 0x27U;
      const uint8_t expCtl1 = g_ip5306WantBoostAfterVin ? 0x05U : 0x01U;
      if (readI2CRegSafe(IP5306_ADDR, IP5306_REG_SYS_CTL0, ctl0) &&
          readI2CRegSafe(IP5306_ADDR, IP5306_REG_SYS_CTL1, ctl1)) {
        g_state.ip5306Ctl0 = ctl0;
        g_state.ip5306Ctl1 = ctl1;
        if ((ctl0 & 0x37U) != expCtl0 || (ctl1 & 0x05U) != expCtl1) {
          configureIP5306Ups(false);
          logEvent("PMU", "Re-applied IP5306 mode=%s registers (CTL0=0x%02X CTL1=0x%02X)",
                   g_cfg.pmuMode.c_str(), g_state.ip5306Ctl0, g_state.ip5306Ctl1);
        }
      }

      const bool isNoBatMode = (g_cfg.pmuMode == "no_battery");
      const bool isAutoMode  = (g_cfg.pmuMode == "auto" || g_cfg.pmuMode.isEmpty());
      const bool isCap80     = (g_cfg.pmuMode == "ups_80" || g_cfg.pmuMode == "ups_80_cold_reset");
      int adcMv = g_state.adcBatValid ? readBatteryAdcMv() : 0;
      if (adcMv >= 2600 && adcMv <= 4500) {
        g_state.adcBatMv = adcMv;
      }

      // Auto-detect hot-plugged battery when previously in no-battery state (instant for >=3450mV,
      // plus periodic 30m floating-pin re-probe in auto/cap80 to catch deeply discharged newly fitted cells)
      if (g_ip5306NoBatteryDetected && (isAutoMode || isCap80) && g_state.adcBatValid) {
        if (adcMv >= 3450) {
          g_ip5306NoBatteryDetected = false;
          logEvent("PMU", "Battery detected (%dmV) -> switching IP5306 out of no-battery mode", adcMv);
          configureIP5306Ups(false);
        } else if (millis() - g_lastIp5306NoBatReprobeMs >= 1800000UL) {
          configureIP5306Ups(true);
        }
      }

      if (isNoBatMode || (g_ip5306NoBatteryDetected && (isAutoMode || isCap80))) {
        g_state.usbPower       = true;
        g_state.batteryPresent = false;
        g_state.charging       = false;
        g_state.batteryFull    = false;
        g_state.batteryMv      = 0;
        g_state.batteryPct     = 0;
        g_state.powerSource    = "USB Mains (No Battery)";
      } else if (isCap80 && g_state.adcBatValid) {
        // Y3 & Y4: Software 80% charge cap with 10m minimum dwell and resting-OCV verification
        if (!g_ip5306ChargerDesired && adcMv < 3350) {
          g_ip5306NoBatteryDetected = true;
          logEvent("PMU", "Battery removed while in %s (%dmV) -> disabling charger",
                   g_cfg.pmuMode.c_str(), adcMv);
          configureIP5306Ups(false);
          g_state.usbPower       = true;
          g_state.batteryPresent = false;
          g_state.charging       = false;
          g_state.batteryFull    = false;
          g_state.batteryMv      = 0;
          g_state.batteryPct     = 0;
          g_state.powerSource    = "USB Mains (No Battery)";
        } else {
          unsigned long nowMs = millis();
          uint32_t dwellElapsed = (g_lastIp5306Cap80ToggleMs == 0)
                                      ? 600000UL
                                      : (uint32_t)(nowMs - g_lastIp5306Cap80ToggleMs);
          bool nextChg = g_ip5306ChargerDesired;
          int evalMv = adcMv;
          bool batteryUnpluggedNow = false;

          if (g_ip5306ChargerDesired) {
            // AB1 & AB2: IP5306 charges at ~4.20 V CV even with CHG_CTL0/CHG_CTL2 bits 1:0 = 00
            // (0x20 is the full-stop level, not a voltage ceiling), so never stop immediately on an
            // under-charge reading. Route all >=4020mV (post-dwell) or >=4120mV (during dwell)
            // readings through the 30s-throttled 250ms resting-OCV pause.
            uint32_t ocvElapsed = (g_lastIp5306OcvCheckMs == 0)
                                    ? 30000UL
                                    : (uint32_t)(nowMs - g_lastIp5306OcvCheckMs);
            pdu_core::Ip5306Cap80ChargeAction act =
                pdu_core::ip5306Cap80ChargeAction(adcMv, dwellElapsed, 600000UL, ocvElapsed, 30000UL);
            if (act == pdu_core::Ip5306Cap80ChargeAction::MeasureOcv) {
              g_lastIp5306OcvCheckMs = nowMs;
              uint8_t curCtl0 = g_state.ip5306Ctl0;
              writeI2CReg(IP5306_ADDR, IP5306_REG_SYS_CTL0, curCtl0 & (uint8_t)~0x10U);
              for (int i = 0; i < 5; i++) {
                feedWatchdog();
                delay(50);
              }
              evalMv = readBatteryAdcMv();
              if (pdu_core::isIp5306Cap80OcvDropUnplugged(evalMv)) {
                // AB2: Rail dropped below 3350 mV during the 250ms pause (battery unplugged while charging).
                // Let the full floating-connector probe decide instead of blindly restoring the charger.
                logEvent("PMU", "80%% resting check dropped to %dmV (<3350mV) -> re-probing battery presence", evalMv);
                configureIP5306Ups(true);
                if (g_ip5306NoBatteryDetected) {
                  batteryUnpluggedNow    = true;
                  g_state.usbPower       = true;
                  g_state.batteryPresent = false;
                  g_state.charging       = false;
                  g_state.batteryFull    = false;
                  g_state.batteryMv      = 0;
                  g_state.batteryPct     = 0;
                  g_state.powerSource    = "USB Mains (No Battery)";
                } else {
                  evalMv = g_state.adcBatMv;
                  nextChg = g_ip5306ChargerDesired;
                }
              } else {
                nextChg = pdu_core::ip5306NextChargerState(true, evalMv, true, dwellElapsed, 600000UL);
                if (nextChg) {
                  // Resting OCV still below threshold (was I_chg * R_int) -> immediately restore charger
                  writeI2CReg(IP5306_ADDR, IP5306_REG_SYS_CTL0, curCtl0 | 0x10U);
                }
              }
            }
          } else {
            nextChg = pdu_core::ip5306NextChargerState(false, adcMv, true, dwellElapsed, 600000UL);
          }

          if (!batteryUnpluggedNow) {
            if (nextChg != g_ip5306ChargerDesired) {
              g_ip5306ChargerDesired = nextChg;
              g_lastIp5306Cap80ToggleMs = nowMs;
              configureIP5306Ups(false);
              // Y3: Wait 25ms and re-read READ0 after re-enabling charger so bit 3 reflects live USB state
              if (nextChg) {
                delay(25);
                readI2CRegSafe(IP5306_ADDR, IP5306_REG_READ0, r70);
                g_state.ip5306Read0 = r70;
              }
              logEvent("PMU", "80%% charge cap (%s): %s at %dmV (OCV)",
                       g_cfg.pmuMode.c_str(), nextChg ? "resuming charge" : "pausing charge", evalMv);
            }

            bool usbPresent = true;
            if (g_ip5306ChargerDesired) {
              usbPresent = (r70 & 0x08U) != 0;
            } else if (g_ip5306WantBoostAfterVin) {
              // When Charger Enable=0, READ0 bit3 reads 0 even on USB; do a brief 25ms probe every 30s
              if (g_lastIp5306VinProbeMs == 0 || (nowMs - g_lastIp5306VinProbeMs >= 30000UL)) {
                g_lastIp5306VinProbeMs = nowMs;
                uint8_t curCtl0 = g_state.ip5306Ctl0;
                writeI2CReg(IP5306_ADDR, IP5306_REG_SYS_CTL0, curCtl0 | 0x10U);
                delay(25);
                uint8_t probeR0 = 0;
                if (readI2CRegSafe(IP5306_ADDR, IP5306_REG_READ0, probeR0)) {
                  usbPresent = (probeR0 & 0x08U) != 0;
                }
                writeI2CReg(IP5306_ADDR, IP5306_REG_SYS_CTL0, curCtl0 & (uint8_t)~0x10U);
              } else {
                usbPresent = g_state.usbPower;
              }
            }

            g_state.usbPower       = usbPresent;
            g_state.batteryPresent = true;
            g_state.batteryMv      = evalMv;
            g_state.batteryPct     = lipoMvToPct(evalMv);
            g_state.charging       = usbPresent && g_ip5306ChargerDesired;
            g_state.batteryFull    = usbPresent && !g_ip5306ChargerDesired;
            if (!usbPresent) {
              g_state.powerSource = "Battery";
            } else if (g_state.charging) {
              g_state.powerSource = "USB (Charging -> 80%)";
            } else {
              g_state.powerSource = "USB (80% Cap)";
            }
          }
        }
      } else {
        bool chgEn   = (r70 & 0x08) != 0; // Bit 3: VIN present / charger active
        bool chgFull = (r71 & 0x08) != 0; // Bit 3: Battery full flag
        int pct = 0;
        switch (r78 & 0xF0) {
          case 0x00: pct = 100; break;
          case 0x80: pct = 75;  break;
          case 0xC0: pct = 50;  break;
          case 0xE0: pct = 25;  break;
          default:   pct = 0;   break;
        }

        g_state.usbPower       = chgEn;
        g_state.batteryFull    = chgFull;
        g_state.charging       = chgEn && !chgFull;
        g_state.batteryPct     = pct;
        g_state.batteryPresent = (!chgEn) || (pct > 0) || chgFull;

        if (g_state.adcBatValid && adcMv >= 2600 && adcMv <= 4500) {
          g_state.batteryMv = adcMv;
        }

        if (g_state.charging) {
          g_state.powerSource = "USB (Charging)";
        } else if (g_state.usbPower && g_state.batteryFull) {
          g_state.powerSource = "USB (Full)";
        } else if (g_state.usbPower) {
          g_state.powerSource = "USB Mains";
        } else if (g_state.batteryFull) {
          g_state.powerSource = "Battery (Full)";
        } else {
          g_state.powerSource = "Battery";
        }
      }
    }
  } else if (g_state.adcBatValid) {
    int adcMv = readBatteryAdcMv();
    if (adcMv >= 2600 && adcMv <= 4500) {
      readOk = true;
      g_state.adcBatMv = adcMv;
      g_state.batteryMv = adcMv;
      g_state.batteryPct = lipoMvToPct(adcMv);
      g_state.batteryPresent = true;
      // Debounce USB loss/restore across 3 consecutive polls (~6s) to ignore GSM TX spikes
      if (adcMv >= 4180) {
        g_adcUsbLowStreak = 0;
        if (!g_state.usbPower) {
          g_adcUsbHighStreak++;
          if (g_adcUsbHighStreak >= 2) {
            g_state.usbPower = true;
            g_adcUsbHighStreak = 0;
          }
        }
      } else if (adcMv < 4120) {
        g_adcUsbHighStreak = 0;
        if (g_state.usbPower) {
          g_adcUsbLowStreak++;
          if (g_adcUsbLowStreak >= 3) {
            g_state.usbPower = false;
            g_adcUsbLowStreak = 0;
          }
        }
      } else {
        g_adcUsbLowStreak = 0;
        g_adcUsbHighStreak = 0;
      }
      // 30mV hysteresis prevents USB (Charging) <-> USB (Full) flapping from ADC jitter
      if (!g_state.usbPower) {
        g_state.batteryFull = false;
      } else if (adcMv >= 4210) {
        g_state.batteryFull = true;
      } else if (adcMv < 4180) {
        g_state.batteryFull = false;
      }
      g_state.charging = g_state.usbPower && !g_state.batteryFull;
      g_state.powerSource = g_state.batteryFull
          ? "USB (Full)"
          : (g_state.usbPower ? "USB (Charging)" : "Battery / Direct");
    }
  }

  if (!readOk) return false;

  if (!g_prevPowerStateInit) {
    g_prevPowerStateInit = true;
    g_prevUsbPower = g_state.usbPower;
    g_prevCharging = g_state.charging;
    return false;
  }

  bool changed = (g_state.usbPower != g_prevUsbPower) || (g_state.charging != g_prevCharging);
  if (changed && trackTransitions) {
    if (g_state.usbPower != g_prevUsbPower) {
      if (!g_state.usbPower) {
        logEvent("PWR", "USB power LOST -> switched to BATTERY (%d%%, %s)",
                 g_state.batteryPct, g_state.pmuType.c_str());
      } else {
        logEvent("PWR", "USB power RESTORED -> %s (%d%%)",
                 g_state.powerSource.c_str(), g_state.batteryPct);
      }
    } else {
      logEvent("PWR", "Battery state -> %s (%d%%)", g_state.powerSource.c_str(), g_state.batteryPct);
    }
    g_prevUsbPower = g_state.usbPower;
    g_prevCharging = g_state.charging;
  }
  return changed;
}

// ============================================================================
// SIM800 Line-Based AT & URC Engine (M1) + Battery-Safe Recovery (L3) + H3 PIN
// ============================================================================
static void enqueueUrcLine(const String& line) {
  if (line.isEmpty()) return;
  if (g_urcCount >= URC_QUEUE_SIZE) {
    g_urcHead = (g_urcHead + 1) % URC_QUEUE_SIZE;
    g_urcCount--;
  }
  int tail = (g_urcHead + g_urcCount) % URC_QUEUE_SIZE;
  g_urcQueue[tail] = line;
  g_urcCount++;
}

static String responsePrefixForCmd(const String& cmd) {
  if (!cmd.startsWith("AT+") && !cmd.startsWith("at+")) return "";
  int end = 3;
  while (end < (int)cmd.length() && isAlphaNumeric(cmd[end])) end++;
  if (end <= 3) return "";
  String pfx = "+" + cmd.substring(3, end) + ":";
  pfx.toUpperCase();
  return pfx;
}

static bool isUrcLine(const String& line, const String& expectedPrefix) {
  if (expectedPrefix.length() > 0 && line.length() >= expectedPrefix.length()) {
    String head = line.substring(0, expectedPrefix.length());
    head.toUpperCase();
    if (head == expectedPrefix) return false;  // Belongs to the active AT command
  }
  static const char* const kUrcs[] = {
    "RING", "+CLIP:", "+CMTI:", "+CMT:", "+CUSD:", "+CPIN:", "RDY",
    "Call Ready", "SMS Ready", "UNDER-VOLTAGE", "OVER-VOLTAGE",
    "NORMAL POWER DOWN", "*PSUTTZ:", "DST:", "+CTZV:", "+CIEV:", "+CFUN:"
  };
  for (const char* u : kUrcs) {
    if (line.startsWith(u)) return true;
  }
  return false;
}

// Drain pending SerialAT bytes into complete URC lines without discarding anything.
static void drainSerialUrcs() {
  while (SerialAT.available()) {
    char c = (char)SerialAT.read();
    if (c == '\r') continue;
    if (c == '\n') {
      g_urcPartialLine.trim();
      if (g_urcPartialLine.length() > 0) {
        enqueueUrcLine(g_urcPartialLine);
      }
      g_urcPartialLine = "";
    } else if (g_urcPartialLine.length() < 320) {
      g_urcPartialLine += c;
    }
  }
}

static bool g_serveWsDuringAt = false;

static String sendAT(const String& cmd, uint32_t timeoutMs = 2000,
                     const char* expected = "OK", bool trackFailStreak = true) {
  drainSerialUrcs();
  // N7: If a partial URC line was mid-flight, wait briefly for its newline before transmitting
  if (g_urcPartialLine.length() > 0) {
    unsigned long waitPartial = millis();
    while (g_urcPartialLine.length() > 0 && (millis() - waitPartial < 50UL)) {
      feedWatchdog();
      drainSerialUrcs();
      if (g_urcPartialLine.length() > 0) delay(2);
    }
    if (g_urcPartialLine.length() > 0) {
      g_urcPartialLine.trim();
      if (g_urcPartialLine.length() > 0) enqueueUrcLine(g_urcPartialLine);
      g_urcPartialLine = "";
    }
  }
  // N7: After a prior AT timeout, briefly absorb any late response before issuing a new command
  if (g_atDesynced && cmd.length() > 0) {
    g_atDesynced = false;
    unsigned long drainEnd = millis() + 120UL;
    while ((long)(millis() - drainEnd) < 0) {
      feedWatchdog();
      drainSerialUrcs();
      delay(5);
    }
  }
  if (cmd.length() > 0) {
    SerialAT.print(cmd);
    SerialAT.print("\r\n");
  }
  const String cmdPrefix = responsePrefixForCmd(cmd);
  const bool expectOk = (expected == nullptr || strcmp(expected, "OK") == 0);
  String resp;
  resp.reserve(256);
  String line;
  line.reserve(128);
  bool gotAnyResponse = false;
  bool gotTerminator = false;
  unsigned long start = millis();
  unsigned long lastWsServeMs = start;

  while (millis() - start < timeoutMs) {
    feedWatchdog();
    bool done = false;
    while (SerialAT.available()) {
      char c = (char)SerialAT.read();
      if (c == '\r') continue;
      if (c != '\n') {
        if (line.length() < 512) line += c;
        continue;
      }
      line.trim();
      if (line.length() == 0) {
        line = "";
        continue;
      }
      gotAnyResponse = true;

      if (line == "ERROR" || line.startsWith("+CME ERROR") || line.startsWith("+CMS ERROR")) {
        resp += line;
        resp += '\n';
        gotTerminator = true;
        done = true;
        break;
      }
      if (expectOk && line == "OK") {
        resp += "OK\n";
        gotTerminator = true;
        done = true;
        break;
      }
      if (!expectOk && expected && line.indexOf(expected) >= 0) {
        resp += line;
        resp += '\n';
        gotTerminator = true;
        done = true;
        break;
      }
      if (isUrcLine(line, cmdPrefix)) {
        enqueueUrcLine(line);
      } else {
        resp += line;
        resp += '\n';
      }
      line = "";
    }
    if (done) break;
    if (g_serveWsDuringAt && (millis() - lastWsServeMs >= 1000UL)) {
      lastWsServeMs = millis();
      wsPollIncoming();
    }
    delay(2);
  }
  // Keep any trailing unterminated fragment (e.g. partial line at timeout)
  line.trim();
  if (line.length() > 0) {
    gotAnyResponse = true;
    if (isUrcLine(line, cmdPrefix)) {
      enqueueUrcLine(line);
    } else {
      resp += line;
      resp += '\n';
    }
  }
  if (!gotTerminator && cmd.length() > 0) {
    g_atDesynced = true;
  }

  // Track UART responsiveness for Layer 2 Watchdog
  if (trackFailStreak && (cmd.startsWith("AT") || cmd.startsWith("at"))) {
    if (gotAnyResponse) {
      g_atFailStreak = 0;
      g_consecutiveHardResets = 0;
      g_lastModemOkMs = millis();
    } else {
      g_atFailStreak++;
      Serial.printf("[WDT-SIM800] AT timeout on '%s' (streak=%d)\n", cmd.c_str(), g_atFailStreak);
    }
  }
  return resp;
}

static void delayFeedWdt(uint32_t ms) {
  unsigned long start = millis();
  while (millis() - start < ms) {
    feedWatchdog();
    uint32_t rem = ms - (uint32_t)(millis() - start);
    delay(rem > 50 ? 50 : rem);
  }
}

void pulseSim800PwkeyPolarity(bool inverted) {
  Serial.printf("[SIM800] Pulsing PWKEY (GPIO %d, %s) for 1.2s...\n",
                MODEM_PWKEY, inverted ? "inverted LOW->HIGH->LOW" : "direct HIGH->LOW->HIGH");
  pinMode(MODEM_PWKEY, OUTPUT);
  if (inverted) {
    digitalWrite(MODEM_PWKEY, LOW);
    delayFeedWdt(150);
    digitalWrite(MODEM_PWKEY, HIGH);
    delayFeedWdt(1200);
    digitalWrite(MODEM_PWKEY, LOW);
  } else {
    digitalWrite(MODEM_PWKEY, HIGH);
    delayFeedWdt(250);
    digitalWrite(MODEM_PWKEY, LOW);
    delayFeedWdt(1200);
    digitalWrite(MODEM_PWKEY, HIGH);
  }
}

void pulseSim800Pwkey() {
  pulseSim800PwkeyPolarity(g_pwkeyInverted);
}

static bool probeModemAt(int maxAttempts, uint32_t perAttemptMs, uint32_t gapMs) {
  for (int i = 0; i < maxAttempts; i++) {
    String r = sendAT("AT", perAttemptMs, "OK", false);
    if (r.indexOf("OK") >= 0) {
      g_atFailStreak = 0;
      g_consecutiveHardResets = 0;
      g_lastModemOkMs = millis();
      return true;
    }
    if (gapMs > 0) delayFeedWdt(gapMs);
  }
  return false;
}

static bool tryAutobaudRecovery() {
  static const uint32_t kBauds[] = { 9600, 57600, 38400 };
  for (uint32_t baud : kBauds) {
    SerialAT.updateBaudRate(baud);
    delayFeedWdt(100);
    if (probeModemAt(3, 500, 100)) {
      logEvent("SIM800", "Recovered modem at %lu baud -> locking 115200 baud", (unsigned long)baud);
      sendAT("AT+IPR=115200", 1000, "OK", false);
      sendAT("AT&W", 1500, "OK", false);
      SerialAT.updateBaudRate(115200);
      delayFeedWdt(150);
      return probeModemAt(4, 500, 150);
    }
  }
  SerialAT.updateBaudRate(115200);
  delayFeedWdt(50);
  return false;
}

void hardResetSim800(const String& reason) {
  const bool wasCooldown = g_modemCooldownActive;
  if (g_modemCooldownActive) {
    g_modemCooldownActive = false;
    g_modemCooldownUntilMs = 0;
  }
  g_totalHardResets++;
  g_consecutiveHardResets++;
  g_lastWatchdogEvent = reason + " (Hard Reset #" + String(g_totalHardResets) + ")";
  Serial.printf("[WDT-SIM800] HARD RESET triggered: %s (consecutive=%d)\n",
                reason.c_str(), g_consecutiveHardResets);
  logEvent("WDT", "SIM800 hard reset #%lu: %s", (unsigned long)g_totalHardResets, reason.c_str());

  if (g_consecutiveHardResets > MAX_HARDRESETS_BEFORE_MCU) {
    Serial.println("[WDT-SIM800] Max consecutive SIM800 hard resets exceeded! Rebooting ESP32...");
    logEvent("WDT", "Max consecutive SIM800 hard resets exceeded -> rebooting ESP32");
    delay(200);
    ESP.restart();
  }

  // Graceful detach if UART is still alive (e.g. Layer 3 cellular reset)
  if (g_state.modemReady) {
    sendAT("AT+CPOWD=1", 1500, "POWER DOWN", false);
    delayFeedWdt(1200);
  }

  pinMode(MODEM_PWKEY, OUTPUT);
  pinMode(MODEM_RST, OUTPUT);
  pinMode(MODEM_POWER_ON, OUTPUT);

  // Full rail disconnect + hold MODEM_RST LOW for 3.0s so baseband resets even when a LiPo battery keeps VBAT energized
  digitalWrite(MODEM_POWER_ON, LOW);
  digitalWrite(MODEM_RST, LOW);
  digitalWrite(MODEM_PWKEY, LOW);
  delayFeedWdt(3000);
  digitalWrite(MODEM_RST, HIGH);
  delayFeedWdt(150);

  initPMU();
  initSim800Modem();
  if (wasCooldown) {
    g_modemRollbackClockStartMs = millis();
  }
}

// H3: Read SIM PIN1 attempts remaining via AT+SPIC (verified "+SPIC: 3,3,10,10" on SIM800L)
static int simPin1AttemptsLeft() {
  String r = sendAT("AT+SPIC", 1500);
  int p = r.indexOf("+SPIC:");
  if (p < 0) return -1;
  String sub = r.substring(p + 6);
  sub.trim();
  return sub.toInt();
}

// H3 & N12: Send stored SIM PIN when 3 attempts remain, or when 2 attempts remain AND the stored PIN
// differs from the SHA-256 hash of the previously rejected PIN (so a corrected PIN can recover the SIM).
static bool tryUnlockSim() {
  if (g_cfg.simPin.isEmpty()) return false;
  int left = simPin1AttemptsLeft();
  String curHash = sha256HexStr(g_cfg.simPin);
  g_prefs.begin("tcall_cfg", true);
  String badHash = g_prefs.getString("pin_bad", "");
  g_prefs.end();

  bool allowAttempt = (left == 3) || (left == 2 && badHash.length() > 0 && curHash != badHash);
  if (!allowAttempt) {
    logEvent("SIM", "Auto-PIN skipped to avoid PUK lock (PIN1 attempts left: %d)", left);
    g_lastWatchdogEvent = "SIM PIN auto-unlock paused (attempts left: " + String(left) + ")";
    return false;
  }
  logEvent("SIM", "Unlocking SIM PIN (%d attempts available)...", left);
  String r = sendAT(String("AT+CPIN=\"") + g_cfg.simPin + "\"", 5000);
  if (r.indexOf("OK") < 0) {
    g_prefs.begin("tcall_cfg", false);
    g_prefs.putString("pin_bad", curHash);
    g_prefs.end();
    logEvent("SIM", "SIM rejected stored PIN; halted auto-attempts until a new PIN is saved");
    g_lastWatchdogEvent = "SIM rejected stored PIN (auto-unlock halted)";
    return false;
  }
  if (badHash.length() > 0) {
    g_prefs.begin("tcall_cfg", false);
    g_prefs.remove("pin_bad");
    g_prefs.end();
  }
  delayFeedWdt(1500);
  logEvent("SIM", "SIM PIN accepted");
  return true;
}

static void applySimSmsSettings() {
  sendAT("AT+CMGF=0", 1500);
  String rCscs = sendAT("AT+CSCS=\"UCS2\"", 1500);
  String rCpms = sendAT("AT+CPMS=\"SM\",\"SM\",\"SM\"", 2500);
  sendAT("AT+CNMI=2,1,0,0,0", 1500);
  sendAT("AT+CLIP=1", 1000);
  if (rCscs.indexOf("OK") >= 0 && rCpms.indexOf("OK") >= 0 && rCpms.indexOf("ERROR") < 0) {
    g_simSmsConfigured = true;
    logEvent("SIM800", "Applied SIM SMS config (CMGF=0, CSCS=UCS2, CPMS=SM, CNMI=2,1,0,0,0)");
  }
}

// v2.9.12 (Z2): Send an AT+COPS write command and wait up to 120s (SIM800 V1.12 spec maximum)
// for a final OK/ERROR/+CME ERROR terminator. Callers must only issue follow-up AT+COPS writes
// when outGotFinal is true so commands never overlap on the modem UART.
static bool sendCopsWriteWaitFinal(const String& cmd, bool& outGotFinal) {
  const bool prevDefer = g_deferCommands;
  g_deferCommands = true;
  g_serveWsDuringAt = true;
  String r = sendAT(cmd, 120000UL, "OK", false);
  g_serveWsDuringAt = false;
  g_deferCommands = prevDefer;
  bool ok = (r == "OK\n" || r.endsWith("\nOK\n"));
  bool err = (r.indexOf("ERROR") >= 0);
  outGotFinal = (ok || err);
  return ok;
}

// v2.9.12 (Z2): Ensure SIM800 is in automatic selection mode (+COPS: 0) at boot / resume.
// Restores ANY non-zero COPS mode (1=manual, 2=deregistered, 3, 4) since SIM800 AUTO_SAVE persists it in NVRAM.
static void ensureCopsAutoModeIfStuck(const char* context) {
  String copsResp = sendAT("AT+COPS?", 1500);
  std::string copsStr(copsResp.c_str(), copsResp.length());
  if (pdu_core::isCopsModeNonAuto(copsStr)) {
    int mode = pdu_core::parseCopsMode(copsStr);
    logEvent("SIM800", "Non-automatic COPS mode=%d detected (%s) -> restoring AT+COPS=0 (up to 120s)",
             mode, context);
    bool gotFinal = false;
    bool ok = sendCopsWriteWaitFinal("AT+COPS=0", gotFinal);
    if (gotFinal) {
      sendAT("AT+COPS=3,0", 2000, "OK", false);
    } else {
      logEvent("SIM800", "AT+COPS=0 timed out without final result (%s); skipping follow-up write", context);
    }
    (void)ok;
  }
}

void initSim800Modem() {
  Serial.println("[SIM800] Powering up modem on T-Call Relay...");
  g_simSmsConfigured = false;
  pinMode(MODEM_PWKEY, OUTPUT);
  pinMode(MODEM_RST, OUTPUT);
  pinMode(MODEM_POWER_ON, OUTPUT);
  pinMode(LED_GPIO, OUTPUT);

  digitalWrite(MODEM_RST, HIGH);
  digitalWrite(MODEM_POWER_ON, HIGH);
  SerialAT.begin(115200, SERIAL_8N1, MODEM_RX, MODEM_TX);
  delayFeedWdt(300);

  // Step 0 (battery-safe): Probe AT FIRST before pulsing RST/PWKEY so an already-running
  // SIM800L kept alive by a LiPo battery is not toggled OFF by an unnecessary PWKEY pulse.
  bool synced = probeModemAt(3, 500, 150);
  if (synced) {
    logEvent("SIM800", "Modem already awake on UART (skipped PWRKEY toggle)");
  }

  // Step 1 (N5): Hardware reset + deterministic inverted NPN PWRKEY pulse + AT settle wait.
  // Both T-Call v1.3 & v1.4 drive PWRKEY via an NPN transistor (idle LOW -> HIGH 1.2s -> LOW),
  // so we never flip polarity on slow boots.
  if (!synced) {
    digitalWrite(MODEM_RST, LOW);
    delayFeedWdt(260);
    digitalWrite(MODEM_RST, HIGH);
    delayFeedWdt(300);
    pulseSim800PwkeyPolarity(g_pwkeyInverted);
    delayFeedWdt(2500);
    synced = probeModemAt(10, 600, 250);
  }

  // Step 2: Autobaud / non-115200 recovery fallback (persists AT+IPR=115200 & AT&W only when needed)
  if (!synced) {
    synced = tryAutobaudRecovery();
  }

  g_state.modemReady = synced;
  g_lastModemInitDoneMs = millis();
  if (!synced) {
    Serial.println("[SIM800] WARNING: Modem did not respond to initial AT sync");
    logEvent("SIM800", "Modem did not respond after PWRKEY & autobaud probes");
    return;
  }

  // N4: Configure runtime profile without wearing modem NVRAM
  sendAT("ATE0", 1000);            // Disable command echo
  sendAT("AT+CMEE=2", 1000);       // Verbose error reporting
  sendAT("AT+CLTS=1", 1000);       // Enable NITZ cellular network time sync
  sendAT("AT+CSCLK=0", 1000);      // Keep SIM800 awake (prevent IP5306 light-load shutoff)

  // R10: Modems left in factory autobaud (+IPR: 0) never emit unsolicited 'RDY' on silent restart.
  // Check once and persist fixed 115200 baud only when +IPR reports 0.
  String iprResp = sendAT("AT+IPR?", 1000);
  int iprPos = iprResp.indexOf("+IPR:");
  if (iprPos >= 0) {
    int lineEnd = iprResp.indexOf('\n', iprPos);
    String iprVal = (lineEnd > iprPos) ? iprResp.substring(iprPos + 5, lineEnd) : iprResp.substring(iprPos + 5);
    iprVal.trim();
    if (iprVal == "0") {
      sendAT("AT+IPR=115200", 1000);
      sendAT("AT&W", 1500);
      logEvent("SIM800", "Saved fixed 115200 baud (was autobaud) so restarts report RDY");
    }
  }

  // Check SIM PIN state (retry briefly if SIM is still warming up)
  String cpin;
  for (int i = 0; i < 4; i++) {
    cpin = sendAT("AT+CPIN?", 2000);
    if (cpin.indexOf("+CPIN:") >= 0) break;
    delayFeedWdt(350);
  }
  if (cpin.indexOf("SIM PIN") >= 0 && g_cfg.simPin.length() > 0) {
    g_pinTriedThisEpisode = true;
    if (tryUnlockSim()) {
      cpin = sendAT("AT+CPIN?", 2000);
    }
  }

  // PDU mode (0) for full UCS-2 + Multipart SMS support
  if (cpin.indexOf("READY") >= 0) {
    applySimSmsSettings();
    ensureCopsAutoModeIfStuck("boot");
  } else {
    sendAT("AT+CMGF=0", 1500);
    sendAT("AT+CNMI=2,1,0,0,0", 1500);
    sendAT("AT+CLIP=1", 1000);
  }

  refreshModemTelemetry();
  g_lastModemInitDoneMs = millis();
  Serial.printf("[SIM800] Ready! CPIN=%s IMSI=%s IMEI=%s ICCID=%s Carrier=%s CSQ=%d (%d dBm)\n",
                g_state.cpinStatus.c_str(), g_state.imsi.c_str(), g_state.imei.c_str(),
                g_state.iccid.c_str(), g_state.carrier.c_str(), g_state.csq, g_state.dbm);
}

// General single-line text token helper (e.g. ATI model string), skipping URC prefixes
static String extractSingleLineToken(const String& resp) {
  int pos = 0;
  while (pos < (int)resp.length()) {
    int nl = resp.indexOf('\n', pos);
    if (nl < 0) nl = resp.length();
    String line = resp.substring(pos, nl);
    line.trim();
    pos = nl + 1;
    if (line.length() == 0 || line == "OK" || line.startsWith("AT") ||
        line.startsWith("+") || line.startsWith("*")) {
      continue;
    }
    return line;
  }
  return "";
}

// L1: Strict digit-only token extraction so URC lines (*PSUTTZ:, UNDER-VOLTAGE, etc.)
// can never pollute IMEI, IMSI, or ICCID.
static String extractDigitToken(const String& resp, int minLen, int maxLen, bool allowHex = false) {
  int pos = 0;
  while (pos < (int)resp.length()) {
    int nl = resp.indexOf('\n', pos);
    if (nl < 0) nl = resp.length();
    String line = resp.substring(pos, nl);
    line.trim();
    pos = nl + 1;
    if (line.length() < (unsigned int)minLen || line.length() > (unsigned int)maxLen) continue;
    bool valid = true;
    for (size_t i = 0; i < line.length(); i++) {
      char c = line[i];
      bool okChar = isDigit(c) || (allowHex && ((c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f')));
      if (!okChar) { valid = false; break; }
    }
    if (valid) return line;
  }
  return "";
}

static unsigned long g_lastSlowModemPollMs = 0;
#define SLOW_MODEM_POLL_INTERVAL_MS  120000UL  // P2: Slow AT telemetry (COPS/CCLK/CPMS/CBC) every 2 min

void refreshModemTelemetry(bool full) {
  readPMUBattery();

  if (g_modemCooldownActive) {
    g_state.modemReady     = false;
    g_state.cellRegistered = false;
    g_state.cpinStatus     = "COOLDOWN";
    g_state.carrier        = "";
    g_state.cregRaw        = "0,0";
    g_state.csq            = 0;
    g_state.dbm            = -113;
    g_simSmsConfigured     = false;
    applyDhcpHostname(true);
    return;
  }

  String atResp = sendAT("AT", 1000);
  g_state.modemReady = (atResp.indexOf("OK") >= 0);
  if (!g_state.modemReady) {
    if (g_state.cpinStatus != "MODEM_NO_RESPONSE") {
      g_state.cpinStatus = "MODEM_NO_RESPONSE";
    }
    g_simSmsConfigured = false;
    if (g_lastReportedCpin.length() > 0 && g_lastReportedCpin != g_state.cpinStatus) {
      g_lastReportedCpin = g_state.cpinStatus;
      g_cpinChangedAlert = true;
    }
    return;
  }

  // CPIN status
  String prevCpin = g_state.cpinStatus;
  String cpin = sendAT("AT+CPIN?", 1500);
  int cpinIdx = cpin.indexOf("+CPIN:");
  if (cpinIdx >= 0) {
    int eol = cpin.indexOf('\n', cpinIdx);
    String st = cpin.substring(cpinIdx + 6, eol > cpinIdx ? eol : cpin.length());
    st.trim();
    g_state.cpinStatus = st;
  } else if (cpin.indexOf("ERROR") >= 0) {
    g_state.cpinStatus = "NO_SIM_OR_ERROR";
  }

  if (g_state.cpinStatus != prevCpin && prevCpin != "UNKNOWN") {
    logEvent("SIM", "SIM CPIN changed: %s -> %s", prevCpin.c_str(), g_state.cpinStatus.c_str());
    g_lastReportedCpin = g_state.cpinStatus;
    g_cpinChangedAlert = true;
  } else if (g_lastReportedCpin.isEmpty()) {
    g_lastReportedCpin = g_state.cpinStatus;
  }

  if (g_state.cpinStatus != "READY") {
    g_simSmsConfigured = false;
    if (cpin.indexOf("NOT INSERTED") >= 0 || cpin.indexOf("SIM PIN") >= 0 || cpin.indexOf("SIM PUK") >= 0) {
      g_state.imsi = "";
      g_state.iccid = "";
    }
  } else if (!g_simSmsConfigured) {
    applySimSmsSettings();
  }

  // L1: IMEI is strictly 15 digits; IMSI is strictly 6-15 digits; ICCID is 18-22 hex/digits
  if (g_state.imei.isEmpty()) {
    String r = sendAT("AT+GSN", 1500);
    String token = extractDigitToken(r, 15, 15, false);
    if (token.length() == 15) g_state.imei = token;
  }
  if (g_state.imsi.isEmpty() && g_state.cpinStatus == "READY") {
    for (int attempt = 0; attempt < 3 && g_state.imsi.isEmpty(); attempt++) {
      String r = sendAT("AT+CIMI", 1500);
      String token = extractDigitToken(r, 6, 15, false);
      if (token.length() >= 6) {
        g_state.imsi = token;
      } else {
        delayFeedWdt(250);
      }
    }
  }
  if (g_state.iccid.isEmpty() && g_state.cpinStatus == "READY") {
    String r = sendAT("AT+CCID", 1500);
    int idx = r.indexOf("+CCID:");
    String candidate;
    if (idx >= 0) {
      int eol = r.indexOf('\n', idx);
      candidate = r.substring(idx + 6, eol > idx ? eol : r.length());
      candidate.replace("\"", "");
      candidate.trim();
    } else {
      candidate = r;
    }
    String token = extractDigitToken(candidate, 18, 22, true);
    if (token.length() >= 18) g_state.iccid = token;
  }

  // Network registration (CREG)
  String creg = sendAT("AT+CREG?", 1500);
  int cregIdx = creg.indexOf("+CREG:");
  if (cregIdx >= 0) {
    int eol = creg.indexOf('\n', cregIdx);
    String sub = creg.substring(cregIdx + 6, eol > cregIdx ? eol : creg.length());
    sub.trim();
    g_state.cregRaw = sub;
    int comma = sub.indexOf(',');
    int stat = (comma >= 0) ? sub.substring(comma + 1).toInt() : sub.toInt();
    g_state.cellRegistered = (stat == 1 || stat == 5);
    if (g_state.cellRegistered) {
      g_lastCellRegMs = millis();
      g_cellResetBackoffMs = CELL_UNREG_RESET_MS;
    }
  }

  // Signal Quality (CSQ)
  String csqResp = sendAT("AT+CSQ", 1500);
  int csqIdx = csqResp.indexOf("+CSQ:");
  if (csqIdx >= 0) {
    String sub = csqResp.substring(csqIdx + 5);
    sub.trim();
    int comma = sub.indexOf(',');
    if (comma > 0) {
      int csq = sub.substring(0, comma).toInt();
      g_state.csq = csq;
      g_state.dbm = (csq >= 0 && csq <= 31) ? (-113 + (csq * 2)) : -113;
    }
  }

  // P2: Fast 15s telemetry stops here unless a full refresh or 2-minute slow-poll window is due
  unsigned long nowSlow = millis();
  bool needSlow = full || (g_lastSlowModemPollMs == 0) ||
                  (nowSlow - g_lastSlowModemPollMs >= SLOW_MODEM_POLL_INTERVAL_MS) ||
                  (g_state.cellRegistered && g_state.carrier.isEmpty()) ||
                  (g_state.cpinStatus == "READY" && g_state.simTotal == 0) ||
                  !isSystemTimeValid();
  if (!needSlow) {
    applyDhcpHostname(true);
    return;
  }
  g_lastSlowModemPollMs = nowSlow;

  // Carrier Name (COPS)
  String copsResp = sendAT("AT+COPS?", 1500);
  int q1 = copsResp.indexOf('"');
  int q2 = copsResp.indexOf('"', q1 + 1);
  if (q1 >= 0 && q2 > q1) {
    g_state.carrier = copsResp.substring(q1 + 1, q2);
  } else if (!g_state.cellRegistered) {
    g_state.carrier = "";
  }

  // Cellular RTC Clock (AT+CCLK?) + L7 fallback system clock sync when NTP has not synced
  String cclkResp = sendAT("AT+CCLK?", 1200);
  int cclkQ1 = cclkResp.indexOf('"');
  int cclkQ2 = cclkResp.indexOf('"', cclkQ1 + 1);
  if (cclkQ1 >= 0 && cclkQ2 > cclkQ1) {
    g_state.modemClock = cclkResp.substring(cclkQ1 + 1, cclkQ2);
    if (!isSystemTimeValid()) {
      syncClockFromModemCclk(g_state.modemClock);
    }
  }

  // SIM Storage capacity (CPMS)
  String cpmsResp = sendAT("AT+CPMS?", 1500);
  int cpmsIdx = cpmsResp.indexOf("+CPMS:");
  if (cpmsIdx >= 0) {
    String sub = cpmsResp.substring(cpmsIdx + 6);
    int c1 = sub.indexOf(',');
    int c2 = sub.indexOf(',', c1 + 1);
    int c3 = sub.indexOf(',', c2 + 1);
    if (c1 > 0 && c2 > c1 && c3 > c2) {
      g_state.simUsed  = sub.substring(c1 + 1, c2).toInt();
      g_state.simTotal = sub.substring(c2 + 1, c3).toInt();
    }
  }

  // SIM800 VBAT rail via AT+CBC (kept separate so it never overwrites PMU battery/charging telemetry)
  String cbcResp = sendAT("AT+CBC", 1500);
  int cbcIdx = cbcResp.indexOf("+CBC:");
  if (cbcIdx >= 0) {
    String sub = cbcResp.substring(cbcIdx + 5);
    int c1 = sub.indexOf(',');
    int c2 = sub.indexOf(',', c1 + 1);
    if (c1 > 0 && c2 > c1) {
      int bcs = sub.substring(0, c1).toInt();
      int bcl = sub.substring(c1 + 1, c2).toInt();
      (void)bcl;
      int mv  = sub.substring(c2 + 1).toInt();
      if (mv > 2500) {
        g_state.simVbatMv = mv;
        if (!g_state.pmuI2cOk && !g_state.adcBatValid) {
          g_state.batteryMv      = mv;
          g_state.batteryPct     = lipoMvToPct(mv);
          g_state.charging       = (bcs == 1);
          g_state.batteryFull    = (bcs == 2);
          g_state.usbPower       = (bcs == 1 || bcs == 2);
          g_state.batteryPresent = true;
          g_state.powerSource    = (bcs == 1) ? "USB (Charging)" : ((bcs == 2) ? "USB (Full)" : "Battery / Direct");
        }
      }
    }
  }
  applyDhcpHostname(true);
}

// ============================================================================
// Watchdog Supervisor (Layers 2, 3 & 3b)
// ============================================================================
static void runModemWatchdogSupervisor() {
  if (g_modemCooldownActive) return;
  unsigned long now = millis();

  // Layer 2: SIM800 UART Liveness Watchdog (N5: deterministic PWRKEY polarity, never flip in Layer 2)
  if (g_atFailStreak >= AT_FAIL_HARDRESET_THRESH) {
    hardResetSim800("SIM800 UART Unresponsive (" + String(g_atFailStreak) + " AT timeouts)");
    g_atFailStreak = 0;
    return;
  } else if (g_atFailStreak == AT_FAIL_PWKEY_THRESHOLD) {
    g_lastWatchdogEvent = "SIM800 No Response -> PWKEY Wake Recovery";
    logEvent("WDT", "AT streak=%d -> trying PWKEY wake recovery", g_atFailStreak);
    pulseSim800PwkeyPolarity(g_pwkeyInverted);
    delayFeedWdt(2500);
    if (probeModemAt(6, 600, 250)) {
      initSim800Modem();
      g_atFailStreak = 0;
    }
    return;
  }

  // Layer 3b (H3): SIM not READY recovery (auto-unlock SIM PIN safely, backoff reset on contact glitch)
  if (g_state.modemReady && g_state.cpinStatus != "READY") {
    if (g_simNotReadySinceMs == 0) g_simNotReadySinceMs = now;
    if (g_state.cpinStatus.indexOf("SIM PIN") >= 0) {
      if (!g_pinTriedThisEpisode) {
        g_pinTriedThisEpisode = true;
        if (tryUnlockSim()) {
          refreshModemTelemetry();
        }
      }
    } else if (g_state.cpinStatus.indexOf("PUK") < 0 &&
               (now - g_simNotReadySinceMs > g_simResetBackoffMs)) {
      g_simNotReadySinceMs = now;
      g_simResetBackoffMs = (g_simResetBackoffMs >= 1800000UL) ? 3600000UL : (g_simResetBackoffMs * 2UL);
      hardResetSim800("SIM not READY (CPIN=" + g_state.cpinStatus + ")");
      return;
    }
  } else if (g_state.cpinStatus == "READY") {
    g_simNotReadySinceMs = 0;
    g_simResetBackoffMs = 180000UL;
    g_pinTriedThisEpisode = false;
  }

  // Layer 3 (N17): Cellular Registration Watchdog with doubling backoff (3m -> 6m -> 12m -> ... -> 60m)
  if (g_state.modemReady && g_state.cpinStatus == "READY" && !g_state.cellRegistered) {
    if (g_lastCellRegMs == 0) {
      g_lastCellRegMs = now;
    } else if (now - g_lastCellRegMs > g_cellResetBackoffMs) {
      g_totalCellResets++;
      g_lastCellRegMs = now;
      uint32_t waitedMin = g_cellResetBackoffMs / 60000UL;
      g_cellResetBackoffMs = (g_cellResetBackoffMs >= 1800000UL) ? 3600000UL : (g_cellResetBackoffMs * 2UL);
      if (g_state.cregRaw.endsWith(",3") && g_cellResetBackoffMs > 720000UL) g_cellResetBackoffMs = 720000UL;
      if (g_totalCellResets % 2 == 1) {
        // v2.9.12 (Z2): First restore automatic mode if AT+COPS? reports ANY non-zero mode (1, 2, 3, 4)
        // or if CREG has stayed idle (,0) for the full watchdog period. For CREG=*,3 (Registration Denied),
        // read SIM EF_AD (0x6FAD) for exact 2-/3-digit MNC length, try AT+COPS=4,2,"<plmn>" with 120s wait,
        // and only send follow-up AT+COPS=0 / AT+COPS=3,0 after an explicit final result (no overlap).
        String curCops = sendAT("AT+COPS?", 1500);
        std::string curCopsStr(curCops.c_str(), curCops.length());
        const bool copsNonAuto = pdu_core::isCopsModeNonAuto(curCopsStr);
        std::string homePlmn;
        if (g_state.cregRaw.endsWith(",3") && !copsNonAuto) {
          String efAdResp = sendAT("AT+CRSM=176,28589,0,0,4", 2000, "OK", false);
          int mncLen = pdu_core::parseSimMncLengthFromEfAd(std::string(efAdResp.c_str(), efAdResp.length()));
          homePlmn = pdu_core::extractHomePlmn(std::string(g_state.imsi.c_str(), g_state.imsi.length()), mncLen);
        }
        if (copsNonAuto || g_state.cregRaw.endsWith(",0")) {
          int curMode = pdu_core::parseCopsMode(curCopsStr);
          g_lastWatchdogEvent = "Non-auto COPS/Idle CREG (" + g_state.cregRaw + ", mode=" + String(curMode) + ") >" + String(waitedMin) + "m -> AT+COPS=0";
          logEvent("WDT", "Cellular CREG=%s (copsMode=%d) >%lum -> restoring AT+COPS=0 (up to 120s)",
                   g_state.cregRaw.c_str(), curMode, (unsigned long)waitedMin);
          bool gotFinal = false;
          sendCopsWriteWaitFinal("AT+COPS=0", gotFinal);
          if (gotFinal) {
            sendAT("AT+COPS=3,0", 2000, "OK", false);
          } else {
            logEvent("WDT", "AT+COPS=0 timed out without final result; skipping follow-up write");
          }
          delayFeedWdt(2000);
          refreshModemTelemetry();
        } else if (g_state.cregRaw.endsWith(",3") && !homePlmn.empty()) {
          g_lastWatchdogEvent = "CREG Denied (0,3) >" + String(waitedMin) + "m -> Home PLMN " + String(homePlmn.c_str()) + " (auto-fallback)";
          logEvent("WDT", "Cellular CREG=%s >%lum -> AT+COPS=4,2,\"%s\" (up to 120s)",
                   g_state.cregRaw.c_str(), (unsigned long)waitedMin, homePlmn.c_str());
          bool gotFinal = false;
          bool ok = sendCopsWriteWaitFinal(String("AT+COPS=4,2,\"") + String(homePlmn.c_str()) + "\"", gotFinal);
          if (gotFinal && !ok) {
            sendCopsWriteWaitFinal("AT+COPS=0", gotFinal);
          }
          if (gotFinal) {
            sendAT("AT+COPS=3,0", 2000, "OK", false);
          } else {
            logEvent("WDT", "AT+COPS=4 timed out without final result; skipping follow-up write");
          }
          delayFeedWdt(2000);
          refreshModemTelemetry();
        } else {
          g_lastWatchdogEvent = "Cellular Unregistered >" + String(waitedMin) + "m -> AT+CFUN=1,1 Radio Reset";
          logEvent("WDT", "Cellular unregistered >%lum -> AT+CFUN=1,1 (next backoff %lum)",
                   (unsigned long)waitedMin, (unsigned long)(g_cellResetBackoffMs / 60000UL));
          sendAT("AT+CFUN=1,1", 5000);
          delayFeedWdt(4000);
          initSim800Modem();
        }
      } else {
        hardResetSim800("Cellular Unregistered >" + String(waitedMin) + "m (CREG=" + g_state.cregRaw + ")");
      }
    }
  }
}

// ============================================================================
// PDU Encoding & Decoding Helpers (backed by host-tested/fuzzed pdu_core.h)
// ============================================================================
// I1 & M8: Outbound SMS uses GSM-7 (160/153 septets, DCS 00) whenever possible,
// falling back safely to UCS-2 (70/67 units, DCS 08) without splitting surrogate pairs,
// capped at 10 parts with partial TPMRs preserved on mid-batch failure.
bool sendSmsPdu(const String& recipient, const String& text, String& outError,
                JsonArray* outTpmrs, SmsSendMeta* outMeta) {
  uint8_t refNum = g_multipartRef++;
  pdu_core::SubmitPduBatch batch;
  if (!pdu_core::buildSubmitPdus(std::string(recipient.c_str(), recipient.length()),
                                 std::string(text.c_str(), text.length()),
                                 refNum, batch, 10)) {
    outError = String(batch.error.c_str());
    return false;
  }

  const size_t totalParts = batch.fullPdus.size();
  if (outMeta) {
    outMeta->plannedParts = totalParts;
    outMeta->useGsm7      = batch.useGsm7;
  }
  std::string maskedRecipient = pdu_core::maskPhoneForLog(std::string(recipient.c_str(), recipient.length()));
  logEvent("SMS", "Sending %u-part %s SMS to %s (ref=%u)",
           (unsigned)totalParts, batch.useGsm7 ? "GSM-7" : "UCS-2",
           maskedRecipient.c_str(), (unsigned)refNum);

  // Ensure PDU mode is active before transmitting
  sendAT("AT+CMGF=0", 1000);

  for (size_t idx = 0; idx < totalParts; idx++) {
    feedWatchdog();
    int tpduByteLen = batch.tpduByteLens[idx];
    const String fullPdu(batch.fullPdus[idx].c_str());

    // N7: Never discard pending UART URCs; feed URC queue while waiting for '>' and '+CMGS:'
    drainSerialUrcs();
    SerialAT.printf("AT+CMGS=%d\r\n", tpduByteLen);

    String promptResp;
    String promptLine;
    unsigned long start = millis();
    bool gotPrompt = false;
    bool promptErr = false;
    while (millis() - start < 5000) {
      feedWatchdog();
      while (SerialAT.available()) {
        char c = (char)SerialAT.read();
        if (c == '>') {
          gotPrompt = true;
          break;
        }
        if (c == '\r') continue;
        if (c == '\n') {
          promptLine.trim();
          if (promptLine.length() > 0) {
            if (isUrcLine(promptLine, "+CMGS:")) {
              enqueueUrcLine(promptLine);
            } else {
              promptResp += promptLine + "\n";
              if (promptLine == "ERROR" || promptLine.startsWith("+CMS ERROR") || promptLine.startsWith("+CME ERROR")) {
                promptErr = true;
              }
            }
          }
          promptLine = "";
        } else if (promptLine.length() < 256) {
          promptLine += c;
        }
      }
      if (gotPrompt || promptErr) break;
      delay(5);
    }
    if (!gotPrompt) {
      SerialAT.write(0x1B); // ESC: abort pending AT+CMGS input mode
      delayFeedWdt(200);
      drainSerialUrcs();
      sendAT("AT", 1000);
      promptResp.trim();
      outError = "SIM800 did not return '>' prompt: " + promptResp;
      return false;
    }

    SerialAT.print(fullPdu);
    SerialAT.write(0x1A); // Ctrl+Z

    String sendResp;
    String sendLine;
    start = millis();
    bool sentOk = false;
    bool gotCmgs = false;
    bool sendErr = false;
    while (millis() - start < 25000) {
      feedWatchdog();
      while (SerialAT.available()) {
        char c = (char)SerialAT.read();
        if (c == '\r') continue;
        if (c != '\n') {
          if (sendLine.length() < 256) sendLine += c;
          continue;
        }
        sendLine.trim();
        if (sendLine.length() == 0) { sendLine = ""; continue; }
        if (isUrcLine(sendLine, "+CMGS:")) {
          enqueueUrcLine(sendLine);
        } else {
          sendResp += sendLine + "\n";
          if (sendLine.startsWith("+CMGS:")) gotCmgs = true;
          if (sendLine == "OK" && gotCmgs) {
            sentOk = true;
            sendLine = "";
            break;
          }
          if (sendLine == "ERROR" || sendLine.startsWith("+CMS ERROR") || sendLine.startsWith("+CME ERROR")) {
            sendErr = true;
            sendLine = "";
            break;
          }
        }
        sendLine = "";
      }
      if (sentOk || sendErr) break;
      delay(10);
    }
    if (!sentOk) {
      sendResp.trim();
      if (!sendErr) g_atDesynced = true;
      outError = sendErr ? ("CMGS failed: " + sendResp) : ("CMGS timeout (delivery status unknown): " + sendResp);
      return false;
    }
    if (outTpmrs) {
      int idx = sendResp.indexOf("+CMGS:");
      int tpmr = -1;
      if (idx >= 0) {
        String sub = sendResp.substring(idx + 6);
        sub.trim();
        tpmr = sub.toInt();
      }
      outTpmrs->add(tpmr);
    }
  }
  return true;
}

static bool decodeDeliverPdu(const String& pdu, String& outSender, String& outText,
                             String& outUdh, String& outSmsc, String& outSentAt) {
  pdu_core::DecodedPdu d;
  if (!pdu_core::decodeDeliverPdu(std::string(pdu.c_str(), pdu.length()), d)) {
    outSender = "";
    outText = "";
    outUdh = "";
    outSmsc = "";
    outSentAt = "";
    return false;
  }
  if (d.compressedDcs) {
    logEvent("SMS", "Warning: compressed DCS 0x%02X decoded as uncompressed", d.dcs);
  }
  outSender = String(d.sender.c_str());
  outText   = String(d.text.c_str());
  outUdh    = String(d.udh.c_str());
  outSmsc   = String(d.smsc.c_str());
  outSentAt = String(d.sentAt.c_str());
  return true;
}

// M2: Safe USSD helper — validates code, captures full multi-line +CUSD reply + <dcs>, decodes UCS-2
static bool isValidUssdCode(const String& code) {
  return pdu_core::isValidUssdCode(std::string(code.c_str(), code.length()));
}

static bool runUssdCommand(const String& rawCode, String& outResponse, String& outError) {
  outResponse = "";
  outError = "";
  String code = rawCode;
  code.trim();
  if (!isValidUssdCode(code)) {
    outError = "Invalid USSD code (only 0-9, *, # allowed, max 32 chars)";
    return false;
  }

  sendAT("AT+CSCS=\"GSM\"", 1000);
  drainSerialUrcs();
  SerialAT.print("AT+CUSD=1,\"");
  SerialAT.print(code);
  SerialAT.print("\",15\r\n");

  String buf;
  buf.reserve(512);
  String line;
  line.reserve(160);
  unsigned long start = millis();
  unsigned long cusdSeenAt = 0;
  bool gotCusd = false;
  bool gotError = false;

  while (millis() - start < 12000UL) {
    feedWatchdog();
    while (SerialAT.available()) {
      char c = (char)SerialAT.read();
      if (gotCusd) {
        buf += c;
        continue;
      }
      if (c == '\r') continue;
      if (c != '\n') {
        if (line.length() < 320) line += c;
        if (line.startsWith("+CUSD:")) {
          gotCusd = true;
          cusdSeenAt = millis();
          buf += line;
          line = "";
        }
        continue;
      }
      line.trim();
      if (line.length() > 0) {
        if (line.startsWith("+CUSD:")) {
          gotCusd = true;
          cusdSeenAt = millis();
          buf += line + "\n";
        } else if (line == "ERROR" || line.startsWith("+CME ERROR") || line.startsWith("+CMS ERROR")) {
          buf += line + "\n";
          gotError = true;
        } else if (isUrcLine(line, "+CUSD:")) {
          // N7: Route unrelated URCs (RING, +CLIP, +CMTI, power warnings) into the URC queue
          enqueueUrcLine(line);
        } else {
          buf += line + "\n";
        }
      }
      line = "";
      if (gotError) break;
    }
    if (gotError) break;
    if (gotCusd) {
      int p = buf.indexOf("+CUSD:");
      int q1 = (p >= 0) ? buf.indexOf('"', p) : -1;
      int q2 = (q1 >= 0) ? buf.indexOf('"', q1 + 1) : -1;
      if (q2 > 0 && buf.indexOf('\n', q2) > 0) {
        break;  // Complete +CUSD: m,"text",dcs (even if text contained newlines)
      }
      if (p >= 0 && q1 < 0 && buf.indexOf('\n', p) > 0) {
        break;  // +CUSD: 4 (no quoted text)
      }
      if (millis() - cusdSeenAt > 3000UL) {
        break;
      }
    }
    delay(5);
  }

  sendAT("AT+CSCS=\"UCS2\"", 1000);

  if (gotError) {
    buf.trim();
    outError = buf.length() ? buf : "USSD command returned ERROR";
    outResponse = buf;
    return false;
  }
  if (!gotCusd) {
    outError = "USSD timed out waiting for +CUSD response";
    buf.trim();
    outResponse = buf;
    return false;
  }

  int p = buf.indexOf("+CUSD:");
  int q1 = buf.indexOf('"', p);
  int q2 = (q1 >= 0) ? buf.indexOf('"', q1 + 1) : -1;
  if (q1 >= 0 && q2 > q1) {
    String body = buf.substring(q1 + 1, q2);
    int dcsComma = buf.indexOf(',', q2 + 1);
    int dcs = (dcsComma >= 0) ? buf.substring(dcsComma + 1).toInt() : 15;
    // N6: Decode as UCS-2 only when the Cell Broadcast DCS explicitly specifies UCS-2
    std::string decoded = pdu_core::decodeUssdReply(std::string(body.c_str(), body.length()), dcs);
    outResponse = String(decoded.c_str());
  } else {
    int lineEnd = buf.indexOf('\n', p);
    outResponse = buf.substring(p, lineEnd > p ? lineEnd : buf.length());
    outResponse.trim();
  }
  return true;
}

// ============================================================================
// RFC 6455 WebSocket Client Supporting Both ws:// (TCP) and wss:// (TLS)
// ============================================================================
static void wsStopClient() {
  if (g_wsStream) {
    g_wsStream->stop();
  }
  g_wsPlainClient.stop();
  g_wsSecureClient.stop();
  g_wsConnected = false;
  g_wsRemoteIp = "";
  g_wsFragBuf = "";
  g_wsFragOpcode = 0;
  g_wsFragActive = false;
}

static bool wsIsUnderlyingConnected() {
  if (!g_wsStream) return false;
  return g_wsIsSecure ? (bool)g_wsSecureClient.connected() : (bool)g_wsPlainClient.connected();
}

static bool parseWsUrl(const String& url, bool& isSecure, String& host, uint16_t& port, String& path) {
  String rest;
  if (url.startsWith("wss://")) {
    isSecure = true;
    rest = url.substring(6);
    port = 443;
  } else if (url.startsWith("ws://")) {
    isSecure = false;
    rest = url.substring(5);
    port = 80;
  } else {
    return false;
  }
  int slash = rest.indexOf('/');
  String hostPort = (slash >= 0) ? rest.substring(0, slash) : rest;
  path = (slash >= 0) ? rest.substring(slash) : "/";
  if (hostPort.startsWith("[")) {
    int closeBracket = hostPort.indexOf(']');
    if (closeBracket < 0) return false;
    host = hostPort.substring(1, closeBracket);
    if (closeBracket + 1 < (int)hostPort.length() && hostPort.charAt(closeBracket + 1) == ':') {
      port = (uint16_t)hostPort.substring(closeBracket + 2).toInt();
    }
  } else {
    int colon = hostPort.indexOf(':');
    if (colon >= 0) {
      host = hostPort.substring(0, colon);
      port = (uint16_t)hostPort.substring(colon + 1).toInt();
    } else {
      host = hostPort;
    }
  }
  return host.length() > 0;
}

static bool wsUpgradeOk(const String& headers, const char* b64Key) {
  if (!headers.startsWith("HTTP/1.1 101 ") && !headers.startsWith("HTTP/1.1 101\r")) {
    return false;
  }
  // RFC 6455 section 4.2.2: Sec-WebSocket-Accept = base64(SHA-1(key + GUID))
  String src = String(b64Key) + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
  unsigned char sha[20];
  mbedtls_sha1((const unsigned char*)src.c_str(), src.length(), sha);
  unsigned char expect[32] = {0};
  size_t olen = 0;
  mbedtls_base64_encode(expect, sizeof(expect), &olen, sha, sizeof(sha));

  String lower = headers;
  lower.toLowerCase();
  int p = lower.indexOf("\r\nsec-websocket-accept:");
  if (p < 0) return false;
  int vs = p + 23; // strlen("\r\nsec-websocket-accept:")
  int ve = headers.indexOf("\r\n", vs);
  if (ve < 0) return false;
  String got = headers.substring(vs, ve);
  got.trim();
  return got == String((const char*)expect);
}

static bool wsConnect() {
  if (WiFi.status() != WL_CONNECTED || g_cfg.serverWsUrl.isEmpty()) return false;
  String host, path;
  uint16_t port = 8000;
  bool isSecure = false;
  if (!parseWsUrl(g_cfg.serverWsUrl, isSecure, host, port, path)) {
    g_lastWsError = "Invalid ws_url format";
    logEvent("WSS", "URL parse failed: %s", g_cfg.serverWsUrl.c_str());
    return false;
  }
  if (path.indexOf("node_id=") < 0) {
    path += (path.indexOf('?') >= 0 ? "&" : "?");
    path += "node_id=" + g_cfg.nodeId;
  }

  wsStopClient();
  feedWatchdog();

  unsigned long dnsStart = millis();
  IPAddress resolvedIp, fallbackIp;
  bool hasFallback = false;
  if (!resolveHostDualStack(host, resolvedIp, fallbackIp, hasFallback)) {
    g_lastWsError = "DNS lookup failed for " + host;
    logEvent("DNS", "Failed to resolve '%s' (DNS1=%s)", host.c_str(), WiFi.dnsIP(0).toString().c_str());
    g_lastWsAttemptMs = millis();
    return false;
  }
  unsigned long dnsMs = millis() - dnsStart;

  g_wsIsSecure = isSecure;
  IPAddress connectedIp = resolvedIp;
  bool tcpOk = false;
  unsigned long connStart = millis();
  auto tryConnect = [&](const IPAddress& targetIp) -> bool {
    if (isSecure) {
      g_wsStream = &g_wsSecureClient;
      bool ok = connectTlsToIp(g_wsSecureClient, targetIp, port, host, g_cfg.tlsInsecure, 4000);
      if (!ok) {
        char errBuf[128] = {0};
        int errCode = g_wsSecureClient.lastError(errBuf, sizeof(errBuf));
        g_lastWsError = String("TLS connect failed (") + String(errCode) + "): " + String(errBuf);
        logEvent("TLS", "Handshake to %s (%s:%u) failed [%d]: %s",
                 host.c_str(), targetIp.toString().c_str(), port, errCode, errBuf);
      }
      return ok;
    } else {
      g_wsStream = &g_wsPlainClient;
      bool ok = g_wsPlainClient.connect(targetIp, port, 2500) != 0;
      if (!ok) {
        g_lastWsError = "TCP connect failed to " + targetIp.toString() + ":" + String(port);
        logEvent("WSS", "TCP connect to %s (%s:%u) failed", host.c_str(), targetIp.toString().c_str(), port);
      }
      return ok;
    }
  };

  tcpOk = tryConnect(resolvedIp);
  if (!tcpOk && hasFallback) {
    logEvent("WSS", "Primary %s failed; falling back to %s",
             resolvedIp.toString().c_str(), fallbackIp.toString().c_str());
    wsStopClient();
    feedWatchdog();
    connStart = millis();
    connectedIp = fallbackIp;
    tcpOk = tryConnect(fallbackIp);
    if (tcpOk && resolvedIp.type() == IPv6 && fallbackIp.type() == IPv4) {
      g_ipv6CooldownUntilMs = millis() + 600000UL;
      logEvent("NET", "IPv6 WS failed while IPv4 succeeded -> preferring IPv4 for 10m");
    }
  }
  unsigned long connMs = millis() - connStart;
  feedWatchdog();

  if (!tcpOk || !g_wsStream) {
    wsStopClient();
    g_lastWsAttemptMs = millis();
    return false;
  }

  uint8_t randBytes[16];
  for (int i = 0; i < 16; i++) randBytes[i] = (uint8_t)esp_random();
  unsigned char b64Key[32] = {0};
  size_t olen = 0;
  mbedtls_base64_encode(b64Key, sizeof(b64Key), &olen, randBytes, 16);

  String hostHeader = (host.indexOf(':') >= 0) ? ("[" + host + "]") : host;
  if ((isSecure && port != 443) || (!isSecure && port != 80)) {
    hostHeader += ":" + String(port);
  }

  String req;
  req.reserve(320);
  req += "GET " + path + " HTTP/1.1\r\n";
  req += "Host: " + hostHeader + "\r\n";
  req += "Upgrade: websocket\r\n";
  req += "Connection: Upgrade\r\n";
  req += "Sec-WebSocket-Key: " + String((const char*)b64Key) + "\r\n";
  if (g_cfg.nodeId.length() > 0) {
    req += "X-ESP32-Node: " + g_cfg.nodeId + "\r\n";
  }
  if (g_cfg.apiKey.length() > 0) {
    req += "X-ESP32-Key: " + g_cfg.apiKey + "\r\n";
  }
  req += "Sec-WebSocket-Version: 13\r\n\r\n";
  g_wsStream->print(req);

  unsigned long start = millis();
  String headers;
  headers.reserve(512);
  while (millis() - start < 5000) {
    feedWatchdog();
    while (g_wsStream->available()) {
      headers += (char)g_wsStream->read();
      if (headers.endsWith("\r\n\r\n") || headers.length() >= 2048) break;
    }
    if (headers.endsWith("\r\n\r\n") || headers.length() >= 2048) break;
    delay(5);
  }

  // Fallback clock sync from HTTP Date header if UDP/123 NTP is blocked by firewall
  syncClockFromHttpDateHeader(headers);

  int firstLineEnd = headers.indexOf('\r');
  String statusLine = (firstLineEnd > 0) ? headers.substring(0, firstLineEnd) : "(no HTTP response)";

  if (wsUpgradeOk(headers, (const char*)b64Key)) {
    g_wsConnected = true;
    g_wsRemoteIp = connectedIp.toString();
    g_lastWsRxMs = millis();
    g_lastServerContactMs = g_lastWsRxMs;
    g_lastWsConnectMs = (uint32_t)connMs;
    g_lastWsDnsMs = (uint32_t)dnsMs;
    g_wsConnectCount++;
    if (g_bootWsReadyMs == 0) g_bootWsReadyMs = millis();
    g_lastWsError = "None (Connected via " + g_wsRemoteIp + ": " + statusLine + ")";
    logEvent("WSS", "Connected to %s (%s:%u) in %lums (DNS %lums, TLS=%s)",
             host.c_str(), g_wsRemoteIp.c_str(), port, connMs, dnsMs,
             isSecure ? (g_cfg.tlsInsecure ? "insecure" : "strict-CA") : "plain");
    return true;
  }
  g_lastWsError = "WS upgrade rejected: " + statusLine;
  logEvent("WSS", "Upgrade failed on %s:%u -> %s", host.c_str(), port, statusLine.c_str());
  wsStopClient();
  return false;
}

static bool wsSendFrame(uint8_t finOpcode, const String& payload) {
  if (!g_wsConnected || !wsIsUnderlyingConnected()) {
    g_wsConnected = false;
    return false;
  }
  size_t len = payload.length();
  uint8_t header[14];
  size_t hlen = 0;
  header[0] = finOpcode; // e.g. 0x81 (Text) or 0x8A (Pong)

  if (len <= 125) {
    header[1] = 0x80 | (uint8_t)len;
    hlen = 2;
  } else if (len <= 65535) {
    header[1] = 0x80 | 126;
    header[2] = (uint8_t)((len >> 8) & 0xFF);
    header[3] = (uint8_t)(len & 0xFF);
    hlen = 4;
  } else {
    return false;
  }

  uint8_t mask[4];
  for (int i = 0; i < 4; i++) {
    mask[i] = (uint8_t)esp_random();
    header[hlen + i] = mask[i];
  }
  hlen += 4;

  // P5 & R4: Stream header + masked payload through a fixed 4 KB static buffer (0 heap allocs;
  // matches NetworkClientSecure's internal 4096-byte TLS record split, so wire framing is identical).
  static uint8_t s_wsTx[4096];
  size_t fill = hlen;
  size_t off = 0;
  memcpy(s_wsTx, header, hlen);
  do {
    size_t n = min(sizeof(s_wsTx) - fill, len - off);
    for (size_t i = 0; i < n; i++) {
      s_wsTx[fill + i] = ((uint8_t)payload[off + i]) ^ mask[(off + i) & 3];
    }
    fill += n;
    off += n;
    feedWatchdog();
    if (g_wsStream->write(s_wsTx, fill) != fill) {
      wsStopClient();
      return false;
    }
    fill = 0;
  } while (off < len);
  return true;
}

static void wsSendClose(uint16_t statusCode) {
  if (!g_wsConnected || !wsIsUnderlyingConnected()) return;
  String body;
  body += (char)((statusCode >> 8) & 0xFF);
  body += (char)(statusCode & 0xFF);
  wsSendFrame(0x88, body);
}

static bool wsSendText(const String& payload) {
  return wsSendFrame(0x81, payload);
}

// ============================================================================
// HTTP / HTTPS POST Helper (Supports both http:// and https://)
// ============================================================================
static String buildHttpEndpoint(const char* pathSuffix) {
  String base = g_cfg.serverHttpBase;
  base.trim();
  while (base.endsWith("/")) base.remove(base.length() - 1);
  if (base.endsWith("/api/esp32")) {
    base.remove(base.length() - 10);
  }
  return base + String(pathSuffix);
}

static bool parseHttpUrl(const String& url, bool& isSecure, String& host, uint16_t& port, String& path) {
  String rest;
  if (url.startsWith("https://")) {
    isSecure = true;
    rest = url.substring(8);
    port = 443;
  } else if (url.startsWith("http://")) {
    isSecure = false;
    rest = url.substring(7);
    port = 80;
  } else {
    return false;
  }
  int slash = rest.indexOf('/');
  String hostPort = (slash >= 0) ? rest.substring(0, slash) : rest;
  path = (slash >= 0) ? rest.substring(slash) : "/";
  if (hostPort.startsWith("[")) {
    int closeBracket = hostPort.indexOf(']');
    if (closeBracket < 0) return false;
    host = hostPort.substring(1, closeBracket);
    if (closeBracket + 1 < (int)hostPort.length() && hostPort.charAt(closeBracket + 1) == ':') {
      port = (uint16_t)hostPort.substring(closeBracket + 2).toInt();
    }
  } else {
    int colon = hostPort.indexOf(':');
    if (colon >= 0) {
      host = hostPort.substring(0, colon);
      port = (uint16_t)hostPort.substring(colon + 1).toInt();
    } else {
      host = hostPort;
    }
  }
  return host.length() > 0;
}

static int sendHttpJsonToIp(const IPAddress& ip, uint16_t port, const String& host,
                            const String& path, bool isSecure, const String& jsonPayload) {
  WiFiClientSecure secClient;
  WiFiClient plainClient;
  Client* stream = nullptr;

  if (isSecure) {
    if (!connectTlsToIp(secClient, ip, port, host, g_cfg.tlsInsecure, 3000)) {
      secClient.stop();
      return -1;
    }
    stream = &secClient;
  } else {
    plainClient.setTimeout(3000);
    if (!plainClient.connect(ip, port, 2500)) {
      plainClient.stop();
      return -1;
    }
    stream = &plainClient;
  }

  String hostHeader = (host.indexOf(':') >= 0) ? ("[" + host + "]") : host;
  if ((isSecure && port != 443) || (!isSecure && port != 80)) {
    hostHeader += ":" + String(port);
  }
  String req;
  req.reserve(256);
  req += "POST " + path + " HTTP/1.1\r\n";
  req += "Host: " + hostHeader + "\r\n";
  req += "User-Agent: ESP32HTTPClient\r\n";
  req += "Content-Type: application/json\r\n";
  req += "Content-Length: " + String(jsonPayload.length()) + "\r\n";
  req += "Connection: close\r\n";
  if (g_cfg.nodeId.length() > 0) req += "X-ESP32-Node: " + g_cfg.nodeId + "\r\n";
  if (g_cfg.apiKey.length() > 0) req += "X-ESP32-Key: " + g_cfg.apiKey + "\r\n";
  req += "\r\n";

  feedWatchdog();
  bool writeOk = (stream->write((const uint8_t*)req.c_str(), req.length()) == req.length());
  if (writeOk && jsonPayload.length() > 0) {
    size_t sent = 0;
    const uint8_t* ptr = (const uint8_t*)jsonPayload.c_str();
    const size_t total = jsonPayload.length();
    while (sent < total) {
      feedWatchdog();
      size_t chunk = min((size_t)1024, total - sent);
      size_t w = stream->write(ptr + sent, chunk);
      if (w == 0) {
        writeOk = false;
        break;
      }
      sent += w;
    }
  }

  // Y7: Distinguish pre-completion write failure (-2) from post-send response timeout (-3)
  // so httpPostJson() never re-POSTs an already-transmitted event on a slow backend reply.
  int code = writeOk ? -3 : -2;
  if (writeOk) {
    unsigned long start = millis();
    String headers;
    headers.reserve(512);
    while (millis() - start < 3500UL) {
      feedWatchdog();
      while (stream->available()) {
        headers += (char)stream->read();
        if (headers.endsWith("\r\n\r\n") || headers.length() >= 2048) break;
      }
      if (headers.endsWith("\r\n\r\n") || headers.length() >= 2048) break;
      if (!stream->connected() && !stream->available()) break;
      delay(5);
    }
    syncClockFromHttpDateHeader(headers);
    if (headers.startsWith("HTTP/1.")) {
      int sp1 = headers.indexOf(' ');
      if (sp1 > 0 && sp1 + 4 <= (int)headers.length()) {
        int parsed = headers.substring(sp1 + 1, sp1 + 4).toInt();
        if (parsed >= 100 && parsed <= 599) code = parsed;
      }
    }
  }

  stream->stop();
  feedWatchdog();
  return code;
}

static int httpPostJson(const String& fullUrl, const String& jsonPayload) {
  if (WiFi.status() != WL_CONNECTED || fullUrl.isEmpty()) return -1;
  feedWatchdog();
  bool isSecure = false;
  String host, path;
  uint16_t port = 80;
  if (!parseHttpUrl(fullUrl, isSecure, host, port, path)) {
    logEvent("HTTP", "Invalid POST URL: %s", fullUrl.c_str());
    return -1;
  }

  IPAddress primaryIp, fallbackIp;
  bool hasFallback = false;
  if (!resolveHostDualStack(host, primaryIp, fallbackIp, hasFallback)) {
    logEvent("HTTP", "DNS lookup failed for %s", host.c_str());
    return -1;
  }

  int code = sendHttpJsonToIp(primaryIp, port, host, path, isSecure, jsonPayload);
  // Y7: Fall back to the alternate address family only when connect (-1) or write (-2) failed,
  // never on response timeout (-3) after the full POST was already sent.
  if ((code == -1 || code == -2) && hasFallback) {
    logEvent("HTTP", "Primary %s failed (%d); falling back to %s",
             primaryIp.toString().c_str(), code, fallbackIp.toString().c_str());
    code = sendHttpJsonToIp(fallbackIp, port, host, path, isSecure, jsonPayload);
    if (code > 0 && primaryIp.type() == IPv6 && fallbackIp.type() == IPv4) {
      g_ipv6CooldownUntilMs = millis() + 600000UL;
      logEvent("NET", "IPv6 HTTPS failed while IPv4 succeeded -> preferring IPv4 for 10m");
    }
  }

  if (code > 0) {
    g_lastServerContactMs = millis();
    if (code >= 200 && code < 300) {
      s_rtcOfflineReboots = 0;
      g_serverConfirmedOnce = true;
    }
  } else {
    logEvent("HTTP", "POST %s failed (%d)", fullUrl.c_str(), code);
  }
  feedWatchdog();
  return code;
}

// ============================================================================
// OTA Firmware Update Engine (HTTP/HTTPS URL Pull + ArduinoOTA)
// ============================================================================
// U6: Read via const volatile pointer so GCC emits a real relocation and --gc-sections preserves .rodata_custom_desc.
static uint32_t getRunningFirmwareSeq() {
  const volatile pdu_core::OtaVersionDesc* desc = &g_otaVersionDesc;
  return desc->fw_seq;
}

// U8 & V1: Defer OTA image validation past initArduino() using C linkage so the linker overrides
// core esp32-hal-misc.c's weak verifyRollbackLater() (T verifyRollbackLater, not C++-mangled).
extern "C" bool verifyRollbackLater() {
  return true;
}

// W1, X3 & X4: Record pre-OTA capability snapshot right before rebooting into a newly flashed OTA image.
// Stores had_cmgl_ok (matching what the new image checks) and target_seq (tying the record to the update).
static void savePreOtaCapabilityRecord(uint32_t targetSeq = 0) {
  nvs_handle_t h = 0;
  esp_err_t err = nvs_open("tcall_ota", NVS_READWRITE, &h);
  if (err != ESP_OK) {
    logEvent("OTA", "WARNING: Could not open tcall_ota NVS for pre-OTA record (err=%d)", (int)err);
    return;
  }
  const uint8_t hadWifi = g_cfg.wifiSsid.isEmpty() ? 0U : 1U;
  const uint8_t hadCmglOk = g_cmglSucceededOnce ? 1U : 0U;
  const uint32_t fromSeq = getRunningFirmwareSeq();
  esp_err_t e1 = nvs_set_u8(h, "valid", 1U);
  esp_err_t e2 = nvs_set_u8(h, "had_wifi", hadWifi);
  esp_err_t e3 = nvs_set_u8(h, "had_cmgl_ok", hadCmglOk);
  esp_err_t e4 = nvs_set_u8(h, "had_modem_sim", hadCmglOk);
  esp_err_t e5 = nvs_set_u32(h, "from_seq", fromSeq);
  esp_err_t e6 = nvs_set_u32(h, "target_seq", targetSeq);
  esp_err_t ec = (e1 == ESP_OK && e2 == ESP_OK && e3 == ESP_OK &&
                  e4 == ESP_OK && e5 == ESP_OK && e6 == ESP_OK) ? nvs_commit(h) : ESP_FAIL;
  nvs_close(h);
  if (ec == ESP_OK) {
    logEvent("OTA", "Saved pre-OTA capability record (from_seq=%lu, target_seq=%lu, had_wifi=%u, had_cmgl_ok=%u)",
             (unsigned long)fromSeq, (unsigned long)targetSeq, (unsigned)hadWifi, (unsigned)hadCmglOk);
  } else {
    logEvent("OTA", "WARNING: Failed saving pre-OTA capability record (err=%d)", (int)ec);
  }
}

// U8, W1, X1, X3 & X4: OTA Rollback State Tracking & Pre-OTA Record Consumption
static void initOtaRollbackState() {
  const esp_partition_t* running = esp_ota_get_running_partition();
  esp_ota_img_states_t otaState = ESP_OTA_IMG_UNDEFINED;
  if (running && esp_ota_get_state_partition(running, &otaState) == ESP_OK) {
    g_otaPendingVerify = (otaState == ESP_OTA_IMG_PENDING_VERIFY);
  }
  // X1: Cache rollback availability once at boot (esp_ota_check_rollback_is_possible hashes the previous app)
  g_otaRollbackPossible = esp_ota_check_rollback_is_possible();

  // Consume one-shot pre-OTA capability record (zero flash writes on ordinary boots)
  nvs_handle_t h = 0;
  if (nvs_open("tcall_ota", NVS_READONLY, &h) == ESP_OK) {
    uint8_t valid = 0, hadWifi = 0, hadModemSim = 0;
    uint32_t fromSeq = 0, targetSeq = 0;
    const bool ok = (nvs_get_u8(h, "valid", &valid) == ESP_OK && valid == 1U);
    if (ok) {
      nvs_get_u8(h, "had_wifi", &hadWifi);
      if (nvs_get_u8(h, "had_cmgl_ok", &hadModemSim) != ESP_OK) {
        nvs_get_u8(h, "had_modem_sim", &hadModemSim); // Backward compat for upgrades from 2.9.6-2.9.8
      }
      nvs_get_u32(h, "from_seq", &fromSeq);
      nvs_get_u32(h, "target_seq", &targetSeq);
    }
    nvs_close(h);
    if (ok) {
      const bool targetMatches = (targetSeq == 0 || targetSeq == getRunningFirmwareSeq());
      if (g_otaPendingVerify && targetMatches) {
        g_preOtaRecordPresent = true;
        g_preOtaHadWifi = (hadWifi != 0);
        g_preOtaHadModemSim = (hadModemSim != 0);
        g_preOtaFromSeq = fromSeq;
      } else if (g_otaPendingVerify && !targetMatches) {
        logEvent("OTA", "Ignoring stale pre-OTA record (target_seq=%lu != running seq=%lu)",
                 (unsigned long)targetSeq, (unsigned long)getRunningFirmwareSeq());
      }
      nvs_handle_t hw = 0;
      if (nvs_open("tcall_ota", NVS_READWRITE, &hw) == ESP_OK) {
        nvs_erase_all(hw);
        nvs_commit(hw);
        nvs_close(hw);
      }
    }
  }

  if (g_otaPendingVerify) {
    Serial.println("[OTA] Running image is PENDING_VERIFY (automatic bootloader rollback armed)");
    if (g_preOtaRecordPresent) {
      logEvent("OTA", "Running firmware is PENDING_VERIFY (from_seq=%lu, prev_wifi=%d, prev_cmgl_ok=%d)",
               (unsigned long)g_preOtaFromSeq, g_preOtaHadWifi ? 1 : 0, g_preOtaHadModemSim ? 1 : 0);
    } else {
      logEvent("OTA", "Running firmware is PENDING_VERIFY (automatic rollback armed until confirmed healthy)");
    }
  }
}

static void confirmRunningOtaValid(const char* reason) {
  if (!g_otaPendingVerify) return;
  esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
  if (err == ESP_OK) {
    g_otaPendingVerify = false;
    Serial.printf("[OTA] Confirmed running firmware valid (%s) - rollback cancelled\n", reason);
    logEvent("OTA", "Confirmed running firmware valid (%s) - rollback cancelled", reason);
    // W4: Activate deferred ArduinoOTA once running image is confirmed valid
    if (WiFi.status() == WL_CONNECTED && !g_cfg.otaPass.isEmpty() && !g_arduinoOtaActive) {
      initArduinoOTA();
    }
  } else {
    logEvent("OTA", "WARNING: esp_ota_mark_app_valid_cancel_rollback failed (err=%d)", (int)err);
  }
}

#if SIGNED_OTA_ENABLED
static UpdaterECDSAVerifier& otaSignatureVerifier() {
  static UpdaterECDSAVerifier verifier(PUBLIC_KEY, PUBLIC_KEY_LEN, HASH_SHA256);
  return verifier;
}
#endif

bool performHttpUrlOta(const String& binUrl, String& outError, const String& expectedSha256, bool allowDowngrade) {
  if (WiFi.status() != WL_CONNECTED) {
    outError = "Wi-Fi not connected";
    return false;
  }
  if (!binUrl.startsWith("http://") && !binUrl.startsWith("https://")) {
    outError = "URL must start with http:// or https://";
    return false;
  }

  String expHash = expectedSha256;
  expHash.trim();
  expHash.toLowerCase();
  if (expHash.length() > 0 && expHash.length() != 64) {
    outError = "Invalid expected SHA-256 length";
    return false;
  }

  logEvent("OTA", "Pulling firmware from %s (sha256=%s)...",
           binUrl.c_str(), expHash.length() == 64 ? expHash.substring(0, 12).c_str() : "auto");
  g_otaInProgress = true;
  feedWatchdog();

  HTTPClient http;
  http.setConnectTimeout(5000);
  http.setTimeout(12000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  const char* hdrKeys[] = {"X-Firmware-SHA256"};
  http.collectHeaders(hdrKeys, 1);

  WiFiClientSecure secClient;
  WiFiClient plainClient;
  bool begun = false;
  if (binUrl.startsWith("https://")) {
    configureTlsClient(secClient);
    secClient.setConnectionTimeout(5000);
    secClient.setHandshakeTimeout(8);
    begun = http.begin(secClient, binUrl);
  } else {
    begun = http.begin(plainClient, binUrl);
  }
  if (!begun) {
    g_otaInProgress = false;
    outError = "HTTP begin failed";
    return false;
  }

  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    outError = String("HTTP GET failed (status ") + String(code) + ")";
    http.end();
    g_otaInProgress = false;
    logEvent("OTA", "Update failed: %s", outError.c_str());
    return false;
  }

  if (expHash.isEmpty() && http.hasHeader("X-Firmware-SHA256")) {
    String hdrHash = http.header("X-Firmware-SHA256");
    hdrHash.trim();
    hdrHash.toLowerCase();
    if (hdrHash.length() == 64) expHash = hdrHash;
  }

  int contentLen = http.getSize();
  if (contentLen <= 0 || contentLen > 2000000) {
    outError = String("Invalid firmware Content-Length: ") + String(contentLen);
    http.end();
    g_otaInProgress = false;
    return false;
  }

#if SIGNED_OTA_ENABLED
  if (contentLen <= 512) {
    outError = "Signed OTA required: firmware image missing 512-byte signature trailer";
    http.end();
    g_otaInProgress = false;
    return false;
  }
  if (!Update.installSignature(&otaSignatureVerifier())) {
    outError = "Failed to install OTA ECDSA signature verifier";
    http.end();
    g_otaInProgress = false;
    return false;
  }
#endif

  if (!Update.begin((size_t)contentLen, U_FLASH)) {
    outError = String("Update.begin failed: ") + Update.errorString();
    http.end();
    g_otaInProgress = false;
    return false;
  }

  mbedtls_sha256_context shaCtx;
  mbedtls_sha256_init(&shaCtx);
  mbedtls_sha256_starts(&shaCtx, 0);

  WiFiClient* stream = http.getStreamPtr();
  uint8_t buf[1024];
  uint8_t otaHdrBuf[pdu_core::kOtaHeaderCheckBytes];
  size_t otaHdrLen = 0;
  bool otaHdrChecked = false;
  uint32_t otaPullIncSeq = 0;
  int remaining = contentLen;
  size_t totalWritten = 0;
  unsigned long lastRx = millis();
  bool ok = true;

  while (remaining > 0) {
    feedWatchdog();
    size_t avail = stream->available();
    if (avail == 0) {
      if (!http.connected() || millis() - lastRx > 15000UL) {
        outError = "Stream stalled during OTA download";
        ok = false;
        break;
      }
      delay(5);
      continue;
    }
    size_t toRead = min((size_t)remaining, min(avail, sizeof(buf)));
    int rd = stream->readBytes(buf, toRead);
    if (rd <= 0) {
      delay(5);
      continue;
    }
    lastRx = millis();
    if (totalWritten == 0 && buf[0] != 0xE9) {
      outError = "Verify Bin Header Failed (not an ESP32 firmware image)";
      ok = false;
      break;
    }
    if (otaHdrLen < pdu_core::kOtaHeaderCheckBytes) {
      size_t take = min((size_t)rd, pdu_core::kOtaHeaderCheckBytes - otaHdrLen);
      memcpy(otaHdrBuf + otaHdrLen, buf, take);
      otaHdrLen += take;
      if (otaHdrLen == pdu_core::kOtaHeaderCheckBytes && !otaHdrChecked) {
        otaHdrChecked = true;
        std::string descErr;
        if (!pdu_core::checkOtaHeaderAntiDowngrade(
                otaHdrBuf, otaHdrLen, getRunningFirmwareSeq(),
                SIGNED_OTA_ENABLED != 0, allowDowngrade, &otaPullIncSeq, descErr)) {
          outError = descErr.c_str();
          ok = false;
          break;
        }
      }
    }
    mbedtls_sha256_update(&shaCtx, buf, (size_t)rd);
    if (Update.write(buf, (size_t)rd) != (size_t)rd) {
      outError = String("Update.write failed: ") + Update.errorString();
      ok = false;
      break;
    }
    totalWritten += (size_t)rd;
    remaining -= rd;
  }

  if (ok && !otaHdrChecked) {
    outError = "OTA rejected: firmware image too short for anti-downgrade header";
    ok = false;
  }

  uint8_t digest[32];
  mbedtls_sha256_finish(&shaCtx, digest);
  mbedtls_sha256_free(&shaCtx);
  http.end();

  char hexDigest[65];
  for (int i = 0; i < 32; i++) {
    snprintf(hexDigest + (i * 2), 3, "%02x", digest[i]);
  }
  hexDigest[64] = '\0';
  String actualHash(hexDigest);

  if (ok && expHash.length() == 64 && actualHash != expHash) {
    Update.abort();
    outError = "OTA SHA-256 mismatch! Got " + actualHash.substring(0, 16) + "... expected " + expHash.substring(0, 16) + "...";
    ok = false;
  }

  if (ok) {
    if (!Update.end(false)) {
#if SIGNED_OTA_ENABLED
      if (Update.getError() == UPDATE_ERROR_SIGN) {
        outError = "OTA signature verification failed (unsigned or wrong signing key)";
      } else
#endif
      {
        outError = String("Update.end failed: ") + Update.errorString();
      }
      ok = false;
    }
  } else {
    Update.abort();
  }

  g_otaInProgress = false;
  feedWatchdog();

  if (ok) {
    savePreOtaCapabilityRecord(otaPullIncSeq);
    logEvent("OTA", "HTTPS Update succeeded (%u B, sha256=%s...%s)! Rebooting...",
             (unsigned)totalWritten, actualHash.substring(0, 12).c_str(),
             expHash.length() == 64 ? " VERIFIED" : "");
    return true;
  }
  logEvent("OTA", "Update failed: %s", outError.c_str());
  return false;
}

static void initArduinoOTA() {
  static bool s_otaCallbacksBound = false;
  if (g_cfg.otaPass.isEmpty()) {
    if (g_arduinoOtaActive) {
      ArduinoOTA.end();
      g_arduinoOtaActive = false;
    }
    Serial.println("[ArduinoOTA] Disabled (no OTA password configured)");
    logEvent("OTA", "ArduinoOTA disabled (set ota_pass to enable port 3232)");
    return;
  }
  // W4: Keep ArduinoOTA disabled while running image is PENDING_VERIFY so it cannot overwrite the rollback fallback slot.
  if (g_otaPendingVerify) {
    if (g_arduinoOtaActive) {
      ArduinoOTA.end();
      g_arduinoOtaActive = false;
    }
    Serial.println("[ArduinoOTA] Deferred while running firmware is PENDING_VERIFY");
    logEvent("OTA", "ArduinoOTA deferred while running firmware is PENDING_VERIFY");
    return;
  }

  String otaHost = getDhcpHostname();
  ArduinoOTA.setHostname(otaHost.c_str());
  ArduinoOTA.setPassword(g_cfg.otaPass.c_str());
#if SIGNED_OTA_ENABLED
  ArduinoOTA.setSignature(&otaSignatureVerifier());
#endif
  if (!s_otaCallbacksBound) {
    ArduinoOTA.onStart([]() {
      g_otaInProgress = true;
      Serial.println("[ArduinoOTA] Starting wireless flash...");
    });
    ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
      feedWatchdog();
    });
    ArduinoOTA.onEnd([]() {
      g_otaInProgress = false;
      savePreOtaCapabilityRecord();
      Serial.println("\n[ArduinoOTA] Flash complete! Rebooting...");
    });
    ArduinoOTA.onError([](ota_error_t error) {
      g_otaInProgress = false;
      Serial.printf("[ArduinoOTA] Error[%u]\n", error);
    });
    s_otaCallbacksBound = true;
  }
  if (!g_arduinoOtaActive) {
    ArduinoOTA.begin();
    g_arduinoOtaActive = true;
    Serial.printf("[ArduinoOTA] Ready on %s.local:3232 (password protected%s)\n",
                  otaHost.c_str(), SIGNED_OTA_ENABLED ? ", ECDSA signed OTA" : "");
    logEvent("OTA", "ArduinoOTA active on %s.local:3232 (signed=%d)",
             otaHost.c_str(), SIGNED_OTA_ENABLED ? 1 : 0);
  }
}

// ============================================================================
// Telemetry & Server Protocol
// ============================================================================
static String buildFullSimDiagnosticReport();
static String runServerConnectionDiag();
static String runIcmpPingReport(String target, int count = 4);
static String runTracerouteReport(String target, int maxHops = 15);
static bool   probeUdpNtpServer(const String& ntpHost, String& outReport);
static String formatDebugLogsReport();

static uint32_t getLocateRemainingSec();
static void sendHeartbeatTelemetry(bool fullModem = true);

static void populateStatusJson(JsonDocument& doc, const char* typeVal) {
  if (typeVal) doc["type"] = typeVal;
  doc["fw_version"]       = FIRMWARE_VERSION;
  doc["firmware_version"] = FIRMWARE_VERSION;
  doc["node_id"]          = g_cfg.nodeId;
  doc["hostname"]         = getDhcpHostname();
  doc["mac_address"]      = WiFi.macAddress();
  doc["modem_ready"]      = g_state.modemReady;
  doc["cpin"]             = g_state.cpinStatus;
  doc["imsi"]             = g_state.imsi;
  doc["imei"]             = g_state.imei;
  doc["iccid"]            = g_state.iccid;
  doc["carrier"]          = g_state.carrier;
  doc["net_name"]         = g_state.carrier;
  doc["creg"]             = g_state.cregRaw;
  doc["cell_registered"]  = g_state.cellRegistered;
  doc["csq"]              = g_state.csq;
  doc["csq_rssi"]         = g_state.csq;
  doc["dbm"]              = g_state.dbm;
  doc["signal_dbm"]       = g_state.dbm;
  doc["sim_used"]         = g_state.simUsed;
  doc["sim_total"]        = g_state.simTotal;
  doc["sim_size"]         = g_state.simTotal;
  doc["battery_mv"]       = g_state.batteryMv;
  doc["battery_pct"]      = g_state.batteryPct;
  doc["charging"]         = g_state.charging;
  doc["usb_power"]        = g_state.usbPower;
  doc["battery_full"]     = g_state.batteryFull;
  doc["battery_present"]  = g_state.batteryPresent;
  doc["vbus_mv"]          = g_state.vbusMv;
  doc["battery_ma"]       = g_state.batteryMa;
  doc["sim_vbat_mv"]      = g_state.simVbatMv;
  doc["power_source"]     = g_state.powerSource;
  doc["pmu_type"]         = g_state.pmuType;
  doc["pmu_chip"]         = g_state.pmuType;
  bool wifiConn           = (WiFi.status() == WL_CONNECTED);
  doc["wifi_connected"]   = wifiConn;
  doc["wifi_ssid"]        = g_cfg.wifiSsid;
  doc["wifi_rssi"]        = wifiConn ? WiFi.RSSI() : -100;
  String lanIp            = wifiConn ? WiFi.localIP().toString() : "";
  doc["ip"]               = lanIp;
  doc["local_ip"]         = lanIp;
  doc["ipv6_enabled"]     = g_cfg.enableIpv6;
  doc["ipv6_global"]      = getGlobalIpv6Str();
  doc["ipv6_link_local"]  = getLinkLocalIpv6Str();
  doc["gateway_ip"]       = wifiConn ? WiFi.gatewayIP().toString() : "";
  doc["subnet_mask"]      = wifiConn ? WiFi.subnetMask().toString() : "";
  doc["dns1"]             = wifiConn ? WiFi.dnsIP(0).toString() : "";
  doc["dns2"]             = wifiConn ? WiFi.dnsIP(1).toString() : "";
  doc["cfg_static_ip"]    = g_cfg.staticIp;
  doc["cfg_gateway"]      = g_cfg.gateway;
  doc["cfg_subnet"]       = g_cfg.subnet;
  doc["cfg_dns1"]         = g_cfg.dns1;
  doc["cfg_dns2"]         = g_cfg.dns2;
  doc["ap_active"]        = g_apActive;
  doc["ap_ip"]            = g_apActive ? WiFi.softAPIP().toString() : "Off (STA Stable)";
  doc["ws_connected"]     = g_wsConnected;
  doc["ws_secure"]        = g_wsIsSecure;
  doc["ws_remote_ip"]     = g_wsRemoteIp;
  doc["ws_url"]           = g_cfg.serverWsUrl;
  doc["http_base"]        = g_cfg.serverHttpBase;
  doc["tls_insecure"]     = g_cfg.tlsInsecure;
  doc["has_custom_ca"]    = (g_cfg.customCaPem.indexOf("BEGIN CERTIFICATE") >= 0);
  doc["custom_ca_len"]    = g_cfg.customCaPem.length();
  doc["builtin_ca_count"] = 5;
  doc["last_ws_error"]    = g_lastWsError;
  doc["ntp_synced"]       = isSystemTimeValid();
  doc["ntp_server_1"]     = g_cfg.ntpServer1;
  doc["ntp_server_2"]     = g_cfg.ntpServer2;
  doc["ntp_tz"]           = g_cfg.ntpTz;
  doc["time_utc"]         = getIsoTimestampUtc();
  doc["time_local"]       = getLocalTimeFormatted();
  int effectiveRev = (g_state.detectedRev == 13 || g_state.detectedRev == 14) ? g_state.detectedRev : g_cfg.boardRev;
  doc["board_rev"]        = effectiveRev;
  doc["board_revision"]   = (effectiveRev == 14) ? "v1.4" : "v1.3";
  doc["pmu_mode"]         = g_cfg.pmuMode;
  doc["uptime_s"]           = millis() / 1000;
  doc["uptime_sec"]         = millis() / 1000;
  doc["free_heap"]          = ESP.getFreeHeap();
  doc["min_free_heap"]      = ESP.getMinFreeHeap();
  doc["max_alloc_heap"]     = ESP.getMaxAllocHeap();
  doc["stack_hwm_bytes"]    = (uint32_t)(uxTaskGetStackHighWaterMark(NULL) * sizeof(StackType_t));
  doc["psram_size"]         = ESP.getPsramSize();
  doc["boot_http_ready_ms"] = g_bootHttpReadyMs;
  doc["boot_ntp_sync_ms"]   = g_bootNtpSyncMs;
  doc["boot_ws_ready_ms"]   = g_bootWsReadyMs;
  doc["last_ws_connect_ms"] = g_lastWsConnectMs;
  doc["last_ws_dns_ms"]     = g_lastWsDnsMs;
  doc["ws_connect_count"]   = g_wsConnectCount;
  doc["last_heartbeat_ms"]  = g_lastHeartbeatDurMs;
  doc["loop_last_ms"]       = g_lastLoopMs;
  doc["loop_max_ms"]        = g_loopMaxMs;
  doc["boot_reason"]        = g_bootResetReason;
  doc["offline_reboots"]    = s_rtcOfflineReboots;
  doc["at_fail_streak"]     = g_atFailStreak;
  doc["hard_resets"]        = g_totalHardResets;
  doc["cell_resets"]        = g_totalCellResets;
  doc["last_wdt_event"]     = g_lastWatchdogEvent;
  doc["locating"]           = g_locateActive;
  doc["locate_remaining_sec"] = getLocateRemainingSec();
  doc["modem_cooldown"]     = g_modemCooldownActive;
  doc["modem_cooldown_remaining_sec"] = getModemCooldownRemainingSec();
  doc["has_web_pass"]       = (g_cfg.webPass.length() > 0);
  doc["web_auth_enabled"]   = (g_cfg.webPass.length() > 0);
  doc["web_setup_required"] = (g_cfg.webPass.length() == 0);
  doc["has_ota_pass"]       = (g_cfg.otaPass.length() > 0);
  doc["arduino_ota_enabled"]= g_arduinoOtaActive;
  doc["signed_ota_enforced"]= (SIGNED_OTA_ENABLED != 0);
  doc["fw_seq"]             = getRunningFirmwareSeq();
  doc["ota_pending_verify"] = g_otaPendingVerify;
  doc["ota_rollback_possible"] = g_otaRollbackPossible;
  doc["ap_ssid"]            = String("T-Call-Relay-") + g_cfg.nodeId;
  doc["has_ap_pass"]        = (g_cfg.apPass.length() >= 8);
  // N10: Never include cleartext Rescue AP WPA2 key in periodic heartbeats ("hello");
  // include only in explicit server command replies ("cmd_result") and authenticated local /api/status.
  const bool includeApPass = (typeVal != nullptr && strcmp(typeVal, "cmd_result") == 0) ||
                             (typeVal == nullptr && g_cfg.webPass.length() > 0);
  if (includeApPass) {
    doc["ap_pass"]          = g_cfg.apPass;
  }
  doc["has_api_key"]        = (g_cfg.apiKey.length() > 0);
  doc["has_sim_pin"]        = (g_cfg.simPin.length() > 0);
  doc["undecodable_sms_count"] = g_undecodableSmsCount;
  uint32_t qCount           = countQuarantinedSms();
  doc["sms_quarantined_count"] = qCount;
  if (g_lastSmsConfigError.length() > 0) {
    doc["sms_config_error"] = g_lastSmsConfigError;
  }
  if (qCount > 0) {
    JsonArray qArr = doc["sms_quarantined_slots"].to<JsonArray>();
    for (int i = 0; i < SMS_SLOT_TRACK_MAX; i++) {
      if (g_slotRejects[i].count >= SMS_REJECT_QUARANTINE_THRESH) {
        char hBuf[9];
        snprintf(hBuf, sizeof(hBuf), "%08lx", (unsigned long)g_slotRejects[i].pduHash);
        JsonObject qo = qArr.add<JsonObject>();
        qo["index"]     = i;
        qo["count"]     = g_slotRejects[i].count;
        qo["http_code"] = (int)g_slotRejects[i].lastHttpCode;
        qo["pdu_hash"]  = hBuf;
      }
    }
  }
  if (g_lastPowerUrcLine.length() > 0) {
    doc["last_power_urc"]   = g_lastPowerUrcLine;
  }
  nvs_stats_t nvsStats;
  if (nvs_get_stats(NULL, &nvsStats) == ESP_OK) {
    doc["nvs_used_entries"]      = (uint32_t)nvsStats.used_entries;
    doc["nvs_available_entries"] = (uint32_t)nvsStats.available_entries;
  }
  doc["pwkey_inverted"]     = g_pwkeyInverted;
}

static void setAxp192LocateLed(bool enable) {
  if (!g_state.pmuType.startsWith("AXP192")) return;
  uint8_t reg32 = 0;
  if (!readI2CRegSafe(AXP192_ADDR, 0x32, reg32)) return;
  if (enable) {
    // Bit 3 = 1 (manual CHGLED control), Bits [5:4] = 10 (4Hz rapid blink)
    writeI2CReg(AXP192_ADDR, 0x32, (reg32 & ~0x38) | 0x28);
  } else {
    // Restore automatic charger-controlled CHGLED (Bit 3 = 0)
    writeI2CReg(AXP192_ADDR, 0x32, reg32 & ~0x08);
  }
}

static uint32_t getLocateRemainingSec() {
  if (!g_locateActive) return 0;
  long remMs = (long)(g_locateUntilMs - millis());
  if (remMs <= 0) return 0;
  return (uint32_t)((remMs + 999L) / 1000L);
}

static String startLocateBlink(uint32_t durationSec, const char* source) {
  pinMode(LED_GPIO, OUTPUT);
  if (durationSec == 0) {
    g_locateActive = false;
    g_locateUntilMs = 0;
    g_locateLedState = false;
    digitalWrite(LED_GPIO, LOW);
    setAxp192LocateLed(false);
    logEvent("LOCATE", "Locate LED blink stopped (%s)", source);
    return "Locate LED blink stopped.";
  }
  if (durationSec > LOCATE_MAX_SEC) durationSec = LOCATE_MAX_SEC;
  unsigned long now = millis();
  g_locateActive = true;
  g_locateUntilMs = now + (durationSec * 1000UL);
  g_locateLastToggleMs = now;
  g_locateLedState = true;
  digitalWrite(LED_GPIO, HIGH);
  setAxp192LocateLed(true);
  logEvent("LOCATE", "Locate LED blinking on GPIO %d for %lus (%s)", LED_GPIO, (unsigned long)durationSec, source);
  return String("Blinking onboard LED (GPIO ") + String(LED_GPIO) + ") for " + String(durationSec) + "s to locate '" + g_cfg.nodeId + "'.";
}

static void serviceLocateBlink(unsigned long now) {
  if (!g_locateActive) return;
  if ((long)(now - g_locateUntilMs) >= 0) {
    g_locateActive = false;
    g_locateUntilMs = 0;
    g_locateLedState = false;
    digitalWrite(LED_GPIO, LOW);
    setAxp192LocateLed(false);
    logEvent("LOCATE", "Locate LED blink completed");
    sendHeartbeatTelemetry();
    return;
  }
  if (now - g_locateLastToggleMs >= LOCATE_BLINK_STEP_MS) {
    g_locateLastToggleMs = now;
    g_locateLedState = !g_locateLedState;
    digitalWrite(LED_GPIO, g_locateLedState ? HIGH : LOW);
  }
}

static uint32_t getModemCooldownRemainingSec() {
  if (!g_modemCooldownActive) return 0;
  long remMs = (long)(g_modemCooldownUntilMs - millis());
  if (remMs <= 0) return 0;
  return (uint32_t)((remMs + 999L) / 1000L);
}

static String resumeModemFromCooldown(const char* source) {
  bool wasActive = g_modemCooldownActive;
  g_modemCooldownActive  = false;
  g_modemCooldownUntilMs = 0;
  g_atFailStreak         = 0;
  g_simNotReadySinceMs   = 0;
  g_lastCellRegMs        = 0;
  g_cellResetBackoffMs   = CELL_UNREG_RESET_MS;
  g_modemRestartPending  = false;
  g_lastWatchdogEvent    = String("SIM800 Resumed (") + source + ")";
  logEvent("MODEM", "Resuming SIM800 from cool-down (%s, wasActive=%d)", source, wasActive ? 1 : 0);

  pinMode(MODEM_PWKEY, OUTPUT);
  pinMode(MODEM_RST, OUTPUT);
  pinMode(MODEM_POWER_ON, OUTPUT);
  digitalWrite(MODEM_RST, HIGH);
  digitalWrite(MODEM_POWER_ON, HIGH);
  delayFeedWdt(150);

  initPMU();
  initSim800Modem();
  // AA3: Restart the 4-minute post-OTA modem rollback window upon resume from cooldown
  g_modemRollbackClockStartMs = millis();
  return String("SIM800 resumed (") + source + "). Modem Ready: " +
         (g_state.modemReady ? "YES" : "NO") +
         " | CPIN: " + g_state.cpinStatus +
         " | CREG: " + g_state.cregRaw;
}

static String startModemCooldown(uint32_t durationSec, const char* source) {
  if (durationSec == 0) {
    return resumeModemFromCooldown(source);
  }
  durationSec = pdu_core::clampModemCooldownSec((int)durationSec);
  logEvent("MODEM", "Starting SIM800 cool-down for %lus (%s)", (unsigned long)durationSec, source);

  // Gracefully power SIM800 down (RF + SIM + baseband off) before dropping rails
  if (g_state.modemReady) {
    String pd = sendAT("AT+CPOWD=1", 1500, "POWER DOWN", false);
    delayFeedWdt(1200);
    if (pd.indexOf("POWER DOWN") < 0) {
      String chk = sendAT("AT", 500);
      if (chk.indexOf("OK") >= 0) {
        sendAT("AT+CFUN=0", 3000);
      }
    }
  }

  pinMode(MODEM_PWKEY, OUTPUT);
  pinMode(MODEM_RST, OUTPUT);
  pinMode(MODEM_POWER_ON, OUTPUT);
  digitalWrite(MODEM_POWER_ON, LOW);
  digitalWrite(MODEM_RST, LOW);
  digitalWrite(MODEM_PWKEY, LOW);

  // Drain trailing power-down bytes so no spurious URC fires while intentionally off
  unsigned long drainEnd = millis() + 150UL;
  while (millis() < drainEnd) {
    while (SerialAT.available()) (void)SerialAT.read();
    delay(5);
  }

  g_modemCooldownActive  = true;
  g_modemCooldownUntilMs = millis() + (durationSec * 1000UL);
  g_atFailStreak         = 0;
  g_simNotReadySinceMs   = 0;
  g_lastCellRegMs        = 0;
  g_modemRestartPending  = false;
  g_newSmsUrcPending     = false;
  g_cpinChangedAlert     = false;
  g_lastReportedCpin     = "COOLDOWN";
  g_simSmsConfigured     = false;

  g_state.modemReady     = false;
  g_state.cellRegistered = false;
  g_state.cpinStatus     = "COOLDOWN";
  g_state.carrier        = "";
  g_state.cregRaw        = "0,0";
  g_state.csq            = 0;
  g_state.dbm            = -113;
  g_lastWatchdogEvent    = "SIM800 Cool-Down (" + String(durationSec) + "s)";

  return String("SIM800 powered off for ") + String(durationSec) + "s cool-down (" + source +
         "). Watchdogs paused; it will auto-resume when the timer ends.";
}

static void serviceModemCooldown(unsigned long now) {
  if (!g_modemCooldownActive) return;
  if ((long)(now - g_modemCooldownUntilMs) >= 0) {
    resumeModemFromCooldown("cooldown timer expired");
    sendHeartbeatTelemetry(true);
  }
}

static void sendRawCmdAckToServer(const String& out) {
  if (g_wsConnected) {
    wsSendText(out);
  } else if (WiFi.status() == WL_CONNECTED && g_cfg.serverHttpBase.length() > 0) {
    httpPostJson(buildHttpEndpoint("/api/esp32/events"), out);
  }
}

static void cacheCmdResultForDedup(const JsonDocument& ack, const String& serialized) {
  const char* ackType = ack["type"] | "";
  String cmdId = ack["cmd_id"] | "";
  if (cmdId.isEmpty() || strcmp(ackType, "cmd_result") != 0) return;

  String cachedJson;
  if (serialized.length() <= 1024 && serialized.endsWith("}")) {
    cachedJson = serialized.substring(0, serialized.length() - 1) + ",\"duplicate\":true}";
  } else {
    JsonDocument compact;
    compact["type"]      = "cmd_result";
    compact["cmd_id"]    = cmdId;
    compact["ok"]        = ack["ok"] | true;
    compact["duplicate"] = true;
    if (ack["error"].is<const char*>()) {
      compact["error"] = ack["error"].as<const char*>();
    }
    serializeJson(compact, cachedJson);
  }
  g_cachedCmdResults[g_cachedCmdResultPos % CACHED_CMD_RESULT_RING] = {cmdId, cachedJson};
  g_cachedCmdResultPos = (uint8_t)((g_cachedCmdResultPos + 1U) % CACHED_CMD_RESULT_RING);
}

static void sendCmdAckToServer(JsonDocument& ack) {
  String out;
  serializeJson(ack, out);
  cacheCmdResultForDedup(ack, out);
  sendRawCmdAckToServer(out);
}

static void sendHeartbeatTelemetry(bool fullModem) {
  unsigned long hbStart = millis();
  // M9: Re-apply custom DNS if a DHCP lease renewal overwrote them
  ensureCustomDnsServers();
  refreshModemTelemetry(fullModem);
  g_lastHeartbeatDurMs = (uint32_t)(millis() - hbStart);
  JsonDocument doc;
  populateStatusJson(doc, "hello");
  String json;
  serializeJson(doc, json);

  if (g_wsConnected) {
    wsSendText(json);
  } else if (WiFi.status() == WL_CONNECTED && g_cfg.serverHttpBase.length() > 0) {
    httpPostJson(buildHttpEndpoint("/api/esp32/heartbeat"), json);
  }
}

static String smsEventId(int simIndex, const String& pduHex, const String& fallbackKey) {
  String scope = g_state.imsi.length() ? g_state.imsi
               : (g_state.imei.length() ? g_state.imei : g_cfg.nodeId);
  String src = scope + ":" + String(simIndex) + ":" + (pduHex.length() ? pduHex : fallbackKey);
  unsigned char h[32];
  mbedtls_sha256((const unsigned char*)src.c_str(), src.length(), h, 0);
  char out[33];
  for (int i = 0; i < 16; i++) {
    snprintf(out + i * 2, 3, "%02x", h[i]);
  }
  return String("sms-") + out;
}

// N1 & R1: Return three distinct outcomes (DELIVERED, REJECTED, UNREACHABLE).
// Auth/routing/config HTTP errors (401/403/404/405/407/426) do NOT quarantine individual SMS slots.
static pdu_core::SmsDeliveryResult sendAckedSmsEvent(const String& eventId, const String& json) {
  bool wsRejected = false;
  g_lastSmsHttpCode = 0;
  if (g_wsConnected) {
    g_pendingSmsAckId = eventId;
    g_pendingSmsAcked = false;
    g_pendingSmsAckOk = false;
    if (wsSendText(json)) {
      unsigned long waitStart = millis();
      while (millis() - waitStart < 4000 && g_wsConnected && !g_pendingSmsAcked) {
        feedWatchdog();
        wsPollIncoming();
        delay(15);
      }
      bool acked = g_pendingSmsAcked;
      bool ackOk = g_pendingSmsAckOk;
      g_pendingSmsAckId = "";
      if (acked && ackOk) {
        g_httpsConsecFailures = 0;
        g_httpsCircuitOpenUntilMs = 0;
        g_lastSmsConfigError = "";
        return pdu_core::SMS_DELIVERED;
      }
      if (acked && !ackOk) {
        wsRejected = true;
        logEvent("SMS", "Server rejected %s over WS (ok=false) -> trying HTTPS fallback", eventId.c_str());
      } else {
        logEvent("SMS", "WS delivery ACK missing for %s (connected=%d) -> trying HTTPS fallback",
                 eventId.c_str(), g_wsConnected ? 1 : 0);
      }
    } else {
      g_pendingSmsAckId = "";
    }
  }
  // M6: HTTPS fallback circuit breaker prevents hanging every SMS during a server outage
  unsigned long now = millis();
  if (g_httpsCircuitOpenUntilMs != 0 && (long)(now - g_httpsCircuitOpenUntilMs) < 0) {
    logEvent("HTTP", "Skipping HTTPS fallback for %s (circuit breaker open)", eventId.c_str());
    return wsRejected ? pdu_core::SMS_REJECTED : pdu_core::SMS_UNREACHABLE;
  }
  if (WiFi.status() == WL_CONNECTED && g_cfg.serverHttpBase.length() > 0) {
    int code = httpPostJson(buildHttpEndpoint("/api/esp32/events"), json);
    g_lastSmsHttpCode = code;
    if (code >= 200 && code < 300) {
      g_httpsConsecFailures = 0;
      g_httpsCircuitOpenUntilMs = 0;
      g_lastSmsConfigError = "";
      return pdu_core::SMS_DELIVERED;
    }
    // R1: Auth/routing/config errors reflect device setup, not a malformed SMS — do not quarantine
    const bool configError = (code == 401 || code == 403 || code == 404 ||
                              code == 405 || code == 407 || code == 426);
    if (configError) {
      g_lastSmsConfigError = String("HTTP ") + String(code);
      logEvent("HTTP", "Server config/auth error HTTP %d for %s (not quarantining SMS)",
               code, eventId.c_str());
    } else if (code >= 400 && code < 500 && code != 408 && code != 429) {
      g_httpsConsecFailures = 0;
      g_httpsCircuitOpenUntilMs = 0;
      g_lastSmsConfigError = "";
      return pdu_core::SMS_REJECTED;
    }
    g_httpsConsecFailures++;
    if (g_httpsConsecFailures >= 2) {
      g_httpsCircuitOpenUntilMs = millis() + 60000UL;
      logEvent("HTTP", "HTTPS fallback circuit breaker opened for 60s after %d failures", g_httpsConsecFailures);
    }
  }
  return wsRejected ? pdu_core::SMS_REJECTED : pdu_core::SMS_UNREACHABLE;
}

static pdu_core::SmsDeliveryResult reportInboundSmsToServer(int msgIndex, const String& sender, const String& text,
                                                            const String& pduHex, const String& udhHex,
                                                            const String& smsc, const String& sentAt,
                                                            String* outEventId = nullptr) {
  String eventId = smsEventId(msgIndex, pduHex, sender + "|" + text);
  if (outEventId) *outEventId = eventId;
  JsonDocument doc;
  doc["type"]      = "sms_received";
  doc["event_id"]  = eventId;
  doc["node_id"]   = g_cfg.nodeId;
  doc["imsi"]      = g_state.imsi;
  doc["sender"]    = sender;
  doc["text"]      = text;
  if (udhHex.length() > 0) doc["udh"] = udhHex;
  if (smsc.length() > 0)   doc["smsc"] = smsc;
  if (pduHex.length() > 0) doc["pdu"] = pduHex;
  if (sentAt.length() > 0) doc["sent_at"] = sentAt;
  doc["timestamp"] = isSystemTimeValid() ? getIsoTimestampUtc() : (sentAt.length() ? sentAt : getIsoTimestampUtc());

  String json;
  serializeJson(doc, json);
  return sendAckedSmsEvent(eventId, json);
}

// L6: Report undecodable SIM PDU to server so it can be archived and cleared from SIM storage
static pdu_core::SmsDeliveryResult reportUndecodableSmsToServer(int msgIndex, const String& rawPdu,
                                                                const String& reason,
                                                                String* outEventId = nullptr) {
  String eventId = smsEventId(msgIndex, rawPdu, "undecodable:" + String(msgIndex));
  if (outEventId) *outEventId = eventId;
  JsonDocument doc;
  doc["type"]      = "sms_undecodable";
  doc["event_id"]  = eventId;
  doc["node_id"]   = g_cfg.nodeId;
  doc["imsi"]      = g_state.imsi;
  doc["sim_index"] = msgIndex;
  doc["raw_pdu"]   = rawPdu;
  doc["reason"]    = reason;
  doc["timestamp"] = getIsoTimestampUtc();

  String json;
  serializeJson(doc, json);
  return sendAckedSmsEvent(eventId, json);
}

static void reportModemEventToServer(const String& eventName, const String& detail) {
  JsonDocument doc;
  doc["type"]      = "modem_event";
  doc["node_id"]   = g_cfg.nodeId;
  doc["event"]     = eventName;
  doc["detail"]    = detail;
  doc["cpin"]      = g_state.cpinStatus;
  doc["timestamp"] = getIsoTimestampUtc();
  String json;
  serializeJson(doc, json);
  if (g_wsConnected) {
    wsSendText(json);
  } else if (WiFi.status() == WL_CONNECTED && g_cfg.serverHttpBase.length() > 0) {
    unsigned long now = millis();
    if (g_httpsCircuitOpenUntilMs == 0 || (long)(now - g_httpsCircuitOpenUntilMs) >= 0) {
      httpPostJson(buildHttpEndpoint("/api/esp32/events"), json);
    }
  }
}

static void reportIncomingCallToServer(const String& caller) {
  JsonDocument doc;
  doc["type"]      = "call_ring";
  doc["node_id"]   = g_cfg.nodeId;
  doc["imsi"]      = g_state.imsi;
  doc["caller"]    = caller;
  doc["action"]    = "hangup";
  doc["timestamp"] = getIsoTimestampUtc();

  String json;
  serializeJson(doc, json);

  if (g_wsConnected) {
    wsSendText(json);
  } else if (WiFi.status() == WL_CONNECTED && g_cfg.serverHttpBase.length() > 0) {
    httpPostJson(buildHttpEndpoint("/api/esp32/events"), json);
  }
}

// M10 / L10 / N13: Unified atomic configuration parser & validator shared by /api/config and WS set_config.
static bool applyConfigJson(const JsonDocument& doc, RuntimeConfig& next,
                            ConfigChangeFlags& flags, String& err) {
  flags = ConfigChangeFlags{};
  err = "";

  // 1. Validate all provided fields into `next` without mutating live g_cfg on error
  if (doc["node_id"].is<const char*>()) {
    String v = doc["node_id"].as<String>();
    v.trim();
    if (!pdu_core::isValidNodeId(std::string(v.c_str(), v.length()))) {
      err = "node_id must be 1-19 chars from [A-Za-z0-9_-] (keeps Rescue AP SSID <= 32 bytes)";
      return false;
    }
    if (v != next.nodeId) { next.nodeId = v; flags.wsChanged = true; }
  }

  if (doc["ws_url"].is<const char*>()) {
    String v = doc["ws_url"].as<String>();
    v.trim();
    if (!pdu_core::isValidWsUrl(std::string(v.c_str(), v.length()))) {
      err = "ws_url must be empty or a valid ws:// / wss:// URL (<= 200 chars)";
      return false;
    }
    if (v != next.serverWsUrl) { next.serverWsUrl = v; flags.wsChanged = true; }
  }

  if (doc["http_base"].is<const char*>()) {
    String v = doc["http_base"].as<String>();
    v.trim();
    if (!pdu_core::isValidHttpBase(std::string(v.c_str(), v.length()))) {
      err = "http_base must be empty or a valid http:// / https:// URL (<= 200 chars)";
      return false;
    }
    next.serverHttpBase = v;
  }

  if (doc["wifi_ssid"].is<const char*>()) {
    // Preserve leading/trailing spaces (valid in 802.11 SSIDs); reject control chars and >32 bytes
    String v = doc["wifi_ssid"].as<String>();
    if (v.length() > 32) {
      err = "wifi_ssid must be at most 32 bytes";
      return false;
    }
    for (size_t i = 0; i < v.length(); i++) {
      uint8_t ch = (uint8_t)v[i];
      if (ch < 0x20 || ch == 0x7F) {
        err = "wifi_ssid cannot contain control characters";
        return false;
      }
    }
    if (v != next.wifiSsid) { next.wifiSsid = v; flags.wifiChanged = true; }
  }

  if (doc["clear_wifi_pass"].is<bool>() && doc["clear_wifi_pass"].as<bool>()) {
    if (next.wifiPass.length() > 0) { next.wifiPass = ""; flags.wifiChanged = true; }
  } else if (doc["wifi_pass"].is<const char*>()) {
    String v = doc["wifi_pass"].as<String>();
    if (v.length() > 64) {
      err = "wifi_pass must be at most 64 chars";
      return false;
    }
    if (v.length() > 0 && v != next.wifiPass) { next.wifiPass = v; flags.wifiChanged = true; }
  }

  auto applyIpv4Field = [&](const char* key, String& dst, bool isDns) -> bool {
    if (!doc[key].is<const char*>()) return true;
    String v = doc[key].as<String>();
    v.trim();
    if (!pdu_core::isValidIpv4(std::string(v.c_str(), v.length()))) {
      err = String(key) + " must be empty or a valid IPv4 address";
      return false;
    }
    if (v != dst) {
      dst = v;
      if (isDns) flags.dnsChanged = true;
      else flags.wifiChanged = true;
    }
    return true;
  };
  if (!applyIpv4Field("static_ip", next.staticIp, false)) return false;
  if (!applyIpv4Field("gateway",   next.gateway,  false)) return false;
  if (!applyIpv4Field("subnet",    next.subnet,   false)) return false;
  if (!applyIpv4Field("dns1",      next.dns1,     true))  return false;
  if (!applyIpv4Field("dns2",      next.dns2,     true))  return false;

  if (doc["ipv6_enabled"].is<bool>()) {
    bool v = doc["ipv6_enabled"].as<bool>();
    if (v != next.enableIpv6) { next.enableIpv6 = v; flags.wifiChanged = true; }
  }

  const bool clearSimPin = (doc["clear_sim_pin"].is<bool>() && doc["clear_sim_pin"].as<bool>());
  if (clearSimPin) {
    if (next.simPin.length() > 0) flags.simPinChanged = true;
    next.simPin = "";
  } else if (doc["sim_pin"].is<const char*>()) {
    String v = doc["sim_pin"].as<String>();
    v.trim();
    if (v.length() > 0) {
      if (!isValidSimPin(v)) {
        err = "SIM PIN must be 4-8 digits";
        return false;
      }
      if (v != next.simPin) { next.simPin = v; flags.simPinChanged = true; }
    }
  }

  if (doc["ntp_server_1"].is<const char*>()) {
    String v = doc["ntp_server_1"].as<String>();
    v.trim();
    if (v.length() > 0) {
      if (!pdu_core::isValidNtpHost(std::string(v.c_str(), v.length()))) {
        err = "ntp_server_1 is invalid";
        return false;
      }
      if (v != next.ntpServer1) { next.ntpServer1 = v; flags.ntpChanged = true; }
    }
  }
  if (doc["ntp_server_2"].is<const char*>()) {
    String v = doc["ntp_server_2"].as<String>();
    v.trim();
    if (v.length() > 0 && !pdu_core::isValidNtpHost(std::string(v.c_str(), v.length()))) {
      err = "ntp_server_2 is invalid";
      return false;
    }
    if (v != next.ntpServer2) { next.ntpServer2 = v; flags.ntpChanged = true; }
  }
  if (doc["ntp_tz"].is<const char*>()) {
    String v = doc["ntp_tz"].as<String>();
    v.trim();
    if (v.length() > 0) {
      if (!pdu_core::isValidNtpTz(std::string(v.c_str(), v.length()))) {
        err = "ntp_tz must be 1-64 printable ASCII characters";
        return false;
      }
      if (v != next.ntpTz) { next.ntpTz = v; flags.ntpChanged = true; }
    }
  }

  if (doc["tls_insecure"].is<bool>()) {
    bool v = doc["tls_insecure"].as<bool>();
    if (v != next.tlsInsecure) { next.tlsInsecure = v; flags.wsChanged = true; }
  }

  // N13, L10 & R8: Explicit clear_custom_ca flag; empty custom_ca is ignored unless clear_custom_ca is set
  const bool clearCa = (doc["clear_custom_ca"].is<bool>() && doc["clear_custom_ca"].as<bool>());
  if (clearCa) {
    if (next.customCaPem.length() > 0) { next.customCaPem = ""; flags.wsChanged = true; }
  } else if (doc["custom_ca"].is<const char*>()) {
    String v = doc["custom_ca"].as<String>();
    v.trim();
    if (v.length() > 0) {
      if (!pdu_core::isValidCustomCaPem(std::string(v.c_str(), v.length()))) {
        err = "custom_ca must be valid PEM containing BEGIN/END CERTIFICATE (<= 8192 bytes)";
        return false;
      }
      if (v != next.customCaPem) { next.customCaPem = v; flags.wsChanged = true; }
    }
  }

  if (doc["clear_api_key"].is<bool>() && doc["clear_api_key"].as<bool>()) {
    if (next.apiKey.length() > 0) { next.apiKey = ""; flags.wsChanged = true; }
  } else if (doc["api_key"].is<const char*>()) {
    String v = doc["api_key"].as<String>();
    v.trim();
    if (v.length() > 160) {
      err = "api_key too long";
      return false;
    }
    if (v.length() > 0 && v != next.apiKey) { next.apiKey = v; flags.wsChanged = true; }
  }

  if (doc["clear_ota_pass"].is<bool>() && doc["clear_ota_pass"].as<bool>()) {
    if (next.otaPass.length() > 0) { next.otaPass = ""; flags.otaChanged = true; }
  } else if (doc["ota_pass"].is<const char*>()) {
    String v = doc["ota_pass"].as<String>();
    v.trim();
    if (v.length() > 0) {
      if (v.length() < 8 || v.length() > 64) {
        err = "ota_pass must be 8-64 characters";
        return false;
      }
      if (v != next.otaPass) { next.otaPass = v; flags.otaChanged = true; }
    }
  }

  const bool clearWebPass = (doc["clear_web_pass"].is<bool>() && doc["clear_web_pass"].as<bool>());
  if (clearWebPass) {
    next.webPass = "";
  } else if (doc["web_pass"].is<const char*>()) {
    String v = doc["web_pass"].as<String>();
    v.trim();
    if (v.length() > 0) {
      if (v.length() < 8 || v.length() > 64) {
        err = "Web UI password must be 8-64 characters";
        return false;
      }
      next.webPass = v;
    }
  }

  if (doc["rotate_ap_pass"].is<bool>() && doc["rotate_ap_pass"].as<bool>()) {
    next.apPass = generateRandomApPass(false);
    flags.apPassRotated = true;
  }

  if (doc["board_rev"].is<int>()) {
    int rev = doc["board_rev"].as<int>();
    if (rev != 13 && rev != 14) {
      err = "board_rev must be 13 or 14";
      return false;
    }
    next.boardRev = rev;
  }

  if (doc["pmu_mode"].is<const char*>()) {
    String pm = String(doc["pmu_mode"].as<const char*>());
    pm.trim();
    if (!pdu_core::isValidPmuMode(std::string(pm.c_str(), pm.length()))) {
      err = "pmu_mode must be auto, no_battery, ups_100, ups_80, or ups_80_cold_reset";
      return false;
    }
    if (pm != next.pmuMode) {
      next.pmuMode = pm;
      flags.pmuChanged = true;
    }
  }

  return true;
}

static bool isRecentCmdId(const String& cmdId) {
  if (cmdId.isEmpty()) return false;
  for (int i = 0; i < RECENT_CMD_ID_RING; i++) {
    if (g_recentCmdIds[i] == cmdId) return true;
  }
  return false;
}

static void recordRecentCmdId(const String& cmdId) {
  if (cmdId.isEmpty()) return;
  g_recentCmdIds[g_recentCmdHead] = cmdId;
  g_recentCmdHead = (g_recentCmdHead + 1) % RECENT_CMD_ID_RING;
}

static void handleServerMessage(const String& payload) {
  g_lastWsRxMs = millis();
  JsonDocument doc;
  if (deserializeJson(doc, payload)) return;

  String type = doc["type"] | "";
  String cmdId = doc["cmd_id"] | "";

  if (type == "pong" || type == "hello_ack") {
    return;
  }

  // N14, R9 & S2: Deduplicate retried server commands, searching the reply cache newest-first.
  // If the original result aged out of the 8-entry cache, reply with result_unknown:true (no "ok").
  if (cmdId.length() > 0 && type != "ack" && type != "ping" && isRecentCmdId(cmdId)) {
    logEvent("WSS", "Duplicate server command '%s' (cmd_id=%s) -> replaying cached result",
             type.c_str(), cmdId.c_str());
    for (int k = 1; k <= CACHED_CMD_RESULT_RING; k++) {
      const CachedCmdResult& r =
          g_cachedCmdResults[(g_cachedCmdResultPos + CACHED_CMD_RESULT_RING - k) % CACHED_CMD_RESULT_RING];
      if (r.cmdId == cmdId && r.json.length() > 0) {
        sendRawCmdAckToServer(r.json);
        return;
      }
    }
    JsonDocument dupAck;
    dupAck["type"]           = "cmd_result";
    dupAck["cmd_id"]         = cmdId;
    dupAck["duplicate"]      = true;
    dupAck["result_unknown"] = true;
    String dupOut;
    serializeJson(dupAck, dupOut);
    sendRawCmdAckToServer(dupOut);
    return;
  }

  // M4, N14 & S2: While an SMS batch is waiting for ACKs, handle only ack and ping immediately;
  // defer all other commands (deduped by cmd_id) and send an immediate cmd_queued notice.
  if (g_deferCommands && type != "ack" && type != "ping") {
    if (cmdId.length() > 0) {
      for (int i = 0; i < g_deferredCmdCount; i++) {
        if (g_deferredCmdIds[i] == cmdId) {
          logEvent("WSS", "Duplicate deferred '%s' (cmd_id=%s) -> re-sending cmd_queued",
                   type.c_str(), cmdId.c_str());
          JsonDocument queuedDup;
          queuedDup["type"]      = "cmd_queued";
          queuedDup["cmd_id"]    = cmdId;
          queuedDup["queued"]    = i + 1;
          queuedDup["duplicate"] = true;
          String qOut;
          serializeJson(queuedDup, qOut);
          sendRawCmdAckToServer(qOut);
          return;
        }
      }
    }
    if (g_deferredCmdCount < 4) {
      g_deferredCmds[g_deferredCmdCount] = payload;
      g_deferredCmdIds[g_deferredCmdCount] = cmdId;
      g_deferredCmdCount++;
      logEvent("WSS", "Deferred '%s' command until SMS batch finishes (queued=%d)",
               type.c_str(), g_deferredCmdCount);
      if (cmdId.length() > 0) {
        JsonDocument queued;
        queued["type"]   = "cmd_queued";
        queued["cmd_id"] = cmdId;
        queued["queued"] = g_deferredCmdCount;
        String qOut;
        serializeJson(queued, qOut);
        sendRawCmdAckToServer(qOut);
      }
    } else {
      // S2: Never cache transient "busy" replies so a retry runs normally and returns the real result
      JsonDocument busy;
      busy["type"]   = "cmd_result";
      busy["cmd_id"] = cmdId;
      busy["ok"]     = false;
      busy["error"]  = "busy: SMS batch in progress";
      String bOut;
      serializeJson(busy, bOut);
      sendRawCmdAckToServer(bOut);
    }
    return;
  }

  if (cmdId.length() > 0 && type != "ack" && type != "ping") {
    recordRecentCmdId(cmdId);
  }

  if (type == "ack") {
    String evId = doc["event_id"] | "";
    if (evId.length() > 0 && evId == g_pendingSmsAckId) {
      g_pendingSmsAcked = true;
      g_pendingSmsAckOk = doc["ok"] | true;
    }
    return;
  }

  if (type == "ping") {
    JsonDocument pong;
    pong["type"]     = cmdId.length() ? "cmd_result" : "pong";
    if (cmdId.length()) pong["cmd_id"] = cmdId;
    pong["ok"]       = true;
    pong["time_utc"] = getIsoTimestampUtc();
    sendCmdAckToServer(pong);
    return;
  }

  if (type == "send_sms") {
    if (g_modemCooldownActive) {
      JsonDocument ack;
      ack["type"]   = "cmd_result";
      ack["cmd_id"] = cmdId;
      ack["ok"]     = false;
      ack["error"]  = "SIM800 is paused in cool-down (" + String(getModemCooldownRemainingSec()) + "s remaining); resume first";
      sendCmdAckToServer(ack);
      return;
    }
    String recipient = doc["destination"] | (doc["recipient"] | "");
    String text = doc["text"] | "";
    String err;
    uint8_t usedRef = g_multipartRef;
    JsonDocument ack;
    ack["type"]    = "cmd_result";
    ack["cmd_id"]  = cmdId;
    ack["udh_ref"] = usedRef;
    JsonArray tpmrs = ack["tpmrs"].to<JsonArray>();
    SmsSendMeta meta;
    bool ok = sendSmsPdu(recipient, text, err, &tpmrs, &meta);
    std::string maskedRecipient = pdu_core::maskPhoneForLog(std::string(recipient.c_str(), recipient.length()));
    if (ok) {
      logEvent("SMS", "Outbound SMS to %s sent OK (%u %s part%s)",
               maskedRecipient.c_str(), (unsigned)meta.plannedParts,
               meta.useGsm7 ? "GSM-7" : "UCS-2", meta.plannedParts == 1 ? "" : "s");
    } else {
      logEvent("SMS", "Outbound SMS to %s failed: %s", maskedRecipient.c_str(), err.c_str());
    }
    ack["ok"] = ok;
    if (meta.plannedParts > 0) {
      ack["parts"]    = (uint32_t)meta.plannedParts;
      ack["encoding"] = meta.useGsm7 ? "gsm7" : "ucs2";
    }
    if (!ok) ack["error"] = err;
    sendCmdAckToServer(ack);
    return;
  }

  if (type == "at") {
    if (g_modemCooldownActive) {
      JsonDocument ack;
      ack["type"]     = "cmd_result";
      ack["cmd_id"]   = cmdId;
      ack["ok"]       = false;
      ack["response"] = "";
      ack["error"]    = "SIM800 is paused in cool-down (" + String(getModemCooldownRemainingSec()) + "s remaining); resume first";
      sendCmdAckToServer(ack);
      return;
    }
    String cmd = doc["cmd"] | (doc["command"] | "ATI");
    uint32_t timeoutMs = doc["timeout_ms"] | 4000;
    if (timeoutMs < 100UL) timeoutMs = 100UL;
    if (timeoutMs > 60000UL) timeoutMs = 60000UL;
    String resp = sendAT(cmd, timeoutMs);
    JsonDocument ack;
    ack["type"]     = "cmd_result";
    ack["cmd_id"]   = cmdId;
    ack["ok"]       = (resp.length() > 0 && resp.indexOf("ERROR") < 0);
    ack["response"] = resp;
    sendCmdAckToServer(ack);
    return;
  }

  if (type == "send_ussd" || type == "ussd") {
    if (g_modemCooldownActive) {
      JsonDocument ack;
      ack["type"]     = "cmd_result";
      ack["cmd_id"]   = cmdId;
      ack["ok"]       = false;
      ack["response"] = "";
      ack["error"]    = "SIM800 is paused in cool-down (" + String(getModemCooldownRemainingSec()) + "s remaining); resume first";
      sendCmdAckToServer(ack);
      return;
    }
    String code = doc["code"] | (doc["ussd"] | "*100#");
    String resp, err;
    bool ok = runUssdCommand(code, resp, err);

    JsonDocument ack;
    ack["type"]     = "cmd_result";
    ack["cmd_id"]   = cmdId;
    ack["ok"]       = ok;
    ack["response"] = resp;
    if (!ok && err.length() > 0) ack["error"] = err;
    sendCmdAckToServer(ack);
    return;
  }

  auto executeSafeFlushSim = [&](bool forceDelete, bool allowUnconfirmed,
                                 JsonArrayConst confirmArr, JsonDocument& ackOut) {
    refreshModemTelemetry();
    int beforeUsed = g_state.simUsed;
    // N2: Repeat poll passes while making progress (up to 60s) so healthy queues >5 SMS are delivered first
    unsigned long drainStart = millis();
    for (;;) {
      feedWatchdog();
      int passBefore = g_state.simUsed;
      pollSimSmsMessages();
      refreshModemTelemetry();
      if (g_state.simUsed == 0 || g_state.simUsed >= passBefore || (millis() - drainStart > 60000UL)) {
        break;
      }
    }
    int afterPollUsed = g_state.simUsed;
    int deliveredDeleted = max(0, beforeUsed - afterPollUsed);

    if (afterPollUsed == 0) {
      clearSmsRejectState();
      ackOut["ok"]                  = true;
      ackOut["deleted"]             = deliveredDeleted;
      ackOut["undelivered_deleted"] = 0;
      ackOut["sim_used"]            = g_state.simUsed;
      ackOut["sim_size"]            = g_state.simTotal;
      ackOut["report"]              = "Polled and delivered all stored SMS. Deleted: " + String(deliveredDeleted) +
                                      " | Used slots: " + String(g_state.simUsed) + "/" + String(g_state.simTotal);
      return;
    }

    const bool hasConfirmList = (!confirmArr.isNull() && confirmArr.size() > 0);
    auto confirmedHashForIndex = [&](int slotIdx) -> String {
      if (!hasConfirmList) return String();
      for (JsonObjectConst c : confirmArr) {
        if ((c["index"] | -1) == slotIdx) {
          String h = c["pdu_hash"] | "";
          h.trim();
          h.toLowerCase();
          return h;
        }
      }
      return String();
    };

    String cmgl = sendAT("AT+CMGL=4", 5000);

    // S4 & T4: Two-phase confirmed force-delete: delete ONLY slots whose live PDU FNV-1a hash matches
    // what the server already archived. Report mismatched confirmed slots explicitly and set ok=false,
    // partial=true whenever any confirmed slot mismatched or failed AT+CMGD.
    if (forceDelete && hasConfirmList) {
      JsonArray deletedIdx    = ackOut["deleted_indexes"].to<JsonArray>();
      JsonArray keptIdx       = ackOut["kept_indexes"].to<JsonArray>();
      JsonArray mismatchedIdx = ackOut["mismatched_indexes"].to<JsonArray>();
      bool allDelOk = true;
      int undeliveredDeleted = 0;
      int pPos = 0;
      while (true) {
        int hdr = cmgl.indexOf("+CMGL:", pPos);
        if (hdr < 0) break;
        int lineEnd = cmgl.indexOf('\n', hdr);
        if (lineEnd < 0) break;
        String hdrLine = cmgl.substring(hdr + 6, lineEnd);
        hdrLine.trim();
        int c1 = hdrLine.indexOf(',');
        int idx = (c1 > 0) ? hdrLine.substring(0, c1).toInt() : -1;

        int pduStart = lineEnd + 1;
        int pduEnd = cmgl.indexOf('\n', pduStart);
        if (pduEnd < 0) pduEnd = cmgl.length();
        String pduLine = cmgl.substring(pduStart, pduEnd);
        pduLine.trim();
        pPos = pduEnd + 1;

        if (idx >= 0 && pduLine.length() > 0) {
          uint32_t h = pdu_core::fnv1a32(pduLine.c_str(), pduLine.length());
          char hBuf[9];
          snprintf(hBuf, sizeof(hBuf), "%08lx", (unsigned long)h);
          String want = confirmedHashForIndex(idx);
          if (want.length() > 0) {
            if (want == String(hBuf)) {
              feedWatchdog();
              String delResp = sendAT(String("AT+CMGD=") + String(idx), 5000);
              if (delResp.indexOf("OK") >= 0) {
                undeliveredDeleted++;
                deletedIdx.add(idx);
                if (idx < SMS_SLOT_TRACK_MAX) g_slotRejects[idx] = SlotReject{};
              } else {
                allDelOk = false;
                keptIdx.add(idx);
              }
            } else {
              // T4: Confirmed slot's live PDU hash changed -> keep safely and flag mismatch
              keptIdx.add(idx);
              mismatchedIdx.add(idx);
            }
          } else {
            keptIdx.add(idx);
          }
        }
      }
      refreshModemTelemetry();
      const bool hasMismatch = (mismatchedIdx.size() > 0);
      const bool fullOk      = (allDelOk && !hasMismatch);
      ackOut["ok"]           = fullOk;
      if (!fullOk) {
        ackOut["partial"]    = true;
        if (!allDelOk && hasMismatch) {
          ackOut["error"]    = "Some confirmed slots failed AT+CMGD and others had mismatched PDU hashes";
        } else if (hasMismatch) {
          ackOut["error"]    = "One or more confirmed slots had mismatched PDU hashes and were kept";
        } else {
          ackOut["error"]    = "One or more confirmed AT+CMGD calls failed";
        }
      }
      ackOut["deleted"]             = deliveredDeleted + undeliveredDeleted;
      ackOut["undelivered_deleted"] = undeliveredDeleted;
      ackOut["sim_used"]            = g_state.simUsed;
      ackOut["sim_size"]            = g_state.simTotal;
      ackOut["report"]              = "Two-phase force flush completed. Delivered: " + String(deliveredDeleted) +
                                      " | Confirmed deleted: " + String(undeliveredDeleted) +
                                      " | Mismatched: " + String((unsigned)mismatchedIdx.size()) +
                                      " | Kept: " + String((unsigned)keptIdx.size()) +
                                      " | Used slots: " + String(g_state.simUsed) + "/" + String(g_state.simTotal);
      return;
    }

    // N2, R4 & S4: Snapshot exact remaining (index, PDU, hash) once; never call AT+CMGD=1,4.
    constexpr int kMaxFlushSnap = 32;
    int snapIndices[kMaxFlushSnap];
    int snapCount = 0;
    bool hasOverflow = false;

    JsonArray remList = ackOut["remaining"].to<JsonArray>();
    int pPos = 0;
    while (true) {
      int hdr = cmgl.indexOf("+CMGL:", pPos);
      if (hdr < 0) break;
      int lineEnd = cmgl.indexOf('\n', hdr);
      if (lineEnd < 0) break;
      String hdrLine = cmgl.substring(hdr + 6, lineEnd);
      hdrLine.trim();
      int c1 = hdrLine.indexOf(',');
      int idx = (c1 > 0) ? hdrLine.substring(0, c1).toInt() : -1;

      int pduStart = lineEnd + 1;
      int pduEnd = cmgl.indexOf('\n', pduStart);
      if (pduEnd < 0) pduEnd = cmgl.length();
      String pduLine = cmgl.substring(pduStart, pduEnd);
      pduLine.trim();
      pPos = pduEnd + 1;

      if (idx >= 0 && pduLine.length() > 0) {
        if (snapCount < kMaxFlushSnap) {
          snapIndices[snapCount++] = idx;
          uint32_t h = pdu_core::fnv1a32(pduLine.c_str(), pduLine.length());
          char hBuf[9];
          snprintf(hBuf, sizeof(hBuf), "%08lx", (unsigned long)h);
          JsonObject o = remList.add<JsonObject>();
          o["index"]    = idx;
          o["pdu"]      = pduLine;
          o["pdu_hash"] = hBuf;
        } else {
          hasOverflow = true;
        }
      }
    }

    if (!forceDelete) {
      ackOut["ok"]                    = false;
      ackOut["error"]                 = "Undelivered SMS remain on SIM; archive remaining[] then pass force=true with confirm=[{index,pdu_hash}]";
      ackOut["deleted"]               = deliveredDeleted;
      ackOut["undelivered_remaining"] = afterPollUsed;
      ackOut["undelivered_deleted"]   = 0;
      ackOut["sim_used"]              = afterPollUsed;
      ackOut["sim_size"]              = g_state.simTotal;
      if (hasOverflow) ackOut["truncated"] = true;
      ackOut["report"]                = "Delivered " + String(deliveredDeleted) + " SMS, but " + String(afterPollUsed) +
                                        " undelivered SMS remain on SIM (indexes + PDUs + pdu_hash attached). Re-run with force=true and confirm[].";
      return;
    }

    if (!allowUnconfirmed) {
      ackOut["ok"]                    = false;
      ackOut["error"]                 = "force=true requires confirm=[{index,pdu_hash},...] (or explicit unconfirmed=true)";
      ackOut["deleted"]               = deliveredDeleted;
      ackOut["undelivered_remaining"] = afterPollUsed;
      ackOut["undelivered_deleted"]   = 0;
      ackOut["sim_used"]              = afterPollUsed;
      ackOut["sim_size"]              = g_state.simTotal;
      ackOut["report"]                = "Refused unconfirmed force delete: pass confirm[] from the snapshot (or unconfirmed=true).";
      return;
    }

    if (hasOverflow) {
      ackOut["ok"]                    = false;
      ackOut["error"]                 = "More than 32 undelivered SMS remain; refusing force delete to avoid losing unexported PDUs";
      ackOut["deleted"]               = deliveredDeleted;
      ackOut["undelivered_remaining"] = afterPollUsed;
      ackOut["undelivered_deleted"]   = 0;
      ackOut["sim_used"]              = afterPollUsed;
      ackOut["sim_size"]              = g_state.simTotal;
      ackOut["report"]                = "Refused force delete: >32 undelivered messages could not all fit in one response.";
      return;
    }

    bool allDelOk = true;
    int undeliveredDeleted = 0;
    for (int i = 0; i < snapCount; i++) {
      feedWatchdog();
      int idx = snapIndices[i];
      String delResp = sendAT(String("AT+CMGD=") + String(idx), 5000);
      if (delResp.indexOf("OK") >= 0) {
        undeliveredDeleted++;
        if (idx >= 0 && idx < SMS_SLOT_TRACK_MAX) g_slotRejects[idx] = SlotReject{};
      } else {
        allDelOk = false;
      }
    }
    refreshModemTelemetry();
    ackOut["ok"]                  = allDelOk;
    if (!allDelOk) ackOut["error"]= "One or more indexed AT+CMGD calls failed";
    ackOut["deleted"]             = deliveredDeleted + undeliveredDeleted;
    ackOut["undelivered_deleted"] = undeliveredDeleted;
    ackOut["sim_used"]            = g_state.simUsed;
    ackOut["sim_size"]            = g_state.simTotal;
    ackOut["report"]              = "Unconfirmed force-flush completed. Delivered: " + String(deliveredDeleted) +
                                    " | Undelivered deleted: " + String(undeliveredDeleted) +
                                    " | Used slots: " + String(g_state.simUsed) + "/" + String(g_state.simTotal);
  };

  if (type == "flush_sim") {
    bool forceDelete = doc["force"] | false;
    bool allowUnconfirmed = doc["unconfirmed"] | false;
    JsonArrayConst confirmArr = doc["confirm"].as<JsonArrayConst>();
    JsonDocument ack;
    ack["type"]   = "cmd_result";
    ack["cmd_id"] = cmdId;
    executeSafeFlushSim(forceDelete, allowUnconfirmed, confirmArr, ack);
    sendCmdAckToServer(ack);
    return;
  }

  if (type == "reset_modem" || type == "hard_reset" || type == "reinit") {
    hardResetSim800("Remote Server Reset Command");
    JsonDocument ack;
    ack["type"]   = "cmd_result";
    ack["cmd_id"] = cmdId;
    ack["ok"]     = g_state.modemReady;
    ack["report"] = "SIM800 hardware reset completed. Modem Ready: " + String(g_state.modemReady ? "YES" : "NO");
    sendCmdAckToServer(ack);
    sendHeartbeatTelemetry();
    return;
  }

  if (type == "reboot_esp32") {
    // V3: Do not confirm PENDING_VERIFY before reboot so rebooting a pending image can roll back.
    JsonDocument ack;
    ack["type"]   = "cmd_result";
    ack["cmd_id"] = cmdId;
    ack["ok"]     = true;
    ack["report"] = "ESP32 rebooting now...";
    sendCmdAckToServer(ack);
    delay(300);
    ESP.restart();
    return;
  }

  if (type == "modem_cooldown" || type == "modem_resume") {
    uint32_t dur = (type == "modem_resume")
      ? 0U
      : (doc["duration_sec"].is<int>()
          ? pdu_core::clampModemCooldownSec(doc["duration_sec"].as<int>())
          : MODEM_COOLDOWN_DEFAULT_SEC);
    String rep = startModemCooldown(dur, "Remote Server");
    JsonDocument ack;
    ack["type"]                         = "cmd_result";
    ack["cmd_id"]                       = cmdId;
    ack["ok"]                           = (dur > 0U) ? g_modemCooldownActive : g_state.modemReady;
    ack["modem_cooldown"]               = g_modemCooldownActive;
    ack["modem_cooldown_remaining_sec"] = getModemCooldownRemainingSec();
    ack["duration_sec"]                 = dur;
    ack["report"]                       = rep;
    sendCmdAckToServer(ack);
    sendHeartbeatTelemetry(dur == 0U);
    return;
  }

  if (type == "locate_blink" || type == "identify") {
    uint32_t dur = doc["duration_sec"].is<int>() ? (uint32_t)max(0, (int)doc["duration_sec"].as<int>()) : LOCATE_DEFAULT_SEC;
    String rep = startLocateBlink(dur, "Remote Server");
    JsonDocument ack;
    ack["type"]                 = "cmd_result";
    ack["cmd_id"]               = cmdId;
    ack["ok"]                   = true;
    ack["locating"]             = g_locateActive;
    ack["locate_remaining_sec"] = getLocateRemainingSec();
    ack["duration_sec"]         = dur;
    ack["led_gpio"]             = LED_GPIO;
    ack["report"]               = rep;
    sendCmdAckToServer(ack);
    sendHeartbeatTelemetry();
    return;
  }

  if (type == "ota_update") {
    String url = doc["url"] | "";
    String sha = doc["sha256"] | "";
    String err;
    bool ok = false;
    // V3: Refuse remote OTA while current image is PENDING_VERIFY so the rollback fallback slot is never overwritten.
    if (g_otaPendingVerify) {
      err = "Refused OTA while current firmware is PENDING_VERIFY (would overwrite rollback fallback); wait until confirmed";
    } else {
      // U6: Remote server OTA never allows downgrades (only local LAN admin can override).
      ok = performHttpUrlOta(url, err, sha, false);
    }
    JsonDocument ack;
    ack["type"]   = "cmd_result";
    ack["cmd_id"] = cmdId;
    ack["ok"]     = ok;
    if (!ok) ack["error"] = err;
    sendCmdAckToServer(ack);
    if (ok) {
      delay(400);
      ESP.restart();
    }
    return;
  }

  if (type == "get_config") {
    refreshModemTelemetry();
    JsonDocument ack;
    populateStatusJson(ack, "cmd_result");
    ack["cmd_id"]        = cmdId;
    ack["ok"]            = true;
    ack["has_sim_pin"]   = (g_cfg.simPin.length() > 0);
    ack["custom_ca"]     = g_cfg.customCaPem;
    ack["has_wifi_pass"] = (g_cfg.wifiPass.length() > 0);
    ack["has_api_key"]   = (g_cfg.apiKey.length() > 0);
    ack["has_ota_pass"]  = (g_cfg.otaPass.length() > 0);
    ack["has_web_pass"]  = (g_cfg.webPass.length() > 0);
    sendCmdAckToServer(ack);
    return;
  }

  if (type == "set_config") {
    RuntimeConfig next = g_cfg;
    ConfigChangeFlags flags;
    String err;
    if (!applyConfigJson(doc, next, flags, err)) {
      JsonDocument ack;
      ack["type"]   = "cmd_result";
      ack["cmd_id"] = cmdId;
      ack["ok"]     = false;
      ack["error"]  = err;
      sendCmdAckToServer(ack);
      return;
    }
    // R8: Persist to NVS BEFORE committing to live g_cfg so a failed NVS/CA write changes nothing
    String saveErr;
    bool nvsOk = saveRuntimeConfig(next, &saveErr);
    if (!nvsOk) {
      JsonDocument ack;
      ack["type"]   = "cmd_result";
      ack["cmd_id"] = cmdId;
      ack["ok"]     = false;
      ack["error"]  = saveErr.length() ? saveErr : "Failed to persist configuration to NVS flash";
      sendCmdAckToServer(ack);
      return;
    }
    // R1: Config changes (e.g. rotated API key or URL) clear any SMS rejection quarantine immediately
    clearSmsRejectState();
    if (flags.apPassRotated) {
      logEvent("SEC", "Rescue SoftAP passphrase rotated via Server WS");
    }
    if (flags.simPinChanged) {
      g_pinTriedThisEpisode = false;
    }
    if (flags.otaChanged && WiFi.status() == WL_CONNECTED) {
      initArduinoOTA();
    }
    if (flags.dnsChanged) {
      applyCustomDnsServers();
    }
    if (flags.ntpChanged) {
      configureNtpTime();
    }
    if (flags.pmuChanged && g_state.pmuType.startsWith("IP5306 (v1.3)")) {
      configureIP5306Ups(true);
      readPMUBattery(false);
      logEvent("PMU", "Applied IP5306 pmu_mode='%s' (CTL0=0x%02X CTL1=0x%02X, %s)",
               g_cfg.pmuMode.c_str(), g_state.ip5306Ctl0, g_state.ip5306Ctl1,
               g_state.powerSource.c_str());
    }
    logEvent("CFG", "Remote config saved via Server WS (wifi=%s, dns1=%s, ntp1=%s, tz=%s)",
             g_cfg.wifiSsid.c_str(), g_cfg.dns1.c_str(), g_cfg.ntpServer1.c_str(),
             g_cfg.ntpTz.c_str());

    JsonDocument ack;
    populateStatusJson(ack, "cmd_result");
    ack["cmd_id"]  = cmdId;
    ack["ok"]      = true;
    ack["message"] = "Configuration saved to ESP32 NVS and applied!";
    sendCmdAckToServer(ack);

    if (flags.wifiChanged && g_cfg.wifiSsid.length() > 0) {
      delay(150);
      wsStopClient();
      applyWifiStationConfig();
      WiFi.begin(g_cfg.wifiSsid.c_str(), g_cfg.wifiPass.c_str());
      unsigned long start = millis();
      while (WiFi.status() != WL_CONNECTED && millis() - start < 8000) {
        feedWatchdog();
        delay(200);
      }
      if (WiFi.status() == WL_CONNECTED) {
        applyCustomDnsServers();
        configureNtpTime();
      }
    } else if (flags.wsChanged) {
      delay(150);
      wsStopClient();
      g_wsBackoffMs = WS_RECONNECT_INTERVAL_MS;
      g_lastWsAttemptMs = millis() - g_wsBackoffMs - 1;
    } else {
      sendHeartbeatTelemetry();
    }
    return;
  }

  if (type == "wifi_scan") {
    feedWatchdog();
    int n = WiFi.scanNetworks(false, false);
    feedWatchdog();
    JsonDocument ack;
    ack["type"]   = "cmd_result";
    ack["cmd_id"] = cmdId;
    ack["ok"]     = true;
    JsonArray arr = ack["networks"].to<JsonArray>();
    for (int i = 0; i < n && i < 20; i++) {
      JsonObject o = arr.add<JsonObject>();
      o["ssid"] = WiFi.SSID(i);
      o["rssi"] = WiFi.RSSI(i);
    }
    WiFi.scanDelete();
    sendCmdAckToServer(ack);
    return;
  }

  if (type == "diag" || type == "full_diag" || type == "server_diag" ||
      type == "net_ping" || type == "traceroute" || type == "ntp_probe" ||
      type == "view_logs" || type == "clear_logs" || type == "poll_sms" ||
      type == "sync_ntp" || type == "pulse_pwkey") {
    String action = (type == "diag") ? (doc["action"] | "full_diag") : type;
    if (action == "net_ping") action = "ping";
    String target = doc["target"] | "";
    JsonDocument ack;
    ack["type"]   = "cmd_result";
    ack["cmd_id"] = cmdId;
    ack["ok"]     = true;
    ack["action"] = action;

    if (action == "full_diag") {
      ack["report"] = buildFullSimDiagnosticReport();
    } else if (action == "server_diag") {
      ack["report"] = runServerConnectionDiag();
    } else if (action == "ping") {
      int count = doc["count"] | 4;
      ack["report"] = runIcmpPingReport(target, count);
    } else if (action == "traceroute") {
      int maxHops = doc["max_hops"] | 15;
      ack["report"] = runTracerouteReport(target, maxHops);
    } else if (action == "ntp_probe") {
      String ntpHost = target.length() ? target : g_cfg.ntpServer1;
      String ntpRep1, ntpRep2;
      bool ok1 = probeUdpNtpServer(ntpHost, ntpRep1);
      bool ok2 = false;
      if (target.isEmpty() && g_cfg.ntpServer2.length() > 0) {
        ok2 = probeUdpNtpServer(g_cfg.ntpServer2, ntpRep2);
      }
      String rep = "=== DNS & NTP (UDP/123) CONNECTIVITY PROBE ===\n";
      rep += "DNS Server 1  : " + WiFi.dnsIP(0).toString() + (g_cfg.dns1.length() ? " (Custom)" : " (DHCP)") + "\n";
      rep += "DNS Server 2  : " + WiFi.dnsIP(1).toString() + (g_cfg.dns2.length() ? " (Custom)" : " (DHCP)") + "\n";
      rep += "Primary Probe : " + ntpRep1 + "\n";
      if (ntpRep2.length()) {
        rep += "Backup Probe  : " + ntpRep2 + "\n";
      }
      rep += "System Clock  : " + getLocalTimeFormatted() + " (UTC: " + getIsoTimestampUtc() + ")\n";
      ack["ok"] = (ok1 || ok2);
      ack["report"] = rep;
    } else if (action == "view_logs") {
      ack["report"] = formatDebugLogsReport();
    } else if (action == "clear_logs") {
      g_logHead = 0;
      g_logCount = 0;
      logEvent("LOG", "Event log buffer cleared via Server Web UI");
      ack["report"] = formatDebugLogsReport();
    } else if (action == "poll_sms") {
      pollSimSmsMessages();
      refreshModemTelemetry();
      ack["report"] = "Polled SIM SMS storage. Used slots: " + String(g_state.simUsed) + "/" + String(g_state.simTotal);
    } else if (action == "sync_ntp") {
      configureNtpTime(true);
      ack["report"] = "NTP Sync Result: " + getLocalTimeFormatted() + "\nUTC: " + getIsoTimestampUtc();
    } else if (action == "pulse_pwkey") {
      if (g_modemCooldownActive) {
        // Section 7: Raise MODEM_POWER_ON/MODEM_RST cleanly via resumeModemFromCooldown() instead of pulsing into a powered-off rail
        ack["report"] = resumeModemFromCooldown("Server Diag pulse_pwkey");
        ack["ok"] = g_state.modemReady;
        ack["modem_cooldown"] = g_modemCooldownActive;
        ack["modem_cooldown_remaining_sec"] = getModemCooldownRemainingSec();
      } else {
        pulseSim800Pwkey();
        delayFeedWdt(2500);
        if (probeModemAt(5, 600, 200)) {
          initSim800Modem();
        } else {
          refreshModemTelemetry();
        }
        ack["report"] = "PWKEY pulsed (1.2s, inverted=" + String(g_pwkeyInverted ? "1" : "0") +
                        "). Modem Ready: " + String(g_state.modemReady ? "YES" : "NO");
      }
    } else if (action == "modem_cooldown" || action == "modem_resume") {
      uint32_t dur = (action == "modem_resume")
        ? 0U
        : (doc["duration_sec"].is<int>()
            ? pdu_core::clampModemCooldownSec(doc["duration_sec"].as<int>())
            : MODEM_COOLDOWN_DEFAULT_SEC);
      ack["report"] = startModemCooldown(dur, "Server Diag");
      ack["ok"] = (dur > 0U) ? g_modemCooldownActive : g_state.modemReady;
      ack["modem_cooldown"] = g_modemCooldownActive;
      ack["modem_cooldown_remaining_sec"] = getModemCooldownRemainingSec();
    } else if (action == "locate_blink" || action == "identify") {
      uint32_t dur = doc["duration_sec"].is<int>() ? (uint32_t)max(0, (int)doc["duration_sec"].as<int>()) : LOCATE_DEFAULT_SEC;
      ack["report"] = startLocateBlink(dur, "Server Diag");
      ack["locating"] = g_locateActive;
      ack["locate_remaining_sec"] = getLocateRemainingSec();
      ack["led_gpio"] = LED_GPIO;
    } else if (action == "flush_sim") {
      bool forceDelete = doc["force"] | false;
      bool allowUnconfirmed = doc["unconfirmed"] | false;
      JsonArrayConst confirmArr = doc["confirm"].as<JsonArrayConst>();
      executeSafeFlushSim(forceDelete, allowUnconfirmed, confirmArr, ack);
    } else if (action == "hard_reset" || action == "reset_modem" || action == "reinit") {
      hardResetSim800("Remote Server Diag Reset");
      ack["ok"]     = g_state.modemReady;
      ack["report"] = "SIM800 hardware reset completed. Modem Ready: " + String(g_state.modemReady ? "YES" : "NO");
    } else if (action == "reboot_esp32" || action == "reboot_esp") {
      ack["report"] = "ESP32 rebooting now...";
      sendCmdAckToServer(ack);
      delay(300);
      ESP.restart();
      return;
    } else {
      ack["ok"] = false;
      ack["error"] = "Unknown diag action: " + action;
    }
    sendCmdAckToServer(ack);
    sendHeartbeatTelemetry();
    return;
  }

  // S2: Always answer unrecognized command types with ok:false instead of silently dropping
  if (cmdId.length() > 0 && type != "ack" && type != "ping") {
    JsonDocument ack;
    ack["type"]   = "cmd_result";
    ack["cmd_id"] = cmdId;
    ack["ok"]     = false;
    ack["error"]  = String("unknown command: ") + type;
    sendCmdAckToServer(ack);
  }
}

// M7: Exact block-read helper with idle deadline; returns false on short read so frames never desync.
static bool wsReadExact(Client* s, uint8_t* buf, size_t n, uint32_t idleTimeoutMs) {
  size_t got = 0;
  unsigned long last = millis();
  while (got < n) {
    int avail = s->available();
    if (avail > 0) {
      int r = s->read(buf + got, min((size_t)avail, n - got));
      if (r > 0) {
        got += (size_t)r;
        last = millis();
        continue;
      }
    }
    if (!wsIsUnderlyingConnected()) return false;
    if (millis() - last > idleTimeoutMs) return false;
    feedWatchdog();
    delay(1);
  }
  return true;
}

static void wsPollIncoming() {
  if (!g_wsConnected || !g_wsStream) return;
  if (!wsIsUnderlyingConnected()) {
    logEvent("WSS", "Underlying socket closed by peer/network");
    wsStopClient();
    return;
  }

  // Drain any queued frames first so work >65s doesn't drop a live connection prematurely
  while (g_wsConnected && g_wsStream && g_wsStream->available() >= 2) {
    feedWatchdog();
    uint8_t hdr[2];
    if (!wsReadExact(g_wsStream, hdr, 2, 1500)) {
      logEvent("WSS", "Short read on WS frame header -> closing");
      wsStopClient();
      return;
    }
    bool fin       = (hdr[0] & 0x80) != 0;
    uint8_t opcode = hdr[0] & 0x0F;
    bool masked    = (hdr[1] & 0x80) != 0;
    size_t len     = hdr[1] & 0x7F;
    if (len == 126) {
      uint8_t ext[2];
      if (!wsReadExact(g_wsStream, ext, 2, 1500)) {
        logEvent("WSS", "Short read on WS extended length -> closing");
        wsStopClient();
        return;
      }
      len = ((size_t)ext[0] << 8) | ext[1];
    } else if (len == 127) {
      logEvent("WSS", "WS 64-bit frame length unsupported -> closing (1009)");
      wsSendClose(1009);
      wsStopClient();
      return;
    }

    // M7: Cap single frame & reassembled fragmented message at 8 KB
    size_t projectedLen = len + ((opcode == 0x0 && g_wsFragActive) ? g_wsFragBuf.length() : 0);
    if (len > WS_MAX_MESSAGE_BYTES || projectedLen > WS_MAX_MESSAGE_BYTES) {
      logEvent("WSS", "WS frame/message exceeds %u B cap (%u B) -> closing (1009)",
               (unsigned)WS_MAX_MESSAGE_BYTES, (unsigned)projectedLen);
      wsSendClose(1009);
      wsStopClient();
      return;
    }

    uint8_t mask[4] = {0};
    if (masked && !wsReadExact(g_wsStream, mask, 4, 1500)) {
      logEvent("WSS", "Short read on WS mask -> closing");
      wsStopClient();
      return;
    }

    String payload;
    if (len > 0) {
      if (!payload.reserve(len + 1)) {
        logEvent("WSS", "Heap reserve failed for WS payload (%u B) -> closing", (unsigned)len);
        wsStopClient();
        return;
      }
      uint8_t chunk[256];
      size_t readTotal = 0;
      while (readTotal < len) {
        size_t want = min((size_t)sizeof(chunk), len - readTotal);
        if (!wsReadExact(g_wsStream, chunk, want, 2000)) {
          logEvent("WSS", "Short read on WS payload (%u/%u B) -> closing to prevent desync",
                   (unsigned)readTotal, (unsigned)len);
          wsStopClient();
          return;
        }
        if (masked) {
          for (size_t i = 0; i < want; i++) chunk[i] ^= mask[(readTotal + i) & 3];
        }
        payload.concat((const char*)chunk, want);
        readTotal += want;
      }
    }

    if (opcode == 0x8) {
      uint16_t closeCode = 0;
      String closeReason;
      if (payload.length() >= 2) {
        closeCode = ((uint16_t)(uint8_t)payload[0] << 8) | (uint8_t)payload[1];
        if (payload.length() > 2) {
          closeReason = payload.substring(2);
          closeReason.trim();
        }
      }
      if (closeCode > 0) {
        g_lastWsError = "Server closed WS (code " + String(closeCode) +
                        (closeReason.length() > 0 ? (": " + closeReason) : "") + ")";
        logEvent("WSS", "Server closed WebSocket (code=%u%s%s)",
                 closeCode, closeReason.length() > 0 ? ", reason=" : "", closeReason.c_str());
      } else {
        g_lastWsError = "Server closed WS (empty close frame 0x8)";
        logEvent("WSS", "Received WebSocket Close frame (0x8, no code)");
      }
      wsStopClient();
      return;
    } else if (opcode == 0x9) {
      wsSendFrame(0x8A, payload);
      g_lastWsRxMs = millis();
      g_lastServerContactMs = g_lastWsRxMs;
      s_rtcOfflineReboots = 0;
    } else if (opcode == 0xA) {
      g_lastWsRxMs = millis();
      g_lastServerContactMs = g_lastWsRxMs;
      s_rtcOfflineReboots = 0;
    } else if (opcode == 0x1 || opcode == 0x0) {
      g_lastWsRxMs = millis();
      g_lastServerContactMs = g_lastWsRxMs;
      s_rtcOfflineReboots = 0;
      if (opcode == 0x1) {
        if (fin) {
          g_wsFragActive = false;
          g_wsFragBuf = "";
          handleServerMessage(payload);
        } else {
          g_wsFragActive = true;
          g_wsFragOpcode = 0x1;
          g_wsFragBuf = payload;
        }
      } else if (g_wsFragActive && g_wsFragOpcode == 0x1) {
        g_wsFragBuf += payload;
        if (fin) {
          String full = g_wsFragBuf;
          g_wsFragBuf = "";
          g_wsFragActive = false;
          g_wsFragOpcode = 0;
          handleServerMessage(full);
        }
      }
    }
  }

  // Proactive client keepalive ping well before the 65s stale timeout
  unsigned long nowWs = millis();
  if (g_wsConnected && (nowWs - g_lastWsRxMs > 25000UL) && (nowWs - g_lastWsPingMs > 15000UL)) {
    g_lastWsPingMs = nowWs;
    wsSendText("{\"type\":\"ping\"}");
  }

  // Layer 4 Watchdog: detect half-open TCP/TLS socket after draining buffered frames
  if (g_wsConnected && (millis() - g_lastWsRxMs > WS_STALE_TIMEOUT_MS)) {
    logEvent("WDT", "Server WebSocket stale (>65s silent), reconnecting...");
    wsStopClient();
    return;
  }
}

static void replayDeferredServerCommands() {
  if (g_deferCommands || g_deferredCmdCount <= 0) return;
  int count = g_deferredCmdCount;
  String localCopy[4];
  for (int i = 0; i < count; i++) {
    localCopy[i] = g_deferredCmds[i];
    g_deferredCmds[i] = "";
    g_deferredCmdIds[i] = "";
  }
  g_deferredCmdCount = 0;
  for (int i = 0; i < count; i++) {
    feedWatchdog();
    handleServerMessage(localCopy[i]);
  }
}

// ============================================================================
// Poll SIM800 Unread / Stored SMS Messages (AT+CMGL=4) — M4, M6, L6, L7, N1
// ============================================================================
void pollSimSmsMessages() {
  if (g_pollingSms || g_modemCooldownActive) return;
  if (!g_state.modemReady || g_state.cpinStatus != "READY") return;
  g_pollingSms = true;
  g_deferCommands = true;

  String resp = sendAT("AT+CMGL=4", 5000);
  // W1: Require explicit standalone "OK" terminator from SIM800 before treating the SMS poll as valid
  const bool cmglOk = (resp == "OK\n" || resp.endsWith("\nOK\n"));
  if (cmglOk) {
    g_cmglSucceededOnce = true;
  }
  int pos = 0;
  int processed = 0;
  int deliveredCount = 0;
  bool serverUnreachable = false;
  bool morePending = false;
  unsigned long batchStart = millis();

  while (true) {
    int hdr = resp.indexOf("+CMGL:", pos);
    if (hdr < 0) break;

    // M6: Cap work per pass (max 5 messages or 10s) so Web UI, WDT, and calls stay responsive
    if (processed >= 5 || (millis() - batchStart > 10000UL)) {
      morePending = true;
      break;
    }

    int lineEnd = resp.indexOf('\n', hdr);
    if (lineEnd < 0) break;

    String headerLine = resp.substring(hdr + 6, lineEnd);
    headerLine.trim();
    int c1 = headerLine.indexOf(',');
    int msgIndex = (c1 > 0) ? headerLine.substring(0, c1).toInt() : -1;

    int pduStart = lineEnd + 1;
    int pduEnd = resp.indexOf('\n', pduStart);
    if (pduEnd < 0) pduEnd = resp.length();
    String pduLine = resp.substring(pduStart, pduEnd);
    pduLine.trim();
    pos = pduEnd + 1;

    // N1 & R1: Tie rejection state to (slot, PDU hash) with a 1-hour retry window so freed slots
    // reused by SIM800 are never skipped and quarantined messages recover after server fixes.
    const uint32_t pduHash = pdu_core::fnv1a32(pduLine.c_str(), pduLine.length());
    if (msgIndex >= 0 && msgIndex < SMS_SLOT_TRACK_MAX) {
      SlotReject& slot = g_slotRejects[msgIndex];
      if (slot.pduHash != pduHash) {
        slot = SlotReject{};
        slot.pduHash = pduHash;
      }
      if (slot.count >= SMS_REJECT_QUARANTINE_THRESH &&
          (millis() - slot.lastRejectMs < SMS_QUARANTINE_RETRY_MS)) {
        continue;
      }
    }

    processed++;

    String sender, text, udh, smsc, sentAt, eventId;
    bool decoded = (pduLine.length() > 16) && decodeDeliverPdu(pduLine, sender, text, udh, smsc, sentAt);
    pdu_core::SmsDeliveryResult res = pdu_core::SMS_UNREACHABLE;

    if (decoded) {
      std::string maskedSender = pdu_core::maskPhoneForLog(std::string(sender.c_str(), sender.length()));
      logEvent("SMS", "Inbound SMS idx=%d from=%s%s", msgIndex, maskedSender.c_str(),
               udh.length() > 0 ? " (multipart)" : "");
      res = reportInboundSmsToServer(msgIndex, sender, text, pduLine, udh, smsc, sentAt, &eventId);
    } else {
      // L6: Report undecodable PDU so it can be logged/archived and cleared instead of filling SIM forever
      g_undecodableSmsCount++;
      String reason = (pduLine.length() <= 16) ? "pdu_too_short" : "decode_deliver_pdu_failed";
      logEvent("SMS", "Undecodable SMS idx=%d (%s, len=%u) -> reporting to server",
               msgIndex, reason.c_str(), (unsigned)pduLine.length());
      res = reportUndecodableSmsToServer(msgIndex, pduLine, reason, &eventId);
    }

    if (res == pdu_core::SMS_DELIVERED && msgIndex >= 0) {
      deliveredCount++;
      if (msgIndex < SMS_SLOT_TRACK_MAX) g_slotRejects[msgIndex] = SlotReject{};
      String delResp = sendAT(String("AT+CMGD=") + String(msgIndex), 5000);
      if (delResp.indexOf("OK") < 0) {
        delResp.trim();
        logEvent("SMS", "Delete of idx=%d failed: %s", msgIndex, delResp.c_str());
      }
    } else if (res == pdu_core::SMS_REJECTED) {
      uint8_t cnt = 0;
      if (msgIndex >= 0 && msgIndex < SMS_SLOT_TRACK_MAX) {
        SlotReject& slot = g_slotRejects[msgIndex];
        slot.pduHash = pduHash;
        if (slot.count < 255) slot.count++;
        slot.lastRejectMs = millis();
        slot.lastHttpCode = (int16_t)g_lastSmsHttpCode;
        cnt = slot.count;
        if (cnt == SMS_REJECT_QUARANTINE_THRESH) {
          char qHashBuf[9];
          snprintf(qHashBuf, sizeof(qHashBuf), "%08lx", (unsigned long)pduHash);
          reportModemEventToServer("sms_quarantined",
                                   String("idx=") + String(msgIndex) +
                                   " pdu_hash=" + String(qHashBuf) +
                                   " event_id=" + eventId +
                                   " http=" + String(g_lastSmsHttpCode));
        }
      }
      logEvent("SMS", "Server rejected idx=%d (%u/%u) -> skipping without blocking queue",
               msgIndex, (unsigned)cnt, (unsigned)SMS_REJECT_QUARANTINE_THRESH);
      continue;
    } else {
      // M6: Stop batch on transport/server outage so an outage does not block the device for minutes
      logEvent("SMS", "Server unreachable for idx=%d -> stopping batch and backing off poll", msgIndex);
      serverUnreachable = true;
      break;
    }
  }

  if (serverUnreachable) {
    uint32_t nextBackoff = g_smsPollBackoffMs * 2UL;
    if (nextBackoff > 300000UL) nextBackoff = 300000UL;
    g_smsPollBackoffMs = nextBackoff;
  } else {
    if (cmglOk) {
      g_smsPollCompletedOnce = true;
    } else {
      unsigned long nowLog = millis();
      if (g_lastCmglFailLogMs == 0 || (nowLog - g_lastCmglFailLogMs >= 60000UL)) {
        g_lastCmglFailLogMs = nowLog;
        logEvent("SMS", "AT+CMGL=4 did not finish with OK -> poll not counted as healthy");
      }
    }
    g_smsPollBackoffMs = SMS_POLL_INTERVAL_MS;
    if (morePending && deliveredCount > 0) {
      // Schedule next slice ~1s later after loop() serves Web UI / deferred commands
      g_lastSmsPollMs = millis() - (g_smsPollBackoffMs > 1000UL ? (g_smsPollBackoffMs - 1000UL) : 0UL);
    }
  }

  g_deferCommands = false;
  g_pollingSms = false;
}

// ============================================================================
// Network & Server Connection Troubleshooting Engine (Ping, Traceroute, DNS, NTP, TLS)
// ============================================================================
static uint16_t computeIcmpChecksum(const void* data, size_t len) {
  const uint8_t* bytes = (const uint8_t*)data;
  uint32_t sum = 0;
  size_t i = 0;
  while (i + 1 < len) {
    sum += ((uint16_t)bytes[i] << 8) | bytes[i + 1];
    i += 2;
  }
  if (i < len) {
    sum += ((uint16_t)bytes[i] << 8);
  }
  while (sum >> 16) {
    sum = (sum & 0xFFFF) + (sum >> 16);
  }
  return htons((uint16_t)(~sum));
}

static bool sendIcmpEchoProbe(IPAddress destIp, uint16_t ident, uint16_t seq, uint8_t ttl,
                              uint32_t timeoutMs, IPAddress& outFromIp, uint8_t& outIcmpType,
                              uint8_t& outReplyTtl, float& outRttMs) {
  int sock = lwip_socket(AF_INET, SOCK_RAW, IPPROTO_ICMP);
  if (sock < 0) {
    return false;
  }

  int ttlVal = (int)ttl;
  lwip_setsockopt(sock, IPPROTO_IP, IP_TTL, &ttlVal, sizeof(ttlVal));

  struct timeval tv;
  tv.tv_sec = 0;
  tv.tv_usec = 150000; // 150ms poll steps so watchdog & web UI stay responsive
  lwip_setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

  uint8_t pkt[40] = {0};
  pkt[0] = 8; // ICMP_ECHO (Type 8)
  pkt[1] = 0; // Code 0
  pkt[2] = 0;
  pkt[3] = 0;
  pkt[4] = (uint8_t)(ident >> 8);
  pkt[5] = (uint8_t)(ident & 0xFF);
  pkt[6] = (uint8_t)(seq >> 8);
  pkt[7] = (uint8_t)(seq & 0xFF);
  for (int i = 8; i < (int)sizeof(pkt); i++) {
    pkt[i] = (uint8_t)(0x30 + (i & 0x0F));
  }
  uint16_t csum = computeIcmpChecksum(pkt, sizeof(pkt));
  memcpy(&pkt[2], &csum, 2);

  struct sockaddr_in toAddr = {};
  toAddr.sin_family = AF_INET;
  toAddr.sin_len = sizeof(toAddr);
  toAddr.sin_addr.s_addr = (uint32_t)destIp;

  uint32_t t0 = micros();
  int sent = lwip_sendto(sock, pkt, sizeof(pkt), 0, (struct sockaddr*)&toAddr, sizeof(toAddr));
  if (sent < 0) {
    lwip_close(sock);
    return false;
  }

  unsigned long startMs = millis();
  uint8_t rxBuf[160];
  while (millis() - startMs < timeoutMs) {
    feedWatchdog();
    struct sockaddr_in fromAddr = {};
    socklen_t fromLen = sizeof(fromAddr);
    int n = lwip_recvfrom(sock, rxBuf, sizeof(rxBuf), 0, (struct sockaddr*)&fromAddr, &fromLen);
    if (n >= 28) {
      int ipHdrLen = (rxBuf[0] & 0x0F) * 4;
      if (n >= ipHdrLen + 8) {
        uint8_t icmpType = rxBuf[ipHdrLen];
        if (icmpType == 0) { // ICMP_ER (Echo Reply)
          uint16_t rId  = ((uint16_t)rxBuf[ipHdrLen + 4] << 8) | rxBuf[ipHdrLen + 5];
          uint16_t rSeq = ((uint16_t)rxBuf[ipHdrLen + 6] << 8) | rxBuf[ipHdrLen + 7];
          if (rId == ident && rSeq == seq) {
            outRttMs = (micros() - t0) / 1000.0f;
            outFromIp = IPAddress((uint32_t)fromAddr.sin_addr.s_addr);
            outIcmpType = 0;
            outReplyTtl = rxBuf[8];
            lwip_close(sock);
            return true;
          }
        } else if (icmpType == 11 || icmpType == 3) { // Time Exceeded (11) or Dest Unreachable (3)
          int innerIpOff = ipHdrLen + 8;
          if (n >= innerIpOff + 28) {
            int innerIpLen = (rxBuf[innerIpOff] & 0x0F) * 4;
            int innerIcmpOff = innerIpOff + innerIpLen;
            if (n >= innerIcmpOff + 8) {
              uint16_t oId  = ((uint16_t)rxBuf[innerIcmpOff + 4] << 8) | rxBuf[innerIcmpOff + 5];
              uint16_t oSeq = ((uint16_t)rxBuf[innerIcmpOff + 6] << 8) | rxBuf[innerIcmpOff + 7];
              if (oId == ident && oSeq == seq) {
                outRttMs = (micros() - t0) / 1000.0f;
                outFromIp = IPAddress((uint32_t)fromAddr.sin_addr.s_addr);
                outIcmpType = icmpType;
                outReplyTtl = rxBuf[8];
                lwip_close(sock);
                return true;
              }
            }
          }
        }
      }
    }
  }

  lwip_close(sock);
  return false;
}

static String extractDefaultTargetHost(uint16_t* outPort = nullptr) {
  String host, path;
  uint16_t port = 443;
  bool isSec = true;
  if (parseWsUrl(g_cfg.serverWsUrl, isSec, host, port, path) && host.length() > 0) {
    if (outPort) *outPort = port;
    return host;
  }
  return "1.1.1.1";
}

static String runIcmpPingReport(String target, int count) {
  count = constrain(count, 1, 20);
  target.trim();
  if (target.isEmpty()) target = extractDefaultTargetHost();
  if (WiFi.status() != WL_CONNECTED) return "[ERROR] Wi-Fi STA is not connected.";

  String rep;
  rep.reserve(1024);
  unsigned long dnsStart = millis();
  IPAddress destIp;
  if (!resolveHostFamily(target, AF_INET, destIp)) {
    rep += "[DNS FAIL] Could not resolve IPv4 for '" + target + "' via DNS " + WiFi.dnsIP(0).toString() + "\n";
    return rep;
  }
  unsigned long dnsMs = millis() - dnsStart;

  rep += "PING " + target + " (" + destIp.toString() + "): 32(60) bytes of data (DNS lookup: " + String(dnsMs) + " ms)\n";
  uint16_t ident = (uint16_t)(esp_random() & 0xFFFF);
  int tx = 0, rx = 0;
  float minRtt = 99999.0f, maxRtt = 0.0f, sumRtt = 0.0f;

  for (int seq = 1; seq <= count; seq++) {
    tx++;
    IPAddress fromIp;
    uint8_t icmpType = 255, replyTtl = 0;
    float rtt = 0.0f;
    bool ok = sendIcmpEchoProbe(destIp, ident, (uint16_t)seq, 64, 1200, fromIp, icmpType, replyTtl, rtt);
    if (ok && icmpType == 0) {
      rx++;
      if (rtt < minRtt) minRtt = rtt;
      if (rtt > maxRtt) maxRtt = rtt;
      sumRtt += rtt;
      char line[128];
      snprintf(line, sizeof(line), "40 bytes from %s: icmp_seq=%d ttl=%u time=%.2f ms\n",
               fromIp.toString().c_str(), seq, replyTtl, rtt);
      rep += line;
    } else if (ok) {
      char line[128];
      snprintf(line, sizeof(line), "From %s: icmp_seq=%d ICMP type=%u (%.2f ms)\n",
               fromIp.toString().c_str(), seq, icmpType, rtt);
      rep += line;
    } else {
      rep += "Request timeout for icmp_seq " + String(seq) + "\n";
    }
    if (seq < count) {
      for (int d = 0; d < 4; d++) { feedWatchdog(); delay(50); }
    }
  }

  int lossPct = (tx > 0) ? ((tx - rx) * 100 / tx) : 100;
  rep += "\n--- " + target + " ping statistics ---\n";
  rep += String(tx) + " packets transmitted, " + String(rx) + " received, " + String(lossPct) + "% packet loss\n";
  if (rx > 0) {
    char statLine[128];
    snprintf(statLine, sizeof(statLine), "rtt min/avg/max = %.2f/%.2f/%.2f ms\n", minRtt, sumRtt / rx, maxRtt);
    rep += statLine;
  } else {
    // Also test TCP port 443 fallback in case firewall blocks ICMP but allows HTTPS
    WiFiClient tcpProbe;
    unsigned long t0 = millis();
    if (tcpProbe.connect(destIp, 443, 2000)) {
      unsigned long tcpMs = millis() - t0;
      tcpProbe.stop();
      rep += "[NOTE] ICMP Echo timed out (likely filtered by firewall), but TCP Port 443 IS REACHABLE (" + String(tcpMs) + " ms)!\n";
    }
  }
  logEvent("PING", "%s (%s): %d/%d received", target.c_str(), destIp.toString().c_str(), rx, tx);
  return rep;
}

static String runTracerouteReport(String target, int maxHops) {
  maxHops = constrain(maxHops, 1, 30);
  target.trim();
  if (target.isEmpty()) target = extractDefaultTargetHost();
  if (WiFi.status() != WL_CONNECTED) return "[ERROR] Wi-Fi STA is not connected.";

  String rep;
  rep.reserve(1400);
  unsigned long dnsStart = millis();
  IPAddress destIp;
  if (!resolveHostFamily(target, AF_INET, destIp)) {
    return "[DNS FAIL] Could not resolve IPv4 for '" + target + "' via DNS " + WiFi.dnsIP(0).toString() + "\n";
  }
  unsigned long dnsMs = millis() - dnsStart;

  rep += "traceroute to " + target + " (" + destIp.toString() + "), " + String(maxHops) + " hops max, 40 byte ICMP packets (DNS: " + String(dnsMs) + " ms)\n";
  uint16_t ident = (uint16_t)((esp_random() & 0x7FFF) | 0x1000);

  for (int ttl = 1; ttl <= maxHops; ttl++) {
    feedWatchdog();

    IPAddress hopIp;
    uint8_t icmpType = 255, replyTtl = 0;
    float rtt1 = 0.0f, rtt2 = 0.0f;
    bool ok1 = sendIcmpEchoProbe(destIp, ident, (uint16_t)(ttl * 2 - 1), (uint8_t)ttl, 850, hopIp, icmpType, replyTtl, rtt1);
    IPAddress hopIp2;
    uint8_t icmpType2 = 255, replyTtl2 = 0;
    bool ok2 = false;
    if (ok1) {
      ok2 = sendIcmpEchoProbe(destIp, ident, (uint16_t)(ttl * 2), (uint8_t)ttl, 850, hopIp2, icmpType2, replyTtl2, rtt2);
    }

    char line[160];
    if (ok1) {
      if (ok2) {
        snprintf(line, sizeof(line), "%2d  %-16s  %6.2f ms  %6.2f ms%s\n",
                 ttl, hopIp.toString().c_str(), rtt1, rtt2,
                 (icmpType == 0 || hopIp == destIp) ? "  [DESTINATION REACHED]" : "");
      } else {
        snprintf(line, sizeof(line), "%2d  %-16s  %6.2f ms  *%s\n",
                 ttl, hopIp.toString().c_str(), rtt1,
                 (icmpType == 0 || hopIp == destIp) ? "  [DESTINATION REACHED]" : "");
      }
      rep += line;
      if (icmpType == 0 || hopIp == destIp) {
        break;
      }
    } else {
      snprintf(line, sizeof(line), "%2d  *                 *          (Request timed out / ICMP filtered)\n", ttl);
      rep += line;
    }
  }
  logEvent("TRACE", "Completed traceroute to %s (%s)", target.c_str(), destIp.toString().c_str());
  return rep;
}

static bool probeUdpNtpServer(const String& ntpHost, String& outReport) {
  unsigned long dnsStart = millis();
  IPAddress ntpIp;
  if (!resolveHostFamily(ntpHost, AF_INET, ntpIp)) {
    outReport = "[FAIL] DNS lookup failed for NTP server '" + ntpHost + "'";
    return false;
  }
  unsigned long dnsMs = millis() - dnsStart;

  WiFiUDP udp;
  if (!udp.begin(0)) {
    outReport = "[FAIL] Could not open local UDP socket";
    return false;
  }

  uint8_t pkt[48] = {0};
  pkt[0] = 0b00100011; // LI=0, VN=4, Mode=3 (Client)

  unsigned long t0 = millis();
  udp.beginPacket(ntpIp, 123);
  udp.write(pkt, sizeof(pkt));
  udp.endPacket();

  bool gotReply = false;
  unsigned long rttMs = 0;
  while (millis() - t0 < 1500) {
    feedWatchdog();
    int pktSize = udp.parsePacket();
    if (pktSize >= 48) {
      rttMs = millis() - t0;
      udp.read(pkt, 48);
      gotReply = true;
      break;
    }
    delay(15);
  }
  udp.stop();

  if (!gotReply) {
    outReport = "[FAIL] No UDP/123 response from " + ntpHost + " (" + ntpIp.toString() + ", DNS " + String(dnsMs) +
                " ms) after 1500 ms -> UDP Port 123 is likely blocked by MikroTik/firewall!";
    return false;
  }

  uint8_t stratum = pkt[1];
  uint32_t secs1900 = ((uint32_t)pkt[40] << 24) | ((uint32_t)pkt[41] << 16) |
                      ((uint32_t)pkt[42] << 8)  | (uint32_t)pkt[43];
  uint32_t unixEpoch = (secs1900 > 2208988800UL) ? (secs1900 - 2208988800UL) : 0;

  if (!isSystemTimeValid() && unixEpoch > 1700000000UL) {
    struct timeval tv = { .tv_sec = (time_t)unixEpoch, .tv_usec = 0 };
    settimeofday(&tv, nullptr);
    g_ntpSynced = true;
  }

  time_t ep = (time_t)unixEpoch;
  struct tm tmUtc;
  gmtime_r(&ep, &tmUtc);
  char timeBuf[32];
  strftime(timeBuf, sizeof(timeBuf), "%Y-%m-%d %H:%M:%S UTC", &tmUtc);

  outReport = "[PASS] UDP/123 reply from " + ntpHost + " (" + ntpIp.toString() + ") in " + String(rttMs) +
              " ms (DNS " + String(dnsMs) + " ms, Stratum " + String(stratum) + ", NTP Time: " + String(timeBuf) + ")";
  return true;
}

static String runServerConnectionDiag() {
  String rep;
  rep.reserve(2600);
  rep += "=== 8-STEP SERVER & NETWORK CONNECTION TROUBLESHOOTER ===\n";
  rep += "Time (Local)  : " + getLocalTimeFormatted() + "\n";
  rep += "Node ID       : " + g_cfg.nodeId + " (FW " + String(FIRMWARE_VERSION) + ")\n\n";

  // Step 1: Wi-Fi & IP Stack
  bool wifiOk = (WiFi.status() == WL_CONNECTED);
  rep += "1. Wi-Fi & IP Stack : " + String(wifiOk ? "[PASS]" : "[FAIL]") + "\n";
  if (!wifiOk) {
    rep += "   -> Wi-Fi STA is not connected to '" + g_cfg.wifiSsid + "'.\n";
    return rep;
  }
  IPAddress gwIp = WiFi.gatewayIP();
  IPAddress dns1 = WiFi.dnsIP(0);
  IPAddress dns2 = WiFi.dnsIP(1);
  String v6Global = getGlobalIpv6Str();
  String v6Link   = getLinkLocalIpv6Str();
  rep += "   - SSID / RSSI    : " + g_cfg.wifiSsid + " (" + String(WiFi.RSSI()) + " dBm, Ch " + String(WiFi.channel()) + ")\n";
  rep += "   - Local IP / Mask: " + WiFi.localIP().toString() + " / " + WiFi.subnetMask().toString() + "\n";
  rep += "   - IPv6 Global    : " + (g_cfg.enableIpv6 ? (v6Global.length() ? v6Global : String("(none via SLAAC)")) : String("Disabled")) + "\n";
  if (g_cfg.enableIpv6 && v6Link.length()) {
    rep += "   - IPv6 Link-Local: " + v6Link + "\n";
  }
  rep += "   - Gateway IP     : " + gwIp.toString() + "\n";
  rep += "   - DNS Servers    : Primary=" + dns1.toString() + ", Secondary=" + dns2.toString() + "\n\n";

  // Step 2: Gateway Ping
  IPAddress fromIp;
  uint8_t icmpType = 255, replyTtl = 0;
  float gwRtt = 0.0f;
  bool gwPingOk = sendIcmpEchoProbe(gwIp, 0x4201, 1, 64, 1000, fromIp, icmpType, replyTtl, gwRtt);
  rep += "2. Gateway Ping (" + gwIp.toString() + ") : ";
  if (gwPingOk && icmpType == 0) {
    rep += "[PASS] RTT = " + String(gwRtt, 2) + " ms (TTL=" + String(replyTtl) + ")\n\n";
  } else {
    rep += "[WARN] No ICMP Echo reply from gateway (ICMP may be disabled on router)\n\n";
  }

  // Step 3: Parse Server URL & Dual-Stack DNS Resolution
  String wsHost, wsPath;
  uint16_t wsPort = 443;
  bool wsSecure = true;
  bool urlOk = parseWsUrl(g_cfg.serverWsUrl, wsSecure, wsHost, wsPort, wsPath);
  rep += "3. Server DNS Lookup (" + wsHost + ") : ";
  if (!urlOk) {
    rep += "[FAIL] Invalid Server WebSocket URL: " + g_cfg.serverWsUrl + "\n";
    return rep;
  }
  unsigned long dnsStart = millis();
  IPAddress srvIp, fallbackIp;
  bool hasFallback = false;
  bool dnsOk = resolveHostDualStack(wsHost, srvIp, fallbackIp, hasFallback);
  unsigned long dnsMs = millis() - dnsStart;
  if (!dnsOk) {
    rep += "[FAIL] DNS resolution failed via " + dns1.toString() + " (" + String(dnsMs) + " ms)\n";
    rep += "   -> Hint: Check if UDP/TCP Port 53 to " + dns1.toString() + " is allowed on MikroTik, or use Server IP in URL.\n";
    return rep;
  }
  rep += "[PASS] Resolved " + wsHost + " -> " + srvIp.toString() +
         (srvIp.type() == IPv6 ? " [IPv6]" : " [IPv4]") +
         (hasFallback ? (" (fallback: " + fallbackIp.toString() + ")") : "") +
         " in " + String(dnsMs) + " ms\n\n";

  // Step 4: Server ICMP Ping (raw IPv4 ICMP)
  IPAddress pingIp = (srvIp.type() == IPv4) ? srvIp : (hasFallback ? fallbackIp : IPAddress());
  if (pingIp.type() == IPv4 && (uint32_t)pingIp != 0) {
    float srvPingRtt = 0.0f;
    bool srvPingOk = sendIcmpEchoProbe(pingIp, 0x4202, 1, 64, 1200, fromIp, icmpType, replyTtl, srvPingRtt);
    rep += "4. Server ICMP Ping (" + pingIp.toString() + ") : ";
    if (srvPingOk && icmpType == 0) {
      rep += "[PASS] RTT = " + String(srvPingRtt, 2) + " ms (TTL=" + String(replyTtl) + ")\n\n";
    } else {
      rep += "[INFO] No ICMP Echo reply (ICMP may be blocked on MikroTik; testing TCP next...)\n\n";
    }
  } else {
    rep += "4. Server ICMP Ping : [INFO] IPv6-only target (raw ICMPv4 skipped; testing TCP next...)\n\n";
  }

  // Step 5: TCP Port Reachability (active primary IP, falling back to secondary if needed)
  IPAddress activeIp = srvIp;
  rep += "5. TCP Port Reachability (" + activeIp.toString() + ":" + String(wsPort) + ") : ";
  WiFiClient tcpTest;
  unsigned long tcpStart = millis();
  bool tcpOk = tcpTest.connect(activeIp, wsPort, 3000);
  unsigned long tcpMs = millis() - tcpStart;
  tcpTest.stop();
  if (!tcpOk && hasFallback) {
    rep += "[WARN] Primary timed out (" + String(tcpMs) + " ms); trying fallback " + fallbackIp.toString() + "... ";
    activeIp = fallbackIp;
    tcpStart = millis();
    tcpOk = tcpTest.connect(activeIp, wsPort, 3000);
    tcpMs = millis() - tcpStart;
    tcpTest.stop();
  }
  if (!tcpOk) {
    rep += "[FAIL] TCP connection timed out / refused (" + String(tcpMs) + " ms)\n";
    rep += "   -> Hint: Verify MikroTik firewall allows TCP port " + String(wsPort) + " from " + WiFi.localIP().toString() + " to " + activeIp.toString() + "\n";
    return rep;
  }
  rep += "[PASS] 3-way TCP handshake succeeded in " + String(tcpMs) + " ms\n\n";

  // Step 6: TLS Handshake & Certificate Inspection
  if (wsSecure) {
    rep += "6. TLS / X.509 Certificate Verification (" + activeIp.toString() + ") :\n";
    rep += "   - Configured Mode : " + String(g_cfg.tlsInsecure ? "Allow Self-Signed / Insecure" : "Strict CA Verify") + "\n";
    rep += "   - CA Store Loaded : 5 Built-in Root CAs (ISRG X1/X2/YE, GTS R1, DigiCert G2) + " +
           String(g_cfg.customCaPem.length() > 32 ? ("Custom CA (" + String(g_cfg.customCaPem.length()) + " B)") : "No Custom CA") + "\n";

    // Test 6A: Strict CA Verification Probe
    {
      WiFiClientSecure strictClient;
      unsigned long tlsStart = millis();
      bool strictOk = connectTlsToIp(strictClient, activeIp, wsPort, wsHost, false, 4000);
      unsigned long tlsMs = millis() - tlsStart;
      if (strictOk) {
        rep += "   - Strict CA Check : [PASS] Verified chain & hostname '" + wsHost + "' in " + String(tlsMs) + " ms!\n";
      } else {
        char errBuf[140] = {0};
        int errCode = strictClient.lastError(errBuf, sizeof(errBuf));
        rep += "   - Strict CA Check : [FAIL] mbedTLS err " + String(errCode) + " (" + String(errBuf) + ")\n";
        IPAddress dummyIp;
        if (dummyIp.fromString(wsHost)) {
          rep += "     -> Note: URL uses raw IP (" + wsHost + ") instead of domain (e.g. sms.example.com), so X.509 CN/SAN hostname check fails unless 'Allow Self-Signed/Any Cert' is used or domain is configured.\n";
        } else {
          rep += "     -> Note: Check server hostname/SAN match and CA chain (mbedTLS in core 3.3.10 does not verify certificate dates).\n";
        }
      }
      strictClient.stop();
    }

    // Test 6B: Inspect Server Peer Certificate
    {
      WiFiClientSecure inspectClient;
      if (connectTlsToIp(inspectClient, activeIp, wsPort, wsHost, true, 4000)) {
        const mbedtls_x509_crt* peer = inspectClient.getPeerCertificate();
        if (peer) {
          char crtInfo[512] = {0};
          int n = mbedtls_x509_crt_info(crtInfo, sizeof(crtInfo) - 1, "     ", peer);
          if (n > 0) {
            rep += "   - Peer Certificate Details:\n" + String(crtInfo);
          }
        }
        uint8_t fp[32];
        if (inspectClient.getFingerprintSHA256(fp)) {
          String fpHex;
          for (int i = 0; i < 32; i++) {
            char b[4];
            snprintf(b, sizeof(b), "%02X%s", fp[i], (i < 31 ? ":" : ""));
            fpHex += b;
          }
          rep += "   - SHA256 Thumbprint: " + fpHex + "\n";
        }
        inspectClient.stop();
      }
    }
    rep += "\n";
  } else {
    rep += "6. TLS Check : [SKIPPED] Plain ws:// configured\n\n";
  }

  // Step 7: WebSocket Session Status
  rep += "7. Live WebSocket Session (" + g_cfg.serverWsUrl + ") :\n";
  rep += "   - Status        : " + String(g_wsConnected ? ("[PASS] CONNECTED via " + g_wsRemoteIp) : "[WARN] DISCONNECTED") + "\n";
  rep += "   - Last WS Event : " + g_lastWsError + "\n";
  if (g_wsConnected) {
    rep += "   - Last RX Frame : " + String((millis() - g_lastWsRxMs) / 1000UL) + "s ago (Watchdog threshold: 65s)\n";
  }
  rep += "\n";

  // Step 8: NTP UDP/123 & Clock Sync Check
  String ntpDetail;
  probeUdpNtpServer(g_cfg.ntpServer1, ntpDetail);
  rep += "8. NTP UDP/123 Probe (" + g_cfg.ntpServer1 + ") :\n";
  rep += "   - " + ntpDetail + "\n";
  rep += "   - System Clock  : " + String(isSystemTimeValid() ? "[PASS] Synced (" + getIsoTimestampUtc() + ")" : "[WARN] Unsynchronized") + "\n";
  rep += "=========================================================\n";
  logEvent("DIAG", "Ran 8-step Server Connection Troubleshooter");
  return rep;
}

static String formatDebugLogsReport() {
  String out;
  out.reserve(2400);
  out += "=== LIVE ESP32 EVENT & CONNECTION LOG (Last " + String(g_logCount) + " events) ===\n";
  out += "Uptime: " + String(millis() / 1000UL) + "s | Free Heap: " + String(ESP.getFreeHeap() / 1024) + " KB | Last WS Status: " + g_lastWsError + "\n";
  out += "-------------------------------------------------------------------------\n";
  int startIdx = (g_logHead - g_logCount + LOG_RING_SIZE) % LOG_RING_SIZE;
  for (int i = 0; i < g_logCount; i++) {
    int idx = (startIdx + i) % LOG_RING_SIZE;
    char line[340];
    snprintf(line, sizeof(line), "#%03lu [%s] [%-5s] %s\n",
             (unsigned long)g_logRing[idx].seq,
             g_logRing[idx].timeStr,
             g_logRing[idx].tag,
             g_logRing[idx].msg);
    out += line;
  }
  return out;
}

// ============================================================================
// On-Device Web UI (P1: Pre-compressed gzip-9 PROGMEM image from web_ui.h)
// ============================================================================
#include "web_ui_gz.h"

static String buildFullSimDiagnosticReport() {
  String rep;
  rep.reserve(1600);
  rep += "=== T-CALL RELAY SIM800 FULL DIAGNOSTIC REPORT ===\n";
  rep += "Firmware Version : " + String(FIRMWARE_VERSION) + "\n";
  rep += "System Time      : " + getLocalTimeFormatted() + "\n";
  rep += "PMU Detected     : " + g_state.pmuType + "\n";

  if (g_modemCooldownActive) {
    readPMUBattery(false);
    rep += "SIM800 State     : [PAUSED IN COOL-DOWN] " + String(getModemCooldownRemainingSec()) + "s remaining\n";
    rep += "   - PMU / Power : " + g_state.pmuType + " | " + g_state.powerSource +
           " | Battery: " + String(g_state.batteryPct) + "%\n";
    rep += "   -> Click 'Resume SIM800' to wake the modem immediately, or wait for the timer.\n";
    return rep;
  }

  String rAt = sendAT("AT", 1000);
  bool uartOk = (rAt.indexOf("OK") >= 0);
  rep += String("1. UART Link     : ") + (uartOk ? "[PASS] SIM800 responded OK\n" : "[FAIL] No response on TX=27/RX=26\n");
  if (!uartOk) {
    rep += "   -> Hint: Check 5V/2A USB power cable or click 'Hard-Reset SIM800'.\n";
    return rep;
  }

  String rAti = sendAT("ATI", 1200);
  rep += "2. Modem Info    : " + extractSingleLineToken(rAti) + "\n";

  readPMUBattery(false);
  String rCbc = sendAT("AT+CBC", 1200);
  rCbc.trim();
  rep += "3. Supply & Battery:\n";
  rep += "   - PMU / Power : " + g_state.pmuType + " | " + g_state.powerSource +
         " | Battery: " + String(g_state.batteryPct) + "%";
  if (g_state.batteryMv > 0) rep += " (" + String(g_state.batteryMv) + " mV)";
  if (g_state.batteryMa != 0) rep += " [" + String(g_state.batteryMa) + " mA]";
  if (g_state.vbusMv > 0) rep += " | VBUS: " + String(g_state.vbusMv) + " mV";
  rep += "\n";
  if (g_state.pmuType.startsWith("IP5306")) {
    char regBuf[160];
    snprintf(regBuf, sizeof(regBuf), "   - IP5306 Regs : mode=%s CTL0=0x%02X CTL1=0x%02X R0=0x%02X R1=0x%02X R4=0x%02X (BoostAfterVin=%s)\n",
             g_cfg.pmuMode.c_str(), g_state.ip5306Ctl0, g_state.ip5306Ctl1, g_state.ip5306Read0, g_state.ip5306Read1, g_state.ip5306Read4,
             (g_state.ip5306Ctl1 & 0x04) ? "ON" : "OFF");
    rep += regBuf;
    if (g_ip5306ProbeDone) {
      char prBuf[112];
      snprintf(prBuf, sizeof(prBuf), "   - IP5306 Probe: on=%dmV off=%dmV R4=0x%02X -> %s\n",
               g_ip5306ProbeOnMv, g_ip5306ProbeOffMv, g_ip5306ProbeR4,
               g_ip5306NoBatteryDetected ? "NO BATTERY" : "BATTERY PRESENT");
      rep += prBuf;
    }
  }
  rep += "   - I2C Scan    : " + (g_state.i2cFound.length() ? g_state.i2cFound : "none") +
         " (retries=" + String(g_i2cRetryCount) + ", fails=" + String(g_i2cFailCount) + ")" +
         " | GPIO35 ADC: " + String(g_state.adcBatMv) + " mV" + (g_state.adcBatValid ? " (ACTIVE)\n" : " (unpopulated)\n");
  rep += "   - SIM800 CBC  : " + rCbc + "\n";
  int checkMv = (g_state.simVbatMv > 0) ? g_state.simVbatMv : g_state.batteryMv;
  if (checkMv > 0 && checkMv < 3550) {
    rep += "   -> [WARN] SIM800 VBAT below 3550mV! SIM800 may brown-out during 2A GSM TX bursts.\n";
  }

  String rCpin = sendAT("AT+CPIN?", 1500);
  rCpin.trim();
  rep += "4. SIM Card State: " + rCpin + "\n";
  if (rCpin.indexOf("READY") < 0) {
    rep += "   -> [FAIL] SIM is not READY. Check Nano-SIM orientation, clean contacts, or configure SIM PIN.\n";
    return rep;
  }

  refreshModemTelemetry();
  rep += "5. SIM Identifiers:\n";
  rep += "   - IMSI  : " + (g_state.imsi.length() ? g_state.imsi : "(unreadable)") + "\n";
  rep += "   - ICCID : " + (g_state.iccid.length() ? g_state.iccid : "(unreadable)") + "\n";
  rep += "   - IMEI  : " + (g_state.imei.length() ? g_state.imei : "(unreadable)") + "\n";

  rep += String("6. RF Signal     : CSQ=") + g_state.csq + " (" + g_state.dbm + " dBm) ";
  if (g_state.csq == 99 || g_state.csq == 0) {
    rep += "[FAIL - Check GSM IPEX antenna connection!]\n";
  } else if (g_state.csq < 10) {
    rep += "[WARN - Weak signal]\n";
  } else {
    rep += "[PASS - Good signal]\n";
  }

  rep += String("7. Registration  : CREG=") + g_state.cregRaw +
         (g_state.cellRegistered ? " [PASS - Registered]\n" : " [WARN - Not registered on 2G tower]\n");
  rep += "8. Operator      : " + (g_state.carrier.length() ? g_state.carrier : "(none)") + "\n";

  String rCsca = sendAT("AT+CSCA?", 1500);
  rCsca.trim();
  rep += "9. SMS Center    : " + rCsca + "\n";
  rep += "10. SIM Storage  : " + String(g_state.simUsed) + " / " + String(g_state.simTotal) + " slots used\n";
  rep += "11. Modem Clock  : " + (g_state.modemClock.length() ? g_state.modemClock : "(none)") + "\n";
  rep += "===================================================\n";
  return rep;
}

static size_t g_otaUploadExpectedSize = UPDATE_SIZE_UNKNOWN;

static void sendWebSecurityHeaders(bool noStore = true) {
  g_webServer.sendHeader("X-Frame-Options", "DENY");
  g_webServer.sendHeader("X-Content-Type-Options", "nosniff");
  g_webServer.sendHeader("Referrer-Policy", "no-referrer");
  if (noStore) {
    g_webServer.sendHeader("Cache-Control", "no-store");
  }
}

static bool isWebAuthorized() {
  if (g_cfg.webPass.length() == 0) return true;
  return g_webServer.authenticate("admin", g_cfg.webPass.c_str());
}

// N9: Reject DNS-rebinding Host headers (e.g. attacker.example pointing at LAN IP)
static bool isAllowedHost() {
  String h = g_webServer.hostHeader();
  h.trim();
  h.toLowerCase();
  if (h.isEmpty()) return false;
  if (h.startsWith("[")) {
    int rb = h.indexOf(']');
    if (rb <= 1) return false;
    h = h.substring(1, rb);
  } else {
    int colon = h.lastIndexOf(':');
    if (colon > 0) h = h.substring(0, colon);
  }
  String dhcpHost = getDhcpHostname();
  dhcpHost.toLowerCase();
  if (h == "192.168.4.1" || h == dhcpHost || h == (dhcpHost + ".local")) return true;
  if (WiFi.status() == WL_CONNECTED) {
    String staIp = WiFi.localIP().toString();
    staIp.toLowerCase();
    if (staIp.length() > 0 && h == staIp) return true;
    String v6g = getGlobalIpv6Str();
    v6g.toLowerCase();
    if (v6g.length() > 0 && h == v6g) return true;
    String v6l = getLinkLocalIpv6Str();
    v6l.toLowerCase();
    if (v6l.length() > 0 && h == v6l) return true;
  }
  if (g_apActive) {
    String apIp = WiFi.softAPIP().toString();
    apIp.toLowerCase();
    if (apIp.length() > 0 && h == apIp) return true;
  }
  return false;
}

static bool isSameOriginRequest(bool requireJsonContentType) {
  if (!isAllowedHost()) return false;
  if (requireJsonContentType) {
    String ct = g_webServer.header("Content-Type");
    ct.trim();
    ct.toLowerCase();
    if (!ct.startsWith("application/json")) return false;
  }
  String origin = g_webServer.header("Origin");
  origin.trim();
  if (origin.length() > 0) {
    String host = g_webServer.hostHeader();
    host.trim();
    if (host.isEmpty()) return false;
    String expHttp  = "http://" + host;
    String expHttps = "https://" + host;
    if (!origin.equalsIgnoreCase(expHttp) && !origin.equalsIgnoreCase(expHttps)) {
      return false;
    }
  }
  return true;
}

static bool requireWebAuth(bool noStore = true) {
  sendWebSecurityHeaders(noStore);
  if (isWebAuthorized()) {
    g_lastWebUiRequestMs = millis();
    return true;
  }
  g_webServer.requestAuthentication(BASIC_AUTH, "T-Call Relay Admin", "Authentication required");
  return false;
}

static bool requireSensitiveWebAuth(bool checkCsrf, bool requireJsonContentType) {
  sendWebSecurityHeaders();
  if (g_cfg.webPass.isEmpty()) {
    g_webServer.send(403, "application/json",
                     "{\"ok\":false,\"setup_required\":true,\"message\":\"First-run security lock: set a Web UI admin password (min 8 chars) before using this endpoint.\"}");
    return false;
  }
  if (!isWebAuthorized()) {
    g_webServer.requestAuthentication(BASIC_AUTH, "T-Call Relay Admin", "Authentication required");
    return false;
  }
  if (checkCsrf && !isSameOriginRequest(requireJsonContentType)) {
    g_webServer.send(403, "application/json",
                     "{\"ok\":false,\"message\":\"Cross-origin, disallowed Host, or non-JSON request rejected\"}");
    return false;
  }
  g_lastWebUiRequestMs = millis();
  return true;
}

static void setupWebServer() {
  static const char* kCollectedHeaders[] = {"Origin", "Content-Type", "X-OTA-Size", "X-OTA-Allow-Downgrade", "X-OTA-Force-Pending", "If-None-Match"};
  g_webServer.collectHeaders(kCollectedHeaders, 6);

  // P1 & R5: Serve gzip-9 Web UI with content-hash ETag + Cache-Control: no-cache (304 Not Modified)
  g_webServer.on("/", HTTP_GET, []() {
    if (!requireWebAuth(false)) return;
    static const char* kEtag = INDEX_HTML_GZ_ETAG;
    if (g_webServer.header("If-None-Match") == kEtag) {
      g_webServer.sendHeader("Cache-Control", "no-cache");
      g_webServer.sendHeader("ETag", kEtag);
      g_webServer.send(304);
      return;
    }
    g_webServer.sendHeader("Cache-Control", "no-cache");
    g_webServer.sendHeader("ETag", kEtag);
    g_webServer.sendHeader("Content-Encoding", "gzip");
    g_webServer.send_P(200, "text/html", (const char*)INDEX_HTML_GZ, INDEX_HTML_GZ_LEN);
  });

  g_webServer.on("/api/status", HTTP_GET, []() {
    if (!requireWebAuth()) return;
    JsonDocument doc;
    // N9: While in first-run lock, expose only minimal setup fields (hide IMSI/IMEI/ICCID/URLs from LAN)
    if (g_cfg.webPass.isEmpty()) {
      bool wifiConn = (WiFi.status() == WL_CONNECTED);
      String lanIp = wifiConn ? WiFi.localIP().toString() : "";
      int effectiveRev = (g_state.detectedRev == 13 || g_state.detectedRev == 14) ? g_state.detectedRev : g_cfg.boardRev;
      doc["fw_version"]         = FIRMWARE_VERSION;
      doc["firmware_version"]   = FIRMWARE_VERSION;
      doc["fw_seq"]             = getRunningFirmwareSeq();
      doc["ota_pending_verify"] = g_otaPendingVerify;
      doc["node_id"]            = g_cfg.nodeId;
      doc["board_rev"]          = effectiveRev;
      doc["board_revision"]     = (effectiveRev == 14) ? "v1.4" : "v1.3";
      doc["wifi_connected"]     = wifiConn;
      doc["ip"]                 = lanIp;
      doc["local_ip"]           = lanIp;
      doc["ap_active"]          = g_apActive;
      doc["ap_ip"]              = g_apActive ? WiFi.softAPIP().toString() : "Off";
      doc["ap_ssid"]            = String("T-Call-Relay-") + g_cfg.nodeId;
      doc["uptime_s"]           = millis() / 1000;
      doc["uptime_sec"]         = millis() / 1000;
      doc["has_web_pass"]       = false;
      doc["web_auth_enabled"]   = false;
      doc["web_setup_required"] = true;
      doc["signed_ota_enforced"]= (SIGNED_OTA_ENABLED != 0);
    } else {
      if (g_state.pmuI2cOk || g_state.adcBatValid) {
        readPMUBattery(false);
      }
      populateStatusJson(doc, nullptr);
    }
    String out;
    serializeJson(doc, out);
    g_webServer.send(200, "application/json", out);
  });

  g_webServer.on("/api/ca", HTTP_GET, []() {
    if (!requireSensitiveWebAuth(false, false)) return;
    JsonDocument doc;
    doc["ok"] = true;
    doc["builtin_ca_count"] = 5;
    doc["builtin_cas"] = "ISRG Root X1, ISRG Root X2, ISRG Root YE, GTS Root R1, DigiCert Global Root G2";
    doc["has_custom_ca"] = (g_cfg.customCaPem.length() > 32);
    doc["custom_ca"] = g_cfg.customCaPem;
    doc["active_bundle_bytes"] = getActiveCaBundleLen();
    String out;
    serializeJson(doc, out);
    g_webServer.send(200, "application/json", out);
  });

  // P3: Omit duplicate `report` unless `?format=text`; support `?since=<seq>&boot_id=<id>` incremental polling
  g_webServer.on("/api/logs", HTTP_GET, []() {
    if (!requireSensitiveWebAuth(false, false)) return;
    uint32_t sinceSeq = 0;
    bool incremental = false;
    bool resetClient = false;
    if (g_webServer.hasArg("boot_id")) {
      uint32_t clientBootId = (uint32_t)strtoul(g_webServer.arg("boot_id").c_str(), nullptr, 10);
      if (clientBootId != 0 && clientBootId != g_bootId) {
        resetClient = true; // Device rebooted even if seq already passed client's last value
      }
    }
    if (!resetClient && g_webServer.hasArg("since")) {
      sinceSeq = (uint32_t)strtoul(g_webServer.arg("since").c_str(), nullptr, 10);
      if (sinceSeq > 0) {
        if (sinceSeq > g_logSeq) {
          resetClient = true; // Device rebooted or log ring was cleared
          sinceSeq = 0;
        } else {
          incremental = true;
        }
      }
    }
    JsonDocument doc;
    doc["ok"] = true;
    doc["boot_id"] = g_bootId;
    doc["log_count"] = g_logCount;
    doc["last_seq"] = g_logSeq;
    doc["incremental"] = incremental;
    if (resetClient) doc["reset"] = true;
    doc["last_ws_error"] = g_lastWsError;
    if (g_webServer.arg("format") == "text") {
      doc["report"] = formatDebugLogsReport();
    }
    JsonArray entries = doc["entries"].to<JsonArray>();
    int startIdx = (g_logHead - g_logCount + LOG_RING_SIZE) % LOG_RING_SIZE;
    for (int i = 0; i < g_logCount; i++) {
      int idx = (startIdx + i) % LOG_RING_SIZE;
      if (sinceSeq > 0 && g_logRing[idx].seq <= sinceSeq) continue;
      JsonObject o = entries.add<JsonObject>();
      o["seq"] = g_logRing[idx].seq;
      o["time"] = g_logRing[idx].timeStr;
      o["tag"] = g_logRing[idx].tag;
      o["msg"] = g_logRing[idx].msg;
    }
    String out;
    serializeJson(doc, out);
    g_webServer.send(200, "application/json", out);
  });

  g_webServer.on("/api/wifi_scan", HTTP_GET, []() {
    if (!requireSensitiveWebAuth(false, false)) return;
    feedWatchdog();
    int n = WiFi.scanNetworks(false, false);
    feedWatchdog();
    JsonDocument doc;
    JsonArray arr = doc.to<JsonArray>();
    for (int i = 0; i < n && i < 20; i++) {
      JsonObject o = arr.add<JsonObject>();
      o["ssid"] = WiFi.SSID(i);
      o["rssi"] = WiFi.RSSI(i);
    }
    WiFi.scanDelete();
    String out;
    serializeJson(doc, out);
    g_webServer.send(200, "application/json", out);
  });

  g_webServer.on("/api/config", HTTP_POST, []() {
    sendWebSecurityHeaders();
    const bool firstRunSetup = g_cfg.webPass.isEmpty();
    if (!firstRunSetup && !isWebAuthorized()) {
      g_webServer.requestAuthentication(BASIC_AUTH, "T-Call Relay Admin", "Authentication required");
      return;
    }
    if (!isSameOriginRequest(true)) {
      g_webServer.send(403, "application/json",
                       "{\"ok\":false,\"message\":\"Cross-origin or non-JSON request rejected\"}");
      return;
    }
    JsonDocument doc;
    if (deserializeJson(doc, g_webServer.arg("plain"))) {
      g_webServer.send(400, "application/json", "{\"ok\":false,\"message\":\"Invalid JSON\"}");
      return;
    }

    if (firstRunSetup) {
      String initWebPass = doc["web_pass"] | "";
      initWebPass.trim();
      if (initWebPass.length() < 8 || initWebPass.length() > 64) {
        g_webServer.send(403, "application/json",
                         "{\"ok\":false,\"setup_required\":true,\"message\":\"First-run security lock: set a Web UI admin password (8-64 characters) first.\"}");
        return;
      }
      RuntimeConfig next = g_cfg;
      next.webPass = initWebPass;
      String saveErr;
      if (!saveRuntimeConfig(next, &saveErr)) {
        JsonDocument errDoc;
        errDoc["ok"] = false;
        errDoc["message"] = saveErr.length() ? saveErr : "Failed to persist admin password to NVS flash";
        String errOut;
        serializeJson(errDoc, errOut);
        g_webServer.send(500, "application/json", errOut);
        return;
      }
      g_lastWebUiRequestMs = millis();
      confirmRunningOtaValid("first_run_setup");
      logEvent("SEC", "Initial Web UI admin password configured via LAN UI");
      g_webServer.send(200, "application/json",
                       "{\"ok\":true,\"password_initialized\":true,\"message\":\"Admin password saved! Sign in as 'admin' to configure the device.\"}");
      return;
    }

    // M10: Validate into a scratch copy before touching live g_cfg
    RuntimeConfig next = g_cfg;
    ConfigChangeFlags flags;
    String valErr;
    if (!applyConfigJson(doc, next, flags, valErr)) {
      JsonDocument errDoc;
      errDoc["ok"] = false;
      errDoc["message"] = valErr;
      String errOut;
      serializeJson(errDoc, errOut);
      g_webServer.send(400, "application/json", errOut);
      return;
    }

    // R8: Persist to NVS BEFORE mutating live g_cfg so a failed NVS/CA write leaves live config intact
    String saveErr;
    bool nvsOk = saveRuntimeConfig(next, &saveErr);
    g_lastWebUiRequestMs = millis();
    if (!nvsOk) {
      JsonDocument errDoc;
      errDoc["ok"] = false;
      errDoc["message"] = saveErr.length() ? saveErr : "Failed to persist configuration to NVS flash";
      String errOut;
      serializeJson(errDoc, errOut);
      g_webServer.send(500, "application/json", errOut);
      return;
    }
    // R1: Clear SMS rejection quarantine on config change (e.g. corrected API key or server URL)
    clearSmsRejectState();
    confirmRunningOtaValid("web_config_saved");
    if (flags.apPassRotated) {
      logEvent("SEC", "Rescue SoftAP passphrase rotated via Web UI");
    }
    if (flags.simPinChanged) {
      g_pinTriedThisEpisode = false;
    }
    if (flags.otaChanged && WiFi.status() == WL_CONNECTED) {
      initArduinoOTA();
    }
    if (flags.pmuChanged && g_state.pmuType.startsWith("IP5306 (v1.3)")) {
      configureIP5306Ups(true);
      readPMUBattery(false);
      logEvent("PMU", "Applied IP5306 pmu_mode='%s' via Web UI (CTL0=0x%02X CTL1=0x%02X, %s)",
               g_cfg.pmuMode.c_str(), g_state.ip5306Ctl0, g_state.ip5306Ctl1,
               g_state.powerSource.c_str());
    }
    logEvent("CFG", "Saved config (node=%s, ws=%s, tls_insecure=%d, web_auth=%d, custom_ca=%u B)",
             g_cfg.nodeId.c_str(), g_cfg.serverWsUrl.c_str(), g_cfg.tlsInsecure ? 1 : 0,
             g_cfg.webPass.length() > 0 ? 1 : 0, (unsigned)g_cfg.customCaPem.length());

    const bool wifiReconnectNeeded = flags.wifiChanged || flags.dnsChanged ||
                                     (WiFi.status() != WL_CONNECTED && g_cfg.wifiSsid.length() > 0);

    JsonDocument res;
    res["ok"] = true;
    res["message"] = wifiReconnectNeeded
      ? "Configuration saved to NVS! Reconnecting Wi-Fi & WSS..."
      : (flags.apPassRotated
          ? "Configuration saved to NVS! Rescue AP passphrase rotated (takes effect on next AP start)."
          : "Configuration saved to NVS! Reconnecting WSS...");
    if (g_cfg.webPass.length() > 0) {
      res["ap_pass"] = g_cfg.apPass;
    }
    String resOut;
    serializeJson(res, resOut);

    // Send HTTP 200 BEFORE any Wi-Fi/WSS reconnection so the browser receives the response cleanly.
    g_webServer.sendHeader("Connection", "close");
    g_webServer.send(200, "application/json", resOut);
    g_webServer.client().flush();

    wsStopClient();
    g_wsBackoffMs = WS_RECONNECT_INTERVAL_MS;
    g_lastWsAttemptMs = millis() - g_wsBackoffMs - 1;
    if (flags.ntpChanged) {
      configureNtpTime(false);
    }
    if (wifiReconnectNeeded && g_cfg.wifiSsid.length() > 0) {
      g_pendingWifiReconnect = true;
      g_pendingWifiReconnectAt = millis() + 400;
    } else {
      applyCustomDnsServers();
    }
  });

  // Web UI Direct .bin Multipart Upload OTA
  g_webServer.on(
    "/api/ota/upload", HTTP_POST,
    []() {
      if (!requireSensitiveWebAuth(true, false)) return;
      bool ok = g_otaUploadAuthed && !Update.hasError() && g_otaUploadError.isEmpty();
      JsonDocument res;
      res["ok"] = ok;
      res["message"] = ok ? "OTA Flash Complete! Rebooting..." : g_otaUploadError;
      String out;
      serializeJson(res, out);
      g_webServer.send(ok ? 200 : 500, "application/json", out);
      if (ok) {
        delay(400);
        ESP.restart();
      }
    },
    []() {
      HTTPUpload& upload = g_webServer.upload();
      feedWatchdog();
      if (upload.status == UPLOAD_FILE_START) {
        const bool hasPass = (g_cfg.webPass.length() > 0);
        const bool authed  = hasPass && isWebAuthorized();
        const bool sameOrg = isSameOriginRequest(false);
        g_otaUploadAuthed = authed && sameOrg;
        g_otaUploadExpectedSize = UPDATE_SIZE_UNKNOWN;
        g_otaUploadHdrLen = 0;
        g_otaUploadHdrChecked = false;
        g_otaUploadIncSeq = 0;
        g_otaUploadAllowDowngrade = (g_webServer.header("X-OTA-Allow-Downgrade") == "1") ||
                                    (g_webServer.hasArg("allow_downgrade") && g_webServer.arg("allow_downgrade") == "1");
        if (!g_otaUploadAuthed) {
          g_otaInProgress = false;
          g_otaUploadError = !hasPass
            ? "First-run security lock: set Web UI admin password first"
            : (!authed ? "Authentication required" : "Cross-origin upload rejected");
          Serial.printf("[WebOTA] Rejected upload attempt: %s\n", g_otaUploadError.c_str());
          return;
        }
        const bool forcePending = (g_webServer.header("X-OTA-Force-Pending") == "1") ||
                                  (g_webServer.hasArg("force") && g_webServer.arg("force") == "1");
        if (g_otaPendingVerify && !forcePending) {
          g_otaInProgress = false;
          g_otaUploadError = "Refused OTA while current firmware is PENDING_VERIFY (would overwrite rollback fallback); confirm first or pass force=1";
          Serial.printf("[WebOTA] Rejected: %s\n", g_otaUploadError.c_str());
          return;
        }
        String sizeHdr = g_webServer.header("X-OTA-Size");
        sizeHdr.trim();
        if (sizeHdr.isEmpty() && g_webServer.hasArg("size")) {
          sizeHdr = g_webServer.arg("size");
          sizeHdr.trim();
        }
        size_t otaSize = UPDATE_SIZE_UNKNOWN;
        if (sizeHdr.length() > 0) {
          unsigned long parsed = strtoul(sizeHdr.c_str(), nullptr, 10);
          if (parsed > 0 && parsed <= 2000000UL) {
            otaSize = (size_t)parsed;
          }
        }
        g_otaUploadError = "";
#if SIGNED_OTA_ENABLED
        if (otaSize == UPDATE_SIZE_UNKNOWN || otaSize <= 512) {
          g_otaInProgress = false;
          g_otaUploadError = "Signed OTA requires exact binary size (>512 B) via X-OTA-Size header";
          Serial.printf("[WebOTA] Rejected: %s\n", g_otaUploadError.c_str());
          return;
        }
        if (!Update.installSignature(&otaSignatureVerifier())) {
          g_otaInProgress = false;
          g_otaUploadError = "Failed to install OTA ECDSA signature verifier";
          Serial.printf("[WebOTA] Rejected: %s\n", g_otaUploadError.c_str());
          return;
        }
#endif
        g_otaUploadExpectedSize = otaSize;
        g_otaInProgress = true;
        Serial.printf("[WebOTA] Receiving '%s' (size=%s)\n",
                      upload.filename.c_str(),
                      otaSize == UPDATE_SIZE_UNKNOWN ? "unknown" : String((unsigned long)otaSize).c_str());
        if (!Update.begin(otaSize, U_FLASH)) {
          g_otaUploadError = Update.errorString();
          g_otaInProgress = false;
          Serial.printf("[WebOTA] Begin failed: %s\n", g_otaUploadError.c_str());
        }
      } else if (upload.status == UPLOAD_FILE_WRITE) {
        if (g_otaUploadAuthed && g_otaUploadError.isEmpty()) {
          if (g_otaUploadHdrLen < pdu_core::kOtaHeaderCheckBytes) {
            size_t take = min(upload.currentSize, pdu_core::kOtaHeaderCheckBytes - g_otaUploadHdrLen);
            memcpy(g_otaUploadHdrBuf + g_otaUploadHdrLen, upload.buf, take);
            g_otaUploadHdrLen += take;
            if (g_otaUploadHdrLen == pdu_core::kOtaHeaderCheckBytes && !g_otaUploadHdrChecked) {
              g_otaUploadHdrChecked = true;
              std::string descErr;
              if (!pdu_core::checkOtaHeaderAntiDowngrade(
                      g_otaUploadHdrBuf, g_otaUploadHdrLen, getRunningFirmwareSeq(),
                      SIGNED_OTA_ENABLED != 0, g_otaUploadAllowDowngrade, &g_otaUploadIncSeq, descErr)) {
                g_otaUploadError = descErr.c_str();
                Update.abort();
                Serial.printf("[WebOTA] Rejected: %s\n", g_otaUploadError.c_str());
                return;
              }
            }
          }
          if (Update.write(upload.buf, upload.currentSize) != upload.currentSize) {
            g_otaUploadError = Update.errorString();
          }
        }
      } else if (upload.status == UPLOAD_FILE_END) {
        g_otaInProgress = false;
        if (g_otaUploadAuthed && g_otaUploadError.isEmpty()) {
          if (!g_otaUploadHdrChecked) {
            g_otaUploadError = "OTA rejected: uploaded firmware image too short for version header";
            Update.abort();
            return;
          }
          bool allowRemaining = (g_otaUploadExpectedSize == UPDATE_SIZE_UNKNOWN);
          if (!Update.end(allowRemaining)) {
#if SIGNED_OTA_ENABLED
            if (Update.getError() == UPDATE_ERROR_SIGN) {
              g_otaUploadError = "OTA signature verification failed (unsigned or wrong signing key)";
            } else
#endif
            {
              g_otaUploadError = Update.errorString();
            }
          } else {
            savePreOtaCapabilityRecord(g_otaUploadIncSeq);
            Serial.printf("[WebOTA] Success: %u bytes written\n", upload.totalSize);
          }
        }
      } else if (upload.status == UPLOAD_FILE_ABORTED) {
        g_otaInProgress = false;
        if (g_otaUploadAuthed) {
          Update.abort();
        }
        g_otaUploadAuthed = false;
        g_otaUploadExpectedSize = UPDATE_SIZE_UNKNOWN;
        g_otaUploadError = "Upload aborted";
      }
    }
  );

  // HTTP / HTTPS URL Pull OTA
  g_webServer.on("/api/ota/pull", HTTP_POST, []() {
    if (!requireSensitiveWebAuth(true, true)) return;
    JsonDocument req;
    deserializeJson(req, g_webServer.arg("plain"));
    String url = req["url"] | "";
    String sha = req["sha256"] | "";
    bool allowDowngrade = (req["allow_downgrade"].is<bool>() && req["allow_downgrade"].as<bool>());
    bool forcePending = (req["force"].is<bool>() && req["force"].as<bool>());
    if (g_otaPendingVerify && !forcePending) {
      g_webServer.send(409, "application/json",
                       "{\"ok\":false,\"message\":\"Refused OTA while current firmware is PENDING_VERIFY (would overwrite rollback fallback); confirm first or pass force:true\"}");
      return;
    }
    String err;
    bool ok = performHttpUrlOta(url, err, sha, allowDowngrade);
    JsonDocument res;
    res["ok"] = ok;
    res["message"] = ok ? "OTA Updated! Rebooting..." : err;
    String out;
    serializeJson(res, out);
    g_webServer.send(ok ? 200 : 500, "application/json", out);
    if (ok) {
      delay(400);
      ESP.restart();
    }
  });

  // Interactive Diagnostics, Network Troubleshooter & Recovery Endpoint
  g_webServer.on("/api/diag", HTTP_POST, []() {
    if (!requireSensitiveWebAuth(true, true)) return;
    JsonDocument req;
    deserializeJson(req, g_webServer.arg("plain"));
    String action = req["action"] | "full_diag";
    String target = req["target"] | "";
    JsonDocument res;
    res["ok"] = true;

    if (action == "full_diag") {
      res["report"] = buildFullSimDiagnosticReport();
    } else if (action == "server_diag") {
      res["report"] = runServerConnectionDiag();
    } else if (action == "ping") {
      int count = req["count"] | 4;
      res["report"] = runIcmpPingReport(target, count);
    } else if (action == "traceroute") {
      int maxHops = req["max_hops"] | 15;
      res["report"] = runTracerouteReport(target, maxHops);
    } else if (action == "ntp_probe") {
      String ntpHost = target.length() ? target : g_cfg.ntpServer1;
      String ntpRep1, ntpRep2;
      bool ok1 = probeUdpNtpServer(ntpHost, ntpRep1);
      bool ok2 = false;
      if (target.isEmpty() && g_cfg.ntpServer2.length() > 0) {
        ok2 = probeUdpNtpServer(g_cfg.ntpServer2, ntpRep2);
      }
      String rep = "=== DNS & NTP (UDP/123) CONNECTIVITY PROBE ===\n";
      rep += "DNS Server 1  : " + WiFi.dnsIP(0).toString() + "\n";
      rep += "DNS Server 2  : " + WiFi.dnsIP(1).toString() + "\n";
      rep += "Primary Probe : " + ntpRep1 + "\n";
      if (ntpRep2.length()) {
        rep += "Backup Probe  : " + ntpRep2 + "\n";
      }
      rep += "System Clock  : " + getLocalTimeFormatted() + " (UTC: " + getIsoTimestampUtc() + ")\n";
      res["ok"] = (ok1 || ok2);
      res["report"] = rep;
    } else if (action == "view_logs") {
      res["report"] = formatDebugLogsReport();
    } else if (action == "clear_logs") {
      g_logHead = 0;
      g_logCount = 0;
      logEvent("LOG", "Event log buffer cleared via Web UI");
      res["report"] = formatDebugLogsReport();
    } else if (action == "at") {
      if (g_modemCooldownActive) {
        res["ok"] = false;
        res["report"] = "SIM800 is paused in cool-down (" + String(getModemCooldownRemainingSec()) + "s remaining). Click Resume SIM800 first.";
      } else {
        String cmd = req["cmd"] | "ATI";
        if (!cmd.startsWith("AT") && !cmd.startsWith("at")) {
          cmd = "AT" + cmd;
        }
        String raw = sendAT(cmd, 4000);
        res["report"] = "Command: " + cmd + "\n\nResponse:\n" + (raw.length() ? raw : "(Timeout / No Response)");
      }
    } else if (action == "ussd") {
      if (g_modemCooldownActive) {
        res["ok"] = false;
        res["report"] = "SIM800 is paused in cool-down (" + String(getModemCooldownRemainingSec()) + "s remaining). Click Resume SIM800 first.";
      } else {
        String code = req["cmd"] | "*100#";
        String ussdResp, ussdErr;
        bool ok = runUssdCommand(code, ussdResp, ussdErr);
        res["ok"] = ok;
        res["report"] = "USSD Code: " + code + "\n\nResponse:\n" + (ok ? ussdResp : ussdErr);
      }
    } else if (action == "send_sms") {
      if (g_modemCooldownActive) {
        res["ok"] = false;
        res["report"] = "SIM800 is paused in cool-down (" + String(getModemCooldownRemainingSec()) + "s remaining). Click Resume SIM800 first.";
      } else {
        String to  = req["recipient"] | "";
        String txt = req["text"] | "";
        String err;
        bool ok = sendSmsPdu(to, txt, err);
        res["ok"] = ok;
        res["report"] = ok ? ("SMS successfully sent to " + to) : ("SMS Failed: " + err);
      }
    } else if (action == "poll_sms") {
      if (g_modemCooldownActive) {
        res["ok"] = false;
        res["report"] = "SIM800 is paused in cool-down (" + String(getModemCooldownRemainingSec()) + "s remaining).";
      } else {
        pollSimSmsMessages();
        refreshModemTelemetry();
        res["report"] = "Polled SIM SMS storage. Used slots: " + String(g_state.simUsed) + "/" + String(g_state.simTotal);
      }
    } else if (action == "sync_ntp") {
      configureNtpTime(true);
      res["report"] = "NTP Sync Result: " + getLocalTimeFormatted() + "\nUTC: " + getIsoTimestampUtc();
    } else if (action == "pulse_pwkey") {
      if (g_modemCooldownActive) {
        // Section 7: Raise MODEM_POWER_ON/MODEM_RST cleanly via resumeModemFromCooldown() instead of pulsing into a powered-off rail
        res["report"] = resumeModemFromCooldown("On-Device Web UI pulse_pwkey");
        res["ok"] = g_state.modemReady;
        res["modem_cooldown"] = g_modemCooldownActive;
        res["modem_cooldown_remaining_sec"] = getModemCooldownRemainingSec();
        sendHeartbeatTelemetry(true);
      } else {
        pulseSim800Pwkey();
        delayFeedWdt(2500);
        if (probeModemAt(5, 600, 200)) {
          initSim800Modem();
        } else {
          refreshModemTelemetry();
        }
        res["report"] = "PWKEY pulsed (1.2s, inverted=" + String(g_pwkeyInverted ? "1" : "0") +
                        "). Modem Ready: " + String(g_state.modemReady ? "YES" : "NO");
      }
    } else if (action == "modem_cooldown" || action == "modem_resume") {
      uint32_t dur = (action == "modem_resume")
        ? 0U
        : (req["duration_sec"].is<int>()
            ? pdu_core::clampModemCooldownSec(req["duration_sec"].as<int>())
            : MODEM_COOLDOWN_DEFAULT_SEC);
      res["report"] = startModemCooldown(dur, "On-Device Web UI");
      res["ok"] = (dur > 0U) ? g_modemCooldownActive : g_state.modemReady;
      res["modem_cooldown"] = g_modemCooldownActive;
      res["modem_cooldown_remaining_sec"] = getModemCooldownRemainingSec();
      sendHeartbeatTelemetry(dur == 0U);
    } else if (action == "locate_blink" || action == "identify") {
      uint32_t dur = req["duration_sec"].is<int>() ? (uint32_t)max(0, (int)req["duration_sec"].as<int>()) : LOCATE_DEFAULT_SEC;
      res["report"] = startLocateBlink(dur, "On-Device Web UI");
      res["locating"] = g_locateActive;
      res["locate_remaining_sec"] = getLocateRemainingSec();
      res["led_gpio"] = LED_GPIO;
    } else if (action == "hard_reset") {
      hardResetSim800("Manual Web UI Hard Reset");
      res["report"] = "SIM800 Hard Reset completed.\n\n" + buildFullSimDiagnosticReport();
    } else if (action == "reboot_esp") {
      // V3: Do not confirm PENDING_VERIFY on reboot so rebooting a pending image rolls back cleanly.
      g_webServer.send(200, "application/json", "{\"ok\":true,\"report\":\"Rebooting ESP32 now...\"}");
      delay(300);
      ESP.restart();
      return;
    } else if (action == "rollback_ota") {
      if (!g_otaPendingVerify) {
        g_webServer.send(409, "application/json",
                         "{\"ok\":false,\"report\":\"Firmware is already confirmed valid (no pending OTA rollback).\"}");
        return;
      }
      if (!esp_ota_check_rollback_is_possible()) {
        logEvent("OTA", "Manual LAN rollback rejected: no valid previous OTA partition available");
        g_webServer.send(409, "application/json",
                         "{\"ok\":false,\"report\":\"Rollback unavailable: no valid previous OTA partition exists.\"}");
        return;
      }
      logEvent("OTA", "Manual LAN rollback requested -> marking app invalid and rebooting");
      g_webServer.send(200, "application/json",
                       "{\"ok\":true,\"report\":\"Rolling back to previous firmware partition and rebooting...\"}");
      delay(300);
      esp_err_t rbErr = esp_ota_mark_app_invalid_rollback_and_reboot();
      logEvent("OTA", "ERROR: esp_ota_mark_app_invalid_rollback_and_reboot returned err=%d", (int)rbErr);
      return;
    } else if (action == "confirm_ota") {
      if (!g_otaPendingVerify) {
        res["ota_pending_verify"] = false;
        res["already_confirmed"] = true;
        res["report"] = "Running firmware is already confirmed valid (nothing pending).";
      } else {
        confirmRunningOtaValid("manual_web_confirm");
        res["ok"] = !g_otaPendingVerify;
        res["ota_pending_verify"] = g_otaPendingVerify;
        res["already_confirmed"] = false;
        res["report"] = g_otaPendingVerify
          ? "Failed to confirm firmware valid."
          : "Running firmware confirmed valid (rollback cancelled).";
      }
    }

    String out;
    serializeJson(res, out);
    g_webServer.send(200, "application/json", out);
  });

  g_webServer.on("/api/locate", HTTP_POST, []() {
    if (!requireSensitiveWebAuth(true, true)) return;
    JsonDocument req;
    deserializeJson(req, g_webServer.arg("plain"));
    uint32_t dur = req["duration_sec"].is<int>() ? (uint32_t)max(0, (int)req["duration_sec"].as<int>()) : LOCATE_DEFAULT_SEC;
    String rep = startLocateBlink(dur, "HTTP /api/locate");
    JsonDocument res;
    res["ok"]                   = true;
    res["locating"]             = g_locateActive;
    res["locate_remaining_sec"] = getLocateRemainingSec();
    res["led_gpio"]             = LED_GPIO;
    res["report"]               = rep;
    String out;
    serializeJson(res, out);
    g_webServer.send(200, "application/json", out);
  });

  g_webServer.onNotFound([]() {
    String redirIp = g_apActive ? WiFi.softAPIP().toString() : WiFi.localIP().toString();
    g_webServer.sendHeader("Location", String("http://") + redirIp + "/", true);
    g_webServer.send(302, "text/plain", "");
  });

  g_webServer.begin();
  Serial.println("[HTTP] Web UI, OTA & Diagnostic Server started on port 80");
}

// ============================================================================
// Wi-Fi STA + Rescue SoftAP Management (Layer 4 Watchdog)
// ============================================================================
static void startRescueAP() {
  if (g_apActive) return;
  if (g_cfg.apPass.length() < 8) {
    RuntimeConfig next = g_cfg;
    next.apPass = generateRandomApPass();
    if (!saveRuntimeConfig(next, nullptr)) {
      g_cfg.apPass = next.apPass;
      logEvent("WIFI", "WARNING: Could not persist generated Rescue AP passphrase to NVS");
    }
  }
  WiFi.mode(WIFI_AP_STA);
  WiFi.setSleep(false);
  applyDhcpHostname(false);
  String apName = "T-Call-Relay-" + g_cfg.nodeId;
  WiFi.softAP(apName.c_str(), g_cfg.apPass.c_str());
  g_dnsServer.start(53, "*", WiFi.softAPIP());
  g_apActive = true;
  Serial.printf("[WIFI-AP] Rescue portal active (WPA2-PSK)! SSID='%s' Pass='%s' -> http://%s/\n",
                apName.c_str(), g_cfg.apPass.c_str(), WiFi.softAPIP().toString().c_str());
  logEvent("WIFI", "Rescue SoftAP enabled (WPA2-PSK): SSID='%s' IP=%s",
           apName.c_str(), WiFi.softAPIP().toString().c_str());
}

static void stopRescueAP(const char* reason = "STA stable >60s (0 AP clients)") {
  if (!g_apActive) return;
  g_dnsServer.stop();
  WiFi.softAPdisconnect(true);
  WiFi.setSleep(false);
  g_apActive = false;
  Serial.printf("[WIFI-AP] %s -> Rescue SoftAP disabled (WIFI_STA mode)\n", reason);
  logEvent("WIFI", "%s -> Rescue SoftAP disabled", reason);
}

static void initWiFiAndPortal() {
  // Mains-powered relay: turn Wi-Fi modem sleep off. The core default (WIFI_PS_MIN_MODEM)
  // also applies in AP+STA mode and holds any frame that arrives >50 ms after our last TX
  // until the next DTIM beacon (~0.5 s on this AP), which slows TLS, WS commands and the
  // LAN UI. Set before WiFi.mode() so the STA_START handler applies it.
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  if (g_cfg.wifiSsid.length() > 0) {
    // Boot in pure WIFI_STA first so SoftAP does not lock the radio to channel 1
    // while scanning/joining the router after a power cycle or channel change.
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    Serial.printf("[WIFI] Connecting to '%s' (DHCP Hostname='%s')...\n",
                  g_cfg.wifiSsid.c_str(), getDhcpHostname().c_str());
    applyWifiStationConfig();
    WiFi.begin(g_cfg.wifiSsid.c_str(), g_cfg.wifiPass.c_str());
    unsigned long start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) {
      feedWatchdog();
      delay(250);
    }
    if (WiFi.status() == WL_CONNECTED) {
      g_wifiStaConnectedMs = millis();
      g_wifiStaDisconnectedMs = 0;
      g_wifiRetryCount = 0;
      g_apPausedUntilMs = 0;
      applyCustomDnsServers();
      Serial.printf("[WIFI] Connected! Host='%s' | LAN Web UI: http://%s/\n",
                    getDhcpHostname().c_str(), WiFi.localIP().toString().c_str());
      logEvent("WIFI", "Connected to '%s' (Host=%s, IP=%s, GW=%s, DNS=%s, RSSI=%d dBm)",
               g_cfg.wifiSsid.c_str(),
               getDhcpHostname().c_str(),
               WiFi.localIP().toString().c_str(),
               WiFi.gatewayIP().toString().c_str(),
               WiFi.dnsIP(0).toString().c_str(),
               WiFi.RSSI());
      configureNtpTime();
      initArduinoOTA();
    } else {
      g_wifiStaConnectedMs = 0;
      g_wifiStaDisconnectedMs = millis();
      g_lastWifiRetryMs = millis();
      logEvent("WIFI", "Initial STA connect to '%s' timed out -> enabling Rescue SoftAP", g_cfg.wifiSsid.c_str());
      startRescueAP();
      Serial.printf("[WIFI] Could not connect to '%s' yet. Configure via AP '%s' at http://%s/\n",
                    g_cfg.wifiSsid.c_str(), ("T-Call-Relay-" + g_cfg.nodeId).c_str(),
                    WiFi.softAPIP().toString().c_str());
    }
  } else {
    g_wifiStaConnectedMs = 0;
    g_wifiStaDisconnectedMs = millis();
    startRescueAP();
    Serial.printf("[WIFI] No Wi-Fi SSID configured. Connect to AP 'T-Call-Relay-%s' and open http://192.168.4.1/\n",
                  g_cfg.nodeId.c_str());
  }
}

// ============================================================================
// Arduino Setup & Main Loop
// ============================================================================
void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("\n=============================================================");
  Serial.println("  T-Call Relay (ESP32 + SIM800 | WSS + HTTPS + OTA + NTP)    ");
  Serial.println("=============================================================");

  initHardwareWatchdog();
  initRtcOfflineBackoff();
  loadRuntimeConfig();
  initOtaRollbackState();
  Serial.printf("[SEC] Rescue SoftAP SSID='T-Call-Relay-%s' WPA2 Pass='%s' | TLS=%s | WebAuth=%s | SignedOTA=%s | FwSeq=%lu\n",
                g_cfg.nodeId.c_str(), g_cfg.apPass.c_str(),
                g_cfg.tlsInsecure ? "INSECURE" : "STRICT",
                g_cfg.webPass.length() > 0 ? "ENABLED" : "FIRST_RUN_LOCK",
                SIGNED_OTA_ENABLED ? "ENFORCED" : "OPTIONAL",
                (unsigned long)getRunningFirmwareSeq());
  logEvent("BOOT", "Node '%s' booted (FW %s seq=%lu, reason: %s, offline_reboots=%lu, CA bundle: %u B)",
           g_cfg.nodeId.c_str(), FIRMWARE_VERSION, (unsigned long)getRunningFirmwareSeq(), g_bootResetReason.c_str(),
           (unsigned long)s_rtcOfflineReboots, (unsigned)getActiveCaBundleLen());
  initPMU();
  // Allow slow-ramping 5V USB adapters to stabilize before SIM800 power-on surge
  for (int i = 0; i < 10; i++) {
    feedWatchdog();
    delay(100);
  }
  initSim800Modem();
  initWiFiAndPortal();
  // M8 & P3: Seed outbound SMS concatenation reference & per-boot log ID randomly after Wi-Fi radio is up
  g_multipartRef = (uint8_t)(esp_random() & 0xFF);
  g_bootId = esp_random();
  if (g_bootId == 0) g_bootId = 1;
  setupWebServer();
  g_bootHttpReadyMs = millis();
  g_lastServerContactMs = millis();
  logEvent("MODEM", "SIM800 ready=%d, CPIN=%s, CREG=%s, Carrier=%s, CSQ=%d, VBAT=%dmV | PMU=%s %s (%d%%)",
           g_state.modemReady ? 1 : 0, g_state.cpinStatus.c_str(),
           g_state.cregRaw.c_str(), g_state.carrier.c_str(), g_state.csq,
           g_state.simVbatMv, g_state.pmuType.c_str(), g_state.powerSource.c_str(), g_state.batteryPct);
  sendHeartbeatTelemetry();
}

static void serviceQueuedUrcs() {
  drainSerialUrcs();
  bool ringSeen = false;
  String clipCaller = "";

  while (g_urcCount > 0) {
    String line = g_urcQueue[g_urcHead];
    g_urcHead = (g_urcHead + 1) % URC_QUEUE_SIZE;
    g_urcCount--;

    if (line.startsWith("+CLIP:")) {
      int q1 = line.indexOf('"');
      int q2 = (q1 >= 0) ? line.indexOf('"', q1 + 1) : -1;
      clipCaller = (q1 >= 0 && q2 > q1) ? line.substring(q1 + 1, q2) : "Unknown";
      clipCaller.trim();
      ringSeen = true;
    } else if (line == "RING") {
      ringSeen = true;
    } else if (line.startsWith("+CMTI:") || line.startsWith("+CMT:")) {
      g_newSmsUrcPending = true;
    } else if (line == "RDY") {
      // N4: Only treat RDY as an unsolicited restart if no modem init finished in the last 20s
      if (millis() - g_lastModemInitDoneMs > 20000UL) {
        logEvent("SIM800", "Unsolicited modem restart URC: 'RDY' -> scheduling re-init");
        g_modemRestartPending = true;
      }
    } else if (line == "Call Ready" || line == "SMS Ready") {
      // N4: Normal post-boot/post-SIM-unlock notifications — only re-apply SMS profile, no full re-init
      g_simSmsConfigured = false;
    } else if (line.startsWith("UNDER-VOLTAGE") || line.startsWith("OVER-VOLTAGE") ||
               line.startsWith("NORMAL POWER DOWN")) {
      // N11 & R7: Never suppress POWER DOWN URCs; rate-limit warnings per kind (UNDER/OVER/OTHER)
      unsigned long nowUrc = millis();
      const bool powerDown = (line.indexOf("POWER DOWN") >= 0);
      const int kind = line.startsWith("UNDER") ? 0 : (line.startsWith("OVER") ? 1 : 2);
      g_lastPowerUrcLine = line;
      if (powerDown || g_lastPowerUrcByKindMs[kind] == 0 ||
          (nowUrc - g_lastPowerUrcByKindMs[kind] >= 60000UL)) {
        String detail = line;
        if (g_suppressedPowerUrcsByKind[kind] > 0) {
          detail += " (+" + String(g_suppressedPowerUrcsByKind[kind]) + " suppressed in last 60s)";
        }
        logEvent("PWR", "SIM800 voltage/power URC: %s", detail.c_str());
        g_lastWatchdogEvent = "SIM800 URC: " + line;
        reportModemEventToServer("sim800_power_urc", detail);
        g_lastPowerUrcByKindMs[kind] = nowUrc;
        g_suppressedPowerUrcsByKind[kind] = 0;
        g_lastPowerUrcByKindLine[kind] = "";
      } else {
        g_suppressedPowerUrcsByKind[kind]++;
        g_lastPowerUrcByKindLine[kind] = line;
      }
    } else if (line.startsWith("+CPIN:")) {
      String st = line.substring(6);
      st.trim();
      logEvent("SIM", "Unsolicited +CPIN URC: %s", st.c_str());
      if (st != g_state.cpinStatus) {
        g_state.cpinStatus = st;
        g_cpinChangedAlert = true;
        if (st.indexOf("SIM PIN") >= 0) {
          g_pinTriedThisEpisode = false;
        }
      }
    }
  }

  if (ringSeen) {
    if (clipCaller.isEmpty()) {
      unsigned long waitClip = millis();
      while (millis() - waitClip < 600UL) {
        feedWatchdog();
        drainSerialUrcs();
        for (int i = 0; i < g_urcCount; i++) {
          int idx = (g_urcHead + i) % URC_QUEUE_SIZE;
          if (g_urcQueue[idx].startsWith("+CLIP:")) {
            int q1 = g_urcQueue[idx].indexOf('"');
            int q2 = (q1 >= 0) ? g_urcQueue[idx].indexOf('"', q1 + 1) : -1;
            clipCaller = (q1 >= 0 && q2 > q1) ? g_urcQueue[idx].substring(q1 + 1, q2) : "Unknown";
            clipCaller.trim();
            g_urcQueue[idx] = "";
            break;
          }
        }
        if (clipCaller.length() > 0) break;
        delay(10);
      }
    }
    if (clipCaller.isEmpty()) clipCaller = "Unknown";
    std::string maskedCaller = pdu_core::maskPhoneForLog(std::string(clipCaller.c_str(), clipCaller.length()));
    logEvent("CALL", "Incoming RING/+CLIP from '%s' -> hanging up (ATH)", maskedCaller.c_str());
    sendAT("ATH", 1500);
    reportIncomingCallToServer(clipCaller);
  }
}

// R7: Flush suppressed power URC summaries once their 60s rate-limit window expires
static void flushPendingPowerUrcSummaries(unsigned long now) {
  for (int kind = 0; kind < 3; kind++) {
    if (g_suppressedPowerUrcsByKind[kind] > 0 &&
        g_lastPowerUrcByKindMs[kind] != 0 &&
        (now - g_lastPowerUrcByKindMs[kind] >= 60000UL)) {
      String detail = g_lastPowerUrcByKindLine[kind].length()
                          ? g_lastPowerUrcByKindLine[kind]
                          : String("SIM800 power warning");
      detail += " (" + String(g_suppressedPowerUrcsByKind[kind]) + " suppressed in last 60s)";
      logEvent("PWR", "SIM800 voltage/power URC summary: %s", detail.c_str());
      reportModemEventToServer("sim800_power_urc", detail);
      g_lastPowerUrcByKindMs[kind] = now;
      g_suppressedPowerUrcsByKind[kind] = 0;
      g_lastPowerUrcByKindLine[kind] = "";
    }
  }
}

void loop() {
  unsigned long loopStart = millis();
  // 1. Feed Layer 1 ESP32 Hardware Task Watchdog
  feedWatchdog();

  // 2. Serve On-Device Web UI, Captive DNS & ArduinoOTA
  if (g_apActive) {
    g_dnsServer.processNextRequest();
  }
  g_webServer.handleClient();
  if (WiFi.status() == WL_CONNECTED && g_arduinoOtaActive) {
    ArduinoOTA.handle();
  }

  if (g_otaInProgress) {
    delay(5);
    return;
  }

  unsigned long now = millis();
  if (g_firstLoopMs == 0) {
    g_firstLoopMs = now;
    if (g_modemRollbackClockStartMs == 0) {
      g_modemRollbackClockStartMs = now;
    }
  }
  serviceLocateBlink(now);
  serviceModemCooldown(now);

  if (g_pendingWifiReconnect && (long)(now - g_pendingWifiReconnectAt) >= 0) {
    g_pendingWifiReconnect = false;
    g_wifiRetryCount = 0;
    g_wsBackoffMs = WS_RECONNECT_INTERVAL_MS;
    if (g_cfg.wifiSsid.length() > 0) {
      logEvent("WIFI", "Applying updated Wi-Fi configuration for '%s'...", g_cfg.wifiSsid.c_str());
      WiFi.disconnect(false, false);
      delay(50);
      applyWifiStationConfig();
      WiFi.begin(g_cfg.wifiSsid.c_str(), g_cfg.wifiPass.c_str());
      applyCustomDnsServers();
    }
  }

  // 3. Layer 4 Wi-Fi STA non-blocking reconnect + NTP sync
  if (g_sntpSyncEvent) {
    g_sntpSyncEvent = false;
    if (isSystemTimeValid()) {
      g_ntpSynced = true;
      g_lastNtpSyncMs = now;
      if (g_bootNtpSyncMs == 0) g_bootNtpSyncMs = now;
      time_t tNow = time(nullptr);
      struct tm tmLocal;
      localtime_r(&tNow, &tmLocal);
      char buf[40];
      strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S %Z", &tmLocal);
      logEvent("NTP", "Time synchronized (async SNTP): %s", buf);
    }
  }
  if (WiFi.status() != WL_CONNECTED) {
    if (g_wsConnected) {
      wsStopClient();
    }
    g_wifiStaConnectedMs = 0;
    g_gotGlobalIpv6Logged = false;
    if (g_wifiStaDisconnectedMs == 0) {
      g_wifiStaDisconnectedMs = now;
      g_wifiRetryCount = 0;
    }

    const bool apClientsActive = (g_apActive && WiFi.softAPgetStationNum() > 0);
    // Layer 4 Wi-Fi Offline Watchdog (N3): RTC-backed exponential backoff (5, 15, 30, 60m)
    uint32_t wifiRebootDelay = offlineRebootDelayMs(WIFI_OFFLINE_REBOOT_MS);
    if (g_cfg.wifiSsid.length() > 0 && !apClientsActive &&
        (now - g_wifiStaDisconnectedMs >= wifiRebootDelay)) {
      s_rtcOfflineReboots++;
      logEvent("WDT", "Wi-Fi STA offline >%lum (0 AP clients, backoff #%lu) -> rebooting ESP32",
               (unsigned long)(wifiRebootDelay / 60000UL), (unsigned long)s_rtcOfflineReboots);
      Serial.printf("[WDT-WIFI] STA offline >%lum -> rebooting (offline_reboots=%lu)...\n",
                    (unsigned long)(wifiRebootDelay / 60000UL), (unsigned long)s_rtcOfflineReboots);
      delay(150);
      ESP.restart();
    }

    const bool apScanPaused = (g_apPausedUntilMs != 0 && (long)(now - g_apPausedUntilMs) < 0);
    if (!g_apActive && !apScanPaused &&
        (g_cfg.wifiSsid.isEmpty() || (now - g_wifiStaDisconnectedMs >= RESCUE_AP_RESTORE_MS))) {
      g_apPausedUntilMs = 0;
      startRescueAP();
    }

    if (g_cfg.wifiSsid.length() > 0 && (now - g_lastWifiRetryMs >= WIFI_RETRY_INTERVAL_MS)) {
      g_lastWifiRetryMs = now;
      g_wifiRetryCount++;
      // Every 3rd retry, briefly drop Rescue SoftAP (if idle) so STA can scan all channels freely
      if ((g_wifiRetryCount % 3 == 0) && g_apActive && !apClientsActive) {
        stopRescueAP("Paused for full-channel STA scan");
        WiFi.mode(WIFI_STA);
        WiFi.setSleep(false);
        g_apPausedUntilMs = now + WIFI_AP_PAUSE_SCAN_MS;
      }
      Serial.printf("[WIFI] Full STA reconnect attempt #%lu to '%s'...\n",
                    (unsigned long)g_wifiRetryCount, g_cfg.wifiSsid.c_str());
      WiFi.disconnect(false, false);
      delay(50);
      applyWifiStationConfig();
      WiFi.begin(g_cfg.wifiSsid.c_str(), g_cfg.wifiPass.c_str());
    }
  } else {
    g_wifiStaDisconnectedMs = 0;
    g_wifiRetryCount = 0;
    g_apPausedUntilMs = 0;
    if (g_wifiStaConnectedMs == 0) {
      g_wifiStaConnectedMs = now;
      g_wsBackoffMs = WS_RECONNECT_INTERVAL_MS;
      g_lastWsAttemptMs = now - g_wsBackoffMs - 1;
      applyCustomDnsServers();
      initArduinoOTA();
    }
    if (g_cfg.enableIpv6 && !g_gotGlobalIpv6Logged && hasGlobalIpv6()) {
      g_gotGlobalIpv6Logged = true;
      String v6 = getGlobalIpv6Str();
      logEvent("WIFI", "Acquired global IPv6 (SLAAC): %s", v6.c_str());
      if (!g_wsConnected) {
        g_wsBackoffMs = WS_RECONNECT_INTERVAL_MS;
        g_lastWsAttemptMs = now - g_wsBackoffMs - 1;
      }
    }
    if (g_apActive && (now - g_wifiStaConnectedMs >= RESCUE_AP_IDLE_OFF_MS)) {
      if (WiFi.softAPgetStationNum() == 0) {
        stopRescueAP();
      }
    }
    if (!g_sntpConfigured || (!g_ntpSynced && (now - g_lastNtpSyncMs > 60000UL)) || (now - g_lastNtpSyncMs > NTP_RESYNC_INTERVAL_MS)) {
      configureNtpTime(false);
    }
  }

  // U8, V3, W1 & AA3: Confirm PENDING_VERIFY OTA only after >=60s of loop() execution (not boot time).
  // Use the pre-OTA NVS capability snapshot (when present) so updates that lose Wi-Fi config or break
  // a previously working modem/SIM cannot be confirmed via bench/no-SIM exceptions and auto-rollback instead.
  // Modem rollback timing uses g_modemRollbackClockStartMs (restarted on cooldown resume) so pausing the
  // modem never triggers an immediate rollback on the resume pass.
  if (g_otaPendingVerify) {
    const unsigned long rollbackNow = millis();
    const unsigned long loopElapsedMs = pdu_core::elapsedMsSafe((uint32_t)rollbackNow, (uint32_t)g_firstLoopMs);
    const unsigned long modemElapsedMs = pdu_core::elapsedMsSafe((uint32_t)rollbackNow, (uint32_t)g_modemRollbackClockStartMs);
    const bool apClientsActiveNow = (g_apActive && WiFi.softAPgetStationNum() > 0);
    const bool webUiActiveNow = (g_lastWebUiRequestMs != 0 && (rollbackNow - g_lastWebUiRequestMs < 300000UL));
    if (loopElapsedMs >= 60000UL) {
      if (g_cfg.wifiSsid.isEmpty()) {
        if (!g_preOtaRecordPresent || !g_preOtaHadWifi) {
          confirmRunningOtaValid("unconfigured_ap_stable_60s");
        } else if (loopElapsedMs >= 180000UL && !apClientsActiveNow && !webUiActiveNow && !g_otaInProgress &&
                   !g_autoRollbackAttempted && g_otaRollbackPossible) {
          g_autoRollbackAttempted = true;
          logEvent("OTA", "Wi-Fi SSID missing 3m after OTA (previous firmware had Wi-Fi configured) -> rolling back!");
          delay(200);
          esp_err_t rbErr = esp_ota_mark_app_invalid_rollback_and_reboot();
          logEvent("OTA", "ERROR: Automatic Wi-Fi-loss rollback failed (err=%d)", (int)rbErr);
        }
      } else if (g_serverConfirmedOnce && g_smsPollCompletedOnce) {
        confirmRunningOtaValid("loop_stable_server_and_sms_poll");
      } else if (g_serverConfirmedOnce && !g_modemCooldownActive && modemElapsedMs >= 60000UL &&
                 (!g_state.modemReady || g_state.cpinStatus != "READY") &&
                 (!g_preOtaRecordPresent || !g_preOtaHadModemSim)) {
        confirmRunningOtaValid("loop_stable_server_ok_no_sim");
      } else if (g_preOtaRecordPresent && g_preOtaHadModemSim && !g_cmglSucceededOnce &&
                 pdu_core::isOtaModemRollbackDue((uint32_t)rollbackNow, (uint32_t)g_modemRollbackClockStartMs,
                                                 g_modemCooldownActive, 240000UL) &&
                 !apClientsActiveNow && !webUiActiveNow && !g_otaInProgress &&
                 !g_autoRollbackAttempted && g_otaRollbackPossible) {
        g_autoRollbackAttempted = true;
        logEvent("OTA", "Modem/SIM did not complete AT+CMGL=4 OK within 4m after OTA (previous firmware had CMGL OK) -> rolling back!");
        delay(200);
        esp_err_t rbErr = esp_ota_mark_app_invalid_rollback_and_reboot();
        logEvent("OTA", "ERROR: Automatic modem-regression rollback failed (err=%d)", (int)rbErr);
      }
    }
  }

  // 4. Maintain WebSocket (ws:// or wss://) connection with exponential backoff + jitter
  if (WiFi.status() == WL_CONNECTED) {
    if (!g_wsConnected && (now - g_lastWsAttemptMs > g_wsBackoffMs)) {
      g_lastWsAttemptMs = now;
      if (wsConnect()) {
        g_wsBackoffMs = WS_RECONNECT_INTERVAL_MS;
        s_rtcOfflineReboots = 0;
        clearSmsRejectState(); // R1: Re-enable any quarantined SMS slots after fresh WS reconnect
        sendHeartbeatTelemetry();
        g_serverConfirmedOnce = true;
      } else {
        uint32_t nextBackoff = (g_wsBackoffMs >= 30000UL) ? WS_BACKOFF_MAX_MS : (g_wsBackoffMs * 2UL);
        if (nextBackoff > WS_BACKOFF_MAX_MS) nextBackoff = WS_BACKOFF_MAX_MS;
        g_wsBackoffMs = nextBackoff + (esp_random() % 1000UL);
      }
    }
    wsPollIncoming();
    replayDeferredServerCommands();

    // Layer 4 Server Offline Watchdog (N3 + 2m soft Wi-Fi refresh before reboot):
    // Renew DHCPv4 + IPv6 SLAAC via soft STA re-association after 2m offline (handles ISP prefix rotation
    // without a power-spiking ESP.restart); escalate to RTC-backed reboot if still unreachable.
    const bool apClientsActive = (g_apActive && WiFi.softAPgetStationNum() > 0);
    const bool webUiRecentlyActive = (g_lastWebUiRequestMs != 0 && (now - g_lastWebUiRequestMs < 300000UL));
    const uint32_t serverSilentMs =
        pdu_core::elapsedMsSafe((uint32_t)millis(), (uint32_t)g_lastServerContactMs);
    if (!g_wsConnected && !g_cfg.serverWsUrl.isEmpty() && !g_cfg.wifiSsid.isEmpty() &&
        !apClientsActive && !webUiRecentlyActive &&
        (serverSilentMs >= 120000UL) &&
        (g_lastSoftWifiRefreshMs == 0 || (now - g_lastSoftWifiRefreshMs >= 120000UL))) {
      g_lastSoftWifiRefreshMs = now;
      g_ipv6CooldownUntilMs = now + 600000UL;
      logEvent("WIFI", "Server unreachable >2m while STA connected -> refreshing Wi-Fi STA (DHCP/IPv6 renew)");
      WiFi.disconnect(false, false);
      delay(50);
      applyWifiStationConfig();
      WiFi.begin(g_cfg.wifiSsid.c_str(), g_cfg.wifiPass.c_str());
    }
    uint32_t srvRebootDelay = offlineRebootDelayMs(SERVER_OFFLINE_REBOOT_MS);
    if (!g_wsConnected && !g_cfg.serverWsUrl.isEmpty() && !apClientsActive && !webUiRecentlyActive &&
        (serverSilentMs >= srvRebootDelay)) {
      s_rtcOfflineReboots++;
      logEvent("WDT", "No server WS/HTTP contact >%lum (backoff #%lu) -> rebooting ESP32",
               (unsigned long)(srvRebootDelay / 60000UL), (unsigned long)s_rtcOfflineReboots);
      Serial.printf("[WDT-NET] Server unreachable >%lum -> rebooting (offline_reboots=%lu)...\n",
                    (unsigned long)(srvRebootDelay / 60000UL), (unsigned long)s_rtcOfflineReboots);
      delay(150);
      ESP.restart();
    }
  }

  // 5. Process queued SIM800 Unsolicited Result Codes (M1: RING/+CLIP, +CMTI, RDY, UNDER-VOLTAGE, +CPIN)
  serviceQueuedUrcs();
  flushPendingPowerUrcSummaries(now);
  if (g_modemRestartPending) {
    g_modemRestartPending = false;
    if (!g_modemCooldownActive) {
      g_pinTriedThisEpisode = false;
      initSim800Modem();
      sendHeartbeatTelemetry();
    }
  }
  if (g_cpinChangedAlert) {
    g_cpinChangedAlert = false;
    reportModemEventToServer("cpin_changed", g_state.cpinStatus);
    sendHeartbeatTelemetry();
  }
  if (g_newSmsUrcPending) {
    g_newSmsUrcPending = false;
    Serial.println("[SIM800] +CMTI new SMS notification -> polling SIM storage");
    pollSimSmsMessages();
    replayDeferredServerCommands();
  }

  // 6. Periodic SIM SMS storage poll (M6: backs off during server outage)
  if (now - g_lastSmsPollMs > g_smsPollBackoffMs) {
    g_lastSmsPollMs = now;
    pollSimSmsMessages();
    replayDeferredServerCommands();
  }

  // 6b. Fast PMU/ADC power & battery state poll (2s) -> instant UPS failover / USB restore telemetry
  if (!g_state.pmuI2cOk && (now - g_lastPmuReprobeMs >= 120000UL)) {
    g_lastPmuReprobeMs = now;
    Wire.end();
    recoverI2CBus();
    Wire.begin(I2C_SDA, I2C_SCL);
    Wire.setClock(100000);
    Wire.setTimeOut(15);
    if (probeAndInitI2cPmu(1)) {
      g_lastHeartbeatMs = now;
      sendHeartbeatTelemetry(false);
    }
  }
  if ((g_state.pmuI2cOk || g_state.adcBatValid) && (now - g_lastPmuPollMs > PMU_POLL_INTERVAL_MS)) {
    g_lastPmuPollMs = now;
    if (readPMUBattery(true)) {
      g_lastHeartbeatMs = now;
      sendHeartbeatTelemetry();
    }
  }

  // 7. Periodic Telemetry Heartbeat (P2: fast AT every 15s, slow AT every 2m) + Watchdog Supervisor
  if (now - g_lastHeartbeatMs > HEARTBEAT_INTERVAL_MS) {
    g_lastHeartbeatMs = now;
    sendHeartbeatTelemetry(false);
    runModemWatchdogSupervisor();
    if (!g_locateActive) {
      digitalWrite(LED_GPIO, !digitalRead(LED_GPIO));
    }
  }

  uint32_t loopDur = (uint32_t)(millis() - loopStart);
  g_lastLoopMs = loopDur;
  if (loopDur > g_loopMaxMs) g_loopMaxMs = loopDur;

  delay(10);
}
