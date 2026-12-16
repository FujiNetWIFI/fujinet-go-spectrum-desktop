/*
 * Choosing and opening media: the common file dialogs for File > Open, tapes,
 * +3 disks and snapshots, Import to SD (several files at once, through the
 * session, then one message box saying what came of it). Also Open SD Folder.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "import.h"

#include <commdlg.h>
#include <shlobj.h>
#include <stdio.h>
#include <string.h>

#include "win_common.h"

#define EXT_TAPES "*.tap;*.tzx;*.pzx;*.csw;*.wav"
#define EXT_SNAPS "*.sna;*.z80;*.szx;*.sp;*.snp;*.zxs"
#define EXT_DISKS "*.dsk"

static const char k_open_filter[] =
    "All Spectrum files\0" EXT_TAPES ";" EXT_SNAPS ";" EXT_DISKS ";*.zip\0"
    "Tapes (.tap .tzx .pzx .csw .wav)\0" EXT_TAPES "\0"
    "Snapshots (.sna .z80 .szx .sp .snp .zxs)\0" EXT_SNAPS "\0"
    "+3 disks (.dsk)\0" EXT_DISKS "\0"
    "Zip archives\0*.zip\0"
    "All files\0*.*\0\0";
static const char k_tape_filter[] =
    "Tapes (.tap .tzx .pzx .csw .wav)\0" EXT_TAPES "\0All files\0*.*\0\0";
static const char k_disk_filter[] =
    "+3 disks (.dsk)\0" EXT_DISKS ";*.zip\0All files\0*.*\0\0";
static const char k_snap_filter[] =
    "SZX snapshots (*.szx)\0*.szx\0Z80 snapshots (*.z80)\0*.z80\0SNA snapshots (*.sna)\0*.sna\0\0";
static const char k_sd_filter[] =
    "Cartridges and files (*.rom)\0*.rom\0All files\0*.*\0\0";

UINT zx_import_help_msg(void)
{
    static UINT msg;
    if (!msg) msg = RegisterWindowMessageA(HELPMSGSTRING);
    return msg;
}

static int pick_one(HWND owner, const char *filter, const char *title, char *path, DWORD pathsz)
{
    OPENFILENAMEA ofn;
    memset(&ofn, 0, sizeof ofn);
    path[0] = '\0';
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = path;
    ofn.nMaxFile = pathsz;
    ofn.lpstrTitle = title;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameA(&ofn) ? 1 : 0;
}

int zx_pick_open(HWND owner, char *path, DWORD pathsz)
{
    return pick_one(owner, k_open_filter, "Open", path, pathsz);
}

int zx_pick_tape(HWND owner, char *path, DWORD pathsz)
{
    return pick_one(owner, k_tape_filter, "Insert Tape", path, pathsz);
}

int zx_pick_disk(HWND owner, char *path, DWORD pathsz)
{
    return pick_one(owner, k_disk_filter, "Insert Disk", path, pathsz);
}

int zx_pick_snapshot_save(HWND owner, char *path, DWORD pathsz)
{
    OPENFILENAMEA ofn;
    memset(&ofn, 0, sizeof ofn);
    snprintf(path, pathsz, "%s", "snapshot.szx");
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = k_snap_filter;
    ofn.lpstrFile = path;
    ofn.nMaxFile = pathsz;
    ofn.lpstrTitle = "Save Snapshot";
    ofn.lpstrDefExt = "szx";
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_OVERWRITEPROMPT;
    return GetSaveFileNameA(&ofn) ? 1 : 0;
}

/* A GetOpenFileName multi-select buffer is "dir\0name\0name\0\0", or one full
 * path when a single file was chosen. Calls fn for each full path; 0 when the
 * chooser was cancelled. help: a Help button that tells the owner. */
static int pick_each(HWND owner, const char *filter, const char *title, int help,
                     void (*fn)(const char *path, void *ctx), void *ctx)
{
    static char buf[64 * 1024];
    OPENFILENAMEA ofn;
    const char *p;
    memset(&ofn, 0, sizeof ofn);
    buf[0] = buf[1] = '\0';
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = buf;
    ofn.nMaxFile = sizeof buf;
    ofn.lpstrTitle = title;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER |
                OFN_ALLOWMULTISELECT | (help ? OFN_SHOWHELP : 0);
    if (help) zx_import_help_msg();
    if (!GetOpenFileNameA(&ofn))
        return 0;
    p = buf + strlen(buf) + 1;
    if (!*p) {
        fn(buf, ctx);
        return 1;
    }
    for (; *p; p += strlen(p) + 1) {
        char path[2048];
        snprintf(path, sizeof path, "%.1000s\\%.1000s", buf, p);
        fn(path, ctx);
    }
    return 1;
}

