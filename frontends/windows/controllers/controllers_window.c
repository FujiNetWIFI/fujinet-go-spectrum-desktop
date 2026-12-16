/*
 * The Win32 Controllers window (F9): the selected model's own case strip with
 * its RESET and POWER buttons, the FujiNet card's NMI button and its
 * FujiNet | SpectraNet slide switch, and the two Competition Pro joysticks
 * under the sockets they are plugged into -- drawn from the session's layout
 * (zxsession_controls_layout, in layout units, one key pitch each), so every
 * frontend shows the same thing. Under each joystick the combo box for its
 * interface; then the gamepads with their assignments and Map mode.
 *
 * Mouse: a press on a joystick arrow, a fire button, the NMI button holds that
 * target (zxsession_pointer_press, zxsession_card_button) until the button is
 * let go -- the raw button-down and button-up, never a click: the machine scans
 * its input once per frame, so a press present only for the instant of a click
 * falls between scans. A drag from a joystick's plate centre tilts it eight
 * ways (zxsession_pointer_joy with zxsession_stick_from_vector). RESET, POWER
 * and the switch act when the button is let go inside them. The mouse is
 * captured on press; letting go anywhere, losing the capture, hiding or
 * deactivating the window releases whatever the pointer holds.
 *
 * What the machine sees held -- keyboard, gamepads and this window together
 * (zxsession_target_held) -- is polled every 40 ms and painted in the accent,
 * so the window doubles as a joystick and gamepad tester.
 *
 * FIXED SIZE: laid out once for the case strip, the joysticks, three gamepad
 * rows and the Map row, in a caption-only tool window with no thick frame and
 * no maximize box, so neither Map mode nor a long gamepad name changes its
 * size.
 *
 * MAP MODE: Map arms a two-step rebind -- click a part to pick the target
 * (the two session actions below the joysticks too), then press a host key OR
 * a gamepad button (Esc cancels). While armed the parts show what drives
 * them, typing does not reach the machine, and rebinding steals the key from
 * whatever held it. "Show bindings" shows the same legends outside Map mode.
 * The Spectrum's keys are bound in the Keyboard window (F10).
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "controllers_window.h"

/* GET_X_LPARAM / GET_Y_LPARAM live here, not in windows.h. */
#include <windowsx.h>

#include <stdlib.h>

#include "../help/help_window.h"
#include "../key_forward.h"
#include "../win_common.h"

#define PANEL_CLASS   "FujiNetGoSpectrumControllers"
#define PANEL_STYLE   (WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN)
#define PANEL_EXSTYLE WS_EX_TOOLWINDOW

/* Sizes at 96 dpi; S() scales them to the window's. */
#define U96         38      /* pixels per layout unit (a key pitch) */
#define MARGIN      12
#define HEAD_H      22
#define ROW_H       26      /* one gamepad's row */
#define PAD_ROWS     3      /* gamepad rows the window has room for */
#define SEG_W       64      /* Automatic / Joystick 1 / Joystick 2 */
#define BTN_H       28
#define COMBO_H     24
#define COMBO_W    210
#define HELP_W      60

#define IDT_CAPTURE 1
#define IDT_HELD    2
#define IDT_PADS    3
#define IDC_JOY_COMBO 700       /* + port */

/* The strip's buttons (everything below the joysticks that is pressed). */
enum { SB_MAP, SB_CLEAR, SB_DEFAULTS, SB_SHOW, SB_ACT_STOP, SB_ACT_TAPE, SB_HELP, SB_COUNT };

typedef struct {
    unsigned generation;
    int count, assign[PAD_ROWS], effective[PAD_ROWS];
} pads_state;

static HWND g_panel, g_parent, g_joy_combo[ZX_PLAYERS];
static zxsession *g_session;
static int g_dpi = 96;

/* Map mode: -2 idle, -1 armed and waiting for a target, >= 0 waiting for a
 * key or pad button to bind to that target. */
static int g_map_state = -2;
static int g_show_bindings;
static WPARAM g_swallow_vk;     /* the key Map took: its repeats and release too */
static char g_hint[300];

/* The layout (units), and where it sits in the client. */
static const zx_control *g_layout;
static int g_nlayout;
static float g_lw, g_lh;
static int g_built_machine = -1, g_built_types[ZX_PLAYERS] = { -1, -1 }, g_built_mode = -1;
static double g_u, g_ox, g_oy;
static struct { double cx, cy, r, bw; } g_disc[ZX_PLAYERS];      /* per joystick: the plate centre, its half width, the base width */

/* What the pointer holds. */
static int g_mouse_part = -1;       /* a pressed part (layout index) */
static int g_mouse_port = -1;       /* a stick drag */
static int g_mouse_action = -1;     /* a pressed session action button */
static unsigned g_stick_mask[ZX_PLAYERS];  /* the bits last given to zxsession_pointer_joy */

/* What was last painted as held, by target. */
static unsigned char g_shown[ZX_TARGET_COUNT];

static pads_state g_pads_shown;
static int g_total_w, g_total_h;
static RECT g_case_rc, g_gp_rc, g_gp_head_rc, g_gp_row_rc[PAD_ROWS];
static RECT g_btn_rc[SB_COUNT], g_hint_rc;

static HBRUSH g_accent_brush;
static HFONT g_font, g_bold, g_legend, g_small, g_badge, g_tiny;

static void refresh_held(void);
static void zx_controllers_binding_label(int target, char *out, int outsz);

static int S(int v) { return zx_scale(v, g_dpi); }

#include "skin_gdi.h"

/* ---- fonts ------------------------------------------------------------------ */

static void free_fonts(void)
{
    HFONT *f[] = { &g_font, &g_bold, &g_legend, &g_small, &g_badge, &g_tiny };
    size_t i;
    for (i = 0; i < sizeof f / sizeof f[0]; i++)
        if (*f[i]) { DeleteObject(*f[i]); *f[i] = NULL; }
}

static void make_fonts(void)
{
    free_fonts();
    g_font = zx_make_font(g_dpi, 0, FW_NORMAL, NULL);
    g_bold = zx_make_font(g_dpi, 0, FW_BOLD, NULL);
    g_legend = zx_make_font(g_dpi, 11, FW_BOLD, NULL);     /* socket labels, button legends */
    g_small = zx_make_font(g_dpi, 9, FW_BOLD, NULL);       /* RESET, POWER */
    g_badge = face_font(g_dpi, 19, FW_BOLD, "Arial");      /* the model's badge */
    g_tiny = zx_make_font(g_dpi, 10, FW_NORMAL, NULL);     /* Map legends */
}

#define C_ACCENT   rgb_of(ZXSESSION_ACCENT_RGB)
#define C_ACCENT_D rgb_of(ZXSESSION_ACCENT_DARK_RGB)
#define C_ON_ACC   RGB(0x14, 0x14, 0x14)         /* dark text on the accent */

/* ---- art: GDI at a supersampled scale ------------------------------------------- */

/* The pixel rectangle of a layout part. */
static void part_box(const zx_control *c, double *x, double *y, double *w, double *h)
{
    *x = g_ox + (double)c->x * g_u;
    *y = g_oy + (double)c->y * g_u;
    *w = (double)c->w * g_u;
    *h = (double)c->h * g_u;
}

static void part_rect(const zx_control *c, RECT *r)
{
    double x, y, w, h;
    part_box(c, &x, &y, &w, &h);
    SetRect(r, (int)floor(x), (int)floor(y), (int)ceil(x + w), (int)ceil(y + h));
}

