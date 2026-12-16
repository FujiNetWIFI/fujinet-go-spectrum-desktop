/*
 * The Preferences dialog: a programmatic AdwPreferencesDialog, no .ui file.
 *
 * Pages: Machine, Display, Audio, Input, FujiNet, named as Help's contexts
 * ("prefs/Machine", "prefs/Display", "prefs/Audio", "prefs/Input",
 * "prefs/FujiNet"). The volume, the border, the aspect, smooth scaling, the
 * key mode, the joystick interfaces, the card's three settings and its mode
 * apply LIVE. Everything else is read when the machine powers up; those rows
 * mark the dialog dirty, and closing it power-cycles the session once
 * (zxsession_restart).
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "prefs.h"

#include "controllers/controllers_window.h"
#include "fujilog.h"
#include "help/help_window.h"
#include "window.h"

#include <string.h>

#define MAX_PAD_ROWS 8

typedef struct {
    ZxsWindow *window;
    zxsession *session;
    void (*restart)(ZxsWindow *window);
    gboolean dirty;
    gboolean syncing;           /* a row is being set back: not a change */
    AdwDialog *dialog;
    GtkWidget *pad_group;
    GtkWidget *pad_rows[MAX_PAD_ROWS + 1];
    int pad_row_count;
    unsigned pad_generation;
    guint pad_timer;
} PrefsState;

/* What a row does when it changes. */
enum {
    ROW_RESTART = -1,   /* read at power-up: power-cycle on close */
    ROW_KEYMODE = -2,   /* live */
    ROW_ASPECT = -3,    /* live */
    ROW_SMOOTH = -4,    /* live */
    ROW_BORDER = -5,    /* live */
    ROW_JOY1 = -6,      /* live */
    ROW_JOY2 = -7,      /* live */
    ROW_CARDMODE = -8,  /* live: the session power-cycles itself */
};

typedef struct {
    PrefsState *state;
    const char *key;
    int def;
    int kind;
} RowBinding;

static void binding_free(gpointer p, GClosure *closure)
{
    (void)closure;
    g_free(p);
}

static RowBinding *binding_new(PrefsState *state, const char *key, int def, int kind)
{
    RowBinding *b = g_new0(RowBinding, 1);
    b->state = state;
    b->key = key;
    b->def = def;
    b->kind = kind;
    return b;
}

static const char *aspect_name(int i)
{
    static const char *const names[] = { "TV shape", "Square dots", NULL };
    return (i >= 0 && i < 2) ? names[i] : NULL;
}

static const char *keymode_name(int i)
{
    static const char *const names[] = { "Natural", "Positional", NULL };
    return (i >= 0 && i < 2) ? names[i] : NULL;
}

static const char *ay_name(int i)
{
    static const char *const names[] = { "Mono", "ACB", "ABC", NULL };
    return (i >= 0 && i < 3) ? names[i] : NULL;
}

static const char *border_name(int i)
{
    static const char *const names[] = { "Full (320 x 240)", "Small (288 x 216)",
                                         "None (256 x 192)", NULL };
    return (i >= 0 && i < ZX_BORDER_COUNT) ? names[i] : NULL;
}

static const char *joytype_name(int i)
{
    return i >= 0 && i < ZX_JOYTYPE_COUNT ? zx_joytype_name(i) : NULL;
}

static const char *cardmode_name(int i)
{
    return i >= 0 && i < ZX_CARD_MODE_COUNT ? zx_card_mode_name(i) : NULL;
}

static const char *machine_name(int i)
{
    return i >= 0 && i < ZX_MACHINE_COUNT ? zx_machine_name(i) : NULL;
}

static GtkWidget *info_row(const char *title, const char *subtitle)
{
    GtkWidget *row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
    if (subtitle)
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), subtitle);
    return row;
}

/* ---- generic rows ------------------------------------------------------------ */

