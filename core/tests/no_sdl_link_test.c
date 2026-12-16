/*
 * no_sdl_link_test -- the core links and runs on its own: no SDL, no session,
 * no frontend. Links zx_core alone (a session or SDL symbol would fail the
 * link), runs the staged wire codec's self test, runs the host for a few
 * frames with the card in the slot and no FujiNet to talk to (the link stays
 * down; the card's ROM still runs), and on Linux checks that no SDL library
 * is mapped into the process.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "host.h"
#include "fujibus.h"

static int failures;
static void check(int ok, const char *what)
{
    printf("%s: %s\n", ok ? "ok" : "FAIL", what);
    if (!ok)
        failures++;
}

static void sleep_ms(int ms)
{
    struct timespec ts = {ms / 1000, (long)(ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}

/* Linux: is a library whose path holds `needle` mapped into this process? */
static int mapped(const char *needle)
{
    char line[1024];
    int found = 0;
    FILE *f = fopen("/proc/self/maps", "r");
    if (!f)
        return -1;
    while (fgets(line, sizeof line, f))
        if (strstr(line, needle))
            found = 1;
    fclose(f);
    return found;
}

int main(void)
{
    zx_host_opts_t ho;
    char text[4096];
    int waited = 0, w = 0, h = 0, up = 0;
    char status[64];

    check(fujibus_selftest(), "the staged fujibus codec passes its self test");

    memset(&ho, 0, sizeof ho);
    ho.machine = ZXH_MACHINE_48K;
    ho.card = true;
    ho.card_opts.settings = ZXCARD_SET_DEFAULT;
    ho.card_opts.endpoint = "127.0.0.1:1";       /* nobody there: the link stays down */
    ho.sound = true;
    ho.volume_ay = 100;
    ho.volume_beeper = 100;
    ho.tape_traps = true;
    ho.joy[0] = ZXH_JOY_KEMPSTON;
    ho.joy[1] = ZXH_JOY_SINCLAIR1;
    check(zx_host_start(&ho) == 0, "the host starts the 48K with the card");
    while (waited < 30000 && zx_host_frame_count() < 30)
    {
        sleep_ms(10);
        waited += 10;
    }
    check(zx_host_frame_count() >= 30, "the machine runs frames");
    for (waited = 0; waited < 30000; waited += 50)
    {
        zx_host_screen_text(text, sizeof text, false);
        if (strstr(text, "FujiNet") || strstr(text, "FUJINET") || strstr(text, "Contacting"))
            break;
        sleep_ms(50);
    }
    check(strstr(text, "FujiNet") || strstr(text, "FUJINET") || strstr(text, "Contacting"),
          "the card's ROM runs at power-on");
    zx_host_frame_size(&w, &h);
    check(w == 320 && h == 240, "the full border is 320 x 240");
    check(zx_host_card(), "the card is in the slot");
    up = zxcard_link_up();
    check(!up, "its link is down");
    zxcard_status(status, sizeof status);
    check(!strcmp(status, "FujiNet, link down"), "and its status says so");
    check(zxcard_mode() == ZXCARD_MODE_NATIVE, "in its own mode");

    zx_host_stop();
    check(!zx_host_is_running(), "and stops");
    zx_host_shutdown();

    {
        int sdl = mapped("SDL"), glib = mapped("libglib");
        if (sdl >= 0)
        {
            check(sdl == 0, "no SDL library is mapped into the process");
            (void)glib;
        }
        else
            printf("ok: (no /proc/self/maps here: the SDL check is skipped)\n");
    }

    printf("%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