static int binding_mode(void)
{
    return g_map_state != -2 || g_show_bindings;
}

/* Whether a part is shown held: what the machine sees, in the accent. In Map
 * mode the armed target is the one lit. */
static int part_lit(const zx_control *c)
{
    if (c->target < 0) return 0;
    if (g_map_state != -2) return g_map_state >= 0 && c->target == g_map_state;
    if (c->kind == ZX_CTL_CARD_BUTTON) return g_mouse_part >= 0 && &g_layout[g_mouse_part] == c;
    return g_shown[c->target] != 0;
}

static int card_off(void)
{
    return zxsession_card_mode(g_session) == ZX_CARD_OFF;
}

static void case_colours(uint32_t *body, uint32_t *edge, uint32_t *text)
{
    zx_case_colours(g_built_machine >= 0 ? g_built_machine : ZX_MACHINE_48K, body, edge, text);
}

static void art_case(HDC dc, const zx_control *c)
{
    double x, y, w, h;
    uint32_t body, edge, text;
    part_box(c, &x, &y, &w, &h);
    case_colours(&body, &edge, &text);
    rrect(dc, x, y, w, h, g_u * 0.3, rgb_of(edge), mix(rgb_of(edge), RGB(0, 0, 0), 40), 1.0);
    rrect(dc, x + g_u * 0.06, y + g_u * 0.06, w - g_u * 0.12, h - g_u * 0.12, g_u * 0.26, rgb_of(body),
          rgb_of(body), 0);
}

/* The flash: four parallel 45-degree stripes filling the rectangle. */
static void art_rainbow(HDC dc, const zx_control *c)
{
    static const unsigned col[4] = { ZX_SKIN_RAINBOW_RED, ZX_SKIN_RAINBOW_YELLOW, ZX_SKIN_RAINBOW_GREEN,
                                     ZX_SKIN_RAINBOW_CYAN };
    double x, y, w, h, sw;
    int i;
    part_box(c, &x, &y, &w, &h);
    sw = (w - h) / 4;
    if (sw < g_u * 0.1) sw = g_u * 0.1, h = w - 4 * sw;
    for (i = 0; i < 4; i++) {
        const double x0 = x + i * sw;
        POINT pt[4];
        pt[0].x = AX(x0);          pt[0].y = AY(y + h);
        pt[1].x = AX(x0 + sw);     pt[1].y = AY(y + h);
        pt[2].x = AX(x0 + sw + h); pt[2].y = AY(y);
        pt[3].x = AX(x0 + h);      pt[3].y = AY(y);
        poly(dc, pt, 4, rgb_of(col[i]), rgb_of(col[i]), 0);
    }
}

/* The 128's heatsink ribs: dark vertical bars on the case. */
static void art_grille(HDC dc, const zx_control *c)
{
    double x, y, w, h;
    uint32_t body, edge, text;
    int i;
    const int ribs = 14;
    part_box(c, &x, &y, &w, &h);
    case_colours(&body, &edge, &text);
    rrect(dc, x, y, w, h, g_u * 0.1, mix(rgb_of(body), RGB(0, 0, 0), 55), mix(rgb_of(edge), RGB(0, 0, 0), 30), 1.0);
    for (i = 0; i < ribs; i++) {
        const double rx = x + g_u * 0.18 + (w - g_u * 0.36) * i / (ribs - 1) - g_u * 0.06;
        rrect(dc, rx, y + g_u * 0.15, g_u * 0.12, h - g_u * 0.3, g_u * 0.04, mix(rgb_of(body), RGB(255, 255, 255), 14),
              mix(rgb_of(body), RGB(0, 0, 0), 60), 0.5);
    }
}

/* The datacorder: a cassette window with two spools, and piano keys. */
static void art_tape(HDC dc, const zx_control *c)
{
    double x, y, w, h;
    uint32_t body, edge, text;
    int i;
    part_box(c, &x, &y, &w, &h);
    case_colours(&body, &edge, &text);
    rrect(dc, x, y, w, h, g_u * 0.12, mix(rgb_of(body), RGB(0, 0, 0), 30), mix(rgb_of(body), RGB(0, 0, 0), 62), 1.0);
    /* the cassette window */
    rrect(dc, x + g_u * 0.2, y + g_u * 0.18, w - g_u * 0.4, h * 0.52, g_u * 0.08, RGB(0x1a, 0x1a, 0x1c), RGB(0x08, 0x08, 0x0a), 0.8);
    for (i = 0; i < 2; i++) {
        const double cx = x + w * (i ? 0.7 : 0.3), cy = y + g_u * 0.18 + h * 0.26;
        const double r = h * 0.19;
        ellipse(dc, cx, cy, r, r, RGB(0xc8, 0xc8, 0xcc), RGB(0x60, 0x60, 0x66), 0.8);
        ellipse(dc, cx, cy, r * 0.45, r * 0.45, RGB(0x1a, 0x1a, 0x1c), RGB(0x40, 0x40, 0x44), 0.5);
    }
    /* the keys: RECORD REWIND PLAY FF STOP/EJECT */
    for (i = 0; i < 5; i++) {
        const double kw = (w - g_u * 0.4) / 5;
        rrect(dc, x + g_u * 0.2 + i * kw + g_u * 0.03, y + h * 0.76, kw - g_u * 0.06, h * 0.18, g_u * 0.04,
              i == 0 ? RGB(0xc0, 0x30, 0x28) : RGB(0xb8, 0xba, 0xbe), RGB(0x30, 0x30, 0x34), 0.6);
    }
}

/* The +3's 3" drive: the slot and the eject button. */
static void art_drive(HDC dc, const zx_control *c)
{
    double x, y, w, h;
    uint32_t body, edge, text;
    part_box(c, &x, &y, &w, &h);
    case_colours(&body, &edge, &text);
    rrect(dc, x, y, w, h, g_u * 0.12, mix(rgb_of(body), RGB(255, 255, 255), 8), mix(rgb_of(body), RGB(0, 0, 0), 62), 1.0);
    rrect(dc, x + g_u * 0.35, y + h * 0.3, w - g_u * 1.7, h * 0.18, g_u * 0.05, RGB(0x04, 0x04, 0x06), RGB(0x30, 0x30, 0x34), 0.8);
    rrect(dc, x + w - g_u * 1.05, y + h * 0.58, g_u * 0.7, h * 0.2, g_u * 0.05, RGB(0x30, 0x30, 0x34), RGB(0x10, 0x10, 0x12), 0.6);
}

/* A small rubber/plastic button (RESET, POWER). */
static void art_button(HDC dc, const zx_control *c, int down)
{
    double x, y, w, h;
    uint32_t body, edge, text;
    part_box(c, &x, &y, &w, &h);
    case_colours(&body, &edge, &text);
    if (down) y += g_u * 0.04;
    rrect(dc, x, y, w, h, g_u * 0.14, mix(rgb_of(body), RGB(0, 0, 0), 50), mix(rgb_of(body), RGB(0, 0, 0), 70), 0.8);
    rrect(dc, x + g_u * 0.05, y + g_u * 0.04, w - g_u * 0.1, h - g_u * 0.14, g_u * 0.12,
          part_lit(c) ? C_ACCENT : mix(rgb_of(body), RGB(255, 255, 255), down ? 14 : 22), mix(rgb_of(body), RGB(255, 255, 255), 8), 0.6);
}

