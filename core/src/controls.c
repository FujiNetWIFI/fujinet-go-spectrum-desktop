/*
 * controls.c -- the Controllers window's layout, the same for every toolkit
 * (zxsession.h): a strip of the selected model's own case with its buttons,
 * the FujiNet card's button and FujiNet | SpectraNet switch, then the two
 * joysticks, each a Competition Pro (the user's photo) under the socket it is
 * plugged into.
 *
 * Units: 1.0 is the pitch of one Spectrum key.
 *
 *   +------------------------------------------------------------------+
 *   | ZX Spectrum +2      [RESET] [POWER]  [FujiNet | SpectraNet] (o) |  the case strip
 *   +------------------------------------------------------------------+
 *     JOYSTICK 1: KEMPSTON (card DE9)     JOYSTICK 2: SINCLAIR 1
 *     +--------------------------+        +--------------------------+
 *     | (o)    +-----------+     |        | (o)    +-----------+     |
 *     |        |    (O)    |     |        |        |    (O)    |     |
 *     | (o)    +-----------+     |        | (o)    +-----------+     |
 *     +--------------------------+        +--------------------------+
 *
 * The case strip's parts and colours follow DESIGN-spectrum.md (the photos
 * in fujinet-go-all/controllers-port/reference/spectrum/). Each joystick's
 * two red buttons both fire; the top plate is a drag from its centre (eight
 * ways), with the four arrows round the ball for a click.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "session_internal.h"

#define PI_F 3.14159265f
#define MAX_CONTROLS 64

static zx_control g_layout[MAX_CONTROLS];
static int g_n;
static float g_w, g_h;
static char g_labels[8][64];
static int g_nlabels;

static void add(int kind, const char *label, int port, int target, unsigned mask, float x,
                float y, float w, float h)
{
    zx_control *c;
    if (g_n >= MAX_CONTROLS)
        return;
    c = &g_layout[g_n++];
    c->kind = kind;
    c->label = label;
    c->port = port;
    c->target = target;
    c->act_mask = mask;
    c->x = x;
    c->y = y;
    c->w = w;
    c->h = h;
}

static const char *keep(const char *fmt, const char *a, const char *b)
{
    char *dst = g_labels[g_nlabels++ & 7];
    snprintf(dst, sizeof g_labels[0], fmt, a, b);
    return dst;
}

void zx_case_colours(int machine, uint32_t *body, uint32_t *edge, uint32_t *text)
{
    uint32_t b = 0x16161A, e = 0x2E2E34, t = 0xE8E8E8;
    switch (machine)
    {
    case ZX_MACHINE_PLUS2:                  /* the grey Amstrad +2 */
        b = 0x8E9196;
        e = 0x6E7176;
        t = 0x18181A;
        break;
    case ZX_MACHINE_16K:
    case ZX_MACHINE_48K:                    /* black, the silver plate's edge */
        b = 0x121214;
        e = 0x9A9CA0;
        break;
    default:
        break;
    }
    if (body) *body = b;
    if (edge) *edge = e;
    if (text) *text = t;
}

static const char *badge_for(int machine)
{
    switch (machine)
    {
    case ZX_MACHINE_16K:
    case ZX_MACHINE_48K: return "ZX Spectrum";
    case ZX_MACHINE_PLUS: return "ZX Spectrum+";
    case ZX_MACHINE_128K: return "ZX Spectrum 128";
    case ZX_MACHINE_PLUS2: return "ZX Spectrum +2";
    case ZX_MACHINE_PLUS2A: return "ZX Spectrum +2A";
    case ZX_MACHINE_PLUS3: return "ZX Spectrum +3";
    default: return "";
    }
}

static const char *socket_name(int machine, int port, int type)
{
    switch (type)
    {
    case ZX_JOYTYPE_KEMPSTON:
        return "KEMPSTON (FujiNet card)";
    case ZX_JOYTYPE_SINCLAIR1:
    case ZX_JOYTYPE_SINCLAIR2:
        if (zx_machine_has_joystick_sockets(machine))
            return type == ZX_JOYTYPE_SINCLAIR1 ? "JOYSTICK 1 (SINCLAIR)" : "JOYSTICK 2 (SINCLAIR)";
        return type == ZX_JOYTYPE_SINCLAIR1 ? "INTERFACE 2: 1" : "INTERFACE 2: 2";
    case ZX_JOYTYPE_CURSOR:
        return "CURSOR INTERFACE";
    default:
        (void)port;
        return "NOT CONNECTED";
    }
}

