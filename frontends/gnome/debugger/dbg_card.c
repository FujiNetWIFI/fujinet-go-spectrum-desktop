/*
 * The debugger's Card & I/O tab and its Sound tab.
 *
 *   Card & I/O  the FujiNet card in the edge connector (its mode, window and
 *               pages, settings, mailbox, SpectraNet's W5100 sockets), the
 *               paging ports ($7FFD, $1FFD), the keyboard as the 8 x 5 matrix
 *               with the half-rows the last read selected, the joysticks, the
 *               tape, and every port access with the PC that made it.
 *   Sound       the AY's sixteen registers and the three tones, the noise and
 *               the beeper, and the sound-port accesses ($FE, $FFFD, $BFFD)
 *               as a timeline.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "dbg_common.h"

#include <string.h>

#define IO_MAX 400
#define CELL_W 112
#define CELL_H 22
#define LABEL_W 56

struct DbgCard {
    zxsession *session;
    zxdebug *dbg;
    zxdebug_io io;
    zxdebug_card card;

    GtkWidget *matrix;
    GtkLabel *card_text, *io_text, *sound_text;
    GtkWidget *meter;
    GtkTextView *io_log, *snd_log;
    int last_io_count, last_snd_count;
    uint64_t last_io_sig, last_snd_sig;
};

/* What a port is, for the logs. */
static const char *io_name(unsigned p)
{
    if (p == 0xFFFD || (p & 0xC002) == 0xC000) return "AY register select";
    if (p == 0xBFFD || (p & 0xC002) == 0x8000) return "AY data";
    if (p == 0x7FFD || (p & 0xC002) == 0x4000) return "128K paging $7FFD";
    if (p == 0x1FFD || (p & 0xF002) == 0x1000) return "+2A/+3 paging $1FFD";
    if (p == 0x2FFD || p == 0x3FFD) return "+3 disk controller";
    if (p == 0xFB) return "ZX Printer";
    if (p == 0x1F) return "Kempston joystick";
    if (!(p & 1)) return "ULA $FE (border, MIC, EAR, keyboard)";
    if ((p & 0xFF) == 0x3B) return "card / SpectraNet";
    return "";
}

/* ---- the keyboard matrix ---------------------------------------------------------- */

static void draw_matrix(GtkDrawingArea *area, cairo_t *cr, int width, int height, gpointer ud)
{
    DbgCard *c = ud;
    GtkWidget *wg = GTK_WIDGET(area);
    int row, col;
    (void)width; (void)height;

    for (row = 0; row < ZX_KEY_ROWS; row++) {
        const gboolean selected = !((c->io.last_fe_high >> row) & 1);
        char t[8];
        const double y = row * (CELL_H + 3);
        g_snprintf(t, sizeof t, "row %d", row);
        dbg_set_fg(cr, wg, selected ? 1.0 : 0.6);
        dbg_draw_text(cr, wg, t, 0, y + 3, TRUE, 12);
        for (col = 0; col < ZX_KEY_COLS; col++) {
            const char *name = zx_key_name(row, col);
            const gboolean down = (c->io.matrix[row] >> col) & 1;
            const double x = LABEL_W + col * (CELL_W + 3);
            cairo_rectangle(cr, x + 0.5, y + 0.5, CELL_W - 1, CELL_H - 1);
            if (down) {
                dbg_set_rgb(cr, ZXSESSION_ACCENT_RGB, 1.0);
                cairo_fill_preserve(cr);
            }
            dbg_set_fg(cr, wg, selected ? 0.8 : 0.25);
            cairo_set_line_width(cr, selected ? 1.5 : 1);
            cairo_stroke(cr);
            if (name) {
                if (down) dbg_set_rgb(cr, 0x1E1A14, 1.0);
                else dbg_set_fg(cr, wg, 0.85);
                dbg_draw_centred(cr, wg, name, x, y, CELL_W, CELL_H, FALSE);
            }
        }
    }
}

