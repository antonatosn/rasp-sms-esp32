# Security Policy

## Supported Versions

Security updates are provided for the latest `main` branch and current firmware release.

## Reporting a Vulnerability

Please **do not** open a public GitHub issue for security vulnerabilities.

Report vulnerabilities confidentially via GitHub Private Vulnerability Reporting:

- **[Report a security vulnerability](https://github.com/antonatosn/rasp-sms-esp32/security/advisories/new)**

Please include reproduction steps, board revision, and potential impact. You can expect an acknowledgment within 72 hours.

## Verifying Release Firmware

Every tagged release publishes `SHA256SUMS.txt`, an SPDX SBOM (`.spdx.json`), and signed GitHub SLSA Build Provenance attestations:

```bash
sha256sum --ignore-missing -c SHA256SUMS.txt
gh attestation verify rasp-sms-esp32_v1.0.0_ota.bin -R antonatosn/rasp-sms-esp32
```
