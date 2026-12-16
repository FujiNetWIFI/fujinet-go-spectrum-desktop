/*
 * host_test -- the host alone (core/zx/host.h): FUSE prepared once on its own
 * thread with the built-in ROMs; every model boots to its first screen; a
 * model change and a power cycle re-power the same engine; the FujiNet card in
 * the slot takes the Spectrum to its own ROM at power-on even with no FujiNet
 * to talk to.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "host.h"

static int failures;
static void shot(const char *tag);

static void sleep_ms(int ms)
{
    struct timespec t = {ms / 1000, (long)(ms % 1000) * 1000000L};
    nanosleep(&t, NULL);
}

/* Wait until the screen shows `want` (any of '|'-separated texts). */
static int wait_text(const char *want, int seconds, bool sn42)
{
    static char text[4096];
    for (int i = 0; i < seconds * 20; i++)
    {
        char alts[256], *save = NULL;
        zx_host_screen_text(text, sizeof text, sn42);
        snprintf(alts, sizeof alts, "%s", want);
        for (char *a = strtok_r(alts, "|", &save); a; a = strtok_r(NULL, "|", &save))
            if (strstr(text, a))
                return 1;
        sleep_ms(50);
    }
    fprintf(stderr, "never saw \"%s\"; the screen:\n%s\n", want, text);
    shot("failed");
    return 0;
}

/* $ZXS_SHOT_DIR: keep the picture of a failed wait as a PPM. */
static void shot(const char *tag)
{
    static uint32_t px[320 * 240];
    uint64_t serial = 0;
    int w, h;
    char path[512];
    const char *dir = getenv("ZXS_SHOT_DIR");
    FILE *f;
    if (!dir)
        return;
    zx_host_frame_size(&w, &h);
    zx_host_frame_copy(px, &serial);
    snprintf(path, sizeof path, "%s/%s.ppm", dir, tag);
    f = fopen(path, "wb");
    if (!f)
        return;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; i++)
    {
        unsigned char rgb[3] = {(unsigned char)(px[i] >> 16), (unsigned char)(px[i] >> 8),
                                (unsigned char)px[i]};
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

/* ---- calls from several threads at once ---- */

#include <pthread.h>
#include <stdatomic.h>

static atomic_int s_calls_done;

static int count_call(void *ctx)
{
    (void)ctx;
    atomic_fetch_add(&s_calls_done, 1);
    return 7;
}

static void *call_hammer(void *arg)
{
    int bad = 0;
    (void)arg;
    for (int i = 0; i < 300; i++)
        if (zx_host_call(count_call, NULL) != 7)
            bad++;
    return (void *)(intptr_t)bad;
}

static void check(int ok, const char *what)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        failures++;
}

static zx_host_opts_t opts_for(int machine, bool card)
{
    zx_host_opts_t o;
    memset(&o, 0, sizeof o);
    o.machine = machine;
    o.card = card;
    o.card_opts.settings = ZXCARD_SET_DEFAULT;
    /* nothing listens, unless $ZXS_TEST_FUJINET names a FujiNet */
    o.card_opts.endpoint = getenv("ZXS_TEST_FUJINET") ? getenv("ZXS_TEST_FUJINET") : "127.0.0.1:1";
    o.sound = true;
    o.volume_ay = 100;
    o.volume_beeper = 100;
    o.tape_traps = true;
    o.fastload = true;
    o.accelerate_loader = true;
    o.joy[0] = ZXH_JOY_KEMPSTON;
    o.joy[1] = ZXH_JOY_SINCLAIR1;
    return o;
}

int main(void)
{
    static const struct {
        int machine;
        const char *name, *want;
    } boots[] = {
        {ZXH_MACHINE_48K, "48K", "1982 Sinclair Research Ltd"},
        {ZXH_MACHINE_16K, "16K", "1982 Sinclair Research Ltd"},
        {ZXH_MACHINE_128K, "128K", "128 BASIC"},
        {ZXH_MACHINE_PLUS2, "+2", "128 BASIC"},
        {ZXH_MACHINE_PLUS2A, "+2A", "+3 BASIC|128 BASIC"},
        {ZXH_MACHINE_PLUS3, "+3", "+3 BASIC"},
        {ZXH_MACHINE_PLUS, "Spectrum+", "1982 Sinclair Research Ltd"},
    };
    char what[128];
    const char *only = getenv("ZXS_TEST_ONLY");      /* "card": that part alone */

    for (size_t i = 0; !only && i < sizeof boots / sizeof boots[0]; i++)
    {
        zx_host_opts_t o = opts_for(boots[i].machine, false);
        int rc = zx_host_start(&o);
        snprintf(what, sizeof what, "%s starts", boots[i].name);
        check(rc == 0, what);
        if (rc != 0)
        {
            fprintf(stderr, "%s\n", zx_host_last_error());
            return 1;
        }
        snprintf(what, sizeof what, "%s boots to \"%s\"", boots[i].name, boots[i].want);
        check(wait_text(boots[i].want, 20, false), what);
        zx_host_stop();
    }

    /* the frames came, at the machine's rate */
    if (!only)
        check(zx_host_frame_count() > 100, "frames were published");

    /* FUSE's sound came up and produced samples (on Windows a 64-bit-long
     * Blip Buffer setting once failed its setup: no sound at all) */
    if (!only)
    {
        zx_host_opts_t o = opts_for(ZXH_MACHINE_128K, false);
        static float buf[2 * 4096];
        int got = 0;
        zx_host_start(&o);
        zx_host_audio_reset();
        for (int i = 0; i < 40 && got < 4800; i++)
        {
            sleep_ms(50);
            got += zx_host_audio_copy(buf, 4096);
        }
        check(got >= 4800, "the sound produces samples");
        zx_host_stop();
    }

    /* a power cycle on the same model */
    if (!only)
    {
        zx_host_opts_t o = opts_for(ZXH_MACHINE_48K, false);
        zx_host_start(&o);
        check(wait_text("1982 Sinclair", 20, false), "48K again after the models");
        zx_host_reset(true);
        check(wait_text("1982 Sinclair", 20, false), "48K after a power cycle");
        zx_host_stop();
    }

    /* four threads calling onto the host thread at once: every call runs and
     * every caller gets its own result back (a shared completion counter once
     * left a caller waiting forever) */
    if (!only)
    {
        zx_host_opts_t o = opts_for(ZXH_MACHINE_48K, false);
        pthread_t t[4];
        intptr_t bad = 0;
        zx_host_start(&o);
        atomic_store(&s_calls_done, 0);
        for (int i = 0; i < 4; i++)
            pthread_create(&t[i], NULL, call_hammer, NULL);
        for (int i = 0; i < 4; i++)
        {
            void *r;
            pthread_join(t[i], &r);
            bad += (intptr_t)r;
        }
        check(bad == 0 && atomic_load(&s_calls_done) == 1200, "1200 calls from four threads");
        zx_host_stop();
    }

    /* the card in the slot: its ROM starts the Spectrum (CONFIG, or its
     * message about the FujiNet it can't reach) */
    {
        zx_host_opts_t o = opts_for(ZXH_MACHINE_48K, true);
        zx_host_start(&o);
        check(zx_host_card(), "the card is in the slot");
        check(wait_text("FujiNet|FUJINET|Contacting", 30, false), "the card's ROM runs at power-on");
        if (getenv("ZXS_TEST_FUJINET"))
        {
            check(wait_text("Host Slots|HOST SLOTS", 30, false), "CONFIG lists the FujiNet's hosts");
            shot("config");
        }
        zx_host_stop();
    }

    zx_host_shutdown();
    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
