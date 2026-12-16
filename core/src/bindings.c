/*
 * bindings -- the remappable key/gamepad table, the keyboard translator,
 * and every name the bindings editor and the settings store need.
 *
 * One flat target table (zxsession.h's ZX_TARGET_* indices): the 40 keys
 * of the Spectrum's matrix, the two joysticks' five contacts, then the
 * session's own actions. Each target holds at most one keysym and one gamepad
 * button. Rebinding STEALS -- a key drives exactly one target, because one
 * keystroke doing two things is worse than losing the old binding: the second
 * effect is invisible until it matters.
 *
 * The keys' bindings are used in POSITIONAL key mode; in NATURAL mode only
 * the joysticks' and the system actions' are (input.c).
 *
 * Seeds its defaults LAZILY so the table is usable with no session behind
 * it: a unit test with no settings store gets the documented default map.
 * Persisted as one packed "bindings" key holding only the entries that
 * differ from the defaults ("<target>.k:<keysym>" / "<target>.b:<button>").
 *
 * Keysyms are X11's, folded to lower case before lookup so a binding made
 * with 'z' still fires while Shift is held for something else. The numeric
 * keypad's keys are NOT folded onto the main block's (player 2 lives there),
 * except its Enter, which is Enter.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hid_keys.h"
#include "session_internal.h"

typedef struct {
    uint32_t keysym;
    int button;
} slot;

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static slot s_table[ZX_TARGET_COUNT];
static slot s_defaults[ZX_TARGET_COUNT];
static int s_seeded;
static struct zxsession *s_store;   /* whose settings hold "bindings" */

/* ---- defaults ------------------------------------------------------------- */

static void seed_key(int target, uint32_t keysym)
{
    s_defaults[target].keysym = keysym;
}

static void seed_button(int target, int button)
{
    s_defaults[target].button = button;
}

/* The defaults, by position on a host keyboard: the Spectrum's letters,
 * digits, SPACE and ENTER on the host's own; CAPS SHIFT on the Shifts (left),
 * SYMBOL SHIFT on Ctrl (left). Joystick 1 is the keypad's 8 2 4 6 with keypad
 * 0 to fire (the arrows are the Spectrum's cursor keys, CAPS 5-8, which
 * CONFIG and the editors use); joystick 2 has no keys (gamepads). The system
 * actions have no keys (the menus have them); F1, F5, F7-F12 are the
 * family's window and debugger keys and stay free of the machine.
 *
 * Gamepads: the D-pad and the left stick are a joystick's directions
 * (gamepad_sdl.c); South and East fire (the Competition Pro's two buttons). */
