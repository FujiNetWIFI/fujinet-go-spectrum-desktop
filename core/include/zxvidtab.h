/*
 * zxvidtab -- the Video tab's controller. All four frontends draw the same
 * tab from it, so what they own is widgets: a view and zoom chooser, overlay
 * toggles, a picture, the inspector and five tables. It sits over the
 * engine's public video API (zxdebug.h: zxdebug_video_view and friends), so
 * it needs no hook of its own:
 *   - the machine is only READ, under the host lock, a call at a time. The
 *     picture is rebuilt only when something it shows changed, into one reused
 *     buffer, on the caller's (UI) thread;
 *   - hover and pin are state here (a screen cell each), so a mouse move never
 *     re-renders the picture: draw the marks from zxvid_tab_marks() over the
 *     cached image. A pinned cell is re-read at every refresh;
 *   - pixels are 0xFFRRGGBB (opaque);
 *   - one table of overlays and one env-var parser, so the frontends cannot
 *     disagree.
 *
 * The ULA draws the 256 x 192 screen from the display file, colours each 8 x 8
 * cell from its attribute, and fills the border with the colour last written
 * to port $FE; the 128K family shows bank 5's or bank 7's screen.
 *
 * Views: Display is the frame the Spectrum last finished, border and all;
 * Bitmap is the display file alone, ink white on paper black; Beam is the
 * frame as the beam draws it (lines above the beam this frame, the rest last
 * frame's, dimmed); Attributes is the attribute file as ink-on-paper
 * swatches; Charset is the font CHARS points at, and the UDGs.
 *
 * UI thread only. Not thread-safe. zxvid_tab_text() builds the tables
 * without a picture, so a console command may create a tab, ask for the text
 * and free it.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef ZXVIDTAB_H
#define ZXVIDTAB_H

#include <stdint.h>

#include "zxdebug.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct zxvid_tab zxvid_tab;

enum zxvid_view {
    ZXVID_V_DISPLAY = 0,   /* the last finished frame, border and all */
    ZXVID_V_BITMAP,        /* the display file alone, ink white on paper black */
    ZXVID_V_BEAM,          /* the frame as the beam draws it, the rest last frame's, dimmed */
    ZXVID_V_ATTRS,         /* the attribute file as ink-on-paper swatches */
    ZXVID_V_CHARSET,       /* the font CHARS points at, and the UDGs */
    ZXVID_V_COUNT
};

/* Overlays: one table, a bit per entry. */
enum {
    ZXVID_OV_VISIBLE = 1u << 0,   /* the 256 x 192 screen's outline */
    ZXVID_OV_GRID    = 1u << 1,   /* cell borders */
    ZXVID_OV_BEAM    = 1u << 2,   /* the beam's line */
    ZXVID_OV_HEAT    = 1u << 3,   /* cells written this frame, brighter the more */
    ZXVID_OV_DIRTY   = 1u << 4,   /* cells that changed since the last frame */
    ZXVID_OV_ALL     = 0x1Fu
};
typedef struct {
    unsigned bit;
    const char *name;           /* the env name: screen, grid, beam, heat, dirty */
    const char *label;          /* the checkbox text */
} zxvid_overlay_info;
const zxvid_overlay_info *zxvid_overlays(int *count);
const char *zxvid_view_name(int view);            /* "Display", ... */
const char *zxvid_view_key(int view);             /* "display", ... (env) */

/* Right-hand sections. */
enum { ZXVID_S_CELL = 0, ZXVID_S_REGISTERS, ZXVID_S_COLOURS, ZXVID_S_ROWS,
       ZXVID_S_WRITES, ZXVID_S_TIMING, ZXVID_S_COUNT };
const char *zxvid_section_name(int section);      /* "Cell", "Registers", "Colours",
                                                      "Rows", "Writes", "Timing" */
const char *zxvid_section_key(int section);
/* A section by name or prefix ("cell", "reg", ...); -1 if none. */
int  zxvid_section_from_name(const char *name);

/* d is the debugger the tab adds the Break on writes breakpoint to; NULL
 * makes Break on writes return -1. */
zxvid_tab *zxvid_tab_new(zxdebug *dbg);
void        zxvid_tab_free(zxvid_tab *tab);

/* ---- what to show (they mark the picture stale) ------------------------------------ */
void     zxvid_tab_set_view(zxvid_tab *tab, int view);
int      zxvid_tab_view(const zxvid_tab *tab);
void     zxvid_tab_set_overlays(zxvid_tab *tab, unsigned ovl);
unsigned zxvid_tab_overlays(const zxvid_tab *tab);
/* 1, 2, 3, 4, 6, 8, 12, 16, or 0 for "fit the viewport". */
void     zxvid_tab_set_zoom(zxvid_tab *tab, int zoom);
int      zxvid_tab_zoom(const zxvid_tab *tab);
void     zxvid_tab_set_viewport(zxvid_tab *tab, int wide, int high);
const int *zxvid_zooms(int *count);

/*
 * The scripted-capture variables, read once by zxvid_tab_new:
 *   ZXS_DEBUGGER_VIDEO_VIEW      display bitmap beam attributes charset   (a prefix is enough)
 *   ZXS_DEBUGGER_VIDEO_OVERLAYS  screen,grid,beam,heat,dirty | all | none
 *   ZXS_DEBUGGER_VIDEO_ZOOM      1..16 or fit
 *   ZXS_DEBUGGER_VIDEO_SECTION   cell registers colours rows writes timing   (names, never indexes)
 * Returns the starting section, ZXVID_S_CELL when unset.
 */
