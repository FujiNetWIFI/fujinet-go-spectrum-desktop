/*
 * The Controllers window -- the Spectrum as a player sees it: a strip of the
 * running model's own case (its badge, the rainbow flash, the +2's datacorder,
 * the +3's disk drive) with its Reset and Power buttons, the FujiNet card's NMI
 * button and FujiNet | SpectraNet switch, and the two Competition Pro
 * joysticks below it with the sockets they are in. Everything is drawn from
 * the session's layout (zxsession_controls_layout, in units of one key pitch)
 * and hit-tested with zxsession_controls_hit, so every frontend shows the same
 * machine; the layout is fetched again when the model or a port's interface
 * changes.
 *
 * Mouse: a press on an arrow or a fire button holds it (the raw press and
 * release, a GtkGestureDrag rather than a click). Reset, Power Cycle, the NMI
 * button (held while the mouse is) and the switch (a click toggles) are
 * system actions: they go through the main window. A drag from a stick's
 * centre tilts that stick (zxsession_stick_from_vector -> zxsession_pointer_joy).
 * Under each joystick a drop-down chooses its interface (zxsession_set_joy_type).
 * Losing the focus, hiding and the pointer leaving a held part let go of
 * whatever the mouse holds here.
 *
 * What the machine sees held -- keyboard, gamepads and this window together
 * (zxsession_target_held) -- is polled every frame and painted in the accent,
 * so the window doubles as a keyboard and gamepad tester.
 *
 * Keys typed with the window active go through the main window
 * (zxs_window_key), so the machine, F9 and the shortcuts behave the same
 * whichever window has the focus. The keys themselves live in the Keyboard
 * window (F10).
 *
 * FIXED SIZE, FLOATING: one drawing area of one size per model, the labels
 * ellipsize rather than grow, and the window is not resizable, so neither Map
 * mode nor a long gamepad name changes its size and tiling compositors float
 * it. It is hidden at startup (F9 or the menu shows it).
 *
 * SINGLETON, hidden rather than destroyed, so a remap survives closing it.
 * Its timer runs only while it is on screen.
 *
 * MAP MODE: the Map button arms a two-step rebind -- click a part to pick
 * the target, then press a keyboard key OR a gamepad button. While armed the
 * same gestures pick the target instead of pressing, every part shows the
 * key bound to it, and typed keys are not typed into the machine; once a
 * target is picked the other parts are greyed. Rebinding steals the key
 * from whatever held it. Escape cancels. Clear takes the picked target's key
 * and button away, Defaults puts every binding back.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "controllers_window.h"

#include "../help/help_window.h"
#include "../window.h"

#include <math.h>
#include <pango/pangocairo.h>
#include <string.h>

#define U 36.0                  /* pixels per layout unit (one key pitch) */
#define MARGIN 8                /* around the layout */
#define MAX_PARTS 96

/* ---- singleton state ------------------------------------------------------ */

static GtkWidget *g_window;
static GtkWindow *g_parent;     /* the ZxsWindow: typed keys go through it */
static zxsession *g_session;
static AdwWindowTitle *g_title;
static GtkWidget *g_console;    /* the drawing area */

static const zx_control *g_layout;     /* zxsession_controls_layout: static */
static int g_n_parts;
static float g_lw, g_lh;
static gboolean g_lit[MAX_PARTS];       /* what the machine sees held */
static int g_hover = -1;                /* the part under the pointer */
static int g_pressed = -1;              /* a part the mouse holds */
static int g_machine = -1;              /* what the layout is for */
static int g_joytype[ZX_PLAYERS] = { -1, -1 };
static GtkWidget *g_joy_drop[ZX_PLAYERS];
static GtkWidget *g_joy_box;

/* The stick the mouse is dragging. */
static struct {
    gboolean active;
    int port;
    double cx, cy, r;           /* the stick base, pixels */
} g_drag;

/* Map mode: -2 idle, -1 armed and waiting for a target, >= 0 waiting for a
 * key or pad button to bind to that target. */
static int g_map_state = -2;
static GtkWidget *g_map_button, *g_clear_button;
static GtkWidget *g_map_hint;
static GtkWidget *g_show_bindings;
#define MAX_PADS    8           /* pads listed (SDL opens few more) */
#define PAD_ROWS    3           /* pad rows the window reserves; more scroll */
#define PAD_ROW_H   36          /* one row's height, px */
#define PAD_GAP     4
static GtkWidget *g_pad_box;
static GtkWidget *g_pad_eff[MAX_PADS];  /* each pad's "drives joystick N" */
static int g_npad_rows;
static unsigned g_pad_generation = (unsigned)-1;
static guint g_capture_timer;
static guint g_swallow_code;    /* the key Map took: its repeats and release too */
static guint g_info_timer;

static void refresh_all(void);
static void sync_joy_drops(void);

/* "controllers_show_bindings" */
static gboolean show_bindings_saved(void)
{
    return zxsession_get_int(g_session, "controllers_show_bindings", 0) > 0;
}

/* ---- small helpers ---------------------------------------------------------- */

static void rgb(cairo_t *cr, guint32 c)
{
    cairo_set_source_rgb(cr, ((c >> 16) & 0xFF) / 255.0, ((c >> 8) & 0xFF) / 255.0,
                         (c & 0xFF) / 255.0);
}

static guint32 mix(guint32 a, guint32 b, double t)
{
    guint32 out = 0;
    int s;
    for (s = 16; s >= 0; s -= 8) {
        double ca = (a >> s) & 0xFF, cb = (b >> s) & 0xFF;
        out |= (guint32)(ca + (cb - ca) * t + 0.5) << s;
    }
    return out;
}

static void rrect(cairo_t *cr, double x, double y, double w, double h, double r)
{
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -G_PI / 2, 0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0, G_PI / 2);
    cairo_arc(cr, x + r, y + h - r, r, G_PI / 2, G_PI);
    cairo_arc(cr, x + r, y + r, r, G_PI, 3 * G_PI / 2);
    cairo_close_path(cr);
}

/* A host key's name as a small legend: the long ones shortened to fit. */
static void legend_name(guint32 keysym, char *dst, int dstsz)
{
    char name[32];
    zxsession_keysym_name(keysym, name, sizeof name);
    if (g_str_has_prefix(name, "Keypad "))
        g_snprintf(dst, dstsz, "KP %s", name + 7);
    else if (g_str_has_prefix(name, "Left "))
        g_snprintf(dst, dstsz, "L %s", name + 5);
    else if (g_str_has_prefix(name, "Right "))
        g_snprintf(dst, dstsz, "R %s", name + 6);
    else if (!strcmp(name, "Backspace"))
        g_snprintf(dst, dstsz, "BkSp");
    else if (!strcmp(name, "Escape"))
        g_snprintf(dst, dstsz, "Esc");
    else
        g_snprintf(dst, dstsz, "%s", name);
}

static gboolean showing_bindings(void)
{
    return g_map_state != -2 ||
           gtk_check_button_get_active(GTK_CHECK_BUTTON(g_show_bindings));
}

static int machine_now(void)
{
    int m = zxsession_get_int(g_session, "machine", ZX_MACHINE_48K);
    return m >= 0 && m < ZX_MACHINE_COUNT ? m : ZX_MACHINE_48K;
}

/* The layout for the running model and the ports' interfaces. */
static void load_layout(void)
{
    g_machine = machine_now();
    g_joytype[0] = zxsession_joy_type(g_session, 0);
    g_joytype[1] = zxsession_joy_type(g_session, 1);
    g_layout = zxsession_controls_layout(g_session, g_machine, &g_n_parts, &g_lw, &g_lh);
    if (g_n_parts > MAX_PARTS) g_n_parts = MAX_PARTS;
    memset(g_lit, 0, sizeof g_lit);
    g_hover = g_pressed = -1;
}

/* The binding legend for a target, or "" when none or not shown. */
static void bound_text(int target, char *dst, int dstsz)
{
    zx_binding b;
    dst[0] = '\0';
    if (target < 0 || !showing_bindings()) return;
    b = zxsession_binding_get(g_session, target);
    if (b.keysym)
        legend_name(b.keysym, dst, dstsz);
    else
        g_snprintf(dst, dstsz, "\xe2\x80\x94");
}

