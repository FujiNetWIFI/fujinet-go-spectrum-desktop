/*
 * The Win32 Keyboard window (F10): the running model's own keyboard, from the
 * session's layout (zxsession_keyboard_layout, in key pitches), so every
 * frontend shows the same keys and legends. The 16K and 48K have 40 grey
 * rubber keys on a black plate with the K-mode keyword on each key, the
 * SYMBOL SHIFT legend in red and the extended-mode words on the plate above
 * (green) and below (red); the Spectrum+ and 128 have 58 hard black keys with
 * every legend on the key; the +2 and +2A/+3 have the Amstrad keyboard in
 * grey and in black.
 *
 * Mouse: a press on a key holds it (zxsession_keycap_press: both targets of a
 * two-key key) until the button is let go -- the raw button-down and
 * button-up, never a click, because the machine scans its keyboard once per
 * frame. What the machine sees held -- the host keyboard, a gamepad and this
 * window together (zxsession_target_held) -- is polled every 40 ms and lit in
 * the accent.
 *
 * FIXED SIZE for the style showing (re-fitted when the model changes), in a
 * caption-only tool window with no thick frame and no maximize box.
 *
 * MAP MODE: Map arms a two-step rebind -- click a key (single-target keys
 * only), then press a host key OR a gamepad button (Esc cancels). While armed
 * the keys show what drives them, typing does not reach the machine, and
 * rebinding steals the key from whatever held it. "Show bindings" shows the
 * same legends outside Map mode.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "keyboard_window.h"

#include <windowsx.h>

#include <stdlib.h>

#include "../help/help_window.h"
#include "../key_forward.h"
#include "../win_common.h"

#define PANEL_CLASS   "FujiNetGoSpectrumKeyboard"
#define PANEL_STYLE   (WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN)
#define PANEL_EXSTYLE WS_EX_TOOLWINDOW

#define MARGIN   12
#define BTN_H    28
#define MAX_W96  860        /* the widest the keyboard is drawn, at 96 dpi */
#define U96_MAX  54

#define IDT_CAPTURE 1
#define IDT_HELD    2

enum { SB_MAP, SB_CLEAR, SB_DEFAULTS, SB_SHOW, SB_HELP, SB_COUNT };

static HWND g_panel, g_parent;
static zxsession *g_session;
static int g_dpi = 96;

static int g_map_state = -2;            /* -2 idle, -1 waiting for a key to pick, >= 0 its target */
static int g_show_bindings;
static WPARAM g_swallow_vk;
static char g_hint[300];

static int g_style = -1, g_built_machine = -1;
static const zx_keycap *g_caps;
static int g_ncaps;
static const zx_kbd_part *g_parts;
static int g_nparts;
static float g_lw, g_lh;
static double g_u, g_ox, g_oy;
static uint32_t g_body, g_plate, g_key, g_key_edge, g_key_text;
static unsigned char g_lit[256];
static int g_partner[256];                       /* the other half of a joined key, or -1 */                  /* per keycap, what was last drawn */
static int g_mouse_cap = -1;
static int g_total_w, g_total_h;
static RECT g_kbd_rc, g_btn_rc[SB_COUNT], g_hint_rc;

static HBRUSH g_accent_brush;
static HFONT g_font, g_bold, g_tiny;
static HFONT g_sizes[40];                          /* bold Arial, by pixel height */

static int S(int v) { return zx_scale(v, g_dpi); }

#include "skin_gdi.h"

#define C_ACCENT   rgb_of(ZXSESSION_ACCENT_RGB)
#define C_ACCENT_D rgb_of(ZXSESSION_ACCENT_DARK_RGB)
#define C_ON_ACC   RGB(0x14, 0x14, 0x14)
#define C_RED      RGB(0xD8, 0x26, 0x1C)

static void refresh_held(void);
static void bind_label(int target, char *out, int outsz);

/* ---- fonts ------------------------------------------------------------------ */

static void free_fonts(void)
{
    size_t i;
    HFONT *f[] = { &g_font, &g_bold, &g_tiny };
    for (i = 0; i < sizeof f / sizeof f[0]; i++)
        if (*f[i]) { DeleteObject(*f[i]); *f[i] = NULL; }
    for (i = 0; i < sizeof g_sizes / sizeof g_sizes[0]; i++)
        if (g_sizes[i]) { DeleteObject(g_sizes[i]); g_sizes[i] = NULL; }
}

static void make_fonts(void)
{
    free_fonts();
    g_font = zx_make_font(g_dpi, 0, FW_NORMAL, NULL);
    g_bold = zx_make_font(g_dpi, 0, FW_BOLD, NULL);
    g_tiny = zx_make_font(g_dpi, 10, FW_NORMAL, NULL);
}

/* A bold sans of `px` physical pixels, made on first use. */
static HFONT size_font(int px)
{
    if (px < 5) px = 5;
    if (px >= (int)(sizeof g_sizes / sizeof g_sizes[0])) px = (int)(sizeof g_sizes / sizeof g_sizes[0]) - 1;
    if (!g_sizes[px]) {
        LOGFONTA lf;
        memset(&lf, 0, sizeof lf);
        lf.lfHeight = -px;
        lf.lfWeight = FW_BOLD;
        lf.lfCharSet = DEFAULT_CHARSET;
        lf.lfQuality = ANTIALIASED_QUALITY;
        snprintf(lf.lfFaceName, sizeof lf.lfFaceName, "%s", "Arial");
        g_sizes[px] = CreateFontIndirectA(&lf);
    }
    return g_sizes[px];
}

/* Draws text in the largest size up to maxpx that fits width w, never below
 * 5 px; flags place it in rect r (DT_LEFT / DT_RIGHT / DT_CENTER). */