/* The FujiNet | SpectraNet slide switch: a slot, the knob on the current side. */
static void art_mode_switch(HDC dc, const zx_control *c)
{
    double x, y, w, h, kx;
    const int mode = zxsession_card_mode(g_session);
    const int off = mode == ZX_CARD_OFF;
    part_box(c, &x, &y, &w, &h);
    rrect(dc, x, y, w, h, h / 2, RGB(0x0a, 0x0a, 0x0c), RGB(0x58, 0x58, 0x5e), 1.0);
    kx = mode == ZX_CARD_SPECTRANET ? x + w / 2 : x;
    rrect(dc, kx + g_u * 0.05, y + g_u * 0.05, w / 2 - g_u * 0.1, h - g_u * 0.1, (h - g_u * 0.1) / 2,
          off ? RGB(0x60, 0x60, 0x64) : (part_lit(c) ? C_ACCENT : mix(C_ACCENT_D, C_ACCENT, 50)), off ? RGB(0x40, 0x40, 0x44) : C_ACCENT_D, 0.8);
}

/* The card's NMI button: round, in the accent while held. */
static void art_card_button(HDC dc, const zx_control *c)
{
    double x, y, w, h;
    const int lit = part_lit(c);
    part_box(c, &x, &y, &w, &h);
    ellipse(dc, x + w / 2, y + h / 2, w / 2, h / 2, lit ? C_ACCENT_D : RGB(0x30, 0x30, 0x34), RGB(0x70, 0x70, 0x76), 1.0);
    ellipse(dc, x + w / 2, y + h / 2 - h * 0.03, w * 0.4, h * 0.4, lit ? C_ACCENT : RGB(0x58, 0x58, 0x5e),
            lit ? C_ACCENT : RGB(0x58, 0x58, 0x5e), 0);
}

/* The Competition Pro's glossy black base: a rounded square with a lit rim. */
static void art_joy_base(HDC dc, const zx_control *c)
{
    double x, y, w, h;
    const COLORREF base = rgb_of(ZX_SKIN_STICK_BASE_RGB), rim = rgb_of(ZX_SKIN_STICK_RIM_RGB);
    part_box(c, &x, &y, &w, &h);
    rrect(dc, x, y, w, h, w * 0.11, base, rim, 1.4);
    rrect(dc, x + w * 0.08, y + w * 0.012, w * 0.84, w * 0.012, w * 0.006, mix(rim, RGB(255, 255, 255), 20),
          mix(rim, RGB(255, 255, 255), 20), 0);
}

/* The raised top plate (drop edge), the dome, the chrome shaft and the red ball,
 * which leans toward the held direction. */
static void art_stick(HDC dc, const zx_control *c)
{
    const int port = c->port;
    double x, y, w, h;
    const double cx = g_disc[port].cx, cy = g_disc[port].cy, bw = g_disc[port].bw;
    double dx = (int)(g_shown[ZX_TARGET_JOY(port, ZX_JOY_RIGHT)] != 0) - (int)(g_shown[ZX_TARGET_JOY(port, ZX_JOY_LEFT)] != 0);
    double dy = (int)(g_shown[ZX_TARGET_JOY(port, ZX_JOY_DOWN)] != 0) - (int)(g_shown[ZX_TARGET_JOY(port, ZX_JOY_UP)] != 0);
    const double len = sqrt(dx * dx + dy * dy);
    const COLORREF ball = rgb_of(ZX_SKIN_STICK_BALL_RGB), shaft = rgb_of(ZX_SKIN_STICK_SHAFT_RGB);
    const double dome = ZX_STICK_DOME_R * bw, br = ZX_STICK_BALL_R * bw;
    double bx, by;
    if (len > 0) { dx /= len; dy /= len; }
    part_box(c, &x, &y, &w, &h);
    rrect(dc, x + w * 0.01, y + h * 0.015, w, h, w * 0.02, rgb_of(ZX_SKIN_STICK_EDGE_RGB), rgb_of(ZX_SKIN_STICK_EDGE_RGB), 0);
    rrect(dc, x, y, w, h, w * 0.02, rgb_of(ZX_SKIN_STICK_TOP_RGB), rgb_of(ZX_SKIN_STICK_RIM_RGB), 1.0);
    ellipse(dc, cx, cy, dome, dome, rgb_of(ZX_SKIN_STICK_DOME_RGB), mix(rgb_of(ZX_SKIN_STICK_DOME_RGB), RGB(255, 255, 255), 14), 0.8);
    bx = cx + dx * ZX_STICK_TRAVEL * bw;
    by = cy - ZX_STICK_BALL_DY * bw + dy * ZX_STICK_TRAVEL * bw;
    /* the chrome shaft, from the dome to the ball */
    {
        POINT pt[4];
        const double sw = br * 0.28;
        pt[0].x = AX(cx - sw); pt[0].y = AY(cy);
        pt[1].x = AX(cx + sw); pt[1].y = AY(cy);
        pt[2].x = AX(bx + sw); pt[2].y = AY(by);
        pt[3].x = AX(bx - sw); pt[3].y = AY(by);
        poly(dc, pt, 4, shaft, mix(shaft, RGB(0, 0, 0), 40), 0.6);
    }
    ellipse(dc, bx, by, br, br, len > 0 ? mix(ball, C_ACCENT, 25) : ball, mix(ball, RGB(0, 0, 0), 55), 1.0);
    ellipse(dc, bx - br * 0.35, by - br * 0.38, br * 0.32, br * 0.26, rgb_of(ZX_SKIN_STICK_HILITE_RGB),
            rgb_of(ZX_SKIN_STICK_HILITE_RGB), 0);
}

static void art_joy_dir(HDC dc, const zx_control *c)
{
    double x, y, w, h;
    const int lit = part_lit(c);
    int dir = 0;
    part_box(c, &x, &y, &w, &h);
    if (c->act_mask == (1u << ZX_JOY_DOWN)) dir = 1;
    else if (c->act_mask == (1u << ZX_JOY_LEFT)) dir = 2;
    else if (c->act_mask == (1u << ZX_JOY_RIGHT)) dir = 3;
    if (lit) rrect(dc, x, y, w, h, g_u * 0.14, C_ACCENT, C_ACCENT_D, 1.0);
    if (!(binding_mode() && c->target >= 0))
        tri(dc, x + w / 2, y + h / 2, w * 0.3, h * 0.2, dir, lit ? C_ON_ACC : RGB(0xc8, 0xcc, 0xd2));
}

/* A fire button: the black barrel, the red ring (0.78 of it), the cap (0.59),
 * the pressed cap darker; the accent while it is the one Map has armed. */
static void art_fire(HDC dc, const zx_control *c)
{
    double x, y, w, h, cx, cy;
    const int armed = g_map_state >= 0 && c->target == g_map_state;
    const int held = g_map_state == -2 && c->target >= 0 && g_shown[c->target];
    part_box(c, &x, &y, &w, &h);
    cx = x + w / 2;
    cy = y + h / 2;
    ellipse(dc, cx, cy, w / 2, h / 2, rgb_of(ZX_SKIN_FIRE_BARREL_RGB), mix(rgb_of(ZX_SKIN_FIRE_BARREL_RGB), RGB(255, 255, 255), 18), 0.8);
    ellipse(dc, cx, cy, w * 0.39, h * 0.39, armed ? C_ACCENT_D : rgb_of(ZX_SKIN_FIRE_RING_RGB), rgb_of(ZX_SKIN_FIRE_RING_RGB), 0);
    ellipse(dc, cx, cy, w * 0.295, h * 0.295, armed ? C_ACCENT : (held ? rgb_of(ZX_SKIN_FIRE_DOWN_RGB) : rgb_of(ZX_SKIN_FIRE_CAP_RGB)),
            mix(rgb_of(ZX_SKIN_FIRE_RING_RGB), RGB(0, 0, 0), 30), 0.6);
}

