/*
 * card.c -- see card.h.
 *
 * Transposed from the firmware's MAME device, pico/zxspectrum/emu/fujinet.cpp
 * (BSD-3-Clause; copyright Thomas Cherryhomes and Nigel Barnes), onto FUSE:
 *
 *   MAME                       here
 *   pre_opcode_fetch           zxcard_before_opcode  (fngo_before_opcode)
 *   post_opcode_fetch          zxcard_after_fetch    (fngo_after_fetch)
 *   mreq_r / romcs             fngo_card_read(_maybe)
 *   mreq_w                     fngo_card_write
 *   iorq_r / iorq_w            fngo_port_read / fngo_port_write
 *   nmi_w (outputs)            a FUSE NMI event on the rising edge
 *   device_reset               zxcard_reset_seen (FUSE's module reset)
 *   service_tick (100 us)      card_tick, a FUSE event every 100 us
 *   worker_main                worker_main
 *   pull_reset                 the host holds the machine between turns
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* FUSE's config.h first, as in every FUSE source: its headers depend on it. */
#include "config.h"

#include "card.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "fngo_hooks.h"
#include "fujilink.h"
#include "slotboot.h"
#include "zx_roms.h"

/* the card's own sources (core/zx/card-generated) */
#include "zx_service.h"
#include "fujimail.h"
#include "fuji_store_cfg.h"
#include "fujizxrom.h"

/* FUSE */
#include "event.h"
#include "machine.h"
#include "memory_pages.h"
#include "module.h"
#include "spectrum.h"
#include "z80/z80.h"

#define SERVICE_US 100u

int fngo_card_on;

static bool s_initialised;          /* zx_service_init has run (once a process) */
static bool s_sync;
static zxcard_opts s_opts;
static char s_endpoint[256];
static char s_snflash_path[1024];
static uint8_t s_model;

/* the service thread */
static pthread_t s_worker;
static atomic_bool s_worker_up;
static atomic_bool s_quit;
static atomic_bool s_button;
static atomic_bool s_reset_seen_req;
static atomic_uint s_joystick;

/* /RESET, pulled by the card (the service thread) */
static atomic_bool s_reset_low;
static atomic_bool s_reset_released;

/* the NMI line as FUSE last saw it (owner thread) */
static bool s_nmi_out;

/* emulated time for the synchronous service (tests) */
static uint64_t s_emu_us;

/* the FUSE event that runs every SERVICE_US */
static int s_tick_event = -1;
static libspectrum_dword s_tick_tstates;

/* the push store: the 16K cartridge the ESP32 sends */
static uint8_t s_store[FUJI_STORE_IMAGE_MAX];
static uint32_t s_store_len;

/* settings as the card holds them, mirrored for other threads */
static atomic_uint s_settings_seen;

/* ---- requests to the service thread ---------------------------------------- */

enum { REQ_NONE, REQ_POWER_CYCLE, REQ_SETTINGS };
static pthread_mutex_t s_req_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_req_cond = PTHREAD_COND_INITIALIZER;
static int s_req_kind;
static uint8_t s_req_a, s_req_b;
static unsigned s_req_seq, s_req_done;

static void run_request(int kind, uint8_t a, uint8_t b)
{
    switch (kind)
    {
    case REQ_POWER_CYCLE:
        zx_power_lost();
        zx_set_model(a);
        zx_start();
        fujimail_paint();
        zx_repaint();
        break;
    case REQ_SETTINGS:
    {
        static uint8_t seq;
        zx_own_register(FN_REG_CARD_ARG + 0, a);
        zx_own_register(FN_REG_CARD_ARG + 1, b);
        zx_own_register(FN_REG_CARD_CMD, ZX_CMD_SETTINGS);
        zx_own_register(FN_REG_CARD_SEQ, ++seq);
        break;
    }
    default:
        break;
    }
    atomic_store(&s_settings_seen, zx_arena[FN_R_SETTINGS]);
}

