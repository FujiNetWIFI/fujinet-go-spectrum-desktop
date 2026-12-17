/*
 * zxsession's private state. Not installed; only the core/src sources
 * include it. One struct shared by the session's C modules (settings,
 * paths, media, roms, audio, gamepads, bindings).
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef ZX_SESSION_INTERNAL_H
#define ZX_SESSION_INTERNAL_H

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "zxsession.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ZX_PATH_MAX 1024
#define ZX_MAX_PADS 8

typedef struct setting_kv {
    char *key;
    char *val;
    struct setting_kv *next;
} setting_kv;

struct zxsession {
    char config_dir[ZX_PATH_MAX];
    char data_dir[ZX_PATH_MAX];
    char settings_file[ZX_PATH_MAX];

    setting_kv *settings;
    pthread_mutex_t settings_mtx;
    int settings_dirty;

    char last_error[256];

    /* ---- FujiNet runtime (fujinet_runtime.c) ---- */
    char fujinet_root[ZX_PATH_MAX];    /* <data>/fujinet */
    char fujinet_config[ZX_PATH_MAX];  /* .../fnconfig.ini */
    char fujinet_sd[ZX_PATH_MAX];      /* .../SD */
    char fujinet_data[ZX_PATH_MAX];    /* .../data */
    char fujinet_lib[ZX_PATH_MAX];     /* resolved libfujinet path, "" until then */
    int  fujinet_disabled;              /* the caller passed fujinet_lib "" */
    char fujinet_runtime_src[ZX_PATH_MAX]; /* caller-given pristine tree, or "" */
    char webui_url[64];                 /* http://127.0.0.1:11531/ */
    int  fujinet_running;
    int  fujinet_external;              /* dialing a FujiNet that isn't ours */
    char boip_endpoint[80];             /* "host:port" the card dials */
    char boip_addr[80];                 /* the external address as typed */

    /* cross-thread system-action latch (see zxsession_sysaction_post) */
    pthread_mutex_t sysact_mtx;
    unsigned sysact_pending;

    /* the running configuration */
    zxsession_start_opts opts;
    int run_machine;                   /* zx_machine the host was started with */
    int run_card_mode;                 /* zx_card_mode it was started with */
    int joy_type[ZX_PLAYERS];          /* zx_joytype per port */
    /* keys the keyboard currently holds, by target, so a release clears
     * exactly what its press asserted even if the binding changed meanwhile */
    uint32_t held_keysym[ZX_TARGET_COUNT];
    int key_mode;                      /* zx_keymode */
    /* NATURAL mode: each held host key and the Spectrum keys it holds (one
     * or two, e.g. SYMBOL SHIFT + P for "), and the host modifiers' own */
    struct natural_hold {
        uint32_t keysym;
        int8_t t1, t2;                 /* targets, -1 none */
        uint8_t no_caps;               /* a symbol: host Shift is not CAPS */
    } natural[16];
    int natural_shift, natural_sym;    /* host Shift / Ctrl-Alt held */

    /* What holds each target down, one bit per source (SRC_*), so that
     * letting go of one source never releases another's. input_mtx covers
     * these and the calls that hand the result to the host. */
    pthread_mutex_t input_mtx;
    uint32_t src[ZX_TARGET_COUNT];
    unsigned pointer_joy[ZX_PLAYERS];

    void *audio;              /* audio_sdl.c state, NULL until started */
    void *gamepad;            /* gamepad_sdl.c state, NULL until started */
    void *debugger;           /* zxdebug, lazily created */
    int running;

    /* the last gamepad hot-plug event, for a frontend toast */
    pthread_mutex_t pad_event_mtx;
    char pad_event[128];
};

void settings_init(struct zxsession *s);
void settings_free_all(struct zxsession *s);

int paths_init(struct zxsession *s, const char *config_dir,
               const char *data_dir);
/* The in-process FujiNet makes its runtime root the process's working
 * directory (its PC firmware opens data/ relative to it), so a path a user
 * gave relative to where they started the app -- a command-line argument --
 * is resolved against the directory the first session was created in.
 * paths_resolve returns `path` itself when it is absolute, else `buf`. */
