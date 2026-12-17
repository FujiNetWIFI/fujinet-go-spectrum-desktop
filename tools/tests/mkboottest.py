#!/usr/bin/env python3
"""Write the slot-1 boot tests' images (the build runs this: *.rom stays out of git).

  tapeboot.tap  an autorun BASIC program: 10 PRINT "TAPE BOOT OK"
  snapboot.sna  a 48K snapshot showing SNAP BOOT OK, parked in DI: JR $
  cartboot.rom  a 16K cartridge that prints CART BOOT OK and stops
  mounttape.rom a cartridge that points slot 1 at /tapeboot.tap and mounts
                it, as the game lobby mounts a game's client; then prints
                CART MOUNT DONE
  mountcart.rom the same with /cartboot.rom

CONFIG puts each in slot 1. The card boots the cartridge itself; the
desktop loads the tape and the snapshot through FUSE (core/zx/slotboot.c),
also when a cartridge mounts them.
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


class Asm:
    """Just enough of a Z80 assembler: bytes, labels, JR and 16-bit operands by name."""

    def __init__(self):
        self.code = bytearray()
        self.labels = {}
        self.fixups = []

    def emit(self, *data):
        self.code += bytes(data)

    def here(self, name):
        self.labels[name] = len(self.code)

    def word(self, *opcode, to):
        """opcode, then the address of label `to` (or a number)"""
        self.code += bytes(opcode)
        self.fixups.append(("abs", len(self.code), to))
        self.code += b"\0\0"

    def jr(self, opcode, to):
        self.code += bytes([opcode])
        self.fixups.append(("rel", len(self.code), to))
        self.code += b"\0"

    def link(self):
        for kind, at, to in self.fixups:
            target = to if isinstance(to, int) else self.labels[to]
            if kind == "abs":
                self.code[at:at + 2] = target.to_bytes(2, "little")
            else:
                offset = target - (at + 1)
                assert -128 <= offset <= 127, to
                self.code[at] = offset & 0xFF
        return bytes(self.code)


# The card's mailbox, paged in at 2000h (fujinet-firmware pico/zxspectrum/firmware/include/fuji_mailbox.h)
MB_ACKSEQ = 0x2400
MB_REG = 0x2500             # + register: DEVICE 0, CMD 1, NPARAM 2, DATA_RST 5, SEQ 10h
MB_TX = 0x2700
DEVICE_FUJINET = 0x70


def call_begin(asm, command):
    """A FujiBus request's start, as fujinet-lib's fujimail.c makes it"""
    asm.emit(0xAF)                                   # XOR A
    asm.word(0x32, to=MB_REG + 0x05)                 # LD (DATA_RST),A
    asm.emit(0x3E, DEVICE_FUJINET)
    asm.word(0x32, to=MB_REG + 0x00)                 # LD (DEVICE),A
    asm.emit(0x3E, command)
    asm.word(0x32, to=MB_REG + 0x01)                 # LD (CMD),A
    asm.emit(0xAF)
    asm.word(0x32, to=MB_REG + 0x02)                 # LD (NPARAM),A


def call_params(asm, *values):
    """One-byte parameters into the TX stream, then NPARAM"""
    asm.word(0x21, to=MB_TX)                         # LD HL,TX
    for value in values:
        asm.emit(0x36, 1, 0x36, value)               # LD (HL),1 / LD (HL),value
    asm.emit(0x3E, len(values))
    asm.word(0x32, to=MB_REG + 0x02)                 # LD (NPARAM),A


def mount_cartridge(font, path):
    """Slot 1 at path on host slot 1 (SD), read only, then mounted (MOUNT_IMAGE)"""
    asm = Asm()
    asm.emit(0xF3)                                   # DI
    asm.word(0x31, to=0x0000)                        # LD SP,0000h
    asm.word(0x21, to=0x4000)                        # the screen clear, white
    asm.word(0x11, to=0x4001)
    asm.word(0x01, to=0x17FF)
    asm.emit(0x36, 0x00, 0xED, 0xB0)
    asm.word(0x21, to=0x5800)
    asm.word(0x11, to=0x5801)
    asm.word(0x01, to=0x02FF)
    asm.emit(0x36, 0x38, 0xED, 0xB0)
    asm.emit(0x3E, 0x07, 0xD3, 0xFE)                 # white border
    asm.word(0x01, to=0x293B)                        # the mailbox into window slot 2
    asm.emit(0x3E, 0x48, 0xED, 0x79)
    asm.word(0x01, to=0x2A3B)
    asm.emit(0x3E, 0x01, 0xED, 0x79)

    call_begin(asm, 0xE2)                            # SET_DEVICE_FULLPATH
    call_params(asm, 0, 0, 1)                        # slot 1, host slot 1, read
    asm.word(0x21, to="path")                        # LD HL,path
    asm.word(0x11, to=MB_TX)                         # LD DE,TX
    asm.emit(0x06, 0x00)                             # LD B,0: 256 bytes
    asm.here("send")
    asm.emit(0x7E, 0x12, 0x23)                       # LD A,(HL) / LD (DE),A / INC HL
    asm.jr(0x10, "send")                             # DJNZ
    asm.word(0xCD, to="commit")

    call_begin(asm, 0xF8)                            # MOUNT_IMAGE
    call_params(asm, 0, 1)                           # slot 1, read
    asm.word(0xCD, to="commit")

    asm.word(0x21, to="message")                     # print it with the ROM's font
    asm.word(0x11, to=0x4000)
    asm.here("print")
    asm.emit(0x7E, 0xB7)                             # LD A,(HL) / OR A
    asm.jr(0x28, "stop")                             # JR Z,stop
    asm.emit(0xE5, 0xD5, 0x6F, 0x26, 0x00, 0x29, 0x29, 0x29)
    asm.word(0x01, to=0x3C00)
    asm.emit(0x09, 0x06, 0x08)
    asm.here("row")
    asm.emit(0x7E, 0x12, 0x23, 0x14)
    asm.jr(0x10, "row")
    asm.emit(0xD1, 0xE1, 0x23, 0x13)
    asm.jr(0x18, "print")
    asm.here("stop")
    asm.jr(0x18, "stop")

    # The card takes a request when SEQ changes, and answers it in ACKSEQ
    asm.here("commit")
    asm.word(0x3A, to=MB_ACKSEQ)                     # LD A,(ACKSEQ)
    asm.emit(0x3C)                                   # INC A (0 means unused)
    asm.jr(0x20, "seq")
    asm.emit(0x3C)
    asm.here("seq")
    asm.word(0x32, to=MB_REG + 0x10)                 # LD (SEQ),A
    asm.emit(0x47)                                   # LD B,A
    asm.here("ack")
    asm.word(0x3A, to=MB_ACKSEQ)
    asm.emit(0xB8)                                   # CP B
    asm.jr(0x20, "ack")
    asm.emit(0xC9)

    asm.here("message")
    asm.emit(*b"CART MOUNT DONE\0")
    asm.here("path")
    name = path.encode()
    asm.emit(*(name + bytes(256 - len(name))))
    code = asm.link()
    assert len(code) < 0x2000, "the mailbox goes over 2000h-2FFFh"
    rom = bytearray(16 * 1024)
    rom[0:len(code)] = code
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
    (out / "mounttape.rom").write_bytes(mount_cartridge(font, "/tapeboot.tap"))
    (out / "mountcart.rom").write_bytes(mount_cartridge(font, "/cartboot.rom"))


if __name__ == "__main__":
    main()