/* The case, the buttons and the joysticks, supersampled. */
static void art_all(HDC dc)
{
    int i;
    for (i = 0; i < g_nlayout; i++) {
        const zx_control *c = &g_layout[i];
        const int down = g_mouse_part == i;
        switch (c->kind) {
        case ZX_CTL_CASE: art_case(dc, c); break;
        case ZX_CTL_RAINBOW: art_rainbow(dc, c); break;
        case ZX_CTL_GRILLE: art_grille(dc, c); break;
        case ZX_CTL_TAPE: art_tape(dc, c); break;
        case ZX_CTL_DRIVE: art_drive(dc, c); break;
        case ZX_CTL_BUTTON: art_button(dc, c, down); break;
        case ZX_CTL_MODE_SWITCH: art_mode_switch(dc, c); break;
        case ZX_CTL_CARD_BUTTON: art_card_button(dc, c); break;
        case ZX_CTL_JOY_BASE: art_joy_base(dc, c); break;
        case ZX_CTL_STICK: art_stick(dc, c); break;
        case ZX_CTL_JOY_DIR: art_joy_dir(dc, c); break;
        case ZX_CTL_JOY_FIRE: art_fire(dc, c); break;
        default: break;
        }
    }
}

/* The labels over the art, at the window's own size. */
static void text_parts(HDC dc)
{
    int i;
    uint32_t body, edge, lettering;
    char legend[96];
    case_colours(&body, &edge, &lettering);
    SetBkMode(dc, TRANSPARENT);
    for (i = 0; i < g_nlayout; i++) {
        const zx_control *c = &g_layout[i];
        RECT r;
        part_rect(c, &r);
        switch (c->kind) {
        case ZX_CTL_BADGE:
            SelectObject(dc, g_badge);
            SetTextColor(dc, rgb_of(lettering));
            text_line(dc, c->label, &r, DT_LEFT);
            break;
        case ZX_CTL_CAPTION:
            SelectObject(dc, g_bold);
            SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
            text_line(dc, c->label, &r, DT_LEFT);
            break;
        case ZX_CTL_SOCKET:
            SelectObject(dc, g_legend);
            SetTextColor(dc, GetSysColor(COLOR_GRAYTEXT));
            text_line(dc, c->label, &r, DT_LEFT);
            break;
        case ZX_CTL_BUTTON:
        case ZX_CTL_CARD_BUTTON:
            if (binding_mode() && c->target >= 0) {
                zx_controllers_binding_label(c->target, legend, sizeof legend);
                SelectObject(dc, g_tiny);
                SetTextColor(dc, part_lit(c) ? C_ON_ACC : rgb_of(lettering));
                text_block(dc, legend, &r);
            } else if (c->kind == ZX_CTL_CARD_BUTTON) {
                /* the label sits under the round button: it is small */
                RECT t = r;
                SelectObject(dc, g_small);
                SetTextColor(dc, part_lit(c) ? C_ON_ACC : RGB(0xe0, 0xe0, 0xe4));
                text_line(dc, c->label, &t, DT_CENTER);
            } else {
                SelectObject(dc, g_small);
                SetTextColor(dc, part_lit(c) ? C_ON_ACC : rgb_of(lettering));
                text_line(dc, c->label, &r, DT_CENTER);
            }
            break;
        case ZX_CTL_MODE_SWITCH:
            if (binding_mode() && c->target >= 0) {
                zx_controllers_binding_label(c->target, legend, sizeof legend);
                SelectObject(dc, g_tiny);
                SetTextColor(dc, RGB(0xe8, 0xe8, 0xe8));
                text_block(dc, legend, &r);
            } else {
                const int mode = zxsession_card_mode(g_session);
                RECT a = r, b = r;
                a.right = (r.left + r.right) / 2;
                b.left = a.right;
                SelectObject(dc, g_small);
                SetTextColor(dc, mode == ZX_CARD_FUJINET ? C_ON_ACC : RGB(0xa0, 0xa0, 0xa6));
                text_line(dc, "FujiNet", &a, DT_CENTER);
                SetTextColor(dc, mode == ZX_CARD_SPECTRANET ? C_ON_ACC : RGB(0xa0, 0xa0, 0xa6));
                text_line(dc, "SpectraNet", &b, DT_CENTER);
            }
            break;
        case ZX_CTL_JOY_FIRE:
            if (binding_mode() && c->target >= 0) {
                zx_controllers_binding_label(c->target, legend, sizeof legend);
                SelectObject(dc, g_tiny);
                SetTextColor(dc, RGB(0xff, 0xff, 0xff));
                text_block(dc, legend, &r);
            }
            break;
        case ZX_CTL_JOY_DIR:
            if (binding_mode() && c->target >= 0) {
                zx_controllers_binding_label(c->target, legend, sizeof legend);
                SelectObject(dc, g_tiny);
                SetTextColor(dc, part_lit(c) ? C_ON_ACC : RGB(0xe8, 0xe8, 0xe8));
                text_block(dc, legend, &r);
            }
            break;
        default:
            break;
        }
    }
}

/* ---- the strip: gamepads, Map ------------------------------------------------------- */

static void draw_face(HDC dc, const RECT *rc, int pushed, int accent, int enabled)
{
    RECT r = *rc;
    if (accent) {
        FillRect(dc, &r, g_accent_brush);
        FrameRect(dc, &r, (HBRUSH)GetStockObject(GRAY_BRUSH));
        SetTextColor(dc, C_ON_ACC);
    } else {
        DrawFrameControl(dc, &r, DFC_BUTTON, DFCS_BUTTONPUSH | (pushed ? DFCS_PUSHED : 0) | (enabled ? 0 : DFCS_INACTIVE));
        SetTextColor(dc, GetSysColor(enabled ? COLOR_BTNTEXT : COLOR_GRAYTEXT));
    }
}

/* In Map mode a target shows what drives it: the key, then the pad button. */
static void zx_controllers_binding_label(int target, char *out, int outsz)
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
    case SB_ACT_STOP: return "Debugger Stop";
    case SB_ACT_TAPE: return "Tape Play/Stop";
    default: return "Help";
    }
}

static int strip_target(int b)
{
    return b == SB_ACT_STOP ? ZX_TARGET_SYSACT(ZX_SYSACT_DEBUG_STOP)
         : b == SB_ACT_TAPE ? ZX_TARGET_SYSACT(ZX_SYSACT_TAPE_PLAY) : -1;
}
static void segment_rect(int row, int seg, RECT *rc)
{
    const RECT *r = &g_gp_row_rc[row];
    const int x = r->right - (3 - seg) * (S(SEG_W) + S(4)) + S(4);
    SetRect(rc, x, r->top + 1, x + S(SEG_W), r->bottom - 1);
}

static void gp_name_rect(int row, RECT *rc)
{
    RECT seg0;
    segment_rect(row, 0, &seg0);
    *rc = g_gp_row_rc[row];
    rc->right = seg0.left - S(110);
}

/* One row per gamepad: its name, the player it drives now, and the Automatic /
 * Joystick 1 / Joystick 2 choice, the current one pushed in. */
