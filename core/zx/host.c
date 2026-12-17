/*
 * host.c -- see host.h.
 *
 * The frame slot, the audio ring, the deadline ladder and the vsync phase
 * lock are the siblings' (the OSI desktop's host.c): a latest-wins video slot
 * with a serial, a rate-controlled lock-free audio ring, and a lock that
 * refuses tick sources that are not at the machine's own rate. FUSE runs a
 * whole frame a turn (fuse_run_frame).
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* FUSE's config.h first, as in every FUSE source: its headers depend on it. */
#include "config.h"

#include "host.h"
#include "audioring.h"
#include "fngo_fuse.h"
#include "zx_roms.h"
#include "fujizxrom.h"

#include <pthread.h>
#include <sched.h>
#if defined(__APPLE__)
#include <pthread/qos.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/thread_policy.h>
#endif
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* FUSE */
#include "fuse-host.h"
#include "fuse-host-input.h"
#include "fuse-host-settings.h"
#include "keyboard.h"
#include "machine.h"
#include "memory_pages.h"
#include "settings.h"
#include "tape.h"
#include "timer/timer.h"

/* ---- the machines ---- */

static const struct {
    const char *fuse_id;
    uint8_t card_model;
} k_machines[ZXH_MACHINE_COUNT] = {
    {"16", ZXCARD_MODEL_48K},
    {"48", ZXCARD_MODEL_48K},
    {"48", ZXCARD_MODEL_48K},             /* Spectrum+ */
    {"128", ZXCARD_MODEL_128K},
    {"plus2", ZXCARD_MODEL_128K},
    {"plus2a", ZXCARD_MODEL_PLUS3},
    {"plus3", ZXCARD_MODEL_PLUS3},
};

const char *zx_host_fuse_id(int machine)
{
    return machine >= 0 && machine < ZXH_MACHINE_COUNT ? k_machines[machine].fuse_id : "48";
}

uint8_t zx_host_card_model(int machine)
{
    return machine >= 0 && machine < ZXH_MACHINE_COUNT ? k_machines[machine].card_model
                                                        : ZXCARD_MODEL_48K;
}

/* ---- state ---- */

static zx_host_opts_t s_opts;            /* host thread's copy */
static pthread_t s_thread;
static atomic_bool s_thread_up;          /* the thread exists */
static atomic_bool s_quit;
static atomic_bool s_powered;            /* the machine is on */
static atomic_bool s_running;            /* zx_host_start succeeded */
static atomic_bool s_paused;
static char s_error[256];
static long s_frame_ns = 19968000;
static double s_frame_hz;
static zx_host_pacing_t s_pacing;
static atomic_uint_fast64_t s_frames;
static _Thread_local int t_on_thread;

/* inputs, written by any thread, latched by the host thread at each frame */
static pthread_mutex_t s_in_lock = PTHREAD_MUTEX_INITIALIZER;
static uint8_t s_keys[8];               /* the sources' matrix */
static uint8_t s_keys_seen[8];          /* what FUSE holds now */
static unsigned s_joy[ZXH_PORTS];
static unsigned s_joy_seen[ZXH_PORTS];  /* FUSE side */
static int s_joy_type[ZXH_PORTS];
static atomic_bool s_types_changed;

/* typing */
#define TAP_QUEUE 8192
#define TAP_HOLD  3
static zx_tap_t s_taps[TAP_QUEUE];
static unsigned s_tap_head, s_tap_tail;  /* under s_in_lock */
static int s_tap_phase;                  /* host thread: frames left down (>0) or up (<0) */
static zx_tap_t s_tap_now;
static bool s_tap_down;

/* ---- the run lock ---- */

static pthread_mutex_t s_run_lock = PTHREAD_MUTEX_INITIALIZER;
static atomic_int s_lock_waiters;
static _Thread_local int t_lock_depth;

void zx_host_lock(void)
{
    if (t_lock_depth++ == 0)
    {
        atomic_fetch_add(&s_lock_waiters, 1);
        pthread_mutex_lock(&s_run_lock);
        atomic_fetch_sub(&s_lock_waiters, 1);
    }
}

void zx_host_unlock(void)
{
    if (t_lock_depth > 0 && --t_lock_depth == 0)
        pthread_mutex_unlock(&s_run_lock);
}

void zx_host_park_release(void)
{
    pthread_mutex_unlock(&s_run_lock);
}

void zx_host_park_reacquire(void)
{
    pthread_mutex_lock(&s_run_lock);
}

bool zx_host_on_thread(void)
{
    return t_on_thread != 0;
}

static void run_lock_take(void)
{
    for (int i = 0; i < 2000 && atomic_load(&s_lock_waiters) > 0; i++)
    {
        if (i < 50)
            sched_yield();
        else
        {
            struct timespec ts = {0, 50000L};
            nanosleep(&ts, NULL);
        }
    }
    pthread_mutex_lock(&s_run_lock);
}

/* ---- calls onto the host thread ---- */

static atomic_bool s_parked;             /* the debugger holds the machine */

static pthread_mutex_t s_call_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_call_cond = PTHREAD_COND_INITIALIZER;

/* One call in flight, its result and its completion its own: a caller never
 * reads another call's (a shared "last done" counter lost a completion when
 * two callers' calls both finished before the first one woke). */
typedef struct {
    int (*fn)(void *);
    void *ctx;
    int result;
    bool done;
} host_call_t;
static host_call_t *s_call;

int zx_host_call(int (*fn)(void *ctx), void *ctx)
{
    host_call_t call = {fn, ctx, -1, false};
    if (t_on_thread)
        return fn(ctx);
    if (!atomic_load(&s_thread_up) || atomic_load(&s_parked))
        return -1;
    pthread_mutex_lock(&s_call_lock);
    while (s_call && atomic_load(&s_thread_up))
        pthread_cond_wait(&s_call_cond, &s_call_lock);
    if (!atomic_load(&s_thread_up))
    {
        pthread_mutex_unlock(&s_call_lock);
        return -1;
    }
    s_call = &call;
    while (!call.done && atomic_load(&s_thread_up))
        pthread_cond_wait(&s_call_cond, &s_call_lock);
    if (!call.done && s_call == &call)
        s_call = NULL;                   /* the thread went away: withdraw it */
    pthread_mutex_unlock(&s_call_lock);
    return call.done ? call.result : -1;
}

