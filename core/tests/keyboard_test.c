/*
 * keyboard_test -- the Keyboard window's layouts (core/src/keyboard.c,
 * keyboard_legends.c) for the four styles: the key counts (the rubber 40; the
 * Plus, +2 and +3 59 caps: 58 keys and the ENTER's stem), all 40 matrix keys
 * reachable, the two-key caps' second target (DELETE = CAPS+0, EXTEND MODE =
 * CAPS+SYMBOL, the arrows, ; " , .), the latched keys, the L-shaped ENTER's
 * join, spot checks of the legends against tools/skins/legends.json, the hit
 * test at each cap's middle, the inks and palettes, the style for each model,
 * the parts (the rainbow on the rubber and Plus keyboards only), and a cap
 * pressed on a running machine (both its keys, the stem and foot together).
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "zxsession.h"
#include "test_tmpdir.h"

static int failures;
static void check(int ok, const char *what)
{
    if (!ok)
    {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static const char *const style_name[ZX_KBD_COUNT] = {"rubber", "plus", "plus2", "plus3"};

#define CAPS ZX_TARGET_CAPS_SHIFT
#define SYM  ZX_TARGET_SYMBOL_SHIFT
#define KEY(r, c) ZX_TARGET_KEY(r, c)

static const zx_keycap *by_main(int style, const char *main, int nth)
{
    int n;
    const zx_keycap *c = zxsession_keyboard_layout(style, &n, NULL, NULL);
    for (int i = 0; i < n; i++)
        if (c[i].main && !strcmp(c[i].main, main) && nth-- == 0)
            return &c[i];
    return NULL;
}

static int str_is(const char *a, const char *b)
{
    return a ? (b && !strcmp(a, b)) : !b;
}

/* a cap's targets, either order */
static int pair_is(const zx_keycap *c, int a, int b)
{
    return c && ((c->target == a && c->target2 == b) || (c->target == b && c->target2 == a));
}

static int overlap(const zx_keycap *a, const zx_keycap *b)
{
    const float e = 0.001f;
    return a->x + e < b->x + b->w && b->x + e < a->x + a->w && a->y + e < b->y + b->h &&
           b->y + e < a->y + a->h;
}

