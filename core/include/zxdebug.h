/*
 * zxdebug -- the debugger contract: a Z80 / ZX Spectrum debugger engine over
 * the core (core/debugger/) behind a C API the four native debugger windows
 * share. The same shape as the OSI, Channel F and Coleco siblings' debug
 * headers, so the windows carry over; this is that engine with the Z80, the
 * ULA's screen and border, the 128K's paging, the AY, the keyboard, the tape,
 * Sinclair BASIC, and the FujiNet card (its window, its pages, SpectraNet's
 * W5100) in the edge connector.
 *
 * Frontends consume ONLY this header (and zxsession.h, which it includes):
 * everything the windows show comes through the calls below.
 *
 * The engine only engages while a window holds it attached: zxdebug_attach()
 * when the window opens -- which also stops the machine, as on every sibling
 * -- and zxdebug_detach() when it closes, which lets the machine run on at
 * full speed with no hook installed. The FujiNet trace is the exception: it
 * records from session start.
 *
 * Calls are safe from the UI thread at any time. Inspection is meant for the
 * stopped state; while running it answers with whatever is current.
 *
 * ---- the machine, in one paragraph ----
 * The Z80 runs at 3.5 MHz (3.5469 on the 128K family) with AF BC DE HL, the
 * alternate set, IX IY SP PC, I and R, interrupt mode 0-2 and IFF1/IFF2. The
 * 48K maps its 16K ROM at $0000 and RAM at $4000-$FFFF (the 16K stops at
 * $7FFF); the screen is $4000-$57FF (the bitmap, rows interleaved by thirds)
 * and $5800-$5AFF (the attributes: INK, PAPER, BRIGHT, FLASH per 8 x 8
 * cell). Port $FE (any even port) writes the border colour, MIC and EAR and
 * reads the keyboard's half-rows (the high byte selects them) and EAR. The
 * 128K family pages a 16K RAM bank (0-7) at $C000, a ROM, and the shadow
 * screen (bank 7) through $7FFD; the +2A/+3 add $1FFD (ROM high bit, special
 * all-RAM paging, the disk motor). The AY is at $FFFD (select) / $BFFD (data).
 * The ULA interrupts the Z80 once a frame (50.08 Hz, 69888 T on the 48K;
 * 70908 T on the 128K family), and slows it down when both want the lower
 * RAM (contention). The FujiNet card holds the ROM off and answers
 * $0000-$3FFF itself while its window is in: four 4K slots of its own pages
 * (its ROM, CONFIG, the W5100, its mailbox, a staged cartridge, its RAM),
 * paged in by M1 traps (RST 8, the NMI, $3FF8-$3FFF) and out after $007C.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef ZXDEBUG_H
#define ZXDEBUG_H

#include <stddef.h>
#include <stdint.h>

#include "zxsession.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Lazily created; lives as long as the session. */
zxdebug *zxdebug_get(zxsession *s);

/* ---- attach / stop / go ---------------------------------------------------- */
/* Engage the engine and stop at the next instruction. Idempotent. */
void zxdebug_attach(zxdebug *d);
/* Disengage and let the machine run. Breakpoints are kept for the next
 * attach. */
void zxdebug_detach(zxdebug *d);
int  zxdebug_is_attached(zxdebug *d);

int  zxdebug_is_stopped(zxdebug *d);
void zxdebug_stop(zxdebug *d);         /* break at the next instruction */
void zxdebug_resume(zxdebug *d);       /* "run" */
/* Why the machine last stopped ("stopped at $1234", "breakpoint: exec $0556",
 * "wrote $5C3A = $FF (was $00) at $12A2", "in $FE = $BF at $028E", "out $7FFD
 * = $10 at $0100", "BASIC line 20", "step at $0002", "frame at $0038", ...)
 * and the PC the machine stopped at, -1 if none or running. A write names its
 * writer (the instruction before the stop) and the value it replaced; a
 * reason without an address of its own ends " at $xxxx" (the PC).
 * zxdebug_is_stopped() turns true only once the reason of that stop is
 * recorded. Writes at most dstsz-1 bytes; returns the length. */
