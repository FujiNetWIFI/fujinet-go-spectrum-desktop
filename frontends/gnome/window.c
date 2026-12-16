/*
 * window.c -- the main window: the display, a header bar with the FujiNet |
 * SpectraNet switch, the card's NMI button, Reset and Power Cycle, a menu,
 * a status bar, keyboard capture, the Open / tape / disk dialogs, paste,
 * drops, gamepad hot-plug toasts and the card's status.
 *
 * Keyboard events go to zxsession_key_event with the UNSHIFTED key by
 * position (the hardware keycode through the session's evdev table) and the
 * character the key typed, so Natural mode types what you type and Positional
 * mode follows the keys' places, whatever the layout. App shortcuts are
 * Ctrl+Shift+letter or F-keys: plain Ctrl+letter is SYMBOL SHIFT.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "window.h"

#include "controllers/controllers_window.h"
#include "keyboard/keyboard_window.h"
#include "debugger/dbg_window.h"
#include "display.h"
#include "fujilog.h"
#include "help/help_window.h"
#include "prefs.h"

#include <stdlib.h>
#include <string.h>

struct _ZxsWindow {
    AdwApplicationWindow parent_instance;

    zxsession *session;
    GtkWidget *display;
    GtkWidget *toast_overlay;
    GtkWidget *status;          /* the card's state text */
    GtkWidget *status_dot;
    GtkWidget *model_label;     /* the model's name */
    GtkWidget *mode_label;      /* Natural / Positional */
    GtkWidget *tb_fuji, *tb_sn; /* the FujiNet | SpectraNet switch */
    gulong tb_fuji_id, tb_sn_id;
    GtkWidget *tape_label;
    GtkWidget *paste_label;
    guint status_id;
    guint sysact_id;
    gboolean sysact_down[ZX_SYSACT_COUNT];
    guint8 key_down[512];       /* hardware keycodes held, for the repeat flag */
    unsigned pad_generation;
    gboolean fullscreen;
};

G_DEFINE_FINAL_TYPE(ZxsWindow, zxs_window, ADW_TYPE_APPLICATION_WINDOW)

void zxs_window_toast(ZxsWindow *self, const char *text)
{
    adw_toast_overlay_add_toast(ADW_TOAST_OVERLAY(self->toast_overlay),
                                adw_toast_new(text));
}

/* ---- the accent ------------------------------------------------------------ */

static GtkCssProvider *s_accent_css;

/* The accent moved toward white by t, for text on a dark theme: the
 * aluminium is too dim to read as a thin line there. */
static guint32 tint(guint32 rgb, double t)
{
    guint32 out = 0;
    int s;
    for (s = 16; s >= 0; s -= 8) {
        double c = (rgb >> s) & 0xFF;
        out |= (guint32)(c + (255 - c) * t + 0.5) << s;
    }
    return out;
}

static void load_accent_css(gboolean dark)
{
    char buf[1024];
    /* Dark text sits on the accent everywhere; as a text colour it is
     * only readable lightened on a dark theme, and the darker variant
     * stands in on a light one. */
    g_snprintf(buf, sizeof buf,
        ".zxs-accent { background: #%06x; color: #1e1e1e; }\n"
        ".zxs-accent:hover { background: shade(#%06x, 1.12); }\n"
        ".zxs-accent-text { color: #%06x; font-weight: bold; }\n"
        ".zxs-pill { padding: 1px 8px; border-radius: 9px; font-weight: bold; }\n"
        ".zxs-dot { border-radius: 6px; min-width: 12px; min-height: 12px; }\n"
        ".zxs-dot-on { background: #%06x; }\n"
        ".zxs-dot-off { background: #808080; }\n",
        ZXSESSION_ACCENT_RGB, ZXSESSION_ACCENT_RGB,
        dark ? tint(ZXSESSION_ACCENT_RGB, 0.4) : ZXSESSION_ACCENT_DARK_RGB,
        ZXSESSION_ACCENT_RGB);
    gtk_css_provider_load_from_string(s_accent_css, buf);
}

static void on_dark_changed(AdwStyleManager *sm, GParamSpec *ps, gpointer ud)
{
    (void)ps; (void)ud;
    load_accent_css(adw_style_manager_get_dark(sm));
}