static void combo_changed(GObject *row, GParamSpec *pspec, gpointer user_data)
{
    RowBinding *b = user_data;
    int sel = (int)adw_combo_row_get_selected(ADW_COMBO_ROW(row));
    (void)pspec;
    if (b->state->syncing)
        return;
    if (b->kind == ROW_ASPECT) {
        zxsession_set_int(b->state->session, b->key, sel);
        zxs_window_apply_aspect(b->state->window, sel);
        return;
    }
    if (b->kind == ROW_KEYMODE) {
        zxsession_set_int(b->state->session, b->key, sel);
        zxsession_set_key_mode(b->state->session, sel);
        return;
    }
    if (b->kind == ROW_BORDER) {
        zxsession_set_border(b->state->session, sel);
        zxsession_set_int(b->state->session, b->key, sel);
        zxs_window_apply_aspect(b->state->window, 0);
        return;
    }
    if (b->kind == ROW_JOY1 || b->kind == ROW_JOY2) {
        zxsession_set_joy_type(b->state->session, b->kind == ROW_JOY1 ? 0 : 1, sel);
        zxsession_set_int(b->state->session, b->key, sel);
        return;
    }
    if (b->kind == ROW_CARDMODE) {
        if (zxsession_card_mode(b->state->session) != sel) {
            zxsession_set_card_mode(b->state->session, sel);
            zxsession_set_int(b->state->session, b->key, sel);
        }
        return;
    }
    if (zxsession_get_int(b->state->session, b->key, b->def) == sel)
        return;
    zxsession_set_int(b->state->session, b->key, sel);
    b->state->dirty = TRUE;
}

/* The card's three settings: live, kept by the card, not the store. */
static void card_switch_changed(GObject *row, GParamSpec *pspec, gpointer user_data)
{
    PrefsState *state = g_object_get_data(row, "prefs-state");
    unsigned bit = GPOINTER_TO_UINT(user_data);
    (void)pspec;
    if (adw_switch_row_get_active(ADW_SWITCH_ROW(row)))
        zxsession_card_set_settings(state->session, bit, 0);
    else
        zxsession_card_set_settings(state->session, 0, bit);
}

static GtkWidget *card_switch_row(PrefsState *state, const char *title,
                                  const char *subtitle, unsigned bit)
{
    GtkWidget *row = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(row), subtitle);
    adw_switch_row_set_active(ADW_SWITCH_ROW(row),
                              (zxsession_card_settings(state->session) & bit) != 0);
    g_object_set_data(G_OBJECT(row), "prefs-state", state);
    g_signal_connect(row, "notify::active", G_CALLBACK(card_switch_changed),
                     GUINT_TO_POINTER(bit));
    return row;
}

static void switch_changed(GObject *row, GParamSpec *pspec, gpointer user_data)
{
    RowBinding *b = user_data;
    int on = adw_switch_row_get_active(ADW_SWITCH_ROW(row)) ? 1 : 0;
    (void)pspec;
    if (zxsession_get_int(b->state->session, b->key, b->def) == on)
        return;
    zxsession_set_int(b->state->session, b->key, on);
    if (b->kind == ROW_SMOOTH)
        zxs_window_apply_smooth(b->state->window, on != 0);
    else
        b->state->dirty = TRUE;
}

static void volume_changed(GtkRange *range, gpointer user_data)
{
    PrefsState *state = user_data;
    zxsession_set_volume(state->session, (int)gtk_range_get_value(range));
}

static GtkWidget *combo_row(PrefsState *state, const char *title,
                            const char *subtitle, const char *key, int def,
                            const char *(*name_fn)(int), int kind)
{
    GtkWidget *row = adw_combo_row_new();
    GtkStringList *model = gtk_string_list_new(NULL);
    int i;

    for (i = 0; name_fn(i); i++)
        gtk_string_list_append(model, name_fn(i));
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
    if (subtitle)
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), subtitle);
    adw_combo_row_set_model(ADW_COMBO_ROW(row), G_LIST_MODEL(model));
    adw_combo_row_set_selected(ADW_COMBO_ROW(row),
        kind == ROW_CARDMODE ? (guint)zxsession_card_mode(state->session)
                             : (guint)zxsession_get_int(state->session, key, def));
    g_signal_connect_data(row, "notify::selected", G_CALLBACK(combo_changed),
                          binding_new(state, key, def, kind), binding_free, 0);
    g_object_unref(model);
    return row;
}