static void paint_gamepads(HDC dc)
{
    static const char *const segs[3] = { "Automatic", "Joystick 1", "Joystick 2" };
    const int n = zxsession_gamepad_count(g_session);
    int i, s;

    SelectObject(dc, g_bold);
    SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
    text_line(dc, "Gamepads", &g_gp_head_rc, DT_LEFT);
    SelectObject(dc, g_font);
    SetTextColor(dc, GetSysColor(COLOR_GRAYTEXT));
    if (n == 0) {
        text_line(dc, "No gamepads connected", &g_gp_row_rc[0], DT_LEFT);
        return;
    }
    if (n > PAD_ROWS) {
        char more[48];
        snprintf(more, sizeof more, "%d more not shown", n - PAD_ROWS);
        text_line(dc, more, &g_gp_head_rc, DT_RIGHT);
    }
    for (i = 0; i < n && i < PAD_ROWS; i++) {
        const int assign = zxsession_gamepad_assignment(g_session, i);
        const int eff = zxsession_gamepad_effective_port(g_session, i);
        const int on = assign < 0 || assign >= 2 ? 0 : assign + 1;
        char name[128], line[32];
        RECT name_rc, eff_rc, seg0;

        gp_name_rect(i, &name_rc);
        segment_rect(i, 0, &seg0);
        zxsession_gamepad_name(g_session, i, name, sizeof name);
        SelectObject(dc, g_font);
        SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
        text_line(dc, name, &name_rc, DT_LEFT | DT_END_ELLIPSIS);
        if (eff >= 0) snprintf(line, sizeof line, "drives joystick %d", eff + 1);
        else snprintf(line, sizeof line, "drives nothing");
        SetRect(&eff_rc, name_rc.right + S(8), name_rc.top, seg0.left - S(8), name_rc.bottom);
        SetTextColor(dc, GetSysColor(COLOR_GRAYTEXT));
        text_line(dc, line, &eff_rc, DT_RIGHT);
        for (s = 0; s < 3; s++) {
            RECT r;
            segment_rect(i, s, &r);
            draw_face(dc, &r, s == on, 0, 1);
            text_line(dc, segs[s], &r, DT_CENTER);
        }
    }
}

static void paint_strip(HDC dc)
{
    int b;
    SelectObject(dc, g_font);
    for (b = 0; b < SB_COUNT; b++) {
        const int armed = (b == SB_MAP && g_map_state != -2) || (b == SB_SHOW && g_show_bindings) ||
                          (g_map_state >= 0 && strip_target(b) == g_map_state);
        const int enabled = b != SB_CLEAR || g_map_state >= 0;
        draw_face(dc, &g_btn_rc[b], b == g_mouse_action, armed, enabled);
        if (armed) SetTextColor(dc, C_ON_ACC);
        else SetTextColor(dc, GetSysColor(enabled ? COLOR_BTNTEXT : COLOR_GRAYTEXT));
        text_line(dc, strip_label(b), &g_btn_rc[b], DT_CENTER);
    }
    SetTextColor(dc, GetSysColor(COLOR_GRAYTEXT));
    text_line(dc, g_hint, &g_hint_rc, DT_LEFT | DT_END_ELLIPSIS);
}

/* The whole window: the keyboard's art supersampled, its text, the strip. Only
 * what the update region needs is drawn. */