/* ---- geometry ---------------------------------------------------------------- */

static double px_x(double ux) { return MARGIN + ux * U; }
static double px_y(double uy) { return MARGIN + uy * U; }

static int console_width(void)
{
    return (int)(2 * MARGIN + g_lw * U + 0.5);
}

static int console_height(void)
{
    return (int)(2 * MARGIN + g_lh * U + 0.5);
}

/* The stick base (centre, radius in pixels) of a port, or FALSE. */
static gboolean stick_of(int port, double *cx, double *cy, double *r)
{
    int i;
    for (i = 0; i < g_n_parts; i++)
        if (g_layout[i].kind == ZX_CTL_STICK && g_layout[i].port == port) {
            *cx = px_x(g_layout[i].x + g_layout[i].w / 2);
            *cy = px_y(g_layout[i].y + g_layout[i].h / 2);
            *r = g_layout[i].w * U / 2;
            return TRUE;
        }
    return FALSE;
}

/* ---- drawing ------------------------------------------------------------------- */

#define COL_ACCENT ZXSESSION_ACCENT_RGB
#define COL_DARK_INK 0x1E1A14

typedef struct {
    gboolean held, selected, dim, hot;
} PartState;

static gboolean interactive(const zx_control *c)
{
    return c->target >= 0 || c->kind == ZX_CTL_STICK;
}

static PartState part_state(int i)
{
    const zx_control *c = &g_layout[i];
    PartState st;
    const gboolean armed = g_map_state != -2;
    st.held = g_lit[i] || g_pressed == i;
    st.selected = g_map_state >= 0 && c->target >= 0 && g_map_state == c->target;
    st.dim = armed && interactive(c) && (c->target < 0 || (g_map_state >= 0 && !st.selected));
    st.hot = g_hover == i && !st.held;
    return st;
}

static void rgba_rgb(cairo_pattern_t *g, double off, guint32 c)
{
    cairo_pattern_add_color_stop_rgb(g, off, ((c >> 16) & 0xFF) / 255.0,
                                     ((c >> 8) & 0xFF) / 255.0, (c & 0xFF) / 255.0);
}

/* Text in a box, in an absolute pixel size, with a letter gap if wanted. */
static void text_box(cairo_t *cr, GtkWidget *w, const char *text, double px, gboolean bold,
                     guint32 colour, double x, double y, double bw, double bh, double gap)
{
    PangoLayout *l = gtk_widget_create_pango_layout(w, text);
    PangoFontDescription *fd = pango_font_description_new();
    int tw, th;

    pango_font_description_set_family(fd, "Sans");
    pango_font_description_set_weight(fd, bold ? PANGO_WEIGHT_HEAVY : PANGO_WEIGHT_NORMAL);
    pango_font_description_set_absolute_size(fd, px * PANGO_SCALE);
    pango_layout_set_font_description(l, fd);
    if (gap > 0) {
        PangoAttrList *al = pango_attr_list_new();
        pango_attr_list_insert(al, pango_attr_letter_spacing_new((int)(gap * PANGO_SCALE)));
        pango_layout_set_attributes(l, al);
        pango_attr_list_unref(al);
    }
    pango_layout_set_width(l, (int)(bw * PANGO_SCALE));
    pango_layout_set_ellipsize(l, PANGO_ELLIPSIZE_END);
    pango_layout_set_alignment(l, PANGO_ALIGN_CENTER);
    pango_layout_get_pixel_size(l, &tw, &th);
    rgb(cr, colour);
    cairo_move_to(cr, x, y + (bh - th) / 2.0);
    pango_cairo_show_layout(cr, l);
    cairo_new_path(cr);
    pango_font_description_free(fd);
    g_object_unref(l);
}

/* The window's text colour, for captions on the window background. */
static guint32 window_ink(GtkWidget *w)
{
    GdkRGBA c;
    gtk_widget_get_color(w, &c);
    return ((guint32)(c.red * 255 + 0.5) << 16) | ((guint32)(c.green * 255 + 0.5) << 8) |
           (guint32)(c.blue * 255 + 0.5);
}

static void part_rect(const zx_control *c, double *x, double *y, double *w, double *h)
{
    *x = px_x(c->x); *y = px_y(c->y); *w = c->w * U; *h = c->h * U;
}

static void draw_case(cairo_t *cr, const zx_control *c)
{
    double x, y, w, h;
    guint32 body, edge, text;
    cairo_pattern_t *g;

    part_rect(c, &x, &y, &w, &h);
    zx_case_colours(machine_now(), &body, &edge, &text);
    g = cairo_pattern_create_linear(0, y, 0, y + h);
    rgba_rgb(g, 0, mix(body, 0xFFFFFF, 0.10));
    rgba_rgb(g, 1, body);
    rrect(cr, x, y, w, h, 12);
    cairo_set_source(cr, g);
    cairo_fill_preserve(cr);
    cairo_pattern_destroy(g);
    rgb(cr, edge);
    cairo_set_line_width(cr, 3);
    cairo_stroke(cr);
}

static void draw_badge(cairo_t *cr, GtkWidget *wd, const zx_control *c)
{
    double x, y, w, h;
    guint32 body, edge, text;
    part_rect(c, &x, &y, &w, &h);
    zx_case_colours(machine_now(), &body, &edge, &text);
    text_box(cr, wd, c->label ? c->label : "", fmin(h * 0.8, 22), TRUE, text, x, y, w, h, 1);
}

static void draw_rainbow(cairo_t *cr, const zx_control *c)
{
    static const guint32 cols[4] = { ZX_SKIN_RAINBOW_RED, ZX_SKIN_RAINBOW_YELLOW,
                                     ZX_SKIN_RAINBOW_GREEN, ZX_SKIN_RAINBOW_CYAN };
    double x, y, w, h, ws, lean;
    int i;

    part_rect(c, &x, &y, &w, &h);
    /* the 48K's big flash rises at 60 degrees, the logo block leans 15 */
    lean = h > 1.5 * U ? h * 0.577 : h * 0.27;
    ws = (w + lean) / 4;
    cairo_save(cr);
    cairo_rectangle(cr, x, y, w, h);
    cairo_clip(cr);
    for (i = 0; i < 4; i++) {
        const double b0 = x + i * ws - lean, b1 = x + (i + 1) * ws - lean;
        cairo_move_to(cr, b0 + lean, y);
        cairo_line_to(cr, b1 + lean, y);
        cairo_line_to(cr, b1, y + h);
        cairo_line_to(cr, b0, y + h);
        cairo_close_path(cr);
        rgb(cr, cols[i]);
        cairo_fill(cr);
    }
    cairo_restore(cr);
}

static void draw_grille(cairo_t *cr, const zx_control *c)
{
    double x, y, w, h, bx;
    guint32 body, edge, text;

    part_rect(c, &x, &y, &w, &h);
    zx_case_colours(machine_now(), &body, &edge, &text);
    for (bx = x + 2; bx + 3 <= x + w; bx += 7) {
        rrect(cr, bx, y, 3.5, h, 1.7);
        rgb(cr, mix(body, 0x000000, 0.65));
        cairo_fill(cr);
        rrect(cr, bx + 3.5, y, 1, h, 0.5);
        rgb(cr, mix(body, 0xFFFFFF, 0.18));
        cairo_fill(cr);
    }
}

static void draw_spool(cairo_t *cr, double cx, double cy, double r, double angle)
{
    int k;
    cairo_arc(cr, cx, cy, r, 0, 2 * G_PI);
    rgb(cr, 0xD8D8D0);
    cairo_fill(cr);
    cairo_arc(cr, cx, cy, r * 0.62, 0, 2 * G_PI);
    rgb(cr, 0x20201C);
    cairo_fill(cr);
    cairo_set_line_width(cr, 1.6);
    for (k = 0; k < 6; k++) {
        const double a = angle + k * G_PI / 3;
        cairo_move_to(cr, cx + cos(a) * r * 0.25, cy + sin(a) * r * 0.25);
        cairo_line_to(cr, cx + cos(a) * r * 0.62, cy + sin(a) * r * 0.62);
        rgb(cr, 0xD8D8D0);
        cairo_stroke(cr);
    }
}

/* The +2 / +2A datacorder: the cassette window with its two spools (they turn
 * while the tape plays) and the piano keys below. */
