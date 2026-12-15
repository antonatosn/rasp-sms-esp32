# Changelog & Server Protocol Changes

All notable firmware, security, and server-facing JSON protocol changes for `rasp-sms-esp32`.

## v2.9.2

### Firmware & Security Fixes
- **Two-phase `flush_sim` (`S4`)**: `flush_sim {"force": true}` now requires `confirm: [{"index": <n>, "pdu_hash": "<8hex>"}, ...]` matching the live PDU FNV-1a hash of each slot (or explicit `"unconfirmed": true`). Confirmed force-flush returns compact `deleted_indexes` and `kept_indexes` arrays (no PDUs echoed) so replies fit in the 1 KB dedup cache.
- **Duplicate `cmd_id` accuracy (`S2`)**: Reply cache is searched newest-first; cache misses return `{"type":"cmd_result","cmd_id":"...","duplicate":true,"result_unknown":true}` (omitting `"ok": true`); transient `"busy"` replies are never cached; duplicates of deferred commands resend `cmd_queued` with `"duplicate": true`; unrecognized command types return `{"ok": false, "error": "unknown command: <type>"}`.
- **USSD DCS `0x11` language guard (`S3`)**: Strips a 2-character language prefix only when bytes encode two lowercase ISO 639-1 letters (`packedLang` or `00xx00yy`), preventing unprefixed numeric, mixed-case, or CJK replies from losing characters.
- **Accurate NVS space check & telemetry (`S5`)**: Custom CA pre-check now uses `nvsStats.available_entries` (excluding the 126-entry GC reserve page), advises clearing an existing >4 KB CA first when space is insufficient, and exposes `nvs_used_entries` and `nvs_available_entries` in status.
- **On-device Web UI alerts (`S6`)**: Displays `sms_config_error`, `sms_quarantined_count` / `sms_quarantined_slots`, `last_power_urc`, `offline_reboots`, `stack_hwm_bytes`, and NVS entries on the Overview tab.
- **UTF-8-safe phone masking (`S7`)**: `maskPhoneForLog()` masks only phone-like strings (`+`, digits, spaces, `-` with >4 digits) so non-Latin sender names stay valid UTF-8, and incoming call logs (`CALL`) are masked too.
- **Config & RAM polish**: Added `clear_api_key`, checked `saveRuntimeConfig()` return value during first-run password setup (returns HTTP `500` on NVS failure), shrunk `SlotReject` from 56 B to 12 B (~2.8 KB static RAM saved), and fixed `tests/test_pdu.cpp` for `g++ -Wall -Wextra -Werror`.

### Server-Facing Protocol Summary (2.9.0 → 2.9.2)
| Message / Field | Version | Notes |
|---|---|---|
| `flush_sim` reply `remaining[]` | 2.9.1+ | `remaining_pdus` removed; each `remaining[]` object has `index`, `pdu`, `pdu_hash` (FNV-1a 32-bit, 8 lowercase hex digits). |
| `flush_sim` `force` request | 2.9.2+ | Pass `confirm: [{index, pdu_hash}, ...]` (from phase 1) to delete verified slots safely; returns `deleted_indexes[]` & `kept_indexes[]`. |
| `cmd_result` `duplicate` / `result_unknown` | 2.9.1 / 2.9.2 | Retried `cmd_id` returns cached result with `"duplicate": true`, or `"duplicate": true, "result_unknown": true` (no `ok`) when evicted from the 8-entry cache. |
| `cmd_queued` | 2.8.2 / 2.9.2 | Sent when a command is queued behind an active SMS batch (and resent with `"duplicate": true` on retry while still queued). |
| `send_sms` `cmd_result` `parts`, `encoding` | 2.9.1+ | Planned part count (`1..10`) and `"gsm7"` or `"ucs2"`; compare `parts` against `tpmrs.length` to detect partial sends. |
| Status `sms_config_error` | 2.9.1+ | Present (e.g. `"HTTP 401"`) when HTTPS fallback hits auth/routing error (`401/403/404/405/407/426`); omitted when healthy. |
| Status `sms_quarantined_count` / `sms_quarantined_slots[]` | 2.9.0 / 2.9.1 / 2.9.2 | Slots rejected 3× by payload 4xx or WS `ok:false`; retried hourly and cleared on config save or WS reconnect. Each slot has `index`, `count`, `http_code`, `pdu_hash`. |
| Modem event `sms_quarantined` | 2.9.1+ | Emitted once when a slot reaches 3 rejections (`detail: "idx=<n> event_id=<id> http=<code>"`). |
| Status `last_power_urc` | 2.9.1+ | Last SIM800 voltage/power URC (`POWER DOWN` URCs are never rate-limited). |
| Status `stack_hwm_bytes`, `offline_reboots`, `nvs_used_entries`, `nvs_available_entries`, `has_ap_pass`, `has_custom_ca`, `custom_ca_len` | 2.9.0 / 2.9.2 | Runtime health and security posture fields (`ap_pass` is omitted from periodic heartbeats and only sent in `get_config` / authenticated LAN `/api/status`). |
| `/api/logs` `boot_id` | 2.9.1+ | Random per-boot integer; pass `?since=<seq>&boot_id=<id>` so hidden browser tabs reset cleanly across reboots. |
| `set_config` / `/api/config` | 2.9.1 / 2.9.2 | Supports `clear_wifi_pass`, `clear_api_key`, `clear_sim_pin`, `clear_ota_pass`, `clear_web_pass`, `clear_custom_ca`; `ota_pass` 8–64 chars; `custom_ca` ≤ 8,192 B; `wifi_ssid` untrimmed (control chars rejected); NVS write is validated before mutating live config. |
| Web Flasher `manifest.json` | 2.9.1+ | Every entry in `parts[]` MUST provide a valid 64-char hex `sha256` (fail-closed). |

## v2.9.1
- Fixed `R1–R13` and `N5`: separated config/auth HTTP errors from per-SMS quarantine, OpenSSL DER-length signature verification + negative tamper test in CI/Release, safe `node_id` migration & NVS persistence, zero-heap static 4 KB WebSocket TX buffer, content-hash Web UI ETag, USSD DCS `0x11` packed GSM-7 decoding, unthrottled `POWER DOWN` URCs, atomic NVS custom CA saves, duplicate `cmd_id` reply caching, factory autobaud `AT+IPR=115200` locking, strict UTF-8 & 20-digit recipient checks, fail-closed web flasher SHA-256 verification, fatal UBSan + always-on `CHECK()` + property test suite + fuzzer seed corpus + CodeQL `c-cpp`.

## v2.9.0
- Outbound GSM-7 SMS encoder with safe UCS-2 fallback (`pdu_core.h`), gzip-9 pre-compressed Web UI (`~61 KB` flash saved), split fast/slow modem telemetry polling, incremental `/api/logs?since=`, flash-direct built-in CA bundle, fixed-size zero-heap log ring, tag-derived `FIRMWARE_VERSION`, and MAC-based unique default node IDs.
