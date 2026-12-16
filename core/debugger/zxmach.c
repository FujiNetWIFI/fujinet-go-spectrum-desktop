/*
 * zxmach.c -- see zxmach.h. Reads FUSE's state directly: the Z80 (z80), the
 * memory map (memory_map_read/_write, memory_map_ram/_rom), the machine's
 * paging and AY (machine_current), the ULA's last write and the tape.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* FUSE's config.h first, as in every FUSE source: its headers depend on it. */
#include "config.h"

#include "zxmach.h"

#include <string.h>

#include "zxdebug.h"
#include "card.h"
#include "fngo_fuse.h"
#include "host.h"

#include "display.h"
#include "machine.h"
#include "memory_pages.h"
#include "peripherals/ula.h"
#include "settings.h"
#include "spectrum.h"
#include "tape.h"
#include "z80/z80.h"

#define CARD_PAGES 256u
#define CARD_PAGE  0x1000u

static int is_128(void)
{
    return machine_current &&
           (machine_current->capabilities & LIBSPECTRUM_MACHINE_CAPABILITY_128_MEMORY) != 0;
}

static int is_plus3(void)
{
    return machine_current &&
           (machine_current->capabilities & LIBSPECTRUM_MACHINE_CAPABILITY_PLUS3_MEMORY) != 0;
}

static int ram_banks(void)
{
    if (!machine_current)
        return 0;
    if (is_128())
        return 8;
    return machine_current->machine == LIBSPECTRUM_MACHINE_16 ? 1 : 3;
}

static int rom_count(void)
{
    if (!machine_current)
        return 0;
    if (is_plus3())
        return 4;
    return is_128() ? 2 : 1;
}

const uint8_t *zxm_framebuffer(int *w, int *h)
{
    return fngo_fuse_framebuffer(w, h);
}

/* The RAM space puts bank n at n * 16K; the 48K's three banks are 5, 2, 0 at
 * $4000, $8000, $C000 of the CPU (FUSE keeps them as RAM pages 5, 2, 0 too). */
const uint8_t *zxm_ram_bank(int bank)
{
    if (bank < 0 || bank >= 8 || !machine_current)
        return NULL;
    if (!is_128())
    {
        if (bank != 5 && (ram_banks() == 1 || (bank != 2 && bank != 0)))
            return NULL;
    }
    return memory_map_ram[bank * MEMORY_PAGES_IN_16K].page;
}

void zxm_regs_get(zxm_regs *out)
{
    memset(out, 0, sizeof *out);
    out->af = z80.af.w;
    out->bc = z80.bc.w;
    out->de = z80.de.w;
    out->hl = z80.hl.w;
    out->af_ = z80.af_.w;
    out->bc_ = z80.bc_.w;
    out->de_ = z80.de_.w;
    out->hl_ = z80.hl_.w;
    out->ix = z80.ix.w;
    out->iy = z80.iy.w;
    out->sp = z80.sp.w;
    out->pc = z80.pc.w;
    out->i = z80.i;
    out->r = (uint8_t)((z80.r & 0x7f) | (z80.r7 & 0x80));
    out->im = z80.im;
    out->iff1 = z80.iff1 != 0;
    out->iff2 = z80.iff2 != 0;
    out->halted = z80.halted != 0;
}

static void flag(int bit, int on)
{
    z80.af.b.l = (libspectrum_byte)(on ? z80.af.b.l | bit : z80.af.b.l & ~bit);
}

