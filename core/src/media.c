/*
 * media.c -- local tapes, snapshots and +3 disks through FUSE's own loaders,
 * and files into FujiNet's SD folder.
 *
 * Everything that touches FUSE runs on the host thread (zx_host_call). FUSE
 * asks questions where its own UI would (a tape that SAVE changed, a
 * snapshot's joystick, a disk's other side); the session answers them
 * without a dialog: a changed tape or disk about to be replaced is saved to
 * <data>/saved/ first (never thrown away), a snapshot's joystick mapping is
 * declined (the Controllers window's port types decide), a disk's other side
 * is not merged.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* FUSE's config.h first: its headers depend on it */
#include "config.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "session_internal.h"
#include "card.h"
#include "host.h"
#include "zipread.h"

#include "fuse-host.h"
#include "fuse-host-media.h"
#include "fuse-tape.h"

static const char *const k_tape_exts[] = {".tap", ".tzx", ".pzx", ".csw", ".wav", ".spc",
                                          ".sta", ".ltp", NULL};
static const char *const k_snap_exts[] = {".sna", ".z80", ".szx", ".sp", ".snp", ".zxs",
                                          ".slt", ".mgtsnp", ".snx", NULL};
static const char *const k_disk_exts[] = {".dsk", ".udi", ".fdi", ".td0", NULL};

static const char *base_name(const char *path)
{
    const char *b = path;
    for (const char *p = path; *p; p++)
        if (*p == '/' || *p == '\\')
            b = p + 1;
    return b;
}

static int ext_is(const char *path, const char *const *exts)
{
    const char *dot = strrchr(base_name(path), '.');
    if (!dot)
        return 0;
    for (int i = 0; exts[i]; i++)
        if (!strcasecmp(dot, exts[i]))
            return 1;
    return 0;
}

static int is_zip(const char *path)
{
    const char *dot = strrchr(base_name(path), '.');
    return dot && !strcasecmp(dot, ".zip");
}

static uint8_t *read_whole(const char *path, uint32_t max, uint32_t *len, char *why, int whysz)
{
    FILE *f = fopen(path, "rb");
    if (!f)
    {
        snprintf(why, (size_t)whysz, "%s: %s", path, strerror(errno));
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size < 0 || (uint32_t)size > max)
    {
        fclose(f);
        snprintf(why, (size_t)whysz, "%s is too big", base_name(path));
        return NULL;
    }
    uint8_t *buf = malloc(size ? (size_t)size : 1);
    if (!buf || fread(buf, 1, (size_t)size, f) != (size_t)size)
    {
        free(buf);
        fclose(f);
        snprintf(why, (size_t)whysz, "%s: read failed", base_name(path));
        return NULL;
    }
    fclose(f);
    *len = (uint32_t)size;
    return buf;
}

uint8_t *session_read_file(const char *path, const char *const *exts, uint32_t max,
                           uint32_t *len, char *entry_name, int namesz, char *why, int whysz)
{
    if (entry_name && namesz > 0)
        snprintf(entry_name, (size_t)namesz, "%s", base_name(path));
    if (!is_zip(path))
        return read_whole(path, max, len, why, whysz);

    zipread *z = zipread_open(path);
    if (!z)
    {
        snprintf(why, (size_t)whysz, "%s is not a zip this app can read", base_name(path));
        return NULL;
    }
    int found = -1, count = 0;
    for (int i = 0; i < zipread_count(z); i++)
    {
        const char *name = zipread_name(z, i);
        if (name && ext_is(name, exts))
        {
            found = i;
            count++;
        }
    }
    if (count != 1)
    {
        zipread_close(z);
        snprintf(why, (size_t)whysz, count ? "%s holds more than one image" : "%s holds no image",
                 base_name(path));
        return NULL;
    }
    if (entry_name && namesz > 0)
        snprintf(entry_name, (size_t)namesz, "%s", base_name(zipread_name(z, found)));
    uint32_t got = 0;
    uint8_t *buf = NULL;
    int bad = zipread_extract(z, found, &buf, &got, max);
    zipread_close(z);
    if (bad || !buf)
    {
        snprintf(why, (size_t)whysz, "%s: the image is damaged or too big", base_name(path));
        return NULL;
    }
    *len = got;
    return buf;
}

