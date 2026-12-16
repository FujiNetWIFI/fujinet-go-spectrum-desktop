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
    /* DESIGN-spectrum.md section 2: the draw values beside the photo samples */
    uint32_t b, e, t;
    switch (machine)
    {
    case ZX_MACHINE_16K:
    case ZX_MACHINE_48K:                    /* black, a faint lit top edge */
        b = 0x1A1B17; e = 0x33372F; t = 0xC0CCBC;
        break;
    case ZX_MACHINE_PLUS:
    case ZX_MACHINE_128K:
        b = 0x2A2A2C; e = 0x1A1A1B; t = 0xFFFCF6;
        break;
    case ZX_MACHINE_PLUS2:                  /* the grey Amstrad +2 */
        b = 0x6B6D72; e = 0x505358; t = 0xF0F0F0;
        break;
    default:                                /* the black +2A and +3 */
        b = 0x1C1C1E; e = 0x2C2D30; t = 0xC8C9C9;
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
    case ZX_MACHINE_PLUS: return "ZX Spectrum +";
    case ZX_MACHINE_128K: return "ZX Spectrum +  128K";
    case ZX_MACHINE_PLUS2:
    case ZX_MACHINE_PLUS2A: return "ZX Spectrum +2";    /* every black +2A reads +2 */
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

/* A Competition Pro, top down, as the user's photo shows it (DESIGN-spectrum.md
 * section 5, an 8 x 8 plan): the glossy base, the raised square plate at its
 * rear right with the dome and ball, the two red buttons staggered on its
 * left. The arrows on the plate are this window's, not the stick's. */
static void joystick(int machine, int port, int type, float x, float y)
{
    const char *cap = keep("Joystick %s - %s", port == 0 ? "1" : "2", zx_joytype_name(type));
    const float S = 7.6f / 8.0f;                /* plan units to layout units */
    add(ZX_CTL_SOCKET, socket_name(machine, port, type), port, -1, 0, x, y, 7.6f, 0.6f);
    add(ZX_CTL_CAPTION, cap, port, -1, 0, x, y + 0.7f, 7.6f, 0.5f);
    const float by = y + 1.4f;
    add(ZX_CTL_JOY_BASE, "", port, -1, 0, x, by, 8.0f * S, 7.6f * S);
    /* the rear-left button is fire 1, the forward one fire 2 (both FIRE: the
     * Spectrum's sticks have one fire line); both stand clear of the plate */
    add(ZX_CTL_JOY_FIRE, "", port, ZX_TARGET_JOY(port, ZX_JOY_FIRE), 1u << ZX_JOY_FIRE,
        x + (1.2f - 1.05f) * S, by + (2.5f - 1.05f) * S, 2.1f * S, 2.1f * S);
    add(ZX_CTL_JOY_FIRE, "", port, ZX_TARGET_JOY(port, ZX_JOY_FIRE), 1u << ZX_JOY_FIRE,
        x + (1.45f - 1.05f) * S, by + (5.3f - 1.05f) * S, 2.1f * S, 2.1f * S);
    /* the top plate (a drag from the dome picks the direction) */
    const float px = x + 2.6f * S, py = by + 0.9f * S, ps = 5.0f * S;
    add(ZX_CTL_STICK, "", port, -1, 0, px, py, ps, ps);
    add(ZX_CTL_JOY_DIR, "\xe2\x96\xb2", port, ZX_TARGET_JOY(port, ZX_JOY_UP), 1u << ZX_JOY_UP,
        px + ps / 2 - 0.4f, py + 0.1f, 0.8f, 0.7f);
    add(ZX_CTL_JOY_DIR, "\xe2\x96\xbc", port, ZX_TARGET_JOY(port, ZX_JOY_DOWN),
        1u << ZX_JOY_DOWN, px + ps / 2 - 0.4f, py + ps - 0.8f, 0.8f, 0.7f);
    add(ZX_CTL_JOY_DIR, "\xe2\x97\x80", port, ZX_TARGET_JOY(port, ZX_JOY_LEFT),
        1u << ZX_JOY_LEFT, px + 0.1f, py + ps / 2 - 0.4f, 0.7f, 0.8f);
    add(ZX_CTL_JOY_DIR, "\xe2\x96\xb6", port, ZX_TARGET_JOY(port, ZX_JOY_RIGHT),
        1u << ZX_JOY_RIGHT, px + ps - 0.8f, py + ps / 2 - 0.4f, 0.7f, 0.8f);
}

static void build(int machine, const int types[ZX_PLAYERS])
{
    const float W = 17.6f;
    g_n = 0;
    g_nlabels = 0;

    /* the case strip */
    add(ZX_CTL_CASE, "", -1, -1, 0, 0.0f, 0.0f, W, 3.0f);
    /* the 128's "ZX Spectrum +  128K" needs the room up to its rainbow */
    add(ZX_CTL_BADGE, badge_for(machine), -1, -1, 0, 0.5f, 0.35f,
        machine == ZX_MACHINE_128K ? 7.9f : 6.0f, 0.9f);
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
    g_h = 3.5f + 1.4f + 7.6f * (7.6f / 8.0f) + 0.6f;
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
