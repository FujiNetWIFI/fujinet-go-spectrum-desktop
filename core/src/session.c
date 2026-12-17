/*
 * session.c -- the frontend contract (core/include/zxsession.h) over the
 * Spectrum host (core/zx/host.h): FUSE with its built-in ROMs and the FujiNet
 * card in the edge connector.
 *
 * The C modules beside it (settings, paths, media, roms, input, controls,
 * keyboard, audio, gamepads, bindings) share the session struct through
 * session_internal.h; this file owns the lifecycle, the power cycles, the
 * card's mode and settings, and FujiNet's address. Ported from the OSI
 * sibling's session.c.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "session_internal.h"
#include "bindings.h"
#include "zxdebug.h"
#include "host.h"

/* ---- names ---------------------------------------------------------------- */

const char *zx_machine_name(int machine)
{
    switch (machine)
    {
    case ZX_MACHINE_16K: return "ZX Spectrum 16K";
    case ZX_MACHINE_48K: return "ZX Spectrum 48K";
    case ZX_MACHINE_PLUS: return "ZX Spectrum+";
    case ZX_MACHINE_128K: return "ZX Spectrum 128";
    case ZX_MACHINE_PLUS2: return "ZX Spectrum +2";
    case ZX_MACHINE_PLUS2A: return "ZX Spectrum +2A";
    case ZX_MACHINE_PLUS3: return "ZX Spectrum +3";
    default: return "";
    }
}

const char *zx_machine_short_name(int machine)
{
    switch (machine)
    {
    case ZX_MACHINE_16K: return "16K";
    case ZX_MACHINE_48K: return "48K";
    case ZX_MACHINE_PLUS: return "Spectrum+";
    case ZX_MACHINE_128K: return "128K";
    case ZX_MACHINE_PLUS2: return "+2";
    case ZX_MACHINE_PLUS2A: return "+2A";
    case ZX_MACHINE_PLUS3: return "+3";
    default: return "";
    }
}

int zx_machine_has_reset(int machine)
{
    return machine >= ZX_MACHINE_PLUS && machine < ZX_MACHINE_COUNT;
}

int zx_machine_has_joystick_sockets(int machine)
{
    return machine == ZX_MACHINE_PLUS2 || machine == ZX_MACHINE_PLUS2A ||
           machine == ZX_MACHINE_PLUS3;
}

int zx_machine_is_128k(int machine)
{
    return machine >= ZX_MACHINE_128K && machine < ZX_MACHINE_COUNT;
}

int zx_machine_has_disk(int machine)
{
    return machine == ZX_MACHINE_PLUS3;
}

const char *zx_card_mode_name(int mode)
{
    switch (mode)
    {
    case ZX_CARD_FUJINET: return "FujiNet";
    case ZX_CARD_SPECTRANET: return "SpectraNet";
    case ZX_CARD_OFF: return "No card";
    default: return "";
    }
}

const char *zx_border_name(int border)
{
    switch (border)
    {
    case ZX_BORDER_FULL: return "Full (320 x 240)";
    case ZX_BORDER_SMALL: return "Small (288 x 216)";
    case ZX_BORDER_NONE: return "None (256 x 192)";
    default: return "";
    }
}

const char *zx_joytype_name(int type)
{
    switch (type)
    {
    case ZX_JOYTYPE_NONE: return "None";
    case ZX_JOYTYPE_KEMPSTON: return "Kempston";
    case ZX_JOYTYPE_SINCLAIR1: return "Sinclair 1";
    case ZX_JOYTYPE_SINCLAIR2: return "Sinclair 2";
    case ZX_JOYTYPE_CURSOR: return "Cursor";
    default: return "";
    }
}

static int clamp(int v, int lo, int hi, int def)
{
    return v < lo || v > hi ? def : v;
}

/* A PAL TV shows about 52 us of a 64 us line and the Spectrum's 320 x 240
 * window (FUSE's) is close to the part of the picture a TV of the day showed:
 * 4:3 for the full border, cropped borders keep the dots' shape. */
