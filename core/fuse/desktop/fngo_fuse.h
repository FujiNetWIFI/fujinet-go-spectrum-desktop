/*
 * fngo_fuse.h -- the seam between FUSE's engine and this app's host thread.
 *
 * FUSE (1.10.2, run through its host embedding API, fuse-host.h) calls back
 * into a linked "UI" for the picture, the sound and the wall clock. Those
 * adapters live in core/fuse/desktop/ (ui_desktop.c, sound_desktop.c,
 * timer_desktop.c) and hand everything to the host (core/zx/host.c) through
 * the functions below. Everything here runs on the one thread that owns the
 * engine (FUSE's rule: one owner thread, one session per process).
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef FNGO_FUSE_H
#define FNGO_FUSE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* FUSE's picture: 320 x 240 (the 256 x 192 screen and the border it shows,
 * 32 pixels left and right, 24 top and bottom), one palette index a pixel
 * (0-7 the Spectrum's colours, 8-15 BRIGHT). */
#define FNGO_FUSE_FB_WIDTH  320
#define FNGO_FUSE_FB_HEIGHT 240

/* ---- implemented by the host (core/zx/host.c) ---- */

/* A finished frame (uidisplay_frame_end): `indices` is w * h bytes, rows
 * packed. Copy it before returning. */
void zxhost_fuse_frame(const uint8_t *indices, int w, int h);

/* One emulated frame's sound (sound_lowlevel_frame): `count` int16 samples,
 * interleaved when `channels` is 2, at the rate zxhost_fuse_audio_rate gave. */
void zxhost_fuse_audio(const int16_t *samples, int count, int channels);
int  zxhost_fuse_audio_rate(void);

/* FUSE's diagnostics (errors, warnings, notices) for the log. */
void zxhost_fuse_diagnostic(int level, const char *message);

/* ---- implemented by the adapter ---- */

/* The raw index framebuffer and its size (the debugger's Video tab reads it
 * between turns). */
const uint8_t *fngo_fuse_framebuffer(int *w, int *h);

/* Whether FUSE asked for sound (sound_lowlevel_init succeeded and not ended). */
int fngo_fuse_sound_open(void);

#ifdef __cplusplus
}
#endif

#endif
