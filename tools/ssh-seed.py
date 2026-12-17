#!/usr/bin/env python3
"""Create a fresh pWhelk seed on a trusted computer."""

import argparse
import os
import secrets
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', nargs='?', type=Path, default=Path('ssh-seed.bin'))
    options = parser.parse_args()
    flags = os.O_WRONLY | os.O_CREAT | os.O_EXCL
    with os.fdopen(os.open(options.output, flags, 0o600), 'wb') as destination:
        destination.write(secrets.token_bytes(64))


if __name__ == '__main__':
    main()
