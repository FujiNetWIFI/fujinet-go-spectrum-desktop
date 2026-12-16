/*
 * vidview.c -- what the engine shows of the video: the views (zxdebug.h's
 * zxdebug_video_view), the hit test, the cell readout, the screen write log,
 * and the prompt's text views of the video, the keyboard, the AY, the
 * paging, the tape and the card.
 *
 * The ULA draws the 256 x 192 screen inside a border; FUSE's picture is
 * 320 x 240 with the screen at (32, 24). Every picture here is built at its
 * base size into one scratch buffer and scaled up by whole pixels, overlays
 * drawn before the scaling. FRAME is FUSE's last finished picture (kept by
 * the frame hook); BEAM redraws the lines the beam has passed this frame
 * from memory as it is now and dims the rest of the last frame.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "debugger_internal.h"

#include "card.h"
#include "host.h"

#define OPAQUE  0xFF000000u
#define FW      320
#define FH      240
#define SX      32              /* the screen within FUSE's picture */
#define SY      24
#define CELLS   768
#define LOG_N   8192

struct zxdebug_video_state {
    uint8_t frame[FW * FH];     /* the last finished picture, palette indices */
    int valid;
    uint32_t frame_no;
    uint8_t prev[6912];         /* the screen bank as that frame ended */
    int prev_valid;
    uint32_t heat[CELLS];       /* writes this frame */
    uint32_t writes[CELLS];     /* since attach */
    int last_pc[CELLS];
    uint32_t last_frame[CELLS];
    int last_line[CELLS];
    uint64_t last_cycle[CELLS];
    int last_old[CELLS];
    uint32_t writes_frame, writes_last;
    zxdebug_screen_write log[LOG_N];
    uint64_t log_total;
};

zxdebug_video_state *zxdebug_video_new(void)
{
    zxdebug_video_state *v = calloc(1, sizeof *v);
    if (v)
        zxdebug_video_reset(v);
    return v;
}

void zxdebug_video_free(zxdebug_video_state *v)
{
    free(v);
}

void zxdebug_video_reset(zxdebug_video_state *v)
{
    if (!v)
        return;
    memset(v->heat, 0, sizeof v->heat);
    memset(v->writes, 0, sizeof v->writes);
    for (int i = 0; i < CELLS; i++)
    {
        v->last_pc[i] = -1;
        v->last_old[i] = -1;
    }
    v->writes_frame = v->writes_last = 0;
    v->log_total = 0;
}

static const uint8_t *screen_bank(void)
{
    zxm_state st;
    zxm_state_get(&st);
    return zxm_ram_bank(st.screen_bank);
}

void zxdebug_video_frame(zxdebug_video_state *v, const uint8_t *indices, int w, int h)
{
    const uint8_t *scr;
    if (w == FW && h == FH)
    {
        memcpy(v->frame, indices, sizeof v->frame);
        v->valid = 1;
    }
    {
        zxm_timing t;
        zxm_timing_get(&t);
        v->frame_no = t.frame;
    }
    scr = screen_bank();
    if (scr)
    {
        memcpy(v->prev, scr, sizeof v->prev);
        v->prev_valid = 1;
    }
    v->writes_last = v->writes_frame;
    v->writes_frame = 0;
    memset(v->heat, 0, sizeof v->heat);
}

/* The cell (row * 32 + col) a screen offset belongs to. */
static int cell_of(uint16_t off)
{
    if (off >= 0x1800)
        return off - 0x1800;
    return ((((off >> 11) & 3) << 3) | ((off >> 5) & 7)) * 32 + (off & 31);
}

