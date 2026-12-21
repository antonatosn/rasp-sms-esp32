#!/usr/bin/env python3
"""Generate deterministic gzip-9 PROGMEM header web_ui_gz.h from web_ui.h.

Usage:
  python3 scripts/gen_web_ui_gz.py          # regenerate web_ui_gz.h
  python3 scripts/gen_web_ui_gz.py --check  # exit non-zero if out of sync (CI)
"""

from __future__ import annotations

import gzip
import hashlib
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
SRC = ROOT / "lilygo_tcall_relay" / "web_ui.h"
DST = ROOT / "lilygo_tcall_relay" / "web_ui_gz.h"
FLASHER_JS = ROOT / "web-flasher" / "app.js"


def check_embedded_js(html_bytes: bytes, require_node: bool = False) -> bool:
    """Parse every inline <script> block in web_ui.h and web-flasher/app.js with `node --check` (Z1).

    Returns True when Node.js syntax checks ran and passed, or False when skipped because `node` is absent.
    """
    node = shutil.which("node")
    if not node:
        if require_node:
            raise RuntimeError("node is required to syntax-check embedded web_ui.h scripts")
        return False
    html_text = html_bytes.decode("utf-8")
    scripts = re.findall(r"<script(?:\s[^>]*)?>(.*?)</script>", html_text, re.DOTALL | re.IGNORECASE)
    if not scripts:
        raise RuntimeError(f"No <script> blocks found in {SRC}")
    for idx, js in enumerate(scripts):
        if not js.strip():
            continue
        with tempfile.NamedTemporaryFile("w", suffix=f"_script{idx}.js", encoding="utf-8", delete=False) as tf:
            tf.write(js)
            tmp_path = pathlib.Path(tf.name)
        try:
            proc = subprocess.run([node, "--check", str(tmp_path)], capture_output=True, text=True)
            if proc.returncode != 0:
                raise RuntimeError(
                    f"JavaScript syntax error in {SRC.name} <script> block #{idx}:\n{proc.stderr.strip()}"
                )
        finally:
            tmp_path.unlink(missing_ok=True)
    if FLASHER_JS.exists():
        proc = subprocess.run([node, "--check", str(FLASHER_JS)], capture_output=True, text=True)
        if proc.returncode != 0:
            raise RuntimeError(f"JavaScript syntax error in {FLASHER_JS}:\n{proc.stderr.strip()}")
    return True


def extract_html(src_text: str) -> bytes:
    m = re.search(r'R"rawliteral\((.*?)\)rawliteral"', src_text, re.DOTALL)
    if not m:
        raise RuntimeError(f"Could not find R\"rawliteral(...)\" in {SRC}")
    # Normalize CRLF to LF for deterministic cross-platform builds
    html = m.group(1).replace("\r\n", "\n")
    return html.encode("utf-8")


def render_header(raw_bytes: bytes, gz_bytes: bytes) -> str:
    etag = hashlib.sha256(gz_bytes).hexdigest()[:16]
    lines = [
        "#pragma once",
        "// Auto-generated from web_ui.h by scripts/gen_web_ui_gz.py (gzip level 9, mtime=0).",
        f"// Raw HTML: {len(raw_bytes)} bytes -> Gzip: {len(gz_bytes)} bytes ({len(gz_bytes) * 100.0 / len(raw_bytes):.1f}%).",
        "#include <pgmspace.h>",
        "#include <stddef.h>",
        "#include <stdint.h>",
        "",
        f'#define INDEX_HTML_GZ_ETAG "\\"{etag}\\""',
        f"static const size_t INDEX_HTML_GZ_LEN = {len(gz_bytes)}U;",
        "static const uint8_t INDEX_HTML_GZ[] PROGMEM = {",
    ]
    for i in range(0, len(gz_bytes), 16):
        chunk = ", ".join(f"0x{b:02X}" for b in gz_bytes[i : i + 16])
        comma = "," if i + 16 < len(gz_bytes) else ""
        lines.append(f"  {chunk}{comma}")
    lines.append("};")
    lines.append("")
    return "\n".join(lines)


def parse_header_bytes(header_text: str) -> tuple[bytes, str]:
    m = re.search(r"INDEX_HTML_GZ\[\]\s*PROGMEM\s*=\s*\{(.*?)\};", header_text, re.DOTALL)
    if not m:
        raise RuntimeError(f"Could not find INDEX_HTML_GZ array in {DST}")
    gz_bytes = bytes(int(tok, 16) for tok in re.findall(r"0x[0-9A-Fa-f]{2}", m.group(1)))
    m_etag = re.search(r'#define\s+INDEX_HTML_GZ_ETAG\s+"\\"([0-9a-fA-F]{16})\\""', header_text)
    etag = m_etag.group(1).lower() if m_etag else ""
    return gz_bytes, etag


def main() -> int:
    raw = extract_html(SRC.read_text(encoding="utf-8"))
    require_node = "--require-js-check" in sys.argv

    if "--check" in sys.argv:
        try:
            js_checked = check_embedded_js(raw, require_node=require_node)
        except Exception as exc:
            print(f"ERROR: {exc}", file=sys.stderr)
            return 1
        if not DST.exists():
            print(f"ERROR: {DST} is missing; run python3 scripts/gen_web_ui_gz.py", file=sys.stderr)
            return 1
        gz_stored, etag_stored = parse_header_bytes(DST.read_text(encoding="utf-8"))
        try:
            decompressed = gzip.decompress(gz_stored)
        except Exception as exc:
            print(f"ERROR: {DST} failed gzip decompression: {exc}", file=sys.stderr)
            return 1
        if decompressed != raw:
            print(f"ERROR: {DST} decompressed HTML does not match {SRC}; run python3 scripts/gen_web_ui_gz.py", file=sys.stderr)
            return 1
        expected_etag = hashlib.sha256(gz_stored).hexdigest()[:16]
        if etag_stored != expected_etag:
            print(
                f"ERROR: {DST} INDEX_HTML_GZ_ETAG ({etag_stored!r}) does not match stored gzip SHA-256 ({expected_etag!r}); "
                "run python3 scripts/gen_web_ui_gz.py",
                file=sys.stderr,
            )
            return 1
        js_status = "JS syntax OK" if js_checked else "JS check skipped (node not found)"
        print(f"OK: {DST.name} decompresses cleanly to {SRC.name} ({len(raw)} B raw / {len(gz_stored)} B gzip, ETag={etag_stored}, {js_status})")
        return 0

    try:
        check_embedded_js(raw, require_node=require_node)
    except Exception as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1
    gz = gzip.compress(raw, compresslevel=9, mtime=0)
    expected = render_header(raw, gz)
    DST.write_text(expected, encoding="utf-8", newline="\n")
    print(f"Generated {DST.name}: {len(raw)} B -> {len(gz)} B ({len(gz) * 100.0 / len(raw):.1f}%)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
