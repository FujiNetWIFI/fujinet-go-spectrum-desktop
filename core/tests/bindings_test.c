/*
 * bindings_test -- the remappable table (core/src/bindings.c) with a real
 * settings store: the positional defaults on a US keyboard, joystick 1 on the
 * keypad, no keys on the system actions, the gamepads' defaults on both
 * joysticks, stealing on rebind (keys, and buttons within a joystick's
 * scope), persistence across sessions, Defaults, and the names.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "zxsession.h"
#include "test_tmpdir.h"

static int failures;
static void check(int ok, const char *what)
{
    if (!ok)
    {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

#define K(r, c) ZX_TARGET_KEY(r, c)

int main(void)
{
    char dir[512], data[600], stolen[256], name[64], file[700], line[8192];
    zxsession_paths paths;
    zxsession *s;
    zx_binding b;
    FILE *f;

    test_tmpdir(dir, sizeof dir, "bindings");
    snprintf(data, sizeof data, "%s/data", dir);
    memset(&paths, 0, sizeof paths);
    paths.config_dir = dir;
    paths.data_dir = data;
    paths.fujinet_lib = "";
    s = zxsession_new(&paths);
    check(s != NULL, "a session");
    if (!s)
        return 1;

    /* the matrix on the host's own keys; Shift and Ctrl are the two shifts */
    check(zxsession_target_for_key(s, 'a') == K(1, 0), "a is A");
    check(zxsession_target_for_key(s, 'A') == K(1, 0), "A (shifted) is A too");
    check(zxsession_target_for_key(s, 'q') == K(2, 0), "q is Q");
    check(zxsession_target_for_key(s, '0') == K(4, 0), "0 is 0 (row 4, not row 3)");
    check(zxsession_target_for_key(s, '6') == K(4, 4), "6 is 6");
    check(zxsession_target_for_key(s, '1') == K(3, 0), "1 is 1");
    check(zxsession_target_for_key(s, 'p') == K(5, 0), "p is P");
    check(zxsession_target_for_key(s, 'h') == K(6, 4), "h is H");
    check(zxsession_target_for_key(s, 'b') == K(7, 4), "b is B");
    check(zxsession_target_for_key(s, ZX_KEYSYM_LSHIFT) == ZX_TARGET_CAPS_SHIFT,
          "Left Shift is CAPS SHIFT");
    check(zxsession_target_for_key(s, ZX_KEYSYM_RSHIFT) == -1, "Right Shift is not bound");
    check(zxsession_target_for_key(s, ZX_KEYSYM_LCTRL) == ZX_TARGET_SYMBOL_SHIFT,
          "Left Ctrl is SYMBOL SHIFT");
    check(zxsession_target_for_key(s, ZX_KEYSYM_RETURN) == ZX_TARGET_ENTER, "Return is ENTER");
    check(zxsession_target_for_key(s, ZX_KEYSYM_KP_ENTER) == ZX_TARGET_ENTER,
          "Keypad Enter folds onto Return");
    check(zxsession_target_for_key(s, ZX_KEYSYM_SPACE) == ZX_TARGET_SPACE, "Space is SPACE");
    check(zxsession_target_for_key(s, ZX_KEYSYM_UP) == -1,
          "the arrows are not bound (NATURAL types CAPS 5-8)");
    check(zxsession_target_for_key(s, 0) == -1, "keysym 0 is nothing");

    /* every one of the 40 matrix keys has exactly one default key */
    {
        int bound = 0, distinct = 1;
        for (int t = 0; t < ZX_KEY_TARGETS; t++)
        {
            b = zxsession_binding_get(s, t);
            if (b.keysym)
                bound++;
            if (b.keysym && zxsession_target_for_key(s, b.keysym) != t)
                distinct = 0;
        }
        check(bound == ZX_KEY_TARGETS, "all 40 keys have a default key");
        check(distinct, "and each key maps back to its own target");
    }

    /* joystick 1 on the keypad, joystick 2 on no key; no key for the actions */
    check(zxsession_target_for_key(s, ZX_KEYSYM_KP_8) == ZX_TARGET_JOY(0, ZX_JOY_UP), "KP 8 is up");
    check(zxsession_target_for_key(s, ZX_KEYSYM_KP_2) == ZX_TARGET_JOY(0, ZX_JOY_DOWN), "KP 2 is down");
    check(zxsession_target_for_key(s, ZX_KEYSYM_KP_4) == ZX_TARGET_JOY(0, ZX_JOY_LEFT), "KP 4 is left");
    check(zxsession_target_for_key(s, ZX_KEYSYM_KP_6) == ZX_TARGET_JOY(0, ZX_JOY_RIGHT), "KP 6 is right");
    check(zxsession_target_for_key(s, ZX_KEYSYM_KP_0) == ZX_TARGET_JOY(0, ZX_JOY_FIRE), "KP 0 fires");
    for (int a = 0; a < ZX_JOY_PER_PORT; a++)
        check(zxsession_binding_get(s, ZX_TARGET_JOY(1, a)).keysym == 0,
              "joystick 2 has no default key");
    for (int sa = 0; sa < ZX_SYSACT_COUNT; sa++)
    {
        check(zxsession_binding_get(s, ZX_TARGET_SYSACT(sa)).keysym == 0,
              "a system action has no default key");
        check(zxsession_key_sysaction(s, ZX_KEYSYM_F9) == -1, "F9 is the frontend's");
    }
    check(zxsession_target_for_key(s, ZX_KEYSYM_F1) == -1 &&
          zxsession_target_for_key(s, ZX_KEYSYM_F12) == -1, "F1 and F12 stay free");

    /* the pads: D-pad and South on both joysticks; scoped to the pad's port */
    check(zxsession_target_for_button(s, 0, ZX_PAD_BTN_SOUTH) == ZX_TARGET_JOY(0, ZX_JOY_FIRE),
          "South fires joystick 1 on pad 1");
    check(zxsession_target_for_button(s, 1, ZX_PAD_BTN_SOUTH) == ZX_TARGET_JOY(1, ZX_JOY_FIRE),
          "South fires joystick 2 on pad 2");
    check(zxsession_target_for_button(s, 1, ZX_PAD_BTN_DPAD_LEFT) == ZX_TARGET_JOY(1, ZX_JOY_LEFT),
          "the D-pad moves joystick 2 on pad 2");
    check(zxsession_target_for_button(s, 0, ZX_PAD_BTN_DPAD_UP) == ZX_TARGET_JOY(0, ZX_JOY_UP),
          "D-pad up is joystick 1's up");
    check(zxsession_target_for_button(s, 0, ZX_PAD_BTN_EAST) == -1,
          "East has no binding (the pad layer aliases it to fire)");
    check(zxsession_target_for_button(s, 0, ZX_PAD_BTN_NONE) == -1, "NONE is nothing");
    check(zxsession_target_for_button(s, 7, ZX_PAD_BTN_SOUTH) == ZX_TARGET_JOY(0, ZX_JOY_FIRE),
          "a port out of range is joystick 1's");

    /* a key rebind steals, names what it took, and works on the new key */
    zxsession_binding_set_key(s, ZX_TARGET_JOY(0, ZX_JOY_FIRE), ZX_KEYSYM_RALT, stolen, sizeof stolen);
    check(zxsession_target_for_key(s, ZX_KEYSYM_RALT) == ZX_TARGET_JOY(0, ZX_JOY_FIRE),
          "Right Alt fires now");
    check(zxsession_target_for_key(s, ZX_KEYSYM_KP_0) == -1, "KP 0 nothing");
    check(stolen[0] == '\0', "a free key takes nothing");
    zxsession_binding_set_key(s, K(1, 1), 'a', stolen, sizeof stolen);
    check(zxsession_target_for_key(s, 'a') == K(1, 1), "a is S after a rebind");
    check(strstr(stolen, "Key: A") != NULL, "the rebind names what it took");
    check(zxsession_binding_get(s, K(1, 0)).keysym == 0, "and A has no key now");
    zxsession_binding_set_key(s, K(1, 2), 'A', stolen, sizeof stolen);
    check(zxsession_target_for_key(s, 'a') == K(1, 2) && strstr(stolen, "Key: S"),
          "a shifted keysym is folded: binding 'A' is the key 'a'");
    zxsession_binding_set_key(s, K(1, 3), 0, stolen, sizeof stolen);
    check(zxsession_binding_get(s, K(1, 3)).keysym == 0 && stolen[0] == '\0',
          "keysym 0 unbinds, taking nothing");
    zxsession_binding_set_key(s, ZX_TARGET_SYSACT(ZX_SYSACT_RESET), ZX_KEYSYM_F3, stolen,
                              sizeof stolen);
    check(zxsession_key_sysaction(s, ZX_KEYSYM_F3) == ZX_SYSACT_RESET, "F3 is Reset");
    zxsession_binding_set_key(s, 9999, 'z', stolen, sizeof stolen);
    check(zxsession_target_for_key(s, 'z') == K(0, 1), "a bad target changes nothing");
    zxsession_binding_set_key(s, K(0, 1), 'p', NULL, 0);
    check(zxsession_target_for_key(s, 'p') == K(0, 1), "no stolen buffer is fine");

    /* a button rebind steals within the joystick's scope */
    zxsession_binding_set_button(s, ZX_TARGET_JOY(0, ZX_JOY_UP), ZX_PAD_BTN_SOUTH, stolen,
                                 sizeof stolen);
    check(zxsession_target_for_button(s, 0, ZX_PAD_BTN_SOUTH) == ZX_TARGET_JOY(0, ZX_JOY_UP),
          "South is joystick 1's up");
    check(strstr(stolen, "Joystick 1: Fire") != NULL, "it took joystick 1's fire");
    check(zxsession_target_for_button(s, 1, ZX_PAD_BTN_SOUTH) == ZX_TARGET_JOY(1, ZX_JOY_FIRE),
          "and left joystick 2's alone");
    zxsession_binding_set_button(s, K(0, 2), ZX_PAD_BTN_SOUTH, stolen, sizeof stolen);
    check(strstr(stolen, "Joystick 1: Up") && strstr(stolen, "Joystick 2: Fire"),
          "a machine-wide target takes the button from both joysticks");
    check(zxsession_target_for_button(s, 0, ZX_PAD_BTN_SOUTH) == K(0, 2) &&
          zxsession_target_for_button(s, 1, ZX_PAD_BTN_SOUTH) == K(0, 2),
          "and every pad reaches it");
    zxsession_binding_set_button(s, K(0, 3), ZX_PAD_BTN_RAW_BASE + 3, stolen, sizeof stolen);
    check(zxsession_binding_get(s, K(0, 3)).button == ZX_PAD_BTN_RAW_BASE + 3, "a raw button binds");
    zxsession_binding_set_button(s, K(0, 3), ZX_PAD_BTN_NONE, stolen, sizeof stolen);
    check(zxsession_binding_get(s, K(0, 3)).button == ZX_PAD_BTN_NONE, "NONE unbinds a button");
    zxsession_settings_flush(s);

    /* persisted as the entries that differ, in settings.ini */
    snprintf(file, sizeof file, "%s/settings.ini", dir);
    f = fopen(file, "r");
    check(f != NULL, "settings.ini is written");
    if (f)
    {
        int found = 0;
        while (fgets(line, sizeof line, f))
            if (!strncmp(line, "bindings=", 9))
            {
                found = 1;
                check(strstr(line, "k:") && strlen(line) < 400, "only the differences are stored");
            }
        fclose(f);
        check(found, "the bindings key is there");
    }
    zxsession_free(s);

    s = zxsession_new(&paths);
    check(zxsession_target_for_key(s, 'a') == K(1, 2), "a is still D");
    check(zxsession_target_for_key(s, ZX_KEYSYM_RALT) == ZX_TARGET_JOY(0, ZX_JOY_FIRE),
          "Right Alt still fires");
    check(zxsession_target_for_key(s, ZX_KEYSYM_F3) == ZX_TARGET_SYSACT(ZX_SYSACT_RESET),
          "F3 is still Reset");
    check(zxsession_target_for_button(s, 0, ZX_PAD_BTN_SOUTH) == K(0, 2), "South is still Key X");
    zxsession_bindings_reset(s);
    check(zxsession_target_for_key(s, 'a') == K(1, 0), "Defaults: a is A again");
    check(zxsession_target_for_key(s, ZX_KEYSYM_KP_0) == ZX_TARGET_JOY(0, ZX_JOY_FIRE),
          "and KP 0 fires");
    check(zxsession_target_for_key(s, ZX_KEYSYM_F3) == -1, "and F3 is free");
    check(zxsession_target_for_button(s, 0, ZX_PAD_BTN_SOUTH) == ZX_TARGET_JOY(0, ZX_JOY_FIRE),
          "and South fires");
    check(!strcmp(zxsession_get_str(s, "bindings", "x"), ""), "the stored differences are empty");
    zxsession_free(s);
    s = zxsession_new(&paths);
    check(zxsession_target_for_key(s, 'a') == K(1, 0), "a defaults persist too");

    /* the names */
    check(!strcmp(zx_target_name(ZX_TARGET_SYMBOL_SHIFT), "Key: SYMBOL SHIFT"), "key names");
    check(!strcmp(zx_target_name(K(2, 0)), "Key: Q"), "Q's name");
    check(!strcmp(zx_target_name(ZX_TARGET_JOY(1, ZX_JOY_FIRE)), "Joystick 2: Fire"), "joystick names");
    check(!strcmp(zx_target_name(ZX_TARGET_SYSACT(ZX_SYSACT_RESET)), "Reset"), "an action's name");
    check(!strcmp(zx_target_name(ZX_TARGET_SYSACT(ZX_SYSACT_CARD_BUTTON)), "Card Button"),
          "the card button's name");
    check(!strcmp(zx_target_short_name(ZX_TARGET_SYMBOL_SHIFT), "SYMBOL SHIFT"), "short key name");
    check(!strcmp(zx_target_short_name(ZX_TARGET_JOY(0, ZX_JOY_LEFT)), "Left"), "short joystick name");
    check(zx_target_name(-1)[0] == '\0' && zx_target_name(ZX_TARGET_COUNT)[0] == '\0',
          "an invalid target has no name");
    check(zx_target_valid(0) && zx_target_valid(ZX_TARGET_COUNT - 1) && !zx_target_valid(-1) &&
          !zx_target_valid(ZX_TARGET_COUNT), "target validity");
    check(ZX_TARGET_COUNT == 40 + 10 + ZX_SYSACT_COUNT, "40 keys, 10 joystick contacts, the actions");
    check(!strcmp(zx_key_name(0, 0), "CAPS SHIFT") && !strcmp(zx_key_name(7, 0), "SPACE") &&
          !strcmp(zx_key_name(7, 1), "SYMBOL SHIFT") && !strcmp(zx_key_name(4, 0), "0") &&
          zx_key_name(8, 0) == NULL && zx_key_name(0, 5) == NULL && zx_key_name(-1, 0) == NULL,
          "zx_key_name, and NULL outside the matrix");
    check(!strcmp(zx_pad_button_name(ZX_PAD_BTN_SOUTH), "A") &&
          !strcmp(zx_pad_button_name(ZX_PAD_BTN_DPAD_UP), "D-pad Up") &&
          !strcmp(zx_pad_button_name(ZX_PAD_BTN_RAW_BASE + 5), "Button 5") &&
          !strcmp(zx_pad_button_name(ZX_PAD_HAT_BASE + 8 + 2), "Hat 1 Right") &&
          zx_pad_button_name(ZX_PAD_BTN_NONE)[0] == '\0',
          "pad button names");
    zxsession_keysym_name('a', name, sizeof name);
    check(!strcmp(name, "A"), "a key's name is upper case");
    zxsession_keysym_name(ZX_KEYSYM_F5, name, sizeof name);
    check(!strcmp(name, "F5"), "F5");
    zxsession_keysym_name(ZX_KEYSYM_KP_7, name, sizeof name);
    check(!strcmp(name, "Keypad 7"), "Keypad 7");
    zxsession_keysym_name(ZX_KEYSYM_LCTRL, name, sizeof name);
    check(!strcmp(name, "Left Ctrl"), "Left Ctrl");
    zxsession_keysym_name(0x1234567, name, sizeof name);
    check(!strncmp(name, "Key 0x", 6), "an unknown keysym is hex");
    check(zxsession_keysym_name('a', name, 0) == 0, "no room, no name");

    zxsession_free(s);
    printf("bindings_test: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
