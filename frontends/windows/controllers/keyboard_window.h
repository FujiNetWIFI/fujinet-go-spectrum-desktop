/*
 * The Win32 Keyboard window (F10): the running model's own keyboard drawn from
 * the session's layout (zxsession_keyboard_layout) -- the rubber keys with
 * their keyword legends on the plate, or the Plus and Amstrad hard keys --
 * in a fixed-size floating tool window. Click and hold presses a key (both
 * of a two-key key); what the machine sees held is lit in the accent. Map mode
 * binds a single key's target. Hidden at start.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <windows.h>

#include "zxsession.h"

/* Show / hide (F10). Created on first use, hidden not destroyed after. */
void zx_keyboard_window_toggle(HWND parent, zxsession *session);
int  zx_keyboard_window_visible(void);

/* The model changed: refresh (rebuilt when next drawn). */
void zx_keyboard_window_refresh(void);

/* Map mode is armed: the next host key is a binding, not typing. The main
 * window gives its keys here first; 1 if consumed. */
int zx_keyboard_map_key(UINT msg, WPARAM vk, LPARAM lp);