void zxdebug_video_write(zxdebug_video_state *v, uint16_t off, uint8_t value, uint8_t old,
                         uint16_t pc, const zxm_timing *t)
{
    const int c = cell_of(off);
    zxdebug_screen_write *e = &v->log[v->log_total % LOG_N];

    e->cycle = zxdebug_tstates_total(t);
    e->frame = t->frame;
    e->line = t->line;
    e->pc = pc;
    e->addr = (uint16_t)(0x4000 + off);
    e->value = value;
    e->old = old;
    v->log_total++;
    v->writes_frame++;
    if (c >= 0 && c < CELLS)
    {
        v->heat[c]++;
        v->writes[c]++;
        v->last_pc[c] = pc;
        v->last_frame[c] = t->frame;
        v->last_line[c] = t->line;
        v->last_cycle[c] = e->cycle;
        v->last_old[c] = old;
    }
}

/* ---- colours -------------------------------------------------------------------- */

uint32_t zxdebug_color_rgb(int index)
{
    return zx_host_palette()[index & 15] & 0xFFFFFFu;
}

const char *zxdebug_color_name(int index)
{
    static const char *const names[16] = {
        "black", "blue", "red", "magenta", "green", "cyan", "yellow", "white",
        "black", "bright blue", "bright red", "bright magenta", "bright green", "bright cyan",
        "bright yellow", "bright white",
    };
    return names[index & 15];
}

void zxdebug_video_get(zxdebug *d, zxdebug_video *o)
{
    zxdebug_video_state *v = d ? zxdebug_video_of(d) : NULL;
    memset(o, 0, sizeof *o);
    zx_host_lock();
    if (zxdebug_running())
    {
        zxm_state st;
        zxm_timing t;
        zxm_state_get(&st);
        zxm_timing_get(&t);
        o->border = st.port_fe & 7;
        o->mic = (st.port_fe >> 3) & 1;
        o->ear = (st.port_fe >> 4) & 1;
        o->screen_bank = st.screen_bank;
        o->flash_phase = (t.frame >> 4) & 1;
        o->line = t.line;
        o->lines = t.lines;
        o->tstate_in_line = t.tstate_in_line;
        o->tstates_per_line = t.tstates_per_line;
        o->tstates_per_frame = t.tstates_per_frame;
        o->first_screen_line = t.first_screen_line;
        o->frame = t.frame;
        if (v)
        {
            o->writes_frame = v->writes_frame;
            o->writes_last = v->writes_last;
        }
    }
    zx_host_unlock();
}

/* ---- drawing helpers ------------------------------------------------------------- */

static pthread_mutex_t g_scratch_mtx = PTHREAD_MUTEX_INITIALIZER;
static uint32_t g_base[ZXDEBUG_VIEW_MAX_PIXELS];

static void blend(uint32_t *px, uint32_t c, int alpha)
{
    const uint32_t p = *px;
    const int r = (int)((p >> 16) & 0xff), g = (int)((p >> 8) & 0xff), b = (int)(p & 0xff);
    const int cr = (int)((c >> 16) & 0xff), cg = (int)((c >> 8) & 0xff), cb = (int)(c & 0xff);
    *px = OPAQUE | (uint32_t)((r + (cr - r) * alpha / 255) << 16) |
          (uint32_t)((g + (cg - g) * alpha / 255) << 8) | (uint32_t)(b + (cb - b) * alpha / 255);
}

static void fill_rect(uint32_t *img, int w, int h, int x, int y, int rw, int rh, uint32_t c, int alpha)
{
    for (int yy = y; yy < y + rh; yy++)
        for (int xx = x; xx < x + rw; xx++)
            if (xx >= 0 && yy >= 0 && xx < w && yy < h)
            {
                if (alpha >= 255)
                    img[yy * w + xx] = OPAQUE | c;
                else
                    blend(&img[yy * w + xx], c, alpha);
            }
}

static void frame_rect(uint32_t *img, int w, int h, int x, int y, int rw, int rh, uint32_t c)
{
    fill_rect(img, w, h, x, y, rw, 1, c, 255);
    fill_rect(img, w, h, x, y + rh - 1, rw, 1, c, 255);
    fill_rect(img, w, h, x, y, 1, rh, c, 255);
    fill_rect(img, w, h, x + rw - 1, y, 1, rh, c, 255);
}

