/*
 * The Keyboard window: the model's keyboard drawn from the session's layout
 * (zxsession_keyboard_layout, in units of one key pitch) and hit-tested with
 * zxsession_keyboard_hit, so every frontend shows the same keys.
 *
 * Mouse: a press on a key holds it (zxsession_keycap_press: both its targets
 * for the Plus keyboards' two-key keys) until the button comes up, the
 * pointer leaves the key, the window loses focus or hides. What the machine
 * sees held -- host keyboard, gamepads and this window together
 * (zxsession_target_held) -- is polled every frame and painted in the
 * accent, so the window doubles as a keyboard tester.
 *
 * Keys typed with the window active go through the main window
 * (zxs_window_key). FIXED SIZE, FLOATING, hidden at startup, a hidden-not-
 * destroyed singleton; the size follows the model (the style's layout).
 *
 * MAP MODE: Map arms a two-step rebind -- click a key to pick its target,
 * then press a host key or a gamepad button. Only single-key caps can be
 * mapped (a Plus key that closes two of the Spectrum's has no one target).
 * Escape cancels; Clear takes the picked key's binding away; Defaults puts
 * every binding back.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "keyboard_window.h"

#include "../help/help_window.h"
#include "../window.h"

#include <math.h>
#include <pango/pangocairo.h>
#include <string.h>

#define U 44.0
#define MARGIN 10
#define MAX_KEYS 128
#define COL_ACCENT ZXSESSION_ACCENT_RGB
#define COL_DARK_INK 0x1E1A14

static GtkWidget *g_window;
static GtkWindow *g_parent;
static zxsession *g_session;
static AdwWindowTitle *g_title;
static GtkWidget *g_area;

static int g_style = -1;
static const zx_keycap *g_caps;
static int g_ncaps;
static float g_lw, g_lh;
static const zx_kbd_part *g_parts;
static int g_nparts;
static guint32 c_body, c_plate, c_key, c_edge, c_text;
static gboolean g_lit[MAX_KEYS];
static int g_hover = -1;
static int g_pressed = -1;

static int g_map_state = -2;            /* -2 idle, -1 armed, >= 0 the target */
static GtkWidget *g_map_button, *g_clear_button, *g_map_hint, *g_show_bindings;
static guint g_capture_timer;
static guint g_swallow_code;
static guint g_info_timer;

static void refresh_all(void);
static void set_map_state(int state);

static int machine_now(void)
{
    int m = zxsession_machine(g_session);
    return m >= 0 && m < ZX_MACHINE_COUNT ? m : ZX_MACHINE_48K;
}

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

static double px_x(double ux) { return MARGIN + ux * U; }
static double px_y(double uy) { return MARGIN + uy * U; }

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

/* ---- text that fits ------------------------------------------------------------ */

/* Text of absolute pixel size px, shrunk until it fits bw (and bh); align 0
 * left, 1 centre, 2 right; vertically centred in bh; "\n" breaks lines.
 * chip != 0 puts a rounded patch of that colour behind it. */
static void fit_text_chip(cairo_t *cr, GtkWidget *w, const char *text, double px, gboolean bold,
                          guint32 colour, double x, double y, double bw, double bh, int align,
                          guint32 chip)
{
    PangoLayout *l;
    PangoFontDescription *fd;
    int tw, th;
    double tx;

    if (!text || !*text || bw < 2)
        return;
    l = gtk_widget_create_pango_layout(w, text);
    fd = pango_font_description_new();
    pango_font_description_set_family(fd, "Sans");
    pango_font_description_set_weight(fd, bold ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL);
    pango_layout_set_alignment(l, align == 0 ? PANGO_ALIGN_LEFT : align == 1 ? PANGO_ALIGN_CENTER
                                                                          : PANGO_ALIGN_RIGHT);
    for (;;) {
        pango_font_description_set_absolute_size(fd, px * PANGO_SCALE);
        pango_layout_set_font_description(l, fd);
        pango_layout_get_pixel_size(l, &tw, &th);
        if ((tw <= bw && th <= bh + 1) || px <= 4.5)
            break;
        px -= 0.5;
    }
    tx = align == 0 ? x : align == 1 ? x + (bw - tw) / 2.0 : x + bw - tw;
    if (chip) {
        rrect(cr, tx - 2, y + (bh - th) / 2.0 - 1, tw + 4, th + 2, 3);
        rgb(cr, chip);
        cairo_fill(cr);
    }
    rgb(cr, colour);
    cairo_move_to(cr, tx, y + (bh - th) / 2.0);
    pango_cairo_show_layout(cr, l);
    cairo_new_path(cr);
    pango_font_description_free(fd);
    g_object_unref(l);
}

