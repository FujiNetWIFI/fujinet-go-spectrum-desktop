/*
 * debug_test -- the debugger contract (core/include/zxdebug.h) against a
 * running 48K: attach stops it, the registers and their edits, every step
 * kind (over a CALL, out by RET), disassembly with labels, breakpoints of
 * every class (exec, read, write with `old`, port in and out, a BASIC line)
 * with conditions, stop reasons, run to, frame and scanline, the trace ring,
 * the I/O log, the screen write log and the cell readout, the video views,
 * BASIC's listing, symbols (built-ins and loaded files), the memory map,
 * search, the prompt and its completion, and detach.
 *
 * The machine is the host's (core/zx/host.h) with no card; a little program
 * is written into RAM at $8000 through the engine, and a BASIC program is
 * typed in through the host's keyboard.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#include "debugger_internal.h"
#include "host.h"
#include "zxmemtools.h"
#include "zxvidtab.h"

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

static void sleep_ms(int ms)
{
    struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000L };
    nanosleep(&t, NULL);
}

static int wait_stop(uint64_t before, int ms)
{
    for (int waited = 0; waited < ms; waited += 5)
    {
        if (zxdebug_stop_serial(dbg) != before && zxdebug_is_stopped(dbg))
            return 1;
        sleep_ms(5);
    }
    return 0;
}

static const char *why(void)
{
    static char buf[200];
    zxdebug_stop_reason(dbg, buf, sizeof buf, NULL);
    return buf;
}

static zxdebug_cpu cpu(void)
{
    zxdebug_cpu c;
    zxdebug_cpu_get(dbg, &c);
    return c;
}

static void poke(uint16_t addr, const uint8_t *bytes, int n)
{
    for (int i = 0; i < n; i++)
        zxdebug_write(dbg, ZX_SPACE_CPU, (uint32_t)(addr + i), bytes[i]);
}

static uint8_t peek(uint16_t addr)
{
    uint8_t v = 0;
    zxdebug_read(dbg, ZX_SPACE_CPU, addr, &v, 1);
    return v;
}

static void set_pc(int pc)
{
    zxdebug_cpu_set(dbg, ZX_REG_PC, pc);
}

/* Act, then wait for the stop the action leads to. */
#define STOPS(action, ms) ({ const uint64_t _b = zxdebug_stop_serial(dbg); action; wait_stop(_b, ms); })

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
    printf("never saw \"%s\"; the screen:\n%s\n", want, text);
    return 0;
}

/* $8000: a write, a CALL to a DJNZ loop, a read, OUT and IN on $FE, a spin;
 * $8030: a screen write and a spin. */
static const uint8_t k_prog[] = {
    0x3E, 0x41,             /* 8000 LD A,$41 */
    0x32, 0x00, 0x90,       /* 8002 LD ($9000),A */
    0x06, 0x03,             /* 8005 LD B,3 */
    0xCD, 0x20, 0x80,       /* 8007 CALL $8020 */
    0x3A, 0x00, 0x90,       /* 800A LD A,($9000) */
    0xD3, 0xFE,             /* 800D OUT ($FE),A */
    0xDB, 0xFE,             /* 800F IN A,($FE) */
    0x18, 0xFE,             /* 8011 JR $8011 */
};
static const uint8_t k_sub[] = {
    0x10, 0xFE,             /* 8020 DJNZ $8020 */
    0x00,                   /* 8022 NOP */
    0xC9,                   /* 8023 RET */
};
static const uint8_t k_scr[] = {
    0x3E, 0xFF,             /* 8030 LD A,$FF */
    0x32, 0x00, 0x40,       /* 8032 LD ($4000),A */
    0x18, 0xFE,             /* 8035 JR $8035 */
};

