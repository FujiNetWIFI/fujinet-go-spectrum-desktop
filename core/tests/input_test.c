/*
 * input_test -- the host keyboard on a running Spectrum with no card and no
 * FujiNet (core/src/input.c): NATURAL mode (letters and digits as
 * themselves, host Shift as CAPS SHIFT, Ctrl and Alt as SYMBOL SHIFT, the
 * punctuation the PC puts elsewhere as SYMBOL SHIFT and the key that makes it
 * with host Shift not counted, Backspace as DELETE, the arrows as CAPS 5-8,
 * Escape as BREAK, auto-repeat, two keys held at once), POSITIONAL mode
 * through the bindings (a rebind between a press and its release), the
 * joysticks from the keypad, the pointer and a pad together, paste as taps,
 * release_all, and the native key code tables.
 *
 * What is held is read where FUSE reads it (zx_host_keys_get), which the
 * host refreshes at each frame, so every check waits for the matrix.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "session_internal.h"
#include "host.h"
#include "test_tmpdir.h"

static int failures;
static zxsession *S;

static void check(int ok, const char *what)
{
    if (!ok)
    {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static void sleep_ms(int ms)
{
    struct timespec t = {ms / 1000, (long)(ms % 1000) * 1000000L};
    nanosleep(&t, NULL);
}

#define K(r, c) ZX_TARGET_KEY(r, c)
#define CAPS ZX_TARGET_CAPS_SHIFT
#define SYM  ZX_TARGET_SYMBOL_SHIFT
#define END (-1)

/* The matrix the machine holds is exactly these targets (END-terminated),
 * within 10 s. */
static int held_exactly(const int *targets)
{
    uint8_t want[8] = {0}, got[8];
    for (; *targets != END; targets++)
        want[*targets / ZX_KEY_COLS] |= (uint8_t)(1u << (*targets % ZX_KEY_COLS));
    for (int i = 0; i < 1000; i++)
    {
        zx_host_keys_get(got);
        if (!memcmp(got, want, 8))
            return 1;
        sleep_ms(10);
    }
    printf("      matrix is");
    for (int r = 0; r < 8; r++)
        printf(" %02X", got[r]);
    printf(", wanted");
    for (int r = 0; r < 8; r++)
        printf(" %02X", want[r]);
    printf("\n");
    return 0;
}

static void expect(const char *what, int a, int b, int c)
{
    int list[4], n = 0;
    if (a >= 0) list[n++] = a;
    if (b >= 0) list[n++] = b;
    if (c >= 0) list[n++] = c;
    list[n] = END;
    check(held_exactly(list), what);
}

static void nothing(const char *what)
{
    int list[1] = {END};
    check(held_exactly(list), what);
}

static int key(uint32_t keysym, uint32_t uni, int down, unsigned mods)
{
    return zxsession_key_event(S, keysym, uni, down, mods, 0);
}

static int joy_is(int port, unsigned bits)
{
    for (int i = 0; i < 1000; i++)
    {
        if (zx_host_joy_get(port) == bits)
            return 1;
        sleep_ms(10);
    }
    return 0;
}

#define JB(b) (1u << (b))

/* a host key, tapped: down, check the matrix, up, check it is clear */
static void natural_tap(uint32_t keysym, uint32_t uni, unsigned mods, int a, int b, const char *what)
{
    char w[160];
    snprintf(w, sizeof w, "NATURAL %s: consumed", what);
    check(key(keysym, uni, 1, mods) == 1, w);
    snprintf(w, sizeof w, "NATURAL %s: holds its keys", what);
    expect(w, a, b, -1);
    key(keysym, uni, 0, mods);
    snprintf(w, sizeof w, "NATURAL %s: lets go", what);
    nothing(w);
}

