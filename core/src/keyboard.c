/*
 * keyboard.c -- the Keyboard window's layouts, one per keyboard style, with
 * each model's own legends (zxsession.h).
 *
 * The keys, their widths and every legend come from the photos of the real
 * keyboards (fujinet-go-all/controllers-port/DESIGN-spectrum.md and
 * reference/spectrum/legends.json), turned into core/src/keyboard_legends.c by
 * tools/skins/legends2c.py. This file lays them out: rows top to bottom, a
 * key's pitch 1.0 wide, and on the 48K's rubber keyboard each row taller, for
 * the plate's legends above and below the keys.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <string.h>

#include "session_internal.h"
#include "keyboard_legends.h"

#define MAX_CAPS 72
#define KEY 0.9f                  /* a key's face; the rest of the pitch is gap */

typedef struct {
    zx_keycap caps[MAX_CAPS];
    int n;
    float w, h;
    zx_kbd_part parts[4];
    int nparts;
    int built;
} built_style;

static built_style g_styles[ZX_KBD_COUNT];

int zx_keyboard_style_for(int machine)
{
    switch (machine)
    {
    case ZX_MACHINE_16K:
    case ZX_MACHINE_48K: return ZX_KBD_RUBBER;
    case ZX_MACHINE_PLUS:
    case ZX_MACHINE_128K: return ZX_KBD_PLUS;
    case ZX_MACHINE_PLUS2: return ZX_KBD_PLUS2;
    default: return ZX_KBD_PLUS3;
    }
}

void zx_keyboard_colours(int style, uint32_t *body, uint32_t *plate, uint32_t *key,
                         uint32_t *key_edge, uint32_t *key_text)
{
    const zx_kbd_palette *p = zx_kbd_palette_for(style);
    if (body) *body = p->body;
    if (plate) *plate = p->plate;
    if (key) *key = p->key;
    if (key_edge) *key_edge = p->key_edge;
    if (key_text) *key_text = p->key_text;
}

uint32_t zx_ink_rgb(int style, int ink)
{
    const zx_kbd_palette *p = zx_kbd_palette_for(style);
    if (ink < 0 || ink > ZX_INK_WHITE_ON_BLACK)
        ink = ZX_INK_TEXT;
    return p->inks[ink];
}

static void build(int style)
{
    built_style *b = &g_styles[style];
    int count = 0;
    const zx_kbd_entry *e = zx_kbd_entries(style, &count);
    const zx_kbd_palette *p = zx_kbd_palette_for(style);
    const float pitch_y = p->row_pitch;
    const float top = p->top;
    float maxx = 0.0f;
    int maxrow = 0;

    b->n = 0;
    for (int i = 0; i < count && b->n < MAX_CAPS; i++)
    {
        zx_keycap *c = &b->caps[b->n++];
        memset(c, 0, sizeof *c);
        c->main = e[i].main;
        c->keyword = e[i].keyword;
        c->symbol = e[i].symbol;
        c->above = e[i].above;
        c->below = e[i].below;
        c->above_ink = e[i].above_ink;
        c->below_ink = e[i].below_ink;
        c->target = e[i].t1 >= 0 ? e[i].t1 : -1;
        c->target2 = e[i].t2 >= 0 ? e[i].t2 : -1;
        c->latch = e[i].latch;
        c->main_ink = e[i].main_ink;
        c->symbol_ink = e[i].symbol_ink;
        c->colour = e[i].colour;
        c->colour_ink = e[i].colour_ink;
        c->block = e[i].block;
        c->stacked = e[i].stacked;
        c->join = e[i].join;
        c->x = p->left + e[i].x + (1.0f - KEY) / 2;
        c->y = top + (float)e[i].row * pitch_y + p->key_offset;
        c->w = e[i].w - (1.0f - KEY);
        c->h = p->key_h;
        if (e[i].x + e[i].w > maxx)
            maxx = e[i].x + e[i].w;
        if (e[i].row > maxrow)
            maxrow = e[i].row;
    }
    /* the L-shaped ENTER: the stem reaches down into its foot */
    for (int i = 0; i < b->n; i++)
    {
        zx_keycap *c = &b->caps[i];
        if (c->join >= 0 && c->join < b->n && b->caps[c->join].y > c->y)
            c->h = b->caps[c->join].y + 0.02f - c->y;
    }
    b->w = p->left + maxx + p->right;
    b->h = top + (float)(maxrow + 1) * pitch_y + p->bottom;
    b->nparts = 0;
    b->parts[b->nparts++] = (zx_kbd_part){0, "", 0.0f, 0.0f, b->w, b->h, 0.0f};
    b->parts[b->nparts++] = (zx_kbd_part){1, p->badge, p->left, 0.15f, b->w - p->left - p->right,
                                          top - 0.3f, 0.0f};
    if (p->rainbow_w > 0.0f)
        b->parts[b->nparts++] = (zx_kbd_part){3, "", b->w - p->rainbow_from_right,
                                              b->h - p->rainbow_h, p->rainbow_w, p->rainbow_h,
                                              p->rainbow_lean};
    b->built = 1;
}

static built_style *style_get(int style)
{
    if (style < 0 || style >= ZX_KBD_COUNT)
        style = ZX_KBD_RUBBER;
    if (!g_styles[style].built)
        build(style);
    return &g_styles[style];
}

const zx_keycap *zxsession_keyboard_layout(int style, int *n, float *width, float *height)
{
    built_style *b = style_get(style);
    if (n) *n = b->n;
    if (width) *width = b->w;
    if (height) *height = b->h;
    return b->caps;
}

const zx_kbd_part *zxsession_keyboard_parts(int style, int *n)
{
    built_style *b = style_get(style);
    if (n) *n = b->nparts;
    return b->parts;
}

int zxsession_keyboard_hit(int style, float x, float y)
{
    built_style *b = style_get(style);
    for (int i = b->n - 1; i >= 0; i--)
    {
        const zx_keycap *c = &b->caps[i];
        if (x >= c->x && x < c->x + c->w && y >= c->y && y < c->y + c->h)
            return i;
    }
    return -1;
}

void zxsession_keycap_press(zxsession *s, const zx_keycap *cap, int down)
{
    if (!cap)
        return;
    if (cap->target >= 0)
        zxsession_pointer_press(s, cap->target, down);
    if (cap->target2 >= 0)
        zxsession_pointer_press(s, cap->target2, down);
}