static void one_style(int style)
{
    char what[200];
    int n, np;
    float w, h;
    const zx_keycap *c = zxsession_keyboard_layout(style, &n, &w, &h);
    const zx_kbd_part *p = zxsession_keyboard_parts(style, &np);
    const char *sn = style_name[style];
    int reach_single[ZX_KEY_TARGETS] = {0}, reach_any[ZX_KEY_TARGETS] = {0};

    snprintf(what, sizeof what, "%s: a layout (%d caps, %.1f x %.1f)", sn, n, w, h);
    check(c && w > 12 && h > 4, what);
    snprintf(what, sizeof what, "%s: %d caps", sn, n);
    check(n == (style == ZX_KBD_RUBBER ? 40 : 59), what);

    for (int i = 0; i < n; i++)
    {
        int joined = c[i].join >= 0;
        snprintf(what, sizeof what, "%s: cap %d (%s) is inside the window", sn, i, c[i].main ? c[i].main : "-");
        check(c[i].x >= 0 && c[i].y >= 0 && c[i].x + c[i].w <= w + 0.001f &&
              c[i].y + c[i].h <= h + 0.001f && c[i].w > 0.5f && c[i].h > 0.3f, what);
        snprintf(what, sizeof what, "%s: cap %d (%s) has a valid target", sn, i, c[i].main ? c[i].main : "-");
        check(c[i].target >= 0 && c[i].target < ZX_KEY_TARGETS &&
              (c[i].target2 == -1 || (c[i].target2 >= 0 && c[i].target2 < ZX_KEY_TARGETS)), what);
        if (c[i].target >= 0 && c[i].target < ZX_KEY_TARGETS)
        {
            reach_any[c[i].target] = 1;
            if (c[i].target2 < 0)
                reach_single[c[i].target] = 1;
        }
        if (c[i].target2 >= 0 && c[i].target2 < ZX_KEY_TARGETS)
            reach_any[c[i].target2] = 1;
        check(c[i].target2 != c[i].target, "a cap's two targets differ");
        /* a two-key cap closes a shift and a key (or CAPS with SYMBOL) */
        if (c[i].target2 >= 0)
            check(c[i].target == CAPS || c[i].target == SYM, "a two-key cap starts with a shift");
        snprintf(what, sizeof what, "%s: cap %d (%s) is hit from its middle", sn, i, c[i].main ? c[i].main : "-");
        check(zxsession_keyboard_hit(style, c[i].x + c[i].w / 2, c[i].y + c[i].h / 2) == i, what);
        snprintf(what, sizeof what, "%s: cap %d (%s) is hit just inside each corner", sn, i, c[i].main ? c[i].main : "-");
        check(zxsession_keyboard_hit(style, c[i].x + 0.02f, c[i].y + 0.02f) == i &&
              zxsession_keyboard_hit(style, c[i].x + c[i].w - 0.02f, c[i].y + 0.02f) == i, what);
        if (joined)
        {
            int o = c[i].join;
            check(o >= 0 && o < n && c[o].join == i, "a join is mutual");
            check(o >= 0 && o < n && c[o].target == c[i].target && c[o].target2 == c[i].target2,
                  "joined caps are one key");
        }
        for (int j = 0; j < i; j++)
        {
            if (c[i].join == j)
                continue;
            snprintf(what, sizeof what, "%s: caps %d (%s) and %d (%s) do not overlap", sn, i,
                     c[i].main ? c[i].main : "-", j, c[j].main ? c[j].main : "-");
            check(!overlap(&c[i], &c[j]), what);
        }
        /* a cap's legends: a stacked layout (Plus, 128) is one style */
        check(c[i].stacked == (style == ZX_KBD_PLUS), "stacked legends on the Plus keyboard only");
        check(c[i].latch == 0 || c[i].latch == 1, "latch is a flag");
        check(c[i].above_ink >= 0 && c[i].above_ink <= ZX_INK_WHITE_ON_BLACK &&
              c[i].below_ink >= 0 && c[i].below_ink <= ZX_INK_WHITE_ON_BLACK &&
              c[i].main_ink >= 0 && c[i].main_ink <= ZX_INK_WHITE_ON_BLACK &&
              c[i].symbol_ink >= 0 && c[i].symbol_ink <= ZX_INK_WHITE_ON_BLACK &&
              c[i].colour_ink >= 0 && c[i].colour_ink <= ZX_INK_WHITE_ON_BLACK, "inks are zx_ink");
    }
    {
        int all = 1, single = 1;
        for (int t = 0; t < ZX_KEY_TARGETS; t++)
        {
            snprintf(what, sizeof what, "%s: %s has a cap of its own", sn,
                     zx_key_name(t / ZX_KEY_COLS, t % ZX_KEY_COLS));
            check(reach_single[t], what);
            all &= reach_any[t];
            single &= reach_single[t];
        }
        check(all && single, "all 40 matrix keys reachable, each by a one-key cap");
    }

    /* the pointer: outside, and in the gap between neighbours */
    check(zxsession_keyboard_hit(style, -1, -1) == -1 && zxsession_keyboard_hit(style, w + 1, h + 1) == -1,
          "nothing outside the window");
    {
        int found_gap = 0, bad = 0;
        for (int i = 0; i + 1 < n; i++)
            if (c[i + 1].y == c[i].y && c[i + 1].x > c[i].x + c[i].w && c[i].join < 0 && c[i + 1].join < 0)
            {
                float gx = (c[i].x + c[i].w + c[i + 1].x) / 2, gy = c[i].y + c[i].h / 2;
                found_gap++;
                if (zxsession_keyboard_hit(style, gx, gy) != -1)
                    bad++;
            }
        check(found_gap > 5 && !bad, "the gap between two caps is no key");
    }

    /* the parts: the body, the badge, the rainbow where the style has one */
    snprintf(what, sizeof what, "%s: %d parts", sn, np);
    check(p && np == (style == ZX_KBD_RUBBER || style == ZX_KBD_PLUS ? 3 : 2), what);
    if (p && np >= 2)
    {
        check(p[0].kind == 0 && p[0].x == 0 && p[0].y == 0 && p[0].w == w && p[0].h == h,
              "part 0 is the whole body");
        check(p[1].kind == 1 && p[1].label && p[1].label[0] && p[1].w > 5 && p[1].y >= 0 &&
              p[1].y + p[1].h <= c[0].y, "part 1 is the badge strip above the keys");
        {
            const char *want = style == ZX_KBD_RUBBER ? "ZX Spectrum" : style == ZX_KBD_PLUS ? "ZX Spectrum +" : "sinclair";
            snprintf(what, sizeof what, "%s: the badge reads '%s' (%s)", sn, want, p[1].label);
            check(!strcmp(p[1].label, want), what);
        }
    }
    if (p && np == 3)
    {
        check(p[2].kind == 3 && p[2].lean > 0 && p[2].w > 0 && p[2].h > 0 &&
              p[2].x >= 0 && p[2].x + p[2].w <= w + 0.001f && p[2].y >= 0 &&
              p[2].y + p[2].h <= h + 0.001f, "the rainbow's base is inside the body (its slant is clipped to it)");
        check(p[2].y + p[2].h > c[n - 1].y, "and sits at the body's bottom");
    }
    check(zxsession_keyboard_parts(style, NULL) == p, "the part count is optional");
}