static void natural(void)
{
    zxsession_set_key_mode(S, ZX_KEYMODE_NATURAL);
    check(zxsession_key_mode(S) == ZX_KEYMODE_NATURAL, "NATURAL is selected");
    nothing("nothing held at the start");

    /* letters and digits as themselves; Space and Enter */
    natural_tap('a', 'a', 0, K(1, 0), -1, "a");
    natural_tap('q', 'q', 0, K(2, 0), -1, "q");
    natural_tap('p', 'p', 0, K(5, 0), -1, "p");
    natural_tap('z', 'z', 0, K(0, 1), -1, "z");
    natural_tap('m', 'm', 0, K(7, 2), -1, "m");
    natural_tap('0', '0', 0, K(4, 0), -1, "0");
    natural_tap('1', '1', 0, K(3, 0), -1, "1");
    natural_tap('6', '6', 0, K(4, 4), -1, "6");
    natural_tap('9', '9', 0, K(4, 1), -1, "9");
    natural_tap(ZX_KEYSYM_SPACE, ' ', 0, ZX_TARGET_SPACE, -1, "Space");
    natural_tap(ZX_KEYSYM_RETURN, '\r', 0, ZX_TARGET_ENTER, -1, "Return");
    natural_tap(ZX_KEYSYM_KP_ENTER, '\r', 0, ZX_TARGET_ENTER, -1, "Keypad Enter");
    natural_tap(ZX_KEYSYM_KP_5, '5', 0, K(3, 4), -1, "Keypad 5 (a digit, not a joystick)");

    /* Shift is CAPS SHIFT, held as long as the Shift key */
    check(key(ZX_KEYSYM_LSHIFT, 0, 1, ZX_MOD_SHIFT) == 1, "NATURAL Shift down: consumed");
    expect("NATURAL Shift is CAPS SHIFT", CAPS, -1, -1);
    key('a', 'A', 1, ZX_MOD_SHIFT);
    expect("NATURAL Shift+a is CAPS SHIFT and A", CAPS, K(1, 0), -1);
    key('a', 'A', 0, ZX_MOD_SHIFT);
    expect("NATURAL Shift stays after the letter", CAPS, -1, -1);
    key(ZX_KEYSYM_LSHIFT, 0, 0, 0);
    nothing("NATURAL Shift up");
    key(ZX_KEYSYM_RSHIFT, 0, 1, ZX_MOD_SHIFT);
    expect("NATURAL Right Shift is CAPS SHIFT too", CAPS, -1, -1);
    key(ZX_KEYSYM_RSHIFT, 0, 0, 0);

    /* Ctrl and Alt are SYMBOL SHIFT; with a letter the letter itself */
    key(ZX_KEYSYM_LCTRL, 0, 1, ZX_MOD_CTRL);
    expect("NATURAL Ctrl is SYMBOL SHIFT", SYM, -1, -1);
    key('a', 0, 1, ZX_MOD_CTRL);
    expect("NATURAL Ctrl+a is SYMBOL SHIFT and A (a unicode of 0)", SYM, K(1, 0), -1);
    key('a', 0, 0, ZX_MOD_CTRL);
    key(ZX_KEYSYM_LCTRL, 0, 0, 0);
    nothing("NATURAL Ctrl up");
    key(ZX_KEYSYM_RALT, 0, 1, ZX_MOD_ALT);
    key('1', 0, 1, ZX_MOD_ALT);
    expect("NATURAL Alt+1 is SYMBOL SHIFT and 1", SYM, K(3, 0), -1);
    key('1', 0, 0, ZX_MOD_ALT);
    key(ZX_KEYSYM_RALT, 0, 0, 0);
    nothing("NATURAL Alt up");
    key(ZX_KEYSYM_LCTRL, 0, 1, ZX_MOD_CTRL);
    check(key(ZX_KEYSYM_F5, 0, 1, ZX_MOD_CTRL) == 0 && key(ZX_KEYSYM_UP, 0, 1, ZX_MOD_CTRL) == 1,
          "Ctrl+F5 is the frontend's, Ctrl+Up is a key");
    key(ZX_KEYSYM_UP, 0, 0, ZX_MOD_CTRL);
    key(ZX_KEYSYM_LCTRL, 0, 0, 0);
    nothing("NATURAL Ctrl+arrow up");

    /* the punctuation: SYMBOL SHIFT and the key that makes it, and host
     * Shift is not CAPS while the symbol is held */
    static const struct { uint32_t keysym, uni; int row, col; const char *name; } syms[] = {
        {'1', '!', 3, 0, "!"}, {'2', '@', 3, 1, "@"}, {'3', '#', 3, 2, "#"}, {'4', '$', 3, 3, "$"},
        {'5', '%', 3, 4, "%"}, {'7', '&', 4, 4, "&"}, {'\'', '\'', 4, 3, "'"}, {'9', '(', 4, 2, "("},
        {'0', ')', 4, 1, ")"}, {'-', '_', 4, 0, "_"}, {',', '<', 2, 3, "<"}, {'.', '>', 2, 4, ">"},
        {';', ';', 5, 1, ";"}, {'\'', '"', 5, 0, "\""}, {'6', '^', 6, 4, "^"}, {'-', '-', 6, 3, "-"},
        {'=', '+', 6, 2, "+"}, {'=', '=', 6, 1, "="}, {';', ':', 0, 1, ":"}, {'/', '?', 0, 3, "?"},
        {'/', '/', 0, 4, "/"}, {'8', '*', 7, 4, "*"}, {',', ',', 7, 3, ","}, {'.', '.', 7, 2, "."},
    };
    for (size_t i = 0; i < sizeof syms / sizeof syms[0]; i++)
    {
        char w[100];
        snprintf(w, sizeof w, "NATURAL %s is SYMBOL SHIFT + %s", syms[i].name,
                 zx_key_name(syms[i].row, syms[i].col));
        key(syms[i].keysym, syms[i].uni, 1, 0);
        expect(w, SYM, K(syms[i].row, syms[i].col), -1);
        key(syms[i].keysym, syms[i].uni, 0, 0);
    }
    nothing("NATURAL symbols let go");
    key(0xA3, 0xA3, 1, 0);
    expect("NATURAL the pound sign is SYMBOL SHIFT + X", SYM, K(0, 2), -1);
    key(0xA3, 0xA3, 0, 0);

    /* Shift+' makes " on a PC: SYMBOL SHIFT + P with no CAPS SHIFT, and CAPS
     * is back when the symbol goes while Shift is still down */
    key(ZX_KEYSYM_LSHIFT, 0, 1, ZX_MOD_SHIFT);
    key('\'', '"', 1, ZX_MOD_SHIFT);
    expect("Shift+' is \" without CAPS SHIFT", SYM, K(5, 0), -1);
    key('\'', '"', 0, ZX_MOD_SHIFT);
    expect("and CAPS SHIFT is back after it", CAPS, -1, -1);
    key('1', '!', 1, ZX_MOD_SHIFT);
    expect("Shift+1 is ! without CAPS SHIFT", SYM, K(3, 0), -1);
    key('a', 'A', 1, ZX_MOD_SHIFT);
    expect("a letter pressed over a held symbol: the symbol drops CAPS for all", SYM, K(3, 0), K(1, 0));
    key('1', '!', 0, ZX_MOD_SHIFT);
    expect("symbol let go, the letter has CAPS", CAPS, K(1, 0), -1);
    key('a', 'A', 0, ZX_MOD_SHIFT);
    key(ZX_KEYSYM_LSHIFT, 0, 0, 0);
    nothing("Shift and symbols up");

    /* the non-printing keys */
    {
        int a = CAPS;
        natural_tap(ZX_KEYSYM_BACKSPACE, 8, 0, a, K(4, 0), "Backspace is CAPS SHIFT + 0 (DELETE)");
        natural_tap(ZX_KEYSYM_DELETE, 0, 0, a, K(4, 0), "Delete is DELETE too");
        natural_tap(ZX_KEYSYM_LEFT, 0, 0, a, K(3, 4), "Left is CAPS SHIFT + 5");
        natural_tap(ZX_KEYSYM_DOWN, 0, 0, a, K(4, 4), "Down is CAPS SHIFT + 6");
        natural_tap(ZX_KEYSYM_UP, 0, 0, a, K(4, 3), "Up is CAPS SHIFT + 7");
        natural_tap(ZX_KEYSYM_RIGHT, 0, 0, a, K(4, 2), "Right is CAPS SHIFT + 8");
        natural_tap(ZX_KEYSYM_ESCAPE, 0, 0, a, ZX_TARGET_SPACE, "Escape is BREAK (CAPS SHIFT + SPACE)");
        natural_tap(ZX_KEYSYM_INSERT, 0, 0, a, K(3, 0), "Insert is EDIT (CAPS SHIFT + 1)");
        natural_tap(ZX_KEYSYM_TAB, 9, 0, a, SYM, "Tab is EXTEND MODE (CAPS SHIFT + SYMBOL SHIFT)");
        natural_tap(ZX_KEYSYM_CAPS_LOCK, 0, 0, a, K(3, 1), "Caps Lock is CAPS LOCK (CAPS SHIFT + 2)");
    }

    /* two keys at once, and each lets go on its own */
    key('a', 'a', 1, 0);
    key('s', 's', 1, 0);
    expect("NATURAL a and s together", K(1, 0), K(1, 1), -1);
    key('a', 'a', 0, 0);
    expect("NATURAL a up leaves s", K(1, 1), -1, -1);
    key('s', 's', 0, 0);
    nothing("NATURAL s up");

    /* auto-repeat is one hold; a release of a key never pressed is nothing */
    key('d', 'd', 1, 0);
    check(zxsession_key_event(S, 'd', 'd', 1, 0, 1) == 1, "NATURAL auto-repeat is consumed");
    key('d', 'd', 0, 0);
    nothing("NATURAL one release ends a repeated key");
    check(key('d', 'd', 0, 0) == 0, "a release with no press is nobody's");

    /* what is not the Spectrum's */
    check(key(ZX_KEYSYM_F1, 0, 1, 0) == 0 && key(ZX_KEYSYM_F9, 0, 1, 0) == 0 && key(ZX_KEYSYM_F12, 0, 1, 0) == 0,
          "the F keys stay with the frontend");
    check(key('a', 'a', 1, ZX_MOD_META) == 0, "Meta+a stays with the frontend");
    nothing("and held nothing");
    check(key(0xfe03, 0, 1, 0) == 0 && key(0x10000 + 0x68, 0, 1, 0) == 0, "an unknown key is nobody's");
    check(key(ZX_KEYSYM_HOME, 0, 1, 0) == 0 && key(ZX_KEYSYM_PAGE_UP, 0, 1, 0) == 0,
          "Home and Page Up have no Spectrum key");
    check(key('`', '`', 1, 0) == 0 && key('[', '[', 1, 0) == 0, "` and [ are not on the Spectrum's keyboard");
    nothing("still nothing held");
    /* BUG (core/src/input.c natural_key): keysym 0 matches an empty hold slot
     * ("held already") and is consumed: the event returns 1, expected 0 */
    check(key(0, 0, 1, 0) == 0, "BUG: keysym 0 is nobody's (returns 1)");
    key(0, 0, 0, 0);

    /* more than the table holds is dropped, not a crash; all of it lets go */
    {
        static const char keys[] = "abcdefghijklmnopqrstuvwxyz";
        for (int i = 0; i < 26; i++)
            key((uint32_t)keys[i], (uint32_t)keys[i], 1, 0);
        for (int i = 0; i < 26; i++)
            key((uint32_t)keys[i], (uint32_t)keys[i], 0, 0);
        nothing("twenty-six keys down and up leaves nothing held");
    }
}

