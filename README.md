# FujiNet Go ZX Spectrum Desktop

A native desktop emulator of the **Sinclair ZX Spectrum** with a **FujiNet
card** in its edge connector: boot FujiNet's CONFIG and cartridges from the SD
folder or the network, open tapes, snapshots and +3 disks from your computer,
run SpectraNet programs, play FujiNet games, or type in BASIC. Part of the FujiNet Go desktop family (Linux
GNOME and KDE, Windows, macOS).

| | |
|---|---|
| **Emulator** | [FUSE](https://fuse-emulator.sourceforge.net/) 1.10.2, the Free Unix Spectrum Emulator, with libspectrum 1.9.0: the Z80, the ULA with its contention and floating bus, the 128K family's paging and AY chip, the tape deck (traps, real-time loading, loader acceleration) and the +3's disk drive. Run headless through FUSE's host embedding API on its own paced thread. |
| **Models** | ZX Spectrum 16K, 48K, Spectrum+ (a 48K in the Plus case), 128, +2, +2A and +3. The ROMs are built in (below). |
| **FujiNet card** | The FujiNet ZX Spectrum card (`fujinet-firmware` `pico/zxspectrum`), running its own firmware sources, staged verbatim: its ROM, CONFIG, the `%` statements (RST 8), the ZX Printer port, the Kempston joystick on its DE9 and the NMI button. It talks FujiBus to the in-process FujiNet over BoIP. |
| **SpectraNet** | The card can run the real SpectraNet firmware (Dylan Smith's Ethernet interface) over an emulated W5100 and FujiNet's network. A switch in the header bar changes between **FujiNet** and **SpectraNet**; the Spectrum power cycles. **No card** gives a plain Spectrum. |
| **Media** | Tapes (`.tap` `.tzx` `.pzx` `.csw` `.wav`), snapshots (`.sna` `.z80` `.szx` `.sp` `.snp` `.zxs`), +3 disks (`.dsk`) and zips of them, with **File ▸ Open** or a drop on the window. **Save Snapshot** writes `.szx`, `.z80` or `.sna`. **Import to SD** puts any file where CONFIG finds it. |
| **Keyboard** | **Natural** keys give the Spectrum what you type (Shift is CAPS SHIFT, Ctrl or Alt is SYMBOL SHIFT, typed punctuation becomes the SYMBOL SHIFT combination); **Positional** keys hold the key in the same place, for games. Paste types the clipboard in. |
| **Joysticks** | Two, each Kempston (on the card's DE9), Sinclair 1 or 2, or Cursor; the +2, +2A and +3's own sockets are Sinclair 1 and 2. Gamepads drive them. |
| **Frontends** | GNOME (GTK4/libadwaita), KDE (Qt6 Widgets), macOS (AppKit/Metal), Windows (Win32/D3D11), each with the display, a Controllers window and a Keyboard window drawn from photos of the real hardware, Preferences, a live FujiNet console log, built-in Help and a debugger. |
| **Packages** | Linux: Flatpak (GNOME and KDE runtimes), DEB, RPM, tar.gz. Windows: ZIP and an NSIS installer. macOS: one universal zip (Apple Silicon and Intel). |

The icon is the family mark in the Spectrum's colours: the black of the case,
with the rainbow's cyan as the UI accent (`#00A8D8`, dark variant `#00708F` on
light themes).

## Starting

The Spectrum powers on and the card starts CONFIG. Pick a host (the SD folder
or a server), a file on it and a device slot, and press **BREAK** (Esc) to
boot slot 1. With slot 1 empty, BREAK gives BASIC. **Machine ▸ Card ▸ No card**
removes the card.

The card boots only 16K cartridges (`.rom`) so far. For a tape, snapshot or +3
disk in slot 1 the app fetches the file through the card's FujiNet link and
loads it as **File ▸ Open** does; a real card says "No boot image in slot 1."
for these until FujiNet's firmware learns them. The same goes for a game the
game lobby (`lobby.rom` in slot 1) starts.

**File ▸ Open…** loads a tape, snapshot or +3 disk from your computer;
**File ▸ Import to SD…** copies a file into FujiNet's SD folder for CONFIG.

## Models and ROMs

| Model | ROMs |
|---|---|
| 16K, 48K, Spectrum+ | 48 BASIC |
| 128 | 128 editor, 48 BASIC |
| +2 | +2 editor, 48 BASIC |
| +2A, +3 | +3 editor (v4.1), syntax checker, +3DOS, 48 BASIC |

The ROMs are Amstrad's, who allow them to be distributed. They are compiled
into every build (`COMPLIANCE.md`); there is nothing to import.

## The card

- **FujiNet** mode: CONFIG at power-on, `%info`, `%hosts`, `%mount`, `%boot`
  and the other `%` statements in 48 BASIC, tapes and snapshots from slot 1
  (loaded by the app, see Starting), and the NMI menu (return, save a
  snapshot, reset to BASIC or CONFIG).
- **SpectraNet** mode starts at power-on and shows its own menu on the NMI
  button; holding the button for two seconds goes back to FujiNet until the
  next power-on.
- The card's settings (`%` statements, ZX Printer, Kempston port) are in
  Machine ▸ Card and Preferences ▸ Machine.

## Controllers (F9) and Keyboard (F10)

The Controllers window draws the model's own case strip (the 48K's black
with the rainbow flash, the Spectrum+ and 128, the +2's grey and datacorder,
the black +2A, the +3's drive), RESET and POWER, the card's NMI button and its
FujiNet | SpectraNet switch, and two Competition Pro joysticks. The Keyboard
window is the model's keyboard with its legends: rubber keys on the 16K and
48K, the Plus's hard keys, the Amstrad keyboards. Click keys, drag the sticks;
gamepads drive the joysticks. Map mode rebinds any key or gamepad button.

## Debugger (F12)

Thirteen tabs: Console, Disassembly, Memory (CPU, RAM banks, ROMs and the
card's pages), Breakpoints (exec, read, write, access, port in and out, BASIC
line, with conditions), Watches, Card & I/O (the card's window, slots,
mailbox and SpectraNet sockets; the paging ports, keyboard matrix, AY, tape and
joysticks), Trace, History, Video (the display, the bitmap, the beam, the
attributes and the character set), Sound, Symbols, BASIC (the listing with the
current line, the variables, break at a line) and FujiNet (every FujiBus
packet).

## External FujiNet

A switch in Preferences makes the card dial another FujiNet instance at a
host:port you enter, e.g. `127.0.0.1:11530`, instead of starting the built-in
one.

## Building

```sh
cmake -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

The configure step fetches what it needs: FUSE 1.10.2 and libspectrum 1.9.0
(release tarballs, pinned by SHA-256) and fujinet-firmware (at its pinned
commit), so a plain `git clone` is enough. It needs CMake 3.20 or later, a C11
and C++17 compiler, Python 3, Perl, zlib, SDL3 and, for the frontends, GTK >=
4.16 with libadwaita (GNOME) or Qt >= 6.7 (KDE). The macOS bundle needs macOS
13.3 or later.

Options:

- `-DFRONTEND=gnome|kde|windows|macos|none|all` picks the frontends (the
  default `all` builds the host platform's); `none` builds the core, the
  session and the tests.
- `-DZX_CORE_ONLY=ON` builds only the emulator and its machine-level tests (no
  SDL3, no session, no debugger).
- `-DWITH_FUJINET=OFF` skips the FujiNet runtime (the card runs with its link
  down).
- `-DFUJINET_SRC=<dir>`, `-DFUSE_SRC=<dir>` and `-DLIBSPECTRUM_SRC=<dir>` build
  against working checkouts instead of the pinned sources; add
  `-DFUJI_RESTAGE=ON` or `-DFUSE_RESTAGE=ON` to pick up uncommitted edits.

```sh
cmake -B build -DFUJINET_SRC=$HOME/Workspace/fujinet-firmware
```

### Testing headless

`core/tests/zx_headless` runs the whole app without a window from a script of
steps (`core/tests/scenarios/*.steps`: wait for text, type, press keys, joystick
bits, the card's button, change model or card mode, open a file, dump the
screen), with the in-process FujiNet: `config_boot` boots CONFIG through the
card, `basic_typing` types into BASIC with no card. `debug_test` drives the
debugger's engine, `host_test` the emulator, and `help_test` checks that the
Help covers the app.

### Cross-building Windows on Linux

`.github/workflows/mingw-deps.sh` builds the static dependencies and the
toolchain file the Windows job uses; the job runs the tests under Wine.

## Ports

FujiNet's BoIP listener is on **11530** and its web admin UI on **11531**,
continuing the family's table so a standalone `fujinet-pc` or a sibling app
never collides:

| App | BoIP | Web UI |
|---|---|---|
| ADAM | 65216 | 65214 |
| Apple II | 1985 | 64001 |
| CoCo | 65504 | 64002 |
| Intellivision | 65503 | 64003 |
| MSX | 65505 | 64003 |
| Astrocade | 11500 | 11501 |
| ColecoVision | 11502 | 11503 |
| Atari 2600 | 11504 | 11505 |
| NES | 11506 | 11507 |
| Master System | 11508 | 11509 |
| Atari 7800 | 11510 | 11511 |
| H89 | 11512 | 11513 |
| Atari 800 | 11514 | 11515 |
| MS-DOS | 11516 | 11517 |
| Studio II | 11518 | 11519 |
| Odyssey 2 | 11520 | 11521 |
| Arcadia 2001 | 11522 | 11523 |
| Atari 5200 | 11524 | 11525 |
| Channel F | 11526 | 11527 |
| OSI | 11528 | 11529 |
| **ZX Spectrum** | **11530** | **11531** |

## Installing the Flatpak

Each release has `online.fujinet.go.spectrum.gnome.flatpak` and `.kde.flatpak`:

```sh
flatpak install --user online.fujinet.go.spectrum.gnome.flatpak
```

or add the family's remote, `https://fujinetwifi.github.io/fujinet-go-desktop-flatpaks/`.

## Cutting a release

Pushing a `v*` tag builds every platform and, only if all of it passes,
publishes a **draft** release with
`fujinet-go-spectrum-{gnome,kde}-<version>-Linux.{deb,rpm,tar.gz}`,
`fujinet-go-spectrum-<version>-windows.zip` and `-windows-setup.exe`,
`fujinet-go-spectrum-<version>-macos-universal.zip` and
`online.fujinet.go.spectrum.{gnome,kde}.flatpak`. The version is declared in
the tree (`project(… VERSION …)` and both metainfo files, which template it);
`check-version` stops the release if they disagree. Running the workflow by hand
is a dry run.

## Credits

- **FUSE** and **libspectrum**, © Philip Kendall and the Fuse team
  (GPL-2.0-or-later). FUSE's Blip_Buffer and snes_ntsc code is Shay Green's
  (LGPL-2.1-or-later).
- **The ROMs** are © Amstrad, who allow their distribution.
- **SpectraNet** is by Dylan Smith (MIT); the card runs its firmware unmodified.
- **The FujiNet firmware, the card and CONFIG** are the FujiNet project's
  (GPL-3.0).

## Licence

GPL-3.0-or-later. See `COMPLIANCE.md` for per-component provenance and
`LICENSES/` for the texts. "Sinclair", "ZX Spectrum" and "Amstrad" are
trademarks of their owners, used to name the machines emulated; this project is
not affiliated with them.
