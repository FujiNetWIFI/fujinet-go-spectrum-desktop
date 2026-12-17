/*
 * host.h -- the emulator host: owns FUSE and the FujiNet card, runs the
 * machine on its own thread at real speed, and publishes video frames and
 * audio for the session layer.
 *
 * FUSE allows one engine session a process, prepared and run on one owner
 * thread, with no restart. So the host's thread is created at the first
 * zx_host_start and lives until zx_host_shutdown: a later start (a power
 * cycle, a model change) re-powers the same engine on the same thread, and
 * zx_host_stop only switches the machine off. Everything that calls FUSE goes
 * through that thread (zx_host_call), except the debugger's reads, which take
 * the run lock instead.
 *
 * Pacing: a whole frame at a time against an absolute deadline ladder at the
 * machine's own rate (50.08 Hz for the 48K, 50.02 Hz for the 128K family),
 * phase-locked one frame per tick to a frontend's display ticks
 * (zx_host_notify_vsync) while they arrive near that rate. While a tape loads
 * with fast loading on, the machine runs flat out.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef ZX_HOST_H
#define ZX_HOST_H

#include <stdbool.h>
#include <stdint.h>

#include "card.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The machines (the session's ZX_MACHINE_* in the same order). */
enum {
    ZXH_MACHINE_16K = 0,
    ZXH_MACHINE_48K,
    ZXH_MACHINE_PLUS,             /* Spectrum+: a 48K in the Plus case */
    ZXH_MACHINE_128K,
    ZXH_MACHINE_PLUS2,
    ZXH_MACHINE_PLUS2A,
    ZXH_MACHINE_PLUS3,
    ZXH_MACHINE_COUNT
};
const char *zx_host_fuse_id(int machine);        /* "48", "plus2a" */
uint8_t     zx_host_card_model(int machine);     /* ZXCARD_MODEL_* */

/* A port's joystick interface. */
enum {
    ZXH_JOY_NONE = 0,
    ZXH_JOY_KEMPSTON,             /* the card's DE9 (or FUSE's, card out) */
    ZXH_JOY_SINCLAIR1,            /* Interface 2 / +2 JOYSTICK 1: keys 6-0 */
    ZXH_JOY_SINCLAIR2,            /* JOYSTICK 2: keys 1-5 */
    ZXH_JOY_CURSOR,               /* Protek/AGF: 5-8 and 0 */
    ZXH_JOY_COUNT
};
#define ZXH_PORTS 2

/* AY stereo. */
enum { ZXH_STEREO_MONO = 0, ZXH_STEREO_ACB, ZXH_STEREO_ABC };

/* Border shown. */
enum { ZXH_BORDER_FULL = 0, ZXH_BORDER_SMALL, ZXH_BORDER_NONE, ZXH_BORDER_COUNT };

#define ZXH_AUDIO_RATE 48000

typedef struct {
    int machine;                  /* ZXH_MACHINE_* */
    bool card;                    /* the FujiNet card in the slot */
    zxcard_opts card_opts;
    bool sound;
    int stereo;                   /* ZXH_STEREO_* */
    int volume_ay, volume_beeper; /* 0-100 (FUSE's settings) */
    bool tape_traps;              /* LOAD/SAVE through FUSE's ROM traps */
    bool fastload;                /* run flat out while a tape plays */
    bool accelerate_loader;       /* FUSE's loader acceleration */
    bool issue2;                  /* the 48K's Issue 2 keyboard */
    int joy[ZXH_PORTS];           /* ZXH_JOY_* per port */
    int border;                   /* ZXH_BORDER_* */
} zx_host_opts_t;

/* Power on with these options. The first call prepares FUSE and starts the
 * host thread; later ones re-power it (power cycle, new model). */
int  zx_host_start(const zx_host_opts_t *opts);
/* Switch the machine off (the thread idles). */
void zx_host_stop(void);
bool zx_host_is_running(void);
/* End of the process: FUSE shuts down and the thread ends. */
void zx_host_shutdown(void);
const char *zx_host_last_error(void);

void zx_host_set_paused(bool paused);
bool zx_host_is_paused(void);

/* Run fn(ctx) on the host thread between frames and wait for it. From the host
 * thread itself it runs at once. Returns fn's result, or -1 if the host isn't
 * up. */
int  zx_host_call(int (*fn)(void *ctx), void *ctx);
/* Queue fn(ctx) for the host thread without waiting: it runs between frames
 * while the machine is powered, not paused and out of reset, one job a frame,
 * oldest first. fn returns nonzero to be asked again at the next frame. A job
 * still queued at a power off or on is dropped: drop(ctx), if set. Returns 0,
 * or -1 if the host isn't up or the queue is full. Any thread. */
