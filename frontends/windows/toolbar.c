/*
 * The toolbar: a custom-drawn strip over the picture with the easy switch
 * the user asked for -- a two-segment FujiNet | SpectraNet toggle (the
 * current card mode in the accent, both greyed out with no card) -- then the
 * card's NMI button (pressed while the mouse button is down: held two seconds
 * it takes SpectraNet back to FujiNet), Reset and Power Cycle.
 *
 * Drawn by hand rather than with the common toolbar control: a segmented
 * toggle, a hold button and the accent colour are not things that control
 * does, and the strip is a few rectangles.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "toolbar.h"

#include "win_common.h"

#define TB_CLASS "FujiNetGoSpectrumToolbar"

enum { B_FUJINET, B_SPECTRANET, B_NMI, B_RESET, B_POWER, B_COUNT };

/* Layout in 96-dpi units: x, width. */
#define TB_H 36
#define SEG_W 92
#define BTN_W 80

static HWND g_bar;
static zxsession *g_session;
static zx_toolbar_hooks g_hooks;
static HFONT g_font, g_bold;
static int g_dpi = 96;
static int g_pressed = -1;          /* the button the mouse is down on */
static int g_hot = -1;
static int g_mode_shown = -2;

static int S(int v) { return zx_scale(v, g_dpi); }

static RECT button_rect(int b)
{
    RECT r;
    const int top = S(5), bottom = S(TB_H) - S(5);
    int x = S(10);
    switch (b) {
    case B_FUJINET:     SetRect(&r, x, top, x + S(SEG_W), bottom); break;
    case B_SPECTRANET:  SetRect(&r, x + S(SEG_W), top, x + 2 * S(SEG_W) + S(16), bottom); break;
    case B_NMI:         x += 2 * S(SEG_W) + S(16) + S(24); SetRect(&r, x, top, x + S(56), bottom); break;
    case B_RESET:       x += 2 * S(SEG_W) + S(16) + S(24) + S(56) + S(8); SetRect(&r, x, top, x + S(BTN_W - 20), bottom); break;
    default:            x += 2 * S(SEG_W) + S(16) + S(24) + S(56) + S(8) + S(BTN_W - 20) + S(8);
                        SetRect(&r, x, top, x + S(BTN_W + 20), bottom); break;
    }
    return r;
}

static int hit(int px, int py)
{
    POINT p = { px, py };
    for (int b = 0; b < B_COUNT; b++) {
        RECT r = button_rect(b);
        if (PtInRect(&r, p)) return b;
    }
    return -1;
}

static int card_mode(void)
{
    return zxsession_card_mode(g_session);
}

static void remake_fonts(void)
{
    if (g_font) DeleteObject(g_font);
    if (g_bold) DeleteObject(g_bold);
    g_font = zx_make_font(g_dpi, 0, FW_NORMAL, NULL);
    g_bold = zx_make_font(g_dpi, 0, FW_BOLD, NULL);
}

static void draw_text(HDC dc, const char *text, RECT *r, COLORREF colour, HFONT font)
{
    wchar_t *w = zx_wide_dup(text);
    HGDIOBJ old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, colour);
    if (w) DrawTextW(dc, w, -1, r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, old);
    free(w);
}

static COLORREF accent(void)
{
    return RGB((ZXSESSION_ACCENT_RGB >> 16) & 0xff, (ZXSESSION_ACCENT_RGB >> 8) & 0xff, ZXSESSION_ACCENT_RGB & 0xff);
}