void zxm_reg_set(int reg, int value)
{
    const uint16_t w = (uint16_t)value;
    switch (reg)
    {
    case ZX_REG_A: z80.af.b.h = (libspectrum_byte)value; break;
    case ZX_REG_F: z80.af.b.l = (libspectrum_byte)value; break;
    case ZX_REG_BC: z80.bc.w = w; break;
    case ZX_REG_DE: z80.de.w = w; break;
    case ZX_REG_HL: z80.hl.w = w; break;
    case ZX_REG_IX: z80.ix.w = w; break;
    case ZX_REG_IY: z80.iy.w = w; break;
    case ZX_REG_SP: z80.sp.w = w; break;
    case ZX_REG_PC: z80.pc.w = w; z80.halted = 0; break;
    case ZX_REG_AF_: z80.af_.w = w; break;
    case ZX_REG_BC_: z80.bc_.w = w; break;
    case ZX_REG_DE_: z80.de_.w = w; break;
    case ZX_REG_HL_: z80.hl_.w = w; break;
    case ZX_REG_I: z80.i = (libspectrum_byte)value; break;
    case ZX_REG_R: z80.r = (libspectrum_word)(value & 0x7f); z80.r7 = (libspectrum_byte)(value & 0x80); break;
    case ZX_REG_IM: z80.im = (libspectrum_byte)(value < 0 ? 0 : value > 2 ? 2 : value); break;
    case ZX_REG_IFF1: z80.iff1 = value != 0; break;
    case ZX_REG_IFF2: z80.iff2 = value != 0; break;
    case ZX_REG_SF: flag(0x80, value); break;
    case ZX_REG_ZF: flag(0x40, value); break;
    case ZX_REG_HF: flag(0x10, value); break;
    case ZX_REG_PF: flag(0x04, value); break;
    case ZX_REG_NF: flag(0x02, value); break;
    case ZX_REG_CF: flag(0x01, value); break;
    default: break;
    }
}

uint8_t zxm_peek(uint16_t addr)
{
    return zx_host_peek(addr);
}

int zxm_where(uint16_t addr, int *num, uint32_t *offset, int writing)
{
    const memory_page *pg;

    if (addr < 0x4000 && zxcard_paged())
    {
        zxcard_view v;
        zxcard_view_get(&v);
        if (v.paged && !v.all_ram)
        {
            *num = v.slot_page[addr >> 12];
            *offset = addr & 0x0FFFu;
            return ZXM_CARD;
        }
    }
    pg = writing ? &memory_map_write[addr >> MEMORY_PAGE_SIZE_LOGARITHM]
                 : &memory_map_read[addr >> MEMORY_PAGE_SIZE_LOGARITHM];
    if (!pg->page)
        return ZXM_NONE;
    *num = pg->page_num;
    *offset = (uint32_t)pg->offset + (addr & MEMORY_PAGE_SIZE_MASK);
    if (pg->source == memory_source_ram)
        return ZXM_RAM;
    if (pg->source == memory_source_rom)
        return ZXM_ROM;
    return ZXM_NONE;
}

void zxm_poke(uint16_t addr, uint8_t value)
{
    int num;
    uint32_t off;
    switch (zxm_where(addr, &num, &off, 1))
    {
    case ZXM_RAM:
    {
        memory_page *pg = &memory_map_write[addr >> MEMORY_PAGE_SIZE_LOGARITHM];
        if (pg->writable)
        {
            /* as FUSE's own writes: the display redraws what changed */
            if (memory_display_dirty)
                memory_display_dirty(addr, value);
            pg->page[addr & MEMORY_PAGE_SIZE_MASK] = value;
        }
        break;
    }
    case ZXM_CARD:
        zxcard_poke((unsigned)num, off, value);
        break;
    default:
        break;
    }
}

uint32_t zxm_space_size(int space)
{
    switch (space)
    {
    case ZX_SPACE_CPU: return 0x10000u;
    case ZX_SPACE_RAM: return (uint32_t)(is_128() ? 8 : 6) * 0x4000u;
    case ZX_SPACE_ROM: return (uint32_t)rom_count() * 0x4000u;
    case ZX_SPACE_CARD: return zxcard_attached() ? CARD_PAGES * CARD_PAGE : 0;
    default: return 0;
    }
}