/* ---- the logs ------------------------------------------------------------------------ */

static void log_line(GString *s, const zxdebug_io_event *e)
{
    g_string_append_printf(s, "frame %-6u  pc $%04X  %-5s $%04X = $%02X  %s\n", e->frame, e->pc,
                           e->is_write ? "write" : "read", e->port, e->value, io_name(e->port));
}

static void refresh_log(DbgCard *c, GtkTextView *view, gboolean sound, int *last_count,
                        uint64_t *last_sig)
{
    static zxdebug_io_event ev[IO_MAX];
    GString *s;
    uint64_t sig;
    const int n = zxdebug_io_events(c->dbg, ev, IO_MAX);
    int i, shown = 0;

    sig = n ? ev[n - 1].cycle ^ ((uint64_t)n << 48) : 0;
    if (n == *last_count && sig == *last_sig)
        return;
    *last_count = n;
    *last_sig = sig;
    s = g_string_new(NULL);
    for (i = 0; i < n; i++) {
        const unsigned a = ev[i].port;
        if (sound && !(ev[i].is_write && (!(a & 1) || (a & 0xC002) == 0xC000 ||
                                           (a & 0xC002) == 0x8000)))
            continue;
        log_line(s, &ev[i]);
        shown++;
    }
    if (!shown)
        g_string_append(s, sound ? "(no sound-port writes since the debugger attached)\n"
                                 : "(no port accesses since the debugger attached)\n");
    dbg_log_note_reader(view);
    dbg_set_text_follow(view, s->str, dbg_log_following(view));
    g_string_free(s, TRUE);
}

static void on_io_clear(GtkButton *b, gpointer ud)
{
    DbgCard *c = ud;
    (void)b;
    zxdebug_io_events_clear(c->dbg);
    c->last_io_count = c->last_snd_count = -1;
    refresh_log(c, c->io_log, FALSE, &c->last_io_count, &c->last_io_sig);
}

/* ---- refresh ------------------------------------------------------------------------- */

