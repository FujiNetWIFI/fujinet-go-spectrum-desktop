/*
 * basicview.c -- the BASIC tab: Sinclair BASIC's program (PROG to VARS) as
 * listed text, the line the interpreter is on (PPC, SUBPPC), and the
 * variables (VARS to E_LINE).
 *
 * A program line is its number (two bytes, high first), its length (two
 * bytes, low first) and its text up to an ENTER ($0D). Keywords are single
 * bytes ($A3-$FF); a number typed into a line is followed by $0E and its
 * five-byte value, which LIST does not show; colour and position controls
 * ($10-$17) carry one or two operand bytes. The 128 and +3 editors keep the
 * same layout and system variables.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "debugger_internal.h"

#include "host.h"

#define SYS_ERR_NR  0x5C3A
#define SYS_PPC     0x5C45
#define SYS_SUBPPC  0x5C47
#define SYS_VARS    0x5C4B
#define SYS_PROG    0x5C53
#define SYS_E_LINE  0x5C59

static const char *const k_tokens[] = {
    "SPECTRUM", "PLAY", "RND", "INKEY$", "PI", "FN", "POINT", "SCREEN$", "ATTR", "AT", "TAB",
    "VAL$", "CODE", "VAL", "LEN", "SIN", "COS", "TAN", "ASN", "ACS", "ATN", "LN", "EXP", "INT",
    "SQR", "SGN", "ABS", "PEEK", "IN", "USR", "STR$", "CHR$", "NOT", "BIN", "OR", "AND", "<=",
    ">=", "<>", "LINE", "THEN", "TO", "STEP", "DEF FN", "CAT", "FORMAT", "MOVE", "ERASE",
    "OPEN #", "CLOSE #", "MERGE", "VERIFY", "BEEP", "CIRCLE", "INK", "PAPER", "FLASH", "BRIGHT",
    "INVERSE", "OVER", "OUT", "LPRINT", "LLIST", "STOP", "READ", "DATA", "RESTORE", "NEW",
    "BORDER", "CONTINUE", "DIM", "REM", "FOR", "GO TO", "GO SUB", "INPUT", "LOAD", "LIST", "LET",
    "PAUSE", "NEXT", "POKE", "PRINT", "PLOT", "RUN", "SAVE", "RANDOMIZE", "IF", "CLS", "DRAW",
    "CLEAR", "RETURN", "COPY",
};

static uint16_t word(uint16_t a)
{
    return (uint16_t)(zxm_peek(a) | (zxm_peek((uint16_t)(a + 1)) << 8));
}

typedef struct {
    char *dst;
    int size, len;
} out_t;

static void emit(out_t *o, const char *s)
{
    while (*s && o->len < o->size - 1)
        o->dst[o->len++] = *s++;
    o->dst[o->len] = '\0';
}

static int last_char(const out_t *o)
{
    return o->len ? o->dst[o->len - 1] : ' ';
}

/* One byte of program text into o; returns how many bytes it used. */
static int detoken(out_t *o, uint16_t a, uint16_t end)
{
    const uint8_t c = zxm_peek(a);
    char buf[16];

    if (c == 0x0E)
        return a + 6 <= end ? 6 : 1;            /* a number's hidden value */
    if (c >= 0x10 && c <= 0x15)
        return 2;                                /* INK..OVER and an operand */
    if (c == 0x16 || c == 0x17)
        return 3;                                /* AT and TAB and two */
    if (c >= 0xA3)
    {
        const char *t = k_tokens[c - 0xA3];
        const int op = t[0] == '<' || t[0] == '>';
        if (!op && last_char(o) != ' ')
            emit(o, " ");
        emit(o, t);
        if (!op)
            emit(o, " ");
        return 1;
    }
    if (c >= 0x90)
    {
        snprintf(buf, sizeof buf, "\\%c", 'a' + (c - 0x90));      /* a UDG */
        emit(o, buf);
        return 1;
    }
    if (c >= 0x80)
    {
        snprintf(buf, sizeof buf, "\\#%03u", c);                  /* a block graphic */
        emit(o, buf);
        return 1;
    }
    if (c == 0x60)
        emit(o, "\xc2\xa3");                                       /* the pound sign */
    else if (c == 0x7F)
        emit(o, "\xc2\xa9");                                       /* the copyright sign */
    else if (c >= 0x20)
    {
        buf[0] = (char)c;
        buf[1] = '\0';
        if (c == ' ' && last_char(o) == ' ')
            return 1;
        emit(o, buf);
    }
    return 1;
}