static GtkWidget *switch_row(PrefsState *state, const char *title,
                             const char *subtitle, const char *key, int def,
                             int kind)
{
    GtkWidget *row = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
    if (subtitle)
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), subtitle);
    adw_switch_row_set_active(ADW_SWITCH_ROW(row),
                              zxsession_get_int(state->session, key, def));
    g_signal_connect_data(row, "notify::active", G_CALLBACK(switch_changed),
                          binding_new(state, key, def, kind), binding_free, 0);
    return row;
}

#define EXTERNAL_PLACEHOLDER "127.0.0.1:11530"

/* The address field: valid text (or none, meaning 127.0.0.1:11530) is saved
 * and marks the machine dirty; anything else is flagged and not saved. */
static void addr_changed(GtkEditable *entry, gpointer user_data)
{
    PrefsState *state = user_data;
    const char *text = gtk_editable_get_text(entry);
    char host[64];
    int port;

    if (zxsession_parse_hostport(text, host, sizeof host, &port) != 0) {
        gtk_widget_add_css_class(GTK_WIDGET(entry), "error");
        return;
    }
    gtk_widget_remove_css_class(GTK_WIDGET(entry), "error");
    if (g_strcmp0(zxsession_get_str(state->session, "fujinet_external_addr", ""),
                  text) == 0)
        return;
    zxsession_set_str(state->session, "fujinet_external_addr", text);
    state->dirty = TRUE;
}

static void external_toggled(GObject *row, GParamSpec *pspec, gpointer user_data)
{
    gtk_widget_set_sensitive(GTK_WIDGET(user_data),
                             adw_switch_row_get_active(ADW_SWITCH_ROW(row)));
    (void)pspec;
}

/* ---- gamepads: one row per pad, with the stick it drives ------------------ */

static void pad_assign_changed(GObject *row, GParamSpec *pspec, gpointer user_data)
{
    PrefsState *state = user_data;
    int idx = GPOINTER_TO_INT(g_object_get_data(row, "pad-index"));
    int sel = (int)adw_combo_row_get_selected(ADW_COMBO_ROW(row));
    (void)pspec;
    zxsession_gamepad_assign(state->session, idx, sel - 1);
}

static void rebuild_pad_rows(PrefsState *state)
{
    static const char *const choices[] = { "Automatic", "Joystick 1", "Joystick 2", NULL };
    int i, n = zxsession_gamepad_count(state->session);
    char name[128], sub[64];

    for (i = 0; i < state->pad_row_count; i++)
        adw_preferences_group_remove(ADW_PREFERENCES_GROUP(state->pad_group), state->pad_rows[i]);
    state->pad_row_count = 0;

    if (n == 0) {
        GtkWidget *row = info_row("No gamepads connected",
                                  "Plug one in: it is picked up as it appears");
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(state->pad_group), row);
        state->pad_rows[state->pad_row_count++] = row;
        return;
    }
    for (i = 0; i < n && i < MAX_PAD_ROWS; i++) {
        GtkWidget *row = adw_combo_row_new();
        GtkStringList *model = gtk_string_list_new(choices);
        int eff = zxsession_gamepad_effective_port(state->session, i);
        zxsession_gamepad_name(state->session, i, name, sizeof name);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), name);
        if (eff >= 0)
            g_snprintf(sub, sizeof sub, "Driving joystick %d", eff + 1);
        else
            g_snprintf(sub, sizeof sub, "Driving nothing");
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), sub);
        adw_combo_row_set_model(ADW_COMBO_ROW(row), G_LIST_MODEL(model));
        adw_combo_row_set_selected(ADW_COMBO_ROW(row),
            (guint)(zxsession_gamepad_assignment(state->session, i) + 1));
        g_object_set_data(G_OBJECT(row), "pad-index", GINT_TO_POINTER(i));
        g_signal_connect(row, "notify::selected", G_CALLBACK(pad_assign_changed), state);
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(state->pad_group), row);
        state->pad_rows[state->pad_row_count++] = row;
        g_object_unref(model);
    }
}

