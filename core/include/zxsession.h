/*
 * zxsession -- the toolkit-agnostic desktop session for FujiNet Go ZX Spectrum.
 *
 * Owns the emulator (a ZX Spectrum on FUSE 1.10.2, run on its own paced thread,
 * see core/zx/host.h), the FujiNet card in its edge connector (the card's own
 * firmware: its ROM, CONFIG, the % statements, the ZX Printer, the Kempston
 * port on its DE9, and the real SpectraNet firmware over an emulated W5100),
 * the SDL audio and gamepad backends, the in-process FujiNet runtime, the
 * shared settings store, the remappable key/pad bindings and the media path
 * layout. The Spectrum's ROMs are built in (see COMPLIANCE.md).
 *
 * Frontends (GTK4, Qt6, AppKit, Win32) drive this API and do only windowing,
 * painting and event translation. A frontend that needs something which is
 * not one of those three things belongs here instead.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef ZXSESSION_H
#define ZXSESSION_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct zxsession zxsession;
typedef struct zxdebug zxdebug;

/* The picture: FUSE's 320 x 240 (the 256 x 192 screen and its border), less
 * what the "border" setting crops. zxsession_frame_size says what it is now.
 * Buffers for zxsession_copy_frame must hold the maximum. */
#define ZXSESSION_FB_MAX_WIDTH  320
#define ZXSESSION_FB_MAX_HEIGHT 240

/* FujiNet's BoIP listener and its web admin UI. High ports of this app's own
 * so a standalone fujinet-pc, or a sibling FujiNet Go app, never collides:
 * ADAM uses 65216/65214, Apple II 1985/64001, CoCo 65504/64002,
 * Intellivision 65503/64003, MSX 65505/64003, Astrocade 11500/11501,
 * ColecoVision 11502/11503, Atari 2600 11504/11505, NES 11506/11507, SMS
 * 11508/11509, Atari 7800 11510/11511, H89 11512/11513, Atari 800
 * 11514/11515, MS-DOS 11516/11517, Studio II 11518/11519, Odyssey 2
 * 11520/11521, Arcadia 2001 11522/11523, Atari 5200 11524/11525, Channel F
 * 11526/11527, OSI 11528/11529; this app 11530/11531. The firmware's MAME rig
 * for the ZX card uses 1950.
 *
 * Direction: FujiNet LISTENS and the card dials in, as on every sibling. */
#define ZXSESSION_BOIP_PORT  11530
#define ZXSESSION_WEBUI_PORT 11531

/* The host audio device rate (stereo). */
#define ZXSESSION_AUDIO_RATE 48000

/* The accent colour every frontend uses for its highlights (the Map target,
 * held keys, the debugger's current line, the FujiNet status dot): the cyan of
 * the Spectrum's rainbow and the icon's stripe, which shows against the black
 * cases and keys and the +2's grey. Dark text sits on it; on light themes a
 * frontend that draws text in the accent uses the darker variant. */
#define ZXSESSION_ACCENT_RGB      0x00A8D8
#define ZXSESSION_ACCENT_DARK_RGB 0x00708F

/* ---- the machines (setting "machine") ---- */
typedef enum {
    ZX_MACHINE_16K = 0,       /* ZX Spectrum 16K (1982) */
    ZX_MACHINE_48K,           /* ZX Spectrum 48K (1982), the default */
    ZX_MACHINE_PLUS,          /* ZX Spectrum+ (1984): a 48K in the Plus case */
    ZX_MACHINE_128K,          /* ZX Spectrum 128 (1986, UK) */
    ZX_MACHINE_PLUS2,         /* ZX Spectrum +2 (1986, Amstrad, grey) */
    ZX_MACHINE_PLUS2A,        /* ZX Spectrum +2A (1987, black) */
    ZX_MACHINE_PLUS3,         /* ZX Spectrum +3 (1987, the 3" disk drive) */
    ZX_MACHINE_COUNT
} zx_machine;
const char *zx_machine_name(int machine);        /* "ZX Spectrum +2A" */
const char *zx_machine_short_name(int machine);  /* "+2A" */
/* What the model has: a reset button on its case; built-in joystick sockets
 * (the +2 family's SINCLAIR 1/2); 128K of RAM and an AY; a 3" drive. */
int zx_machine_has_reset(int machine);
int zx_machine_has_joystick_sockets(int machine);
int zx_machine_is_128k(int machine);
int zx_machine_has_disk(int machine);

/* ---- the FujiNet card (setting "card_mode") ----
 *   FUJINET:    the card's own ROM: CONFIG at power-on, the % statements,
 *               cartridges from FujiNet, the NMI menu.
 *   SPECTRANET: the card runs the real SpectraNet firmware over FujiNet.
 *   OFF:        no card in the slot: a plain Spectrum.
 * Switching powers the Spectrum off and on (SpectraNet starts at power-on, as
 * on the card, which keeps the choice in its settings). */
typedef enum {
    ZX_CARD_FUJINET = 0,
    ZX_CARD_SPECTRANET,
    ZX_CARD_OFF,
    ZX_CARD_MODE_COUNT
} zx_card_mode;
const char *zx_card_mode_name(int mode);         /* "FujiNet", "SpectraNet", "No card" */
void zxsession_set_card_mode(zxsession *s, int mode);
/* The model running now (a snapshot can change it), else the setting's. */
int  zxsession_machine(zxsession *s);
int  zxsession_card_mode(zxsession *s);
/* What the card is doing now: its mode as it reports it (a cartridge it
 * booted counts as FujiNet), whether its ROM window is paged in. */
