#!/usr/bin/env python3
"""legends2c.py legends.json palettes.json keyboard_legends.c -- the Keyboard
window's keys.

legends.json is the design file's machine-readable half, copied verbatim from
fujinet-go-all/controllers-port/reference/spectrum/legends.json (see
DESIGN-spectrum.md section 4): for each style ("rubber", "plus", "plus2",
"plus3") a list of keys, each {"row" (1 the top), "x", "w", "main", "keyword",
"symbol", "above", "below", "above_ink", "below_ink", "matrix"} and, where the
photo shows them, "symbol_ink", "colour" + "colour_ink" (a digit's colour
name), "block" (its graphic block: TL, TR, TOP, BR, RIGHT, TL+BR, TL+TR+BR,
BLANK?), "stack" and "note". "matrix" names the Spectrum keys the key closes:
"Q", "CAPS SHIFT", "ENTER", or two joined by "+" ("CAPS+0", "SYM+O").

palettes.json holds each style's colours (the design's draw values) and the
window's geometry.

Copyright (C) 2026 Thomas Cherryhomes
SPDX-License-Identifier: GPL-3.0-or-later
"""

import json
import sys

ROWS = [
    ["CAPS SHIFT", "Z", "X", "C", "V"],
    ["A", "S", "D", "F", "G"],
    ["Q", "W", "E", "R", "T"],
    ["1", "2", "3", "4", "5"],
    ["0", "9", "8", "7", "6"],
    ["P", "O", "I", "U", "Y"],
    ["ENTER", "L", "K", "J", "H"],
    ["SPACE", "SYMBOL SHIFT", "M", "N", "B"],
]
ALIAS = {"CAPS": "CAPS SHIFT", "SYM": "SYMBOL SHIFT", "SYMBOL": "SYMBOL SHIFT",
         "BREAK": "SPACE"}
# zx_ink
INKS = {"": 0, "white": 0, "text": 0, "red": 1, "green": 2, "blue": 3, "magenta": 4,
        "cyan": 5, "yellow": 6, "black_on_white": 7, "white_on_black": 8}
INK_NAMES = ["red", "green", "blue", "magenta", "cyan", "yellow", "black_on_white",
             "white_on_black"]
STYLES = ["rubber", "plus", "plus2", "plus3"]
LATCH = {"CAPS LOCK", "EXTEND MODE", "GRAPH", "TRUE VIDEO", "INV. VIDEO", "INV VIDEO"}
# ZX_BLOCK_TL 1, TR 2, BL 4, BR 8, EMPTY 16
BLOCKS = {"": 0, "TL": 1, "TR": 2, "TOP": 3, "BR": 8, "RIGHT": 10, "TL+BR": 9,
          "TL+TR+BR": 11}
ARROWS = {"ARROW LEFT": "←", "ARROW RIGHT": "→", "ARROW UP": "↑",
          "ARROW DOWN": "↓"}
# Two-line key tops, as the keys print them.
TWO_LINES = {"CAPS SHIFT": "CAPS\nSHIFT", "SYMBOL SHIFT": "SYMBOL\nSHIFT",
             "TRUE VIDEO": "TRUE\nVIDEO", "INV VIDEO": "INV.\nVIDEO",
             "EXTEND MODE": "EXTEND\nMODE", "CAPS LOCK": "CAPS\nLOCK"}


def target(name):
    name = name.strip().upper()
    name = ALIAS.get(name, name)
    for r, row in enumerate(ROWS):
        for k, key in enumerate(row):
            if key == name:
                return r * 5 + k
    raise SystemExit(f"legends2c: unknown matrix key {name!r}")


def text(s):
    s = (s or "").strip()
    return ARROWS.get(s, s)


def cstr(s):
    if not s:
        return "NULL"
    out = []
    for c in s:
        if c == "\\":
            out.append("\\\\")
        elif c == '"':
            out.append('\\"')
        elif c == "\n":
            out.append("\\n")
        elif ord(c) < 128:
            out.append(c)
        else:
            out.append("".join(f"\\x{b:02x}" for b in c.encode()) + '""')
    return '"' + "".join(out) + '"'


def ink(name, what):
    name = (name or "").strip().lower()
    if name not in INKS:
        raise SystemExit(f"legends2c: unknown ink {name!r} on {what}")
    return INKS[name]


