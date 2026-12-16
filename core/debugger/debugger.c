/*
 * debugger.c -- the zxdebug engine (core/include/zxdebug.h).
 *
 * Built on the hooks FUSE is patched with (core/zx/hooks.h): before every
 * opcode fetch, every CPU memory read and write (a write's hook fires BEFORE
 * it lands, so the value it replaces is still there to read), and every port
 * read and write; plus the host's frame hook, with FUSE's finished picture.
 * Attached, the opcode hook checks the stop request, the breakpoints and the
 * step mode; stopping PARKS the host thread right there, inside FUSE's
 * frame (a condition variable) until a window resumes it -- the CPU's own
 * progress is what stops, there is no "paused" flag a run loop polls.
 * Detached, no hook is installed, so a session that never opens the debugger
 * pays nothing.
 *
 * Threading. Everything public is called from UI threads; the hooks run on
 * the host thread (FUSE's owner). Every public call that reads or edits the
 * machine holds the host's run lock (zx_host_lock), which the host thread
 * holds while it runs a frame and lets go of between frames and while it is
 * parked here. Lock order: the run lock, then d->lock. While parked the host
 * refuses zx_host_call (FUSE belongs to a thread that is asleep), so
 * whatever needs FUSE's thread (a reset, a tape command) waits for a resume.
 *
 * The FujiNet trace stands apart: the card's link feeds it (fujitrace.c) from
 * session start, attached or not, on its own thread and under its own lock.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <ctype.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "debugger_internal.h"
#include "expr.h"
#include "fujitrace.h"
#include "z80dasm.h"

#include "card.h"
#include "hooks.h"
#include "host.h"

#define MAX_BP     128
#define TRACE_N    65536
#define IOEV_N     4096
#define CPU_SIZE   0x10000

#define SYS_PPC    0x5C45

enum { MODE_RUN = 0, MODE_STEP, MODE_OVER, MODE_OUT, MODE_RUNTO, MODE_SCANLINE, MODE_FRAME };

/* an access a breakpoint is matched against, and a condition sees */
typedef struct {
    int type;                    /* ZXDEBUG_BP_* */
    unsigned addr;
    unsigned value;
    unsigned old;                /* the value a write replaced; else the value */
} access_t;

struct zxdebug {
    pthread_mutex_t lock;
    pthread_cond_t cond;

    atomic_int attached;
    atomic_int stopped;          /* the host thread is parked */
    atomic_int stop_req;
    atomic_int mode;
    long count;                  /* step n / scanline n */
    uint16_t target;             /* run to; step over: the address after */
    uint16_t target_sp;          /* step over: SP the return comes back with */
    uint16_t out_sp;             /* step out: SP when it began */
    int out_prev_ret;            /* step out: the instruction just run was a return */
    int last_line;
    uint64_t target_frame;
    int was_attached;            /* across a power cycle */

    char reason[160];
    int reason_addr;
    atomic_uint generation;
    atomic_ullong stop_serial;   /* bumped by every park, once its reason is recorded */

    zxdebug_breakpoint brks[MAX_BP];
    int nbp, next_id;
    uint8_t map_exec[CPU_SIZE];      /* nonzero: an enabled exec bp covers it */
    uint8_t map_mem[CPU_SIZE];       /* ZXDEBUG_BP_READ / _WRITE bits */
    uint8_t map_exec_off[CPU_SIZE];  /* nonzero: only a disabled exec bp covers it */
    int have_port_bp, have_basic_bp;
    atomic_int break_pending;
    char break_reason[160];

    /* the access a condition sees as `value` / `addr` / `old` */
    access_t acc;
    int in_access;

    /* the instruction the hook last saw (the maker of the access in flight) */
    uint16_t cur_pc;
    uint64_t instructions;

    /* the instruction trace: its own lock, so a window reading it never waits
     * for a frame; the ring is allocated on the first enable */
    atomic_int trace_on;
    pthread_mutex_t trace_mtx;
    zxdebug_trace *ring;
    int ring_head, ring_count;

    zxdebug_io_event io_ev[IOEV_N];
    uint64_t io_total;

    zxdebug_video_state *video;

    symtab syms;

    /* the FujiNet trace, fed on the link's thread */
    pthread_mutex_t fuji_lock;
    fujitrace fuji;
};

static zxdebug *g_traced;        /* the engine the card link's tap feeds */

int zxdebug_running(void)
{
    return zx_host_is_running() && zx_host_machine() >= 0;
}

void zxdebug_lock(void)
{
    zx_host_lock();
}

void zxdebug_unlock(void)
{
    zx_host_unlock();
}

uint64_t zxdebug_tstates_total(const zxm_timing *t)
{
    return (uint64_t)t->frame * t->tstates_per_frame + t->tstates;
}

static void bump(zxdebug *d)
{
    atomic_fetch_add(&d->generation, 1);
}

zxdebug_video_state *zxdebug_video_of(zxdebug *d)
{
    return d->video;
}

static void decode(uint16_t addr, z80d_insn *ins)
{
    uint8_t code[4];
    for (int i = 0; i < 4; i++)
        code[i] = zxm_peek((uint16_t)(addr + i));
    z80_disassemble(ins, addr, code);
}

static int insn_len(uint16_t addr)
{
    z80d_insn ins;
    decode(addr, &ins);
    return ins.len ? ins.len : 1;
}

/* ---- expressions ---------------------------------------------------------- */

const char *const zxdebug_reg_names[] = {
    "a", "f", "b", "c", "d", "e", "h", "l", "af", "bc", "de", "hl", "ix", "iy", "sp", "pc",
    "i", "r", "af'", "bc'", "de'", "hl'", "ixh", "ixl", "iyh", "iyl", "im", "iff1", "iff2",
    "sf", "zf", "hf", "pf", "nf", "cf", "tstates", "line", "frame", "value", "old", "addr",
    NULL,
};

static uint8_t expr_read(void *user, int space, uint32_t addr)
{
    (void)user;
    if (!zxdebug_running() || space < 0 || space > ZX_SPACE_CARD)
        return 0xff;
    return zxm_space_peek(space, addr);
}

static int expr_name(void *user, const char *raw, long *out)
{
    zxdebug *d = user;
    char name[64];
    size_t idx;

    for (idx = 0; raw[idx] && idx + 1 < sizeof name; idx++)
        name[idx] = (char)tolower((unsigned char)raw[idx]);
    name[idx] = '\0';

    if (d->in_access)
    {
        const access_t *a = &d->acc;
        if (!strcmp(name, "value")) { *out = (long)a->value; return 1; }
        if (!strcmp(name, "old"))   { *out = (long)a->old; return 1; }
        if (!strcmp(name, "addr"))  { *out = (long)a->addr; return 1; }
    }
    if (zxdebug_running())
    {
        zxm_regs r;
        zxm_timing t;
        zxm_regs_get(&r);
        static const struct { const char *n; int shift; int w; } regs8[] = {
            {"a", 8, 0}, {"f", 0, 0}, {"b", 8, 1}, {"c", 0, 1}, {"d", 8, 2}, {"e", 0, 2},
            {"h", 8, 3}, {"l", 0, 3}, {"ixh", 8, 4}, {"ixl", 0, 4}, {"iyh", 8, 5}, {"iyl", 0, 5},
        };
        const uint16_t w[6] = { r.af, r.bc, r.de, r.hl, r.ix, r.iy };
        for (unsigned i = 0; i < sizeof regs8 / sizeof regs8[0]; i++)
            if (!strcmp(name, regs8[i].n))
            {
                *out = (w[regs8[i].w] >> regs8[i].shift) & 0xff;
                return 1;
            }
        if (!strcmp(name, "af"))   { *out = r.af; return 1; }
        if (!strcmp(name, "bc"))   { *out = r.bc; return 1; }
        if (!strcmp(name, "de"))   { *out = r.de; return 1; }
        if (!strcmp(name, "hl"))   { *out = r.hl; return 1; }
        if (!strcmp(name, "ix"))   { *out = r.ix; return 1; }
        if (!strcmp(name, "iy"))   { *out = r.iy; return 1; }
        if (!strcmp(name, "sp"))   { *out = r.sp; return 1; }
        if (!strcmp(name, "pc"))   { *out = r.pc; return 1; }
        if (!strcmp(name, "i"))    { *out = r.i; return 1; }
        if (!strcmp(name, "r"))    { *out = r.r; return 1; }
        if (!strcmp(name, "af'") || !strcmp(name, "af_")) { *out = r.af_; return 1; }
        if (!strcmp(name, "bc'") || !strcmp(name, "bc_")) { *out = r.bc_; return 1; }
        if (!strcmp(name, "de'") || !strcmp(name, "de_")) { *out = r.de_; return 1; }
        if (!strcmp(name, "hl'") || !strcmp(name, "hl_")) { *out = r.hl_; return 1; }
        if (!strcmp(name, "im"))   { *out = r.im; return 1; }
        if (!strcmp(name, "iff1")) { *out = r.iff1; return 1; }
        if (!strcmp(name, "iff2")) { *out = r.iff2; return 1; }
        if (!strcmp(name, "sf") || !strcmp(name, "s")) { *out = (r.af >> 7) & 1; return 1; }
        if (!strcmp(name, "zf") || !strcmp(name, "z")) { *out = (r.af >> 6) & 1; return 1; }
        if (!strcmp(name, "hf")) { *out = (r.af >> 4) & 1; return 1; }
        if (!strcmp(name, "pf") || !strcmp(name, "pv")) { *out = (r.af >> 2) & 1; return 1; }
        if (!strcmp(name, "nf") || !strcmp(name, "n")) { *out = (r.af >> 1) & 1; return 1; }
        if (!strcmp(name, "cf")) { *out = r.af & 1; return 1; }
        zxm_timing_get(&t);
        if (!strcmp(name, "tstates")) { *out = (long)t.tstates; return 1; }
        if (!strcmp(name, "line") || !strcmp(name, "vpos")) { *out = t.line; return 1; }
        if (!strcmp(name, "hpos")) { *out = t.tstate_in_line; return 1; }
        if (!strcmp(name, "frame")) { *out = (long)t.frame; return 1; }
        if (!strcmp(name, "cycles")) { *out = (long)zxdebug_tstates_total(&t); return 1; }
    }
    {
        int adr = symtab_find(&d->syms, raw);
        if (adr >= 0)
        {
            *out = adr;
            return 1;
        }
    }
    return 0;
}

