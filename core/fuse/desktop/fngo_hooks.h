/*
 * fngo_hooks.h -- the hooks tools/fuse/patches.py adds to FUSE's engine.
 *
 * FUSE has no expansion-bus device interface of the kind a cartridge needs
 * (its own peripherals are wired in by name), so the staged tree calls these
 * from its memory, port and opcode-fetch paths. Each call site tests a flag
 * first, so a machine with no card and no debugger pays one load and a branch.
 * Implemented in core/zx/hooks.c (the dispatch), core/zx/card.c (the FujiNet
 * card) and the debugger engine. All run on FUSE's owner thread.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef FNGO_HOOKS_H
#define FNGO_HOOKS_H

#include <libspectrum.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- the FujiNet card on the edge connector ---- */

/* The card is attached: reads and writes below 0x4000 and every port ask it. */
extern int fngo_card_on;

/* A read of address (< 0x4000): the card's byte while its window is in, else
 * FUSE's own page table. Used for opcode fetches. */
libspectrum_byte fngo_card_read( libspectrum_word address );
/* The card's byte for a read of address (< 0x4000), or -1 if it isn't answering. */
int fngo_card_read_maybe( libspectrum_word address );
/* A write below 0x4000: nonzero if the card took it (its window is in). */
int fngo_card_write( libspectrum_word address, libspectrum_byte b );

/* A port read: nonzero and *value if the card drives the bus. */
int fngo_port_read( libspectrum_word port, libspectrum_byte *value );
/* Every port write (the card snoops 7FFD, 1FFD and the border). */
void fngo_port_write( libspectrum_word port, libspectrum_byte b );

/* ---- the opcode fetch ---- */

/* fngo_before_opcode runs before each opcode fetch while fngo_pre_active (the
 * card's traps, the debugger's breakpoints, trace and stepping); nonzero ends
 * FUSE's batch (the debugger stopped the machine). fngo_after_fetch runs after
 * each M1 fetch, the prefixes' second byte included, while fngo_post_active.
 * FUSE samples both flags when a batch starts, i.e. at least once an event. */
extern int fngo_pre_active;
extern int fngo_post_active;
int  fngo_before_opcode( libspectrum_word pc );
void fngo_after_fetch( libspectrum_word pc, libspectrum_byte opcode );

/* ---- the debugger's memory and port watches ---- */

extern int fngo_mem_hooks;
void fngo_mem_read_hook( libspectrum_word address );
/* Before the write lands: the byte there is still the old value. */
void fngo_mem_write_hook( libspectrum_word address, libspectrum_byte b );

extern int fngo_port_hooks;
void fngo_port_read_hook( libspectrum_word port, libspectrum_byte value );
void fngo_port_write_hook( libspectrum_word port, libspectrum_byte b );

#ifdef __cplusplus
}
#endif

#endif