static void paint_rect(HDC dc, const RECT *inv)
{
    RECT art;
    const int k = 2;
    HDC mem;
    HBITMAP bmp;
    void *bits = NULL;
    BITMAPINFO bmi;
    HGDIOBJ old;

    FillRect(dc, inv, GetSysColorBrush(COLOR_BTNFACE));
    SetBkMode(dc, TRANSPARENT);

    /* the art: the intersection with the keyboard area, at 2x */
    IntersectRect(&art, inv, &g_case_rc);
    if (!IsRectEmpty(&art)) {
        const int w = art.right - art.left, h = art.bottom - art.top;
        memset(&bmi, 0, sizeof bmi);
        bmi.bmiHeader.biSize = sizeof bmi.bmiHeader;
        bmi.bmiHeader.biWidth = w * k;
        bmi.bmiHeader.biHeight = -h * k;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        mem = CreateCompatibleDC(dc);
        bmp = CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
        if (bmp) {
            COLORREF face = GetSysColor(COLOR_BTNFACE);
            HBRUSH fb = CreateSolidBrush(face);
            RECT all = { 0, 0, w * k, h * k };
            old = SelectObject(mem, bmp);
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
    paint_gamepads(dc);
    paint_strip(dc);
}

/* ---- pressing ----------------------------------------------------------------- */

static void invalidate_part(int i)
{
    RECT r;
    if (!g_panel || i < 0 || i >= g_nlayout) return;
    part_rect(&g_layout[i], &r);
    InflateRect(&r, S(4), S(4));
    InvalidateRect(g_panel, &r, FALSE);
}

static void invalidate_stick(int port)
{
    RECT r;
    if (!g_panel || port < 0 || port >= ZX_PLAYERS) return;
    SetRect(&r, (int)(g_disc[port].cx - g_disc[port].r) - S(2), (int)(g_disc[port].cy - g_disc[port].r) - S(2),
            (int)(g_disc[port].cx + g_disc[port].r) + S(2), (int)(g_disc[port].cy + g_disc[port].r) + S(2));
    InvalidateRect(g_panel, &r, FALSE);
}

static void set_stick(int port, unsigned mask)
{
    if (port < 0 || port >= ZX_PLAYERS || g_stick_mask[port] == mask) return;
    g_stick_mask[port] = mask;
    zxsession_pointer_joy(g_session, port, mask);
}

/* Lets go of what the pointer holds in this window (only that: the main window
 * releases its own keys). A session action fires on release inside its
 * button, like any button. */
static void mouse_release(int fire_action)
{
    const int part = g_mouse_part, act = g_mouse_action, port = g_mouse_port;
    g_mouse_part = -1;
    g_mouse_port = -1;
    g_mouse_action = -1;
    set_stick(0, 0);
    set_stick(1, 0);
    if (part >= 0 && part < g_nlayout) {
        const zx_control *c = &g_layout[part];
        if (c->kind == ZX_CTL_CARD_BUTTON) zxsession_card_button(g_session, 0);
        else if (c->kind == ZX_CTL_JOY_DIR || c->kind == ZX_CTL_JOY_FIRE) zxsession_pointer_press(g_session, c->target, 0);
        else if (fire_action && c->target >= ZX_TARGET_SYSACT(0)) {
            /* RESET, POWER and the switch act when let go inside them */
            const int sa = c->target - ZX_TARGET_SYSACT(0);
            if (!(sa == ZX_SYSACT_CARD_MODE && card_off())) zxsession_sysaction_post(g_session, sa);
        }
        invalidate_part(part);
        if (c->kind == ZX_CTL_MODE_SWITCH || c->kind == ZX_CTL_CARD_BUTTON) InvalidateRect(g_panel, &g_case_rc, FALSE);
    }
    if (act >= 0) {
        if (fire_action) zxsession_sysaction_post(g_session, act == SB_ACT_TAPE ? ZX_SYSACT_TAPE_PLAY
                                                                                  : ZX_SYSACT_DEBUG_STOP);
        if (g_panel) InvalidateRect(g_panel, &g_btn_rc[act], FALSE);
    }
    if (port >= 0) invalidate_stick(port);
}

static void set_hint(const char *text)
{
    snprintf(g_hint, sizeof g_hint, "%s", text);
    if (g_panel) InvalidateRect(g_panel, &g_hint_rc, FALSE);
}

#define IDLE_HINT "Press the arrows and buttons; drag a joystick plate to tilt it. Map rebinds."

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
        set_hint("Click a control to remap. Esc finishes.");
    } else {
        char msg[200];
        mouse_release(0);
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

/* After a rebind: what it is now, and whom it was taken from. */
static void bound_hint(const char *what, const char *stolen)
{
    char msg[260];
    if (stolen[0]) snprintf(msg, sizeof msg, "Bound %s (it was %s's)", what, stolen);
    else snprintf(msg, sizeof msg, "Bound %s", what);
    set_hint(msg);
}

/* ---- layout --------------------------------------------------------------------- */

static int machine_now(void)
{
    const int m = zxsession_machine(g_session);
    return m >= 0 && m < ZX_MACHINE_COUNT ? m : ZX_MACHINE_48K;
}

/* The case strip and joysticks, the interface combos, the gamepad rows, the
 * Map row: the window is this size always. */
static void layout_static(void)
{
    const int left = S(MARGIN);
    int y = S(MARGIN), i, x, content_w, port;
    static const int bw[SB_COUNT] = { 54, 54, 76, 120, 104, 112, HELP_W };

    g_layout = zxsession_controls_layout(g_session, machine_now(), &g_nlayout, &g_lw, &g_lh);
    g_u = (double)U96 * g_dpi / 96.0;
    content_w = (int)ceil((double)g_lw * g_u);
    g_total_w = 2 * left + content_w;

    g_ox = left;
    g_oy = y;
    SetRect(&g_case_rc, left, y, left + content_w, (int)ceil(y + (double)g_lh * g_u));
    InflateRect(&g_case_rc, S(2), S(2));
    y = (int)ceil(y + (double)g_lh * g_u) + S(2);

    for (i = 0; i < g_nlayout; i++) {
        const zx_control *c = &g_layout[i];
        if (c->kind == ZX_CTL_STICK && c->port >= 0 && c->port < ZX_PLAYERS) {
            g_disc[c->port].cx = g_ox + ((double)c->x + c->w / 2) * g_u;
            g_disc[c->port].cy = g_oy + ((double)c->y + c->h / 2) * g_u;
            g_disc[c->port].r = (double)c->w / 2 * g_u;
        }
        if (c->kind == ZX_CTL_JOY_BASE && c->port >= 0 && c->port < ZX_PLAYERS) g_disc[c->port].bw = (double)c->w * g_u;
        if (c->kind == ZX_CTL_JOY_BASE && c->port >= 0 && c->port < ZX_PLAYERS && g_joy_combo[c->port])
            MoveWindow(g_joy_combo[c->port], (int)(g_ox + (double)c->x * g_u), y, S(COMBO_W), S(220), TRUE);
    }
    for (port = 0; port < ZX_PLAYERS; port++)
        if (g_joy_combo[port]) SendMessageA(g_joy_combo[port], CB_SETITEMHEIGHT, (WPARAM)-1, S(COMBO_H) - S(6));
    y += S(COMBO_H) + S(8);

    SetRect(&g_gp_head_rc, left, y, left + content_w, y + S(HEAD_H));
    y += S(HEAD_H);
    for (i = 0; i < PAD_ROWS; i++) {
        SetRect(&g_gp_row_rc[i], left, y, left + content_w, y + S(ROW_H));
        y += S(ROW_H) + S(2);
    }
    SetRect(&g_gp_rc, left, g_gp_head_rc.top, left + content_w, y);
    y += S(8);

    x = left;
    for (i = 0; i < SB_COUNT; i++) {
        if (i == SB_HELP) x = left + content_w - S(HELP_W);
        SetRect(&g_btn_rc[i], x, y, x + S(bw[i]), y + S(BTN_H));
        x += S(bw[i]) + S(6);
        if (i == SB_SHOW) x += S(8);
    }
    y += S(BTN_H) + S(6);
    SetRect(&g_hint_rc, left, y, left + content_w, y + S(20));
    g_total_h = y + S(20) + S(MARGIN);
}

/* The joystick interface combos follow the session's port types. */
static void sync_joy_combos(void)
{
    int port;
    for (port = 0; port < ZX_PLAYERS; port++) {
        const int t = zxsession_joy_type(g_session, port);
        if (g_joy_combo[port] && (int)SendMessageA(g_joy_combo[port], CB_GETCURSEL, 0, 0) != t)
            SendMessageA(g_joy_combo[port], CB_SETCURSEL, (WPARAM)t, 0);
    }
}

static void rebuild(void)
{
    int port;
    mouse_release(0);
    if (g_panel && GetCapture() == g_panel) ReleaseCapture();
    g_built_machine = machine_now();
    for (port = 0; port < ZX_PLAYERS; port++) g_built_types[port] = zxsession_joy_type(g_session, port);
    g_built_mode = zxsession_card_mode(g_session);
    make_fonts();
    sync_joy_combos();
    for (port = 0; port < ZX_PLAYERS; port++)
        if (g_joy_combo[port]) SendMessageW(g_joy_combo[port], WM_SETFONT, (WPARAM)g_font, TRUE);
    layout_static();
    memset(g_shown, 0, sizeof g_shown);
    if (g_panel) {
        InvalidateRect(g_panel, NULL, FALSE);
        refresh_held();
    }
}

static int stale(void)
{
    int port;
    if (g_built_machine != machine_now()) return 1;
    for (port = 0; port < ZX_PLAYERS; port++)
        if (g_built_types[port] != zxsession_joy_type(g_session, port)) return 1;
    return 0;
}

/* ---- polling -------------------------------------------------------------------------- */

/* What the machine sees held, lit. */
static void refresh_held(void)
{
    int i;
    if (!g_panel || g_map_state != -2) return;
    for (i = 0; i < g_nlayout; i++) {
        const zx_control *c = &g_layout[i];
        unsigned char now;
        if (c->target < 0) continue;
        now = zxsession_target_held(g_session, c->target) != 0;
        if (now != g_shown[c->target]) {
            g_shown[c->target] = now;
            invalidate_part(i);
            if (c->port >= 0 && c->kind != ZX_CTL_STICK) invalidate_stick(c->port);
        }
    }
}

/* Hot-plugged pads, auto-assignment changes, and the machine changed in
 * Preferences. */
static void refresh_pads(void)
{
    pads_state now;
    int i;
    memset(&now, 0, sizeof now);
    now.generation = zxsession_gamepad_generation(g_session);
    now.count = zxsession_gamepad_count(g_session);
    for (i = 0; i < PAD_ROWS && i < now.count; i++) {
        now.assign[i] = zxsession_gamepad_assignment(g_session, i);
        now.effective[i] = zxsession_gamepad_effective_port(g_session, i);
    }
    if (memcmp(&now, &g_pads_shown, sizeof now) != 0) {
        g_pads_shown = now;
        InvalidateRect(g_panel, &g_gp_rc, FALSE);
    }
    if (stale())
        rebuild();
    else if (g_built_mode != zxsession_card_mode(g_session)) {
        g_built_mode = zxsession_card_mode(g_session);
        InvalidateRect(g_panel, &g_case_rc, FALSE);
    }
}

/* ---- keys ------------------------------------------------------------------------------ */

static void hide_panel(void)
{
    set_map_state(-2);
    mouse_release(0);
    if (GetCapture() == g_panel) ReleaseCapture();
    g_swallow_vk = 0;
    ShowWindow(g_panel, SW_HIDE);
}

/* A key while Map is armed: 1 if Map took it. Waiting for a target, a key is
 * not typing; waiting for a binding, the key is the binding (not F9, F11 or
 * F12, which are the app's). */
int zx_controllers_map_key(UINT msg, WPARAM vk, LPARAM lp)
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
        if (!ks) return 1;              /* nothing to call it: keep waiting */
        stolen[0] = '\0';
        zxsession_binding_set_key(g_session, target, ks, stolen, sizeof stolen);
        zxsession_keysym_name(ks, name, sizeof name);
        g_swallow_vk = vk;
        set_map_state(-1);              /* stay armed: remapping several in a row is normal */
        bound_hint(name, stolen);
    }
    return 1;
}