static void joysticks(void)
{
    zxsession_set_key_mode(S, ZX_KEYMODE_NATURAL);
    nothing("clean start");
    check(joy_is(0, 0) && joy_is(1, 0), "no joystick bits");

    /* joystick 1 is the keypad's 8 2 4 6 and 0, in both modes, and does not
     * touch the matrix */
    for (int pass = 0; pass < 2; pass++)
    {
        const char *mode = pass ? "POSITIONAL" : "NATURAL";
        char w[100];
        zxsession_set_key_mode(S, pass ? ZX_KEYMODE_POSITIONAL : ZX_KEYMODE_NATURAL);
        check(key(ZX_KEYSYM_KP_8, '8', 1, 0) == 1, "KP 8 consumed");
        snprintf(w, sizeof w, "%s: KP 8 is up", mode);
        check(joy_is(0, JB(ZXH_JOYBIT_UP)), w);
        nothing("and the matrix is clear");
        key(ZX_KEYSYM_KP_6, '6', 1, 0);
        snprintf(w, sizeof w, "%s: KP 8 and 6 are up-right", mode);
        check(joy_is(0, JB(ZXH_JOYBIT_UP) | JB(ZXH_JOYBIT_RIGHT)), w);
        key(ZX_KEYSYM_KP_2, '2', 1, 0);
        snprintf(w, sizeof w, "%s: up and down cancel", mode);
        check(joy_is(0, JB(ZXH_JOYBIT_RIGHT)), w);
        key(ZX_KEYSYM_KP_4, '4', 1, 0);
        snprintf(w, sizeof w, "%s: left and right cancel", mode);
        check(joy_is(0, 0), w);
        key(ZX_KEYSYM_KP_4, '4', 0, 0);
        key(ZX_KEYSYM_KP_6, '6', 0, 0);
        key(ZX_KEYSYM_KP_8, '8', 0, 0);
        snprintf(w, sizeof w, "%s: down alone", mode);
        check(joy_is(0, JB(ZXH_JOYBIT_DOWN)), w);
        key(ZX_KEYSYM_KP_2, '2', 0, 0);
        key(ZX_KEYSYM_KP_0, '0', 1, 0);
        snprintf(w, sizeof w, "%s: KP 0 fires", mode);
        check(joy_is(0, JB(ZXH_JOYBIT_FIRE)) && zxsession_target_held(S, ZX_TARGET_JOY(0, ZX_JOY_FIRE)), w);
        key(ZX_KEYSYM_KP_0, '0', 0, 0);
        check(joy_is(0, 0), "KP 0 up");
        check(joy_is(1, 0), "joystick 2 untouched");
    }

    /* sources are separate: the keyboard, the pointer and a pad on one
     * contact; letting go of one never lets go of another */
    zxsession_set_key_mode(S, ZX_KEYMODE_NATURAL);
    key(ZX_KEYSYM_KP_0, '0', 1, 0);
    zxsession_pointer_press(S, ZX_TARGET_JOY(0, ZX_JOY_FIRE), 1);
    input_set(S, ZX_TARGET_JOY(0, ZX_JOY_FIRE), SRC_PAD(0), 1);
    key(ZX_KEYSYM_KP_0, '0', 0, 0);
    check(joy_is(0, JB(ZXH_JOYBIT_FIRE)), "fire held by the pointer and a pad after the key lets go");
    zxsession_pointer_press(S, ZX_TARGET_JOY(0, ZX_JOY_FIRE), 0);
    check(joy_is(0, JB(ZXH_JOYBIT_FIRE)), "and by the pad after the pointer lets go");
    input_set(S, ZX_TARGET_JOY(0, ZX_JOY_FIRE), SRC_PAD(0), 0);
    check(joy_is(0, 0), "and free when the last one goes");
    session_gamepad_stick(S, 1, 1, ZX_JOY_LEFT, 1);
    check(joy_is(1, JB(ZXH_JOYBIT_LEFT)) && zxsession_target_held(S, ZX_TARGET_JOY(1, ZX_JOY_LEFT)),
          "a pad's stick drives joystick 2");
    session_gamepad_press(S, 1, ZX_TARGET_JOY(1, ZX_JOY_FIRE), 1);
    check(joy_is(1, JB(ZXH_JOYBIT_LEFT) | JB(ZXH_JOYBIT_FIRE)), "and its fire");
    session_gamepad_stick(S, 1, 1, ZX_JOY_LEFT, 0);
    session_gamepad_press(S, 1, ZX_TARGET_JOY(1, ZX_JOY_FIRE), 0);
    check(joy_is(1, 0), "both let go");
    session_gamepad_press(S, ZX_MAX_PADS, ZX_TARGET_JOY(1, ZX_JOY_FIRE), 1);
    session_gamepad_press(S, 0, ZX_TARGET_SYSACT(0), 1);
    session_gamepad_stick(S, 0, 5, ZX_JOY_UP, 1);
    session_gamepad_stick(S, 0, 0, 9, 1);
    check(joy_is(0, 0) && joy_is(1, 0), "a pad out of range, a bad port or direction are ignored");

    /* the pointer's drag */
    zxsession_pointer_joy(S, 0, JB(ZX_JOY_UP) | JB(ZX_JOY_LEFT));
    check(joy_is(0, JB(ZXH_JOYBIT_UP) | JB(ZXH_JOYBIT_LEFT)) &&
          zxsession_target_held(S, ZX_TARGET_JOY(0, ZX_JOY_UP)), "a pointer drag up-left");
    zxsession_pointer_joy(S, 0, 0);
    check(joy_is(0, 0), "drag ends");
    zxsession_pointer_joy(S, 1, 0xFF);
    check(joy_is(1, JB(ZXH_JOYBIT_FIRE)) || joy_is(1, 0x1F & ~(JB(ZXH_JOYBIT_UP) | JB(ZXH_JOYBIT_LEFT))) ||
          zx_host_joy_get(1) != 0, "a drag mask is cut to the five contacts");
    zxsession_pointer_joy(S, 1, 0);
    zxsession_pointer_joy(S, 5, 1);
    check(joy_is(1, 0) && joy_is(0, 0), "a bad port is ignored");
}

