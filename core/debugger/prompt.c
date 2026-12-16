/*
 * prompt.c -- the debugger's command line (zxdebug_command) and its Tab
 * completion. Every command is a thin layer over the public API, so a
 * window's buttons and the prompt can never disagree.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "zxmemtools.h"
#include "zxvidtab.h"
#include "debugger_internal.h"

typedef struct {
    char *dst;
    int cap, len;
} outbuf;

static void out(outbuf *obuf, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void out(outbuf *obuf, const char *fmt, ...)
{
    va_list args;
    int num;
    if (obuf->len >= obuf->cap - 1)
        return;
    va_start(args, fmt);
    num = vsnprintf(obuf->dst + obuf->len, (size_t)(obuf->cap - obuf->len), fmt, args);
    va_end(args);
    if (num > 0)
        obuf->len += num < obuf->cap - obuf->len ? num : obuf->cap - obuf->len - 1;
}

static const char *const commands[] = {
    "help", "step", "over", "out", "run", "stop", "runto", "scanline", "frame",
    "break", "bpr", "bpw", "bpa", "bpin", "bpout", "bline", "delete", "enable", "disable",
    "clear", "breaks", "print", "regs", "set", "mem", "poke", "stack", "video", "screen",
    "keys", "ay", "paging", "tape", "card", "w5100", "basic", "label", "labels", "disasm",
    "trace", "watch", "unwatch", "find", "save", NULL,
};

static const char *help_text =
    "step [n]               run n instructions (F7)\n"
    "over                   step over a CALL, RST or block instruction (F8)\n"
    "out                    run until the routine returns (Shift+F8)\n"
    "run | stop             go / break\n"
    "runto <addr>           run until PC = addr\n"
    "scanline [n] | frame [n]   run until the beam has moved n lines / n frames\n"
    "break <addr>[-<end>] [cond]            execute breakpoint\n"
    "bpr | bpw | bpa <addr>[-<end>] [cond]  CPU data read / write / either\n"
    "bpin | bpout <port>[-<end>] [cond]     an IN from / an OUT to a port (16-bit)\n"
    "bline <n>              stop when BASIC reaches line n\n"
    "delete <id|addr> | enable <id> | disable <id> | clear | breaks\n"
    "print <expr>           e.g. print hl, print [$5C3A], print w[PPC], print ram[$14000]\n"
    "regs                   the Z80's registers, the stack, the beam\n"
    "set <reg> <expr>       e.g. set pc $0556, set a 0, set z 1 (A F BC DE HL IX IY SP PC\n"
    "                       AF' BC' DE' HL' I R IM IFF1 IFF2 S Z H P/V N C)\n"
    "mem <space> <addr> [len]    dump memory (no side effects); space is cpu (default),\n"
    "                       ram (every bank, bank n at n*$4000), rom or card (page n at n*$1000)\n"
    "poke <space> <addr> <v...>  write memory (RAM, the card's RAM; ROM is not writable)\n"
    "stack                  the words at SP\n"
    "video [section]        the ULA: cell registers colours rows writes timing\n"
    "screen                 the screen as text\n"
    "keys | ay | paging     the keyboard matrix; the beeper and the AY; $FE, $7FFD, $1FFD\n"
    "tape                   the tape\n"
    "card | w5100           the FujiNet card; SpectraNet's W5100 sockets\n"
    "basic [vars]           the BASIC program, or its variables\n"
    "label <addr> [name] | labels [file]\n"
    "disasm [addr] [n]\n"
    "trace [on|off|clear|n] record / show the last n instructions\n"
    "watch [space] [expr|lo-hi]  add to / list the watch list; unwatch <n|all>\n"
    "find [space] [hex] <bytes> | find [space] text <string>   search a stopped space\n"
    "save <dis|mem|ram|scr|screen|text|basic|regs> <file>\n"
    "Addresses (break, bp*, runto, disasm, mem, poke, label, delete) read a bare 1-4 digit\n"
    "number as hex: break 38 is $0038. Elsewhere (print, step n) it is decimal.\n"
    "Expressions: $5C3A 0x5C3A 5C3Ah 23610 %1010 o17; registers a f b c d e h l af bc de hl\n"
    "ix iy sp pc i r af' bc' de' hl', flags sf zf hf pf nf cf; [addr] a CPU byte, w[addr] a\n"
    "little-endian word, cpu[] ram[] rom[] card[] the four spaces; labels and system variables\n"
    "(PPC, ERR_NR, PROG, VARS, FRAMES, ...); tstates line frame; in a condition value, old\n"
    "(before a write) and addr; C operators.\n";

static char *next_tok(char **cur)
{
    char *str = *cur, *tok;
    while (*str && isspace((unsigned char)*str))
        str++;
    if (!*str)
    {
        *cur = str;
        return NULL;
    }
    tok = str;
    while (*str && !isspace((unsigned char)*str))
        str++;
    if (*str)
        *str++ = '\0';
    *cur = str;
    return tok;
}

static char *rest_of(char *cur)
{
    while (*cur && isspace((unsigned char)*cur))
        cur++;
    return cur;
}

static int eval(zxdebug *d, outbuf *obuf, const char *text, long *val)
{
    char err[96];
    if (zxdebug_eval(d, text, val, err, sizeof err) != 0)
    {
        out(obuf, "error: %s\n", err);
        return -1;
    }
    return 0;
}

/* An address argument: a bare 1-4 digit token is hex, as in the windows'
 * address boxes ("break 38" is $0038), unless it names a label; anything
 * else is an expression ($38, 0x38, 56 needs a sign of its base there). */
