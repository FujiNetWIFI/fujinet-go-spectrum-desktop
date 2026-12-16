/*
 * gamepad_test -- the gamepad layer's pure helpers (no hardware): the sticks'
 * hysteresis (0.5 in, 0.35 out), the left stick and D-pad as the joystick's
 * four directions, port assignment
 * and the SDL button tables; and that the SDL gamepad subsystem starts and
 * stops cleanly with nothing attached.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stdio.h>
#include <string.h>

#include "zxsession.h"
#include "gamepad_sdl.h"
#include "test_tmpdir.h"

static int failures;
static void check(int ok, const char *what)
{
    printf("%s: %s\n", ok ? "ok" : "FAIL", what);
    if (!ok) failures++;
}

int main(void)
{
    int assign[4];

    /* stick hysteresis: in at half deflection, out below 0.35 */
    check(ZX_STICK_ENTER == 0.5f && ZX_STICK_EXIT == 0.35f, "the thresholds are 0.5 and 0.35");
#define IN  ZX_STICK_ENTER, ZX_STICK_EXIT
    check(zx_dir_from_stick(0.f, 0.f, 0, IN) == 0, "centered stick is no direction");
    check(zx_dir_from_stick(0.6f, 0.f, 0, IN) == ZX_DIR_RIGHT, "past half right engages right");
    check(zx_dir_from_stick(0.4f, 0.f, 0, IN) == 0, "two fifths right does not engage");
    check(zx_dir_from_stick(0.4f, 0.f, ZX_DIR_RIGHT, IN) == ZX_DIR_RIGHT, "but holds once engaged");
    check(zx_dir_from_stick(0.3f, 0.f, ZX_DIR_RIGHT, IN) == 0, "and releases below exit");
    check(zx_dir_from_stick(-0.6f, -0.6f, 0, IN) == (ZX_DIR_LEFT | ZX_DIR_UP), "diagonals are two bits");
    check(zx_dir_from_stick(0.6f, 0.05f, 0, IN) == ZX_DIR_RIGHT,
          "a pure horizontal picks up no vertical noise");
    check(zx_dir_from_stick(0.f, 0.9f, ZX_DIR_RIGHT, IN) == ZX_DIR_DOWN,
          "an axis is judged on its own: a stick that left right is down");

    /* directions as the controller's stick contacts */
#define ACT(a) (1u << (a))
    check(zx_acts_from_dir(ZX_DIR_UP) == ACT(ZX_JOY_UP) &&
          zx_acts_from_dir(ZX_DIR_DOWN) == ACT(ZX_JOY_DOWN) &&
          zx_acts_from_dir(ZX_DIR_LEFT) == ACT(ZX_JOY_LEFT) &&
          zx_acts_from_dir(ZX_DIR_RIGHT) == ACT(ZX_JOY_RIGHT),
          "up is forward, down is back, left and right are the stick's four contacts");
    check(zx_acts_from_dir(ZX_DIR_UP | ZX_DIR_LEFT) == (ACT(ZX_JOY_UP) | ACT(ZX_JOY_LEFT)) &&
          zx_acts_from_dir(ZX_DIR_DOWN | ZX_DIR_RIGHT) == (ACT(ZX_JOY_DOWN) | ACT(ZX_JOY_RIGHT)),
          "a diagonal is two contacts");
    check(zx_acts_from_dir(ZX_DIR_UP | ZX_DIR_DOWN) == 0 && zx_acts_from_dir(0) == 0 &&
          zx_acts_from_dir(ZX_DIR_LEFT | ZX_DIR_RIGHT) == 0,
          "opposites cancel");
    check(zx_acts_from_dir(ZX_DIR_UP | ZX_DIR_DOWN | ZX_DIR_LEFT) == ACT(ZX_JOY_LEFT),
          "a cancelled axis leaves the other one alone");

    /* port assignment */
    assign[0] = -1; assign[1] = -1; assign[2] = -1;
    check(zx_pad_for_port(assign, 2, 0) == 0 && zx_pad_for_port(assign, 2, 1) == 1,
          "connection order: first pad player 1, second pad player 2");
    check(zx_pad_for_port(assign, 1, 1) == -1, "one pad leaves joystick 2 to the keyboard");
    assign[0] = 1; assign[1] = -1;
    check(zx_pad_for_port(assign, 2, 1) == 0 && zx_pad_for_port(assign, 2, 0) == 1,
          "an explicit assignment wins and the other pad fills the gap");
    assign[0] = 1; assign[1] = 1;
    check(zx_pad_for_port(assign, 2, 1) == 0 && zx_pad_for_port(assign, 2, 0) == -1,
          "two pads on one port: the first wins, the other port stays empty");

    /* SDL button tables round-trip */
    {
        int b, ok = 1;
        for (b = 0; b < ZX_PAD_BTN_LEFT_TRIGGER; b++) {
            int sdl = zx_sdl_button_from_pad(b);
            if (sdl < 0 || zx_pad_button_from_sdl((uint8_t)sdl) != b) ok = 0;
        }
        check(ok, "every named button round-trips through the SDL tables");
        check(zx_pad_button_from_sdl(200) == ZX_PAD_BTN_NONE, "an unknown SDL button is NONE");
    }

    /* the subsystem with no hardware: a session with gamepads enabled
     * starts, reports zero pads, and stops */
    {
        char cfg[512], data[512];
        zxsession_paths p;
        zxsession *s;
        zxsession_start_opts o;
        test_tmpdir(cfg, sizeof cfg, "gcfg");
        test_tmpdir(data, sizeof data, "gdata");
        memset(&p, 0, sizeof p);
        p.config_dir = cfg; p.data_dir = data; p.fujinet_lib = "";
        s = zxsession_new(&p);
        zxsession_default_opts(s, &o);
        o.enable_fujinet = 0; o.card_mode = ZX_CARD_OFF; o.enable_audio = 0; o.enable_gamepad = 1;
        check(zxsession_start(s, &o) == 0, "session starts with the gamepad thread");
        check(zxsession_gamepad_count(s) >= 0, "gamepad count answers");
        check(zxsession_gamepad_effective_port(s, 99) == -1, "an absent pad has no port");
        zxsession_gamepad_capture_begin(s);
        check(zxsession_gamepad_capture_poll(s, NULL) == 0, "nothing captured with no pad");
        zxsession_gamepad_capture_cancel(s);
        zxsession_stop(s);
        zxsession_free(s);
        check(1, "session with gamepads stops cleanly");
    }

    printf("%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