static void fit_text(HDC dc, const char *text, const RECT *r, int maxpx, UINT flags, COLORREF col)
{
    int px;
    const int w = r->right - r->left;
    if (!text || !*text || w <= 0) return;
    if (maxpx > r->bottom - r->top) maxpx = r->bottom - r->top;
    for (px = maxpx; px > 5; px--) {
        SelectObject(dc, size_font(px));
        if (text_width(dc, text) <= w) break;
    }
    SelectObject(dc, size_font(px));
    SetTextColor(dc, col);
    text_line(dc, text, r, flags);
}

/* ---- the layout -------------------------------------------------------------- */

static int machine_now(void)
{
    const int m = zxsession_machine(g_session);
    return m >= 0 && m < ZX_MACHINE_COUNT ? m : ZX_MACHINE_48K;
}

static void cap_box(const zx_keycap *c, double *x, double *y, double *w, double *h)
{
    *x = g_ox + (double)c->x * g_u;
    *y = g_oy + (double)c->y * g_u;
    *w = (double)c->w * g_u;
    *h = (double)c->h * g_u;
}

static void cap_rect(const zx_keycap *c, RECT *r)
{
    double x, y, w, h;
    cap_box(c, &x, &y, &w, &h);
    SetRect(r, (int)floor(x), (int)floor(y), (int)ceil(x + w), (int)ceil(y + h));
}

static void layout_static(void)
{
    const int left = S(MARGIN);
    int y = S(MARGIN), i, x, content_w;
    static const int bw[SB_COUNT] = { 54, 54, 76, 124, 60 };

    g_style = zx_keyboard_style_for(machine_now());
    g_caps = zxsession_keyboard_layout(g_style, &g_ncaps, &g_lw, &g_lh);
    g_parts = zxsession_keyboard_parts(g_style, &g_nparts);
    zx_keyboard_colours(g_style, &g_body, &g_plate, &g_key, &g_key_edge, &g_key_text);
    {
        const double cap96 = MAX_W96 / (double)g_lw;
        g_u = (cap96 < U96_MAX ? cap96 : U96_MAX) * g_dpi / 96.0;
    }
    for (i = 0; i < 256; i++) g_partner[i] = -1;
    for (i = 0; i < g_ncaps && i < 256; i++)
        if (g_caps[i].join >= 0 && g_caps[i].join < g_ncaps && g_caps[i].join < 256) {
            g_partner[i] = g_caps[i].join;
            g_partner[g_caps[i].join] = i;
        }
    content_w = (int)ceil((double)g_lw * g_u);
    if (content_w < S(560)) content_w = S(560);
    g_total_w = 2 * left + content_w;
    g_ox = left + (content_w - (int)ceil((double)g_lw * g_u)) / 2;
    g_oy = y;
    SetRect(&g_kbd_rc, (int)g_ox, y, (int)g_ox + (int)ceil((double)g_lw * g_u), (int)ceil(y + (double)g_lh * g_u));
    y = g_kbd_rc.bottom + S(10);
    x = left;
    for (i = 0; i < SB_COUNT; i++) {
        if (i == SB_HELP) x = left + content_w - S(bw[i]);
        SetRect(&g_btn_rc[i], x, y, x + S(bw[i]), y + S(BTN_H));
        x += S(bw[i]) + S(6);
        if (i == SB_SHOW) x += S(8);
    }
    y += S(BTN_H) + S(6);
    SetRect(&g_hint_rc, left, y, left + content_w, y + S(20));
    g_total_h = y + S(20) + S(MARGIN);
}

/* ---- art ------------------------------------------------------------------------ */

static int cap_lit(const zx_keycap *c)
{
    if (g_map_state != -2)
        return g_map_state >= 0 && c->target2 < 0 && c->target == g_map_state;
    if (c->target < 0) return 0;
    if (!zxsession_target_held(g_session, c->target)) return 0;
    return c->target2 < 0 || zxsession_target_held(g_session, c->target2);
}

static int binding_mode(void)
{
    return g_map_state != -2 || g_show_bindings;
}

static void art_cap(HDC dc, const zx_keycap *c, int lit, int joined)
{
    double x, y, w, h;
    const double pad = g_u * 0.03;
    const COLORREF key = rgb_of(g_key), edge = rgb_of(g_key_edge);
    cap_box(c, &x, &y, &w, &h);
    if (lit) y += g_u * 0.03;
    rrect(dc, x + pad, y + pad, w - 2 * pad, h - 2 * pad, g_u * 0.12, lit ? C_ACCENT_D : mix(key, RGB(0, 0, 0), 30), edge, 1.0);
    rrect(dc, x + pad + g_u * 0.04, y + pad + g_u * 0.03, w - 2 * pad - g_u * 0.08, h - 2 * pad - g_u * 0.1, g_u * 0.1,
          lit ? C_ACCENT : mix(key, RGB(255, 255, 255), 9), lit ? C_ACCENT : key, 0);
    if (c->stacked && !joined)       /* the darker dish holding keyword, symbol and main */
        rrect(dc, x + w * 0.1, y + h * 0.4, w * 0.8, h * 0.54, g_u * 0.12, lit ? C_ACCENT_D : mix(key, RGB(0, 0, 0), 38),
              mix(key, RGB(0, 0, 0), 55), 0.8);
}

/* The two halves of a joined key (the L-shaped ENTER) become one key: the seam
 * between them is painted over with the key face, and the dishes of the two
 * (when the keys have them) become one L-shaped dish with one outline. */