static void fit_text(cairo_t *cr, GtkWidget *w, const char *text, double px, gboolean bold,
                     guint32 colour, double x, double y, double bw, double bh, int align)
{
    fit_text_chip(cr, w, text, px, bold, colour, x, y, bw, bh, align, 0);
}

static guint32 window_ink(GtkWidget *w)
{
    GdkRGBA c;
    gtk_widget_get_color(w, &c);
    return ((guint32)(c.red * 255 + 0.5) << 16) | ((guint32)(c.green * 255 + 0.5) << 8) |
           (guint32)(c.blue * 255 + 0.5);
}

/* A legend in its ink; the two chip inks sit on a patch of the other colour. */
static void legend(cairo_t *cr, GtkWidget *w, const char *text, int ink, double px,
                   gboolean bold, double x, double y, double bw, double bh, int align,
                   gboolean lit, guint32 lit_ink)
{
    guint32 chip = 0;
    if (!text || !*text)
        return;
    if (ink == ZX_INK_BLACK_ON_WHITE)
        chip = 0xF2F2EE;
    else if (ink == ZX_INK_WHITE_ON_BLACK)
        chip = 0x101010;
    fit_text_chip(cr, w, text, px, bold, lit && !chip ? lit_ink : zx_ink_rgb(g_style, ink),
                  x, y, bw, bh, align, chip);
}

/* A digit key's graphic block: a small square with the quarters that are ink. */
static void draw_block(cairo_t *cr, int block, double x, double y, double s, guint32 col)
{
    rgb(cr, col);
    if (block & ZX_BLOCK_EMPTY) {
        cairo_set_line_width(cr, 1);
        cairo_rectangle(cr, x + 0.5, y + 0.5, s - 1, s - 1);
        cairo_stroke(cr);
        return;
    }
    if (block & ZX_BLOCK_TL) cairo_rectangle(cr, x, y, s / 2, s / 2);
    if (block & ZX_BLOCK_TR) cairo_rectangle(cr, x + s / 2, y, s / 2, s / 2);
    if (block & ZX_BLOCK_BL) cairo_rectangle(cr, x, y + s / 2, s / 2, s / 2);
    if (block & ZX_BLOCK_BR) cairo_rectangle(cr, x + s / 2, y + s / 2, s / 2, s / 2);
    cairo_fill(cr);
    cairo_set_line_width(cr, 0.8);
    cairo_rectangle(cr, x + 0.4, y + 0.4, s - 0.8, s - 0.8);
    cairo_stroke(cr);
}

/* ---- drawing -------------------------------------------------------------------- */

typedef struct { gboolean held, selected, dim, hot; } KeyState;

static KeyState key_state(int i)
{
    const zx_keycap *k = &g_caps[i];
    KeyState st;
    const gboolean armed = g_map_state != -2;
    gboolean held = g_lit[i] || g_pressed == i;
    if (k->join >= 0 && k->join < g_ncaps)
        held = held || g_lit[k->join] || g_pressed == k->join;
    st.held = held;
    st.selected = g_map_state >= 0 && k->target2 < 0 && k->target == g_map_state;
    st.dim = armed && (k->target2 >= 0 || (g_map_state >= 0 && !st.selected));
    st.hot = (g_hover == i || (k->join >= 0 && g_hover == k->join)) && !st.held;
    return st;
}

static void set_rgb_stop(cairo_pattern_t *g, double off, guint32 c)
{
    cairo_pattern_add_color_stop_rgb(g, off, ((c >> 16) & 0xFF) / 255.0,
                                     ((c >> 8) & 0xFF) / 255.0, (c & 0xFF) / 255.0);
}

/* The plate legends that sit outside a key (the 48K's): above and below, with
 * the digit row's colour name over its function word. */