static void take_requests(void)
{
    pthread_mutex_lock(&s_req_lock);
    if (s_req_kind != REQ_NONE)
    {
        int kind = s_req_kind;
        uint8_t a = s_req_a, b = s_req_b;
        s_req_kind = REQ_NONE;
        pthread_mutex_unlock(&s_req_lock);
        run_request(kind, a, b);
        pthread_mutex_lock(&s_req_lock);
        s_req_done = s_req_seq;
        pthread_cond_broadcast(&s_req_cond);
    }
    pthread_mutex_unlock(&s_req_lock);
}

/* Run a request on the service thread and wait for it (or inline, when the
 * service is synchronous or not running). */
static void request(int kind, uint8_t a, uint8_t b)
{
    if (!s_initialised)
        return;
    if (s_sync || !atomic_load(&s_worker_up))
    {
        run_request(kind, a, b);
        return;
    }
    pthread_mutex_lock(&s_req_lock);
    while (s_req_kind != REQ_NONE && atomic_load(&s_worker_up))
    {
        struct timespec until;
        clock_gettime(CLOCK_REALTIME, &until);
        until.tv_sec += 1;
        if (pthread_cond_timedwait(&s_req_cond, &s_req_lock, &until) != 0)
            fujilink_abort();
    }
    s_req_kind = kind;
    s_req_a = a;
    s_req_b = b;
    unsigned want = ++s_req_seq;
    if (kind == REQ_POWER_CYCLE)
        fujilink_abort();                /* a transaction in flight ends with the power */
    /* The caller is a UI thread: never wait on FujiNet for long. A worker
     * still inside a transaction after a moment has it cut short, as the
     * power going would. */
    for (int waits = 0; s_req_done != want && atomic_load(&s_worker_up); waits++)
    {
        struct timespec until;
        clock_gettime(CLOCK_REALTIME, &until);
        until.tv_nsec += 100 * 1000000L;
        if (until.tv_nsec >= 1000000000L)
        {
            until.tv_sec++;
            until.tv_nsec -= 1000000000L;
        }
        pthread_cond_timedwait(&s_req_cond, &s_req_lock, &until);
        if (waits >= 2 && waits % 3 == 2)
            fujilink_abort();            /* again: a new transaction may have begun */
    }
    pthread_mutex_unlock(&s_req_lock);
}

/* ---- the platform ---------------------------------------------------------- */

static uint32_t steady_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)((uint64_t)t.tv_sec * 1000u + (uint64_t)(t.tv_nsec / 1000000));
}

static void c_pull_reset(bool low)
{
    if (low)
        atomic_store(&s_reset_low, true);
    else if (atomic_exchange(&s_reset_low, false))
        atomic_store(&s_reset_released, true);
}

static uint32_t c_now_ms(void)
{
    return s_sync ? (uint32_t)(s_emu_us / 1000u) : steady_ms();
}

static void c_print(const uint8_t *bytes, unsigned length)
{
    fb_reply_t reply;
    fujilink_transact(FUJI_DEVICEID_PRINTER, CMD_PRINTER_WRITE, NULL, 0, bytes,
                      (uint16_t)length, 1000, &reply);
}

static void c_save_settings(uint8_t settings)
{
    if (s_opts.save_settings)
        s_opts.save_settings(settings, s_opts.ctx);
}

static bool c_link_up(void)
{
    return fujilink_up();
}

static uint8_t s_sn_flash[ZX_SN_FLASH_SIZE];

static const uint8_t *c_saved_sn_flash(void)
{
    FILE *f = s_snflash_path[0] ? fopen(s_snflash_path, "rb") : NULL;
    size_t got = 0;
    if (f)
    {
        got = fread(s_sn_flash, 1, sizeof s_sn_flash, f);
        fclose(f);
    }
    return got == sizeof s_sn_flash ? s_sn_flash : NULL;
}

static void c_save_sn_flash(const uint8_t *image)
{
    char tmp[1100];
    FILE *f;
    if (!s_snflash_path[0])
        return;
    snprintf(tmp, sizeof tmp, "%s.new", s_snflash_path);
    f = fopen(tmp, "wb");
    if (!f)
        return;
    if (fwrite(image, 1, ZX_SN_FLASH_SIZE, f) == ZX_SN_FLASH_SIZE && fclose(f) == 0)
    {
        remove(s_snflash_path);
        rename(tmp, s_snflash_path);
    }
    else
        remove(tmp);
}

