/*
 * vidtab.c -- the Video tab's controller (core/include/zxvidtab.h), over the
 * engine's public video API: the picture is zxdebug_video_view() rebuilt when
 * something it shows changed, the tables are the screen bank shown, the
 * ULA's port and the 128K's paging, the screen write log and the I/O log.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <ctype.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "zxvidtab.h"

#define SCREEN_SIZE 6912
#define ATTR_OFF 0x1800
#define MAXPIX 17000000L        /* the largest picture we will build */
#define MAX_REGS 12
#define MAX_TIMING 12
#define LOG_N 8192              /* the engine's whole screen write ring */
#define IO_N 4096
#define CELLS 768
#define MAX_ROWS 24

static const int k_zooms[] = { 0, 1, 2, 3, 4, 6, 8, 12, 16 };

struct zxvid_tab {
    zxdebug *dbg;
    int view, zoom, vieww, viewh;
    unsigned ovl;
    int env_section;

    /* the machine as last read */
    int have, stopped;
    uint32_t cpu_hz;
    zxdebug_video vid;
    zxdebug_io iost;
    uint8_t scr[SCREEN_SIZE];       /* the screen bank shown */
    uint64_t sig, table_sig;
    int dirty;

    /* the picture */
    uint32_t *pic;
    size_t pic_cap;
    int picw, pich, effzoom;
    char why[200];

    /* tables */
    zxvid_reg regs[MAX_REGS];
    char prev_val[MAX_REGS][24];
    int nregs, regs_primed;
    zxvid_swatch swat[16];
    zxvid_row rows[MAX_ROWS];
    int nrows;
    zxvid_write_filter wfilt;
    zxdebug_screen_write *wlist;
    int nwrites;
    zxdebug_screen_write *wlog;    /* scratch: the log for the Rows table */
    zxdebug_io_event *ioev;        /* scratch: the I/O log */
    char status[400];
    char timing_buf[MAX_TIMING][112];
    const char *timing_ptr[MAX_TIMING];
    int ntiming;

    /* cells */
    int hovr, hovc, pinr, pinc;     /* -1: none */
    zxvid_pixel hover, pin;
};

/* ---- tables of names ----------------------------------------------------------------- */

static const zxvid_overlay_info k_overlays[] = {
    { ZXVID_OV_VISIBLE, "screen", "Screen outline" },
    { ZXVID_OV_GRID,    "grid",   "Cell grid" },
    { ZXVID_OV_BEAM,    "beam",   "Beam line" },
    { ZXVID_OV_HEAT,    "heat",   "Written this frame" },
    { ZXVID_OV_DIRTY,   "dirty",  "Changed since last frame" },
};
#define N_OVERLAYS ((int)(sizeof k_overlays / sizeof *k_overlays))

const zxvid_overlay_info *zxvid_overlays(int *count)
{
    if (count)
        *count = N_OVERLAYS;
    return k_overlays;
}

static const char *const k_view_names[] = { "Display", "Bitmap", "Beam", "Attributes", "Charset" };
static const char *const k_view_keys[] = { "display", "bitmap", "beam", "attributes", "charset" };
static const int k_view_kind[] = { ZXDEBUG_VIEW_FRAME, ZXDEBUG_VIEW_BITMAP, ZXDEBUG_VIEW_BEAM,
                                   ZXDEBUG_VIEW_ATTRS, ZXDEBUG_VIEW_CHARSET };
static const char *const k_sec_names[] = { "Cell", "Registers", "Colours", "Rows", "Writes", "Timing" };
static const char *const k_sec_keys[] = { "cell", "registers", "colours", "rows", "writes", "timing" };

const char *zxvid_view_name(int view) { return view >= 0 && view < ZXVID_V_COUNT ? k_view_names[view] : ""; }
const char *zxvid_view_key(int view) { return view >= 0 && view < ZXVID_V_COUNT ? k_view_keys[view] : ""; }
const char *zxvid_section_name(int sec) { return sec >= 0 && sec < ZXVID_S_COUNT ? k_sec_names[sec] : ""; }
const char *zxvid_section_key(int sec) { return sec >= 0 && sec < ZXVID_S_COUNT ? k_sec_keys[sec] : ""; }

int zxvid_section_from_name(const char *name)
{
    if (!name || !*name)
        return -1;
    if (!strncasecmp(name, "colors", strlen(name)) && strlen(name) >= 4)
        return ZXVID_S_COLOURS;
    for (int sec = 0; sec < ZXVID_S_COUNT; sec++)
        if (!strncasecmp(name, k_sec_keys[sec], strlen(name)))
            return sec;
    return -1;
}

const int *zxvid_zooms(int *count)
{
    if (count)
        *count = (int)(sizeof k_zooms / sizeof *k_zooms);
    return k_zooms;
}

/* ---- small helpers ---------------------------------------------------------------------- */

static uint64_t fnv(uint64_t hash, const void *data, size_t len)
{
    const uint8_t *src = data;

    while (len--)
    {
        hash ^= *src++;
        hash *= 1099511628211ull;
    }
    return hash;
}

static void why_set(zxvid_tab *tab, const char *text)
{
    snprintf(tab->why, sizeof tab->why, "%s", text);
}

static char printable(int code)
{
    return code >= 0x20 && code < 0x7F ? (char)code : '.';
}

/* ---- life --------------------------------------------------------------------------------- */

