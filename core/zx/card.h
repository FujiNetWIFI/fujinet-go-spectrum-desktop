/*
 * card.h -- the FujiNet ZX Spectrum card on the emulated edge connector.
 *
 * The card's own firmware runs here (core/zx/card-generated, staged verbatim
 * from fujinet-firmware's pico/zxspectrum and pico/common): core1's bus decode
 * (zx_card.h) on FUSE's owner thread through the hooks FUSE is patched with
 * (core/fuse/desktop/fngo_hooks.h), core0's service (zx_service.c, fujimail,
 * the W5100) on a worker thread of its own, as the firmware's MAME device runs
 * it when MAME is throttled. The worker talks FujiBus to FujiNet through
 * core/zx/fujilink.c.
 *
 * The card is powered by USB on the real hardware, so it outlives the
 * Spectrum's power cycles: zxcard_power_cycle() is the Spectrum going off and
 * on (the card forgets the machine, then starts it in the mode its settings
 * ask for), not the card's.
 *
 * Threads: zxcard_attach/detach/periodic/reset_seen and the hooks run on
 * FUSE's owner thread; the rest from any thread.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef ZX_CARD_GLUE_H
#define ZX_CARD_GLUE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The card's modes (fuji_mailbox.h's ZX_MODE_*). */
enum { ZXCARD_MODE_NATIVE = 0, ZXCARD_MODE_CARTRIDGE = 1, ZXCARD_MODE_SPECTRANET = 2 };

/* Its settings bits (zx_service.h's ZX_SET_*). */
enum {
    ZXCARD_SET_RST8 = 0x01,        /* the % statements */
    ZXCARD_SET_ZXPRINTER = 0x02,   /* answer port FBh as a ZX Printer */
    ZXCARD_SET_KEMPSTON = 0x04,    /* the Kempston joystick on its DE9 */
    ZXCARD_SET_SPECTRANET = 0x08,  /* boot the SpectraNet firmware, not ours */
    ZXCARD_SET_DEFAULT = 0x07
};

/* The machine families the card tells apart (fuji_mailbox.h's ZX_MODEL_*). */
enum { ZXCARD_MODEL_48K = 1, ZXCARD_MODEL_128K = 2, ZXCARD_MODEL_PLUS3 = 3 };

typedef struct {
    uint8_t settings;              /* as last saved (ZXCARD_SET_*) */
    uint8_t forced_off;            /* its DIP switches: settings held off */
    const char *endpoint;          /* FujiNet's BoIP listener, "host:port" */
    const char *snflash_path;      /* where SpectraNet's flash is kept, or NULL */
    bool sync;                     /* service inline in emulated time (tests) */
    /* Called on the service thread when the card saves its settings
     * (CONFIG's card page, %card, a mode switch). */
    void (*save_settings)(uint8_t settings, void *ctx);
    /* CONFIG mounted slot 1 and nothing came that the card can boot: on
     * the service thread, slot_wants says whether the desktop loads the file
     * itself (a tape, snapshot or disk, by its name); if so the card fetches
     * it and hands it to slot_boot, which returns 0 if it will load it (on
     * the host thread, once zxcard_reset_busy() is false), else -1 with why.
     * On 0 the card resets the Spectrum into BASIC. Either may be NULL. */
    bool (*slot_wants)(const char *path, void *ctx);
    int (*slot_boot)(const char *name, const uint8_t *data, size_t len, char *why,
                     size_t whysz, void *ctx);
    void *ctx;
} zxcard_opts;

/* FUSE's owner thread, once FUSE is prepared: the card in the slot at the
 * Spectrum's first power-on (MAME's device_reset at power-on). */
int  zxcard_attach(const zxcard_opts *opts, uint8_t model);
/* The card out of the slot (the plain Spectrum): the worker stops. */
void zxcard_detach(void);
bool zxcard_attached(void);

/* The Spectrum is switched off and on with `model`: the card forgets the old
 * machine and starts in the mode its settings ask for (CONFIG, or SpectraNet).
 * Waits for the service thread to have done it; the caller then hard-resets
 * FUSE. */
void zxcard_power_cycle(uint8_t model);

/* Change the settings as CONFIG's card page does (ZX_CMD_SETTINGS): bits to
 * set, bits to clear; saved through opts->save_settings. Waits for it. */
void zxcard_settings_change(uint8_t set, uint8_t clear);
uint8_t zxcard_settings(void);          /* in force (less the DIPs) */
void zxcard_set_forced_off(uint8_t forced_off);
int  zxcard_mode(void);                 /* ZXCARD_MODE_* */
bool zxcard_paged(void);                /* its window is in */
bool zxcard_link_up(void);
void zxcard_set_endpoint(const char *hostport);

/* The card's NMI button (held = long press after 2 s). */
void zxcard_set_button(bool down);
/* The Kempston joystick on the card's DE9: bits 000FUDLR. */
void zxcard_set_joystick(uint8_t bits);

/* The card pulls the Spectrum's /RESET: while true the machine must not run;
 * when it lets go, zxcard_take_reset_release() returns true once and the
 * caller soft-resets FUSE. Owner thread. */
bool zxcard_reset_low(void);
bool zxcard_take_reset_release(void);
/* Pulled, or let go and not yet taken, or about to be pulled for slot 1:
 * the machine is about to reset. */
bool zxcard_reset_busy(void);

/* FUSE's module reset (every reset): /RESET ended. Owner thread. */
void zxcard_reset_seen(void);

/* The last FujiBus status line, for the window title/status bar. */
int  zxcard_status(char *dst, int dstsz);
/* A note added to that line ("loading slot 1: x.tap 12K"), for hold_ms
 * (0: until the next note). NULL or "" clears it. Any thread. */
void zxcard_note(const char *text, unsigned hold_ms);

/* The debugger's view. Owner thread or the run lock. */
typedef struct {
    bool attached, paged, all_ram, basic48, nmi_pending, rst8_on, zxprinter_on, kempston_on;
    bool sn_trap_on, link_up;
    uint8_t mode, model, settings, joystick;
    uint8_t slot_page[4];
    uint16_t sn_trap_addr;
    uint8_t port7ffd, port1ffd;
    uint8_t mailbox[0x40];          /* the mailbox's registers (FN_R_BASE on) */
    uint8_t sn_regs[0x800];         /* the W5100's common and socket registers */
    bool has_sn_regs;
} zxcard_view;
void zxcard_view_get(zxcard_view *out);
/* A byte of card page `page` (-1: the page answers nothing); RAM pages write. */
int  zxcard_peek(unsigned page, unsigned offset);
void zxcard_poke(unsigned page, unsigned offset, uint8_t value);

/* The service thread's wire tap (fujilink.h). */
void zxcard_set_tap(void (*fn)(void *ctx, int dir, const uint8_t *frame, unsigned len),
                    void *ctx);

#ifdef __cplusplus
}
#endif

#endif