static bool s_streamed;             /* an image began coming during this transaction */

static uint8_t c_stream_open(int stream, uint32_t size)
{
    if (stream != 0)
        return 0;
    s_streamed = true;
    if (size > FUJI_STORE_IMAGE_MAX)
        return FN_BOOT_ERR_TOOBIG;
    zx_stage_image(NULL, 0);
    s_store_len = 0;
    return 0;
}

static void c_stream_write(int stream, const uint8_t *chunk, unsigned len)
{
    if (stream == 0 && s_store_len + len <= FUJI_STORE_IMAGE_MAX)
    {
        memcpy(s_store + s_store_len, chunk, len);
        s_store_len += len;
    }
}

static uint8_t c_stream_close(int stream, uint32_t got, bool aborted)
{
    if (stream != 0 || aborted)
        return 0;
    if (got > s_store_len)
        return FN_BOOT_ERR_TOOBIG;
    zx_stage_image(s_store, got);
    return 0;
}

static void c_arm_swap(void)
{
}

/* ---- the status line's note ------------------------------------------------- */

static pthread_mutex_t s_note_lock = PTHREAD_MUTEX_INITIALIZER;
static char s_note[200];
static bool s_note_timed;
static uint32_t s_note_until;

void zxcard_note(const char *text, unsigned hold_ms)
{
    pthread_mutex_lock(&s_note_lock);
    snprintf(s_note, sizeof s_note, "%s", text ? text : "");
    s_note_timed = hold_ms != 0;
    s_note_until = steady_ms() + hold_ms;
    pthread_mutex_unlock(&s_note_lock);
}

static void note_get(char *dst, size_t dstsz)
{
    pthread_mutex_lock(&s_note_lock);
    if (s_note_timed && (int32_t)(steady_ms() - s_note_until) >= 0)
        s_note[0] = '\0';
    snprintf(dst, dstsz, "%s", s_note);
    pthread_mutex_unlock(&s_note_lock);
}

/* ---- slot 1 with no cartridge: the desktop's own loaders (slotboot.h) -------- */

static atomic_bool s_slot_hold;      /* slot_boot is about to reset the Spectrum */

#define SLOT_BOOT_MAX       (4u * 1024u * 1024u)
/* CONFIG waits about 91 s for the mount's answer; this runs inside it */
#define SLOT_BOOT_BUDGET_MS 60000u

static const char *base_of(const char *path)
{
    const char *b = path;
    for (const char *p = path; *p; p++)
        if (*p == '/' || *p == '\\')
            b = p + 1;
    return b;
}

static void slot_progress(size_t got, void *ctx)
{
    char text[160];
    snprintf(text, sizeof text, "loading slot 1: %.100s %zuK", (const char *)ctx,
             (got + 1023u) / 1024u);
    zxcard_note(text, 0);
}

/* A card command, as the Spectrum gives one (zx_own_register runs it). */
static void card_command(uint8_t cmd, uint8_t arg)
{
    zx_own_register(FN_REG_CARD_ARG + 0, arg);
    zx_own_register(FN_REG_CARD_CMD, cmd);
    zx_own_register(FN_REG_CARD_SEQ, (uint8_t)(zx_arena[FN_R_CMD_SEQ] + 1));
}

/* Slot 1 is mounted and nothing came for the card. If it is something the
 * desktop loads, fetch it, hand it over, and reset the Spectrum into BASIC
 * (what CONFIG's B does, so the loader's own reset doesn't land in CONFIG
 * again). What asked never sees the mount's answer: the Spectrum is in reset. */
