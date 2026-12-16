/*
 * The Win32 Controllers window (F9): the Spectrum case strip, its card switch
 * and both joysticks drawn from the session's layout, the gamepads with their
 * assignments, and Map mode, in a fixed-size floating tool window. Hidden at
 * start.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <windows.h>

#include "zxsession.h"

/* Show / hide (F9). Created on first use, hidden not destroyed after. */
void zx_controllers_window_toggle(HWND parent, zxsession *session);
int  zx_controllers_window_visible(void);

/* The gamepad set or the machine changed: refresh. */
void zx_controllers_window_refresh(void);

/* Map mode is armed: the next host key is a binding, not typing. The main
 * window gives its keys here first; 1 if consumed. */
int zx_controllers_map_key(UINT msg, WPARAM vk, LPARAM lp);