zxvid_tab *zxvid_tab_new(zxdebug *dbg)
{
    zxvid_tab *tab = calloc(1, sizeof *tab);
    const char *envv;

    if (!tab)
        return NULL;
    tab->dbg = dbg;
    tab->view = ZXVID_V_DISPLAY;
    tab->ovl = ZXVID_OV_VISIBLE | ZXVID_OV_BEAM;
    tab->zoom = 0;
    tab->vieww = 320 * 2;
    tab->viewh = 240 * 2;
    tab->hovr = tab->hovc = tab->pinr = tab->pinc = -1;
    tab->dirty = 1;

    if ((envv = getenv("ZXS_DEBUGGER_VIDEO_VIEW")) && *envv)
    {
        for (int idx = 0; idx < ZXVID_V_COUNT; idx++)
            if (!strncasecmp(envv, k_view_keys[idx], strlen(envv)))
            {
                tab->view = idx;
                break;
            }
    }
    if ((envv = getenv("ZXS_DEBUGGER_VIDEO_OVERLAYS")))
    {
        unsigned ovl = 0;
        const char *cur = envv;

        while (*cur)
        {
            char word[32];
            size_t len = 0;

            while (*cur == ',' || *cur == ' ')
                cur++;
            while (*cur && *cur != ',' && *cur != ' ' && len < sizeof word - 1)
                word[len++] = *cur++;
            word[len] = '\0';
            if (!len)
                continue;
            if (!strcasecmp(word, "all"))
                ovl |= ZXVID_OV_ALL;
            else if (!strcasecmp(word, "none"))
                ovl = 0;
            else
                for (int idx = 0; idx < N_OVERLAYS; idx++)
                    if (!strcasecmp(word, k_overlays[idx].name))
                        ovl |= k_overlays[idx].bit;
        }
        tab->ovl = ovl;
    }
    if ((envv = getenv("ZXS_DEBUGGER_VIDEO_ZOOM")) && *envv)
    {
        if (!strcasecmp(envv, "fit"))
            tab->zoom = 0;
        else
        {
            const int want = atoi(envv);

            for (size_t idx = 1; idx < sizeof k_zooms / sizeof *k_zooms; idx++)
                if (k_zooms[idx] == want)
                    tab->zoom = want;
        }
    }
    tab->env_section = ZXVID_S_CELL;
    if ((envv = getenv("ZXS_DEBUGGER_VIDEO_SECTION")) && *envv)
    {
        const int sec = zxvid_section_from_name(envv);

        if (sec >= 0)
            tab->env_section = sec;
    }
    return tab;
}

void zxvid_tab_free(zxvid_tab *tab)
{
    if (!tab)
        return;
    free(tab->pic);
    free(tab->wlist);
    free(tab->wlog);
    free(tab->ioev);
    free(tab);
}

void zxvid_tab_set_view(zxvid_tab *tab, int view)
{
    if (tab && view >= 0 && view < ZXVID_V_COUNT && view != tab->view)
    {
        tab->view = view;
        tab->dirty = 1;
        /* a hovered or pinned cell means something else in another view */
        tab->hovr = tab->hovc = -1;
        memset(&tab->hover, 0, sizeof tab->hover);
        if (view == ZXVID_V_CHARSET || tab->pin.glyph >= 0)
        {
            tab->pinr = tab->pinc = -1;
            memset(&tab->pin, 0, sizeof tab->pin);
        }
    }
}
int zxvid_tab_view(const zxvid_tab *tab) { return tab ? tab->view : 0; }
void zxvid_tab_set_overlays(zxvid_tab *tab, unsigned ovl)
{
    if (tab && (ovl & ZXVID_OV_ALL) != tab->ovl)
    {
        tab->ovl = ovl & ZXVID_OV_ALL;
        tab->dirty = 1;
    }
}
unsigned zxvid_tab_overlays(const zxvid_tab *tab) { return tab ? tab->ovl : 0; }
void zxvid_tab_set_zoom(zxvid_tab *tab, int zoom)
{
    if (tab && zoom >= 0 && zoom <= 16 && zoom != tab->zoom)
    {
        tab->zoom = zoom;
        tab->dirty = 1;
    }
}
int zxvid_tab_zoom(const zxvid_tab *tab) { return tab ? tab->zoom : 0; }
void zxvid_tab_set_viewport(zxvid_tab *tab, int wide, int high)
{
    if (!tab)
        return;
    if (wide < 1)
        wide = 1;
    if (high < 1)
        high = 1;
    if (wide != tab->vieww || high != tab->viewh)
    {
        tab->vieww = wide;
        tab->viewh = high;
        if (tab->zoom == 0)
            tab->dirty = 1;
    }
}
int zxvid_tab_env_section(const zxvid_tab *tab) { return tab ? tab->env_section : 0; }

void zxvid_tab_set_write_filter(zxvid_tab *tab, const zxvid_write_filter *filter)
{
    if (tab && filter)
        tab->wfilt = *filter;
}
void zxvid_tab_write_filter(const zxvid_tab *tab, zxvid_write_filter *out)
{
    if (out)
        memset(out, 0, sizeof *out);
    if (tab && out)
        *out = tab->wfilt;
}

void zxvid_tab_clear_writes(zxvid_tab *tab)
{
    if (tab && tab->dbg)
        zxdebug_screen_writes_clear(tab->dbg);
}

/* ---- the cell inspector ------------------------------------------------------------------ */

/* the frame line a character row's first dot row is drawn on */
static int row_scanline(const zxvid_tab *tab, int row)
{
    return tab->vid.first_screen_line + row * 8;
}

static void locate_glyph(zxvid_tab *tab, int index, zxvid_pixel *outp)
{
    const int code = index < 96 ? 32 + index : 144 + (index - 96);

    (void)tab;
    memset(outp, 0, sizeof *outp);
    outp->cell.last_pc = -1;
    outp->valid = 1;
    outp->glyph = code;
    outp->row = index >> 4;
    outp->col = index & 15;
    if (code >= 144)
        snprintf(outp->text, sizeof outp->text, "UDG %c  CHR$ %d  (from the UDG system variable)\n",
                 'A' + (code - 144), code);
    else
        snprintf(outp->text, sizeof outp->text, "CHR$ %d  '%c'  (from the CHARS system variable)\n", code,
                 printable(code));
}