static void slot_boot(void)
{
    char host[64], path[300], spec[400], why[128], note[200];
    const char *name;
    uint8_t *data;
    size_t len;

    if (!s_opts.slot_wants || !s_opts.slot_boot)
        return;
    if (slotboot_locate(0, host, sizeof host, path, sizeof path, why, sizeof why) != 0)
    {
        fprintf(stderr, "spectrum: slot 1: %s\n", why);
        return;
    }
    if (!s_opts.slot_wants(path, s_opts.ctx))
        return;
    name = base_of(path);
    slotboot_spec(host, path, spec, sizeof spec);
    slot_progress(0, (void *)name);
    data = slotboot_fetch(spec, SLOT_BOOT_MAX, SLOT_BOOT_BUDGET_MS, &len, slot_progress,
                          (void *)name, why, sizeof why);
    if (!data)
    {
        snprintf(note, sizeof note, "slot 1: %.80s: %.100s", name, why);
        fprintf(stderr, "spectrum: %s (%s)\n", note, spec);
        zxcard_note(note, 15000);
        return;
    }
    /* The loader waits while this is up, so it never runs before the reset */
    atomic_store(&s_slot_hold, true);
    if (s_opts.slot_boot(name, data, len, why, sizeof why, s_opts.ctx) == 0)
    {
        card_command(ZX_CMD_RESET, ZX_RESET_BASIC);
        snprintf(note, sizeof note, "slot 1: %.150s", name);
        zxcard_note(note, 8000);
    }
    else
    {
        snprintf(note, sizeof note, "slot 1: %.80s: %.100s", name, why);
        fprintf(stderr, "spectrum: %s\n", note);
        zxcard_note(note, 15000);
    }
    atomic_store(&s_slot_hold, false);
    free(data);
}

/* The mailbox's transactions. A mount of slot 1 that brought no cartridge
 * may be one for the desktop's loaders when CONFIG makes it (CONFIG is what
 * runs while the card starts its ROM at reset: reset_paged) or a cartridge
 * does: the game lobby (fujinet-lobby's lobby.rom) mounts a game's client in
 * slot 1 to boot it. A %mount in BASIC, or a program loaded from tape, only
 * mounts. */
static fb_status_t c_transact(uint8_t device, uint8_t command, const fb_param_t *params,
                              unsigned nparams, const uint8_t *payload, uint16_t payload_len,
                              uint32_t timeout_ms, fb_reply_t *reply)
{
    static uint8_t keep[FUJIMAIL_RX_MAX];
    const bool mount1 = device == FUJI_DEVICEID_FUJINET && command == CMD_FUJI_MOUNT_IMAGE &&
                        nparams >= 1 && params[0].value == 0 &&
                        ((zx_bus.mode == ZX_MODE_NATIVE && zx_bus.reset_paged) ||
                         zx_bus.mode == ZX_MODE_CARTRIDGE);
    fb_status_t st;
    uint16_t n;

    s_streamed = false;
    st = fujilink_transact(device, command, params, nparams, payload, payload_len, timeout_ms,
                           reply);
    if (!mount1 || st != FB_OK || reply->command != CMD_FUJI_ACK || s_streamed)
        return st;
    /* slot_boot's own transactions reuse the link's buffer: keep the mount's answer */
    n = reply->data_len > sizeof keep ? (uint16_t)sizeof keep : reply->data_len;
    if (n)
        memcpy(keep, reply->data, n);
    slot_boot();
    reply->data = keep;
    reply->data_len = n;
    return st;
}

static const zx_platform_t s_platform = {
    c_pull_reset, c_now_ms, c_print, c_save_settings, c_link_up, fujilink_transact,
    c_saved_sn_flash, c_save_sn_flash,
};

static const fujimail_port_t s_port = {
    zx_poke, c_link_up, c_transact, fujilink_send_bare,
    c_stream_open, c_stream_write, c_stream_close, c_arm_swap,
    NULL, NULL, NULL, NULL,
    zx_own_register,
};

/* ---- the service thread ---------------------------------------------------- */

static void service_once(void)
{
    take_requests();
    if (atomic_exchange(&s_reset_seen_req, false))
        zx_reset_seen();
    zx_button(atomic_load(&s_button));
    fujilink_keepalive();
    zx_service();
    atomic_store(&s_settings_seen, zx_arena[FN_R_SETTINGS]);
}

static void *worker_main(void *arg)
{
    (void)arg;
    while (!atomic_load(&s_quit))
    {
        struct timespec nap = {0, (long)(SERVICE_US / 2) * 1000L};
        service_once();
        nanosleep(&nap, NULL);
    }
    /* wake anyone waiting on a request */
    pthread_mutex_lock(&s_req_lock);
    s_req_done = s_req_seq;
    s_req_kind = REQ_NONE;
    pthread_cond_broadcast(&s_req_cond);
    pthread_mutex_unlock(&s_req_lock);
    return NULL;
}

