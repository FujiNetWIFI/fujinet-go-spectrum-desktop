/*
 * zx_roms.h -- the images compiled into every build (tools/roms/embed-roms.py
 * generates zx_roms.c): the Spectrum ROMs by FUSE's logical names, and the
 * FujiNet card's CONFIG and SpectraNet images. See COMPLIANCE.md.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef ZX_ROMS_H
#define ZX_ROMS_H

#include <stdint.h>

typedef struct {
    const char *name;             /* FUSE's: "48.rom", "plus3-2.rom" */
    const unsigned char *data;
    unsigned size;
    uint32_t crc;
} zx_rom_entry;

/* Ends with a zero entry. */
extern const zx_rom_entry zx_roms[];

extern const unsigned char zx_card_config_image[];
extern const unsigned zx_card_config_image_size;
extern const unsigned char zx_card_spectranet_image[];
extern const unsigned zx_card_spectranet_image_size;

#endif