static void draw_tape(cairo_t *cr, const zx_control *c)
{
    double x, y, w, h, wh, r;
    guint32 body, edge, text;
    zx_tape_state ts;
    int k;

    part_rect(c, &x, &y, &w, &h);
    zx_case_colours(machine_now(), &body, &edge, &text);
    zxsession_tape_state(g_session, &ts);
    rrect(cr, x, y, w, h, 6);
    rgb(cr, mix(body, 0x000000, 0.30));
    cairo_fill_preserve(cr);
    rgb(cr, edge);
    cairo_set_line_width(cr, 1.5);
    cairo_stroke(cr);
    /* the window */
    wh = h * 0.58;
    rrect(cr, x + w * 0.1, y + h * 0.1, w * 0.8, wh, 4);
    rgb(cr, 0x14171A);
    cairo_fill(cr);
    r = fmin(wh * 0.36, w * 0.14);
    {
        const double ang = ts.playing ? (double)(zxsession_frame_count(g_session) % 120) / 120.0 * 2 * G_PI * 3
                                      : 0.4;
        draw_spool(cr, x + w * 0.3, y + h * 0.1 + wh / 2, r, ang);
        draw_spool(cr, x + w * 0.7, y + h * 0.1 + wh / 2, r, ang);
    }
    /* the piano keys */
    for (k = 0; k < 6; k++) {
        const double kw = w * 0.8 / 6 - 2;
        rrect(cr, x + w * 0.1 + k * (kw + 2), y + h * 0.74, kw, h * 0.2, 2);
        rgb(cr, k == 1 && ts.playing ? COL_ACCENT : mix(body, 0x000000, 0.55));
        cairo_fill(cr);
    }
}

static void draw_drive(cairo_t *cr, GtkWidget *wd, const zx_control *c)
{
    double x, y, w, h;
    guint32 body, edge, text;
    char name[64];
    gboolean loaded = zxsession_disk_loaded(g_session, 0, name, sizeof name) > 0;

    part_rect(c, &x, &y, &w, &h);
    zx_case_colours(machine_now(), &body, &edge, &text);
    rrect(cr, x, y, w, h, 4);
    rgb(cr, mix(body, 0x000000, 0.25));
    cairo_fill_preserve(cr);
    rgb(cr, edge);
    cairo_set_line_width(cr, 1.5);
    cairo_stroke(cr);
    /* the slot */
    rrect(cr, x + w * 0.08, y + h * 0.38, w * 0.62, h * 0.16, 2);
    rgb(cr, 0x050505);
    cairo_fill(cr);
    /* the eject button */
    rrect(cr, x + w * 0.76, y + h * 0.30, w * 0.16, h * 0.32, 2);
    rgb(cr, mix(body, 0xFFFFFF, 0.2));
    cairo_fill(cr);
    text_box(cr, wd, loaded ? name : "3\" DISK DRIVE", 8, FALSE, text, x + 2, y + h * 0.66,
             w - 4, h * 0.3, 0.5);
}

static void draw_button(cairo_t *cr, GtkWidget *wd, int i, PartState st)
{
    const zx_control *c = &g_layout[i];
    double x, y, w, h;
    guint32 body, edge, text, face;
    char bound[40];
    const gboolean lit = st.held || st.selected;

    part_rect(c, &x, &y, &w, &h);
    zx_case_colours(machine_now(), &body, &edge, &text);
    face = lit ? COL_ACCENT : mix(0x2A2A2E, 0xFFFFFF, st.hot ? 0.18 : 0.04);
    rrect(cr, x, y + 2, w, h - 2, 5);
    rgb(cr, 0x050505);
    cairo_fill(cr);
    rrect(cr, x, y + (lit ? 1 : 0), w, h - (lit ? 2 : 3), 5);
    rgb(cr, face);
    cairo_fill(cr);
    bound_text(c->target, bound, sizeof bound);
    text_box(cr, wd, bound[0] ? bound : (c->label ? c->label : ""), 10, TRUE,
             lit ? COL_DARK_INK : 0xE8E8E8, x, y, w, h - 2, 0.5);
    if (st.selected) {
        rrect(cr, x - 1.5, y - 1.5, w + 3, h + 3, 6);
        rgb(cr, COL_ACCENT);
        cairo_set_line_width(cr, 2.5);
        cairo_stroke(cr);
    }
}

static void draw_card_button(cairo_t *cr, GtkWidget *wd, int i, PartState st)
{
    const zx_control *c = &g_layout[i];
    double x, y, w, h, cx, cy, r;
    const gboolean lit = st.held || st.selected;
    cairo_pattern_t *g;

    part_rect(c, &x, &y, &w, &h);
    cx = x + w / 2; cy = y + h / 2; r = fmin(w, h) / 2 - 1;
    cairo_arc(cr, cx, cy + 2, r, 0, 2 * G_PI);
    rgb(cr, 0x050505);
    cairo_fill(cr);
    g = cairo_pattern_create_radial(cx - r * 0.3, cy - r * 0.35, r * 0.1, cx, cy, r);
    if (lit) {
        rgba_rgb(g, 0, 0xE8F6FC);
        rgba_rgb(g, 1, COL_ACCENT);
    } else {
        rgba_rgb(g, 0, st.hot ? 0x5A5A62 : 0x46464E);
        rgba_rgb(g, 1, 0x1E1E22);
    }
    cairo_arc(cr, cx, cy - (lit ? 0 : 1.5), r, 0, 2 * G_PI);
    cairo_set_source(cr, g);
    cairo_fill(cr);
    cairo_pattern_destroy(g);
    text_box(cr, wd, c->label ? c->label : "NMI", 9, TRUE, lit ? COL_DARK_INK : 0xE8E8E8,
             cx - r, cy - r, 2 * r, 2 * r, 0);
    if (st.selected) {
        cairo_arc(cr, cx, cy, r + 2.5, 0, 2 * G_PI);
        rgb(cr, COL_ACCENT);
        cairo_set_line_width(cr, 2.5);
        cairo_stroke(cr);
    }
}

/* The card's two-position slide switch: FujiNet on the left, SpectraNet on
 * the right, the knob on the mode it is in. */
static void draw_mode_switch(cairo_t *cr, GtkWidget *wd, int i, PartState st)
{
    const zx_control *c = &g_layout[i];
    double x, y, w, h;
    const int mode = zxsession_card_mode(g_session);
    const gboolean right = mode == ZX_CARD_SPECTRANET;
    const gboolean off = mode == ZX_CARD_OFF;

    part_rect(c, &x, &y, &w, &h);
    rrect(cr, x, y, w, h, h / 2);
    rgb(cr, 0x16161A);
    cairo_fill_preserve(cr);
    rgb(cr, st.hot ? 0x6A6A74 : 0x3A3A42);
    cairo_set_line_width(cr, 1.5);
    cairo_stroke(cr);
    if (!off) {
        rrect(cr, right ? x + w / 2 + 1 : x + 1, y + 1, w / 2 - 2, h - 2, (h - 2) / 2);
        rgb(cr, COL_ACCENT);
        cairo_fill(cr);
    }
    text_box(cr, wd, "FujiNet", h * 0.31, TRUE, !off && !right ? COL_DARK_INK : 0xB0B0B8,
             x, y, w / 2, h, 0);
    text_box(cr, wd, "SpectraNet", h * 0.31, TRUE, !off && right ? COL_DARK_INK : 0xB0B0B8,
             x + w / 2, y, w / 2, h, 0);
    if (st.selected) {
        rrect(cr, x - 1.5, y - 1.5, w + 3, h + 3, h / 2 + 1);
        rgb(cr, COL_ACCENT);
        cairo_set_line_width(cr, 2.5);
        cairo_stroke(cr);
    }
}

static void draw_socket(cairo_t *cr, GtkWidget *wd, const zx_control *c)
{
    double x, y, w, h;
    part_rect(c, &x, &y, &w, &h);
    rrect(cr, x, y, w, h, 4);
    rgb(cr, 0x101012);
    cairo_fill_preserve(cr);
    rgb(cr, 0x3A3A42);
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);
    text_box(cr, wd, c->label ? c->label : "", fmin(h * 0.6, 11), TRUE, 0xD0D0D8,
             x + 2, y, w - 4, h, 0.5);
}

