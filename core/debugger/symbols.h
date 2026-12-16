/*
 * symbols -- the debugger's label tables: built-in names for 48 BASIC's
 * routines, the screen, the system variables, the ports (the ULA, the 128K's
 * paging, the AY, the FujiNet card's), plus whatever symbol files the user
 * loads (z88dk maps, sjasmplus/pasmo symbol lists, ld65 label files, plain
 * "AAAA name" lists).
 *
 * Labels name CPU addresses (16 bits). A label belongs to an address, not to
 * a bank: every label matches any bank. The bank field stays (the family's
 * table format, and a WLA-DX "BB:AAAA" file still reads).
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef ZX_SYMBOLS_H
#define ZX_SYMBOLS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SYM_NAME_MAX 48
#define SYM_BANK_ANY (-1)
#define SYM_BANK_PORT (-2)

typedef struct {
    uint16_t addr;
    int16_t bank;            /* SYM_BANK_ANY, or SYM_BANK_PORT for a port's name */
    uint8_t builtin;
    uint32_t seq;            /* the order it was added: ties sort by it */
    char name[SYM_NAME_MAX];
} sym_entry;

typedef struct {
    sym_entry *v;
    int n, cap;
    int sorted;
    uint32_t seq;
} symtab;

void symtab_init(symtab *t);           /* empty, then the built-ins */
void symtab_free(symtab *t);
void symtab_clear_user(symtab *t);     /* drop every loaded label */
int  symtab_add(symtab *t, uint16_t addr, int bank, const char *name, int builtin);
/* Remove the user labels at addr (any bank). */
void symtab_remove_at(symtab *t, uint16_t addr);

/* Sort the table by address now (a lookup does it too), so indices read by
 * symtab_name_at and the engine stay put until the next add. */
void symtab_sort(symtab *tab);

/* The label at addr, or NULL. `bank` is the 16K ROM bank mapped at addr now
 * (SYM_BANK_ANY when unknown or not cartridge memory). */
const char *symtab_lookup(symtab *t, uint16_t addr, int bank);
/* The nearest label at or below addr within `max_offset`, for "label+n". */
const char *symtab_lookup_near(symtab *t, uint16_t addr, int bank, int max_offset,
                               uint16_t *offset);
/* Address of a name (case-insensitive), or -1. */
int  symtab_find(symtab *t, const char *name);

/* Load a symbol file, detecting its format; returns labels added (>= 0) or
 * -1 with a message. */
int  symtab_load(symtab *t, const char *path, char *msg, int msgsz);

/* For completion: the i-th label name, NULL past the end. */
const char *symtab_name_at(symtab *t, int i);

/* symbols_builtin.c */
void symtab_add_builtins(symtab *t);

#ifdef __cplusplus
}
#endif

#endif /* ZX_SYMBOLS_H */
