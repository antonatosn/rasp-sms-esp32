# Changelog & Server Protocol Changes

All notable firmware, security, and server-facing JSON protocol changes for `rasp-sms-esp32`.

## v2.9.15

### Server Offline Watchdog Underflow Fix, WebSocket Servicing During `AT+COPS` & `CREG=0,3` Backoff Cap (`AE1–AE3`)
- **Prevent False Server-Offline Reboots on Unsigned Timestamp Underflow (`AE1`)**:
  - In section 4 of `loop()`, replaced `now - g_lastServerContactMs` with `serverSilentMs = pdu_core::elapsedMsSafe((uint32_t)millis(), (uint32_t)g_lastServerContactMs)` for both the 2-minute soft Wi-Fi refresh and the server-offline reboot watchdog checks.
  - Previously, when `wsPollIncoming()` updated `g_lastServerContactMs` later in the same `loop()` pass (after `now` was sampled) and the WebSocket closed in that pass (e.g., after a long `AT+COPS` wait, a slow >45 s server command, or a rejected API key), `now - g_lastServerContactMs` underflowed to ~49.7 days and triggered an immediate false `"No server WS/HTTP contact >10m"` reboot.
- **Keep WebSocket Alive During 120 s `AT+COPS` Waits (`AE2`)**:
  - Added `g_serveWsDuringAt` to `sendAT()`, polling `wsPollIncoming()` once per second during `sendCopsWriteWaitFinal()` while `g_deferCommands = true`.
  - Server pings are answered continuously during `AT+COPS` waits so the WebSocket stays open, while incoming server commands are safely deferred into the existing command queue.
- **Cap Cellular Watchdog Backoff at 12 Minutes During `CREG=*,3` (`AE3`)**:
  - In `runModemWatchdogSupervisor()`, capped `g_cellResetBackoffMs` at `720000 ms` (12 minutes) whenever `g_state.cregRaw.endsWith(",3")` (Registration Denied), while preserving the existing 60-minute cap for other unregistered states.

## v2.9.14

### IP5306 80% Cap Resting-OCV Unification, Unplugged-While-Charging Probe, Reset-Bit Fallback & I²C Retries (`AB1–AB3`, `AC1`)
- **Retry Transient PMU I²C Transfers (`AC1`)**:
  - Updated `writeI2CReg()` and `readI2CRegSafe()` to make up to 3 attempts (restarting at `Wire.beginTransmission(addr)` with `delay(2)` between retries) and return `false` only after the 3rd failed attempt, preventing a single transient I²C error during the boot or 30-minute IP5306 probe from dropping the no-battery state until the next reboot (or losing register restores when leaving 80% modes).
  - Counts I²C transfer retries (`g_i2cRetryCount`) and terminal failures (`g_i2cFailCount`) and displays both in the Full SIM Diagnostic report (`I2C Scan` line).
- **Remove Premature 4,180 mV Under-Charge Cutoff (`AB1`)**:
  - Removed `Ip5306Cap80ChargeAction::StopNow` and the `>= 4180 mV` immediate under-charge cutoff in `pdu_core::ip5306Cap80ChargeAction()` and `readPMUBattery()`. Per the IP5306 V1.21 register reference, `CHG_CTL0` (`0x20`) sets the full-stop level (`4.14 V`) rather than a CV voltage ceiling — the chip still charges at `~4.20 V` CV with `CHG_CTL2` bits `1:0 = 00`, so `>= 4180 mV` occurs during normal charging and stopped high-resistance cells short of 80%.
  - All under-charge readings `>= 4020 mV` (after the 10-min dwell) or `>= 4120 mV` (during dwell) now go through the 30 s throttled 250 ms resting-OCV pause. Added an I²C read-back verification warning after writing `CHG_CTL0`/`CHG_CTL2` in `configureIP5306Ups()`, and corrected comments/docs referencing `4.14 V` as a voltage ceiling.
- **Detect Battery Unplugged While Charging in 80% Modes (`AB2`)**:
  - Inside the 250 ms resting-OCV check, if the paused rail drops below `3350 mV` (`pdu_core::isIp5306Cap80OcvDropUnplugged()`), `readPMUBattery()` now invokes `configureIP5306Ups(true)` so the full floating-connector probe transitions cleanly to `USB Mains (No Battery)` with the charger off instead of treating the collapse as a low battery and re-enabling the charger every 30 s.
- **Restore True IP5306 Power-On Reset Bits & Re-Capture Originals After Power Loss (`AB3`)**:
  - Updated `pdu_core::ip5306ApplyDefaultChgBits()` to restore the IP5306 V1.21 power-on reset lower 2 bits (`CHG_CTL0` `10` = `4.185 V` full-stop, `CHG_CTL2` `01` = `+14 mV` boost, preserving upper 6 bits) when leaving 80% mode from an unknown-originals (`orig_set = 2`) state.
  - While in `orig_set = 2`, if a subsequent full power loss resets the IP5306 to non-zero lower bits while still in an 80% mode, `configureIP5306Ups()` now captures and saves those true originals to NVS (`orig_set = 1`) before clearing them.