static void take_calls(void)
{
    pthread_mutex_lock(&s_call_lock);
    if (s_call)
    {
        host_call_t *call = s_call;
        pthread_mutex_unlock(&s_call_lock);
        const int r = call->fn(call->ctx);
        pthread_mutex_lock(&s_call_lock);
        call->result = r;
        call->done = true;
        s_call = NULL;
        pthread_cond_broadcast(&s_call_cond);
    }
    pthread_mutex_unlock(&s_call_lock);
}

/* ---- jobs posted onto the host thread (no wait) ---- */

typedef struct {
    int (*fn)(void *);
    void (*drop)(void *);
    void *ctx;
} host_post_t;

#define HOST_POSTS 4
static pthread_mutex_t s_post_lock = PTHREAD_MUTEX_INITIALIZER;
static host_post_t s_posts[HOST_POSTS];
static int s_nposts;

int zx_host_post(int (*fn)(void *ctx), void (*drop)(void *ctx), void *ctx)
{
    int rc = -1;
    if (!fn || !atomic_load(&s_thread_up))
        return -1;
    pthread_mutex_lock(&s_post_lock);
    if (s_nposts < HOST_POSTS)
    {
        s_posts[s_nposts].fn = fn;
        s_posts[s_nposts].drop = drop;
        s_posts[s_nposts].ctx = ctx;
        s_nposts++;
        rc = 0;
    }
    pthread_mutex_unlock(&s_post_lock);
    return rc;
}

/* The oldest job; one that asks again goes back to the front. */
static void take_posts(void)
{
    host_post_t p;
    pthread_mutex_lock(&s_post_lock);
    if (s_nposts == 0)
    {
        pthread_mutex_unlock(&s_post_lock);
        return;
    }
    p = s_posts[0];
    s_nposts--;
    memmove(s_posts, s_posts + 1, (size_t)s_nposts * sizeof *s_posts);
    pthread_mutex_unlock(&s_post_lock);
    if (p.fn(p.ctx) == 0)
        return;
    pthread_mutex_lock(&s_post_lock);
    if (s_nposts < HOST_POSTS)
    {
        memmove(s_posts + 1, s_posts, (size_t)s_nposts * sizeof *s_posts);
        s_posts[0] = p;
        s_nposts++;
        p.fn = NULL;
    }
    pthread_mutex_unlock(&s_post_lock);
    if (p.fn && p.drop)
        p.drop(p.ctx);
}

static void drop_posts(void)
{
    host_post_t gone[HOST_POSTS];
    int n;
    pthread_mutex_lock(&s_post_lock);
    n = s_nposts;
    memcpy(gone, s_posts, (size_t)n * sizeof *gone);
    s_nposts = 0;
    pthread_mutex_unlock(&s_post_lock);
    for (int i = 0; i < n; i++)
        if (gone[i].drop)
            gone[i].drop(gone[i].ctx);
}

/* ---- frame slot ---- */

#define FB_MAX_W FNGO_FUSE_FB_WIDTH
#define FB_MAX_H FNGO_FUSE_FB_HEIGHT

static pthread_mutex_t s_frame_lock = PTHREAD_MUTEX_INITIALIZER;
static uint32_t s_frame[FB_MAX_W * FB_MAX_H];
static int s_frame_w = FB_MAX_W, s_frame_h = FB_MAX_H;
static uint64_t s_frame_serial;
static atomic_int s_border = ZXH_BORDER_FULL;

static pthread_mutex_t s_cb_lock = PTHREAD_MUTEX_INITIALIZER;
static zx_host_frame_cb s_frame_cb;
static void *s_frame_cb_ctx;

/* FUSE's own colours (its GTK and SDL frontends): 0xC0 for the normal
 * intensity, 0xFF for BRIGHT. */
static const uint32_t k_palette[16] = {
    0x000000, 0x0000C0, 0xC00000, 0xC000C0, 0x00C000, 0x00C0C0, 0xC0C000, 0xC0C0C0,
    0x000000, 0x0000FF, 0xFF0000, 0xFF00FF, 0x00FF00, 0x00FFFF, 0xFFFF00, 0xFFFFFF,
};

const uint32_t *zx_host_palette(void)
{
    return k_palette;
}

static void border_rect(int border, int *x0, int *y0, int *w, int *h)
{
    switch (border)
    {
    case ZXH_BORDER_SMALL:
        *x0 = 16; *y0 = 12; *w = 288; *h = 216;
        break;
    case ZXH_BORDER_NONE:
        *x0 = 32; *y0 = 24; *w = 256; *h = 192;
        break;
    default:
        *x0 = 0; *y0 = 0; *w = FB_MAX_W; *h = FB_MAX_H;
        break;
    }
}

void zx_host_set_border(int border)
{
    if (border < 0 || border >= ZXH_BORDER_COUNT)
        border = ZXH_BORDER_FULL;
    atomic_store(&s_border, border);
    pthread_mutex_lock(&s_frame_lock);
    s_frame_serial++;                     /* next publish redraws */
    pthread_mutex_unlock(&s_frame_lock);
}

void zx_host_set_frame_callback(zx_host_frame_cb cb, void *ctx)
{
    pthread_mutex_lock(&s_cb_lock);
    s_frame_cb = cb;
    s_frame_cb_ctx = ctx;
    pthread_mutex_unlock(&s_cb_lock);
}

/* A frame identical to the one in the slot is not a new frame: BASIC at a
 * prompt does not move, so without this the frontends would copy, upload and
 * draw the same picture fifty times a second. */
