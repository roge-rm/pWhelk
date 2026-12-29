#!/usr/bin/env python3
"""Pack the CE icon pixels as Palm OS monochrome bitmap resources."""
import struct
import sys
from pathlib import Path

out = Path(sys.argv[1])
rows = Path("ce/bitmaps.txt").read_text().splitlines()
for width, resource in [(32, 1000), (16, 1001)]:
    start = rows.index(f"image {width}") + 1
    header = struct.pack(">HHHHBBHI", width, width, width // 8, 0, 1, 1, 0, 0)
    pixels = bytearray()
    for row in rows[start:start + width]:
        assert len(row) == width
        bits = "".join("1" if ch in "#+" else "0" for ch in row)
        pixels.extend(int(bits, 2).to_bytes(width // 8, "big"))
    (out / f"tAIB{resource:04x}.bin").write_bytes(header + pixels)