static void art_join(HDC dc, const zx_keycap *a, const zx_keycap *b, int lit)
{
    double ax, ay, aw, ah, bx, by, bw, bh;
    const double pad = g_u * 0.03, ring = pad + g_u * 0.06;
    const COLORREF key = rgb_of(g_key);
    const COLORREF face = lit ? C_ACCENT : mix(key, RGB(255, 255, 255), 9);
    cap_box(a, &ax, &ay, &aw, &ah);
    cap_box(b, &bx, &by, &bw, &bh);
    {
        const double lx = ax > bx ? ax : bx, rx = ax + aw < bx + bw ? ax + aw : bx + bw;
        const double top_y = ay < by ? ay : by;
        const double upper_bottom = ay < by ? ay + ah : by + bh, lower_top = ay < by ? by : ay;
        (void)top_y;
        if (rx > lx)       /* one above the other: wipe the seam between the two keys' edges */
            rrect(dc, lx + ring, upper_bottom - ring - g_u * 0.02, rx - lx - 2 * ring, (lower_top - upper_bottom) + 2 * ring + g_u * 0.04, 0, face, face, 0);
    }
    if (a->stacked) {
        const COLORREF dish = lit ? C_ACCENT_D : mix(key, RGB(0, 0, 0), 38), dedge = mix(key, RGB(0, 0, 0), 55);
        const double dx0 = ax + aw * 0.1, dy0 = ay + ah * 0.4, dw = aw * 0.8, dh = ah * 0.54;
        const double ex0 = bx + bw * 0.1, ey0 = by + bh * 0.4, ew = bw * 0.8, eh = bh * 0.54;
        rrect(dc, dx0, dy0, dw, dh, g_u * 0.12, dish, dedge, 0.8);
        rrect(dc, ex0, ey0, ew, eh, g_u * 0.12, dish, dedge, 0.8);
        {   /* wipe the outline between the two dishes (the L's inside) */
            const double lx = dx0 > ex0 ? dx0 : ex0, rx = dx0 + dw < ex0 + ew ? dx0 + dw : ex0 + ew;
            const double ub = dy0 < ey0 ? dy0 + dh : ey0 + eh, lt = dy0 < ey0 ? ey0 : dy0;
            if (rx > lx)
                rrect(dc, lx + g_u * 0.04, ub - g_u * 0.08, rx - lx - g_u * 0.08, (lt - ub) + g_u * 0.16, 0, dish, dish, 0);
        }
    }
}

static void art_all(HDC dc)
{
    int i;
    for (i = 0; i < g_nparts; i++) {
        const zx_kbd_part *p = &g_parts[i];
        const double x = g_ox + p->x * g_u, y = g_oy + p->y * g_u, w = p->w * g_u, h = p->h * g_u;
        if (p->kind == 0) {
            rrect(dc, x, y, w, h, g_u * 0.35, rgb_of(g_body), mix(rgb_of(g_body), RGB(255, 255, 255), 30), 1.2);
            rrect(dc, x + g_u * 0.1, y + g_u * 0.1, w - g_u * 0.2, h - g_u * 0.2, g_u * 0.28, rgb_of(g_plate),
                  mix(rgb_of(g_plate), RGB(0, 0, 0), 30), 0.8);
        } else if (p->kind == 3) {
            static const unsigned col[4] = { ZX_SKIN_RAINBOW_RED, ZX_SKIN_RAINBOW_YELLOW, ZX_SKIN_RAINBOW_GREEN,
                                             ZX_SKIN_RAINBOW_CYAN };
            const double lean = p->lean * g_u;
            HRGN clip = CreateRectRgn(AX(g_ox + g_parts[0].x * g_u), AY(g_oy + g_parts[0].y * g_u),
                                      AX(g_ox + (g_parts[0].x + g_parts[0].w) * g_u), AY(g_oy + (g_parts[0].y + g_parts[0].h) * g_u));
            int b;
            SelectClipRgn(dc, clip);
            for (b = 0; b < 4; b++) {
                POINT pt[4];
                const double x0 = x + b * w / 4;
                pt[0].x = AX(x0);                pt[0].y = AY(y + h);
                pt[1].x = AX(x0 + w / 4);        pt[1].y = AY(y + h);
                pt[2].x = AX(x0 + w / 4 + lean); pt[2].y = AY(y);
                pt[3].x = AX(x0 + lean);         pt[3].y = AY(y);
                poly(dc, pt, 4, rgb_of(col[b]), rgb_of(col[b]), 0);
            }
            SelectClipRgn(dc, NULL);
            DeleteObject(clip);
        }
    }
    for (i = 0; i < g_ncaps; i++)
        art_cap(dc, &g_caps[i], g_lit[i < 256 ? i : 255], i < 256 && g_partner[i] >= 0);
    for (i = 0; i < g_ncaps; i++)
        if (i < 256 && g_partner[i] > i)
            art_join(dc, &g_caps[i], &g_caps[g_partner[i]], g_lit[i] || g_lit[g_partner[i]]);
}

static COLORREF ink_rgb(int ink)
{
    if (ink >= 100) return C_ON_ACC;              /* a lit key: dark text on the accent */
    return rgb_of(zx_ink_rgb(g_style, ink));
}

/* Text in a zx_ink at most maxpx tall, fitted to r. The two chip inks put the
 * text on a small black or white chip. */
static void ink_text(HDC dc, const char *text, const RECT *r, int maxpx, UINT flags, int ink)
{
    int px;
    const int w = r->right - r->left;
    const int chip = ink == ZX_INK_WHITE_ON_BLACK || ink == ZX_INK_BLACK_ON_WHITE;
    COLORREF col = ink_rgb(ink);
    if (!text || !*text || w <= 0) return;
    if (maxpx > r->bottom - r->top) maxpx = r->bottom - r->top;      /* a line never taller than its room */
    for (px = maxpx; px > 6; px--) {
        SelectObject(dc, size_font(px));
        if (text_width(dc, text) <= w - (chip ? 4 : 0)) break;
    }
    SelectObject(dc, size_font(px));
    if (chip) {
        const int tw = text_width(dc, text) + 4, th = px + 2;
        RECT c;
        HBRUSH b = CreateSolidBrush(ink == ZX_INK_WHITE_ON_BLACK ? RGB(0, 0, 0) : RGB(255, 255, 255));
        const int cx = flags & DT_RIGHT ? r->right - tw : flags & DT_LEFT ? r->left : (r->left + r->right - tw) / 2;
        const int cy = (r->top + r->bottom - th) / 2;
        SetRect(&c, cx, cy, cx + tw, cy + th);
        FillRect(dc, &c, b);
        DeleteObject(b);
        col = ink == ZX_INK_WHITE_ON_BLACK ? RGB(255, 255, 255) : RGB(0, 0, 0);
    }
    SetTextColor(dc, col);
    {   /* whatever still does not fit at the smallest size is clipped, never spilled */
        const int saved = SaveDC(dc);
        IntersectClipRect(dc, r->left, r->top, r->right, r->bottom);
        text_line(dc, text, r, flags);
        RestoreDC(dc, saved);
    }
}

