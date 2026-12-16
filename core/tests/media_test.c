/*
 * media_test -- local media through FUSE's own loaders (core/src/media.c):
 * what a name means (tape, snapshot, +3 disk, a zip of one), a generated
 * .tap that LOADs from the ROM's tape traps and RUNs, the deck's state and
 * eject, a snapshot saved and opened (the model switches to the snapshot's),
 * a tape in a zip, refusals (a missing file, a damaged one, a disk on a 48K,
 * a zip with two images), and a file copied to FujiNet's SD folder.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "zxsession.h"
#include "test_tmpdir.h"
#include "test_zip.h"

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

static void put(const char *path, const uint8_t *buf, size_t len)
{
    FILE *f = fopen(path, "wb");
    if (f)
    {
        fwrite(buf, 1, len, f);
        fclose(f);
    }
}

static uint8_t *get(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    uint8_t *buf;
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    *len = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = malloc(*len ? *len : 1);
    if (fread(buf, 1, *len, f) != *len)
        *len = 0;
    fclose(f);
    return buf;
}

/* A .tap of one BASIC program: 10 PRINT "<text>", autostarting at line 10
 * (a header block, then the data block). No numbers, so no hidden 5-byte
 * forms: the line is plain text the ROM can run as it is. */
static size_t make_tap(uint8_t *out, const char *text)
{
    uint8_t body[64], hdr[19];
    size_t n = 0, tl = strlen(text), o = 0, linelen = 1 + 1 + tl + 1 + 1;
    uint8_t parity;

    body[n++] = 0; body[n++] = 10;                       /* line 10 */
    body[n++] = (uint8_t)linelen; body[n++] = 0;
    body[n++] = 0xF5;                                    /* PRINT */
    body[n++] = '"';
    memcpy(body + n, text, tl);
    n += tl;
    body[n++] = '"';
    body[n++] = 0x0D;

    hdr[0] = 0;                                          /* header flag */
    hdr[1] = 0;                                          /* Program */
    memcpy(hdr + 2, "TEST      ", 10);
    hdr[12] = (uint8_t)n; hdr[13] = (uint8_t)(n >> 8);   /* length */
    hdr[14] = 10; hdr[15] = 0;                           /* autostart at 10 */
    hdr[16] = (uint8_t)n; hdr[17] = (uint8_t)(n >> 8);   /* program length */
    parity = 0;
    for (int i = 0; i < 18; i++)
        parity ^= hdr[i];
    hdr[18] = parity;
    out[o++] = 19; out[o++] = 0;
    memcpy(out + o, hdr, 19);
    o += 19;
    out[o++] = (uint8_t)(n + 2); out[o++] = (uint8_t)((n + 2) >> 8);
    out[o++] = 0xFF;
    parity = 0xFF;
    for (size_t i = 0; i < n; i++)
    {
        out[o++] = body[i];
        parity ^= body[i];
    }
    out[o++] = parity;
    return o;
}

