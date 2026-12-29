#!/usr/bin/env python3
"""Check the executable target and its ROM imports."""

import re
import struct
import sys
from pathlib import Path


def check(image_path, definitions, arm=False, mobile=False):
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
    expected = (0x1c0, (2, 11)) if arm else (0x1a2, (2, 0))
    if mobile:
        expected = (0x1c0, (4, 20))
    if (machine, version) != expected or magic != 0x10b or subsystem != 9:
        raise ValueError("wrong processor, PE format or Windows CE subsystem")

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
    if arm:
        allowed = {path.stem.lower(): set(re.findall(r"^\s*(\w+)\s+@", path.read_text(), re.M))
                   for path in definitions}
        allowed["coredll"].update(Path(__file__).resolve().parents[1].joinpath("ce/arm-runtime.def").read_text().split())
    if mobile:
        ce = Path(__file__).resolve().parents[1] / "ce"
        allowed["coredll"].update((ce / "mobile-runtime.def").read_text().split())
        allowed["aygshell"] = set((ce / "aygshell.def").read_text().split()[3:])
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
            if arm:
                start = offset_of(entry) + 2
                symbol = data[start:data.index(0, start)].decode("ascii")
                if symbol not in allowed[library]:
                    raise ValueError(f"unexpected import {symbol} from {dll}")
            elif entry != (0x80000000 | ordinal) or ordinal not in allowed[library]:
                raise ValueError(f"invalid ordinal import {entry:#x} from {dll}")
            checked += 1
            slot += 4
        descriptor += 20
    target = "Windows CE 2.11 ARM" if arm else "Windows CE 2.0 SH3"
    if mobile:
        target = "Windows CE 4.20 ARM"
    print(f"{image_path}: {target}, {checked} ROM imports checked")


if __name__ == "__main__":
    try:
        mobile = sys.argv[1] == "--mobile"
        arm = mobile or sys.argv[1] == "--hpcarm"
        args = sys.argv[2:] if arm else sys.argv[1:]
        check(Path(args[0]), [Path(path) for path in args[1:]], arm, mobile)
    except (OSError, ValueError, struct.error) as error:
        sys.exit(str(error))