static void plate_legends(cairo_t *cr, GtkWidget *wd, const zx_keycap *k, double x, double y,
                          double w, double h)
{
    const double row = U * 0.30;
    double ay = y - row - 1;
    if (k->above && *k->above) {
        legend(cr, wd, k->above, k->above_ink, 8.5, TRUE, x - 1, ay, w + 2, row, 1, FALSE, 0);
        ay -= row;
    }
    if (k->colour && *k->colour)
        legend(cr, wd, k->colour, k->colour_ink, 8.5, TRUE, x - 1, ay, w + 2, row, 1, FALSE, 0);
    if (k->below && *k->below)
        legend(cr, wd, k->below, k->below_ink, 8.5, TRUE, x - 1, y + h + 2, w + 2, row, 1, FALSE, 0);
}

static void draw_key(cairo_t *cr, GtkWidget *wd, int i, KeyState st)
{
    const zx_keycap *k = &g_caps[i];
    const zx_keycap *other = k->join >= 0 && k->join < g_ncaps ? &g_caps[k->join] : NULL;
    double x, y, w, h;
    const gboolean lit = st.held || st.selected;
    const gboolean rubber = g_style == ZX_KBD_RUBBER;
    const double lift = lit ? 1 : 3;
    const double oy = lit ? 2 : 0;
    const double pad = 3;
    guint32 face = c_key, ink = c_text;
    char bound[40] = "";
    const zx_keycap *rects[2];
    int nr, r;

    /* the two caps of one key (the L-shaped ENTER) are drawn once, as a union */
    if (other && k->join < i)
        return;
    rects[0] = k;
    rects[1] = other;
    nr = other ? 2 : 1;

    if (rubber)
        plate_legends(cr, wd, k, px_x(k->x), px_y(k->y), k->w * U, k->h * U);

    if (lit) {
        face = COL_ACCENT;
        ink = COL_DARK_INK;
    } else if (st.hot) {
        face = mix(c_key, 0xFFFFFF, 0.14);
    }
    /* edge pass: every rect grown a pixel in the edge colour, then the faces
     * over them, so the outline runs around the union and not between */
    for (r = 0; r < nr; r++) {
        const zx_keycap *q = rects[r];
        const double qx = px_x(q->x), qy = px_y(q->y), qw = q->w * U, qh = q->h * U;
        const double eh = other && q->y < other->y ? (other->y - q->y) * U + 4 : qh;
        rrect(cr, qx - 1, qy + 1, qw + 2, eh, rubber ? 7 : 4);
        rgb(cr, mix(c_edge, 0x000000, 0.4));
        cairo_fill(cr);
    }
    for (r = 0; r < nr; r++) {
        const zx_keycap *q = rects[r];
        const double qx = px_x(q->x), qy = px_y(q->y), qw = q->w * U, qh = q->h * U;
        const double fh = other && q->y < other->y ? (other->y - q->y) * U + 4 : qh - lift;
        cairo_pattern_t *g = cairo_pattern_create_linear(0, qy, 0, qy + fh);
        set_rgb_stop(g, 0, other ? face : mix(face, 0xFFFFFF, 0.14));
        set_rgb_stop(g, 0.5, face);
        set_rgb_stop(g, 1, face);
        rrect(cr, qx, qy + oy, qw, fh, rubber ? 7 : 4);
        cairo_set_source(cr, g);
        if (other) {
            cairo_fill(cr);
        } else {
            cairo_fill_preserve(cr);
            rgb(cr, c_edge);
            cairo_set_line_width(cr, 1);
            cairo_stroke(cr);
        }
        cairo_pattern_destroy(g);
    }
    /* the legends go on the cap that has them (ENTER in the foot) */
    if (other && (!k->main || !*k->main))
        k = other;
    x = px_x(k->x); y = px_y(k->y); w = k->w * U; h = k->h * U;
    if (k->stacked && !lit) {
        /* the dish the main legends sit in */
        rrect(cr, x + 3, y + h * 0.40, w - 6, h * 0.52, 7);
        rgb(cr, mix(c_key, 0x000000, 0.22));
        cairo_fill(cr);
    }

    if (showing_bindings() && k->target2 < 0) {
        zx_binding b = zxsession_binding_get(g_session, k->target);
        if (b.keysym) legend_name(b.keysym, bound, sizeof bound);
        else g_snprintf(bound, sizeof bound, "\xe2\x80\x94");
    }
    if (bound[0]) {
        fit_text(cr, wd, bound, 12, TRUE, ink, x + pad, y + oy, w - 2 * pad, h - lift, 1);
    } else if (rubber) {
        const gboolean two_line = k->main && strchr(k->main, '\n');
        const gboolean wide = two_line || (k->main && strlen(k->main) > 2);
        /* the character, top left (the shifts' own colour) */
        legend(cr, wd, k->main, k->main_ink, wide ? 10 : 16, TRUE, x + pad, y + oy + 2,
               w * (k->symbol && *k->symbol ? 0.55 : 1.0) - 2 * pad, h * (two_line ? 0.9 : 0.55),
               (k->symbol && *k->symbol) || !wide ? 0 : 1, lit, ink);
        /* the SYMBOL SHIFT legend, top right, red */
        /* on a digit key the block takes the top right: the symbol drops below it */
        legend(cr, wd, k->symbol, k->symbol_ink, 10, TRUE, x + w * 0.42,
               y + oy + (k->block ? h * 0.38 : 2), w * 0.58 - pad, h * 0.40, 2, lit, ink);
        if (k->block)
            draw_block(cr, k->block, x + w - 11, y + oy + 4, 7, lit ? ink : c_text);
        /* the K-mode keyword, along the bottom */
        if (!(k->block && k->keyword && !*k->keyword))
            fit_text(cr, wd, k->keyword, 8, FALSE, ink, x + pad, y + oy + h * 0.60,
                     w - 2 * pad, h * 0.32, 1);
    } else if (k->stacked) {
        /* Plus / 128: colour, above and below as lines on the key's top part,
         * keyword / symbol / main in the dish */
        const double line = h * 0.15;
        double ly = y + oy + 2;
        if (k->colour && *k->colour) {
            legend(cr, wd, k->colour, k->colour_ink, 7, TRUE, x + pad, ly, w - 2 * pad, line, 1, lit, ink);
            ly += line;
        }
        if (k->above && *k->above) {
            legend(cr, wd, k->above, k->above_ink, 7, TRUE, x + pad, ly, w - 2 * pad, line, 1, lit, ink);
            ly += line;
        }
        if (k->below && *k->below)
            legend(cr, wd, k->below, k->below_ink, 7, TRUE, x + pad, ly, w - 2 * pad, line, 1, lit, ink);
        if (k->block)
            draw_block(cr, k->block, x + 6, y + oy + h * 0.44, 6, lit ? ink : c_text);
        fit_text(cr, wd, k->keyword, 6.5, FALSE, ink, x + 6, y + oy + h * 0.42, w * 0.5, h * 0.2, 0);
        legend(cr, wd, k->symbol, k->symbol_ink, 8, TRUE, x + w * 0.5, y + oy + h * 0.44,
               w * 0.5 - 6, h * 0.24, 2, lit, ink);
        legend(cr, wd, k->main, k->main_ink, 12, TRUE, x + pad, y + oy + h * 0.60, w - 2 * pad,
               h * 0.34, 1, lit, ink);
    } else {
        /* the Amstrad keys: the character large and low, the symbol small at
         * the upper left, a keyword (RUN, LOAD, CODE) at the upper right */
        const gboolean wordy = k->main && (strlen(k->main) > 2 || strchr(k->main, '\n'));
        legend(cr, wd, k->symbol, k->symbol_ink, 8, TRUE, x + pad, y + oy + 2, w * 0.5 - pad,
               h * 0.32, 0, lit, ink);
        legend(cr, wd, k->keyword, ZX_INK_TEXT, 7, FALSE, x + w * 0.4, y + oy + 2, w * 0.6 - pad,
               h * 0.32, 2, lit, ink);
        legend(cr, wd, k->main, k->main_ink, wordy ? 9 : 15, TRUE, x + pad,
               y + oy + (wordy ? h * 0.12 : h * 0.30), w - 2 * pad, h * (wordy ? 0.72 : 0.62), 1,
               lit, ink);
    }
    if (st.selected) {
        rrect(cr, x - 1.5, y - 1.5, w + 3, h + 3, 8);
        rgb(cr, COL_ACCENT);
        cairo_set_line_width(cr, 2.5);
        cairo_stroke(cr);
    }
}