static void locate(zxvid_tab *tab, int row, int col, zxvid_pixel *outp)
{
    zxdebug_cell cell;
    int len;

    memset(outp, 0, sizeof *outp);
    outp->glyph = -1;
    outp->cell.last_pc = -1;
    if (!zxdebug_cell_get(tab->dbg, row, col, &cell))
        return;
    outp->valid = 1;
    outp->row = row;
    outp->col = col;
    outp->cell = cell;
    outp->scanline = row_scanline(tab, row);

    len = snprintf(outp->text, sizeof outp->text, "row %d, column %d  attribute $%04X = $%02X, bitmap $%04X\n",
                   row, col, cell.addr, cell.code, cell.bitmap_addr);
    len += snprintf(outp->text + len, sizeof outp->text - (size_t)len,
                    "INK %d (%s)  PAPER %d (%s)%s%s\n", cell.color & 7, zxdebug_color_name(cell.color),
                    cell.paper & 7, zxdebug_color_name(cell.paper), (cell.code & 0x40) ? "  BRIGHT" : "",
                    cell.flash ? "  FLASH" : "");
    len += snprintf(outp->text + len, sizeof outp->text - (size_t)len, "bytes");
    for (int k = 0; k < 8; k++)
        len += snprintf(outp->text + len, sizeof outp->text - (size_t)len, " %02X", cell.glyph[k]);
    if (cell.text >= 0)
        len += snprintf(outp->text + len, sizeof outp->text - (size_t)len, "  reads as '%c'", printable(cell.text));
    len += snprintf(outp->text + len, sizeof outp->text - (size_t)len,
                    "\ndrawn #%06X on #%06X; its first dot row is on line %d\n", cell.fg & 0xFFFFFF,
                    cell.bg & 0xFFFFFF, outp->scanline);
    if (cell.writes && cell.last_pc >= 0)
        snprintf(outp->text + len, sizeof outp->text - (size_t)len,
                 "written %u time%s since the debugger attached; last by PC $%04X on frame %u line %d (was $%02X)",
                 cell.writes, cell.writes == 1 ? "" : "s", cell.last_pc, cell.last_frame, cell.last_line,
                 cell.last_old & 0xFF);
    else
        snprintf(outp->text + len, sizeof outp->text - (size_t)len, "not written since the debugger attached");
}

/* the picture-space rectangle of a cell in the current view, or 0 */
static int cell_mark(const zxvid_tab *tab, int row, int col, int rect[4])
{
    const int zoom = tab->effzoom ? tab->effzoom : 1;
    int cellw = 8, cellh = 8, orgx = 0, orgy = 0;

    if (row < 0 || col < 0)
        return 0;
    switch (tab->view)
    {
    case ZXVID_V_CHARSET:
        cellw = cellh = 9;
        orgx = orgy = -1;
        break;
    case ZXVID_V_DISPLAY:
    case ZXVID_V_BEAM:
        orgx = -32;
        orgy = -24;
        break;
    default:
        break;
    }
    rect[0] = (col * cellw - orgx) * zoom;
    rect[1] = (row * cellh - orgy) * zoom;
    rect[2] = (tab->view == ZXVID_V_CHARSET ? 8 : cellw) * zoom;
    rect[3] = (tab->view == ZXVID_V_CHARSET ? 8 : cellh) * zoom;
    return 1;
}

static int hit_cell(const zxvid_tab *tab, int posx, int posy, int *row, int *col)
{
    const int zoom = tab->effzoom ? tab->effzoom : 1;

    if (posx < 0 || posy < 0 || !tab->picw || !tab->dbg)
        return 0;
    if (posx >= tab->picw || posy >= tab->pich)
        return 0;
    return zxdebug_video_hit(tab->dbg, k_view_kind[tab->view], posx, posy, zoom, row, col) >= 0;
}

static void locate_any(zxvid_tab *tab, int row, int col, zxvid_pixel *outp)
{
    if (tab->view == ZXVID_V_CHARSET)
        locate_glyph(tab, row * 16 + col, outp);
    else
        locate(tab, row, col, outp);
}

int zxvid_tab_hover(zxvid_tab *tab, int posx, int posy)
{
    char before[sizeof tab->hover.text];
    int row, col;

    if (!tab)
        return 0;
    snprintf(before, sizeof before, "%s", tab->hover.valid ? tab->hover.text : "");
    if (hit_cell(tab, posx, posy, &row, &col))
    {
        tab->hovr = row;
        tab->hovc = col;
        locate_any(tab, row, col, &tab->hover);
    }
    else
    {
        tab->hovr = tab->hovc = -1;
        memset(&tab->hover, 0, sizeof tab->hover);
    }
    return strcmp(before, tab->hover.valid ? tab->hover.text : "") != 0;
}

void zxvid_tab_pin_cell(zxvid_tab *tab, int row, int col)
{
    if (!tab || !tab->dbg)
        return;
    if (row < 0 || col < 0)
        return;
    if (tab->view != ZXVID_V_CHARSET && (row >= 24 || col >= 32))
        return;
    tab->pinr = row;
    tab->pinc = col;
    locate_any(tab, row, col, &tab->pin);
    if (!tab->pin.valid)
        zxvid_tab_unpin(tab);
}

void zxvid_tab_pin(zxvid_tab *tab, int posx, int posy)
{
    int row, col;

    if (!tab)
        return;
    if (!hit_cell(tab, posx, posy, &row, &col))
    {
        zxvid_tab_unpin(tab);
        return;
    }
    if (tab->pinr == row && tab->pinc == col)
    {
        zxvid_tab_unpin(tab);
        return;
    }
    zxvid_tab_pin_cell(tab, row, col);
}

void zxvid_tab_unpin(zxvid_tab *tab)
{
    if (!tab)
        return;
    tab->pinr = tab->pinc = -1;
    memset(&tab->pin, 0, sizeof tab->pin);
}

const zxvid_pixel *zxvid_tab_pixel(const zxvid_tab *tab)
{
    if (!tab)
        return NULL;
    if (tab->pin.valid)
        return &tab->pin;
    if (tab->hover.valid)
        return &tab->hover;
    return NULL;
}

int zxvid_tab_marks(const zxvid_tab *tab, int hover[4], int pin[4])
{
    int ret = 0;

    if (!tab)
        return 0;
    if (tab->hover.valid && cell_mark(tab, tab->hovr, tab->hovc, hover))
        ret |= 1;
    if (tab->pin.valid && cell_mark(tab, tab->pinr, tab->pinc, pin))
        ret |= 2;
    return ret;
}

int zxvid_tab_can_break(const zxvid_tab *tab)
{
    const zxvid_pixel *pixp = zxvid_tab_pixel(tab);

    return tab && tab->dbg && pixp && pixp->valid && pixp->glyph < 0;
}