void zxs_install_accent_css(void)
{
    AdwStyleManager *sm = adw_style_manager_get_default();
    if (s_accent_css)
        return;
    s_accent_css = gtk_css_provider_new();
    load_accent_css(adw_style_manager_get_dark(sm));
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(s_accent_css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_signal_connect(sm, "notify::dark", G_CALLBACK(on_dark_changed), NULL);
}

/* ---- input ---------------------------------------------------------------- */

/* The key by position: the hardware key first (evdev through the session's
 * table); a keyval only for keys it has no entry for. */
static guint32 keysym_of(guint keyval, guint keycode)
{
    guint32 k = keycode >= 8 ? zxsession_keysym_from_evdev(keycode - 8) : 0;
    return k ? k : gdk_keyval_to_lower(keyval);
}

/* The character the key typed, 0 for none (control characters are named by
 * their keysym, never by a character). */
static guint32 unicode_of(guint keyval)
{
    guint32 u = gdk_keyval_to_unicode(keyval);
    return (u < 0x20 || u == 0x7f) ? 0 : u;
}

static unsigned mods_of(GdkModifierType state)
{
    unsigned m = 0;
    if (state & GDK_SHIFT_MASK)   m |= ZX_MOD_SHIFT;
    if (state & GDK_CONTROL_MASK) m |= ZX_MOD_CTRL;
    if (state & GDK_ALT_MASK)     m |= ZX_MOD_ALT;
    if (state & GDK_META_MASK)    m |= ZX_MOD_META;
    return m;
}

static void restart_session(ZxsWindow *self);

void zxs_window_run_sysaction(ZxsWindow *self, int sa)
{
    switch (sa) {
    case ZX_SYSACT_POWER_CYCLE:
        restart_session(self);
        break;
    case ZX_SYSACT_DEBUG_STOP:
        /* the debugger window attaches, which stops the machine */
        zxs_debugger_show(GTK_WINDOW(self), self->session);
        break;
    default:
        /* reset, the card's button and switch, tape play: the session's */
        zxsession_sysaction(self->session, sa);
        break;
    }
}

/* An open dialog (Preferences, About, an alert) or menu has the keyboard:
 * Escape closes it and the arrows and Return move through it, instead of
 * driving the machine. The key capture sits on the window, ahead of them. */
static gboolean ui_has_keyboard(ZxsWindow *self)
{
    GtkWidget *focus = gtk_root_get_focus(GTK_ROOT(self));
    if (adw_application_window_get_visible_dialog(ADW_APPLICATION_WINDOW(self)))
        return TRUE;
    return focus && gtk_widget_get_ancestor(focus, GTK_TYPE_POPOVER) != NULL;
}

gboolean zxs_window_key(ZxsWindow *self, guint keyval, guint keycode,
                       GdkModifierType state, gboolean down)
{
    guint32 keysym = keysym_of(keyval, keycode);
    unsigned mods = mods_of(state);
    int sa;

    if (!down) {
        if (keycode < sizeof self->key_down)
            self->key_down[keycode] = 0;
        if (keyval == GDK_KEY_F1 || keyval == GDK_KEY_F9 || keyval == GDK_KEY_F10 ||
            keyval == GDK_KEY_F11 || keyval == GDK_KEY_F12)
            return TRUE;
        if (ui_has_keyboard(self)) {
            /* still let go of a machine key held into the dialog */
            zxsession_key_event(self->session, keysym, 0, 0, mods, 0);
            return FALSE;
        }
        sa = zxsession_key_sysaction(self->session, keysym);
        if (sa >= 0) {
            self->sysact_down[sa] = FALSE;
            zxsession_sysaction_release(self->session, sa);
            return TRUE;
        }
        return zxsession_key_event(self->session, keysym, 0, 0, mods, 0) ? TRUE : FALSE;
    }

    if (ui_has_keyboard(self))
        return FALSE;

    /* The window's own keys, deliberately not bindable: they are how you
     * reach the panels that do the binding. */
    if (keyval == GDK_KEY_F1) {
        zxs_help_for(GTK_WINDOW(self));
        return TRUE;
    }
    if (keyval == GDK_KEY_F9) {
        zxs_controllers_toggle(GTK_WINDOW(self), self->session);
        return TRUE;
    }
    if (keyval == GDK_KEY_F10) {
        zxs_keyboard_toggle(GTK_WINDOW(self), self->session);
        return TRUE;
    }
    if (keyval == GDK_KEY_F12) {
        zxs_debugger_toggle(GTK_WINDOW(self), self->session);
        return TRUE;
    }
    if (keyval == GDK_KEY_F11) {
        gtk_widget_activate_action(GTK_WIDGET(self), "win.fullscreen", NULL);
        return TRUE;
    }
    /* The menu accelerators are Ctrl+Shift+letter and Ctrl+comma; plain
     * Ctrl+letter is SYMBOL SHIFT and goes to the machine. */
    if ((state & GDK_CONTROL_MASK) &&
        ((state & GDK_SHIFT_MASK) || keyval == GDK_KEY_comma))
        return FALSE;

    /* A system action is checked BEFORE the machine keys. Leading edge
     * only. */
    sa = zxsession_key_sysaction(self->session, keysym);
    if (sa >= 0) {
        if (!self->sysact_down[sa]) {
            self->sysact_down[sa] = TRUE;
            zxs_window_run_sysaction(self, sa);
        }
        return TRUE;
    }
    {
        /* GTK4 has no repeat flag: a keycode already down is a repeat */
        int repeat = 0;
        if (keycode < sizeof self->key_down) {
            repeat = self->key_down[keycode];
            self->key_down[keycode] = 1;
        }
        return zxsession_key_event(self->session, keysym, unicode_of(keyval), 1,
                                    mods, repeat) ? TRUE : FALSE;
    }
}

static gboolean on_key_pressed(GtkEventControllerKey *ctrl, guint keyval,
                               guint keycode, GdkModifierType state,
                               gpointer user_data)
{
    (void)ctrl;
    return zxs_window_key(user_data, keyval, keycode, state, TRUE);
}

static void on_key_released(GtkEventControllerKey *ctrl, guint keyval,
                            guint keycode, GdkModifierType state,
                            gpointer user_data)
{
    (void)ctrl;
    zxs_window_key(user_data, keyval, keycode, state, FALSE);
}

void zxs_window_release_keys(ZxsWindow *self)
{
    zxsession_release_all(self->session);
    memset(self->sysact_down, 0, sizeof self->sysact_down);
    memset(self->key_down, 0, sizeof self->key_down);
}

/* Losing focus with keys held would leave the machine believing they are
 * still down. */
static void on_focus_leave(GtkEventControllerFocus *ctrl, gpointer user_data)
{
    (void)ctrl;
    zxs_window_release_keys(user_data);
}

/* ---- messages and file pickers ---------------------------------------------------- */

/* A dialog for anything the user has to read: a toast would vanish before
 * the reason was read, and the reason is the whole point. */
static void show_message(GtkWidget *over, const char *heading, const char *body)
{
    AdwDialog *dlg = adw_alert_dialog_new(heading, body);
    adw_alert_dialog_add_response(ADW_ALERT_DIALOG(dlg), "ok", "OK");
    adw_dialog_present(dlg, over);
}

void zxs_window_message(ZxsWindow *self, const char *heading, const char *body)
{
    show_message(GTK_WIDGET(self), heading, body);
}

static void add_filter(GListStore *filters, const char *name, const char *const *suffixes)
{
    GtkFileFilter *f = gtk_file_filter_new();
    int i;
    /* suffixes match case-insensitively: GAME.TAP is as good as game.tap */
    gtk_file_filter_set_name(f, name);
    for (i = 0; suffixes[i]; i++)
        gtk_file_filter_add_suffix(f, suffixes[i]);
    g_list_store_append(filters, f);
    g_object_unref(f);
}

static const char *const k_tape_exts[] = { "tap", "tzx", "pzx", "csw", "wav", NULL };
static const char *const k_snap_exts[] = { "sna", "z80", "szx", "sp", "snp", "zxs", NULL };
static const char *const k_disk_exts[] = { "dsk", NULL };
static const char *const k_open_exts[] = { "tap", "tzx", "pzx", "csw", "wav", "sna", "z80",
                                           "szx", "sp", "snp", "zxs", "dsk", "zip", NULL };
static const char *const k_save_exts[] = { "szx", "z80", "sna", NULL };

/* A file dialog with one filter per kind: `primary` first (the one the
 * dialog opens on), then the rest, then All files. */
static GtkFileDialog *file_dialog(const char *title, const char *primary_name,
                                  const char *const *primary, gboolean kinds)
{
    GtkFileDialog *dlg = gtk_file_dialog_new();
    GListStore *filters = g_list_store_new(GTK_TYPE_FILE_FILTER);
    GtkFileFilter *all = gtk_file_filter_new();

    add_filter(filters, primary_name, primary);
    if (kinds) {
        add_filter(filters, "Tapes (*.tap, *.tzx, *.pzx, *.csw, *.wav)", k_tape_exts);
        add_filter(filters, "Snapshots (*.sna, *.z80, *.szx, *.sp, *.snp, *.zxs)", k_snap_exts);
        add_filter(filters, "+3 disks (*.dsk)", k_disk_exts);
    }
    gtk_file_filter_set_name(all, "All files");
    gtk_file_filter_add_pattern(all, "*");
    g_list_store_append(filters, all);
    gtk_file_dialog_set_title(dlg, title);
    gtk_file_dialog_set_filters(dlg, G_LIST_MODEL(filters));
    g_object_unref(all);
    g_object_unref(filters);
    return dlg;
}

/* ---- the display's shape ------------------------------------------------------------ */

/* The picture's shape from the "aspect" and "border" settings. */
static void apply_shape(ZxsWindow *self)
{
    int num = 4, den = 3;
    zxsession_display_aspect(zxsession_get_int(self->session, "border", ZX_BORDER_FULL),
                              zxsession_get_int(self->session, "aspect", 0) != 0,
                              &num, &den);
    zxs_display_set_aspect(ZXS_DISPLAY(self->display), num, den);
}

static const char *base_name(const char *p)
{
    const char *s = strrchr(p, '/');
    return s ? s + 1 : p;
}

const char *zxs_window_help_context(ZxsWindow *self)
{
    static char ctx[64];
    AdwDialog *d = adw_application_window_get_visible_dialog(ADW_APPLICATION_WINDOW(self));

    if (d && ADW_IS_PREFERENCES_DIALOG(d)) {
        const char *page = adw_preferences_dialog_get_visible_page_name(ADW_PREFERENCES_DIALOG(d));
        if (page) {
            g_snprintf(ctx, sizeof ctx, "prefs/%s", page);
            return ctx;
        }
    }
    return "main";
}

/* A toast with a Help button that opens the topic for what it announces. */
static void toast_with_help(ZxsWindow *self, const char *text, const char *action)
{
    AdwToast *t = adw_toast_new(text);
    adw_toast_set_button_label(t, "Help");
    adw_toast_set_action_name(t, action);
    adw_toast_overlay_add_toast(ADW_TOAST_OVERLAY(self->toast_overlay), t);
}

/* The gamepad thread cannot call into GTK; it posts system actions and this
 * timer takes them. It also watches for gamepads coming and going, and says
 * so: a pad that drops off Bluetooth mid-game should not be a mystery. */
static gboolean update_status(gpointer user_data);

static gboolean sysact_drain_tick(gpointer user_data)
{
    ZxsWindow *self = user_data;
    unsigned gen;
    int sa;
    while (zxsession_sysaction_take(self->session, &sa))
        zxs_window_run_sysaction(self, sa);

    gen = zxsession_gamepad_generation(self->session);
    if (gen != self->pad_generation) {
        char text[160];
        self->pad_generation = gen;
        if (zxsession_gamepad_last_event(self->session, text, sizeof text) > 0)
            zxs_window_toast(self, text);
    }
    update_status(self);
    return G_SOURCE_CONTINUE;
}

/* ---- status --------------------------------------------------------------- */

static void sync_state(ZxsWindow *self, const char *name, GVariant *state)
{
    GAction *a = g_action_map_lookup_action(G_ACTION_MAP(self), name);
    g_autoptr(GVariant) cur = a ? g_action_get_state(a) : NULL;
    if (a && cur && !g_variant_equal(cur, state))
        g_simple_action_set_state(G_SIMPLE_ACTION(a), state);
    else
        g_variant_unref(g_variant_ref_sink(state));
}

static void set_enabled(ZxsWindow *self, const char *name, gboolean on)
{
    GAction *a = g_action_map_lookup_action(G_ACTION_MAP(self), name);
    if (a)
        g_simple_action_set_enabled(G_SIMPLE_ACTION(a), on);
}

/* The switch follows the session without firing its own handlers. */
static void sync_switch(ZxsWindow *self, int card)
{
    gboolean off = card == ZX_CARD_OFF;
    g_signal_handler_block(self->tb_fuji, self->tb_fuji_id);
    g_signal_handler_block(self->tb_sn, self->tb_sn_id);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(self->tb_fuji), card == ZX_CARD_FUJINET);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(self->tb_sn), card == ZX_CARD_SPECTRANET);
    g_signal_handler_unblock(self->tb_fuji, self->tb_fuji_id);
    g_signal_handler_unblock(self->tb_sn, self->tb_sn_id);
    gtk_widget_set_sensitive(self->tb_fuji, !off);
    gtk_widget_set_sensitive(self->tb_sn, !off);
    gtk_widget_set_tooltip_text(self->tb_fuji, off ? "No card in the slot (Machine > Card)"
        : "The FujiNet card: CONFIG, the % statements, cartridges. Switching power cycles.");
    gtk_widget_set_tooltip_text(self->tb_sn, off ? "No card in the slot (Machine > Card)"
        : "The card running the SpectraNet firmware over FujiNet. Switching power cycles.");
}