static void compute_defaults_locked(void)
{
    static const struct { int row, col; uint32_t key; } keys[] = {
        {0, 0, ZX_KEYSYM_LSHIFT}, {0, 1, 'z'}, {0, 2, 'x'}, {0, 3, 'c'}, {0, 4, 'v'},
        {1, 0, 'a'}, {1, 1, 's'}, {1, 2, 'd'}, {1, 3, 'f'}, {1, 4, 'g'},
        {2, 0, 'q'}, {2, 1, 'w'}, {2, 2, 'e'}, {2, 3, 'r'}, {2, 4, 't'},
        {3, 0, '1'}, {3, 1, '2'}, {3, 2, '3'}, {3, 3, '4'}, {3, 4, '5'},
        {4, 0, '0'}, {4, 1, '9'}, {4, 2, '8'}, {4, 3, '7'}, {4, 4, '6'},
        {5, 0, 'p'}, {5, 1, 'o'}, {5, 2, 'i'}, {5, 3, 'u'}, {5, 4, 'y'},
        {6, 0, ZX_KEYSYM_RETURN}, {6, 1, 'l'}, {6, 2, 'k'}, {6, 3, 'j'}, {6, 4, 'h'},
        {7, 0, ZX_KEYSYM_SPACE}, {7, 1, ZX_KEYSYM_LCTRL}, {7, 2, 'm'}, {7, 3, 'n'}, {7, 4, 'b'},
    };
    static const uint32_t joy1[ZX_JOY_PER_PORT] = {
        ZX_KEYSYM_KP_8, ZX_KEYSYM_KP_2, ZX_KEYSYM_KP_4, ZX_KEYSYM_KP_6, ZX_KEYSYM_KP_0,
    };
    static const int pad[ZX_JOY_PER_PORT] = {
        ZX_PAD_BTN_DPAD_UP, ZX_PAD_BTN_DPAD_DOWN, ZX_PAD_BTN_DPAD_LEFT, ZX_PAD_BTN_DPAD_RIGHT,
        ZX_PAD_BTN_SOUTH,
    };

    for (int t = 0; t < ZX_TARGET_COUNT; t++) {
        s_defaults[t].keysym = 0;
        s_defaults[t].button = ZX_PAD_BTN_NONE;
    }
    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++)
        seed_key(ZX_TARGET_KEY(keys[i].row, keys[i].col), keys[i].key);
    for (int a = 0; a < ZX_JOY_PER_PORT; a++) {
        seed_key(ZX_TARGET_JOY(0, a), joy1[a]);
        seed_button(ZX_TARGET_JOY(0, a), pad[a]);
        seed_button(ZX_TARGET_JOY(1, a), pad[a]);
    }
    /* the Competition Pro's second fire button: East is fire too, through
     * the gamepad layer's alias (gamepad_sdl.c), not a second binding */
}

static uint32_t fold(uint32_t keysym)
{
    if (keysym >= 'A' && keysym <= 'Z') return keysym + 32;
    if (keysym == ZX_KEYSYM_KP_ENTER) return ZX_KEYSYM_RETURN;
    return keysym;
}

/* ---- persistence ---------------------------------------------------------- */

static void apply_persisted_locked(const char *packed)
{
    const char *p = packed;
    while (p && *p) {
        int target = -1; char kind = 0; long value = 0;
        const char *end = strchr(p, ' ');
        if (sscanf(p, "%d.%c:%ld", &target, &kind, &value) == 3
            && target >= 0 && target < ZX_TARGET_COUNT) {
            if (kind == 'k') s_table[target].keysym = (uint32_t)value;
            else if (kind == 'b') s_table[target].button = (int)value;
        }
        if (!end) break;
        p = end + 1;
    }
}

static void pack_locked(char *out, size_t outsz)
{
    size_t len = 0;
    int t;
    out[0] = '\0';
    for (t = 0; t < ZX_TARGET_COUNT; t++) {
        if (s_table[t].keysym != s_defaults[t].keysym)
            len += (size_t)snprintf(out + len, outsz - len, "%s%d.k:%u",
                                    len ? " " : "", t, s_table[t].keysym);
        if (len >= outsz) break;
        if (s_table[t].button != s_defaults[t].button)
            len += (size_t)snprintf(out + len, outsz - len, "%s%d.b:%d",
                                    len ? " " : "", t, s_table[t].button);
        if (len >= outsz) break;
    }
}

static void persist_locked(void)
{
    char packed[8192];
    if (!s_store) return;
    pack_locked(packed, sizeof packed);
    zxsession_set_str(s_store, "bindings", packed);
}

static void ensure_seeded_locked(void)
{
    if (s_seeded) return;
    compute_defaults_locked();
    memcpy(s_table, s_defaults, sizeof s_table);
    s_seeded = 1;
}

void bindings_init(struct zxsession *s)
{
    pthread_mutex_lock(&s_lock);
    compute_defaults_locked();
    memcpy(s_table, s_defaults, sizeof s_table);
    s_seeded = 1;
    s_store = s;
    if (s)
        apply_persisted_locked(zxsession_get_str(s, "bindings", ""));
    pthread_mutex_unlock(&s_lock);
}

/* ---- lookups -------------------------------------------------------------- */

static int target_for_key_locked(uint32_t keysym)
{
    int t;
    if (!keysym) return -1;
    for (t = 0; t < ZX_TARGET_COUNT; t++)
        if (s_table[t].keysym == keysym) return t;
    return -1;
}