int  zxdebug_stop_reason(zxdebug *d, char *dst, int dstsz, int *address);
/* Bumped by every stop (pause, breakpoint, step), after its reason is
 * recorded and before zxdebug_is_stopped() turns true; frontends recentre
 * their views on the PC when it changes. */
uint64_t zxdebug_stop_serial(zxdebug *d);
/* Bumped whenever a command ran or the machine stopped/resumed or something
 * was edited, so a window knows when to refresh. */
unsigned zxdebug_generation(zxdebug *d);

/* ---- the prompt ------------------------------------------------------------ */
/* Run one command; "help" lists them: step [n], over, out, frame [n],
 * scanline [n], run, stop, runto <addr>, break <addr>[-<end>] [cond],
 * bpr/bpw/bpa <addr>[-<end>] [cond] (data reads, writes, either), bpin/bpout
 * <port>[-<end>] [cond], bline <n> (a BASIC line), delete <id|addr>,
 * enable/disable <id>, clear, breaks, print <expr>, regs, set <reg> <expr>,
 * mem <space> <addr> [len] (cpu, ram, rom, card), poke <space> <addr>
 * <val...>, stack, video [section], screen, keys, ay, tape, card, w5100,
 * basic [vars], label <addr> <name>, labels [file], disasm [addr] [n], trace
 * [on|off|clear|n], watch [[space] expr|low-high], unwatch <n|all>, find
 * [space] [hex] <bytes> | find [space] text <string>, save <kind> <file>.
 * Expressions: numbers ($5C3A, 0x5C3A, 5C3Ah, 23610, %1010, o17 octal),
 * registers (a f b c d e h l af bc de hl ix iy sp pc i r, af' bc' de' hl',
 * the flags s z h pv n cf), [addr] a CPU byte (no side effects), w[addr] a
 * little-endian word, cpu[] ram[] rom[] card[] the four spaces, labels and
 * the system variables by name (PPC, NEWPPC, ERR_SP, PROG, VARS, E_LINE,
 * FRAMES, ...), tstates line frame, in a breakpoint condition `value`, `addr`
 * and `old` (the value before a write; the same as `value` for a read or an
 * execute); C operators with C precedence. Output text into dst; returns its
 * length. */
int  zxdebug_command(zxdebug *d, const char *command, char *dst, int dstsz);
/* Completions for a prefix (commands, registers, system variables and
 * labels), one per line. Returns the count. */
int  zxdebug_completions(zxdebug *d, const char *prefix, char *dst, int dstsz);

/* ---- stepping shortcuts (the toolbar) -------------------------------------- */
/* All of these act only while stopped. */
void zxdebug_step(zxdebug *d);          /* F7: one instruction */
/* F8: over a CALL, RST, or a repeating block instruction (LDIR, OTIR, ...):
 * run until the instruction after it is reached with SP back where it was;
 * any other instruction is a plain step. */
void zxdebug_step_over(zxdebug *d);
/* Shift+F8: until the routine returns: a RET/RETI/RETN that takes SP above
 * where it was when out began. */
void zxdebug_step_out(zxdebug *d);
void zxdebug_scanline(zxdebug *d, int n);   /* until the beam has moved n lines */
void zxdebug_frame(zxdebug *d, int n);      /* until n more frames are complete */
/* Run until PC == addr. */
void zxdebug_run_to(zxdebug *d, uint16_t addr);