static gboolean update_status(gpointer user_data)
{
    ZxsWindow *self = user_data;
    char text[300], st[160], tape[160] = "", paste[64] = "";
    gboolean on = FALSE;
    int mode = zxsession_key_mode(self->session);
    int machine = zxsession_get_int(self->session, "machine", ZX_MACHINE_48K);
    int card = zxsession_card_mode(self->session);
    unsigned cs = zxsession_card_settings(self->session);

    if (!zxsession_is_running(self->session)) {
        g_snprintf(text, sizeof text, "Stopped");
    } else {
        int link = zxsession_card_link_up(self->session);
        zx_tape_state ts;
        int pending;

        zxsession_card_status(self->session, st, sizeof st);
        on = link == 1;
        g_snprintf(text, sizeof text, "%s", st);
        if (zxsession_is_paused(self->session)) {
            char paused[300];
            g_snprintf(paused, sizeof paused, "Paused \xe2\x80\x94 %s", text);
            g_strlcpy(text, paused, sizeof text);
        }
        zxsession_tape_state(self->session, &ts);
        if (ts.loaded)
            g_snprintf(tape, sizeof tape, "Tape: %s, block %d/%d%s", ts.name,
                       ts.block + 1 > 0 ? ts.block + 1 : 0, ts.blocks,
                       ts.playing ? " \xe2\x96\xb6" : "");
        pending = zxsession_paste_pending(self->session);
        if (pending > 0)
            g_snprintf(paste, sizeof paste, "Pasting: %d left", pending);
    }
    gtk_label_set_text(GTK_LABEL(self->status), text);
    gtk_label_set_text(GTK_LABEL(self->model_label), zx_machine_name(machine));
    gtk_label_set_text(GTK_LABEL(self->tape_label), tape);
    gtk_widget_set_visible(self->tape_label, tape[0] != 0);
    gtk_label_set_text(GTK_LABEL(self->paste_label), paste);
    gtk_widget_set_visible(self->paste_label, paste[0] != 0);
    gtk_label_set_text(GTK_LABEL(self->mode_label),
                       mode == ZX_KEYMODE_POSITIONAL ? "Positional keys" : "Natural keys");
    if (on) {
        gtk_widget_add_css_class(self->status_dot, "zxs-dot-on");
        gtk_widget_remove_css_class(self->status_dot, "zxs-dot-off");
    } else {
        gtk_widget_add_css_class(self->status_dot, "zxs-dot-off");
        gtk_widget_remove_css_class(self->status_dot, "zxs-dot-on");
    }
    sync_switch(self, card);
    /* the menu's checks follow the session */
    sync_state(self, "pause", g_variant_new_boolean(zxsession_is_paused(self->session) != 0));
    sync_state(self, "key-mode",
               g_variant_new_string(mode == ZX_KEYMODE_POSITIONAL ? "positional" : "natural"));
    sync_state(self, "model", g_variant_new_take_string(g_strdup_printf("%d", machine)));
    sync_state(self, "card-mode", g_variant_new_take_string(g_strdup_printf("%d", card)));
    sync_state(self, "border", g_variant_new_take_string(g_strdup_printf("%d",
        zxsession_get_int(self->session, "border", ZX_BORDER_FULL))));
    sync_state(self, "card-rst8", g_variant_new_boolean((cs & ZX_CARD_SET_RST8) != 0));
    sync_state(self, "card-printer", g_variant_new_boolean((cs & ZX_CARD_SET_ZXPRINTER) != 0));
    sync_state(self, "card-kempston", g_variant_new_boolean((cs & ZX_CARD_SET_KEMPSTON) != 0));
    set_enabled(self, "disk-insert", zx_machine_has_disk(machine));
    set_enabled(self, "disk-eject", zx_machine_has_disk(machine));
    set_enabled(self, "card-button", card != ZX_CARD_OFF);
    return G_SOURCE_CONTINUE;
}

/* ---- media -------------------------------------------------------------------- */

/* A dropped, opened or command-line file: a tape, snapshot or +3 disk goes to
 * FUSE's loaders; anything else lands in FujiNet's SD folder. */
void zxs_window_load_media(ZxsWindow *self, const char *path)
{
    char dest[1024], msg[1300];

    if (zxsession_media_kind(path) != 0) {
        if (zxsession_open_file(self->session, path) != 0) {
            zxs_window_message(self, "Could Not Open the File", zxsession_last_error(self->session));
            return;
        }
        g_snprintf(msg, sizeof msg, "Opened %s", base_name(path));
        toast_with_help(self, msg, "win.help-media");
        return;
    }
    if (zxsession_import_to_sd(self->session, path, dest, sizeof dest) != 0) {
        zxs_window_toast(self, zxsession_last_error(self->session));
        return;
    }
    g_snprintf(msg, sizeof msg, "Copied to %s \xe2\x80\x94 mount it from CONFIG", dest);
    toast_with_help(self, msg, "win.help-media");
}

static void on_open_chosen(GObject *src, GAsyncResult *res, gpointer user_data)
{
    ZxsWindow *self = user_data;
    g_autoptr(GFile) file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(src), res, NULL);
    g_autofree char *path = file ? g_file_get_path(file) : NULL;
    if (path)
        zxs_window_load_media(self, path);
}

static void action_open(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    ZxsWindow *self = user_data;
    GtkFileDialog *dlg = file_dialog("Open",
        "Tapes, snapshots and disks", k_open_exts, TRUE);
    (void)a; (void)p;
    gtk_file_dialog_open(dlg, GTK_WINDOW(self), NULL, on_open_chosen, self);
    g_object_unref(dlg);
}

