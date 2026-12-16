/*
 * Preferences dialog for the GNOME frontend.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <adwaita.h>

#include "zxsession.h"
#include "window.h"

G_BEGIN_DECLS

/* Shows the preferences dialog. The volume, the aspect, smooth scaling and the
 * key mode apply live; the machine, the card and the host options
 * (FujiNet, audio, gamepads) are read when the machine powers up, so the
 * dialog power-cycles the session on close if one of those changed. */
void zxs_prefs_show(ZxsWindow *parent, zxsession *session,
                    void (*restart)(ZxsWindow *parent));

G_END_DECLS