static void dim_px(uint32_t *px)
{
    const uint32_t p = *px;
    *px = OPAQUE | ((p >> 1) & 0x7F7F7Fu);
}

/* The display file byte of pixel row y (0-191), byte x (0-31). */
static uint16_t bitmap_off(int y, int x)
{
    return (uint16_t)(((y & 0xC0) << 5) | ((y & 7) << 8) | ((y & 0x38) << 2) | x);
}

/* One pixel row of the screen as the ULA draws it now, into dst (256 px). */
static void draw_screen_row(const uint8_t *scr, int y, uint32_t flash, uint32_t *dst)
{
    for (int x = 0; x < 32; x++)
    {
        const uint8_t bits = scr[bitmap_off(y, x)];
        const uint8_t attr = scr[0x1800 + (y >> 3) * 32 + x];
        const int bright = (attr & 0x40) ? 8 : 0;
        int ink = (attr & 7) + bright, paper = ((attr >> 3) & 7) + bright;
        if ((attr & 0x80) && flash)
        {
            const int s = ink;
            ink = paper;
            paper = s;
        }
        for (int b = 0; b < 8; b++)
            dst[x * 8 + b] = OPAQUE | zxdebug_color_rgb((bits & (0x80 >> b)) ? ink : paper);
    }
}

/* ---- views ------------------------------------------------------------------------- */

static void view_size(int view, int *w, int *h)
{
    switch (view)
    {
    case ZXDEBUG_VIEW_BITMAP:
    case ZXDEBUG_VIEW_ATTRS:
        *w = 256;
        *h = 192;
        break;
    case ZXDEBUG_VIEW_CHARSET:
        *w = 16 * 9 + 1;
        *h = 8 * 9 + 1;
        break;
    default:
        *w = FW;
        *h = FH;
        break;
    }
}

/* Where the 256 x 192 screen sits in a view (0, 0 for the screen-only ones). */
static int screen_origin(int view, int *x, int *y)
{
    switch (view)
    {
    case ZXDEBUG_VIEW_FRAME:
    case ZXDEBUG_VIEW_BEAM:
        *x = SX;
        *y = SY;
        return 1;
    case ZXDEBUG_VIEW_BITMAP:
    case ZXDEBUG_VIEW_ATTRS:
        *x = 0;
        *y = 0;
        return 1;
    default:
        return 0;
    }
}

static void draw_glyph(uint32_t *img, int w, int h, int x, int y, const uint8_t g[8], uint32_t fg,
                       uint32_t bg)
{
    for (int r = 0; r < 8; r++)
        for (int b = 0; b < 8; b++)
            if (x + b < w && y + r < h)
                img[(y + r) * w + x + b] = OPAQUE | ((g[r] & (0x80 >> b)) ? fg : bg);
}