/* Run lock held. */
static int eval_locked(zxdebug *d, const char *text, long *out, char *err, int errsz)
{
    expr_ctx ctx = { expr_name, expr_read, d };
    return expr_eval(text, &ctx, out, err, errsz);
}

int zxdebug_eval(zxdebug *d, const char *text, long *out, char *err, int errsz)
{
    int res;
    zx_host_lock();
    res = eval_locked(d, text, out, err, errsz);
    zx_host_unlock();
    return res;
}

/* ---- the hooks (host thread, run lock held) ------------------------------- */

static void trace_record(zxdebug *d, uint16_t pc)
{
    zxdebug_trace *e;
    zxm_regs r;
    zxm_timing t;

    if (zxcard_reset_low())
        return;
    pthread_mutex_lock(&d->trace_mtx);
    if (!d->ring)
    {
        pthread_mutex_unlock(&d->trace_mtx);
        return;
    }
    zxm_regs_get(&r);
    zxm_timing_get(&t);
    e = &d->ring[d->ring_head];
    e->pc = pc;
    e->af = r.af;
    e->bc = r.bc;
    e->de = r.de;
    e->hl = r.hl;
    e->ix = r.ix;
    e->iy = r.iy;
    e->sp = r.sp;
    for (int i = 0; i < 4; i++)
        e->bytes[i] = zxm_peek((uint16_t)(pc + i));
    {
        z80d_insn ins;
        z80_disassemble(&ins, pc, e->bytes);
        e->len = ins.len;
    }
    e->cycles = zxdebug_tstates_total(&t);
    e->vpos = (int16_t)t.line;
    e->hpos = (int16_t)t.tstate_in_line;
    e->frame = t.frame;
    e->card_paged = zxcard_paged();
    d->ring_head = (d->ring_head + 1) % TRACE_N;
    if (d->ring_count < TRACE_N)
        d->ring_count++;
    pthread_mutex_unlock(&d->trace_mtx);
}

static int cond_true(zxdebug *d, const zxdebug_breakpoint *b)
{
    long val = 0;
    char err[64];
    if (!b->condition[0])
        return 1;
    if (eval_locked(d, b->condition, &val, err, sizeof err) != 0)
        return 1;   /* a condition that no longer evaluates stops, rather than hides */
    return val != 0;
}

/* Park until a window resumes. Host thread, run lock held, d->lock not; lets
 * go of the run lock while parked. */
static void park(zxdebug *d, uint16_t pc, const char *reason)
{
    /* the picture as far as FUSE has drawn it */
    zx_host_publish_frame();

    pthread_mutex_lock(&d->lock);
    snprintf(d->reason, sizeof d->reason, "%s", reason);
    d->reason_addr = pc;
    atomic_store(&d->mode, MODE_RUN);
    atomic_store(&d->stop_req, 0);
    /* the reason is recorded above; only now may a poller see "stopped", and
     * the serial moves before it so a stop is never seen with the old one */
    atomic_fetch_add(&d->stop_serial, 1);
    atomic_store(&d->stopped, 1);
    bump(d);
    zx_host_set_parked(true);
    zx_host_park_release();
    while (atomic_load(&d->stopped) && atomic_load(&d->attached))
        pthread_cond_wait(&d->cond, &d->lock);
    atomic_store(&d->stopped, 0);
    pthread_mutex_unlock(&d->lock);
    zx_host_park_reacquire();
    zx_host_set_parked(false);
}

/* Why an access stopped the machine; `pc` is the instruction that made it
 * (the stop lands at the next instruction). */
static void access_reason(const access_t *a, uint16_t pc, char *dst, size_t size)
{
    switch (a->type)
    {
    case ZXDEBUG_BP_READ:
        snprintf(dst, size, "read $%04X = $%02X at $%04X", a->addr, a->value & 0xff, pc);
        break;
    case ZXDEBUG_BP_WRITE:
        snprintf(dst, size, "wrote $%04X = $%02X (was $%02X) at $%04X", a->addr, a->value & 0xff,
                 a->old & 0xff, pc);
        break;
    case ZXDEBUG_BP_PORT_IN:
        snprintf(dst, size, "in $%04X = $%02X at $%04X", a->addr, a->value & 0xff, pc);
        break;
    case ZXDEBUG_BP_PORT_OUT:
        snprintf(dst, size, "out $%04X = $%02X at $%04X", a->addr, a->value & 0xff, pc);
        break;
    case ZXDEBUG_BP_BASIC:
        snprintf(dst, size, "BASIC line %u at $%04X", a->addr, pc);
        break;
    default:
        snprintf(dst, size, "breakpoint at $%04X", pc);
        break;
    }
}

/* One breakpoint check for an access (d->lock and the run lock held).
 * Returns 1 and arms the stop when one hits. */
static int hit_check(zxdebug *d, const access_t *a)
{
    int hit = 0;

    if (atomic_load(&d->break_pending))
        return 1;
    d->acc = *a;
    d->in_access = 1;
    for (int i = 0; i < d->nbp; i++)
    {
        zxdebug_breakpoint *b = &d->brks[i];
        if (!b->enabled || !(b->type & a->type))
            continue;
        if (a->addr < b->start || a->addr > b->end)
            continue;
        if (!cond_true(d, b))
            continue;
        b->hits++;
        access_reason(a, d->cur_pc, d->break_reason, sizeof d->break_reason);
        atomic_store(&d->break_pending, 1);
        hit = 1;
        break;
    }
    d->in_access = 0;
    return hit;
}

static int is_ret_at(uint16_t pc)
{
    z80d_insn ins;
    decode(pc, &ins);
    return (ins.flags & Z80D_RET) != 0;
}

/* Does the step mode say stop here? */
static int mode_stops(zxdebug *d, uint16_t pc, const char **why)
{
    switch (atomic_load(&d->mode))
    {
    case MODE_STEP:
        if (--d->count <= 0)
        {
            *why = "step";
            return 1;
        }
        break;
    case MODE_OVER:
    {
        zxm_regs r;
        zxm_regs_get(&r);
        if (pc == d->target && r.sp == d->target_sp)
        {
            *why = "step over";
            return 1;
        }
        break;
    }
    case MODE_OUT:
    {
        /* the return just ran: it left the routine when SP is now above where
         * it was; a deeper routine's own return (or an interrupt's) does not */
        zxm_regs r;
        zxm_regs_get(&r);
        if (d->out_prev_ret && r.sp > d->out_sp)
        {
            *why = "step out";
            return 1;
        }
        d->out_prev_ret = is_ret_at(pc);
        break;
    }
    case MODE_RUNTO:
        if (pc == d->target)
        {
            *why = "run to";
            return 1;
        }
        break;
    case MODE_SCANLINE:
    {
        zxm_timing t;
        zxm_timing_get(&t);
        if (t.line != d->last_line)
        {
            d->last_line = t.line;
            if (--d->count <= 0)
            {
                *why = "scanline";
                return 1;
            }
        }
        break;
    }
    case MODE_FRAME:
    {
        zxm_timing t;
        zxm_timing_get(&t);
        if (t.frame >= d->target_frame)
        {
            *why = "frame";
            return 1;
        }
        break;
    }
    default:
        break;
    }
    return 0;
}

static void on_opcode(void *ctx, uint16_t pc)
{
    zxdebug *d = ctx;
    char why[160];
    const char *mode_why = NULL;
    int stop = 0;

    d->cur_pc = pc;
    d->instructions++;

    if (atomic_load_explicit(&d->trace_on, memory_order_relaxed))
        trace_record(d, pc);

    if (atomic_load(&d->break_pending))
    {
        atomic_store(&d->break_pending, 0);
        pthread_mutex_lock(&d->lock);
        snprintf(why, sizeof why, "%s", d->break_reason);
        pthread_mutex_unlock(&d->lock);
        stop = 1;
    }
    else if (atomic_load(&d->stop_req))
    {
        snprintf(why, sizeof why, "stopped");
        stop = 1;
    }
    else if (d->map_exec[pc])
    {
        pthread_mutex_lock(&d->lock);
        for (int i = 0; i < d->nbp; i++)
        {
            zxdebug_breakpoint *b = &d->brks[i];
            if (b->enabled && (b->type & ZXDEBUG_BP_EXEC) && pc >= b->start && pc <= b->end)
            {
                d->acc.type = ZXDEBUG_BP_EXEC;
                d->acc.addr = pc;
                d->acc.value = zxm_peek(pc);
                d->acc.old = d->acc.value;
                d->in_access = 1;
                if (cond_true(d, b))
                {
                    b->hits++;
                    snprintf(why, sizeof why, "breakpoint: exec $%04X", pc);
                    stop = 1;
                }
                d->in_access = 0;
                if (stop)
                    break;
            }
        }
        pthread_mutex_unlock(&d->lock);
    }
    if (!stop && mode_stops(d, pc, &mode_why))
    {
        snprintf(why, sizeof why, "%s", mode_why);
        stop = 1;
    }
    if (stop)
        park(d, pc, why);
}

/* The ports the event log keeps. */
static int port_logged(uint16_t port)
{
    return zxdebug_port_name(port) != NULL;
}

static void io_log(zxdebug *d, uint16_t port, uint8_t value, int is_write)
{
    zxdebug_io_event *e = &d->io_ev[d->io_total % IOEV_N];
    zxm_timing t;
    zxm_timing_get(&t);
    e->cycle = zxdebug_tstates_total(&t);
    e->frame = t.frame;
    e->pc = d->cur_pc;
    e->port = port;
    e->value = value;
    e->is_write = (uint8_t)is_write;
    d->io_total++;
}

