This is the text of FujiNet Go ZX Spectrum's built-in Help (Help ▸ FujiNet Go
ZX Spectrum Help, or Ctrl+Shift+H; ⌘? on a Mac). The app shows each part only
to the frontend it is about; here you see them all. Every topic below is one
page in the app.

# Getting started

FujiNet Go ZX Spectrum is a Sinclair ZX Spectrum with a FujiNet card in its
edge connector. The computer is FUSE, the Free Unix Spectrum Emulator: the Z80,
the ULA, the AY chip, the tape and the +3's disk drive. The card is the FujiNet
ZX Spectrum card, running its own firmware. FujiNet runs inside the app, so
CONFIG comes up at once and can load programs from the network.

1. **Start the app.** A 48K Spectrum powers on and the card starts CONFIG. See
   [The FujiNet card](#the-fujinet-card).
2. **Pick a program in CONFIG.** Choose a host (the SD folder or a server on
   the network), a file on it and a device slot, then press **BREAK**
   (<kbd>Esc</kbd>) to boot slot 1.
3. **Or get BASIC.** With slot 1 empty, **BREAK** in CONFIG gives you BASIC.
   Or choose **Machine ▸ Card ▸ No card** for a plain Spectrum.
4. **Or open a file.** **File ▸ Open** takes a tape, a snapshot or a +3 disk
   straight from your computer. See [Files and media](#files-and-media).
5. **Type.** What you type on your keyboard is what the Spectrum gets. See
   [The keyboard](#the-keyboard).
6. **Change the computer.** [Preferences](#preferences) picks the model, the
   card, the picture, the sound, the keys and FujiNet.

## This Help

The list on the left has a topic for each part of the app; the search box
above it finds every section that has all the words you type. A **Help**
button in Preferences, the Debugger, the Controllers and Keyboard windows and
the FujiNet console log opens the topic for what it shows, and
<kbd>Ctrl+Shift+H</kbd> does the same for the window you are in.

<!-- only: gnome kde windows -->

<kbd>F1</kbd> does too.

<!-- end -->

The same text is on GitHub, as
[data/help/help.md](https://github.com/FujiNetWIFI/fujinet-go-spectrum-desktop/blob/main/data/help/help.md).

<!-- only: macos -->

On a Mac, the Help menu's search field also finds Help topics.

<!-- end -->

<!-- context: main -->
# The window

The Spectrum's screen fills the window. The header bar (or the toolbar) has
the switch between **FujiNet** and **SpectraNet**, the card's button
(**NMI**), **Reset** and **Power Cycle**. The menus have:

- **File**: **Open…**, **Save Snapshot…**, **Import to SD…**
  (<kbd>Ctrl+Shift+I</kbd>), **Open SD Folder** and **Quit**. See
  [Files and media](#files-and-media).
- **Edit**: **Copy Screen Text** (<kbd>Ctrl+Shift+C</kbd>), **Paste**
  (<kbd>Ctrl+Shift+V</kbd>) and **Cancel Paste**. See
  [Paste and copy](#paste-and-copy).
- **Machine**: **Model** (see [The models](#the-models)), **Card** (see
  [The FujiNet card](#the-fujinet-card)), **Reset**, **Power Cycle**
  (<kbd>Ctrl+Shift+R</kbd>), **Pause** and **Preferences…**.
- **Tape** and **Disk**: see [Files and media](#files-and-media).
- **View**: **Controllers** (<kbd>F9</kbd>), **Keyboard** (<kbd>F10</kbd>),
  **Debugger** (<kbd>F12</kbd>), **Full Screen** (<kbd>F11</kbd>), **Border**
  and **Key Mode**.
- **FujiNet**: the web UI, the console log, and Restart FujiNet. See
  [The FujiNet menu](#the-fujinet-menu).
- **Help**: this Help and About.

The status line shows the model, what the card is doing with a dot that is lit
while the card is linked to FujiNet, and the tape: its file, the block it is
at and whether it is playing.

Drop a file on the window to open it, as **File ▸ Open** does.

The app's own shortcuts use Ctrl and Shift together, or the function keys,
because <kbd>Ctrl</kbd> with a letter is the Spectrum's **SYMBOL SHIFT**.

<!-- only: windows -->

Preferences is <kbd>Ctrl+Shift+,</kbd> on Windows.

<!-- end -->

<!-- only: gnome kde macos -->

Preferences is <kbd>Ctrl+,</kbd>.

<!-- end -->

## Reset, power and pause

- **Reset** presses the reset button. The card restarts what it last booted,
  or CONFIG.
- **Power Cycle** switches the Spectrum off and on: the memory is cleared, and
  the card starts CONFIG (or SpectraNet) as at power-on.
- **Pause** stops the Spectrum where it is; the picture stays.

## The picture

**View ▸ Border** (or Preferences ▸ Display) picks how much of the border
shows:

| Border | Shows |
|---|---|
| Full | 320 x 240: what a TV shows |
| Small | 288 x 216 |
| None | 256 x 192: the screen alone |

The machine runs at about 50.08 Hz, the Spectrum's frame rate.

<!-- context: models -->
# The models

Machine ▸ Model (or Preferences ▸ Machine ▸ **Model**) picks the computer,
which takes a power cycle. All seven are FUSE's.

| Model | Is |
|---|---|
| ZX Spectrum 16K | 1982: 16K of RAM |
| ZX Spectrum 48K | 1982: 48K of RAM; the default |
| ZX Spectrum+ | 1984: a 48K in the Plus case, with its hard keyboard |
| ZX Spectrum 128 | 1986: 128K of RAM in eight banks, the AY sound chip, the 128 editor |
| ZX Spectrum +2 | 1986, Amstrad, grey: a 128 with a datacorder and two joystick sockets |
| ZX Spectrum +2A | 1987, black: the +3's ROMs and paging, a datacorder, two joystick sockets |
| ZX Spectrum +3 | 1987: a +2A with a 3 inch disk drive in place of the datacorder |

A snapshot can change the model: one saved on a 128 starts a 128.

CONFIG needs 48K, so on a 16K Spectrum the card goes to BASIC and the **%**
statements are the way to use FujiNet. The **%** statements belong to 48
BASIC. On a 128 or +2 they work in 128 BASIC too. On a +2A or +3, choose 48
BASIC from the opening menu first: +3 BASIC checks each line itself and calls
a **%** statement a mistake.

## The ROMs

The Spectrum's ROMs are built in, so there is nothing to import. Preferences ▸
Machine ▸ **Built-in ROMs** lists them with their checksums.

| Model | ROMs |
|---|---|
| 16K, 48K, Spectrum+ | 48 BASIC |
| 128 | 128 editor, 128: 48 BASIC |
| +2 | +2 editor, +2: 48 BASIC |
| +2A, +3 | +3 editor (v4.1), +3 syntax checker, +3DOS, +3: 48 BASIC |

The ROMs are Amstrad's, who allow them to be distributed. See
[About and licences](#about-and-licences).

<!-- context: media -->
# Files and media

**File ▸ Open…** (or drop a file on the window) takes:

| Kind | Files |
|---|---|
| Tape | `.tap` `.tzx` `.pzx` `.csw` `.wav` |
| Snapshot | `.sna` `.z80` `.szx` `.sp` `.snp` `.zxs` |
| Disk (+3 only) | `.dsk`, into drive A |
| Zip | a `.zip` holding one of the above |

A tape starts loading: the app types **LOAD ""** for you, as FUSE does. A
snapshot replaces the machine's state and may change the model. A disk goes
into the +3's drive A. Anything else is refused with the reason.

<!-- only: gnome kde -->

Open is <kbd>Ctrl+Shift+O</kbd> and Save Snapshot is <kbd>Ctrl+Shift+S</kbd>.

<!-- end -->

<!-- only: macos -->

Open is ⌘O and Save Snapshot is ⌘S.

<!-- end -->

## Save Snapshot

**File ▸ Save Snapshot…** writes the whole machine to a `.szx`, `.z80` or
`.sna` file. `.z80` and `.sna` are the common formats other emulators read.

## Import to SD

**File ▸ Import to SD…** (<kbd>Ctrl+Shift+I</kbd>) copies a file into
FujiNet's SD folder: a cartridge (`.rom`), tape or snapshot for CONFIG to boot,
or any file a program reads through FujiNet. **Open SD Folder** shows the
folder in your file manager.

## The Tape menu

The tape deck is FUSE's, beside the card's.

- **Insert…** loads a tape file without starting it.
- **Play/Stop** (<kbd>Ctrl+Shift+P</kbd>) starts or stops it.
- **Rewind** goes back to the start.
- **Eject** takes the tape out.

The status line shows the tape's file, its block and whether it plays.
Preferences ▸ Machine has the tape settings: **Tape traps** load a tape
instantly through the ROM's LOAD; **Fast loading** runs the machine flat out
while a tape plays; **Accelerate loaders** speeds turbo and custom loaders.
With traps off, the tape plays in real time, border stripes and all.

## The Disk menu

On the +3 only. **Insert…** puts a `.dsk` image in drive A, and **Eject**
takes it out. The +3 has the one drive.

<!-- context: card -->
# The FujiNet card

The FujiNet card plugs into the Spectrum's edge connector and does three
things, one at a time:

- **FujiNet**: the card's own ROM. CONFIG at power-on, the **%** statements in
  BASIC, programs from FujiNet, and the card's NMI menu.
- **SpectraNet**: the card runs the real SpectraNet firmware (Dylan Smith's
  Ethernet interface for the Spectrum) and reaches the network through
  FujiNet. Programs written for SpectraNet work.
- **Off**: no card in the slot. A plain Spectrum.

Machine ▸ Card, Preferences ▸ Machine ▸ **Card**, and the **FujiNet** and
**SpectraNet** switch in the header bar all pick one. Switching powers the
Spectrum off and on. SpectraNet starts at power-on, as on the real card, which
keeps the choice in its settings. With **Off**, the switch is dimmed.

## CONFIG

CONFIG is FujiNet's program for choosing what to load. It keeps two lists: the
**host slots**, where programs come from (the SD folder, which CONFIG calls
SD, or a server on the network), and the eight **device slots**, where you put
what you have chosen, as you would put a tape in a recorder.

- Press <kbd>Enter</kbd> on a host to open it and list its files; a name
  ending in **/** is a folder, and the Spectrum's cursor keys go in and out.
- Press <kbd>Enter</kbd> on a file to choose a device slot for it (read only),
  or <kbd>W</kbd> for read/write.
- **BREAK** (<kbd>Esc</kbd>) boots slot 1, or gives BASIC when it is empty.
- <kbd>F</kbd> filters the list, <kbd>C</kbd> copies a file between hosts,
  <kbd>E</kbd> edits a host slot, and <kbd>K</kbd> shows the card's settings.

The card in this version boots only a 16K cartridge image (`.rom`) from
slot 1. For a tape, a snapshot or a +3 disk in slot 1 the app does what the
card can't yet: it fetches the file through the card's FujiNet link and loads
it as **File ▸ Open** does (for a tape, it types `LOAD ""`). The status line
shows it loading. A real card says "No boot image in slot 1." for these until
FujiNet's firmware learns tapes and snapshots. The FujiNet ZX Spectrum User's
Manual has the whole of CONFIG.

## The card button

The **NMI** button in the header bar is the card's button: it presses while the
mouse button is down. A short press stops the program and shows the FujiNet
menu: return to the program, save a snapshot, reset to BASIC or to CONFIG. The
card's manual lists the rest. A cartridge has the button to itself, as on an
Interface 2.

In SpectraNet mode the button is SpectraNet's: a press gives SpectraNet's own
menu, and holding it for two seconds goes back to FujiNet's CONFIG until the
next power-on. The Controllers window has the same button.

## Card settings

Machine ▸ Card (and Preferences ▸ Machine) has three things the card does that
can be turned off:

- **% Statements** (RST 8): the **%** statements work in 48 BASIC.
- **ZX Printer**: the card answers port FBh as a ZX Printer. **LPRINT**,
  **LLIST** and **COPY** then print through FujiNet's printer. Choose an
  Epson printer in FujiNet's web UI.
- **Kempston Port**: the card's joystick plug is a Kempston joystick. See
  [Joysticks and gamepads](#joysticks-and-gamepads).

They are bits of the card's settings: `%card` in BASIC shows them as a number,
adding 1 for the **%** statements, 2 for the ZX Printer, 4 for the joystick and
8 for SpectraNet. CONFIG changes them too (<kbd>K</kbd>).

## The % statements

Everything CONFIG does can be done from BASIC with statements that begin with
**%**. At the start of a line the cursor is **K**, and a letter would give a
keyword, so type the **%** first (**SYMBOL SHIFT** and **5**; in Natural
keys just type <kbd>%</kbd>), then the word letter by letter.

| Statement | Does |
|---|---|
| `%info` | FujiNet's settings |
| `%wifi` | the network, or join one: `%wifi "name","password"` |
| `%scan` | the networks FujiNet hears |
| `%time` | the date and time |
| `%hosts` | the host slots; `%host n,"name"` fills one |
| `%cat` | list a folder: `%cat 1,"/zx/tapes"` |
| `%devices` | the device slots |
| `%mount` | `%mount d,h,"file"` puts a file in device slot d |
| `%umount` | `%umount d` empties slot d |
| `%boot` | load slot 1, or `%boot d` |
| `%config` | start CONFIG |
| `%card` | the card's settings, or set them |
| `%snapdir` | where the NMI menu's snapshots go |
| `%lprint` | LPRINT and LLIST print on FujiNet |
| `%aload`, `%asave` | load and save a file in memory |
| `%open`, `%close` | join a stream to the network |

File names are FujiNet's: `N:SD:///zx/mine.tap` is a file on the SD card, and
`N:TNFS://fujinet.online/zx/x.tap` one on a server. The Programmer's Manual
explains the last three statements.

## SpectraNet

In SpectraNet mode the card starts SpectraNet instead of CONFIG, shows the
address FujiNet has, and leaves you in BASIC. SpectraNet's own statements reach
its own kind of file server, TNFS, which FujiNet's servers are too:
`%mount 0,"tnfs://fujinet.online/"`, then `%cat` and `%tapein "name.tap"`.
FujiNet's CONFIG and **%** statements are not there until you hold the card's
button for two seconds, or switch to **FujiNet**.

SpectraNet sends each piece of a file as one message, and the card passes on
only about 360 bytes in one. Saving to a server from SpectraNet may fail;
loading is not affected.

## The card's state

The status line shows the card's mode as it reports it (a cartridge it booted
counts as FujiNet), its link to FujiNet (a dot, lit while linked), and whether
its window is in. The Debugger's Card and I/O tab shows more.

## The FujiNet menu

- **Open Web UI** opens FujiNet's settings page in your browser, at
  `http://127.0.0.1:11531/`. Only this computer can reach it.
- **Console Log** shows what FujiNet prints. See
  [The console log](#the-console-log).
- **Restart FujiNet** starts it again.

<!-- context: fujilog -->
## The console log

The FujiNet Console Log window shows FujiNet's own messages as they come,
following the end while you are at the bottom. It is also kept in
`fujinet-console.log` in the app's `fujinet` folder.

## Turning it off

Preferences ▸ FujiNet ▸ **Enable FujiNet** turns the FujiNet off. The card
then reports *link down*, and CONFIG has nothing to list.

## An external FujiNet

Preferences ▸ FujiNet ▸ **Use external FujiNet** skips the built-in FujiNet
and dials another FujiNet instance at the address you give, for example
`192.168.1.20:11530`. Leave the field empty for `127.0.0.1:11530`. Set that
instance's `[BOIP]` section to listen there (`enabled=1`, `host`, `port`). The
card dials out, so the other FujiNet can start before or after it. The web UI
and the console log belong to the built-in FujiNet, so they say the FujiNet is
external. The Debugger's FujiNet tab still shows the traffic.

## Behind the scenes

- The card and FujiNet talk over TCP port 11530 on 127.0.0.1 (the BoIP
  port), and the web UI is on port 11531. Nothing from outside can reach
  either.
- FujiNet's settings are `fnconfig.ini` in the app's `fujinet` folder.
- The card's settings are kept in the app's settings, as the real card keeps
  them in its flash.

# The keyboard

The Spectrum has 40 keys, each with up to six meanings: its character, a
keyword (**K** mode), a symbol under **SYMBOL SHIFT**, and extended-mode
words. The Spectrum+ and the Amstrad models add keys that press two of the 40
together (**EDIT**, **DELETE**, the arrows, **BREAK**). The Keyboard window
shows each model's own. See [The Keyboard window](#the-keyboard-window).

## Natural and positional keys

The app turns your keys into the Spectrum's in one of two ways (View ▸ Key
Mode, or Preferences ▸ Input ▸ **Key mode**):

- **Natural** (the default): what you type is what the Spectrum gets, held for
  as long as you hold the key. Letters, digits, <kbd>Space</kbd> and
  <kbd>Enter</kbd> are themselves. <kbd>Shift</kbd> is **CAPS SHIFT**.
  <kbd>Ctrl</kbd> and <kbd>Alt</kbd> are **SYMBOL SHIFT**. The punctuation a PC
  keyboard has in other places (`"` `;` `:` `<` `>` `=` `+` `-` `*` `/` `?`
  `,` `.` `'` `(` `)` `#` `$` `%` `&` `@` `_` `!`) is typed as **SYMBOL SHIFT**
  and the Spectrum key that makes it. Use this for BASIC, CONFIG and
  programs that read text.
- **Positional**: each of your keys is the Spectrum key in the same place on
  the matrix, held as long as you hold yours. Use this for games and for
  remapping.

In Natural mode these keys also work:

| Your key | The Spectrum's |
|---|---|
| Backspace | DELETE (CAPS SHIFT and 0) |
| Arrow keys | CAPS SHIFT and 5, 6, 7, 8 |
| Esc | BREAK (CAPS SHIFT and SPACE) |

In both modes the keypad's <kbd>8</kbd> <kbd>2</kbd> <kbd>4</kbd> <kbd>6</kbd>
and <kbd>0</kbd> are joystick 1 by default.

## Default keys

In Positional mode, by place on a US keyboard:

| Spectrum key | Your key |
|---|---|
| 1 to 0, Q to P, A to L, Z to M | the same |
| CAPS SHIFT | Left Shift |
| SYMBOL SHIFT | Left Ctrl |
| ENTER | Enter |
| SPACE | Space |

Every key can be changed: see [Changing the controls](#changing-the-controls).
The app's own keys (<kbd>F1</kbd>, <kbd>F5</kbd>, <kbd>F7</kbd> to
<kbd>F12</kbd>) never reach the Spectrum.

## Paste and copy

**Paste** types the text on the clipboard into the Spectrum, a key at a time,
at the speed its keyboard scan takes it, and waits longer at each line end.
**Cancel Paste** stops it. Characters the Spectrum's keyboard cannot make are
left out.

In 48 BASIC, a letter at the start of a statement is a keyword (the 48K's **K**
mode), so pasted program text has to be typed the way the Spectrum takes it.
The 128 and the +3 editors spell keywords out.

**Copy Screen Text** puts the characters on the screen on the clipboard,
read against the 48 BASIC font and the card's own.

# Joysticks and gamepads

The Spectrum had no joystick port of its own, so there are several ways to
connect one, and a game picks one in its menu. This app has two joysticks.
Each has an interface, which decides what the Spectrum sees:

- **Kempston**: the card's joystick plug, a 9-pin DE9 for an Atari-style
  joystick. The program reads it with `IN 31`. It needs the card's **Kempston
  Port** setting on.
- **Sinclair 1** and **Sinclair 2**: Sinclair's Interface 2 sockets, which
  press the keys 6 to 0 (Sinclair 1) or 1 to 5 (Sinclair 2). The +2, +2A and
  +3 have these sockets built in.
- **Cursor**: keys 5, 6, 7, 8 and 0, for programs that take the cursor keys.
- **None**.

Joystick 1 starts as Kempston and joystick 2 as Sinclair 1. Change them in
Preferences ▸ Input or under each joystick in the Controllers window.

## Gamepads

Gamepads are joysticks: the first one you connect is joystick 1, the second
joystick 2. The D-pad and the left stick move it, and **A** and **B** (the
south and east face buttons) fire. Preferences ▸ Input can fix a gamepad to a
joystick; the app remembers it by the gamepad's name. **Enable gamepads** turns
them all off.

## Changing the controls

The Controllers window (<kbd>F9</kbd>) and the Keyboard window (<kbd>F10</kbd>)
have **Map** buttons. Press **Map**, click a part, then press a key or a
gamepad button. A key or button already in use moves to the new job (the old
one is named). **Clear** removes one; **Defaults** puts them all back.
Preferences ▸ Input lists every binding.

The Spectrum's 40 keys are used in Positional mode; in Natural mode your
characters go to the Spectrum whatever the table says, and only the joysticks
and the system actions (Reset, Power Cycle, the card's button, the switch,
Play) keep their keys.

<!-- context: controllers -->
# The Controllers window

The Controllers window (<kbd>F9</kbd>) is a strip of the model's own case (the
48K's black with the rainbow flash, the Spectrum+ and the 128, the +2's grey
with its datacorder, the black +2A and the +3 with its drive), the card's
parts, and the two joysticks. It follows the model you run.

- **RESET** (on the models that have the button) and **POWER** (a power
  cycle).
- **NMI**: the card's button. Hold the mouse button on it for a long press.
- The **FujiNet | SpectraNet** switch: click it to change mode, which power
  cycles.
- The two joysticks are Competition Pro sticks. Drag from the middle to move
  one; click its arrows and its two fire buttons (both are fire). Under each,
  a menu picks its interface: Kempston, Sinclair 1, Sinclair 2, Cursor or
  None. A label over each names the socket it is in.

Everything held, from any keyboard, gamepad or the mouse, lights up in the
window, so it is also a tester for your keys and gamepads.

**Map** turns the window into the bindings editor: click a part, then press a
key or a gamepad button. **Show bindings** labels each part with what drives
it.

<!-- context: keyboard -->
# The Keyboard window

The Keyboard window (<kbd>F10</kbd>) is the model's keyboard as it looks, with
its own legends:

- **16K and 48K**: 40 rubber keys on the black and silver plate. On each key
  its character and **K**-mode keyword and, in red, its **SYMBOL SHIFT**
  symbol; above it in green its extended-mode word, below it in red its
  extended and **SYMBOL SHIFT** word; over the digits their colours and
  **CAPS SHIFT** functions.
- **Spectrum+ and 128**: 58 hard black keys with every legend on the key and
  the extra keys: **EDIT**, **CAPS LOCK**, **TRUE VIDEO**, **INV. VIDEO**, the
  arrows, **DELETE**, **GRAPH**, **EXTEND MODE**, **BREAK**, and two **CAPS
  SHIFT** and **SYMBOL SHIFT**.
- **+2**: the Amstrad keyboard in grey. **+2A and +3**: the same in black.

Click a key to press it; it is held while the mouse button is, and a key that
is two keys at once presses both. Everything held lights up, from any source.
**Map** binds a key to a single-key cap.

# Preferences

Preferences set up the Spectrum. The machine settings apply with a power
cycle, which the app does when Preferences closes. The picture, the volume and
the controls apply at once. The settings are one file, shared by the GNOME and
KDE apps.

<!-- only: macos -->

On a Mac this window is called **Settings** (in the app menu), and has a
pane for each of Machine, Display, Audio, Input and FujiNet.

<!-- end -->

<!-- context: prefs/Machine -->
## Machine settings

- **Model**: one of the seven (see [The models](#the-models)).
- **Tape traps**, **Fast loading**, **Accelerate loaders**: see
  [The Tape menu](#the-tape-menu).
- **Issue 2 keyboard**: the 48K's Issue 2 keyboard behavior, which some old
  games need. Off by default.
- **Card**: FujiNet, SpectraNet or No card. Changing it power cycles at once.
- **% statements**, **ZX Printer**, **Kempston port**: see
  [Card settings](#card-settings).
- **Built-in ROMs**: the ROMs the model runs, with their checksums.

<!-- context: prefs/Display -->
## Display settings

- **Border**: Full, Small or None (see [The picture](#the-picture)).
- **Aspect**: a TV's shape (4:3 with the full border) or square dots.
- **Smooth scaling**: blend the pixels when the picture is stretched, instead
  of keeping them sharp.

<!-- context: prefs/Audio -->
## Audio settings

- **Enable audio**: open the system audio device. Applies when Preferences
  closes.
- **Volume**: 0 to 100.
- **AY stereo**: how the 128K family's three AY channels are placed: Mono, ACB
  or ABC. ACB is the default.

The beeper plays on every model; the AY is on the 128, +2, +2A and +3.

<!-- context: prefs/Input -->
## Input settings

- **Key mode**: Natural or Positional (see
  [Natural and positional keys](#natural-and-positional-keys)).
- **Joystick 1 interface** and **Joystick 2 interface**: see
  [Joysticks and gamepads](#joysticks-and-gamepads).
- **Enable gamepads**, and a row for each gamepad connected, to fix it to
  joystick 1 or 2, or leave it on Automatic.
- **Controls**: open the Controllers window, or put every binding back to its
  default. The bindings table lists them all.

<!-- context: prefs/FujiNet -->
## FujiNet settings

- **Enable FujiNet**: run the built-in FujiNet.
- **Use external FujiNet**: dial another instance instead.
- **Address**: its `host:port`, or just a port (see
  [An external FujiNet](#an-external-fujinet)).
- **Web UI**: the address of the built-in FujiNet's settings page.
- **SD folder**: where CONFIG's SD host is.

## The settings file

The settings file is `settings.ini` (see [Files and folders](#files-and-folders)).
The keys the app sets:

| Key | Is |
|---|---|
| `machine` | 0 16K, 1 48K, 2 Spectrum+, 3 128, 4 +2, 5 +2A, 6 +3 |
| `card_mode` | 0 FujiNet, 1 SpectraNet, 2 No card |
| `card_settings` | the card's settings, as `%card` numbers them |
| `tape_traps` | 1 or 0 |
| `fastload` | 1 or 0 |
| `accelerate_loader` | 1 or 0 |
| `issue2` | 1 or 0 |
| `tape_name` | the tape in the deck; written by the app |
| `border` | 0 full, 1 small, 2 none |
| `aspect` | 0 a TV's shape, 1 square dots |
| `smooth` | 1 or 0 |
| `volume` | 0 to 100 |
| `enable_audio` | 1 or 0 |
| `ay_stereo` | 0 mono, 1 ACB, 2 ABC |
| `key_mode` | 0 Natural, 1 Positional |
| `joy1_type`, `joy2_type` | 0 none, 1 Kempston, 2 Sinclair 1, 3 Sinclair 2, 4 Cursor |
| `enable_gamepad` | 1 or 0 |
| `pad_assign` | the gamepads fixed to a joystick; written by the app |
| `bindings` | the keys and buttons changed from the defaults |
| `enable_fujinet` | 1 or 0 |
| `fujinet_external` | 1 or 0 |
| `fujinet_external_addr` | `host:port` |

# Debugger

The Debugger (<kbd>F12</kbd>) stops the Spectrum and shows what it is doing. It
has thirteen tabs; closing it lets the Spectrum go on as it was. The Z80's
registers sit in a strip under the tabs: AF, BC, DE, HL, IX, IY, SP and PC,
the alternate set, I, R, the interrupt mode and IFF1 and IFF2, the flags S, Z,
H, P/V, N and C, the T-states, the frame and the beam's line. Edit a value
while stopped and press <kbd>Enter</kbd>.

| Button | Does |
|---|---|
| Stop or Run (<kbd>F5</kbd>) | Stops before the next instruction, or runs on |
| Step (<kbd>F7</kbd>) | One instruction |
| Step Over (<kbd>F8</kbd>) | Over a CALL, an RST or a block instruction such as LDIR |
| Step Out (<kbd>Shift+F8</kbd>) | On until the routine returns |
| Frame | On to the next frame |
| Scanline | On to the next line of the picture |
| Run to Cursor | On to the line selected in the Disassembly |
| Clear Breakpoints | Removes every breakpoint |
| Break at | A symbol name or hex address, then <kbd>Enter</kbd> |
| Load Symbols | Loads a symbol file |
| Save | Writes the disassembly, memory, the screen, the BASIC listing or the state to a file |
| Pop Out | Moves the tab into a window of its own; **Dock** puts it back |
| Help | Opens the topic of the tab that shows |

Beside them, the Debugger says why the Spectrum stopped: a step, a breakpoint
and its address, a port access, a BASIC line, or a memory write with what it
wrote and what it replaced. Every stop brings the views back to where the
machine is.

The Debugger only engages while it is open. The FujiNet trace is the
exception: it records from the start of the session.

<!-- context: debugger/console -->
## Console

Type a command and press <kbd>Enter</kbd>; **help** lists them all, and
<kbd>Tab</kbd> completes commands, registers, system variables and labels. The
list, as the prompt prints it:

```
step [n]               run n instructions (F7)
over                   step over a CALL, RST or block instruction (F8)
out                    run until the routine returns (Shift+F8)
run | stop             go / break
runto <addr>           run until PC = addr
scanline [n] | frame [n]   run until the beam has moved n lines / n frames
break <addr>[-<end>] [cond]            execute breakpoint
bpr | bpw | bpa <addr>[-<end>] [cond]  CPU data read / write / either
bpin | bpout <port>[-<end>] [cond]     an IN from / an OUT to a port (16-bit)
bline <n>              stop when BASIC reaches line n
delete <id|addr> | enable <id> | disable <id> | clear | breaks
print <expr>           e.g. print hl, print [$5C3A], print w[PPC], print ram[$14000]
regs                   the Z80's registers, the stack, the beam
set <reg> <expr>       e.g. set pc $0556, set a 0, set z 1 (A F BC DE HL IX IY SP PC
                       AF' BC' DE' HL' I R IM IFF1 IFF2 S Z H P/V N C)
mem <space> <addr> [len]    dump memory (no side effects); space is cpu (default),
                       ram (every bank, bank n at n*$4000), rom or card (page n at n*$1000)
poke <space> <addr> <v...>  write memory (RAM, the card's RAM; ROM is not writable)
stack                  the words at SP
video [section]        the ULA: cell registers colours rows writes timing
screen                 the screen as text
keys | ay | paging     the keyboard matrix; the beeper and the AY; $FE, $7FFD, $1FFD
tape                   the tape
card | w5100           the FujiNet card; SpectraNet's W5100 sockets
basic [vars]           the BASIC program, or its variables
label <addr> [name] | labels [file]
disasm [addr] [n]
trace [on|off|clear|n] record / show the last n instructions
watch [space] [expr|lo-hi]  add to / list the watch list; unwatch <n|all>
find [space] [hex] <bytes> | find [space] text <string>   search a stopped space
save <dis|mem|ram|scr|screen|text|basic|regs> <file>
```

The short forms are `s` (step), `o` (over), `g` and `go` (run), `bp` (break),
`bl` (breaks), `p` (print), `r` (regs), `m` (mem), `d` (disasm), `input` (keys)
and `sound` (ay); `?` is **help**.

An address (after `break`, `bpr`, `bpw`, `bpa`, `bpin`, `bpout`, `runto`,
`disasm`, `mem`, `poke`, `label` and `delete`) reads a bare number of one to
four digits as hex, as the windows' address boxes do: `break 38` stops at
`$0038`. Everywhere else (`print`, `step 10`) a bare number is decimal.

Expressions take numbers as `$5C3A`, `0x5C3A`, `5C3Ah`, decimal `23610`,
binary `%1010` and octal `o17`; the registers `a f b c d e h l af bc de hl ix
iy sp pc i r`, the alternates `af'` `bc'` `de'` `hl'`, and the flags `sf zf hf
pf nf cf`; `[addr]` for a byte and `w[addr]` for a little-endian word (reading
has no side effects); `cpu[]`, `ram[]`, `rom[]` and `card[]` for the four
memory spaces; labels and the system variables by name (`PPC`, `NEWPPC`,
`ERR_SP`, `PROG`, `VARS`, `E_LINE`, `FRAMES` and the rest); `tstates`, `line`
and `frame`; and C's operators with C's precedence. A breakpoint's condition
can also use `value`, `addr` and `old` (the value before a write; the same as
`value` for a read or an execute).

<!-- context: debugger/disassembly -->
## Disassembly

The code around PC, with labels, the bytes, and a red dot for each
breakpoint (grey when it is disabled). Click a dot's place to set or clear
one. The PC's line is highlighted, and **Follow PC** keeps it a third of the
way down the view. A target's label shows as a comment, such as a card window
address.

<!-- context: debugger/memory -->
## Memory

Memory as hex and text, in one of four spaces:

| Space | Is |
|---|---|
| CPU | what the Z80 sees now, $0000 to $FFFF; reading has no side effects |
| RAM banks | every RAM bank, bank n at n times $4000 (on a 48K, banks 5, 2 and 0 at $4000, $8000 and $C000) |
| ROMs | every ROM, ROM n at n times $4000 |
| Card pages | the FujiNet card's 256 pages of 4K: its ROM, CONFIG, the W5100, the mailbox, the staged cartridge and its RAM; the rest read $FF |

The memory map names what is mapped where, such as the ROM in place, the
screen, the system variables, the RAM bank at $C000 and the card's window.
**Go To** takes an address, a label or a range; **Poke** changes bytes (RAM and
the card's RAM; ROM is not writable); **Find** searches for hex bytes or
text.

<!-- context: debugger/breakpoints -->
## Breakpoints

Every breakpoint, with an optional condition and how many times each has hit:

| Type | Stops |
|---|---|
| Exec | before the instruction at the address runs |
| Read | on a data read, not an opcode fetch |
| Write | on a write |
| Access | on a read or a write |
| Port In | on an IN from a port in the range |
| Port Out | on an OUT to a port in the range |
| BASIC line | when the interpreter reaches that line |

Add, enable, disable and remove them here; **Clear Hits** zeroes the counts.

<!-- context: debugger/watches -->
## Watches

Addresses, labels, ranges or expressions you want to keep an eye on, with
their values each time the Spectrum stops. **Break on Change** puts a write
breakpoint on a watch; **Show in Memory** opens it in the Memory tab.

<!-- context: debugger/card -->
## Card and I/O

The FujiNet card: its mode as it runs, whether its window is in (and so the ROM
held off), the page in each of its four 4K slots, its settings and what it
thinks the machine is, whether its NMI is up, the Kempston joystick's bits on
its DE9, and the mailbox (the acknowledge sequence, status, error, and the boot
state with its percentage). In SpectraNet mode, the trap address and the four
W5100 sockets: status, port and bytes waiting.

Below it, the Spectrum's own I/O: the keyboard matrix (the eight half-rows and
the keys held), port $FE (border, MIC, EAR), the paging ports $7FFD and $1FFD
(the RAM bank at $C000, the ROM, the lock, special paging, the disk motor), the
AY registers, the beeper, the tape (loaded, playing, block), and both
joysticks as the machine sees them. The log lists every access to those ports
while the Debugger is open.

<!-- context: debugger/trace -->
## Trace

With **Record** on, every instruction goes into a ring of the last 65,536,
with the registers. **Filter** shows all, only branches (jumps, calls,
returns, RST and DJNZ), or a range of addresses. Nothing records while the
machine is parked or the card holds it in reset.

<!-- context: debugger/history -->
## History

The same ring, read when the Spectrum stops: what led up to here.

<!-- context: debugger/video -->
## Video

The screen as the ULA makes it. **View** picks:

| View | Shows |
|---|---|
| Display | the last finished frame, border and all |
| Bitmap | the display file alone, ink white on paper black |
| Beam | the frame as the beam draws it, the rest last frame's, dimmed |
| Attributes | the attribute file as ink-on-paper swatches |
| Charset | the font CHARS points at, and the UDGs |

**Zoom** enlarges it, and the overlays mark the screen's outline, the cells,
the beam's line, the cells written this frame and the cells that changed. Point
at a cell for its address, attribute, bitmap bytes and who wrote it last;
click to pin it. **Break on writes** stops the Spectrum at the next write to
the pinned cell. On the right: **Cell**, **Registers** ($FE, and $7FFD and
$1FFD where the model has them), **Colours** (the 16 colours and how many cells
use each), **Rows**, **Writes** (the log of screen writes) and **Timing**.

<!-- context: debugger/sound -->
## Sound

The beeper (the level of $FE bit 4 and the writes that changed it) and, on the
128K family, the AY: the registers, the three tones in hertz, the noise, and
the writes to $FFFD and $BFFD that changed them.

<!-- context: debugger/symbols -->
## Symbols

Every label the Debugger knows: 48 BASIC's routines, the system variables, the
screen, the FujiNet card's entry points and ports, and the ones you load or
name. **Filter** narrows the list; double-click one to see it in the
Disassembly. **Load Symbols** takes a z88dk `.map`, an sjasmplus or pasmo
symbol list, or a plain list of `ADDRESS name` lines; **Clear Symbols**
forgets the loaded ones.

<!-- context: debugger/basic -->
## BASIC

The BASIC program in memory, with its keywords spelled out, and its variables.
The line the interpreter is on is highlighted in the accent colour, and under
the listing are its line and statement and whether a program is running. Type
a line number in **Break at line** and press <kbd>Enter</kbd> (or **Break**) to
stop when the interpreter reaches that line. It shows in the Breakpoints tab as
type BASIC line. The console's `basic` and `basic vars` print the same, and
**Save** writes the listing to a file.

<!-- context: debugger/fujinet -->
## FujiNet

Every FujiBus packet between the card and FujiNet since the app started, each
way, with its device, command and length; the same exchange repeated back to
back shows once with a count. The card's link, mailbox and, in SpectraNet mode,
its sockets are above.

# Files and folders

The app keeps its settings in one file, and everything else in its data
folder:

<!-- only: linux -->

On Linux, the settings are `~/.config/fujinet-go-spectrum/settings.ini` and
the data is in `~/.local/share/fujinet-go-spectrum` (or under
`$XDG_CONFIG_HOME` and `$XDG_DATA_HOME`). The GNOME and KDE apps share them.
As a Flatpak, they are under `~/.var/app/`, in the app's own folder.

<!-- end -->

<!-- only: windows -->

On Windows, the settings are `%APPDATA%\fujinet-go-spectrum\settings.ini` and
the data is in `%LOCALAPPDATA%\fujinet-go-spectrum`.

<!-- end -->

<!-- only: macos -->

On a Mac, the settings are `~/.config/fujinet-go-spectrum/settings.ini` and the
data is in `~/.local/share/fujinet-go-spectrum`.

<!-- end -->

In the data folder, `fujinet` holds `fnconfig.ini`, the SD folder (`SD`) and
the console log.

# Troubleshooting

- **The Spectrum shows the card's CONFIG, not BASIC**: that is the card. Press
  **BREAK** (<kbd>Esc</kbd>) for BASIC, or choose **No card**.
- **link down**: FujiNet is off, not started yet, or the external address is
  wrong. The card tries again every second; check Preferences ▸ FujiNet.
- **A % statement is a mistake**: on a +2A or +3 you are in +3 BASIC. Choose 48
  BASIC from the menu, or turn on **% statements** in the card's settings.
- **CONFIG does not start on a 16K Spectrum**: it needs 48K. Use the **%**
  statements.
- **A tape does not load**: a tape with its own loader needs real-time
  loading: turn **Tape traps** off. A tape for a 128 needs a 128 model.
- **A game doesn't see keys held**: switch to Positional keys.
- **The joystick does nothing**: the game must be set to the interface the
  joystick has (see [Joysticks and gamepads](#joysticks-and-gamepads)). A
  Kempston joystick needs the card's **Kempston Port** setting on.
- **A gamepad does nothing**: it may not be on the joystick you expect (see
  [Gamepads](#gamepads)), or its buttons may be given other jobs.
- **No sound**: the audio device could not be opened, Pause is on, or
  **Enable audio** is off.
- **A port is taken**: another program is using 11530 or 11531. Close the
  other FujiNet, or point the app at it with **Use external FujiNet**.

# About and licences

FujiNet Go ZX Spectrum is free software under the GNU General Public License,
version 3 or later. Copyright © 2026 Thomas Cherryhomes.

- **The Spectrum** is FUSE 1.10.2 and libspectrum 1.9.0, copyright Philip
  Kendall and the Fuse team (GPL-2.0-or-later). Some of FUSE's sound and
  scaler code is the Blip_Buffer and snes_ntsc libraries (LGPL-2.1-or-later).
- **The Spectrum's ROMs** are copyright Amstrad, who allow them to be
  distributed but keep the copyright. They are built in.
- **The FujiNet card's firmware and CONFIG** (GPL-3.0) run as the real card
  does.
- **SpectraNet's firmware** is copyright Dylan Smith and others (MIT).
- **The FujiNet firmware** (GPL-3.0-or-later) runs inside the app.

COMPLIANCE.md in the source has the details, and the licence texts are in
LICENSES.

[fujinet.online](https://fujinet.online/) ·
[Report an issue](https://github.com/FujiNetWIFI/fujinet-go-spectrum-desktop/issues)
