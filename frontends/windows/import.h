/*
 * File choosers: Open, tapes, disks, snapshots, Import to SD, and Open SD
 * Folder -- see import.c.
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef ZX_WIN_IMPORT_H
#define ZX_WIN_IMPORT_H

#include <windows.h>

#include "zxsession.h"

/* Asks for files for FujiNet's SD folder (cartridges, anything) and copies
 * them there, then says so in one message box. Returns how many were copied,
 * or -1 when the chooser was cancelled. The chooser and the boxes have a Help
 * button, which sends the owner the registered message zx_import_help_msg(). */
int zx_import_to_sd(HWND owner, zxsession *session);

/* Opens dropped or chosen files (zxsession_open_file: a tape, a snapshot, a
 * +3 disk; anything else is copied to the SD folder). Failures get one
 * message box for the lot; what happened is written to note, for the caller's
 * toast. Returns how many went in. */
int zx_open_media(HWND owner, zxsession *session, const char *const *paths, int n, char *note,
                  int notesz);

/* File > Open (all kinds, with per-kind filters), a tape, a +3 disk; 1 if
 * one was chosen. */
int zx_pick_open(HWND owner, char *path, DWORD pathsz);
int zx_pick_tape(HWND owner, char *path, DWORD pathsz);
int zx_pick_disk(HWND owner, char *path, DWORD pathsz);
/* Where to save a snapshot (.szx .z80 .sna); 1 if a name was chosen. */
int zx_pick_snapshot_save(HWND owner, char *path, DWORD pathsz);

/* The message the Help button of those windows sends their owner. */
UINT zx_import_help_msg(void);

/* Opens FujiNet's SD folder in Explorer (made first if it is missing). */
void zx_open_sd_folder(HWND owner, zxsession *session);

#endif