static void draw_joy_base(cairo_t *cr, const zx_control *c)
{
    double x, y, w, h;
    part_rect(c, &x, &y, &w, &h);
    rrect(cr, x, y, w, h, 0.11 * w);
    rgb(cr, ZX_SKIN_STICK_BASE_RGB);
    cairo_fill_preserve(cr);
    rgb(cr, ZX_SKIN_STICK_RIM_RGB);
    cairo_set_line_width(cr, 2);
    cairo_stroke(cr);
    /* a soft highlight along the top edge */
    {
        cairo_pattern_t *g = cairo_pattern_create_linear(0, y, 0, y + h * 0.16);
        cairo_pattern_add_color_stop_rgba(g, 0, 1, 1, 1, 0.14);
        cairo_pattern_add_color_stop_rgba(g, 1, 1, 1, 1, 0.0);
        rrect(cr, x + 3, y + 2, w - 6, h * 0.16, 0.08 * w);
        cairo_set_source(cr, g);
        cairo_fill(cr);
        cairo_pattern_destroy(g);
    }
}

static unsigned stick_bits(int port)
{
    unsigned b = 0;
    int a;
    for (a = 0; a < ZX_JOY_FIRE; a++)
        if (zxsession_target_held(g_session, ZX_TARGET_JOY(port, a)))
            b |= 1u << a;
    return b;
}

/* The base's width for a port: the plan's fractions are of it. */
static double base_width(int port)
{
    int i;
    for (i = 0; i < g_n_parts; i++)
        if (g_layout[i].kind == ZX_CTL_JOY_BASE && g_layout[i].port == port)
            return g_layout[i].w * U;
    return 7.6 * U;
}

/* The raised top plate, the black dome, the chrome shaft and the red ball,
 * the ball moved toward the held direction. */
static void draw_stick(cairo_t *cr, const zx_control *c)
{
    double x, y, w, h, cx, cy, kx, ky, bw, br, dr;
    unsigned bits;
    cairo_pattern_t *g;

    part_rect(c, &x, &y, &w, &h);
    bw = base_width(c->port);
    cx = x + w / 2; cy = y + h / 2;
    bits = stick_bits(c->port);
    kx = (int)((bits >> ZX_JOY_RIGHT) & 1) - (int)((bits >> ZX_JOY_LEFT) & 1);
    ky = (int)((bits >> ZX_JOY_DOWN) & 1) - (int)((bits >> ZX_JOY_UP) & 1);
    if (kx != 0 && ky != 0) { kx *= 0.7071; ky *= 0.7071; }
    kx = cx + kx * ZX_STICK_TRAVEL * bw;
    ky = cy - ZX_STICK_BALL_DY * bw + ky * ZX_STICK_TRAVEL * bw;
    br = ZX_STICK_BALL_R * bw;
    dr = ZX_STICK_DOME_R * bw;
    /* the plate with its drop edge */
    rrect(cr, x, y + 2, w, h, 0.02 * bw);
    rgb(cr, ZX_SKIN_STICK_EDGE_RGB);
    cairo_fill(cr);
    rrect(cr, x, y, w, h, 0.02 * bw);
    rgb(cr, ZX_SKIN_STICK_TOP_RGB);
    cairo_fill_preserve(cr);
    rgb(cr, ZX_SKIN_STICK_RIM_RGB);
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);
    /* the dome */
    cairo_arc(cr, cx, cy, dr, 0, 2 * G_PI);
    rgb(cr, ZX_SKIN_STICK_DOME_RGB);
    cairo_fill(cr);
    cairo_arc(cr, cx, cy, dr * 0.8, G_PI * 1.05, G_PI * 1.55);
    cairo_set_source_rgba(cr, 1, 1, 1, 0.15);
    cairo_set_line_width(cr, 1.5);
    cairo_stroke(cr);
    /* the chrome shaft */
    cairo_set_line_width(cr, 0.04 * bw);
    cairo_move_to(cr, cx, cy);
    cairo_line_to(cr, kx, ky);
    rgb(cr, ZX_SKIN_STICK_SHAFT_RGB);
    cairo_stroke(cr);
    /* the ball */
    g = cairo_pattern_create_radial(kx - br * 0.35, ky - br * 0.4, br * 0.08, kx, ky, br);
    rgba_rgb(g, 0, ZX_SKIN_STICK_HILITE_RGB);
    rgba_rgb(g, 0.5, ZX_SKIN_STICK_BALL_RGB);
    rgba_rgb(g, 1, mix(ZX_SKIN_STICK_BALL_RGB, 0x000000, 0.35));
    cairo_arc(cr, kx, ky, br, 0, 2 * G_PI);
    cairo_set_source(cr, g);
    cairo_fill(cr);
    cairo_pattern_destroy(g);
}

/* One of the four small arrows on the plate: lit in the accent when held. */
static void draw_arrow(cairo_t *cr, GtkWidget *wd, int i, PartState st)
{
    const zx_control *c = &g_layout[i];
    double x, y, w, h, cx, cy, s;
    const gboolean lit = st.held || st.selected;
    char bound[40];

    part_rect(c, &x, &y, &w, &h);
    cx = x + w / 2; cy = y + h / 2; s = fmin(w, h) * 0.34;
    if (st.hot && !lit) {
        rrect(cr, x, y, w, h, 4);
        cairo_set_source_rgba(cr, 1, 1, 1, 0.10);
        cairo_fill(cr);
    }
    if (c->act_mask & (1u << ZX_JOY_UP)) {
        cairo_move_to(cr, cx, cy - s); cairo_line_to(cr, cx + s, cy + s * 0.7);
        cairo_line_to(cr, cx - s, cy + s * 0.7);
    } else if (c->act_mask & (1u << ZX_JOY_DOWN)) {
        cairo_move_to(cr, cx, cy + s); cairo_line_to(cr, cx + s, cy - s * 0.7);
        cairo_line_to(cr, cx - s, cy - s * 0.7);
    } else if (c->act_mask & (1u << ZX_JOY_LEFT)) {
        cairo_move_to(cr, cx - s, cy); cairo_line_to(cr, cx + s * 0.7, cy + s);
        cairo_line_to(cr, cx + s * 0.7, cy - s);
    } else {
        cairo_move_to(cr, cx + s, cy); cairo_line_to(cr, cx - s * 0.7, cy + s);
        cairo_line_to(cr, cx - s * 0.7, cy - s);
    }
    cairo_close_path(cr);
    rgb(cr, lit ? COL_ACCENT : 0x6A6A74);
    cairo_fill(cr);
    bound_text(c->target, bound, sizeof bound);
    if (bound[0])
        text_box(cr, wd, bound, 9, TRUE, 0xFFFFFF, x - 6, y, w + 12, h, 0);
    if (st.selected) {
        rrect(cr, x - 1.5, y - 1.5, w + 3, h + 3, 6);
        rgb(cr, COL_ACCENT);
        cairo_set_line_width(cr, 2.5);
        cairo_stroke(cr);
    }
}

/* One of the two big red fire buttons: a black barrel, the red ring (0.78 of
 * it) and the cap (0.59), the cap darker and a little lower held. */
static void draw_fire(cairo_t *cr, GtkWidget *wd, int i, PartState st)
{
    const zx_control *c = &g_layout[i];
    const double cx = px_x(c->x + c->w / 2), cy = px_y(c->y + c->h / 2), r = c->w * U / 2;
    const gboolean lit = st.held || st.selected;
    char bound[40];

    cairo_arc(cr, cx, cy, r, 0, 2 * G_PI);
    rgb(cr, ZX_SKIN_FIRE_BARREL_RGB);
    cairo_fill(cr);
    cairo_arc(cr, cx, cy, r * 0.78, 0, 2 * G_PI);
    rgb(cr, lit ? mix(ZX_SKIN_FIRE_RING_RGB, 0xFFFFFF, 0.25) : ZX_SKIN_FIRE_RING_RGB);
    cairo_fill(cr);
    cairo_arc(cr, cx, cy + (st.held ? 1.5 : 0), r * 0.59, 0, 2 * G_PI);
    rgb(cr, st.held ? ZX_SKIN_FIRE_DOWN_RGB
                    : st.hot ? mix(ZX_SKIN_FIRE_CAP_RGB, 0xFFFFFF, 0.2) : ZX_SKIN_FIRE_CAP_RGB);
    cairo_fill(cr);
    cairo_arc(cr, cx - r * 0.15, cy - r * 0.18, r * 0.2, 0, 2 * G_PI);
    cairo_set_source_rgba(cr, 1, 1, 1, st.held ? 0.08 : 0.25);
    cairo_fill(cr);
    bound_text(c->target, bound, sizeof bound);
    if (bound[0])
        text_box(cr, wd, bound, 10, TRUE, 0xFFFFFF, cx - r, cy - r, 2 * r, 2 * r, 0);
    if (st.selected) {
        cairo_arc(cr, cx, cy, r + 2.5, 0, 2 * G_PI);
        rgb(cr, COL_ACCENT);
        cairo_set_line_width(cr, 2.5);
        cairo_stroke(cr);
    }
}