static void draw_rainbow_part(cairo_t *cr, const zx_kbd_part *p)
{
    static const guint32 cols[4] = { ZX_SKIN_RAINBOW_RED, ZX_SKIN_RAINBOW_YELLOW,
                                     ZX_SKIN_RAINBOW_GREEN, ZX_SKIN_RAINBOW_CYAN };
    const double x = px_x(p->x), y = px_y(p->y), w = p->w * U, h = p->h * U, lean = p->lean * U;
    const double bw = w / 4;
    int i;
    for (i = 0; i < 4; i++) {
        cairo_move_to(cr, x + i * bw + lean, y);
        cairo_line_to(cr, x + (i + 1) * bw + lean, y);
        cairo_line_to(cr, x + (i + 1) * bw, y + h);
        cairo_line_to(cr, x + i * bw, y + h);
        cairo_close_path(cr);
        rgb(cr, cols[i]);
        cairo_fill(cr);
    }
}

static void draw_keyboard(GtkDrawingArea *area, cairo_t *cr, int w, int h, gpointer ud)
{
    GtkWidget *widget = GTK_WIDGET(area);
    int i, nbody = 0;
    (void)ud; (void)w; (void)h;

    if (!g_caps)
        return;
    for (i = 0; i < g_nparts; i++) {
        const zx_kbd_part *p = &g_parts[i];
        const double x = px_x(p->x), y = px_y(p->y), pw = p->w * U, ph = p->h * U;
        if (p->kind == 0) {
            const guint32 col = nbody == 0 ? c_body : c_plate;
            cairo_pattern_t *g = cairo_pattern_create_linear(0, y, 0, y + ph);
            set_rgb_stop(g, 0, mix(col, 0xFFFFFF, 0.06));
            set_rgb_stop(g, 1, col);
            rrect(cr, x, y, pw, ph, nbody == 0 ? 12 : 8);
            cairo_set_source(cr, g);
            cairo_fill_preserve(cr);
            cairo_pattern_destroy(g);
            rgb(cr, mix(col, 0x000000, 0.4));
            cairo_set_line_width(cr, 1.5);
            cairo_stroke(cr);
            nbody++;
        } else if (p->kind == 1) {
            fit_text(cr, widget, p->label, fmin(ph * 0.7, 22), TRUE, c_text, x, y, pw, ph, 0);
        } else if (p->kind == 3) {
            /* clipped to the body */
            cairo_save(cr);
            rrect(cr, px_x(g_parts[0].x), px_y(g_parts[0].y), g_parts[0].w * U,
                  g_parts[0].h * U, 12);
            cairo_clip(cr);
            draw_rainbow_part(cr, p);
            cairo_restore(cr);
        } else {
            fit_text(cr, widget, p->label, 13, TRUE, window_ink(widget), x, y, pw, ph, 1);
        }
    }
    for (i = 0; i < g_ncaps; i++) {
        const KeyState st = key_state(i);
        if (st.dim) cairo_push_group(cr);
        draw_key(cr, widget, i, st);
        if (st.dim) {
            cairo_pop_group_to_source(cr);
            cairo_paint_with_alpha(cr, 0.4);
        }
    }
}