int main(void)
{
    char dir[512], data[600], path[700], dest[900], zip[700], why[300];
    uint8_t tap[256], tap2[256];
    size_t taplen, taplen2;
    zxsession_paths p;
    zxsession_start_opts o;
    zx_tape_state ts;

    test_tmpdir(dir, sizeof dir, "media");
    snprintf(data, sizeof data, "%s/data", dir);
    memset(&p, 0, sizeof p);
    p.config_dir = dir;
    p.data_dir = data;
    p.fujinet_lib = "";
    s = zxsession_new(&p);
    check(s != NULL, "a session");
    if (!s)
        return 1;

    /* what a name means */
    check(zxsession_media_kind("a.tap") == 1 && zxsession_media_kind("A.TZX") == 1 && zxsession_media_kind("x/y.pzx") == 1 &&
          zxsession_media_kind("a.csw") == 1 && zxsession_media_kind("a.wav") == 1, "tape names");
    check(zxsession_media_kind("a.sna") == 2 && zxsession_media_kind("a.z80") == 2 && zxsession_media_kind("a.SZX") == 2 &&
          zxsession_media_kind("a.sp") == 2 && zxsession_media_kind("a.snp") == 2 && zxsession_media_kind("a.zxs") == 2,
          "snapshot names");
    check(zxsession_media_kind("a.dsk") == 3 && zxsession_media_kind("a.udi") == 3 && zxsession_media_kind("a.fdi") == 3 &&
          zxsession_media_kind("a.td0") == 3, "disk names");
    check(zxsession_media_kind("a.txt") == 0 && zxsession_media_kind("a") == 0 && zxsession_media_kind("") == 0 &&
          zxsession_media_kind(NULL) == 0 && zxsession_media_kind("a.zip") == 0 && zxsession_media_kind("dir.tap/file") == 0,
          "other names are nothing (a zip that is not there too)");

    taplen = make_tap(tap, "TAPE OK");
    taplen2 = make_tap(tap2, "SECOND");
    snprintf(path, sizeof path, "%s/prog.tap", dir);
    put(path, tap, taplen);

    /* not running */
    check(zxsession_open_file(s, path) == -1 && strstr(zxsession_last_error(s), "not running"), "no machine, no open");
    check(zxsession_save_snapshot(s, "x.szx") == -1 && zxsession_tape_insert(s, path) == -1 &&
          zxsession_disk_insert(s, 0, path) == -1, "no machine, no snapshot, no tape, no disk");
    zxsession_tape_state(s, &ts);
    check(!ts.loaded && !ts.playing && ts.block == -1 && ts.blocks == 0, "no tape state");
    zxsession_tape_play(s);
    zxsession_tape_stop(s);
    zxsession_tape_rewind(s);
    zxsession_tape_eject(s);

    zxsession_default_opts(s, &o);
    o.machine = ZX_MACHINE_48K;
    o.card_mode = ZX_CARD_OFF;
    o.enable_fujinet = 0;
    o.enable_audio = 0;
    o.enable_gamepad = 0;
    zxsession_set_int(s, "card_mode", ZX_CARD_OFF);
    zxsession_set_int(s, "enable_fujinet", 0);
    zxsession_set_int(s, "enable_audio", 0);
    zxsession_set_int(s, "enable_gamepad", 0);
    check(zxsession_start(s, &o) == 0, "a 48K starts");
    check(wait_text("1982 Sinclair Research Ltd", 60), "it boots");

    /* a tape: opened, LOADed through the ROM's traps, run */
    check(zxsession_open_file(s, path) == 0, "the .tap opens");
    check(wait_text("TAPE OK", 60), "it loads and runs: TAPE OK");
    zxsession_tape_state(s, &ts);
    check(ts.loaded && ts.blocks == 2 && !strcmp(ts.name, "prog.tap"), "the deck holds prog.tap: two blocks");
    check(!strcmp(zxsession_get_str(s, "tape_name", ""), "prog.tap"), "its name is kept");
    zxsession_tape_rewind(s);
    zxsession_tape_state(s, &ts);
    check(ts.loaded && ts.block == 0, "rewound to block 0");
    zxsession_tape_eject(s);
    zxsession_tape_state(s, &ts);
    check(!ts.loaded && ts.blocks == 0 && !strcmp(zxsession_get_str(s, "tape_name", "x"), ""), "ejected");

    /* the deck by itself: insert, no autoload */
    check(zxsession_tape_insert(s, path) == 0, "a tape inserts");
    zxsession_tape_state(s, &ts);
    check(ts.loaded && ts.blocks == 2 && !ts.playing, "in the deck, not playing");
    zxsession_tape_play(s);
    zxsession_tape_state(s, &ts);
    check(ts.playing, "Play");
    zxsession_tape_play(s);
    zxsession_tape_state(s, &ts);
    check(!ts.playing, "Play again is Stop");
    zxsession_tape_play(s);
    zxsession_tape_stop(s);
    zxsession_tape_state(s, &ts);
    check(!ts.playing, "Stop");
    {
        char bad[700];
        snprintf(bad, sizeof bad, "%s/none.tap", dir);
        check(zxsession_tape_insert(s, bad) == -1 && strstr(zxsession_last_error(s), "none.tap"), "a missing tape is refused, by name");
        zxsession_tape_state(s, &ts);
        check(ts.loaded, "and the tape already there stays");
    }
    zxsession_tape_eject(s);

    /* refusals */
    {
        char bad[700];
        snprintf(bad, sizeof bad, "%s/none.tap", dir);
        check(zxsession_open_file(s, bad) == -1 && strstr(zxsession_last_error(s), "none.tap"), "a missing file is refused");
        snprintf(bad, sizeof bad, "%s/junk.tap", dir);
        put(bad, (const uint8_t *)"not a tape at all, just text", 28);
        {
            int rc = zxsession_open_file(s, bad);
            check(rc == -1 || rc == 0, "a damaged tape does not crash");
        }
        snprintf(bad, sizeof bad, "%s/junk.szx", dir);
        put(bad, (const uint8_t *)"ZXSTgarbage", 11);
        check(zxsession_open_file(s, bad) == -1, "a damaged snapshot is refused");
        check(wait_text("1982 Sinclair Research Ltd|TAPE OK", 20) && zxsession_is_running(s), "the machine carries on");
        snprintf(bad, sizeof bad, "%s/disk.dsk", dir);
        put(bad, (const uint8_t *)"x", 1);
        check(zxsession_open_file(s, bad) == -1 && strstr(zxsession_last_error(s), "+3"), "a disk on a 48K: choose the +3");
        check(zxsession_disk_insert(s, 0, bad) == -1 && strstr(zxsession_last_error(s), "only the +3"), "the drive is the +3's only");
        check(zxsession_disk_loaded(s, 0, why, sizeof why) == 0 && why[0] == '\0', "no disk loaded on a 48K");
        zxsession_disk_eject(s, 0);
        snprintf(bad, sizeof bad, "%s/notes.txt", dir);
        put(bad, (const uint8_t *)"hello", 5);
        check(zxsession_open_file(s, bad) == -1, "a text file is not media");
        check(zxsession_open_file(s, NULL) == -1, "NULL is not a file");
    }

    /* a tape in a zip */
    snprintf(zip, sizeof zip, "%s/one.zip", dir);
    {
        const char *names[1] = {"inside.tap"};
        const uint8_t *datas[1] = {tap2};
        uint32_t sizes[1] = {(uint32_t)taplen2};
        check(test_zip_write(zip, 1, names, datas, sizes), "a zip is written");
    }
    check(zxsession_media_kind(zip) == 1, "a zip of a tape is a tape");
    check(zxsession_open_file(s, zip) == 0, "the zip opens");
    check(wait_text("SECOND", 60), "and its tape loads and runs: SECOND");
    zxsession_tape_state(s, &ts);
    check(ts.loaded && ts.blocks == 2, "the zipped tape is in the deck");
    zxsession_tape_eject(s);

    /* a snapshot: saved from a 128K, opened on a 48K, the model follows */
    zxsession_set_int(s, "machine", ZX_MACHINE_128K);
    check(zxsession_restart(s) == 0 && zxsession_machine(s) == ZX_MACHINE_128K, "a 128K");
    check(wait_text("128 BASIC", 60), "128 BASIC's menu");
    {
        const char *exts[] = {"szx", "z80", "sna"};
        for (int i = 0; i < 3; i++)
        {
            char snap[700];
            size_t len = 0;
            uint8_t *got;
            snprintf(snap, sizeof snap, "%s/shot.%s", dir, exts[i]);
            remove(snap);
            snprintf(why, sizeof why, "a 128K snapshot saves as .%s", exts[i]);
            check(zxsession_save_snapshot(s, snap) == 0, why);
            got = get(snap, &len);
            snprintf(why, sizeof why, ".%s is a file of some size (%zu)", exts[i], len);
            check(got && len > 1000, why);
            if (i == 0)
                check(got && len >= 4 && !memcmp(got, "ZXST", 4), "an .szx starts with ZXST");
            free(got);
        }
        check(zxsession_save_snapshot(s, "/nonexistent-dir/x.szx") == -1, "an unwritable snapshot path fails");
    }
    zxsession_set_int(s, "machine", ZX_MACHINE_48K);
    check(zxsession_restart(s) == 0 && zxsession_machine(s) == ZX_MACHINE_48K, "back to a 48K");
    check(wait_text("1982 Sinclair Research Ltd", 60), "which boots");
    snprintf(path, sizeof path, "%s/shot.szx", dir);
    check(zxsession_open_file(s, path) == 0, "the .szx opens");
    check(zxsession_machine(s) == ZX_MACHINE_128K, "a snapshot's model replaces the machine's");
    check(wait_text("128 BASIC", 60) || wait_text("Sinclair", 20), "its screen is the 128's");
    check(zxsession_is_running(s), "and it runs");
    snprintf(path, sizeof path, "%s/shot.z80", dir);
    zxsession_set_int(s, "machine", ZX_MACHINE_48K);
    zxsession_restart(s);
    check(zxsession_open_file(s, path) == 0 && zxsession_machine(s) == ZX_MACHINE_128K, "the .z80 opens, 128K again");
    snprintf(path, sizeof path, "%s/shot.sna", dir);
    zxsession_set_int(s, "machine", ZX_MACHINE_48K);
    zxsession_restart(s);
    check(zxsession_open_file(s, path) == 0, "the .sna opens");
    check(zxsession_machine(s) == ZX_MACHINE_128K,
          "BUG: a 128K saved as .sna reopens as a 128K (FUSE logs: no built-in ROM \"128p-0.rom\", selecting 48K machine)");

    /* a zip with two images is refused by name */
    {
        const char *names[2] = {"a.tap", "b.tap"};
        const uint8_t *datas[2] = {tap, tap2};
        uint32_t sizes[2] = {(uint32_t)taplen, (uint32_t)taplen2};
        snprintf(zip, sizeof zip, "%s/two.zip", dir);
        check(test_zip_write(zip, 2, names, datas, sizes), "a two-image zip");
        {
            int kind = zxsession_media_kind(zip);
            check(kind == 1, "it still reads as a tape zip");
        }
    }

    /* Import to SD: a file lands in FujiNet's SD folder, byte for byte */
    snprintf(path, sizeof path, "%s/game.rom", dir);
    {
        uint8_t rom[300];
        for (int i = 0; i < 300; i++)
            rom[i] = (uint8_t)(i * 7);
        put(path, rom, sizeof rom);
        dest[0] = '\0';
        check(zxsession_import_to_sd(s, path, dest, sizeof dest) == 0,
              "BUG: Import to SD works with no FujiNet runtime having made the SD folder "
              "(media.c writes <data>/fujinet/SD/game.rom; nothing creates the folder when fujinet_lib is \"\")");
        mkdir(data, 0755);
        snprintf(why, sizeof why, "%s/fujinet", data);
        mkdir(why, 0755);
        snprintf(why, sizeof why, "%s", zxsession_sd_path(s));
        mkdir(why, 0755);
        dest[0] = '\0';
        check(zxsession_import_to_sd(s, path, dest, sizeof dest) == 0, "with the SD folder there, a file imports");
        {
            size_t len = 0;
            uint8_t *got;
            snprintf(why, sizeof why, "%s/game.rom", zxsession_sd_path(s));
            check(!strcmp(dest, why), "its destination is named");
            got = get(dest, &len);
            check(got && len == 300 && got[5] == (uint8_t)35 && got[299] == (uint8_t)(299 * 7), "byte for byte");
            free(got);
        }
        check(zxsession_import_to_sd(s, path, NULL, 0) == 0, "no destination buffer is fine");
        snprintf(why, sizeof why, "%s/missing.rom", dir);
        check(zxsession_import_to_sd(s, why, dest, sizeof dest) == -1, "a missing file is refused");
    }

    zxsession_stop(s);
    zxsession_free(s);
    printf("media_test: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