static void frame_publish_indices(const uint8_t *idx, int iw, int ih)
{
    static uint32_t fb[FB_MAX_W * FB_MAX_H];
    int x0, y0, w, h;
    border_rect(atomic_load(&s_border), &x0, &y0, &w, &h);
    if (iw < x0 + w || ih < y0 + h)
        return;
    for (int y = 0; y < h; y++)
    {
        const uint8_t *src = idx + (size_t)(y0 + y) * (size_t)iw + x0;
        uint32_t *dst = fb + (size_t)y * (size_t)w;
        for (int x = 0; x < w; x++)
            dst[x] = k_palette[src[x] & 15];
    }
    const size_t bytes = (size_t)w * (size_t)h * 4;
    pthread_mutex_lock(&s_frame_lock);
    if (s_frame_serial != 0 && s_frame_w == w && s_frame_h == h &&
        memcmp(s_frame, fb, bytes) == 0)
    {
        pthread_mutex_unlock(&s_frame_lock);
        return;
    }
    memcpy(s_frame, fb, bytes);
    s_frame_w = w;
    s_frame_h = h;
    s_frame_serial++;
    pthread_mutex_unlock(&s_frame_lock);

    pthread_mutex_lock(&s_cb_lock);
    if (s_frame_cb)
        s_frame_cb(s_frame_cb_ctx);
    pthread_mutex_unlock(&s_cb_lock);
}

static zx_host_frame_hook s_dbg_frame;
static void *s_dbg_frame_ctx;

void zx_host_set_debug_frame_hook(zx_host_frame_hook fn, void *ctx)
{
    s_dbg_frame_ctx = ctx;
    s_dbg_frame = fn;
}

void zx_host_set_parked(bool parked)
{
    atomic_store(&s_parked, parked);
}

bool zx_host_parked(void)
{
    return atomic_load(&s_parked);
}

int zx_host_machine(void)
{
    if (!atomic_load(&s_thread_up) || s_opts.machine < 0)
        return -1;
    /* FUSE's own: a snapshot can switch it (the Spectrum+ is a 48K inside) */
    if (machine_current)
        switch (machine_current->machine)
        {
        case LIBSPECTRUM_MACHINE_16: return ZXH_MACHINE_16K;
        case LIBSPECTRUM_MACHINE_48:
            return s_opts.machine == ZXH_MACHINE_PLUS ? ZXH_MACHINE_PLUS : ZXH_MACHINE_48K;
        case LIBSPECTRUM_MACHINE_128: return ZXH_MACHINE_128K;
        case LIBSPECTRUM_MACHINE_PLUS2: return ZXH_MACHINE_PLUS2;
        case LIBSPECTRUM_MACHINE_PLUS2A: return ZXH_MACHINE_PLUS2A;
        case LIBSPECTRUM_MACHINE_PLUS3: return ZXH_MACHINE_PLUS3;
        default: break;
        }
    return s_opts.machine;
}

void zxhost_fuse_frame(const uint8_t *indices, int w, int h)
{
    atomic_fetch_add(&s_frames, 1);
    if (s_dbg_frame)
        s_dbg_frame(s_dbg_frame_ctx, indices, w, h);
    frame_publish_indices(indices, w, h);
}

void zx_host_publish_frame(void)
{
    int w, h;
    const uint8_t *fb = fngo_fuse_framebuffer(&w, &h);
    if (fb)
        frame_publish_indices(fb, w, h);
}

int zx_host_frame_copy(uint32_t *dst, uint64_t *serial_inout)
{
    int changed;
    pthread_mutex_lock(&s_frame_lock);
    changed = (*serial_inout != s_frame_serial);
    if (changed)
    {
        memcpy(dst, s_frame, (size_t)s_frame_w * (size_t)s_frame_h * 4);
        *serial_inout = s_frame_serial;
    }
    pthread_mutex_unlock(&s_frame_lock);
    return changed;
}

void zx_host_frame_size(int *w, int *h)
{
    int x0, y0;
    border_rect(atomic_load(&s_border), &x0, &y0, w, h);
}

uint64_t zx_host_frame_count(void)
{
    return atomic_load(&s_frames);
}

double zx_host_frame_rate(void)
{
    return atomic_load(&s_running) ? s_frame_hz : 0.0;
}

/* ---- audio ring ---- */

#define RING_TARGET_FRAMES    (ZXH_AUDIO_RATE / 30)
#define RING_EMERGENCY_FRAMES (ZXH_AUDIO_RATE / 4)

static audioring s_ring;

int zx_host_audio_copy(float *dst, int max_frames)
{
    return audioring_pull(&s_ring, dst, max_frames, RING_TARGET_FRAMES, RING_EMERGENCY_FRAMES);
}

void zx_host_audio_reset(void)
{
    audioring_flush(&s_ring);
}

int zxhost_fuse_audio_rate(void)
{
    return ZXH_AUDIO_RATE;
}

void zxhost_fuse_audio(const int16_t *samples, int count, int channels)
{
    static float buf[2 * 4096];
    int frames = channels == 2 ? count / 2 : count;
    if (frames > 4096)
        frames = 4096;
    for (int i = 0; i < frames; i++)
    {
        float l, r;
        if (channels == 2)
        {
            l = samples[2 * i] / 32768.0f;
            r = samples[2 * i + 1] / 32768.0f;
        }
        else
            l = r = samples[i] / 32768.0f;
        buf[2 * i] = l;
        buf[2 * i + 1] = r;
    }
    audioring_push(&s_ring, buf, frames, RING_TARGET_FRAMES);
}

void zxhost_fuse_diagnostic(int level, const char *message)
{
    fprintf(stderr, "fuse: %s%s\n", level >= 2 ? "error: " : "", message);
}

static void diagnostic(void *ctx, fuse_diagnostic_level level, const char *message)
{
    (void)ctx;
    zxhost_fuse_diagnostic((int)level, message);
}

/* ---- ROMs from memory ---- */

static int acquire_rom(void *ctx, const char *name, fuse_host_rom *rom)
{
    (void)ctx;
    for (const zx_rom_entry *e = zx_roms; e->name; e++)
        if (strcmp(e->name, name) == 0)
        {
            rom->data = e->data;
            rom->length = e->size;
            rom->custom = 0;
            rom->context = NULL;
            rom->release = NULL;
            return 0;
        }
    fprintf(stderr, "fuse: no built-in ROM \"%s\"\n", name);
    return 1;
}

/* ---- inputs ---- */