void paths_capture_launch_dir(void);
const char *paths_resolve(const char *path, char *buf, size_t bufsz);
/* Locate libfujinet and provision the runtime tree (fnconfig.ini + data/ +
 * SD/) into <data>/fujinet on first run. Returns 0, or -1 if no runtime is
 * available (not fatal to the session -- see fujinet_start). */
int paths_provision_fujinet(struct zxsession *s);

void session_set_error(struct zxsession *s, const char *fmt, ...);
/* A file's bytes, or the one entry of a zip of one with an extension from
 * `exts` (".rom .tap"): malloc'd (caller frees), NULL with why. */
uint8_t *session_read_file(const char *path, const char *const *exts, uint32_t max,
                           uint32_t *len, char *entry_name, int namesz, char *why, int whysz);

/* The card's settings as saved (the "card_settings" key), called on the
 * card's service thread when CONFIG, %card or a mode switch changes them. */
void session_card_saved(uint8_t settings, void *ctx);

/* media.c: slot 1's tapes, snapshots and disks, which the card can't boot
 * (card.h's slot_wants and slot_boot), on the card's service thread. */
bool session_slot_wants(const char *path, void *ctx);
int  session_slot_boot(const char *name, const uint8_t *data, size_t len, char *why,
                       size_t whysz, void *ctx);

/* fujinet_runtime.c */
int  fujinet_start(struct zxsession *s);
void fujinet_stop(struct zxsession *s);
/* Block (up to timeout_ms) until the BoIP port accepts, so the cartridge's
 * first dial-out finds the listener. Returns 0 once up, -1 on timeout. */
int  fujinet_wait_for_boip(struct zxsession *s, int timeout_ms);

/* Who is holding an input down (the bits of src[]): the keyboard, the
 * Controllers window's pointer, and for each gamepad (by the stable
 * owner number its slot was given, 0 to ZX_MAX_PADS - 1) its buttons and its
 * analog sticks / hat separately. So letting go of one never releases
 * another, even two pads or two buttons bound to the one key. */
#define SRC_KEYBOARD 1u
#define SRC_PAD(owner)   (1u << (1 + (owner)))
#define SRC_STICK(owner) (1u << (1 + ZX_MAX_PADS + (owner)))
#define SRC_POINTER  (1u << (1 + 2 * ZX_MAX_PADS))
#define SRC_PULSE    (1u << (2 + 2 * ZX_MAX_PADS))

/* paths.c: mkdir -p. */
int paths_mkdir_p(const char *path);

/* input.c: the keys and the joysticks from every source; typing. */
void input_init(struct zxsession *s);
/* Let go of every source and tell the host (a start). */
void input_clear(struct zxsession *s);
/* A power cycle replaced the machine: hand it what is still held. */
void input_after_power_cycle(struct zxsession *s);
void input_stop(struct zxsession *s);
/* One source's hold on a target (the bits of src[]). */
void input_set(struct zxsession *s, int target, uint32_t source, int down);

/* audio_sdl.c */
int  audio_start(struct zxsession *s);
void audio_stop(struct zxsession *s);

/* gamepad_sdl.c */
int  gamepad_start(struct zxsession *s);
void gamepad_stop(struct zxsession *s);
/* Called by the gamepad thread for the pad that owns `owner`. press: a pad
 * button drives a target (a joystick contact, a key) -- the pad's
 * SRC_PAD source. stick: an analog stick or hat drives a joystick direction
 * (zx_joy) -- its SRC_STICK source. */
void session_gamepad_press(struct zxsession *s, int owner, int target, int down);
void session_gamepad_stick(struct zxsession *s, int owner, int port, int act, int down);
/* Called by the gamepad thread on a connect/disconnect. */
void session_gamepad_event(struct zxsession *s, const char *text);

/* debug.c: the session tells the debugger when the machine goes away and
 * comes back (a power cycle replaces it), and starts the FujiNet trace
 * before the first. */
void zxdebug_trace_fujinet(struct zxsession *s);
void zxdebug_before_power_cycle(struct zxsession *s);
void zxdebug_after_power_cycle(struct zxsession *s);
void zxdebug_destroy(struct zxsession *s);

#ifdef __cplusplus
}
#endif

#endif /* ZX_SESSION_INTERNAL_H */