static int write_file(const char *path, const uint8_t *buf, uint32_t len)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        return -1;
    int ok = fwrite(buf, 1, len, f) == len;
    ok &= fclose(f) == 0;
    return ok ? 0 : -1;
}

int zxsession_media_kind(const char *path)
{
    if (!path)
        return 0;
    if (ext_is(path, k_tape_exts))
        return 1;
    if (ext_is(path, k_snap_exts))
        return 2;
    if (ext_is(path, k_disk_exts))
        return 3;
    if (is_zip(path))
    {
        const char *const *sets[3] = {k_tape_exts, k_snap_exts, k_disk_exts};
        int kind = 0;
        zipread *z = zipread_open(path);
        if (!z)
            return 0;
        for (int i = 0; i < zipread_count(z) && !kind; i++)
            for (int k = 0; k < 3 && !kind; k++)
                if (zipread_name(z, i) && ext_is(zipread_name(z, i), sets[k]))
                    kind = k + 1;
        zipread_close(z);
        return kind;
    }
    return 0;
}

/* ---- on the host thread ---- */

/* Where a changed tape or disk goes before something replaces it. */
static void saved_path(struct zxsession *s, const char *what, const char *ext, char *dst, size_t sz)
{
    char dir[ZX_PATH_MAX];
    time_t now = time(NULL);
    struct tm tm;
#ifdef _WIN32
    localtime_s(&tm, &now);
#else
    localtime_r(&now, &tm);
#endif
    snprintf(dir, sizeof dir, "%s/saved", s->data_dir);
    paths_mkdir_p(dir);
    snprintf(dst, sz, "%s/%s-%04d%02d%02d-%02d%02d%02d%s", dir, what, tm.tm_year + 1900,
             tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, ext);
}

/* Answer FUSE's questions until there are none. */
static fuse_host_operation_result settle(struct zxsession *s, fuse_host_operation_result r,
                                         fuse_open_request *req)
{
    for (int guard = 0; r == FUSE_HOST_OPERATION_NEEDS_DECISION && guard < 16; guard++)
    {
        char path[ZX_PATH_MAX];
        fuse_open_request next;
        memset(&next, 0, sizeof next);
        switch (req->question)
        {
        case FUSE_OPEN_SAVE_TAPE:
            saved_path(s, "tape", ".tzx", path, sizeof path);
            r = fuse_host_answer_tape_eject(req->id, FUSE_MEDIA_DECISION_SAVE, path);
            fprintf(stderr, "spectrum: the changed tape was saved to %s\n", path);
            req->question = FUSE_OPEN_NO_QUESTION;
            break;
        case FUSE_OPEN_SAVE_FLOPPY:
            saved_path(s, "disk", ".dsk", path, sizeof path);
            r = fuse_host_answer_disk_eject(req->id, FUSE_MEDIA_DECISION_SAVE, path, &next);
            fprintf(stderr, "spectrum: the changed disk was saved to %s\n", path);
            *req = next;
            break;
        case FUSE_OPEN_MERGE_FLOPPY:
            r = fuse_host_answer_disk_merge(req->id, 0);
            req->question = FUSE_OPEN_NO_QUESTION;
            break;
        case FUSE_OPEN_MAP_JOYSTICK:
            r = fuse_host_answer_snapshot_joystick(req->id, NULL, &next);
            *req = next;
            break;
        case FUSE_OPEN_RZX_EXTERNAL_SNAPSHOT:
            r = fuse_host_answer_rzx_external_snapshot(req->id, NULL, &next);
            *req = next;
            break;
        default:
            return FUSE_HOST_OPERATION_FAILED;
        }
    }
    return r;
}

typedef struct {
    struct zxsession *s;
    const char *path;
    int drive;
    int result;
} media_job;

static int do_open(void *ctx)
{
    media_job *j = ctx;
    fuse_open_request req;
    memset(&req, 0, sizeof req);
    fuse_host_operation_result r = fuse_host_open_file(j->path, &req);
    r = settle(j->s, r, &req);
    j->result = r == FUSE_HOST_OPERATION_OK ? 0 : -1;
    return 0;
}

