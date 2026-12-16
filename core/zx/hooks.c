/*
 * hooks.c -- see hooks.h. The definitions of fngo_hooks.h's flags and entry
 * points: each fans out to the card and the debugger.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* FUSE's config.h first, as in every FUSE source: its headers depend on it. */
#include "config.h"

#include "hooks.h"
#include "fngo_hooks.h"

void zxcard_before_opcode(libspectrum_word pc);
void zxcard_after_fetch(libspectrum_word pc, libspectrum_byte opcode);

int fngo_pre_active;
int fngo_post_active;
int fngo_mem_hooks;
int fngo_port_hooks;

static const zxhooks_debug *s_debug;
static void *s_debug_ctx;
static unsigned s_want;

void zxhooks_refresh(void)
{
    const int dbg = s_debug != 0;
    fngo_pre_active = fngo_card_on || (dbg && (s_want & ZXHOOK_INSTR));
    fngo_post_active = fngo_card_on;
    fngo_mem_hooks = dbg && (s_want & ZXHOOK_MEM);
    fngo_port_hooks = dbg && (s_want & ZXHOOK_PORT);
}

void zxhooks_set_debug(const zxhooks_debug *debug, void *ctx, unsigned want)
{
    s_debug = debug;
    s_debug_ctx = ctx;
    s_want = want;
    zxhooks_refresh();
}

void zxhooks_want(unsigned want)
{
    s_want = want;
    zxhooks_refresh();
}

int fngo_before_opcode(libspectrum_word pc)
{
    if (fngo_card_on)
        zxcard_before_opcode(pc);
    if (s_debug && (s_want & ZXHOOK_INSTR) && s_debug->before_opcode)
        s_debug->before_opcode(s_debug_ctx, pc);
    return 0;
}

void fngo_after_fetch(libspectrum_word pc, libspectrum_byte opcode)
{
    if (fngo_card_on)
        zxcard_after_fetch(pc, opcode);
}

void fngo_mem_read_hook(libspectrum_word address)
{
    if (s_debug && s_debug->mem_read)
        s_debug->mem_read(s_debug_ctx, address);
}

void fngo_mem_write_hook(libspectrum_word address, libspectrum_byte b)
{
    if (s_debug && s_debug->mem_write)
        s_debug->mem_write(s_debug_ctx, address, b);
}

void fngo_port_read_hook(libspectrum_word port, libspectrum_byte value)
{
    if (s_debug && s_debug->port_read)
        s_debug->port_read(s_debug_ctx, port, value);
}

void fngo_port_write_hook(libspectrum_word port, libspectrum_byte b)
{
    if (s_debug && s_debug->port_write)
        s_debug->port_write(s_debug_ctx, port, b);
}