static void on_snap_saved(GObject *src, GAsyncResult *res, gpointer user_data)
{
    ZxsWindow *self = user_data;
    g_autoptr(GFile) file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(src), res, NULL);
    g_autofree char *path = file ? g_file_get_path(file) : NULL;
    g_autofree char *full = NULL;
    char msg[1300];
    if (!path)
        return;
    /* a name with none of the three suffixes gets .szx */
    if (!g_str_has_suffix(path, ".szx") && !g_str_has_suffix(path, ".z80") &&
        !g_str_has_suffix(path, ".sna"))
        full = g_strconcat(path, ".szx", NULL);
    if (zxsession_save_snapshot(self->session, full ? full : path) != 0) {
        zxs_window_message(self, "Could Not Save the Snapshot", zxsession_last_error(self->session));
        return;
    }
    g_snprintf(msg, sizeof msg, "Saved %s", base_name(full ? full : path));
    zxs_window_toast(self, msg);
}

static void action_save_snapshot(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    ZxsWindow *self = user_data;
    GtkFileDialog *dlg = file_dialog("Save Snapshot",
        "Snapshots (*.szx, *.z80, *.sna)", k_save_exts, FALSE);
    (void)a; (void)p;
    gtk_file_dialog_set_initial_name(dlg, "snapshot.szx");
    gtk_file_dialog_save(dlg, GTK_WINDOW(self), NULL, on_snap_saved, self);
    g_object_unref(dlg);
}

static void on_import_chosen(GObject *src, GAsyncResult *res, gpointer user_data)
{
    ZxsWindow *self = user_data;
    g_autoptr(GListModel) files = gtk_file_dialog_open_multiple_finish(GTK_FILE_DIALOG(src), res, NULL);
    guint i, n = files ? g_list_model_get_n_items(files) : 0, ok = 0;
    char dest[1024] = "", msg[1300];

    for (i = 0; i < n; i++) {
        g_autoptr(GFile) f = g_list_model_get_item(files, i);
        g_autofree char *path = g_file_get_path(f);
        char d[1024];
        if (!path)
            continue;
        if (zxsession_import_to_sd(self->session, path, d, sizeof d) != 0) {
            zxs_window_toast(self, zxsession_last_error(self->session));
            continue;
        }
        g_strlcpy(dest, d, sizeof dest);
        ok++;
    }
    if (!ok)
        return;
    if (ok == 1)
        g_snprintf(msg, sizeof msg, "Copied to %s \xe2\x80\x94 mount it from CONFIG", dest);
    else
        g_snprintf(msg, sizeof msg, "%u files copied to FujiNet's SD folder \xe2\x80\x94 "
                   "mount them from CONFIG", ok);
    toast_with_help(self, msg, "win.help-media");
}

static void action_import_sd(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    ZxsWindow *self = user_data;
    static const char *const exts[] = { "rom", "dsk", "tap", "tzx", "szx", "z80", "sna", "zip", NULL };
    GtkFileDialog *dlg = file_dialog("Import to SD",
        "Cartridges, disks, tapes, snapshots", exts, FALSE);
    (void)a; (void)p;
    gtk_file_dialog_open_multiple(dlg, GTK_WINDOW(self), NULL, on_import_chosen, self);
    g_object_unref(dlg);
}

/* File > Open SD Folder: FujiNet's SD folder in the file manager. */
static void action_open_sd(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    ZxsWindow *self = user_data;
    const char *path = zxsession_sd_path(self->session);
    g_autoptr(GFile) dir = path && *path ? g_file_new_for_path(path) : NULL;
    GtkFileLauncher *launcher;
    (void)a; (void)p;
    if (!dir) {
        zxs_window_toast(self, "FujiNet's SD folder is not available");
        return;
    }
    g_mkdir_with_parents(path, 0755);
    launcher = gtk_file_launcher_new(dir);
    gtk_file_launcher_launch(launcher, GTK_WINDOW(self), NULL, NULL, NULL);
    g_object_unref(launcher);
}

static void on_tape_chosen(GObject *src, GAsyncResult *res, gpointer user_data)
{
    ZxsWindow *self = user_data;
    g_autoptr(GFile) file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(src), res, NULL);
    g_autofree char *path = file ? g_file_get_path(file) : NULL;
    char msg[1300];
    if (!path)
        return;
    if (zxsession_tape_insert(self->session, path) != 0) {
        zxs_window_message(self, "Could Not Insert the Tape", zxsession_last_error(self->session));
        return;
    }
    g_snprintf(msg, sizeof msg, "Tape %s inserted", base_name(path));
    toast_with_help(self, msg, "win.help-media");
}

static void action_tape_insert(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    ZxsWindow *self = user_data;
    GtkFileDialog *dlg = file_dialog("Insert Tape",
        "Tapes (*.tap, *.tzx, *.pzx, *.csw, *.wav)", k_tape_exts, FALSE);
    (void)a; (void)p;
    gtk_file_dialog_open(dlg, GTK_WINDOW(self), NULL, on_tape_chosen, self);
    g_object_unref(dlg);
}

static void action_tape_play(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    ZxsWindow *self = user_data;
    (void)a; (void)p;
    zxsession_tape_play(self->session);
}

static void action_tape_rewind(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    ZxsWindow *self = user_data;
    (void)a; (void)p;
    zxsession_tape_rewind(self->session);
    zxs_window_toast(self, "Tape rewound");
}

static void action_tape_eject(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    ZxsWindow *self = user_data;
    (void)a; (void)p;
    zxsession_tape_eject(self->session);
    zxs_window_toast(self, "Tape ejected");
}

static void on_disk_chosen(GObject *src, GAsyncResult *res, gpointer user_data)
{
    ZxsWindow *self = user_data;
    g_autoptr(GFile) file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(src), res, NULL);
    g_autofree char *path = file ? g_file_get_path(file) : NULL;
    char msg[1300];
    if (!path)
        return;
    if (zxsession_disk_insert(self->session, 0, path) != 0) {
        zxs_window_message(self, "Could Not Insert the Disk", zxsession_last_error(self->session));
        return;
    }
    g_snprintf(msg, sizeof msg, "Disk %s inserted", base_name(path));
    zxs_window_toast(self, msg);
}

static void action_disk_insert(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    ZxsWindow *self = user_data;
    GtkFileDialog *dlg = file_dialog("Insert Disk", "+3 disks (*.dsk, *.zip)",
                                     k_disk_exts, FALSE);
    (void)a; (void)p;
    gtk_file_dialog_open(dlg, GTK_WINDOW(self), NULL, on_disk_chosen, self);
    g_object_unref(dlg);
}

static void action_disk_eject(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    ZxsWindow *self = user_data;
    (void)a; (void)p;
    zxsession_disk_eject(self->session, 0);
    zxs_window_toast(self, "Disk ejected");
}

static gboolean on_drop(GtkDropTarget *t, const GValue *value, double x,
                        double y, gpointer user_data)
{
    ZxsWindow *self = user_data;
    g_autofree char *path = NULL;
    (void)t; (void)x; (void)y;
    if (!G_VALUE_HOLDS(value, G_TYPE_FILE)) return FALSE;
    path = g_file_get_path(G_FILE(g_value_get_object(value)));
    if (!path) return FALSE;
    zxs_window_load_media(self, path);
    return TRUE;
}

/* ---- Edit: copy and paste ------------------------------------------------------ */

static void action_copy_text(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    ZxsWindow *self = user_data;
    char text[8192];
    (void)a; (void)p;
    if (zxsession_screen_text(self->session, text, sizeof text,
                                zxsession_card_running_mode(self->session) == ZX_CARD_SPECTRANET) <= 0) {
        zxs_window_toast(self, "Nothing to copy");
        return;
    }
    gdk_clipboard_set_text(gtk_widget_get_clipboard(GTK_WIDGET(self)), text);
    zxs_window_toast(self, "Screen text copied");
}

