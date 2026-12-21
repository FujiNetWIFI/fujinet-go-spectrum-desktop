# tools/roms

`embed-roms.py` compiles two sets of images into every build (see COMPLIANCE.md):

The Spectrum ROMs, from the pinned FUSE release's `roms/` folder (Amstrad
allows their distribution free of charge). The build checks each file's size
and CRC-32 first.

| file          | CRC-32     | machine                         |
|---------------|------------|---------------------------------|
| `48.rom`      | `ddee531f` | 16K, 48K, Spectrum+             |
| `128-0.rom`   | `e76799d2` | 128K: the 128 editor            |
| `128-1.rom`   | `b96a36be` | 128K: 48 BASIC                  |
| `plus2-0.rom` | `5d2e8c66` | +2: the 128 editor              |
| `plus2-1.rom` | `98b1320b` | +2: 48 BASIC                    |
| `plus3-0.rom` | `17373da2` | +2A, +3 (v4.1): the editor      |
| `plus3-1.rom` | `f1d1d99e` | +2A, +3: the syntax checker     |
| `plus3-2.rom` | `3dbf351d` | +2A, +3: +3DOS                  |
| `plus3-3.rom` | `04448eaa` | +2A, +3: 48 BASIC               |

The FujiNet card's images, from the pinned firmware's `pico/roms`:
`fujizx-zxspectrum.bin` (the card's own ROM, GPL-3.0, made into `fujizxrom.h`
by the firmware's `pico/common/tools/mkromh.py`), `config-zxspectrum.bin`
(CONFIG, GPL-3.0) and `spectranet.bin` (the SpectraNet firmware, MIT; notices
in `LICENSES/spectranet-MIT.txt`).