static void legends(void)
{
    const zx_keycap *k;

    /* the 48K's rubber keys (tools/skins/legends.json "rubber") */
    k = by_main(ZX_KBD_RUBBER, "Q", 0);
    check(k && str_is(k->keyword, "PLOT") && str_is(k->symbol, "<=") && str_is(k->above, "SIN") &&
          str_is(k->below, "ASN") && k->target == KEY(2, 0) && k->target2 == -1, "rubber Q: PLOT <= SIN ASN");
    check(k && k->above_ink == ZX_INK_GREEN && k->below_ink == ZX_INK_RED && k->symbol_ink == ZX_INK_RED,
          "rubber Q: SIN green, ASN and <= red");
    k = by_main(ZX_KBD_RUBBER, "Z", 0);
    check(k && str_is(k->keyword, "COPY") && str_is(k->symbol, ":") && str_is(k->above, "LN") &&
          str_is(k->below, "BEEP") && k->target == KEY(0, 1), "rubber Z: COPY : LN BEEP");
    k = by_main(ZX_KBD_RUBBER, "X", 0);
    check(k && str_is(k->symbol, "\xc2\xa3") && str_is(k->keyword, "CLEAR"), "rubber X: CLEAR, the pound sign");
    k = by_main(ZX_KBD_RUBBER, "P", 0);
    check(k && str_is(k->keyword, "PRINT") && str_is(k->symbol, "\"") && str_is(k->below, "\xc2\xa9"),
          "rubber P: PRINT \" and the copyright sign");
    k = by_main(ZX_KBD_RUBBER, "N", 0);
    check(k && str_is(k->above, "IN KEY$") && str_is(k->below, "OVER"), "rubber N: IN KEY$ OVER");
    k = by_main(ZX_KBD_RUBBER, "1", 0);
    check(k && str_is(k->symbol, "!") && str_is(k->above, "EDIT") && str_is(k->below, "DEF FN") &&
          str_is(k->colour, "BLUE") && k->colour_ink == ZX_INK_BLUE && k->block == ZX_BLOCK_TR &&
          k->target == KEY(3, 0), "rubber 1: ! EDIT DEF FN, BLUE, the top-right block");
    k = by_main(ZX_KBD_RUBBER, "2", 0);
    check(k && str_is(k->above, "CAPS LOCK") && str_is(k->colour, "RED") && k->block == ZX_BLOCK_TL,
          "rubber 2: CAPS LOCK, RED, the top-left block");
    k = by_main(ZX_KBD_RUBBER, "3", 0);
    check(k && k->block == (ZX_BLOCK_TL | ZX_BLOCK_TR) && str_is(k->colour, "MAGENTA") &&
          k->colour_ink == ZX_INK_MAGENTA, "rubber 3: the top half, MAGENTA");
    k = by_main(ZX_KBD_RUBBER, "4", 0);
    check(k && k->block == ZX_BLOCK_BR && k->colour_ink == ZX_INK_GREEN, "rubber 4: the bottom-right block, green");
    k = by_main(ZX_KBD_RUBBER, "5", 0);
    check(k && k->block == (ZX_BLOCK_TR | ZX_BLOCK_BR) && str_is(k->colour, "CYAN"), "rubber 5: the right half");
    k = by_main(ZX_KBD_RUBBER, "6", 0);
    check(k && k->block == (ZX_BLOCK_TL | ZX_BLOCK_BR) && k->colour_ink == ZX_INK_YELLOW, "rubber 6: TL+BR, yellow");
    k = by_main(ZX_KBD_RUBBER, "7", 0);
    check(k && k->block == (ZX_BLOCK_TL | ZX_BLOCK_TR | ZX_BLOCK_BR) && str_is(k->colour, "WHITE"),
          "rubber 7: three quarters, WHITE");
    k = by_main(ZX_KBD_RUBBER, "8", 0);
    check(k && k->block == (ZX_BLOCK_TL | ZX_BLOCK_TR | ZX_BLOCK_BL | ZX_BLOCK_BR) && k->colour == NULL,
          "rubber 8: the full block");
    k = by_main(ZX_KBD_RUBBER, "9", 0);
    check(k && k->block == 0 && str_is(k->above, "GRAPHICS") && str_is(k->below, "CAT"), "rubber 9: GRAPHICS CAT");
    k = by_main(ZX_KBD_RUBBER, "0", 0);
    check(k && str_is(k->colour, "BLACK") && k->colour_ink == ZX_INK_WHITE_ON_BLACK &&
          str_is(k->above, "DELETE") && str_is(k->below, "FORMAT") && k->target == KEY(4, 0),
          "rubber 0: BLACK as white on a black chip, DELETE FORMAT");
    k = by_main(ZX_KBD_RUBBER, "CAPS\nSHIFT", 0);
    check(k && k->target == CAPS && k->target2 == -1 && k->target < ZX_KEY_TARGETS, "rubber CAPS SHIFT");
    k = by_main(ZX_KBD_RUBBER, "SYMBOL\nSHIFT", 0);
    check(k && k->target == SYM && k->main_ink == ZX_INK_RED, "rubber SYMBOL SHIFT, in red");
    k = by_main(ZX_KBD_RUBBER, "BREAK\nSPACE", 0);
    check(k && k->target == ZX_TARGET_SPACE && k->target2 == -1, "rubber BREAK SPACE is the one SPACE key");
    k = by_main(ZX_KBD_RUBBER, "ENTER", 0);
    check(k && k->target == ZX_TARGET_ENTER && k->join == -1, "rubber ENTER: one rectangle");
    check(by_main(ZX_KBD_RUBBER, "DELETE", 0) == NULL && by_main(ZX_KBD_RUBBER, "EDIT", 0) == NULL,
          "the rubber keyboard has no DELETE or EDIT cap: they are on 0 and 1");

    /* the Plus: every legend on the key, the extra caps are two keys */
    k = by_main(ZX_KBD_PLUS, "Q", 0);
    check(k && str_is(k->keyword, "PLOT") && str_is(k->symbol, "<=") && str_is(k->above, "SIN") &&
          str_is(k->below, "ASN") && k->stacked, "Plus Q: stacked PLOT <= SIN ASN");
    k = by_main(ZX_KBD_PLUS, "1", 0);
    check(k && str_is(k->colour, "BLUE") && str_is(k->above, "DEF FN") && k->block == ZX_BLOCK_TR,
          "Plus 1: BLUE, DEF FN, the top-right block");
    k = by_main(ZX_KBD_PLUS, "3", 0);
    check(k && str_is(k->colour, "MGNTA"), "Plus 3: MGNTA (the short spelling the key has)");
    k = by_main(ZX_KBD_PLUS, "8", 0);
    check(k && k->block == ZX_BLOCK_EMPTY, "Plus 8: the empty square");
    k = by_main(ZX_KBD_PLUS, "DELETE", 0);
    check(pair_is(k, CAPS, KEY(4, 0)) && k->target == CAPS && !k->latch, "DELETE is CAPS SHIFT + 0");
    k = by_main(ZX_KBD_PLUS, "EXTEND\nMODE", 0);
    check(pair_is(k, CAPS, SYM) && k->latch, "EXTEND MODE is CAPS SHIFT + SYMBOL SHIFT, latched");
    k = by_main(ZX_KBD_PLUS, "EDIT", 0);
    check(pair_is(k, CAPS, KEY(3, 0)) && !k->latch, "EDIT is CAPS SHIFT + 1");
    k = by_main(ZX_KBD_PLUS, "CAPS\nLOCK", 0);
    check(pair_is(k, CAPS, KEY(3, 1)) && k->latch, "CAPS LOCK is CAPS SHIFT + 2, latched");
    k = by_main(ZX_KBD_PLUS, "TRUE\nVIDEO", 0);
    check(pair_is(k, CAPS, KEY(3, 2)) && k->latch, "TRUE VIDEO is CAPS SHIFT + 3, latched");
    k = by_main(ZX_KBD_PLUS, "INV.\nVIDEO", 0);
    check(pair_is(k, CAPS, KEY(3, 3)) && k->latch, "INV. VIDEO is CAPS SHIFT + 4, latched");
    k = by_main(ZX_KBD_PLUS, "GRAPH", 0);
    check(pair_is(k, CAPS, KEY(4, 1)) && k->latch, "GRAPH is CAPS SHIFT + 9, latched");
    k = by_main(ZX_KBD_PLUS, "BREAK", 0);
    check(pair_is(k, CAPS, ZX_TARGET_SPACE) && !k->latch, "BREAK is CAPS SHIFT + SPACE");
    k = by_main(ZX_KBD_PLUS, "\xe2\x86\x90", 0);
    check(pair_is(k, CAPS, KEY(3, 4)), "the left arrow is CAPS SHIFT + 5");
    k = by_main(ZX_KBD_PLUS, "\xe2\x86\x93", 0);
    check(pair_is(k, CAPS, KEY(4, 4)), "the down arrow is CAPS SHIFT + 6");
    k = by_main(ZX_KBD_PLUS, "\xe2\x86\x91", 0);
    check(pair_is(k, CAPS, KEY(4, 3)), "the up arrow is CAPS SHIFT + 7");
    k = by_main(ZX_KBD_PLUS, "\xe2\x86\x92", 0);
    check(pair_is(k, CAPS, KEY(4, 2)), "the right arrow is CAPS SHIFT + 8");
    k = by_main(ZX_KBD_PLUS, ";", 0);
    check(pair_is(k, SYM, KEY(5, 1)) && k->target == SYM, "; is SYMBOL SHIFT + O");
    k = by_main(ZX_KBD_PLUS, "\"", 0);
    check(pair_is(k, SYM, KEY(5, 0)), "\" is SYMBOL SHIFT + P");
    k = by_main(ZX_KBD_PLUS, ",", 0);
    check(pair_is(k, SYM, KEY(7, 3)), ", is SYMBOL SHIFT + N");
    k = by_main(ZX_KBD_PLUS, ".", 0);
    check(pair_is(k, SYM, KEY(7, 2)), ". is SYMBOL SHIFT + M");
    check(by_main(ZX_KBD_PLUS, "CAPS\nSHIFT", 1) && by_main(ZX_KBD_PLUS, "CAPS\nSHIFT", 2) == NULL,
          "two CAPS SHIFTs");
    check(by_main(ZX_KBD_PLUS, "SYMBOL\nSHIFT", 1) && by_main(ZX_KBD_PLUS, "SYMBOL\nSHIFT", 2) == NULL,
          "two SYMBOL SHIFTs");
    k = by_main(ZX_KBD_PLUS, "CAPS\nSHIFT", 0);
    check(k && k->target == CAPS && k->target2 == -1, "CAPS SHIFT is one key");
    k = by_main(ZX_KBD_PLUS, "CAPS\nSHIFT", 1);
    check(k && k->target == CAPS && k->target2 == -1 && k->x > by_main(ZX_KBD_PLUS, "CAPS\nSHIFT", 0)->x,
          "the right CAPS SHIFT too");

    /* the space bar has no legend; BREAK is a cap of its own */
    {
        int n;
        const zx_keycap *c = zxsession_keyboard_layout(ZX_KBD_PLUS, &n, NULL, NULL);
        int spaces = 0;
        for (int i = 0; i < n; i++)
            if (c[i].target == ZX_TARGET_SPACE && c[i].target2 == -1)
            {
                spaces++;
                check(c[i].main == NULL && c[i].w > 4, "the space bar: wide, no legend");
            }
        check(spaces == 1, "one space bar");
    }

    /* the +2 and +3: the same keys without the Spectrum's legends */
    for (int st = ZX_KBD_PLUS2; st <= ZX_KBD_PLUS3; st++)
    {
        char what[100];
        k = by_main(st, "R", 0);
        snprintf(what, sizeof what, "%s R: RUN and <, nothing else", style_name[st]);
        check(k && str_is(k->keyword, "RUN") && str_is(k->symbol, "<") && k->above == NULL &&
              k->below == NULL && !k->stacked, what);
        k = by_main(st, "Q", 0);
        check(k && k->keyword == NULL && k->symbol == NULL, "Q is a bare Q");
        k = by_main(st, "<", 0);
        check(pair_is(k, CAPS, KEY(3, 4)), "the +2/+3 left arrow is CAPS SHIFT + 5");
        k = by_main(st, "SYMB\nSHIFT", 0);
        check(k && k->target == SYM, "SYMB SHIFT");
        k = by_main(st, "ENTER", 0);
        check(k && k->join >= 0, "ENTER's foot is joined");
    }

    /* the L-shaped ENTER */
    for (int st = ZX_KBD_PLUS; st <= ZX_KBD_PLUS3; st++)
    {
        int n, stem = -1, foot = -1;
        const zx_keycap *c = zxsession_keyboard_layout(st, &n, NULL, NULL);
        for (int i = 0; i < n; i++)
            if (c[i].join >= 0)
            {
                if (c[i].main)
                    foot = i;
                else
                    stem = i;
            }
        check(stem >= 0 && foot >= 0 && c[stem].join == foot && c[foot].join == stem, "ENTER join pair: stem and foot");
        if (stem >= 0 && foot >= 0)
        {
            check(c[stem].target == ZX_TARGET_ENTER && c[foot].target == ZX_TARGET_ENTER &&
                  c[stem].target2 == -1 && c[foot].target2 == -1, "both halves are ENTER");
            check(c[stem].y < c[foot].y && c[stem].y + c[stem].h >= c[foot].y,
                  "the stem reaches down into the foot");
            check(c[stem].x + c[stem].w == c[foot].x + c[foot].w ||
                  (c[stem].x + c[stem].w - c[foot].x - c[foot].w < 0.001f &&
                   c[foot].x + c[foot].w - c[stem].x - c[stem].w < 0.001f), "they end at the same edge");
            check(c[stem].x > c[foot].x && c[foot].x + c[foot].w > c[stem].x, "the foot sticks out to the left");
            check(zxsession_keyboard_hit(st, c[stem].x + c[stem].w / 2, c[stem].y + 0.2f) == stem &&
                  zxsession_keyboard_hit(st, c[foot].x + 0.2f, c[foot].y + c[foot].h / 2) == foot,
                  "each half is hit as itself");
        }
        check(by_main(st, "ENTER", 1) == NULL, "one cap says ENTER");
    }
}

