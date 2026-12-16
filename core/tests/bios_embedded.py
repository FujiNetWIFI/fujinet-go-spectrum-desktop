#!/usr/bin/env python3
"""Assert that a frontend executable carries the Spectrum's ROMs.

The ROMs (FUSE's roms/, embedded with Amstrad's permission: COMPLIANCE.md)
are compiled into every frontend, so each of the nine images the seven models
use must be found whole in the binary.

usage: bios_embedded.py <binary> <rom-dir>
"""

import sys
from pathlib import Path

ROMS = ("48.rom", "128-0.rom", "128-1.rom", "plus2-0.rom", "plus2-1.rom",
        "plus3-0.rom", "plus3-1.rom", "plus3-2.rom", "plus3-3.rom")


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    binary = Path(sys.argv[1]).read_bytes()
    romdir = Path(sys.argv[2])
    missing = [n for n in ROMS if (romdir / n).read_bytes() not in binary]
    for n in missing:
        print(f"FAIL: {n} is not embedded in {sys.argv[1]}")
    if missing:
        return 1
    print(f"bios_embedded: all {len(ROMS)} ROM images embedded")
    return 0


if __name__ == "__main__":
    sys.exit(main())