void zxsession_display_aspect(int border, int square_pixels, int *num, int *den)
{
    static const int w[ZX_BORDER_COUNT] = {320, 288, 256};
    static const int h[ZX_BORDER_COUNT] = {240, 216, 192};
    border = clamp(border, 0, ZX_BORDER_COUNT - 1, ZX_BORDER_FULL);
    if (square_pixels)
    {
        *num = w[border];
        *den = h[border];
        return;
    }
    /* a dot is (4/3 * 240) / 320 = 1.0 of a line: square on a 4:3 TV */
    *num = w[border];
    *den = h[border];
}

/* ---- errors and gamepad events ------------------------------------------- */

void session_set_error(struct zxsession *s, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s->last_error, sizeof s->last_error, fmt, ap);
    va_end(ap);
}

void session_gamepad_event(struct zxsession *s, const char *text)
{
    pthread_mutex_lock(&s->pad_event_mtx);
    snprintf(s->pad_event, sizeof s->pad_event, "%s", text);
    pthread_mutex_unlock(&s->pad_event_mtx);
}

int zxsession_gamepad_last_event(zxsession *s, char *dst, int dstsz)
{
    int n;
    if (!dst || dstsz <= 0)
        return 0;
    pthread_mutex_lock(&s->pad_event_mtx);
    n = snprintf(dst, (size_t)dstsz, "%s", s->pad_event);
    pthread_mutex_unlock(&s->pad_event_mtx);
    return n;
}

/* ---- lifecycle ------------------------------------------------------------- */

zxsession *zxsession_new(const zxsession_paths *paths)
{
    struct zxsession *s;

    paths_capture_launch_dir();
    s = calloc(1, sizeof *s);
    if (!s)
        return NULL;

    pthread_mutex_init(&s->settings_mtx, NULL);
    pthread_mutex_init(&s->sysact_mtx, NULL);
    pthread_mutex_init(&s->pad_event_mtx, NULL);
    pthread_mutex_init(&s->input_mtx, NULL);
    input_init(s);

    if (paths_init(s, paths ? paths->config_dir : NULL, paths ? paths->data_dir : NULL) != 0)
    {
        zxsession_free(s);
        return NULL;
    }
    settings_init(s);
    bindings_init(s);
    s->key_mode = clamp(zxsession_get_int(s, "key_mode", ZX_KEYMODE_NATURAL), 0,
                        ZX_KEYMODE_COUNT - 1, ZX_KEYMODE_NATURAL);
    s->joy_type[0] = clamp(zxsession_get_int(s, "joy1_type", ZX_JOYTYPE_KEMPSTON), 0,
                           ZX_JOYTYPE_COUNT - 1, ZX_JOYTYPE_KEMPSTON);
    s->joy_type[1] = clamp(zxsession_get_int(s, "joy2_type", ZX_JOYTYPE_SINCLAIR1), 0,
                           ZX_JOYTYPE_COUNT - 1, ZX_JOYTYPE_SINCLAIR1);
    if (paths && paths->fujinet_lib)
    {
        snprintf(s->fujinet_lib, sizeof s->fujinet_lib, "%s", paths->fujinet_lib);
        s->fujinet_disabled = !paths->fujinet_lib[0];
    }
    if (paths && paths->fujinet_runtime_src)
        snprintf(s->fujinet_runtime_src, sizeof s->fujinet_runtime_src, "%s",
                 paths->fujinet_runtime_src);
    return s;
}

void zxsession_free(zxsession *s)
{
    if (!s)
        return;
    zxsession_stop(s);
    zx_host_shutdown();
    zxsession_settings_flush(s);
    settings_free_all(s);
    zxdebug_destroy(s);
    pthread_mutex_destroy(&s->settings_mtx);
    pthread_mutex_destroy(&s->sysact_mtx);
    pthread_mutex_destroy(&s->pad_event_mtx);
    pthread_mutex_destroy(&s->input_mtx);
    free(s);
}