static void inks(void)
{
    uint32_t body, plate, key, edge, text;
    for (int st = 0; st < ZX_KBD_COUNT; st++)
    {
        char what[100];
        zx_keyboard_colours(st, &body, &plate, &key, &edge, &text);
        snprintf(what, sizeof what, "%s: palette colours are 24-bit and the key differs from its text", style_name[st]);
        check(body <= 0xFFFFFF && plate <= 0xFFFFFF && key <= 0xFFFFFF && edge <= 0xFFFFFF &&
              text <= 0xFFFFFF && key != text && body != text, what);
        check(zx_ink_rgb(st, ZX_INK_TEXT) == text, "ink TEXT is the key text colour");
        check(zx_ink_rgb(st, -1) == text && zx_ink_rgb(st, 99) == text, "a bad ink is TEXT");
        for (int ink = 0; ink <= ZX_INK_WHITE_ON_BLACK; ink++)
            check(zx_ink_rgb(st, ink) <= 0xFFFFFF, "an ink is 0xRRGGBB");
        check(zx_ink_rgb(st, ZX_INK_WHITE_ON_BLACK) == text, "the black chip's letters are the key text colour");
        check(zx_ink_rgb(st, ZX_INK_BLACK_ON_WHITE) != text, "black on white is not the text colour");
    }
    zx_keyboard_colours(ZX_KBD_RUBBER, NULL, NULL, NULL, NULL, NULL);
    /* the 48K's coloured legends differ; the others print all in the key text */
    check(zx_ink_rgb(ZX_KBD_RUBBER, ZX_INK_RED) != zx_ink_rgb(ZX_KBD_RUBBER, ZX_INK_TEXT) &&
          zx_ink_rgb(ZX_KBD_RUBBER, ZX_INK_GREEN) != zx_ink_rgb(ZX_KBD_RUBBER, ZX_INK_RED) &&
          zx_ink_rgb(ZX_KBD_RUBBER, ZX_INK_BLUE) != zx_ink_rgb(ZX_KBD_RUBBER, ZX_INK_MAGENTA),
          "the rubber keyboard has its own reds, greens and blues");
    check(zx_ink_rgb(ZX_KBD_RUBBER, ZX_INK_RED) == 0xD4442F && zx_ink_rgb(ZX_KBD_RUBBER, ZX_INK_GREEN) == 0x74B248,
          "the 48K's red and green legends (palettes.json)");
    check(zx_ink_rgb(ZX_KBD_PLUS3, ZX_INK_RED) == zx_ink_rgb(ZX_KBD_PLUS3, ZX_INK_TEXT) &&
          zx_ink_rgb(ZX_KBD_PLUS2, ZX_INK_GREEN) == zx_ink_rgb(ZX_KBD_PLUS2, ZX_INK_TEXT),
          "the Amstrad keyboards print every legend in one colour");
    zx_keyboard_colours(ZX_KBD_PLUS2, &body, &plate, &key, &edge, &text);
    {
        uint32_t b3, p3, k3, e3, t3;
        zx_keyboard_colours(ZX_KBD_PLUS3, &b3, &p3, &k3, &e3, &t3);
        check(body != b3 && key != k3, "the +2 is grey and the +3 black");
    }
}