static void draw_console(GtkDrawingArea *area, cairo_t *cr, int w, int h, gpointer ud)
{
    GtkWidget *widget = GTK_WIDGET(area);
    int i;
    (void)ud; (void)w; (void)h;

    if (!g_layout)
        return;
    for (i = 0; i < g_n_parts; i++) {
        const zx_control *c = &g_layout[i];
        const PartState st = part_state(i);
        double x, y, pw, ph;

        part_rect(c, &x, &y, &pw, &ph);
        if (c->kind == ZX_CTL_CAPTION) {
            text_box(cr, widget, c->label ? c->label : "", 13, TRUE, window_ink(widget), x, y,
                     pw, ph, 0);
            continue;
        }
        if (st.dim) cairo_push_group(cr);
        switch (c->kind) {
        case ZX_CTL_CASE:        draw_case(cr, c); break;
        case ZX_CTL_BADGE:       draw_badge(cr, widget, c); break;
        case ZX_CTL_RAINBOW:     draw_rainbow(cr, c); break;
        case ZX_CTL_GRILLE:      draw_grille(cr, c); break;
        case ZX_CTL_TAPE:        draw_tape(cr, c); break;
        case ZX_CTL_DRIVE:       draw_drive(cr, widget, c); break;
        case ZX_CTL_BUTTON:      draw_button(cr, widget, i, st); break;
        case ZX_CTL_CARD_BUTTON: draw_card_button(cr, widget, i, st); break;
        case ZX_CTL_MODE_SWITCH: draw_mode_switch(cr, widget, i, st); break;
        case ZX_CTL_SOCKET:      draw_socket(cr, widget, c); break;
        case ZX_CTL_JOY_BASE:    draw_joy_base(cr, c); break;
        case ZX_CTL_STICK:       draw_stick(cr, c); break;
        case ZX_CTL_JOY_DIR:     draw_arrow(cr, widget, i, st); break;
        case ZX_CTL_JOY_FIRE:    draw_fire(cr, widget, i, st); break;
        default: break;
        }
        if (st.dim) {
            cairo_pop_group_to_source(cr);
            cairo_paint_with_alpha(cr, 0.4);
        }
    }
}

/* ---- pointer ---------------------------------------------------------------------- */

static int console_hit(double x, double y)
{
    return zxsession_controls_hit(g_session, g_machine, (float)((x - MARGIN) / U),
                                   (float)((y - MARGIN) / U));
}

/* Lets go of everything the mouse holds. */
static void mouse_release(void)
{
    if (g_drag.active) {
        zxsession_pointer_joy(g_session, g_drag.port, 0);
        g_drag.active = FALSE;
    }
    if (g_pressed >= 0) {
        const int t = g_layout[g_pressed].target;
        g_pressed = -1;
        if (t >= ZX_TARGET_SYSACT(0))
            zxsession_sysaction_release(g_session, t - ZX_TARGET_SYSACT(0));
        else if (t >= 0)
            zxsession_pointer_press(g_session, t, 0);
    }
    if (g_console) gtk_widget_queue_draw(g_console);
}

static void set_map_state(int state);
static void stop_capture(void)
{
    if (g_capture_timer) {
        g_source_remove(g_capture_timer);
        g_capture_timer = 0;
    }
    zxsession_gamepad_capture_cancel(g_session);
}

static void say_bound(const char *what, const char *stolen)
{
    char msg[220];
    if (stolen[0])
        g_snprintf(msg, sizeof msg, "Bound %s (was %s)", what, stolen);
    else
        g_snprintf(msg, sizeof msg, "Bound %s", what);
    gtk_label_set_text(GTK_LABEL(g_map_hint), msg);
}

static void set_map_state(int state);