void zxsession_default_opts(zxsession *s, zxsession_start_opts *o)
{
    memset(o, 0, sizeof *o);
    o->machine = clamp(zxsession_get_int(s, "machine", ZX_MACHINE_48K), 0, ZX_MACHINE_COUNT - 1,
                       ZX_MACHINE_48K);
    o->card_mode = clamp(zxsession_get_int(s, "card_mode", ZX_CARD_FUJINET), 0,
                         ZX_CARD_MODE_COUNT - 1, ZX_CARD_FUJINET);
    o->border = clamp(zxsession_get_int(s, "border", ZX_BORDER_FULL), 0, ZX_BORDER_COUNT - 1,
                      ZX_BORDER_FULL);
    o->ay_stereo = clamp(zxsession_get_int(s, "ay_stereo", 2), 0, 2, 2);
    o->tape_traps = zxsession_get_int(s, "tape_traps", 1) != 0;
    o->fastload = zxsession_get_int(s, "fastload", 1) != 0;
    o->accelerate_loader = zxsession_get_int(s, "accelerate_loader", 1) != 0;
    o->issue2 = zxsession_get_int(s, "issue2", 0) != 0;
    o->enable_fujinet = zxsession_get_int(s, "enable_fujinet", 1);
    o->external_fujinet = zxsession_get_int(s, "fujinet_external", 0);
    o->boip_connect = zxsession_get_str(s, "fujinet_external_addr", NULL);
    o->enable_audio = zxsession_get_int(s, "enable_audio", 1);
    o->enable_gamepad = zxsession_get_int(s, "enable_gamepad", 1);
}

/* The card's settings in the store: as the card keeps them in its flash, less
 * the SpectraNet bit, which follows card_mode (the store's one switch). */
static uint8_t card_saved_settings(struct zxsession *s, int card_mode)
{
    uint8_t set = (uint8_t)(zxsession_get_int(s, "card_settings", ZXCARD_SET_DEFAULT) &
                            (ZXCARD_SET_RST8 | ZXCARD_SET_ZXPRINTER | ZXCARD_SET_KEMPSTON));
    if (card_mode == ZX_CARD_SPECTRANET)
        set |= ZXCARD_SET_SPECTRANET;
    return set;
}

/* The card saved its settings (its service thread): CONFIG's card page,
 * %card, a mode switch. The SpectraNet bit is card_mode's. */
void session_card_saved(uint8_t settings, void *ctx)
{
    struct zxsession *s = ctx;
    zxsession_set_int(s, "card_settings",
                      settings & (ZXCARD_SET_RST8 | ZXCARD_SET_ZXPRINTER | ZXCARD_SET_KEMPSTON));
}

static void host_opts(struct zxsession *s, zx_host_opts_t *ho)
{
    static char snflash[ZX_PATH_MAX];
    memset(ho, 0, sizeof *ho);
    ho->machine = s->opts.machine;
    ho->card = s->opts.card_mode != ZX_CARD_OFF;
    ho->card_opts.settings = card_saved_settings(s, s->opts.card_mode);
    ho->card_opts.forced_off = 0;
    /* A session whose FujiNet is disabled outright (fujinet_lib "", the
     * tests) dials nothing, so it never picks up someone else's FujiNet. */
    if (s->fujinet_disabled && !s->fujinet_external)
        s->boip_endpoint[0] = '\0';
    ho->card_opts.endpoint = s->boip_endpoint[0] ? s->boip_endpoint : "127.0.0.1:1";
    snprintf(snflash, sizeof snflash, "%s/spectranet-flash.bin", s->data_dir);
    ho->card_opts.snflash_path = snflash;
    ho->card_opts.sync = getenv("ZXS_CARD_SYNC") != NULL;
    ho->card_opts.save_settings = session_card_saved;
    ho->card_opts.slot_wants = session_slot_wants;
    ho->card_opts.slot_boot = session_slot_boot;
    ho->card_opts.ctx = s;
    ho->sound = true;
    ho->stereo = s->opts.ay_stereo;
    ho->volume_ay = 100;
    ho->volume_beeper = 100;
    ho->tape_traps = s->opts.tape_traps;
    ho->fastload = s->opts.fastload;
    ho->accelerate_loader = s->opts.accelerate_loader;
    ho->issue2 = s->opts.issue2;
    ho->joy[0] = s->joy_type[0];
    ho->joy[1] = s->joy_type[1];
    ho->border = s->opts.border;
}

