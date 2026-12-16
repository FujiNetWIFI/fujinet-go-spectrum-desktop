/*
 * sound_desktop.c -- FUSE's sound_lowlevel_* for FujiNet Go ZX Spectrum.
 *
 * FUSE synthesises each emulated frame's beeper and AY into int16 samples and
 * hands them to the "low-level" driver. Here that is the host thread
 * (core/zx/host.c), which resamples them into the lock-free ring the SDL
 * audio callback drains. Never blocks: the host paces the machine, not the
 * sound device (FUSE's own drivers pace by blocking on the device).
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "config.h"

#include "sound.h"
#include "fngo_fuse.h"

static int open_now;
static int channels = 1;

int
sound_lowlevel_init( const char *device, int *freqptr, int *stereoptr )
{
  (void)device;
  *freqptr = zxhost_fuse_audio_rate();
  channels = *stereoptr == SOUND_STEREO_AY_NONE ? 1 : 2;
  open_now = 1;
  return 0;
}

void
sound_lowlevel_end( void )
{
  open_now = 0;
}

void
sound_lowlevel_frame( libspectrum_signed_word *data, int len )
{
  if( open_now ) zxhost_fuse_audio( data, len, channels );
}

int
fngo_fuse_sound_open( void )
{
  return open_now;
}
