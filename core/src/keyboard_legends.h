/*
 * keyboard_legends.h -- the keyboards' keys and legends as the photos show
 * them, generated into keyboard_legends.c by tools/skins/legends2c.py from
 * fujinet-go-all/controllers-port/reference/spectrum/legends.json (a copy is
 * kept in tools/skins/legends.json).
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
} zx_kbd_entry;

typedef struct {
    uint32_t body, plate, key, key_edge, key_text;
    float left, top, bottom;    /* margins, in key pitches */
    float row_pitch;            /* 1.0, more where the plate has legends between rows */
    float key_offset, key_h;    /* the key face within its row */
    const char *badge;          /* "ZX Spectrum", "ZX Spectrum +2" */
} zx_kbd_palette;

const zx_kbd_entry *zx_kbd_entries(int style, int *count);
const zx_kbd_palette *zx_kbd_palette_for(int style);

#endif