static int host_up(struct zxsession *s)
{
    zx_host_opts_t ho;
    host_opts(s, &ho);
    if (zx_host_start(&ho) != 0)
    {
        session_set_error(s, "%s", zx_host_last_error());
        return -1;
    }
    s->run_machine = s->opts.machine;
    s->run_card_mode = s->opts.card_mode;
    input_after_power_cycle(s);
    return 0;
}

static int power_cycle(struct zxsession *s)
{
    int rc;
    zxdebug_before_power_cycle(s);
    rc = host_up(s);
    zx_host_lock();
    zxdebug_after_power_cycle(s);
    zx_host_unlock();
    return rc;
}

static void adopt_opts(struct zxsession *s, const zxsession_start_opts *opts)
{
    s->opts = *opts;
    s->opts.machine = clamp(opts->machine, 0, ZX_MACHINE_COUNT - 1, ZX_MACHINE_48K);
    s->opts.card_mode = clamp(opts->card_mode, 0, ZX_CARD_MODE_COUNT - 1, ZX_CARD_FUJINET);
    s->opts.border = clamp(opts->border, 0, ZX_BORDER_COUNT - 1, ZX_BORDER_FULL);
    snprintf(s->boip_addr, sizeof s->boip_addr, "%s", opts->boip_connect ? opts->boip_connect : "");
    s->opts.boip_connect = s->boip_addr;
}

int zxsession_start(zxsession *s, const zxsession_start_opts *opts)
{
    zxsession_start_opts local;

    if (s->running)
        return 0;
    s->last_error[0] = '\0';
    if (!opts)
    {
        zxsession_default_opts(s, &local);
        opts = &local;
    }
    adopt_opts(s, opts);
    input_clear(s);
    zxdebug_trace_fujinet(s);

    s->fujinet_external = 0;
    snprintf(s->boip_endpoint, sizeof s->boip_endpoint, "127.0.0.1:%d", ZXSESSION_BOIP_PORT);
    if (s->opts.external_fujinet)
    {
        char host[64];
        int port;
        if (zxsession_parse_hostport(s->opts.boip_connect, host, sizeof host, &port) != 0)
        {
            session_set_error(s,
                              "\"%s\" is not an address:port for the external FujiNet "
                              "(example: 127.0.0.1:%d)",
                              s->opts.boip_connect ? s->opts.boip_connect : "",
                              ZXSESSION_BOIP_PORT);
            return -1;
        }
        s->fujinet_external = 1;
        snprintf(s->boip_endpoint, sizeof s->boip_endpoint, "%s:%d", host, port);
    }

    /* FujiNet FIRST: it listens and the card dials in. Failing to start is
     * not fatal (the card redials once a second). An external FujiNet is
     * someone else's to start. */
    if (s->opts.enable_fujinet && !s->fujinet_disabled && !s->fujinet_external)
    {
        if (fujinet_start(s) == 0)
            fujinet_wait_for_boip(s, 3000);
    }
    else if (!s->opts.enable_fujinet && !s->fujinet_external)
        s->boip_endpoint[0] = '\0';

    if (host_up(s) != 0)
    {
        fujinet_stop(s);
        return -1;
    }
    s->running = 1;
    zx_host_lock();
    zxdebug_after_power_cycle(s);
    zx_host_unlock();

    if (s->opts.enable_gamepad && gamepad_start(s) != 0)
    {
        fprintf(stderr, "spectrum: gamepads unavailable (%s)\n", s->last_error);
        s->last_error[0] = '\0';
    }
    if (s->opts.enable_audio && audio_start(s) != 0)
    {
        fprintf(stderr, "spectrum: audio unavailable (%s); continuing silent\n", s->last_error);
        s->last_error[0] = '\0';
    }
    return 0;
}