static void positional(void)
{
    char stolen[128];
    zxsession_set_key_mode(S, ZX_KEYMODE_POSITIONAL);
    check(zxsession_key_mode(S) == ZX_KEYMODE_POSITIONAL, "POSITIONAL is selected");
    check(zxsession_get_int(S, "key_mode", -1) == ZX_KEYMODE_POSITIONAL, "and kept in the settings");
    nothing("nothing held");

    check(key('a', 'a', 1, 0) == 1, "POSITIONAL a: consumed");
    expect("POSITIONAL a is A", K(1, 0), -1, -1);
    key('a', 'a', 0, 0);
    nothing("POSITIONAL a up");
    key('a', 'A', 1, ZX_MOD_SHIFT);
    expect("POSITIONAL: the character does not matter, the key does (a, unicode A, no CAPS)", K(1, 0), -1, -1);
    key('a', 'A', 0, ZX_MOD_SHIFT);
    key(ZX_KEYSYM_LSHIFT, 0, 1, ZX_MOD_SHIFT);
    expect("POSITIONAL Left Shift is CAPS SHIFT", CAPS, -1, -1);
    key('A', 'A', 1, ZX_MOD_SHIFT);
    expect("POSITIONAL a shifted keysym is the same key", CAPS, K(1, 0), -1);
    key('A', 'A', 0, ZX_MOD_SHIFT);
    key(ZX_KEYSYM_LSHIFT, 0, 0, 0);
    key(ZX_KEYSYM_LCTRL, 0, 1, ZX_MOD_CTRL);
    expect("POSITIONAL Left Ctrl is SYMBOL SHIFT", SYM, -1, -1);
    key(ZX_KEYSYM_LCTRL, 0, 0, 0);
    key(ZX_KEYSYM_RETURN, '\r', 1, 0);
    key(ZX_KEYSYM_SPACE, ' ', 1, 0);
    expect("POSITIONAL Return and Space", ZX_TARGET_ENTER, ZX_TARGET_SPACE, -1);
    key(ZX_KEYSYM_RETURN, '\r', 0, 0);
    key(ZX_KEYSYM_SPACE, ' ', 0, 0);
    nothing("up");

    /* what the bindings leave out is not a key here */
    check(key(ZX_KEYSYM_BACKSPACE, 8, 1, 0) == 0 && key(ZX_KEYSYM_UP, 0, 1, 0) == 0 &&
          key(ZX_KEYSYM_ESCAPE, 0, 1, 0) == 0 && key(';', ';', 1, 0) == 0 && key('-', '-', 1, 0) == 0,
          "POSITIONAL: Backspace, arrows, Escape, ; and - are no keys");
    nothing("held nothing");
    check(key(ZX_KEYSYM_F5, 0, 1, 0) == 0, "an unbound F5 is the frontend's");

    /* auto-repeat on a bound key is consumed and holds once */
    key('q', 'q', 1, 0);
    check(zxsession_key_event(S, 'q', 'q', 1, 0, 1) == 1, "POSITIONAL repeat of a bound key: consumed");
    check(zxsession_key_event(S, ';', ';', 1, 0, 1) == 0, "POSITIONAL repeat of an unbound key: not");
    key('q', 'q', 0, 0);
    nothing("one release ends it");

    /* a rebind: the new key drives, the old does not, a press made before the
     * rebind is let go by its own release */
    zxsession_binding_set_key(S, K(0, 1), ';', stolen, sizeof stolen);
    check(key(';', ';', 1, 0) == 1, "; is bound now");
    expect("; is Z after the rebind", K(0, 1), -1, -1);
    key(';', ';', 0, 0);
    check(key('z', 'z', 1, 0) == 0, "and z is not");
    nothing("z held nothing");
    key(';', ';', 1, 0);
    zxsession_binding_set_key(S, K(1, 1), ';', stolen, sizeof stolen);
    key(';', ';', 0, 0);
    nothing("the release lets go of what the press held, though the binding moved");
    key(';', ';', 1, 0);
    expect("and now ; is S", K(1, 1), -1, -1);
    key(';', ';', 0, 0);
    zxsession_bindings_reset(S);
    key('z', 'z', 1, 0);
    expect("Defaults: z is Z", K(0, 1), -1, -1);
    key('z', 'z', 0, 0);

    /* system actions are the frontend's: a key bound to one is not consumed
     * and says which */
    zxsession_binding_set_key(S, ZX_TARGET_SYSACT(ZX_SYSACT_RESET), ZX_KEYSYM_F3, stolen, sizeof stolen);
    check(key(ZX_KEYSYM_F3, 0, 1, 0) == 0 && zxsession_key_sysaction(S, ZX_KEYSYM_F3) == ZX_SYSACT_RESET,
          "a key bound to Reset is reported, not consumed");
    nothing("and holds nothing");
    zxsession_bindings_reset(S);
    check(zxsession_key_sysaction(S, ZX_KEYSYM_F3) == -1, "Defaults: F3 is free");

    /* switching modes lets everything go */
    key('a', 'a', 1, 0);
    zxsession_set_key_mode(S, ZX_KEYMODE_NATURAL);
    nothing("a mode switch releases the held keys");
    zxsession_set_key_mode(S, 99);
    zxsession_set_key_mode(S, -1);
    check(zxsession_key_mode(S) == ZX_KEYMODE_NATURAL, "a bad mode changes nothing");
}