static void on_paste_text(GObject *src, GAsyncResult *res, gpointer user_data)
{
    ZxsWindow *self = user_data;
    g_autofree char *text = gdk_clipboard_read_text_finish(GDK_CLIPBOARD(src), res, NULL);
    char msg[96];
    int n;
    if (!text || !*text) {
        zxs_window_toast(self, "The clipboard has no text");
        return;
    }
    n = zxsession_paste(self->session, text);
    g_snprintf(msg, sizeof msg, "Pasting %d characters", n);
    zxs_window_toast(self, msg);
}

static void action_paste(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    ZxsWindow *self = user_data;
    (void)a; (void)p;
    gdk_clipboard_read_text_async(gtk_widget_get_clipboard(GTK_WIDGET(self)), NULL,
                                  on_paste_text, self);
}

static void action_cancel_paste(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    ZxsWindow *self = user_data;
    (void)a; (void)p;
    zxsession_paste_cancel(self->session);
    zxs_window_toast(self, "Paste cancelled");
}

/* ---- the machine and actions ------------------------------------------------- */

static void action_reset(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    ZxsWindow *self = user_data;
    (void)a; (void)p;
    zxsession_reset(self->session);
    zxs_window_toast(self, "Reset");
}

static void action_power_cycle(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    (void)a; (void)p;
    restart_session(user_data);
}

static void action_pause(GSimpleAction *a, GVariant *value, gpointer user_data)
{
    ZxsWindow *self = user_data;
    gboolean on = g_variant_get_boolean(value);
    g_simple_action_set_state(a, value);
    zxsession_set_paused(self->session, on);
    update_status(self);
}

static void action_key_mode(GSimpleAction *a, GVariant *value, gpointer user_data)
{
    ZxsWindow *self = user_data;
    const char *m = g_variant_get_string(value, NULL);
    int mode = strcmp(m, "positional") == 0 ? ZX_KEYMODE_POSITIONAL : ZX_KEYMODE_NATURAL;
    g_simple_action_set_state(a, value);
    zxsession_set_key_mode(self->session, mode);
    zxsession_set_int(self->session, "key_mode", mode);
    update_status(self);
}

/* The model: the setting, then a power cycle (a different machine). */
static void action_model(GSimpleAction *a, GVariant *value, gpointer user_data)
{
    ZxsWindow *self = user_data;
    int m = atoi(g_variant_get_string(value, NULL));
    if (m < 0 || m >= ZX_MACHINE_COUNT)
        return;
    g_simple_action_set_state(a, value);
    if (m == zxsession_get_int(self->session, "machine", ZX_MACHINE_48K))
        return;
    zxsession_set_int(self->session, "machine", m);
    restart_session(self);
}

static void action_card_mode(GSimpleAction *a, GVariant *value, gpointer user_data)
{
    ZxsWindow *self = user_data;
    int m = atoi(g_variant_get_string(value, NULL));
    if (m < 0 || m >= ZX_CARD_MODE_COUNT)
        return;
    g_simple_action_set_state(a, value);
    if (m == zxsession_card_mode(self->session))
        return;
    zxsession_set_card_mode(self->session, m);
    zxsession_set_int(self->session, "card_mode", m);
    update_status(self);
}

static void card_setting(ZxsWindow *self, GSimpleAction *a, GVariant *value, unsigned bit)
{
    g_simple_action_set_state(a, value);
    if (g_variant_get_boolean(value))
        zxsession_card_set_settings(self->session, bit, 0);
    else
        zxsession_card_set_settings(self->session, 0, bit);
}

static void action_card_rst8(GSimpleAction *a, GVariant *v, gpointer ud)
{ card_setting(ud, a, v, ZX_CARD_SET_RST8); }
static void action_card_printer(GSimpleAction *a, GVariant *v, gpointer ud)
{ card_setting(ud, a, v, ZX_CARD_SET_ZXPRINTER); }
static void action_card_kempston(GSimpleAction *a, GVariant *v, gpointer ud)
{ card_setting(ud, a, v, ZX_CARD_SET_KEMPSTON); }

static gboolean card_button_up(gpointer user_data)
{
    ZxsWindow *self = user_data;
    zxsession_card_button(self->session, 0);
    return G_SOURCE_REMOVE;
}

/* The menu's Card Button: a tap (the NMI menu). */
static void action_card_button(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    ZxsWindow *self = user_data;
    (void)a; (void)p;
    zxsession_card_button(self->session, 1);
    g_timeout_add(120, card_button_up, self);
}

static void action_border(GSimpleAction *a, GVariant *value, gpointer user_data)
{
    ZxsWindow *self = user_data;
    int b = atoi(g_variant_get_string(value, NULL));
    if (b < 0 || b >= ZX_BORDER_COUNT)
        return;
    g_simple_action_set_state(a, value);
    zxsession_set_border(self->session, b);
    zxsession_set_int(self->session, "border", b);
    apply_shape(self);
}

static void action_controllers(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    ZxsWindow *self = user_data;
    (void)a; (void)p;
    zxs_controllers_toggle(GTK_WINDOW(self), self->session);
}

static void action_keyboard(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    ZxsWindow *self = user_data;
    (void)a; (void)p;
    zxs_keyboard_toggle(GTK_WINDOW(self), self->session);
}

static void action_debugger(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    ZxsWindow *self = user_data;
    (void)a; (void)p;
    zxs_debugger_toggle(GTK_WINDOW(self), self->session);
}

static void action_fullscreen(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    ZxsWindow *self = user_data;
    (void)a; (void)p;
    self->fullscreen = !self->fullscreen;
    if (self->fullscreen) gtk_window_fullscreen(GTK_WINDOW(self));
    else gtk_window_unfullscreen(GTK_WINDOW(self));
}

static void action_fujinet_config(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    ZxsWindow *self = user_data;
    (void)a; (void)p;
    if (zxsession_fujinet_external(self->session)) {
        zxs_window_toast(self, "FujiNet is external: use its own web UI");
        return;
    }
    if (!zxsession_fujinet_running(self->session)) {
        zxs_window_toast(self, "FujiNet is not running");
        return;
    }
    zxs_fujiconfig_show(GTK_WINDOW(self), self->session);
}

static void action_fujinet_log(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    ZxsWindow *self = user_data;
    (void)a; (void)p;
    if (zxsession_fujinet_external(self->session)) {
        zxs_window_toast(self, "FujiNet is external: see its own console");
        return;
    }
    zxs_fujilog_show(GTK_WINDOW(self), self->session);
}

/* Power-cycle onto the settings store's options (a full restart if FujiNet,
 * audio or the gamepads were switched). Preferences hands this to
 * zxs_prefs_show() as its close callback. */
static void restart_session(ZxsWindow *self)
{
    if (zxsession_restart(self->session) != 0) {
        show_message(GTK_WIDGET(self), "The Spectrum Did Not Start",
                     zxsession_last_error(self->session));
        return;
    }
    /* the picture may be another size now */
    apply_shape(self);
    zxs_window_toast(self, "Power cycled");
}

static void action_fujinet_restart(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    ZxsWindow *self = user_data;
    (void)a; (void)p;
    if (zxsession_restart(self->session) != 0) {
        show_message(GTK_WIDGET(self), "FujiNet Did Not Restart",
                     zxsession_last_error(self->session));
        return;
    }
    apply_shape(self);
    zxs_window_toast(self, "FujiNet restarted (the Spectrum was power cycled with it)");
}

static void action_prefs(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    ZxsWindow *self = user_data;
    (void)a; (void)p;
    zxs_prefs_show(self, self->session, restart_session);
}

static void action_quit(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    (void)a; (void)p;
    gtk_window_close(GTK_WINDOW(user_data));
}