/* ---- CPU --------------------------------------------------------------------- */
typedef struct {
    int pc;                 /* the instruction about to run */
    uint16_t sp, af, bc, de, hl, ix, iy;
    uint16_t af_, bc_, de_, hl_;      /* the alternate set */
    uint8_t i, r;
    int im;                 /* interrupt mode 0-2 */
    int iff1, iff2;
    int halted;
    int sf, zf, yf, hf, xf, pf, nf, cf;   /* F decoded (S Z 5 H 3 P/V N C) */
    uint16_t stack[8];      /* the words at SP, SP+2 ...: what a RET pulls first */
    int stack_n;
    uint64_t tstates;       /* T-states since power-on */
    uint64_t instructions;
    uint32_t frame_tstates; /* T-states into this frame */
    int vpos, hpos;         /* the beam: the line (0-311 or 310), the T-state in it */
    uint32_t frame;
    uint32_t cpu_hz;        /* 3500000 or 3546900 */
    int machine;            /* ZX_MACHINE_* */
    int in_reset;           /* the FujiNet card holds /RESET */
} zxdebug_cpu;
void zxdebug_cpu_get(zxdebug *d, zxdebug_cpu *out);
/* Registers for zxdebug_cpu_set() and the prompt's `set`. */
typedef enum {
    ZX_REG_A = 0, ZX_REG_F, ZX_REG_BC, ZX_REG_DE, ZX_REG_HL, ZX_REG_IX, ZX_REG_IY,
    ZX_REG_SP, ZX_REG_PC, ZX_REG_AF_, ZX_REG_BC_, ZX_REG_DE_, ZX_REG_HL_,
    ZX_REG_I, ZX_REG_R, ZX_REG_IM, ZX_REG_IFF1, ZX_REG_IFF2,
    ZX_REG_SF, ZX_REG_ZF, ZX_REG_HF, ZX_REG_PF, ZX_REG_NF, ZX_REG_CF,
    ZX_REG_COUNT
} zxdebug_reg;
const char *zxdebug_reg_name(int reg);           /* "A", "F", "BC", ..., "AF'", "S", ... */
/* Only while stopped. */
void zxdebug_cpu_set(zxdebug *d, int reg, int value);

/* ---- memory ------------------------------------------------------------------- */
/* The four address spaces. Reads have no side effects (no contention, no
 * port, the card's mailbox reads as memory). */
typedef enum {
    ZX_SPACE_CPU = 0,     /* the CPU's view, $0000-$FFFF, as a read would see it now */
    ZX_SPACE_RAM,         /* every RAM bank, bank n at n * $4000 (48K: banks 5, 2, 0
                             at $4000, $8000, $C000 of the CPU view; 16K: bank 5) */
    ZX_SPACE_ROM,         /* every ROM, ROM n at n * $4000 (1, 2 or 4 of them) */
    ZX_SPACE_CARD         /* the FujiNet card's pages, page n at n * $1000 (256 pages:
                             its ROM 00-1F, CONFIG 20-2F, W5100 40, mailbox 48,
                             stage 50-53, RAM C0-DF; the rest read $FF) */
} zxdebug_space;
const char *zxdebug_space_name(int space);       /* "CPU", "RAM banks", "ROMs", "Card pages" */
int  zxdebug_space_size(zxdebug *d, int space);
/* Fill dst with n bytes from addr; returns n, or 0 when the machine is not
 * running. Addresses past a space's end read $FF. */
int  zxdebug_read(zxdebug *d, int space, uint32_t addr, uint8_t *dst, int n);
/* A debugger edit: RAM (CPU space above the ROM, the RAM space) and the card's
 * RAM pages; ROM is not writable (ignored). */
void zxdebug_write(zxdebug *d, int space, uint32_t addr, uint8_t value);

/* ---- disassembly -------------------------------------------------------------- */
typedef struct {
    uint16_t address;
    int is_pc;
    int has_breakpoint;      /* an enabled execute breakpoint covers it */
    int bp_disabled;         /* only a disabled one does (the grey dot) */
    int length;              /* 1-4 */
    char bytes[16];          /* "CD 56 05" */
    char label[48];
    char disasm[64];         /* "CALL  $0556" */
    char comment[64];        /* a target's label, "card window" */
} zxdebug_line;
/* Up to `max` lines starting at `addr`. Returns the count; *pc_line is the
 * index of the PC's line in `out`, -1 when not among them. */