int  zxsession_card_running_mode(zxsession *s);   /* zx_card_mode */
int  zxsession_card_paged(zxsession *s);
/* The card's own settings (CONFIG's card page and %card change them too): */
#define ZX_CARD_SET_RST8      0x01   /* the % statements (RST 8) */
#define ZX_CARD_SET_ZXPRINTER 0x02   /* answer port FBh as a ZX Printer */
#define ZX_CARD_SET_KEMPSTON  0x04   /* the Kempston joystick on its DE9 */
unsigned zxsession_card_settings(zxsession *s);
void zxsession_card_set_settings(zxsession *s, unsigned set, unsigned clear);
/* The card's button: a press is its NMI menu (Return, Save snapshot, BASIC,
 * CONFIG); held 2 seconds it takes SpectraNet back to FujiNet until the next
 * power-on. */
void zxsession_card_button(zxsession *s, int down);

/* ---- the display ----
 * How much border shows ("border"):
 *   FULL: FUSE's 320 x 240, a TV's view; SMALL: 288 x 216; NONE: 256 x 192. */
typedef enum {
    ZX_BORDER_FULL = 0,
    ZX_BORDER_SMALL,
    ZX_BORDER_NONE,
    ZX_BORDER_COUNT
} zx_border;
const char *zx_border_name(int border);
/* Change it now (the next frame shows it) and keep it as "border". */
void zxsession_set_border(zxsession *s, int border);
/* The picture's shape, width : height, for the "aspect" setting: 0 a 4:3
 * TV's (the full border), 1 square dots. */
void zxsession_display_aspect(int border, int square_pixels, int *num, int *den);

/* All members optional (NULL = default).
 *  config_dir:  default $XDG_CONFIG_HOME/fujinet-go-spectrum
 *  data_dir:    default $XDG_DATA_HOME/fujinet-go-spectrum
 *  fujinet_lib: path to libfujinet.so/.dylib/.dll; default searches
 *               $FUJINET_LIB, the executable's directory, the install
 *               libdir, then tools/fujinet/work/out. "" disables FujiNet.
 *  fujinet_runtime_src: directory holding the pristine fnconfig.ini + data/
 *               + SD/ used to provision the user's runtime tree on first
 *               start (a macOS app passes its bundle's runtime dir). */
typedef struct {
    const char *config_dir;
    const char *data_dir;
    const char *fujinet_lib;
    const char *fujinet_runtime_src;
} zxsession_paths;

zxsession *zxsession_new(const zxsession_paths *paths);
void zxsession_free(zxsession *s);

/* ---- settings (shared INI; one store for every frontend of this target) --- */
int         zxsession_get_int(zxsession *s, const char *key, int def);
void        zxsession_set_int(zxsession *s, const char *key, int value);
const char *zxsession_get_str(zxsession *s, const char *key, const char *def);
void        zxsession_set_str(zxsession *s, const char *key, const char *value);
void        zxsession_settings_flush(zxsession *s);

/* ---- lifecycle ------------------------------------------------------------ */
typedef struct {
    int machine;              /* zx_machine                             "machine" */
    int card_mode;            /* zx_card_mode                           "card_mode" */
    int border;               /* zx_border                              "border" */
    int ay_stereo;            /* 0 mono, 1 ACB, 2 ABC                   "ay_stereo" */
    int tape_traps;           /* LOAD/SAVE through the ROM traps         "tape_traps" */
    int fastload;             /* run flat out while a tape plays         "fastload" */
    int accelerate_loader;    /* FUSE's loader acceleration              "accelerate_loader" */
    int issue2;               /* the 48K's Issue 2 keyboard behaviour    "issue2" */
    int enable_fujinet;       /* start the in-process FujiNet          "enable_fujinet" */
    int external_fujinet;     /* don't; dial boip_connect instead      "fujinet_external" */
    const char *boip_connect; /* "host:port" or "port"; NULL/"" = 127.0.0.1:11530
                                                                       "fujinet_external_addr" */
    int enable_audio;         /* open the SDL audio device             "enable_audio" */
    int enable_gamepad;       /* start the SDL gamepad thread          "enable_gamepad" */
} zxsession_start_opts;

/* Fills opts from the settings store (the keys above). */
void zxsession_default_opts(zxsession *s, zxsession_start_opts *opts);

/* Starts FujiNet (if enabled), then powers the Spectrum on. FujiNet listens
 * and the card dials in, so the listener comes up first. Returns 0, or -1 with
 * zxsession_last_error() set. FujiNet failing to start is NOT fatal: the
 * machine boots with the card reporting the link down. */
int  zxsession_start(zxsession *s, const zxsession_start_opts *opts);
void zxsession_stop(zxsession *s);
int  zxsession_is_running(const zxsession *s);
const char *zxsession_last_error(const zxsession *s);
/* Power-cycle with the current settings (what Preferences does after a
 * machine option changes, and Machine > Power Cycle): with the card in, it
 * starts the Spectrum in CONFIG (or SpectraNet), as at power-on. */
int  zxsession_restart(zxsession *s);
/* The reset button (on the models that have one; the menus have it for all):
 * the card restarts whatever it last booted, or CONFIG. */
void zxsession_reset(zxsession *s);
/* Pause/resume the machine (the debugger's Run/Stop is separate). */
void zxsession_set_paused(zxsession *s, int paused);
int  zxsession_is_paused(const zxsession *s);