static gboolean pad_tick(gpointer user_data)
{
    PrefsState *state = user_data;
    unsigned gen = zxsession_gamepad_generation(state->session);
    if (gen != state->pad_generation) {
        state->pad_generation = gen;
        rebuild_pad_rows(state);
    }
    return G_SOURCE_CONTINUE;
}

/* ---- FujiNet ------------------------------------------------------------------ */

static void on_open_webui(GtkButton *b, gpointer user_data)
{
    PrefsState *state = user_data;
    (void)b;
    if (!zxsession_fujinet_running(state->session)) {
        adw_preferences_dialog_add_toast(ADW_PREFERENCES_DIALOG(state->dialog),
                                         adw_toast_new(zxsession_fujinet_external(state->session)
                                                       ? "FujiNet is external: use its own web UI"
                                                       : "FujiNet is not running"));
        return;
    }
    zxs_fujiconfig_show(GTK_WINDOW(state->window), state->session);
}

/* ---- the Machine page --------------------------------------------------------- */

static void build_roms_group(PrefsState *state, AdwPreferencesPage *page)
{
    AdwPreferencesGroup *group = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    int i;

    (void)state;
    adw_preferences_group_set_title(group, "Built-in ROMs");
    adw_preferences_group_set_description(group,
        "The Spectrum's ROMs are inside the app; there is nothing to import.");
    for (i = 0; i < zxsession_rom_item_count(); i++) {
        const zx_rom_item *it = zxsession_rom_item(i);
        GtkWidget *r = adw_action_row_new();
        char sub[240];

        g_snprintf(sub, sizeof sub, "%s \xc2\xb7 %s \xc2\xb7 %u bytes \xc2\xb7 CRC-32 %08X",
                   it->file, it->machines, it->size, it->crc);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(r), it->name);
        adw_action_row_set_subtitle(ADW_ACTION_ROW(r), sub);
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(r), FALSE);
        adw_preferences_group_add(group, r);
    }
    adw_preferences_page_add(page, group);
}

/* ---- the bindings, listed (edited in the Controllers window's Map mode) ------ */

static void build_bindings_group(PrefsState *state, AdwPreferencesPage *page)
{
    AdwPreferencesGroup *group = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    GtkWidget *exp = adw_expander_row_new();
    int t;

    adw_preferences_group_set_title(group, "Bindings");
    adw_preferences_group_set_description(group,
        "Every control's key and gamepad button. Change them in the Controllers "
        "window (F9): Map, click a control, press the key or button; Clear and "
        "Defaults are there too.");
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(exp), "All bindings");
    adw_expander_row_set_subtitle(ADW_EXPANDER_ROW(exp), "Key \xc2\xb7 gamepad button");
    for (t = 0; t < ZX_TARGET_COUNT; t++) {
        zx_binding b;
        GtkWidget *r;
        char key[48] = "none", sub[128];
        const char *btn;

        if (!zx_target_valid(t))
            continue;
        b = zxsession_binding_get(state->session, t);
        if (b.keysym)
            zxsession_keysym_name(b.keysym, key, sizeof key);
        btn = b.button != ZX_PAD_BTN_NONE ? zx_pad_button_name(b.button) : "none";
        g_snprintf(sub, sizeof sub, "%s \xc2\xb7 %s", key, btn ? btn : "none");
        r = adw_action_row_new();
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(r), FALSE);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(r), zx_target_name(t));
        adw_action_row_set_subtitle(ADW_ACTION_ROW(r), sub);
        adw_expander_row_add_row(ADW_EXPANDER_ROW(exp), r);
    }
    adw_preferences_group_add(group, exp);
    adw_preferences_page_add(page, group);
}

/* ---- the dialog -------------------------------------------------------------- */

static void prefs_closed(AdwDialog *dialog, gpointer user_data)
{
    PrefsState *state = user_data;
    g_object_set_data(G_OBJECT(dialog), "prefs-state", NULL);
    if (state->pad_timer) g_source_remove(state->pad_timer);
    state->pad_timer = 0;
    zxsession_settings_flush(state->session);
    if (state->dirty && state->restart)
        state->restart(state->window);
    g_free(state);
}

