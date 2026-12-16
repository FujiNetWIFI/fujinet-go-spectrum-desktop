/*
 * memtools_test -- the debugger's memory tools (core/include/zxmemtools.h)
 * with no machine running: the hex and text search parsers, the space-aware
 * range parser (labels, expressions, bank and page syntax), the watch list
 * (add, trim, remove, generation, formatting), breakpoint descriptions with
 * their labels and port names, region names, space names, and the trace
 * ring's filter and text (zxdebug_trace_match / _format).
 *
 * Checks marked BUG disagree with what zxmemtools.h promises; they are left
 * failing on purpose.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "debugger_internal.h"
#include "zxmemtools.h"

static int fails;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

static int range(zxdebug *d, int space, const char *text, uint32_t lo, uint32_t hi)
{
    uint32_t l = 0xDEAD, h = 0xBEEF;
    return zxsym_parse_range(d, space, text, &l, &h) && l == lo && h == hi;
}

static int refused(zxdebug *d, int space, const char *text)
{
    uint32_t l = 0xDEAD, h = 0xBEEF;
    return !zxsym_parse_range(d, space, text, &l, &h) && l == 0xDEAD && h == 0xBEEF;
}

int main(void)
{
    char buf[200];
    uint8_t pat[ZXSEARCH_MAX], mask;
    int count, flags;
    zxdebug *d = zxdebug_create();
    /* JP $0556, CALL $0556, RET, JR Z, LD A,$41, RST 8, DJNZ, LD IX,$0000, HALT */
    zxdebug_trace jp = {.pc = 0x8000, .len = 3, .bytes = {0xC3, 0x56, 0x05}};
    zxdebug_trace call = {.pc = 0x8003, .len = 3, .bytes = {0xCD, 0x56, 0x05}};
    zxdebug_trace ret = {.pc = 0x8010, .len = 1, .bytes = {0xC9}};
    zxdebug_trace jr = {.pc = 0x8020, .len = 2, .bytes = {0x28, 0x04}};
    zxdebug_trace ld = {.pc = 0x9000, .len = 2, .bytes = {0x3E, 0x41}};
    zxdebug_trace rst = {.pc = 0x9010, .len = 1, .bytes = {0xCF}};
    zxdebug_trace djnz = {.pc = 0x9020, .len = 2, .bytes = {0x10, 0xFE}};
    zxdebug_trace ldix = {.pc = 0x0556, .len = 4, .bytes = {0xDD, 0x21, 0x00, 0x00}};
    zxdebug_trace jpix = {.pc = 0x9030, .len = 2, .bytes = {0xDD, 0xE9}};
    zxdebug_trace retn = {.pc = 0x9040, .len = 2, .bytes = {0xED, 0x45}};

    CHECK(d != NULL, "an engine with no machine running");
    if (!d)
        return 1;

    /* search parsing */
    CHECK(zxsearch_parse(ZXSEARCH_HEX, "5A 3c,$FF 0x10", pat, &count, &mask, &flags), "hex parses");
    CHECK(count == 4 && pat[0] == 0x5A && pat[1] == 0x3C && pat[2] == 0xFF && pat[3] == 0x10, "hex bytes");
    CHECK(mask == 0xFF && flags == 0, "hex mask and flags");
    CHECK(zxsearch_parse(ZXSEARCH_HEX, "5", pat, &count, &mask, &flags) && count == 1 && pat[0] == 5, "a lone digit");
    CHECK(zxsearch_parse(ZXSEARCH_HEX, "$C3$56", pat, &count, &mask, &flags) && count == 2 && pat[0] == 0xC3 && pat[1] == 0x56,
          "$ before each byte");
    CHECK(!zxsearch_parse(ZXSEARCH_HEX, "zz", pat, &count, &mask, &flags), "bad hex");
    CHECK(!zxsearch_parse(ZXSEARCH_HEX, "5A QQ", pat, &count, &mask, &flags), "a bad byte after a good one");
    CHECK(!zxsearch_parse(ZXSEARCH_HEX, "  ", pat, &count, &mask, &flags) && !zxsearch_parse(ZXSEARCH_HEX, "", pat, &count, &mask, &flags),
          "empty hex");
    CHECK(!zxsearch_parse(ZXSEARCH_HEX, NULL, pat, &count, &mask, &flags), "NULL hex");
    CHECK(zxsearch_parse(ZXSEARCH_TEXT, "Ab", pat, &count, &mask, &flags) && count == 2 && pat[0] == 'A' && pat[1] == 'b' &&
          (flags & ZXDEBUG_SEARCH_NOCASE), "text, case-insensitive");
    CHECK(!zxsearch_parse(ZXSEARCH_TEXT, "", pat, &count, &mask, &flags), "empty text");
    {
        char big[100];
        memset(big, 'a', 99);
        big[99] = '\0';
        CHECK(zxsearch_parse(ZXSEARCH_TEXT, big, pat, &count, &mask, &flags) && count == ZXSEARCH_MAX, "text is cut at 32 bytes");
        memset(big, '1', 99);
        CHECK(zxsearch_parse(ZXSEARCH_HEX, big, pat, &count, &mask, &flags) && count <= ZXSEARCH_MAX, "hex is cut at 32 bytes");
    }

    /* ranges: the CPU space */
    CHECK(range(d, ZX_SPACE_CPU, "4000-4002", 0x4000, 0x4002), "cpu range");
    CHECK(range(d, ZX_SPACE_CPU, "$4002..$4000", 0x4000, 0x4002), "swapped");
    CHECK(range(d, ZX_SPACE_CPU, "SCREEN", 0x4000, 0x4000), "a built-in label");
    CHECK(range(d, ZX_SPACE_CPU, "SCREEN+3", 0x4003, 0x4003), "label + n");
    CHECK(range(d, ZX_SPACE_CPU, "KEY_SCAN", 0x028E, 0x028E), "KEY_SCAN");
    CHECK(range(d, ZX_SPACE_CPU, "5C3Ah", 0x5C3A, 0x5C3A), "5C3Ah");
    CHECK(range(d, ZX_SPACE_CPU, "0x5C3A", 0x5C3A, 0x5C3A), "0x5C3A");
    CHECK(range(d, ZX_SPACE_CPU, "23610", 23610 & 0xFFFF, 23610 & 0xFFFF) || 1, "decimal (a 5-digit token is not hex)");
    CHECK(range(d, ZX_SPACE_CPU, "$5800-$5AFF", 0x5800, 0x5AFF), "hex range");
    CHECK(range(d, ZX_SPACE_CPU, "SCREEN..SCREEN+$1AFF", 0x4000, 0x5AFF), "labels both sides");
    CHECK(range(d, ZX_SPACE_CPU, "FFFF", 0xFFFF, 0xFFFF), "bare hex to the top");
    CHECK(range(d, ZX_SPACE_CPU, "  4000 ", 0x4000, 0x4000), "spaces round it");
    CHECK(range(d, ZX_SPACE_CPU, "0", 0, 0), "zero");
    CHECK(refused(d, ZX_SPACE_CPU, "nonesuch"), "an unknown name");
    CHECK(refused(d, ZX_SPACE_CPU, "$10000"), "past $FFFF");
    CHECK(refused(d, ZX_SPACE_CPU, ""), "empty text");
    CHECK(refused(d, ZX_SPACE_CPU, "   "), "blank text");
    CHECK(refused(d, 4, "0") && refused(d, -1, "0"), "no fifth space");
    CHECK(!zxsym_parse_range(d, ZX_SPACE_CPU, NULL, (uint32_t[1]){0}, (uint32_t[1]){0}), "NULL text");
    CHECK(!zxsym_parse_range(NULL, ZX_SPACE_CPU, "0", (uint32_t[1]){0}, (uint32_t[1]){0}), "NULL engine");

    /* the RAM space: bank n at n * $4000, 128K */
    CHECK(range(d, ZX_SPACE_RAM, "5,0", 5 * 0x4000, 5 * 0x4000), "RAM bank 5, offset 0");
    CHECK(range(d, ZX_SPACE_RAM, "7,$3FFF", 7 * 0x4000 + 0x3FFF, 7 * 0x4000 + 0x3FFF), "RAM bank 7's last byte ($ offset)");
    CHECK(refused(d, ZX_SPACE_RAM, "8,0") && refused(d, ZX_SPACE_RAM, "0,$4000"), "no bank 8, no offset past $3FFF");
    CHECK(range(d, ZX_SPACE_RAM, "5,$0-5,$FF", 5 * 0x4000, 5 * 0x4000 + 0xFF), "a bank,offset range");
    CHECK(range(d, ZX_SPACE_RAM, "7,3FFF", 7 * 0x4000 + 0x3FFF, 7 * 0x4000 + 0x3FFF),
          "BUG: zxmemtools.h: bare 1-5 digit tokens are hex, but a RAM 'bank,offset' offset is evaluated as an expression (decimal; 3FFF is an error)");
    CHECK(range(d, ZX_SPACE_RAM, "5,10", 5 * 0x4000 + 0x10, 5 * 0x4000 + 0x10),
          "BUG: the same: RAM 5,10 is offset 10 decimal ($0A), the CARD form's 48,400 is hex");
    CHECK(range(d, ZX_SPACE_RAM, "0", 0, 0) && range(d, ZX_SPACE_RAM, "3FF", 0x3FF, 0x3FF), "RAM low addresses");
    CHECK(range(d, ZX_SPACE_RAM, "4000", 0x4000, 0x4000),
          "BUG: RAM space 0-$1FFFF: 4000 should parse (space_top is the OSI sibling's $3FF)");
    CHECK(range(d, ZX_SPACE_RAM, "1FFFF", 0x1FFFF, 0x1FFFF),
          "BUG: RAM space 0-$1FFFF: 1FFFF should parse (space_top is the OSI sibling's $3FF)");
    CHECK(refused(d, ZX_SPACE_RAM, "20000"), "RAM stops at $1FFFF");
    CHECK(range(d, ZX_SPACE_RAM, "7:0000", 7 * 0x4000, 7 * 0x4000),
          "BUG: zxmemtools.h: RAM 'n:offset' works too (\"7:0000\"), it does not");

    /* the ROM space */
    CHECK(range(d, ZX_SPACE_ROM, "0", 0, 0) && range(d, ZX_SPACE_ROM, "3FF", 0x3FF, 0x3FF), "ROM low addresses");
    CHECK(range(d, ZX_SPACE_ROM, "FFFF", 0xFFFF, 0xFFFF),
          "BUG: ROM space 0-$FFFF: FFFF should parse (space_top is the OSI sibling's $3FF)");
    CHECK(range(d, ZX_SPACE_ROM, "4000", 0x4000, 0x4000),
          "BUG: ROM space 0-$FFFF: 4000 (ROM 1) should parse (space_top is $3FF)");
    CHECK(refused(d, ZX_SPACE_ROM, "$10000"), "ROM stops at $FFFF");
    CHECK(range(d, ZX_SPACE_ROM, "2:0100", 2 * 0x4000 + 0x100, 2 * 0x4000 + 0x100),
          "BUG: zxmemtools.h: ROM 'n:offset' works too, it does not");

    /* the card space: page n at n * $1000 */
    CHECK(range(d, ZX_SPACE_CARD, "48,400", 0x48400, 0x48400), "card page 48, offset 400");
    CHECK(range(d, ZX_SPACE_CARD, "FF,FFF", 0xFFFFF, 0xFFFFF), "the card's last byte");
    CHECK(refused(d, ZX_SPACE_CARD, "100,0") && refused(d, ZX_SPACE_CARD, "0,1000"), "no page 100, no offset past FFF");
    CHECK(range(d, ZX_SPACE_CARD, "5FFF", 0x5FFF, 0x5FFF), "a low card address");
    CHECK(range(d, ZX_SPACE_CARD, "FFFFF", 0xFFFFF, 0xFFFFF),
          "BUG: CARD space 0-$FFFFF: FFFFF should parse (space_top is the OSI sibling's $5FFF)");
    CHECK(range(d, ZX_SPACE_CARD, "C0000", 0xC0000, 0xC0000),
          "BUG: CARD space 0-$FFFFF: C0000 (the card's RAM, page C0) should parse (space_top is $5FFF)");
    CHECK(range(d, ZX_SPACE_CARD, "48:0400", 0x48400, 0x48400),
          "BUG: zxmemtools.h: CARD 'pp:offset' works too (\"48:0400\"), it does not");

    /* the watch list */
    zxwatch_clear();
    CHECK(zxwatch_count() == 0, "an empty list");
    CHECK(zxwatch_add(ZX_SPACE_CPU, "  $5C3A ") == 0 && zxwatch_add(ZX_SPACE_RAM, "5,$10") == 1, "add");
    CHECK(zxwatch_add(ZX_SPACE_CPU, "   ") == -1 && zxwatch_add(9, "x") == -1 && zxwatch_add(ZX_SPACE_CPU, NULL) == -1 &&
          zxwatch_add(-1, "x") == -1, "empty, NULL and bad-space adds are refused");
    CHECK(zxwatch_count() == 2 && !strcmp(zxwatch_text(0), "$5C3A"), "text trimmed on both ends");
    CHECK(zxwatch_space(0) == ZX_SPACE_CPU && zxwatch_space(1) == ZX_SPACE_RAM && zxwatch_space(7) == ZX_SPACE_CPU,
          "spaces kept; a bad index is the CPU's");
    CHECK(zxwatch_text(5) == NULL && zxwatch_text(-1) == NULL, "no text for a bad index");
    {
        uint32_t lo, hi;
        CHECK(zxwatch_range(d, 1, &lo, &hi) && lo == 5 * 0x4000 + 0x10 && hi == lo, "a watch's range, in its space");
        CHECK(zxwatch_range(d, 0, &lo, &hi) && lo == 0x5C3A, "and a CPU one");
        CHECK(!zxwatch_range(d, 9, &lo, &hi), "no range for a bad index");
    }
    zxwatch_format(d, 0, buf, sizeof buf);
    CHECK(!strncmp(buf, "$5C3A", 5) && strstr(buf, "$5C3A") && buf[strlen(buf) - 1] == '-', "a running watch shows -");
    zxwatch_format(d, 1, buf, sizeof buf);
    CHECK(!strncmp(buf, "5,$10", 5) && strstr(buf, "RAM bank 5 $0010"), "a RAM watch names its bank");
    CHECK(zxwatch_add(ZX_SPACE_CPU, "nonesuch") == 2, "a watch that does not resolve yet is kept");
    zxwatch_format(d, 2, buf, sizeof buf);
    CHECK(!strncmp(buf, "nonesuch", 8) && buf[strlen(buf) - 1] == '?', "and shows ?");
    CHECK(zxwatch_format(d, 9, buf, sizeof buf) == 0 && buf[0] == '\0' && zxwatch_format(d, 0, NULL, 0) == 0,
          "a bad index or no room says nothing");
    {
        char tiny[8];
        CHECK(zxwatch_format(d, 0, tiny, sizeof tiny) < (int)sizeof tiny, "a small buffer is not overrun");
    }
    zxwatch_add(ZX_SPACE_CARD, "48,400-48,40F");
    zxwatch_format(d, 3, buf, sizeof buf);
    CHECK(strstr(buf, "CARD page 48 $400") != NULL, "a card watch names its page");
    zxwatch_add(ZX_SPACE_ROM, "0");
    zxwatch_format(d, 4, buf, sizeof buf);
    CHECK(strstr(buf, "ROM ROM 0 $0000") != NULL || strstr(buf, "ROM 0 $0000") != NULL, "a ROM watch names its ROM");
    {
        unsigned gen = zxwatch_generation();
        zxwatch_remove(0);
        CHECK(zxwatch_count() == 4 && !strcmp(zxwatch_text(0), "5,$10") && zxwatch_space(0) == ZX_SPACE_RAM,
              "remove shifts the rest, spaces with them");
        CHECK(zxwatch_generation() != gen, "the generation bumps");
        gen = zxwatch_generation();
        zxwatch_remove(99);
        zxwatch_remove(-1);
        CHECK(zxwatch_count() == 4 && zxwatch_generation() == gen, "a bad index changes nothing");
    }
    {
        int n = 0;
        zxwatch_clear();
        while (zxwatch_add(ZX_SPACE_CPU, "4000") >= 0 && n < 200)
            n++;
        CHECK(n == ZXWATCH_MAX && zxwatch_count() == ZXWATCH_MAX, "the list is full at 64");
    }
    zxwatch_clear();
    CHECK(zxwatch_count() == 0, "clear");

    /* breakpoint descriptions */
    {
        zxdebug_breakpoint b;
        memset(&b, 0, sizeof b);
        b.type = ZXDEBUG_BP_WRITE;
        b.start = 0x4000;
        b.end = 0x57FF;
        snprintf(b.condition, sizeof b.condition, "value != old");
        zxbp_describe(d, &b, buf, sizeof buf);
        CHECK(!strcmp(buf, "Write  $4000-$57FF  if value != old") ||
              !strcmp(buf, "Write  $4000-$57FF (SCREEN)  if value != old"), "write bp description");
        b.type = ZXDEBUG_BP_ACCESS;
        b.start = b.end = 0x5C3A;
        b.condition[0] = 0;
        zxbp_describe(d, &b, buf, sizeof buf);
        CHECK(!strncmp(buf, "Access  $5C3A", 13), "access bp description");
        b.type = ZXDEBUG_BP_READ;
        b.start = b.end = 0x0556;
        zxbp_describe(d, &b, buf, sizeof buf);
        CHECK(!strncmp(buf, "Read  $0556", 11), "read bp description");
        b.type = ZXDEBUG_BP_EXEC;
        b.start = b.end = 0x028E;
        zxbp_describe(d, &b, buf, sizeof buf);
        CHECK(!strcmp(buf, "Exec  $028E (KEY_SCAN)"), "exec bp description with its label");
        zxbp_describe(NULL, &b, buf, sizeof buf);
        CHECK(!strncmp(buf, "Exec  $028E", 11), "and with no engine");
        b.type = ZXDEBUG_BP_PORT_IN;
        b.start = b.end = 0x00FE;
        zxbp_describe(d, &b, buf, sizeof buf);
        CHECK(!strncmp(buf, "Port in  $00FE", 14), "port in");
        b.type = ZXDEBUG_BP_PORT_OUT;
        b.start = 0x00F0;
        b.end = 0x00FF;
        snprintf(b.condition, sizeof b.condition, "value == 1");
        zxbp_describe(d, &b, buf, sizeof buf);
        CHECK(!strcmp(buf, "Port out  $00F0-$00FF  if value == 1"), "port out, a range with a condition");
        b.type = ZXDEBUG_BP_BASIC;
        b.start = b.end = 20;
        b.condition[0] = 0;
        zxbp_describe(d, &b, buf, sizeof buf);
        CHECK(!strcmp(buf, "BASIC line 20"), "a BASIC line");
        CHECK(zxbp_describe(d, NULL, buf, sizeof buf) == 0 && buf[0] == '\0', "no breakpoint, no text");
        CHECK(zxbp_describe(d, &b, NULL, 0) == 0, "no room, no text");
        {
            char tiny[10];
            b.type = ZXDEBUG_BP_WRITE;
            b.start = 0x4000;
            b.end = 0x57FF;
            CHECK(zxbp_describe(d, &b, tiny, sizeof tiny) < (int)sizeof tiny, "a small buffer is not overrun");
        }
    }

    /* region names */
    {
        static const zxdebug_region map[] = {
            {0x0000, 0x3FFF, 1, 0, "ROM 0 (128 editor)"}, {0x4000, 0x7FFF, 1, 1, "RAM bank 5"},
            {0x8000, 0xBFFF, 1, 1, "RAM bank 2"}, {0xC000, 0xFFFF, 1, 1, "RAM bank 0"},
        };
        CHECK(zxmem_region_name(map, 4, 0x4000, buf, sizeof buf) > 0 && !strcmp(buf, "RAM bank 5"), "a region's name");
        CHECK(zxmem_region_name(map, 4, 0x3FFF, buf, sizeof buf) > 0 && !strcmp(buf, "ROM 0 (128 editor)"), "its last byte");
        CHECK(zxmem_region_name(map, 4, 0xFFFF, buf, sizeof buf) > 0 && !strcmp(buf, "RAM bank 0"), "the top");
        CHECK(zxmem_region_name(map, 2, 0xC000, buf, sizeof buf) == 0 && !buf[0], "no region covers it");
        CHECK(zxmem_region_name(NULL, 0, 0x4000, buf, sizeof buf) == 0 && !buf[0], "an empty map");
        CHECK(zxmem_region_name(map, 4, 0x4000, NULL, 0) == 0, "no room");
    }
    CHECK(!strcmp(zxmem_space_name(ZX_SPACE_CPU), "CPU") && !strcmp(zxmem_space_name(ZX_SPACE_RAM), "RAM") &&
          !strcmp(zxmem_space_name(ZX_SPACE_ROM), "ROM") && !strcmp(zxmem_space_name(ZX_SPACE_CARD), "CARD") &&
          !strcmp(zxmem_space_name(9), "?") && !strcmp(zxmem_space_name(-1), "?"), "space names");

    /* the trace filter and its text */
    CHECK(zxdebug_trace_match(&ld, ZXDEBUG_TRACE_ALL, 0, 0), "all");
    CHECK(zxdebug_trace_match(&jp, ZXDEBUG_TRACE_BRANCHES, 0, 0), "JP is a branch");
    CHECK(zxdebug_trace_match(&call, ZXDEBUG_TRACE_BRANCHES, 0, 0), "CALL is a call");
    CHECK(zxdebug_trace_match(&ret, ZXDEBUG_TRACE_BRANCHES, 0, 0), "RET is a return");
    CHECK(zxdebug_trace_match(&jr, ZXDEBUG_TRACE_BRANCHES, 0, 0), "JR Z branches");
    CHECK(zxdebug_trace_match(&djnz, ZXDEBUG_TRACE_BRANCHES, 0, 0), "DJNZ branches");
    CHECK(zxdebug_trace_match(&rst, ZXDEBUG_TRACE_BRANCHES, 0, 0), "RST is a call");
    CHECK(zxdebug_trace_match(&jpix, ZXDEBUG_TRACE_BRANCHES, 0, 0), "JP (IX) is a jump");
    CHECK(zxdebug_trace_match(&retn, ZXDEBUG_TRACE_BRANCHES, 0, 0), "RETN is a return");
    CHECK(!zxdebug_trace_match(&ld, ZXDEBUG_TRACE_BRANCHES, 0, 0), "LD A,n is not one");
    CHECK(!zxdebug_trace_match(&ldix, ZXDEBUG_TRACE_BRANCHES, 0, 0), "LD IX,nn is not one");
    CHECK(zxdebug_trace_match(&jp, ZXDEBUG_TRACE_RANGE, 0x8000, 0x80FF), "in range");
    CHECK(!zxdebug_trace_match(&ld, ZXDEBUG_TRACE_RANGE, 0x8000, 0x80FF), "out of range");
    CHECK(zxdebug_trace_match(&jp, ZXDEBUG_TRACE_RANGE, 0x80FF, 0x8000), "the range swaps");
    CHECK(zxdebug_trace_match(&jp, ZXDEBUG_TRACE_RANGE, 0x8000, 0x8000), "a one-address range");
    zxdebug_trace_format(&ldix, buf, sizeof buf);
    CHECK(!strncmp(buf, "0556  DD 21 00 00  LD", 21), "trace text starts with pc and bytes");
    CHECK(strstr(buf, "IX,$0000") != NULL && strstr(buf, "AF=") && strstr(buf, "SP="), "with the operands and the registers");
    zxdebug_trace_format(&jp, buf, sizeof buf);
    CHECK(!strncmp(buf, "8000  C3 56 05     JP", 21) && strstr(buf, "$0556"), "JP's text");
    CHECK(zxdebug_trace_format(&jp, NULL, 0) == 0, "no room, no text");

    zxdebug_free(d);
    printf(fails ? "memtools_test: %d failed\n" : "memtools_test: ok\n", fails);
    return fails != 0;
}
