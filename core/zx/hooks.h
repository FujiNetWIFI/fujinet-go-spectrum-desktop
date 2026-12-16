/*
 * hooks.h -- who answers FUSE's patched call sites (fngo_hooks.h): the FujiNet
 * card (card.c) and the debugger engine, which registers its callbacks here.
 * Owner thread.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef ZX_HOOKS_H
#define ZX_HOOKS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    ZXHOOK_INSTR = 0x01,           /* before every opcode */
    ZXHOOK_MEM = 0x02,             /* every CPU memory read and write */
    ZXHOOK_PORT = 0x04             /* every port read and write */
};

typedef struct {
    void (*before_opcode)(void *ctx, uint16_t pc);
    void (*mem_read)(void *ctx, uint16_t addr);
    void (*mem_write)(void *ctx, uint16_t addr, uint8_t value);   /* before it lands */
    void (*port_read)(void *ctx, uint16_t port, uint8_t value);
    void (*port_write)(void *ctx, uint16_t port, uint8_t value);
} zxhooks_debug;

/* Install the debugger's callbacks (NULL removes them) and which it wants. */
void zxhooks_set_debug(const zxhooks_debug *debug, void *ctx, unsigned want);
void zxhooks_want(unsigned want);

/* Recompute the call sites' flags (the card came or went). */
void zxhooks_refresh(void);

#ifdef __cplusplus
}
#endif

#endif