int  zxdebug_disassemble(zxdebug *d, uint16_t addr, zxdebug_line *out,
                         int max, int *pc_line);
/* The address `rows` disassembly rows before (negative) or after `addr` --
 * for scrolling, and for "Follow PC" (PC a third of the way down). Backwards
 * is a best guess. */
int  zxdebug_row_address(zxdebug *d, uint16_t addr, int rows);
/* Address of a label, or -1. Label of an address into dst (may be empty). */
int  zxdebug_label_address(zxdebug *d, const char *label);
int  zxdebug_address_label(zxdebug *d, uint16_t addr, char *dst, int dstsz);
int  zxdebug_set_label(zxdebug *d, uint16_t addr, const char *label);
/* Load a symbol file: a z88dk .map ("name = $ADDR ; ..."), an sjasmplus or
 * pasmo symbol list ("name: EQU 0x1234", "name EQU 1234H"), or a plain "AAAA
 * name" list. Built-in labels: the 48 BASIC ROM's routines (START $0000,
 * ERROR-1 $0008, PRINT-A-1 $0010, MASK-INT $0038, RESET $0066, KEY-SCAN
 * $028E, BEEPER $03B5, SA-BYTES $04C2, LD-BYTES $0556, CHAN-OPEN $1601, ...),
 * the system variables (KSTATE $5C00 ... UDG $5C7B, PPC $5C45, P_RAMT $5CB4),
 * the screen (SCREEN $4000, ATTRS $5800) and the FujiNet card's entry points
 * and ports (CARD_ENTRY $3FF8, PAGE_A $283B, PAGE_B $293B, CONTROL $2A3B,
 * PRINTER $2C3B; SpectraNet's $003B-$033B). Message into msg; returns labels
 * loaded or -1. */
int  zxdebug_load_symbols(zxdebug *d, const char *path, char *msg, int msgsz);

/* ---- video: the ULA --------------------------------------------------------------
 *
 * The ULA draws 256 x 192 dots from the display file and colours each 8 x 8
 * cell from its attribute (INK 0-7, PAPER 0-7, BRIGHT, FLASH: ink and paper
 * swap every 16 frames) inside a border of the colour last written to port
 * $FE. The 128K family shows bank 5's or bank 7's screen ($7FFD bit 3). The
 * picture is drawn line by line as the beam passes (224 T a line on the 48K,
 * 228 on the 128K; 312 or 311 lines), so a write shows from the beam on.
 *
 * Every view is an XRGB image; `scale` multiplies it (1 and up). */

#define ZXDEBUG_FRAME_W 320
#define ZXDEBUG_FRAME_H 240

typedef struct {
    int border;               /* the colour last written to $FE bits 0-2 */
    int mic, ear;             /* $FE bits 3 and 4 as last written */
    int screen_bank;          /* 5 or 7 */
    int flash_phase;          /* FLASH cells show swapped */
    int line, lines;          /* the beam line now, and lines a frame */
    int tstate_in_line, tstates_per_line;
    uint32_t tstates_per_frame;
    int first_screen_line;    /* the line the screen's first row is drawn on */
    uint32_t frame;
    uint32_t writes_frame;    /* display file / attribute writes this frame so far */
    uint32_t writes_last;     /* ... and in the last whole one */
} zxdebug_video;
void zxdebug_video_get(zxdebug *d, zxdebug_video *out);

/* The 16 colours (0-7, 8-15 BRIGHT), as the display draws them. */
uint32_t zxdebug_color_rgb(int index);
const char *zxdebug_color_name(int index);        /* "black", ..., "bright white" */