static void on_port(zxdebug *d, uint16_t port, uint8_t value, int is_write)
{
    if (port_logged(port))
        io_log(d, port, value, is_write);
    if (d->have_port_bp && !atomic_load(&d->break_pending))
    {
        access_t a;
        a.type = is_write ? ZXDEBUG_BP_PORT_OUT : ZXDEBUG_BP_PORT_IN;
        a.addr = port;
        a.value = value;
        a.old = value;
        pthread_mutex_lock(&d->lock);
        hit_check(d, &a);
        pthread_mutex_unlock(&d->lock);
    }
}

static void on_port_read(void *ctx, uint16_t port, uint8_t value)
{
    on_port(ctx, port, value, 0);
}

static void on_port_write(void *ctx, uint16_t port, uint8_t value)
{
    on_port(ctx, port, value, 1);
}

static void on_mem_read(void *ctx, uint16_t addr)
{
    zxdebug *d = ctx;
    access_t a;

    if (!(d->map_mem[addr] & ZXDEBUG_BP_READ) || atomic_load(&d->break_pending))
        return;
    a.type = ZXDEBUG_BP_READ;
    a.addr = addr;
    a.value = zxm_peek(addr);
    a.old = a.value;
    pthread_mutex_lock(&d->lock);
    hit_check(d, &a);
    pthread_mutex_unlock(&d->lock);
}

/* Before a write lands: the screen's bookkeeping, a BASIC line starting
 * (the interpreter stores PPC, its high byte last), and the write
 * breakpoints. */
static void on_mem_write(void *ctx, uint16_t addr, uint8_t value)
{
    zxdebug *d = ctx;
    int num;
    uint32_t off;
    const uint8_t old = zxm_peek(addr);

    if (d->video && zxm_where(addr, &num, &off, 1) == ZXM_RAM && off < 0x1B00)
    {
        zxm_state st;
        zxm_state_get(&st);
        if (num == st.screen_bank)
        {
            zxm_timing t;
            zxm_timing_get(&t);
            zxdebug_video_write(d->video, (uint16_t)off, value, old, d->cur_pc, &t);
        }
    }
    if (atomic_load(&d->break_pending))
        return;
    if (d->have_basic_bp && addr == SYS_PPC + 1)
    {
        access_t a;
        a.type = ZXDEBUG_BP_BASIC;
        a.addr = (unsigned)zxm_peek(SYS_PPC) | ((unsigned)value << 8);
        a.value = a.addr;
        a.old = a.addr;
        pthread_mutex_lock(&d->lock);
        hit_check(d, &a);
        pthread_mutex_unlock(&d->lock);
        if (atomic_load(&d->break_pending))
            return;
    }
    if (d->map_mem[addr] & ZXDEBUG_BP_WRITE)
    {
        access_t a;
        a.type = ZXDEBUG_BP_WRITE;
        a.addr = addr;
        a.value = value;
        a.old = old;
        pthread_mutex_lock(&d->lock);
        hit_check(d, &a);
        pthread_mutex_unlock(&d->lock);
    }
}

static void on_frame(void *ctx, const uint8_t *indices, int w, int h)
{
    zxdebug *d = ctx;
    if (d->video)
        zxdebug_video_frame(d->video, indices, w, h);
}

static const zxhooks_debug k_hooks = {
    on_opcode, on_mem_read, on_mem_write, on_port_read, on_port_write,
};

/* Rebuild the lookup maps. The run lock and d->lock held. */
static void rebuild_locked(zxdebug *d)
{
    memset(d->map_exec, 0, sizeof d->map_exec);
    memset(d->map_exec_off, 0, sizeof d->map_exec_off);
    memset(d->map_mem, 0, sizeof d->map_mem);
    d->have_port_bp = 0;
    d->have_basic_bp = 0;
    for (int i = 0; i < d->nbp; i++)
    {
        const zxdebug_breakpoint *b = &d->brks[i];
        if (b->type & (ZXDEBUG_BP_PORT_IN | ZXDEBUG_BP_PORT_OUT))
        {
            if (b->enabled)
                d->have_port_bp = 1;
            continue;
        }
        if (b->type & ZXDEBUG_BP_BASIC)
        {
            if (b->enabled)
                d->have_basic_bp = 1;
            continue;
        }
        if (!b->enabled)
        {
            if (b->type & ZXDEBUG_BP_EXEC)
                for (unsigned a = b->start; a <= b->end; a++)
                    d->map_exec_off[a] = 1;
            continue;
        }
        if (b->type & ZXDEBUG_BP_EXEC)
            for (unsigned a = b->start; a <= b->end; a++)
                d->map_exec[a] = 1;
        if (b->type & (ZXDEBUG_BP_READ | ZXDEBUG_BP_WRITE))
            for (unsigned a = b->start; a <= b->end; a++)
                d->map_mem[a] |= (uint8_t)(b->type & (ZXDEBUG_BP_READ | ZXDEBUG_BP_WRITE));
    }
}

/* ---- lifecycle -------------------------------------------------------------- */

zxdebug *zxdebug_create(void)
{
    zxdebug *d = calloc(1, sizeof *d);
    if (!d)
        return NULL;
    pthread_mutex_init(&d->lock, NULL);
    pthread_cond_init(&d->cond, NULL);
    pthread_mutex_init(&d->fuji_lock, NULL);
    pthread_mutex_init(&d->trace_mtx, NULL);
    fujitrace_init(&d->fuji);
    d->next_id = 1;
    d->reason_addr = -1;
    symtab_init(&d->syms);
    return d;
}

void zxdebug_free(zxdebug *d)
{
    if (!d)
        return;
    if (g_traced == d)
    {
        zxcard_set_tap(NULL, NULL);
        g_traced = NULL;
    }
    zxdebug_detach(d);
    zx_host_lock();
    zxdebug_video_free(d->video);
    d->video = NULL;
    zx_host_unlock();
    symtab_free(&d->syms);
    pthread_mutex_destroy(&d->lock);
    pthread_cond_destroy(&d->cond);
    pthread_mutex_destroy(&d->fuji_lock);
    pthread_mutex_destroy(&d->trace_mtx);
    free(d->ring);
    free(d);
}

/* the card link's thread */
static void fuji_tap(void *user, int dir, const uint8_t *buf, unsigned len)
{
    zxdebug *d = user;
    pthread_mutex_lock(&d->fuji_lock);
    fujitrace_feed(&d->fuji, dir, buf, len);
    pthread_mutex_unlock(&d->fuji_lock);
}

void zxdebug_fujinet_install(zxdebug *d)
{
    if (!d)
        return;
    g_traced = d;
    zxcard_set_tap(fuji_tap, d);
}

/* run lock held */
static void hook(zxdebug *d)
{
    if (!zxdebug_running())
        return;
    if (!d->video)
        d->video = zxdebug_video_new();
    zxdebug_video_reset(d->video);
    {
        /* attaching stops the machine at once: the Display view starts from
         * FUSE's picture as it stands, not from black */
        int w = 0, h = 0;
        const uint8_t *fb = zxm_framebuffer(&w, &h);
        if (fb)
            zxdebug_video_frame(d->video, fb, w, h);
    }
    d->io_total = 0;
    {
        zxm_regs r;
        zxm_regs_get(&r);
        d->cur_pc = r.pc;
    }
    zx_host_set_debug_frame_hook(on_frame, d);
    zxhooks_set_debug(&k_hooks, d, ZXHOOK_INSTR | ZXHOOK_MEM | ZXHOOK_PORT);
}

static void unhook(zxdebug *d)
{
    (void)d;
    zxhooks_set_debug(NULL, NULL, 0);
    zx_host_set_debug_frame_hook(NULL, NULL);
}

void zxdebug_attach(zxdebug *d)
{
    if (!d)
        return;
    zx_host_lock();
    pthread_mutex_lock(&d->lock);
    if (!atomic_load(&d->attached))
    {
        atomic_store(&d->attached, 1);
        atomic_store(&d->stop_req, 1);
        atomic_store(&d->mode, MODE_RUN);
        atomic_store(&d->break_pending, 0);
        hook(d);
    }
    bump(d);
    pthread_mutex_unlock(&d->lock);
    zx_host_unlock();
}

void zxdebug_detach(zxdebug *d)
{
    if (!d)
        return;
    /* unpark first: a parked host thread holds no run lock, but the hooks
     * must not be swapped under a thread that is about to wake inside one */
    pthread_mutex_lock(&d->lock);
    atomic_store(&d->attached, 0);
    atomic_store(&d->stop_req, 0);
    atomic_store(&d->mode, MODE_RUN);
    pthread_cond_broadcast(&d->cond);
    pthread_mutex_unlock(&d->lock);
    zx_host_lock();
    pthread_mutex_lock(&d->lock);
    unhook(d);
    bump(d);
    pthread_mutex_unlock(&d->lock);
    zx_host_unlock();
    /* wait for the parked thread to leave the hook */
    for (int i = 0; i < 2000 && atomic_load(&d->stopped); i++)
    {
        struct timespec ts = { 0, 1000000L };
        nanosleep(&ts, NULL);
    }
}

int zxdebug_is_attached(zxdebug *d)
{
    return d && atomic_load(&d->attached);
}

void zxdebug_power_down(zxdebug *d)
{
    if (!d)
        return;
    d->was_attached = atomic_load(&d->attached);
    zxdebug_detach(d);
}

void zxdebug_power_up(zxdebug *d)
{
    int want;
    if (!d)
        return;
    want = d->was_attached || atomic_load(&d->attached);
    atomic_store(&d->attached, 0);
    if (want)
        zxdebug_attach(d);
    d->was_attached = 0;
}

symtab *zxdebug_symbols(zxdebug *d)
{
    return &d->syms;
}

int zxdebug_is_stopped(zxdebug *d)
{
    return d && atomic_load(&d->stopped);
}

void zxdebug_stop(zxdebug *d)
{
    if (!d)
        return;
    if (!atomic_load(&d->attached))
        zxdebug_attach(d);
    atomic_store(&d->stop_req, 1);
}