int zxvid_tab_break_on_cell(zxvid_tab *tab)
{
    const zxvid_pixel *pixp = zxvid_tab_pixel(tab);
    zxdebug_breakpoint list[128];
    char cond[128];
    int count, first, last, attr;

    if (!zxvid_tab_can_break(tab))
        return -1;
    /* one breakpoint: the cell's eight display-file bytes ($100 apart) and
     * its attribute, a range with a condition */
    first = pixp->cell.bitmap_addr;
    last = first + 0x700;
    attr = pixp->cell.addr;
    snprintf(cond, sizeof cond, "addr == $%04X || (addr <= $%04X && ((addr - $%04X) & $FF) == 0)", attr,
             last, first);
    count = zxdebug_breakpoint_list(tab->dbg, list, 128);
    for (int idx = 0; idx < count; idx++)
        if (list[idx].type == ZXDEBUG_BP_WRITE && list[idx].start == first && list[idx].end == attr &&
            !strcmp(list[idx].condition, cond))
        {
            if (!list[idx].enabled)
                zxdebug_breakpoint_enable(tab->dbg, list[idx].id, 1);
            return list[idx].id;
        }
    {
        const int bpid = zxdebug_breakpoint_add(tab->dbg, ZXDEBUG_BP_WRITE, (uint16_t)first,
                                                (uint16_t)attr, cond);
        return bpid > 0 ? bpid : -1;
    }
}

/* ---- reading the machine ------------------------------------------------------------------ */

static int alloc_scratch(zxvid_tab *tab)
{
    if (!tab->wlist)
        tab->wlist = calloc(ZXVID_WRITES_MAX, sizeof *tab->wlist);
    if (!tab->wlog)
        tab->wlog = calloc(LOG_N, sizeof *tab->wlog);
    if (!tab->ioev)
        tab->ioev = calloc(IO_N, sizeof *tab->ioev);
    return tab->wlist && tab->wlog && tab->ioev;
}

static void reg_set(zxvid_tab *tab, int *num, const char *name, int addr, uint8_t raw, const char *value,
                    const char *meaning)
{
    zxvid_reg *regp;

    if (*num >= MAX_REGS)
        return;
    regp = &tab->regs[*num];
    memset(regp, 0, sizeof *regp);
    regp->name = name;
    regp->addr = addr;
    regp->raw = raw;
    snprintf(regp->value, sizeof regp->value, "%s", value);
    snprintf(regp->meaning, sizeof regp->meaning, "%s", meaning);
    snprintf(regp->last, sizeof regp->last, "%s", "never");
    (*num)++;
}

static const char *rom_meaning(int machine, int rom)
{
    if (machine == ZX_MACHINE_PLUS2A || machine == ZX_MACHINE_PLUS3)
    {
        static const char *const n[4] = { "+3 editor", "+3 syntax", "+3DOS", "48 BASIC" };
        return n[rom & 3];
    }
    if (machine == ZX_MACHINE_128K || machine == ZX_MACHINE_PLUS2)
        return rom ? "48 BASIC" : "128 editor";
    return "48 BASIC";
}