int zxsession_open_file(zxsession *s, const char *path)
{
    char buf[ZX_PATH_MAX];
    media_job j = {s, NULL, 0, -1};
    if (!s->running || !path)
    {
        session_set_error(s, "the machine is not running");
        return -1;
    }
    j.path = paths_resolve(path, buf, sizeof buf);
    if (zxsession_media_kind(j.path) == 3 && !zx_machine_has_disk(s->opts.machine))
    {
        session_set_error(s, "%s is a +3 disk: choose the +3 in Preferences first", base_name(path));
        return -1;
    }
    if (zx_host_call(do_open, &j) != 0 || j.result != 0)
    {
        session_set_error(s, "FUSE could not open %s", base_name(path));
        return -1;
    }
    if (zxsession_media_kind(j.path) == 1)
        zxsession_set_str(s, "tape_name", base_name(path));
    return 0;
}

/* ---- slot 1, from CONFIG (card.h's slot_wants and slot_boot) ----
 *
 * The card boots only 16K cartridges. A tape, snapshot or +3 disk that
 * CONFIG puts in slot 1 comes here instead: the card fetches it over its
 * FujiNet link, it is kept in <data>/slot1/ and FUSE opens it as File > Open
 * does (autoload types LOAD ""), once the card has reset the Spectrum into
 * BASIC. The card's service thread calls these; the open runs on the host
 * thread. */

typedef struct {
    struct zxsession *s;
    char path[ZX_PATH_MAX];
    char name[128];
} slot_job;

bool session_slot_wants(const char *path, void *ctx)
{
    const char *dot = strrchr(base_name(path), '.');
    (void)ctx;
    return ext_is(path, k_tape_exts) || ext_is(path, k_snap_exts) ||
           ext_is(path, k_disk_exts) || (dot && !strcasecmp(dot, ".zip"));
}

static int slot_open(void *ctx)
{
    slot_job *j = ctx;
    fuse_open_request req;
    fuse_host_operation_result r;
    char note[200];

    if (zxcard_reset_busy())
        return 1;                        /* after the card's reset into BASIC */
    memset(&req, 0, sizeof req);
    r = fuse_host_open_file(j->path, &req);
    r = settle(j->s, r, &req);
    if (r != FUSE_HOST_OPERATION_OK)
    {
        snprintf(note, sizeof note, "slot 1: FUSE could not open %s", j->name);
        fprintf(stderr, "spectrum: %s\n", note);
        zxcard_note(note, 15000);
    }
    else if (zxsession_media_kind(j->path) == 1)
        zxsession_set_str(j->s, "tape_name", j->name);
    free(j);
    return 0;
}

static void slot_drop(void *ctx)
{
    free(ctx);
}