static void action_help_media(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    (void)a; (void)p;
    zxs_help_show(GTK_WINDOW(user_data), "media");
}

static void action_help_card(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    (void)a; (void)p;
    zxs_help_show(GTK_WINDOW(user_data), "card");
}

static void action_help_main(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    (void)a; (void)p;
    zxs_help_show(GTK_WINDOW(user_data), "main");
}

static void action_about(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    ZxsWindow *self = user_data;
    AdwDialog *about;
    (void)a; (void)p;
    about = adw_about_dialog_new();
    adw_about_dialog_set_application_name(ADW_ABOUT_DIALOG(about), "FujiNet Go ZX Spectrum");
    adw_about_dialog_set_application_icon(ADW_ABOUT_DIALOG(about), zxs_icon_name());
    adw_about_dialog_set_version(ADW_ABOUT_DIALOG(about), ZX_VERSION_STRING);
    adw_about_dialog_set_developer_name(ADW_ABOUT_DIALOG(about), "Thomas Cherryhomes");
    adw_about_dialog_set_copyright(ADW_ABOUT_DIALOG(about), "\xc2\xa9 2026 Thomas Cherryhomes");
    adw_about_dialog_set_website(ADW_ABOUT_DIALOG(about), "https://fujinet.online/");
    adw_about_dialog_set_issue_url(ADW_ABOUT_DIALOG(about),
        "https://github.com/FujiNetWIFI/fujinet-go-spectrum-desktop/issues");
    adw_about_dialog_set_license_type(ADW_ABOUT_DIALOG(about), GTK_LICENSE_GPL_3_0);
    adw_about_dialog_set_comments(ADW_ABOUT_DIALOG(about),
        "A ZX Spectrum (16K, 48K, Spectrum+, 128, +2, +2A, +3) with the FujiNet "
        "card in its edge connector, running its own firmware: CONFIG, the "
        "% statements, cartridges, or the SpectraNet firmware over FujiNet. "
        "The machine is the FUSE emulator 1.10.2 with libspectrum 1.9.0 "
        "(GPL-2.0-or-later). The FujiNet firmware and the card are by Thomas "
        "Cherryhomes and the FujiNet contributors (GPL-3.0-or-later). The "
        "Spectrum's ROMs are built in.");
    adw_dialog_present(about, GTK_WIDGET(self));
}

void zxs_window_apply_aspect(ZxsWindow *self, int aspect)
{
    (void)aspect;
    apply_shape(self);
}

void zxs_window_apply_smooth(ZxsWindow *self, gboolean smooth)
{
    zxs_display_set_smooth(ZXS_DISPLAY(self->display), smooth);
}

/* app.help: every window's Ctrl+Shift+H, for what it shows. Not a cast of
 * the active window: it can be the debugger, the controllers or the log. */
static void action_help(GSimpleAction *a, GVariant *p, gpointer user_data)
{
    (void)a; (void)p;
    zxs_help_for(gtk_application_get_active_window(GTK_APPLICATION(user_data)));
}

static const GActionEntry app_actions[] = {
    { "help", action_help, NULL, NULL, NULL, { 0 } },
};

#define ACT(n, f) { n, f, NULL, NULL, NULL, { 0 } }
#define ACT_STR(n, init, f) { n, NULL, "s", init, f, { 0 } }
#define ACT_BOOL(n, f) { n, NULL, NULL, "false", f, { 0 } }
static const GActionEntry win_actions[] = {
    ACT("open", action_open),
    ACT("save-snapshot", action_save_snapshot),
    ACT("import-sd", action_import_sd),
    ACT("open-sd", action_open_sd),
    ACT("tape-insert", action_tape_insert),
    ACT("tape-play", action_tape_play),
    ACT("tape-rewind", action_tape_rewind),
    ACT("tape-eject", action_tape_eject),
    ACT("disk-insert", action_disk_insert),
    ACT("disk-eject", action_disk_eject),
    ACT("copy-text", action_copy_text),
    ACT("paste", action_paste),
    ACT("cancel-paste", action_cancel_paste),
    ACT("reset", action_reset),
    ACT("power-cycle", action_power_cycle),
    { "pause", NULL, NULL, "false", action_pause, { 0 } },
    ACT_STR("model", "'1'", action_model),
    ACT_STR("card-mode", "'0'", action_card_mode),
    ACT_BOOL("card-rst8", action_card_rst8),
    ACT_BOOL("card-printer", action_card_printer),
    ACT_BOOL("card-kempston", action_card_kempston),
    ACT("card-button", action_card_button),
    ACT_STR("border", "'0'", action_border),
    ACT_STR("key-mode", "'natural'", action_key_mode),
    ACT("controllers", action_controllers),
    ACT("keyboard", action_keyboard),
    ACT("debugger", action_debugger),
    ACT("fullscreen", action_fullscreen),
    ACT("fujinet-config", action_fujinet_config),
    ACT("fujinet-log", action_fujinet_log),
    ACT("fujinet-restart", action_fujinet_restart),
    ACT("prefs", action_prefs),
    ACT("help-main", action_help_main),
    ACT("help-media", action_help_media),
    ACT("help-card", action_help_card),
    ACT("about", action_about),
    ACT("quit", action_quit),
};

/* ---- construction --------------------------------------------------------- */

static void radio(GMenu *menu, const char *label, const char *action, const char *value)
{
    GMenuItem *it = g_menu_item_new(label, NULL);
    g_menu_item_set_action_and_target(it, action, "s", value);
    g_menu_append_item(menu, it);
    g_object_unref(it);
}

