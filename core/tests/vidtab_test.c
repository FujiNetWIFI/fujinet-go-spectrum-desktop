/*
 * vidtab_test -- the Video tab's controller (core/include/zxvidtab.h) and the
 * engine's video views under it, on a stopped 48K whose screen is written
 * through the engine's own memory and a little program: the five views' sizes
 * and pixels, the overlays, the beam view's dimming, hover and pin and the
 * marks they leave, the inspector's text, Break on writes, the sections'
 * tables and the write log's filters, the scripted-capture variables, the
 * 128K's paging registers, and the tab with no machine.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "debugger_internal.h"
#include "host.h"
#include "zxvidtab.h"

#ifdef _WIN32
/* MinGW's C runtime has no setenv/unsetenv */
static int setenv(const char *name, const char *value, int overwrite)
{
    (void)overwrite;
    return _putenv_s(name, value);
}
static int unsetenv(const char *name)
{
    return _putenv_s(name, "");
}
#endif

static int fails;
#define CHECK(cond, ...)                                                       \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                        \
            printf(__VA_ARGS__);                                               \
            printf("\n");                                                      \
            fails++;                                                           \
        }                                                                      \
    } while (0)

static zxdebug *dbg;

static void sleep_ms(int msec)
{
    struct timespec tspec = {msec / 1000, (long)(msec % 1000) * 1000000L};
    nanosleep(&tspec, NULL);
}

static int wait_stop(uint64_t before, int msec)
{
    for (int waited = 0; waited < msec; waited += 5)
    {
        if (zxdebug_stop_serial(dbg) != before && zxdebug_is_stopped(dbg))
            return 1;
        sleep_ms(5);
    }
    return 0;
}

static int wait_text(const char *want, int seconds)
{
    static char text[4096];
    for (int i = 0; i < seconds * 20; i++)
    {
        zx_host_screen_text(text, sizeof text, false);
        if (strstr(text, want))
            return 1;
        sleep_ms(50);
    }
    return 0;
}

static void poke(uint16_t addr, const uint8_t *bytes, int num)
{
    for (int idx = 0; idx < num; idx++)
        zxdebug_write(dbg, ZX_SPACE_CPU, (uint32_t)(addr + idx), bytes[idx]);
}

/* a frame, so the pictures are of the state the test wrote */
static void one_frame(void)
{
    const uint64_t serial = zxdebug_stop_serial(dbg);
    zxdebug_frame(dbg, 1);
    CHECK(wait_stop(serial, 5000), "a frame");
}

static const uint32_t *pic(zxvid_tab *tab, int *wid, int *hgt)
{
    zxvid_tab_refresh(tab, 1);
    return zxvid_tab_picture(tab, wid, hgt);
}

/* the display file's first byte of character cell (row, col) */
static uint16_t bitmap_addr(int row, int col)
{
    return (uint16_t)(0x4000 + ((row & 0x18) << 8) + ((row & 7) << 5) + col);
}

/* a solid 8 x 8 cell with the attribute; rows 0-23, cols 0-31 */
static void cell_set(int row, int col, uint8_t attr, uint8_t pattern)
{
    /* through the engine's own memory (no hooks, no display dirty marks) */
    for (int y = 0; y < 8; y++)
        zxdebug_write(dbg, ZX_SPACE_CPU, (uint32_t)(bitmap_addr(row, col) + y * 0x100), pattern);
    zxdebug_write(dbg, ZX_SPACE_CPU, (uint32_t)(0x5800 + row * 32 + col), attr);
}

/* screen pixel (x, y) of the 256 x 192 area in a FRAME view at scale 1 */
#define FX 32
#define FY 24

/* The same, done by the Z80 (LD ($nnnn),A stores at $8100, run to the spin
 * that follows them): FUSE's display sees these writes as the program's. */
static void cell_set_cpu(int row, int col, uint8_t attr, uint8_t pattern)
{
    uint8_t code[64];
    int n = 0;
    uint64_t serial;
    code[n++] = 0x3E; code[n++] = pattern;                       /* LD A,pattern */
    for (int y = 0; y < 8; y++)
    {
        const uint16_t a = (uint16_t)(bitmap_addr(row, col) + y * 0x100);
        code[n++] = 0x32; code[n++] = (uint8_t)a; code[n++] = (uint8_t)(a >> 8);
    }
    code[n++] = 0x3E; code[n++] = attr;                          /* LD A,attr */
    code[n++] = 0x32; code[n++] = (uint8_t)(0x5800 + row * 32 + col);
    code[n++] = (uint8_t)((0x5800 + row * 32 + col) >> 8);
    code[n++] = 0x18; code[n++] = 0xFE;                          /* JR $ */
    poke(0x8100, code, n);
    zxdebug_cpu_set(dbg, ZX_REG_PC, 0x8100);
    serial = zxdebug_stop_serial(dbg);
    zxdebug_run_to(dbg, (uint16_t)(0x8100 + n - 2));
    CHECK(wait_stop(serial, 5000), "the cell's stores ran");
    zxdebug_cpu_set(dbg, ZX_REG_PC, 0x8080);
}

/* The Z80 stores `value` at `addr` ($8200: LD A,n; LD (nn),A; JR $) and runs
 * on; returns 1 if the machine stopped within 700 ms (a breakpoint). */