/* The matrix: half-row r, bit k (KEY-SCAN's order) to FUSE's key. */
static const keyboard_key_name k_matrix[8][5] = {
    {KEYBOARD_Caps, KEYBOARD_z, KEYBOARD_x, KEYBOARD_c, KEYBOARD_v},
    {KEYBOARD_a, KEYBOARD_s, KEYBOARD_d, KEYBOARD_f, KEYBOARD_g},
    {KEYBOARD_q, KEYBOARD_w, KEYBOARD_e, KEYBOARD_r, KEYBOARD_t},
    {KEYBOARD_1, KEYBOARD_2, KEYBOARD_3, KEYBOARD_4, KEYBOARD_5},
    {KEYBOARD_0, KEYBOARD_9, KEYBOARD_8, KEYBOARD_7, KEYBOARD_6},
    {KEYBOARD_p, KEYBOARD_o, KEYBOARD_i, KEYBOARD_u, KEYBOARD_y},
    {KEYBOARD_Enter, KEYBOARD_l, KEYBOARD_k, KEYBOARD_j, KEYBOARD_h},
    {KEYBOARD_space, KEYBOARD_Symbol, KEYBOARD_m, KEYBOARD_n, KEYBOARD_b},
};

void zx_host_keys_set(const uint8_t rows[8])
{
    pthread_mutex_lock(&s_in_lock);
    for (int r = 0; r < 8; r++)
        s_keys[r] = rows[r] & 0x1F;
    pthread_mutex_unlock(&s_in_lock);
}

void zx_host_keys_get(uint8_t rows[8])
{
    pthread_mutex_lock(&s_in_lock);
    memcpy(rows, s_keys_seen, 8);
    pthread_mutex_unlock(&s_in_lock);
}

void zx_host_release_all(void)
{
    pthread_mutex_lock(&s_in_lock);
    memset(s_keys, 0, sizeof s_keys);
    memset(s_joy, 0, sizeof s_joy);
    pthread_mutex_unlock(&s_in_lock);
}

void zx_host_joy_set(int port, unsigned bits)
{
    if (port < 0 || port >= ZXH_PORTS)
        return;
    pthread_mutex_lock(&s_in_lock);
    s_joy[port] = bits & 0x1F;
    pthread_mutex_unlock(&s_in_lock);
}

unsigned zx_host_joy_get(int port)
{
    unsigned v = 0;
    if (port < 0 || port >= ZXH_PORTS)
        return 0;
    pthread_mutex_lock(&s_in_lock);
    v = s_joy[port];
    pthread_mutex_unlock(&s_in_lock);
    return v;
}

void zx_host_set_joy_type(int port, int type)
{
    if (port < 0 || port >= ZXH_PORTS || type < 0 || type >= ZXH_JOY_COUNT)
        return;
    pthread_mutex_lock(&s_in_lock);
    s_joy_type[port] = type;
    pthread_mutex_unlock(&s_in_lock);
    atomic_store(&s_types_changed, true);
}

void zx_host_card_button(bool down)
{
    zxcard_set_button(down);
}

int zx_host_type(const zx_tap_t *taps, int n)
{
    int done = 0;
    pthread_mutex_lock(&s_in_lock);
    for (; done < n; done++)
    {
        unsigned next = (s_tap_tail + 1) % TAP_QUEUE;
        if (next == s_tap_head)
            break;
        s_taps[s_tap_tail] = taps[done];
        s_tap_tail = next;
    }
    pthread_mutex_unlock(&s_in_lock);
    return done;
}

int zx_host_type_pending(void)
{
    int n;
    pthread_mutex_lock(&s_in_lock);
    n = (int)((s_tap_tail + TAP_QUEUE - s_tap_head) % TAP_QUEUE) + (s_tap_down ? 1 : 0);
    pthread_mutex_unlock(&s_in_lock);
    return n;
}

void zx_host_type_cancel(void)
{
    pthread_mutex_lock(&s_in_lock);
    s_tap_head = s_tap_tail = 0;
    pthread_mutex_unlock(&s_in_lock);
}

/* FUSE's joystick type for a port's interface, the card taking Kempston. */
static joystick_type_t fuse_joy_type(int type)
{
    switch (type)
    {
    case ZXH_JOY_KEMPSTON:  return zxcard_attached() ? JOYSTICK_TYPE_NONE : JOYSTICK_TYPE_KEMPSTON;
    case ZXH_JOY_SINCLAIR1: return JOYSTICK_TYPE_SINCLAIR_1;
    case ZXH_JOY_SINCLAIR2: return JOYSTICK_TYPE_SINCLAIR_2;
    case ZXH_JOY_CURSOR:    return JOYSTICK_TYPE_CURSOR;
    default:                return JOYSTICK_TYPE_NONE;
    }
}

static void apply_settings_locked(const zx_host_opts_t *o, bool allow_reset);