static int eval_addr(zxdebug *d, outbuf *obuf, const char *text, long *val)
{
    size_t n = strlen(text), i;
    for (i = 0; i < n && isxdigit((unsigned char)text[i]); i++)
        ;
    if (n >= 1 && n <= 4 && i == n && zxdebug_label_address(d, text) < 0)
    {
        *val = strtol(text, NULL, 16);
        return 0;
    }
    return eval(d, obuf, text, val);
}

/* "<addr>" or "<addr>-<end>" */
static int range(zxdebug *d, outbuf *obuf, char *tok, long *first, long *last)
{
    char *dash = strchr(tok + 1, '-');
    if (dash)
    {
        *dash = '\0';
        if (eval_addr(d, obuf, tok, first) || eval_addr(d, obuf, dash + 1, last))
            return -1;
        return 0;
    }
    if (eval_addr(d, obuf, tok, first))
        return -1;
    *last = *first;
    return 0;
}

/* cpu, ram, rom, card (and short forms), else -1 */
static int space_by_name(const char *name)
{
    static const struct { const char *name; int space; } map[] = {
        {"cpu", ZX_SPACE_CPU}, {"mem", ZX_SPACE_CPU},
        {"ram", ZX_SPACE_RAM}, {"banks", ZX_SPACE_RAM},
        {"rom", ZX_SPACE_ROM}, {"roms", ZX_SPACE_ROM},
        {"card", ZX_SPACE_CARD},
    };
    for (unsigned idx = 0; idx < sizeof map / sizeof map[0]; idx++)
        if (!strcasecmp(map[idx].name, name))
            return map[idx].space;
    return -1;
}

/* An optional leading space word ("ram 14000", "card 48400") on a watch or find:
 * its space, with *text moved past it; CPU when there is none. */
static int watch_space(char **text)
{
    char *word_start = *text, *word_end = word_start;
    int space;

    while (*word_end && !isspace((unsigned char)*word_end))
        word_end++;
    if (word_end - word_start >= 3 && word_end - word_start < 10)
    {
        char word[10];
        memcpy(word, word_start, (size_t)(word_end - word_start));
        word[word_end - word_start] = '\0';
        space = space_by_name(word);
        if (space >= 0)
        {
            *text = rest_of(word_end);
            return space;
        }
    }
    return ZX_SPACE_CPU;
}