static void build_regs(zxvid_tab *tab)
{
    const zxdebug_video *vid = &tab->vid;
    const zxdebug_io *iost = &tab->iost;
    int ages[MAX_REGS], num = 0, got;
    char value[24], meaning[128];
    const int is128 = iost->machine >= ZX_MACHINE_128K;
    const int plus3 = iost->machine >= ZX_MACHINE_PLUS2A;

    for (int idx = 0; idx < MAX_REGS; idx++)
        ages[idx] = tab->regs[idx].age;

    snprintf(value, sizeof value, "$%02X", iost->port_fe);
    snprintf(meaning, sizeof meaning, "the ULA's port: bits 0-2 border %d, bit 3 MIC %d, bit 4 EAR %d",
             iost->port_fe & 7, (iost->port_fe >> 3) & 1, (iost->port_fe >> 4) & 1);
    reg_set(tab, &num, "$FE", 0xFE, iost->port_fe, value, meaning);
    snprintf(value, sizeof value, "%d", vid->border);
    snprintf(meaning, sizeof meaning, "the border is %s", zxdebug_color_name(vid->border));
    reg_set(tab, &num, "BORDER", -1, (uint8_t)vid->border, value, meaning);
    snprintf(value, sizeof value, "%d / %d", vid->mic, vid->ear);
    snprintf(meaning, sizeof meaning, "MIC (the tape out) and EAR (the speaker) as last written");
    reg_set(tab, &num, "MIC/EAR", -1, (uint8_t)(vid->mic | (vid->ear << 1)), value, meaning);
    if (is128)
    {
        snprintf(value, sizeof value, "$%02X", iost->port_7ffd);
        snprintf(meaning, sizeof meaning, "128K paging: bits 0-2 bank %d at $C000, bit 3 screen %d, bit 4 ROM %d, bit 5 lock %d",
                 iost->port_7ffd & 7, (iost->port_7ffd >> 3) & 1, (iost->port_7ffd >> 4) & 1,
                 (iost->port_7ffd >> 5) & 1);
        reg_set(tab, &num, "$7FFD", 0x7FFD, iost->port_7ffd, value, meaning);
        snprintf(value, sizeof value, "bank %d", vid->screen_bank);
        snprintf(meaning, sizeof meaning, "the ULA shows bank %d's screen%s", vid->screen_bank,
                 vid->screen_bank == 7 ? " (the shadow screen)" : "");
        reg_set(tab, &num, "SCREEN", -1, (uint8_t)vid->screen_bank, value, meaning);
        snprintf(value, sizeof value, "bank %d", iost->ram_bank);
        snprintf(meaning, sizeof meaning, "RAM bank %d is at $C000", iost->ram_bank);
        reg_set(tab, &num, "BANK", -1, (uint8_t)iost->ram_bank, value, meaning);
        snprintf(value, sizeof value, "ROM %d", iost->rom);
        snprintf(meaning, sizeof meaning, "%s is at $0000", rom_meaning(iost->machine, iost->rom));
        reg_set(tab, &num, "ROM", -1, (uint8_t)iost->rom, value, meaning);
        snprintf(value, sizeof value, "%s", iost->paging_locked ? "locked" : "open");
        snprintf(meaning, sizeof meaning, "%s", iost->paging_locked ? "$7FFD ignores writes until a reset"
                                                                  : "$7FFD takes writes");
        reg_set(tab, &num, "LOCK", -1, (uint8_t)iost->paging_locked, value, meaning);
        if (plus3)
        {
            snprintf(value, sizeof value, "$%02X", iost->port_1ffd);
            snprintf(meaning, sizeof meaning, "+3 paging: bit 0 all-RAM %d, bit 2 ROM high %d, bit 3 motor %d",
                     iost->port_1ffd & 1, (iost->port_1ffd >> 2) & 1, (iost->port_1ffd >> 3) & 1);
            reg_set(tab, &num, "$1FFD", 0x1FFD, iost->port_1ffd, value, meaning);
        }
    }
    snprintf(value, sizeof value, "%s", vid->flash_phase ? "swapped" : "plain");
    snprintf(meaning, sizeof meaning, "FLASH cells swap INK and PAPER every 16 frames (frame %u)", vid->frame);
    reg_set(tab, &num, "FLASH", -1, (uint8_t)vid->flash_phase, value, meaning);

    for (int idx = 0; idx < num; idx++)
    {
        if (!tab->regs_primed)
            tab->regs[idx].age = ZXVID_REG_FADE;
        else if (strcmp(tab->prev_val[idx], tab->regs[idx].value) != 0)
            tab->regs[idx].age = 0;
        else
            tab->regs[idx].age = ages[idx] < ZXVID_REG_FADE ? ages[idx] + 1 : ZXVID_REG_FADE;
        snprintf(tab->prev_val[idx], sizeof tab->prev_val[idx], "%s", tab->regs[idx].value);
    }
    tab->nregs = num;
    tab->regs_primed = 1;

    /* the newest write to each register from the I/O log */
    got = tab->ioev ? zxdebug_io_events(tab->dbg, tab->ioev, IO_N) : 0;
    for (int idx = 0; idx < num; idx++)
    {
        const char *nm = tab->regs[idx].name;
        int kind = -1;     /* 0 the ULA, 1 $7FFD, 2 $1FFD */
        if (!strcmp(nm, "$FE") || !strcmp(nm, "BORDER") || !strcmp(nm, "MIC/EAR"))
            kind = 0;
        else if (!strcmp(nm, "$7FFD") || !strcmp(nm, "SCREEN") || !strcmp(nm, "BANK") ||
                 !strcmp(nm, "ROM") || !strcmp(nm, "LOCK"))
            kind = 1;
        else if (!strcmp(nm, "$1FFD"))
            kind = 2;
        for (int pos = got - 1; kind >= 0 && pos >= 0; pos--)
        {
            const uint16_t p = tab->ioev[pos].port;
            const int k = !(p & 1) ? 0 : (p & 0xF002) == 0x1000 ? 2 : (p & 0x8002) == 0 ? 1 : -1;
            if (tab->ioev[pos].is_write && k == kind)
            {
                snprintf(tab->regs[idx].last, sizeof tab->regs[idx].last, "frame %u pc $%04X",
                         tab->ioev[pos].frame, tab->ioev[pos].pc);
                break;
            }
        }
    }
}

static void build_colours(zxvid_tab *tab)
{
    long uses[16];
    const zxvid_pixel *pixp = zxvid_tab_pixel(tab);

    memset(uses, 0, sizeof uses);
    for (int c = 0; c < CELLS; c++)
    {
        const uint8_t a = tab->scr[ATTR_OFF + c];
        const int bright = (a & 0x40) ? 8 : 0;
        uses[(a & 7) + bright]++;
        if (((a >> 3) & 7) != (a & 7))
            uses[((a >> 3) & 7) + bright]++;
    }
    uses[tab->vid.border & 7]++;
    for (int nib = 0; nib < 16; nib++)
    {
        zxvid_swatch *swat = &tab->swat[nib];

        memset(swat, 0, sizeof *swat);
        swat->nibble = nib;
        swat->name = zxdebug_color_name(nib);
        swat->fg = zxdebug_color_rgb(nib) | 0xFF000000u;
        swat->bg = swat->fg;
        swat->cells = uses[nib];
        swat->inspected = pixp && pixp->valid && pixp->glyph < 0 &&
                          (pixp->cell.color == nib || pixp->cell.paper == nib);
    }
}

/* the cell (row * 32 + col) a screen address writes */
static int cell_of_addr(uint16_t addr)
{
    const int off = addr - 0x4000;
    if (off >= ATTR_OFF)
        return off - ATTR_OFF;
    return ((((off >> 11) & 3) << 3) | ((off >> 5) & 7)) * 32 + (off & 31);
}

/* a cell's characters as text: the ROM font, '.' for anything else */
static char cell_char(const zxvid_tab *tab, int row, int col)
{
    (void)tab;
    zxdebug_cell cell;
    if (zxdebug_cell_get(tab->dbg, row, col, &cell) && cell.text >= 0)
        return printable(cell.text);
    {
        int blank = 1;
        for (int k = 0; k < 8; k++)
            blank &= cell.glyph[k] == 0;
        return blank ? ' ' : '.';
    }
}

static void build_rows(zxvid_tab *tab, int nlog)
{
    const zxdebug_video *vid = &tab->vid;
    const int beam_row = vid->line >= vid->first_screen_line && vid->line < vid->first_screen_line + 192
                         ? (vid->line - vid->first_screen_line) / 8 : -1;

    tab->nrows = MAX_ROWS;
    for (int row = 0; row < MAX_ROWS; row++)
    {
        zxvid_row *rowp = &tab->rows[row];

        memset(rowp, 0, sizeof *rowp);
        rowp->row = row;
        rowp->scanline = row_scanline(tab, row);
        rowp->visible = 1;
        rowp->addr = (uint16_t)(0x5800 + row * 32);
        for (int col = 0; col < 32; col++)
            rowp->text[col] = cell_char(tab, row, col);
        rowp->last_pc = -1;
        rowp->beam = row == beam_row;
    }
    for (int pos = nlog - 1; pos >= 0; pos--)
    {
        const zxdebug_screen_write *wrp = &tab->wlog[pos];
        const int idx = cell_of_addr(wrp->addr);
        const int row = idx / 32;
        zxvid_row *rowp;

        if (row < 0 || row >= MAX_ROWS)
            continue;
        rowp = &tab->rows[row];
        if (rowp->last_pc < 0)
        {
            rowp->last_pc = wrp->pc;
            rowp->last_col = idx % 32;
            rowp->last_frame = wrp->frame;
        }
        if (wrp->frame == vid->frame)
            rowp->writes++;
    }
}