int zxsession_target_for_key(zxsession *s, uint32_t keysym)
{
    int t;
    (void)s;
    pthread_mutex_lock(&s_lock);
    ensure_seeded_locked();
    t = target_for_key_locked(fold(keysym));
    pthread_mutex_unlock(&s_lock);
    return t;
}

/* The joystick a target belongs to, or -1 for the machine-wide ones (keys,
 * the actions). */
static int target_port(int t)
{
    if (t >= ZX_TARGET_JOY(0, 0) && t < ZX_TARGET_SYSACT(0))
        return (t - ZX_TARGET_JOY(0, 0)) / ZX_JOY_PER_PORT;
    return -1;
}

/* Gamepad buttons are scoped to the pad's joystick: the same button index is
 * free to mean different things on the two, so only that joystick's targets
 * and the machine-wide ones are searched. */
int zxsession_target_for_button(zxsession *s, int port, int button)
{
    int t, found = -1;
    (void)s;
    if (button == ZX_PAD_BTN_NONE) return -1;
    pthread_mutex_lock(&s_lock);
    ensure_seeded_locked();
    if (port < 0 || port >= ZX_PLAYERS) port = 0;
    for (t = 0; t < ZX_JOY_PER_PORT; t++)
        if (s_table[ZX_TARGET_JOY(port, t)].button == button) {
            found = ZX_TARGET_JOY(port, t);
            break;
        }
    if (found < 0)
        for (t = 0; t < ZX_TARGET_COUNT; t++)
            if (target_port(t) < 0 && s_table[t].button == button) { found = t; break; }
    pthread_mutex_unlock(&s_lock);
    return found;
}

zx_binding zxsession_binding_get(zxsession *s, int target)
{
    zx_binding b = { 0, ZX_PAD_BTN_NONE };
    (void)s;
    if (target < 0 || target >= ZX_TARGET_COUNT) return b;
    pthread_mutex_lock(&s_lock);
    ensure_seeded_locked();
    b.keysym = s_table[target].keysym;
    b.button = s_table[target].button;
    pthread_mutex_unlock(&s_lock);
    return b;
}

/* A key may legitimately drive several targets (two players' controls can
 * be put on one key by hand). An explicit rebinding is the user saying
 * "this key does exactly this", so it displaces every holder -- and names
 * them all, comma-separated, so nothing is lost silently. */
static void describe_stolen(const int *victims, int nvictims, char *stolen,
                            int stolensz)
{
    int i, len = 0;
    if (!stolen || stolensz <= 0) return;
    stolen[0] = '\0';
    for (i = 0; i < nvictims && len < stolensz; i++)
        len += snprintf(stolen + len, (size_t)(stolensz - len), "%s%s",
                        i ? ", " : "", zx_target_name(victims[i]));
}

void zxsession_binding_set_key(zxsession *s, int target, uint32_t keysym,
                                  char *stolen, int stolensz)
{
    int victims[ZX_TARGET_COUNT], nvictims = 0, t;
    (void)s;
    if (target < 0 || target >= ZX_TARGET_COUNT) return;
    keysym = fold(keysym);
    pthread_mutex_lock(&s_lock);
    ensure_seeded_locked();
    if (keysym) {
        for (t = 0; t < ZX_TARGET_COUNT; t++)
            if (t != target && s_table[t].keysym == keysym) {
                s_table[t].keysym = 0;
                victims[nvictims++] = t;
            }
    }
    s_table[target].keysym = keysym;
    persist_locked();
    pthread_mutex_unlock(&s_lock);
    describe_stolen(victims, nvictims, stolen, stolensz);
}