/* ---- video ---------------------------------------------------------------
 * copy_frame copies the latest frame into dst (w * h uint32 XRGB8888 pixels,
 * rows packed, w and h from zxsession_frame_size) iff its serial differs from
 * *serial_inout, updates it and returns 1; returns 0 when unchanged. */
int  zxsession_copy_frame(zxsession *s, uint32_t *dst, uint64_t *serial_inout);
void zxsession_frame_size(zxsession *s, int *w, int *h);
typedef void (*zxsession_frame_cb)(void *ctx);
/* cb(ctx) runs on the machine thread after each new frame is published. Keep
 * it quick; NULL stops the calls and waits for one in flight. */
void zxsession_set_frame_callback(zxsession *s, zxsession_frame_cb cb, void *ctx);
uint64_t zxsession_frame_count(zxsession *s);
/* The machine's frame rate in millihertz (50080 for the 48K, 50021 for the
 * 128K family); 50 rounded is what a frontend's frame clock should expect. */
int  zxsession_refresh_rate_mhz(zxsession *s);
/* Feed the UI's frame-clock ticks (CLOCK_MONOTONIC ns) to phase-lock. */
void zxsession_notify_vsync(zxsession *s, int64_t frame_time_ns);
/* The screen's characters as UTF-8 text, one line per row (trailing spaces
 * trimmed; cells that are not a known character become '.'), read against the
 * 48 BASIC font and the card's (CONFIG). sn42: SpectraNet's 42 columns.
 * Returns the length. */
int  zxsession_screen_text(zxsession *s, char *dst, int dstsz, int sn42);

/* ---- audio ---------------------------------------------------------------- */
int  zxsession_render_audio(zxsession *s, float *out, int nframes);
void zxsession_set_volume(zxsession *s, int percent);

/* ---- the keyboard ----------------------------------------------------------
 * The Spectrum's 40 keys are the matrix the ROM's KEY-SCAN reads: 8 half-rows
 * of 5, row r selected by a 0 in bit r of the port's high byte (FEFEh row 0
 * ... 7FFEh row 7), key k a 0 in bit k of what it reads:
 *   row 0: CAPS SHIFT Z X C V      row 4: 0 9 8 7 6
 *   row 1: A S D F G               row 5: P O I U Y
 *   row 2: Q W E R T               row 6: ENTER L K J H
 *   row 3: 1 2 3 4 5               row 7: SPACE SYMBOL SHIFT M N B
 * Each key is the target ZX_TARGET_KEY(r, k); zx_key_name(r, k) names it.
 * The Plus and Amstrad keyboards' extra keys (EDIT, DELETE, the arrows, ;)
 * are wired as two of these together: zx_keycap's target2. */
#define ZX_KEY_ROWS 8
#define ZX_KEY_COLS 5
#define ZX_TARGET_CAPS_SHIFT   ZX_TARGET_KEY(0, 0)
#define ZX_TARGET_SYMBOL_SHIFT ZX_TARGET_KEY(7, 1)
#define ZX_TARGET_ENTER        ZX_TARGET_KEY(6, 0)
#define ZX_TARGET_SPACE        ZX_TARGET_KEY(7, 0)
const char *zx_key_name(int row, int col);       /* "Q", "CAPS SHIFT", "SPACE" */

/* The two joysticks. A port's interface ("joy1_type", "joy2_type") decides
 * what the machine sees: the card's Kempston port (or FUSE's own with no
 * card), a Sinclair joystick (Interface 2, the +2 family's sockets: keys 6-0
 * for SINCLAIR 1, 1-5 for SINCLAIR 2), a Cursor joystick (5 6 7 8 and 0). */
typedef enum {
    ZX_JOY_UP = 0,
    ZX_JOY_DOWN,
    ZX_JOY_LEFT,
    ZX_JOY_RIGHT,
    ZX_JOY_FIRE,
    ZX_JOY_PER_PORT
} zx_joy;
#define ZX_PLAYERS 2
typedef enum {
    ZX_JOYTYPE_NONE = 0,
    ZX_JOYTYPE_KEMPSTON,
    ZX_JOYTYPE_SINCLAIR1,
    ZX_JOYTYPE_SINCLAIR2,
    ZX_JOYTYPE_CURSOR,
    ZX_JOYTYPE_COUNT
} zx_joytype;
const char *zx_joytype_name(int type);           /* "Kempston (card)" */
void zxsession_set_joy_type(zxsession *s, int port, int type);
int  zxsession_joy_type(zxsession *s, int port);

typedef enum {
    ZX_SYSACT_DEBUG_STOP = 0,         /* stop in the debugger */
    ZX_SYSACT_POWER_CYCLE,            /* Machine > Power Cycle */
    ZX_SYSACT_RESET,                  /* Machine > Reset */
    ZX_SYSACT_CARD_BUTTON,            /* the card's button (held while held) */
    ZX_SYSACT_CARD_MODE,              /* FujiNet <-> SpectraNet */
    ZX_SYSACT_TAPE_PLAY,              /* Tape > Play/Stop */
    ZX_SYSACT_COUNT
} zx_sysaction;