/* Leave the parked state with a mode. */
static void launch(zxdebug *d, int mode)
{
    pthread_mutex_lock(&d->lock);
    atomic_store(&d->mode, mode);
    atomic_store(&d->stop_req, 0);
    atomic_store(&d->stopped, 0);
    pthread_cond_broadcast(&d->cond);
    bump(d);
    pthread_mutex_unlock(&d->lock);
}

void zxdebug_resume(zxdebug *d)
{
    if (d && atomic_load(&d->stopped))
        launch(d, MODE_RUN);
}

int zxdebug_stop_reason(zxdebug *d, char *dst, int dstsz, int *address)
{
    int n;
    if (!d || !dst || dstsz <= 0)
        return 0;
    pthread_mutex_lock(&d->lock);
    if (atomic_load(&d->stopped))
    {
        n = snprintf(dst, (size_t)dstsz, "%s", d->reason);
        if (d->reason_addr >= 0 && !strchr(d->reason, '$') && n < dstsz)
            n += snprintf(dst + n, (size_t)(dstsz - n), " at $%04X", d->reason_addr);
        if (n >= dstsz)
            n = dstsz - 1;
        if (address)
            *address = d->reason_addr;
    }
    else
    {
        n = snprintf(dst, (size_t)dstsz, "running");
        if (address)
            *address = -1;
    }
    pthread_mutex_unlock(&d->lock);
    return n;
}

uint64_t zxdebug_stop_serial(zxdebug *d)
{
    return d ? (uint64_t)atomic_load(&d->stop_serial) : 0;
}

unsigned zxdebug_generation(zxdebug *d)
{
    return d ? atomic_load(&d->generation) : 0;
}

/* ---- stepping ---------------------------------------------------------------- */

void zxdebug_step_n(zxdebug *d, int n)
{
    if (!d || !atomic_load(&d->stopped))
        return;
    d->count = n > 0 ? n : 1;
    launch(d, MODE_STEP);
}

void zxdebug_step(zxdebug *d)
{
    zxdebug_step_n(d, 1);
}

void zxdebug_step_over(zxdebug *d)
{
    int over = 0;

    if (!d)
        return;
    zx_host_lock();
    if (zxdebug_running() && atomic_load(&d->stopped))
    {
        zxm_regs r;
        z80d_insn ins;
        zxm_regs_get(&r);
        decode(r.pc, &ins);
        /* a CALL or RST comes back to the instruction after it with SP where
         * it was; a block instruction repeats itself until it falls through */
        if (ins.flags & (Z80D_CALL | Z80D_RST | Z80D_BLOCK | Z80D_HALT))
        {
            d->target = (uint16_t)(r.pc + ins.len);
            d->target_sp = r.sp;
            over = 1;
        }
    }
    zx_host_unlock();
    if (over)
        launch(d, MODE_OVER);
    else
        zxdebug_step(d);
}

void zxdebug_step_out(zxdebug *d)
{
    int good = 0;

    if (!d)
        return;
    zx_host_lock();
    if (zxdebug_running() && atomic_load(&d->stopped))
    {
        zxm_regs r;
        zxm_regs_get(&r);
        /* the hook sees the instructions AFTER the one the machine is stopped
         * at, so that one is judged here */
        d->out_sp = r.sp;
        d->out_prev_ret = is_ret_at(r.pc);
        good = 1;
    }
    zx_host_unlock();
    if (good)
        launch(d, MODE_OUT);
}

void zxdebug_scanline(zxdebug *d, int n)
{
    int good = 0;

    if (!d)
        return;
    zx_host_lock();
    if (zxdebug_running() && atomic_load(&d->stopped))
    {
        zxm_timing t;
        zxm_timing_get(&t);
        d->last_line = t.line;
        d->count = n > 0 ? n : 1;
        good = 1;
    }
    zx_host_unlock();
    if (good)
        launch(d, MODE_SCANLINE);
}

void zxdebug_frame(zxdebug *d, int n)
{
    int good = 0;

    if (!d)
        return;
    zx_host_lock();
    if (zxdebug_running() && atomic_load(&d->stopped))
    {
        zxm_timing t;
        zxm_timing_get(&t);
        d->target_frame = t.frame + (uint64_t)(n > 0 ? n : 1);
        good = 1;
    }
    zx_host_unlock();
    if (good)
        launch(d, MODE_FRAME);
}

void zxdebug_run_to(zxdebug *d, uint16_t addr)
{
    if (!d || !atomic_load(&d->stopped))
        return;
    d->target = addr;
    launch(d, MODE_RUNTO);
}

/* ---- CPU ---------------------------------------------------------------------- */

static void cpu_get_locked(zxdebug *d, zxdebug_cpu *o)
{
    zxm_regs r;
    zxm_timing t;

    memset(o, 0, sizeof *o);
    o->pc = -1;
    if (!zxdebug_running())
        return;
    zxm_regs_get(&r);
    zxm_timing_get(&t);
    o->pc = r.pc;
    o->sp = r.sp;
    o->af = r.af;
    o->bc = r.bc;
    o->de = r.de;
    o->hl = r.hl;
    o->ix = r.ix;
    o->iy = r.iy;
    o->af_ = r.af_;
    o->bc_ = r.bc_;
    o->de_ = r.de_;
    o->hl_ = r.hl_;
    o->i = r.i;
    o->r = r.r;
    o->im = r.im;
    o->iff1 = r.iff1;
    o->iff2 = r.iff2;
    o->halted = r.halted;
    o->sf = (r.af >> 7) & 1;
    o->zf = (r.af >> 6) & 1;
    o->yf = (r.af >> 5) & 1;
    o->hf = (r.af >> 4) & 1;
    o->xf = (r.af >> 3) & 1;
    o->pf = (r.af >> 2) & 1;
    o->nf = (r.af >> 1) & 1;
    o->cf = r.af & 1;
    o->stack_n = (int)(sizeof o->stack / sizeof o->stack[0]);
    for (int i = 0; i < o->stack_n; i++)
    {
        const uint16_t a = (uint16_t)(r.sp + 2 * i);
        o->stack[i] = (uint16_t)(zxm_peek(a) | (zxm_peek((uint16_t)(a + 1)) << 8));
    }
    o->tstates = zxdebug_tstates_total(&t);
    o->instructions = d ? d->instructions : 0;
    o->frame_tstates = t.tstates;
    o->vpos = t.line;
    o->hpos = t.tstate_in_line;
    o->frame = t.frame;
    o->cpu_hz = t.cpu_hz;
    o->machine = t.machine;
    o->in_reset = zxcard_reset_low();
}

void zxdebug_cpu_get(zxdebug *d, zxdebug_cpu *out)
{
    zx_host_lock();
    cpu_get_locked(d, out);
    zx_host_unlock();
}

const char *zxdebug_reg_name(int reg)
{
    static const char *const names[ZX_REG_COUNT] = {
        "A", "F", "BC", "DE", "HL", "IX", "IY", "SP", "PC", "AF'", "BC'", "DE'", "HL'",
        "I", "R", "IM", "IFF1", "IFF2", "S", "Z", "H", "P/V", "N", "C",
    };
    return reg >= 0 && reg < ZX_REG_COUNT ? names[reg] : "?";
}

void zxdebug_cpu_set(zxdebug *d, int reg, int value)
{
    if (!d)
        return;
    zx_host_lock();
    if (!zxdebug_running() || !atomic_load(&d->stopped))
    {
        zx_host_unlock();
        return;
    }
    zxm_reg_set(reg, value);
    if (reg == ZX_REG_PC)
    {
        pthread_mutex_lock(&d->lock);
        d->cur_pc = (uint16_t)value;
        d->reason_addr = (uint16_t)value;
        pthread_mutex_unlock(&d->lock);
    }
    zx_host_unlock();
    bump(d);
}

/* ---- memory ------------------------------------------------------------------- */

int zxdebug_space_size(zxdebug *d, int space)
{
    int n = 0;
    (void)d;
    zx_host_lock();
    if (zxdebug_running())
        n = (int)zxm_space_size(space);
    zx_host_unlock();
    return n;
}

const char *zxdebug_space_name(int space)
{
    static const char *const names[4] = { "CPU", "RAM banks", "ROMs", "Card pages" };
    return space >= 0 && space <= ZX_SPACE_CARD ? names[space] : "?";
}

int zxdebug_read(zxdebug *d, int space, uint32_t addr, uint8_t *dst, int n)
{
    int ok;
    (void)d;
    if (space < 0 || space > ZX_SPACE_CARD || n <= 0 || !dst)
        return 0;
    zx_host_lock();
    ok = zxdebug_running();
    if (ok)
        for (int i = 0; i < n; i++)
            dst[i] = zxm_space_peek(space, addr + (uint32_t)i);
    zx_host_unlock();
    return ok ? n : 0;
}

void zxdebug_write(zxdebug *d, int space, uint32_t addr, uint8_t value)
{
    int ok;
    if (!d || space < 0 || space > ZX_SPACE_CARD)
        return;
    zx_host_lock();
    ok = zxdebug_running();
    /* an edit is not the program's access: it bypasses the hooks */
    if (ok)
        zxm_space_poke(space, addr, value);
    zx_host_unlock();
    if (ok)
        bump(d);
}

/* ---- labels ---------------------------------------------------------------------- */

int zxdebug_label_address(zxdebug *d, const char *label)
{
    int a;
    if (!d)
        return -1;
    zx_host_lock();
    a = symtab_find(&d->syms, label);
    zx_host_unlock();
    return a;
}

int zxdebug_address_label(zxdebug *d, uint16_t addr, char *dst, int dstsz)
{
    const char *lab;
    int n;
    if (!d || !dst || dstsz <= 0)
        return 0;
    zx_host_lock();
    lab = symtab_lookup(&d->syms, addr, SYM_BANK_ANY);
    n = snprintf(dst, (size_t)dstsz, "%s", lab ? lab : "");
    zx_host_unlock();
    return n < dstsz ? n : dstsz - 1;
}

