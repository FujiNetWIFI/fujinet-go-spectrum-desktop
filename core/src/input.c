/*
 * input.c -- the keyboard and the joysticks from every source, the host
 * keyboard's NATURAL mapping, typing and paste, the system actions, and the
 * keyboard's names.
 *
 * Every target (a matrix key, a joystick contact) is held by a set of sources
 * (session_internal.h's SRC_*: the keyboard, the windows' pointer, each
 * gamepad's buttons and each one's stick), so letting go of one never releases
 * another. What they hold together goes to the host as the matrix KEY-SCAN
 * reads and each port's joystick bits.
 *
 * NATURAL mode (the default) holds the Spectrum keys a host key means for as
 * long as it is down: a letter or digit its own key (host Shift is CAPS
 * SHIFT, Ctrl or Alt SYMBOL SHIFT), and a character the PC keyboard makes
 * elsewhere (" ; : < > and the rest) SYMBOL SHIFT with the key that prints it,
 * host Shift not counted as CAPS while it is held. Backspace is DELETE (CAPS
 * 0), the arrows CAPS 5-8, Escape BREAK (CAPS SPACE), Insert EDIT (CAPS 1),
 * Tab EXTEND MODE (CAPS SYMBOL). POSITIONAL mode is the bindings alone.
 *
 * Paste turns characters into key taps the host plays frame by frame (the
 * keys with SYMBOL or CAPS SHIFT, and for [ ] { } \ | ~ the extended mode
 * first).
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "session_internal.h"
#include "zxdebug.h"
#include "host.h"

/* ---- the matrix's names ---- */

static const char *const s_keys[ZX_KEY_ROWS][ZX_KEY_COLS] = {
    {"CAPS SHIFT", "Z", "X", "C", "V"},
    {"A", "S", "D", "F", "G"},
    {"Q", "W", "E", "R", "T"},
    {"1", "2", "3", "4", "5"},
    {"0", "9", "8", "7", "6"},
    {"P", "O", "I", "U", "Y"},
    {"ENTER", "L", "K", "J", "H"},
    {"SPACE", "SYMBOL SHIFT", "M", "N", "B"},
};

const char *zx_key_name(int row, int col)
{
    if (row < 0 || row >= ZX_KEY_ROWS || col < 0 || col >= ZX_KEY_COLS)
        return NULL;
    return s_keys[row][col];
}

int zx_target_valid(int target)
{
    return target >= 0 && target < ZX_TARGET_COUNT;
}

/* The target of the key that prints character c unshifted ('a'-'z', '0'-'9',
 * ' '), or -1. */