#define ZX_KEY_TARGETS            (ZX_KEY_ROWS * ZX_KEY_COLS)
#define ZX_TARGET_KEY(row, col)   ((row) * ZX_KEY_COLS + (col))
#define ZX_TARGET_JOY(port, act)  (ZX_KEY_TARGETS + (port) * ZX_JOY_PER_PORT + (act))
#define ZX_TARGET_SYSACT(sa)      (ZX_KEY_TARGETS + ZX_PLAYERS * ZX_JOY_PER_PORT + (sa))
#define ZX_TARGET_COUNT           (ZX_TARGET_SYSACT(ZX_SYSACT_COUNT))
int zx_target_valid(int target);

/* Apply one target directly, as the keyboard's source (press/release). A
 * system action target is reported through zxsession_sysaction instead. */
void zxsession_press(zxsession *s, int target, int down);
void zxsession_sysaction(zxsession *s, int sysact);
/* The card button and Play are held actions: this is their release. */
void zxsession_sysaction_release(zxsession *s, int sysact);
/* Release everything the keyboard holds (focus loss). */
void zxsession_release_all(zxsession *s);
/* Whether the machine sees the target held now, from any source (the
 * Controllers and Keyboard windows' highlights). */
int  zxsession_target_held(zxsession *s, int target);
/* The windows' pointer, a source of its own: press/release a target with the
 * mouse (and a second target for a Plus keyboard's two-key key). */
void zxsession_pointer_press(zxsession *s, int target, int down);
/* The joystick from a pointer drag in the Controllers window: dir bits
 * (1 << ZX_JOY_*) held on `port`; 0 when the drag ends. */
void zxsession_pointer_joy(zxsession *s, int port, unsigned mask);

/* How the host keyboard drives the Spectrum's ("key_mode"):
 *   NATURAL:    what you type is what the Spectrum gets, held as long as the
 *               host key is: letters, digits, SPACE and ENTER as themselves,
 *               Shift as CAPS SHIFT, Ctrl (or Alt) as SYMBOL SHIFT, and the
 *               characters the PC keyboard has in other places (" ; : < > =
 *               + - * / ? , . ' ( ) # $ % & @ _ !) as SYMBOL SHIFT and the
 *               Spectrum key that makes them; Backspace is DELETE, the arrows
 *               CAPS SHIFT 5-8, Escape BREAK (CAPS SHIFT + SPACE).
 *   POSITIONAL: keys by position on the matrix (the bindings), for games and
 *               remapping. */
typedef enum {
    ZX_KEYMODE_NATURAL = 0,
    ZX_KEYMODE_POSITIONAL,
    ZX_KEYMODE_COUNT
} zx_keymode;
void zxsession_set_key_mode(zxsession *s, int mode);
int  zxsession_key_mode(zxsession *s);

/* Modifier bits a frontend passes with a key. */
#define ZX_MOD_SHIFT 0x01
#define ZX_MOD_CTRL  0x02
#define ZX_MOD_ALT   0x04
#define ZX_MOD_META  0x08

/* A host key. keysym is an X11/xkb keysym (== a GDK keyval; Qt, Win32 and
 * AppKit map through the HID tables below) of the key UNSHIFTED (its
 * position: 'a', not 'A'); unicode is the character it typed (0 for none);
 * repeat is 1 for the host's auto-repeat. Returns 1 if the key drove the
 * machine (consume it), 0 to leave it to the frontend (its menus). System
 * actions are reported through zxsession_key_sysaction instead.
 *
 * App shortcuts must not take plain Ctrl+letter: Ctrl is SYMBOL SHIFT. The
 * family's own (F1 Help in dialogs, F9 Controllers, F10 Keyboard, F12
 * debugger, Ctrl+Shift+H Help) stay with the frontends. */
int  zxsession_key_event(zxsession *s, uint32_t keysym, uint32_t unicode, int down,
                         unsigned mods, int repeat);
/* The system action a keysym is bound to, or -1. */
int  zxsession_key_sysaction(zxsession *s, uint32_t keysym);

/* Type text into the Spectrum (Edit > Paste): queued, one key tap at a time
 * at the pace KEY-SCAN takes (a line end waits longer). \n and \r are ENTER.
 * Characters the keyboard cannot make are skipped. In 48 BASIC a letter at
 * the start of a statement is a keyword (the 48K's K mode); the 128 and +3
 * editors spell keywords out. Returns the key taps queued (a SYMBOL SHIFT
 * character is one tap; "[" in EXTEND mode is two). */
int  zxsession_paste(zxsession *s, const char *utf8);
int  zxsession_paste_pending(zxsession *s);        /* taps left */
void zxsession_paste_cancel(zxsession *s);