void zxsession_binding_set_button(zxsession *s, int target, int button,
                                     char *stolen, int stolensz)
{
    int victims[ZX_TARGET_COUNT], nvictims = 0, t;
    int port = target_port(target);
    (void)s;
    if (target < 0 || target >= ZX_TARGET_COUNT) return;
    pthread_mutex_lock(&s_lock);
    ensure_seeded_locked();
    if (button != ZX_PAD_BTN_NONE) {
        for (t = 0; t < ZX_TARGET_COUNT; t++) {
            int tport = target_port(t);
            /* steal only within the same scope: this joystick, or the
             * machine-wide targets, which every pad reaches */
            if (t != target && s_table[t].button == button
                && (tport == port || tport < 0 || port < 0)) {
                s_table[t].button = ZX_PAD_BTN_NONE;
                victims[nvictims++] = t;
            }
        }
    }
    s_table[target].button = button;
    persist_locked();
    pthread_mutex_unlock(&s_lock);
    describe_stolen(victims, nvictims, stolen, stolensz);
}

void zxsession_bindings_reset(zxsession *s)
{
    (void)s;
    pthread_mutex_lock(&s_lock);
    compute_defaults_locked();
    memcpy(s_table, s_defaults, sizeof s_table);
    s_seeded = 1;
    if (s_store) zxsession_set_str(s_store, "bindings", "");
    pthread_mutex_unlock(&s_lock);
}

/* ---- names ---------------------------------------------------------------- */

static const char *const joy_names[ZX_JOY_PER_PORT] = {
    "Up", "Down", "Left", "Right", "Fire",
};
static const char *const sysact_names[ZX_SYSACT_COUNT] = {
    "Debugger Stop", "Power Cycle", "Reset", "Card Button", "Card Mode", "Tape Play",
};

const char *zx_target_name(int target)
{
    static char buf[64];
    if (!zx_target_valid(target)) return "";
    if (target < ZX_KEY_TARGETS) {
        snprintf(buf, sizeof buf, "Key: %s",
                 zx_key_name(target / ZX_KEY_COLS, target % ZX_KEY_COLS));
        return buf;
    }
    if (target < ZX_TARGET_SYSACT(0)) {
        int j = target - ZX_TARGET_JOY(0, 0);
        snprintf(buf, sizeof buf, "Joystick %d: %s", j / ZX_JOY_PER_PORT + 1,
                 joy_names[j % ZX_JOY_PER_PORT]);
        return buf;
    }
    return sysact_names[target - ZX_TARGET_SYSACT(0)];
}

const char *zx_target_short_name(int target)
{
    if (!zx_target_valid(target)) return "";
    if (target < ZX_KEY_TARGETS)
        return zx_key_name(target / ZX_KEY_COLS, target % ZX_KEY_COLS);
    if (target < ZX_TARGET_SYSACT(0))
        return joy_names[(target - ZX_TARGET_JOY(0, 0)) % ZX_JOY_PER_PORT];
    return sysact_names[target - ZX_TARGET_SYSACT(0)];
}

static const char *const pad_button_names[ZX_PAD_BTN_COUNT] = {
    "A", "B", "X", "Y", "Back", "Guide", "Start", "Left Stick", "Right Stick",
    "Left Shoulder", "Right Shoulder", "D-pad Up", "D-pad Down", "D-pad Left",
    "D-pad Right", "Left Trigger", "Right Trigger",
};

const char *zx_pad_button_name(int button)
{
    static char buf[32];
    if (ZX_PAD_BTN_IS_NAMED(button)) return pad_button_names[button];
    if (ZX_PAD_BTN_IS_RAW(button)) {
        snprintf(buf, sizeof buf, "Button %d", button - ZX_PAD_BTN_RAW_BASE);
        return buf;
    }
    if (ZX_PAD_BTN_IS_HAT(button)) {
        static const char *const dirs[ZX_PAD_HAT_DIRS] =
            { "Up", "Up-Right", "Right", "Down-Right", "Down", "Down-Left",
              "Left", "Up-Left" };
        int h = (button - ZX_PAD_HAT_BASE) / ZX_PAD_HAT_DIRS;
        int d = (button - ZX_PAD_HAT_BASE) % ZX_PAD_HAT_DIRS;
        snprintf(buf, sizeof buf, "Hat %d %s", h, dirs[d]);
        return buf;
    }
    return "";
}

