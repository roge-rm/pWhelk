#!/usr/bin/env python3
"""Check the executable target and its ROM ordinal imports."""

import re
import struct
import sys
from pathlib import Path


def check(image_path, definitions):
    data = image_path.read_bytes()

    def read(fmt, offset):
        return struct.unpack_from("<" + fmt, data, offset)

    if data[:2] != b"MZ":
        raise ValueError("missing DOS header")
    pe, = read("I", 0x3c)
    if data[pe:pe + 4] != b"PE\0\0":
        raise ValueError("missing PE header")
    machine, section_count = read("HH", pe + 4)
    optional_size, = read("H", pe + 20)
    optional = pe + 24
    magic, = read("H", optional)
    version = read("HH", optional + 48)
    subsystem, = read("H", optional + 68)
    if (machine, magic, version, subsystem) != (0x1a2, 0x10b, (2, 0), 9):
        raise ValueError("expected SH3 PE32, Windows CE 2.0 GUI subsystem")

    section_table = optional + optional_size
    sections = [read("IIII", section_table + 40 * index + 8)
                for index in range(section_count)]

    def offset_of(rva):
        for _, address, length, offset in sections:
            if address <= rva < address + length:
                return offset + rva - address
        raise ValueError(f"unmapped address {rva:#x}")

    allowed = {
        path.stem.lower(): {int(ordinal) for ordinal in
                           re.findall(r"@(\d+)\s+NONAME\s*$", path.read_text(), re.M)}
        for path in definitions
    }
    rva, = read("I", optional + 104)
    descriptor = offset_of(rva)
    checked = 0
    while True:
        lookup, stamp, chain, name, iat = read("IIIII", descriptor)
        if not (lookup or stamp or chain or name or iat):
            break
        name_offset = offset_of(name)
        dll = data[name_offset:data.index(0, name_offset)].decode("ascii").lower()
        library = dll.removesuffix(".dll")
        if library not in allowed:
            raise ValueError(f"unexpected import library {dll}")
        slot = offset_of(lookup or iat)
        while True:
            entry, = read("I", slot)
            if not entry:
                break
            ordinal = entry & 0xffff
            if entry != (0x80000000 | ordinal) or ordinal not in allowed[library]:
                raise ValueError(f"invalid ordinal import {entry:#x} from {dll}")
            checked += 1
            slot += 4
        descriptor += 20
    print(f"{image_path}: Windows CE 2.0 SH3, {checked} ROM ordinal imports checked")


if __name__ == "__main__":
    try:
        check(Path(sys.argv[1]), [Path(path) for path in sys.argv[2:]])
    except (OSError, ValueError, struct.error) as error:
        sys.exit(str(error))