static void build_view(zxdebug_video_state *v, int view, uint32_t *img, int w, int h)
{
    const uint8_t *scr = screen_bank();
    zxm_timing t;
    zxm_state st;

    zxm_timing_get(&t);
    zxm_state_get(&st);
    const uint32_t flash = (t.frame >> 4) & 1;

    switch (view)
    {
    case ZXDEBUG_VIEW_FRAME:
    case ZXDEBUG_VIEW_BEAM:
        for (int i = 0; i < FW * FH; i++)
            img[i] = OPAQUE | zxdebug_color_rgb(v && v->valid ? v->frame[i] : 0);
        if (view == ZXDEBUG_VIEW_BEAM)
        {
            /* rows the beam has passed this frame, from memory as it is now */
            const int top_line = t.first_screen_line - SY;
            for (int y = 0; y < FH; y++)
            {
                const int line = top_line + y;
                uint32_t *row = img + y * FW;
                if (line >= t.line)
                {
                    for (int x = 0; x < FW; x++)
                        dim_px(&row[x]);
                    continue;
                }
                for (int x = 0; x < FW; x++)
                    row[x] = OPAQUE | zxdebug_color_rgb(st.port_fe & 7);
                if (scr && y >= SY && y < SY + 192)
                    draw_screen_row(scr, y - SY, flash, row + SX);
            }
        }
        break;
    case ZXDEBUG_VIEW_BITMAP:
        for (int y = 0; y < 192; y++)
            for (int x = 0; x < 32; x++)
            {
                const uint8_t bits = scr ? scr[bitmap_off(y, x)] : 0;
                for (int b = 0; b < 8; b++)
                    img[y * 256 + x * 8 + b] = (bits & (0x80 >> b)) ? OPAQUE | 0xFFFFFF : OPAQUE;
            }
        break;
    case ZXDEBUG_VIEW_ATTRS:
        for (int c = 0; c < CELLS; c++)
        {
            const uint8_t a = scr ? scr[0x1800 + c] : 0x38;
            const int bright = (a & 0x40) ? 8 : 0;
            const int x = (c & 31) * 8, y = (c >> 5) * 8;
            fill_rect(img, w, h, x, y, 8, 8, zxdebug_color_rgb(((a >> 3) & 7) + bright), 255);
            fill_rect(img, w, h, x + 2, y + 2, 4, 4, zxdebug_color_rgb((a & 7) + bright), 255);
            if (a & 0x80)
                fill_rect(img, w, h, x, y, 2, 2, 0xFFFFFF, 255);
        }
        break;
    case ZXDEBUG_VIEW_CHARSET:
    {
        const uint16_t chars = (uint16_t)(zxm_peek(0x5C36) | (zxm_peek(0x5C37) << 8));
        const uint16_t udg = (uint16_t)(zxm_peek(0x5C7B) | (zxm_peek(0x5C7C) << 8));
        for (int i = 0; i < w * h; i++)
            img[i] = OPAQUE | 0x303030;
        for (int r = 0; r < 8; r++)
            for (int c = 0; c < 16; c++)
            {
                uint8_t g[8];
                const int n = r * 16 + c;
                if (r < 6)
                    for (int k = 0; k < 8; k++)
                        g[k] = zxm_peek((uint16_t)(chars + (32 + n) * 8 + k));
                else if (n - 96 < 21)
                    for (int k = 0; k < 8; k++)
                        g[k] = zxm_peek((uint16_t)(udg + (n - 96) * 8 + k));
                else
                    continue;
                draw_glyph(img, w, h, 1 + c * 9, 1 + r * 9, g, 0xFFFFFF, 0x000000);
            }
        break;
    }
    default:
        break;
    }
}