static void paint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    RECT rc, line;
    HDC mem;
    HBITMAP bmp, oldbmp;
    const int mode = card_mode();
    const int has_card = mode != ZX_CARD_OFF;
    GetClientRect(hwnd, &rc);
    mem = CreateCompatibleDC(dc);
    bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
    oldbmp = SelectObject(mem, bmp);
    FillRect(mem, &rc, GetSysColorBrush(COLOR_BTNFACE));
    line = rc;
    line.top = rc.bottom - 1;
    FillRect(mem, &line, GetSysColorBrush(COLOR_BTNSHADOW));

    /* the switch: one rounded track, the current mode's half in the accent */
    {
        const RECT a = button_rect(B_FUJINET), b = button_rect(B_SPECTRANET);
        RECT track = { a.left, a.top, b.right, a.bottom };
        const int radius = S(8);
        HBRUSH track_brush = CreateSolidBrush(has_card ? RGB(0xF4, 0xF4, 0xF4) : RGB(0xDA, 0xDA, 0xDA));
        HBRUSH acc = CreateSolidBrush(has_card ? accent() : RGB(0xC0, 0xC0, 0xC0));
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(0x80, 0x80, 0x80));
        HGDIOBJ oldp = SelectObject(mem, pen), oldb = SelectObject(mem, track_brush);
        RoundRect(mem, track.left, track.top, track.right, track.bottom, radius * 2, radius * 2);
        if (mode == ZX_CARD_FUJINET || mode == ZX_CARD_SPECTRANET) {
            RECT seg = mode == ZX_CARD_FUJINET ? a : b;
            SelectObject(mem, acc);
            InflateRect(&seg, -S(2), -S(2));
            RoundRect(mem, seg.left, seg.top, seg.right, seg.bottom, radius * 2 - S(4), radius * 2 - S(4));
        }
        SelectObject(mem, oldb);
        SelectObject(mem, oldp);
        DeleteObject(track_brush);
        DeleteObject(acc);
        DeleteObject(pen);
        {
            RECT ta = a, tb = b;
            const COLORREF off = has_card ? RGB(0x20, 0x20, 0x20) : RGB(0x90, 0x90, 0x90);
            draw_text(mem, "FujiNet", &ta, mode == ZX_CARD_FUJINET ? RGB(0x10, 0x10, 0x10) : off,
                      mode == ZX_CARD_FUJINET ? g_bold : g_font);
            draw_text(mem, "SpectraNet", &tb, mode == ZX_CARD_SPECTRANET ? RGB(0x10, 0x10, 0x10) : off,
                      mode == ZX_CARD_SPECTRANET ? g_bold : g_font);
        }
    }
    /* the push buttons */
    for (int i = B_NMI; i < B_COUNT; i++) {
        RECT r = button_rect(i);
        const int down = g_pressed == i;
        const int enabled = i != B_NMI || has_card;
        UINT st = DFCS_BUTTONPUSH | (down ? DFCS_PUSHED : 0) | (enabled ? 0 : DFCS_INACTIVE);
        RECT t = r;
        DrawFrameControl(mem, &r, DFC_BUTTON, st);
        if (down) OffsetRect(&t, 1, 1);
        draw_text(mem, i == B_NMI ? "NMI" : i == B_RESET ? "Reset" : "Power Cycle", &t,
                  enabled ? GetSysColor(COLOR_BTNTEXT) : GetSysColor(COLOR_GRAYTEXT), g_font);
    }
    BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldbmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(hwnd, &ps);
}

static void press_end(void)
{
    if (g_pressed == B_NMI) zxsession_card_button(g_session, 0);
    g_pressed = -1;
    if (GetCapture() == g_bar) ReleaseCapture();
    InvalidateRect(g_bar, NULL, FALSE);
}

static LRESULT CALLBACK bar_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        paint(hwnd);
        return 0;
    case WM_DPICHANGED:
    case WM_SIZE:
        g_dpi = zx_window_dpi(hwnd);
        remake_fonts();
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_LBUTTONDOWN: {
        const int b = hit((short)LOWORD(lp), (short)HIWORD(lp));
        if (b < 0) return 0;
        SetFocus(GetParent(hwnd));
        if (b == B_NMI) {
            if (card_mode() == ZX_CARD_OFF) return 0;
            g_pressed = b;
            SetCapture(hwnd);
            zxsession_card_button(g_session, 1);
        } else if (b == B_RESET || b == B_POWER) {
            g_pressed = b;
            SetCapture(hwnd);
        } else if (card_mode() != ZX_CARD_OFF && b != card_mode()) {
            /* B_FUJINET == ZX_CARD_FUJINET, B_SPECTRANET == ZX_CARD_SPECTRANET */
            zxsession_set_card_mode(g_session, b);
            if (g_hooks.mode_changed) g_hooks.mode_changed();
        }
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }
    case WM_LBUTTONUP: {
        const int was = g_pressed;
        const int over = hit((short)LOWORD(lp), (short)HIWORD(lp));
        if (was < 0) return 0;
        press_end();
        if (was == over) {
            if (was == B_RESET) zxsession_reset(g_session);
            else if (was == B_POWER && g_hooks.power_cycle) g_hooks.power_cycle();
        }
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (g_pressed == B_NMI) zxsession_card_button(g_session, 0);
        g_pressed = -1;
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_MOUSEMOVE: {
        const int b = hit((short)LOWORD(lp), (short)HIWORD(lp));
        if (b != g_hot) {
            g_hot = b;
            SetCursor(LoadCursor(NULL, b >= 0 ? IDC_HAND : IDC_ARROW));
        }
        return 0;
    }
    case WM_SETCURSOR:
        SetCursor(LoadCursor(NULL, g_hot >= 0 ? IDC_HAND : IDC_ARROW));
        return TRUE;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int zx_toolbar_height(int dpi)
{
    return zx_scale(TB_H, dpi);
}

HWND zx_toolbar_create(HWND parent, zxsession *session, const zx_toolbar_hooks *hooks)
{
    HINSTANCE inst = GetModuleHandleA(NULL);
    WNDCLASSEXW wc;
    g_session = session;
    g_hooks = *hooks;
    g_dpi = zx_window_dpi(parent);
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = bar_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = L"" TB_CLASS;
    RegisterClassExW(&wc);
    remake_fonts();
    g_bar = CreateWindowExW(0, L"" TB_CLASS, L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, 0, 0, 10, zx_toolbar_height(g_dpi),
                            parent, NULL, inst, NULL);
    return g_bar;
}

void zx_toolbar_refresh(void)
{
    const int mode = g_session ? card_mode() : -1;
    if (g_bar && mode != g_mode_shown) {
        g_mode_shown = mode;
        InvalidateRect(g_bar, NULL, FALSE);
    }
}

void zx_toolbar_release(void)
{
    if (g_pressed >= 0) press_end();
}