/* Non-printing keys in the keysym space the frontends translate to. */
enum {
    ZX_KEYSYM_NONE = 0,
    ZX_KEYSYM_UP = 0xff52, ZX_KEYSYM_DOWN = 0xff54,
    ZX_KEYSYM_LEFT = 0xff51, ZX_KEYSYM_RIGHT = 0xff53,
    ZX_KEYSYM_ESCAPE = 0xff1b, ZX_KEYSYM_RETURN = 0xff0d,
    ZX_KEYSYM_BACKSPACE = 0xff08, ZX_KEYSYM_TAB = 0xff09,
    ZX_KEYSYM_DELETE = 0xffff, ZX_KEYSYM_PAUSE = 0xff13,
    ZX_KEYSYM_HOME = 0xff50, ZX_KEYSYM_END = 0xff57,
    ZX_KEYSYM_PAGE_UP = 0xff55, ZX_KEYSYM_PAGE_DOWN = 0xff56,
    ZX_KEYSYM_INSERT = 0xff63, ZX_KEYSYM_CAPS_LOCK = 0xffe5,
    ZX_KEYSYM_SPACE = 0x20,
    ZX_KEYSYM_F1 = 0xffbe, ZX_KEYSYM_F2, ZX_KEYSYM_F3, ZX_KEYSYM_F4,
    ZX_KEYSYM_F5, ZX_KEYSYM_F6, ZX_KEYSYM_F7, ZX_KEYSYM_F8,
    ZX_KEYSYM_F9, ZX_KEYSYM_F10, ZX_KEYSYM_F11, ZX_KEYSYM_F12,
    ZX_KEYSYM_LSHIFT = 0xffe1, ZX_KEYSYM_RSHIFT = 0xffe2,
    ZX_KEYSYM_LCTRL = 0xffe3, ZX_KEYSYM_RCTRL = 0xffe4,
    ZX_KEYSYM_LALT = 0xffe9, ZX_KEYSYM_RALT = 0xffea,
    ZX_KEYSYM_KP_0 = 0xffb0, ZX_KEYSYM_KP_1, ZX_KEYSYM_KP_2,
    ZX_KEYSYM_KP_3, ZX_KEYSYM_KP_4, ZX_KEYSYM_KP_5, ZX_KEYSYM_KP_6,
    ZX_KEYSYM_KP_7, ZX_KEYSYM_KP_8, ZX_KEYSYM_KP_9,
    ZX_KEYSYM_KP_ENTER = 0xff8d, ZX_KEYSYM_KP_MULTIPLY = 0xffaa,
    ZX_KEYSYM_KP_ADD = 0xffab, ZX_KEYSYM_KP_SUBTRACT = 0xffad,
    ZX_KEYSYM_KP_DIVIDE = 0xffaf, ZX_KEYSYM_KP_PERIOD = 0xffae
};
/* Native key codes for the platforms whose toolkits do not deliver keysyms:
 * Windows scan code (set 1, with the E0 flag), Linux evdev code (GTK/Qt
 * keycode minus 8) and macOS virtual key code, each mapped to the unshifted
 * keysym of that position. 0 when unknown. */
uint32_t zxsession_keysym_from_win_scancode(unsigned scancode, int extended);
uint32_t zxsession_keysym_from_evdev(unsigned code);
uint32_t zxsession_keysym_from_macos_keycode(unsigned keycode);
/* Name for a keysym ("F1", "Space", "a", "Keypad 5"); returns length. */
int zxsession_keysym_name(uint32_t keysym, char *dst, int dstsz);

/* ---- the Controllers window ------------------------------------------------
 * Drawn for the model selected: two Competition Pro joysticks (the user's
 * photo: black base, red ball on a chrome shaft, two red fire buttons, both
 * fire), under a strip of the model's own case (the 48K's black with the
 * rainbow flash, the Plus's and 128's, the +2's grey with its datacorder, the
 * +2A's and +3's black, the +3's disk drive), with its reset button where it
 * has one, POWER, the FujiNet card's button and its FujiNet | SpectraNet
 * switch, and the sockets the joysticks are in (the card's Kempston DE9, the
 * +2 family's SINCLAIR 1 / 2, an Interface 2's on the other models). In layout
 * units (1.0 = the pitch of a Spectrum key) from the top-left. `target` is the
 * binding target the part drives, or -1. Static per model and port types. */
typedef enum {
    ZX_CTL_CASE = 0,          /* the strip of the model's case (drawn) */
    ZX_CTL_BADGE,             /* the model's badge: label "ZX Spectrum +2" (drawn) */
    ZX_CTL_RAINBOW,           /* the four-stripe flash (drawn) */
    ZX_CTL_GRILLE,            /* the 128's heatsink ribs, the +2's speaker (drawn) */
    ZX_CTL_TAPE,              /* the +2/+2A datacorder (drawn) */
    ZX_CTL_DRIVE,             /* the +3's 3" drive (drawn) */
    ZX_CTL_BUTTON,            /* RESET / POWER: press */
    ZX_CTL_CARD_BUTTON,       /* the FujiNet card's button: press, hold */
    ZX_CTL_MODE_SWITCH,       /* the card's FujiNet | SpectraNet switch: click */
    ZX_CTL_SOCKET,            /* a joystick socket: label "KEMPSTON", "SINCLAIR 1" */
    ZX_CTL_JOY_BASE,          /* a Competition Pro's glossy base (drawn) */
    ZX_CTL_STICK,             /* its raised top plate and the ball: drag from the centre */
    ZX_CTL_JOY_DIR,           /* one of a joystick's four arrows */
    ZX_CTL_JOY_FIRE,          /* one of a joystick's two fire buttons */
    ZX_CTL_CAPTION            /* text: "Joystick 1 - Kempston (card)" */
} zx_control_kind;

typedef struct {
    int kind;                 /* zx_control_kind */
    const char *label;
    int port;                 /* joystick 0/1, -1 otherwise */
    int target;               /* binding target, or -1 */
    unsigned act_mask;        /* the joystick bits it drives (1 << ZX_JOY_*) */
    float x, y, w, h;
} zx_control;

/* The Competition Pro's colours, sampled from the user's photo
 * (DESIGN-spectrum.md section 5), and the rainbow's, from the Spectrum+ logo. */
