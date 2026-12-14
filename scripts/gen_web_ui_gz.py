#!/usr/bin/env python3
"""Generate deterministic gzip-9 PROGMEM header web_ui_gz.h from web_ui.h.

Usage:
  python3 scripts/gen_web_ui_gz.py          # regenerate web_ui_gz.h
  python3 scripts/gen_web_ui_gz.py --check  # exit non-zero if out of sync (CI)
"""

from __future__ import annotations

import gzip
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SRC = ROOT / "lilygo_tcall_relay" / "web_ui.h"
DST = ROOT / "lilygo_tcall_relay" / "web_ui_gz.h"


def extract_html(src_text: str) -> bytes:
    m = re.search(r'R"rawliteral\((.*?)\)rawliteral"', src_text, re.DOTALL)
    if not m:
        raise RuntimeError(f"Could not find R\"rawliteral(...)\" in {SRC}")
    # Normalize CRLF to LF for deterministic cross-platform builds
    html = m.group(1).replace("\r\n", "\n")
    return html.encode("utf-8")


def render_header(raw_bytes: bytes, gz_bytes: bytes) -> str:
    lines = [
        "#pragma once",
        "// Auto-generated from web_ui.h by scripts/gen_web_ui_gz.py (gzip level 9, mtime=0).",
        f"// Raw HTML: {len(raw_bytes)} bytes -> Gzip: {len(gz_bytes)} bytes ({len(gz_bytes) * 100.0 / len(raw_bytes):.1f}%).",
        "#include <pgmspace.h>",
        "#include <stddef.h>",
        "#include <stdint.h>",
        "",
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


def main() -> int:
    raw = extract_html(SRC.read_text(encoding="utf-8"))
    gz = gzip.compress(raw, compresslevel=9, mtime=0)
    expected = render_header(raw, gz)

    if "--check" in sys.argv:
        if not DST.exists():
            print(f"ERROR: {DST} is missing; run python3 scripts/gen_web_ui_gz.py", file=sys.stderr)
            return 1
        actual = DST.read_text(encoding="utf-8").replace("\r\n", "\n")
        if actual != expected:
            print(f"ERROR: {DST} is out of date with {SRC}; run python3 scripts/gen_web_ui_gz.py", file=sys.stderr)
            return 1
        print(f"OK: {DST.name} matches {SRC.name} ({len(raw)} B -> {len(gz)} B gzip)")
        return 0

    DST.write_text(expected, encoding="utf-8", newline="\n")
    print(f"Generated {DST.name}: {len(raw)} B -> {len(gz)} B ({len(gz) * 100.0 / len(raw):.1f}%)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