void zxsession_stop(zxsession *s)
{
    if (!s->running)
        return;
    audio_stop(s);
    gamepad_stop(s);
    input_stop(s);
    zxdebug_before_power_cycle(s);
    zx_host_stop();
    fujinet_stop(s);
    s->fujinet_external = 0;
    s->running = 0;
}

int zxsession_is_running(const zxsession *s)
{
    return s->running;
}

const char *zxsession_last_error(const zxsession *s)
{
    return s->last_error;
}

int zxsession_restart(zxsession *s)
{
    zxsession_start_opts opts;

    zxsession_settings_flush(s);
    zxsession_default_opts(s, &opts);
    if (!s->running)
        return zxsession_start(s, &opts);

    /* FujiNet or the device toggles change what runs beside the machine: a
     * full restart. Anything else is a machine option: a power cycle. */
    if (!!opts.enable_fujinet != !!s->opts.enable_fujinet ||
        !!opts.external_fujinet != !!s->opts.external_fujinet ||
        strcmp(opts.boip_connect ? opts.boip_connect : "", s->boip_addr) ||
        !!opts.enable_audio != !!s->opts.enable_audio ||
        !!opts.enable_gamepad != !!s->opts.enable_gamepad)
    {
        zxsession_stop(s);
        return zxsession_start(s, &opts);
    }
    adopt_opts(s, &opts);
    return power_cycle(s);
}

void zxsession_reset(zxsession *s)
{
    if (s->running)
        zx_host_reset(false);
}

void zxsession_set_paused(zxsession *s, int paused)
{
    if (s->running)
        zx_host_set_paused(paused != 0);
}

int zxsession_is_paused(const zxsession *s)
{
    return s->running && zx_host_is_paused();
}

/* ---- the card ---------------------------------------------------------------- */

void zxsession_set_card_mode(zxsession *s, int mode)
{
    if (mode < 0 || mode >= ZX_CARD_MODE_COUNT)
        return;
    zxsession_set_int(s, "card_mode", mode);
    /* against what runs: the card leaves SpectraNet by itself (a long press
     * of its button), and its settings then say FujiNet */
    if (s->running && (mode != s->opts.card_mode || mode != zxsession_card_running_mode(s)))
    {
        /* the card keeps the choice in its settings, as CONFIG's card page
         * would leave it; SpectraNet starts at power-on */
        if (zx_host_card() && mode != ZX_CARD_OFF)
            zxcard_settings_change(mode == ZX_CARD_SPECTRANET ? ZXCARD_SET_SPECTRANET : 0,
                                   mode == ZX_CARD_SPECTRANET ? 0 : ZXCARD_SET_SPECTRANET);
        s->opts.card_mode = mode;
        power_cycle(s);
    }
}

int zxsession_machine(zxsession *s)
{
    if (s->running)
    {
        const int m = zx_host_machine();
        if (m >= 0)
            return m;
    }
    return clamp(zxsession_get_int(s, "machine", ZX_MACHINE_48K), 0, ZX_MACHINE_COUNT - 1,
                 ZX_MACHINE_48K);
}

int zxsession_card_mode(zxsession *s)
{
    return s->running ? s->opts.card_mode
                      : clamp(zxsession_get_int(s, "card_mode", ZX_CARD_FUJINET), 0,
                              ZX_CARD_MODE_COUNT - 1, ZX_CARD_FUJINET);
}

int zxsession_card_running_mode(zxsession *s)
{
    if (!s->running || !zx_host_card())
        return ZX_CARD_OFF;
    return zxcard_mode() == ZXCARD_MODE_SPECTRANET ? ZX_CARD_SPECTRANET : ZX_CARD_FUJINET;
}

int zxsession_card_paged(zxsession *s)
{
    return s->running && zxcard_paged();
}

unsigned zxsession_card_settings(zxsession *s)
{
    if (s->running && zx_host_card())
        return zxcard_settings() & (ZX_CARD_SET_RST8 | ZX_CARD_SET_ZXPRINTER | ZX_CARD_SET_KEMPSTON);
    return (unsigned)zxsession_get_int(s, "card_settings", ZXCARD_SET_DEFAULT) &
           (ZX_CARD_SET_RST8 | ZX_CARD_SET_ZXPRINTER | ZX_CARD_SET_KEMPSTON);
}

