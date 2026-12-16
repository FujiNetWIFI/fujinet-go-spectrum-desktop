/*
 * DisplayGlue.h -- what DisplayView.m needs to know about THIS machine: the
 * session's functions, the frame size and the shape of the picture.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <stdatomic.h>

#include "zxsession.h"

#define FN_VIEW      ZxDisplayView
#define FN_SESSION   zxsession
#define FN_FB_W      ZXSESSION_FB_MAX_WIDTH
#define FN_FB_H      ZXSESSION_FB_MAX_HEIGHT
#define FN_INITIAL_W 640
#define FN_INITIAL_H 480

/* The frame is the border setting's size (320x240, 288x216 or 256x192) and
 * may change while the session runs (View > Border): the width is re-read
 * with every new frame. */
#define FN_VARIABLE_WIDTH 1

/* setBorder:squarePixels: (DisplayExtras.inc). */
#define FN_EXTRA_METHODS "DisplayExtras.inc"

/* The picture's width:height, set by setBorder:squarePixels:. */
static _Atomic int s_fn_aspect_num = 4;
static _Atomic int s_fn_aspect_den = 3;

/* The machine's frame rate in millihertz: 50080 for the 48K family, 50021 for
 * the 128K family. The vsync divider uses this, never 60. */
static inline int fn_machine_mhz(FN_SESSION *s) { return zxsession_refresh_rate_mhz(s); }

static inline void fn_notify_vsync(FN_SESSION *s, int64_t ns)
{
    zxsession_notify_vsync(s, ns);
}

/* The newest frame, at the size the session says it is now. */
static inline int fn_pull_frame_w(FN_SESSION *s, uint32_t *dst, int *width, int *lines, uint64_t *serial)
{
    int w = 0, h = 0;
    if (!s) return 0;
    zxsession_frame_size(s, &w, &h);
    if (w <= 0 || h <= 0 || w > FN_FB_W || h > FN_FB_H) return 0;
    if (!zxsession_copy_frame(s, dst, serial)) return 0;
    *width = w;
    *lines = h;
    return 1;
}

/* The shape comes from the "border" and "aspect" settings
 * (zxsession_display_aspect), not from the frame's size or a TV flag. */
static inline double fn_picture_aspect_w(FN_SESSION *s, int width, int lines, BOOL tv)
{
    (void)s; (void)width; (void)lines; (void)tv;
    return (double)atomic_load(&s_fn_aspect_num) / (double)atomic_load(&s_fn_aspect_den);
}
