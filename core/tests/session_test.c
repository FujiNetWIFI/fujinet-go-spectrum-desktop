/*
 * session_test -- the frontend contract (core/include/zxsession.h) against a
 * private config and data tree, no FujiNet and no SDL devices: the defaults,
 * where the settings live (an explicit directory, $XDG_CONFIG_HOME, $HOME),
 * start / stop / restart, a model change at a power cycle (each machine's
 * first screen and frame rate), the border and frame size, pause, the card's
 * mode switch FujiNet -> SpectraNet -> No card -> FujiNet (and the card's
 * settings), the joystick interfaces, an external FujiNet's address, the
 * audio render, the system-action latch, settings that survive the session,
 * and the names.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "zxsession.h"
#include "test_tmpdir.h"

static int failures;
static zxsession *s;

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

/* The screen shows one of the '|'-separated texts within `seconds`. */
static int wait_text(const char *want, int seconds)
{
    static char text[8192];
    for (int i = 0; i < seconds * 20; i++)
    {
        char alts[256], *save = NULL;
        zxsession_screen_text(s, text, sizeof text, 0);
        snprintf(alts, sizeof alts, "%s", want);
        for (char *a = strtok_r(alts, "|", &save); a; a = strtok_r(NULL, "|", &save))
            if (strstr(text, a))
                return 1;
        sleep_ms(50);
    }
    printf("---- never saw \"%s\"; the screen:\n%s----\n", want, text);
    return 0;
}

static int wait_frames(uint64_t n, int seconds)
{
    uint64_t start = zxsession_frame_count(s);
    for (int i = 0; i < seconds * 100; i++)
    {
        if (zxsession_frame_count(s) >= start + n)
            return 1;
        sleep_ms(10);
    }
    return 0;
}

static int wait_size(int w, int h, int seconds)
{
    int gw = 0, gh = 0;
    for (int i = 0; i < seconds * 20; i++)
    {
        zxsession_frame_size(s, &gw, &gh);
        if (gw == w && gh == h)
            return 1;
        sleep_ms(50);
    }
    printf("      frame is %d x %d, wanted %d x %d\n", gw, gh, w, h);
    return 0;
}

static void start_opts(zxsession_start_opts *o)
{
    zxsession_default_opts(s, o);
    o->enable_fujinet = 0;
    o->enable_audio = 0;
    o->enable_gamepad = 0;
}

static int frames_seen;
static void on_frame(void *ctx)
{
    (void)ctx;
    frames_seen++;
}

static void names(void)
{
    static const char *const full[ZX_MACHINE_COUNT] = {
        "ZX Spectrum 16K", "ZX Spectrum 48K", "ZX Spectrum+", "ZX Spectrum 128", "ZX Spectrum +2",
        "ZX Spectrum +2A", "ZX Spectrum +3"};
    static const char *const shrt[ZX_MACHINE_COUNT] = {"16K", "48K", "Spectrum+", "128K", "+2", "+2A", "+3"};
    for (int m = 0; m < ZX_MACHINE_COUNT; m++)
    {
        check(!strcmp(zx_machine_name(m), full[m]), full[m]);
        check(!strcmp(zx_machine_short_name(m), shrt[m]), shrt[m]);
        check(zx_machine_has_reset(m) == (m >= ZX_MACHINE_PLUS), "a reset button from the Spectrum+ on");
        check(zx_machine_has_joystick_sockets(m) == (m == ZX_MACHINE_PLUS2 || m == ZX_MACHINE_PLUS2A ||
                                                     m == ZX_MACHINE_PLUS3), "SINCLAIR sockets on the +2 family");
        check(zx_machine_is_128k(m) == (m == ZX_MACHINE_128K || m >= ZX_MACHINE_PLUS2), "128K family");
        check(zx_machine_has_disk(m) == (m == ZX_MACHINE_PLUS3), "a disk drive on the +3 only");
    }
    check(zx_machine_name(-1)[0] == '\0' && zx_machine_name(ZX_MACHINE_COUNT)[0] == '\0', "no name out of range");
    check(!strcmp(zx_card_mode_name(ZX_CARD_FUJINET), "FujiNet") &&
          !strcmp(zx_card_mode_name(ZX_CARD_SPECTRANET), "SpectraNet") &&
          !strcmp(zx_card_mode_name(ZX_CARD_OFF), "No card") && zx_card_mode_name(9)[0] == '\0', "card mode names");
    check(!strcmp(zx_border_name(ZX_BORDER_FULL), "Full (320 x 240)") &&
          !strcmp(zx_border_name(ZX_BORDER_NONE), "None (256 x 192)") && zx_border_name(7)[0] == '\0', "border names");
    check(!strcmp(zx_joytype_name(ZX_JOYTYPE_KEMPSTON), "Kempston") &&
          !strcmp(zx_joytype_name(ZX_JOYTYPE_CURSOR), "Cursor") && zx_joytype_name(99)[0] == '\0', "joystick names");
    {
        int num, den;
        zxsession_display_aspect(ZX_BORDER_FULL, 0, &num, &den);
        check(num == 320 && den == 240, "the full border is 320:240 (4:3)");
        zxsession_display_aspect(ZX_BORDER_SMALL, 1, &num, &den);
        check(num == 288 && den == 216, "small is 288:216");
        zxsession_display_aspect(ZX_BORDER_NONE, 0, &num, &den);
        check(num == 256 && den == 192, "none is 256:192");
        zxsession_display_aspect(99, 0, &num, &den);
        check(num == 320 && den == 240, "a bad border is the full one");
    }
    check(ZXSESSION_BOIP_PORT == 11530 && ZXSESSION_WEBUI_PORT == 11531, "the ports are this app's own");
    {
        int n = zxsession_rom_item_count();
        check(n >= 6, "the built-in ROMs are listed");
        for (int i = 0; i < n; i++)
        {
            const zx_rom_item *r = zxsession_rom_item(i);
            check(r && r->name && r->name[0] && r->file && strstr(r->file, ".rom") && r->size >= 8192 &&
                  r->crc != 0 && r->machines && r->machines[0], "a ROM item has a name, file, size, CRC and models");
        }
        check(zxsession_rom_item(-1) == NULL && zxsession_rom_item(n) == NULL, "no ROM item out of range");
    }
}