static gboolean capture_tick(gpointer d)
{
    int button;
    (void)d;
    if (g_map_state < 0) { g_capture_timer = 0; return G_SOURCE_REMOVE; }
    if (zxsession_gamepad_capture_poll(g_session, &button)) {
        char stolen[128];
        zxsession_binding_set_button(g_session, g_map_state, button, stolen, sizeof stolen);
        g_capture_timer = 0;
        set_map_state(-1);     /* stay armed: remapping several in a row is normal */
        say_bound(zx_pad_button_name(button), stolen);
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

static void set_map_state(int state)
{
    g_map_state = state;
    gtk_widget_set_sensitive(g_clear_button, state >= 0);
    if (state == -2) {
        stop_capture();
        gtk_button_set_label(GTK_BUTTON(g_map_button), "Map");
        gtk_widget_remove_css_class(g_map_button, "zxs-accent");
        gtk_label_set_text(GTK_LABEL(g_map_hint),
                           "Press the buttons and joysticks with the mouse. Map rebinds one.");
    } else if (state == -1) {
        stop_capture();
        gtk_button_set_label(GTK_BUTTON(g_map_button), "Done");
        gtk_widget_add_css_class(g_map_button, "zxs-accent");
        gtk_label_set_text(GTK_LABEL(g_map_hint), "Click a key or joystick part to remap it");
    } else {
        char msg[160];
        mouse_release();
        g_snprintf(msg, sizeof msg, "Press a key or a gamepad button for %s (Esc cancels)",
                   zx_target_name(state));
        gtk_label_set_text(GTK_LABEL(g_map_hint), msg);
        zxsession_gamepad_capture_begin(g_session);
        if (!g_capture_timer)
            g_capture_timer = g_timeout_add(50, capture_tick, NULL);
    }
    refresh_all();
}

/* The stick under a drag: the pointer's vector from the knob's centre. */
/* The stick under a drag: the pointer's vector from the base's centre. */
static void drag_follow(double x, double y)
{
    const unsigned stick = zxsession_stick_from_vector((float)(x - g_drag.cx),
                                                        (float)(y - g_drag.cy), (float)g_drag.r);
    zxsession_pointer_joy(g_session, g_drag.port, stick);
    gtk_widget_queue_draw(g_console);
}

static void on_console_begin(GtkGestureDrag *g, double x, double y, gpointer ud)
{
    const guint button = gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(g));
    const int i = console_hit(x, y);
    const zx_control *c;
    (void)ud;

    if (i < 0 || button != GDK_BUTTON_PRIMARY)
        return;
    c = &g_layout[i];
    if (g_map_state != -2) {
        /* armed: picks (or changes) the target */
        if (c->target >= 0)
            set_map_state(c->target);
        return;
    }
    mouse_release();
    switch (c->kind) {
    case ZX_CTL_BUTTON:
    case ZX_CTL_CARD_BUTTON:
    case ZX_CTL_MODE_SWITCH:
        /* a system action: through the main window, so Power Cycle and the
         * switch give the feedback they give from the header bar */
        if (c->target < ZX_TARGET_SYSACT(0) || !g_parent)
            return;
        g_pressed = i;
        zxs_window_run_sysaction(ZXS_WINDOW(g_parent), c->target - ZX_TARGET_SYSACT(0));
        break;
    case ZX_CTL_STICK:
        if (!stick_of(c->port, &g_drag.cx, &g_drag.cy, &g_drag.r))
            return;
        g_drag.active = TRUE;
        g_drag.port = c->port;
        drag_follow(x, y);
        break;
    case ZX_CTL_JOY_DIR:
    case ZX_CTL_JOY_FIRE:
        if (c->target < 0)
            return;
        g_pressed = i;
        zxsession_pointer_press(g_session, c->target, 1);
        break;
    default:
        return;
    }
    gtk_widget_queue_draw(g_console);
}

static void on_console_update(GtkGestureDrag *g, double ox, double oy, gpointer ud)
{
    double sx, sy;
    (void)ud;
    if (!g_drag.active) return;
    gtk_gesture_drag_get_start_point(g, &sx, &sy);
    drag_follow(sx + ox, sy + oy);
}

static void on_console_end(GtkGestureDrag *g, double ox, double oy, gpointer ud)
{
    (void)g; (void)ox; (void)oy; (void)ud;
    mouse_release();
}

static void on_console_cancel(GtkGesture *g, GdkEventSequence *seq, gpointer ud)
{
    (void)g; (void)seq; (void)ud;
    mouse_release();
}

/* Dragging off a held key lets it go. */
static void on_console_motion(GtkEventControllerMotion *c, double x, double y, gpointer ud)
{
    const int i = console_hit(x, y);
    (void)c; (void)ud;
    if (g_pressed >= 0 && i != g_pressed)
        mouse_release();
    if (i != g_hover) {
        g_hover = i;
        gtk_widget_queue_draw(g_console);
    }
}

static void on_console_leave(GtkEventControllerMotion *c, gpointer ud)
{
    (void)c; (void)ud;
    if (g_pressed >= 0)
        mouse_release();
    if (g_hover >= 0) {
        g_hover = -1;
        gtk_widget_queue_draw(g_console);
    }
}

static gboolean on_console_tooltip(GtkWidget *w, int x, int y, gboolean kbd, GtkTooltip *tip,
                                   gpointer ud)
{
    const int i = kbd ? -1 : console_hit(x, y);
    const zx_control *c;
    char text[300];
    (void)w; (void)ud;
    if (i < 0) return FALSE;
    c = &g_layout[i];
    if (c->target >= 0) {
        const zx_binding b = zxsession_binding_get(g_session, c->target);
        char key[32] = "";
        if (b.keysym)
            zxsession_keysym_name(b.keysym, key, sizeof key);
        g_snprintf(text, sizeof text, "%s\nKeyboard: %s    Gamepad: %s", zx_target_name(c->target),
                   key[0] ? key : "none",
                   b.button != ZX_PAD_BTN_NONE ? zx_pad_button_name(b.button) : "none");
    } else if (c->kind == ZX_CTL_STICK) {
        g_snprintf(text, sizeof text, "Drag from the centre to move the stick");
    } else {
        return FALSE;
    }
    gtk_tooltip_set_text(tip, text);
    return TRUE;
}

/* ---- refresh --------------------------------------------------------------------------- */

static void refresh_all(void)
{
    if (g_console) gtk_widget_queue_draw(g_console);
}

/* Every frame while the window is on screen: what the machine sees held,
 * painted in the accent. Redraws only when something changed. */
static gboolean frame_tick(GtkWidget *widget, GdkFrameClock *clock, gpointer d)
{
    gboolean changed = FALSE;
    int i;
    (void)clock; (void)d;

    if (machine_now() != g_machine || zxsession_joy_type(g_session, 0) != g_joytype[0] ||
        zxsession_joy_type(g_session, 1) != g_joytype[1]) {
        mouse_release();
        load_layout();
        gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(g_console), console_width());
        gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(g_console), console_height());
        sync_joy_drops();
        changed = TRUE;
    }
    {
        /* the card mode moves the switch's knob; the tape and disk animate */
        static int s_mode = -1;
        static int s_play = -1;
        zx_tape_state ts;
        const int mode = zxsession_card_mode(g_session);
        zxsession_tape_state(g_session, &ts);
        if (mode != s_mode || ts.playing != s_play || ts.playing) {
            s_mode = mode;
            s_play = ts.playing;
            changed = TRUE;
        }
    }

    for (i = 0; i < g_n_parts && i < MAX_PARTS; i++) {
        const zx_control *c = &g_layout[i];
        const gboolean on = c->target >= 0 && c->kind != ZX_CTL_STICK &&
                            zxsession_target_held(g_session, c->target) != 0;
        if (on != g_lit[i]) {
            g_lit[i] = on;
            changed = TRUE;
        }
    }
    /* the sticks' knobs follow the joystick targets */
    {
        static unsigned s_bits[2] = { ~0u, ~0u };
        int port;
        for (port = 0; port < ZX_PLAYERS; port++) {
            const unsigned b = stick_bits(port);
            if (b != s_bits[port]) {
                s_bits[port] = b;
                changed = TRUE;
            }
        }
    }
    if (changed)
        gtk_widget_queue_draw(widget);
    return G_SOURCE_CONTINUE;
}

/* ---- the joysticks' interfaces ------------------------------------------------ */

static void sync_joy_drops(void)
{
    int p;
    for (p = 0; p < ZX_PLAYERS; p++)
        if (g_joy_drop[p] &&
            (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(g_joy_drop[p])) != g_joytype[p])
            gtk_drop_down_set_selected(GTK_DROP_DOWN(g_joy_drop[p]), (guint)g_joytype[p]);
}

static void on_joy_type_changed(GObject *o, GParamSpec *ps, gpointer user_data)
{
    const int port = GPOINTER_TO_INT(user_data);
    const int sel = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(o));
    char key[16];
    (void)ps;
    if (sel == zxsession_joy_type(g_session, port))
        return;
    zxsession_set_joy_type(g_session, port, sel);
    g_snprintf(key, sizeof key, "joy%d_type", port + 1);
    zxsession_set_int(g_session, key, sel);
}

/* ---- gamepads ------------------------------------------------------------- */

static void refresh_pad_ports(void)
{
    int i;
    for (i = 0; i < g_npad_rows; i++) {
        const int eff = zxsession_gamepad_effective_port(g_session, i);
        char text[32];
        if (eff >= 0) g_snprintf(text, sizeof text, "drives joystick %d", eff + 1);
        else g_snprintf(text, sizeof text, "drives nothing");
        if (strcmp(gtk_label_get_text(GTK_LABEL(g_pad_eff[i])), text) != 0)
            gtk_label_set_text(GTK_LABEL(g_pad_eff[i]), text);
    }
}

static void on_assign_changed(GObject *o, GParamSpec *ps, gpointer user_data)
{
    const int idx = GPOINTER_TO_INT(user_data);
    const guint sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(o));
    (void)ps;
    /* 0 = automatic (connection order), 1-2 = that joystick */
    zxsession_gamepad_assign(g_session, idx, sel == 0 ? -1 : (int)sel - 1);
    refresh_pad_ports();
}

/* Rebuilt whenever a pad comes or goes (the session's generation counter):
 * one row per pad, its name, the player it drives and the one it is set to.
 * The area is PAD_ROWS rows tall whatever is plugged in (more pads scroll),
 * so the window never changes size. */
static void refresh_pads(void)
{
    static const char *const choices[] = { "Automatic", "Joystick 1", "Joystick 2", NULL };
    GtkWidget *child;
    int n, i;

    while ((child = gtk_widget_get_first_child(g_pad_box)) != NULL)
        gtk_box_remove(GTK_BOX(g_pad_box), child);
    g_npad_rows = 0;

    n = zxsession_gamepad_count(g_session);
    if (n == 0) {
        GtkWidget *none = gtk_label_new("No gamepads connected");
        gtk_widget_add_css_class(none, "dim-label");
        gtk_label_set_xalign(GTK_LABEL(none), 0);
        gtk_widget_set_size_request(none, -1, PAD_ROW_H);
        gtk_widget_set_tooltip_text(none, "Plug one in: it is picked up as it appears");
        gtk_box_append(GTK_BOX(g_pad_box), none);
        return;
    }
    for (i = 0; i < n && i < MAX_PADS; i++) {
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        GtkWidget *name, *drop, *eff;
        char text[128];
        const int assign = zxsession_gamepad_assignment(g_session, i);

        zxsession_gamepad_name(g_session, i, text, sizeof text);
        gtk_widget_set_size_request(row, -1, PAD_ROW_H);
        name = gtk_label_new(text);
        gtk_widget_set_hexpand(name, TRUE);
        gtk_label_set_xalign(GTK_LABEL(name), 0);
        gtk_label_set_ellipsize(GTK_LABEL(name), PANGO_ELLIPSIZE_END);
        gtk_label_set_max_width_chars(GTK_LABEL(name), 1);
        gtk_widget_set_tooltip_text(name, text);
        eff = gtk_label_new("");
        gtk_widget_add_css_class(eff, "dim-label");
        drop = gtk_drop_down_new_from_strings(choices);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(drop),
                                   assign < 0 || assign > 1 ? 0 : (guint)assign + 1);
        gtk_widget_set_focus_on_click(drop, FALSE);
        gtk_widget_set_valign(drop, GTK_ALIGN_CENTER);
        g_signal_connect(drop, "notify::selected", G_CALLBACK(on_assign_changed),
                         GINT_TO_POINTER(i));
        gtk_box_append(GTK_BOX(row), name);
        gtk_box_append(GTK_BOX(row), eff);
        gtk_box_append(GTK_BOX(row), drop);
        gtk_box_append(GTK_BOX(g_pad_box), row);
        g_pad_eff[g_npad_rows++] = eff;
    }
    refresh_pad_ports();
}