/* Host thread, before each frame: what the sources hold, into FUSE and the card. */
static void inputs_take(void)
{
    uint8_t keys[8];
    unsigned joy[ZXH_PORTS];
    int types[ZXH_PORTS];

    if (atomic_exchange(&s_types_changed, false))
    {
        pthread_mutex_lock(&s_in_lock);
        memcpy(s_opts.joy, s_joy_type, sizeof s_opts.joy);
        pthread_mutex_unlock(&s_in_lock);
        apply_settings_locked(&s_opts, false);
    }

    pthread_mutex_lock(&s_in_lock);
    memcpy(keys, s_keys, 8);
    memcpy(joy, s_joy, sizeof joy);
    memcpy(types, s_joy_type, sizeof types);

    /* typing: one tap at a time, held a few frames, then released */
    if (s_tap_phase > 0)
    {
        if (--s_tap_phase == 0)
        {
            s_tap_down = false;
            s_tap_phase = -(int)(s_tap_now.gap ? s_tap_now.gap : 2);
        }
    }
    else if (s_tap_phase < 0)
        s_tap_phase++;
    if (s_tap_phase == 0 && s_tap_head != s_tap_tail)
    {
        s_tap_now = s_taps[s_tap_head];
        s_tap_head = (s_tap_head + 1) % TAP_QUEUE;
        s_tap_down = true;
        s_tap_phase = TAP_HOLD;
    }
    if (s_tap_down)
        for (int i = 0; i < 3; i++)
            if (s_tap_now.keys[i] != 0xFF)
                keys[(s_tap_now.keys[i] >> 3) & 7] |= (uint8_t)(1u << (s_tap_now.keys[i] & 7));
    pthread_mutex_unlock(&s_in_lock);

    for (int r = 0; r < 8; r++)
    {
        uint8_t diff = (uint8_t)(keys[r] ^ s_keys_seen[r]);
        for (int k = 0; k < 5; k++)
            if (diff & (1u << k))
            {
                if (keys[r] & (1u << k))
                    keyboard_press(k_matrix[r][k]);
                else
                    keyboard_release(k_matrix[r][k]);
            }
    }
    pthread_mutex_lock(&s_in_lock);
    memcpy(s_keys_seen, keys, 8);
    pthread_mutex_unlock(&s_in_lock);

    /* the joysticks: the card's Kempston, FUSE's interfaces for the rest */
    uint8_t card_bits = 0;
    for (int p = 0; p < ZXH_PORTS; p++)
    {
        if (types[p] == ZXH_JOY_KEMPSTON && zxcard_attached())
        {
            card_bits |= (uint8_t)joy[p];
            joy[p] = 0;
        }
        unsigned diff = joy[p] ^ s_joy_seen[p];
        static const fuse_host_joystick_button k_btn[5] = {
            FUSE_HOST_JOYSTICK_RIGHT, FUSE_HOST_JOYSTICK_LEFT, FUSE_HOST_JOYSTICK_DOWN,
            FUSE_HOST_JOYSTICK_UP, FUSE_HOST_JOYSTICK_FIRE};
        for (int b = 0; b < 5; b++)
            if (diff & (1u << b))
                fuse_host_joystick_event(p == 0 ? FUSE_HOST_JOYSTICK_1 : FUSE_HOST_JOYSTICK_2,
                                         k_btn[b], (joy[p] >> b) & 1);
        s_joy_seen[p] = joy[p];
    }
    zxcard_set_joystick(card_bits);
}

/* ---- the screen, as text ---- */

static uint8_t screen_byte(int offset)
{
    int bank = memory_current_screen;
    memory_page *pg = &memory_map_ram[bank * MEMORY_PAGES_IN_16K + (offset >> MEMORY_PAGE_SIZE_LOGARITHM)];
    return pg->page ? pg->page[offset & MEMORY_PAGE_SIZE_MASK] : 0;
}

static int match_glyph(const uint8_t cell[8], const uint8_t *font, int count)
{
    for (int g = 0; g < count; g++)
    {
        const uint8_t *p = font + g * 8;
        if (memcmp(cell, p, 8) == 0)
            return g;
        bool inv = true;
        for (int k = 0; k < 8 && inv; k++)
            inv = cell[k] == (uint8_t)~p[k];
        if (inv)
            return g;
    }
    return -1;
}

/* A font in an image, found by its first two characters: a blank, then '!' */
static const uint8_t *find_font(const uint8_t *image, unsigned size, const uint8_t mark[16])
{
    for (unsigned i = 0; i + 16 < size; i++)
        if (memcmp(image + i, mark, 16) == 0)
            return image + i;
    return NULL;
}

static const uint8_t *sn_font(void)
{
    static const uint8_t *found;
    static bool looked;
    static const uint8_t mark[16] = {0, 0, 0, 0, 0, 0, 0, 0,
                                     0x20, 0x20, 0x20, 0x20, 0x20, 0x00, 0x20, 0x00};
    if (!looked)
    {
        looked = true;
        found = find_font(zx_card_spectranet_image, zx_card_spectranet_image_size, mark);
    }
    return found;
}

/* CONFIG's own font, the Namco one (fujinet-config #428), in its image */
static const uint8_t *config_font(void)
{
    static const uint8_t *found;
    static bool looked;
    static const uint8_t mark[16] = {0, 0, 0, 0, 0, 0, 0, 0,
                                     0x18, 0x18, 0x18, 0x18, 0x00, 0x18, 0x18, 0x00};
    if (!looked)
    {
        looked = true;
        found = find_font(zx_card_config_image, zx_card_config_image_size, mark);
    }
    return found;
}

static int screen_text_locked(char *dst, int dstsz, bool sn42)
{
    const uint8_t *rom_font = zx_roms[0].data + 0x3D00;      /* 48.rom */
    const uint8_t *card_font = zx_fujinet_rom + 0x1000;       /* the card ROM's page 1 (2000h in the window) */
    int n = 0;
    if (dstsz <= 0)
        return 0;
    for (int row = 0; row < 24; row++)
    {
        char line[64];
        int len = 0;
        if (sn42)
        {
            const uint8_t *font = sn_font();
            for (int col = 0; col < 42 && font; col++)
            {
                uint8_t cell[8];
                int x = col * 6;
                for (int k = 0; k < 8; k++)
                {
                    int y = row * 8 + k;
                    int base = ((y & 0xC0) << 5) | ((y & 7) << 8) | ((y & 0x38) << 2);
                    unsigned v = ((unsigned)screen_byte(base + (x >> 3)) << 8) |
                                 screen_byte(base + ((x >> 3) + 1 < 32 ? (x >> 3) + 1 : 31));
                    cell[k] = (uint8_t)(((v << (x & 7)) >> 8) & 0xFC);
                }
                char ch = '.';
                for (int g = 0; g < 0x7F - 0x20; g++)
                {
                    bool same = true, inv = true;
                    for (int k = 0; k < 8; k++)
                    {
                        uint8_t f = font[g * 8 + k] & 0xF8;
                        same = same && ((cell[k] & 0xF8) == f);
                        inv = inv && ((cell[k] ^ 0xF8) & 0xF8) == f;
                    }
                    if (same || inv)
                    {
                        ch = (char)(0x20 + g);
                        break;
                    }
                }
                line[len++] = ch;
            }
        }
        else
            for (int col = 0; col < 32; col++)
            {
                uint8_t cell[8];
                for (int k = 0; k < 8; k++)
                {
                    int y = row * 8 + k;
                    cell[k] = screen_byte(((y & 0xC0) << 5) | ((y & 7) << 8) | ((y & 0x38) << 2) | col);
                }
                int g = match_glyph(cell, rom_font, 96);
                if (g < 0)
                    g = match_glyph(cell, card_font, 96);
                if (g < 0 && config_font())
                    g = match_glyph(cell, config_font(), 96);
                line[len++] = g < 0 ? '.' : g == 0x5F ? 'c' : (char)(0x20 + g);
            }
        while (len > 0 && line[len - 1] == ' ')
            len--;
        for (int i = 0; i < len && n < dstsz - 2; i++)
            dst[n++] = line[i];
        if (n < dstsz - 1)
            dst[n++] = '\n';
    }
    dst[n] = '\0';
    return n;
}