static const char *base_name(const char *path)
{
    const char *s = strrchr(path, '\\'), *t = strrchr(path, '/');
    if (t && (!s || t > s)) s = t;
    return s ? s + 1 : path;
}

/* ---- files for the SD host ----------------------------------------------------- */

typedef struct {
    zxsession *session;
    int ok, failed;
    char first_name[MAX_PATH];
    char errors[2048];
} sd_log;

static void import_one(const char *path, void *ctx)
{
    sd_log *l = ctx;
    char dest[1024];
    dest[0] = '\0';
    if (zxsession_import_to_sd(l->session, path, dest, sizeof dest) == 0) {
        if (!l->ok)
            snprintf(l->first_name, sizeof l->first_name, "%s", base_name(dest[0] ? dest : path));
        l->ok++;
    } else {
        size_t len = strlen(l->errors);
        l->failed++;
        if (len < sizeof l->errors - 1)
            snprintf(l->errors + len, sizeof l->errors - len, "%s%s", len ? "\n" : "",
                     zxsession_last_error(l->session));
    }
}

int zx_import_to_sd(HWND owner, zxsession *session)
{
    static sd_log l;
    char note[2400];
    memset(&l, 0, sizeof l);
    l.session = session;
    if (!pick_each(owner, k_sd_filter, "Import to SD", 1, import_one, &l))
        return -1;
    if (l.failed) {
        if (l.ok)
            snprintf(note, sizeof note, "%d imported, %d failed.\n%s", l.ok, l.failed, l.errors);
        else
            snprintf(note, sizeof note, "%s", l.errors);
        zx_message(owner, note, "Import failed", MB_ICONWARNING | MB_OK | MB_HELP);
    } else if (l.ok == 1) {
        snprintf(note, sizeof note, "%s is on the SD host. Mount it from CONFIG.", l.first_name);
        zx_message(owner, note, "Imported", MB_ICONINFORMATION | MB_OK | MB_HELP);
    } else if (l.ok > 1) {
        snprintf(note, sizeof note, "%d files are on the SD host. Mount them from CONFIG.", l.ok);
        zx_message(owner, note, "Imported", MB_ICONINFORMATION | MB_OK | MB_HELP);
    }
    return l.ok;
}

int zx_open_media(HWND owner, zxsession *session, const char *const *paths, int n, char *note,
                  int notesz)
{
    char errors[2048] = "";
    int ok = 0;
    if (note && notesz > 0) note[0] = '\0';
    for (int i = 0; i < n; i++) {
        char dest[1024];
        const int kind = zxsession_media_kind(paths[i]);
        int rc;
        dest[0] = '\0';
        /* what FUSE cannot open goes to the SD folder, for CONFIG to mount */
        rc = kind ? zxsession_open_file(session, paths[i])
                  : zxsession_import_to_sd(session, paths[i], dest, sizeof dest);
        if (rc == 0) {
            ok++;
            if (note && notesz > 0 && !note[0])
                snprintf(note, (size_t)notesz, kind ? "Opened %s" : "%s copied to the SD folder",
                         base_name(paths[i]));
        } else {
            const size_t len = strlen(errors);
            if (len < sizeof errors - 1)
                snprintf(errors + len, sizeof errors - len, "%s%s: %s", len ? "\n" : "", base_name(paths[i]),
                         zxsession_last_error(session));
        }
    }
    if (errors[0])
        zx_message(owner, errors, "Could not open", MB_ICONWARNING | MB_OK);
    return ok;
}

/* ---- the SD folder ------------------------------------------------------------- */

void zx_open_sd_folder(HWND owner, zxsession *session)
{
    const char *sd = zxsession_sd_path(session);
    char path[MAX_PATH * 2];
    snprintf(path, sizeof path, "%s", sd ? sd : "");
    for (char *c = path; *c; c++)
        if (*c == '/') *c = '\\';
    if (!path[0])
        return;
    SHCreateDirectoryExA(NULL, path, NULL);     /* it may not exist yet */
    ShellExecuteA(owner, "explore", path, NULL, NULL, SW_SHOWNORMAL);
}
