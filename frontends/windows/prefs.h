/*
 * The Preferences window -- see prefs.c.
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef ZX_WIN_PREFS_H
#define ZX_WIN_PREFS_H

#include "win_common.h"
#include "zxsession.h"

/* What the window tells the main window. */
typedef struct {
    /* the picture options changed (applied at once) */
    void (*display_changed)(void);
    /* the window closed; dirty = a setting that needs a power cycle changed */
    void (*closed)(int dirty);
    /* Input > Controllers: show the Controllers window */
    void (*open_controllers)(void);
} zx_prefs_hooks;

/* Shows the window, or raises it when it is open. */
void zx_prefs_show(HWND parent, zxsession *session, const zx_prefs_hooks *hooks);
/* Closing without applying anything (quitting): the settings are saved. */
void zx_prefs_abandon(void);
/* The gamepad set changed. */
void zx_prefs_gamepads_changed(void);
/* Tab and the arrow keys move between its controls; 1 if the message was used. */
int zx_prefs_pretranslate(MSG *msg);

#endif