int session_slot_boot(const char *name, const uint8_t *data, size_t len, char *why,
                      size_t whysz, void *ctx)
{
    struct zxsession *s = ctx;
    char dir[ZX_PATH_MAX];
    slot_job *j;
    int kind;

    j = calloc(1, sizeof *j);
    if (!j)
    {
        snprintf(why, whysz, "out of memory");
        return -1;
    }
    j->s = s;
    /* a name that is safe on every host's file system */
    snprintf(j->name, sizeof j->name, "%s", name);
    for (char *c = j->name; *c; c++)
        if (!((*c >= 'A' && *c <= 'Z') || (*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') ||
              strchr("._-+()", *c)))
            *c = '_';
    snprintf(dir, sizeof dir, "%s/slot1", s->data_dir);
    paths_mkdir_p(dir);
    snprintf(j->path, sizeof j->path, "%s/%s", dir, j->name);
    if (len > UINT32_MAX || write_file(j->path, data, (uint32_t)len) != 0)
    {
        snprintf(why, whysz, "could not save it to %s", dir);
        free(j);
        return -1;
    }
    kind = zxsession_media_kind(j->path);
    if (kind == 0)
    {
        snprintf(why, whysz, "not a tape, snapshot or disk FUSE knows");
        free(j);
        return -1;
    }
    if (kind == 3 && !zx_machine_has_disk(s->opts.machine))
    {
        snprintf(why, whysz, "a +3 disk: choose the +3 in Preferences first");
        free(j);
        return -1;
    }
    if (zx_host_post(slot_open, slot_drop, j) != 0)
    {
        snprintf(why, whysz, "the machine is not running");
        free(j);
        return -1;
    }
    return 0;
}

static int do_save_snapshot(void *ctx)
{
    media_job *j = ctx;
    j->result = fuse_host_save_snapshot_file(j->path) == FUSE_HOST_OPERATION_OK ? 0 : -1;
    return 0;
}

int zxsession_save_snapshot(zxsession *s, const char *path)
{
    char buf[ZX_PATH_MAX];
    media_job j = {s, NULL, 0, -1};
    if (!s->running || !path)
        return -1;
    j.path = paths_resolve(path, buf, sizeof buf);
    if (zx_host_call(do_save_snapshot, &j) != 0 || j.result != 0)
    {
        session_set_error(s, "could not save the snapshot to %s", base_name(path));
        return -1;
    }
    return 0;
}

/* ---- the tape deck ---- */

static int do_tape_insert(void *ctx)
{
    media_job *j = ctx;
    fuse_media_decision_id id = 0;
    fuse_host_operation_result r = fuse_host_insert_tape_file(j->path, &id);
    if (r == FUSE_HOST_OPERATION_NEEDS_DECISION)
    {
        fuse_open_request req;
        memset(&req, 0, sizeof req);
        req.id = id;
        req.question = FUSE_OPEN_SAVE_TAPE;
        r = settle(j->s, r, &req);
    }
    j->result = r == FUSE_HOST_OPERATION_OK ? 0 : -1;
    return 0;
}

int zxsession_tape_insert(zxsession *s, const char *path)
{
    char buf[ZX_PATH_MAX];
    media_job j = {s, NULL, 0, -1};
    if (!s->running || !path)
        return -1;
    j.path = paths_resolve(path, buf, sizeof buf);
    if (zx_host_call(do_tape_insert, &j) != 0 || j.result != 0)
    {
        session_set_error(s, "FUSE could not read the tape %s", base_name(path));
        return -1;
    }
    zxsession_set_str(s, "tape_name", base_name(path));
    return 0;
}

static int do_tape_play(void *ctx) { (void)ctx; fuse_host_toggle_tape_play(); return 0; }
static int do_tape_stop(void *ctx) { (void)ctx; fuse_host_stop_tape(); return 0; }
static int do_tape_rewind(void *ctx) { (void)ctx; fuse_host_rewind_tape(); return 0; }

static int do_tape_eject(void *ctx)
{
    media_job *j = ctx;
    fuse_media_decision_id id = 0;
    fuse_host_operation_result r = fuse_host_request_tape_eject(&id);
    if (r == FUSE_HOST_OPERATION_NEEDS_DECISION)
    {
        fuse_open_request req;
        memset(&req, 0, sizeof req);
        req.id = id;
        req.question = FUSE_OPEN_SAVE_TAPE;
        settle(j->s, r, &req);
    }
    return 0;
}

void zxsession_tape_play(zxsession *s)
{
    if (s->running)
        zx_host_call(do_tape_play, NULL);
}

void zxsession_tape_stop(zxsession *s)
{
    if (s->running)
        zx_host_call(do_tape_stop, NULL);
}

void zxsession_tape_rewind(zxsession *s)
{
    if (s->running)
        zx_host_call(do_tape_rewind, NULL);
}

void zxsession_tape_eject(zxsession *s)
{
    media_job j = {s, NULL, 0, 0};
    if (s->running)
        zx_host_call(do_tape_eject, &j);
    zxsession_set_str(s, "tape_name", "");
}

typedef struct {
    zx_tape_state *out;
} tape_state_job;

static int do_tape_state(void *ctx)
{
    tape_state_job *j = ctx;
    fuse_tape_info *info = NULL;
    if (fuse_host_copy_tape_info(&info) == FUSE_HOST_OPERATION_OK && info)
    {
        j->out->loaded = info->present;
        j->out->playing = info->playing;
        j->out->block = info->current_block;
        j->out->blocks = (int)info->block_count;
        fuse_tape_info_free(info);
    }
    return 0;
}

void zxsession_tape_state(zxsession *s, zx_tape_state *out)
{
    tape_state_job j = {out};
    memset(out, 0, sizeof *out);
    out->block = -1;
    if (!s->running)
        return;
    zx_host_call(do_tape_state, &j);
    snprintf(out->name, sizeof out->name, "%s", zxsession_get_str(s, "tape_name", ""));
}

/* ---- the +3's drive ---- */

static int do_disk_insert(void *ctx)
{
    media_job *j = ctx;
    fuse_open_request req;
    memset(&req, 0, sizeof req);
    fuse_host_operation_result r =
        fuse_host_insert_disk_file(FUSE_DISK_CONTROLLER_PLUS3, j->drive, j->path, &req);
    r = settle(j->s, r, &req);
    j->result = r == FUSE_HOST_OPERATION_OK ? 0 : -1;
    return 0;
}

int zxsession_disk_insert(zxsession *s, int drive, const char *path)
{
    char buf[ZX_PATH_MAX];
    media_job j = {s, NULL, drive, -1};
    if (!s->running || !path || drive < 0 || drive > 1)
        return -1;
    if (!zx_machine_has_disk(s->opts.machine))
    {
        session_set_error(s, "only the +3 has a disk drive");
        return -1;
    }
    j.path = paths_resolve(path, buf, sizeof buf);
    if (zx_host_call(do_disk_insert, &j) != 0 || j.result != 0)
    {
        session_set_error(s, "FUSE could not read the disk %s", base_name(path));
        return -1;
    }
    zxsession_set_str(s, drive ? "disk_b" : "disk_a", base_name(path));
    return 0;
}

static int do_disk_eject(void *ctx)
{
    media_job *j = ctx;
    fuse_media_decision_id id = 0;
    fuse_host_operation_result r = fuse_host_eject_disk(FUSE_DISK_CONTROLLER_PLUS3, j->drive, &id);
    if (r == FUSE_HOST_OPERATION_NEEDS_DECISION)
    {
        fuse_open_request req;
        memset(&req, 0, sizeof req);
        req.id = id;
        req.question = FUSE_OPEN_SAVE_FLOPPY;
        settle(j->s, r, &req);
    }
    return 0;
}

void zxsession_disk_eject(zxsession *s, int drive)
{
    media_job j = {s, NULL, drive, 0};
    if (!s->running || drive < 0 || drive > 1)
        return;
    zx_host_call(do_disk_eject, &j);
    zxsession_set_str(s, drive ? "disk_b" : "disk_a", "");
}

typedef struct {
    int drive, loaded;
    char *name;
    int namesz;
} disk_info_job;

static int do_disk_info(void *ctx)
{
    disk_info_job *j = ctx;
    fuse_disk_drive_info *info = NULL;
    if (fuse_host_copy_disk_drive_info(FUSE_DISK_CONTROLLER_PLUS3, j->drive, &info) ==
            FUSE_HOST_OPERATION_OK &&
        info)
    {
        j->loaded = info->loaded;
        if (j->name && j->namesz > 0)
            snprintf(j->name, (size_t)j->namesz, "%s",
                     info->filename ? base_name(info->filename) : "");
        fuse_disk_drive_info_free(info);
    }
    return 0;
}

int zxsession_disk_loaded(zxsession *s, int drive, char *name, int namesz)
{
    disk_info_job j = {drive, 0, name, namesz};
    if (name && namesz > 0)
        name[0] = '\0';
    if (!s->running || !zx_machine_has_disk(s->opts.machine))
        return 0;
    zx_host_call(do_disk_info, &j);
    return j.loaded;
}

/* ---- FujiNet's SD folder ---- */

int zxsession_import_to_sd(zxsession *s, const char *src_path, char *dest_out, int dest_sz)
{
    char why[256], buf[ZX_PATH_MAX];
    uint32_t len = 0;
    const char *src = paths_resolve(src_path, buf, sizeof buf);
    /* the folder is FujiNet's first-run copy; with no FujiNet yet (or none
     * built), make it: CONFIG finds the file once FujiNet runs */
    if (!s->fujinet_sd[0] || paths_mkdir_p(s->fujinet_sd) != 0)
    {
        session_set_error(s, "FujiNet's SD folder is not there");
        return -1;
    }
    uint8_t *data = read_whole(src, 64u << 20, &len, why, sizeof why);
    if (!data)
    {
        session_set_error(s, "%s", why);
        return -1;
    }
    char dest[ZX_PATH_MAX];
    snprintf(dest, sizeof dest, "%s/%s", s->fujinet_sd, base_name(src));
    int rc = write_file(dest, data, len);
    free(data);
    if (rc != 0)
    {
        session_set_error(s, "cannot write %s", dest);
        return -1;
    }
    if (dest_out && dest_sz > 0)
        snprintf(dest_out, (size_t)dest_sz, "%s", dest);
    return 0;
}