int zxsession_keysym_name(uint32_t keysym, char *dst, int dstsz)
{
    const char *name = NULL;
    if (!dst || dstsz <= 0) return 0;
    switch (keysym) {
    case 0: name = ""; break;
    case ZX_KEYSYM_UP: name = "Up"; break;
    case ZX_KEYSYM_DOWN: name = "Down"; break;
    case ZX_KEYSYM_LEFT: name = "Left"; break;
    case ZX_KEYSYM_RIGHT: name = "Right"; break;
    case ZX_KEYSYM_ESCAPE: name = "Escape"; break;
    case ZX_KEYSYM_RETURN: name = "Return"; break;
    case ZX_KEYSYM_BACKSPACE: name = "Backspace"; break;
    case ZX_KEYSYM_TAB: name = "Tab"; break;
    case ZX_KEYSYM_SPACE: name = "Space"; break;
    case ZX_KEYSYM_LSHIFT: name = "Left Shift"; break;
    case ZX_KEYSYM_RSHIFT: name = "Right Shift"; break;
    case ZX_KEYSYM_LCTRL: name = "Left Ctrl"; break;
    case ZX_KEYSYM_RCTRL: name = "Right Ctrl"; break;
    case ZX_KEYSYM_LALT: name = "Left Alt"; break;
    case ZX_KEYSYM_RALT: name = "Right Alt"; break;
    case ZX_KEYSYM_KP_ENTER: name = "Keypad Enter"; break;
    case ZX_KEYSYM_KP_MULTIPLY: name = "Keypad *"; break;
    case ZX_KEYSYM_KP_DIVIDE: name = "Keypad /"; break;
    case ZX_KEYSYM_KP_PERIOD: name = "Keypad ."; break;
    case 0xffab: name = "Keypad +"; break;
    case 0xffad: name = "Keypad -"; break;
    case 0xffff: name = "Delete"; break;
    case 0xff63: name = "Insert"; break;
    case 0xff50: name = "Home"; break;
    case 0xff57: name = "End"; break;
    case 0xff55: name = "Page Up"; break;
    case 0xff56: name = "Page Down"; break;
    case 0xffe5: name = "Caps Lock"; break;
    case 0xff13: name = "Pause"; break;
    default: break;
    }
    if (name) return snprintf(dst, (size_t)dstsz, "%s", name);
    if (keysym >= ZX_KEYSYM_F1 && keysym <= ZX_KEYSYM_F12)
        return snprintf(dst, (size_t)dstsz, "F%u", keysym - ZX_KEYSYM_F1 + 1);
    if (keysym >= ZX_KEYSYM_KP_0 && keysym <= ZX_KEYSYM_KP_9)
        return snprintf(dst, (size_t)dstsz, "Keypad %u", keysym - ZX_KEYSYM_KP_0);
    if (keysym >= 0x21 && keysym <= 0x7e) {
        char c = (char)keysym;
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        return snprintf(dst, (size_t)dstsz, "%c", c);
    }
    if (keysym >= ZXSESSION_KEYSYM_HID_BASE
        && keysym <= ZXSESSION_KEYSYM_HID_BASE + ZXSESSION_HID_USAGE_MAX) {
        const char *hid = zx_hid_usage_name(keysym - ZXSESSION_KEYSYM_HID_BASE);
        if (hid) return snprintf(dst, (size_t)dstsz, "%s", hid);
        return snprintf(dst, (size_t)dstsz, "HID 0x%02X",
                        (unsigned)(keysym - ZXSESSION_KEYSYM_HID_BASE));
    }
    return snprintf(dst, (size_t)dstsz, "Key 0x%X", keysym);
}

/* ---- the system actions' keys ------------------------------------------- */

int zxsession_key_sysaction(zxsession *s, uint32_t keysym)
{
    int t;
    t = zxsession_target_for_key(s, keysym);
    if (t < ZX_TARGET_SYSACT(0)) return -1;
    return t - ZX_TARGET_SYSACT(0);
}