static void release_all(void)
{
    zxsession_set_key_mode(S, ZX_KEYMODE_NATURAL);
    key(ZX_KEYSYM_LSHIFT, 0, 1, ZX_MOD_SHIFT);
    key(ZX_KEYSYM_LCTRL, 0, 1, ZX_MOD_CTRL);
    key('a', 'A', 1, ZX_MOD_SHIFT);
    key('s', 's', 1, 0);
    key(ZX_KEYSYM_KP_8, '8', 1, 0);
    zxsession_pointer_press(S, K(2, 0), 1);
    zxsession_pointer_joy(S, 1, JB(ZX_JOY_RIGHT));
    {
        int held[] = {CAPS, SYM, K(1, 0), K(1, 1), K(2, 0), END};
        check(held_exactly(held), "a handful held");
    }
    zxsession_release_all(S);
    nothing("release_all lets go of every key, shift and the pointer's");
    check(joy_is(0, 0) && joy_is(1, 0), "and every joystick");
    key('a', 'a', 1, 0);
    expect("and the keyboard still works", K(1, 0), -1, -1);
    key('a', 'a', 0, 0);
    zxsession_release_all(NULL);

    /* the Controllers window's pointer is its own source; zxsession_press is the keyboard's */
    zxsession_pointer_press(S, K(7, 4), 1);
    zxsession_press(S, K(7, 4), 1);
    zxsession_pointer_press(S, K(7, 4), 0);
    expect("pointer and keyboard on one key: the keyboard still holds it", K(7, 4), -1, -1);
    zxsession_press(S, K(7, 4), 0);
    nothing("and both let go");
    zxsession_press(S, -1, 1);
    zxsession_press(S, ZX_TARGET_COUNT, 1);
    zxsession_pointer_press(S, 999, 1);
    nothing("a bad target is ignored");
}