int zx_host_screen_text(char *dst, int dstsz, bool sn42)
{
    int n;
    zx_host_lock();
    n = screen_text_locked(dst, dstsz, sn42);
    zx_host_unlock();
    return n;
}

uint8_t zx_host_peek(uint16_t addr)
{
    if (addr < 0x4000 && zxcard_paged())
    {
        int v = fngo_card_read_maybe(addr);
        if (v >= 0)
            return (uint8_t)v;
    }
    memory_page *pg = &memory_map_read[addr >> MEMORY_PAGE_SIZE_LOGARITHM];
    return pg->page ? pg->page[addr & MEMORY_PAGE_SIZE_MASK] : 0xFF;
}

/* ---- settings into FUSE ---- */

static void apply_settings_locked(const zx_host_opts_t *o, bool allow_reset)
{
    settings_info *s = NULL;
    if (fuse_host_copy_settings(&s) != FUSE_HOST_OPERATION_OK || !s)
        return;
    settings_set_string(&s->start_machine, zx_host_fuse_id(o->machine));
    s->sound = o->sound ? 1 : 0;
    settings_set_string(&s->stereo_ay, o->stereo == ZXH_STEREO_ACB ? "ACB"
                                       : o->stereo == ZXH_STEREO_ABC ? "ABC" : "None");
    s->volume_ay = o->volume_ay;
    s->volume_beeper = o->volume_beeper;
    s->tape_traps = o->tape_traps ? 1 : 0;
    s->fastload = o->fastload ? 1 : 0;
    s->accelerate_loader = o->accelerate_loader ? 1 : 0;
    s->issue2 = o->issue2 ? 1 : 0;
    s->auto_load = 1;
    s->joy_kempston = (!zxcard_attached() &&
                       (o->joy[0] == ZXH_JOY_KEMPSTON || o->joy[1] == ZXH_JOY_KEMPSTON)) ? 1 : 0;
    /* the card answers FBh as the ZX Printer and is the SpectraNet */
    s->zxprinter = 0;
    s->printer = 0;
    s->spectranet = 0;
    s->frame_rate = 1;
    fuse_host_operation_result r = fuse_host_apply_settings(s, allow_reset ? 1 : 0);
    if (r != FUSE_HOST_OPERATION_OK && !(r == FUSE_HOST_OPERATION_NEEDS_RESET && !allow_reset))
        fprintf(stderr, "fuse: settings not applied (%d)\n", (int)r);
    fuse_host_free_settings(s);

    /* The interfaces behind FUSE's two joystick inputs are startup settings
     * to its settings batch, but joystick.c reads them at each press: set
     * them in place (owner thread, between turns). */
    settings_current.joystick_1_output = (int)fuse_joy_type(o->joy[0]);
    settings_current.joystick_2_output = (int)fuse_joy_type(o->joy[1]);
    settings_current.joystick_keyboard_output = JOYSTICK_TYPE_NONE;
}

/* ---- vsync phase lock ---- */

static pthread_mutex_t s_vs_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_vs_cond = PTHREAD_COND_INITIALIZER;
static uint64_t s_vs_count;
static int64_t s_vs_seen_ns;
static int64_t s_vs_period_ns;

#define VS_STALE_NS 250000000LL

static int64_t mono_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000000LL + t.tv_nsec;
}

void zx_host_notify_vsync(int64_t frame_time_ns)
{
    int64_t now = mono_ns();
    pthread_mutex_lock(&s_vs_lock);
    if (frame_time_ns != 0)
    {
        int64_t dt = now - s_vs_seen_ns;
        if (s_vs_seen_ns == 0 || dt <= 0 || dt > VS_STALE_NS)
            s_vs_period_ns = 0;
        else if (s_vs_period_ns == 0)
            s_vs_period_ns = dt;
        else
            s_vs_period_ns += (dt - s_vs_period_ns) / 8;
        s_vs_seen_ns = now;
    }
    s_vs_count++;
    pthread_cond_signal(&s_vs_cond);
    pthread_mutex_unlock(&s_vs_lock);
}

static int vsync_usable(long frame_ns)
{
    int ok;
    pthread_mutex_lock(&s_vs_lock);
    ok = s_vs_seen_ns != 0 && (mono_ns() - s_vs_seen_ns) < VS_STALE_NS &&
         s_vs_period_ns > (int64_t)frame_ns * 92 / 100 &&
         s_vs_period_ns < (int64_t)frame_ns * 108 / 100;
    pthread_mutex_unlock(&s_vs_lock);
    return ok;
}

static void add_ns(struct timespec *t, long ns)
{
    t->tv_nsec += ns;
    while (t->tv_nsec >= 1000000000L)
    {
        t->tv_nsec -= 1000000000L;
        t->tv_sec += 1;
    }
}

#if defined(__APPLE__)
static mach_timebase_info_data_t s_tb;

static uint64_t ns_to_mach(uint64_t ns)
{
    if (s_tb.denom == 0)
        mach_timebase_info(&s_tb);
    return ns * s_tb.denom / s_tb.numer;
}

static void apple_realtime_begin(long frame_ns)
{
    thread_time_constraint_policy_data_t p;
    p.period = (uint32_t)ns_to_mach((uint64_t)frame_ns);
    p.computation = (uint32_t)ns_to_mach(5000000ULL);
    p.constraint = (uint32_t)ns_to_mach((uint64_t)frame_ns);
    p.preemptible = 1;
    mach_port_t self = mach_thread_self();
    thread_policy_set(self, THREAD_TIME_CONSTRAINT_POLICY, (thread_policy_t)&p,
                      THREAD_TIME_CONSTRAINT_POLICY_COUNT);
    mach_port_deallocate(mach_task_self(), self);
}
#endif