typedef enum {
    ZXDEBUG_VIEW_FRAME = 0,   /* the last finished frame, border and all (what the
                                 display shows) */
    ZXDEBUG_VIEW_BITMAP,      /* the display file alone, ink white on paper black */
    ZXDEBUG_VIEW_BEAM,        /* the frame as the beam draws it: lines above the beam
                                 this frame, the rest from the last frame, dimmed */
    ZXDEBUG_VIEW_ATTRS,       /* the attributes as ink-on-paper swatches, a cell each */
    ZXDEBUG_VIEW_CHARSET      /* the font CHARS points at, and the UDGs, 16 x 8 */
} zxdebug_view_kind;
/* Overlays, drawn on the picture before it is scaled. */
#define ZXDEBUG_F_SCREEN   0x001u    /* the 256 x 192 screen's outline */
#define ZXDEBUG_F_GRID     0x002u    /* cell borders */
#define ZXDEBUG_F_BEAM     0x008u    /* the beam's line */
#define ZXDEBUG_F_HEAT     0x020u    /* cells written this frame, brighter the more */
#define ZXDEBUG_F_DIRTY    0x040u    /* cells that changed since the last frame */
#define ZXDEBUG_VIEW_MAX_W 320
#define ZXDEBUG_VIEW_MAX_H 320
#define ZXDEBUG_VIEW_MAX_PIXELS (ZXDEBUG_VIEW_MAX_W * ZXDEBUG_VIEW_MAX_H)
/* A view as an XRGB image; ends with the pixel size in *w,*h (dst NULL asks
 * for the size only). Size dst by ZXDEBUG_VIEW_MAX_PIXELS * scale * scale.
 * Returns 1 when drawn. */
int  zxdebug_video_view(zxdebug *d, int view, unsigned flags, int scale,
                        uint32_t *dst, size_t cap, int *w, int *h);
/* The screen cell under pixel (x, y) of a view drawn at `scale`, or -1 (not
 * on a cell). For CHARSET, row and col are the glyph's (code = 32 + row * 16 +
 * col, UDGs from row 6). */
int  zxdebug_video_hit(zxdebug *d, int view, int x, int y, int scale, int *row, int *col);

/* One 8 x 8 cell, for the hover and pin readout. */
typedef struct {
    int row, col;             /* 0-23, 0-31 */
    uint16_t addr;            /* its attribute: $5800 + row * 32 + col */
    uint16_t bitmap_addr;     /* its first display-file byte (the next 7 are +$100 each) */
    int visible;              /* always 1 (the whole screen shows) */
    uint8_t code;             /* the attribute byte */
    int color;                /* INK + 8 * BRIGHT */
    int paper;                /* PAPER + 8 * BRIGHT */
    int flash;
    uint8_t glyph[8];         /* its 8 display-file bytes */
    int text;                 /* the character it reads as (the 48 BASIC font or
                                 CONFIG's), -1 none */
    uint32_t fg, bg;          /* how it is drawn now */
    uint32_t writes;          /* writes that hit it since the engine attached */
    int last_pc;              /* the last writer's PC, -1 if never written */
    uint32_t last_frame;
    int last_line;
    uint64_t last_cycle;
    int last_old;             /* the value before that write */
} zxdebug_cell;
int  zxdebug_cell_get(zxdebug *d, int row, int col, zxdebug_cell *out);

/* The screen write log: every write to the display file or the attributes of
 * the screen shown, while attached, newest last. */
typedef struct {
    uint64_t cycle;           /* T-states since power-on */
    uint32_t frame;
    int line;
    uint16_t pc;
    uint16_t addr;            /* $4000-$5AFF */
    uint8_t value, old;
} zxdebug_screen_write;
typedef struct {
    uint16_t low, high;       /* inclusive; $4000, $5AFF for all */
    int changes_only;         /* only writes that changed the byte */
    int this_frame;           /* only this frame's */
} zxdebug_screen_filter;
int  zxdebug_screen_writes(zxdebug *d, const zxdebug_screen_filter *filter,
                           zxdebug_screen_write *out, int max);
void zxdebug_screen_writes_clear(zxdebug *d);