static void paste(void)
{
    int n, waited;

    check(zxsession_paste(S, NULL) == 0, "paste of NULL queues nothing");
    check(zxsession_paste(S, "") == 0 && zxsession_paste_pending(S) == 0, "and so does the empty string");
    zxsession_set_paused(S, 1);          /* tap taps pile up while it is paused */
    n = zxsession_paste(S, "abc");
    check(n == 3, "three letters are three taps");
    check(zxsession_paste_pending(S) == 3, "all pending while paused");
    zxsession_paste_cancel(S);
    check(zxsession_paste_pending(S) == 0, "cancel empties the queue");
    check(zxsession_paste(S, "A") == 1, "a capital is one tap (CAPS SHIFT and the letter)");
    check(zxsession_paste(S, "10 PRINT \"HI\";:") == 15, "a BASIC line: symbols are taps too");
    check(zxsession_paste(S, "a\nb") == 3 && zxsession_paste(S, "a\r\nb") == 3 && zxsession_paste(S, "a\rb") == 3,
          "\\n, \\r and \\r\\n are one ENTER each");
    check(zxsession_paste(S, "a\tb") == 3, "a tab is a space");
    check(zxsession_paste(S, "a\xc3\xa9z") == 2, "a character the keyboard cannot make is skipped");
    check(zxsession_paste(S, "`~") == 2, "` is skipped, ~ is two taps (EXTEND MODE then SYMBOL+A)");
    check(zxsession_paste(S, "\xc2\xa3") == 1 && zxsession_paste(S, "\xc2\xa9") == 2,
          "the pound sign is SYMBOL SHIFT + X, the copyright sign extended");
    check(zxsession_paste(S, "[]{}\\|") == 12, "the six extended characters are two taps each");
    check(zxsession_paste(S, "!@#$%&'()_<>;\"^-+=:?/*,.") == 24, "every shifted symbol is one tap");
    check(zxsession_paste(S, "abcdefghijklmnopqrstuvwxyz0123456789 ") == 37, "letters, digits, space");
    zxsession_paste_cancel(S);

    /* a long paste past the chunking, then it plays out on the machine */
    {
        char *big = malloc(2001);
        memset(big, 'a', 2000);
        big[2000] = '\0';
        check(zxsession_paste(S, big) == 2000, "2000 characters queue");
        check(zxsession_paste_pending(S) >= 1000, "most still pending");
        free(big);
        zxsession_paste_cancel(S);
    }
    zxsession_set_paused(S, 0);
    n = zxsession_paste(S, "ab");
    check(n == 2, "two taps queue");
    for (waited = 0; waited < 3000 && zxsession_paste_pending(S) > 0; waited++)
        sleep_ms(10);
    check(zxsession_paste_pending(S) == 0, "a paste plays out");
    nothing("and leaves no key held");
}