/* A label of one or two lines ('\n') fitted into r. */
static void ink_lines(HDC dc, const char *text, const RECT *r, int maxpx, UINT flags, int ink)
{
    const char *nl = text ? strchr(text, '\n') : NULL;
    if (!nl) { ink_text(dc, text, r, maxpx, flags, ink); return; }
    {
        char a[64], b[64];
        RECT top = *r, bot = *r;
        const size_t n = (size_t)(nl - text);
        snprintf(a, sizeof a, "%.*s", (int)(n < sizeof a ? n : sizeof a - 1), text);
        snprintf(b, sizeof b, "%s", nl + 1);
        top.bottom = bot.top = (r->top + r->bottom) / 2;
        ink_text(dc, a, &top, maxpx, flags, ink);
        ink_text(dc, b, &bot, maxpx, flags, ink);
    }
}

/* A digit's graphic block: a small square, quarters in ink, thin outline. */
static void draw_block(HDC dc, int bits, const RECT *sq, COLORREF fill, COLORREF line)
{
    HBRUSH fb = CreateSolidBrush(fill), lb = CreateSolidBrush(line), pb = CreateSolidBrush(rgb_of(g_key));
    const int mx = (sq->left + sq->right) / 2, my = (sq->top + sq->bottom) / 2;
    const RECT q[4] = { { sq->left, sq->top, mx, my }, { mx, sq->top, sq->right, my },
                        { sq->left, my, mx, sq->bottom }, { mx, my, sq->right, sq->bottom } };
    int i;
    FillRect(dc, sq, pb);                         /* paper: the key's own colour */
    for (i = 0; i < 4; i++)
        if (bits & (1 << i)) FillRect(dc, &q[i], fb);
    FrameRect(dc, sq, lb);
    DeleteObject(pb);
    DeleteObject(fb);
    DeleteObject(lb);
}

static void text_cap(HDC dc, const zx_keycap *c, int lit)
{
    RECT r, key;
    const int bind = binding_mode();
    const COLORREF keytext = rgb_of(g_key_text);
    cap_rect(c, &key);
    r = key;
    InflateRect(&r, -(int)(g_u * 0.07), -(int)(g_u * 0.06));

    if (bind && c->target >= 0 && c->target2 < 0) {
        char legend[96];
        bind_label(c->target, legend, sizeof legend);
        SelectObject(dc, g_tiny);
        SetTextColor(dc, lit ? C_ON_ACC : keytext);
        text_block(dc, legend, &r);
        return;
    }
    if (bind && c->target2 >= 0) {                    /* a two-key key has no binding of its own */
        if (c->main) {
            SelectObject(dc, g_tiny);
            SetTextColor(dc, mix(keytext, rgb_of(g_key), 55));
            text_block(dc, c->main, &r);
        }
        return;
    }

    if (c->stacked) {
        int kd_left;
        /* lines on the base above the dish: colour, above, below; the dish holds the rest */
        const int bh = key.bottom - key.top, kw = key.right - key.left, lh = (int)(bh * 0.13);
        RECT l1 = { r.left, key.top + (int)(bh * 0.04), r.right, 0 }, l2, l3;
        RECT d = { key.left + (int)(kw * 0.1), key.top + (int)(bh * 0.4), key.right - (int)(kw * 0.1), key.bottom - (int)(bh * 0.06) };
        l1.bottom = l1.top + lh;
        l2 = l1; l2.top = l1.bottom; l2.bottom = l2.top + lh;
        l3 = l2; l3.top = l2.bottom; l3.bottom = l3.top + lh;
        if (c->colour && *c->colour) ink_text(dc, c->colour, &l1, lh, DT_CENTER, c->colour_ink);
        if (c->above && *c->above) ink_text(dc, c->above, &l2, lh, DT_CENTER, c->above_ink);
        if (c->below && *c->below) ink_text(dc, c->below, &l3, lh, DT_CENTER, c->below_ink);
        InflateRect(&d, -(int)(g_u * 0.04), -(int)(g_u * 0.03));
        kd_left = 0;
        if (c->block) {
            const int sz = (int)(kw * 0.22);
            RECT sq = { d.left, d.top, d.left + sz, d.top + sz };
            draw_block(dc, c->block & 15, &sq, ink_rgb(ZX_INK_TEXT), keytext);
            kd_left = d.left + sz + 2;
        }
        if (c->keyword && *c->keyword) {
            RECT k = d;
            if (kd_left > k.left) k.left = kd_left;
            k.bottom = d.top + (int)(g_u * 0.2);
            ink_text(dc, c->keyword, &k, (int)(g_u * 0.17), DT_LEFT, ZX_INK_TEXT);
        }
        if (c->symbol && *c->symbol) {
            RECT sy = d;
            sy.left = d.left + (d.right - d.left) / 2;
            sy.bottom = d.top + (int)(g_u * 0.3);
            sy.top = sy.bottom - (int)(g_u * 0.25);
            ink_text(dc, c->symbol, &sy, (int)(g_u * 0.22), DT_RIGHT, c->symbol_ink);
        }
        if (c->main && *c->main) {
            RECT m = d;
            m.top = d.top + (int)(g_u * 0.28);
            ink_lines(dc, c->main, &m, (int)(g_u * 0.4), DT_CENTER, lit ? 1000 : c->main_ink);
        }
        return;
    }

    /* the plate's own legends, above and below the key, in their inks */
    {
        int up = 0;
        RECT a = { key.left, key.top - (int)(g_u * 0.34), key.right, key.top - (int)(g_u * 0.04) };
        if (c->above && *c->above) { ink_text(dc, c->above, &a, (int)(g_u * 0.22), DT_CENTER, c->above_ink); up = 1; }
        if (c->colour && *c->colour) {
            RECT cl = a;
            if (up) { cl.top -= (int)(g_u * 0.3); cl.bottom -= (int)(g_u * 0.3); }
            ink_text(dc, c->colour, &cl, (int)(g_u * 0.22), DT_CENTER, c->colour_ink);
        }
        if (c->below && *c->below) {
            RECT b = { key.left, key.bottom + (int)(g_u * 0.04), key.right, key.bottom + (int)(g_u * 0.34) };
            ink_text(dc, c->below, &b, (int)(g_u * 0.22), DT_CENTER, c->below_ink);
        }
    }
    {
        /* the main letter top left; the symbol upper right in the room it leaves
         * (a digit's block takes the corner, its symbol sits under it) */
        int main_w = 0, symbol_top = r.top, symbol_bottom = r.top + (int)(g_u * 0.36);
        int symbol_right = r.right;
        const int single = c->main && strlen(c->main) <= 2 && !strchr(c->main, '\n');
        if (c->main && single) {
            SelectObject(dc, size_font((int)(g_u * 0.42)));
            main_w = text_width(dc, c->main);
        }
        if (c->block) {
            const int sz = (int)((key.right - key.left) * 0.22);
            RECT sq = { r.right - sz, r.top, r.right, r.top + sz };
            draw_block(dc, c->block & 15, &sq, ink_rgb(ZX_INK_TEXT), keytext);
            symbol_top = sq.bottom + 1;
            symbol_bottom = r.top + (int)(g_u * 0.66);
        }
        if (c->symbol && *c->symbol) {
            RECT sy = r;
            sy.left = r.left + main_w + 3;
            if (!c->block && sy.left < r.left + (r.right - r.left) / 3) sy.left = r.left + (r.right - r.left) / 3;
            sy.right = symbol_right;
            sy.top = symbol_top;
            sy.bottom = symbol_bottom;
            ink_text(dc, c->symbol, &sy, (int)(g_u * 0.3), DT_RIGHT, lit ? 1000 : c->symbol_ink);
        }
    }
    if (c->keyword && *c->keyword) {
        RECT k = r;
        k.top = r.bottom - (int)(g_u * 0.34);
        fit_text(dc, c->keyword, &k, (int)(g_u * 0.22), DT_CENTER, lit ? C_ON_ACC : keytext);
    }
    if (c->main && *c->main) {
        RECT m = r;
        const int single = strlen(c->main) <= 2 && !strchr(c->main, '\n');
        if (c->keyword || c->symbol || single) m.bottom = r.top + (int)(g_u * 0.66);
        ink_lines(dc, c->main, &m, single ? (int)(g_u * 0.42) : (int)(g_u * 0.24), single ? DT_LEFT : DT_CENTER,
                  lit ? 1000 : c->main_ink);
    }
}