int  zx_host_post(int (*fn)(void *ctx), void (*drop)(void *ctx), void *ctx);

/* Soft reset (the reset button), hard reset (power cycle: the card forgets the
 * machine and starts it as its settings say). */
void zx_host_reset(bool hard);
/* The card in or out of the slot, now (a power cycle follows). */
void zx_host_set_card(bool in);
bool zx_host_card(void);

/* ---- video: latest-wins single slot ---- */
int  zx_host_frame_copy(uint32_t *dst, uint64_t *serial_inout);
void zx_host_frame_size(int *w, int *h);
typedef void (*zx_host_frame_cb)(void *ctx);
void zx_host_set_frame_callback(zx_host_frame_cb cb, void *ctx);
uint64_t zx_host_frame_count(void);
typedef struct {
    uint64_t sleeps, late_ns, resyncs;
    long worst_late_ns;
} zx_host_pacing_t;
void zx_host_pacing(zx_host_pacing_t *out);
double zx_host_frame_rate(void);
void zx_host_notify_vsync(int64_t frame_time_ns);
void zx_host_set_border(int border);
/* The palette FUSE's indices map to (16 entries, 0xRRGGBB). */
const uint32_t *zx_host_palette(void);

/* ---- audio: 48 kHz interleaved stereo float ---- */
int  zx_host_audio_copy(float *dst, int max_frames);
void zx_host_audio_reset(void);

/* ---- inputs (any thread; latched at the next frame) ----
 * The keyboard: the 40 keys as the matrix's 8 half-rows of 5 (bit k of row r:
 * 1 = held), r and k as the ROM's KEY-SCAN numbers them (row 0 = CAPS SHIFT,
 * Z, X, C, V at port FEFEh). */
void zx_host_keys_set(const uint8_t rows[8]);
void zx_host_keys_get(uint8_t rows[8]);
void zx_host_release_all(void);
/* A port's joystick: bits 1 << ZXH_JOYBIT_*. */
enum { ZXH_JOYBIT_RIGHT = 0, ZXH_JOYBIT_LEFT, ZXH_JOYBIT_DOWN, ZXH_JOYBIT_UP, ZXH_JOYBIT_FIRE };
void zx_host_joy_set(int port, unsigned bits);
unsigned zx_host_joy_get(int port);
void zx_host_set_joy_type(int port, int type);
/* The card's NMI button. */
void zx_host_card_button(bool down);

/* Typing: queued key taps the host thread plays frame by frame (a tap held a
 * few frames, released a few, as KEY-SCAN needs). A tap is up to three keys
 * held together (e.g. SYMBOL SHIFT + P for "), each a (row << 3 | bit) code,
 * 0xFF for none. */
typedef struct {
    uint8_t keys[3];
    uint8_t gap;                  /* frames of release after it */
} zx_tap_t;
int  zx_host_type(const zx_tap_t *taps, int n);
int  zx_host_type_pending(void);
void zx_host_type_cancel(void);

/* ---- the screen, as text ----
 * The 32 x 24 character cells matched against the 48 BASIC ROM's font and the
 * FujiNet card's (plain or inverse); unmatched cells are '.', blank lines are
 * kept. SpectraNet's 42-column console with sn42. */
int zx_host_screen_text(char *dst, int dstsz, bool sn42);
/* One byte of the CPU's view, as the debugger sees it (no side effects). */
uint8_t zx_host_peek(uint16_t addr);

/* ---- the run lock ----
 * Held by the host thread while it runs a frame. Any other thread that reads
 * or edits the machine holds it around the access. Re-entrant per thread; a
 * no-op on the host thread. Never call zx_host_stop while holding it. */
void zx_host_lock(void);
void zx_host_unlock(void);
void zx_host_park_release(void);
void zx_host_park_reacquire(void);
bool zx_host_on_thread(void);
/* Publish the frame as it stands (the debugger, while parked). */
void zx_host_publish_frame(void);
/* The debugger's frame hook: called on the host thread at every finished frame
 * with FUSE's index framebuffer (320 x 240). NULL removes it. */
typedef void (*zx_host_frame_hook)(void *ctx, const uint8_t *indices, int w, int h);
void zx_host_set_debug_frame_hook(zx_host_frame_hook fn, void *ctx);
/* The debugger holds the machine stopped inside a frame: zx_host_call refuses
 * (returns -1) rather than wait for a resume that only the UI can give. */
void zx_host_set_parked(bool parked);
/* The machine running (ZXH_MACHINE_*), -1 none. Run lock or host thread. */
int zx_host_machine(void);
bool zx_host_parked(void);

#ifdef __cplusplus
}
#endif

#endif /* ZX_HOST_H */