/* Native key codes to keysyms (core/src/hid_keys.c). */
static void native_codes(void)
{
    check(zxsession_keysym_from_evdev(30) == 'a' && zxsession_keysym_from_evdev(16) == 'q' &&
          zxsession_keysym_from_evdev(2) == '1' && zxsession_keysym_from_evdev(11) == '0',
          "evdev: A Q 1 0");
    check(zxsession_keysym_from_evdev(57) == ZX_KEYSYM_SPACE && zxsession_keysym_from_evdev(28) == ZX_KEYSYM_RETURN &&
          zxsession_keysym_from_evdev(1) == ZX_KEYSYM_ESCAPE && zxsession_keysym_from_evdev(14) == ZX_KEYSYM_BACKSPACE,
          "evdev: Space Return Escape Backspace");
    check(zxsession_keysym_from_evdev(42) == ZX_KEYSYM_LSHIFT && zxsession_keysym_from_evdev(29) == ZX_KEYSYM_LCTRL &&
          zxsession_keysym_from_evdev(56) == ZX_KEYSYM_LALT && zxsession_keysym_from_evdev(54) == ZX_KEYSYM_RSHIFT,
          "evdev: Left Shift Ctrl Alt, Right Shift");
    check(zxsession_keysym_from_evdev(103) == ZX_KEYSYM_UP && zxsession_keysym_from_evdev(108) == ZX_KEYSYM_DOWN &&
          zxsession_keysym_from_evdev(105) == ZX_KEYSYM_LEFT && zxsession_keysym_from_evdev(106) == ZX_KEYSYM_RIGHT,
          "evdev: the arrows");
    check(zxsession_keysym_from_evdev(72) == ZX_KEYSYM_KP_8 && zxsession_keysym_from_evdev(82) == ZX_KEYSYM_KP_0,
          "evdev: keypad 8 and 0");
    check(zxsession_keysym_from_evdev(59) == ZX_KEYSYM_F1 && zxsession_keysym_from_evdev(88) == ZX_KEYSYM_F12,
          "evdev: F1 and F12");
    check(zxsession_keysym_from_evdev(0) == 0 && zxsession_keysym_from_evdev(100000) == 0, "evdev: 0 and out of range");
    check(zxsession_keysym_from_win_scancode(0x1E, 0) == 'a' && zxsession_keysym_from_win_scancode(0x39, 0) == ZX_KEYSYM_SPACE &&
          zxsession_keysym_from_win_scancode(0x1C, 0) == ZX_KEYSYM_RETURN &&
          zxsession_keysym_from_win_scancode(0x1C, 1) == ZX_KEYSYM_KP_ENTER &&
          zxsession_keysym_from_win_scancode(0x2A, 0) == ZX_KEYSYM_LSHIFT &&
          zxsession_keysym_from_win_scancode(0x1D, 0) == ZX_KEYSYM_LCTRL,
          "Windows scan codes: A Space Return, keypad Enter, shifts");
    check(zxsession_keysym_from_win_scancode(0x48, 1) == ZX_KEYSYM_UP && zxsession_keysym_from_win_scancode(0x48, 0) == ZX_KEYSYM_KP_8 &&
          zxsession_keysym_from_win_scancode(0x50, 1) == ZX_KEYSYM_DOWN,
          "Windows scan codes: extended 0x48 is Up, plain is keypad 8");
    check(zxsession_keysym_from_macos_keycode(0) == 'a' && zxsession_keysym_from_macos_keycode(49) == ZX_KEYSYM_SPACE &&
          zxsession_keysym_from_macos_keycode(36) == ZX_KEYSYM_RETURN && zxsession_keysym_from_macos_keycode(126) == ZX_KEYSYM_UP &&
          zxsession_keysym_from_macos_keycode(125) == ZX_KEYSYM_DOWN && zxsession_keysym_from_macos_keycode(123) == ZX_KEYSYM_LEFT &&
          zxsession_keysym_from_macos_keycode(56) == ZX_KEYSYM_LSHIFT && zxsession_keysym_from_macos_keycode(59) == ZX_KEYSYM_LCTRL,
          "macOS key codes: A Space Return, arrows, shift, control");
    check(zxsession_keysym_from_macos_keycode(18) == '1' && zxsession_keysym_from_macos_keycode(29) == '0',
          "macOS key codes: 1 and 0");
}