uint8_t zxm_space_peek(int space, uint32_t addr)
{
    if (addr >= zxm_space_size(space))
        return 0xFF;
    switch (space)
    {
    case ZX_SPACE_CPU:
        return zxm_peek((uint16_t)addr);
    case ZX_SPACE_RAM:
    {
        const uint8_t *bank = zxm_ram_bank((int)(addr >> 14));
        return bank ? bank[addr & 0x3FFF] : 0xFF;
    }
    case ZX_SPACE_ROM:
    {
        const memory_page *pg = &memory_map_rom[(addr >> 14) * MEMORY_PAGES_IN_16K +
                                                ((addr & 0x3FFF) >> MEMORY_PAGE_SIZE_LOGARITHM)];
        return pg->page ? pg->page[addr & MEMORY_PAGE_SIZE_MASK] : 0xFF;
    }
    case ZX_SPACE_CARD:
    {
        const int v = zxcard_peek(addr / CARD_PAGE, addr % CARD_PAGE);
        return v < 0 ? 0xFF : (uint8_t)v;
    }
    default:
        return 0xFF;
    }
}

void zxm_space_poke(int space, uint32_t addr, uint8_t value)
{
    if (addr >= zxm_space_size(space))
        return;
    switch (space)
    {
    case ZX_SPACE_CPU:
        zxm_poke((uint16_t)addr, value);
        break;
    case ZX_SPACE_RAM:
    {
        uint8_t *bank = (uint8_t *)zxm_ram_bank((int)(addr >> 14));
        const libspectrum_word off = (libspectrum_word)(addr & 0x3FFF);
        if (!bank)
            break;
        if ((int)(addr >> 14) == memory_current_screen &&
            (off & memory_screen_mask) < DISPLAY_FILE_SIZE && bank[off] != value && display_dirty)
            display_dirty(off);
        bank[off] = value;
        break;
    }
    case ZX_SPACE_CARD:
        zxcard_poke(addr / CARD_PAGE, addr % CARD_PAGE, value);
        break;
    default:
        break;           /* ROM is not writable */
    }
}

void zxm_timing_get(zxm_timing *out)
{
    memset(out, 0, sizeof *out);
    out->machine = zx_host_machine();
    if (!machine_current)
        return;
    out->tstates = tstates;
    out->tstates_per_frame = machine_current->timings.tstates_per_frame;
    out->tstates_per_line = machine_current->timings.tstates_per_line;
    if (out->tstates_per_line <= 0)
        out->tstates_per_line = 224;
    out->lines = (int)(out->tstates_per_frame / (uint32_t)out->tstates_per_line);
    out->line = (int)(tstates / (uint32_t)out->tstates_per_line);
    out->tstate_in_line = (int)(tstates % (uint32_t)out->tstates_per_line);
    out->first_screen_line = is_128() ? 63 : 64;
    out->frame = spectrum_get_frame_count();
    out->cpu_hz = machine_current->timings.processor_speed;
}

static void count_block(libspectrum_tape_block *block, void *user)
{
    (void)block;
    (*(int *)user)++;
}

void zxm_state_get(zxm_state *out)
{
    memset(out, 0, sizeof *out);
    if (!machine_current)
        return;
    out->is_128 = is_128();
    out->port_7ffd = machine_current->ram.last_byte;
    out->port_1ffd = machine_current->ram.last_byte2;
    out->ram_bank = out->is_128 ? machine_current->ram.current_page : 0;
    out->rom = machine_current->ram.current_rom;
    out->locked = machine_current->ram.locked;
    out->special = machine_current->ram.special;
    out->disk_motor = is_plus3() && (out->port_1ffd & 0x08) != 0;
    out->screen_bank = memory_current_screen;
    out->port_fe = ula_last_byte();
    out->has_ay = (machine_current->capabilities & LIBSPECTRUM_MACHINE_CAPABILITY_AY) != 0;
    out->ay_select = (uint8_t)machine_current->ay.current_register;
    memcpy(out->ay, machine_current->ay.registers, sizeof out->ay);
    out->ay_clock = 1773400u;
    out->tape_loaded = tape_present();
    out->tape_playing = tape_is_playing();
    if (out->tape_loaded)
    {
        out->tape_block = tape_get_current_block();
        tape_foreach(count_block, &out->tape_blocks);
    }
    out->tape_traps = settings_current.tape_traps;
    out->fastload = settings_current.fastload;
    out->ram_banks = ram_banks();
    out->roms = rom_count();
}