static void draw_overlays(zxdebug_video_state *v, int view, unsigned flags, uint32_t *img, int w,
                          int h)
{
    int ox, oy;
    const uint8_t *scr = screen_bank();
    zxm_timing t;
    zxm_timing_get(&t);

    if (!screen_origin(view, &ox, &oy))
        return;
    if ((flags & ZXDEBUG_F_SCREEN) && (view == ZXDEBUG_VIEW_FRAME || view == ZXDEBUG_VIEW_BEAM))
        frame_rect(img, w, h, ox - 1, oy - 1, 258, 194, 0x00A8D8);
    if (flags & ZXDEBUG_F_GRID)
        for (int c = 0; c < CELLS; c++)
        {
            const int x = ox + (c & 31) * 8, y = oy + (c >> 5) * 8;
            fill_rect(img, w, h, x, y, 8, 1, 0x808080, 90);
            fill_rect(img, w, h, x, y, 1, 8, 0x808080, 90);
        }
    if (v && (flags & ZXDEBUG_F_HEAT))
        for (int c = 0; c < CELLS; c++)
            if (v->heat[c])
            {
                const int alpha = v->heat[c] > 16 ? 200 : 60 + (int)v->heat[c] * 8;
                fill_rect(img, w, h, ox + (c & 31) * 8, oy + (c >> 5) * 8, 8, 8, 0xFF4020, alpha);
            }
    if (v && scr && v->prev_valid && (flags & ZXDEBUG_F_DIRTY))
        for (int c = 0; c < CELLS; c++)
        {
            int changed = scr[0x1800 + c] != v->prev[0x1800 + c];
            const int row = c >> 5, col = c & 31;
            for (int k = 0; k < 8 && !changed; k++)
            {
                const uint16_t off = bitmap_off(row * 8 + k, col);
                changed = scr[off] != v->prev[off];
            }
            if (changed)
                frame_rect(img, w, h, ox + col * 8, oy + row * 8, 8, 8, 0xFFE040);
        }
    if ((flags & ZXDEBUG_F_BEAM) && (view == ZXDEBUG_VIEW_FRAME || view == ZXDEBUG_VIEW_BEAM))
    {
        const int y = t.line - (t.first_screen_line - SY);
        if (y >= 0 && y < h)
        {
            fill_rect(img, w, h, 0, y, w, 1, 0xFF2020, 200);
            /* 2 pixels a T-state; the screen's left edge at T 0 of its line */
            const int x = SX + t.tstate_in_line * 2;
            fill_rect(img, w, h, x - 1, y - 1, 3, 3, 0xFFFFFF, 255);
        }
    }
}

int zxdebug_video_view(zxdebug *d, int view, unsigned flags, int scale, uint32_t *dst, size_t cap,
                       int *w, int *h)
{
    int bw, bh, ok = 0;
    if (scale < 1)
        scale = 1;
    view_size(view, &bw, &bh);
    if (w)
        *w = bw * scale;
    if (h)
        *h = bh * scale;
    if (!dst)
        return 0;
    if ((size_t)bw * bh * (size_t)(scale * scale) > cap)
        return 0;
    pthread_mutex_lock(&g_scratch_mtx);
    zx_host_lock();
    if (zxdebug_running())
    {
        zxdebug_video_state *v = d ? zxdebug_video_of(d) : NULL;
        build_view(v, view, g_base, bw, bh);
        draw_overlays(v, view, flags, g_base, bw, bh);
        ok = 1;
    }
    zx_host_unlock();
    if (ok)
        for (int y = 0; y < bh * scale; y++)
            for (int x = 0; x < bw * scale; x++)
                dst[y * bw * scale + x] = g_base[(y / scale) * bw + x / scale];
    pthread_mutex_unlock(&g_scratch_mtx);
    return ok;
}

int zxdebug_video_hit(zxdebug *d, int view, int x, int y, int scale, int *row, int *col)
{
    int ox, oy;
    (void)d;
    if (scale < 1)
        scale = 1;
    x /= scale;
    y /= scale;
    if (view == ZXDEBUG_VIEW_CHARSET)
    {
        const int c = (x - 1) / 9, r = (y - 1) / 9;
        if (x < 1 || y < 1 || c >= 16 || r >= 8 || (r * 16 + c) >= 96 + 21)
            return -1;
        if (row)
            *row = r;
        if (col)
            *col = c;
        return r * 16 + c;
    }
    if (!screen_origin(view, &ox, &oy))
        return -1;
    x -= ox;
    y -= oy;
    if (x < 0 || y < 0 || x >= 256 || y >= 192)
        return -1;
    if (row)
        *row = y / 8;
    if (col)
        *col = x / 8;
    return (y / 8) * 32 + x / 8;
}

/* The character a cell's 8 bytes read as: the ROM font (48 BASIC's, at
 * $3D00 of its ROM), plain or inverse; -1 none. */
