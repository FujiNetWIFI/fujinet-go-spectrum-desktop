# Compliance

Per-component provenance for `fujinet-go-spectrum-desktop`, written before the
first public build, in the family tradition (see
`fujinet-go-channelf-desktop/COMPLIANCE.md`). Licence texts are in `LICENSES/`.

## What ships

| Component | Origin | Licence | How it enters the build |
|---|---|---|---|
| This application | this repository | GPL-3.0-or-later | — |
| **FUSE 1.10.2**, the Free Unix Spectrum Emulator (the Z80, the ULA, the AY, the machines, the tape, the +3's disk) | [fuse-emulator.sourceforge.net](https://fuse-emulator.sourceforge.net/), the release tarball pinned by SHA-256 in `cmake/Dependencies.cmake`; copyright Philip Kendall and the Fuse team | **GPL-2.0-or-later** (`LICENSES/GPL-2.0.txt`) | staged, with this app's small hook edits (`tools/fuse/patches.py`), into `core/fuse-generated/` by `cmake/StageFuse.cmake`; compiled into `zx_core` |
| **libspectrum 1.9.0**, FUSE's file-format library (snapshots, tapes, disks) | the release tarball pinned the same way; copyright Philip Kendall and others | **GPL-2.0-or-later**; `buffer_license.txt` (the buffer code, © 2007 Patrik Rak) is MIT (`LICENSES/libspectrum-buffer-MIT.txt`) | staged into `core/fuse-generated/libspectrum/`; compiled into `zx_core` |
| **Blip_Buffer** (`sound/blipbuffer.c`, © 2003-2006 Shay Green, converted to C by Gergely Szasz), **snes_ntsc** (`ui/scaler/snes_ntsc*`, © 2006-2007 Shay Green), `sound/sfifo.c` (© 2000-2002 David Olofson; FUSE's modifications are GPL-2.0-or-later), `compat/getopt*.c` (GNU) | inside the FUSE tarball | **LGPL-2.1-or-later** (`LICENSES/LGPL-2.1-or-later.txt`); the combined work is GPL | compiled into `zx_core` |
| **The Spectrum's ROMs** (`48.rom`, `128-0.rom`, `128-1.rom`, `plus2-0.rom`, `plus2-1.rom`, `plus3-0.rom` to `plus3-3.rom`) | the pinned FUSE release's `roms/` folder; © Amstrad | not freely licensed: **Amstrad allows distribution and keeps the copyright** (below, `LICENSES/amstrad-ROMs.txt`) | `tools/roms/embed-roms.py` compiles them into `zx_core` |
| **The FujiNet card's firmware**: `zx_service.c`, `zx_w5100.c`, `zx_snflash.c`, `zx_card.h` and their headers from `pico/zxspectrum/firmware`; `fujimail.c`, `fujibus.c` and the mailbox headers from `pico/common`; the card's ROM (`pico/roms/fujizx-zxspectrum.bin`, made into `fujizxrom.h` by the firmware's `mkromh.py`) | [`FujiNetWIFI/fujinet-firmware`](https://github.com/FujiNetWIFI/fujinet-firmware) at the commit pinned in `cmake/Dependencies.cmake` | GPL-3.0-or-later (the FujiNet project's, © Thomas Cherryhomes) | staged verbatim into `core/zx/card-generated/` by `cmake/StageFujiCard.cmake`, never patched; compiled into `zx_core` |
| **The card's glue** (`core/zx/card.c`) and its link (`core/zx/fujilink.c`) | transposed from the firmware's MAME device, `pico/zxspectrum/emu/fujinet.cpp` (BSD-3-Clause, © Thomas Cherryhomes and Nigel Barnes) | GPL-3.0-or-later | compiled into `zx_core` |
| **The CONFIG client** (`config-zxspectrum.bin`) | [`FujiNetWIFI/fujinet-config`](https://github.com/FujiNetWIFI/fujinet-config) `src/zxspectrum`, as the firmware's `pico/roms` holds it | GPL-3.0 (the FujiNet project's) | embedded by `tools/roms/embed-roms.py`; the card's ROM copies it into RAM |
| **SpectraNet's firmware** (`spectranet.bin`) | [spectrumero/spectranet](https://github.com/spectrumero/spectranet), built unmodified; © 2008-2012 Dylan Smith, with Matt Westcott and Alistair Cree | **MIT** (`LICENSES/spectranet-MIT.txt`, which is the notice that travels with the image) | embedded by `tools/roms/embed-roms.py`; the card runs it in SpectraNet mode |
| **FujiNet firmware** (`libfujinet`) | [`FujiNetWIFI/fujinet-firmware`](https://github.com/FujiNetWIFI/fujinet-firmware), PC target `RS232`, with `tools/fujinet/patches/` | GPL-3.0-or-later | built as a shared library by `cmake/FujiNetRuntime.cmake`, `dlopen`'d at run time |
| The session, debugger, Help and frontends (`core/src`, `core/debugger`, `frontends/{gnome,kde,windows,macos}`) | ported from the OSI sibling's (this project's family, © Thomas Cherryhomes) | GPL-3.0-or-later | one executable per platform |
| GTK4, libadwaita (GNOME) / Qt6 (KDE) | the GNOME and Qt projects | LGPL-2.1-or-later / LGPL-3.0 | system libraries, dynamically linked |
| SDL3 | libsdl-org | Zlib | system package on Linux; linked statically on macOS and Windows |
| zlib | Jean-loup Gailly and Mark Adler | Zlib | linked by libspectrum |
| mbedTLS 3.6.x | Mbed-TLS | Apache-2.0 | for `libfujinet`: system package where it is a usable 3.x, otherwise the pinned source |

The combined work is distributed under **GPL-3.0-or-later**, with the one
exception of the application's own FUSE-derived parts, which stay
GPL-2.0-or-later as their authors released them (GPL-2.0-or-later code may be
combined into a GPL-3.0 work). Everything above except the ROMs is GPL-3.0 or
compatible with it.

## The ROMs

The Spectrum's ROMs are copyright Amstrad. FUSE's `roms/README.copyright`
says, for these nine files:

> These are copyright Amstrad, who allow distribution of the ROMs but retain
> the copyright. You may not sell the ROMs or embed the ROMs in hardware,
> although it is allowed to sell a product which contains the ROMs, so long as
> the charge is being made for the product, not for the ROMs themselves.

This application is free and charges for nothing, the ROMs included; it is not
hardware. They are compiled into every build, as FUSE's own packages do.
`embed-roms.py` refuses any file whose size or CRC-32 is not FUSE's;
`core/tests/bios_embedded.py` checks that each frontend executable carries all
nine. The other ROMs in FUSE's `roms/` folder (Timex, the +3e, the SE, DISCiPLE,
+D, SpeccyBoot) are not used and not built in.

## Test data

None is shipped. The tests drive the emulator with its built-in ROMs and short
programs written into RAM.

## Trademarks

"Sinclair", "ZX Spectrum" and "Amstrad" are trademarks of their owners, used
only to name the machines this program emulates. This project is not
affiliated with them. SpectraNet is Dylan Smith's design; this project is not
affiliated with him either.