int zxdebug_set_label(zxdebug *d, uint16_t addr, const char *label)
{
    if (!d)
        return -1;
    zx_host_lock();
    symtab_remove_at(&d->syms, addr);
    if (label && *label)
        symtab_add(&d->syms, addr, SYM_BANK_ANY, label, 0);
    zx_host_unlock();
    bump(d);
    return 0;
}

int zxdebug_load_symbols(zxdebug *d, const char *path, char *msg, int msgsz)
{
    int n;
    if (!d)
        return -1;
    if (!path || !*path)
    {
        if (msg && msgsz > 0)
            snprintf(msg, (size_t)msgsz, "Choose a symbol file (.map, .sym or a plain list).");
        return -1;
    }
    zx_host_lock();
    n = symtab_load(&d->syms, path, msg, msgsz);
    zx_host_unlock();
    bump(d);
    return n;
}

/* ---- disassembly ------------------------------------------------------------------ */

/* "CALL  $0556": the mnemonic in a column of six */
static void format_dasm(const char *text, char *dst, size_t size)
{
    const char *sp = strchr(text, ' ');
    if (sp && sp - text < 6)
        snprintf(dst, size, "%-6.*s%s", (int)(sp - text), text, sp + 1);
    else
        snprintf(dst, size, "%s", text);
}

/* The instruction's IN/OUT port, when it names one: IN A,(n) / OUT (n),A
 * with A's value for the high byte. */
static int port_of(const z80d_insn *ins, uint16_t *port)
{
    if (ins->len == 2 && (ins->bytes[0] == 0xDB || ins->bytes[0] == 0xD3))
    {
        zxm_regs r;
        zxm_regs_get(&r);
        *port = (uint16_t)((r.af & 0xFF00) | ins->bytes[1]);
        return 1;
    }
    return 0;
}

static void fill_line(zxdebug *d, uint16_t addr, zxdebug_line *line, uint16_t pc)
{
    z80d_insn ins;
    const char *lab;
    uint16_t port;

    memset(line, 0, sizeof *line);
    decode(addr, &ins);
    format_dasm(ins.text, line->disasm, sizeof line->disasm);
    line->length = ins.len ? ins.len : 1;
    line->address = addr;
    line->is_pc = addr == pc;
    line->has_breakpoint = d->map_exec[addr] != 0;
    line->bp_disabled = !line->has_breakpoint && d->map_exec_off[addr] != 0;
    for (int i = 0, off = 0; i < line->length && off < (int)sizeof line->bytes - 3; i++)
        off += snprintf(line->bytes + off, sizeof line->bytes - (size_t)off, "%s%02X", i ? " " : "",
                        ins.bytes[i]);
    lab = symtab_lookup(&d->syms, addr, SYM_BANK_ANY);
    if (lab)
        snprintf(line->label, sizeof line->label, "%s", lab);
    if (port_of(&ins, &port))
    {
        const char *pn = zxdebug_port_name(port);
        if (pn)
            snprintf(line->comment, sizeof line->comment, "%s", pn);
    }
    else if (ins.flags & (Z80D_JUMP | Z80D_CALL | Z80D_RST) || ins.target)
    {
        uint16_t tgt = ins.target;
        if ((ins.flags & Z80D_RST) && !tgt)
            tgt = (uint16_t)(ins.bytes[0] & 0x38);
        const char *name = symtab_lookup(&d->syms, tgt, SYM_BANK_ANY);
        if (name)
            snprintf(line->comment, sizeof line->comment, "%s", name);
        else if ((ins.flags & (Z80D_JUMP | Z80D_CALL)) && tgt >= 0x3FF8 && tgt < 0x4000)
            snprintf(line->comment, sizeof line->comment, "card window");
    }
    if (!line->comment[0] && addr < 0x4000 && zxcard_paged())
    {
        int num;
        uint32_t off;
        if (zxm_where(addr, &num, &off, 0) == ZXM_CARD && line->is_pc)
            snprintf(line->comment, sizeof line->comment, "card page %02X", num);
    }
}

int zxdebug_disassemble(zxdebug *d, uint16_t addr, zxdebug_line *out, int max, int *pc_line)
{
    int n = 0;

    if (pc_line)
        *pc_line = -1;
    if (!d || !out)
        return 0;
    zx_host_lock();
    if (zxdebug_running())
    {
        zxm_regs r;
        zxm_regs_get(&r);
        while (n < max)
        {
            fill_line(d, addr, &out[n], r.pc);
            if (out[n].is_pc && pc_line)
                *pc_line = n;
            addr = (uint16_t)(addr + out[n].length);
            n++;
        }
    }
    zx_host_unlock();
    return n;
}

static int row_address_locked(uint16_t addr, int rows)
{
    if (!zxdebug_running() || rows == 0)
        return addr;
    if (rows > 0)
    {
        for (int i = 0; i < rows; i++)
            addr = (uint16_t)(addr + insn_len(addr));
        return addr;
    }
    /* Backwards: the longest run of instructions that lands exactly on addr,
     * from as far back as the rows could take (Z80 instructions are one to
     * four bytes). */
    rows = -rows;
    for (int back = rows * 4; back >= 1; back--)
    {
        uint16_t starts[256];
        int count = 0;
        uint16_t a = (uint16_t)(addr - back);
        while (count < 256)
        {
            const int dist = (uint16_t)(addr - a);
            if (dist == 0 || dist > back)
                break;
            starts[count++] = a;
            a = (uint16_t)(a + insn_len(a));
        }
        if (a == addr && count >= rows)
            return starts[count - rows];
    }
    return (uint16_t)(addr - rows);
}

int zxdebug_row_address(zxdebug *d, uint16_t addr, int rows)
{
    int a;
    (void)d;
    zx_host_lock();
    a = row_address_locked(addr, rows);
    zx_host_unlock();
    return a;
}

/* ---- the ports ----------------------------------------------------------------- */

const char *zxdebug_port_name(uint16_t port)
{
    const uint8_t lo = (uint8_t)port;
    if (lo == 0x3B)
    {
        switch (port)
        {
        case 0x283B: return "card: page A";
        case 0x293B: return "card: page B";
        case 0x2A3B: return "card: control";
        case 0x2B3B: return "card: status";
        case 0x2C3B: return "card: printer";
        case 0x003B: return "SpectraNet: page A";
        case 0x013B: return "SpectraNet: page B";
        case 0x023B: return "SpectraNet: trap";
        case 0x033B: return "SpectraNet: control";
        default: return (port & 0xF000) == 0x2000 ? "card" : NULL;
        }
    }
    if (!(port & 0x0001))
        return "ULA ($FE)";
    if ((port & 0xC002) == 0xC000)
        return "AY select ($FFFD)";
    if ((port & 0xC002) == 0x8000)
        return "AY data ($BFFD)";
    if ((port & 0xF002) == 0x1000)
        return "+3 paging ($1FFD)";
    if ((port & 0x8002) == 0x0000)
        return "128K paging ($7FFD)";
    if (lo == 0x1F)
        return "Kempston ($1F)";
    if (lo == 0xFB)
        return "ZX Printer ($FB)";
    return NULL;
}

int zxdebug_io_events(zxdebug *d, zxdebug_io_event *out, int max)
{
    int n, first;
    if (!d || !out || max <= 0)
        return 0;
    zx_host_lock();
    n = d->io_total < IOEV_N ? (int)d->io_total : IOEV_N;
    if (n > max)
        n = max;
    first = (int)((d->io_total - (uint64_t)n) % IOEV_N);
    for (int i = 0; i < n; i++)
        out[i] = d->io_ev[(first + i) % IOEV_N];
    zx_host_unlock();
    return n;
}

void zxdebug_io_events_clear(zxdebug *d)
{
    if (!d)
        return;
    zx_host_lock();
    d->io_total = 0;
    zx_host_unlock();
    bump(d);
}

static int ay_tone_hz(const zxm_state *st, int ch)
{
    const unsigned period = (unsigned)(st->ay[ch * 2] | ((st->ay[ch * 2 + 1] & 0x0F) << 8));
    if ((st->ay[7] & (1 << ch)) || !period || !(st->ay[8 + ch] & 0x1F))
        return 0;
    return (int)(st->ay_clock / (16u * period));
}

void zxdebug_io_get(zxdebug *d, zxdebug_io *o)
{
    (void)d;
    memset(o, 0, sizeof *o);
    zx_host_lock();
    if (zxdebug_running())
    {
        zxm_state st;
        zxm_state_get(&st);
        o->machine = zx_host_machine();
        zx_host_keys_get(o->matrix);
        o->port_fe = st.port_fe;
        o->port_7ffd = st.port_7ffd;
        o->port_1ffd = st.port_1ffd;
        o->ram_bank = st.ram_bank;
        o->rom = st.rom;
        o->paging_locked = st.locked;
        o->special_paging = st.special;
        o->disk_motor = st.disk_motor;
        o->has_ay = st.has_ay;
        o->ay_select = st.ay_select;
        memcpy(o->ay, st.ay, sizeof o->ay);
        for (int ch = 0; ch < 3; ch++)
            o->ay_tone_hz[ch] = st.has_ay ? ay_tone_hz(&st, ch) : 0;
        if (st.has_ay && (st.ay[6] & 0x1F) && (~st.ay[7] & 0x38))
            o->ay_noise_hz = (int)(st.ay_clock / (16u * (st.ay[6] & 0x1F)));
        o->beeper = (st.port_fe >> 4) & 1;
        o->tape_loaded = st.tape_loaded;
        o->tape_playing = st.tape_playing;
        o->tape_block = st.tape_block;
        o->tape_blocks = st.tape_blocks;
        o->tape_traps = st.tape_traps;
        o->fastload = st.fastload;
        o->kempston = (uint8_t)zx_host_joy_get(0);
        /* the last keyboard read's half-row select */
        for (uint64_t i = d ? d->io_total : 0, k = 0; d && i > 0 && k < IOEV_N; i--, k++)
        {
            const zxdebug_io_event *e = &d->io_ev[(i - 1) % IOEV_N];
            if (!e->is_write && !(e->port & 1))
            {
                o->last_fe_high = (uint8_t)(e->port >> 8);
                break;
            }
        }
    }
    zx_host_unlock();
}

