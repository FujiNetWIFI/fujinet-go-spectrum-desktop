/*
 * zxmach -- the debugger's window onto FUSE's machine: the Z80's registers,
 * side-effect-free reads of every address space, the beam, the paging, the AY,
 * the ULA's port and the tape. The only debugger file that includes FUSE's
 * headers. Every call is made with the host's run lock held (zx_host_lock)
 * or on the host thread, and only while the host is running.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef ZX_DEBUGGER_ZXMACH_H
#define ZX_DEBUGGER_ZXMACH_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint16_t af, bc, de, hl, af_, bc_, de_, hl_, ix, iy, sp, pc;
    uint8_t i, r;
    int im, iff1, iff2, halted;
} zxm_regs;

void zxm_regs_get(zxm_regs *out);
/* zxdebug_reg; flags and 8-bit registers take the low bits. */
void zxm_reg_set(int reg, int value);

/* The CPU's view as a read would see it now (the card's window included). */
uint8_t zxm_peek(uint16_t addr);
/* An edit: RAM only (ROM ignored); the card's RAM pages through its space. */
void zxm_poke(uint16_t addr, uint8_t value);

/* zxdebug_space sizes and bytes (past the end: 0xFF). */
uint32_t zxm_space_size(int space);
uint8_t zxm_space_peek(int space, uint32_t addr);
void zxm_space_poke(int space, uint32_t addr, uint8_t value);

/* What answers a CPU address now: kind 0 ROM, 1 RAM, 2 the card's page,
 * 3 nothing; *num is the ROM, RAM bank or card page; *offset its offset. */
enum { ZXM_ROM = 0, ZXM_RAM, ZXM_CARD, ZXM_NONE };
int zxm_where(uint16_t addr, int *num, uint32_t *offset, int writing);

/* The beam and the frame. */
typedef struct {
    uint32_t tstates;            /* into this frame */
    uint32_t tstates_per_frame;
    int tstates_per_line;
    int lines;                   /* 312 or 311 */
    int line, tstate_in_line;
    int first_screen_line;       /* the line the screen's top pixel row is on */
    uint32_t frame;              /* frames since power-on */
    uint32_t cpu_hz;
    int machine;                 /* ZX_MACHINE_*, -1 unknown */
} zxm_timing;
void zxm_timing_get(zxm_timing *out);

/* Paging, the ULA's port, the AY, the tape. */
typedef struct {
    uint8_t port_7ffd, port_1ffd;
    int ram_bank, rom, locked, special, disk_motor;
    int screen_bank;             /* 5 or 7 */
    int is_128;                  /* a 128K-family machine (paging, AY) */
    uint8_t port_fe;             /* the ULA's last write: border, MIC, EAR */
    int has_ay;
    uint8_t ay_select;
    uint8_t ay[16];
    uint32_t ay_clock;           /* 1773400 Hz */
    int tape_loaded, tape_playing, tape_block, tape_blocks;
    int tape_traps, fastload;
    int ram_banks;               /* 1 (16K), 3 (48K), 8 */
    int roms;                    /* 1, 2 or 4 */
} zxm_state;
void zxm_state_get(zxm_state *out);

/* FUSE's picture as drawn so far (palette indices), and its size. */
const uint8_t *zxm_framebuffer(int *w, int *h);

/* A bank's 16K as stored (NULL when the machine has no such bank). */
const uint8_t *zxm_ram_bank(int bank);

#ifdef __cplusplus
}
#endif

#endif