/* A line's text after its 4-byte header at `a`. */
static void line_text(uint16_t a, int number, int length, char *dst, int dstsz)
{
    out_t o = { dst, dstsz, 0 };
    char head[16];
    const uint16_t start = (uint16_t)(a + 4), end = (uint16_t)(start + length);

    dst[0] = '\0';
    snprintf(head, sizeof head, "%d ", number);
    emit(&o, head);
    for (uint16_t p = start; p < end;)
    {
        if (zxm_peek(p) == 0x0D)
            break;
        p = (uint16_t)(p + detoken(&o, p, end));
    }
    while (o.len > 0 && dst[o.len - 1] == ' ')
        dst[--o.len] = '\0';
}

static int list_locked(zxdebug_basic_line *out, int max, int *current, int *total)
{
    const uint16_t prog = word(SYS_PROG), vars = word(SYS_VARS);
    const uint16_t ppc = word(SYS_PPC);
    int n = 0, count = 0;

    if (current)
        *current = -1;
    if (vars <= prog || vars - prog > 0xA000)
    {
        if (total)
            *total = 0;
        return 0;
    }
    for (uint16_t a = prog; a < vars && count < 10000;)
    {
        const int number = (zxm_peek(a) << 8) | zxm_peek((uint16_t)(a + 1));
        const int length = zxm_peek((uint16_t)(a + 2)) | (zxm_peek((uint16_t)(a + 3)) << 8);
        if (number > 9999 || length <= 0 || a + 4 + length > vars + 1)
            break;
        if (out && n < max)
        {
            zxdebug_basic_line *l = &out[n];
            memset(l, 0, sizeof *l);
            l->number = number;
            l->addr = a;
            l->length = length;
            l->current = number == ppc;
            line_text(a, number, length, l->text, sizeof l->text);
            if (l->current && current)
                *current = n;
            n++;
        }
        count++;
        a = (uint16_t)(a + 4 + length);
    }
    if (total)
        *total = count;
    return n;
}

int zxdebug_basic_list(zxdebug *d, zxdebug_basic_line *out, int max, int *current, int *total)
{
    int n = 0;
    (void)d;
    if (current)
        *current = -1;
    if (total)
        *total = 0;
    zx_host_lock();
    if (zxdebug_running())
        n = list_locked(out, max, current, total);
    zx_host_unlock();
    return n;
}

void zxdebug_basic_position(zxdebug *d, int *line, int *statement, int *running)
{
    int ppc = -1, sub = 0, run = 0;
    (void)d;
    zx_host_lock();
    if (zxdebug_running())
    {
        ppc = word(SYS_PPC);
        sub = zxm_peek(SYS_SUBPPC);
        /* $FFFE: a command typed in the editor; an error report pending
         * (ERR_NR not $FF) means the program has stopped */
        run = ppc <= 9999 && zxm_peek(SYS_ERR_NR) == 0xFF;
        if (ppc > 9999)
            ppc = -1;
    }
    zx_host_unlock();
    if (line)
        *line = ppc;
    if (statement)
        *statement = sub;
    if (running)
        *running = run;
}

/* Sinclair's five-byte floating point (or its small-integer form). */
static double fp5(uint16_t a)
{
    const uint8_t e = zxm_peek(a);
    const uint8_t m[4] = { zxm_peek((uint16_t)(a + 1)), zxm_peek((uint16_t)(a + 2)),
                           zxm_peek((uint16_t)(a + 3)), zxm_peek((uint16_t)(a + 4)) };
    if (e == 0)
    {
        int v = m[1] | (m[2] << 8);
        if (m[0] == 0xFF)
            v -= 65536;
        return v;
    }
    {
        const double mant = (double)(((uint32_t)(m[0] | 0x80) << 24) | ((uint32_t)m[1] << 16) |
                                     ((uint32_t)m[2] << 8) | m[3]) / 4294967296.0;
        const double v = ldexp(mant, e - 128);
        return (m[0] & 0x80) ? -v : v;
    }
}

