/*
 * symbols_builtin.c -- the labels every session starts with: the 48 BASIC
 * ROM's best-known routines (the names of "The Complete Spectrum ROM
 * Disassembly", each checked against 48.rom's bytes), the screen, the system
 * variables, and the FujiNet card's entry points. The 128K and +3 ROMs keep
 * 48 BASIC at the same addresses in their 48 BASIC ROM (ROM 1, ROM 3), and
 * every label matches any bank.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "symbols.h"

static const struct {
    uint16_t addr;
    const char *name;
} k_builtin[] = {
    /* ---- 48 BASIC ---- */
    { 0x0000, "START" },
    { 0x0008, "ERROR_1" },          /* RST 8: an error report (and the card's % trap) */
    { 0x0010, "PRINT_A_1" },        /* RST 10h */
    { 0x0018, "GET_CHAR" },
    { 0x0020, "NEXT_CHAR" },
    { 0x0028, "FP_CALC" },
    { 0x0030, "BC_SPACES" },
    { 0x0038, "MASK_INT" },         /* the frame interrupt (IM 1) */
    { 0x0048, "KEY_INT" },
    { 0x0053, "ERROR_2" },
    { 0x0066, "RESET" },            /* the NMI */
    { 0x0095, "TKN_TABLE" },
    { 0x028E, "KEY_SCAN" },
    { 0x02BF, "KEYBOARD" },
    { 0x0333, "K_DECODE" },
    { 0x03B5, "BEEPER" },
    { 0x03F8, "BEEP" },
    { 0x04C2, "SA_BYTES" },
    { 0x0556, "LD_BYTES" },
    { 0x05E3, "LD_EDGE_2" },
    { 0x05E7, "LD_EDGE_1" },
    { 0x0605, "SAVE_ETC" },
    { 0x0802, "LD_BLOCK" },
    { 0x0D6B, "CLS" },
    { 0x0DAF, "CL_ALL" },
    { 0x0EAC, "COPY" },
    { 0x11B7, "NEW" },
    { 0x1219, "RAM_SET" },
    { 0x12A2, "MAIN_EXEC" },
    { 0x15D4, "WAIT_KEY" },
    { 0x1601, "CHAN_OPEN" },
    { 0x1B76, "STMT_RET" },
    { 0x1B8A, "LINE_RUN" },
    { 0x1B9E, "LINE_NEW" },
    { 0x1BF4, "STMT_NEXT" },
    { 0x3D00, "CHAR_SET" },
    /* ---- the FujiNet card: CALLs into its window ---- */
    { 0x3FF8, "CARD_ENTRY" },
    /* ---- the screen ---- */
    { 0x4000, "SCREEN" },
    { 0x5800, "ATTRS" },
    { 0x5B00, "PRINTER_BUF" },
    /* ---- the system variables ---- */
    { 0x5C00, "KSTATE" }, { 0x5C08, "LAST_K" }, { 0x5C09, "REPDEL" }, { 0x5C0A, "REPPER" },
    { 0x5C0B, "DEFADD" }, { 0x5C0D, "K_DATA" }, { 0x5C0E, "TVDATA" }, { 0x5C10, "STRMS" },
    { 0x5C36, "CHARS" }, { 0x5C38, "RASP" }, { 0x5C39, "PIP" }, { 0x5C3A, "ERR_NR" },
    { 0x5C3B, "FLAGS" }, { 0x5C3C, "TV_FLAG" }, { 0x5C3D, "ERR_SP" }, { 0x5C3F, "LIST_SP" },
    { 0x5C41, "MODE" }, { 0x5C42, "NEWPPC" }, { 0x5C44, "NSPPC" }, { 0x5C45, "PPC" },
    { 0x5C47, "SUBPPC" }, { 0x5C48, "BORDCR" }, { 0x5C49, "E_PPC" }, { 0x5C4B, "VARS" },
    { 0x5C4D, "DEST" }, { 0x5C4F, "CHANS" }, { 0x5C51, "CURCHL" }, { 0x5C53, "PROG" },
    { 0x5C55, "NXTLIN" }, { 0x5C57, "DATADD" }, { 0x5C59, "E_LINE" }, { 0x5C5B, "K_CUR" },
    { 0x5C5D, "CH_ADD" }, { 0x5C5F, "X_PTR" }, { 0x5C61, "WORKSP" }, { 0x5C63, "STKBOT" },
    { 0x5C65, "STKEND" }, { 0x5C67, "BREG" }, { 0x5C68, "MEM" }, { 0x5C6A, "FLAGS2" },
    { 0x5C6B, "DF_SZ" }, { 0x5C6C, "S_TOP" }, { 0x5C6E, "OLDPPC" }, { 0x5C70, "OSPPC" },
    { 0x5C71, "FLAGX" }, { 0x5C72, "STRLEN" }, { 0x5C74, "T_ADDR" }, { 0x5C76, "SEED" },
    { 0x5C78, "FRAMES" }, { 0x5C7B, "UDG" }, { 0x5C7D, "COORDS" }, { 0x5C7F, "P_POSN" },
    { 0x5C80, "PR_CC" }, { 0x5C82, "ECHO_E" }, { 0x5C84, "DF_CC" }, { 0x5C86, "DF_CCL" },
    { 0x5C88, "S_POSN" }, { 0x5C8A, "S_POSNL" }, { 0x5C8C, "SCR_CT" }, { 0x5C8D, "ATTR_P" },
    { 0x5C8E, "MASK_P" }, { 0x5C8F, "ATTR_T" }, { 0x5C90, "MASK_T" }, { 0x5C91, "P_FLAG" },
    { 0x5C92, "MEMBOT" }, { 0x5CB0, "NMIADD" }, { 0x5CB2, "RAMTOP" }, { 0x5CB4, "P_RAMT" },
};

/* Port names, for IN/OUT comments (SYM_BANK_PORT). */
static const struct {
    uint16_t port;
    const char *name;
} k_ports[] = {
    { 0x00FE, "ULA" },
    { 0x7FFD, "PAGING" },           /* 128K */
    { 0x1FFD, "PAGING_PLUS3" },     /* +2A/+3 */
    { 0xFFFD, "AY_SELECT" },
    { 0xBFFD, "AY_DATA" },
    { 0x001F, "KEMPSTON" },
    { 0x00FB, "ZX_PRINTER" },
    { 0x283B, "CARD_PAGE_A" },      /* the FujiNet card, native mode */
    { 0x293B, "CARD_PAGE_B" },
    { 0x2A3B, "CARD_CONTROL" },
    { 0x2C3B, "CARD_PRINTER" },
    { 0x003B, "SN_PAGE_A" },        /* SpectraNet mode */
    { 0x013B, "SN_PAGE_B" },
    { 0x023B, "SN_TRAP" },
    { 0x033B, "SN_CONTROL" },
};

void symtab_add_builtins(symtab *t)
{
    for (unsigned i = 0; i < sizeof k_builtin / sizeof k_builtin[0]; i++)
        symtab_add(t, k_builtin[i].addr, SYM_BANK_ANY, k_builtin[i].name, 1);
    for (unsigned i = 0; i < sizeof k_ports / sizeof k_ports[0]; i++)
        symtab_add(t, k_ports[i].port, SYM_BANK_PORT, k_ports[i].name, 1);
}