static void text_parts(HDC dc)
{
    int i;
    COLORREF plate_text;
    {
        const COLORREF p = rgb_of(g_plate);
        const int lum = (GetRValue(p) * 30 + GetGValue(p) * 59 + GetBValue(p) * 11) / 100;
        plate_text = lum < 128 ? RGB(0xF0, 0xF0, 0xF0) : RGB(0x10, 0x10, 0x10);
    }
    SetBkMode(dc, TRANSPARENT);
    for (i = 0; i < g_nparts; i++) {
        const zx_kbd_part *p = &g_parts[i];
        if (p->kind == 1 && p->label && *p->label) {
            RECT r;
            r.left = (int)(g_ox + p->x * g_u);
            r.top = (int)(g_oy + p->y * g_u);
            r.right = (int)(g_ox + (p->x + p->w) * g_u);
            r.bottom = (int)(g_oy + (p->y + p->h) * g_u);
            fit_text(dc, p->label, &r, (int)(g_u * 0.6), DT_LEFT, plate_text);
        }
    }
    for (i = 0; i < g_ncaps; i++)
        text_cap(dc, &g_caps[i], g_lit[i < 256 ? i : 255]);
}

/* ---- the strip -------------------------------------------------------------------- */

static void bind_label(int target, char *out, int outsz)
{
    const zx_binding bind = zxsession_binding_get(g_session, target);
    char key[32];
    key[0] = '\0';
    zxsession_keysym_name(bind.keysym, key, sizeof key);
    if (bind.button != ZX_PAD_BTN_NONE)
        snprintf(out, (size_t)outsz, "%s\n%s", key[0] ? key : "\xe2\x80\x94", zx_pad_button_name(bind.button));
    else
        snprintf(out, (size_t)outsz, "%s", key[0] ? key : "\xe2\x80\x94");
}

static const char *strip_label(int b)
{
    switch (b) {
    case SB_MAP: return g_map_state == -2 ? "Map" : "Done";
    case SB_CLEAR: return "Clear";
    case SB_DEFAULTS: return "Defaults";
    case SB_SHOW: return "Show bindings";
    default: return "Help";
    }
}

static void paint_strip(HDC dc)
{
    int b;
    SelectObject(dc, g_font);
    for (b = 0; b < SB_COUNT; b++) {
        const int armed = (b == SB_MAP && g_map_state != -2) || (b == SB_SHOW && g_show_bindings);
        const int enabled = b != SB_CLEAR || g_map_state >= 0;
        RECT r = g_btn_rc[b];
        if (armed) {
            FillRect(dc, &r, g_accent_brush);
            FrameRect(dc, &r, (HBRUSH)GetStockObject(GRAY_BRUSH));
            SetTextColor(dc, C_ON_ACC);
        } else {
            DrawFrameControl(dc, &r, DFC_BUTTON, DFCS_BUTTONPUSH | (enabled ? 0 : DFCS_INACTIVE));
            SetTextColor(dc, GetSysColor(enabled ? COLOR_BTNTEXT : COLOR_GRAYTEXT));
        }
        text_line(dc, strip_label(b), &g_btn_rc[b], DT_CENTER);
    }
    SetTextColor(dc, GetSysColor(COLOR_GRAYTEXT));
    text_line(dc, g_hint, &g_hint_rc, DT_LEFT | DT_END_ELLIPSIS);
}

