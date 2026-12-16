/*
 * timer_desktop.c -- FUSE's timer backend for FujiNet Go ZX Spectrum.
 *
 * FUSE's speed control (timer/timer.c) sleeps through timer_sleep() until the
 * wall clock catches up with the emulated one when sound is off. Here the
 * host thread (core/zx/host.c) does all the pacing, phase-locked to the
 * display, so FUSE sees a virtual clock that a "sleep" simply advances: its
 * loop never waits and never runs ahead of the host. (FUSE's own null timer
 * does the same for its automation host.)
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "config.h"

#include "timer/timer.h"

static double virtual_time;

double
timer_get_time( void )
{
  return virtual_time;
}

void
timer_sleep( int ms )
{
  virtual_time += ms / 1000.0;
}