/* ---- the keyboard, sound, paging, the tape ---------------------------------------- */
typedef struct {
    int machine;
    uint8_t matrix[8];        /* keys down per half-row (bit k = key k down) */
    uint8_t last_fe_high;     /* the high byte of the last keyboard read */
    uint8_t port_fe;          /* $FE as last written */
    /* paging (the 128K family) */
    uint8_t port_7ffd, port_1ffd;
    int ram_bank;             /* the bank at $C000 */
    int rom;                  /* the ROM in place (0-3) */
    int paging_locked;        /* $7FFD bit 5 */
    int special_paging;       /* +2A/+3: all RAM */
    int disk_motor;           /* +3 */
    /* the AY (128K family) */
    int has_ay;
    uint8_t ay_select;
    uint8_t ay[16];
    int ay_tone_hz[3];        /* the three channels' tone, 0 when off */
    int ay_noise_hz;
    /* the beeper */
    int beeper;               /* $FE bit 4 now */
    uint64_t audio_samples;   /* produced since power-on */
    /* the tape */
    int tape_loaded, tape_playing;
    int tape_block, tape_blocks;
    int tape_traps, fastload;
    /* the joysticks as the machine sees them */
    uint8_t kempston;         /* the card's (or FUSE's) Kempston port: 000FUDLR */
    int joy_type[2];          /* zx_joytype */
} zxdebug_io;
void zxdebug_io_get(zxdebug *d, zxdebug_io *out);

/* Port accesses while attached ($FE, $7FFD, $1FFD, the AY's, the card's,
 * Kempston, $FB), oldest first. */
typedef struct {
    uint64_t cycle;
    uint32_t frame;
    uint16_t pc;
    uint16_t port;
    uint8_t value;
    uint8_t is_write;
} zxdebug_io_event;
int  zxdebug_io_events(zxdebug *d, zxdebug_io_event *out, int max);
void zxdebug_io_events_clear(zxdebug *d);

/* ---- the FujiNet card ------------------------------------------------------------ */
typedef struct {
    int present;
    int link_up;
    int mode;                 /* zx_card_mode as it runs (a cartridge counts as FujiNet) */
    int cartridge;            /* a staged cartridge is the ROM */
    int paged;                /* its window is in (the ROM held off) */
    int all_ram;              /* +2A/+3 special paging: it stays off the bus */
    int model;                /* what it thinks the machine is: 1 48K, 2 128K, 3 +3 */
    uint8_t slot_page[4];     /* the page in each 4K slot of the window */
    uint8_t settings;         /* ZX_CARD_SET_* in force */
    int nmi_pending;          /* its NMI is up (the menu, or SpectraNet's trap) */
    int rst8_on, zxprinter_on, kempston_on;
    uint8_t joystick;         /* the DE9's bits */
    int basic48;              /* 48 BASIC is the ROM in place (RST 8 traps) */
    /* the mailbox */
    uint8_t ackseq, status, err, boot_state, boot_pct;
    /* SpectraNet (mode SPECTRANET) */
    int sn_trap_on;
    uint16_t sn_trap_addr;
    uint8_t sn_sock_sr[4];    /* each W5100 socket's status register */
    uint16_t sn_sock_port[4];
    uint16_t sn_sock_rx[4];   /* bytes received waiting */
} zxdebug_card;
void zxdebug_card_get(zxdebug *d, zxdebug_card *out);
/* One line: "FujiNet card: FujiNet, window in (slots 00 01 20 48), link up". */
int  zxdebug_card_info(zxdebug *d, char *dst, int dstsz);

/* ---- FujiNet: the card's socket, as FujiBus packets ------------------------------ */
typedef struct {
    uint64_t serial;
    int      to_host;       /* 1: FujiNet -> Spectrum, 0: Spectrum -> FujiNet */
    int      device, command, length;   /* from the FujiBus header, -1 if short */
    int      nbytes;
    uint8_t  data[64];      /* the decoded packet's first bytes */
    char     text[96];      /* "ZX -> FujiNet 70 F4 READ HOST SLOTS (6 bytes)" */
    uint32_t repeat;        /* the same exchange back to back, shown "xN" */
} zxdebug_fuji_packet;
/* Recorded from session start, attached or not. The newest `max`, oldest
 * first; returns the count. */