static void paint_rect(HDC dc, const RECT *inv)
{
    RECT art;
    const int k = 2;
    FillRect(dc, inv, GetSysColorBrush(COLOR_BTNFACE));
    SetBkMode(dc, TRANSPARENT);
    {
        RECT padded = g_kbd_rc;
        InflateRect(&padded, S(2), S(2));
        IntersectRect(&art, inv, &padded);
    }
    if (!IsRectEmpty(&art)) {
        const int w = art.right - art.left, h = art.bottom - art.top;
        BITMAPINFO bmi;
        void *bits = NULL;
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bmp;
        memset(&bmi, 0, sizeof bmi);
        bmi.bmiHeader.biSize = sizeof bmi.bmiHeader;
        bmi.bmiHeader.biWidth = w * k;
        bmi.bmiHeader.biHeight = -h * k;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        bmp = CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
        if (bmp) {
            HBRUSH fb = CreateSolidBrush(GetSysColor(COLOR_BTNFACE));
            RECT all = { 0, 0, w * k, h * k };
            HGDIOBJ old = SelectObject(mem, bmp);
            FillRect(mem, &all, fb);
            DeleteObject(fb);
            SetBkMode(mem, TRANSPARENT);
            g_art_k = k;
            g_art_x = art.left;
            g_art_y = art.top;
            art_all(mem);
            g_art_k = 1;
            SetStretchBltMode(dc, HALFTONE);
            SetBrushOrgEx(dc, 0, 0, NULL);
            StretchBlt(dc, art.left, art.top, w, h, mem, 0, 0, w * k, h * k, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(bmp);
        }
        DeleteDC(mem);
        SelectObject(dc, g_font);
        text_parts(dc);
    }
    paint_strip(dc);
}

/* ---- pressing ------------------------------------------------------------------------ */

static void invalidate_cap(int i)
{
    RECT r;
    if (!g_panel || i < 0 || i >= g_ncaps) return;
    cap_rect(&g_caps[i], &r);
    InflateRect(&r, S(4), (int)(g_u * 0.4));
    InvalidateRect(g_panel, &r, FALSE);
}

static void mouse_release(void)
{
    const int cap = g_mouse_cap;
    g_mouse_cap = -1;
    if (cap >= 0 && cap < g_ncaps) {
        zxsession_keycap_press(g_session, &g_caps[cap], 0);
        invalidate_cap(cap);
    }
}

static void set_hint(const char *text)
{
    snprintf(g_hint, sizeof g_hint, "%s", text);
    if (g_panel) InvalidateRect(g_panel, &g_hint_rc, FALSE);
}

#define IDLE_HINT "Click and hold a key to press it. Map rebinds a key."

static void set_map_state(int state)
{
    g_map_state = state;
    if (state < 0) {
        if (g_panel) KillTimer(g_panel, IDT_CAPTURE);
        zxsession_gamepad_capture_cancel(g_session);
    }
    if (state == -2) {
        set_hint(IDLE_HINT);
    } else if (state == -1) {
        set_hint("Click a key to remap. Esc finishes.");
    } else {
        char msg[200];
        mouse_release();
        snprintf(msg, sizeof msg, "Press a key or a gamepad button for %s. Esc cancels.", zx_target_name(state));
        set_hint(msg);
        zxsession_gamepad_capture_begin(g_session);
        if (g_panel) SetTimer(g_panel, IDT_CAPTURE, 50, NULL);
    }
    if (g_panel) {
        InvalidateRect(g_panel, NULL, FALSE);
        refresh_held();
    }
}

static void bound_hint(const char *what, const char *stolen)
{
    char msg[260];
    if (stolen[0]) snprintf(msg, sizeof msg, "Bound %s (it was %s's)", what, stolen);
    else snprintf(msg, sizeof msg, "Bound %s", what);
    set_hint(msg);
}

static void refresh_held(void)
{
    int i;
    if (!g_panel) return;
    for (i = 0; i < g_ncaps && i < 256; i++) {
        const unsigned char now = cap_lit(&g_caps[i]) != 0;
        if (now != g_lit[i]) {
            g_lit[i] = now;
            invalidate_cap(i);
        }
    }
}

/* ---- layout lifecycle --------------------------------------------------------------------- */

static void fit_client(void)
{
    RECT wr, cr;
    if (!g_panel) return;
    GetWindowRect(g_panel, &wr);
    GetClientRect(g_panel, &cr);
    if (cr.right == g_total_w && cr.bottom == g_total_h) return;
    SetWindowPos(g_panel, NULL, 0, 0, (wr.right - wr.left) - cr.right + g_total_w,
                 (wr.bottom - wr.top) - cr.bottom + g_total_h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void window_size(HWND hwnd, SIZE *sz)
{
    RECT wr, cr;
    if (hwnd && GetWindowRect(hwnd, &wr) && GetClientRect(hwnd, &cr) && cr.right > 0) {
        sz->cx = (wr.right - wr.left) - cr.right + g_total_w;
        sz->cy = (wr.bottom - wr.top) - cr.bottom + g_total_h;
    } else {
        SetRect(&wr, 0, 0, g_total_w, g_total_h);
        AdjustWindowRectEx(&wr, PANEL_STYLE, FALSE, PANEL_EXSTYLE);
        sz->cx = wr.right - wr.left;
        sz->cy = wr.bottom - wr.top;
    }
}

static void rebuild(void)
{
    mouse_release();
    if (g_panel && GetCapture() == g_panel) ReleaseCapture();
    g_built_machine = machine_now();
    make_fonts();
    layout_static();
    memset(g_lit, 0, sizeof g_lit);
    if (g_panel) {
        fit_client();
        InvalidateRect(g_panel, NULL, FALSE);
        refresh_held();
    }
}

static void hide_panel(void)
{
    set_map_state(-2);
    mouse_release();
    if (GetCapture() == g_panel) ReleaseCapture();
    g_swallow_vk = 0;
    ShowWindow(g_panel, SW_HIDE);
}

/* ---- keys ---------------------------------------------------------------------------------- */

int zx_keyboard_map_key(UINT msg, WPARAM vk, LPARAM lp)
{
    const int down = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN;

    if (!g_panel) return 0;
    if (g_swallow_vk && vk == g_swallow_vk) {
        if (!down) g_swallow_vk = 0;
        return 1;
    }
    if (g_map_state == -2) return 0;
    if (vk == VK_F9 || vk == VK_F10 || vk == VK_F11 || vk == VK_F12) return 0;
    if (msg == WM_SYSKEYDOWN && vk == VK_F4) return 0;
    if (!down || (lp & (1 << 30))) return 1;
    if (vk == VK_ESCAPE) {
        set_map_state(g_map_state >= 0 ? -1 : -2);
        g_swallow_vk = vk;
        return 1;
    }
    if (g_map_state >= 0) {
        char stolen[128], name[32];
        const int target = g_map_state;
        const uint32_t ks = zx_keysym_from_msg(vk, lp);
        if (!ks) return 1;
        stolen[0] = '\0';
        zxsession_binding_set_key(g_session, target, ks, stolen, sizeof stolen);
        zxsession_keysym_name(ks, name, sizeof name);
        g_swallow_vk = vk;
        set_map_state(-1);
        bound_hint(name, stolen);
    }
    return 1;
}

static int panel_key(UINT msg, WPARAM vk, LPARAM lp)
{
    const int down = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN;
    uint32_t ks;
    int sa;

    if (zx_keyboard_map_key(msg, vk, lp)) return 1;
    if (vk == VK_F10) {
        if (down && !(lp & (1 << 30))) hide_panel();
        return 1;
    }
    if (zx_app_key(vk)) {
        if (vk == VK_F1) return 0;
        if (g_parent && down) SendMessageA(g_parent, msg, vk, lp);
        return 1;
    }
    ks = zx_keysym_from_msg(vk, lp);
    if (down && msg == WM_KEYDOWN && ks && (sa = zxsession_key_sysaction(g_session, ks)) >= 0) {
        if (!(lp & (1 << 30))) zxsession_sysaction_post(g_session, sa);
        return 1;
    }
    return zx_forward_key(g_session, msg, vk, lp);
}

/* ---- the mouse ---------------------------------------------------------------------------------- */

static int cap_at(POINT p)
{
    return zxsession_keyboard_hit(g_style, (float)((p.x - g_ox) / g_u), (float)((p.y - g_oy) / g_u));
}

static void mouse_down(HWND hwnd, POINT p)
{
    int i, b;
    SetFocus(hwnd);
    for (b = 0; b < SB_COUNT; b++) {
        if (!PtInRect(&g_btn_rc[b], p)) continue;
        switch (b) {
        case SB_MAP: set_map_state(g_map_state == -2 ? -1 : -2); return;
        case SB_CLEAR:
            if (g_map_state >= 0) {
                char msg[200];
                zxsession_binding_set_key(g_session, g_map_state, 0, NULL, 0);
                zxsession_binding_set_button(g_session, g_map_state, ZX_PAD_BTN_NONE, NULL, 0);
                snprintf(msg, sizeof msg, "%s has no key or button now", zx_target_name(g_map_state));
                set_hint(msg);
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return;
        case SB_DEFAULTS:
            zxsession_bindings_reset(g_session);
            set_hint("Every key and button is back to its default");
            InvalidateRect(hwnd, NULL, FALSE);
            return;
        case SB_SHOW:
            g_show_bindings = !g_show_bindings;
            zxsession_set_int(g_session, "keyboard_show_bindings", g_show_bindings);
            InvalidateRect(hwnd, NULL, FALSE);
            return;
        default: zx_help_show(hwnd, "keyboard"); return;
        }
    }
    i = cap_at(p);
    if (i < 0) return;
    if (g_map_state != -2) {
        /* armed: picks the key (a two-key key has no binding of its own) */
        if (g_caps[i].target >= 0 && g_caps[i].target2 < 0) set_map_state(g_caps[i].target);
        return;
    }
    mouse_release();
    if (g_caps[i].target < 0) return;
    g_mouse_cap = i;
    zxsession_keycap_press(g_session, &g_caps[i], 1);
    invalidate_cap(i);
    SetCapture(hwnd);
    refresh_held();
}

static void mouse_move(HWND hwnd, POINT p)
{
    if (g_mouse_cap >= 0 && (g_mouse_cap >= g_ncaps || cap_at(p) != g_mouse_cap)) {
        mouse_release();
        if (GetCapture() == hwnd) ReleaseCapture();
        refresh_held();
    }
}

static void mouse_up(HWND hwnd)
{
    if (g_mouse_cap >= 0) {
        mouse_release();
        refresh_held();
    }
    if (GetCapture() == hwnd) ReleaseCapture();
}

/* ---- the window -------------------------------------------------------------------------------------- */

static LRESULT CALLBACK panel_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT inv = ps.rcPaint;
        const int w = inv.right - inv.left, h = inv.bottom - inv.top;
        if (w > 0 && h > 0) {
            HDC mem = CreateCompatibleDC(dc);
            HBITMAP bmp = CreateCompatibleBitmap(dc, w, h);
            HGDIOBJ oldbmp = SelectObject(mem, bmp), oldfont = SelectObject(mem, g_font);
            SetViewportOrgEx(mem, -inv.left, -inv.top, NULL);
            paint_rect(mem, &inv);
            SetViewportOrgEx(mem, 0, 0, NULL);
            BitBlt(dc, inv.left, inv.top, w, h, mem, 0, 0, SRCCOPY);
            SelectObject(mem, oldfont);
            SelectObject(mem, oldbmp);
            DeleteObject(bmp);
            DeleteDC(mem);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_LBUTTONDOWN: {
        POINT p;
        p.x = GET_X_LPARAM(lp);
        p.y = GET_Y_LPARAM(lp);
        mouse_down(hwnd, p);
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT p;
        p.x = GET_X_LPARAM(lp);
        p.y = GET_Y_LPARAM(lp);
        mouse_move(hwnd, p);
        return 0;
    }
    case WM_LBUTTONUP:
        mouse_up(hwnd);
        return 0;
    case WM_CAPTURECHANGED:
        if ((HWND)lp != hwnd) {
            mouse_release();
            refresh_held();
        }
        return 0;
    case WM_TIMER:
        if (wp == IDT_CAPTURE) {
            int button;
            if (g_map_state < 0) {
                KillTimer(hwnd, IDT_CAPTURE);
            } else if (zxsession_gamepad_capture_poll(g_session, &button)) {
                char stolen[128];
                const int target = g_map_state;
                stolen[0] = '\0';
                zxsession_binding_set_button(g_session, target, button, stolen, sizeof stolen);
                set_map_state(-1);
                bound_hint(zx_pad_button_name(button), stolen);
            }
        } else if (wp == IDT_HELD) {
            if (g_built_machine != machine_now()) rebuild();
            refresh_held();
        }
        return 0;
    case WM_KEYDOWN: case WM_SYSKEYDOWN: case WM_KEYUP: case WM_SYSKEYUP:
        if (panel_key(msg, wp, lp)) return 0;
        break;
    case WM_SYSCHAR:
        if (wp != ' ' && g_parent) { SendMessageA(g_parent, msg, wp, lp); return 0; }
        break;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE) {
            const HWND other = (HWND)lp;
            mouse_release();
            if (GetCapture() == hwnd) ReleaseCapture();
            g_swallow_vk = 0;
            if (!other || GetWindowThreadProcessId(other, NULL) != GetCurrentThreadId())
                zxsession_release_all(g_session);
            refresh_held();
        }
        break;
    case WM_SHOWWINDOW:
        if (wp) {
            refresh_held();
            SetTimer(hwnd, IDT_HELD, 40, NULL);
        } else {
            KillTimer(hwnd, IDT_HELD);
        }
        break;
    case WM_GETMINMAXINFO:
        if (g_total_w) {
            MINMAXINFO *mm = (MINMAXINFO *)lp;
            SIZE sz;
            window_size(hwnd, &sz);
            mm->ptMinTrackSize.x = mm->ptMaxTrackSize.x = mm->ptMaxSize.x = sz.cx;
            mm->ptMinTrackSize.y = mm->ptMaxTrackSize.y = mm->ptMaxSize.y = sz.cy;
            return 0;
        }
        break;
    case WM_DPICHANGED: {
        const RECT *r = (const RECT *)lp;
        g_dpi = HIWORD(wp);
        rebuild();
        SetWindowPos(hwnd, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        fit_client();
        return 0;
    }
    case WM_CLOSE:
        hide_panel();
        return 0;
    case WM_DESTROY:
        mouse_release();
        set_map_state(-2);
        g_panel = NULL;
        g_built_machine = -1;
        free_fonts();
        break;
    default:
        break;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static int create_panel(void)
{
    static int registered;
    HINSTANCE inst = GetModuleHandleA(NULL);
    RECT want;

    g_show_bindings = zxsession_get_int(g_session, "keyboard_show_bindings", 0) > 0;
    if (!registered) {
        WNDCLASSEXA wc;
        memset(&wc, 0, sizeof wc);
        wc.cbSize = sizeof wc;
        wc.lpfnWndProc = panel_proc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.lpszClassName = PANEL_CLASS;
        registered = RegisterClassExA(&wc) != 0;
    }
    if (!g_accent_brush)
        g_accent_brush = CreateSolidBrush(rgb_of(ZXSESSION_ACCENT_RGB));
    g_dpi = zx_window_dpi(g_parent);
    make_fonts();
    layout_static();
    g_built_machine = machine_now();
    SetRect(&want, 0, 0, g_total_w, g_total_h);
    AdjustWindowRectEx(&want, PANEL_STYLE, FALSE, PANEL_EXSTYLE);
    g_panel = CreateWindowExA(PANEL_EXSTYLE, PANEL_CLASS, "Keyboard", PANEL_STYLE,
                              CW_USEDEFAULT, CW_USEDEFAULT, want.right - want.left, want.bottom - want.top,
                              g_parent, NULL, inst, NULL);
    if (!g_panel) return 0;
    zx_help_set_context(g_panel, "keyboard", 1);
    if (zx_window_dpi(g_panel) != g_dpi) {
        g_dpi = zx_window_dpi(g_panel);
        rebuild();
    }
    fit_client();
    memset(g_lit, 0, sizeof g_lit);
    set_map_state(-2);
    return 1;
}

void zx_keyboard_window_toggle(HWND parent, zxsession *session)
{
    g_session = session;
    if (parent) g_parent = parent;
    if (!g_panel && !create_panel()) return;
    if (IsWindowVisible(g_panel)) {
        hide_panel();
    } else {
        if (g_built_machine != machine_now()) rebuild();
        ShowWindow(g_panel, SW_SHOW);
        SetForegroundWindow(g_panel);
    }
}

int zx_keyboard_window_visible(void)
{
    return g_panel && IsWindowVisible(g_panel);
}

void zx_keyboard_window_refresh(void)
{
    if (!g_panel) return;
    if (IsWindowVisible(g_panel)) {
        if (g_built_machine != machine_now()) rebuild();
        InvalidateRect(g_panel, NULL, FALSE);
    } else {
        g_built_machine = -1;
    }
}
