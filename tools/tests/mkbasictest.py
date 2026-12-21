#!/usr/bin/env python3
"""Write the files the card's BASIC % statement tests put on FujiNet's SD (the build runs this).

  hello.txt     40 bytes, three lines ending CR LF, LF and CR LF
  copy.txt      20 lines in 620 bytes: %cp moves it in 256-byte steps
  long.txt      60 lines: %type stops at scroll? and BREAK ends it
  big.bin       5000 bytes, not text
  test.json     {"nested":{"word":"SPECTRUM"}} and more
  run.tap       10 PRINT "LOADED" / 20 STOP, starts at line 10
  plain.tap     10 PRINT "SAVED", no autostart
  bad.tap       CODE 40000,40 (hello.txt's bytes) with a wrong checksum
  short.tap     the same, cut off inside its data block
  hugeprog.tap  a 47,610-byte program: too big for a 48K

    python3 tools/tests/mkbasictest.py --out DIR
"""

import argparse
import json
import pathlib

PRINT, STOP, REM = 0xF5, 0xE2, 0xEA
HELLO = b"HELLO FROM THE SD\r\nLINE TWO\nLINE THREE\r\n"


def tap_block(flag, data):
    body = bytes([flag]) + data
    chk = 0
    for byte in body:
        chk ^= byte
    body += bytes([chk])
    return len(body).to_bytes(2, "little") + body


def tap_header(kind, name, length, param1, param2):
    return tap_block(0, bytes([kind]) + name.encode().ljust(10)
                     + length.to_bytes(2, "little") + param1.to_bytes(2, "little")
                     + param2.to_bytes(2, "little"))


def program(lines):
    out = b""
    for number, body in lines:
        body += b"\r"
        out += number.to_bytes(2, "big") + len(body).to_bytes(2, "little") + body
    return out


def program_tap(name, lines, start=0x8000):
    prog = program(lines)
    return tap_header(0, name, len(prog), start, len(prog)) + tap_block(0xFF, prog)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--out", required=True)
    out = pathlib.Path(parser.parse_args().out)
    out.mkdir(parents=True, exist_ok=True)

    code = tap_header(3, "code", len(HELLO), 40000, 0x8000) + tap_block(0xFF, HELLO)
    files = {
        "hello.txt": HELLO,
        "copy.txt": b"".join(b"COPY LINE %02d ABCDEFGHIJKLMNOP\r\n" % line for line in range(1, 21)),
        "long.txt": b"".join(b"LONG LINE %02d\r\n" % line for line in range(60)),
        "big.bin": bytes((pos * 7 + 3) & 0xFF for pos in range(5000)),
        "test.json": json.dumps({"name": "FUJINET", "count": 42, "nested": {"word": "SPECTRUM"}},
                                separators=(",", ":")).encode(),
        "run.tap": program_tap("run", [(10, bytes([PRINT]) + b'"LOADED"'), (20, bytes([STOP]))],
                               start=10),
        "plain.tap": program_tap("plain", [(10, bytes([PRINT]) + b'"SAVED"')]),
        "bad.tap": code[:-1] + bytes([code[-1] ^ 1]),
        "short.tap": code[:30],
        "hugeprog.tap": program_tap("huge", [(line, bytes([REM]) + b"X" * 201) for line in range(1, 231)]),
    }
    for name, data in files.items():
        (out / name).write_bytes(data)


if __name__ == "__main__":
    main()