/* A key's tap code: row << 3 | bit. */
#define K(r, b) (uint8_t)(((r) << 3) | (b))
static void type_keys(const uint8_t *keys, int n)
{
    zx_tap_t taps[64];
    for (int i = 0; i < n && i < 64; i++)
    {
        taps[i].keys[0] = keys[i];
        taps[i].keys[1] = taps[i].keys[2] = 0xFF;
        taps[i].gap = (i + 1 < n && keys[i + 1] == keys[i]) ? 8 : 3;
    }
    zx_host_type(taps, n);
    for (int i = 0; i < 400 && zx_host_type_pending(); i++)
        sleep_ms(10);
}

static void write_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    if (f)
    {
        fputs(text, f);
        fclose(f);
    }
}

int main(void)
{
    zx_host_opts_t o;
    char out[16384];

    memset(&o, 0, sizeof o);
    o.machine = ZXH_MACHINE_48K;
    o.tape_traps = true;
    o.joy[0] = ZXH_JOY_KEMPSTON;
    if (zx_host_start(&o) != 0)
    {
        printf("FAIL the host did not start: %s\n", zx_host_last_error());
        return 1;
    }
    CHECK(wait_text("1982 Sinclair Research Ltd", 30), "the 48K booted");

    dbg = zxdebug_create();

    /* ---- attach stops it ---- */
    CHECK(STOPS(zxdebug_attach(dbg), 3000), "attach stops the machine");
    {
        /* the Display view shows the screen at once, before a frame passes:
         * the copyright line's ink is somewhere in the bottom row */
        static uint32_t px[ZXDEBUG_VIEW_MAX_PIXELS];
        int w, h, ink = 0;
        zxdebug_video_view(dbg, ZXDEBUG_VIEW_FRAME, 0, 1, px, ZXDEBUG_VIEW_MAX_PIXELS, &w, &h);
        for (int y = 24 + 184; y < 24 + 192; y++)
            for (int x = 32; x < 32 + 256; x++)
                ink += (px[y * w + x] & 0xFFFFFF) == 0;
        CHECK(ink > 50, "the Display view has the copyright line at attach (%d ink dots)", ink);
    }
    CHECK(strstr(why(), "stopped") != NULL, "reason: %s", why());
    CHECK(zxdebug_is_attached(dbg), "attached");
    const zxdebug_cpu rom = cpu();        /* where 48 BASIC was: put back before typing */

    poke(0x8000, k_prog, sizeof k_prog);
    poke(0x8020, k_sub, sizeof k_sub);
    poke(0x8030, k_scr, sizeof k_scr);
    zxdebug_write(dbg, ZX_SPACE_CPU, 0x9000, 0x00);
    CHECK(peek(0x8000) == 0x3E && peek(0x8023) == 0xC9, "the program is in RAM");
    zxdebug_write(dbg, ZX_SPACE_CPU, 0x0000, 0x00);
    CHECK(peek(0x0000) == 0xF3, "ROM is not writable (DI stays)");
    zxdebug_cpu_set(dbg, ZX_REG_IFF1, 0);
    zxdebug_cpu_set(dbg, ZX_REG_IFF2, 0);
    set_pc(0x8000);
    CHECK(cpu().pc == 0x8000 && cpu().iff1 == 0, "PC and IFF1 set");

    /* ---- disassembly ---- */
    {
        zxdebug_line l[4];
        int pcl;
        const int n = zxdebug_disassemble(dbg, 0x8000, l, 4, &pcl);
        CHECK(n == 4 && pcl == 0, "disassembled %d lines, PC on %d", n, pcl);
        CHECK(strstr(l[0].disasm, "LD") && strstr(l[0].disasm, "A,$41") && l[0].length == 2,
              "line 0: '%s' (%d)", l[0].disasm, l[0].length);
        CHECK(l[3].address == 0x8007 && strstr(l[3].disasm, "CALL"), "line 3: %04X '%s'",
              l[3].address, l[3].disasm);
        CHECK(zxdebug_disassemble(dbg, 0x0556, l, 1, &pcl) == 1 && !strcmp(l[0].label, "LD_BYTES"),
              "label at $0556: '%s'", l[0].label);
        CHECK(zxdebug_row_address(dbg, 0x8007, -3) == 0x8000, "three rows back from $8007: %04X",
              zxdebug_row_address(dbg, 0x8007, -3));
    }

    /* ---- stepping ---- */
    CHECK(STOPS(zxdebug_step(dbg), 2000) && cpu().pc == 0x8002, "step to $8002: %04X", cpu().pc);
    CHECK(strstr(why(), "step") != NULL, "reason: %s", why());
    CHECK(STOPS(zxdebug_step(dbg), 2000) && peek(0x9000) == 0x41, "the store landed");
    CHECK(STOPS(zxdebug_step(dbg), 2000) && cpu().pc == 0x8007, "at the CALL: %04X", cpu().pc);
    CHECK(STOPS(zxdebug_step_over(dbg), 3000) && cpu().pc == 0x800A, "over the CALL: %04X",
          cpu().pc);
    CHECK((cpu().bc >> 8) == 0, "the DJNZ loop ran: B=%02X", cpu().bc >> 8);
    set_pc(0x8007);
    zxdebug_cpu_set(dbg, ZX_REG_BC, 0x0300);
    CHECK(STOPS(zxdebug_step(dbg), 2000) && cpu().pc == 0x8020, "into the CALL: %04X", cpu().pc);
    CHECK(STOPS(zxdebug_step_out(dbg), 3000) && cpu().pc == 0x800A, "out by RET: %04X", cpu().pc);
    set_pc(0x8000);
    CHECK(STOPS(zxdebug_run_to(dbg, 0x8005), 3000) && cpu().pc == 0x8005 &&
              strstr(why(), "run to") != NULL, "run to $8005: %04X %s", cpu().pc, why());

    /* ---- breakpoints ---- */
    {
        zxdebug_breakpoint list[8];
        const int id = zxdebug_breakpoint_add(dbg, ZXDEBUG_BP_EXEC, 0x800D, 0x800D, NULL);
        CHECK(id > 0 && zxdebug_breakpoint_check(dbg, 0x800D), "exec breakpoint");
        set_pc(0x8000);
        CHECK(STOPS(zxdebug_resume(dbg), 3000) && cpu().pc == 0x800D, "hit at $800D: %04X", cpu().pc);
        CHECK(strstr(why(), "breakpoint: exec $800D") != NULL, "reason: %s", why());
        CHECK(zxdebug_breakpoint_list(dbg, list, 8) == 1 && list[0].hits == 1, "one hit");
        zxdebug_breakpoint_remove(dbg, id);
        CHECK(!zxdebug_breakpoint_check(dbg, 0x800D), "removed");
        CHECK(zxdebug_breakpoint_toggle(dbg, 0x8400) == 1 && zxdebug_breakpoint_toggle(dbg, 0x8400) == 0,
              "toggle");
        CHECK(zxdebug_breakpoint_add(dbg, ZXDEBUG_BP_EXEC, 1, 1, "a +") < 0, "a bad condition");

        zxdebug_write(dbg, ZX_SPACE_CPU, 0x9000, 0x17);
        zxdebug_breakpoint_add(dbg, ZXDEBUG_BP_WRITE, 0x9000, 0x9000, "value == $41");
        set_pc(0x8000);
        CHECK(STOPS(zxdebug_resume(dbg), 3000) && strstr(why(), "wrote $9000 = $41 (was $17) at $8002"),
              "write breakpoint: %s", why());
        CHECK(cpu().pc == 0x8005, "the stop lands after the store: %04X", cpu().pc);
        zxdebug_breakpoint_clear(dbg);

        zxdebug_breakpoint_add(dbg, ZXDEBUG_BP_READ, 0x9000, 0x9000, NULL);
        set_pc(0x800A);
        CHECK(STOPS(zxdebug_resume(dbg), 3000) && strstr(why(), "read $9000 = $41 at $800A"),
              "read breakpoint: %s", why());
        zxdebug_breakpoint_clear(dbg);

        zxdebug_breakpoint_add(dbg, ZXDEBUG_BP_PORT_OUT, 0x41FE, 0x41FE, NULL);
        set_pc(0x800D);
        zxdebug_cpu_set(dbg, ZX_REG_A, 0x41);
        CHECK(STOPS(zxdebug_resume(dbg), 3000) && strstr(why(), "out $41FE = $41 at $800D"),
              "port out breakpoint: %s", why());
        zxdebug_breakpoint_clear(dbg);
        zxdebug_breakpoint_add(dbg, ZXDEBUG_BP_PORT_IN, 0x0000, 0xFFFF, "(addr & 1) == 0");
        set_pc(0x800F);
        CHECK(STOPS(zxdebug_resume(dbg), 3000) && strstr(why(), "in $41FE") && cpu().pc == 0x8011,
              "port in breakpoint: %s at %04X", why(), cpu().pc);
        zxdebug_breakpoint_clear(dbg);
    }

    /* ---- the I/O log ---- */
    {
        zxdebug_io_event ev[64];
        const int n = zxdebug_io_events(dbg, ev, 64);
        int out_seen = 0;
        for (int i = 0; i < n; i++)
            if (ev[i].is_write && ev[i].port == 0x41FE && ev[i].value == 0x41 && ev[i].pc == 0x800D)
                out_seen = 1;
        CHECK(out_seen, "the OUT is in the I/O log (%d events)", n);
        zxdebug_io io;
        zxdebug_io_get(dbg, &io);
        CHECK((io.port_fe & 7) == 1, "the border is 1: $FE=%02X", io.port_fe);
    }

    /* ---- frames, lines ---- */
    {
        const zxdebug_cpu before = cpu();
        set_pc(0x8011);
        CHECK(STOPS(zxdebug_frame(dbg, 1), 3000) && cpu().frame == before.frame + 1 &&
                  strstr(why(), "frame"), "a frame: %u -> %u (%s)", before.frame, cpu().frame, why());
        const int line = cpu().vpos;
        CHECK(STOPS(zxdebug_scanline(dbg, 10), 3000) && (cpu().vpos - line + 312) % 312 == 10,
              "ten lines: %d -> %d", line, cpu().vpos);
    }

    /* ---- the trace ---- */
    {
        zxdebug_trace t[16];
        char text[160];
        zxdebug_trace_enable(dbg, 1);
        zxdebug_trace_clear(dbg);
        set_pc(0x8000);
        CHECK(STOPS(zxdebug_step_n(dbg, 3), 3000) && cpu().pc == 0x8007, "three steps: %04X", cpu().pc);
        const int n = zxdebug_trace_read(dbg, t, 16);
        CHECK(n >= 3, "%d traced", n);
        int found = 0;
        for (int i = 0; i < n; i++)
            if (t[i].pc == 0x8002)
            {
                zxdebug_trace_format(&t[i], text, sizeof text);
                found = strstr(text, "LD") != NULL && strstr(text, "($9000),A") != NULL;
            }
        CHECK(found, "the store is traced");
        zxdebug_trace_enable(dbg, 0);
    }

    /* ---- the screen ---- */
    {
        zxdebug_screen_write w[16];
        zxdebug_cell cell;
        zxdebug_screen_writes_clear(dbg);
        set_pc(0x8030);
        CHECK(STOPS(zxdebug_run_to(dbg, 0x8035), 3000), "the screen store ran");
        const int n = zxdebug_screen_writes(dbg, NULL, w, 16);
        CHECK(n >= 1 && w[n - 1].addr == 0x4000 && w[n - 1].value == 0xFF && w[n - 1].pc == 0x8032,
              "the write log: %d, last $%04X = $%02X at $%04X", n, n ? w[n - 1].addr : 0,
              n ? w[n - 1].value : 0, n ? w[n - 1].pc : 0);
        CHECK(zxdebug_cell_get(dbg, 0, 0, &cell) && cell.glyph[0] == 0xFF && cell.last_pc == 0x8032 &&
                  cell.writes >= 1, "cell 0,0: %02X by %04X", cell.glyph[0], cell.last_pc);
        CHECK(cell.addr == 0x5800 && cell.bitmap_addr == 0x4000, "cell 0,0's addresses");
        zxdebug_cell_get(dbg, 23, 31, &cell);
        CHECK(cell.addr == 0x5AFF && cell.bitmap_addr == 0x50FF, "cell 23,31: %04X %04X", cell.addr,
              cell.bitmap_addr);
    }

    /* ---- video views ---- */
    {
        static uint32_t px[ZXDEBUG_VIEW_MAX_PIXELS * 4];
        int w, h, row, col;
        CHECK(zxdebug_video_view(dbg, ZXDEBUG_VIEW_FRAME, ZXDEBUG_F_SCREEN | ZXDEBUG_F_BEAM, 1, px,
                                 ZXDEBUG_VIEW_MAX_PIXELS, &w, &h) && w == 320 && h == 240,
              "the frame view %dx%d", w, h);
        CHECK(zxdebug_video_view(dbg, ZXDEBUG_VIEW_BITMAP, 0, 2, px, sizeof px / 4, &w, &h) &&
                  w == 512 && h == 384, "the bitmap view at 2x %dx%d", w, h);
        CHECK(px[0] == 0xFFFFFFFFu, "the bitmap's first dot is ink (the $FF store)");
        for (int v = ZXDEBUG_VIEW_BEAM; v <= ZXDEBUG_VIEW_CHARSET; v++)
            CHECK(zxdebug_video_view(dbg, v, ZXDEBUG_F_HEAT | ZXDEBUG_F_DIRTY, 1, px,
                                     ZXDEBUG_VIEW_MAX_PIXELS, &w, &h), "view %d", v);
        CHECK(zxdebug_video_hit(dbg, ZXDEBUG_VIEW_FRAME, 32 + 8 * 5 + 3, 24 + 8 * 2, 1, &row, &col) >= 0 &&
                  row == 2 && col == 5, "hit row %d col %d", row, col);
        zxvid_tab *tab = zxvid_tab_new(dbg);
        CHECK(tab && (zxvid_tab_refresh(tab, 1) & ZXVID_TAB_PICTURE), "the Video tab draws");
        CHECK(zxvid_tab_text(tab, ZXVID_S_REGISTERS, out, sizeof out) > 0 && strstr(out, "$FE"),
              "the Video tab's registers:\n%s", out);
        zxvid_tab_free(tab);
    }

    /* ---- symbols ---- */
    {
        char msg[200];
        const char *dir = getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp";
        char map[512], sjasm[512];
        CHECK(zxdebug_label_address(dbg, "LD_BYTES") == 0x0556, "LD_BYTES");
        CHECK(zxdebug_label_address(dbg, "ppc") == 0x5C45, "PPC (any case)");
        snprintf(map, sizeof map, "%s/zxdbg_%d.map", dir, (int)getpid());
        snprintf(sjasm, sizeof sjasm, "%s/zxdbg_%d.sym", dir, (int)getpid());
        write_file(map, "_main                           = $8000 ; addr, public, , main_c, code_compiler, main.c:3\n"
                        "_count                          = $0003 ; const, public, , , , \n");
        write_file(sjasm, "loop: EQU 0x00008020\nSPIN EQU 8011H\n");
        CHECK(zxdebug_load_symbols(dbg, map, msg, sizeof msg) == 1, "z88dk map: %s", msg);
        CHECK(zxdebug_load_symbols(dbg, sjasm, msg, sizeof msg) == 2, "sjasm: %s", msg);
        CHECK(zxdebug_label_address(dbg, "_main") == 0x8000 && zxdebug_label_address(dbg, "loop") == 0x8020 &&
                  zxdebug_label_address(dbg, "SPIN") == 0x8011, "loaded labels");
        CHECK(zxdebug_label_address(dbg, "_count") < 0, "a const is not a place");
        remove(map);
        remove(sjasm);
        int idx[8];
        CHECK(zxdebug_symbols_filter(dbg, "LD_BY", idx, 8) == 1, "filter");
        zxdebug_clear_symbols(dbg);
        CHECK(zxdebug_label_address(dbg, "_main") < 0 && zxdebug_label_address(dbg, "CLS") == 0x0D6B,
              "clear keeps the built-ins");
    }

    /* ---- the memory map, search ---- */
    {
        zxdebug_region r[32];
        uint32_t hits[4];
        const int n = zxdebug_memory_map(dbg, r, 32);
        int gapless = n > 0 && r[0].low == 0 && r[n - 1].high == 0xFFFF;
        for (int i = 1; i < n; i++)
            gapless &= r[i].low == (uint16_t)(r[i - 1].high + 1);
        CHECK(gapless, "the map covers $0000-$FFFF (%d regions)", n);
        CHECK(n > 0 && strstr(r[0].name, "ROM 0") != NULL, "first: %s", n ? r[0].name : "");
        const uint8_t pat[] = { 0xCD, 0x20, 0x80 };
        CHECK(zxdebug_search(dbg, ZX_SPACE_CPU, pat, 3, 0xFF, 0, 0x4000, 0xFFFF, hits, 4) == 1 &&
                  hits[0] == 0x8007, "found the CALL");
        const uint8_t sinclair[] = "Sinclair";
        CHECK(zxdebug_search(dbg, ZX_SPACE_ROM, sinclair, 8, 0xFF, 0, 0, 0x3FFF, hits, 4) >= 1,
              "found the copyright in ROM");
    }

    /* ---- the prompt ---- */
    zxdebug_command(dbg, "regs", out, sizeof out);
    CHECK(strstr(out, "PC=") && strstr(out, "AF'="), "regs:\n%s", out);
    zxdebug_command(dbg, "disasm 0 2", out, sizeof out);
    CHECK(strstr(out, "0000") && strstr(out, "DI"), "disasm:\n%s", out);
    zxdebug_command(dbg, "disasm 38 1", out, sizeof out);
    CHECK(strstr(out, "0038") != NULL, "a bare address is hex:\n%s", out);
    zxdebug_command(dbg, "disasm LD_BYTES 1", out, sizeof out);
    CHECK(strstr(out, "0556") != NULL, "a label is an address:\n%s", out);
    zxdebug_command(dbg, "print w[$8008] + 1", out, sizeof out);
    CHECK(strstr(out, "$8021"), "print:\n%s", out);
    zxdebug_command(dbg, "print hl == w[$5C5D] || 1", out, sizeof out);
    CHECK(strstr(out, "$01"), "print a comparison:\n%s", out);
    zxdebug_command(dbg, "mem rom 0 8", out, sizeof out);
    CHECK(strstr(out, "F3 AF"), "mem rom:\n%s", out);
    zxdebug_command(dbg, "bpout $FE", out, sizeof out);
    zxdebug_command(dbg, "bline 20", out, sizeof out);
    zxdebug_command(dbg, "breaks", out, sizeof out);
    CHECK(strstr(out, "Port out  $00FE") && strstr(out, "BASIC line 20"), "breaks:\n%s", out);
    zxdebug_command(dbg, "clear", out, sizeof out);
    zxdebug_completions(dbg, "dis", out, sizeof out);
    CHECK(strstr(out, "disasm") && strstr(out, "disable"), "completions:\n%s", out);
    zxdebug_completions(dbg, "print LD_B", out, sizeof out);
    CHECK(strstr(out, "LD_BYTES") != NULL, "label completion:\n%s", out);

    /* ---- BASIC: type a program, break at a line ---- */
    {
        static const struct { int reg; int value; } back[] = {
            { ZX_REG_PC, 0 }, { ZX_REG_SP, 0 }, { ZX_REG_A, 0 }, { ZX_REG_F, 0 }, { ZX_REG_BC, 0 },
            { ZX_REG_DE, 0 }, { ZX_REG_HL, 0 }, { ZX_REG_IX, 0 }, { ZX_REG_IY, 0 },
            { ZX_REG_IFF1, 0 }, { ZX_REG_IFF2, 0 },
        };
        const int values[] = { rom.pc, rom.sp, rom.af >> 8, rom.af & 0xFF, rom.bc, rom.de, rom.hl,
                               rom.ix, rom.iy, rom.iff1, rom.iff2 };
        for (unsigned i = 0; i < sizeof back / sizeof back[0]; i++)
            zxdebug_cpu_set(dbg, back[i].reg, values[i]);
        zxdebug_cpu_set(dbg, ZX_REG_BC_, rom.bc_);
        zxdebug_cpu_set(dbg, ZX_REG_DE_, rom.de_);
        zxdebug_cpu_set(dbg, ZX_REG_HL_, rom.hl_);
        zxdebug_cpu_set(dbg, ZX_REG_AF_, rom.af_);
    }
    zxdebug_detach(dbg);
    sleep_ms(200);
    {
        /* 10 PRINT 1 / 20 GO TO 10, in K mode's keywords */
        static const uint8_t keys[] = {
            K(3, 0), K(4, 0), K(5, 0), K(3, 0), K(6, 0),          /* 1 0 PRINT 1 ENTER */
            K(3, 1), K(4, 0), K(1, 4), K(3, 0), K(4, 0), K(6, 0), /* 2 0 GO TO 1 0 ENTER */
        };
        type_keys(keys, (int)(sizeof keys / sizeof keys[0]));
        sleep_ms(300);
    }
    {
        zxdebug_basic_line lines[8];
        int current, total;
        const int n = zxdebug_basic_list(dbg, lines, 8, &current, &total);
        CHECK(n == 2 && total == 2, "two lines: %d of %d", n, total);
        CHECK(n == 2 && !strcmp(lines[0].text, "10 PRINT 1") && !strcmp(lines[1].text, "20 GO TO 10"),
              "the listing: '%s' '%s'", n > 0 ? lines[0].text : "", n > 1 ? lines[1].text : "");
    }
    {
        static const uint8_t run[] = { K(2, 3), K(6, 0) };     /* RUN ENTER */
        CHECK(STOPS(zxdebug_attach(dbg), 3000), "attached again");
        zxdebug_basic_break_line(dbg, 20);
        zxdebug_resume(dbg);
        type_keys(run, 2);
        int stopped = 0;
        for (int i = 0; i < 500 && !stopped; i++)
        {
            stopped = zxdebug_is_stopped(dbg);
            sleep_ms(10);
        }
        CHECK(stopped && strstr(why(), "BASIC line 20") != NULL, "stopped at BASIC line 20: %s", why());
        int line, stmt, running;
        zxdebug_basic_position(dbg, &line, &stmt, &running);
        CHECK(line == 20 && running, "PPC %d, running %d", line, running);
        zxdebug_basic_line lines[8];
        int current, total;
        zxdebug_basic_list(dbg, lines, 8, &current, &total);
        CHECK(current == 1, "the current line is the second: %d", current);
        zxdebug_command(dbg, "basic", out, sizeof out);
        CHECK(strstr(out, ">20 GO TO 10") != NULL, "basic:\n%s", out);
        zxdebug_basic_vars(dbg, out, sizeof out);
        CHECK(strstr(out, "no variables") != NULL, "vars:\n%s", out);
        zxdebug_breakpoint_clear(dbg);
    }

    /* ---- detach lets it run ---- */
    zxdebug_detach(dbg);
    sleep_ms(200);
    CHECK(!zxdebug_is_stopped(dbg) && !zxdebug_is_attached(dbg), "detached and running");

    zxdebug_free(dbg);
    zx_host_stop();
    zx_host_shutdown();
    printf("%s (%d failures)\n", fails ? "FAILED" : "PASSED", fails);
    return fails ? 1 : 0;
}