static void styles(void)
{
    check(zx_keyboard_style_for(ZX_MACHINE_16K) == ZX_KBD_RUBBER, "16K: rubber");
    check(zx_keyboard_style_for(ZX_MACHINE_48K) == ZX_KBD_RUBBER, "48K: rubber");
    check(zx_keyboard_style_for(ZX_MACHINE_PLUS) == ZX_KBD_PLUS, "Spectrum+: Plus");
    check(zx_keyboard_style_for(ZX_MACHINE_128K) == ZX_KBD_PLUS, "128K: Plus");
    check(zx_keyboard_style_for(ZX_MACHINE_PLUS2) == ZX_KBD_PLUS2, "+2: its own grey");
    check(zx_keyboard_style_for(ZX_MACHINE_PLUS2A) == ZX_KBD_PLUS3, "+2A: the black");
    check(zx_keyboard_style_for(ZX_MACHINE_PLUS3) == ZX_KBD_PLUS3, "+3: the black");
    /* a bad style falls back to the rubber keyboard rather than crash */
    {
        int n, nb;
        zxsession_keyboard_layout(ZX_KBD_RUBBER, &n, NULL, NULL);
        zxsession_keyboard_layout(99, &nb, NULL, NULL);
        check(n == nb, "a bad style is the rubber keyboard");
        zxsession_keyboard_layout(-1, &nb, NULL, NULL);
        check(n == nb, "so is a negative one");
    }
}

