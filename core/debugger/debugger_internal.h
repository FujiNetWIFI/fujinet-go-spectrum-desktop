/*
 * debugger_internal -- the engine's side of the session glue, the prompt's
 * view of the engine, and what debugger.c shares with vidview.c, basicview.c
 * and prompt.c. Not installed.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef ZX_DEBUGGER_INTERNAL_H
#define ZX_DEBUGGER_INTERNAL_H

#include "zxdebug.h"
#include "symbols.h"
#include "zxmach.h"

#ifdef __cplusplus
extern "C" {
#endif

/* An engine for the running host, with no session: what zxdebug_get() makes
 * for a session, and what the tests make directly. */
zxdebug *zxdebug_create(void);
void zxdebug_free(zxdebug *d);
/* The machine is about to go away (a power cycle, a model change, a stop):
 * resume and unhook, remembering whether a window held the engine. */
void zxdebug_power_down(zxdebug *d);
/* A new machine is up: hook it again if a window held the engine (which
 * stops it at its first instruction). */
void zxdebug_power_up(zxdebug *d);
/* Feed the FujiNet trace from the card's link, from now on. */
void zxdebug_fujinet_install(zxdebug *d);

/* For the prompt (prompt.c). */
symtab *zxdebug_symbols(zxdebug *d);
int zxdebug_eval(zxdebug *d, const char *text, long *out, char *err, int errsz);
void zxdebug_step_n(zxdebug *d, int n);
extern const char *const zxdebug_reg_names[];

/* The host is running a machine (every machine read needs it, under the run
 * lock). */
int zxdebug_running(void);
/* The run lock (zx_host_lock / unlock; no-ops on the host thread). */
void zxdebug_lock(void);
void zxdebug_unlock(void);

/* T-states since power-on (frames x frame length + into this one). */
uint64_t zxdebug_tstates_total(const zxm_timing *t);

/* ---- vidview.c: the video bookkeeping and views (run lock held) ---- */
typedef struct zxdebug_video_state zxdebug_video_state;
zxdebug_video_state *zxdebug_video_new(void);
void zxdebug_video_free(zxdebug_video_state *v);
zxdebug_video_state *zxdebug_video_of(zxdebug *d);
/* A frame finished: FUSE's index picture (320 x 240). */
void zxdebug_video_frame(zxdebug_video_state *v, const uint8_t *indices, int w, int h);
/* A write about to land at screen offset `off` (0-$1AFF of the bank shown). */
void zxdebug_video_write(zxdebug_video_state *v, uint16_t off, uint8_t value, uint8_t old,
                         uint16_t pc, const zxm_timing *t);
/* Attach: forget the logs. */
void zxdebug_video_reset(zxdebug_video_state *v);

/* ---- the prompt's text views (each takes the run lock itself) ---- */
int zxdebug_text_video(zxdebug *d, char *dst, int dstsz);
int zxdebug_text_screen(zxdebug *d, char *dst, int dstsz);
int zxdebug_text_keys(zxdebug *d, char *dst, int dstsz);
int zxdebug_text_ay(zxdebug *d, char *dst, int dstsz);
int zxdebug_text_tape(zxdebug *d, char *dst, int dstsz);
int zxdebug_text_card(zxdebug *d, char *dst, int dstsz);
int zxdebug_text_w5100(zxdebug *d, char *dst, int dstsz);
int zxdebug_text_stack(zxdebug *d, char *dst, int dstsz);
int zxdebug_text_paging(zxdebug *d, char *dst, int dstsz);

/* "ULA", "128K paging", ... for a port, or NULL. */
const char *zxdebug_port_name(uint16_t port);

/* basicview.c: the listing as text (run lock held). */
int zxdebug_basic_text(char *dst, int dstsz);

#ifdef __cplusplus
}
#endif

#endif /* ZX_DEBUGGER_INTERNAL_H */