/* ---- FUSE: the NMI line, the 100 us tick, the module ------------------------ */

static void outputs(void)
{
    if (zx_bus.nmi_pending != s_nmi_out)
    {
        s_nmi_out = zx_bus.nmi_pending;
        if (s_nmi_out)
            event_add(tstates, z80_nmi_event);
    }
}

static void card_tick(libspectrum_dword last_tstates, int type, void *user_data)
{
    (void)type;
    (void)user_data;
    zx_bus.joystick = (uint8_t)atomic_load(&s_joystick);
    if (s_sync)
    {
        s_emu_us += SERVICE_US;
        service_once();
    }
    outputs();
    if (fngo_card_on)
        event_add(last_tstates + s_tick_tstates, s_tick_event);
}

static void tick_schedule(void)
{
    if (s_tick_event < 0)
        s_tick_event = event_register(card_tick, "FujiNet card");
    s_tick_tstates = machine_current->timings.processor_speed / (1000000u / SERVICE_US);
    if (s_tick_tstates == 0)
        s_tick_tstates = 1;
    event_remove_type(s_tick_event);
    event_add(tstates + s_tick_tstates, s_tick_event);
}

/* Every reset, hard or soft, is /RESET ending. */
static void card_module_reset(int hard_reset)
{
    (void)hard_reset;
    if (!fngo_card_on)
        return;
    zx_bus_reset(&zx_bus);
    s_nmi_out = false;
    outputs();
    if (s_sync)
        zx_reset_seen();
    else
        atomic_store(&s_reset_seen_req, true);
    tick_schedule();
}

static module_info_t s_module = {
    /*.reset =*/ card_module_reset,
    /*.romcs =*/ NULL,
    /*.snapshot_enabled =*/ NULL,
    /*.snapshot_from =*/ NULL,
    /*.snapshot_to =*/ NULL,
    /*.snapshot_roms =*/ NULL,
};
static bool s_module_registered;

/* ---- the bus hooks (fngo_hooks.h) ------------------------------------------- */

libspectrum_byte fngo_card_read(libspectrum_word address)
{
    const uint8_t *p = zx_serve_ptr(&zx_bus, address);
    if (p)
        return *p;
    return memory_map_read[address >> MEMORY_PAGE_SIZE_LOGARITHM]
        .page[address & MEMORY_PAGE_SIZE_MASK];
}

int fngo_card_read_maybe(libspectrum_word address)
{
    const uint8_t *p = zx_serve_ptr(&zx_bus, address);
    return p ? *p : -1;
}

int fngo_card_write(libspectrum_word address, libspectrum_byte b)
{
    int event;
    if (!zx_bus.paged || zx_bus.all_ram)
        return 0;
    event = zx_mem_write(&zx_bus, address, b);
    if (event != ZX_EV_NONE)
        zx_note(zx_bus.note_offset, zx_bus.slot_page[(address >> ZX_SLOT_SHIFT) & 3],
                b, (uint8_t)event);
    return 1;
}

int fngo_port_read(libspectrum_word port, libspectrum_byte *value)
{
    uint8_t data;
    if (!zx_io_read(&zx_bus, port, &data))
        return 0;
    *value = data;
    return 1;
}

void fngo_port_write(libspectrum_word port, libspectrum_byte b)
{
    int event = zx_io_write(&zx_bus, port, b);
    if (event != ZX_EV_NONE)
        zx_note(port, 0, b, (uint8_t)event);
    outputs();
}

void zxcard_before_opcode(libspectrum_word pc);
void zxcard_after_fetch(libspectrum_word pc, libspectrum_byte opcode);

void zxcard_before_opcode(libspectrum_word pc)
{
    if (zx_m1(&zx_bus, pc))
        outputs();
}

void zxcard_after_fetch(libspectrum_word pc, libspectrum_byte opcode)
{
    if (zx_read_done(&zx_bus, pc, opcode, true))
        outputs();
}