/* A Competition Pro, top down: the glossy base, the two red buttons on its
 * left, the raised square plate with the ball on its right. */
static void joystick(int machine, int port, int type, float x, float y)
{
    const char *cap = keep("Joystick %s - %s", port == 0 ? "1" : "2", zx_joytype_name(type));
    add(ZX_CTL_SOCKET, socket_name(machine, port, type), port, -1, 0, x, y, 7.6f, 0.6f);
    add(ZX_CTL_CAPTION, cap, port, -1, 0, x, y + 0.7f, 7.6f, 0.5f);
    const float by = y + 1.4f;
    add(ZX_CTL_JOY_BASE, "", port, -1, 0, x, by, 7.6f, 5.4f);
    add(ZX_CTL_JOY_FIRE, "", port, ZX_TARGET_JOY(port, ZX_JOY_FIRE), 1u << ZX_JOY_FIRE,
        x + 0.45f, by + 0.6f, 1.6f, 1.6f);
    add(ZX_CTL_JOY_FIRE, "", port, ZX_TARGET_JOY(port, ZX_JOY_FIRE), 1u << ZX_JOY_FIRE,
        x + 0.45f, by + 3.0f, 1.6f, 1.6f);
    /* the top plate (a drag from its middle picks the direction) */
    const float px = x + 2.75f, py = by + 0.45f, ps = 4.5f;
    add(ZX_CTL_STICK, "", port, -1, 0, px, py, ps, ps);
    add(ZX_CTL_JOY_DIR, "\xe2\x96\xb2", port, ZX_TARGET_JOY(port, ZX_JOY_UP), 1u << ZX_JOY_UP,
        px + ps / 2 - 0.45f, py + 0.15f, 0.9f, 0.8f);
    add(ZX_CTL_JOY_DIR, "\xe2\x96\xbc", port, ZX_TARGET_JOY(port, ZX_JOY_DOWN),
        1u << ZX_JOY_DOWN, px + ps / 2 - 0.45f, py + ps - 0.95f, 0.9f, 0.8f);
    add(ZX_CTL_JOY_DIR, "\xe2\x97\x80", port, ZX_TARGET_JOY(port, ZX_JOY_LEFT),
        1u << ZX_JOY_LEFT, px + 0.15f, py + ps / 2 - 0.45f, 0.8f, 0.9f);
    add(ZX_CTL_JOY_DIR, "\xe2\x96\xb6", port, ZX_TARGET_JOY(port, ZX_JOY_RIGHT),
        1u << ZX_JOY_RIGHT, px + ps - 0.95f, py + ps / 2 - 0.45f, 0.8f, 0.9f);
}

static void build(int machine, const int types[ZX_PLAYERS])
{
    const float W = 17.6f;
    g_n = 0;
    g_nlabels = 0;

    /* the case strip */
    add(ZX_CTL_CASE, "", -1, -1, 0, 0.0f, 0.0f, W, 3.0f);
    add(ZX_CTL_BADGE, badge_for(machine), -1, -1, 0, 0.5f, 0.35f, 6.0f, 0.9f);
    switch (machine)
    {
    case ZX_MACHINE_128K:
        add(ZX_CTL_GRILLE, "", -1, -1, 0, 12.6f, 0.3f, 4.6f, 2.4f);   /* the heatsink */
        break;
    case ZX_MACHINE_PLUS2:
    case ZX_MACHINE_PLUS2A:
        add(ZX_CTL_TAPE, "", -1, -1, 0, 12.0f, 0.3f, 5.2f, 2.4f);     /* the datacorder */
        break;
    case ZX_MACHINE_PLUS3:
        add(ZX_CTL_DRIVE, "", -1, -1, 0, 12.0f, 0.3f, 5.2f, 2.4f);    /* the 3" drive */
        break;
    default:
        add(ZX_CTL_RAINBOW, "", -1, -1, 0, 13.4f, 0.3f, 3.8f, 2.4f);
        break;
    }
    if (machine == ZX_MACHINE_PLUS2 || machine == ZX_MACHINE_128K)
        add(ZX_CTL_RAINBOW, "", -1, -1, 0, 8.6f, 0.35f, 2.6f, 0.9f);
    {
        float bx = 0.5f;
        if (zx_machine_has_reset(machine))
        {
            add(ZX_CTL_BUTTON, "RESET", -1, ZX_TARGET_SYSACT(ZX_SYSACT_RESET), 0, bx, 1.6f,
                1.6f, 0.9f);
            bx += 1.9f;
        }
        add(ZX_CTL_BUTTON, "POWER", -1, ZX_TARGET_SYSACT(ZX_SYSACT_POWER_CYCLE), 0, bx, 1.6f,
            1.6f, 0.9f);
        bx += 2.2f;
        add(ZX_CTL_MODE_SWITCH, "FujiNet|SpectraNet", -1, ZX_TARGET_SYSACT(ZX_SYSACT_CARD_MODE),
            0, bx, 1.6f, 4.2f, 0.9f);
        bx += 4.5f;
        add(ZX_CTL_CARD_BUTTON, "NMI", -1, ZX_TARGET_SYSACT(ZX_SYSACT_CARD_BUTTON), 0, bx,
            1.55f, 1.0f, 1.0f);
    }

    joystick(machine, 0, types[0], 0.6f, 3.5f);
    joystick(machine, 1, types[1], 9.4f, 3.5f);

    g_w = W;
    g_h = 10.8f;
}