/* ---- the FujiNet card -------------------------------------------------------------- */

void zxdebug_card_get(zxdebug *d, zxdebug_card *o)
{
    zxcard_view v;
    (void)d;
    memset(o, 0, sizeof *o);
    zx_host_lock();
    zxcard_view_get(&v);
    zx_host_unlock();
    if (!v.attached)
        return;
    o->present = 1;
    o->link_up = zxcard_link_up();
    o->mode = v.mode == 1 ? ZX_CARD_SPECTRANET : ZX_CARD_FUJINET;
    o->cartridge = v.mode == 2;
    o->paged = v.paged;
    o->all_ram = v.all_ram;
    o->model = v.model;
    memcpy(o->slot_page, v.slot_page, sizeof o->slot_page);
    o->settings = v.settings;
    o->nmi_pending = v.nmi_pending;
    o->rst8_on = v.rst8_on;
    o->zxprinter_on = v.zxprinter_on;
    o->kempston_on = v.kempston_on;
    o->joystick = v.joystick;
    o->basic48 = v.basic48;
    o->ackseq = v.mailbox[0x00];
    o->status = v.mailbox[0x01];
    o->err = v.mailbox[0x02];
    o->boot_state = v.mailbox[0x06];
    o->boot_pct = v.mailbox[0x07];
    o->sn_trap_on = v.sn_trap_on;
    o->sn_trap_addr = v.sn_trap_addr;
    if (v.has_sn_regs)
        for (int s = 0; s < 4; s++)
        {
            const uint8_t *sr = v.sn_regs + 0x400 + s * 0x100;
            o->sn_sock_sr[s] = sr[0x03];
            o->sn_sock_port[s] = (uint16_t)((sr[0x04] << 8) | sr[0x05]);
            o->sn_sock_rx[s] = (uint16_t)((sr[0x26] << 8) | sr[0x27]);
        }
}

int zxdebug_card_info(zxdebug *d, char *dst, int dstsz)
{
    zxdebug_card c;
    int n;
    if (!dst || dstsz <= 0)
        return 0;
    zxdebug_card_get(d, &c);
    if (!c.present)
        n = snprintf(dst, (size_t)dstsz, "No FujiNet card in the slot");
    else
        n = snprintf(dst, (size_t)dstsz, "FujiNet card: %s, window %s (slots %02X %02X %02X %02X), link %s",
                     c.cartridge ? "cartridge" : c.mode == ZX_CARD_SPECTRANET ? "SpectraNet" : "FujiNet",
                     c.all_ram ? "off (all-RAM paging)" : c.paged ? "in" : "out", c.slot_page[0],
                     c.slot_page[1], c.slot_page[2], c.slot_page[3], c.link_up ? "up" : "down");
    return n < dstsz ? n : dstsz - 1;
}

/* ---- FujiNet --------------------------------------------------------------------- */

int zxdebug_fujinet_trace(zxdebug *d, zxdebug_fuji_packet *out, int max)
{
    int n;
    if (!d)
        return 0;
    pthread_mutex_lock(&d->fuji_lock);
    n = fujitrace_read(&d->fuji, out, max);
    pthread_mutex_unlock(&d->fuji_lock);
    return n;
}

void zxdebug_fujinet_trace_clear(zxdebug *d)
{
    if (!d)
        return;
    pthread_mutex_lock(&d->fuji_lock);
    fujitrace_clear(&d->fuji);
    pthread_mutex_unlock(&d->fuji_lock);
}

static const char *sock_state(uint8_t sr)
{
    switch (sr)
    {
    case 0x00: return "closed";
    case 0x13: return "TCP init";
    case 0x14: return "listening";
    case 0x17: return "established";
    case 0x1C: return "close wait";
    case 0x22: return "UDP";
    default: return "busy";
    }
}

int zxdebug_fujinet_state(zxdebug *d, char *dst, int dstsz)
{
    zxdebug_card c;
    char info[160], status[160];
    int n;

    if (!dst || dstsz <= 0)
        return 0;
    zxdebug_card_get(d, &c);
    if (!c.present)
        return snprintf(dst, (size_t)dstsz, "There is no FujiNet card in the slot.\n");
    zxdebug_card_info(d, info, sizeof info);
    zxcard_status(status, sizeof status);
    n = snprintf(dst, (size_t)dstsz,
                 "%s\n"
                 "%s\n"
                 "\n"
                 "Settings     $%02X  (%% commands %s, ZX Printer %s, Kempston %s)\n"
                 "Mailbox      ACKSEQ $%02X  STATUS $%02X  ERR $%02X  boot %u (%u%%)\n"
                 "NMI          %s\n",
                 info, status, c.settings, c.rst8_on ? "on" : "off", c.zxprinter_on ? "on" : "off",
                 c.kempston_on ? "on" : "off", c.ackseq, c.status, c.err, c.boot_state, c.boot_pct,
                 c.nmi_pending ? "pending" : "idle");
    if (c.mode == ZX_CARD_SPECTRANET && n < dstsz)
    {
        n += snprintf(dst + n, (size_t)(dstsz - n), "\nSpectraNet   trap %s $%04X\n",
                      c.sn_trap_on ? "on" : "off", c.sn_trap_addr);
        for (int s = 0; s < 4 && n < dstsz; s++)
            n += snprintf(dst + n, (size_t)(dstsz - n), "Socket %d     %-12s port %u, %u bytes waiting\n",
                          s, sock_state(c.sn_sock_sr[s]), c.sn_sock_port[s], c.sn_sock_rx[s]);
    }
    return n < dstsz ? n : dstsz - 1;
}

/* ---- breakpoints ---------------------------------------------------------------- */

int zxdebug_breakpoint_add(zxdebug *d, int type, uint16_t start, uint16_t end, const char *cond)
{
    zxdebug_breakpoint *b;
    char err[96];
    int id;

    if (!d)
        return -1;
    if (type != ZXDEBUG_BP_EXEC && type != ZXDEBUG_BP_READ && type != ZXDEBUG_BP_WRITE &&
        type != ZXDEBUG_BP_ACCESS && type != ZXDEBUG_BP_PORT_IN && type != ZXDEBUG_BP_PORT_OUT &&
        type != ZXDEBUG_BP_BASIC)
        return -1;
    if (cond && *cond && expr_eval(cond, NULL, NULL, err, sizeof err) != 0)
        return -1;
    if (end < start)
    {
        uint16_t t = start;
        start = end;
        end = t;
    }
    zx_host_lock();
    pthread_mutex_lock(&d->lock);
    if (d->nbp >= MAX_BP)
    {
        pthread_mutex_unlock(&d->lock);
        zx_host_unlock();
        return -1;
    }
    b = &d->brks[d->nbp++];
    memset(b, 0, sizeof *b);
    b->id = id = d->next_id++;
    b->type = type;
    b->start = start;
    b->end = end;
    b->enabled = 1;
    snprintf(b->condition, sizeof b->condition, "%s", cond ? cond : "");
    rebuild_locked(d);
    bump(d);
    pthread_mutex_unlock(&d->lock);
    zx_host_unlock();
    return id;
}

void zxdebug_breakpoint_remove(zxdebug *d, int id)
{
    if (!d)
        return;
    zx_host_lock();
    pthread_mutex_lock(&d->lock);
    for (int i = 0; i < d->nbp; i++)
        if (d->brks[i].id == id)
        {
            memmove(&d->brks[i], &d->brks[i + 1], (size_t)(d->nbp - i - 1) * sizeof d->brks[0]);
            d->nbp--;
            break;
        }
    rebuild_locked(d);
    bump(d);
    pthread_mutex_unlock(&d->lock);
    zx_host_unlock();
}

void zxdebug_breakpoint_enable(zxdebug *d, int id, int enabled)
{
    if (!d)
        return;
    zx_host_lock();
    pthread_mutex_lock(&d->lock);
    for (int i = 0; i < d->nbp; i++)
        if (d->brks[i].id == id)
            d->brks[i].enabled = enabled != 0;
    rebuild_locked(d);
    bump(d);
    pthread_mutex_unlock(&d->lock);
    zx_host_unlock();
}

int zxdebug_breakpoint_list(zxdebug *d, zxdebug_breakpoint *out, int max)
{
    int n;
    if (!d || !out || max <= 0)
        return 0;
    pthread_mutex_lock(&d->lock);
    n = d->nbp < max ? d->nbp : max;
    memcpy(out, d->brks, (size_t)n * sizeof *out);
    pthread_mutex_unlock(&d->lock);
    return n;
}

void zxdebug_breakpoint_clear(zxdebug *d)
{
    if (!d)
        return;
    zx_host_lock();
    pthread_mutex_lock(&d->lock);
    d->nbp = 0;
    rebuild_locked(d);
    bump(d);
    pthread_mutex_unlock(&d->lock);
    zx_host_unlock();
}

int zxdebug_breakpoint_check(zxdebug *d, uint16_t addr)
{
    return d && d->map_exec[addr] != 0;
}

int zxdebug_breakpoint_toggle(zxdebug *d, uint16_t addr)
{
    int found = -1;
    if (!d)
        return 0;
    pthread_mutex_lock(&d->lock);
    for (int i = 0; i < d->nbp; i++)
        if (d->brks[i].type == ZXDEBUG_BP_EXEC && d->brks[i].start == addr && d->brks[i].end == addr)
        {
            found = d->brks[i].id;
            break;
        }
    pthread_mutex_unlock(&d->lock);
    if (found >= 0)
    {
        zxdebug_breakpoint_remove(d, found);
        return 0;
    }
    return zxdebug_breakpoint_add(d, ZXDEBUG_BP_EXEC, addr, addr, NULL) >= 0;
}

void zxdebug_breakpoint_clear_hits(zxdebug *d)
{
    if (!d)
        return;
    pthread_mutex_lock(&d->lock);
    for (int i = 0; i < d->nbp; i++)
        d->brks[i].hits = 0;
    bump(d);
    pthread_mutex_unlock(&d->lock);
}

