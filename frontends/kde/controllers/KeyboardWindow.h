/*
 * The Keyboard window (F10): the running model's own keyboard with its
 * legends (the 48K's rubber keys with the plate's extended-mode words, the
 * Spectrum+'s and 128's hard keys, the +2's and +2A/+3's Amstrad keyboards).
 * Click or hold a key to press it; Map rebinds a key's host key. Hidden at
 * start; a fixed-size floating window.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QWidget>

#include "zxsession.h"

/* Shows the window, or hides it when it is showing. */
void zxKeyboardToggle(QWidget *parent, zxsession *session);
bool zxKeyboardVisible();
/* The model changed or the session restarted: redraw for its keyboard. */
void zxKeyboardRefresh();