void zxsession_card_set_settings(zxsession *s, unsigned set, unsigned clear)
{
    const unsigned mask = ZX_CARD_SET_RST8 | ZX_CARD_SET_ZXPRINTER | ZX_CARD_SET_KEMPSTON;
    set &= mask;
    clear &= mask;
    if (s->running && zx_host_card())
        zxcard_settings_change((uint8_t)set, (uint8_t)clear);   /* saves through the card */
    else
    {
        unsigned now = zxsession_card_settings(s);
        zxsession_set_int(s, "card_settings", (int)((now | set) & ~clear));
    }
}

void zxsession_card_button(zxsession *s, int down)
{
    if (s->running)
        zx_host_card_button(down != 0);
}

/* ---- joysticks ------------------------------------------------------------- */

void zxsession_set_joy_type(zxsession *s, int port, int type)
{
    if (port < 0 || port >= ZX_PLAYERS || type < 0 || type >= ZX_JOYTYPE_COUNT)
        return;
    s->joy_type[port] = type;
    zxsession_set_int(s, port == 0 ? "joy1_type" : "joy2_type", type);
    if (s->running)
        zx_host_set_joy_type(port, type);
}

int zxsession_joy_type(zxsession *s, int port)
{
    return port >= 0 && port < ZX_PLAYERS ? s->joy_type[port] : ZX_JOYTYPE_NONE;
}

/* ---- video ------------------------------------------------------------------ */

int zxsession_copy_frame(zxsession *s, uint32_t *dst, uint64_t *serial_inout)
{
    if (!s->running)
        return 0;
    return zx_host_frame_copy(dst, serial_inout);
}

void zxsession_frame_size(zxsession *s, int *w, int *h)
{
    if (s->running)
        zx_host_frame_size(w, h);
    else
    {
        static const int fw[ZX_BORDER_COUNT] = {320, 288, 256};
        static const int fh[ZX_BORDER_COUNT] = {240, 216, 192};
        int b = clamp(zxsession_get_int(s, "border", ZX_BORDER_FULL), 0, ZX_BORDER_COUNT - 1,
                      ZX_BORDER_FULL);
        *w = fw[b];
        *h = fh[b];
    }
}

void zxsession_set_border(zxsession *s, int border)
{
    border = clamp(border, 0, ZX_BORDER_COUNT - 1, ZX_BORDER_FULL);
    zxsession_set_int(s, "border", border);
    s->opts.border = border;
    zx_host_set_border(border);
}

void zxsession_set_frame_callback(zxsession *s, zxsession_frame_cb cb, void *ctx)
{
    (void)s;
    zx_host_set_frame_callback(cb, ctx);
}

uint64_t zxsession_frame_count(zxsession *s)
{
    return s->running ? zx_host_frame_count() : 0;
}

int zxsession_refresh_rate_mhz(zxsession *s)
{
    double hz = s->running ? zx_host_frame_rate() : 0.0;
    if (hz <= 0.0)
        hz = zx_machine_is_128k(s->opts.machine) ? 3546900.0 / 70908.0 : 3500000.0 / 69888.0;
    return (int)(hz * 1000.0 + 0.5);
}

void zxsession_notify_vsync(zxsession *s, int64_t frame_time_ns)
{
    if (s->running)
        zx_host_notify_vsync(frame_time_ns);
}

int zxsession_screen_text(zxsession *s, char *dst, int dstsz, int sn42)
{
    if (!dst || dstsz <= 0)
        return 0;
    dst[0] = '\0';
    return s->running ? zx_host_screen_text(dst, dstsz, sn42 != 0) : 0;
}

/* ---- audio ------------------------------------------------------------------ */

int zxsession_render_audio(zxsession *s, float *out, int nframes)
{
    int got = 0;
    if (nframes <= 0)
        return 0;
    if (s->running)
        got = zx_host_audio_copy(out, nframes);
    if (got < nframes)
        memset(out + 2 * got, 0, sizeof(float) * 2 * (size_t)(nframes - got));
    const float gain = (float)zxsession_get_int(s, "volume", 100) / 100.0f;
    if (gain < 0.999f)
        for (int i = 0; i < 2 * got; i++)
            out[i] *= gain;
    return nframes;
}