## v2.9.13

### IP5306 80%/No-Battery Persistence, Cooldown Rollback Timer & Release Check Fixes (`AA1–AA4` + Section 7)
- **IP5306 80% Cap Resting-OCV Cutoff (`AA1`)**:
  - Removed the immediate under-charge `>= 4120 mV` stop in `readPMUBattery()` (which could stop short of 80% on higher-resistance cells/leads during CV charging) and routed all `>= 4020 mV` (post-dwell) and `>= 4120 mV` (during dwell) charge checks through the 30 s throttled 250 ms resting-OCV pause (`pdu_core::ip5306Cap80ChargeAction`).
  - Kept an immediate under-charge safety stop only at `>= 4180 mV` (above the `4.14 V` hardware ceiling, acting only if an I²C ceiling write fails) and labeled the log line accurately as `(OCV)` vs `(charging ceiling)`.
- **Preserve No-Battery State Across Warm Reboots, Hard Resets & Cooldowns (`AA2`)**:
  - Persists GPIO 35 battery-divider presence (`adc_seen = 1`) once in NVS `tcall_pmu` (without erasing it when clearing `orig_*` keys) and verifies GPIO 35 with the IP5306 charger briefly ON whenever `adc_seen` is set or the charger was already OFF (`SYS_CTL0` bit 4 = 0).
  - Prevents battery-free boards whose floating rail decayed `< 2600 mV` from skipping the no-battery probe and turning the charger back ON after a warm reboot, modem hard reset, or cooldown resume.
- **Restart Post-OTA Modem Rollback Clock on Cooldown Resume (`AA3`)**:
  - Tracks `g_modemRollbackClockStartMs` separately from `g_firstLoopMs`, restarting the 4-minute `AT+CMGL=4 OK` modem rollback window whenever `resumeModemFromCooldown()` (or `hardResetSim800()` out of cooldown) powers SIM800 back up (`pdu_core::elapsedMsSafe` / `isOtaModemRollbackDue`), preventing an immediate rollback on the resume pass.
- **Guard Already-Lowered IP5306 Charge Registers on Upgrade (`AA4`)**:
  - When entering an 80% mode with no prior NVS record (or reading a `2.9.12` record that captured `00/00` lower bits), `pdu_core::isIp5306ChgRegsAlreadyLowered()` refuses to treat already-lowered `CHG_CTL0`/`CHG_CTL2` bits `1:0 == 00` as factory originals, logs a warning, and restores IP5306 datasheet default lower bits (`4.17 V` + `28 mV`, preserving upper 6 bits) when leaving 80% mode.
- **Section 7 Cleanups**:
  - `pulse_pwkey` (Server WS `diag` and LAN `/api/diag`) now delegates to `resumeModemFromCooldown()` when called during an active cooldown so `MODEM_POWER_ON` and `MODEM_RST` are raised cleanly, and removed the duplicate `ensureCopsAutoModeIfStuck()` call inside `resumeModemFromCooldown()`.
  - `scripts/gen_web_ui_gz.py --check` now prints `JS check skipped (node not found)` instead of `JS syntax OK` when Node.js is absent, and `.github/workflows/release.yml` passes `--require-js-check`.
  - Documented in `README.md` that boot, cooldown resume, and cellular watchdog recovery reset manual `AT+COPS` selections back to automatic (`AT+COPS=0`).

## v2.9.12

### Web UI JS Syntax Fix & CI Parse Gate (`Z1`), Full `AT+COPS` / `EF_AD` Fix (`Z2`), IP5306 80% NVS/OCV Fixes (`Z3`, `Z4`)
- **Web UI Script Restored & Permanent CI JS Syntax Gate (`Z1`)**:
  - Restored the missing closing brace (`}`) of `runNetDiag()` in `web_ui.h` (broken since `v2.9.9`) and regenerated `web_ui_gz.h` so the on-device Web UI and Rescue AP page execute cleanly again.
  - Updated `scripts/gen_web_ui_gz.py` and `.github/workflows/ci.yml` (`--check --require-js-check`) to extract every `<script>` block from `web_ui.h` and check both `web_ui.h` and `web-flasher/app.js` with `node --check`.
