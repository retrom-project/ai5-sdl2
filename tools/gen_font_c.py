#!/usr/bin/env python3
"""Deterministically pack a binary font file into a C byte array."""
import sys
from pathlib import Path


def main() -> None:
    if len(sys.argv) != 4:
        raise SystemExit("Usage: gen_font_c.py <input> <output.c> <symbol_name>")
    src = Path(sys.argv[1])
    dst = Path(sys.argv[2])
    sym = sys.argv[3]
    data = src.read_bytes()
    dst.parent.mkdir(parents=True, exist_ok=True)
    lines = [f"unsigned char {sym}[] = {{"]
    for off in range(0, len(data), 16):
        chunk = data[off : off + 16]
        lines.append("  " + ", ".join(f"0x{b:02x}" for b in chunk) + ",")
    lines.append("};")
    lines.append(f"unsigned int {sym}_len = {len(data)}u;")
    dst.write_text("\n".join(lines) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