#define ZX_SKIN_STICK_BASE_RGB   0x070908  /* glossy black base */
#define ZX_SKIN_STICK_TOP_RGB    0x151716  /* the raised top plate */
#define ZX_SKIN_STICK_BALL_RGB   0xC72125  /* the red ball */
#define ZX_SKIN_STICK_SHAFT_RGB  0xD4D4D8  /* chrome */
#define ZX_SKIN_STICK_RIM_RGB    0x1A1C1B  /* the base's lit rim, plate's edge */
#define ZX_SKIN_STICK_EDGE_RGB   0x080B09  /* the plate's drop edge */
#define ZX_SKIN_STICK_DOME_RGB   0x0C0F10  /* the black dome the shaft leaves */
#define ZX_SKIN_STICK_HILITE_RGB 0xF5282D  /* the ball's highlight */
#define ZX_SKIN_FIRE_CAP_RGB     0xFA3031  /* a fire button's cap */
#define ZX_SKIN_FIRE_RING_RGB    0xE22A2D  /* its red ring */
#define ZX_SKIN_FIRE_BARREL_RGB  0x0D0C0A  /* the black barrel it stands in */
#define ZX_SKIN_FIRE_DOWN_RGB    0xC82327  /* a pressed cap */
#define ZX_SKIN_RAINBOW_RED      0xE92729
#define ZX_SKIN_RAINBOW_YELLOW   0xFDBE18
#define ZX_SKIN_RAINBOW_GREEN    0x5CB451
#define ZX_SKIN_RAINBOW_CYAN     0x4DD6FD
/* A Competition Pro's parts within its ZX_CTL_JOY_BASE rect (fractions of the
 * rect's width): the base is a rounded square (radius 0.11), the ZX_CTL_STICK
 * rect is the top plate (corner radius 0.02), on it a dome of radius
 * ZX_STICK_DOME_R at the plate's centre and the ball, radius ZX_STICK_BALL_R,
 * drawn ZX_STICK_BALL_DY above the dome's centre at rest, moved up to
 * ZX_STICK_TRAVEL toward a held direction; a ZX_CTL_JOY_FIRE rect is the
 * barrel, the ring 0.78 of it, the cap 0.59. */
#define ZX_STICK_DOME_R   0.1625f
#define ZX_STICK_BALL_R   0.1375f
#define ZX_STICK_BALL_DY  0.075f
#define ZX_STICK_TRAVEL   0.15f
/* The case strip's colours for a model: body, its darker edge, the lettering. */
void zx_case_colours(int machine, uint32_t *body, uint32_t *edge, uint32_t *text);

/* The layout for `machine` with the session's port types (s may be NULL: the
 * defaults, Kempston and Sinclair 1). Valid until the next call. */
const zx_control *zxsession_controls_layout(zxsession *s, int machine, int *n, float *width,
                                            float *height);
int zxsession_controls_hit(zxsession *s, int machine, float x, float y);
/* The direction bits (1 << ZX_JOY_*) for a pointer at (dx, dy) from a
 * stick's centre (+y down) with `radius` its reach: none inside a quarter of
 * it, else one of eight 45-degree sectors. */
unsigned zxsession_stick_from_vector(float dx, float dy, float radius);

/* ---- the Keyboard window ---------------------------------------------------
 * The selected model's keyboard with its own legends:
 *   ZX_KBD_RUBBER (16K, 48K): 40 grey rubber keys on the black and silver
 *     plate: on each key its character and K-mode keyword and, in red, its
 *     SYMBOL SHIFT symbol or keyword; on the plate above it in green its
 *     extended-mode word, below it in red its extended + SYMBOL SHIFT word;
 *     over the digits their colours and CAPS SHIFT functions.
 *   ZX_KBD_PLUS (Spectrum+, 128K): the Plus's 58 hard black keys with every
 *     legend on the key, the extra keys (EDIT, CAPS LOCK, TRUE VIDEO, INV.
 *     VIDEO, the arrows, DELETE, GRAPH, EXTEND MODE, BREAK, ; " , .) and
 *     two CAPS SHIFTs and SYMBOL SHIFTs.
 *   ZX_KBD_PLUS2 (+2): the Amstrad keyboard in grey; ZX_KBD_PLUS3 (+2A, +3):
 *     the same layout in black.
 * In layout units (1.0 = a key's pitch). */
typedef enum {
    ZX_KBD_RUBBER = 0,
    ZX_KBD_PLUS,
    ZX_KBD_PLUS2,
    ZX_KBD_PLUS3,
    ZX_KBD_COUNT
} zx_keyboard_style;
int zx_keyboard_style_for(int machine);

/* A legend's colour: the plate's or key's text colour, the Spectrum's red and
 * green legends, or a digit's colour name in its colour. */
typedef enum {
    ZX_INK_TEXT = 0,          /* white (black on the +2's grey keys) */
    ZX_INK_RED,
    ZX_INK_GREEN,
    ZX_INK_BLUE, ZX_INK_MAGENTA, ZX_INK_CYAN, ZX_INK_YELLOW, ZX_INK_BLACK_ON_WHITE,
    ZX_INK_WHITE_ON_BLACK     /* the 48K's BLACK over 0: white letters on a black chip */
} zx_ink;
/* An ink's colour on a style's keyboard, as the photos show it (0xRRGGBB).
 * For the two chip inks this is the letters' colour; the chip is the other. */
uint32_t zx_ink_rgb(int style, int ink);

/* A digit key's graphic block (CHR$ 128-135): which quarters are ink. */
#define ZX_BLOCK_TL 1
#define ZX_BLOCK_TR 2
#define ZX_BLOCK_BL 4
#define ZX_BLOCK_BR 8
#define ZX_BLOCK_EMPTY 16     /* an empty square (CHR$ 128): its outline only */