static void show_regs(zxdebug *d, outbuf *obuf)
{
    zxdebug_cpu cpu;
    zxdebug_line line;
    int pcl;

    zxdebug_cpu_get(d, &cpu);
    if (cpu.pc < 0)
    {
        out(obuf, "the machine is not running\n");
        return;
    }
    out(obuf, "AF=%04X BC=%04X DE=%04X HL=%04X IX=%04X IY=%04X SP=%04X PC=%04X\n", cpu.af, cpu.bc,
        cpu.de, cpu.hl, cpu.ix, cpu.iy, cpu.sp, cpu.pc);
    out(obuf, "AF'=%04X BC'=%04X DE'=%04X HL'=%04X I=%02X R=%02X IM %d IFF1=%d IFF2=%d\n", cpu.af_,
        cpu.bc_, cpu.de_, cpu.hl_, cpu.i, cpu.r, cpu.im, cpu.iff1, cpu.iff2);
    out(obuf, "flags [%c%c%c%c%c%c%c%c]%s%s\n", cpu.sf ? 'S' : 's', cpu.zf ? 'Z' : 'z', cpu.yf ? '5' : '-',
        cpu.hf ? 'H' : 'h', cpu.xf ? '3' : '-', cpu.pf ? 'P' : 'p', cpu.nf ? 'N' : 'n', cpu.cf ? 'C' : 'c',
        cpu.halted ? "  HALTED" : "", cpu.in_reset ? "  IN RESET (the card holds it)" : "");
    out(obuf, "stack:");
    for (int idx = 0; idx < cpu.stack_n && idx < 4; idx++)
        out(obuf, " %04X", cpu.stack[idx]);
    out(obuf, "\n");
    if (zxdebug_disassemble(d, (uint16_t)cpu.pc, &line, 1, &pcl) == 1)
        out(obuf, "next: %04X  %-11s %s\n", line.address, line.bytes, line.disasm);
    out(obuf, "line %d T %d  frame %u  tstates %llu  instructions %llu  %u Hz\n", cpu.vpos, cpu.hpos,
        cpu.frame, (unsigned long long)cpu.tstates, (unsigned long long)cpu.instructions, cpu.cpu_hz);
}

static void dump(outbuf *obuf, int space, uint32_t addr, const uint8_t *bytes, int num)
{
    static const int width[4] = { 4, 5, 5, 5 };
    static const unsigned mask[4] = { 0xffff, 0x1ffff, 0xffff, 0xfffff };

    for (int idx = 0; idx < num; idx += 16)
    {
        out(obuf, "%0*X ", width[space], (addr + (uint32_t)idx) & mask[space]);
        for (int col = 0; col < 16; col++)
        {
            if (col < num - idx)
                out(obuf, " %02X", bytes[idx + col]);
            else
                out(obuf, "   ");
        }
        out(obuf, "  ");
        for (int col = 0; col < 16 && idx + col < num; col++)
            out(obuf, "%c", (bytes[idx + col] >= 0x20 && bytes[idx + col] < 0x7f) ? bytes[idx + col] : '.');
        out(obuf, "\n");
    }
}

/* the system variables' names in a dumped CPU range */
static void dump_names(zxdebug *d, outbuf *obuf, int space, uint32_t addr, int num)
{
    if (space != ZX_SPACE_CPU)
        return;
    for (int idx = 0; idx < num; idx++)
    {
        char name[48];
        const uint16_t a = (uint16_t)(addr + (uint32_t)idx);
        if (a >= 0x5C00 && a < 0x5CB6 && zxdebug_address_label(d, a, name, sizeof name) > 0)
            out(obuf, "  %04X %s\n", a, name);
    }
}

static void list_breaks(zxdebug *d, outbuf *obuf)
{
    zxdebug_breakpoint bpts[128];
    int num = zxdebug_breakpoint_list(d, bpts, 128);
    if (!num)
    {
        out(obuf, "no breakpoints\n");
        return;
    }
    for (int idx = 0; idx < num; idx++)
    {
        char desc[256];
        zxbp_describe(d, &bpts[idx], desc, sizeof desc);
        out(obuf, "#%d %s%s  hits %u\n", bpts[idx].id, desc, bpts[idx].enabled ? "" : " (disabled)", bpts[idx].hits);
    }
}

/* break / bpr / bpw / bpa / bpin / bpout : "<a>[-<end>] [condition]" */
static void add_bp(zxdebug *d, outbuf *obuf, int type, char *args)
{
    char *tok = next_tok(&args);
    long first, last;
    int bpid;

    if (!tok)
    {
        out(obuf, "usage: <addr>[-<end>] [condition]\n");
        return;
    }
    if (range(d, obuf, tok, &first, &last))
        return;
    if (first < 0 || last < 0 || first > 0xffff || last > 0xffff)
    {
        out(obuf, "error: address out of range\n");
        return;
    }
    bpid = zxdebug_breakpoint_add(d, type, (uint16_t)first, (uint16_t)last, rest_of(args));
    if (bpid < 0)
        out(obuf, "error: the condition does not parse, or there is no room\n");
    else
        out(obuf, "breakpoint #%d\n", bpid);
}