- **Complete `AT+COPS` & `EF_AD` Home-PLMN Hardening (`Z2`)**:
  - Replaced `isCopsModeStuckManual()` with `parseCopsMode()` / `isCopsModeNonAuto()` so **any** non-automatic mode (`1`, `2`, `3`, `4` — including `+COPS: 1,2,"<plmn>"`) is restored to `AT+COPS=0` + `AT+COPS=3,0` at boot (once SIM is `READY`), on cooldown resume, and in the cellular watchdog after the watchdog period.
  - Increased `AT+COPS=` write wait to 120 s (matching SIM800 V1.12 spec maximum) and ensured follow-up `AT+COPS=0` / `AT+COPS=3,0` commands are only sent after an explicit final result (`OK`/`ERROR`/`+CME ERROR`), preventing overlapping commands.
  - Reads SIM `EF_AD` (`AT+CRSM=176,28589,0,0,4`) via `pdu_core::parseSimMncLengthFromEfAd()` so `extractHomePlmn()` supports both 2-digit and 3-digit MNCs (and skips manual selection if the MNC length is unknown).
- **IP5306 80% Mode Register Persistence & OCV Poll Fixes (`Z3`, `Z4`, `Y8` verified)**:
  - **`Z3`**: Persists original `CHG_CTL0` / `CHG_CTL2` values and modification flag in NVS (`tcall_pmu`) so rebooting while in `ups_80` / `ups_80_cold_reset` no longer overwrites the saved originals with lowered 4.14 V values; logs read/written values.
  - **`Z4`**: Stops charging immediately at `>= 4120 mV` without running a 250 ms OCV pause on every 2 s poll, applies the 30 s throttle to resting-OCV checks, and preserves `g_ip5306ChargerDesired` during `configureIP5306Ups(false)` self-heal calls.
  - **`Y8` hardware verified**: Verified on live LILYGO T-Call v1.3 boards with no battery (`IP5306 Probe: on=4262mV off=2928mV R4=0xF2 -> NO BATTERY`, `CTL0=0x27`, `SIM800 CBC: 3972 mV`, full SMS/cellular operation).
- **OTA Status Accuracy (`X1` note)**:
  - Removed the misleading `g_otaRollbackPossible = false` override inside `confirmRunningOtaValid()` so `ota_rollback_possible` consistently reflects `esp_ota_check_rollback_is_possible()`.

## v2.9.11

### SIM800 Timed Cool-Down (`modem_cooldown` / `modem_resume`) & Sticky-COPS Fix
- **SIM800 Timed Cool-Down (`modem_cooldown` / `modem_resume`)**:
  - Added `modem_cooldown` (`duration_sec`, default `300 s`, clamped `30–1800 s`, `0` = resume immediately) and `modem_resume` across WebSocket commands, `diag` actions, LAN `/api/diag`, and the on-device Web UI (**Pause SIM800 (5m)** / **Resume SIM800** toggle button).
  - Cleanly powers SIM800 down (`AT+CPOWD=1`, falling back to `AT+CFUN=0`, then drops `MODEM_POWER_ON`/`MODEM_RST`), pauses all SIM800 watchdogs, AT telemetry, SMS polling, and `PENDING_VERIFY` modem rollback checks during the countdown, reports `modem_cooldown` and `modem_cooldown_remaining_sec` in telemetry, and automatically wakes + re-initializes SIM800 when the timer expires.
- **Sticky Manual-Mode `COPS` Fix (`CREG=0,3` / `CREG=0,0`)**:
  - Replaced sticky `AT+COPS=1,2,"<plmn>"` in the cellular `CREG=*,3` watchdog with `AT+COPS=4,2,"<plmn>"` (manual with automatic fallback) + `AT+COPS=3,0` so a failed Home-PLMN attempt can no longer persist manual mode (`+COPS: 1` / `+CREG: 0,0`) across reboots.
  - Added automatic detection (`pdu_core::isCopsModeStuckManual`) at modem boot and in the cellular watchdog to restore `AT+COPS=0` + `AT+COPS=3,0` whenever SIM800 is stuck in `+COPS: 1` (unregistered), `+COPS: 2` (deregistered), or `+CREG: *,0`.

## v2.9.10

### Release Pipeline Fix (`_flasher_manifest.json` `jq` variable)
- Fixed a `jq` variable name typo (`$app_sha` → `$app_sha256`) in `.github/workflows/release.yml` when generating `rasp-sms-esp32_<tag>_flasher_manifest.json`. Because `v2.9.9` failed in that packaging step and published no GitHub Release, `v2.9.10` is the published signed release containing all `v2.9.9` firmware changes below.

## v2.9.9 *(unreleased tag — superseded by v2.9.10)*

### IP5306 PMU Hardening, Rollback & Flasher Manifest Fixes (`Y1–Y7`, `X1/X3/X4`) + `CREG=0,3` Recovery
- **Web Flasher Manifest Generated in Release Pipeline (`Y1`)**:
  - `release.yml` now produces a verified `rasp-sms-esp32_<tag>_flasher_manifest.json` release asset (4 `parts[]` with offsets, sizes, SHA-256 checksums, `app_path`, `merged_path`, and `ota_public_key_sha256`) alongside the compact `_manifest.json` so Web Serial Upgrade / Clean Install deployments stay in sync automatically.