void dbg_card_refresh(DbgCard *c, gboolean live)
{
    static char text[3000];
    const zxdebug_card *d;
    const zxdebug_io *i;
    int len = 0, k;
    (void)live;

    zxdebug_io_get(c->dbg, &c->io);
    zxdebug_card_get(c->dbg, &c->card);
    d = &c->card;
    i = &c->io;
    gtk_widget_queue_draw(c->matrix);

    if (!d->present) {
        gtk_label_set_text(c->card_text, "No FujiNet card in the edge connector "
                                         "(Machine \xe2\x96\xb8 Card).");
    } else {
        len += g_snprintf(text + len, sizeof text - len,
            "Mode        %s%s   link %s   window %s%s   card thinks %s\n"
            "Slots       %02X %02X %02X %02X   (4K pages of the window)\n"
            "Settings    $%02X   %% statements %s   ZX Printer %s   Kempston port %s   DE9 $%02X\n"
            "NMI         %s   48 BASIC in place %s\n"
            "Mailbox     ack %02X   status %02X   err %02X   boot state %02X   boot %d%%\n",
            zx_card_mode_name(d->mode), d->cartridge ? " (a cartridge)" : "",
            d->link_up ? "up" : "down", d->paged ? "in" : "out",
            d->all_ram ? " (all-RAM paging: off the bus)" : "",
            d->model == 1 ? "a 48K" : d->model == 2 ? "a 128K" : d->model == 3 ? "a +3" : "?",
            d->slot_page[0], d->slot_page[1], d->slot_page[2], d->slot_page[3],
            d->settings, d->rst8_on ? "on" : "off", d->zxprinter_on ? "on" : "off",
            d->kempston_on ? "on" : "off", d->joystick,
            d->nmi_pending ? "pending" : "idle", d->basic48 ? "yes" : "no",
            d->ackseq, d->status, d->err, d->boot_state, d->boot_pct);
        if (d->mode == ZX_CARD_SPECTRANET) {
            len += g_snprintf(text + len, sizeof text - len,
                "SpectraNet  trap %s at $%04X\n", d->sn_trap_on ? "on" : "off", d->sn_trap_addr);
            for (k = 0; k < 4; k++)
                len += g_snprintf(text + len, sizeof text - len,
                    "  socket %d  SR $%02X   port %u   %u byte%s waiting\n", k, d->sn_sock_sr[k],
                    d->sn_sock_port[k], d->sn_sock_rx[k], d->sn_sock_rx[k] == 1 ? "" : "s");
        }
        gtk_label_set_text(c->card_text, text);
    }

    len = 0;
    len += g_snprintf(text + len, sizeof text - len,
        "ULA $FE     last write $%02X   border %d   MIC %d   EAR %d   last keyboard read high byte $%02X\n",
        i->port_fe, i->port_fe & 7, (i->port_fe >> 3) & 1, (i->port_fe >> 4) & 1, i->last_fe_high);
    if (zx_machine_is_128k(i->machine))
        len += g_snprintf(text + len, sizeof text - len,
            "Paging      $7FFD = $%02X   RAM bank %d at $C000   ROM %d   lock %s\n",
            i->port_7ffd, i->ram_bank, i->rom, i->paging_locked ? "on" : "off");
    if (i->machine == ZX_MACHINE_PLUS2A || i->machine == ZX_MACHINE_PLUS3)
        len += g_snprintf(text + len, sizeof text - len,
            "            $1FFD = $%02X   special (all-RAM) paging %s   disk motor %s\n",
            i->port_1ffd, i->special_paging ? "on" : "off", i->disk_motor ? "on" : "off");
    len += g_snprintf(text + len, sizeof text - len,
        "Joysticks   Kempston $%02X   joystick 1 %s   joystick 2 %s\n"
        "Tape        %s   block %d of %d   traps %s   fast loading %s",
        i->kempston, zx_joytype_name(i->joy_type[0]), zx_joytype_name(i->joy_type[1]),
        !i->tape_loaded ? "none" : i->tape_playing ? "playing" : "loaded",
        i->tape_block + 1, i->tape_blocks, i->tape_traps ? "on" : "off",
        i->fastload ? "on" : "off");
    gtk_label_set_text(c->io_text, text);

    refresh_log(c, c->io_log, FALSE, &c->last_io_count, &c->last_io_sig);
}

void dbg_sound_refresh(DbgCard *c, gboolean live)
{
    char text[1200];
    const zxdebug_io *i;
    int len, k;
    (void)live;

    zxdebug_io_get(c->dbg, &c->io);
    i = &c->io;
    if (!i->has_ay) {
        g_snprintf(text, sizeof text,
            "No AY on this model.\nBeeper       %s   audio %llu samples made",
            i->beeper ? "high" : "low", (unsigned long long)i->audio_samples);
    } else {
        len = g_snprintf(text, sizeof text, "AY registers (selected R%d)\n", i->ay_select);
        for (k = 0; k < 16; k++)
            len += g_snprintf(text + len, sizeof text - len, "R%-2d $%02X%s", k, i->ay[k],
                              k % 8 == 7 ? "\n" : "   ");
        len += g_snprintf(text + len, sizeof text - len,
            "\nTones       A %d Hz   B %d Hz   C %d Hz   noise %d Hz\n"
            "Beeper      %s   audio %llu samples made",
            i->ay_tone_hz[0], i->ay_tone_hz[1], i->ay_tone_hz[2], i->ay_noise_hz,
            i->beeper ? "high" : "low", (unsigned long long)i->audio_samples);
    }
    gtk_label_set_text(c->sound_text, text);
    gtk_level_bar_set_value(GTK_LEVEL_BAR(c->meter), i->has_ay ? (i->ay[8] & 15) : 0);
    refresh_log(c, c->snd_log, TRUE, &c->last_snd_count, &c->last_snd_sig);
}

/* ---- construction -------------------------------------------------------------------- */

