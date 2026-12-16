/*
 * controls_test -- the Controllers window's layout (core/src/controls.c) for
 * all seven models and every joystick interface: the parts each model has
 * (datacorder on the +2 and +2A, the +3's drive, the 128's grille, the
 * rainbow, RESET only where the model has the button), every pressable part
 * on a valid target and inside the window, the hit test at each part's
 * middle, the round buttons' corners, no overlap between a joystick's fire
 * buttons and its stick plate, the sockets' and captions' text for each
 * interface, and the stick's gesture sectors.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <math.h>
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

static int pressable(int kind)
{
    return kind == ZX_CTL_BUTTON || kind == ZX_CTL_CARD_BUTTON || kind == ZX_CTL_MODE_SWITCH ||
           kind == ZX_CTL_JOY_DIR || kind == ZX_CTL_JOY_FIRE || kind == ZX_CTL_STICK;
}

static int overlap(const zx_control *a, const zx_control *b)
{
    return a->x < b->x + b->w && b->x < a->x + a->w && a->y < b->y + b->h && b->y < a->y + a->h;
}

static int count_kind(const zx_control *c, int n, int kind)
{
    int k = 0;
    for (int i = 0; i < n; i++)
        k += c[i].kind == kind;
    return k;
}

static int find_kind(const zx_control *c, int n, int kind, int port)
{
    for (int i = 0; i < n; i++)
        if (c[i].kind == kind && c[i].port == port)
            return i;
    return -1;
}

/* one machine, one pair of interfaces */
static void one(zxsession *s, int m, int t0, int t1)
{
    char what[200];
    int n;
    float w, h;
    const zx_control *c = zxsession_controls_layout(s, m, &n, &w, &h);
    const char *mn = zx_machine_short_name(m);
    int seen[ZX_TARGET_COUNT] = {0};

    snprintf(what, sizeof what, "%s: a layout (%d parts, %.1f x %.1f)", mn, n, w, h);
    check(c && n > 20 && w > 10 && h > 8, what);
    if (!c)
        return;

    /* the case strip's parts per model */
    snprintf(what, sizeof what, "%s: one case strip and one badge", mn);
    check(count_kind(c, n, ZX_CTL_CASE) == 1 && count_kind(c, n, ZX_CTL_BADGE) == 1, what);
    snprintf(what, sizeof what, "%s: the datacorder only on the +2 and +2A", mn);
    check(count_kind(c, n, ZX_CTL_TAPE) == (m == ZX_MACHINE_PLUS2 || m == ZX_MACHINE_PLUS2A), what);
    snprintf(what, sizeof what, "%s: the 3\" drive only on the +3", mn);
    check(count_kind(c, n, ZX_CTL_DRIVE) == (m == ZX_MACHINE_PLUS3 ? 1 : 0), what);
    snprintf(what, sizeof what, "%s: the grille only on the 128K", mn);
    check(count_kind(c, n, ZX_CTL_GRILLE) == (m == ZX_MACHINE_128K ? 1 : 0), what);
    snprintf(what, sizeof what, "%s: the rainbow on every model but the +2A and +3", mn);
    check(count_kind(c, n, ZX_CTL_RAINBOW) == (m == ZX_MACHINE_PLUS2A || m == ZX_MACHINE_PLUS3 ? 0 : 1),
          what);
    snprintf(what, sizeof what, "%s: RESET exactly where the model has the button", mn);
    {
        int reset = 0, power = 0;
        for (int i = 0; i < n; i++)
            if (c[i].kind == ZX_CTL_BUTTON)
            {
                if (!strcmp(c[i].label, "RESET"))
                {
                    reset++;
                    check(c[i].target == ZX_TARGET_SYSACT(ZX_SYSACT_RESET), "RESET drives Reset");
                }
                if (!strcmp(c[i].label, "POWER"))
                {
                    power++;
                    check(c[i].target == ZX_TARGET_SYSACT(ZX_SYSACT_POWER_CYCLE),
                          "POWER drives Power Cycle");
                }
            }
        check(reset == (zx_machine_has_reset(m) ? 1 : 0) && power == 1, what);
    }
    snprintf(what, sizeof what, "%s: the mode switch and the card button, once each", mn);
    check(count_kind(c, n, ZX_CTL_MODE_SWITCH) == 1 && count_kind(c, n, ZX_CTL_CARD_BUTTON) == 1, what);
    snprintf(what, sizeof what, "%s: two of each joystick part, two fire buttons and four arrows each", mn);
    check(count_kind(c, n, ZX_CTL_JOY_BASE) == 2 && count_kind(c, n, ZX_CTL_STICK) == 2 &&
          count_kind(c, n, ZX_CTL_SOCKET) == 2 && count_kind(c, n, ZX_CTL_CAPTION) == 2 &&
          count_kind(c, n, ZX_CTL_JOY_FIRE) == 4 && count_kind(c, n, ZX_CTL_JOY_DIR) == 8, what);

    for (int i = 0; i < n; i++)
    {
        snprintf(what, sizeof what, "%s: part %d (kind %d) is inside the window", mn, i, c[i].kind);
        check(c[i].x >= 0 && c[i].y >= 0 && c[i].x + c[i].w <= w + 0.001f &&
              c[i].y + c[i].h <= h + 0.001f && c[i].w > 0 && c[i].h > 0, what);
        if (!pressable(c[i].kind))
            continue;
        if (c[i].kind != ZX_CTL_STICK)
        {
            snprintf(what, sizeof what, "%s: part %d (%s) drives a valid target", mn, i, c[i].label);
            check(zx_target_valid(c[i].target), what);
            if (zx_target_valid(c[i].target))
                seen[c[i].target]++;
        }
        else
            check(c[i].target == -1, "the stick plate is dragged, not bound");
        snprintf(what, sizeof what, "%s: part %d (%s, kind %d) is hit from its middle", mn, i,
                 c[i].label, c[i].kind);
        check(zxsession_controls_hit(s, m, c[i].x + c[i].w / 2, c[i].y + c[i].h / 2) == i, what);
        for (int j = 0; j < i; j++)
        {
            if (!pressable(c[j].kind))
                continue;
            /* the arrows sit on their stick's plate on purpose */
            if ((c[i].kind == ZX_CTL_JOY_DIR && c[j].kind == ZX_CTL_STICK && c[i].port == c[j].port) ||
                (c[j].kind == ZX_CTL_JOY_DIR && c[i].kind == ZX_CTL_STICK && c[i].port == c[j].port))
                continue;
            snprintf(what, sizeof what, "%s: parts %d (%s) and %d (%s) do not overlap", mn, i,
                     c[i].label, j, c[j].label);
            check(!overlap(&c[i], &c[j]), what);
        }
    }

    /* the buttons are on the case strip, the joysticks below it */
    {
        int cs = find_kind(c, n, ZX_CTL_CASE, -1);
        for (int i = 0; i < n; i++)
        {
            if (c[i].kind == ZX_CTL_BUTTON || c[i].kind == ZX_CTL_MODE_SWITCH ||
                c[i].kind == ZX_CTL_CARD_BUTTON)
            {
                snprintf(what, sizeof what, "%s: %s is on the case strip", mn, c[i].label);
                check(cs >= 0 && c[i].y >= c[cs].y && c[i].y + c[i].h <= c[cs].y + c[cs].h &&
                      c[i].x >= c[cs].x && c[i].x + c[i].w <= c[cs].x + c[cs].w, what);
            }
            if (cs >= 0 && c[i].port >= 0 && c[i].kind != ZX_CTL_CASE)
                check(c[i].y >= c[cs].y + c[cs].h, "a joystick part is below the case strip");
        }
    }

    for (int p = 0; p < ZX_PLAYERS; p++)
    {
        int base = find_kind(c, n, ZX_CTL_JOY_BASE, p), stick = find_kind(c, n, ZX_CTL_STICK, p);
        int fires = 0;
        for (int a = 0; a < ZX_JOY_PER_PORT; a++)
        {
            snprintf(what, sizeof what, "%s: joystick %d: %s is on the window %d time(s)", mn, p + 1,
                     zx_target_short_name(ZX_TARGET_JOY(p, a)), seen[ZX_TARGET_JOY(p, a)]);
            check(seen[ZX_TARGET_JOY(p, a)] == (a == ZX_JOY_FIRE ? 2 : 1), what);
        }
        check(base >= 0 && stick >= 0, "a base and a plate");
        if (base < 0 || stick < 0)
            continue;
        /* the plate is inside its base */
        check(c[stick].x >= c[base].x && c[stick].y >= c[base].y &&
              c[stick].x + c[stick].w <= c[base].x + c[base].w &&
              c[stick].y + c[stick].h <= c[base].y + c[base].h, "the plate is on its base");
        for (int i = 0; i < n; i++)
        {
            if (c[i].port != p)
                continue;
            if (c[i].kind == ZX_CTL_JOY_FIRE)
            {
                fires++;
                snprintf(what, sizeof what, "%s: joystick %d: a fire button clear of the plate", mn, p + 1);
                check(!overlap(&c[i], &c[stick]), what);
                check(c[i].act_mask == 1u << ZX_JOY_FIRE && c[i].w == c[i].h, "fire: its bit, round");
                check(c[i].x >= c[base].x && c[i].x + c[i].w <= c[base].x + c[base].w, "fire on the base");
            }
            if (c[i].kind == ZX_CTL_JOY_DIR)
            {
                int a = c[i].target - ZX_TARGET_JOY(p, 0);
                snprintf(what, sizeof what, "%s: joystick %d: an arrow is on the plate with its bit", mn, p + 1);
                check(a >= 0 && a < ZX_JOY_FIRE && c[i].act_mask == 1u << a &&
                      c[i].x >= c[stick].x && c[i].y >= c[stick].y &&
                      c[i].x + c[i].w <= c[stick].x + c[stick].w &&
                      c[i].y + c[i].h <= c[stick].y + c[stick].h, what);
            }
        }
        check(fires == 2, "two fire buttons");
        /* the arrows' places: up above down, left before right */
        {
            const zx_control *u = NULL, *d = NULL, *l = NULL, *r = NULL;
            for (int i = 0; i < n; i++)
                if (c[i].kind == ZX_CTL_JOY_DIR && c[i].port == p)
                {
                    if (c[i].target == ZX_TARGET_JOY(p, ZX_JOY_UP)) u = &c[i];
                    if (c[i].target == ZX_TARGET_JOY(p, ZX_JOY_DOWN)) d = &c[i];
                    if (c[i].target == ZX_TARGET_JOY(p, ZX_JOY_LEFT)) l = &c[i];
                    if (c[i].target == ZX_TARGET_JOY(p, ZX_JOY_RIGHT)) r = &c[i];
                }
            check(u && d && l && r && u->y < d->y && l->x < r->x, "arrows: up above down, left before right");
        }
    }
    check(seen[ZX_TARGET_SYSACT(ZX_SYSACT_CARD_MODE)] == 1 &&
          seen[ZX_TARGET_SYSACT(ZX_SYSACT_CARD_BUTTON)] == 1, "the card's two controls drive their actions");

    /* round parts: the middle hits, the rect's corner does not */
    for (int i = 0; i < n; i++)
    {
        if (c[i].kind != ZX_CTL_JOY_FIRE && c[i].kind != ZX_CTL_CARD_BUTTON)
            continue;
        float r = c[i].w / 2, cx = c[i].x + r, cy = c[i].y + r;
        snprintf(what, sizeof what, "%s: round part %d: just inside its edge hits", mn, i);
        check(zxsession_controls_hit(s, m, cx + r * 0.9f, cy) == i &&
              zxsession_controls_hit(s, m, cx, cy - r * 0.9f) == i, what);
        snprintf(what, sizeof what, "%s: round part %d: its square's corner misses", mn, i);
        check(zxsession_controls_hit(s, m, c[i].x + 0.02f, c[i].y + 0.02f) != i &&
              zxsession_controls_hit(s, m, c[i].x + c[i].w - 0.02f, c[i].y + c[i].h - 0.02f) != i, what);
        snprintf(what, sizeof what, "%s: round part %d: just outside its edge misses", mn, i);
        check(zxsession_controls_hit(s, m, cx + r * 1.1f, cy) != i, what);
    }
    /* the rest of the strip is not a control; nor is the base or a caption */
    {
        int cs = find_kind(c, n, ZX_CTL_CASE, -1);
        check(zxsession_controls_hit(s, m, c[cs].x + 0.01f, c[cs].y + 0.01f) == -1,
              "the case's corner is no control");
        for (int i = 0; i < n; i++)
            if (c[i].kind == ZX_CTL_CAPTION || c[i].kind == ZX_CTL_SOCKET || c[i].kind == ZX_CTL_JOY_BASE)
                check(zxsession_controls_hit(s, m, c[i].x + c[i].w * 0.5f, c[i].y + c[i].h * 0.01f) !=
                      i, "a drawn part is not hit");
    }
    check(zxsession_controls_hit(s, m, -5, -5) == -1 && zxsession_controls_hit(s, m, w + 5, h + 5) == -1,
          "nothing outside");

    /* the interfaces' captions and sockets */
    for (int p = 0; p < ZX_PLAYERS; p++)
    {
        int type = p == 0 ? t0 : t1;
        int cap = find_kind(c, n, ZX_CTL_CAPTION, p), sock = find_kind(c, n, ZX_CTL_SOCKET, p);
        snprintf(what, sizeof what, "%s: joystick %d caption names its interface (%s)", mn, p + 1,
                 zx_joytype_name(type));
        check(cap >= 0 && strstr(c[cap].label, zx_joytype_name(type)) &&
              strstr(c[cap].label, p ? "Joystick 2" : "Joystick 1"), what);
        snprintf(what, sizeof what, "%s: joystick %d socket for %s is '%s'", mn, p + 1,
                 zx_joytype_name(type), sock >= 0 ? c[sock].label : "?");
        {
            const char *l = sock >= 0 ? c[sock].label : "";
            int ok = 0;
            switch (type)
            {
            case ZX_JOYTYPE_KEMPSTON: ok = strstr(l, "KEMPSTON") != NULL; break;
            case ZX_JOYTYPE_SINCLAIR1:
            case ZX_JOYTYPE_SINCLAIR2:
                ok = zx_machine_has_joystick_sockets(m)
                         ? (strstr(l, "SINCLAIR") && strstr(l, type == ZX_JOYTYPE_SINCLAIR1 ? "1" : "2"))
                         : (strstr(l, "INTERFACE 2") && strstr(l, type == ZX_JOYTYPE_SINCLAIR1 ? "1" : "2"));
                break;
            case ZX_JOYTYPE_CURSOR: ok = strstr(l, "CURSOR") != NULL; break;
            default: ok = strstr(l, "NOT CONNECTED") != NULL; break;
            }
            check(ok, what);
        }
    }
}