int  zxdebug_fujinet_trace(zxdebug *d, zxdebug_fuji_packet *out, int max);
void zxdebug_fujinet_trace_clear(zxdebug *d);
/* The card's link, mailbox and SpectraNet sockets, as text lines. */
int  zxdebug_fujinet_state(zxdebug *d, char *dst, int dstsz);

/* ---- Sinclair BASIC (the BASIC tab) ------------------------------------------------
 * The program in memory (PROG to VARS) as listed text, keywords spelled out,
 * the line the interpreter is on (PPC) and the statement (SUBPPC), and the
 * variables. 48 BASIC's layout; the 128 and +3 BASIC keep theirs the same. */
typedef struct {
    int number;               /* the line number */
    uint16_t addr;            /* where the line starts (its number's first byte) */
    int length;               /* the line's length after its 4-byte header */
    int current;              /* the line PPC names */
    char text[512];           /* "10 PRINT \"HELLO\": GO TO 10" */
} zxdebug_basic_line;
/* Up to `max` lines from the first; returns the count. *current is the index
 * of the current line, -1 none; *total the program's line count. */
int  zxdebug_basic_list(zxdebug *d, zxdebug_basic_line *out, int max, int *current, int *total);
/* PPC, SUBPPC, and whether a program is running (ERR_NR / the editor). */
void zxdebug_basic_position(zxdebug *d, int *line, int *statement, int *running);
/* The variables as text lines ("A = 3", "A$ = \"HI\"", "B(10) array"). */
int  zxdebug_basic_vars(zxdebug *d, char *dst, int dstsz);
/* Stop when the interpreter reaches line n (any statement): a breakpoint like
 * the others (zxdebug_breakpoint_list shows it as type BASIC). Returns its id. */
int  zxdebug_basic_break_line(zxdebug *d, int line);

/* ---- breakpoints -------------------------------------------------------------- */
typedef enum {
    ZXDEBUG_BP_EXEC = 1,     /* the instruction at the address is about to run */
    ZXDEBUG_BP_READ = 2,     /* a data read (not an opcode fetch) */
    ZXDEBUG_BP_WRITE = 4,    /* a write */
    ZXDEBUG_BP_ACCESS = 6,   /* read or write as one entry */
    ZXDEBUG_BP_PORT_IN = 8,  /* an IN from a port in the range */
    ZXDEBUG_BP_PORT_OUT = 16,/* an OUT to it */
    ZXDEBUG_BP_BASIC = 32    /* a BASIC line (start = end = the line number) */
} zxdebug_bp_type;
typedef struct {
    int id;
    int type;                /* one zxdebug_bp_type */
    uint16_t start, end;     /* CPU addresses, ports, or the BASIC line */
    int enabled;
    unsigned hits;
    char condition[128];
} zxdebug_breakpoint;
/* Execute breakpoint at addr: added if absent, removed if present. Returns
 * 1 when one is now set. */
int  zxdebug_breakpoint_toggle(zxdebug *d, uint16_t addr);
int  zxdebug_breakpoint_check(zxdebug *d, uint16_t addr);
/* Returns the new id, or -1 if the condition does not parse or the type is
 * invalid. */
int  zxdebug_breakpoint_add(zxdebug *d, int type, uint16_t start, uint16_t end,
                            const char *condition);
void zxdebug_breakpoint_remove(zxdebug *d, int id);
void zxdebug_breakpoint_enable(zxdebug *d, int id, int enabled);
int  zxdebug_breakpoint_list(zxdebug *d, zxdebug_breakpoint *out, int max);
void zxdebug_breakpoint_clear(zxdebug *d);
void zxdebug_breakpoint_clear_hits(zxdebug *d);