static GMenu *build_menu(void)
{
    GMenu *menu = g_menu_new();
    GMenu *file = g_menu_new(), *edit = g_menu_new(), *mach = g_menu_new();
    GMenu *model = g_menu_new(), *card = g_menu_new(), *cardset = g_menu_new();
    GMenu *tape = g_menu_new(), *disk = g_menu_new(), *view = g_menu_new();
    GMenu *border = g_menu_new(), *keys = g_menu_new(), *fuji = g_menu_new();
    GMenu *help = g_menu_new(), *sec = g_menu_new();
    int i;

    g_menu_append(file, "_Open\xe2\x80\xa6", "win.open");
    g_menu_append(file, "_Save Snapshot\xe2\x80\xa6", "win.save-snapshot");
    g_menu_append(file, "_Import to SD\xe2\x80\xa6", "win.import-sd");
    g_menu_append(file, "Open SD Fol_der", "win.open-sd");
    g_menu_append(sec, "_Quit", "win.quit");
    g_menu_append_section(file, NULL, G_MENU_MODEL(sec));

    g_menu_append(edit, "Copy Screen _Text", "win.copy-text");
    g_menu_append(edit, "_Paste", "win.paste");
    g_menu_append(edit, "_Cancel Paste", "win.cancel-paste");

    for (i = 0; i < ZX_MACHINE_COUNT; i++) {
        char v[8];
        g_snprintf(v, sizeof v, "%d", i);
        radio(model, zx_machine_name(i), "win.model", v);
    }
    g_menu_append_submenu(mach, "_Model", G_MENU_MODEL(model));
    radio(card, "_FujiNet", "win.card-mode", "0");
    radio(card, "_SpectraNet", "win.card-mode", "1");
    radio(card, "_No card", "win.card-mode", "2");
    g_menu_append_section(card, NULL, G_MENU_MODEL(cardset));
    g_menu_append(cardset, "% _Statements (RST 8)", "win.card-rst8");
    g_menu_append(cardset, "ZX _Printer", "win.card-printer");
    g_menu_append(cardset, "_Kempston Port", "win.card-kempston");
    g_menu_append(cardset, "Card _Button (NMI)", "win.card-button");
    g_menu_append_submenu(mach, "_Card", G_MENU_MODEL(card));
    g_menu_append(mach, "_Reset", "win.reset");
    g_menu_append(mach, "Power C_ycle", "win.power-cycle");
    g_menu_append(mach, "_Pause", "win.pause");
    g_menu_append(mach, "Pr_eferences\xe2\x80\xa6", "win.prefs");

    g_menu_append(tape, "_Insert\xe2\x80\xa6", "win.tape-insert");
    g_menu_append(tape, "_Play / Stop", "win.tape-play");
    g_menu_append(tape, "_Rewind", "win.tape-rewind");
    g_menu_append(tape, "_Eject", "win.tape-eject");
    g_menu_append(disk, "_Insert\xe2\x80\xa6", "win.disk-insert");
    g_menu_append(disk, "_Eject", "win.disk-eject");

    g_menu_append(view, "_Controllers (F9)", "win.controllers");
    g_menu_append(view, "_Keyboard (F10)", "win.keyboard");
    g_menu_append(view, "_Debugger (F12)", "win.debugger");
    g_menu_append(view, "_Full Screen (F11)", "win.fullscreen");
    radio(border, "_Full", "win.border", "0");
    radio(border, "_Small", "win.border", "1");
    radio(border, "_None", "win.border", "2");
    g_menu_append_submenu(view, "_Border", G_MENU_MODEL(border));
    radio(keys, "_Natural keys", "win.key-mode", "natural");
    radio(keys, "P_ositional keys", "win.key-mode", "positional");
    g_menu_append_submenu(view, "Key _Mode", G_MENU_MODEL(keys));

    g_menu_append(fuji, "Open _Web UI", "win.fujinet-config");
    g_menu_append(fuji, "Console _Log", "win.fujinet-log");
    g_menu_append(fuji, "_Restart FujiNet", "win.fujinet-restart");

    g_menu_append(help, "_Help (F1)", "app.help");
    g_menu_append(help, "_About FujiNet Go ZX Spectrum", "win.about");

    g_menu_append_submenu(menu, "_File", G_MENU_MODEL(file));
    g_menu_append_submenu(menu, "_Edit", G_MENU_MODEL(edit));
    g_menu_append_submenu(menu, "_Machine", G_MENU_MODEL(mach));
    g_menu_append_submenu(menu, "_Tape", G_MENU_MODEL(tape));
    g_menu_append_submenu(menu, "_Disk (+3)", G_MENU_MODEL(disk));
    g_menu_append_submenu(menu, "_View", G_MENU_MODEL(view));
    g_menu_append_submenu(menu, "Fuji_Net", G_MENU_MODEL(fuji));
    g_menu_append_submenu(menu, "_Help", G_MENU_MODEL(help));

    g_object_unref(file); g_object_unref(edit); g_object_unref(mach);
    g_object_unref(model); g_object_unref(card); g_object_unref(cardset);
    g_object_unref(tape); g_object_unref(disk); g_object_unref(view);
    g_object_unref(border); g_object_unref(keys); g_object_unref(fuji);
    g_object_unref(help); g_object_unref(sec);
    return menu;
}

static void on_switch_toggled(GtkToggleButton *tb, gpointer user_data)
{
    ZxsWindow *self = user_data;
    int mode = GTK_WIDGET(tb) == self->tb_sn ? ZX_CARD_SPECTRANET : ZX_CARD_FUJINET;
    if (!gtk_toggle_button_get_active(tb) || mode == zxsession_card_mode(self->session))
        return;
    zxsession_set_card_mode(self->session, mode);
    zxsession_set_int(self->session, "card_mode", mode);
    update_status(self);
}

static void on_nmi_pressed(GtkGestureClick *g, int n, double x, double y, gpointer user_data)
{
    ZxsWindow *self = user_data;
    (void)n; (void)x; (void)y;
    gtk_gesture_set_state(GTK_GESTURE(g), GTK_EVENT_SEQUENCE_CLAIMED);
    zxsession_card_button(self->session, 1);
}

static void on_nmi_released(GtkGestureClick *g, int n, double x, double y, gpointer user_data)
{
    ZxsWindow *self = user_data;
    (void)g; (void)n; (void)x; (void)y;
    zxsession_card_button(self->session, 0);
}

static void on_nmi_cancel(GtkGesture *g, GdkEventSequence *seq, gpointer user_data)
{
    ZxsWindow *self = user_data;
    (void)g; (void)seq;
    zxsession_card_button(self->session, 0);
}

static void zxs_window_dispose(GObject *object)
{
    ZxsWindow *self = ZXS_WINDOW(object);
    if (self->status_id) {
        g_source_remove(self->status_id);
        self->status_id = 0;
    }
    if (self->sysact_id) {
        g_source_remove(self->sysact_id);
        self->sysact_id = 0;
    }
    G_OBJECT_CLASS(zxs_window_parent_class)->dispose(object);
}

static void zxs_window_class_init(ZxsWindowClass *klass)
{
    G_OBJECT_CLASS(klass)->dispose = zxs_window_dispose;
}

static void zxs_window_init(ZxsWindow *self)
{
    (void)self;
}