int zxdebug_basic_break_line(zxdebug *d, int line)
{
    if (line < 0 || line > 9999)
        return -1;
    return zxdebug_breakpoint_add(d, ZXDEBUG_BP_BASIC, (uint16_t)line, (uint16_t)line, NULL);
}

/* ---- symbols -------------------------------------------------------------------- */

int zxdebug_symbols_count(zxdebug *d)
{
    int n;
    if (!d)
        return 0;
    zx_host_lock();
    symtab_sort(&d->syms);
    n = d->syms.n;
    zx_host_unlock();
    return n;
}

int zxdebug_symbols_get(zxdebug *d, int index, uint16_t *addr, char *name, int namesz, int *bank)
{
    int found = 0;
    if (!d)
        return 0;
    zx_host_lock();
    symtab_sort(&d->syms);
    if (index >= 0 && index < d->syms.n)
    {
        const sym_entry *e = &d->syms.v[index];
        if (addr)
            *addr = e->addr;
        if (name && namesz > 0)
            snprintf(name, (size_t)namesz, "%s", e->name);
        if (bank)
            *bank = e->bank;
        found = 1;
    }
    zx_host_unlock();
    return found;
}

typedef struct { uint16_t addr; const char *name; int index; } sym_pick;

static int sym_pick_cmp(const void *lp, const void *rp)
{
    const sym_pick *l = lp, *r = rp;
    if (l->addr != r->addr)
        return l->addr < r->addr ? -1 : 1;
    return strcasecmp(l->name, r->name);
}

static int contains_nocase(const char *hay, const char *needle)
{
    const size_t len = strlen(needle);
    if (!len)
        return 1;
    for (; *hay; hay++)
        if (!strncasecmp(hay, needle, len))
            return 1;
    return 0;
}

int zxdebug_symbols_filter(zxdebug *d, const char *text, int *out, int max)
{
    sym_pick *pick;
    int count = 0;

    if (!d || !out || max <= 0)
        return 0;
    zx_host_lock();
    symtab_sort(&d->syms);
    if (d->syms.n <= 0 || (pick = malloc((size_t)d->syms.n * sizeof *pick)) == NULL)
    {
        zx_host_unlock();
        return 0;
    }
    for (int i = 0; i < d->syms.n; i++)
        if (contains_nocase(d->syms.v[i].name, text ? text : ""))
        {
            pick[count].addr = d->syms.v[i].addr;
            pick[count].name = d->syms.v[i].name;
            pick[count].index = i;
            count++;
        }
    qsort(pick, (size_t)count, sizeof *pick, sym_pick_cmp);
    if (count > max)
        count = max;
    for (int i = 0; i < count; i++)
        out[i] = pick[i].index;
    free(pick);
    zx_host_unlock();
    return count;
}

void zxdebug_clear_symbols(zxdebug *d)
{
    if (!d)
        return;
    zx_host_lock();
    symtab_clear_user(&d->syms);
    zx_host_unlock();
    bump(d);
}

/* ---- trace ---------------------------------------------------------------------- */

void zxdebug_trace_enable(zxdebug *d, int on)
{
    if (!d)
        return;
    if (on)
    {
        pthread_mutex_lock(&d->trace_mtx);
        if (!d->ring)
            d->ring = calloc(TRACE_N, sizeof *d->ring);
        if (!d->ring)
            on = 0;
        pthread_mutex_unlock(&d->trace_mtx);
    }
    atomic_store(&d->trace_on, on != 0);
    bump(d);
}

int zxdebug_trace_enabled(zxdebug *d)
{
    return d && atomic_load(&d->trace_on);
}

int zxdebug_trace_read(zxdebug *d, zxdebug_trace *out, int max)
{
    int n;
    if (!d || max <= 0)
        return 0;
    pthread_mutex_lock(&d->trace_mtx);
    n = !d->ring ? 0 : d->ring_count < max ? d->ring_count : max;
    for (int i = 0; i < n; i++)
        out[i] = d->ring[(d->ring_head - 1 - i + TRACE_N) % TRACE_N];
    pthread_mutex_unlock(&d->trace_mtx);
    return n;
}

void zxdebug_trace_clear(zxdebug *d)
{
    if (!d)
        return;
    pthread_mutex_lock(&d->trace_mtx);
    d->ring_head = d->ring_count = 0;
    pthread_mutex_unlock(&d->trace_mtx);
    bump(d);
}

int zxdebug_trace_count(zxdebug *d)
{
    int n;
    if (!d)
        return 0;
    pthread_mutex_lock(&d->trace_mtx);
    n = d->ring_count;
    pthread_mutex_unlock(&d->trace_mtx);
    return n;
}

int zxdebug_trace_format(const zxdebug_trace *t, char *dst, int dstsz)
{
    char text[64], bytes[16] = "";
    z80d_insn ins;
    int len;

    if (!t || !dst || dstsz <= 0)
        return 0;
    z80_disassemble(&ins, t->pc, t->bytes);
    format_dasm(ins.text, text, sizeof text);
    for (int i = 0, off = 0; i < ins.len && off < (int)sizeof bytes - 3; i++)
        off += snprintf(bytes + off, sizeof bytes - (size_t)off, "%s%02X", i ? " " : "", t->bytes[i]);
    len = snprintf(dst, (size_t)dstsz, "%04X  %-11s  %-16s AF=%04X BC=%04X DE=%04X HL=%04X SP=%04X",
                   t->pc, bytes, text, t->af, t->bc, t->de, t->hl, t->sp);
    return len < dstsz ? len : dstsz - 1;
}

int zxdebug_trace_match(const zxdebug_trace *t, int filter, uint16_t low, uint16_t high)
{
    if (!t)
        return 0;
    if (filter == ZXDEBUG_TRACE_RANGE)
    {
        if (low > high)
        {
            uint16_t s = low;
            low = high;
            high = s;
        }
        return t->pc >= low && t->pc <= high;
    }
    if (filter == ZXDEBUG_TRACE_BRANCHES)
    {
        z80d_insn ins;
        z80_disassemble(&ins, t->pc, t->bytes);
        /* DJNZ is a relative jump */
        return (ins.flags & (Z80D_JUMP | Z80D_CALL | Z80D_RET | Z80D_RST)) != 0;
    }
    return 1;
}

/* ---- memory search ---------------------------------------------------------------- */

static int match_at(const uint8_t *mem, uint32_t addr, const uint8_t *pat, int patlen, uint8_t mask,
                    int flags)
{
    for (int i = 0; i < patlen; i++)
    {
        uint8_t have = mem[addr + (uint32_t)i];
        uint8_t want = pat[i];
        if (flags & ZXDEBUG_SEARCH_NOCASE)
        {
            if (have >= 'a' && have <= 'z')
                have = (uint8_t)(have - 32);
            if (want >= 'a' && want <= 'z')
                want = (uint8_t)(want - 32);
        }
        if ((have & mask) != (want & mask))
            return 0;
    }
    return 1;
}

/* One space as it reads now; NULL unless stopped. */
static uint8_t *snapshot_space(zxdebug *d, int space, uint32_t *size)
{
    uint8_t *mem = NULL;

    *size = 0;
    if (space < 0 || space > ZX_SPACE_CARD)
        return NULL;
    zx_host_lock();
    if (zxdebug_running() && atomic_load(&d->stopped))
    {
        const uint32_t n = zxm_space_size(space);
        mem = malloc(n ? n : 1);
        if (mem)
        {
            for (uint32_t i = 0; i < n; i++)
                mem[i] = zxm_space_peek(space, i);
            *size = n;
        }
    }
    zx_host_unlock();
    return mem;
}

static int search_buf(const uint8_t *mem, uint32_t size, const uint8_t *pat, int patlen,
                      uint8_t mask, int flags, uint32_t from, uint32_t upto, uint32_t *out, int max)
{
    int found = 0;
    if (size < (uint32_t)patlen)
        return 0;
    if (upto > size - (uint32_t)patlen)
        upto = size - (uint32_t)patlen;
    for (uint32_t pos = from; pos <= upto && found < max; pos++)
        if (match_at(mem, pos, pat, patlen, mask, flags))
            out[found++] = pos;
    return found;
}

int zxdebug_search(zxdebug *d, int space, const uint8_t *pat, int patlen, uint8_t mask, int flags,
                   uint32_t from, uint32_t upto, uint32_t *out, int max)
{
    uint8_t *mem;
    uint32_t size;
    int found;

    if (!d || !pat || patlen <= 0 || !out || max <= 0)
        return -1;
    if ((mem = snapshot_space(d, space, &size)) == NULL)
        return -1;
    if (from > upto)
    {
        uint32_t s = from;
        from = upto;
        upto = s;
    }
    found = search_buf(mem, size, pat, patlen, mask, flags, from, upto, out, max);
    free(mem);
    return found;
}

int zxdebug_search_next(zxdebug *d, int space, const uint8_t *pat, int patlen, uint8_t mask,
                        int flags, uint32_t from, int backward, uint32_t *found)
{
    uint8_t *mem;
    uint32_t size, hit = 0;
    int result = 0;

    if (!d || !pat || patlen <= 0 || !found)
        return -1;
    if ((mem = snapshot_space(d, space, &size)) == NULL)
        return -1;
    if (size >= (uint32_t)patlen)
    {
        const uint32_t last = size - (uint32_t)patlen;

        if (!backward)
        {
            if (from < last &&
                search_buf(mem, size, pat, patlen, mask, flags, from + 1, last, &hit, 1))
                result = 1;
            else if (search_buf(mem, size, pat, patlen, mask, flags, 0, from < last ? from : last,
                                &hit, 1))
                result = 1;
        }
        else
        {
            for (int pass = 0; pass < 2 && !result; pass++)
            {
                long start = pass == 0 ? (long)from - 1 : (long)last;
                long stop = pass == 0 ? 0 : (long)from;
                if (start > (long)last)
                    start = (long)last;
                for (long pos = start; pos >= stop; pos--)
                    if (match_at(mem, (uint32_t)pos, pat, patlen, mask, flags))
                    {
                        hit = (uint32_t)pos;
                        result = 1;
                        break;
                    }
            }
        }
    }
    if (result)
        *found = hit;
    free(mem);
    return result;
}

