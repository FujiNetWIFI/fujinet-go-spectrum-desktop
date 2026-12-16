/*
 * debug.c -- the session's side of the debugger: one engine per session
 * (core/debugger/debugger.c), told when a power cycle takes the machine
 * away and brings a new one up, and fed FujiNet's traffic from the start.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "session_internal.h"
#include "debugger_internal.h"

zxdebug *zxdebug_get(zxsession *sess)
{
    if (!sess)
        return NULL;
    if (!sess->debugger)
        sess->debugger = zxdebug_create();
    return sess->debugger;
}

/* The FujiNet trace is always on: it is cheap, and it is most useful about
 * what happened before anyone thought to look. */
void zxdebug_trace_fujinet(struct zxsession *sess)
{
    zxdebug_fujinet_install(zxdebug_get(sess));
}

void zxdebug_before_power_cycle(struct zxsession *sess)
{
    if (sess->debugger)
        zxdebug_power_down(sess->debugger);
}

void zxdebug_after_power_cycle(struct zxsession *sess)
{
    if (!sess->debugger)
        return;
    zxdebug_power_up(sess->debugger);
}

void zxdebug_destroy(struct zxsession *sess)
{
    zxdebug_free(sess->debugger);
    sess->debugger = NULL;
}