/* "set <reg>": an zxdebug_reg, else -1 */
static int reg_by_name(const char *name)
{
    for (int reg = 0; reg < ZX_REG_COUNT; reg++)
        if (!strcasecmp(zxdebug_reg_name(reg), name))
            return reg;
    return -1;
}

int zxdebug_command(zxdebug *d, const char *command, char *dst, int dstsz)
{
    char line[512];
    char *cur = line, *cmd;
    outbuf obuf = { dst, dstsz, 0 };
    long val, aux;

    if (!d || !dst || dstsz <= 0)
        return 0;
    dst[0] = '\0';
    snprintf(line, sizeof line, "%s", command ? command : "");
    cmd = next_tok(&cur);
    if (!cmd)
        return 0;
    for (char *chp = cmd; *chp; chp++)
        *chp = (char)tolower((unsigned char)*chp);

    if (!strcmp(cmd, "help") || !strcmp(cmd, "?"))
        out(&obuf, "%s", help_text);
    else if (!strcmp(cmd, "step") || !strcmp(cmd, "s"))
    {
        char *tok = next_tok(&cur);
        val = 1;
        if (tok && eval(d, &obuf, tok, &val))
            return obuf.len;
        if (!zxdebug_is_stopped(d))
            out(&obuf, "the machine is running (stop first)\n");
        else
            zxdebug_step_n(d, (int)val);
    }
    else if (!strcmp(cmd, "over") || !strcmp(cmd, "o"))
        zxdebug_step_over(d);
    else if (!strcmp(cmd, "out"))
        zxdebug_step_out(d);
    else if (!strcmp(cmd, "run") || !strcmp(cmd, "go") || !strcmp(cmd, "g"))
        zxdebug_resume(d);
    else if (!strcmp(cmd, "stop"))
        zxdebug_stop(d);
    else if (!strcmp(cmd, "runto"))
    {
        char *tok = next_tok(&cur);
        if (!tok || eval_addr(d, &obuf, tok, &val))
            return obuf.len;
        zxdebug_run_to(d, (uint16_t)val);
    }
    else if (!strcmp(cmd, "scanline") || !strcmp(cmd, "frame"))
    {
        char *tok = next_tok(&cur);
        val = 1;
        if (tok && eval(d, &obuf, tok, &val))
            return obuf.len;
        if (!strcmp(cmd, "frame"))
            zxdebug_frame(d, (int)val);
        else
            zxdebug_scanline(d, (int)val);
    }
    else if (!strcmp(cmd, "break") || !strcmp(cmd, "bp"))
        add_bp(d, &obuf, ZXDEBUG_BP_EXEC, cur);
    else if (!strcmp(cmd, "bpr"))
        add_bp(d, &obuf, ZXDEBUG_BP_READ, cur);
    else if (!strcmp(cmd, "bpw"))
        add_bp(d, &obuf, ZXDEBUG_BP_WRITE, cur);
    else if (!strcmp(cmd, "bpa"))
        add_bp(d, &obuf, ZXDEBUG_BP_ACCESS, cur);
    else if (!strcmp(cmd, "bpin"))
        add_bp(d, &obuf, ZXDEBUG_BP_PORT_IN, cur);
    else if (!strcmp(cmd, "bpout"))
        add_bp(d, &obuf, ZXDEBUG_BP_PORT_OUT, cur);
    else if (!strcmp(cmd, "bline"))
    {
        char *tok = next_tok(&cur);
        int bpid;
        if (!tok || eval(d, &obuf, tok, &val))
        {
            if (!tok)
                out(&obuf, "usage: bline <line>\n");
            return obuf.len;
        }
        bpid = zxdebug_basic_break_line(d, (int)val);
        if (bpid < 0)
            out(&obuf, "error: a line is 0-9999\n");
        else
            out(&obuf, "breakpoint #%d (BASIC line %ld)\n", bpid, val);
    }
    else if (!strcmp(cmd, "delete") || !strcmp(cmd, "enable") || !strcmp(cmd, "disable"))
    {
        char *tok = next_tok(&cur);
        if (!tok)
            out(&obuf, "usage: %s <id>\n", cmd);
        else
        {
            zxdebug_breakpoint bpts[128];
            const int num = zxdebug_breakpoint_list(d, bpts, 128);
            const int is_id = tok[0] == '#';
            long bpid = strtol(is_id ? tok + 1 : tok, NULL, 0);
            int found = 0;

            /* "#3" is an id; a plain number is one when a breakpoint has it,
             * else an address (delete only) */
            for (int idx = 0; idx < num; idx++)
                if (bpts[idx].id == bpid)
                    found = 1;
            if (!found && !is_id && !strcmp(cmd, "delete") && eval_addr(d, &obuf, tok, &val) == 0)
            {
                for (int idx = 0; idx < num; idx++)
                    if ((bpts[idx].type & ZXDEBUG_BP_EXEC) && val >= bpts[idx].start && val <= bpts[idx].end)
                    {
                        zxdebug_breakpoint_remove(d, bpts[idx].id);
                        found = 1;
                    }
                if (!found)
                    out(&obuf, "no breakpoint #%ld or at $%04lX\n", bpid, val & 0xffff);
            }
            else if (!found)
                out(&obuf, "no breakpoint #%ld\n", bpid);
            else if (!strcmp(cmd, "delete"))
                zxdebug_breakpoint_remove(d, (int)bpid);
            else
                zxdebug_breakpoint_enable(d, (int)bpid, !strcmp(cmd, "enable"));
        }
    }
    else if (!strcmp(cmd, "clear"))
        zxdebug_breakpoint_clear(d);
    else if (!strcmp(cmd, "breaks") || !strcmp(cmd, "bl"))
        list_breaks(d, &obuf);
    else if (!strcmp(cmd, "print") || !strcmp(cmd, "p"))
    {
        if (eval(d, &obuf, rest_of(cur), &val) == 0)
        {
            char bin[17];
            const int bits = (val >= 0 && val < 256) ? 8 : 16;
            for (int idx = 0; idx < bits; idx++)
                bin[idx] = (char)('0' + ((val >> (bits - 1 - idx)) & 1));
            bin[bits] = '\0';
            out(&obuf, val >= 0 && val < 256 ? "$%02lX  %ld  o%lo  %%%s\n" : "$%04lX  %ld  o%lo  %%%s\n",
                (unsigned long)val & 0xffff, val, (unsigned long)val & 0xffff, bin);
        }
    }
    else if (!strcmp(cmd, "regs") || !strcmp(cmd, "r"))
        show_regs(d, &obuf);
    else if (!strcmp(cmd, "set"))
    {
        char *regtok = next_tok(&cur);
        int reg = regtok ? reg_by_name(regtok) : -1;
        if (reg < 0)
            out(&obuf, "usage: set <reg> <expr>   (A F BC DE HL IX IY SP PC AF' BC' DE' HL' I R IM IFF1 IFF2 S Z H P/V N C)\n");
        else if (eval(d, &obuf, rest_of(cur), &val) == 0)
        {
            if (!zxdebug_is_stopped(d))
                out(&obuf, "the machine is running (stop first)\n");
            else
            {
                zxdebug_cpu_set(d, reg, (int)val);
                show_regs(d, &obuf);
            }
        }
    }
    else if (!strcmp(cmd, "mem") || !strcmp(cmd, "m"))
    {
        char *tok = next_tok(&cur), *lentok;
        uint8_t buf[256];
        int space = ZX_SPACE_CPU;
        if (tok && space_by_name(tok) >= 0)
        {
            space = space_by_name(tok);
            tok = next_tok(&cur);
        }
        lentok = next_tok(&cur);
        aux = 64;
        if (!tok || eval_addr(d, &obuf, tok, &val) || (lentok && eval(d, &obuf, lentok, &aux)))
        {
            if (!tok)
                out(&obuf, "usage: mem [cpu|ram|rom|card] <addr> [len]\n");
            return obuf.len;
        }
        if (aux > 256)
            aux = 256;
        if (aux < 1)
            aux = 1;
        zxdebug_read(d, space, (uint32_t)val, buf, (int)aux);
        out(&obuf, "%s space\n", zxmem_space_name(space));
        dump(&obuf, space, (uint32_t)val, buf, (int)aux);
        dump_names(d, &obuf, space, (uint32_t)val, (int)aux);
    }
    else if (!strcmp(cmd, "poke"))
    {
        char *tok = next_tok(&cur), *valtok;
        int num = 0, space = ZX_SPACE_CPU;
        if (tok && space_by_name(tok) >= 0)
        {
            space = space_by_name(tok);
            tok = next_tok(&cur);
        }
        if (!tok || eval_addr(d, &obuf, tok, &val))
        {
            if (!tok)
                out(&obuf, "usage: poke [cpu|ram|card] <addr> <v...>\n");
            return obuf.len;
        }
        while ((valtok = next_tok(&cur)) != NULL)
        {
            if (eval(d, &obuf, valtok, &aux))
                return obuf.len;
            zxdebug_write(d, space, (uint32_t)(val + num), (uint8_t)aux);
            num++;
        }
        out(&obuf, "%d byte%s at %s $%lX\n", num, num == 1 ? "" : "s", zxmem_space_name(space), (unsigned long)val);
    }
    else if (!strcmp(cmd, "stack"))
        obuf.len += zxdebug_text_stack(d, dst + obuf.len, dstsz - obuf.len);
    else if (!strcmp(cmd, "screen"))
        obuf.len += zxdebug_text_screen(d, dst + obuf.len, dstsz - obuf.len);
    else if (!strcmp(cmd, "video"))
    {
        /* a short-lived Video tab: it reads the machine and goes away */
        char *arg = next_tok(&cur);
        int section = ZXVID_S_REGISTERS;
        if (arg)
        {
            section = zxvid_section_from_name(arg);
            if (section < 0)
            {
                out(&obuf, "video: cell, registers, colours, rows, writes or timing\n");
                return obuf.len;
            }
        }
        {
            zxvid_tab *tab = zxvid_tab_new(d);
            if (!tab)
                out(&obuf, "video: not available\n");
            else
            {
                static char text[16384];
                int len;

                zxvid_tab_refresh(tab, 1);
                len = zxvid_tab_text(tab, section, text, (int)sizeof text);
                zxvid_tab_free(tab);
                if (len > 0)
                    out(&obuf, "%s\n", text);
                else
                    out(&obuf, "video: no frame yet\n");
            }
        }
    }
    else if (!strcmp(cmd, "keys") || !strcmp(cmd, "input"))
        obuf.len += zxdebug_text_keys(d, dst + obuf.len, dstsz - obuf.len);
    else if (!strcmp(cmd, "ay") || !strcmp(cmd, "sound"))
        obuf.len += zxdebug_text_ay(d, dst + obuf.len, dstsz - obuf.len);
    else if (!strcmp(cmd, "paging"))
        obuf.len += zxdebug_text_paging(d, dst + obuf.len, dstsz - obuf.len);
    else if (!strcmp(cmd, "tape"))
        obuf.len += zxdebug_text_tape(d, dst + obuf.len, dstsz - obuf.len);
    else if (!strcmp(cmd, "card"))
        obuf.len += zxdebug_text_card(d, dst + obuf.len, dstsz - obuf.len);
    else if (!strcmp(cmd, "w5100"))
        obuf.len += zxdebug_text_w5100(d, dst + obuf.len, dstsz - obuf.len);
    else if (!strcmp(cmd, "basic"))
    {
        char *tok = next_tok(&cur);
        if (tok && !strcmp(tok, "vars"))
            obuf.len += zxdebug_basic_vars(d, dst + obuf.len, dstsz - obuf.len);
        else
        {
            static zxdebug_basic_line lines[128];
            int current, total, line_no, stmt, running;
            const int n = zxdebug_basic_list(d, lines, 128, &current, &total);
            zxdebug_basic_position(d, &line_no, &stmt, &running);
            if (!total)
                out(&obuf, "no program\n");
            for (int idx = 0; idx < n; idx++)
                out(&obuf, "%c%s\n", idx == current ? '>' : ' ', lines[idx].text);
            if (total > n)
                out(&obuf, "... %d more lines\n", total - n);
            if (line_no >= 0)
                out(&obuf, "at line %d statement %d%s\n", line_no, stmt, running ? "" : " (stopped)");
        }
    }
    else if (!strcmp(cmd, "label"))
    {
        char *tok = next_tok(&cur), *lname = next_tok(&cur);
        if (!tok || eval_addr(d, &obuf, tok, &val))
            return obuf.len;
        zxdebug_set_label(d, (uint16_t)(val & 0xffff), lname);
    }
    else if (!strcmp(cmd, "labels"))
    {
        char msg[256];
        char *path = rest_of(cur);
        zxdebug_load_symbols(d, *path ? path : NULL, msg, sizeof msg);
        out(&obuf, "%s\n", msg);
    }
    else if (!strcmp(cmd, "disasm") || !strcmp(cmd, "d"))
    {
        char *tok = next_tok(&cur), *cnttok = next_tok(&cur);
        zxdebug_line lines[64];
        zxdebug_cpu cpu;
        int pcl, cnt;
        zxdebug_cpu_get(d, &cpu);
        val = cpu.pc;
        aux = 16;
        if ((tok && eval_addr(d, &obuf, tok, &val)) || (cnttok && eval(d, &obuf, cnttok, &aux)))
            return obuf.len;
        if (aux > 64)
            aux = 64;
        if (aux < 1)
            aux = 1;
        cnt = zxdebug_disassemble(d, (uint16_t)val, lines, (int)aux, &pcl);
        for (int idx = 0; idx < cnt; idx++)
        {
            if (lines[idx].label[0])
                out(&obuf, "%s:\n", lines[idx].label);
            out(&obuf, "%c%c%04X  %-11s %-18s%s%s\n", lines[idx].is_pc ? '>' : ' ',
                lines[idx].has_breakpoint ? '*' : ' ', lines[idx].address, lines[idx].bytes,
                lines[idx].disasm, lines[idx].comment[0] ? "; " : "", lines[idx].comment);
        }
    }
    else if (!strcmp(cmd, "trace"))
    {
        char *tok = next_tok(&cur);
        if (tok && !strcmp(tok, "on"))
            zxdebug_trace_enable(d, 1);
        else if (tok && !strcmp(tok, "off"))
            zxdebug_trace_enable(d, 0);
        else if (tok && !strcmp(tok, "clear"))
            zxdebug_trace_clear(d);
        else
        {
            zxdebug_trace trbuf[64];
            int num;
            aux = 16;
            if (tok && eval(d, &obuf, tok, &aux))
                return obuf.len;
            if (aux > 64)
                aux = 64;
            if (aux < 1)
                aux = 1;
            num = zxdebug_trace_read(d, trbuf, (int)aux);
            if (!num)
                out(&obuf, "trace is %s and empty\n", zxdebug_trace_enabled(d) ? "on" : "off");
            for (int idx = num - 1; idx >= 0; idx--)
            {
                char text[160];
                zxdebug_trace_format(&trbuf[idx], text, sizeof text);
                out(&obuf, "%10llu %3d:%3d  %s\n", (unsigned long long)trbuf[idx].cycles, trbuf[idx].vpos, trbuf[idx].hpos, text);
            }
        }
    }
    else if (!strcmp(cmd, "watch"))
    {
        char *text = rest_of(cur);
        int space = watch_space(&text);

        if (*text && zxwatch_add(space, text) < 0)
            out(&obuf, "no room for another watch\n");
        if (!zxwatch_count())
            out(&obuf, "no watches (watch [cpu|ram|rom|card] <addr|label|lo-hi>)\n");
        else
            for (int idx = 0; idx < zxwatch_count(); idx++)
            {
                char text_line[160];
                zxwatch_format(d, idx, text_line, sizeof text_line);
                out(&obuf, "%2d  %s\n", idx, text_line);
            }
    }
    else if (!strcmp(cmd, "unwatch"))
    {
        char *token = next_tok(&cur);
        if (token && !strcmp(token, "all"))
            zxwatch_clear();
        else if (token && eval(d, &obuf, token, &val))
            return obuf.len;
        else if (token)
            zxwatch_remove((int)val);
        else
            out(&obuf, "unwatch <n|all>\n");
    }
    else if (!strcmp(cmd, "find"))
    {
        char *text = rest_of(cur), *token;
        const int space = watch_space(&text);
        int kind = ZXSEARCH_HEX, count = 0, flags = 0, found;
        uint8_t pat[ZXSEARCH_MAX], mask;
        uint32_t hit[32];
        char joined[160];

        cur = text;
        token = next_tok(&cur);
        if (token && !strcmp(token, "text"))
        {
            kind = ZXSEARCH_TEXT;
            token = rest_of(cur);
        }
        else if (token && !strcmp(token, "hex"))
            token = rest_of(cur);
        else if (token)
        {
            snprintf(joined, sizeof joined, "%s %s", token, rest_of(cur));
            token = joined;
        }
        if (!token || !*token || !zxsearch_parse(kind, token, pat, &count, &mask, &flags))
        {
            out(&obuf, "find [space] [hex] <bytes> | find [space] text <string>\n");
            return obuf.len;
        }
        found = zxdebug_search(d, space, pat, count, mask, flags, 0, 0xffffffffu, hit, 32);
        if (found < 0)
            out(&obuf, "stop the machine first\n");
        else if (!found)
            out(&obuf, "not found\n");
        else
            for (int idx = 0; idx < found; idx++)
            {
                if (space == ZX_SPACE_CPU)
                    out(&obuf, "$%04X\n", hit[idx]);
                else
                    out(&obuf, "%s $%X\n", zxmem_space_name(space), hit[idx]);
            }
    }
    else if (!strcmp(cmd, "save"))
    {
        char *kind = next_tok(&cur);
        char *path = rest_of(cur);
        char msg[300];
        if (!kind || !*path)
            out(&obuf, "usage: save <dis|mem|ram|scr|screen|text|basic|regs> <file>\n");
        else
        {
            zxdebug_save(d, kind, path, msg, sizeof msg);
            out(&obuf, "%s\n", msg);
        }
    }
    else
        out(&obuf, "unknown command '%s' (try help)\n", cmd);

    return obuf.len;
}