/* ---- the memory map ---------------------------------------------------------------- */

static const char *rom_name(int machine, int rom)
{
    switch (machine)
    {
    case ZX_MACHINE_128K:
    case ZX_MACHINE_PLUS2:
        return rom == 0 ? "128 editor" : "48 BASIC";
    case ZX_MACHINE_PLUS2A:
    case ZX_MACHINE_PLUS3:
    {
        static const char *const n[4] = { "+3 editor", "+3 syntax", "+3DOS", "48 BASIC" };
        return n[rom & 3];
    }
    default:
        return "48 BASIC";
    }
}

static const char *card_page_name(int page)
{
    if (page < 0x20)
        return "its ROM";
    if (page < 0x30)
        return "CONFIG";
    if (page >= 0x40 && page < 0x48)
        return "W5100";
    if (page == 0x48)
        return "mailbox";
    if (page >= 0x50 && page < 0x54)
        return "cartridge";
    if (page >= 0xC0 && page < 0xE0)
        return "RAM";
    return "nothing";
}

/* A region's name and kind for a CPU address, plus the 4K/2K run it holds. */
static void region_at(int machine, unsigned addr, char *name, size_t size, int *rd, int *wr)
{
    int num;
    uint32_t off;
    const int kind = zxm_where((uint16_t)addr, &num, &off, 0);

    *rd = kind != ZXM_NONE;
    *wr = 0;
    switch (kind)
    {
    case ZXM_ROM:
        snprintf(name, size, "ROM %d (%s)", num, rom_name(machine, num));
        break;
    case ZXM_CARD:
        snprintf(name, size, "FujiNet card: page %02X (%s)", num, card_page_name(num));
        *wr = num >= 0xC0 && num < 0xE0;
        break;
    case ZXM_RAM:
        *wr = 1;
        if (addr >= 0x4000 && addr < 0x5800 && num == 5)
            snprintf(name, size, "screen (bitmap)");
        else if (addr >= 0x5800 && addr < 0x5B00 && num == 5)
            snprintf(name, size, "screen (attributes)");
        else if (addr >= 0x5B00 && addr < 0x5C00 && num == 5)
            snprintf(name, size, "printer buffer");
        else if (addr >= 0x5C00 && addr < 0x5CB6 && num == 5)
            snprintf(name, size, "system variables");
        else
            snprintf(name, size, "RAM bank %d", num);
        break;
    default:
        snprintf(name, size, "nothing");
        break;
    }
}

int zxdebug_memory_map(zxdebug *d, zxdebug_region *out, int max)
{
    int count = 0;
    (void)d;
    if (!out || max <= 0)
        return 0;
    zx_host_lock();
    if (zxdebug_running())
    {
        const int machine = zx_host_machine();
        unsigned addr = 0;
        while (addr < CPU_SIZE && count < max)
        {
            char name[48], next[48];
            int rd, wr, nrd, nwr;
            unsigned end = addr;
            region_at(machine, addr, name, sizeof name, &rd, &wr);
            /* grow it while the next address belongs to the same region */
            while (end + 1 < CPU_SIZE)
            {
                region_at(machine, end + 1, next, sizeof next, &nrd, &nwr);
                if (strcmp(next, name) || nrd != rd || nwr != wr)
                    break;
                end++;
            }
            out[count].low = (uint16_t)addr;
            out[count].high = (uint16_t)end;
            out[count].readable = rd;
            out[count].writable = wr;
            snprintf(out[count].name, sizeof out[count].name, "%s", name);
            count++;
            addr = end + 1;
        }
    }
    zx_host_unlock();
    return count;
}

/* ---- files ------------------------------------------------------------------------ */

static int fail_msg(char *msg, int msgsz, const char *text, const char *arg, const char *tail)
{
    if (msg && msgsz > 0)
        snprintf(msg, (size_t)msgsz, "%s%s%s", text, arg ? arg : "", tail ? tail : "");
    return -1;
}

static int write_bytes(const char *path, const uint8_t *data, size_t n, char *msg, int msgsz)
{
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(data, 1, n, f) != n)
    {
        if (f)
            fclose(f);
        return fail_msg(msg, msgsz, "Cannot write ", path, NULL);
    }
    fclose(f);
    if (msg && msgsz > 0)
        snprintf(msg, (size_t)msgsz, "Saved %zu bytes to %s", n, path);
    return 0;
}

static int write_ppm(const char *path, const uint32_t *px, int w, int h, char *msg, int msgsz)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        return fail_msg(msg, msgsz, "Cannot write ", path, NULL);
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; i++)
    {
        uint8_t rgb[3] = { (uint8_t)(px[i] >> 16), (uint8_t)(px[i] >> 8), (uint8_t)px[i] };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
    if (msg && msgsz > 0)
        snprintf(msg, (size_t)msgsz, "Saved %s", path);
    return 0;
}

static void save_regs(zxdebug *d, FILE *f)
{
    zxdebug_cpu c;
    char buf[8192];

    cpu_get_locked(d, &c);
    fprintf(f, "PC=%04X SP=%04X AF=%04X BC=%04X DE=%04X HL=%04X IX=%04X IY=%04X\n", c.pc, c.sp, c.af,
            c.bc, c.de, c.hl, c.ix, c.iy);
    fprintf(f, "AF'=%04X BC'=%04X DE'=%04X HL'=%04X I=%02X R=%02X IM %d IFF1=%d IFF2=%d%s%s\n",
            c.af_, c.bc_, c.de_, c.hl_, c.i, c.r, c.im, c.iff1, c.iff2, c.halted ? "  HALTED" : "",
            c.in_reset ? "  IN RESET" : "");
    fprintf(f, "tstates=%llu instructions=%llu frame=%u line=%d T=%d cpu=%u Hz\n",
            (unsigned long long)c.tstates, (unsigned long long)c.instructions, c.frame, c.vpos,
            c.hpos, c.cpu_hz);
    zx_host_unlock();
    zxdebug_text_stack(d, buf, sizeof buf);
    fputs(buf, f);
    zxdebug_text_video(d, buf, sizeof buf);
    fputs(buf, f);
    zxdebug_text_paging(d, buf, sizeof buf);
    fputs(buf, f);
    zxdebug_text_keys(d, buf, sizeof buf);
    fputs(buf, f);
    zxdebug_text_ay(d, buf, sizeof buf);
    fputs(buf, f);
    zxdebug_text_tape(d, buf, sizeof buf);
    fputs(buf, f);
    zxdebug_text_card(d, buf, sizeof buf);
    fputs(buf, f);
    zx_host_lock();
}

static int save_locked(zxdebug *d, const char *kind, const char *path, char *msg, int msgsz)
{
    if (!d || !zxdebug_running() || !kind || !path)
        return fail_msg(msg, msgsz, "The machine is not running.", NULL, NULL);
    if (!strcmp(kind, "mem") || !strcmp(kind, "ram"))
    {
        const int space = !strcmp(kind, "mem") ? ZX_SPACE_CPU : ZX_SPACE_RAM;
        const uint32_t size = zxm_space_size(space);
        uint8_t *buf = malloc(size);
        int res;
        if (!buf)
            return fail_msg(msg, msgsz, "Out of memory.", NULL, NULL);
        for (uint32_t i = 0; i < size; i++)
            buf[i] = zxm_space_peek(space, i);
        res = write_bytes(path, buf, size, msg, msgsz);
        free(buf);
        return res;
    }
    if (!strcmp(kind, "scr"))
    {
        zxm_state st;
        const uint8_t *bank;
        zxm_state_get(&st);
        bank = zxm_ram_bank(st.screen_bank);
        if (!bank)
            return fail_msg(msg, msgsz, "No screen bank.", NULL, NULL);
        return write_bytes(path, bank, 6912, msg, msgsz);
    }
    if (!strcmp(kind, "screen"))
    {
        static uint32_t px[ZXDEBUG_VIEW_MAX_PIXELS];
        int w = 0, h = 0;
        zx_host_unlock();
        zxdebug_video_view(d, ZXDEBUG_VIEW_FRAME, 0, 1, px, ZXDEBUG_VIEW_MAX_PIXELS, &w, &h);
        zx_host_lock();
        return write_ppm(path, px, w, h, msg, msgsz);
    }
    if (!strcmp(kind, "text") || !strcmp(kind, "basic"))
    {
        static char text[65536];
        if (!strcmp(kind, "text"))
            zx_host_screen_text(text, sizeof text, false);
        else
            zxdebug_basic_text(text, sizeof text);
        return write_bytes(path, (const uint8_t *)text, strlen(text), msg, msgsz);
    }
    if (!strcmp(kind, "dis") || !strcmp(kind, "regs"))
    {
        FILE *f = fopen(path, "w");
        if (!f)
            return fail_msg(msg, msgsz, "Cannot write ", path, NULL);
        if (!strcmp(kind, "dis"))
        {
            zxm_regs r;
            unsigned a = 0;
            zxm_regs_get(&r);
            while (a < CPU_SIZE)
            {
                zxdebug_line line;
                fill_line(d, (uint16_t)a, &line, r.pc);
                if (line.label[0])
                    fprintf(f, "%s:\n", line.label);
                fprintf(f, "  %04X  %-12s %-20s%s%s\n", line.address, line.bytes, line.disasm,
                        line.comment[0] ? "; " : "", line.comment);
                a += (unsigned)line.length;
            }
        }
        else
            save_regs(d, f);
        fclose(f);
        if (msg && msgsz > 0)
            snprintf(msg, (size_t)msgsz, "Saved %s", path);
        return 0;
    }
    return fail_msg(msg, msgsz, "Unknown save kind ", kind,
                    " (dis, mem, ram, scr, screen, text, basic, regs)");
}

int zxdebug_save(zxdebug *d, const char *kind, const char *path, char *msg, int msgsz)
{
    int res;
    zx_host_lock();
    res = save_locked(d, kind, path, msg, msgsz);
    zx_host_unlock();
    return res;
}