/* A key with the window focused: 1 if taken. */
static int panel_key(UINT msg, WPARAM vk, LPARAM lp)
{
    const int down = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN;
    uint32_t ks;
    int sa;

    if (zx_controllers_map_key(msg, vk, lp)) return 1;
    if (vk == VK_F9) {
        if (down && !(lp & (1 << 30))) hide_panel();
        return 1;
    }
    if (vk == VK_F10) {
        /* the main window's: the Keyboard window (a system key, so the menu bar stays out) */
        if (g_parent && down) SendMessageA(g_parent, WM_KEYDOWN, vk, lp);
        return 1;
    }
    if (zx_app_key(vk)) {
        /* the main window's shortcuts, as if it had the focus (F1 is this window's own Help) */
        if (vk == VK_F1) return 0;
        if (g_parent && down) SendMessageA(g_parent, msg, vk, lp);
        return 1;
    }
    ks = zx_keysym_from_msg(vk, lp);
    if (down && msg == WM_KEYDOWN && ks && (sa = zxsession_key_sysaction(g_session, ks)) >= 0) {
        /* the main window runs these */
        if (!(lp & (1 << 30))) zxsession_sysaction_post(g_session, sa);
        return 1;
    }
    return zx_forward_key(g_session, msg, vk, lp);
}