static long ts_diff_ns(const struct timespec *a, const struct timespec *b)
{
    return (long)((a->tv_sec - b->tv_sec) * 1000000000L + (a->tv_nsec - b->tv_nsec));
}

/* clock_nanosleep(TIMER_ABSTIME) is a no-op under mingw/Wine and Darwin has
 * none: both take a relative sleep. */
static void sleep_until(const struct timespec *next, const struct timespec *now)
{
#if defined(__APPLE__)
    long remain = ts_diff_ns(next, now);
    if (remain <= 0)
        return;
    mach_wait_until(mach_absolute_time() + ns_to_mach((uint64_t)remain));
#elif defined(_WIN32)
    long remain = ts_diff_ns(next, now);
    struct timespec rel;
    if (remain <= 0)
        return;
    rel.tv_sec = remain / 1000000000L;
    rel.tv_nsec = remain % 1000000000L;
    nanosleep(&rel, NULL);
#else
    clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, next, NULL);
    (void)now;
#endif
}

static int wait_vsync(uint64_t *seen, long timeout_ns)
{
    struct timespec deadline;
    int got = 0;
    clock_gettime(CLOCK_REALTIME, &deadline);
    add_ns(&deadline, timeout_ns);
    pthread_mutex_lock(&s_vs_lock);
    while (s_vs_count == *seen)
        if (pthread_cond_timedwait(&s_vs_cond, &s_vs_lock, &deadline) != 0)
            break;
    if (s_vs_count != *seen)
    {
        *seen = s_vs_count;
        got = 1;
    }
    pthread_mutex_unlock(&s_vs_lock);
    return got;
}

/* ---- power ---- */

static void frame_timing(void)
{
    if (machine_current && machine_current->timings.processor_speed)
    {
        s_frame_hz = (double)machine_current->timings.processor_speed /
                     (double)machine_current->timings.tstates_per_frame;
        s_frame_ns = (long)(1e9 / s_frame_hz + 0.5);
    }
}

/* The card in or out as the options say, then the Spectrum on. Host thread. */
static int power_on(void *ctx)
{
    const zx_host_opts_t *o = ctx;
    bool model_changed = o->machine != s_opts.machine;
    drop_posts();
    s_opts = *o;
    pthread_mutex_lock(&s_in_lock);
    memcpy(s_joy_type, o->joy, sizeof s_joy_type);
    pthread_mutex_unlock(&s_in_lock);

    if (o->card && !zxcard_attached())
        zxcard_attach(&o->card_opts, zx_host_card_model(o->machine));
    else if (!o->card && zxcard_attached())
        zxcard_detach();
    else if (o->card)
    {
        zxcard_set_endpoint(o->card_opts.endpoint);
        zxcard_power_cycle(zx_host_card_model(o->machine));
    }
    (void)model_changed;
    if (!machine_current || strcmp(machine_current->id, zx_host_fuse_id(o->machine)) != 0)
    {
        fuse_host_operation_result r = fuse_host_select_machine(zx_host_fuse_id(o->machine));
        if (r != FUSE_HOST_OPERATION_OK)
            fprintf(stderr, "fuse: machine %s not selected (%d)\n", zx_host_fuse_id(o->machine), (int)r);
    }
    apply_settings_locked(o, true);
    fuse_host_reset(FUSE_HOST_RESET_HARD);
    frame_timing();
    audioring_producer_reset(&s_ring);
    atomic_store(&s_powered, true);
    return 0;
}

static int power_off(void *ctx)
{
    (void)ctx;
    atomic_store(&s_powered, false);
    drop_posts();
    pthread_mutex_lock(&s_frame_lock);
    s_frame_serial = 0;
    pthread_mutex_unlock(&s_frame_lock);
    return 0;
}

/* ---- the thread ---- */

static pthread_mutex_t s_ready_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_ready_cond = PTHREAD_COND_INITIALIZER;
static int s_ready;                     /* 0 waiting, 1 up, -1 failed */

