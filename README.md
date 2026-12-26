# RaspSMS ESP32 Firmware (`rasp-sms-esp32`)

[![Firmware Build](https://img.shields.io/github/actions/workflow/status/antonatosn/rasp-sms-esp32/ci.yml?branch=main&label=firmware%20build&logo=githubactions&logoColor=white)](https://github.com/antonatosn/rasp-sms-esp32/actions/workflows/ci.yml)
[![Release Build](https://img.shields.io/github/actions/workflow/status/antonatosn/rasp-sms-esp32/release.yml?label=release%20build&logo=githubactions&logoColor=white)](https://github.com/antonatosn/rasp-sms-esp32/actions/workflows/release.yml)
[![ESP32](https://img.shields.io/badge/ESP32-LILYGO_T--Call_v1.3%2Fv1.4-E7352C?logo=espressif&logoColor=white)](https://github.com/antonatosn/rasp-sms-esp32)
[![SLSA Attested](https://img.shields.io/badge/SLSA-attested%20builds-brightgreen?logo=github&logoColor=white)](https://github.com/antonatosn/rasp-sms-esp32/attestations)

[![CodeQL](https://img.shields.io/github/actions/workflow/status/antonatosn/rasp-sms-esp32/codeql.yml?branch=main&label=CodeQL&logo=github&logoColor=white)](https://github.com/antonatosn/rasp-sms-esp32/actions/workflows/codeql.yml)
[![Security Scan](https://img.shields.io/github/actions/workflow/status/antonatosn/rasp-sms-esp32/security.yml?branch=main&label=security%20scan&logo=githubactions&logoColor=white)](https://github.com/antonatosn/rasp-sms-esp32/actions/workflows/security.yml)
[![OpenSSF Scorecard](https://api.scorecard.dev/projects/github.com/antonatosn/rasp-sms-esp32/badge)](https://scorecard.dev/viewer/?uri=github.com/antonatosn/rasp-sms-esp32)
[![OpenSSF Best Practices](https://www.bestpractices.dev/projects/18172/badge)](https://www.bestpractices.dev/projects/18172)

[![Latest Release](https://img.shields.io/github/v/release/antonatosn/rasp-sms-esp32?sort=semver&logo=github)](https://github.com/antonatosn/rasp-sms-esp32/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/antonatosn/rasp-sms-esp32/total?logo=github)](https://github.com/antonatosn/rasp-sms-esp32/releases)
[![Stars](https://img.shields.io/github/stars/antonatosn/rasp-sms-esp32?logo=github)](https://github.com/antonatosn/rasp-sms-esp32/stargazers)
[![Issues](https://img.shields.io/github/issues/antonatosn/rasp-sms-esp32?logo=github)](https://github.com/antonatosn/rasp-sms-esp32/issues)
[![Last Commit](https://img.shields.io/github/last-commit/antonatosn/rasp-sms-esp32?logo=github)](https://github.com/antonatosn/rasp-sms-esp32/commits/main)
[![License: MIT](https://img.shields.io/github/license/antonatosn/rasp-sms-esp32)](LICENSE)

Self-healing Arduino/ESP32 firmware for **LILYGO TTGO T-Call v1.3 (`IP5306`)** and **v1.4 (`AXP192`)** boards (4MB Flash + SIM800L/C). Connects a remote Nano-SIM to [`rasp-sms-backend`](https://github.com/antonatosn/rasp-sms-backend) over **WebSocket (`ws://` / `wss://`)** with **HTTP/HTTPS** fallback and an always-available Wi-Fi Rescue Portal.

---

## Architecture

```mermaid
flowchart LR
    subgraph Board["LILYGO TTGO T-Call ESP32"]
        SIM["SIM800L/C Modem (Nano-SIM)"]
        MCU["ESP32 Firmware (4-Layer Watchdog + NVS + OTA)"]
        AP["On-Device Web Portal & Rescue SoftAP (Port 80)"]
        SIM <-->|"UART AT / PDU"| MCU
        MCU <--> AP
    end

    Server["RaspSMS Backend (/api/esp32/ws & /api/esp32/*)"]
    MCU <-->|"Outbound WSS / HTTPS over Wi-Fi"| Server
```

---

## Key Features

### 1. On-Device Web Portal & Wi-Fi Rescue AP (`Port 80`)
- **Zero-Hardcoding Setup**: All settings (`WIFI_SSID`, `WIFI_PASSWORD`, `SERVER_WS_URL`, `SERVER_HTTP_BASE`, `TCALL_NODE_ID`, `TCALL_API_KEY`, `SIM_PIN`, `NTP`, `Board Revision`) are stored in **ESP32 NVS Flash (`Preferences`)** with atomic validation (`node_id` 1–19 chars from `[A-Za-z0-9_-]`, IPv4/URL checks, NVS blob custom CA up to 8 KB).
- **WPA2 Rescue SoftAP (`T-Call-Relay-<node_id>`)**: Starts automatically whenever Wi-Fi STA is unconfigured or offline >3 min (surviving normal 80–120s router reboots in pure STA mode; disables automatically after 60s of stable STA with 0 AP clients, and briefly pauses every 3rd offline reconnect attempt for full-channel STA scans). Protected with a random per-device 12-char WPA2-PSK key generated using ESP32 hardware TRNG — printed on the serial console at boot and visible in the authenticated Web UI / server `get_config`.
- **First-Run Web UI Security Lock**: Until a Web UI admin password (`admin`, min 8 characters) is configured, `/api/config` (except setting the initial password), `/api/logs`, `/api/diag`, `/api/ca`, `/api/wifi_scan`, and OTA endpoints return `403`, `/api/status` exposes only minimal setup fields, and Host/Origin checks guard against CSRF & DNS rebinding.
- **Wi-Fi Network Scanner**: Scan nearby 2.4 GHz access points directly from the on-device Web UI.

### 2. Interactive SIM800 & Hardware Diagnostic Console
- **Live Telemetry**: SIM800 UART state, `AT+CPIN?`, `IMSI`, `ICCID`, `IMEI`, Carrier (`AT+COPS?`), Cellular Registration (`AT+CREG?`), RF Signal (`CSQ` & `dBm`), SIM SMS slots (`used / total`), PMU chip (`AXP192` / `IP5306`), Battery `mV` & `%`, NTP/Cellular time, stack high-water mark, quarantined SMS count, and Watchdog counters.
- **One-Click Full SIM Diagnostic Suite**: 11-step automated hardware and cellular verification report (`UART`, `ATI`, `VBAT Brownout Check`, `CPIN`, `IMSI/ICCID/IMEI`, `RF Antenna CSQ Check`, `CREG`, `COPS`, `SMSC`, `CPMS`, `CCLK`).
- **Interactive Tools**: Raw `AT` commands, `USSD` codes (`*100#`), direct test SMS, `PWKEY` pulse, GPIO hard-reset SIM800, or reboot ESP32.

### 3. 4-Layer Watchdog & Self-Healing System
1. **ESP32 Hardware Task Watchdog (`esp_task_wdt`, 30s)** — automatic MCU reboot if TCP/TLS or parser stalls; all TLS connect/handshake/write timeouts are bounded well under 30s.
2. **SIM800 UART Liveness Watchdog** — wakes via `MODEM_PWKEY` (`GPIO 4`) at 3 timeouts, battery-safe 3.0s `MODEM_RST` + `MODEM_POWER_ON` power-cycle at 5 timeouts, and full ESP32 restart after 3 failed hard resets.
3. **SIM & Cellular Registration Watchdog** — safely unlocks `SIM PIN` via `AT+SPIC` guard (never risks PUK lockout) and recovers unregistered cellular stacks with doubling backoff (3 → 6 → 12 → … → 60 min; capped at 12 min while the network reports `CREG=*,3` Registration Denied). Note: modem boot, cooldown resume, and cellular watchdog recovery reset any manual `AT+COPS` selection back to automatic (`AT+COPS=0`), so manual operator selections sent via raw `AT` commands last only until the next reboot or watchdog recovery.
4. **Wi-Fi & Server WebSocket Watchdog** — detects silent/half-open `ws://`/`wss://` sockets (>65s), reconnects with exponential backoff, preserves custom DNS across DHCP renewals, and triggers clean RTC-backed backoff reboots during prolonged Wi-Fi (5/15/30/60 min) or server (10/30/60/120 min) outages when no Rescue AP or LAN Web UI user is active (note: keeping a visible LAN Web UI tab open polls `/api/status` every 5s and intentionally postpones the server-offline reboot while you troubleshoot).

### 4. Secure Transport (`wss://` / `https://`), Triple OTA & NTP
- Strict TLS verification **enabled by default** (`TLS_INSECURE_SKIP_VERIFY 0`) using the built-in Root CA bundle + custom PEM CA blob in NVS (note: mbedTLS in core 3.3.10 verifies chain & hostname, not certificate dates).
- **Triple OTA (with ECDSA-P256 Signed OTA in official v2.9.3+ releases)**:
  - Direct `.bin` upload (`/api/ota/upload`, sends `X-OTA-Size` header required when Signed OTA `-DUPDATE_SIGN` is enabled).
  - HTTP/HTTPS URL pull (`/api/ota/pull` or server `ota_update` WS command) with streaming SHA-256 verification.
  - `ArduinoOTA` (`<hostname>.local:3232`) — **disabled by default until an OTA password is set**.
- Dual SNTP sync with HTTP `Date` header and SIM800 NITZ (`AT+CLTS=1` / `AT+CCLK?`) clock fallbacks.

### Upgrading from 2.7.x / 2.8.x / 2.9.x to 2.9.15
- **Update `rasp-sms-backend` first (`v1.2.6+`)** so server-side WS keepalive pings, `modem_cooldown` / `modem_resume`, `sms_undecodable`, `modem_event`, `sent_at`, `cmd_queued`, `sms_config_error`, `result_unknown`, `fw_seq` / `ota_pending_verify` / `signed_ota_enforced` telemetry (including rollback clearing on `<= 2.9.3`), two-phase `flush_sim` (`confirm[]`, `mismatched_indexes[]`, encrypted DB archiving + `/sim-archive` API), and stable `event_id` idempotency are supported.
- **Smart IP5306 PMU Modes (`v2.9.8+`, hardened in `v2.9.14`)**: On I²C `IP5306 (0x75)` boards, `pmu_mode` (Settings tab / `set_config`) defaults to `auto`, which detects floating empty battery connectors at boot — and preserves that detection across warm reboots and 30-minute re-probes (hardware-verified on T-Call v1.3 with `SIM800 CBC ~3972–4005 mV`) as well as modem hard resets and cooldown resumes via charger-on GPIO 35 verification, NVS `adc_seen`, and 3× I²C transfer retries — without starving deeply discharged real LiPos, and also supports `no_battery`, `ups_80` (software 80% resting-OCV charge cap at `4.02 V` with 10-min dwell, 30 s throttled resting-OCV checks, unplugged-while-charging re-probe, and `CHG_CTL0=4.14 V` full-stop / `CHG_CTL2=0 mV` boost with NVS-backed restore; note that boards without a GPIO 35 ADC divider charge near full because the IP5306 still charges at ~`4.20 V` CV), `ups_80_cold_reset` (80% cap + clean cold-reset on USB cut), and `ups_100`.
- **ECDSA-P256 Signed OTA, Anti-Downgrade & Automatic Rollback (`v2.9.3+` / `v2.9.15+`)**: Official GitHub Releases from `v2.9.3` onward are compiled with `-DUPDATE_SIGN`, embed the release public key (`rasp-sms-esp32_<tag>_ota_public_key.pem`), and sign `_ota.bin` (`"signed_ota": true`). Unsigned `2.9.x` boards accept signed `v2.9.15` over OTA seamlessly; once running `v2.9.15+`:
  - All subsequent HTTP pull, Web UI upload, and ArduinoOTA updates must be signed with the matching ECDSA-P256 key (USB flashing via `esptool` / Web Serial remains available for recovery).
  - HTTP pull and Web UI uploads also enforce anti-downgrade verification against the embedded `TCV1` descriptor at image offset `0x120` (remote `ota_update` never allows downgrades; authenticated LAN `/api/ota/pull` accepts `allow_downgrade: true` and `/api/ota/upload` accepts `X-OTA-Allow-Downgrade: 1` or `?allow_downgrade=1`). **Note:** `ArduinoOTA` (port 3232, disabled by default unless an OTA password is set) verifies ECDSA signatures, is deferred while `PENDING_VERIFY`, and skips the anti-downgrade check because the Arduino core streams directly to flash.
  - **Automatic bootloader rollback (`v2.9.5+`, hardened in `v2.9.6`)**: Newly flashed OTA images stay in `ESP_OTA_IMG_PENDING_VERIFY` (`ota_pending_verify: true`) until `loop()` has run cleanly for `>= 60 s` with confirmed server contact and a healthy SMS poll (`AT+CMGL=4` ending in `OK`), or explicit admin config/setup/confirm. Two narrow exceptions exist — `unconfigured_ap_stable_60s` (no Wi-Fi SSID configured) and `loop_stable_server_ok_no_sim` (server reachable, modem/SIM not `READY`) — and starting with upgrades **from `v2.9.6+`**, those exceptions apply only when the previous image's pre-OTA NVS record also lacked Wi-Fi or a ready modem/SIM; otherwise a lost Wi-Fi config (3 min) or broken modem/SIM (4 min) triggers automatic rollback.
  - Reboot buttons do not confirm a pending image (rebooting while pending rolls back). OTA updates are refused while pending unless a LAN admin passes `force: true` (`/api/ota/pull`) or `X-OTA-Force-Pending: 1` / `?force=1` (`/api/ota/upload`) — **warning:** `force` overwrites the rollback fallback partition, so use it only with USB access at hand.
  - The on-device Web UI displays a pending-verification banner with **Keep this firmware** and **Roll back** buttons; you can also invoke them via curl (replace `<ip>` and `<pass>`):
    ```bash
    curl -u admin:<pass> -H 'Content-Type: application/json' -d '{"action":"confirm_ota"}' http://<ip>/api/diag
    curl -u admin:<pass> -H 'Content-Type: application/json' -d '{"action":"rollback_ota"}' http://<ip>/api/diag
    ```
  - Always deploy the official SLSA-attested GitHub Release binaries to your OTA server rather than local builds.
- **Default Node IDs (`tcall-xxxxxx`) & NVS pinning**:
  - Freshly flashed boards with no prior NVS state derive a unique MAC-based ID (`tcall-<6hex>`) and persist it to NVS on first boot. Once stored in NVS, editing `TCALL_NODE_ID` in `config.h` and reflashing will not change the ID — use `set_config`, the Web UI, or erase flash.
  - Devices upgrading from `2.8.x` keep their existing ID automatically.
  - **If upgrading from `2.9.0` on a headless board whose settings were never saved to NVS**, `2.9.0` derived `tcall-xxxxxx` without saving it, so `2.9.1+` will fall back to `tcall-1` unless pinned first: send `set_config {"node_id":"<current_id>"}` before updating.
  - **Repairing boards that already moved from `2.9.0` to `2.9.1+` without pinning**: Find each affected board on the LAN (the local Web UI Overview tab displays its Wi-Fi MAC address and DHCP hostname), restore its original `node_id` in the local Web UI Settings tab (Save to NVS & apply), and verify in the backend logs/dashboard that each `node_id` has a single active WebSocket session with no duplicate-session takeover warnings.
  - If upgrading straight from `2.7.x` with `tcall-1` and settings were never saved to NVS, also send `set_config {"node_id":"tcall-1"}` before updating.
- **Replacing a large custom CA (>4 KB)**: Because ESP-IDF NVS writes a new blob before erasing the old one inside the 20 KB NVS partition, replacing an existing CA over ~4 KB requires clearing the current CA first from the local Web UI (`clear_custom_ca`), then saving the new one.
- **Note the Rescue AP WPA2 passphrase** (shown in the serial boot banner and in the authenticated Web UI / `get_config`) before relying on the Rescue AP — the AP is no longer open.
- **Set a Web UI admin password (min 8 chars)** if you did not have one; config, logs, diagnostics, and OTA remain locked (`403`) until set.
- **ArduinoOTA** stays disabled until an OTA password (min 8 chars) is configured.
- Existing devices retain their NVS `tls_insecure` setting on upgrade; freshly flashed devices default to strict TLS verification.
- See [CHANGELOG.md](CHANGELOG.md) for the complete server-facing JSON protocol changes per version.

---

## Prebuilt Firmware & Flashing

Download precompiled `.bin` binaries (`_ota.bin` for Web/OTA upgrades, `_merged.bin` for fresh USB flash) from **[GitHub Releases](https://github.com/antonatosn/rasp-sms-esp32/releases/latest)** and verify checksums & SLSA provenance:

```bash
sha256sum --ignore-missing -c SHA256SUMS.txt
gh attestation verify rasp-sms-esp32_v1.0.0_ota.bin -R antonatosn/rasp-sms-esp32
```

### Compile & Flash from Source (`arduino-cli`)

Prerequisites: `esp32:esp32` Arduino board core and `ArduinoJson` library. Optionally copy `lilygo_tcall_relay/config.example.h` to `lilygo_tcall_relay/config.h` (or paste the `config.h` generated by **System → ESP32 Nodes → Provision node** in the RaspSMS Web UI).

```powershell
# Compile (Windows PowerShell)
& "C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe" compile `
  --fqbn esp32:esp32:esp32:PartitionScheme=min_spiffs,FlashSize=4M `
  --output-dir "lilygo_tcall_relay\build" `
  "lilygo_tcall_relay"

# Flash to COM9
& "C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe" upload `
  -p COM9 `
  --fqbn esp32:esp32:esp32:PartitionScheme=min_spiffs,FlashSize=4M `
  --input-dir "lilygo_tcall_relay\build" `
  "lilygo_tcall_relay"
```

---

## Security

- Automated **CodeQL** (`actions`, `c-cpp`), **Dependency Review**, **OpenSSF Scorecard**, **Dependabot**, and **Secret Scanning** run continuously.
- Every firmware release publishes `SHA256SUMS.txt`, an SPDX SBOM, and signed **GitHub SLSA Build Provenance** attestations. See [SECURITY.md](SECURITY.md).
- See [CONTRIBUTING.md](CONTRIBUTING.md) for pull request guidelines, host C++17 unit/libFuzzer testing, and coding standards.

---

## RaspSMS Ecosystem

| Repository | Description |
|---|---|
| [`rasp-sms-backend`](https://github.com/antonatosn/rasp-sms-backend) | Central FastAPI + PostgreSQL server managing agents, modems, inbox/outbox, and APIs |
| [`rasp-sms-frontend`](https://github.com/antonatosn/rasp-sms-frontend) | Angular v22 zoneless signals Web Console SPA |
| [`rasp-sms-agent`](https://github.com/antonatosn/rasp-sms-agent) | Standalone Go 1.27 serial/AT/PDU modem agent for Raspberry Pi, Linux & Windows |
| **[`rasp-sms-esp32`](https://github.com/antonatosn/rasp-sms-esp32)** *(this repo)* | Firmware for LILYGO TTGO T-Call ESP32 + SIM800L/C remote Wi-Fi relay nodes |

---

## License

MIT — see [LICENSE](LICENSE).