static void defaults_and_paths(void)
{
    char base[512], cfg[600], dat[600], expect[700];
    zxsession_start_opts o;
    zxsession_paths p;

    /* an explicit directory */
    test_tmpdir(base, sizeof base, "session");
    snprintf(cfg, sizeof cfg, "%s/config", base);
    snprintf(dat, sizeof dat, "%s/data", base);
    memset(&p, 0, sizeof p);
    p.config_dir = cfg;
    p.data_dir = dat;
    p.fujinet_lib = "";
    s = zxsession_new(&p);
    check(s != NULL, "a session");
    check(!strcmp(zxsession_config_path(s), cfg) && !strcmp(zxsession_data_path(s), dat), "the given directories");
    snprintf(expect, sizeof expect, "%s/fujinet/SD", dat);
    check(!strcmp(zxsession_sd_path(s), expect), "FujiNet's SD folder is under the data directory");
    check(!zxsession_is_running(s) && !zxsession_fujinet_running(s) && !zxsession_fujinet_external(s),
          "nothing runs yet");

    zxsession_default_opts(s, &o);
    check(o.machine == ZX_MACHINE_48K && o.card_mode == ZX_CARD_FUJINET && o.border == ZX_BORDER_FULL &&
          o.ay_stereo == 2 && o.tape_traps && o.fastload && o.accelerate_loader && !o.issue2 &&
          o.enable_fujinet && !o.external_fujinet && o.enable_audio && o.enable_gamepad,
          "the defaults: a 48K, the card in FujiNet mode, the full border, AY ABC, tape traps, FujiNet and devices on");
    check(o.boip_connect == NULL, "and no external address");
    check(zxsession_key_mode(s) == ZX_KEYMODE_NATURAL && zxsession_joy_type(s, 0) == ZX_JOYTYPE_KEMPSTON &&
          zxsession_joy_type(s, 1) == ZX_JOYTYPE_SINCLAIR1, "NATURAL keys, a Kempston and a Sinclair 1");
    check(zxsession_machine(s) == ZX_MACHINE_48K && zxsession_card_mode(s) == ZX_CARD_FUJINET,
          "machine and card mode, stopped, are the settings'");
    check(zxsession_card_link_up(s) == -1 && zxsession_frame_count(s) == 0 && !zxsession_is_paused(s) &&
          zxsession_card_running_mode(s) == ZX_CARD_OFF && !zxsession_card_paged(s),
          "a stopped session has no link, no frames, no card running");
    {
        char st[64];
        zxsession_card_status(s, st, sizeof st);
        check(!strcmp(st, "stopped"), "its card status is 'stopped'");
        check(zxsession_card_status(s, st, 0) == 0 && zxsession_card_status(s, NULL, 10) == 0, "no room, no status");
        check(!strcmp(zxsession_boip_endpoint(s), "127.0.0.1:11530"), "the default BoIP endpoint");
        check(!strcmp(zxsession_fujinet_webui_url(s), "http://127.0.0.1:11531/"), "and web UI");
    }
    {
        int w, h;
        zxsession_frame_size(s, &w, &h);
        check(w == 320 && h == 240, "the frame size stopped is the border setting's");
        zxsession_set_int(s, "border", ZX_BORDER_NONE);
        zxsession_frame_size(s, &w, &h);
        check(w == 256 && h == 192, "none: 256 x 192");
        zxsession_set_int(s, "border", ZX_BORDER_SMALL);
        zxsession_frame_size(s, &w, &h);
        check(w == 288 && h == 216, "small: 288 x 216");
        zxsession_set_int(s, "border", 77);
        zxsession_frame_size(s, &w, &h);
        check(w == 320 && h == 240, "a bad border setting is the full one");
        zxsession_default_opts(s, &o);
        check(o.border == ZX_BORDER_FULL, "also in the options");
        zxsession_set_int(s, "border", ZX_BORDER_FULL);
    }
    check(zxsession_refresh_rate_mhz(s) == 50080, "a 48K's frame rate before it runs: 50.08 Hz");
    {
        uint32_t px[320 * 240];
        uint64_t serial = 0;
        float out[2 * 64];
        check(zxsession_copy_frame(s, px, &serial) == 0, "no frame to copy");
        for (int i = 0; i < 128; i++)
            out[i] = 9.0f;
        check(zxsession_render_audio(s, out, 64) == 64, "audio renders its frames");
        {
            int zero = 1;
            for (int i = 0; i < 128; i++)
                zero &= out[i] == 0.0f;
            check(zero, "as silence while stopped");
        }
        check(zxsession_render_audio(s, out, 0) == 0, "no frames asked, none made");
    }

    /* settings */
    zxsession_set_int(s, "machine", ZX_MACHINE_PLUS3);
    zxsession_set_str(s, "fujinet_external_addr", "10.0.0.5:9999");
    zxsession_set_str(s, "note", "hello world");
    check(zxsession_get_int(s, "machine", -1) == ZX_MACHINE_PLUS3 &&
          !strcmp(zxsession_get_str(s, "note", ""), "hello world"), "a setting reads back");
    check(zxsession_get_int(s, "nothing", 41) == 41 && !strcmp(zxsession_get_str(s, "nothing", "dflt"), "dflt"),
          "a missing one is its default");
    zxsession_set_str(s, "empty", "");
    check(zxsession_get_int(s, "empty", 7) == 7, "an empty value is the default for an int");
    zxsession_set_volume(s, 150);
    check(zxsession_get_int(s, "volume", -1) == 100, "volume is cut at 100");
    zxsession_set_volume(s, -5);
    check(zxsession_get_int(s, "volume", -1) == 0, "and at 0");
    zxsession_set_volume(s, 40);
    zxsession_set_key_mode(s, ZX_KEYMODE_POSITIONAL);
    zxsession_set_joy_type(s, 0, ZX_JOYTYPE_CURSOR);
    zxsession_set_joy_type(s, 1, ZX_JOYTYPE_SINCLAIR2);
    zxsession_card_set_settings(s, 0, ZX_CARD_SET_ZXPRINTER);          /* the card is not running */
    zxsession_card_set_settings(s, ZX_CARD_SET_RST8, ZX_CARD_SET_KEMPSTON);
    check((zxsession_card_settings(s) & (ZX_CARD_SET_RST8 | ZX_CARD_SET_ZXPRINTER | ZX_CARD_SET_KEMPSTON)) ==
          ZX_CARD_SET_RST8, "the card's settings, stopped, live in the store (RST 8 only)");
    zxsession_settings_flush(s);
    zxsession_free(s);

    /* ... and come back in a new session */
    s = zxsession_new(&p);
    check(zxsession_get_int(s, "machine", -1) == ZX_MACHINE_PLUS3 && zxsession_machine(s) == ZX_MACHINE_PLUS3,
          "the machine survives the session");
    check(!strcmp(zxsession_get_str(s, "note", ""), "hello world") &&
          !strcmp(zxsession_get_str(s, "fujinet_external_addr", ""), "10.0.0.5:9999"), "strings too");
    check(zxsession_key_mode(s) == ZX_KEYMODE_POSITIONAL && zxsession_joy_type(s, 0) == ZX_JOYTYPE_CURSOR &&
          zxsession_joy_type(s, 1) == ZX_JOYTYPE_SINCLAIR2, "key mode and the joystick interfaces");
    check(zxsession_get_int(s, "volume", -1) == 40, "the volume");
    check(zxsession_card_settings(s) == ZX_CARD_SET_RST8, "the card's settings");
    zxsession_default_opts(s, &o);
    check(o.machine == ZX_MACHINE_PLUS3 && !strcmp(o.boip_connect, "10.0.0.5:9999"), "and the options");
    zxsession_free(s);

    /* the settings are one INI file in the config directory */
    {
        char file[700], line[256];
        FILE *f;
        int machine = 0;
        snprintf(file, sizeof file, "%s/settings.ini", cfg);
        f = fopen(file, "r");
        check(f != NULL, "settings.ini is in the config directory");
        while (f && fgets(line, sizeof line, f))
            if (!strcmp(line, "machine=6\n"))
                machine = 1;
        if (f)
            fclose(f);
        check(machine, "as key=value lines");
    }

    /* a bad value in the file is clamped when read */
    {
        char file[700];
        FILE *f;
        snprintf(file, sizeof file, "%s/settings.ini", cfg);
        f = fopen(file, "w");
        fputs("# comment\nmachine=99\ncard_mode=-4\nkey_mode=12\njoy1_type=9\n  \nborder=x\n=novalue\nnoequals\n", f);
        fclose(f);
        s = zxsession_new(&p);
        zxsession_default_opts(s, &o);
        check(o.machine == ZX_MACHINE_48K && o.card_mode == ZX_CARD_FUJINET && o.border == ZX_BORDER_FULL,
              "out-of-range machine, card mode and border read as the defaults");
        check(zxsession_key_mode(s) == ZX_KEYMODE_NATURAL && zxsession_joy_type(s, 0) == ZX_JOYTYPE_KEMPSTON,
              "and so do the key mode and the interface");
        zxsession_free(s);
    }

#ifdef _WIN32
    /* %APPDATA% (settings) and %LOCALAPPDATA% (data) */
    {
        char ad[600], lad[600];
        snprintf(ad, sizeof ad, "%s\\appdata", base);
        snprintf(lad, sizeof lad, "%s\\localappdata", base);
        _putenv_s("APPDATA", ad);
        _putenv_s("LOCALAPPDATA", lad);
        memset(&p, 0, sizeof p);
        p.fujinet_lib = "";
        s = zxsession_new(&p);
        snprintf(expect, sizeof expect, "%s\\fujinet-go-spectrum", ad);
        check(s && !strcmp(zxsession_config_path(s), expect), "%APPDATA%\\fujinet-go-spectrum");
        snprintf(expect, sizeof expect, "%s\\fujinet-go-spectrum", lad);
        check(s && !strcmp(zxsession_data_path(s), expect), "%LOCALAPPDATA%\\fujinet-go-spectrum");
        zxsession_free(s);
    }
#else
    /* $XDG_CONFIG_HOME and $XDG_DATA_HOME, then $HOME */
    {
        char xc[600], xd[600], home[600];
        snprintf(xc, sizeof xc, "%s/xdgc", base);
        snprintf(xd, sizeof xd, "%s/xdgd", base);
        snprintf(home, sizeof home, "%s/home", base);
        setenv("XDG_CONFIG_HOME", xc, 1);
        setenv("XDG_DATA_HOME", xd, 1);
        setenv("HOME", home, 1);
        memset(&p, 0, sizeof p);
        p.fujinet_lib = "";
        s = zxsession_new(&p);
        snprintf(expect, sizeof expect, "%s/fujinet-go-spectrum", xc);
        check(s && !strcmp(zxsession_config_path(s), expect), "$XDG_CONFIG_HOME/fujinet-go-spectrum");
        snprintf(expect, sizeof expect, "%s/fujinet-go-spectrum", xd);
        check(s && !strcmp(zxsession_data_path(s), expect), "$XDG_DATA_HOME/fujinet-go-spectrum");
        zxsession_set_int(s, "volume", 12);
        zxsession_free(s);
        snprintf(expect, sizeof expect, "%s/xdgc/fujinet-go-spectrum/settings.ini", base);
        check(fopen(expect, "r") != NULL, "settings.ini is written there");
        unsetenv("XDG_CONFIG_HOME");
        unsetenv("XDG_DATA_HOME");
        s = zxsession_new(&p);
        snprintf(expect, sizeof expect, "%s/.config/fujinet-go-spectrum", home);
        check(s && !strcmp(zxsession_config_path(s), expect), "$HOME/.config/fujinet-go-spectrum without XDG");
        snprintf(expect, sizeof expect, "%s/.local/share/fujinet-go-spectrum", home);
        check(s && !strcmp(zxsession_data_path(s), expect), "$HOME/.local/share/fujinet-go-spectrum");
        zxsession_free(s);
    }
#endif
    s = NULL;
}