/* ---- layout ---------------------------------------------------------------------- */

static void load_layout(void)
{
    g_style = zx_keyboard_style_for(machine_now());
    g_caps = zxsession_keyboard_layout(g_style, &g_ncaps, &g_lw, &g_lh);
    if (g_ncaps > MAX_KEYS) g_ncaps = MAX_KEYS;
    g_parts = zxsession_keyboard_parts(g_style, &g_nparts);
    zx_keyboard_colours(g_style, &c_body, &c_plate, &c_key, &c_edge, &c_text);
    memset(g_lit, 0, sizeof g_lit);
    g_hover = g_pressed = -1;
}

static int area_width(void)  { return (int)(2 * MARGIN + g_lw * U + 0.5); }
static int area_height(void) { return (int)(2 * MARGIN + g_lh * U + 0.5); }

/* ---- pointer ----------------------------------------------------------------------- */

static int key_hit(double x, double y)
{
    return zxsession_keyboard_hit(g_style, (float)((x - MARGIN) / U), (float)((y - MARGIN) / U));
}

static void mouse_release(void)
{
    if (g_pressed >= 0) {
        const int i = g_pressed;
        g_pressed = -1;
        zxsession_keycap_press(g_session, &g_caps[i], 0);
    }
    if (g_area) gtk_widget_queue_draw(g_area);
}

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