static GtkWidget *mono_text(GtkLabel **out)
{
    GtkWidget *l = gtk_label_new("");
    gtk_widget_add_css_class(l, "monospace");
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_label_set_yalign(GTK_LABEL(l), 0);
    gtk_label_set_selectable(GTK_LABEL(l), TRUE);
    gtk_widget_set_focusable(l, FALSE);
    gtk_label_set_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_width_chars(GTK_LABEL(l), 60);
    gtk_label_set_max_width_chars(GTK_LABEL(l), 110);
    *out = GTK_LABEL(l);
    return l;
}

DbgCard *dbg_card_new(zxsession *session, zxdebug *dbg, GtkWidget **card_root,
                      GtkWidget **sound_root)
{
    DbgCard *c = g_new0(DbgCard, 1);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    GtkWidget *sbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    GtkWidget *logrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *clear = gtk_button_new_with_label("Clear");
    GtkWidget *io_scroll, *snd_scroll, *page;

    (void)session;
    c->session = session;
    c->dbg = dbg;
    c->last_io_count = c->last_snd_count = -1;

    c->matrix = gtk_drawing_area_new();
    gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(c->matrix),
                                       LABEL_W + ZX_KEY_COLS * (CELL_W + 3));
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(c->matrix), ZX_KEY_ROWS * (CELL_H + 3));
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(c->matrix), draw_matrix, c, NULL);
    gtk_widget_set_halign(c->matrix, GTK_ALIGN_START);

    io_scroll = dbg_mono_view(&c->io_log, FALSE);
    gtk_text_view_set_wrap_mode(c->io_log, GTK_WRAP_WORD_CHAR);
    dbg_log_make(c->io_log);
    gtk_widget_set_size_request(io_scroll, -1, 150);
    gtk_widget_set_vexpand(io_scroll, FALSE);
    g_signal_connect(clear, "clicked", G_CALLBACK(on_io_clear), c);
    gtk_box_append(GTK_BOX(logrow), dbg_heading("Port accesses"));
    gtk_box_append(GTK_BOX(logrow), clear);

    gtk_box_append(GTK_BOX(box), dbg_heading("FujiNet card"));
    gtk_box_append(GTK_BOX(box), mono_text(&c->card_text));
    gtk_box_append(GTK_BOX(box), dbg_heading("Keyboard matrix (a lit key is down; the half-rows the last read selected are outlined)"));
    gtk_box_append(GTK_BOX(box), c->matrix);
    gtk_box_append(GTK_BOX(box), mono_text(&c->io_text));
    gtk_box_append(GTK_BOX(box), logrow);
    gtk_box_append(GTK_BOX(box), io_scroll);

    c->meter = gtk_level_bar_new_for_interval(0, 15);
    gtk_level_bar_set_mode(GTK_LEVEL_BAR(c->meter), GTK_LEVEL_BAR_MODE_CONTINUOUS);
    gtk_widget_add_css_class(c->meter, "zxs-meter");
    gtk_widget_set_size_request(c->meter, 360, 10);
    gtk_widget_set_halign(c->meter, GTK_ALIGN_START);
    snd_scroll = dbg_mono_view(&c->snd_log, FALSE);
    dbg_log_make(c->snd_log);
    gtk_box_append(GTK_BOX(sbox), dbg_heading("AY and beeper (meter: channel A volume)"));
    gtk_box_append(GTK_BOX(sbox), mono_text(&c->sound_text));
    gtk_box_append(GTK_BOX(sbox), c->meter);
    gtk_box_append(GTK_BOX(sbox), dbg_heading("Sound port writes ($FE, $FFFD, $BFFD)"));
    gtk_box_append(GTK_BOX(sbox), snd_scroll);

    page = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(page), dbg_padded(box));
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(page), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    *card_root = page;
    *sound_root = dbg_padded(sbox);
    return c;
}

void dbg_card_free(DbgCard *c)
{
    g_free(c);
}