static void sleep_ms(int ms)
{
    struct timespec t = {ms / 1000, (long)(ms % 1000) * 1000000L};
    nanosleep(&t, NULL);
}

/* The machine sees a key at its next frame: wait for the target to be (not) held. */
static int held_is(zxsession *s, int target, int want)
{
    for (int i = 0; i < 600; i++)
    {
        if (!!zxsession_target_held(s, target) == want)
            return 1;
        sleep_ms(10);
    }
    return 0;
}

/* a cap pressed from the window, on a running machine */
static void pressing(void)
{
    char dir[512], data[600];
    zxsession_paths paths;
    zxsession_start_opts o;
    zxsession *s;
    const zx_keycap *k;

    test_tmpdir(dir, sizeof dir, "keyboard");
    snprintf(data, sizeof data, "%s/data", dir);
    memset(&paths, 0, sizeof paths);
    paths.config_dir = dir;
    paths.data_dir = data;
    paths.fujinet_lib = "";
    s = zxsession_new(&paths);
    zxsession_default_opts(s, &o);
    o.machine = ZX_MACHINE_PLUS2A;
    o.card_mode = ZX_CARD_OFF;
    o.enable_fujinet = 0;
    o.enable_audio = 0;
    o.enable_gamepad = 0;
    check(zxsession_start(s, &o) == 0, "a +2A starts");
    zxsession_keycap_press(s, NULL, 1);          /* no cap: nothing */

    k = by_main(ZX_KBD_PLUS3, "DELETE", 0);
    check(k != NULL, "the +2A has a DELETE cap");
    zxsession_keycap_press(s, k, 1);
    check(held_is(s, CAPS, 1) && held_is(s, KEY(4, 0), 1), "DELETE holds CAPS SHIFT and 0");
    check(!zxsession_target_held(s, KEY(1, 0)) && !zxsession_target_held(s, SYM), "and no other key");
    zxsession_keycap_press(s, k, 0);
    check(held_is(s, CAPS, 0) && held_is(s, KEY(4, 0), 0), "released");

    k = by_main(ZX_KBD_PLUS3, "EXTEND\nMODE", 0);
    zxsession_keycap_press(s, k, 1);
    check(held_is(s, CAPS, 1) && held_is(s, SYM, 1), "EXTEND MODE holds both shifts");
    zxsession_keycap_press(s, k, 0);
    check(held_is(s, CAPS, 0) && held_is(s, SYM, 0), "released");

    for (int i = 0; i < 2; i++)                  /* ENTER from either half */
    {
        int n, which = -1, joined = -1;
        const zx_keycap *c = zxsession_keyboard_layout(ZX_KBD_PLUS3, &n, NULL, NULL);
        for (int j = 0; j < n; j++)
            if (c[j].join >= 0 && (c[j].main != NULL) == (i == 0))
                which = j;
        joined = which >= 0 ? c[which].join : -1;
        check(which >= 0 && joined >= 0, "an ENTER half");
        if (which < 0)
            continue;
        zxsession_keycap_press(s, &c[which], 1);
        check(held_is(s, ZX_TARGET_ENTER, 1), "ENTER is held from one half");
        zxsession_keycap_press(s, &c[which], 0);
        check(held_is(s, ZX_TARGET_ENTER, 0), "and let go");
    }
    sleep_ms(50);
    zxsession_free(s);
}

int main(void)
{
    for (int st = 0; st < ZX_KBD_COUNT; st++)
        one_style(st);
    legends();
    inks();
    styles();
    pressing();
    printf("keyboard_test: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