GtkWidget *zxs_window_new(AdwApplication *app, zxsession *session)
{
    ZxsWindow *self = g_object_new(ZXS_TYPE_WINDOW, "application", app, NULL);
    GtkWidget *header, *menu_button, *toolbar, *status_box, *spacer;
    GtkEventController *keys, *focus;
    g_autoptr(GMenu) menu = NULL;
    int num = 4, den = 3;

    self->session = session;
    zxs_install_accent_css();

    gtk_window_set_title(GTK_WINDOW(self), "FujiNet Go ZX Spectrum");
    gtk_window_set_icon_name(GTK_WINDOW(self), zxs_icon_name());
    zxsession_display_aspect(zxsession_get_int(session, "border", ZX_BORDER_FULL),
                              zxsession_get_int(session, "aspect", 0) != 0, &num, &den);
    /* the picture 960 wide under the header and the status bar */
    gtk_window_set_default_size(GTK_WINDOW(self), 960, 960 * den / num + 46 + 40);

    g_action_map_add_action_entries(G_ACTION_MAP(self), win_actions,
                                    G_N_ELEMENTS(win_actions), self);
    if (!g_action_map_lookup_action(G_ACTION_MAP(app), "help"))
        g_action_map_add_action_entries(G_ACTION_MAP(app), app_actions,
                                        G_N_ELEMENTS(app_actions), app);
    {
        static const char *const prefs_accels[] = { "<Control>comma", NULL };
        static const char *const open_accels[] = { "<Control><Shift>o", NULL };
        static const char *const save_accels[] = { "<Control><Shift>s", NULL };
        static const char *const import_accels[] = { "<Control><Shift>i", NULL };
        static const char *const copy_accels[] = { "<Control><Shift>c", NULL };
        static const char *const paste_accels[] = { "<Control><Shift>v", NULL };
        static const char *const cycle_accels[] = { "<Control><Shift>r", NULL };
        static const char *const play_accels[] = { "<Control><Shift>p", NULL };
        static const char *const quit_accels[] = { "<Control><Shift>q", NULL };
        static const char *const help_accels[] = { "<Control><Shift>h", NULL };
        gtk_application_set_accels_for_action(GTK_APPLICATION(app), "app.help", help_accels);
        gtk_application_set_accels_for_action(GTK_APPLICATION(app), "win.prefs", prefs_accels);
        gtk_application_set_accels_for_action(GTK_APPLICATION(app), "win.open", open_accels);
        gtk_application_set_accels_for_action(GTK_APPLICATION(app), "win.save-snapshot", save_accels);
        gtk_application_set_accels_for_action(GTK_APPLICATION(app), "win.import-sd", import_accels);
        gtk_application_set_accels_for_action(GTK_APPLICATION(app), "win.copy-text", copy_accels);
        gtk_application_set_accels_for_action(GTK_APPLICATION(app), "win.paste", paste_accels);
        gtk_application_set_accels_for_action(GTK_APPLICATION(app), "win.power-cycle", cycle_accels);
        gtk_application_set_accels_for_action(GTK_APPLICATION(app), "win.tape-play", play_accels);
        gtk_application_set_accels_for_action(GTK_APPLICATION(app), "win.quit", quit_accels);
    }

    header = adw_header_bar_new();
    menu = build_menu();
    menu_button = gtk_menu_button_new();
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(menu_button), "open-menu-symbolic");
    gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(menu_button), G_MENU_MODEL(menu));
    gtk_menu_button_set_primary(GTK_MENU_BUTTON(menu_button), TRUE);
    gtk_widget_set_tooltip_text(menu_button, "Main Menu");
    adw_header_bar_pack_end(ADW_HEADER_BAR(header), menu_button);

    /* the easy switch: FujiNet | SpectraNet (a power cycle), the card's NMI
     * button (down while the mouse is), Reset, Power Cycle */
    {
        GtkWidget *sw = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        GtkWidget *nmi, *reset, *power;
        GtkGesture *g;
        gtk_widget_add_css_class(sw, "linked");
        self->tb_fuji = gtk_toggle_button_new_with_label("FujiNet");
        self->tb_sn = gtk_toggle_button_new_with_label("SpectraNet");
        gtk_toggle_button_set_group(GTK_TOGGLE_BUTTON(self->tb_sn),
                                    GTK_TOGGLE_BUTTON(self->tb_fuji));
        gtk_box_append(GTK_BOX(sw), self->tb_fuji);
        gtk_box_append(GTK_BOX(sw), self->tb_sn);
        self->tb_fuji_id = g_signal_connect(self->tb_fuji, "toggled",
                                            G_CALLBACK(on_switch_toggled), self);
        self->tb_sn_id = g_signal_connect(self->tb_sn, "toggled",
                                          G_CALLBACK(on_switch_toggled), self);
        adw_header_bar_pack_start(ADW_HEADER_BAR(header), sw);

        nmi = gtk_button_new_with_label("NMI");
        gtk_widget_set_tooltip_text(nmi,
            "The card's button: press for its menu (Return, Save snapshot, BASIC, "
            "CONFIG); hold 2 seconds to leave SpectraNet");
        g = gtk_gesture_click_new();
        gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(g), 1);
        gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(g), GTK_PHASE_CAPTURE);
        g_signal_connect(g, "pressed", G_CALLBACK(on_nmi_pressed), self);
        g_signal_connect(g, "released", G_CALLBACK(on_nmi_released), self);
        g_signal_connect(g, "cancel", G_CALLBACK(on_nmi_cancel), self);
        gtk_widget_add_controller(nmi, GTK_EVENT_CONTROLLER(g));
        adw_header_bar_pack_start(ADW_HEADER_BAR(header), nmi);

        reset = gtk_button_new_with_label("Reset");
        gtk_actionable_set_action_name(GTK_ACTIONABLE(reset), "win.reset");
        gtk_widget_set_tooltip_text(reset, "Reset: the card restarts what it last booted, or CONFIG");
        power = gtk_button_new_with_label("Power Cycle");
        gtk_actionable_set_action_name(GTK_ACTIONABLE(power), "win.power-cycle");
        gtk_widget_set_tooltip_text(power, "Power the Spectrum off and on (Ctrl+Shift+R)");
        adw_header_bar_pack_start(ADW_HEADER_BAR(header), reset);
        adw_header_bar_pack_start(ADW_HEADER_BAR(header), power);
    }

    /* the status area, along the bottom */
    status_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_widget_set_margin_start(status_box, 12);
    gtk_widget_set_margin_end(status_box, 12);
    gtk_widget_set_margin_top(status_box, 6);
    gtk_widget_set_margin_bottom(status_box, 6);
    self->status_dot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(self->status_dot, "zxs-dot");
    gtk_widget_add_css_class(self->status_dot, "zxs-dot-off");
    gtk_widget_set_valign(self->status_dot, GTK_ALIGN_CENTER);
    self->status = gtk_label_new("Starting...");
    gtk_widget_add_css_class(self->status, "dim-label");
    gtk_label_set_ellipsize(GTK_LABEL(self->status), PANGO_ELLIPSIZE_MIDDLE);
    spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(spacer, TRUE);
    self->paste_label = gtk_label_new("");
    self->tape_label = gtk_label_new("");
    self->mode_label = gtk_label_new("Natural keys");
    gtk_widget_add_css_class(self->mode_label, "dim-label");
    self->model_label = gtk_label_new("");
    gtk_widget_add_css_class(self->model_label, "zxs-pill");
    gtk_widget_add_css_class(self->model_label, "zxs-accent");
    gtk_widget_set_visible(self->tape_label, FALSE);
    gtk_widget_set_visible(self->paste_label, FALSE);
    gtk_box_append(GTK_BOX(status_box), self->model_label);
    gtk_box_append(GTK_BOX(status_box), self->status_dot);
    gtk_box_append(GTK_BOX(status_box), self->status);
    gtk_box_append(GTK_BOX(status_box), spacer);
    gtk_box_append(GTK_BOX(status_box), self->paste_label);
    gtk_box_append(GTK_BOX(status_box), self->tape_label);
    gtk_box_append(GTK_BOX(status_box), self->mode_label);

    self->display = zxs_display_new(session);
    apply_shape(self);
    zxs_display_set_smooth(ZXS_DISPLAY(self->display),
        zxsession_get_int(session, "smooth", 0) != 0);

    {
        GtkDropTarget *drop = gtk_drop_target_new(G_TYPE_FILE, GDK_ACTION_COPY);
        g_signal_connect(drop, "drop", G_CALLBACK(on_drop), self);
        gtk_widget_add_controller(self->display, GTK_EVENT_CONTROLLER(drop));
    }

    self->toast_overlay = adw_toast_overlay_new();
    adw_toast_overlay_set_child(ADW_TOAST_OVERLAY(self->toast_overlay), self->display);

    toolbar = adw_toolbar_view_new();
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(toolbar), header);
    adw_toolbar_view_add_bottom_bar(ADW_TOOLBAR_VIEW(toolbar), status_box);
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(toolbar), self->toast_overlay);
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(self), toolbar);

    /* Capture on the WINDOW so input works no matter what has focus. */
    keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(on_key_pressed), self);
    g_signal_connect(keys, "key-released", G_CALLBACK(on_key_released), self);
    gtk_widget_add_controller(GTK_WIDGET(self), keys);

    focus = gtk_event_controller_focus_new();
    g_signal_connect(focus, "leave", G_CALLBACK(on_focus_leave), self);
    gtk_widget_add_controller(GTK_WIDGET(self), focus);

    self->status_id = 0;
    /* The current pad set is the baseline: no toast for pads that were
     * already plugged in at launch. */
    self->pad_generation = zxsession_gamepad_generation(session);
    self->sysact_id = g_timeout_add(250, sysact_drain_tick, self);
    update_status(self);

    /* ZXS_OPEN_CONTROLLERS=1 / ZXS_OPEN_KEYBOARD=1 / ZXS_OPEN_DEBUGGER=1 / ZXS_OPEN_SETTINGS=1
     * open those windows at launch, following the family's convention: the
     * way in when the app misbehaves before the menu is reachable. */
    {
        const char *env = g_getenv("ZXS_OPEN_CONTROLLERS");
        if (env && *env && *env != '0')
            zxs_controllers_toggle(GTK_WINDOW(self), session);
        env = g_getenv("ZXS_OPEN_KEYBOARD");
        if (env && *env && *env != '0')
            zxs_keyboard_toggle(GTK_WINDOW(self), session);
        env = g_getenv("ZXS_OPEN_DEBUGGER");
        if (env && *env && *env != '0')
            zxs_debugger_show(GTK_WINDOW(self), session);
        env = g_getenv("ZXS_OPEN_SETTINGS");
        if (env && *env && *env != '0')
            zxs_prefs_show(self, session, restart_session);
    }
    return GTK_WIDGET(self);
}