int zxdebug_completions(zxdebug *d, const char *prefix, char *dst, int dstsz)
{
    outbuf obuf = { dst, dstsz, 0 };
    const char *word;
    size_t num;
    int count = 0;
    const int first_word = !strchr(prefix ? prefix : "", ' ');

    if (!d || !dst || dstsz <= 0)
        return 0;
    dst[0] = '\0';
    if (!prefix)
        prefix = "";
    word = strrchr(prefix, ' ');
    word = word ? word + 1 : prefix;
    num = strlen(word);

    if (first_word)
    {
        for (int idx = 0; commands[idx]; idx++)
            if (!strncmp(commands[idx], word, num))
            {
                out(&obuf, "%s\n", commands[idx]);
                count++;
            }
        return count;
    }
    if (!strncmp(prefix, "save ", 5) && !strchr(prefix + 5, ' '))
    {
        static const char *const kinds[] = { "dis", "mem", "ram", "scr", "screen", "text", "basic",
                                             "regs", NULL };
        for (int idx = 0; kinds[idx]; idx++)
            if (!strncmp(kinds[idx], word, num))
            {
                out(&obuf, "%s\n", kinds[idx]);
                count++;
            }
        return count;
    }
    if (!strncmp(prefix, "video ", 6) && !strchr(prefix + 6, ' '))
    {
        for (int idx = 0; idx < ZXVID_S_COUNT; idx++)
            if (!strncmp(zxvid_section_key(idx), word, num))
            {
                out(&obuf, "%s\n", zxvid_section_key(idx));
                count++;
            }
        return count;
    }
    if ((!strncmp(prefix, "mem ", 4) && !strchr(prefix + 4, ' ')) ||
        (!strncmp(prefix, "poke ", 5) && !strchr(prefix + 5, ' ')))
    {
        static const char *const spaces[] = { "cpu", "ram", "rom", "card", NULL };
        for (int idx = 0; spaces[idx]; idx++)
            if (!strncmp(spaces[idx], word, num))
            {
                out(&obuf, "%s\n", spaces[idx]);
                count++;
            }
        return count;
    }
    for (int idx = 0; zxdebug_reg_names[idx]; idx++)
        if (num && !strncmp(zxdebug_reg_names[idx], word, num))
        {
            out(&obuf, "%s\n", zxdebug_reg_names[idx]);
            count++;
        }
    {
        symtab *symt = zxdebug_symbols(d);
        const char *name;
        zxdebug_lock();
        for (int idx = 0; (name = symtab_name_at(symt, idx)) != NULL && count < 200; idx++)
            if (num && !strncasecmp(name, word, num))
            {
                out(&obuf, "%s\n", name);
                count++;
            }
        zxdebug_unlock();
    }
    return count;
}