typedef struct {
    const char *main;         /* the character, top left: "Q", "ENTER" */
    const char *keyword;      /* K mode, on the key: "PLOT" */
    const char *symbol;       /* SYMBOL SHIFT, red, on the key: "<=" */
    const char *above;        /* extended, above the key (green on the 48K): "SIN" */
    const char *below;        /* extended + SYMBOL SHIFT, below it (red): "ASN" */
    int above_ink, below_ink; /* zx_ink */
    int target;               /* ZX_TARGET_KEY(r, k) */
    int target2;              /* a second key it closes (CAPS or SYMBOL SHIFT), or -1 */
    int latch;                /* CAPS LOCK / EXTEND MODE-style: a plain key on the
                                 Spectrum (CAPS+2, CAPS+SYM), but drawn apart */
    float x, y, w, h;
    /* Added with the photo design (DESIGN-spectrum.md); `main` may hold a
     * '\n' (two lines: "CAPS\nSHIFT", "BREAK\nSPACE"). */
    int main_ink;             /* zx_ink of `main` (red SYMBOL SHIFT on the 48K) */
    int symbol_ink;           /* zx_ink of `symbol` (red on the 48K, text elsewhere) */
    const char *colour;       /* a digit's colour name, a line over `above`: "BLUE" */
    int colour_ink;           /* zx_ink of `colour` */
    int block;                /* ZX_BLOCK_* bits of the digit's graphic block, 0 none:
                                 a small square at the key top's top right */
    int stacked;              /* 1 (Spectrum+, 128): `colour`, `above` and `below` are
                                 lines ON the key, in its top part, over a dish that
                                 holds `keyword`, `symbol` and `main` */
    int join;                 /* the index of the other half of one key (the L-shaped
                                 ENTER: stem and foot), -1 none: draw both as one key,
                                 lit together, no edge between them */
} zx_keycap;

typedef struct {
    int kind;                 /* 0 the plate/body, 1 the badge strip, 2 caption,
                                 3 the rainbow: four bands, red, yellow, green, cyan
                                 (ZX_SKIN_RAINBOW_*) from the left, each w/4 wide at
                                 the rect's bottom, their top edge `lean` units to the
                                 right; clip to part 0, draw before the keys */
    const char *label;
    float x, y, w, h;
    float lean;               /* kind 3 only */
} zx_kbd_part;

/* The style's palette: body, plate, key, key edge, key text. */
void zx_keyboard_colours(int style, uint32_t *body, uint32_t *plate, uint32_t *key,
                         uint32_t *key_edge, uint32_t *key_text);
const zx_keycap *zxsession_keyboard_layout(int style, int *n, float *width, float *height);
const zx_kbd_part *zxsession_keyboard_parts(int style, int *n);
int zxsession_keyboard_hit(int style, float x, float y);   /* index into layout, or -1 */
/* Press a keycap from the window (both its targets), or let go. */
void zxsession_keycap_press(zxsession *s, const zx_keycap *cap, int down);

/* ---- remappable bindings --------------------------------------------------
 * Every target can be driven by one keyboard key (in POSITIONAL mode, and
 * the joysticks and the system actions in both) and one gamepad button.
 * Rebinding STEALS. Persisted under "bindings" as the entries that differ
 * from the defaults. */
typedef enum {
    ZX_PAD_BTN_NONE = -1,
    ZX_PAD_BTN_SOUTH = 0, ZX_PAD_BTN_EAST, ZX_PAD_BTN_WEST,
    ZX_PAD_BTN_NORTH, ZX_PAD_BTN_BACK, ZX_PAD_BTN_GUIDE,
    ZX_PAD_BTN_START, ZX_PAD_BTN_LEFT_STICK, ZX_PAD_BTN_RIGHT_STICK,
    ZX_PAD_BTN_LEFT_SHOULDER, ZX_PAD_BTN_RIGHT_SHOULDER,
    ZX_PAD_BTN_DPAD_UP, ZX_PAD_BTN_DPAD_DOWN, ZX_PAD_BTN_DPAD_LEFT,
    ZX_PAD_BTN_DPAD_RIGHT,
    ZX_PAD_BTN_LEFT_TRIGGER, ZX_PAD_BTN_RIGHT_TRIGGER,
    ZX_PAD_BTN_COUNT,
    ZX_PAD_BTN_RAW_BASE = 64, ZX_PAD_BTN_RAW_LAST = 127,
    ZX_PAD_HAT_BASE = 192, ZX_PAD_HAT_LAST = 255
} zx_pad_button;
#define ZX_PAD_HAT_DIRS 8
#define ZX_PAD_BTN_IS_NAMED(b) ((b) >= 0 && (b) < ZX_PAD_BTN_COUNT)
#define ZX_PAD_BTN_IS_RAW(b)   ((b) >= ZX_PAD_BTN_RAW_BASE && (b) <= ZX_PAD_BTN_RAW_LAST)
#define ZX_PAD_BTN_IS_HAT(b)   ((b) >= ZX_PAD_HAT_BASE && (b) <= ZX_PAD_HAT_LAST)

typedef struct {
    uint32_t keysym;          /* 0 = no key */
    int      button;          /* zx_pad_button, NONE = no gamepad button */
} zx_binding;