static void build_writes(zxvid_tab *tab, int nlog)
{
    const zxvid_pixel *pixp = zxvid_tab_pixel(tab);
    const int cols = 32;
    int count = 0;

    for (int pos = 0; pos < nlog; pos++)
    {
        const zxdebug_screen_write *wrp = &tab->wlog[pos];
        const int idx = cell_of_addr(wrp->addr);

        if (tab->wfilt.this_frame && wrp->frame != tab->vid.frame)
            continue;
        if (tab->wfilt.changes_only && wrp->value == wrp->old)
            continue;
        if (tab->wfilt.colour_only && wrp->addr < 0x5800)
            continue;
        if (pixp && pixp->valid && pixp->glyph < 0)
        {
            if (tab->wfilt.inspected_cell && idx != pixp->row * cols + pixp->col)
                continue;
            if (tab->wfilt.inspected_row && idx / cols != pixp->row)
                continue;
        }
        tab->wlist[count % ZXVID_WRITES_MAX] = *wrp;
        count++;
    }
    /* keep the newest ZXVID_WRITES_MAX, oldest first */
    if (count > ZXVID_WRITES_MAX)
    {
        zxdebug_screen_write *tmp = malloc((size_t)ZXVID_WRITES_MAX * sizeof *tmp);
        if (tmp)
        {
            for (int idx = 0; idx < ZXVID_WRITES_MAX; idx++)
                tmp[idx] = tab->wlist[(count - ZXVID_WRITES_MAX + idx) % ZXVID_WRITES_MAX];
            memcpy(tab->wlist, tmp, (size_t)ZXVID_WRITES_MAX * sizeof *tmp);
            free(tmp);
        }
        count = ZXVID_WRITES_MAX;
    }
    tab->nwrites = count;
}

int zxvid_write_text(const zxdebug_screen_write *write, char *dst, int dstsz)
{
    int len;
    int cell;

    if (!dst || dstsz <= 0)
        return 0;
    dst[0] = '\0';
    if (!write)
        return 0;
    cell = cell_of_addr(write->addr);
    if (write->addr >= 0x5800)
        len = snprintf(dst, (size_t)dstsz, "frame %u line %d pc $%04X  $%04X attr row %d col %d = $%02X (was $%02X)",
                       write->frame, write->line, write->pc, write->addr, cell / 32, cell % 32, write->value,
                       write->old);
    else
        len = snprintf(dst, (size_t)dstsz, "frame %u line %d pc $%04X  $%04X bitmap row %d col %d = $%02X (was $%02X)",
                       write->frame, write->line, write->pc, write->addr, cell / 32, cell % 32, write->value,
                       write->old);
    return len < dstsz ? len : dstsz - 1;
}

