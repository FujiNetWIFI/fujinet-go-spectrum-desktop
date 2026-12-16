/*
 * keyboard_legends.h -- the keyboards' keys and legends as the photos show
 * them, generated into keyboard_legends.c by tools/skins/legends2c.py from
 * fujinet-go-all/controllers-port/reference/spectrum/legends.json (a copy is
 * kept in tools/skins/legends.json) and tools/skins/palettes.json.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef ZX_KEYBOARD_LEGENDS_H
#define ZX_KEYBOARD_LEGENDS_H

#include <stdint.h>

typedef struct {
    int row;                    /* 0 the top row */
    float x, w;                 /* in key pitches from the left */
    const char *main, *keyword, *symbol, *above, *below;
    int above_ink, below_ink;   /* zx_ink */
    int t1, t2;                 /* ZX_TARGET_KEY()s, -1 none */
    int latch;
    int main_ink, symbol_ink;   /* zx_ink */
    const char *colour;         /* a digit's colour name */
    int colour_ink;
    int block;                  /* ZX_BLOCK_* bits */
    int stacked;                /* the legends sit on the key over a dish */
    int join;                   /* the entry this one makes one key with, -1 */
} zx_kbd_entry;

typedef struct {
    uint32_t body, plate, key, key_edge, key_text;
    uint32_t inks[9];           /* zx_ink order: TEXT, RED, ... WHITE_ON_BLACK */
    float left, right, top, bottom;   /* margins, in key pitches */
    float row_pitch;            /* 1.0, more where the plate has legends between rows */
    float key_offset, key_h;    /* the key face within its row */
    const char *badge;          /* "ZX Spectrum", "sinclair" */
    float rainbow_from_right, rainbow_w, rainbow_h, rainbow_lean;   /* w 0: none */
} zx_kbd_palette;

const zx_kbd_entry *zx_kbd_entries(int style, int *count);
const zx_kbd_palette *zx_kbd_palette_for(int style);

#endif
