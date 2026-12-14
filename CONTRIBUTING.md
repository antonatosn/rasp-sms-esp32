# Contributing to RaspSMS ESP32 Firmware

Contributions, bug reports, and security improvements are welcome.

## Reporting Bugs & Enhancements

- Open an issue at <https://github.com/antonatosn/rasp-sms-esp32/issues> with board revision (`v1.3` IP5306 or `v1.4` AXP192), firmware version, and serial logs (redact Wi-Fi passwords, API keys, and SIM PINs).
- For **security vulnerabilities**, do **not** open a public issue — follow [SECURITY.md](SECURITY.md) and use GitHub Private Vulnerability Reporting.

## Pull Request Process

1. Fork the repository and create a branch from `main`.
2. Add or update C++17 host unit tests in `tests/test_pdu.cpp` (and libFuzzer targets in `fuzz/fuzz_pdu.cpp`) for parser/validation changes.
3. Verify both the host C++17 test/fuzz suite and the ESP32 Arduino CLI build pass before opening a pull request:

```bash
# Host C++17 unit tests & libFuzzer (ASan + UBSan)
clang++ -std=c++17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined tests/test_pdu.cpp -o /tmp/test_pdu && /tmp/test_pdu
clang++ -std=c++17 -O1 -g -Wall -Wextra -Werror -fsanitize=fuzzer,address,undefined fuzz/fuzz_pdu.cpp -o /tmp/fuzz_pdu && /tmp/fuzz_pdu -max_total_time=15

# ESP32 firmware compile (esp32:esp32@3.3.10 + ArduinoJson@7.4.3)
arduino-cli compile --fqbn esp32:esp32:esp32:PartitionScheme=min_spiffs,FlashSize=4M lilygo_tcall_relay
```

## Coding & Security Standards

- Never commit `lilygo_tcall_relay/config.h`, `build_opt.h`, `ota_public_key.h`, or `*.pem` keys.
- Keep all Web UI DOM updates XSS-safe (`textContent`, never `innerHTML`) and keep all blocking network/AT operations well below the 30 s hardware task watchdog.
- All contributions are licensed under the repository's [MIT License](LICENSE).