static gboolean capture_tick(gpointer d)
{
    int button;
    (void)d;
    if (g_map_state < 0) { g_capture_timer = 0; return G_SOURCE_REMOVE; }
    if (zxsession_gamepad_capture_poll(g_session, &button)) {
        char stolen[128];
        zxsession_binding_set_button(g_session, g_map_state, button, stolen, sizeof stolen);
        g_capture_timer = 0;
        set_map_state(-1);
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
                           "Press keys with the mouse. Map rebinds one.");
    } else if (state == -1) {
        stop_capture();
        gtk_button_set_label(GTK_BUTTON(g_map_button), "Done");
        gtk_widget_add_css_class(g_map_button, "zxs-accent");
        gtk_label_set_text(GTK_LABEL(g_map_hint), "Click a key to remap it");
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

static void on_begin(GtkGestureDrag *g, double x, double y, gpointer ud)
{
    const guint button = gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(g));
    const int i = key_hit(x, y);
    (void)ud;

    if (i < 0 || button != GDK_BUTTON_PRIMARY)
        return;
    if (g_map_state != -2) {
        if (g_caps[i].target2 < 0)
            set_map_state(g_caps[i].target);
        else
            gtk_label_set_text(GTK_LABEL(g_map_hint),
                               "That key closes two of the Spectrum's: map the single keys");
        return;
    }
    mouse_release();
    g_pressed = i;
    zxsession_keycap_press(g_session, &g_caps[i], 1);
    gtk_widget_queue_draw(g_area);
}

static void on_end(GtkGestureDrag *g, double ox, double oy, gpointer ud)
{
    (void)g; (void)ox; (void)oy; (void)ud;
    mouse_release();
}

static void on_cancel(GtkGesture *g, GdkEventSequence *seq, gpointer ud)
{
    (void)g; (void)seq; (void)ud;
    mouse_release();
}

static void on_motion(GtkEventControllerMotion *c, double x, double y, gpointer ud)
{
    const int i = key_hit(x, y);
    (void)c; (void)ud;
    if (g_pressed >= 0 && i != g_pressed)
        mouse_release();
    if (i != g_hover) {
        g_hover = i;
        gtk_widget_queue_draw(g_area);
    }
}

static void on_leave(GtkEventControllerMotion *c, gpointer ud)
{
    (void)c; (void)ud;
    if (g_pressed >= 0)
        mouse_release();
    if (g_hover >= 0) {
        g_hover = -1;
        gtk_widget_queue_draw(g_area);
    }
}

static gboolean on_tooltip(GtkWidget *w, int x, int y, gboolean kbd, GtkTooltip *tip, gpointer ud)
{
    const int i = kbd ? -1 : key_hit(x, y);
    char text[300], key[32] = "";
    zx_binding b;
    (void)w; (void)ud;
    if (i < 0 || g_caps[i].target2 >= 0) return FALSE;
    b = zxsession_binding_get(g_session, g_caps[i].target);
    if (b.keysym)
        zxsession_keysym_name(b.keysym, key, sizeof key);
    g_snprintf(text, sizeof text, "%s\nKeyboard: %s    Gamepad: %s",
               zx_target_name(g_caps[i].target), key[0] ? key : "none",
               b.button != ZX_PAD_BTN_NONE ? zx_pad_button_name(b.button) : "none");
    gtk_tooltip_set_text(tip, text);
    return TRUE;
}

static void refresh_all(void)
{
    if (g_area) gtk_widget_queue_draw(g_area);
}

/* Every frame while on screen: what the machine sees held, in the accent; the
 * layout again when the model changes. */