/* The pad rows (hot plug, automatic assignment changes) and the machine's
 * name. */
static gboolean info_tick(gpointer d)
{
    unsigned gen;
    (void)d;
    if (!g_window || !gtk_widget_get_visible(g_window)) return G_SOURCE_CONTINUE;

    gen = zxsession_gamepad_generation(g_session);
    if (gen != g_pad_generation) {
        g_pad_generation = gen;
        refresh_pads();
    } else {
        refresh_pad_ports();
    }
    adw_window_title_set_subtitle(g_title, zx_machine_name(g_machine));
    return G_SOURCE_CONTINUE;
}

/* ---- keyboard ------------------------------------------------------------- */

static gboolean on_key(guint keyval, guint code, GdkModifierType st, gboolean down)
{
    /* an open popover has the arrows and Return */
    GtkWidget *focus = gtk_root_get_focus(GTK_ROOT(g_window));
    if (focus && gtk_widget_get_ancestor(focus, GTK_TYPE_POPOVER))
        return FALSE;

    if (g_swallow_code && code == g_swallow_code) {
        if (!down) g_swallow_code = 0;
        return TRUE;
    }
    /* The window's own keys and the shortcuts are never Map's. */
    if (g_map_state != -2 && keyval != GDK_KEY_F9 && keyval != GDK_KEY_F10 &&
        keyval != GDK_KEY_F11 && keyval != GDK_KEY_F12 && !(st & GDK_CONTROL_MASK)) {
        guint32 keysym;
        char stolen[128], name[32];
        if (!down) return TRUE;
        if (keyval == GDK_KEY_Escape) {
            g_swallow_code = code;
            set_map_state(g_map_state >= 0 ? -1 : -2);
            return TRUE;
        }
        if (g_map_state < 0)
            return TRUE;          /* armed, no target yet: typing is not typed */
        keysym = code >= 8 ? zxsession_keysym_from_evdev(code - 8) : 0;
        if (!keysym) keysym = gdk_keyval_to_lower(keyval);
        zxsession_binding_set_key(g_session, g_map_state, keysym, stolen, sizeof stolen);
        zxsession_keysym_name(keysym, name, sizeof name);
        g_swallow_code = code;
        set_map_state(-1);        /* stay armed: remapping several in a row is normal */
        say_bound(name, stolen);
        return TRUE;
    }
    /* Otherwise exactly what the main window does with it. */
    if (!g_parent) return FALSE;
    return zxs_window_key(ZXS_WINDOW(g_parent), keyval, code, st, down);
}

static gboolean on_key_pressed(GtkEventControllerKey *c, guint keyval,
                               guint code, GdkModifierType st, gpointer d)
{
    (void)c; (void)d;
    return on_key(keyval, code, st, TRUE);
}

static void on_key_released(GtkEventControllerKey *c, guint keyval,
                            guint code, GdkModifierType st, gpointer d)
{
    (void)c; (void)d;
    on_key(keyval, code, st, FALSE);
}

/* Keys typed here went through the main window, so a key held into a focus
 * change must be let go there too (and the mouse's, here). */
static void on_focus_leave(GtkEventControllerFocus *c, gpointer d)
{
    (void)c; (void)d;
    mouse_release();
    if (g_parent)
        zxs_window_release_keys(ZXS_WINDOW(g_parent));
    g_swallow_code = 0;     /* its release went elsewhere */
}

static void on_active_changed(GObject *o, GParamSpec *ps, gpointer d)
{
    (void)ps; (void)d;
    if (!gtk_window_is_active(GTK_WINDOW(o)))
        mouse_release();
}

/* ---- the window ----------------------------------------------------------- */

static void on_map_clicked(GtkButton *b, gpointer d)
{
    (void)b; (void)d;
    set_map_state(g_map_state == -2 ? -1 : -2);
}

static void on_defaults_clicked(GtkButton *b, gpointer d)
{
    (void)b; (void)d;
    zxsession_bindings_reset(g_session);
    gtk_label_set_text(GTK_LABEL(g_map_hint), "Bindings back to their defaults");
    refresh_all();
}

/* Takes the picked control's key and gamepad button away. */
static void on_clear_clicked(GtkButton *b, gpointer d)
{
    char stolen[16];
    (void)b; (void)d;
    if (g_map_state < 0) return;
    zxsession_binding_set_key(g_session, g_map_state, 0, stolen, sizeof stolen);
    zxsession_binding_set_button(g_session, g_map_state, ZX_PAD_BTN_NONE, stolen, sizeof stolen);
    gtk_label_set_text(GTK_LABEL(g_map_hint), "Cleared. Press a key or a gamepad button to bind it again");
    refresh_all();
}

static void on_show_bindings(GtkCheckButton *b, gpointer d)
{
    (void)d;
    zxsession_set_int(g_session, "controllers_show_bindings",
                       gtk_check_button_get_active(b) ? 1 : 0);
    refresh_all();
}

static void hide_window(void)
{
    set_map_state(-2);
    mouse_release();
    g_swallow_code = 0;
    gtk_widget_set_visible(g_window, FALSE);
}

static gboolean on_close(GtkWindow *w, gpointer d)
{
    (void)w; (void)d;
    hide_window();
    return TRUE;
}

/* The pad line's timer runs only while the window is on screen: closing only
 * hides it, and a hidden window has nobody to update. (The per-frame tick
 * stops by itself while the console is unmapped.) */
static void on_window_map(GtkWidget *w, gpointer d)
{
    (void)w; (void)d;
    if (!g_info_timer) g_info_timer = g_timeout_add(250, info_tick, NULL);
    info_tick(NULL);
}

static void on_window_unmap(GtkWidget *w, gpointer d)
{
    (void)w; (void)d;
    if (g_info_timer) g_source_remove(g_info_timer);
    g_info_timer = 0;
}

static void on_destroy(GtkWidget *w, gpointer d)
{
    (void)w; (void)d;
    if (g_capture_timer) g_source_remove(g_capture_timer);
    if (g_info_timer) g_source_remove(g_info_timer);
    g_capture_timer = g_info_timer = 0;
    g_console = NULL;
    g_window = NULL;
    g_pad_box = NULL;
    g_joy_drop[0] = g_joy_drop[1] = NULL;
    g_joy_box = NULL;
    g_npad_rows = 0;
    g_machine = -1;
    g_map_state = -2;
    g_hover = g_pressed = -1;
    g_drag.active = FALSE;
}

