/*
 * The Controllers window -- the Challenger 1P's keyboard (the putty deck, the
 * CHALLENGER 1P nameplate, 53 black keys) and its two joysticks as a player
 * sees them. Held parts light up in the accent whoever holds them, the pointer
 * presses keys and moves the sticks, and Map mode rebinds any part to a key or
 * a gamepad button.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <adwaita.h>

#include "zxsession.h"

/* Toggles visibility: shows the singleton window (creating it on first
 * call), or hides it if already showing. `parent` is the main window; it is
 * only used the first time, to set the transient-for relationship, and keys
 * typed in this window go through it. */
void zxs_controllers_toggle(GtkWindow *parent, zxsession *session);
/* Shows it (or raises it). */
void zxs_controllers_show(GtkWindow *parent, zxsession *session);
gboolean zxs_controllers_visible(void);