def keys_of(style, entries):
    base = min(e["row"] for e in entries)
    out = []
    enter = []
    for i, e in enumerate(entries):
        what = f"{style} {e.get('main')!r}"
        parts = [p for p in e.get("matrix", "").split("+") if p.strip()]
        if not parts:
            raise SystemExit(f"legends2c: {what} has no matrix")
        main = text(e.get("main"))
        above, below = text(e.get("above")), text(e.get("below"))
        above_ink = ink(e.get("above_ink"), what)
        main_ink = 0
        if main == "ENTER (stem)":
            main = ""
        if parts == ["ENTER"] and style != "rubber":
            enter.append(i)
        if main == "SPACE":
            if style == "rubber":       # BREAK small over SPACE, both on the key top
                main, above = "BREAK\nSPACE", ""
            else:                       # a plain bar, no legend
                main = ""
        elif main == "SYMBOL SHIFT" and style in ("plus2", "plus3"):
            main = "SYMB\nSHIFT"
        elif main in TWO_LINES:
            main = TWO_LINES[main]
        if style == "rubber" and parts == ["SYMBOL SHIFT"]:
            main_ink = INKS["red"]
        if (e.get("colour_ink") or "").lower() == "black":   # BLACK over 0: a black chip
            colour_ink = INKS["white_on_black"]
        else:
            colour_ink = ink(e.get("colour_ink"), what)
        block = e.get("block", "") or ""
        if block == "BLANK?":           # key 8: the photos disagree; the design's call
            block_bits = 15 if style == "rubber" else 16
        elif block in BLOCKS:
            block_bits = BLOCKS[block]
        else:
            raise SystemExit(f"legends2c: unknown block {block!r} on {what}")
        out.append({
            "row": e["row"] - base, "x": float(e["x"]), "w": float(e["w"]),
            "main": main, "keyword": text(e.get("keyword")), "symbol": text(e.get("symbol")),
            "above": above, "below": below, "above_ink": above_ink,
            "below_ink": ink(e.get("below_ink"), what),
            "t1": target(parts[0]), "t2": target(parts[1]) if len(parts) > 1 else -1,
            "latch": 1 if (e.get("main") or "").upper() in LATCH else 0,
            "main_ink": main_ink, "symbol_ink": ink(e.get("symbol_ink"), what),
            "colour": text(e.get("colour")), "colour_ink": colour_ink, "block": block_bits,
            "stacked": 1 if style == "plus" else 0, "join": -1,
        })
    if enter:
        if len(enter) != 2:
            raise SystemExit(f"legends2c: {style} ENTER has {len(enter)} pieces, not 2")
        out[enter[0]]["join"], out[enter[1]]["join"] = enter[1], enter[0]
    return out


def hexval(s):
    return int(s, 16)


def main():
    src, pal_src, dst = sys.argv[1], sys.argv[2], sys.argv[3]
    data = json.load(open(src, encoding="utf-8"))
    pal = json.load(open(pal_src, encoding="utf-8"))
    out = ["/* Generated by tools/skins/legends2c.py from legends.json and palettes.json",
           " * -- do not edit. */",
           '#include "keyboard_legends.h"', "", "#include <stddef.h>", ""]
    for style in STYLES:
        out.append(f"static const zx_kbd_entry k_{style}[] = {{")
        for k in keys_of(style, data[style]):
            out.append("    {%d, %.3ff, %.3ff, %s, %s, %s, %s, %s, %d, %d, %d, %d, %d, "
                       "%d, %d, %s, %d, %d, %d, %d}," % (
                           k["row"], k["x"], k["w"], cstr(k["main"]), cstr(k["keyword"]),
                           cstr(k["symbol"]), cstr(k["above"]), cstr(k["below"]),
                           k["above_ink"], k["below_ink"], k["t1"], k["t2"], k["latch"],
                           k["main_ink"], k["symbol_ink"], cstr(k["colour"]),
                           k["colour_ink"], k["block"], k["stacked"], k["join"]))
        out.append("};")
        out.append("")
    out.append("static const zx_kbd_palette k_palettes[] = {")
    for style in STYLES:
        p = pal[style]
        inks = ", ".join("0x%06X" % hexval(p["inks"][n]) for n in INK_NAMES)
        rb = p.get("rainbow")
        rainbow = ("%.3ff, %.3ff, %.3ff, %.3ff" % (rb["x_from_right"], rb["w"], rb["h"], rb["lean"])
                   if rb else "0.0f, 0.0f, 0.0f, 0.0f")
        out.append("    {0x%06X, 0x%06X, 0x%06X, 0x%06X, 0x%06X, {0x%06X, %s},\n"
                   "     %.3ff, %.3ff, %.3ff, %.3ff, %.3ff, %.3ff, %.3ff, %s, %s}," % (
                       hexval(p["body"]), hexval(p["plate"]), hexval(p["key"]),
                       hexval(p["key_edge"]), hexval(p["key_text"]), hexval(p["key_text"]),
                       inks, p["left"], p["right"], p["top"], p["bottom"], p["row_pitch"],
                       p["key_offset"], p["key_h"], cstr(p["badge"]), rainbow))
    out.append("};")
    out.append("")
    out.append("const zx_kbd_entry *zx_kbd_entries(int style, int *count)")
    out.append("{")
    out.append("    switch (style)")
    out.append("    {")
    for i, style in enumerate(STYLES):
        out.append(f"    case {i}: *count = (int)(sizeof k_{style} / sizeof k_{style}[0]); "
                   f"return k_{style};")
    out.append("    default: *count = 0; return NULL;")
    out.append("    }")
    out.append("}")
    out.append("")
    out.append("const zx_kbd_palette *zx_kbd_palette_for(int style)")
    out.append("{")
    out.append(f"    return &k_palettes[style >= 0 && style < {len(STYLES)} ? style : 0];")
    out.append("}")
    open(dst, "w", encoding="utf-8").write("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