int main(void)
{
    char dir[512], data[600];
    zxsession_paths paths;
    zxsession_start_opts o;

    native_codes();

    test_tmpdir(dir, sizeof dir, "input");
    snprintf(data, sizeof data, "%s/data", dir);
    memset(&paths, 0, sizeof paths);
    paths.config_dir = dir;
    paths.data_dir = data;
    paths.fujinet_lib = "";
    S = zxsession_new(&paths);
    check(S != NULL, "a session");
    if (!S)
        return 1;

    /* not running: nothing is anybody's */
    check(zxsession_key_event(S, 'a', 'a', 1, 0, 0) == 0, "a stopped session takes no key");
    check(zxsession_paste(S, "a") == 0 && zxsession_paste_pending(S) == 0, "nor a paste");
    zxsession_press(S, K(1, 0), 1);
    check(zxsession_target_held(S, K(1, 0)) == 0, "nor a press");

    zxsession_default_opts(S, &o);
    o.machine = ZX_MACHINE_48K;
    o.card_mode = ZX_CARD_OFF;
    o.enable_fujinet = 0;
    o.enable_audio = 0;
    o.enable_gamepad = 0;
    check(zxsession_start(S, &o) == 0, "a 48K starts with no card");
    if (!zxsession_is_running(S))
        return 1;

    natural();
    joysticks();
    positional();
    release_all();
    paste();

    /* the same on a 128K: the keys are the machine's matrix whatever the model */
    zxsession_set_key_mode(S, ZX_KEYMODE_NATURAL);
    zxsession_set_int(S, "machine", ZX_MACHINE_128K);
    check(zxsession_restart(S) == 0 && zxsession_machine(S) == ZX_MACHINE_128K, "a 128K");
    key('q', 'q', 1, 0);
    expect("NATURAL q on the 128K", K(2, 0), -1, -1);
    key('q', 'q', 0, 0);
    nothing("up");
    /* a key held across a power cycle is still held after it */
    key('w', 'w', 1, 0);
    expect("w held", K(2, 1), -1, -1);
    check(zxsession_restart(S) == 0, "power cycle with a key down");
    expect("the key is still held after the power cycle", K(2, 1), -1, -1);
    key('w', 'w', 0, 0);
    nothing("and lets go");

    zxsession_stop(S);
    check(key('a', 'a', 1, 0) == 0, "a stopped session takes no key again");
    zxsession_free(S);
    printf("input_test: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