int main(void)
{
    char dir[512], data[600];
    zxsession_paths paths;
    zxsession *s;
    int n48;
    float w48, h48;

    test_tmpdir(dir, sizeof dir, "controls");
    snprintf(data, sizeof data, "%s/data", dir);
    memset(&paths, 0, sizeof paths);
    paths.config_dir = dir;
    paths.data_dir = data;
    paths.fujinet_lib = "";
    s = zxsession_new(&paths);
    check(s != NULL, "a session");
    if (!s)
        return 1;

    /* no session: the defaults, Kempston and Sinclair 1 */
    for (int m = 0; m < ZX_MACHINE_COUNT; m++)
    {
        int n, sock0, sock1;
        const zx_control *c = zxsession_controls_layout(NULL, m, &n, NULL, NULL);
        sock0 = find_kind(c, n, ZX_CTL_SOCKET, 0);
        sock1 = find_kind(c, n, ZX_CTL_SOCKET, 1);
        check(strstr(c[sock0].label, "KEMPSTON") != NULL, "no session: joystick 1 is a Kempston");
        check(strstr(c[sock1].label, "SINCLAIR") || strstr(c[sock1].label, "INTERFACE 2"),
              "no session: joystick 2 is a Sinclair");
        check(zxsession_controls_layout(NULL, m, NULL, NULL, NULL) == c, "every out pointer is optional");
    }

    /* every model with every pair of interfaces */
    for (int m = 0; m < ZX_MACHINE_COUNT; m++)
        for (int t0 = 0; t0 < ZX_JOYTYPE_COUNT; t0++)
            for (int t1 = 0; t1 < ZX_JOYTYPE_COUNT; t1++)
            {
                zxsession_set_joy_type(s, 0, t0);
                zxsession_set_joy_type(s, 1, t1);
                one(s, m, t0, t1);
            }
    check(zxsession_joy_type(s, 0) == ZX_JOYTYPE_COUNT - 1 && zxsession_joy_type(s, 1) == ZX_JOYTYPE_COUNT - 1,
          "the session holds the types");
    zxsession_set_joy_type(s, 0, 99);
    zxsession_set_joy_type(s, 2, ZX_JOYTYPE_KEMPSTON);
    check(zxsession_joy_type(s, 0) == ZX_JOYTYPE_COUNT - 1 && zxsession_joy_type(s, 2) == ZX_JOYTYPE_NONE,
          "a bad type or port changes nothing");

    /* the badges and the case colours */
    {
        static const char *const badge[ZX_MACHINE_COUNT] = {
            "ZX Spectrum", "ZX Spectrum", "ZX Spectrum +", "ZX Spectrum +  128K",
            "ZX Spectrum +2", "ZX Spectrum +2", "ZX Spectrum +3"};
        uint32_t body[ZX_MACHINE_COUNT], edge, text;
        for (int m = 0; m < ZX_MACHINE_COUNT; m++)
        {
            int n, b;
            const zx_control *c = zxsession_controls_layout(s, m, &n, NULL, NULL);
            b = find_kind(c, n, ZX_CTL_BADGE, -1);
            check(b >= 0 && !strcmp(c[b].label, badge[m]), "the model's badge");
            zx_case_colours(m, &body[m], &edge, &text);
            check(body[m] != text && body[m] != edge, "the case's body, edge and lettering differ");
            check(body[m] <= 0xFFFFFF && text <= 0xFFFFFF, "colours are 0xRRGGBB");
        }
        zx_case_colours(ZX_MACHINE_48K, NULL, NULL, NULL);
        check(body[ZX_MACHINE_PLUS2] != body[ZX_MACHINE_PLUS2A], "the +2 is grey and the +2A black");
        check(body[ZX_MACHINE_48K] != body[ZX_MACHINE_PLUS], "the 48K's black is not the Plus's");
    }

    /* a machine out of range is the 48K's layout */
    {
        int nbad;
        float wb, hb;
        const zx_control *c48 = zxsession_controls_layout(s, ZX_MACHINE_48K, &n48, &w48, &h48);
        (void)c48;
        zxsession_controls_layout(s, 99, &nbad, &wb, &hb);
        check(nbad == n48 && wb == w48 && hb == h48, "a bad model is the 48K's layout");
    }

    /* the stick: a dead middle, eight 45-degree sectors, each across its
     * whole width */
    check(zxsession_stick_from_vector(0.1f, 0.1f, 1.0f) == 0, "the middle is no direction");
    check(zxsession_stick_from_vector(0.24f, 0, 1) == 0 && zxsession_stick_from_vector(0.26f, 0, 1) != 0,
          "the dead zone is a quarter of the radius");
    check(zxsession_stick_from_vector(5, 0, 0) == 0 && zxsession_stick_from_vector(5, 0, -1) == 0,
          "no reach, no direction");
    {
#define U (1u << ZX_JOY_UP)
#define D (1u << ZX_JOY_DOWN)
#define L (1u << ZX_JOY_LEFT)
#define R (1u << ZX_JOY_RIGHT)
        static const unsigned want[8] = {R, R | U, U, L | U, L, L | D, D, R | D};
        static const char *const name[8] = {"right", "up-right", "up", "up-left", "left", "down-left",
                                            "down", "down-right"};
        for (int k = 0; k < 8; k++)
            for (int off = -20; off <= 20; off += 10)
            {
                double a = (k * 45 + off) * 3.14159265358979 / 180.0;
                /* +y is down: screen up is -dy */
                unsigned got = zxsession_stick_from_vector((float)(2 * cos(a)), (float)(-2 * sin(a)), 3.0f);
                char what[100];
                snprintf(what, sizeof what, "%s at %+d degrees off centre", name[k], off);
                check(got == want[k], what);
            }
        /* a sector's edge belongs to one side or the other, never none */
        check(zxsession_stick_from_vector(1, -0.4143f, 1) != 0, "a sector boundary is still a direction");
        check(zxsession_stick_from_vector(-1, 0, 1) == L && zxsession_stick_from_vector(0, 1, 1) == D &&
              zxsession_stick_from_vector(0, -1, 1) == U && zxsession_stick_from_vector(1, 0, 1) == R,
              "the four ways (screen y goes down)");
        /* opposing bits never come out together */
        {
            int bad = 0;
            for (int deg = 0; deg < 360; deg++)
            {
                double a = deg * 3.14159265358979 / 180.0;
                unsigned g = zxsession_stick_from_vector((float)cos(a), (float)sin(a), 1.0f);
                if (!g || ((g & U) && (g & D)) || ((g & L) && (g & R)) || (g & (1u << ZX_JOY_FIRE)))
                    bad++;
            }
            check(bad == 0, "every angle is one way or a diagonal, never opposed, never fire");
        }
    }
    check(ZX_STICK_BALL_R < ZX_STICK_DOME_R + 0.05f && ZX_STICK_TRAVEL > 0, "the ball's geometry");

    zxsession_free(s);
    printf("controls_test: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