/* name is Help's context suffix ("prefs/<name>") and the page's name. */
static AdwPreferencesPage *new_page(const char *title, const char *name, const char *icon)
{
    AdwPreferencesPage *page = ADW_PREFERENCES_PAGE(adw_preferences_page_new());
    adw_preferences_page_set_title(page, title);
    adw_preferences_page_set_name(page, name);
    adw_preferences_page_set_icon_name(page, icon);
    return page;
}

/* A group; the first on a page carries the page's Help button. */
static AdwPreferencesGroup *new_group(AdwPreferencesPage *page, const char *title,
                                      const char *description)
{
    AdwPreferencesGroup *g = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    adw_preferences_group_set_title(g, title);
    if (description)
        adw_preferences_group_set_description(g, description);
    if (!g_object_get_data(G_OBJECT(page), "zxs-help-done")) {
        char ctx[64];
        g_snprintf(ctx, sizeof ctx, "prefs/%s", adw_preferences_page_get_name(page));
        adw_preferences_group_set_header_suffix(g, zxs_help_button(ctx));
        g_object_set_data(G_OBJECT(page), "zxs-help-done", GINT_TO_POINTER(1));
    }
    adw_preferences_page_add(page, g);
    return g;
}

static void on_open_controllers(GtkButton *b, gpointer user_data)
{
    PrefsState *state = user_data;
    (void)b;
    zxs_controllers_show(GTK_WINDOW(state->window), state->session);
}

static void on_reset_controls(GtkButton *b, gpointer user_data)
{
    PrefsState *state = user_data;
    (void)b;
    zxsession_bindings_reset(state->session);
    adw_preferences_dialog_add_toast(ADW_PREFERENCES_DIALOG(state->dialog),
                                     adw_toast_new("Controls back to their defaults"));
}