/* ---- symbols (built-ins and loaded, for a Symbols tab) ------------------------- */
#define ZXDEBUG_SYM_ANY  (-1)
int  zxdebug_symbols_count(zxdebug *d);
int  zxdebug_symbols_get(zxdebug *d, int index, uint16_t *addr, char *name, int namesz,
                         int *bank);
int  zxdebug_symbols_filter(zxdebug *d, const char *text, int *out, int max);
void zxdebug_clear_symbols(zxdebug *d);

/* ---- the trace ring ----------------------------------------------------------- */
typedef struct {
    uint16_t pc;
    uint16_t af, bc, de, hl, ix, iy, sp;
    uint8_t len, bytes[4];
    uint64_t cycles;
    int16_t vpos, hpos;
    uint32_t frame;
    uint8_t card_paged;      /* the card's window was in */
} zxdebug_trace;
/* The ring keeps the newest 65536; it is allocated on the first enable, has
 * its own lock (a reader never waits for a frame) and records nothing while
 * the machine is parked or held in reset. */
void zxdebug_trace_enable(zxdebug *d, int on);
int  zxdebug_trace_enabled(zxdebug *d);
/* Newest first; returns entries copied. */
int  zxdebug_trace_read(zxdebug *d, zxdebug_trace *out, int max);
void zxdebug_trace_clear(zxdebug *d);
int  zxdebug_trace_count(zxdebug *d);
/* "0556  DD 21 00 00  LD    IX,$0000   AF=FF44 BC=0011 DE=0000 HL=5CCB SP=FF4A".
 * Returns the length. */
int  zxdebug_trace_format(const zxdebug_trace *t, char *dst, int dstsz);
enum { ZXDEBUG_TRACE_ALL = 0, ZXDEBUG_TRACE_BRANCHES, ZXDEBUG_TRACE_RANGE };
/* 1 if the entry passes the filter (BRANCHES: jumps, calls, returns, RST,
 * DJNZ; RANGE: pc in low..high). */
int  zxdebug_trace_match(const zxdebug_trace *t, int filter, uint16_t low, uint16_t high);

/* ---- memory search and the memory map ----------------------------------------- */
#define ZXDEBUG_SEARCH_NOCASE 1
int  zxdebug_search(zxdebug *d, int space, const uint8_t *pat, int patlen, uint8_t mask,
                    int flags, uint32_t from, uint32_t to, uint32_t *out, int max);
int  zxdebug_search_next(zxdebug *d, int space, const uint8_t *pat, int patlen, uint8_t mask,
                         int flags, uint32_t from, int backward, uint32_t *found);

typedef struct {
    uint16_t low, high;
    int readable, writable;
    char name[48];
} zxdebug_region;
/* Ordered, gap-free regions covering $0000-$FFFF as mapped now ("ROM 0 (128
 * editor)", "FujiNet card: page 00 (its ROM)", "screen (bitmap)", "screen
 * (attributes)", "system variables", "RAM bank 5", "RAM bank 2", "RAM bank 0"
 * ...). Returns the count (under 32). */
int  zxdebug_memory_map(zxdebug *d, zxdebug_region *out, int max);

/* ---- files -------------------------------------------------------------------- */
/* Save with the path a native file picker supplied. kind: "dis" ($0000-$FFFF
 * as code), "mem" (the 64K CPU view), "ram" (every RAM bank), "scr" (the
 * 6912-byte screen, a .scr), "screen" (the frame as a PPM), "text" (the
 * screen as text), "basic" (the BASIC listing), "regs" (CPU, video, I/O and
 * card state as text). Message into msg; returns 0 or -1. */
int  zxdebug_save(zxdebug *d, const char *kind, const char *path, char *msg, int msgsz);

#ifdef __cplusplus
}
#endif

#endif /* ZXDEBUG_H */
