#!/usr/bin/env python3
"""Write the slot-1 boot tests' images (the build runs this: *.rom stays out of git).

  tapeboot.tap  an autorun BASIC program: 10 PRINT "TAPE BOOT OK"
  snapboot.sna  a 48K snapshot showing SNAP BOOT OK, parked in DI: JR $
  cartboot.rom  a 16K cartridge that prints CART BOOT OK and stops

CONFIG puts each in slot 1. The card boots the cartridge itself; the
desktop loads the tape and the snapshot through FUSE (core/zx/slotboot.c).
The text uses the 48 ROM's font, which the headless harness reads back.

    python3 tools/tests/mkboottest.py --rom third_party/fuse/roms/48.rom --out DIR
"""

import argparse
import pathlib

ROOT = pathlib.Path(__file__).resolve().parents[2]


def tap_block(flag, data):
    body = bytes([flag]) + data
    chk = 0
    for b in body:
        chk ^= b
    body += bytes([chk])
    return len(body).to_bytes(2, "little") + body


def tape():
    # 10 PRINT "TAPE BOOT OK"
    line = bytes([0xF5]) + b'"TAPE BOOT OK"' + b"\r"
    prog = (10).to_bytes(2, "big") + len(line).to_bytes(2, "little") + line
    header = (bytes([0]) + b"tapeboot  " + len(prog).to_bytes(2, "little")
              + (10).to_bytes(2, "little") + len(prog).to_bytes(2, "little"))
    return tap_block(0x00, header) + tap_block(0xFF, prog)


def draw(ram, font, row, col, text):
    """Text into the screen (row 0-23, col 0-31) of `ram` (4000h on), the ROM's glyphs."""
    for i, ch in enumerate(text):
        glyph = font[(ord(ch) - 32) * 8:(ord(ch) - 32) * 8 + 8]
        for k in range(8):
            y = row * 8 + k
            ram[((y & 0xC0) << 5) | ((y & 7) << 8) | ((y & 0x38) << 2) | (col + i)] = glyph[k]


def snapshot(font):
    ram = bytearray(48 * 1024)                       # 4000h-FFFFh
    for a in range(0x1800, 0x1B00):
        ram[a] = 0x38                                # black on white
    draw(ram, font, 0, 0, "SNAP BOOT OK")
    code = 0x8000
    ram[code - 0x4000:code - 0x4000 + 3] = bytes([0xF3, 0x18, 0xFE])   # DI; JR $
    sp = 0xFF00
    ram[sp - 0x4000:sp - 0x4000 + 2] = code.to_bytes(2, "little")      # RETN pops PC
    header = bytearray(27)
    header[0] = 0x3F                                 # I
    header[15:17] = (0x5C3A).to_bytes(2, "little")   # IY
    header[19] = 0                                   # IFF2 off
    header[23:25] = sp.to_bytes(2, "little")
    header[25] = 1                                   # IM 1
    header[26] = 7                                   # white border
    return bytes(header) + bytes(ram)


def cartridge(font):
    msg_at = 0x46
    code = bytes([
        0xF3,                   # 0000 DI
        0x31, 0x00, 0x00,       # 0001 LD SP,0000h
        0x21, 0x00, 0x40,       # 0004 LD HL,4000h
        0x11, 0x01, 0x40,       # 0007 LD DE,4001h
        0x01, 0xFF, 0x17,       # 000A LD BC,17FFh
        0x36, 0x00,             # 000D LD (HL),0
        0xED, 0xB0,             # 000F LDIR
        0x21, 0x00, 0x58,       # 0011 LD HL,5800h
        0x11, 0x01, 0x58,       # 0014 LD DE,5801h
        0x01, 0xFF, 0x02,       # 0017 LD BC,02FFh
        0x36, 0x38,             # 001A LD (HL),38h
        0xED, 0xB0,             # 001C LDIR
        0x3E, 0x07,             # 001E LD A,7
        0xD3, 0xFE,             # 0020 OUT (FEh),A
        0x21, msg_at, 0x00,     # 0022 LD HL,msg
        0x11, 0x00, 0x40,       # 0025 LD DE,4000h
        0x7E,                   # 0028 loop: LD A,(HL)
        0xB7,                   # 0029 OR A
        0x28, 0xFE,             # 002A JR Z,$
        0xE5,                   # 002C PUSH HL
        0xD5,                   # 002D PUSH DE
        0x6F,                   # 002E LD L,A
        0x26, 0x00,             # 002F LD H,0
        0x29, 0x29, 0x29,       # 0031 ADD HL,HL x3
        0x01, 0x00, 0x3C,       # 0034 LD BC,3C00h (the font, as in the ROM)
        0x09,                   # 0037 ADD HL,BC
        0x06, 0x08,             # 0038 LD B,8
        0x7E,                   # 003A row: LD A,(HL)
        0x12,                   # 003B LD (DE),A
        0x23,                   # 003C INC HL
        0x14,                   # 003D INC D
        0x10, 0xFA,             # 003E DJNZ row
        0xD1,                   # 0040 POP DE
        0xE1,                   # 0041 POP HL
        0x23,                   # 0042 INC HL
        0x13,                   # 0043 INC DE
        0x18, 0xE2,             # 0044 JR loop
    ])
    assert len(code) == msg_at
    rom = bytearray(16 * 1024)
    rom[0:len(code)] = code
    msg = b"CART BOOT OK\0"
    rom[msg_at:msg_at + len(msg)] = msg
    rom[0x3D00:0x4000] = font                        # where the ROM keeps it
    return bytes(rom)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--rom", default=str(ROOT / "third_party/fuse/roms/48.rom"))
    ap.add_argument("--out", required=True)
    a = ap.parse_args()
    font = pathlib.Path(a.rom).read_bytes()[0x3D00:0x4000]
    out = pathlib.Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    (out / "tapeboot.tap").write_bytes(tape())
    (out / "snapboot.sna").write_bytes(snapshot(font))
    (out / "cartboot.rom").write_bytes(cartridge(font))


if __name__ == "__main__":
    main()