- **IP5306 Floating-Pin No-Battery Detection & 80% Cap Hardening (`Y2–Y6`)**:
  - **`Y2`**: `auto` / `ups_80*` battery probing now runs an idempotent 200 ms ON → 350 ms OFF check and classifies "no battery" **only** on the floating-connector collapse signature (`adcOn >= 4100 mV`, `adcOn - adcOff >= 600 mV`, `R4=0xF0`) — deeply discharged real LiPos (`< 3350 mV`) stay on charge. Added a 30-min periodic re-probe in no-battery state and exposed probe readings in the Full SIM Diagnostic report.
  - **`Y3` & `Y4`**: Re-reads `IP5306_REG_READ0` 25 ms after resuming charge (eliminating false `USB power LOST` events), verifies resting OCV via a 250 ms pause before pausing charge at `4020 mV`, and enforces a 10-min minimum dwell between state transitions (with immediate `>= 4120 mV` safety cutoff).
  - **`Y5` & `Y6`**: Clears `g_ip5306NoBatteryDetected` when leaving `no_battery` on non-ADC boards; leaves `CHG_CTL0` (`0x20`) and `CHG_CTL2` (`0x22`) untouched in `auto`/`ups_100` (saving and restoring the chip's original register values only when entering/leaving 80% modes).
- **HTTP Fallback No-Duplicate-POST (`Y7`)**:
  - `sendHttpJsonToIp()` returns `-3` on post-send response timeout (separate from connect `-1` / write `-2` failures), so `httpPostJson()` only falls back to the alternate address family when the request was not completely transmitted.
- **OTA Rollback Performance & Pre-OTA Snapshot Hardening (`X1`, `X3`, `X4` & Section 7)**:
  - Cached `esp_ota_check_rollback_is_possible()` once at boot (`X1`, eliminating repeated 1.45 MB flash re-hashing on every heartbeat/status poll).
  - Pre-OTA NVS snapshot now records `had_cmgl_ok` (`X3`, matching the new image's `AT+CMGL=4` check) and `target_seq` (`X4`, ignoring stale records if a different build booted).
  - Guarded failed automatic rollback against per-loop retries, checked AP clients on the modem rollback branch, rate-limited failed `AT+CMGL=4` log lines (60 s), called `recoverI2CBus()` in the 2-min PMU re-probe, hid `pmu_mode` in the Web UI on non-IP5306 boards, unchecked OTA override boxes after submit, and renamed the I²C low label to `bus-low (SDA/SCL held LOW)`.
- **Cellular `CREG=0,3` (Registration Denied) Home-PLMN Recovery**:
  - When SIM800 reports `CREG=*,3`, the cellular watchdog tries explicit Home-PLMN selection (`AT+COPS=1,2,"<imsi[:5]>"`, falling back to `AT+COPS=0`) before escalating to `AT+CFUN=1,1` / hard reset.

## v2.9.8

### Smart IP5306 PMU Modes: Auto No-Battery Detection, 80% Charge Cap & Cold-Reset Option
- **Configurable `pmu_mode` (NVS + Web UI + `set_config` / `get_config` / telemetry)**:
  - `auto` *(default)*: Probes IP5306 (`0x75`) at boot with a brief 350 ms `Charger Enable = 0` check on GPIO 35 ADC to distinguish a real LiPo cell from an empty JST pin floating at `~4.25 V`. When no battery is attached, leaves the charger disabled (`CTL0` bit 4 = `0`), clears `BoostAfterVin`, and accurately reports `USB Mains (No Battery)` (`battery_present: false`, `battery_mv: 0`, `battery_pct: 0`); automatically re-enables UPS/charging if a battery (`>= 3450 mV`) is hot-plugged later.
  - `no_battery`: Forces USB-mains-only operation (`Charger Enable = 0`, `BoostAfterVin = 0`, `USB Mains (No Battery)`).
  - `ups_80`: Keeps UPS failover (`BoostAfterVin = 1`), lowers IP5306 hardware CV ceiling to `4.14 V` / `0 mV` compensation (`CHG_CTL0=0x20`, `CHG_CTL2=0x22`), and pauses charging via `SYS_CTL0` bit 4 hysteresis (`>= 4020 mV` stop / `<= 3920 mV` resume, with a 25 ms/30 s USB-presence check while paused).
  - `ups_80_cold_reset`: Same 80% charge cap plus `BoostAfterVin = 0` (`SYS_CTL1` bit 2 = `0`) so a smart-plug USB power cut drops `VOUT` cleanly and cold-reboots the board even with a LiPo attached.
  - `ups_100`: Classic full-charge 100% UPS failover (`CTL0=0x37`, `CTL1=0x1D`, `4.17 V` / `+28 mV`).
- **Host Unit Tests**: Added `pdu_core::isValidPmuMode()` and `pdu_core::ip5306NextChargerState()` with unit tests in `tests/test_pdu.cpp`.

## v2.9.7

### Daily ISP Rotation, I2C PMU, WebSocket Keepalive & Power Hysteresis Fixes
- **IPv6 Prefix-Rotation Cooldown & Dual-Stack `httpPostJson()`**:
  - Added a 10-minute IPv6 failure cooldown (`g_ipv6CooldownUntilMs`) whenever primary IPv6 fails and IPv4 fallback succeeds, preventing repeated stalls against stale deprecated SLAAC prefixes after daily ISP PPPoE rotations.
  - Replaced single-stack `HTTPClient` hostname calls in `httpPostJson()` with dual-stack `resolveHostDualStack()` + `connectTlsToIp()` (full SNI + strict CA) and automatic IPv4 fallback.
- **Soft Wi-Fi STA Refresh & 3-Minute Rescue SoftAP Delay**:
  - Raised `RESCUE_AP_RESTORE_MS` from `60 s` to `180 s` (`3 min`) so scheduled `80–120 s` router/ONT power cycles keep the board in pure `WIFI_STA` scanning all channels instead of spawning Rescue SoftAP prematurely (unconfigured boards still start Rescue AP immediately at boot).
  - When STA stays associated (`WL_CONNECTED`) but the server is unreachable for `>= 2 min` (e.g. router/PPPoE rotation), `loop()` performs a non-rebooting `WiFi.disconnect()` + `WiFi.begin()` DHCP/IPv6 renew (rate-limited every 2 min) before escalating to the 10-minute offline reboot watchdog.
- **Fast Watchdog-Safe I2C Boot & Runtime `IP5306 (0x75)` Recovery**:
  - Capped `Wire.setTimeOut(15)` (15 ms), added `feedWatchdog()` inside `scanI2CBus()`, skipped the 112-address scan when SDA/SCL stay stuck low after recovery (cutting ~5.5 s off boot on boards without external pull-ups), retried `0x34`/`0x75` up to 3× at boot, and opportunistically re-probed `0x75`/`0x34` every 2 minutes if missed at boot so IP5306 UPS keep-on bits are locked whenever the chip wakes.
- **ADC Battery Hysteresis & Client WebSocket Keepalive**:
  - Added 30 mV hysteresis (`>= 4210 mV` full / `< 4180 mV` charging) on GPIO 35 ADC boards to stop `USB (Charging) <-> USB (Full)` flapping and excess heartbeats.
  - Added proactive client `{"type":"ping"}` keepalive after 25 s of WS silence and explicit handling of `pong` / `hello_ack`.

## v2.9.6

### Pre-OTA Capability Snapshot, Web UI Rollback Controls & ArduinoOTA Guard
- **Pre-OTA Capability Snapshot & Stricter Confirmation (`W1`)**:
  - Right before rebooting into a newly flashed OTA image (HTTP pull, Web UI upload, or ArduinoOTA), the running firmware persists a one-shot `tcall_ota` NVS record (`had_wifi`, `had_modem_sim`, `from_seq`) that the new image consumes and erases at boot (zero flash writes on ordinary boots).
  - Confirmation timing now counts `>= 60 s` of `loop()` execution (not boot time), and `pollSimSmsMessages()` only marks a poll healthy when `AT+CMGL=4` finishes with a standalone `OK` terminator and no server outage.
  - Confirmation exceptions (`unconfigured_ap_stable_60s` when no Wi-Fi SSID is configured, and `loop_stable_server_ok_no_sim` when modem/SIM is not `READY`) now apply **only** if the previous firmware lacked Wi-Fi or a ready modem/SIM too (or when upgrading from `<= v2.9.5` without a pre-OTA record). If an update loses a previously configured Wi-Fi SSID (3 min, no AP client/LAN UI) or breaks a previously `READY` modem/SIM so `AT+CMGL=4` never returns `OK` (4 min, no LAN UI), the board automatically rolls back via `esp_ota_mark_app_invalid_rollback_and_reboot()`.
- **On-Device Web UI Rollback Banner & Controls (`W3`)**:
  - Displays `fw_seq` and `ota_pending_verify` / `ota_rollback_possible` in the Firmware tab and a persistent top banner while `PENDING_VERIFY`, with **Keep this firmware** (`confirm_ota`) and **Roll back** (`rollback_ota`) buttons, a `Reboot (rolls back)` label warning while pending, and collapsed recovery override checkboxes (`allow_downgrade` / `force`) with a USB-access warning.
- **ArduinoOTA Deferred While Pending (`W4`)**:
  - `initArduinoOTA()` now defers starting port `3232` while `g_otaPendingVerify` is true so ArduinoOTA cannot overwrite the rollback fallback slot, automatically starting once `confirmRunningOtaValid()` succeeds.
- **Diagnostics & Release Consistency (Section 7)**:
  - `/api/diag` `rollback_ota` checks `esp_ota_check_rollback_is_possible()` before returning HTTP 200 (returning HTTP 409 if no valid fallback partition exists) and logs any rollback error; `confirm_ota` returns `already_confirmed: true` when nothing was pending.
  - `release.yml` now verifies that the release tag matches both the top `CHANGELOG.md` heading and the sketch's fallback `FIRMWARE_VERSION_SEQ`.

## v2.9.5

### Rollback Linkage, Confirmation Hardening & CI Guards
- **Automatic OTA Rollback Linkage Fix (`V1`)**: Added `extern "C"` to `verifyRollbackLater() { return true; }` so the linker overrides core `esp32-hal-misc.c`'s weak C symbol (`T verifyRollbackLater` instead of discarded C++-mangled `_Z19verifyRollbackLaterv`), enabling real bootloader rollback on freshly flashed OTA images. Added an `xtensa-esp32-elf-nm` check in both `ci.yml` and `release.yml` asserting `T verifyRollbackLater`.
- **Hardened Rollback Confirmation & Fallback Protection (`V3`)**:
  - Removed premature confirmation from `setup()` HTTP heartbeats, `wsConnect()`, and `reboot_esp32` / `reboot_esp` reboot buttons. A `PENDING_VERIFY` image now confirms valid only in `loop()` after >=60 s uptime plus confirmed server contact AND at least one completed SMS poll cycle (or 60 s stable Rescue AP on unconfigured boards, or explicit admin config/setup/confirm action).
  - Added authenticated LAN `/api/diag` actions `rollback_ota` (calls `esp_ota_mark_app_invalid_rollback_and_reboot()` while pending) and `confirm_ota`.
  - Refuses new OTA updates while the running image is `PENDING_VERIFY` (so the rollback fallback partition cannot be overwritten), unless the authenticated LAN caller explicitly passes `force: true` (`/api/ota/pull`) or `X-OTA-Force-Pending: 1` / `?force=1` (`/api/ota/upload`).
- **Release & Code Hygiene (`V5`, Section 7)**:
  - `release.yml` now enforces strict `vMAJOR.MINOR.PATCH` tags with `minor <= 99` and `patch <= 99` (keeping `fw_seq` strictly monotonic) and verifies the compiled `.bin` itself contains the exact derived public key PEM bytes.
  - `ci.yml` verifies the fallback `FIRMWARE_VERSION_SEQ` matches the top `CHANGELOG.md` version heading.
  - Unified `performHttpUrlOta()` forward declaration to 4 parameters and improved `saveRuntimeConfig()` rollback logging & fresh-NVS entry headroom.

## v2.9.4

### Firmware, Rollback & Release Security Fixes
- **Automatic OTA Bootloader Rollback (`U8`) — Note**: `v2.9.4` defined `verifyRollbackLater()` without `extern "C"`, so C++ name-mangling prevented it from overriding the core's weak C default (`ota_pending_verify` stayed `false` in `v2.9.4`). Fixed in **`v2.9.5`** (`V1`).
- **Signed OTA Anti-Downgrade Protection (`U6`)**: Embedded a 32-byte `OtaVersionDesc` (`magic = "TCV1"`, monotonic `fw_seq`, version string) in `.rodata_custom_desc` at fixed image offset `0x120` (verified in CI and Release builds). Both `performHttpUrlOta()` and `/api/ota/upload` inspect the streamed header before committing and reject downgrades (`incoming.fw_seq < running.fw_seq`) or pre-2.9.4 images missing `TCV1` on signed builds. Server `ota_update` never permits downgrades; authenticated LAN `/api/ota/pull` (`allow_downgrade: true`) and `/api/ota/upload` (`X-OTA-Allow-Downgrade: 1`) retain a local recovery escape hatch. Exposes `fw_seq` in status.
- **Rollback-Safe NVS Config Saves (`U5`)**: `saveRuntimeConfig()` now pre-checks `nvsStats.available_entries` for the combined custom CA and changed `tcall_cfg` keys before modifying flash, and performs a best-effort restore of previous `g_cfg` and `customCaPem` if any mid-write error occurs so NVS does not remain half-old / half-new across reboots.
- **Isolated Signing Pipeline & Protected Tags (`U4`)**: Split `.github/workflows/release.yml` into an unprivileged `build` job (using only the non-secret `OTA_SIGNING_PUBLIC_KEY_PEM` variable; zero private key access during compilation) and a `sign-and-release` job scoped to the `release` GitHub Environment (restricted to `v*.*.*` tags, paired with an active `v*` tag protection ruleset). The signing step verifies the derived public key matches the compiled binary's key bit-for-bit, signs with ECDSA-P256, verifies DER length + 1-byte tamper rejection, and deletes the temporary key file before SBOM/Cosign/SLSA steps run.

## v2.9.3

### Firmware, Security & Supply-Chain Fixes
- **ECDSA-P256 Signed OTA Releases (`T1`)**: Official GitHub Releases now build with `-DUPDATE_SIGN`, embed the release ECDSA-P256 public key (`_ota_public_key.pem`), sign `_ota.bin`, verify the exact ASN.1 DER signature with OpenSSL (plus a negative 1-byte tamper test), bundle `boot_app0.bin` in `_firmware.zip`, and restore `umask 022` immediately after writing the ephemeral signing key. Local builds without `version.h` now report `"0.0.0-local"` so they cannot be confused with an attested release.
- **Two-phase `flush_sim` mismatch reporting (`T4`)**: Confirmed force-flush (`force: true` with `confirm[]`) now reports `mismatched_indexes[]` for confirmed slots whose live `pdu_hash` changed before deletion, and returns `"ok": false, "partial": true` whenever any confirmed slot mismatched or failed `AT+CMGD`. Phase-1 snapshots add `"truncated": true` if more than 32 undelivered messages remain.
- **Full per-key NVS write verification (`T5`)**: `saveRuntimeConfig()` now persists all `tcall_cfg` keys directly via ESP-IDF `nvs_open` / `nvs_set_*` / `nvs_commit`, checking `esp_err_t` on every key (including empty strings) before mutating live `g_cfg`, so first-run password setup (`HTTP 500`), `/api/config`, and `set_config` reliably detect NVS write/full failures.
- **Web UI & diagnostics polish**: Exposed `has_api_key` in status and the on-device Web UI (`(saved)` / `(none)` badge, hides clear checkbox when unset, disables the input while `clear_api_key` is ticked), replaced non-ASCII dashes in custom CA error strings with plain ASCII ` - `, and added `pdu_hash` to `sms_quarantined` modem event details.

## v2.9.2

### Firmware & Security Fixes
- **Two-phase `flush_sim` (`S4`)**: `flush_sim {"force": true}` now requires `confirm: [{"index": <n>, "pdu_hash": "<8hex>"}, ...]` matching the live PDU FNV-1a hash of each slot (or explicit `"unconfirmed": true`). Confirmed force-flush returns compact `deleted_indexes` and `kept_indexes` arrays (no PDUs echoed) so replies fit in the 1 KB dedup cache.
- **Duplicate `cmd_id` accuracy (`S2`)**: Reply cache is searched newest-first; cache misses return `{"type":"cmd_result","cmd_id":"...","duplicate":true,"result_unknown":true}` (omitting `"ok": true`); transient `"busy"` replies are never cached; duplicates of deferred commands resend `cmd_queued` with `"duplicate": true`; unrecognized command types return `{"ok": false, "error": "unknown command: <type>"}`.
- **USSD DCS `0x11` language guard (`S3`)**: Strips a 2-character language prefix only when bytes encode two lowercase ISO 639-1 letters (`packedLang` or `00xx00yy`), preventing unprefixed numeric, mixed-case, or CJK replies from losing characters.
- **Accurate NVS space check & telemetry (`S5`)**: Custom CA pre-check now uses `nvsStats.available_entries` (excluding the 126-entry GC reserve page), advises clearing an existing >4 KB CA first when space is insufficient, and exposes `nvs_used_entries` and `nvs_available_entries` in status.
- **On-device Web UI alerts (`S6`)**: Displays `sms_config_error`, `sms_quarantined_count` / `sms_quarantined_slots`, `last_power_urc`, `offline_reboots`, `stack_hwm_bytes`, and NVS entries on the Overview tab.
- **UTF-8-safe phone masking (`S7`)**: `maskPhoneForLog()` masks only phone-like strings (`+`, digits, spaces, `-` with >4 digits) so non-Latin sender names stay valid UTF-8, and incoming call logs (`CALL`) are masked too.
- **Config & RAM polish**: Added `clear_api_key`, checked `saveRuntimeConfig()` return value during first-run password setup (returns HTTP `500` on NVS failure), shrunk `SlotReject` from 56 B to 12 B (~2.8 KB static RAM saved), and fixed `tests/test_pdu.cpp` for `g++ -Wall -Wextra -Werror`.

### Server-Facing Protocol Summary (2.9.0 → 2.9.5)
| Message / Field | Version | Notes |
|---|---|---|
| Status `fw_seq`, `ota_pending_verify`, `signed_ota_enforced` | 2.9.3 / 2.9.4 / 2.9.5 | Monotonic anti-downgrade sequence number (`major*10000 + minor*100 + patch`, also embedded at image offset `0x120`), whether automatic bootloader rollback is still armed (`v2.9.5+` with `extern "C"`), and whether ECDSA-P256 OTA verification is enforced. |
| `/api/diag` `rollback_ota` / `confirm_ota` | 2.9.5+ | Authenticated LAN actions to explicitly roll back (`esp_ota_mark_app_invalid_rollback_and_reboot()`) or manually confirm a `PENDING_VERIFY` image. |
| `flush_sim` reply `remaining[]` | 2.9.1+ | `remaining_pdus` removed; each `remaining[]` object has `index`, `pdu`, `pdu_hash` (FNV-1a 32-bit, 8 lowercase hex digits). `2.9.3+` adds `"truncated": true` when >32 undelivered messages remain. |
| `flush_sim` `force` request | 2.9.2 / 2.9.3 | Pass `confirm: [{index, pdu_hash}, ...]` (from phase 1) to delete verified slots safely; returns `deleted_indexes[]`, `kept_indexes[]`, and (`2.9.3+`) `mismatched_indexes[]` with `"ok": false, "partial": true` if any confirmed slot mismatched or failed `AT+CMGD`. |
| `cmd_result` `duplicate` / `result_unknown` | 2.9.1 / 2.9.2 | Retried `cmd_id` returns cached result with `"duplicate": true`, or `"duplicate": true, "result_unknown": true` (no `ok`) when evicted from the 8-entry cache. |
| `cmd_queued` | 2.8.2 / 2.9.2 | Sent when a command is queued behind an active SMS batch (and resent with `"duplicate": true` on retry while still queued). |
| `send_sms` `cmd_result` `parts`, `encoding` | 2.9.1+ | Planned part count (`1..10`) and `"gsm7"` or `"ucs2"`; compare `parts` against `tpmrs.length` to detect partial sends. |
| Status `sms_config_error` | 2.9.1+ | Present (e.g. `"HTTP 401"`) when HTTPS fallback hits auth/routing error (`401/403/404/405/407/426`); omitted when healthy. |
| Status `sms_quarantined_count` / `sms_quarantined_slots[]` | 2.9.0 / 2.9.1 / 2.9.2 | Slots rejected 3× by payload 4xx or WS `ok:false`; retried hourly and cleared on config save or WS reconnect. `2.9.2+` replaced `event_id` with `pdu_hash` (`index`, `count`, `http_code`, `pdu_hash`). |
| Modem event `sms_quarantined` | 2.9.1 / 2.9.3 | Emitted once when a slot reaches 3 rejections (`2.9.3+` detail: `"idx=<n> pdu_hash=<8hex> event_id=<id> http=<code>"`). |
| Status `last_power_urc` | 2.9.1+ | Last SIM800 voltage/power URC (`POWER DOWN` URCs are never rate-limited). |
| Status `stack_hwm_bytes`, `offline_reboots`, `nvs_used_entries`, `nvs_available_entries`, `has_ap_pass`, `has_api_key`, `has_custom_ca`, `custom_ca_len` | 2.9.0 / 2.9.2 / 2.9.3 | Runtime health and security posture fields (`ap_pass` is omitted from periodic `hello` heartbeats and sent only in `get_config`, status-based `cmd_result` replies including `set_config`, and authenticated LAN `/api/status`; `has_api_key` added in `2.9.3`). |
| `/api/logs` `boot_id` | 2.9.1+ | Random per-boot integer; pass `?since=<seq>&boot_id=<id>` so hidden browser tabs reset cleanly across reboots. |
| `set_config` / `/api/config` | 2.9.1 / 2.9.2 / 2.9.3 | Supports `clear_wifi_pass`, `clear_api_key`, `clear_sim_pin`, `clear_ota_pass`, `clear_web_pass`, `clear_custom_ca`; `ota_pass` 8–64 chars; `custom_ca` ≤ 8,192 B; `wifi_ssid` untrimmed (control chars rejected); `2.9.2` validated CA blob NVS writes and `2.9.3` validates every NVS key + `nvs_commit` before mutating live config. |
| Web Flasher `manifest.json` | 2.9.1+ | Every entry in `parts[]` MUST provide a valid 64-char hex `sha256` (fail-closed). |

## v2.9.1
- Fixed `R1–R13` and `N5`: separated config/auth HTTP errors from per-SMS quarantine, OpenSSL DER-length signature verification + negative tamper test in CI/Release, safe `node_id` migration & NVS persistence, zero-heap static 4 KB WebSocket TX buffer, content-hash Web UI ETag, USSD DCS `0x11` packed GSM-7 decoding, unthrottled `POWER DOWN` URCs, atomic NVS custom CA saves, duplicate `cmd_id` reply caching, factory autobaud `AT+IPR=115200` locking, strict UTF-8 & 20-digit recipient checks, fail-closed web flasher SHA-256 verification, fatal UBSan + always-on `CHECK()` + property test suite + fuzzer seed corpus + CodeQL `c-cpp`.

## v2.9.0
- Outbound GSM-7 SMS encoder with safe UCS-2 fallback (`pdu_core.h`), gzip-9 pre-compressed Web UI (`~61 KB` flash saved), split fast/slow modem telemetry polling, incremental `/api/logs?since=`, flash-direct built-in CA bundle, fixed-size zero-heap log ring, tag-derived `FIRMWARE_VERSION`, and MAC-based unique default node IDs.