const char *zx_target_name(int target);         /* "Key: SYMBOL SHIFT", "Joystick 1: Up" */
const char *zx_target_short_name(int target);   /* "SYM", "Up" */
zx_binding zxsession_binding_get(zxsession *s, int target);
void zxsession_binding_set_key(zxsession *s, int target, uint32_t keysym,
                               char *stolen, int stolensz);
void zxsession_binding_set_button(zxsession *s, int target, int button,
                                  char *stolen, int stolensz);
void zxsession_bindings_reset(zxsession *s);
const char *zx_pad_button_name(int button);
int zxsession_target_for_key(zxsession *s, uint32_t keysym);
int zxsession_target_for_button(zxsession *s, int port, int button);

/* Map mode: after begin(), the next gamepad button pressed on any pad is
 * reported by poll() (returns 1 and the button). cancel() disarms. */
void zxsession_gamepad_capture_begin(zxsession *s);
void zxsession_gamepad_capture_cancel(zxsession *s);
int  zxsession_gamepad_capture_poll(zxsession *s, int *button);

/* ---- gamepads (SDL, hotplugged; started by zxsession_start) -------------
 * A pad's d-pad and left stick are its joystick's directions, its buttons
 * what the bindings say (South and East = fire by default, the Competition
 * Pro's two buttons). Pads go to joysticks 1 and 2 in connection order unless
 * assigned. */
int  zxsession_gamepad_count(zxsession *s);
int  zxsession_gamepad_name(zxsession *s, int idx, char *dst, int dstsz);
void zxsession_gamepad_assign(zxsession *s, int idx, int port); /* -1 = auto */
int  zxsession_gamepad_assignment(zxsession *s, int idx);
int  zxsession_gamepad_effective_port(zxsession *s, int idx);
unsigned zxsession_gamepad_generation(zxsession *s);
int  zxsession_gamepad_last_event(zxsession *s, char *dst, int dstsz);

/* ---- cross-thread system actions ------------------------------------------ */
void zxsession_sysaction_post(zxsession *s, int sysact);
int  zxsession_sysaction_take(zxsession *s, int *out);

/* ---- the ROMs (built in; Preferences lists them) -------------------------- */
typedef struct {
    const char *name;         /* "48 BASIC" */
    const char *file;         /* FUSE's name: "48.rom" */
    uint32_t size, crc;
    const char *machines;     /* "16K, 48K, Spectrum+" */
} zx_rom_item;
int zxsession_rom_item_count(void);
const zx_rom_item *zxsession_rom_item(int i);

/* ---- FujiNet -------------------------------------------------------------*/
int         zxsession_parse_hostport(const char *text, char *host, int hostsz, int *port);
int         zxsession_fujinet_running(const zxsession *s);
int         zxsession_fujinet_external(const zxsession *s);
const char *zxsession_boip_endpoint(const zxsession *s);
const char *zxsession_fujinet_webui_url(const zxsession *s);
int         zxsession_fujinet_copy_log(zxsession *s, char *dst, int max);
/* The card's link to FujiNet: 1 up, 0 down, -1 no card / not running. */
int         zxsession_card_link_up(zxsession *s);
/* Status text ("FujiNet, linked", "SpectraNet, link down", "no card"). */
int         zxsession_card_status(zxsession *s, char *dst, int dstsz);

/* ---- local media (FUSE's own loaders, beside the card) ---------------------
 * File > Open: a tape (.tap .tzx .pzx .csw .wav), a snapshot (.sna .z80 .szx
 * .sp .snp .zxs), a +3 disk (.dsk, into drive A; +3 only) or a zip of one.
 * A tape starts loading (LOAD "" is typed for it, as FUSE's autoload does); a
 * snapshot replaces the machine's state and may switch the model. Returns 0,
 * or -1 with zxsession_last_error(). */
int  zxsession_open_file(zxsession *s, const char *path);
/* What kind of file it is by its name: 1 tape, 2 snapshot, 3 disk, 0 none. */
int  zxsession_media_kind(const char *path);
/* A file to FujiNet's SD folder, so CONFIG can mount it (cartridges: .rom). */
int  zxsession_import_to_sd(zxsession *s, const char *src_path, char *dest_out, int dest_sz);
int  zxsession_save_snapshot(zxsession *s, const char *path);  /* .szx .z80 .sna */

/* The tape deck. */
int  zxsession_tape_insert(zxsession *s, const char *path);
void zxsession_tape_play(zxsession *s);          /* toggles Play/Stop */
void zxsession_tape_stop(zxsession *s);
void zxsession_tape_rewind(zxsession *s);
void zxsession_tape_eject(zxsession *s);
typedef struct {
    int loaded, playing;
    int block, blocks;        /* current block (0-based, -1 none) and count */
    char name[256];           /* the file's name, no folder */
} zx_tape_state;
void zxsession_tape_state(zxsession *s, zx_tape_state *out);

/* The +3's drive A (B is unused: the +3 has one drive). */
int  zxsession_disk_insert(zxsession *s, int drive, const char *path);
void zxsession_disk_eject(zxsession *s, int drive);
int  zxsession_disk_loaded(zxsession *s, int drive, char *name, int namesz);

const char *zxsession_config_path(const zxsession *s);
const char *zxsession_data_path(const zxsession *s);
/* FujiNet's SD folder (Media > Open SD Folder shows it in the file manager). */
const char *zxsession_sd_path(const zxsession *s);

/* ---- debugger ------------------------------------------------------------*/
zxdebug *zxsession_debugger(zxsession *s);

#ifdef __cplusplus
}
#endif

#endif /* ZXSESSION_H */