const zx_control *zxsession_controls_layout(zxsession *s, int machine, int *n, float *width,
                                            float *height)
{
    int types[ZX_PLAYERS] = {ZX_JOYTYPE_KEMPSTON, ZX_JOYTYPE_SINCLAIR1};
    if (s)
    {
        types[0] = zxsession_joy_type(s, 0);
        types[1] = zxsession_joy_type(s, 1);
    }
    if (machine < 0 || machine >= ZX_MACHINE_COUNT)
        machine = ZX_MACHINE_48K;
    build(machine, types);
    if (n)
        *n = g_n;
    if (width)
        *width = g_w;
    if (height)
        *height = g_h;
    return g_layout;
}

int zxsession_controls_hit(zxsession *s, int machine, float x, float y)
{
    int n;
    const zx_control *layout = zxsession_controls_layout(s, machine, &n, NULL, NULL);
    /* topmost first: the arrows sit on their plate, the buttons on the case */
    for (int i = n - 1; i >= 0; i--)
    {
        const zx_control *c = &layout[i];
        switch (c->kind)
        {
        case ZX_CTL_CASE: case ZX_CTL_BADGE: case ZX_CTL_RAINBOW: case ZX_CTL_GRILLE:
        case ZX_CTL_TAPE: case ZX_CTL_DRIVE: case ZX_CTL_SOCKET: case ZX_CTL_CAPTION:
        case ZX_CTL_JOY_BASE:
            continue;
        case ZX_CTL_JOY_FIRE:
        case ZX_CTL_CARD_BUTTON:
        {
            const float r = c->w / 2, dx = x - (c->x + r), dy = y - (c->y + r);
            if (dx * dx + dy * dy <= r * r)
                return i;
            continue;
        }
        default:
            break;
        }
        if (x >= c->x && x < c->x + c->w && y >= c->y && y < c->y + c->h)
            return i;
    }
    return -1;
}

unsigned zxsession_stick_from_vector(float dx, float dy, float radius)
{
    static const unsigned sector[8] = {
        1u << ZX_JOY_RIGHT,
        (1u << ZX_JOY_RIGHT) | (1u << ZX_JOY_UP),
        1u << ZX_JOY_UP,
        (1u << ZX_JOY_LEFT) | (1u << ZX_JOY_UP),
        1u << ZX_JOY_LEFT,
        (1u << ZX_JOY_LEFT) | (1u << ZX_JOY_DOWN),
        1u << ZX_JOY_DOWN,
        (1u << ZX_JOY_RIGHT) | (1u << ZX_JOY_DOWN),
    };
    if (radius <= 0.0f || sqrtf(dx * dx + dy * dy) < radius * 0.25f)
        return 0;
    float deg = atan2f(-dy, dx) * 180.0f / PI_F;
    if (deg < 0)
        deg += 360.0f;
    return sector[(int)floorf((deg + 22.5f) / 45.0f) & 7];
}
