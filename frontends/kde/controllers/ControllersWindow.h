/*
 * The Controllers window (F9): the running model's case with the card's
 * buttons and FujiNet | SpectraNet switch, and two Competition Pro joysticks
 * with their interfaces, the gamepads with their assignments, and Map mode for
 * rebinding any control. Hidden at start; a fixed-size floating window.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QWidget>

#include "zxsession.h"

/* Shows the window, or hides it when it is showing. */
void zxControllersToggle(QWidget *parent, zxsession *session);
bool zxControllersVisible();
/* The model or a port type changed, or the session restarted: redraw. */
void zxControllersRefresh();