/* ---- the debugger's view ------------------------------------------------------ */

void zxcard_view_get(zxcard_view *out)
{
    memset(out, 0, sizeof *out);
    out->attached = fngo_card_on != 0;
    if (!out->attached)
        return;
    out->paged = zx_bus.paged;
    out->all_ram = zx_bus.all_ram;
    out->basic48 = zx_bus.basic48;
    out->nmi_pending = zx_bus.nmi_pending;
    out->rst8_on = zx_bus.rst8_on;
    out->zxprinter_on = zx_bus.zxprinter_on;
    out->kempston_on = zx_bus.kempston_on;
    out->sn_trap_on = zx_bus.sn_trap_on;
    out->sn_trap_addr = zx_bus.sn_trap_addr;
    out->link_up = zx_bus.link_up;
    out->mode = zx_bus.mode;
    out->model = zx_bus.model;
    out->joystick = zx_bus.joystick;
    out->port7ffd = zx_bus.port7ffd;
    out->port1ffd = zx_bus.port1ffd;
    for (unsigned slot = 0; slot < ZX_SLOTS; slot++)
        out->slot_page[slot] = zx_bus.slot_page[slot];
    out->settings = zxcard_settings();
    if (zx_bus.page_rd && zx_bus.page_rd[ZX_PAGE_MAILBOX])
        memcpy(out->mailbox, zx_bus.page_rd[ZX_PAGE_MAILBOX] + FN_R_BASE, sizeof out->mailbox);
    if (zx_bus.sn_regs)
    {
        memcpy(out->sn_regs, zx_bus.sn_regs, sizeof out->sn_regs);
        out->has_sn_regs = true;
    }
}

int zxcard_peek(unsigned page, unsigned offset)
{
    if (!fngo_card_on || page >= ZX_PAGES || offset >= ZX_SLOT_SIZE || !zx_bus.page_rd ||
        !zx_bus.page_rd[page])
        return -1;
    return zx_bus.page_rd[page][offset];
}

void zxcard_poke(unsigned page, unsigned offset, uint8_t value)
{
    if (!fngo_card_on || page < ZX_PAGE_RAM || page >= ZX_PAGE_RAM + ZX_RAM_PAGES ||
        offset >= ZX_SLOT_SIZE || !zx_bus.page_wr || !zx_bus.page_wr[page])
        return;
    zx_bus.page_wr[page][offset] = value;
}

/* ---- the API ----------------------------------------------------------------- */

extern void zxhooks_refresh(void);   /* hooks.c: recompute fngo_pre/post_active */

int zxcard_attach(const zxcard_opts *opts, uint8_t model)
{
    if (fngo_card_on)
        return 0;
    s_opts = *opts;
    snprintf(s_endpoint, sizeof s_endpoint, "%s", opts->endpoint ? opts->endpoint : "");
    snprintf(s_snflash_path, sizeof s_snflash_path, "%s",
             opts->snflash_path ? opts->snflash_path : "");
    s_opts.endpoint = s_endpoint;
    s_opts.snflash_path = s_snflash_path;
    s_sync = opts->sync;
    s_model = model;
    fujilink_set_endpoint(s_endpoint);

    if (!s_initialised)
    {
        /* the card's own power-on (it was already up on USB), as MAME's first
         * device_reset does it */
        zx_service_init(&s_platform, zx_fujinet_rom, ZX_FUJINET_ROM_SIZE,
                        zx_card_config_image, zx_card_config_image_size,
                        zx_card_spectranet_image, opts->settings, opts->forced_off, false);
        zx_set_model(model);
        zx_start();
        fujimail_init(&s_port);
        fujimail_paint();
        zx_repaint();
        s_initialised = true;
    }
    else
    {
        /* plugged back into the edge: its settings as the session keeps them,
         * then the Spectrum's power-on */
        run_request(REQ_SETTINGS, opts->settings, (uint8_t)(~opts->settings & 0x0F));
        run_request(REQ_POWER_CYCLE, model, 0);
    }
    atomic_store(&s_settings_seen, zx_arena[FN_R_SETTINGS]);

    if (!s_module_registered)
    {
        module_register(&s_module);
        s_module_registered = true;
    }
    s_nmi_out = false;
    atomic_store(&s_reset_low, false);
    atomic_store(&s_reset_released, false);
    fngo_card_on = 1;
    zxhooks_refresh();
    zx_bus_reset(&zx_bus);
    tick_schedule();

    if (!s_sync)
    {
        atomic_store(&s_quit, false);
        if (pthread_create(&s_worker, NULL, worker_main, NULL) == 0)
            atomic_store(&s_worker_up, true);
        else
            s_sync = true;               /* no thread: serve inline */
    }
    return 0;
}