void zxsession_set_volume(zxsession *s, int percent)
{
    if (percent < 0)
        percent = 0;
    if (percent > 100)
        percent = 100;
    zxsession_set_int(s, "volume", percent);
}

/* ---- FujiNet --------------------------------------------------------------- */

int zxsession_fujinet_running(const zxsession *s)
{
    return s->fujinet_running;
}

const char *zxsession_fujinet_webui_url(const zxsession *s)
{
    return s->fujinet_external ? "" : s->webui_url;
}

int zxsession_parse_hostport(const char *text, char *host, int hostsz, int *port)
{
    char buf[80], *colon, *end;
    const char *name = "127.0.0.1";
    long num = ZXSESSION_BOIP_PORT;
    size_t len, i;

    if (!text)
        text = "";
    while (*text == ' ' || *text == '\t')
        text++;
    len = strlen(text);
    while (len && (text[len - 1] == ' ' || text[len - 1] == '\t' || text[len - 1] == '\n' ||
                   text[len - 1] == '\r'))
        len--;
    if (len >= sizeof buf)
        return -1;
    memcpy(buf, text, len);
    buf[len] = '\0';

    if (len)
    {
        colon = strrchr(buf, ':');
        if (colon)
        {
            *colon = '\0';
            name = buf;
            if (!*name)
                return -1;
            text = colon + 1;
        }
        else
            text = buf;
        if (!*text)
            return -1;
        num = strtol(text, &end, 10);
        if (*end || num < 1 || num > 65535)
            return -1;
        if (colon)
        {
            int digits_only = 1, octet[4], used = 0, k;
            for (i = 0; name[i]; i++)
            {
                char ch = name[i];
                int alnum = (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') ||
                            (ch >= 'A' && ch <= 'Z');
                if (!alnum && ch != '-' && ch != '_' && ch != '.')
                    return -1;
                if (!(ch >= '0' && ch <= '9') && ch != '.')
                    digits_only = 0;
            }
            if (name[0] == '.' || name[i - 1] == '.' || strstr(name, ".."))
                return -1;
            if (digits_only)
            {
                if (sscanf(name, "%d.%d.%d.%d%n", &octet[0], &octet[1], &octet[2], &octet[3],
                           &used) != 4 ||
                    name[used])
                    return -1;
                for (k = 0; k < 4; k++)
                    if (octet[k] < 0 || octet[k] > 255)
                        return -1;
            }
        }
    }
    if ((int)strlen(name) >= hostsz)
        return -1;
    memcpy(host, name, strlen(name) + 1);
    *port = (int)num;
    return 0;
}

int zxsession_fujinet_external(const zxsession *s)
{
    return s->fujinet_external;
}

const char *zxsession_boip_endpoint(const zxsession *s)
{
    return s->boip_endpoint[0] ? s->boip_endpoint : "127.0.0.1:11530";
}

int zxsession_card_link_up(zxsession *s)
{
    if (!s->running || !zx_host_card())
        return -1;
    return zxcard_link_up() ? 1 : 0;
}

int zxsession_card_status(zxsession *s, char *dst, int dstsz)
{
    if (!dst || dstsz <= 0)
        return 0;
    dst[0] = '\0';
    if (!s->running)
        return snprintf(dst, (size_t)dstsz, "stopped");
    return zxcard_status(dst, dstsz);
}

/* ---- paths ----------------------------------------------------------------- */

const char *zxsession_config_path(const zxsession *s) { return s->config_dir; }
const char *zxsession_data_path(const zxsession *s) { return s->data_dir; }
const char *zxsession_sd_path(const zxsession *s) { return s->fujinet_sd; }

/* ---- debugger -------------------------------------------------------------- */

zxdebug *zxsession_debugger(zxsession *s)
{
    return zxdebug_get(s);
}