static int vars_locked(char *dst, int dstsz)
{
    const uint16_t vars = word(SYS_VARS), eline = word(SYS_E_LINE);
    out_t o = { dst, dstsz, 0 };
    char buf[160];
    int count = 0;

    dst[0] = '\0';
    for (uint16_t a = vars; a < eline && count < 512;)
    {
        const uint8_t b = zxm_peek(a);
        const char letter = (char)((b & 0x1F) | 0x60);
        if (b == 0x80)
            break;
        count++;
        switch (b & 0xE0)
        {
        case 0x60:                               /* a number, one letter */
            snprintf(buf, sizeof buf, "%c = %.10g\n", letter, fp5((uint16_t)(a + 1)));
            emit(&o, buf);
            a = (uint16_t)(a + 6);
            break;
        case 0xA0:                               /* a number, a longer name */
        {
            char name[64];
            int n = 0;
            uint16_t p = (uint16_t)(a + 1);
            name[n++] = letter;
            while (p < eline && n < 62)
            {
                const uint8_t c = zxm_peek(p++);
                name[n++] = (char)(c & 0x7F);
                if (c & 0x80)
                    break;
            }
            name[n] = '\0';
            snprintf(buf, sizeof buf, "%s = %.10g\n", name, fp5(p));
            emit(&o, buf);
            a = (uint16_t)(p + 5);
            break;
        }
        case 0x40:                               /* a string */
        {
            const uint16_t len = word((uint16_t)(a + 1));
            int k = 0;
            snprintf(buf, sizeof buf, "%c$ = \"", letter);
            emit(&o, buf);
            for (; k < len && k < 64; k++)
            {
                const uint8_t c = zxm_peek((uint16_t)(a + 3 + k));
                char ch[2] = { (char)(c >= 0x20 && c < 0x7F ? c : '?'), '\0' };
                emit(&o, ch);
            }
            emit(&o, k < len ? "\"...\n" : "\"\n");
            a = (uint16_t)(a + 3 + len);
            break;
        }
        case 0x80:                               /* an array of numbers */
        case 0xC0:                               /* an array of characters */
        {
            const uint16_t len = word((uint16_t)(a + 1));
            const int dims = zxm_peek((uint16_t)(a + 3));
            int off = snprintf(buf, sizeof buf, "%c%s(", letter, (b & 0xE0) == 0xC0 ? "$" : "");
            for (int k = 0; k < dims && k < 8 && off < (int)sizeof buf - 16; k++)
                off += snprintf(buf + off, sizeof buf - (size_t)off, "%s%u", k ? "," : "",
                                word((uint16_t)(a + 4 + 2 * k)));
            snprintf(buf + off, sizeof buf - (size_t)off, ") array\n");
            emit(&o, buf);
            a = (uint16_t)(a + 3 + len);
            break;
        }
        case 0xE0:                               /* a FOR loop's control variable */
            snprintf(buf, sizeof buf, "%c = %.10g (FOR to %.10g step %.10g, line %u:%u)\n", letter,
                     fp5((uint16_t)(a + 1)), fp5((uint16_t)(a + 6)), fp5((uint16_t)(a + 11)),
                     word((uint16_t)(a + 16)), zxm_peek((uint16_t)(a + 18)));
            emit(&o, buf);
            a = (uint16_t)(a + 19);
            break;
        default:
            a = eline;                           /* not a variable: stop */
            break;
        }
    }
    if (!count)
        emit(&o, "(no variables)\n");
    return o.len;
}

int zxdebug_basic_vars(zxdebug *d, char *dst, int dstsz)
{
    int n = 0;
    (void)d;
    if (!dst || dstsz <= 0)
        return 0;
    dst[0] = '\0';
    zx_host_lock();
    if (zxdebug_running())
        n = vars_locked(dst, dstsz);
    zx_host_unlock();
    return n;
}

int zxdebug_basic_text(char *dst, int dstsz)
{
    static zxdebug_basic_line lines[512];
    int n, total, len = 0;
    if (!dst || dstsz <= 0)
        return 0;
    dst[0] = '\0';
    n = list_locked(lines, 512, NULL, &total);
    for (int i = 0; i < n && len < dstsz - 1; i++)
        len += snprintf(dst + len, (size_t)(dstsz - len), "%s\n", lines[i].text);
    return len < dstsz ? len : dstsz - 1;
}