int zxvid_tab_env_section(const zxvid_tab *tab);

/* ---- refresh ------------------------------------------------------------------------ */
#define ZXVID_TAB_PICTURE 1u   /* repaint the picture (zxvid_tab_picture) */
#define ZXVID_TAB_TABLES  2u   /* refill the status line and the sections */
#define ZXVID_TAB_OFF     4u   /* no machine: show zxvid_tab_why() instead of a picture */

unsigned zxvid_tab_refresh(zxvid_tab *tab, int force);

/* ---- the picture ------------------------------------------------------------------- */
const uint32_t *zxvid_tab_picture(zxvid_tab *tab, int *wide, int *high);
const char     *zxvid_tab_why(const zxvid_tab *tab);
int             zxvid_tab_effective_zoom(const zxvid_tab *tab);

/* ---- the tables -------------------------------------------------------------------- */
const char *zxvid_tab_status(const zxvid_tab *tab);        /* two lines, '\n' between */

/* Registers: $FE (the border, MIC, EAR), $7FFD (the screen bank, the bank at
 * $C000, the ROM, the lock) and $1FFD on the +2A/+3, the FLASH phase. */
typedef struct {
    const char *name;           /* "$FE", "BORDER", "MIC/EAR", "$7FFD", "SCREEN", "BANK",
                                   "ROM", "LOCK", "$1FFD", "FLASH" */
    int addr;                   /* the register, or -1 for the derived rows */
    uint8_t raw;
    char value[24];             /* "$07" / "bank 7" / "48 BASIC" */
    char meaning[128];
    char last[56];              /* "frame 12 pc $0834" -- the newest write, "never" */
    int age;                    /* refreshes since it last changed */
} zxvid_reg;
#define ZXVID_REG_FADE 12
int zxvid_tab_regs(const zxvid_tab *tab, const zxvid_reg **out);

/* Colours: the 16 (0-7, 8-15 BRIGHT). */
typedef struct {
    int nibble;                 /* the colour, 0-15 */
    const char *name;           /* "red", "bright red" */
    uint32_t fg, bg;            /* 0xFFRRGGBB: the colour itself both */
    long cells;                 /* cells using it as INK or PAPER (the border counts once) */
    int inspected;              /* the inspected cell has it */
} zxvid_swatch;
int zxvid_tab_swatches(const zxvid_tab *tab, const zxvid_swatch **out);

/* Rows: the screen's 24 character rows. */
typedef struct {
    int row;
    int scanline;               /* the frame line its first dot row is drawn on */
    int visible;                /* always 1 */
    uint16_t addr;              /* its first attribute */
    char text[68];              /* its characters as text ('.' for graphics) */
    int writes;                 /* writes into the row this frame so far */
    int last_pc;                /* the newest writer found in the log, -1 none */
    int last_col;
    uint32_t last_frame;
    int beam;                   /* the beam is drawing this row now */
} zxvid_row;
int zxvid_tab_rows(const zxvid_tab *tab, const zxvid_row **out);

/* Writes: the display file / attribute write log, filtered, oldest first. */
#define ZXVID_WRITES_MAX 1000
typedef struct {
    int this_frame;
    int changes_only;
    int colour_only;            /* only the attributes' */
    int inspected_cell;
    int inspected_row;
} zxvid_write_filter;
void zxvid_tab_set_write_filter(zxvid_tab *tab, const zxvid_write_filter *filter);
void zxvid_tab_write_filter(const zxvid_tab *tab, zxvid_write_filter *out);
int  zxvid_tab_writes(const zxvid_tab *tab, const zxdebug_screen_write **out);
/* "frame 12 line 112 pc $0B7F  $5A05 attr row 16 col 5 = $38 (was $07)". */
int  zxvid_write_text(const zxdebug_screen_write *write, char *dst, int dstsz);
void zxvid_tab_clear_writes(zxvid_tab *tab);

int  zxvid_tab_timing(const zxvid_tab *tab, const char *const **lines);
int  zxvid_tab_beam_permille(const zxvid_tab *tab);

/* A section as plain text (the console's `video [section]`). */
int  zxvid_tab_text(zxvid_tab *tab, int section, char *dst, int dstsz);

/* ---- hover, pin ---------------------------------------------------------------------- */
typedef struct {
    int valid;
    int row, col;               /* the cell (0-23, 0-31); for Charset the glyph */
    int glyph;                  /* the Charset view: the glyph's code, else -1 */
    zxdebug_cell cell;         /* the engine's view of the cell */
    int scanline;
    char text[512];             /* ready-made inspector text */
} zxvid_pixel;
int  zxvid_tab_hover(zxvid_tab *tab, int posx, int posy);
void zxvid_tab_pin(zxvid_tab *tab, int posx, int posy);
void zxvid_tab_unpin(zxvid_tab *tab);
void zxvid_tab_pin_cell(zxvid_tab *tab, int row, int col);
const zxvid_pixel *zxvid_tab_pixel(const zxvid_tab *tab);
int  zxvid_tab_marks(const zxvid_tab *tab, int hover[4], int pin[4]);
/* "Break on writes": a write breakpoint on the inspected cell's attribute
 * and display-file bytes. The breakpoint's id, or -1. */
int  zxvid_tab_break_on_cell(zxvid_tab *tab);
int  zxvid_tab_can_break(const zxvid_tab *tab);

#ifdef __cplusplus
}
#endif

#endif