static gboolean frame_tick(GtkWidget *widget, GdkFrameClock *clock, gpointer d)
{
    gboolean changed = FALSE;
    int i;
    (void)clock; (void)d;

    if (zx_keyboard_style_for(machine_now()) != g_style) {
        mouse_release();
        load_layout();
        gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(g_area), area_width());
        gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(g_area), area_height());
        changed = TRUE;
    }
    for (i = 0; i < g_ncaps; i++) {
        const zx_keycap *k = &g_caps[i];
        const gboolean on = zxsession_target_held(g_session, k->target) != 0 ||
                            (k->target2 >= 0 && zxsession_target_held(g_session, k->target2) != 0);
        if (on != g_lit[i]) {
            g_lit[i] = on;
            changed = TRUE;
        }
    }
    if (changed)
        gtk_widget_queue_draw(widget);
    return G_SOURCE_CONTINUE;
}

static gboolean info_tick(gpointer d)
{
    (void)d;
    if (g_window && gtk_widget_get_visible(g_window))
        adw_window_title_set_subtitle(g_title, zx_machine_name(machine_now()));
    return G_SOURCE_CONTINUE;
}

/* ---- keyboard ------------------------------------------------------------------- */

static gboolean on_key(guint keyval, guint code, GdkModifierType st, gboolean down)
{
    GtkWidget *focus = gtk_root_get_focus(GTK_ROOT(g_window));
    if (focus && gtk_widget_get_ancestor(focus, GTK_TYPE_POPOVER))
        return FALSE;

    if (g_swallow_code && code == g_swallow_code) {
        if (!down) g_swallow_code = 0;
        return TRUE;
    }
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
            return TRUE;
        keysym = code >= 8 ? zxsession_keysym_from_evdev(code - 8) : 0;
        if (!keysym) keysym = gdk_keyval_to_lower(keyval);
        zxsession_binding_set_key(g_session, g_map_state, keysym, stolen, sizeof stolen);
        zxsession_keysym_name(keysym, name, sizeof name);
        g_swallow_code = code;
        set_map_state(-1);
        say_bound(name, stolen);
        return TRUE;
    }
    if (!g_parent) return FALSE;
    return zxs_window_key(ZXS_WINDOW(g_parent), keyval, code, st, down);
}

static gboolean on_key_pressed(GtkEventControllerKey *c, guint keyval, guint code,
                               GdkModifierType st, gpointer d)
{
    (void)c; (void)d;
    return on_key(keyval, code, st, TRUE);
}

static void on_key_released(GtkEventControllerKey *c, guint keyval, guint code,
                            GdkModifierType st, gpointer d)
{
    (void)c; (void)d;
    on_key(keyval, code, st, FALSE);
}

static void on_focus_leave(GtkEventControllerFocus *c, gpointer d)
{
    (void)c; (void)d;
    mouse_release();
    if (g_parent)
        zxs_window_release_keys(ZXS_WINDOW(g_parent));
    g_swallow_code = 0;
}

static void on_active_changed(GObject *o, GParamSpec *ps, gpointer d)
{
    (void)ps; (void)d;
    if (!gtk_window_is_active(GTK_WINDOW(o)))
        mouse_release();
}

/* ---- the window ----------------------------------------------------------------- */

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
    zxsession_set_int(g_session, "keyboard_show_bindings", gtk_check_button_get_active(b) ? 1 : 0);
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

static void on_window_map(GtkWidget *w, gpointer d)
{
    (void)w; (void)d;
    if (!g_info_timer) g_info_timer = g_timeout_add(500, info_tick, NULL);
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
    g_area = NULL;
    g_window = NULL;
    g_style = -1;
    g_map_state = -2;
    g_hover = g_pressed = -1;
}