static void build_window(GtkWindow *parent)
{
    GtkWidget *root, *maprow, *toolbar, *header, *defaults, *padscroll;
    GtkEventController *keys, *focus, *motion;
    GtkGesture *drag;

    zxs_install_accent_css();
    load_layout();

    g_window = adw_window_new();
    gtk_window_set_title(GTK_WINDOW(g_window), "Controllers");
    if (parent) {
        gtk_window_set_transient_for(GTK_WINDOW(g_window), parent);
        /* Same app-id as the main window, so the shell groups and icons it. */
        gtk_window_set_application(GTK_WINDOW(g_window), gtk_window_get_application(parent));
    }
    gtk_window_set_destroy_with_parent(GTK_WINDOW(g_window), TRUE);
    /* min == max: Wayland compositors float it */
    gtk_window_set_resizable(GTK_WINDOW(g_window), FALSE);
    g_signal_connect(g_window, "close-request", G_CALLBACK(on_close), NULL);
    g_signal_connect(g_window, "destroy", G_CALLBACK(on_destroy), NULL);
    g_signal_connect(g_window, "notify::is-active", G_CALLBACK(on_active_changed), NULL);

    /* the console */
    g_console = gtk_drawing_area_new();
    gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(g_console), console_width());
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(g_console), console_height());
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(g_console), draw_console, NULL, NULL);
    gtk_widget_set_halign(g_console, GTK_ALIGN_CENTER);
    /* Not focusable: clicking a control must not steal focus. */
    gtk_widget_set_focusable(g_console, FALSE);
    gtk_widget_set_has_tooltip(g_console, TRUE);
    g_signal_connect(g_console, "query-tooltip", G_CALLBACK(on_console_tooltip), NULL);
    drag = gtk_gesture_drag_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(drag), 0);
    g_signal_connect(drag, "drag-begin", G_CALLBACK(on_console_begin), NULL);
    g_signal_connect(drag, "drag-update", G_CALLBACK(on_console_update), NULL);
    g_signal_connect(drag, "drag-end", G_CALLBACK(on_console_end), NULL);
    g_signal_connect(drag, "cancel", G_CALLBACK(on_console_cancel), NULL);
    gtk_widget_add_controller(g_console, GTK_EVENT_CONTROLLER(drag));
    motion = gtk_event_controller_motion_new();
    g_signal_connect(motion, "motion", G_CALLBACK(on_console_motion), NULL);
    g_signal_connect(motion, "leave", G_CALLBACK(on_console_leave), NULL);
    gtk_widget_add_controller(g_console, motion);
    gtk_widget_add_tick_callback(g_console, frame_tick, NULL, NULL);

    root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_top(root, 12);
    gtk_widget_set_margin_bottom(root, 12);
    gtk_widget_set_margin_start(root, 12);
    gtk_widget_set_margin_end(root, 12);
    gtk_box_append(GTK_BOX(root), g_console);

    /* under each joystick, the interface it is plugged into */
    g_joy_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_set_homogeneous(GTK_BOX(g_joy_box), TRUE);
    {
        int p, t;
        for (p = 0; p < ZX_PLAYERS; p++) {
            GtkStringList *names = gtk_string_list_new(NULL);
            GtkWidget *cell = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
            char label[32];
            for (t = 0; t < ZX_JOYTYPE_COUNT; t++)
                gtk_string_list_append(names, zx_joytype_name(t));
            g_snprintf(label, sizeof label, "Joystick %d", p + 1);
            g_joy_drop[p] = gtk_drop_down_new(G_LIST_MODEL(names), NULL);
            gtk_drop_down_set_selected(GTK_DROP_DOWN(g_joy_drop[p]), (guint)g_joytype[p]);
            gtk_widget_set_focus_on_click(g_joy_drop[p], FALSE);
            gtk_widget_set_hexpand(g_joy_drop[p], TRUE);
            gtk_widget_set_tooltip_text(g_joy_drop[p], "The interface this joystick is plugged into");
            g_signal_connect(g_joy_drop[p], "notify::selected",
                             G_CALLBACK(on_joy_type_changed), GINT_TO_POINTER(p));
            gtk_box_append(GTK_BOX(cell), gtk_label_new(label));
            gtk_box_append(GTK_BOX(cell), g_joy_drop[p]);
            gtk_box_append(GTK_BOX(g_joy_box), cell);
        }
    }
    gtk_box_append(GTK_BOX(root), g_joy_box);

    /* the pad rows: a fixed-height area, so the window never resizes */
    g_pad_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, PAD_GAP);
    padscroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(padscroll), GTK_POLICY_NEVER,
                                   GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(padscroll), FALSE);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(padscroll),
        PAD_ROWS * PAD_ROW_H + (PAD_ROWS - 1) * PAD_GAP);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(padscroll),
        PAD_ROWS * PAD_ROW_H + (PAD_ROWS - 1) * PAD_GAP);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(padscroll), g_pad_box);
    gtk_box_append(GTK_BOX(root), padscroll);
    g_pad_generation = (unsigned)-1;
    refresh_pads();

    maprow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    g_map_button = gtk_button_new_with_label("Map");
    gtk_widget_set_size_request(g_map_button, 72, -1);
    gtk_widget_set_focus_on_click(g_map_button, FALSE);
    g_signal_connect(g_map_button, "clicked", G_CALLBACK(on_map_clicked), NULL);
    g_clear_button = gtk_button_new_with_label("Clear");
    gtk_widget_set_focus_on_click(g_clear_button, FALSE);
    gtk_widget_set_tooltip_text(g_clear_button, "Take the picked control's key and gamepad button away");
    g_signal_connect(g_clear_button, "clicked", G_CALLBACK(on_clear_clicked), NULL);
    defaults = gtk_button_new_with_label("Defaults");
    gtk_widget_set_focus_on_click(defaults, FALSE);
    g_signal_connect(defaults, "clicked", G_CALLBACK(on_defaults_clicked), NULL);
    g_show_bindings = gtk_check_button_new_with_label("Show bindings");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(g_show_bindings),
        show_bindings_saved());
    gtk_widget_set_focus_on_click(g_show_bindings, FALSE);
    g_signal_connect(g_show_bindings, "toggled", G_CALLBACK(on_show_bindings), NULL);
    gtk_box_append(GTK_BOX(maprow), g_map_button);
    gtk_box_append(GTK_BOX(maprow), g_clear_button);
    gtk_box_append(GTK_BOX(maprow), defaults);
    gtk_box_append(GTK_BOX(maprow), g_show_bindings);
    gtk_box_append(GTK_BOX(root), maprow);

    g_map_hint = gtk_label_new("");
    gtk_widget_add_css_class(g_map_hint, "dim-label");
    gtk_widget_set_hexpand(g_map_hint, TRUE);
    gtk_label_set_xalign(GTK_LABEL(g_map_hint), 0);
    /* a long hint ("Press a key or a gamepad button for Player 1: Right")
     * must not widen the window */
    gtk_label_set_ellipsize(GTK_LABEL(g_map_hint), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(g_map_hint), 1);
    gtk_box_append(GTK_BOX(root), g_map_hint);

    header = adw_header_bar_new();
    g_title = ADW_WINDOW_TITLE(adw_window_title_new("Controllers", ""));
    adw_header_bar_set_title_widget(ADW_HEADER_BAR(header), GTK_WIDGET(g_title));
    adw_header_bar_pack_end(ADW_HEADER_BAR(header), zxs_help_button("controllers"));
    zxs_help_set_context(GTK_WINDOW(g_window), "controllers");
    toolbar = adw_toolbar_view_new();
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(toolbar), header);
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(toolbar), root);
    adw_window_set_content(ADW_WINDOW(g_window), toolbar);

    keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(on_key_pressed), NULL);
    g_signal_connect(keys, "key-released", G_CALLBACK(on_key_released), NULL);
    gtk_widget_add_controller(g_window, keys);

    focus = gtk_event_controller_focus_new();
    g_signal_connect(focus, "leave", G_CALLBACK(on_focus_leave), NULL);
    gtk_widget_add_controller(g_window, focus);

    set_map_state(-2);
    g_signal_connect(g_window, "map", G_CALLBACK(on_window_map), NULL);
    g_signal_connect(g_window, "unmap", G_CALLBACK(on_window_unmap), NULL);
}

static void ensure_window(GtkWindow *parent, zxsession *session)
{
    g_session = session;
    if (parent)
        g_parent = parent;
    if (!g_window)
        build_window(g_parent);
}

void zxs_controllers_show(GtkWindow *parent, zxsession *session)
{
    ensure_window(parent, session);
    gtk_window_present(GTK_WINDOW(g_window));
}

void zxs_controllers_toggle(GtkWindow *parent, zxsession *session)
{
    ensure_window(parent, session);
    if (gtk_widget_get_visible(g_window))
        hide_window();
    else
        gtk_window_present(GTK_WINDOW(g_window));
}

gboolean zxs_controllers_visible(void)
{
    return g_window && gtk_widget_get_visible(g_window);
}

