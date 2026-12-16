/*
 * roms.c -- the ROMs the Spectrum runs, built in (from the pinned FUSE
 * release's roms/, embedded by tools/roms/embed-roms.py at the maintainer's
 * direction; Amstrad allows their distribution free of charge; see
 * COMPLIANCE.md). Preferences lists them.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "zxsession.h"

static const zx_rom_item s_items[] = {
    {"48 BASIC", "48.rom", 0x4000, 0xDDEE531F, "16K, 48K, Spectrum+"},
    {"128 editor", "128-0.rom", 0x4000, 0xE76799D2, "128K"},
    {"128: 48 BASIC", "128-1.rom", 0x4000, 0xB96A36BE, "128K"},
    {"+2 editor", "plus2-0.rom", 0x4000, 0x5D2E8C66, "+2"},
    {"+2: 48 BASIC", "plus2-1.rom", 0x4000, 0x98B1320B, "+2"},
    {"+3 editor (v4.1)", "plus3-0.rom", 0x4000, 0x17373DA2, "+2A, +3"},
    {"+3 syntax checker", "plus3-1.rom", 0x4000, 0xF1D1D99E, "+2A, +3"},
    {"+3DOS", "plus3-2.rom", 0x4000, 0x3DBF351D, "+2A, +3"},
    {"+3: 48 BASIC", "plus3-3.rom", 0x4000, 0x04448EAA, "+2A, +3"},
};

int zxsession_rom_item_count(void)
{
    return (int)(sizeof s_items / sizeof s_items[0]);
}

const zx_rom_item *zxsession_rom_item(int i)
{
    return i >= 0 && i < zxsession_rom_item_count() ? &s_items[i] : 0;
}