static void build_window(GtkWindow *parent)
{
    GtkWidget *root, *maprow, *toolbar, *header, *defaults;
    GtkEventController *keys, *focus, *motion;
    GtkGesture *drag;

    zxs_install_accent_css();
    load_layout();

    g_window = adw_window_new();
    gtk_window_set_title(GTK_WINDOW(g_window), "Keyboard");
    if (parent) {
        gtk_window_set_transient_for(GTK_WINDOW(g_window), parent);
        gtk_window_set_application(GTK_WINDOW(g_window), gtk_window_get_application(parent));
    }
    gtk_window_set_destroy_with_parent(GTK_WINDOW(g_window), TRUE);
    gtk_window_set_resizable(GTK_WINDOW(g_window), FALSE);
    g_signal_connect(g_window, "close-request", G_CALLBACK(on_close), NULL);
    g_signal_connect(g_window, "destroy", G_CALLBACK(on_destroy), NULL);
    g_signal_connect(g_window, "notify::is-active", G_CALLBACK(on_active_changed), NULL);

    g_area = gtk_drawing_area_new();
    gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(g_area), area_width());
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(g_area), area_height());
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(g_area), draw_keyboard, NULL, NULL);
    gtk_widget_set_halign(g_area, GTK_ALIGN_CENTER);
    gtk_widget_set_focusable(g_area, FALSE);
    gtk_widget_set_has_tooltip(g_area, TRUE);
    g_signal_connect(g_area, "query-tooltip", G_CALLBACK(on_tooltip), NULL);
    drag = gtk_gesture_drag_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(drag), 0);
    g_signal_connect(drag, "drag-begin", G_CALLBACK(on_begin), NULL);
    g_signal_connect(drag, "drag-end", G_CALLBACK(on_end), NULL);
    g_signal_connect(drag, "cancel", G_CALLBACK(on_cancel), NULL);
    gtk_widget_add_controller(g_area, GTK_EVENT_CONTROLLER(drag));
    motion = gtk_event_controller_motion_new();
    g_signal_connect(motion, "motion", G_CALLBACK(on_motion), NULL);
    g_signal_connect(motion, "leave", G_CALLBACK(on_leave), NULL);
    gtk_widget_add_controller(g_area, motion);
    gtk_widget_add_tick_callback(g_area, frame_tick, NULL, NULL);

    root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_top(root, 12);
    gtk_widget_set_margin_bottom(root, 12);
    gtk_widget_set_margin_start(root, 12);
    gtk_widget_set_margin_end(root, 12);
    gtk_box_append(GTK_BOX(root), g_area);

    maprow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    g_map_button = gtk_button_new_with_label("Map");
    gtk_widget_set_size_request(g_map_button, 72, -1);
    gtk_widget_set_focus_on_click(g_map_button, FALSE);
    g_signal_connect(g_map_button, "clicked", G_CALLBACK(on_map_clicked), NULL);
    g_clear_button = gtk_button_new_with_label("Clear");
    gtk_widget_set_focus_on_click(g_clear_button, FALSE);
    gtk_widget_set_tooltip_text(g_clear_button, "Take the picked key's host key and gamepad button away");
    g_signal_connect(g_clear_button, "clicked", G_CALLBACK(on_clear_clicked), NULL);
    defaults = gtk_button_new_with_label("Defaults");
    gtk_widget_set_focus_on_click(defaults, FALSE);
    g_signal_connect(defaults, "clicked", G_CALLBACK(on_defaults_clicked), NULL);
    g_show_bindings = gtk_check_button_new_with_label("Show bindings");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(g_show_bindings),
        zxsession_get_int(g_session, "keyboard_show_bindings", 0) > 0);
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
    gtk_label_set_ellipsize(GTK_LABEL(g_map_hint), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(g_map_hint), 1);
    gtk_box_append(GTK_BOX(root), g_map_hint);

    header = adw_header_bar_new();
    g_title = ADW_WINDOW_TITLE(adw_window_title_new("Keyboard", ""));
    adw_header_bar_set_title_widget(ADW_HEADER_BAR(header), GTK_WIDGET(g_title));
    adw_header_bar_pack_end(ADW_HEADER_BAR(header), zxs_help_button("keyboard"));
    zxs_help_set_context(GTK_WINDOW(g_window), "keyboard");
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

void zxs_keyboard_show(GtkWindow *parent, zxsession *session)
{
    ensure_window(parent, session);
    gtk_window_present(GTK_WINDOW(g_window));
}

void zxs_keyboard_toggle(GtkWindow *parent, zxsession *session)
{
    ensure_window(parent, session);
    if (gtk_widget_get_visible(g_window))
        hide_window();
    else
        gtk_window_present(GTK_WINDOW(g_window));
}

gboolean zxs_keyboard_visible(void)
{
    return g_window && gtk_widget_get_visible(g_window);
}