void zxcard_detach(void)
{
    if (!fngo_card_on)
        return;
    fngo_card_on = 0;
    zxhooks_refresh();
    if (s_tick_event >= 0)
        event_remove_type(s_tick_event);
    if (atomic_load(&s_worker_up))
    {
        atomic_store(&s_quit, true);
        fujilink_abort();
        pthread_join(s_worker, NULL);
        atomic_store(&s_worker_up, false);
    }
    fujilink_close();
    zx_power_lost();
    s_nmi_out = false;
    atomic_store(&s_reset_low, false);
    atomic_store(&s_reset_released, false);
}

bool zxcard_attached(void)
{
    return fngo_card_on != 0;
}

void zxcard_power_cycle(uint8_t model)
{
    if (!fngo_card_on)
        return;
    s_model = model;
    request(REQ_POWER_CYCLE, model, 0);
    atomic_store(&s_reset_low, false);
    atomic_store(&s_reset_released, false);
    s_nmi_out = false;
}

void zxcard_settings_change(uint8_t set, uint8_t clear)
{
    if (!s_initialised)
        return;
    request(REQ_SETTINGS, set, clear);
}

uint8_t zxcard_settings(void)
{
    return (uint8_t)atomic_load(&s_settings_seen);
}

void zxcard_set_forced_off(uint8_t forced_off)
{
    s_opts.forced_off = forced_off;
}

int zxcard_mode(void)
{
    return s_initialised ? zx_arena[FN_R_MODE] : ZXCARD_MODE_NATIVE;
}

bool zxcard_paged(void)
{
    return fngo_card_on && zx_bus.paged && !zx_bus.all_ram;
}

bool zxcard_link_up(void)
{
    return fngo_card_on && fujilink_up();
}

void zxcard_set_endpoint(const char *hostport)
{
    snprintf(s_endpoint, sizeof s_endpoint, "%s", hostport ? hostport : "");
    fujilink_set_endpoint(s_endpoint);
}

void zxcard_set_button(bool down)
{
    atomic_store(&s_button, down);
}

void zxcard_set_joystick(uint8_t bits)
{
    atomic_store(&s_joystick, bits);
}

bool zxcard_reset_low(void)
{
    return fngo_card_on && atomic_load(&s_reset_low);
}

bool zxcard_take_reset_release(void)
{
    return fngo_card_on && atomic_exchange(&s_reset_released, false);
}

bool zxcard_reset_busy(void)
{
    return fngo_card_on && (atomic_load(&s_reset_low) || atomic_load(&s_reset_released) ||
                            atomic_load(&s_slot_hold));
}

void zxcard_reset_seen(void)
{
    card_module_reset(0);
}

int zxcard_status(char *dst, int dstsz)
{
    const char *mode = "no card";
    if (fngo_card_on)
        switch (zxcard_mode())
        {
        case ZXCARD_MODE_SPECTRANET: mode = "SpectraNet"; break;
        case ZXCARD_MODE_CARTRIDGE:  mode = "FujiNet, cartridge"; break;
        default:                     mode = "FujiNet"; break;
        }
    char note[200];
    note_get(note, sizeof note);
    return snprintf(dst, (size_t)dstsz, "%s%s%s%s", mode,
                    !fngo_card_on ? "" : fujilink_up() ? ", linked" : ", link down",
                    note[0] ? ", " : "", note);
}

void zxcard_set_tap(void (*fn)(void *ctx, int dir, const uint8_t *frame, unsigned len),
                    void *ctx)
{
    fujilink_set_tap(fn, ctx);
}