static int key_target(uint32_t c)
{
    if (c >= 'A' && c <= 'Z')
        c += 32;
    for (int r = 0; r < ZX_KEY_ROWS; r++)
        for (int k = 0; k < ZX_KEY_COLS; k++)
        {
            const char *n = s_keys[r][k];
            if (n[1] == '\0' && (uint32_t)(unsigned char)(n[0] | 0x20) == (c | 0x20) &&
                ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')))
                return ZX_TARGET_KEY(r, k);
        }
    if (c == ' ')
        return ZX_TARGET_SPACE;
    return -1;
}

/* SYMBOL SHIFT + key: the characters on the keys (48 BASIC's own). */
static const struct {
    uint32_t ch;
    char key;
} s_symbols[] = {
    {'!', '1'}, {'@', '2'}, {'#', '3'}, {'$', '4'}, {'%', '5'}, {'&', '6'},
    {'\'', '7'}, {'(', '8'}, {')', '9'}, {'_', '0'}, {'<', 'r'}, {'>', 't'},
    {';', 'o'}, {'"', 'p'}, {'^', 'h'}, {'-', 'j'}, {'+', 'k'}, {'=', 'l'},
    {':', 'z'}, {0xA3, 'x'} /* pound */, {'?', 'c'}, {'/', 'v'}, {'*', 'b'},
    {',', 'n'}, {'.', 'm'},
};

/* The extended mode's (CAPS + SYMBOL, then SYMBOL + key). */
static const struct {
    uint32_t ch;
    char key;
} s_extended[] = {
    {'[', 'y'}, {']', 'u'}, {'{', 'f'}, {'}', 'g'}, {'\\', 'd'}, {'|', 's'},
    {'~', 'a'}, {0xA9, 'p'} /* copyright */,
};

static int symbol_key(uint32_t ch)
{
    for (size_t i = 0; i < sizeof s_symbols / sizeof s_symbols[0]; i++)
        if (s_symbols[i].ch == ch)
            return key_target((uint32_t)s_symbols[i].key);
    return -1;
}

static int extended_key(uint32_t ch)
{
    for (size_t i = 0; i < sizeof s_extended / sizeof s_extended[0]; i++)
        if (s_extended[i].ch == ch)
            return key_target((uint32_t)s_extended[i].key);
    return -1;
}

/* ---- sources ---- */

void input_init(struct zxsession *s)
{
    memset(s->src, 0, sizeof s->src);
    memset(s->pointer_joy, 0, sizeof s->pointer_joy);
    memset(s->natural, 0, sizeof s->natural);
    for (size_t i = 0; i < sizeof s->natural / sizeof s->natural[0]; i++)
        s->natural[i].t1 = s->natural[i].t2 = -1;
    s->natural_shift = s->natural_sym = 0;
}

/* The matrix the NATURAL keyboard holds. */
static void natural_matrix(struct zxsession *s, uint8_t m[8])
{
    int no_caps = 0;
    for (size_t i = 0; i < sizeof s->natural / sizeof s->natural[0]; i++)
    {
        const struct natural_hold *h = &s->natural[i];
        if (!h->keysym)
            continue;
        if (h->t1 >= 0)
            m[h->t1 / ZX_KEY_COLS] |= (uint8_t)(1u << (h->t1 % ZX_KEY_COLS));
        if (h->t2 >= 0)
            m[h->t2 / ZX_KEY_COLS] |= (uint8_t)(1u << (h->t2 % ZX_KEY_COLS));
        no_caps |= h->no_caps;
    }
    if (s->natural_shift && !no_caps)
        m[0] |= 0x01;                       /* CAPS SHIFT */
    if (s->natural_sym)
        m[7] |= 0x02;                       /* SYMBOL SHIFT */
}

/* zx_joy order (up down left right fire) to the host's bits. */
static unsigned joy_bits(unsigned acts)
{
    unsigned b = 0;
    if (acts & (1u << ZX_JOY_UP)) b |= 1u << ZXH_JOYBIT_UP;
    if (acts & (1u << ZX_JOY_DOWN)) b |= 1u << ZXH_JOYBIT_DOWN;
    if (acts & (1u << ZX_JOY_LEFT)) b |= 1u << ZXH_JOYBIT_LEFT;
    if (acts & (1u << ZX_JOY_RIGHT)) b |= 1u << ZXH_JOYBIT_RIGHT;
    if (acts & (1u << ZX_JOY_FIRE)) b |= 1u << ZXH_JOYBIT_FIRE;
    return b;
}

static void push_locked(struct zxsession *s)
{
    uint8_t m[8] = {0};
    for (int t = 0; t < ZX_KEY_TARGETS; t++)
        if (s->src[t])
            m[t / ZX_KEY_COLS] |= (uint8_t)(1u << (t % ZX_KEY_COLS));
    natural_matrix(s, m);
    if (!s->running)
        return;
    zx_host_keys_set(m);
    for (int p = 0; p < ZX_PLAYERS; p++)
    {
        unsigned acts = s->pointer_joy[p];
        for (int a = 0; a < ZX_JOY_PER_PORT; a++)
            if (s->src[ZX_TARGET_JOY(p, a)])
                acts |= 1u << a;
        /* opposite directions cancel, as a joystick's switches can't both close */
        if ((acts & (1u << ZX_JOY_UP)) && (acts & (1u << ZX_JOY_DOWN)))
            acts &= ~((1u << ZX_JOY_UP) | (1u << ZX_JOY_DOWN));
        if ((acts & (1u << ZX_JOY_LEFT)) && (acts & (1u << ZX_JOY_RIGHT)))
            acts &= ~((1u << ZX_JOY_LEFT) | (1u << ZX_JOY_RIGHT));
        zx_host_joy_set(p, joy_bits(acts));
    }
}

void input_clear(struct zxsession *s)
{
    pthread_mutex_lock(&s->input_mtx);
    memset(s->src, 0, sizeof s->src);
    memset(s->pointer_joy, 0, sizeof s->pointer_joy);
    memset(s->held_keysym, 0, sizeof s->held_keysym);
    memset(s->natural, 0, sizeof s->natural);
    for (size_t i = 0; i < sizeof s->natural / sizeof s->natural[0]; i++)
        s->natural[i].t1 = s->natural[i].t2 = -1;
    s->natural_shift = s->natural_sym = 0;
    pthread_mutex_unlock(&s->input_mtx);
}

void input_after_power_cycle(struct zxsession *s)
{
    pthread_mutex_lock(&s->input_mtx);
    push_locked(s);
    pthread_mutex_unlock(&s->input_mtx);
}

void input_stop(struct zxsession *s)
{
    (void)s;
}

void input_set(struct zxsession *s, int target, uint32_t source, int down)
{
    if (target < 0 || target >= ZX_TARGET_SYSACT(0))
        return;
    pthread_mutex_lock(&s->input_mtx);
    if (down)
        s->src[target] |= source;
    else
        s->src[target] &= ~source;
    push_locked(s);
    pthread_mutex_unlock(&s->input_mtx);
}

void zxsession_press(zxsession *s, int target, int down)
{
    if (!s->running || target < 0 || target >= ZX_TARGET_COUNT)
        return;
    if (target >= ZX_TARGET_SYSACT(0))
    {
        if (down)
            zxsession_sysaction(s, target - ZX_TARGET_SYSACT(0));
        else
            zxsession_sysaction_release(s, target - ZX_TARGET_SYSACT(0));
        return;
    }
    input_set(s, target, SRC_KEYBOARD, down);
}

void zxsession_pointer_press(zxsession *s, int target, int down)
{
    if (!s->running || target < 0 || target >= ZX_TARGET_COUNT)
        return;
    /* the Controllers window's buttons: the action on the press, the held
     * ones (the card button) let go on the release */
    if (target >= ZX_TARGET_SYSACT(0))
    {
        if (down)
            zxsession_sysaction(s, target - ZX_TARGET_SYSACT(0));
        else
            zxsession_sysaction_release(s, target - ZX_TARGET_SYSACT(0));
        return;
    }
    input_set(s, target, SRC_POINTER, down);
}

void zxsession_pointer_joy(zxsession *s, int port, unsigned mask)
{
    if (port < 0 || port >= ZX_PLAYERS)
        return;
    pthread_mutex_lock(&s->input_mtx);
    s->pointer_joy[port] = mask & ((1u << ZX_JOY_PER_PORT) - 1);
    push_locked(s);
    pthread_mutex_unlock(&s->input_mtx);
}

int zxsession_target_held(zxsession *s, int target)
{
    if (!s->running || target < 0 || target >= ZX_TARGET_COUNT)
        return 0;
    if (target < ZX_KEY_TARGETS)
    {
        uint8_t m[8];
        zx_host_keys_get(m);
        return (m[target / ZX_KEY_COLS] >> (target % ZX_KEY_COLS)) & 1;
    }
    if (target >= ZX_TARGET_SYSACT(0))
        return 0;
    pthread_mutex_lock(&s->input_mtx);
    int p = (target - ZX_TARGET_JOY(0, 0)) / ZX_JOY_PER_PORT;
    int a = (target - ZX_TARGET_JOY(0, 0)) % ZX_JOY_PER_PORT;
    int held = s->src[target] != 0 || ((s->pointer_joy[p] >> a) & 1);
    pthread_mutex_unlock(&s->input_mtx);
    return held;
}

/* ---- the system actions ---- */

void zxsession_sysaction(zxsession *s, int sysact)
{
    switch (sysact)
    {
    case ZX_SYSACT_DEBUG_STOP:
        if (s->running)
        {
            zxdebug *d = zxdebug_get(s);
            zxdebug_attach(d);
            zxdebug_stop(d);
        }
        break;
    case ZX_SYSACT_POWER_CYCLE:
        zxsession_restart(s);
        break;
    case ZX_SYSACT_RESET:
        zxsession_reset(s);
        break;
    case ZX_SYSACT_CARD_BUTTON:
        zxsession_card_button(s, 1);
        break;
    case ZX_SYSACT_CARD_MODE:
    {
        int mode = zxsession_card_mode(s);
        zxsession_set_card_mode(s, mode == ZX_CARD_SPECTRANET ? ZX_CARD_FUJINET
                                                              : ZX_CARD_SPECTRANET);
        break;
    }
    case ZX_SYSACT_TAPE_PLAY:
        zxsession_tape_play(s);
        break;
    default:
        break;
    }
}

void zxsession_sysaction_release(zxsession *s, int sysact)
{
    if (sysact == ZX_SYSACT_CARD_BUTTON)
        zxsession_card_button(s, 0);
}

void zxsession_sysaction_post(zxsession *s, int sysact)
{
    if (sysact < 0 || sysact >= ZX_SYSACT_COUNT)
        return;
    pthread_mutex_lock(&s->sysact_mtx);
    s->sysact_pending |= 1u << sysact;
    pthread_mutex_unlock(&s->sysact_mtx);
}

int zxsession_sysaction_take(zxsession *s, int *out)
{
    int found = 0;
    pthread_mutex_lock(&s->sysact_mtx);
    for (int i = 0; i < ZX_SYSACT_COUNT; i++)
    {
        if (s->sysact_pending & (1u << i))
        {
            s->sysact_pending &= ~(1u << i);
            if (out)
                *out = i;
            found = 1;
            break;
        }
    }
    pthread_mutex_unlock(&s->sysact_mtx);
    return found;
}

void zxsession_release_all(zxsession *s)
{
    if (!s)
        return;
    pthread_mutex_lock(&s->input_mtx);
    memset(s->held_keysym, 0, sizeof s->held_keysym);
    for (int t = 0; t < ZX_TARGET_COUNT; t++)
        s->src[t] &= ~(SRC_KEYBOARD | SRC_POINTER);
    memset(s->pointer_joy, 0, sizeof s->pointer_joy);
    memset(s->natural, 0, sizeof s->natural);
    for (size_t i = 0; i < sizeof s->natural / sizeof s->natural[0]; i++)
        s->natural[i].t1 = s->natural[i].t2 = -1;
    s->natural_shift = s->natural_sym = 0;
    push_locked(s);
    pthread_mutex_unlock(&s->input_mtx);
    zxsession_card_button(s, 0);
}

void session_gamepad_press(struct zxsession *s, int owner, int target, int down)
{
    if (!s->running || owner < 0 || owner >= ZX_MAX_PADS || target < 0 ||
        target >= ZX_TARGET_SYSACT(0))
        return;
    input_set(s, target, SRC_PAD(owner), down);
}

void session_gamepad_stick(struct zxsession *s, int owner, int port, int act, int down)
{
    if (!s->running || owner < 0 || owner >= ZX_MAX_PADS || port < 0 || port >= ZX_PLAYERS ||
        act < 0 || act >= ZX_JOY_PER_PORT)
        return;
    input_set(s, ZX_TARGET_JOY(port, act), SRC_STICK(owner), down);
}

/* ---- typing ---- */

#define K_NONE 0xFF
#define GAP_KEY    2      /* frames released after a tap */
#define GAP_SAME   8      /* ... when the next tap presses one of its keys again:
                             KEY-SCAN takes a key that comes back sooner for the
                             same press (the MAME rig's "doubled letter" trap) */
#define GAP_LINE   15     /* after ENTER: BASIC checks and stores the line */

static uint8_t code_of(int target)
{
    return target < 0 ? K_NONE
                      : (uint8_t)(((target / ZX_KEY_COLS) << 3) | (target % ZX_KEY_COLS));
}

#define CODE_CAPS code_of(ZX_TARGET_CAPS_SHIFT)
#define CODE_SYM  code_of(ZX_TARGET_SYMBOL_SHIFT)

/* One character's taps: up to two (the extended mode's prefix, then the key). */
static int chord_taps(uint32_t ch, zx_tap_t out[2])
{
    int t;
    memset(out, 0, 2 * sizeof *out);
    for (int i = 0; i < 2; i++)
        out[i].keys[0] = out[i].keys[1] = out[i].keys[2] = K_NONE;
    out[0].gap = GAP_KEY;
    if (ch == '\n' || ch == '\r')
    {
        out[0].keys[0] = code_of(ZX_TARGET_ENTER);
        out[0].gap = GAP_LINE;
        return 1;
    }
    if (ch == 0x08 || ch == 0x7F)               /* DELETE */
    {
        out[0].keys[0] = CODE_CAPS;
        out[0].keys[1] = code_of(key_target('0'));
        return 1;
    }
    if (ch >= 'A' && ch <= 'Z')
    {
        out[0].keys[0] = CODE_CAPS;
        out[0].keys[1] = code_of(key_target(ch));
        return 1;
    }
    if ((t = key_target(ch)) >= 0)
    {
        out[0].keys[0] = code_of(t);
        return 1;
    }
    if ((t = symbol_key(ch)) >= 0)
    {
        out[0].keys[0] = CODE_SYM;
        out[0].keys[1] = code_of(t);
        return 1;
    }
    if ((t = extended_key(ch)) >= 0)
    {
        out[0].keys[0] = CODE_CAPS;          /* EXTEND MODE */
        out[0].keys[1] = CODE_SYM;
        out[1] = out[0];
        out[1].keys[0] = CODE_SYM;
        out[1].keys[1] = code_of(t);
        out[1].keys[2] = K_NONE;
        out[1].gap = GAP_KEY;
        return 2;
    }
    return 0;
}

static int type_chars(struct zxsession *s, const uint32_t *chars, int n)
{
    zx_tap_t taps[512];
    int queued = 0;
    (void)s;
    while (n > 0)
    {
        int k = 0, used = 0;
        while (used < n && k + 2 <= (int)(sizeof taps / sizeof taps[0]))
        {
            k += chord_taps(chars[used], taps + k);
            used++;
        }
        for (int i = 0; i + 1 < k; i++)
            for (int a = 0; a < 3; a++)
                for (int b = 0; b < 3; b++)
                    if (taps[i].keys[a] != K_NONE && taps[i].keys[a] == taps[i + 1].keys[b] &&
                        taps[i].gap < GAP_SAME)
                        taps[i].gap = GAP_SAME;
        int got = zx_host_type(taps, k);
        queued += got;
        if (got < k)
            break;
        chars += used;
        n -= used;
    }
    return queued;
}

int zxsession_paste(zxsession *s, const char *utf8)
{
    if (!s->running || !utf8)
        return 0;
    size_t len = strlen(utf8);
    uint32_t *chars = malloc((len + 1) * sizeof *chars);
    if (!chars)
        return 0;
    int n = 0;
    for (size_t i = 0; i < len; i++)
    {
        unsigned char c = (unsigned char)utf8[i];
        if (c >= 0x80)
        {
            /* £ and © are the two the Spectrum has (C2 A3, C2 A9) */
            if (c == 0xC2 && i + 1 < len &&
                ((unsigned char)utf8[i + 1] == 0xA3 || (unsigned char)utf8[i + 1] == 0xA9))
            {
                chars[n++] = (unsigned char)utf8[++i];
                continue;
            }
            while (i + 1 < len && ((unsigned char)utf8[i + 1] & 0xC0) == 0x80)
                i++;
            continue;
        }
        if (c == '\r' && i + 1 < len && utf8[i + 1] == '\n')
            continue;               /* CR LF is one line end */
        if (c == '\t')
            c = ' ';
        chars[n++] = c;
    }
    int queued = type_chars(s, chars, n);
    free(chars);
    return queued;
}

int zxsession_paste_pending(zxsession *s)
{
    return s->running ? zx_host_type_pending() : 0;
}

void zxsession_paste_cancel(zxsession *s)
{
    if (s->running)
        zx_host_type_cancel();
}

void zxsession_set_key_mode(zxsession *s, int mode)
{
    if (mode < 0 || mode >= ZX_KEYMODE_COUNT)
        return;
    zxsession_release_all(s);
    s->key_mode = mode;
    zxsession_set_int(s, "key_mode", mode);
}

int zxsession_key_mode(zxsession *s)
{
    return s->key_mode;
}

/* A key the bindings drive: press it (once: auto-repeat is ignored) or
 * release what its press asserted. keys_too: the matrix keys' bindings count
 * (POSITIONAL), else only the joysticks' and the actions'. */
static int bound_key(struct zxsession *s, uint32_t keysym, int down, bool keys_too)
{
    int target = zxsession_target_for_key(s, keysym);
    if (target < 0)
        return 0;
    if (target >= ZX_TARGET_SYSACT(0))
        return 0;                       /* the frontend fires system actions */
    if (!keys_too && target < ZX_KEY_TARGETS)
        return 0;
    uint32_t folded = keysym >= 'A' && keysym <= 'Z' ? keysym + 32 : keysym;
    if (down)
    {
        if (s->held_keysym[target] == folded)
            return 1;
        s->held_keysym[target] = folded;
        zxsession_press(s, target, 1);
        return 1;
    }
    int hit = 0;
    for (int t = 0; t < ZX_TARGET_COUNT; t++)
        if (s->held_keysym[t] == folded)
        {
            s->held_keysym[t] = 0;
            zxsession_press(s, t, 0);
            hit = 1;
        }
    return hit;
}

/* NATURAL: what a host key holds, by keysym (and the character it typed). */
static int natural_targets(uint32_t keysym, uint32_t unicode, unsigned mods, int *t1, int *t2,
                           int *no_caps)
{
    const int caps = ZX_TARGET_CAPS_SHIFT, sym = ZX_TARGET_SYMBOL_SHIFT;
    int t;
    *t1 = *t2 = -1;
    *no_caps = 0;
    switch (keysym)
    {
    case ZX_KEYSYM_RETURN: case ZX_KEYSYM_KP_ENTER: *t1 = ZX_TARGET_ENTER; return 1;
    case ZX_KEYSYM_SPACE: *t1 = ZX_TARGET_SPACE; return 1;
    case ZX_KEYSYM_BACKSPACE: case ZX_KEYSYM_DELETE:
        *t1 = caps; *t2 = key_target('0'); return 1;
    case ZX_KEYSYM_LEFT: *t1 = caps; *t2 = key_target('5'); return 1;
    case ZX_KEYSYM_DOWN: *t1 = caps; *t2 = key_target('6'); return 1;
    case ZX_KEYSYM_UP: *t1 = caps; *t2 = key_target('7'); return 1;
    case ZX_KEYSYM_RIGHT: *t1 = caps; *t2 = key_target('8'); return 1;
    case ZX_KEYSYM_ESCAPE: *t1 = caps; *t2 = ZX_TARGET_SPACE; return 1;
    case ZX_KEYSYM_INSERT: *t1 = caps; *t2 = key_target('1'); return 1;
    case ZX_KEYSYM_TAB: *t1 = caps; *t2 = sym; return 1;
    case ZX_KEYSYM_CAPS_LOCK: *t1 = caps; *t2 = key_target('2'); return 1;
    default:
        break;
    }
    /* Ctrl or Alt held: SYMBOL SHIFT with the key itself, by position */
    if (mods & (ZX_MOD_CTRL | ZX_MOD_ALT))
    {
        if ((t = key_target(keysym)) >= 0)
        {
            *t1 = t;
            return 1;
        }
        return 0;
    }
    if (unicode >= 'A' && unicode <= 'Z')
    {
        *t1 = key_target(unicode);         /* host Shift holds CAPS already */
        return *t1 >= 0;
    }
    if ((unicode >= 'a' && unicode <= 'z') || (unicode >= '0' && unicode <= '9'))
    {
        *t1 = key_target(unicode);
        return *t1 >= 0;
    }
    if ((t = symbol_key(unicode)) >= 0)
    {
        *t1 = sym;
        *t2 = t;
        *no_caps = 1;
        return 1;
    }
    /* the keypad's digits as digits */
    if (keysym >= ZX_KEYSYM_KP_0 && keysym <= ZX_KEYSYM_KP_9)
    {
        *t1 = key_target('0' + (keysym - ZX_KEYSYM_KP_0));
        return 1;
    }
    return 0;
}

static int natural_key(struct zxsession *s, uint32_t keysym, uint32_t unicode, int down,
                       unsigned mods, int repeat)
{
    const size_t slots = sizeof s->natural / sizeof s->natural[0];
    int consumed = 0;

    if (keysym == 0)
        return 0;                           /* no key: an empty slot's keysym is 0 too */
    pthread_mutex_lock(&s->input_mtx);
    if (keysym == ZX_KEYSYM_LSHIFT || keysym == ZX_KEYSYM_RSHIFT)
    {
        s->natural_shift = down;
        consumed = 1;
    }
    else if (keysym == ZX_KEYSYM_LCTRL || keysym == ZX_KEYSYM_RCTRL ||
             keysym == ZX_KEYSYM_LALT || keysym == ZX_KEYSYM_RALT)
    {
        s->natural_sym = down;
        consumed = 1;
    }
    else if (down)
    {
        int t1, t2, no_caps;
        size_t i, free_slot = slots;
        for (i = 0; i < slots; i++)
            if (s->natural[i].keysym == keysym)
                break;
        if (i < slots)
            consumed = 1;                   /* held already (auto-repeat) */
        else if (natural_targets(keysym, unicode, mods, &t1, &t2, &no_caps))
        {
            for (i = 0; i < slots; i++)
                if (!s->natural[i].keysym)
                {
                    free_slot = i;
                    break;
                }
            if (free_slot < slots)
            {
                s->natural[free_slot].keysym = keysym;
                s->natural[free_slot].t1 = (int8_t)t1;
                s->natural[free_slot].t2 = (int8_t)t2;
                s->natural[free_slot].no_caps = (uint8_t)no_caps;
            }
            consumed = 1;
        }
    }
    else
    {
        for (size_t i = 0; i < slots; i++)
            if (s->natural[i].keysym == keysym)
            {
                s->natural[i].keysym = 0;
                s->natural[i].t1 = s->natural[i].t2 = -1;
                s->natural[i].no_caps = 0;
                consumed = 1;
            }
    }
    push_locked(s);
    pthread_mutex_unlock(&s->input_mtx);
    (void)repeat;
    return consumed;
}

int zxsession_key_event(zxsession *s, uint32_t keysym, uint32_t unicode, int down,
                        unsigned mods, int repeat)
{
    if (!s || !s->running)
        return 0;

    if (s->key_mode == ZX_KEYMODE_POSITIONAL)
    {
        if (repeat && down)
        {
            /* held already; the Spectrum repeats a held key itself */
            int t = zxsession_target_for_key(s, keysym);
            return t >= 0 && t < ZX_TARGET_SYSACT(0);
        }
        return bound_key(s, keysym, down, true);
    }

    /* NATURAL: the joysticks' bound keys first (the arrows and Right Alt are
     * joystick 1's by default), then the keyboard */
    if (bound_key(s, keysym, down, false))
        return 1;
    /* Meta (the Super / Command key) is the frontend's */
    if (mods & ZX_MOD_META)
        return 0;
    /* the family's own keys stay with the frontend */
    if (keysym >= ZX_KEYSYM_F1 && keysym <= ZX_KEYSYM_F12)
        return 0;
    return natural_key(s, keysym, unicode, down, mods, repeat);
}