/* Exactly the laid-out client size, whatever the frame is at this DPI. */
static void fit_client(void)
{
    RECT wr, cr;
    GetWindowRect(g_panel, &wr);
    GetClientRect(g_panel, &cr);
    if (cr.right == g_total_w && cr.bottom == g_total_h) return;
    SetWindowPos(g_panel, NULL, 0, 0, (wr.right - wr.left) - cr.right + g_total_w,
                 (wr.bottom - wr.top) - cr.bottom + g_total_h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

/* The window's outer size for the laid-out client. */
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

static void rescale(int dpi)
{
    g_dpi = dpi;
    rebuild();
}

/* ---- the mouse ------------------------------------------------------------------------ */

/* The layout part under a client point, or -1. */
static int part_at(POINT p)
{
    if (!g_layout) return -1;
    return zxsession_controls_hit(g_session, machine_now(), (float)((p.x - g_ox) / g_u), (float)((p.y - g_oy) / g_u));
}

/* A stick drag: where the pointer is from the base's centre decides which of
 * the eight directions is held, none near the middle. */
static void stick_follow(int port, POINT p)
{
    const double dx = p.x - g_disc[port].cx, dy = p.y - g_disc[port].cy, r = g_disc[port].r;
    set_stick(port, zxsession_stick_from_vector((float)dx, (float)dy, (float)r));
    invalidate_stick(port);
}

static void mouse_down(HWND hwnd, POINT p, int button)
{
    int i, row, seg, b;
    SetFocus(hwnd);

    for (b = 0; b < SB_COUNT; b++) {
        if (!PtInRect(&g_btn_rc[b], p)) continue;
        if (button != 1) return;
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
            zxsession_set_int(g_session, "controllers_show_bindings", g_show_bindings);
            InvalidateRect(hwnd, NULL, FALSE);
            return;
        case SB_HELP: zx_help_show(hwnd, "controllers"); return;
        default:
            if (g_map_state != -2) {                 /* armed: picks the action */
                set_map_state(strip_target(b));
            } else {
                mouse_release(0);
                g_mouse_action = b;
                SetCapture(hwnd);
                InvalidateRect(hwnd, &g_btn_rc[b], FALSE);
            }
            return;
        }
    }
    for (row = 0; row < PAD_ROWS && row < zxsession_gamepad_count(g_session); row++)
        for (seg = 0; seg < 3; seg++) {
            RECT r;
            segment_rect(row, seg, &r);
            if (PtInRect(&r, p) && button == 1) {
                /* 0 = automatic (connection order), 1-2 = that joystick */
                zxsession_gamepad_assign(g_session, row, seg - 1);
                refresh_pads();
                InvalidateRect(hwnd, &g_gp_rc, FALSE);
                return;
            }
        }

    i = part_at(p);
    if (i < 0 || button != 1) return;
    {
        const zx_control *c = &g_layout[i];
        if (g_map_state != -2) {
            /* armed: picks (or changes) the target */
            if (c->target >= 0 && c->kind != ZX_CTL_STICK) set_map_state(c->target);
            return;
        }
        mouse_release(0);
        switch (c->kind) {
        case ZX_CTL_STICK:
            g_mouse_port = c->port;
            stick_follow(c->port, p);
            break;
        case ZX_CTL_JOY_DIR:
        case ZX_CTL_JOY_FIRE:
            if (c->target < 0) return;
            g_mouse_part = i;
            zxsession_pointer_press(g_session, c->target, 1);
            break;
        case ZX_CTL_CARD_BUTTON:
            if (card_off()) return;
            g_mouse_part = i;
            zxsession_card_button(g_session, 1);
            break;
        case ZX_CTL_BUTTON:
        case ZX_CTL_MODE_SWITCH:
            g_mouse_part = i;           /* acts on release, inside it */
            break;
        default:
            return;
        }
        invalidate_part(i);
        SetCapture(hwnd);
        refresh_held();
    }
}

static void mouse_move(HWND hwnd, POINT p)
{
    if (g_mouse_port >= 0) {
        stick_follow(g_mouse_port, p);
        return;
    }
    if (g_mouse_part >= 0) {
        /* dragged off what it holds: let go, as a button does */
        if (g_mouse_part >= g_nlayout || part_at(p) != g_mouse_part) {
            mouse_release(0);
            if (GetCapture() == hwnd) ReleaseCapture();
            refresh_held();
        }
        return;
    }
    if (g_mouse_action >= 0 && !PtInRect(&g_btn_rc[g_mouse_action], p)) {
        mouse_release(0);
        if (GetCapture() == hwnd) ReleaseCapture();
    }
}

static void mouse_up(HWND hwnd)
{
    if (g_mouse_part >= 0 || g_mouse_port >= 0 || g_mouse_action >= 0) {
        POINT p;
        GetCursorPos(&p);
        ScreenToClient(hwnd, &p);
        /* a RESET / POWER / switch press fires only when let go inside it; the
         * move handler already let go of one dragged off */
        mouse_release(g_mouse_part < 0 || part_at(p) == g_mouse_part || g_mouse_action >= 0);
        refresh_held();
    }
    if (GetCapture() == hwnd) ReleaseCapture();
}

/* ---- the window ----------------------------------------------------------------------- */

static LRESULT CALLBACK panel_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        /* Off-screen first: the held highlights repaint at 25 Hz. */
        RECT inv = ps.rcPaint;
        HDC mem;
        HBITMAP bmp;
        HGDIOBJ oldbmp, oldfont;
        const int w = inv.right - inv.left, h = inv.bottom - inv.top;
        if (w <= 0 || h <= 0) { EndPaint(hwnd, &ps); return 0; }
        mem = CreateCompatibleDC(dc);
        bmp = CreateCompatibleBitmap(dc, w, h);
        oldbmp = SelectObject(mem, bmp);
        oldfont = SelectObject(mem, g_font);
        SetViewportOrgEx(mem, -inv.left, -inv.top, NULL);
        paint_rect(mem, &inv);
        SetViewportOrgEx(mem, 0, 0, NULL);
        BitBlt(dc, inv.left, inv.top, w, h, mem, 0, 0, SRCCOPY);
        SelectObject(mem, oldfont);
        SelectObject(mem, oldbmp);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;

    case WM_COMMAND:
        if (LOWORD(wp) >= IDC_JOY_COMBO && LOWORD(wp) < IDC_JOY_COMBO + ZX_PLAYERS && HIWORD(wp) == CBN_SELCHANGE) {
            const int port = LOWORD(wp) - IDC_JOY_COMBO;
            const int t = (int)SendMessageA(g_joy_combo[port], CB_GETCURSEL, 0, 0);
            if (t >= 0) zxsession_set_joy_type(g_session, port, t);
            rebuild();
            SetFocus(hwnd);
        }
        return 0;

    case WM_LBUTTONDOWN: {
        POINT p;
        p.x = GET_X_LPARAM(lp);
        p.y = GET_Y_LPARAM(lp);
        mouse_down(hwnd, p, 1);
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
        /* released wherever the mouse ended up: capture means this arrives
         * even if the pointer left the part */
        mouse_up(hwnd);
        return 0;
    case WM_CAPTURECHANGED:
        /* lost the mouse some other way (Alt+Tab mid-press): let go */
        if ((HWND)lp != hwnd) {
            mouse_release(0);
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
                set_map_state(-1);   /* stay armed: remapping several in a row is normal */
                bound_hint(zx_pad_button_name(button), stolen);
            }
        } else if (wp == IDT_HELD) {
            refresh_held();
        } else if (wp == IDT_PADS) {
            refresh_pads();
        }
        return 0;

    /* WM_SYSKEY* too: a bound Alt is the console's */
    case WM_KEYDOWN: case WM_SYSKEYDOWN: case WM_KEYUP: case WM_SYSKEYUP:
        if (panel_key(msg, wp, lp)) return 0;
        break;
    case WM_SYSCHAR:
        /* Alt+letter: the main window's menu mnemonics, as when it has the focus */
        if (wp != ' ' && g_parent) { SendMessageA(g_parent, msg, wp, lp); return 0; }
        break;

    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE) {
            const HWND other = (HWND)lp;
            mouse_release(0);
            if (GetCapture() == hwnd) ReleaseCapture();
            g_swallow_vk = 0;       /* its release goes elsewhere */
            /* Leaving the app: nothing typed here stays held (within it, the
             * window that gets the key-up lets go). */
            if (!other || GetWindowThreadProcessId(other, NULL) != GetCurrentThreadId())
                zxsession_release_all(g_session);
            refresh_held();
        }
        break;                      /* DefWindowProc gives the window the focus */
    case WM_SHOWWINDOW:
        if (wp) {
            refresh_held();
            SetTimer(hwnd, IDT_HELD, 40, NULL);
            SetTimer(hwnd, IDT_PADS, 250, NULL);
        } else {
            KillTimer(hwnd, IDT_HELD);
            KillTimer(hwnd, IDT_PADS);
        }
        break;
    case WM_GETMINMAXINFO:
        /* Fixed: the size limits say so too, so neither maximizing nor a
         * compositor (Wine passes them on) makes it any other size. */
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
        rescale(HIWORD(wp));
        SetWindowPos(hwnd, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        fit_client();
        return 0;
    }
    case WM_CLOSE:
        /* Hide, do not destroy: a remap and the position survive closing it. */
        hide_panel();
        return 0;
    case WM_DESTROY:
        /* with the main window: the next toggle starts afresh */
        mouse_release(0);
        set_map_state(-2);
        g_panel = NULL;
        g_joy_combo[0] = g_joy_combo[1] = NULL;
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

    {   /* "controllers_show_bindings"; the older spellings are read when it is absent */
        int saved = zxsession_get_int(g_session, "controllers_show_bindings", -1);
        if (saved < 0) saved = zxsession_get_int(g_session, "controllers_bindings", -1);
        if (saved < 0) saved = zxsession_get_int(g_session, "controllers_key_names", -1);
        if (saved < 0) saved = zxsession_get_int(g_session, "show_bindings", -1);
        g_show_bindings = saved > 0;
    }

    if (!registered) {
        WNDCLASSEXA wc;
        memset(&wc, 0, sizeof wc);
        wc.cbSize = sizeof wc;
        wc.lpfnWndProc = panel_proc;    /* no CS_DBLCLKS: fast clicks stay press/release pairs */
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

    SetRect(&want, 0, 0, g_total_w, g_total_h);
    /* A tool window with a caption and no thick frame or maximize box: it is
     * exactly the size of its contents, and stays off the taskbar. */
    AdjustWindowRectEx(&want, PANEL_STYLE, FALSE, PANEL_EXSTYLE);
    g_panel = CreateWindowExA(PANEL_EXSTYLE, PANEL_CLASS, "Controllers", PANEL_STYLE,
                              CW_USEDEFAULT, CW_USEDEFAULT, want.right - want.left, want.bottom - want.top,
                              g_parent, NULL, inst, NULL);
    if (!g_panel) return 0;
    for (int port = 0; port < ZX_PLAYERS; port++) {
        g_joy_combo[port] = CreateWindowExA(0, "COMBOBOX", "", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
                                            0, 0, 10, 10, g_panel, (HMENU)(INT_PTR)(IDC_JOY_COMBO + port), inst, NULL);
        for (int t = 0; t < ZX_JOYTYPE_COUNT; t++)
            SendMessageA(g_joy_combo[port], CB_ADDSTRING, 0, (LPARAM)zx_joytype_name(t));
    }
    zx_help_set_context(g_panel, "controllers", 1);
    rebuild();
    rescale(zx_window_dpi(g_panel));    /* placed on another monitor than the main window */
    fit_client();
    memset(&g_pads_shown, 0, sizeof g_pads_shown);
    memset(g_shown, 0, sizeof g_shown);
    set_map_state(-2);
    return 1;
}

static void show_panel(void)
{
    if (stale())
        rebuild();
    refresh_pads();
    ShowWindow(g_panel, SW_SHOW);
    SetForegroundWindow(g_panel);
}

void zx_controllers_window_toggle(HWND parent, zxsession *session)
{
    g_session = session;
    if (parent)
        g_parent = parent;
    if (!g_panel && !create_panel())
        return;
    if (IsWindowVisible(g_panel))
        hide_panel();
    else
        show_panel();
}

int zx_controllers_window_visible(void)
{
    return g_panel && IsWindowVisible(g_panel);
}

void zx_controllers_window_refresh(void)
{
    if (!g_panel)
        return;
    if (IsWindowVisible(g_panel)) {
        refresh_pads();             /* rebuilds if the machine or a port type changed */
        InvalidateRect(g_panel, NULL, FALSE);
    } else {
        g_built_machine = -1;       /* rebuilt when next shown */
    }
}