static int cell_text(const uint8_t g[8])
{
    zxm_state st;
    zxm_state_get(&st);
    const uint32_t font = (uint32_t)(st.roms - 1) * 0x4000u + 0x3D00u;
    for (int code = 32; code < 128; code++)
    {
        int plain = 1, inv = 1;
        for (int k = 0; k < 8 && (plain || inv); k++)
        {
            const uint8_t f = zxm_space_peek(ZX_SPACE_ROM, font + (uint32_t)(code - 32) * 8 + (uint32_t)k);
            plain &= f == g[k];
            inv &= (uint8_t)~f == g[k];
        }
        if (plain || inv)
            return code;
    }
    return -1;
}

int zxdebug_cell_get(zxdebug *d, int row, int col, zxdebug_cell *o)
{
    int ok = 0;
    memset(o, 0, sizeof *o);
    if (row < 0 || row >= 24 || col < 0 || col >= 32)
        return 0;
    zx_host_lock();
    if (zxdebug_running())
    {
        const uint8_t *scr = screen_bank();
        zxdebug_video_state *v = d ? zxdebug_video_of(d) : NULL;
        const int c = row * 32 + col;
        zxm_timing t;
        zxm_timing_get(&t);
        o->row = row;
        o->col = col;
        o->addr = (uint16_t)(0x5800 + c);
        o->bitmap_addr = (uint16_t)(0x4000 + bitmap_off(row * 8, col));
        o->visible = 1;
        if (scr)
        {
            const int bright = (scr[0x1800 + c] & 0x40) ? 8 : 0;
            o->code = scr[0x1800 + c];
            o->color = (o->code & 7) + bright;
            o->paper = ((o->code >> 3) & 7) + bright;
            o->flash = (o->code & 0x80) != 0;
            for (int k = 0; k < 8; k++)
                o->glyph[k] = scr[bitmap_off(row * 8 + k, col)];
            o->text = cell_text(o->glyph);
            {
                const int swap = o->flash && ((t.frame >> 4) & 1);
                o->fg = zxdebug_color_rgb(swap ? o->paper : o->color);
                o->bg = zxdebug_color_rgb(swap ? o->color : o->paper);
            }
        }
        o->last_pc = -1;
        o->last_old = -1;
        if (v)
        {
            o->writes = v->writes[c];
            o->last_pc = v->last_pc[c];
            o->last_frame = v->last_frame[c];
            o->last_line = v->last_line[c];
            o->last_cycle = v->last_cycle[c];
            o->last_old = v->last_old[c];
        }
        ok = 1;
    }
    zx_host_unlock();
    return ok;
}

int zxdebug_screen_writes(zxdebug *d, const zxdebug_screen_filter *f, zxdebug_screen_write *out,
                          int max)
{
    int n = 0;
    if (!d || !out || max <= 0)
        return 0;
    zx_host_lock();
    {
        zxdebug_video_state *v = zxdebug_video_of(d);
        if (v)
        {
            const uint64_t have = v->log_total < LOG_N ? v->log_total : LOG_N;
            zxm_timing t;
            zxm_timing_get(&t);
            /* newest last: walk back, then reverse */
            for (uint64_t i = 0; i < have && n < max; i++)
            {
                const zxdebug_screen_write *e = &v->log[(v->log_total - 1 - i) % LOG_N];
                if (f)
                {
                    if (e->addr < f->low || e->addr > f->high)
                        continue;
                    if (f->changes_only && e->value == e->old)
                        continue;
                    if (f->this_frame && e->frame != t.frame)
                        continue;
                }
                out[n++] = *e;
            }
            for (int i = 0; i < n / 2; i++)
            {
                const zxdebug_screen_write s = out[i];
                out[i] = out[n - 1 - i];
                out[n - 1 - i] = s;
            }
        }
    }
    zx_host_unlock();
    return n;
}

void zxdebug_screen_writes_clear(zxdebug *d)
{
    if (!d)
        return;
    zx_host_lock();
    if (zxdebug_video_of(d))
        zxdebug_video_of(d)->log_total = 0;
    zx_host_unlock();
}

