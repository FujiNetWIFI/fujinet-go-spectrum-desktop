/*
 * memtools -- see core/include/zxmemtools.h.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "zxmemtools.h"
#include "debugger_internal.h"

#include <ctype.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* the nominal top of each space */
static long space_top(int space)
{
    static const long top[4] = { 0xFFFF, 0x1FFFF, 0xFFFF, 0xFFFFF };
    return space >= 0 && space <= ZX_SPACE_CARD ? top[space] : -1;
}

const char *zxmem_space_name(int space)
{
    static const char *const names[4] = { "CPU", "RAM", "ROM", "CARD" };
    return space >= 0 && space <= ZX_SPACE_CARD ? names[space] : "?";
}

/* ---- range parsing ------------------------------------------------------------ */

static int hexdigit(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

/* "$3FFF" and "0x3FFF" read as "3FFF" (the n:offset parts are hex anyway) */
static const char *skip_hex_prefix(const char *t)
{
    if (t[0] == '$')
        return t + 1;
    if (t[0] == '0' && (t[1] == 'x' || t[1] == 'X'))
        return t + 2;
    return t;
}

static int eval_addr(zxdebug *d, int space, const char *text, size_t len, long *out)
{
    char buf[128], err[64];
    long value;

    while (len && isspace((unsigned char)text[0])) { text++; len--; }
    while (len && isspace((unsigned char)text[len - 1])) len--;
    if (!len || len >= sizeof buf) return 0;
    memcpy(buf, text, len);
    buf[len] = '\0';

    /* "n:offset" (or "n,offset"), both hex: RAM bank n, ROM n, card page pp */
    if (space != ZX_SPACE_CPU) {
        char *sep = strpbrk(buf, ":,");
        if (sep) {
            static const long units[4] = { 0, 8, 4, 256 }, sizes[4] = { 0, 0x4000, 0x4000, 0x1000 };
            char *end1, *end2;
            long unit, off;
            *sep = '\0';
            const char *u = skip_hex_prefix(buf), *o = skip_hex_prefix(sep + 1);
            unit = strtol(u, &end1, 16);
            off = strtol(o, &end2, 16);
            if (end1 == u || *end1 || end2 == o || *end2 || unit < 0 ||
                unit >= units[space] || off < 0 || off >= sizes[space])
                return 0;
            *out = unit * sizes[space] + off;
            return 1;
        }
    }
    /* A bare 1-5 digit token is hex here (memory fields have always taken
     * "C000"; RAM and the card go past $FFFF), unless it names a label. */
    if (len <= 5u) {
        size_t pos;
        for (pos = 0; pos < len && hexdigit(buf[pos]); pos++) ;
        if (pos == len && zxdebug_label_address(d, buf) < 0) {
            value = strtol(buf, NULL, 16);
            *out = value;
            return value <= space_top(space);
        }
    }
    if (zxdebug_eval(d, buf, &value, err, sizeof err) != 0)
        return 0;
    if (value < 0 || value > space_top(space))
        return 0;
    *out = value;
    return 1;
}

/* No operator characters: a number or a label. */
static int plain(const char *t, size_t len)
{
    size_t i;
    for (i = 0; i < len; i++)
        if (strchr("+-*/%&|^<>=!~()[]{}", t[i])) return 0;
    return 1;
}

int zxsym_parse_range(zxdebug *d, int space, const char *text, uint32_t *low,
                       uint32_t *high)
{
    const char *dots, *cursor;
    size_t len;
    long first, last;

    if (!d || !text || !low || !high || space < 0 || space > ZX_SPACE_CARD) return 0;
    while (isspace((unsigned char)*text)) text++;
    len = strlen(text);
    if (!len) return 0;

    dots = strstr(text, "..");
    if (dots) {
        if (!eval_addr(d, space, text, (size_t)(dots - text), &first) ||
            !eval_addr(d, space, dots + 2, strlen(dots + 2), &last))
            return 0;
    } else {
        int split = 0;
        for (cursor = text + 1; *cursor; cursor++) {
            if (*cursor != '-') continue;
            if (plain(text, (size_t)(cursor - text)) && plain(cursor + 1, strlen(cursor + 1)) &&
                eval_addr(d, space, text, (size_t)(cursor - text), &first) &&
                eval_addr(d, space, cursor + 1, strlen(cursor + 1), &last)) {
                split = 1;
                break;
            }
        }
        if (!split) {
            if (!eval_addr(d, space, text, len, &first)) return 0;
            last = first;
        }
    }
    if (first > last) { long swap = first; first = last; last = swap; }
    *low = (uint32_t)first;
    *high = (uint32_t)last;
    return 1;
}

/* ---- watches ------------------------------------------------------------------ */

static struct {
    pthread_mutex_t mtx;
    char text[ZXWATCH_MAX][96];
    uint8_t space[ZXWATCH_MAX];
    int count;
    unsigned generation;
} g_watch = { .mtx = PTHREAD_MUTEX_INITIALIZER };

int zxwatch_count(void)
{
    int n;
    pthread_mutex_lock(&g_watch.mtx);
    n = g_watch.count;
    pthread_mutex_unlock(&g_watch.mtx);
    return n;
}

int zxwatch_add(int space, const char *text)
{
    int idx = -1;

    if (!text || space < 0 || space > ZX_SPACE_CARD) return -1;
    while (isspace((unsigned char)*text)) text++;
    if (!*text) return -1;
    pthread_mutex_lock(&g_watch.mtx);
    if (g_watch.count < ZXWATCH_MAX) {
        size_t len;
        idx = g_watch.count++;
        snprintf(g_watch.text[idx], sizeof g_watch.text[idx], "%s", text);
        g_watch.space[idx] = (uint8_t)space;
        len = strlen(g_watch.text[idx]);
        while (len && isspace((unsigned char)g_watch.text[idx][len - 1]))
            g_watch.text[idx][--len] = '\0';
        g_watch.generation++;
    }
    pthread_mutex_unlock(&g_watch.mtx);
    return idx;
}

void zxwatch_remove(int index)
{
    pthread_mutex_lock(&g_watch.mtx);
    if (index >= 0 && index < g_watch.count) {
        memmove(g_watch.text[index], g_watch.text[index + 1],
                (size_t)(g_watch.count - index - 1) * sizeof g_watch.text[0]);
        memmove(&g_watch.space[index], &g_watch.space[index + 1],
                (size_t)(g_watch.count - index - 1) * sizeof g_watch.space[0]);
        g_watch.count--;
        g_watch.generation++;
    }
    pthread_mutex_unlock(&g_watch.mtx);
}

void zxwatch_clear(void)
{
    pthread_mutex_lock(&g_watch.mtx);
    g_watch.count = 0;
    g_watch.generation++;
    pthread_mutex_unlock(&g_watch.mtx);
}

/* Valid until the next change; the windows are single-threaded users. */
const char *zxwatch_text(int index)
{
    const char *found = NULL;
    pthread_mutex_lock(&g_watch.mtx);
    if (index >= 0 && index < g_watch.count) found = g_watch.text[index];
    pthread_mutex_unlock(&g_watch.mtx);
    return found;
}

int zxwatch_space(int index)
{
    int space = ZX_SPACE_CPU;
    pthread_mutex_lock(&g_watch.mtx);
    if (index >= 0 && index < g_watch.count) space = g_watch.space[index];
    pthread_mutex_unlock(&g_watch.mtx);
    return space;
}

unsigned zxwatch_generation(void)
{
    unsigned gen;
    pthread_mutex_lock(&g_watch.mtx);
    gen = g_watch.generation;
    pthread_mutex_unlock(&g_watch.mtx);
    return gen;
}

int zxwatch_range(zxdebug *d, int index, uint32_t *low, uint32_t *high)
{
    char text[96];
    const char *text_ptr = zxwatch_text(index);

    if (!text_ptr) return 0;
    snprintf(text, sizeof text, "%s", text_ptr);
    return zxsym_parse_range(d, zxwatch_space(index), text, low, high);
}

/* an address as the space writes it */
static int addr_text(zxdebug *dbg, int space, uint32_t addr, char *dst, size_t size)
{
    switch (space) {
    case ZX_SPACE_RAM:
        (void)dbg;
        return snprintf(dst, size, "bank %u $%04X", addr >> 14, addr & 0x3FFF);
    case ZX_SPACE_ROM:
        return snprintf(dst, size, "ROM %u $%04X", addr >> 14, addr & 0x3FFF);
    case ZX_SPACE_CARD:    return snprintf(dst, size, "page %02X $%03X", addr >> 12, addr & 0xFFF);
    default:                return snprintf(dst, size, "$%04X", addr);
    }
}

int zxwatch_format(zxdebug *d, int index, char *dst, int dstsz)
{
    char text[96], where[40];
    uint32_t low, high;
    const char *watch = zxwatch_text(index);
    const int space = zxwatch_space(index);
    int len = 0, i;

    if (!dst || dstsz <= 0) return 0;
    dst[0] = '\0';
    if (!watch) return 0;
    snprintf(text, sizeof text, "%s", watch);
    if (!zxsym_parse_range(d, space, text, &low, &high))
        return snprintf(dst, (size_t)dstsz, "%-14s ?", text);
    addr_text(d, space, low, where, sizeof where);
    len = snprintf(dst, (size_t)dstsz, "%-14s %s%s%s", text, space == ZX_SPACE_CPU ? "" : zxmem_space_name(space),
                 space == ZX_SPACE_CPU ? "" : " ", where);
    if (len >= dstsz) return dstsz - 1;
    if (!zxdebug_is_stopped(d))
        return len + snprintf(dst + len, (size_t)(dstsz - len), "  -");
    if (low == high) {
        uint8_t byte = 0;
        zxdebug_read(d, space, low, &byte, 1);
        return len + snprintf(dst + len, (size_t)(dstsz - len), "  $%02X (%u)", byte, byte);
    }
    {
        char top[40];
        addr_text(d, space, high, top, sizeof top);
        len += snprintf(dst + len, (size_t)(dstsz - len), "-%s ", top);
    }
    for (i = 0; i < 8 && low + (uint32_t)i <= high && len < dstsz - 4; i++) {
        uint8_t byte = 0;
        zxdebug_read(d, space, low + (uint32_t)i, &byte, 1);
        len += snprintf(dst + len, (size_t)(dstsz - len), " %02X", byte);
    }
    if (high - low >= 8 && len < dstsz - 4)
        len += snprintf(dst + len, (size_t)(dstsz - len), " ...");
    return len < dstsz ? len : dstsz - 1;
}

/* ---- search ------------------------------------------------------------------- */

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int zxsearch_parse(int kind, const char *text, uint8_t *pat, int *count,
                    uint8_t *mask, int *flags)
{
    int cnt = 0;

    if (!text || !pat || !count || !mask || !flags) return 0;
    *mask = 0xFF;
    *flags = 0;
    if (kind == ZXSEARCH_TEXT) {
        const char *cursor;
        for (cursor = text; *cursor && cnt < ZXSEARCH_MAX; cursor++)
            pat[cnt++] = (uint8_t)*cursor;
        *flags = ZXDEBUG_SEARCH_NOCASE;
    } else {
        const char *cursor = text;
        while (*cursor) {
            int high, low;
            if (isspace((unsigned char)*cursor) || *cursor == ',') { cursor++; continue; }
            if (*cursor == '$') { cursor++; continue; }
            if (cursor[0] == '0' && (cursor[1] == 'x' || cursor[1] == 'X')) { cursor += 2; continue; }
            high = hexval(*cursor);
            if (high < 0) return 0;
            low = hexval(cursor[1]);
            if (low < 0) { low = high; high = 0; cursor += 1; }   /* a lone digit is a byte */
            else cursor += 2;
            if (cnt >= ZXSEARCH_MAX) break;
            pat[cnt++] = (uint8_t)(high << 4 | low);
        }
    }
    *count = cnt;
    return cnt > 0;
}

/* ---- breakpoint description ----------------------------------------------------- */

int zxbp_describe(zxdebug *d, const zxdebug_breakpoint *b, char *dst,
                   int dstsz)
{
    char kinds[32] = "", label[48] = "";
    int len;

    if (!dst || dstsz <= 0) return 0;
    dst[0] = '\0';
    if (!b) return 0;
    if (b->type == ZXDEBUG_BP_BASIC) {
        len = snprintf(dst, (size_t)dstsz, "BASIC line %u", b->start);
        if (len < dstsz && b->condition[0])
            len += snprintf(dst + len, (size_t)(dstsz - len), "  if %s", b->condition);
        return len < dstsz ? len : dstsz - 1;
    }
    if (b->type == ZXDEBUG_BP_PORT_IN || b->type == ZXDEBUG_BP_PORT_OUT) {
        const char *kind = b->type == ZXDEBUG_BP_PORT_IN ? "Port in" : "Port out";
        const char *name = zxdebug_port_name(b->start);
        if (b->start == b->end)
            len = snprintf(dst, (size_t)dstsz, "%s  $%04X", kind, b->start);
        else
            len = snprintf(dst, (size_t)dstsz, "%s  $%04X-$%04X", kind, b->start, b->end);
        if (len < dstsz && name && b->start == b->end)
            len += snprintf(dst + len, (size_t)(dstsz - len), " (%s)", name);
        if (len < dstsz && b->condition[0])
            len += snprintf(dst + len, (size_t)(dstsz - len), "  if %s", b->condition);
        return len < dstsz ? len : dstsz - 1;
    }
    if ((b->type & ZXDEBUG_BP_ACCESS) == ZXDEBUG_BP_ACCESS)
        snprintf(kinds, sizeof kinds, "Access");
    else if (b->type & ZXDEBUG_BP_READ)
        snprintf(kinds, sizeof kinds, "Read");
    else if (b->type & ZXDEBUG_BP_WRITE)
        snprintf(kinds, sizeof kinds, "Write");
    else
        snprintf(kinds, sizeof kinds, "Exec");
    zxdebug_address_label(d, b->start, label, sizeof label);
    if (b->start == b->end)
        len = snprintf(dst, (size_t)dstsz, "%s  $%04X", kinds, b->start);
    else
        len = snprintf(dst, (size_t)dstsz, "%s  $%04X-$%04X", kinds, b->start, b->end);
    if (len >= dstsz) return dstsz - 1;
    if (len < dstsz && label[0])
        len += snprintf(dst + len, (size_t)(dstsz - len), " (%s)", label);
    if (len < dstsz && b->condition[0])
        len += snprintf(dst + len, (size_t)(dstsz - len), "  if %s", b->condition);
    return len < dstsz ? len : dstsz - 1;
}

/* ---- memory map labels ---------------------------------------------------------- */

int zxmem_region_name(const zxdebug_region *map, int count, uint16_t addr,
                       char *dst, int dstsz)
{
    int i;

    if (!dst || dstsz <= 0) return 0;
    dst[0] = '\0';
    for (i = 0; map && i < count; i++)
        if (addr >= map[i].low && addr <= map[i].high)
            return snprintf(dst, (size_t)dstsz, "%s", map[i].name);
    return 0;
}