static void *host_thread(void *arg)
{
    struct timespec next, now, frame_start;
    uint64_t vs_seen = 0;
    int locked = 0;
    (void)arg;
    t_on_thread = 1;

    /* FUSE's one preparation, on the thread that will own it */
    fuse_host_config *cfg = fuse_host_config_alloc();
    fuse_host_config_set_machine(cfg, zx_host_fuse_id(s_opts.machine));
    fuse_host_config_set_sound(cfg, 1);
    fuse_host_config_set_auto_load(cfg, 1);
    fuse_host_config_set_tape_traps(cfg, s_opts.tape_traps ? 1 : 0);
    fuse_host_config_set_diagnostics(cfg, diagnostic, NULL);
    fuse_host_resources res = {NULL, acquire_rom};
    fuse_init_result ir = fuse_host_prepare(cfg, &res);
    fuse_host_config_free(cfg);
    if (ir != FUSE_INIT_READY)
    {
        snprintf(s_error, sizeof s_error, "FUSE did not start (%d)", (int)ir);
        pthread_mutex_lock(&s_ready_lock);
        s_ready = -1;
        pthread_cond_broadcast(&s_ready_cond);
        pthread_mutex_unlock(&s_ready_lock);
        return NULL;
    }
    {
        zx_host_opts_t first = s_opts;
        s_opts.machine = -1;
        power_on(&first);
    }

#if defined(__APPLE__)
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    apple_realtime_begin(s_frame_ns);
#endif

    t_lock_depth = 1;
    memset(&s_pacing, 0, sizeof s_pacing);
    pthread_mutex_lock(&s_run_lock);
    pthread_mutex_lock(&s_ready_lock);
    s_ready = 1;
    pthread_cond_broadcast(&s_ready_cond);
    pthread_mutex_unlock(&s_ready_lock);
    clock_gettime(CLOCK_MONOTONIC, &next);

    while (!atomic_load(&s_quit))
    {
        take_calls();
        if (!atomic_load(&s_powered) || atomic_load(&s_paused) || zxcard_reset_low())
        {
            pthread_mutex_unlock(&s_run_lock);
            struct timespec nap = {0, 5 * 1000000L};
            nanosleep(&nap, NULL);
            run_lock_take();
            if (zxcard_take_reset_release())
                fuse_host_reset(FUSE_HOST_RESET_SOFT);
            clock_gettime(CLOCK_MONOTONIC, &next);
            continue;
        }
        if (zxcard_take_reset_release())
            fuse_host_reset(FUSE_HOST_RESET_SOFT);
        take_posts();

        clock_gettime(CLOCK_MONOTONIC, &frame_start);
        inputs_take();
        fuse_run_result rr = fuse_run_frame();
        if (rr == FUSE_RUN_EXITING || rr == FUSE_RUN_NOT_READY)
        {
            snprintf(s_error, sizeof s_error, "FUSE stopped (%d)", (int)rr);
            atomic_store(&s_powered, false);
        }
        const long frame_ns = s_frame_ns;
        const bool flat_out = settings_current.fastload && timer_fastloading_active();

        pthread_mutex_unlock(&s_run_lock);

        if (flat_out)
        {
            run_lock_take();
            clock_gettime(CLOCK_MONOTONIC, &next);
            continue;
        }
        if (vsync_usable(frame_ns) && wait_vsync(&vs_seen, frame_ns * 2))
        {
            clock_gettime(CLOCK_MONOTONIC, &now);
            if (ts_diff_ns(&now, &frame_start) >= frame_ns / 2)
            {
                locked = 1;
                next = now;
                run_lock_take();
                continue;
            }
            next = frame_start;
        }
        else if (locked)
        {
            locked = 0;
            clock_gettime(CLOCK_MONOTONIC, &next);
        }

        add_ns(&next, frame_ns);
        clock_gettime(CLOCK_MONOTONIC, &now);
        {
            long behind = ts_diff_ns(&now, &next);
            if (behind > 4 * frame_ns)
            {
                next = now;
                s_pacing.resyncs++;
            }
            else if (behind < 0)
            {
                struct timespec woke;
                long late;
                sleep_until(&next, &now);
                clock_gettime(CLOCK_MONOTONIC, &woke);
                late = ts_diff_ns(&woke, &next);
                s_pacing.sleeps++;
                if (late > 0)
                {
                    s_pacing.late_ns += (uint64_t)late;
                    if (late > s_pacing.worst_late_ns)
                        s_pacing.worst_late_ns = late;
                }
            }
        }
        run_lock_take();
    }
    take_calls();
    drop_posts();
    zxcard_detach();
    fuse_shutdown();
    pthread_mutex_unlock(&s_run_lock);
    return NULL;
}

/* ---- lifecycle ---- */

const char *zx_host_last_error(void)
{
    return s_error;
}

bool zx_host_is_running(void)
{
    return atomic_load(&s_running);
}

int zx_host_start(const zx_host_opts_t *opts)
{
    s_error[0] = '\0';
    if (!opts || opts->machine < 0 || opts->machine >= ZXH_MACHINE_COUNT)
    {
        snprintf(s_error, sizeof s_error, "unknown machine");
        return -1;
    }
    zx_host_set_border(opts->border);
    if (!atomic_load(&s_thread_up))
    {
        s_opts = *opts;
        memcpy(s_joy_type, opts->joy, sizeof s_joy_type);
        audioring_init(&s_ring);
        atomic_store(&s_frames, 0);
        atomic_store(&s_quit, false);
        atomic_store(&s_paused, false);
        s_ready = 0;
        if (pthread_create(&s_thread, NULL, host_thread, NULL) != 0)
        {
            snprintf(s_error, sizeof s_error, "cannot start the machine thread");
            return -1;
        }
        atomic_store(&s_thread_up, true);
        pthread_mutex_lock(&s_ready_lock);
        while (s_ready == 0)
            pthread_cond_wait(&s_ready_cond, &s_ready_lock);
        int ok = s_ready > 0;
        pthread_mutex_unlock(&s_ready_lock);
        if (!ok)
        {
            pthread_join(s_thread, NULL);
            atomic_store(&s_thread_up, false);
            return -1;
        }
    }
    else
    {
        static zx_host_opts_t next;
        next = *opts;
        atomic_store(&s_paused, false);
        zx_host_call(power_on, &next);
    }
    atomic_store(&s_running, true);
    return 0;
}

void zx_host_stop(void)
{
    if (!atomic_load(&s_running))
        return;
    zx_host_call(power_off, NULL);
    atomic_store(&s_running, false);
}

void zx_host_shutdown(void)
{
    if (!atomic_load(&s_thread_up))
        return;
    atomic_store(&s_quit, true);
    zx_host_notify_vsync(0);
    pthread_join(s_thread, NULL);
    atomic_store(&s_thread_up, false);
    atomic_store(&s_running, false);
    /* wake any caller left waiting */
    pthread_mutex_lock(&s_call_lock);
    pthread_cond_broadcast(&s_call_cond);
    pthread_mutex_unlock(&s_call_lock);
}

void zx_host_set_paused(bool paused)
{
    atomic_store(&s_paused, paused);
}

bool zx_host_is_paused(void)
{
    return atomic_load(&s_paused);
}

void zx_host_pacing(zx_host_pacing_t *out)
{
    *out = s_pacing;
}

static int do_reset(void *ctx)
{
    bool hard = *(bool *)ctx;
    if (hard)
    {
        if (zxcard_attached())
            zxcard_power_cycle(zx_host_card_model(s_opts.machine));
        fuse_host_reset(FUSE_HOST_RESET_HARD);
    }
    else
        fuse_host_reset(FUSE_HOST_RESET_SOFT);
    return 0;
}

void zx_host_reset(bool hard)
{
    zx_host_call(do_reset, &hard);
}

static int do_card(void *ctx)
{
    zx_host_opts_t o = s_opts;
    o.card = *(bool *)ctx;
    return power_on(&o);
}

void zx_host_set_card(bool in)
{
    zx_host_call(do_card, &in);
}

bool zx_host_card(void)
{
    return zxcard_attached();
}