static void sysactions(void)
{
    int out = -1;
    check(zxsession_sysaction_take(s, &out) == 0, "no action posted");
    zxsession_sysaction_post(s, ZX_SYSACT_RESET);
    zxsession_sysaction_post(s, ZX_SYSACT_DEBUG_STOP);
    zxsession_sysaction_post(s, ZX_SYSACT_RESET);
    zxsession_sysaction_post(s, 99);
    zxsession_sysaction_post(s, -1);
    check(zxsession_sysaction_take(s, &out) == 1 && out == ZX_SYSACT_DEBUG_STOP, "the lowest posted action first");
    check(zxsession_sysaction_take(s, &out) == 1 && out == ZX_SYSACT_RESET, "then Reset, once for two posts");
    check(zxsession_sysaction_take(s, &out) == 0, "and nothing more (a bad action was not posted)");
    zxsession_sysaction_post(s, ZX_SYSACT_TAPE_PLAY);
    check(zxsession_sysaction_take(s, NULL) == 1 && zxsession_sysaction_take(s, NULL) == 0, "the out pointer is optional");
}

int main(void)
{
    char dir[512], data[600];
    zxsession_start_opts o;
    zxsession_paths p;
    uint64_t serial = 0;
    static uint32_t px[ZXSESSION_FB_MAX_WIDTH * ZXSESSION_FB_MAX_HEIGHT];

    names();
    defaults_and_paths();

    test_tmpdir(dir, sizeof dir, "lifecycle");
    snprintf(data, sizeof data, "%s/data", dir);
    memset(&p, 0, sizeof p);
    p.config_dir = dir;
    p.data_dir = data;
    p.fujinet_lib = "";
    s = zxsession_new(&p);
    check(s != NULL, "a session");
    if (!s)
        return 1;

    /* Restart() reads the settings: no card, no FujiNet, no devices */
    zxsession_set_int(s, "card_mode", ZX_CARD_OFF);
    zxsession_set_int(s, "enable_fujinet", 0);
    zxsession_set_int(s, "enable_audio", 0);
    zxsession_set_int(s, "enable_gamepad", 0);

    /* a plain 48K: start, frames, the picture, pause, stop, start again */
    start_opts(&o);
    o.card_mode = ZX_CARD_OFF;
    check(zxsession_start(s, &o) == 0 && zxsession_is_running(s), "a 48K starts with no card");
    check(zxsession_start(s, &o) == 0, "starting what runs is a no-op");
    check(wait_text("1982 Sinclair Research Ltd", 30), "it boots to the copyright line");
    check(zxsession_machine(s) == ZX_MACHINE_48K && zxsession_card_mode(s) == ZX_CARD_OFF &&
          zxsession_card_running_mode(s) == ZX_CARD_OFF, "a 48K, no card");
    check(zxsession_card_link_up(s) == -1, "no card, no link");
    {
        char st[64];
        zxsession_card_status(s, st, sizeof st);
        check(!strcmp(st, "no card"), "its status is 'no card'");
    }
    check(!zxsession_fujinet_running(s) && !zxsession_fujinet_external(s), "no FujiNet");
    check(!strcmp(zxsession_fujinet_webui_url(s), "http://127.0.0.1:11531/"), "the web UI address");
    check(zxsession_refresh_rate_mhz(s) == 50080, "50.08 Hz");
    {
        int w, h;
        zxsession_frame_size(s, &w, &h);
        check(w == 320 && h == 240, "a 320 x 240 frame");
        check(zxsession_copy_frame(s, px, &serial) == 1 && serial != 0, "a frame copies, with a serial");
        check(zxsession_copy_frame(s, px, &serial) == 0, "the same serial is not a new frame");
        {
            /* the picture is the copyright screen: more than one colour */
            int colours = 0;
            uint64_t sv = 0;
            for (int t = 0; t < 500 && !colours; t++)
            {
                if (zxsession_copy_frame(s, px, &sv))
                    for (int i = 1; i < w * h; i++)
                        if (px[i] != px[0])
                        {
                            colours = 1;
                            break;
                        }
                sleep_ms(10);
            }
            check(colours, "the picture is not one colour");
        }
    }
    /* a frame identical to the last is not a new one (BASIC at rest does not
     * move); a key that changes the screen is, and the callback runs for it */
    frames_seen = 0;
    zxsession_set_frame_callback(s, on_frame, NULL);
    zxsession_paste(s, "a");
    for (int t = 0; t < 500 && frames_seen == 0; t++)
        sleep_ms(10);
    {
        int seen;
        zxsession_set_frame_callback(s, NULL, NULL);
        seen = frames_seen;
        zxsession_paste(s, "\n");
        sleep_ms(300);
        check(seen >= 1 && frames_seen == seen, "the frame callback runs for a changed frame and stops when cleared");
    }
    zxsession_paste_cancel(s);

    {
        uint64_t before = zxsession_frame_count(s), later;
        zxsession_set_paused(s, 1);
        sleep_ms(300);
        before = zxsession_frame_count(s);
        sleep_ms(500);
        later = zxsession_frame_count(s);
        check(zxsession_is_paused(s) && later <= before + 1, "paused: no frames");
        zxsession_set_paused(s, 0);
        check(!zxsession_is_paused(s) && wait_frames(10, 10), "and they come back");
    }
    {
        float out[2 * 512];
        int nonzero = 0, bad = 0;
        sleep_ms(300);
        for (int round = 0; round < 8; round++)
        {
            zxsession_render_audio(s, out, 512);
            for (int i = 0; i < 1024; i++)
            {
                if (out[i] != out[i] || fabsf(out[i]) > 1.5f)
                    bad = 1;
                nonzero |= out[i] != 0.0f;
            }
            sleep_ms(30);
        }
        check(!bad, "rendered audio is finite and in range");
        zxsession_set_volume(s, 0);
        zxsession_render_audio(s, out, 512);
        zxsession_render_audio(s, out, 512);
        {
            int zero = 1;
            for (int i = 0; i < 1024; i++)
                zero &= out[i] == 0.0f;
            check(zero, "volume 0 is silence");
        }
        zxsession_set_volume(s, 100);
        (void)nonzero;
    }

    /* the border, live */
    zxsession_set_border(s, ZX_BORDER_NONE);
    check(wait_size(256, 192, 10), "border none: 256 x 192");
    check(zxsession_get_int(s, "border", -1) == ZX_BORDER_NONE, "kept as a setting");
    zxsession_set_border(s, ZX_BORDER_SMALL);
    check(wait_size(288, 216, 10), "border small: 288 x 216");
    zxsession_set_border(s, ZX_BORDER_FULL);
    check(wait_size(320, 240, 10), "border full: 320 x 240");
    zxsession_set_border(s, 99);
    check(wait_size(320, 240, 10) && zxsession_get_int(s, "border", -1) == ZX_BORDER_FULL, "a bad border is full");

    /* the reset button: the machine restarts, the session keeps running */
    zxsession_paste(s, "a");
    sleep_ms(500);
    zxsession_reset(s);
    check(wait_text("1982 Sinclair Research Ltd", 20) && zxsession_is_running(s), "Reset brings the copyright line back");

    zxsession_stop(s);
    check(!zxsession_is_running(s) && zxsession_frame_count(s) == 0 && zxsession_card_link_up(s) == -1,
          "stop stops");
    zxsession_stop(s);
    zxsession_reset(s);
    zxsession_set_paused(s, 1);
    check(!zxsession_is_paused(s), "a stopped session is not paused");
    check(zxsession_restart(s) == 0 && zxsession_is_running(s), "restart on a stopped session starts it");
    check(wait_text("1982 Sinclair Research Ltd", 30), "and it boots");

    /* a model change at a power cycle: each machine, its first screen and rate */
    {
        static const struct { int machine; const char *want; int mhz; } models[] = {
            {ZX_MACHINE_16K, "1982 Sinclair Research Ltd", 50080},
            {ZX_MACHINE_PLUS, "1982 Sinclair Research Ltd", 50080},
            {ZX_MACHINE_128K, "128 BASIC", 50021},
            {ZX_MACHINE_PLUS2, "128 BASIC", 50021},
            {ZX_MACHINE_PLUS2A, "+3 BASIC|128 BASIC", 50021},
            {ZX_MACHINE_PLUS3, "+3 BASIC", 50021},
            {ZX_MACHINE_48K, "1982 Sinclair Research Ltd", 50080},
        };
        for (size_t i = 0; i < sizeof models / sizeof models[0]; i++)
        {
            char w[100];
            zxsession_set_int(s, "machine", models[i].machine);
            check(zxsession_restart(s) == 0, "restart with another model");
            snprintf(w, sizeof w, "%s: the machine is running", zx_machine_name(models[i].machine));
            check(zxsession_machine(s) == models[i].machine, w);
            snprintf(w, sizeof w, "%s: boots to \"%s\"", zx_machine_name(models[i].machine), models[i].want);
            check(wait_text(models[i].want, 30), w);
            snprintf(w, sizeof w, "%s: %d mHz", zx_machine_name(models[i].machine), models[i].mhz);
            check(zxsession_refresh_rate_mhz(s) == models[i].mhz, w);
            check(zxsession_is_running(s), "still running");
        }
    }
    zxsession_stop(s);

    /* the card: its ROM runs, the mode switch round trip, the card's settings */
    {
        char st[64];
        int rounds[] = {ZX_CARD_SPECTRANET, ZX_CARD_OFF, ZX_CARD_FUJINET};
        start_opts(&o);
        o.card_mode = ZX_CARD_FUJINET;
        check(zxsession_start(s, &o) == 0, "a 48K starts with the card");
        check(zxsession_card_mode(s) == ZX_CARD_FUJINET && zxsession_card_running_mode(s) == ZX_CARD_FUJINET,
              "the card runs in FujiNet mode");
        check(wait_text("FujiNet|FUJINET|Contacting", 30), "the card's ROM runs at power-on (no FujiNet to reach)");
        check(zxsession_card_link_up(s) == 0, "its link is down");
        zxsession_card_status(s, st, sizeof st);
        check(!strcmp(st, "FujiNet, link down"), "status: FujiNet, link down");
        check(zxsession_card_paged(s) == 0 || zxsession_card_paged(s) == 1, "paged is a flag");

        for (size_t i = 0; i < 3; i++)
        {
            char w[100];
            zxsession_set_card_mode(s, rounds[i]);
            snprintf(w, sizeof w, "switch to %s: the session says so", zx_card_mode_name(rounds[i]));
            check(zxsession_card_mode(s) == rounds[i] && zxsession_card_running_mode(s) == rounds[i], w);
            snprintf(w, sizeof w, "switch to %s: kept as a setting", zx_card_mode_name(rounds[i]));
            check(zxsession_get_int(s, "card_mode", -1) == rounds[i], w);
            check(wait_frames(5, 20), "the machine runs after the switch");
            zxsession_card_status(s, st, sizeof st);
            if (rounds[i] == ZX_CARD_OFF)
                check(!strcmp(st, "no card") && zxsession_card_link_up(s) == -1, "No card: status and link");
            else
                check(!strncmp(st, rounds[i] == ZX_CARD_SPECTRANET ? "SpectraNet" : "FujiNet",
                               rounds[i] == ZX_CARD_SPECTRANET ? 10 : 7) && zxsession_card_link_up(s) == 0,
                      "the card's status names its mode, link down");
        }
        check(wait_text("FujiNet|FUJINET|Contacting", 30), "back in FujiNet mode the card's ROM runs again");

        /* the card's own settings, with the card running */
        zxsession_card_set_settings(s, ZX_CARD_SET_ZXPRINTER | ZX_CARD_SET_KEMPSTON | ZX_CARD_SET_RST8, 0);
        check(zxsession_card_settings(s) == (ZX_CARD_SET_RST8 | ZX_CARD_SET_ZXPRINTER | ZX_CARD_SET_KEMPSTON),
              "settings set on the running card");
        zxsession_card_set_settings(s, 0, ZX_CARD_SET_ZXPRINTER);
        check(zxsession_card_settings(s) == (ZX_CARD_SET_RST8 | ZX_CARD_SET_KEMPSTON), "and cleared");
        for (int i = 0; i < 200 && zxsession_get_int(s, "card_settings", -1) != 5; i++)
            sleep_ms(20);
        check(zxsession_get_int(s, "card_settings", -1) == 5, "the card saves them to the store");
        zxsession_card_set_settings(s, 0xF0, 0);
        check(zxsession_card_settings(s) == (ZX_CARD_SET_RST8 | ZX_CARD_SET_KEMPSTON), "bits that are not the card's are ignored");

        /* the card's button: a press is its NMI menu; the key's toggle */
        zxsession_sysaction(s, ZX_SYSACT_CARD_MODE);
        check(zxsession_card_mode(s) == ZX_CARD_SPECTRANET, "the Card Mode action: FujiNet to SpectraNet");
        zxsession_sysaction(s, ZX_SYSACT_CARD_MODE);
        check(zxsession_card_mode(s) == ZX_CARD_FUJINET, "and back");
        zxsession_card_button(s, 1);
        zxsession_card_button(s, 0);
        check(wait_frames(5, 10) && zxsession_is_running(s), "the card button is pressed and released");
        zxsession_sysaction(s, ZX_SYSACT_CARD_BUTTON);
        zxsession_sysaction_release(s, ZX_SYSACT_CARD_BUTTON);
        zxsession_press(s, ZX_TARGET_SYSACT(ZX_SYSACT_CARD_BUTTON), 1);
        zxsession_press(s, ZX_TARGET_SYSACT(ZX_SYSACT_CARD_BUTTON), 0);
        zxsession_pointer_press(s, ZX_TARGET_SYSACT(ZX_SYSACT_CARD_BUTTON), 1);
        zxsession_pointer_press(s, ZX_TARGET_SYSACT(ZX_SYSACT_CARD_BUTTON), 0);
        check(wait_frames(5, 10), "the card button as an action, a press and the pointer");
        zxsession_set_card_mode(s, 77);
        zxsession_set_card_mode(s, -1);
        check(zxsession_card_mode(s) == ZX_CARD_FUJINET, "a bad card mode changes nothing");
    }

    /* joystick interfaces: set live, kept, and what the next session reads */
    zxsession_set_joy_type(s, 0, ZX_JOYTYPE_SINCLAIR1);
    zxsession_set_joy_type(s, 1, ZX_JOYTYPE_NONE);
    check(zxsession_joy_type(s, 0) == ZX_JOYTYPE_SINCLAIR1 && zxsession_joy_type(s, 1) == ZX_JOYTYPE_NONE &&
          zxsession_get_int(s, "joy1_type", -1) == ZX_JOYTYPE_SINCLAIR1 && zxsession_get_int(s, "joy2_type", -1) == 0,
          "the joystick interfaces are set live and kept");
    zxsession_set_joy_type(s, 0, ZX_JOYTYPE_COUNT);
    zxsession_set_joy_type(s, 0, -1);
    zxsession_set_joy_type(s, ZX_PLAYERS, ZX_JOYTYPE_KEMPSTON);
    check(zxsession_joy_type(s, 0) == ZX_JOYTYPE_SINCLAIR1 && zxsession_joy_type(s, ZX_PLAYERS) == ZX_JOYTYPE_NONE,
          "a bad interface or port changes nothing");
    zxsession_set_joy_type(s, 0, ZX_JOYTYPE_KEMPSTON);
    zxsession_set_joy_type(s, 1, ZX_JOYTYPE_SINCLAIR1);

    /* a restart that changes what runs beside the machine is a full restart:
     * the model option changes are a power cycle, and settings are read fresh */
    zxsession_set_int(s, "enable_audio", 0);
    zxsession_set_int(s, "enable_gamepad", 0);
    zxsession_set_int(s, "enable_fujinet", 0);
    zxsession_set_int(s, "machine", ZX_MACHINE_PLUS2A);
    zxsession_set_int(s, "card_mode", ZX_CARD_OFF);
    check(zxsession_restart(s) == 0 && zxsession_machine(s) == ZX_MACHINE_PLUS2A &&
          zxsession_card_running_mode(s) == ZX_CARD_OFF, "restart: a +2A, no card");
    check(wait_text("+3 BASIC|128 BASIC", 30), "and its menu");
    zxsession_set_int(s, "enable_audio", 1);
    zxsession_set_int(s, "enable_gamepad", 1);
    zxsession_set_int(s, "machine", ZX_MACHINE_48K);
    check(zxsession_restart(s) == 0 && zxsession_machine(s) == ZX_MACHINE_48K, "restart with devices toggled: a 48K");
    check(wait_text("1982 Sinclair Research Ltd", 30), "which boots");
    zxsession_stop(s);

    /* an external FujiNet: a bad address is refused, a good one is dialed (nothing there) */
    start_opts(&o);
    o.card_mode = ZX_CARD_FUJINET;
    o.external_fujinet = 1;
    o.boip_connect = "bad host:1";
    check(zxsession_start(s, &o) == -1 && !zxsession_is_running(s), "an external FujiNet with a bad address is refused");
    check(strstr(zxsession_last_error(s), "not an address") != NULL, "and says why");
    o.boip_connect = "127.0.0.1:9";
    check(zxsession_start(s, &o) == 0 && zxsession_fujinet_external(s), "a good address starts");
    check(!strcmp(zxsession_boip_endpoint(s), "127.0.0.1:9"), "the card dials it");
    check(zxsession_fujinet_webui_url(s)[0] == '\0', "an external FujiNet has no web UI of ours");
    check(wait_text("FujiNet|FUJINET|Contacting", 30) && zxsession_card_link_up(s) == 0, "the card is up, link down");
    zxsession_stop(s);
    check(!zxsession_fujinet_external(s), "stopping clears it");
    o.boip_connect = "7777";
    check(zxsession_start(s, &o) == 0 && !strcmp(zxsession_boip_endpoint(s), "127.0.0.1:7777"), "a bare port is a local one");
    zxsession_stop(s);

    sysactions();

    zxsession_free(s);
    printf("session_test: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
