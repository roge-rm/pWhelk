#!/usr/bin/env python3
"""Create a private Palm seed database once per handheld. Never reuse a copy."""
import argparse
import os
import secrets
import struct
import time
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("path", type=Path)
args = parser.parse_args()
now = int(time.time()) + 2082844800
header = struct.pack(">32sHH6I4s4sIIH", b"pWhelk Seed", 0, 1, now, now, 0, 0, 0, 0,
                     b"Seed", b"PWlk", 2, 0, 1)
record = struct.pack(">IIH", 88, 1, 0) + secrets.token_bytes(32)
with os.fdopen(os.open(args.path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "wb") as f:
    f.write(header + record)
