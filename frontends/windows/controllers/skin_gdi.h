/*
 * GDI drawing helpers the Controllers and Keyboard windows share: shapes at a
 * supersampled scale (GDI has no anti-aliasing: the art is drawn at k times
 * the size into a memory bitmap and shrunk with HALFTONE, the text goes on
 * after at the window's own size), colours, and UTF-8 text.
 *
 * Included by a .c file that has already defined `static int S(int)` (96-dpi
 * units to pixels); each includer gets its own copy of the state.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../win_common.h"

/* One art pass draws the client rectangle with its top-left at (g_art_x,
 * g_art_y) into a bitmap g_art_k times the size. */
static int g_art_k = 1, g_art_x, g_art_y;

static inline int AX(double v) { return (int)floor((v - g_art_x) * g_art_k + 0.5); }
static inline int AY(double v) { return (int)floor((v - g_art_y) * g_art_k + 0.5); }
static inline int AL(double v) { return (int)floor(v * g_art_k + 0.5); }

static inline COLORREF rgb_of(unsigned v)
{
    return RGB((v >> 16) & 0xff, (v >> 8) & 0xff, v & 0xff);
}

/* A colour a fraction of the way from a to b. */
static inline COLORREF mix(COLORREF a, COLORREF b, int pct)
{
    return RGB(GetRValue(a) + (GetRValue(b) - GetRValue(a)) * pct / 100,
               GetGValue(a) + (GetGValue(b) - GetGValue(a)) * pct / 100,
               GetBValue(a) + (GetBValue(b) - GetBValue(a)) * pct / 100);
}

static inline void poly(HDC dc, const POINT *pt, int n, COLORREF fill, COLORREF line, double lw)
{
    HBRUSH b = CreateSolidBrush(fill);
    HPEN p = CreatePen(PS_SOLID, lw > 0 ? AL(lw) : 0, line);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, lw > 0 ? (HGDIOBJ)p : GetStockObject(NULL_PEN));
    Polygon(dc, pt, n);
    SelectObject(dc, op);
    SelectObject(dc, ob);
    DeleteObject(p);
    DeleteObject(b);
}

static inline void ellipse(HDC dc, double cx, double cy, double rx, double ry, COLORREF fill, COLORREF line, double lw)
{
    HBRUSH b = CreateSolidBrush(fill);
    HPEN p = CreatePen(PS_SOLID, lw > 0 ? AL(lw) : 0, line);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, lw > 0 ? (HGDIOBJ)p : GetStockObject(NULL_PEN));
    Ellipse(dc, AX(cx - rx), AY(cy - ry), AX(cx + rx), AY(cy + ry));
    SelectObject(dc, op);
    SelectObject(dc, ob);
    DeleteObject(p);
    DeleteObject(b);
}

static inline void rrect(HDC dc, double x, double y, double w, double h, double rad, COLORREF fill, COLORREF line,
                  double lw)
{
    HBRUSH b = CreateSolidBrush(fill);
    HPEN p = CreatePen(PS_SOLID, lw > 0 ? AL(lw) : 0, line);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, lw > 0 ? (HGDIOBJ)p : GetStockObject(NULL_PEN));
    RoundRect(dc, AX(x), AY(y), AX(x + w), AY(y + h), AL(rad * 2), AL(rad * 2));
    SelectObject(dc, op);
    SelectObject(dc, ob);
    DeleteObject(p);
    DeleteObject(b);
}

/* A filled triangle (the joystick arrows). dir: 0 up, 1 down, 2 left, 3 right. */
static inline void tri(HDC dc, double cx, double cy, double hw, double hh, int dir, COLORREF col)
{
    POINT pt[3];
    switch (dir) {
    case 0: pt[0].x = AX(cx); pt[0].y = AY(cy - hh); pt[1].x = AX(cx + hw); pt[1].y = AY(cy + hh);
            pt[2].x = AX(cx - hw); pt[2].y = pt[1].y; break;
    case 1: pt[0].x = AX(cx); pt[0].y = AY(cy + hh); pt[1].x = AX(cx + hw); pt[1].y = AY(cy - hh);
            pt[2].x = AX(cx - hw); pt[2].y = pt[1].y; break;
    case 2: pt[0].x = AX(cx - hh); pt[0].y = AY(cy); pt[1].x = AX(cx + hh); pt[1].y = AY(cy + hw);
            pt[2].x = pt[1].x; pt[2].y = AY(cy - hw); break;
    default: pt[0].x = AX(cx + hh); pt[0].y = AY(cy); pt[1].x = AX(cx - hh); pt[1].y = AY(cy + hw);
            pt[2].x = pt[1].x; pt[2].y = AY(cy - hw); break;
    }
    poly(dc, pt, 3, col, col, 0.5);
}

/* UTF-8 through DrawTextW. */
static inline int text_out(HDC dc, const char *utf8, RECT *rc, UINT fmt)
{
    wchar_t w[256];
    if (!utf8 || !*utf8) return 0;
    if (MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w, (int)(sizeof w / sizeof w[0])) <= 0) return 0;
    return DrawTextW(dc, w, -1, rc, fmt | DT_NOPREFIX);
}

static inline void text_line(HDC dc, const char *utf8, const RECT *rc, UINT fmt)
{
    RECT r = *rc;
    text_out(dc, utf8, &r, fmt | DT_SINGLELINE | DT_VCENTER);
}

/* Centred both ways, wrapped. */
static inline void text_block(HDC dc, const char *utf8, const RECT *rc)
{
    RECT m = *rc;
    int h;
    InflateRect(&m, -S(1), 0);
    h = text_out(dc, utf8, &m, DT_CENTER | DT_WORDBREAK | DT_CALCRECT);
    m.left = rc->left + S(1);
    m.right = rc->right - S(1);
    m.top = rc->top + ((rc->bottom - rc->top) - h) / 2;
    if (m.top < rc->top) m.top = rc->top;
    m.bottom = rc->bottom;
    text_out(dc, utf8, &m, DT_CENTER | DT_WORDBREAK);
}

/* The width of utf8 in the DC's current font. */
static inline int text_width(HDC dc, const char *utf8)
{
    wchar_t w[256];
    SIZE sz;
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w, (int)(sizeof w / sizeof w[0]));
    if (n <= 1 || !GetTextExtentPoint32W(dc, w, n - 1, &sz)) return 0;
    return sz.cx;
}

/* A font of a face, px pixels at 96 dpi, scaled to dpi. */
static inline HFONT face_font(int dpi, int px, int weight, const char *face)
{
    LOGFONTA lf;
    memset(&lf, 0, sizeof lf);
    lf.lfHeight = -MulDiv(px, dpi, 96);
    lf.lfWeight = weight;
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfQuality = ANTIALIASED_QUALITY;
    snprintf(lf.lfFaceName, sizeof lf.lfFaceName, "%s", face);
    return CreateFontIndirectA(&lf);
}
