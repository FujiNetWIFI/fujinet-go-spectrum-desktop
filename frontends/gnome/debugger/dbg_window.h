/*
 * Debugger window for the GNOME frontend.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <adwaita.h>

#include "zxsession.h"

G_BEGIN_DECLS

/* Shows (creating on first use) the debugger window for the session.
 * Showing attaches the debugger engine, which stops the machine. */
void zxs_debugger_show(GtkWindow *parent, zxsession *session);
/* F12: shows it, or hides it (detaching, so the machine runs on). */
void zxs_debugger_toggle(GtkWindow *parent, zxsession *session);

G_END_DECLS
