/*
 * The main window's toolbar: the FujiNet | SpectraNet switch, the card's NMI
 * button, Reset and Power Cycle -- see toolbar.c.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef ZX_WIN_TOOLBAR_H
#define ZX_WIN_TOOLBAR_H

#include <windows.h>

#include "zxsession.h"

typedef struct {
    /* the card's mode was switched (the session has power-cycled the machine) */
    void (*mode_changed)(void);
    /* Power Cycle: the main window restarts with the current settings */
    void (*power_cycle)(void);
} zx_toolbar_hooks;

/* Creates the strip as a child of parent (place it with MoveWindow). One per
 * process. */
HWND zx_toolbar_create(HWND parent, zxsession *session, const zx_toolbar_hooks *hooks);
/* The strip's height at dpi. */
int zx_toolbar_height(int dpi);
/* Redraws it if the card's mode (or the model) changed behind its back. */
void zx_toolbar_refresh(void);
/* The window lost the keyboard or the mouse: let go of the NMI button. */
void zx_toolbar_release(void);

#endif