static void timing_line(zxvid_tab *tab, const char *label, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void timing_line(zxvid_tab *tab, const char *label, const char *fmt, ...)
{
    char value[96];
    va_list args;

    if (tab->ntiming >= MAX_TIMING)
        return;
    va_start(args, fmt);
    vsnprintf(value, sizeof value, fmt, args);
    va_end(args);
    snprintf(tab->timing_buf[tab->ntiming], sizeof tab->timing_buf[0], "%s\t%s", label, value);
    tab->timing_ptr[tab->ntiming] = tab->timing_buf[tab->ntiming];
    tab->ntiming++;
}

static void build_timing(zxvid_tab *tab)
{
    const zxdebug_video *vid = &tab->vid;

    tab->ntiming = 0;
    timing_line(tab, "Frame", "%u: %d lines, %u T-states", vid->frame, vid->lines, vid->tstates_per_frame);
    timing_line(tab, "Beam", "line %d of %d, T-state %d of %d", vid->line, vid->lines, vid->tstate_in_line,
                vid->tstates_per_line);
    timing_line(tab, "Screen", "lines %d-%d (24 rows of 8)", vid->first_screen_line, vid->first_screen_line + 191);
    timing_line(tab, "CPU", "%u T-states a second, %d a line", tab->cpu_hz, vid->tstates_per_line);
    timing_line(tab, "Interrupt", "at the frame's start, every %u T-states", vid->tstates_per_frame);
    timing_line(tab, "Writes", "%u this frame so far, %u last frame", vid->writes_frame, vid->writes_last);
    timing_line(tab, "Machine", "%s", tab->stopped ? "stopped" : "running");
}

static void build_status(zxvid_tab *tab)
{
    const zxdebug_video *vid = &tab->vid;
    const zxvid_pixel *pixp = zxvid_tab_pixel(tab);
    int len;

    len = snprintf(tab->status, sizeof tab->status, "%s | frame %u | beam line %d of %d | border %s | %s\n",
                   zxvid_view_name(tab->view), vid->frame, vid->line, vid->lines,
                   zxdebug_color_name(vid->border), tab->stopped ? "stopped" : "running");
    if (pixp && pixp->valid && pixp->glyph >= 0)
        snprintf(tab->status + len, sizeof tab->status - (size_t)len, "glyph CHR$ %d", pixp->glyph);
    else if (pixp && pixp->valid)
        snprintf(tab->status + len, sizeof tab->status - (size_t)len, "row %d column %d attribute $%02X",
                 pixp->row, pixp->col, pixp->cell.code);
    else
        snprintf(tab->status + len, sizeof tab->status - (size_t)len,
                 "screen in bank %d; %u screen writes this frame so far, %u last frame", vid->screen_bank,
                 vid->writes_frame, vid->writes_last);
}

/* Read the machine and rebuild the tables; 0 when there is none. */
static int gather(zxvid_tab *tab)
{
    int nlog;
    zxdebug_cpu cpu;

    if (!tab->dbg || !alloc_scratch(tab))
    {
        tab->have = 0;
        snprintf(tab->status, sizeof tab->status, "The machine is not running.");
        return 0;
    }
    zxdebug_video_get(tab->dbg, &tab->vid);
    if (tab->vid.lines <= 0 ||
        zxdebug_read(tab->dbg, ZX_SPACE_RAM, (uint32_t)tab->vid.screen_bank * 0x4000u, tab->scr,
                     SCREEN_SIZE) != SCREEN_SIZE)
    {
        tab->have = 0;
        tab->nregs = tab->ntiming = tab->nwrites = tab->nrows = 0;
        memset(tab->rows, 0, sizeof tab->rows);
        memset(tab->swat, 0, sizeof tab->swat);
        snprintf(tab->status, sizeof tab->status, "The machine is not running.");
        return 0;
    }
    tab->have = 1;
    tab->stopped = zxdebug_is_stopped(tab->dbg);
    zxdebug_io_get(tab->dbg, &tab->iost);
    zxdebug_cpu_get(tab->dbg, &cpu);
    tab->cpu_hz = cpu.cpu_hz;

    if (tab->hovr >= 0)
        locate_any(tab, tab->hovr, tab->hovc, &tab->hover);
    if (tab->pinr >= 0)
        locate_any(tab, tab->pinr, tab->pinc, &tab->pin);

    nlog = zxdebug_screen_writes(tab->dbg, NULL, tab->wlog, LOG_N);
    build_regs(tab);
    build_colours(tab);
    build_rows(tab, nlog);
    build_writes(tab, nlog);
    build_timing(tab);
    build_status(tab);
    return 1;
}

static uint64_t tables_signature(const zxvid_tab *tab)
{
    uint64_t hash = 14695981039346656037ull;
    const zxvid_pixel *pixp = zxvid_tab_pixel(tab);

    for (int idx = 0; idx < tab->nregs; idx++)
    {
        hash = fnv(hash, tab->regs[idx].value, strlen(tab->regs[idx].value));
        hash = fnv(hash, tab->regs[idx].meaning, strlen(tab->regs[idx].meaning));
        hash = fnv(hash, tab->regs[idx].last, strlen(tab->regs[idx].last));
        hash = fnv(hash, &tab->regs[idx].age, sizeof tab->regs[idx].age);
    }
    hash = fnv(hash, tab->swat, sizeof tab->swat);
    hash = fnv(hash, tab->rows, sizeof tab->rows);
    hash = fnv(hash, tab->wlist, (size_t)tab->nwrites * sizeof *tab->wlist);
    hash = fnv(hash, tab->status, strlen(tab->status));
    for (int idx = 0; idx < tab->ntiming; idx++)
        hash = fnv(hash, tab->timing_buf[idx], strlen(tab->timing_buf[idx]));
    if (pixp)
        hash = fnv(hash, pixp->text, strlen(pixp->text));
    return hash;
}

/* ---- the picture --------------------------------------------------------------------------- */

static uint64_t picture_signature(const zxvid_tab *tab)
{
    uint64_t hash = 14695981039346656037ull;
    const zxdebug_video *vid = &tab->vid;
    uint32_t words[8] = { vid->frame, vid->writes_frame, vid->writes_last, (uint32_t)vid->border,
                          (uint32_t)tab->stopped, 0, (uint32_t)vid->screen_bank, (uint32_t)vid->flash_phase };

    if (tab->view == ZXVID_V_BEAM || (tab->ovl & ZXVID_OV_BEAM))
        words[5] = (uint32_t)vid->line + 1;
    hash = fnv(hash, words, sizeof words);
    return fnv(hash, tab->scr, sizeof tab->scr);
}

static int pick_zoom(const zxvid_tab *tab, int basew, int baseh)
{
    int zoom = tab->zoom;

    if (zoom == 0)
    {
        zoom = 1;
        for (size_t idx = 1; idx < sizeof k_zooms / sizeof *k_zooms; idx++)
            if (basew * k_zooms[idx] <= tab->vieww && baseh * k_zooms[idx] <= tab->viewh)
                zoom = k_zooms[idx];
    }
    while (zoom > 1 && (long)basew * zoom * (long)baseh * zoom > MAXPIX)
    {
        int lower = 1;

        for (size_t idx = 1; idx < sizeof k_zooms / sizeof *k_zooms; idx++)
            if (k_zooms[idx] < zoom)
                lower = k_zooms[idx];
        zoom = lower;
    }
    return zoom;
}

static void build_picture(zxvid_tab *tab)
{
    const int kind = k_view_kind[tab->view];
    int basew = 0, baseh = 0, zoom, wide = 0, high = 0;
    size_t need;
    unsigned flags = 0;

    tab->picw = tab->pich = 0;
    if (!tab->have)
    {
        why_set(tab, "The machine is not running.");
        return;
    }
    zxdebug_video_view(tab->dbg, kind, 0, 1, NULL, 0, &basew, &baseh);
    zoom = pick_zoom(tab, basew, baseh);
    need = (size_t)basew * (size_t)zoom * (size_t)baseh * (size_t)zoom;
    if (need > tab->pic_cap)
    {
        uint32_t *grown = realloc(tab->pic, need * sizeof *grown);

        if (!grown)
        {
            why_set(tab, "Out of memory for the picture.");
            return;
        }
        tab->pic = grown;
        tab->pic_cap = need;
    }
    if (tab->ovl & ZXVID_OV_VISIBLE) flags |= ZXDEBUG_F_SCREEN;
    if (tab->ovl & ZXVID_OV_GRID)    flags |= ZXDEBUG_F_GRID;
    if (tab->ovl & ZXVID_OV_BEAM)    flags |= ZXDEBUG_F_BEAM;
    if (tab->ovl & ZXVID_OV_HEAT)    flags |= ZXDEBUG_F_HEAT;
    if (tab->ovl & ZXVID_OV_DIRTY)   flags |= ZXDEBUG_F_DIRTY;
    if (!zxdebug_video_view(tab->dbg, kind, flags, zoom, tab->pic, tab->pic_cap, &wide, &high))
    {
        why_set(tab, "The machine is not running.");
        return;
    }
    for (size_t idx = 0; idx < (size_t)wide * (size_t)high; idx++)
        tab->pic[idx] |= 0xff000000u;
    tab->picw = wide;
    tab->pich = high;
    tab->effzoom = zoom;
    tab->why[0] = '\0';
}

unsigned zxvid_tab_refresh(zxvid_tab *tab, int force)
{
    unsigned ret = 0;
    uint64_t sig, tsig;

    if (!tab)
        return 0;
    if (!gather(tab))
    {
        why_set(tab, "The machine is not running.");
        tab->picw = tab->pich = 0;
        tab->sig = 0;
        tab->dirty = 1;
        return ZXVID_TAB_OFF | ZXVID_TAB_PICTURE | ZXVID_TAB_TABLES;
    }
    sig = picture_signature(tab);
    if (force || tab->dirty || sig != tab->sig)
    {
        tab->sig = sig;
        tab->dirty = 0;
        build_picture(tab);
        ret |= ZXVID_TAB_PICTURE;
    }
    tsig = tables_signature(tab);
    if (force || tsig != tab->table_sig)
    {
        tab->table_sig = tsig;
        ret |= ZXVID_TAB_TABLES;
    }
    return ret;
}

const uint32_t *zxvid_tab_picture(zxvid_tab *tab, int *wide, int *high)
{
    if (!tab || !tab->picw)
        return NULL;
    if (wide)
        *wide = tab->picw;
    if (high)
        *high = tab->pich;
    return tab->pic;
}
const char *zxvid_tab_why(const zxvid_tab *tab) { return tab ? tab->why : ""; }
int zxvid_tab_effective_zoom(const zxvid_tab *tab) { return tab ? tab->effzoom : 1; }
const char *zxvid_tab_status(const zxvid_tab *tab) { return tab ? tab->status : ""; }

int zxvid_tab_regs(const zxvid_tab *tab, const zxvid_reg **out)
{
    if (out)
        *out = tab->regs;
    return tab->nregs;
}

int zxvid_tab_swatches(const zxvid_tab *tab, const zxvid_swatch **out)
{
    /* the inspected cell moves between refreshes */
    const zxvid_pixel *pixp = zxvid_tab_pixel(tab);
    zxvid_swatch *swat = ((zxvid_tab *)tab)->swat;
    const int count = tab->have ? 16 : 0;

    for (int idx = 0; idx < count; idx++)
        swat[idx].inspected = pixp && pixp->valid && pixp->glyph < 0 &&
                              (pixp->cell.color == swat[idx].nibble || pixp->cell.paper == swat[idx].nibble);
    if (out)
        *out = tab->swat;
    return count;
}

int zxvid_tab_rows(const zxvid_tab *tab, const zxvid_row **out)
{
    if (out)
        *out = tab->rows;
    return tab->have ? tab->nrows : 0;
}

int zxvid_tab_writes(const zxvid_tab *tab, const zxdebug_screen_write **out)
{
    if (out)
        *out = tab->wlist;
    return tab->nwrites;
}

int zxvid_tab_timing(const zxvid_tab *tab, const char *const **lines)
{
    if (lines)
        *lines = (const char *const *)tab->timing_ptr;
    return tab->ntiming;
}

int zxvid_tab_beam_permille(const zxvid_tab *tab)
{
    return tab && tab->have && tab->vid.lines > 0 ? tab->vid.line * 1000 / tab->vid.lines : 0;
}

int zxvid_tab_text(zxvid_tab *tab, int section, char *dst, int dstsz)
{
    int num = 0;

#define PUT(...) do { if (num < dstsz) num += snprintf(dst + num, (size_t)(dstsz - num), __VA_ARGS__); } while (0)
    if (!dst || dstsz <= 0)
        return 0;
    dst[0] = '\0';
    if (!tab || !gather(tab))
    {
        PUT("The machine is not running.\n");
        return num < dstsz ? num : dstsz - 1;
    }
    switch (section)
    {
    case ZXVID_S_REGISTERS:
        for (int idx = 0; idx < tab->nregs; idx++)
            PUT("%-7s %-9s %s%s%s\n", tab->regs[idx].name, tab->regs[idx].value, tab->regs[idx].meaning,
                tab->regs[idx].addr >= 0 ? "  last write: " : "", tab->regs[idx].addr >= 0 ? tab->regs[idx].last : "");
        break;
    case ZXVID_S_COLOURS:
        for (int idx = 0; idx < 16; idx++)
            PUT("%2d  %-15s #%06X  %ld use%s\n", tab->swat[idx].nibble, tab->swat[idx].name,
                tab->swat[idx].fg & 0xffffff, tab->swat[idx].cells, tab->swat[idx].cells == 1 ? "" : "s");
        break;
    case ZXVID_S_ROWS:
        for (int idx = 0; idx < tab->nrows; idx++)
        {
            const zxvid_row *rowp = &tab->rows[idx];

            PUT("row %2d  line %3d  $%04X  %3d write%s", rowp->row, rowp->scanline, rowp->addr, rowp->writes,
                rowp->writes == 1 ? " " : "s");
            if (rowp->last_pc >= 0)
                PUT("  last pc $%04X col %d frame %u", rowp->last_pc, rowp->last_col, rowp->last_frame);
            PUT("%s  |%s|\n", rowp->beam ? "  <- beam" : "", rowp->text);
        }
        break;
    case ZXVID_S_WRITES:
        for (int idx = 0; idx < tab->nwrites; idx++)
        {
            char line[160];

            zxvid_write_text(&tab->wlist[idx], line, sizeof line);
            PUT("%s\n", line);
        }
        if (!tab->nwrites)
            PUT("no matching writes\n");
        break;
    case ZXVID_S_TIMING:
        for (int idx = 0; idx < tab->ntiming; idx++)
            PUT("%s\n", tab->timing_buf[idx]);
        break;
    default:
        PUT("%s\n", tab->status);
        if (zxvid_tab_pixel(tab))
            PUT("%s\n", zxvid_tab_pixel(tab)->text);
        else
            PUT("no cell inspected (hover or pin one)\n");
        break;
    }
#undef PUT
    return num < dstsz ? num : dstsz - 1;
}