/* ---- the prompt's text views ------------------------------------------------------- */

typedef struct {
    char *dst;
    int size, len;
} textbuf;

static void put(textbuf *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void put(textbuf *b, const char *fmt, ...)
{
    va_list ap;
    int n;
    if (b->len >= b->size - 1)
        return;
    va_start(ap, fmt);
    n = vsnprintf(b->dst + b->len, (size_t)(b->size - b->len), fmt, ap);
    va_end(ap);
    if (n > 0)
        b->len = b->len + n < b->size - 1 ? b->len + n : b->size - 1;
}

static int done(textbuf *b)
{
    return b->len;
}

int zxdebug_text_video(zxdebug *d, char *dst, int dstsz)
{
    zxdebug_video v;
    textbuf b = { dst, dstsz, 0 };
    if (!dst || dstsz <= 0)
        return 0;
    dst[0] = '\0';
    zxdebug_video_get(d, &v);
    put(&b, "ULA: border %d (%s), MIC %d, EAR %d, screen in bank %d, FLASH %s\n", v.border,
        zxdebug_color_name(v.border), v.mic, v.ear, v.screen_bank, v.flash_phase ? "swapped" : "plain");
    put(&b, "beam: line %d of %d (screen from %d), T %d of %d, frame %u (%u T)\n", v.line, v.lines,
        v.first_screen_line, v.tstate_in_line, v.tstates_per_line, v.frame, v.tstates_per_frame);
    put(&b, "screen writes: %u this frame, %u last frame\n", v.writes_frame, v.writes_last);
    return done(&b);
}

int zxdebug_text_screen(zxdebug *d, char *dst, int dstsz)
{
    (void)d;
    if (!dst || dstsz <= 0)
        return 0;
    dst[0] = '\0';
    zx_host_lock();
    if (zxdebug_running())
        zx_host_screen_text(dst, dstsz, false);
    zx_host_unlock();
    return (int)strlen(dst);
}

int zxdebug_text_keys(zxdebug *d, char *dst, int dstsz)
{
    static const char *const rows[8][5] = {
        {"CAPS", "Z", "X", "C", "V"}, {"A", "S", "D", "F", "G"}, {"Q", "W", "E", "R", "T"},
        {"1", "2", "3", "4", "5"}, {"0", "9", "8", "7", "6"}, {"P", "O", "I", "U", "Y"},
        {"ENTER", "L", "K", "J", "H"}, {"SPACE", "SYM", "M", "N", "B"},
    };
    zxdebug_io io;
    textbuf b = { dst, dstsz, 0 };
    int any = 0;
    if (!dst || dstsz <= 0)
        return 0;
    dst[0] = '\0';
    zxdebug_io_get(d, &io);
    put(&b, "keys down:");
    for (int r = 0; r < 8; r++)
        for (int k = 0; k < 5; k++)
            if (io.matrix[r] & (1 << k))
            {
                put(&b, " %s", rows[r][k]);
                any = 1;
            }
    put(&b, "%s\nlast keyboard read selected $%02XFE; Kempston $%02X\n", any ? "" : " none",
        io.last_fe_high, io.kempston);
    return done(&b);
}

int zxdebug_text_ay(zxdebug *d, char *dst, int dstsz)
{
    zxdebug_io io;
    textbuf b = { dst, dstsz, 0 };
    if (!dst || dstsz <= 0)
        return 0;
    dst[0] = '\0';
    zxdebug_io_get(d, &io);
    put(&b, "beeper: %s\n", io.beeper ? "high" : "low");
    if (!io.has_ay)
    {
        put(&b, "no AY on this model\n");
        return done(&b);
    }
    put(&b, "AY: register %d selected\n ", io.ay_select);
    for (int r = 0; r < 16; r++)
        put(&b, " R%-2d=%02X%s", r, io.ay[r], r == 7 ? "\n " : "");
    put(&b, "\n");
    for (int ch = 0; ch < 3; ch++)
        put(&b, "channel %c: %s, volume %d%s\n", 'A' + ch,
            io.ay_tone_hz[ch] ? "tone" : "silent", io.ay[8 + ch] & 15,
            (io.ay[8 + ch] & 16) ? " (envelope)" : "");
    for (int ch = 0; ch < 3; ch++)
        if (io.ay_tone_hz[ch])
            put(&b, "  %c at %d Hz\n", 'A' + ch, io.ay_tone_hz[ch]);
    if (io.ay_noise_hz)
        put(&b, "noise at %d Hz\n", io.ay_noise_hz);
    return done(&b);
}

int zxdebug_text_tape(zxdebug *d, char *dst, int dstsz)
{
    zxdebug_io io;
    textbuf b = { dst, dstsz, 0 };
    if (!dst || dstsz <= 0)
        return 0;
    dst[0] = '\0';
    zxdebug_io_get(d, &io);
    if (!io.tape_loaded)
        put(&b, "tape: none\n");
    else
        put(&b, "tape: block %d of %d, %s\n", io.tape_block + 1, io.tape_blocks,
            io.tape_playing ? "playing" : "stopped");
    put(&b, "tape traps %s, fast load %s\n", io.tape_traps ? "on" : "off", io.fastload ? "on" : "off");
    return done(&b);
}

int zxdebug_text_paging(zxdebug *d, char *dst, int dstsz)
{
    zxdebug_io io;
    textbuf b = { dst, dstsz, 0 };
    if (!dst || dstsz <= 0)
        return 0;
    dst[0] = '\0';
    zxdebug_io_get(d, &io);
    put(&b, "$FE last written $%02X\n", io.port_fe);
    if (io.machine >= ZX_MACHINE_128K)
    {
        put(&b, "$7FFD=$%02X: bank %d at $C000, ROM %d, screen %d%s\n", io.port_7ffd, io.ram_bank,
            io.rom, (io.port_7ffd & 8) ? 7 : 5, io.paging_locked ? ", locked" : "");
        if (io.machine >= ZX_MACHINE_PLUS2A)
            put(&b, "$1FFD=$%02X%s%s\n", io.port_1ffd, io.special_paging ? ", all-RAM paging" : "",
                io.disk_motor ? ", disk motor on" : "");
    }
    return done(&b);
}

int zxdebug_text_card(zxdebug *d, char *dst, int dstsz)
{
    if (!dst || dstsz <= 0)
        return 0;
    return zxdebug_fujinet_state(d, dst, dstsz);
}

int zxdebug_text_w5100(zxdebug *d, char *dst, int dstsz)
{
    zxdebug_card c;
    textbuf b = { dst, dstsz, 0 };
    if (!dst || dstsz <= 0)
        return 0;
    dst[0] = '\0';
    zxdebug_card_get(d, &c);
    if (!c.present || c.mode != ZX_CARD_SPECTRANET)
    {
        put(&b, "The card is not in SpectraNet mode.\n");
        return done(&b);
    }
    for (int s = 0; s < 4; s++)
        put(&b, "socket %d: SR $%02X, port %u, %u bytes waiting\n", s, c.sn_sock_sr[s],
            c.sn_sock_port[s], c.sn_sock_rx[s]);
    return done(&b);
}

int zxdebug_text_stack(zxdebug *d, char *dst, int dstsz)
{
    zxdebug_cpu c;
    textbuf b = { dst, dstsz, 0 };
    if (!dst || dstsz <= 0)
        return 0;
    dst[0] = '\0';
    zxdebug_cpu_get(d, &c);
    put(&b, "stack at $%04X:", c.sp);
    for (int i = 0; i < c.stack_n; i++)
        put(&b, " %04X", c.stack[i]);
    put(&b, "\n");
    return done(&b);
}