void zxs_prefs_show(ZxsWindow *parent, zxsession *session,
                    void (*restart)(ZxsWindow *parent))
{
    PrefsState *state = g_new0(PrefsState, 1);
    AdwPreferencesDialog *dialog = ADW_PREFERENCES_DIALOG(adw_preferences_dialog_new());
    AdwPreferencesPage *machine = new_page("Machine", "Machine", "applications-games-symbolic");
    AdwPreferencesPage *video = new_page("Display", "Display", "video-display-symbolic");
    AdwPreferencesPage *audio = new_page("Audio", "Audio", "audio-speakers-symbolic");
    AdwPreferencesPage *input = new_page("Input", "Input", "input-gaming-symbolic");
    AdwPreferencesPage *net = new_page("FujiNet", "FujiNet", "network-wireless-symbolic");
    AdwPreferencesGroup *group, *external_group;
    GtkWidget *external, *addr, *row;

    state->window = parent;
    state->session = session;
    state->restart = restart;
    state->dialog = ADW_DIALOG(dialog);
    g_object_set_data(G_OBJECT(dialog), "prefs-state", state);

    adw_dialog_set_title(ADW_DIALOG(dialog), "Preferences");
    adw_dialog_set_content_width(ADW_DIALOG(dialog), 640);

    /* ---- the machine: applied by a power cycle when the dialog closes */
    group = new_group(machine, "Spectrum",
        "Applied when Preferences closes, with a power cycle.");
    adw_preferences_group_add(group,
        combo_row(state, "Model", NULL, "machine", ZX_MACHINE_48K, machine_name, ROW_RESTART));
    adw_preferences_group_add(group,
        switch_row(state, "Tape traps", "LOAD and SAVE through the ROM's traps: "
                   "instant tape loading", "tape_traps", 1, ROW_RESTART));
    adw_preferences_group_add(group,
        switch_row(state, "Fast loading", "Run flat out while a tape plays",
                   "fastload", 1, ROW_RESTART));
    adw_preferences_group_add(group,
        switch_row(state, "Accelerate loaders", "FUSE's loader acceleration for "
                   "turbo and custom loaders", "accelerate_loader", 1, ROW_RESTART));
    adw_preferences_group_add(group,
        switch_row(state, "Issue 2 keyboard", "The 48K's Issue 2 keyboard behaviour "
                   "(some old games need it)", "issue2", 0, ROW_RESTART));

    group = new_group(machine, "FujiNet card",
        "The card in the edge connector. Changing its mode power cycles at once.");
    adw_preferences_group_add(group,
        combo_row(state, "Card", "FujiNet: CONFIG and the % statements; SpectraNet: "
                  "the real SpectraNet firmware over FujiNet; or no card",
                  "card_mode", ZX_CARD_FUJINET, cardmode_name, ROW_CARDMODE));
    adw_preferences_group_add(group,
        card_switch_row(state, "% statements", "The card answers RST 8 (the % "
                        "commands in BASIC)", ZX_CARD_SET_RST8));
    adw_preferences_group_add(group,
        card_switch_row(state, "ZX Printer", "Answer port FBh as a ZX Printer",
                        ZX_CARD_SET_ZXPRINTER));
    adw_preferences_group_add(group,
        card_switch_row(state, "Kempston port", "The Kempston joystick on the card's DE9",
                        ZX_CARD_SET_KEMPSTON));
    build_roms_group(state, machine);
    adw_preferences_dialog_add(dialog, machine);

    /* ---- the picture */
    group = new_group(video, "Display", NULL);
    adw_preferences_group_add(group,
        combo_row(state, "Border", "How much border shows around the screen",
                  "border", ZX_BORDER_FULL, border_name, ROW_BORDER));
    adw_preferences_group_add(group,
        combo_row(state, "Aspect", "The picture's shape: a TV's, or square dots",
                  "aspect", 0, aspect_name, ROW_ASPECT));
    adw_preferences_group_add(group,
        switch_row(state, "Smooth scaling", "Blend the pixels when the picture is "
                   "scaled, instead of keeping them sharp", "smooth", 0, ROW_SMOOTH));
    adw_preferences_dialog_add(dialog, video);

    /* ---- sound */
    group = new_group(audio, "Audio", NULL);
    adw_preferences_group_add(group,
        switch_row(state, "Enable audio", "Open the system audio device "
                   "(applied when Preferences closes)", "enable_audio", 1, ROW_RESTART));
    row = adw_action_row_new();
    {
        GtkWidget *scale = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 100, 5);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), "Volume");
        gtk_range_set_value(GTK_RANGE(scale), zxsession_get_int(session, "volume", 100));
        gtk_widget_set_size_request(scale, 200, -1);
        gtk_widget_set_valign(scale, GTK_ALIGN_CENTER);
        g_signal_connect(scale, "value-changed", G_CALLBACK(volume_changed), state);
        adw_action_row_add_suffix(ADW_ACTION_ROW(row), scale);
        adw_preferences_group_add(group, row);
    }
    adw_preferences_group_add(group,
        combo_row(state, "AY stereo", "How the 128K family's three AY channels "
                  "are placed (applied when Preferences closes)",
                  "ay_stereo", 1, ay_name, ROW_RESTART));
    adw_preferences_dialog_add(dialog, audio);

    /* ---- input */
    group = new_group(input, "Keyboard",
        "Natural: what you type is what the Spectrum gets (Ctrl is SYMBOL SHIFT). "
        "Positional: keys by their place on the matrix, held while down, for games.");
    adw_preferences_group_add(group,
        combo_row(state, "Key mode", NULL, "key_mode", ZX_KEYMODE_NATURAL,
                  keymode_name, ROW_KEYMODE));
    adw_preferences_group_add(group,
        combo_row(state, "Joystick 1 interface", "What the machine sees for joystick 1",
                  "joy1_type", ZX_JOYTYPE_KEMPSTON, joytype_name, ROW_JOY1));
    adw_preferences_group_add(group,
        combo_row(state, "Joystick 2 interface", "What the machine sees for joystick 2",
                  "joy2_type", ZX_JOYTYPE_SINCLAIR1, joytype_name, ROW_JOY2));
    adw_preferences_group_add(group,
        switch_row(state, "Enable gamepads", "Poll USB/Bluetooth gamepads "
                   "(applied when Preferences closes)", "enable_gamepad", 1, ROW_RESTART));

    group = new_group(input, "Gamepads",
        "Assigned to the two joysticks in connection order unless chosen here.");
    state->pad_group = GTK_WIDGET(group);
    rebuild_pad_rows(state);
    state->pad_generation = zxsession_gamepad_generation(session);

    group = new_group(input, "Controls",
        "Keys and gamepad buttons are mapped in the Controllers window (F9): press Map, "
        "choose a control, then press the key or gamepad button to give it.");
    {
        GtkWidget *ctl = info_row("Controllers window", "The Spectrum's two joysticks, its case and the card's buttons");
        GtkWidget *rst = info_row("Defaults", "Put every key and gamepad button back to its default");
        GtkWidget *open = gtk_button_new_with_label("Open");
        GtkWidget *reset = gtk_button_new_with_label("Defaults");
        gtk_widget_set_valign(open, GTK_ALIGN_CENTER);
        gtk_widget_set_valign(reset, GTK_ALIGN_CENTER);
        g_signal_connect(open, "clicked", G_CALLBACK(on_open_controllers), state);
        g_signal_connect(reset, "clicked", G_CALLBACK(on_reset_controls), state);
        adw_action_row_add_suffix(ADW_ACTION_ROW(ctl), open);
        adw_action_row_add_suffix(ADW_ACTION_ROW(rst), reset);
        adw_preferences_group_add(group, ctl);
        adw_preferences_group_add(group, rst);
    }
    build_bindings_group(state, input);
    adw_preferences_dialog_add(dialog, input);

    /* ---- FujiNet */
    external_group = new_group(net, "FujiNet", NULL);
    adw_preferences_group_add(external_group,
        switch_row(state, "Enable FujiNet",
                   "Run the in-process FujiNet the card dials into. Off "
                   "means no network and a link-down card (applied when "
                   "Preferences closes).",
                   "enable_fujinet", 1, ROW_RESTART));
    external = switch_row(state, "Use external FujiNet",
                          "Skip the built-in FujiNet and dial another instance "
                          "at the address below (host:port, e.g. 192.168.1.20:11530; "
                          "empty is " EXTERNAL_PLACEHOLDER "). Set that instance's BoIP "
                          "listener to match (applied when Preferences closes).",
                          "fujinet_external", 0, ROW_RESTART);
    addr = adw_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(addr), "Address");
    gtk_widget_set_tooltip_text(addr, "host:port, or just a port; empty is " EXTERNAL_PLACEHOLDER);
    gtk_editable_set_text(GTK_EDITABLE(addr),
                          zxsession_get_str(session, "fujinet_external_addr", ""));
    g_signal_connect(addr, "changed", G_CALLBACK(addr_changed), state);
    gtk_widget_set_sensitive(addr, adw_switch_row_get_active(ADW_SWITCH_ROW(external)));
    g_signal_connect(external, "notify::active", G_CALLBACK(external_toggled), addr);
    adw_preferences_group_add(external_group, external);
    adw_preferences_group_add(external_group, addr);
    {
        GtkWidget *web = info_row("Web UI",
                                  zxsession_fujinet_external(session)
                                      ? "FujiNet is external"
                                      : zxsession_fujinet_webui_url(session));
        GtkWidget *open = gtk_button_new_with_label("Open");
        GtkWidget *sd = info_row("SD folder", zxsession_sd_path(session));
        gtk_widget_set_valign(open, GTK_ALIGN_CENTER);
        g_signal_connect(open, "clicked", G_CALLBACK(on_open_webui), state);
        adw_action_row_set_subtitle_selectable(ADW_ACTION_ROW(web), TRUE);
        adw_action_row_add_suffix(ADW_ACTION_ROW(web), open);
        adw_preferences_group_add(external_group, web);
        adw_action_row_set_subtitle_selectable(ADW_ACTION_ROW(sd), TRUE);
        adw_preferences_group_add(external_group, sd);
    }
    adw_preferences_dialog_add(dialog, net);

    g_signal_connect(dialog, "closed", G_CALLBACK(prefs_closed), state);
    adw_preferences_dialog_set_visible_page_name(dialog, "Machine");
    state->pad_timer = g_timeout_add(1000, pad_tick, state);
    adw_dialog_present(ADW_DIALOG(dialog), GTK_WIDGET(parent));
}
