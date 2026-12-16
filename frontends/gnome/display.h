/*
 * The emulator display: a GtkWidget that pulls frames from the session on
 * the compositor's own frame clock.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <adwaita.h>

#include "zxsession.h"

#define ZXS_TYPE_DISPLAY (zxs_display_get_type())
G_DECLARE_FINAL_TYPE(ZxsDisplay, zxs_display, ZXS, DISPLAY, GtkWidget)

GtkWidget *zxs_display_new(zxsession *session);
/* The picture's shape, width : height (zxsession_display_aspect: the
 * television's 4:3, or square pixels). */
void zxs_display_set_aspect(ZxsDisplay *self, int num, int den);
void zxs_display_set_smooth(ZxsDisplay *self, gboolean smooth);