static int store_stops(uint16_t addr, uint8_t value)
{
    const uint8_t code[] = {0x3E, value, 0x32, (uint8_t)addr, (uint8_t)(addr >> 8), 0x18, 0xFE};
    uint64_t serial = zxdebug_stop_serial(dbg);
    int stopped;
    poke(0x8200, code, sizeof code);
    zxdebug_cpu_set(dbg, ZX_REG_PC, 0x8200);
    zxdebug_resume(dbg);
    stopped = wait_stop(serial, 700);
    if (!stopped)
    {
        serial = zxdebug_stop_serial(dbg);
        zxdebug_stop(dbg);
        wait_stop(serial, 5000);
    }
    return stopped;
}

static void start_host(int machine)
{
    zx_host_opts_t o;
    memset(&o, 0, sizeof o);
    o.machine = machine;
    o.tape_traps = true;
    o.joy[0] = ZXH_JOY_KEMPSTON;
    if (zx_host_start(&o) != 0)
    {
        printf("FAIL the host did not start: %s\n", zx_host_last_error());
        exit(1);
    }
}

int main(void)
{
    zxvid_tab *tab;
    const uint32_t *pixels;
    int wid, hgt;
    unsigned flags;
    uint64_t serial;
    static const uint8_t k_prog[] = {
        0x3E, 0x41,             /* 8000 LD A,$41 */
        0x32, 0x85, 0x58,       /* 8002 LD ($5885),A */
        0x00,                   /* 8005 NOP */
        0x18, 0xFE,             /* 8006 JR $8006 */
    };
    static const uint8_t k_spin[] = {0x18, 0xFE};   /* 8080 JR $8080 */

    /* the tab with no machine at all */
    dbg = zxdebug_create();
    tab = zxvid_tab_new(dbg);
    flags = zxvid_tab_refresh(tab, 1);
    CHECK((flags & ZXVID_TAB_OFF) && zxvid_tab_picture(tab, &wid, &hgt) == NULL, "no machine: off");
    CHECK(zxvid_tab_why(tab) && zxvid_tab_why(tab)[0], "why: %s", zxvid_tab_why(tab));
    CHECK(zxvid_tab_break_on_cell(tab) == -1 && !zxvid_tab_can_break(tab), "nothing to break on");
    {
        char text[256];
        CHECK(zxvid_tab_text(tab, ZXVID_S_CELL, text, sizeof text) > 0 && strstr(text, "not running"), "text: %s", text);
    }
    zxvid_tab_free(tab);
    tab = zxvid_tab_new(NULL);
    CHECK((zxvid_tab_refresh(tab, 1) & ZXVID_TAB_OFF) != 0, "a tab with no engine is off too");
    CHECK(zxvid_tab_break_on_cell(tab) == -1, "and has nothing to break in");
    zxvid_tab_free(tab);

    start_host(ZXH_MACHINE_48K);
    CHECK(wait_text("1982 Sinclair Research Ltd", 30), "the 48K booted");
    serial = zxdebug_stop_serial(dbg);
    zxdebug_attach(dbg);
    CHECK(wait_stop(serial, 5000), "attach stops");
    poke(0x8000, k_prog, sizeof k_prog);
    poke(0x8080, k_spin, sizeof k_spin);
    zxdebug_cpu_set(dbg, ZX_REG_PC, 0x8080);       /* park the CPU so frames leave the screen alone */

    /* ---- tables of names ---- */
    {
        int num;
        const zxvid_overlay_info *ovl = zxvid_overlays(&num);
        CHECK(num == 5 && !strcmp(ovl[0].name, "screen") && ovl[0].bit == ZXVID_OV_VISIBLE &&
              !strcmp(ovl[1].name, "grid") && !strcmp(ovl[2].name, "beam") && !strcmp(ovl[3].name, "heat") &&
              !strcmp(ovl[4].name, "dirty") && ovl[4].bit == ZXVID_OV_DIRTY, "overlays");
        {
            unsigned all = 0;
            for (int i = 0; i < num; i++)
                all |= ovl[i].bit;
            CHECK(all == ZXVID_OV_ALL, "the overlays' bits make ALL (%x)", all);
        }
        CHECK(!strcmp(zxvid_view_name(ZXVID_V_DISPLAY), "Display") && !strcmp(zxvid_view_key(ZXVID_V_ATTRS), "attributes") &&
              !strcmp(zxvid_view_key(ZXVID_V_BITMAP), "bitmap") && !strcmp(zxvid_view_name(ZXVID_V_CHARSET), "Charset") &&
              !strcmp(zxvid_section_name(ZXVID_S_ROWS), "Rows") && !strcmp(zxvid_section_key(ZXVID_S_WRITES), "writes"),
              "names");
        CHECK(zxvid_section_from_name("reg") == ZXVID_S_REGISTERS && zxvid_section_from_name("colours") == ZXVID_S_COLOURS &&
              zxvid_section_from_name("t") == ZXVID_S_TIMING && zxvid_section_from_name("cell") == ZXVID_S_CELL &&
              zxvid_section_from_name("zzz") == -1, "section by name");
        CHECK(zxvid_zooms(&num)[0] == 0 && zxvid_zooms(&num)[num - 1] == 16 && num == 9, "zooms");
    }

    /* ---- the views' sizes ---- */
    tab = zxvid_tab_new(dbg);
    CHECK(zxvid_tab_view(tab) == ZXVID_V_DISPLAY && zxvid_tab_zoom(tab) == 0, "defaults: Display, fit (view %d zoom %d)",
          zxvid_tab_view(tab), zxvid_tab_zoom(tab));
    cell_set_cpu(4, 5, 0x3A, 0xFF);                /* INK 2 (red) on PAPER 7 (white), solid */
    one_frame();
    flags = zxvid_tab_refresh(tab, 1);
    CHECK((flags & ZXVID_TAB_PICTURE) && (flags & ZXVID_TAB_TABLES) && !(flags & ZXVID_TAB_OFF), "first refresh: %u", flags);
    pixels = zxvid_tab_picture(tab, &wid, &hgt);
    CHECK(pixels && wid == 640 && hgt == 480 && zxvid_tab_effective_zoom(tab) == 2, "Display fits the viewport at x2: %d x %d", wid, hgt);
    zxvid_tab_set_viewport(tab, 400, 300);
    zxvid_tab_refresh(tab, 0);
    pixels = zxvid_tab_picture(tab, &wid, &hgt);
    CHECK(pixels && wid == 320 && hgt == 240 && zxvid_tab_effective_zoom(tab) == 1, "a smaller viewport: x1");
    zxvid_tab_set_viewport(tab, 100, 100);
    zxvid_tab_refresh(tab, 0);
    pixels = zxvid_tab_picture(tab, &wid, &hgt);
    CHECK(pixels && wid == 320 && hgt == 240 && zxvid_tab_effective_zoom(tab) == 1, "a tiny viewport is still x1");
    zxvid_tab_set_zoom(tab, 3);
    pixels = pic(tab, &wid, &hgt);
    CHECK(pixels && wid == 960 && hgt == 720 && zxvid_tab_zoom(tab) == 3 && zxvid_tab_effective_zoom(tab) == 3, "zoom 3: %d x %d", wid, hgt);
    zxvid_tab_set_zoom(tab, 1);
    {
        static const struct { int view, wid, hgt; } sizes[ZXVID_V_COUNT] = {
            {ZXVID_V_DISPLAY, 320, 240}, {ZXVID_V_BITMAP, 256, 192}, {ZXVID_V_BEAM, 320, 240},
            {ZXVID_V_ATTRS, 256, 192}, {ZXVID_V_CHARSET, 145, 73},
        };
        for (int idx = 0; idx < ZXVID_V_COUNT; idx++)
        {
            zxvid_tab_set_view(tab, sizes[idx].view);
            pixels = pic(tab, &wid, &hgt);
            CHECK(pixels && wid == sizes[idx].wid && hgt == sizes[idx].hgt && (pixels[0] >> 24) == 0xFF,
                  "view %s: %d x %d", zxvid_view_name(idx), wid, hgt);
        }
    }

    /* ---- pixels ---- */
    {
        const uint32_t red = zxdebug_color_rgb(2) | 0xFF000000u, white = zxdebug_color_rgb(7) | 0xFF000000u;
        const uint32_t black = zxdebug_color_rgb(0) | 0xFF000000u;
        zxvid_tab_set_view(tab, ZXVID_V_DISPLAY);
        zxvid_tab_set_overlays(tab, 0);
        pixels = pic(tab, &wid, &hgt);
        CHECK(pixels[(FY + 4 * 8) * wid + FX + 5 * 8] == red && pixels[(FY + 4 * 8 + 7) * wid + FX + 5 * 8 + 7] == red,
              "cell (4, 5) is red ink: %08X", pixels[(FY + 4 * 8) * wid + FX + 5 * 8]);
        CHECK(pixels[(FY + 4 * 8) * wid + FX + 6 * 8] != red, "its neighbour is not");
        CHECK(pixels[0] == (zxdebug_color_rgb(7) | 0xFF000000u) || (pixels[0] >> 24) == 0xFF, "the border is opaque");
        /* a dotted cell: ink and paper */
        cell_set_cpu(4, 6, 0x3A, 0xAA);
        one_frame();
        pixels = pic(tab, &wid, &hgt);
        CHECK(pixels[(FY + 4 * 8) * wid + FX + 6 * 8] == red && pixels[(FY + 4 * 8) * wid + FX + 6 * 8 + 1] == white,
              "bits 10101010: ink, paper: %08X %08X", pixels[(FY + 4 * 8) * wid + FX + 6 * 8],
              pixels[(FY + 4 * 8) * wid + FX + 6 * 8 + 1]);
        /* BRIGHT */
        cell_set_cpu(4, 7, 0x3A | 0x40, 0xFF);
        one_frame();
        pixels = pic(tab, &wid, &hgt);
        CHECK(pixels[(FY + 4 * 8) * wid + FX + 7 * 8] == (zxdebug_color_rgb(2 + 8) | 0xFF000000u) &&
              pixels[(FY + 4 * 8) * wid + FX + 7 * 8] != red, "BRIGHT ink is the bright red: %08X", pixels[(FY + 4 * 8) * wid + FX + 7 * 8]);
        /* a debugger edit of screen memory is what the engine's own views show, and
         * must show on the display too: FUSE is not told about a poke */
        cell_set(8, 8, 0x3A, 0xFF);
        one_frame();
        pixels = pic(tab, &wid, &hgt);
        CHECK(pixels[(FY + 8 * 8) * wid + FX + 8 * 8] == red,
              "BUG: a debugger poke of screen memory does not reach the Display view (zxm_poke skips FUSE's display dirty marks): %08X",
              pixels[(FY + 8 * 8) * wid + FX + 8 * 8]);
        /* the bitmap view is white ink on black paper whatever the attributes */
        zxvid_tab_set_view(tab, ZXVID_V_BITMAP);
        pixels = pic(tab, &wid, &hgt);
        CHECK(pixels[(4 * 8) * wid + 5 * 8] == 0xFFFFFFFFu && pixels[(4 * 8) * wid + 6 * 8] == 0xFFFFFFFFu &&
              pixels[(4 * 8) * wid + 6 * 8 + 1] == 0xFF000000u, "bitmap: ink white, paper black, whatever the attributes");
        /* the attribute view: a swatch per cell, ink on paper */
        zxvid_tab_set_view(tab, ZXVID_V_ATTRS);
        pixels = pic(tab, &wid, &hgt);
        {
            int ink = 0, paper = 0;
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 8; x++)
                {
                    ink += pixels[(4 * 8 + y) * wid + 5 * 8 + x] == red;
                    paper += pixels[(4 * 8 + y) * wid + 5 * 8 + x] == white;
                }
            CHECK(ink > 0 && paper > 0 && ink + paper == 64, "attributes: cell (4, 5) is ink on paper swatches (%d red, %d white)", ink, paper);
        }
        (void)black;
    }

    /* the screen's outline, and the grid */
    {
        static uint32_t plain[ZXDEBUG_VIEW_MAX_PIXELS], over[ZXDEBUG_VIEW_MAX_PIXELS];
        zxvid_tab_set_view(tab, ZXVID_V_DISPLAY);
        zxvid_tab_set_overlays(tab, 0);
        pixels = pic(tab, &wid, &hgt);
        memcpy(plain, pixels, (size_t)wid * hgt * 4);
        zxvid_tab_set_overlays(tab, ZXVID_OV_VISIBLE);
        pixels = pic(tab, &wid, &hgt);
        CHECK(zxvid_tab_overlays(tab) == ZXVID_OV_VISIBLE, "overlays read back");
        {
            int changed = 0, inside = 0;
            for (int i = 0; i < wid * hgt; i++)
                if (pixels[i] != plain[i])
                {
                    int x = i % wid, y = i / wid;
                    changed++;
                    inside += x >= FX - 1 && x <= FX + 256 && y >= FY - 1 && y <= FY + 192;
                }
            CHECK(changed > 400 && inside == changed, "the screen outline touches only the 256 x 192 edge (%d, %d)", changed, inside);
        }
        zxvid_tab_set_overlays(tab, ZXVID_OV_GRID);
        pixels = pic(tab, &wid, &hgt);
        memcpy(over, pixels, (size_t)wid * hgt * 4);
        CHECK(plain[(FY + 3) * wid + FX + 8] != over[(FY + 3) * wid + FX + 8] && plain[(FY + 3) * wid + FX + 9] == over[(FY + 3) * wid + FX + 9] &&
              plain[(FY + 8) * wid + FX + 5] != over[(FY + 8) * wid + FX + 5], "grid lines on the cell borders (x = 8, y = 8)");
    }

    /* ---- the beam view: above the beam live, below it last frame's, dimmed ---- */
    {
        zxdebug_video vid;
        uint32_t above, below;
        cell_set_cpu(2, 3, 0x3A, 0xFF);        /* above the beam: cell row 2 */
        cell_set_cpu(20, 3, 0x3A, 0xFF);       /* below it: cell row 20 */
        one_frame();
        serial = zxdebug_stop_serial(dbg);
        zxdebug_scanline(dbg, 100);
        CHECK(wait_stop(serial, 5000), "scanline 100");
        zxdebug_video_get(dbg, &vid);
        CHECK(vid.line >= 98 && vid.line < 140, "the beam is at line %d", vid.line);
        zxvid_tab_set_view(tab, ZXVID_V_BEAM);
        zxvid_tab_set_overlays(tab, 0);
        pixels = pic(tab, &wid, &hgt);
        above = pixels[(FY + 2 * 8 + 1) * wid + FX + 3 * 8 + 1];
        below = pixels[(FY + 20 * 8 + 1) * wid + FX + 3 * 8 + 1];
        CHECK(above == (zxdebug_color_rgb(2) | 0xFF000000u), "above the beam: live, bright %08X", above);
        CHECK(below != above && ((below >> 16) & 0xFF) < ((above >> 16) & 0xFF) && (below >> 24) == 0xFF,
              "below the beam: dimmed %08X against %08X", below, above);
        zxvid_tab_set_overlays(tab, ZXVID_OV_BEAM);
        {
            static uint32_t nobeam[ZXDEBUG_VIEW_MAX_PIXELS];
            zxvid_tab_set_overlays(tab, 0);
            pixels = pic(tab, &wid, &hgt);
            memcpy(nobeam, pixels, (size_t)wid * hgt * 4);
            zxvid_tab_set_overlays(tab, ZXVID_OV_BEAM);
            pixels = pic(tab, &wid, &hgt);
            {
                /* the picture's first row is the machine's line first_screen_line - 24 */
                const int beam_row = vid.line - (vid.first_screen_line - FY);
                int diff = 0, on_line = 0, minrow = 999, maxrow = -1;
                for (int i = 0; i < wid * hgt; i++)
                    if (pixels[i] != nobeam[i])
                    {
                        diff++;
                        on_line += i / wid == beam_row;
                        if (i / wid < minrow) minrow = i / wid;
                        if (i / wid > maxrow) maxrow = i / wid;
                    }
                CHECK(diff >= on_line, "(%d dots differ)", diff);
                CHECK(on_line >= 300 && minrow >= beam_row - 3 && maxrow <= beam_row + 3,
                      "the beam's line %d is drawn on picture row %d (%d dots on it, rows %d-%d)", vid.line, beam_row, on_line, minrow, maxrow);
            }
        }
        CHECK(zxvid_tab_beam_permille(tab) == vid.line * 1000 / vid.lines, "beam permille %d for line %d of %d",
              zxvid_tab_beam_permille(tab), vid.line, vid.lines);
    }

    /* ---- hover, pin, the inspector, the marks ---- */
    zxvid_tab_set_view(tab, ZXVID_V_DISPLAY);
    zxvid_tab_set_overlays(tab, 0);
    zxvid_tab_set_zoom(tab, 1);
    pixels = pic(tab, &wid, &hgt);
    CHECK(zxvid_tab_pixel(tab) == NULL, "nothing inspected");
    CHECK(zxvid_tab_hover(tab, FX + 5 * 8 + 3, FY + 4 * 8 + 3) == 1, "hover changes the readout");
    {
        const zxvid_pixel *pix = zxvid_tab_pixel(tab);
        int hover[4] = {0}, pin[4] = {0};
        CHECK(pix && pix->valid && pix->row == 4 && pix->col == 5 && pix->glyph == -1 && pix->cell.addr == 0x5885 &&
              pix->cell.code == 0x3A && pix->cell.color == 2 && pix->cell.paper == 7 && pix->cell.bitmap_addr == 0x4085,
              "hover is cell (4, 5)");
        CHECK(pix && strstr(pix->text, "row 4, column 5  attribute $5885 = $3A, bitmap $4085") &&
              strstr(pix->text, "INK 2 (red)  PAPER 7 (white)") && strstr(pix->text, "bytes FF FF FF FF FF FF FF FF") &&
              strstr(pix->text, "drawn #C00000 on #C0C0C0; its first dot row is on line 96"),
              "inspector text: %s", pix ? pix->text : "");
        CHECK(zxvid_tab_hover(tab, FX + 5 * 8 + 4, FY + 4 * 8 + 4) == 0, "the same cell again changes nothing");
        CHECK((zxvid_tab_marks(tab, hover, pin) & 3) == 1 && hover[0] == FX + 5 * 8 && hover[1] == FY + 4 * 8 &&
              hover[2] == 8 && hover[3] == 8, "the hover mark: %d %d %d %d", hover[0], hover[1], hover[2], hover[3]);
        zxvid_tab_pin(tab, FX + 6 * 8 + 1, FY + 5 * 8 + 1);
        pix = zxvid_tab_pixel(tab);
        CHECK(pix && pix->row == 5 && pix->col == 6 && (zxvid_tab_marks(tab, hover, pin) & 3) == 3 && pin[0] == FX + 6 * 8 &&
              pin[1] == FY + 5 * 8, "pin wins over hover: (%d, %d)", pix ? pix->row : -1, pix ? pix->col : -1);
        zxvid_tab_hover(tab, FX + 20 * 8, FY + 10 * 8);
        pix = zxvid_tab_pixel(tab);
        CHECK(pix && pix->row == 5 && pix->col == 6, "a pin stays under a moving mouse");
        zxvid_tab_pin(tab, FX + 6 * 8 + 1, FY + 5 * 8 + 1);
        CHECK(zxvid_tab_pixel(tab) != NULL && zxvid_tab_pixel(tab)->row == 10 && zxvid_tab_pixel(tab)->col == 20,
              "the same click unpins (the hover shows)");
        zxvid_tab_unpin(tab);
        zxvid_tab_hover(tab, -5, 0);
        CHECK(zxvid_tab_pixel(tab) == NULL, "off the picture: nothing");
        zxvid_tab_hover(tab, 2, 2);
        CHECK(zxvid_tab_pixel(tab) == NULL, "the border is no cell");
        zxvid_tab_pin_cell(tab, 4, 5);
        CHECK(zxvid_tab_pixel(tab) && zxvid_tab_pixel(tab)->cell.code == 0x3A, "pin by cell");
        zxvid_tab_pin_cell(tab, 99, 5);
        CHECK(zxvid_tab_pixel(tab)->row == 4, "a bad cell is ignored");
        zxvid_tab_pin_cell(tab, 4, 32);
        CHECK(zxvid_tab_pixel(tab)->col == 5, "a bad column too");
    }
    /* the zoomed picture hits the same cell */
    zxvid_tab_set_zoom(tab, 3);
    pixels = pic(tab, &wid, &hgt);
    zxvid_tab_unpin(tab);
    zxvid_tab_hover(tab, (FX + 6 * 8) * 3 + 1, (FY + 4 * 8) * 3 + 2);
    CHECK(zxvid_tab_pixel(tab) && zxvid_tab_pixel(tab)->row == 4 && zxvid_tab_pixel(tab)->col == 6, "x3: cell (4, 6)");
    zxvid_tab_set_zoom(tab, 1);
    pixels = pic(tab, &wid, &hgt);

    /* the charset view: a glyph, not a cell */
    zxvid_tab_set_view(tab, ZXVID_V_CHARSET);
    pixels = pic(tab, &wid, &hgt);
    zxvid_tab_unpin(tab);
    zxvid_tab_hover(tab, 1 + 9 * 1 + 3, 1 + 9 * 2 + 3);
    {
        const zxvid_pixel *pix = zxvid_tab_pixel(tab);
        CHECK(pix && pix->valid && pix->glyph == 65 && pix->row == 2 && pix->col == 1 && strstr(pix->text, "CHR$ 65") &&
              strstr(pix->text, "'A'"), "charset hover is glyph CHR$ 65: %s", pix ? pix->text : "");
        CHECK(!zxvid_tab_can_break(tab), "no break on a glyph");
    }
    zxvid_tab_set_view(tab, ZXVID_V_DISPLAY);
    pixels = pic(tab, &wid, &hgt);

    /* ---- Break on writes ---- */
    zxvid_tab_pin_cell(tab, 4, 5);
    CHECK(zxvid_tab_can_break(tab), "can break on a cell");
    {
        int bpid = zxvid_tab_break_on_cell(tab);
        zxdebug_breakpoint list[32];
        int num = zxdebug_breakpoint_list(dbg, list, 32), attr = 0, bits = 0;
        CHECK(bpid > 0, "a breakpoint id");
        for (int idx = 0; idx < num; idx++)
        {
            if (list[idx].type == ZXDEBUG_BP_WRITE && list[idx].start <= 0x5885 && list[idx].end >= 0x5885)
                attr = 1;
            if (list[idx].type == ZXDEBUG_BP_WRITE && list[idx].start <= 0x4085 && list[idx].end >= 0x4085)
                bits = 1;
        }
        CHECK(attr && bits, "WRITE breakpoints on the cell's attribute and display-file bytes");
        CHECK(zxvid_tab_break_on_cell(tab) == bpid && zxdebug_breakpoint_list(dbg, list, 32) == num, "asking again adds nothing");
        /* the condition keeps it to the cell's own bytes: its eight display-file
         * bytes and its attribute fire, a neighbour's and the rest do not */
        CHECK(!store_stops(0x4086, 0x55), "a store to the next cell's byte does not stop");
        CHECK(!store_stops(0x5886, 0x07), "nor does its attribute");
        CHECK(!store_stops(0x4084, 0x55), "nor the byte before");
        CHECK(store_stops(0x4385, 0x55), "a store to the cell's fourth display-file byte stops");
        CHECK(store_stops(0x4785, 0x55), "and its eighth");
        zxdebug_cpu_set(dbg, ZX_REG_PC, 0x8080);
        /* it works: run the program */
        zxdebug_cpu_set(dbg, ZX_REG_PC, 0x8000);
        serial = zxdebug_stop_serial(dbg);
        zxdebug_resume(dbg);
        CHECK(wait_stop(serial, 5000), "the breakpoint fires");
        {
            char why[128];
            zxdebug_stop_reason(dbg, why, sizeof why, NULL);
            CHECK(!strncmp(why, "wrote $5885 = $41 (was $3A) at $8", 33) || strstr(why, "$5885"), "reason: %s", why);
        }
        zxdebug_breakpoint_clear(dbg);
    }

    /* ---- the program's own screen write: the log, heat ---- */
    cell_set(4, 5, 0x3A, 0xFF);
    zxdebug_cpu_set(dbg, ZX_REG_PC, 0x8080);
    one_frame();
    zxdebug_screen_writes_clear(dbg);
    zxdebug_cpu_set(dbg, ZX_REG_PC, 0x8000);
    serial = zxdebug_stop_serial(dbg);
    zxdebug_run_to(dbg, 0x8005);
    CHECK(wait_stop(serial, 5000), "run past the store");
    zxvid_tab_set_view(tab, ZXVID_V_DISPLAY);
    zxvid_tab_set_overlays(tab, 0);
    zxvid_tab_unpin(tab);
    {
        static uint32_t plain[ZXDEBUG_VIEW_MAX_PIXELS];
        pixels = pic(tab, &wid, &hgt);
        memcpy(plain, pixels, (size_t)wid * hgt * 4);
        zxvid_tab_set_overlays(tab, ZXVID_OV_HEAT);
        pixels = pic(tab, &wid, &hgt);
        {
            int diff = 0, outside = 0;
            for (int i = 0; i < wid * hgt; i++)
                if (pixels[i] != plain[i])
                {
                    int x = i % wid - FX, y = i / wid - FY;
                    diff++;
                    outside += !(x >= 5 * 8 && x < 6 * 8 && y >= 4 * 8 && y < 5 * 8);
                }
            CHECK(diff > 0 && outside == 0, "heat tints only the cell written this frame (%d dots, %d outside)", diff, outside);
        }
        zxvid_tab_set_overlays(tab, 0);
    }
    {
        const zxdebug_screen_write *wrlog;
        zxvid_write_filter wfilt;
        char line[200];
        int num;
        zxvid_tab_refresh(tab, 1);
        num = zxvid_tab_writes(tab, &wrlog);
        CHECK(num >= 1 && wrlog[num - 1].addr == 0x5885 && wrlog[num - 1].value == 0x41 && wrlog[num - 1].old == 0x3A && wrlog[num - 1].pc == 0x8002,
              "the write log: %d", num);
        zxvid_write_text(&wrlog[num - 1], line, sizeof line);
        CHECK(strstr(line, "pc $8002") && strstr(line, "$5885 attr row 4 col 5 = $41 (was $3A)"), "write text: %s", line);
        memset(&wfilt, 0, sizeof wfilt);
        wfilt.changes_only = 1;
        wfilt.this_frame = 1;
        zxvid_tab_set_write_filter(tab, &wfilt);
        zxvid_tab_refresh(tab, 1);
        CHECK(zxvid_tab_writes(tab, &wrlog) >= 1, "changes only, this frame");
        memset(&wfilt, 0, sizeof wfilt);
        wfilt.colour_only = 1;
        zxvid_tab_set_write_filter(tab, &wfilt);
        zxvid_tab_refresh(tab, 1);
        num = zxvid_tab_writes(tab, &wrlog);
        CHECK(num >= 1 && wrlog[num - 1].addr >= 0x5800, "attribute writes only: the store is one");
        memset(&wfilt, 0, sizeof wfilt);
        wfilt.inspected_cell = 1;
        zxvid_tab_set_write_filter(tab, &wfilt);
        zxvid_tab_pin_cell(tab, 4, 5);
        zxvid_tab_refresh(tab, 1);
        CHECK(zxvid_tab_writes(tab, &wrlog) >= 1, "the inspected cell's writes");
        zxvid_tab_pin_cell(tab, 4, 6);
        zxvid_tab_refresh(tab, 1);
        CHECK(zxvid_tab_writes(tab, &wrlog) == 0, "another cell has none");
        zxvid_tab_write_filter(tab, &wfilt);
        CHECK(wfilt.inspected_cell == 1, "the filter reads back");
        memset(&wfilt, 0, sizeof wfilt);
        zxvid_tab_set_write_filter(tab, &wfilt);
        zxvid_tab_clear_writes(tab);
        zxvid_tab_refresh(tab, 1);
        CHECK(zxvid_tab_writes(tab, &wrlog) == 0, "clear");
        zxvid_tab_unpin(tab);
    }

    /* ---- the sections ---- */
    zxvid_tab_refresh(tab, 1);
    {
        const zxvid_reg *regs;
        const zxvid_swatch *swatch;
        const zxvid_row *rows;
        const char *const *lines;
        int num = zxvid_tab_regs(tab, &regs), count = 0;
        char text[8192];

        CHECK(num == 4 && !strcmp(regs[0].name, "$FE") && regs[0].addr == 254 && regs[0].raw == 0x07 && !strcmp(regs[0].value, "$07") &&
              !strcmp(regs[1].name, "BORDER") && regs[1].addr == -1 && !strcmp(regs[1].value, "7") &&
              !strcmp(regs[2].name, "MIC/EAR") && !strcmp(regs[3].name, "FLASH") && !strcmp(regs[0].last, "never"),
              "a 48K's registers: %d", num);
        CHECK(regs[0].age >= 0 && regs[0].age <= ZXVID_REG_FADE, "age");
        num = zxvid_tab_swatches(tab, &swatch);
        for (int idx = 0; idx < num; idx++)
            count += (int)swatch[idx].cells;
        CHECK(num == 16 && swatch[2].nibble == 2 && !strcmp(swatch[2].name, "red") &&
              swatch[2].fg == (zxdebug_color_rgb(2) | 0xFF000000u) && swatch[10].nibble == 10 && !strcmp(swatch[10].name, "bright red"),
              "16 swatches");
        CHECK(count == 2 * 768 + 1, "ink and paper of the 768 cells, and the border once: %d", count);
        CHECK(swatch[3].cells == 0 && swatch[2].cells >= 2, "red is used by the cells this test drew (%ld), magenta by none", swatch[2].cells);
        num = zxvid_tab_rows(tab, &rows);
        CHECK(num == 24 && rows[0].row == 0 && rows[0].visible && rows[23].row == 23 && rows[4].addr == 0x5800 + 4 * 32 &&
              rows[0].scanline == 64 && rows[1].scanline == rows[0].scanline + 8 && rows[4].text[5] == ' ' && rows[4].text[6] == '.',
              "24 rows: %d", num);
        CHECK(strstr(rows[23].text, "1982 Sinclair Research Ltd") != NULL, "row 23 reads as the copyright line: '%s'", rows[23].text);
        num = zxvid_tab_timing(tab, &lines);
        CHECK(num >= 6 && !strncmp(lines[0], "Frame\t", 6) && strstr(lines[0], "312 lines, 69888 T-states") && !strncmp(lines[1], "Beam\t", 5) &&
              strstr(lines[2], "lines 64-255"), "timing: %d lines", num);
        CHECK(strchr(zxvid_tab_status(tab), '\n') != NULL && strstr(zxvid_tab_status(tab), "stopped") &&
              strstr(zxvid_tab_status(tab), "border white") && strstr(zxvid_tab_status(tab), "Display"), "status: %s", zxvid_tab_status(tab));
        for (int sec = 0; sec < ZXVID_S_COUNT; sec++)
            CHECK(zxvid_tab_text(tab, sec, text, sizeof text) > 10, "section %s has text", zxvid_section_name(sec));
        zxvid_tab_text(tab, ZXVID_S_REGISTERS, text, sizeof text);
        CHECK(strstr(text, "$FE     $07") && strstr(text, "the border is white") && strstr(text, "last write:"), "register text: %s", text);
        zxvid_tab_text(tab, ZXVID_S_COLOURS, text, sizeof text);
        CHECK(strstr(text, "red") && strstr(text, "bright red") && strstr(text, "#C00000"), "colour text");
        zxvid_tab_text(tab, ZXVID_S_ROWS, text, sizeof text);
        CHECK(strstr(text, "row  4  line  96  $5880") && strstr(text, "row 23"), "rows text");
        zxvid_tab_text(tab, ZXVID_S_TIMING, text, sizeof text);
        CHECK(strstr(text, "Beam") && strstr(text, "Interrupt"), "timing text");
        zxvid_tab_text(tab, ZXVID_S_CELL, text, sizeof text);
        CHECK(strstr(text, "no cell inspected"), "cell text with nothing inspected");
        zxvid_tab_text(tab, 99, text, sizeof text);        /* a bad section: no crash */
    }

    /* ---- the scripted-capture variables ---- */
    zxvid_tab_free(tab);
    setenv("ZXS_DEBUGGER_VIDEO_VIEW", "bit", 1);
    setenv("ZXS_DEBUGGER_VIDEO_OVERLAYS", "grid, heat", 1);
    setenv("ZXS_DEBUGGER_VIDEO_ZOOM", "3", 1);
    setenv("ZXS_DEBUGGER_VIDEO_SECTION", "rows", 1);
    tab = zxvid_tab_new(dbg);
    CHECK(zxvid_tab_view(tab) == ZXVID_V_BITMAP && zxvid_tab_overlays(tab) == (ZXVID_OV_GRID | ZXVID_OV_HEAT) &&
          zxvid_tab_zoom(tab) == 3 && zxvid_tab_env_section(tab) == ZXVID_S_ROWS, "env: view, overlays, zoom, section");
    zxvid_tab_free(tab);
    setenv("ZXS_DEBUGGER_VIDEO_VIEW", "attr", 1);
    setenv("ZXS_DEBUGGER_VIDEO_OVERLAYS", "all", 1);
    setenv("ZXS_DEBUGGER_VIDEO_ZOOM", "fit", 1);
    unsetenv("ZXS_DEBUGGER_VIDEO_SECTION");
    tab = zxvid_tab_new(dbg);
    CHECK(zxvid_tab_view(tab) == ZXVID_V_ATTRS && zxvid_tab_overlays(tab) == ZXVID_OV_ALL && zxvid_tab_zoom(tab) == 0 &&
          zxvid_tab_env_section(tab) == ZXVID_S_CELL, "env: attributes, all, fit");
    zxvid_tab_free(tab);
    setenv("ZXS_DEBUGGER_VIDEO_VIEW", "none", 1);
    setenv("ZXS_DEBUGGER_VIDEO_OVERLAYS", "none", 1);
    setenv("ZXS_DEBUGGER_VIDEO_ZOOM", "5", 1);
    tab = zxvid_tab_new(dbg);
    CHECK(zxvid_tab_view(tab) == ZXVID_V_DISPLAY && zxvid_tab_overlays(tab) == 0 && zxvid_tab_zoom(tab) != 5,
          "env: a bad view is Display, none is no overlays, a zoom that is not in the table is refused (zoom %d)", zxvid_tab_zoom(tab));
    zxvid_tab_free(tab);
    unsetenv("ZXS_DEBUGGER_VIDEO_VIEW");
    unsetenv("ZXS_DEBUGGER_VIDEO_OVERLAYS");
    unsetenv("ZXS_DEBUGGER_VIDEO_ZOOM");

    /* ---- every view with every overlay, a running machine, then no machine ---- */
    tab = zxvid_tab_new(dbg);
    zxvid_tab_set_overlays(tab, ZXVID_OV_ALL);
    zxdebug_cpu_set(dbg, ZX_REG_PC, 0x8080);
    zxdebug_resume(dbg);
    for (int view = 0; view < ZXVID_V_COUNT; view++)
    {
        zxvid_tab_set_view(tab, view);
        pixels = pic(tab, &wid, &hgt);
        CHECK(pixels != NULL && wid > 0 && hgt > 0, "view %d draws on a running machine", view);
    }
    zxvid_tab_set_view(tab, ZXVID_V_BEAM);
    zxdebug_detach(dbg);
    sleep_ms(50);
    CHECK((zxvid_tab_refresh(tab, 1) & ZXVID_TAB_PICTURE) != 0, "a detached machine still draws");
    zx_host_stop();
    flags = zxvid_tab_refresh(tab, 0);
    CHECK((flags & ZXVID_TAB_OFF) && zxvid_tab_picture(tab, &wid, &hgt) == NULL, "the machine is gone: off");
    zxvid_tab_free(tab);

    /* ---- a 128K: the paging registers, the shadow screen ---- */
    start_host(ZXH_MACHINE_128K);
    CHECK(wait_text("128 BASIC", 30), "the 128K booted");
    serial = zxdebug_stop_serial(dbg);
    zxdebug_attach(dbg);
    CHECK(wait_stop(serial, 5000), "attach stops the 128K");
    tab = zxvid_tab_new(dbg);
    zxvid_tab_refresh(tab, 1);
    {
        const zxvid_reg *regs;
        int num = zxvid_tab_regs(tab, &regs), have_7ffd = 0, have_screen = 0;
        for (int i = 0; i < num; i++)
        {
            have_7ffd |= !strcmp(regs[i].name, "$7FFD");
            have_screen |= !strcmp(regs[i].name, "SCREEN");
        }
        CHECK(have_7ffd && have_screen, "a 128K shows $7FFD and the screen bank (%d registers)", num);
        for (int view = 0; view < ZXVID_V_COUNT; view++)
        {
            zxvid_tab_set_view(tab, view);
            CHECK(pic(tab, &wid, &hgt) != NULL, "view %d draws on a 128K", view);
        }
    }
    zxvid_tab_free(tab);
    zxdebug_detach(dbg);
    zx_host_stop();
    zx_host_shutdown();
    zxdebug_free(dbg);
    printf(fails ? "vidtab_test: %d failed\n" : "vidtab_test: ok\n", fails);
    return fails != 0;
}
