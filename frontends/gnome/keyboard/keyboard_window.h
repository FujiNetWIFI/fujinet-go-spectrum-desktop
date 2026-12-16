/*
 * The Keyboard window -- the running model's own keyboard (the 16K/48K's grey
 * rubber keys with the keywords on the plate, the Plus's and 128's hard black
 * keys, the +2's grey and the +2A/+3's black Amstrad keyboard) with every
 * legend. Held keys light up in the accent whoever holds them, the pointer
 * presses keys, and Map mode rebinds a key to a host key or a gamepad button.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <adwaita.h>

#include "zxsession.h"

/* Toggles visibility: shows the singleton window (creating it on first
 * call), or hides it if already showing. `parent` is the main window. */
void zxs_keyboard_toggle(GtkWindow *parent, zxsession *session);
void zxs_keyboard_show(GtkWindow *parent, zxsession *session);
gboolean zxs_keyboard_visible(void);
