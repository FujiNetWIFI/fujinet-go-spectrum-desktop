/*
 * FujiNet Go ZX Spectrum -- the Windows (Win32) frontend.
 *
 * No toolkit: a plain window, a menu bar and a status bar, with the picture a
 * child window drawn by display.c (Direct3D 11, GDI as the fallback). That
 * keeps the artifact a folder you copy rather than a runtime hunt.
 *
 * Three Windows-specific things are load bearing:
 *
 *   The display's render thread is this platform's frame clock: it feeds each
 *   vblank to the core (display.c). There is no GdkFrameClock here, and a
 *   plain timer would beat against the panel.
 *
 *   WM_ACTIVATE releases every held key. Alt-tabbing away mid-game and coming
 *   back to a stick still pushed is the classic symptom of not doing this, and
 *   Windows is where it happens most, because the WM eats the key-up.
 *
 *   A system key (WM_SYSKEYDOWN) is passed to the session and swallowed only
 *   when it is bound (none is by default): Alt+F4, the menu mnemonics and
 *   Alt+Esc stay Windows'.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "zxsession.h"
#include "controllers/controllers_window.h"
#include "controllers/keyboard_window.h"
#include "debugger/dbg_window.h"
#include "display.h"
#include "fujilog.h"
#include "help/help_window.h"
#include "import.h"
#include "key_forward.h"
#include "prefs.h"
#include "toolbar.h"
#include "resource.h"
#include "win_common.h"

#define WIN_CLASS "FujiNetGoSpectrum"
#define APP_TITLE "FujiNet Go ZX Spectrum"
#define APP_TITLE_W L"FujiNet Go ZX Spectrum"
#define INSTANCE_MUTEX "Local\\FujiNetGoSpectrum.Instance"

/* How long a notice (a gamepad hot-plug, Preferences applying) stays in the
 * status bar. */
#define NOTICE_MS 4000

/* The status bar's first part: the FujiNet link dot. */
#define DOT_PART_W 22
/* the other parts, from the right: paste, tape, key mode, then the text */
enum { PART_DOT, PART_TEXT, PART_KEYS, PART_TAPE, PART_PASTE, PART_COUNT };

#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif

static zxsession *g_session;
static HWND g_hwnd, g_display, g_statusbar, g_toolbar;
static int g_aspect = 1, g_smooth = 0, g_fullscreen = 0;    /* the TV's shape on */
static int g_border = -1;        /* the border the window was last sized for */
static WINDOWPLACEMENT g_placement;
static int g_sysact_down[ZX_SYSACT_COUNT];
static unsigned g_pad_generation;
static char g_notice[640];
static DWORD g_notice_until;
static HBRUSH g_accent_brush;
static int g_importing;          /* Import to SD is up: its Help button is ours */

static void update_status(void);
static void sync_menu_checks(void);
static void layout_children(void);
static void layout_status_parts(void);

/* ---- small helpers -------------------------------------------------------- */

static int S(int v) { return zx_scale(v, zx_window_dpi(g_hwnd)); }

static int env_on(const char *name)
{
    const char *env = getenv(name);
    return env && *env && *env != '0';
}

static void notice(const char *text)
{
    snprintf(g_notice, sizeof g_notice, "%s", text);
    g_notice_until = GetTickCount() + NOTICE_MS;
    update_status();
}

/* ---- layout: picture, status bar --------------------------------------- */

static int statusbar_height(void)
{
    RECT r;
    if (!g_statusbar || !IsWindowVisible(g_statusbar)) return 0;
    GetWindowRect(g_statusbar, &r);
    return r.bottom - r.top;
}

/* The status bar's parts, right-aligned: dot, text, key mode, tape, paste
 * progress. */
static void layout_status_parts(void)
{
    RECT rc;
    int right[PART_COUNT], x, dpi;
    if (!g_statusbar) return;
    GetClientRect(g_hwnd, &rc);
    dpi = zx_window_dpi(g_hwnd);
    x = rc.right - zx_scale(24, dpi);               /* the size grip */
    right[PART_PASTE] = x;
    x -= zx_scale(120, dpi);  right[PART_TAPE] = x;
    x -= zx_scale(90, dpi);   right[PART_KEYS] = x;
    x -= zx_scale(120, dpi);  right[PART_TEXT] = x;
    right[PART_DOT] = zx_scale(DOT_PART_W, dpi);
    if (right[PART_TEXT] < right[PART_DOT] + zx_scale(120, dpi)) {
        /* too narrow for everything: the text keeps what is left */
        int base = right[PART_DOT] + zx_scale(120, dpi);
        right[PART_TEXT] = base;
        right[PART_KEYS] = base + zx_scale(90, dpi);
        right[PART_TAPE] = right[PART_KEYS] + zx_scale(120, dpi);
        right[PART_PASTE] = right[PART_TAPE] + zx_scale(120, dpi);
    }
    SendMessageA(g_statusbar, SB_SETPARTS, PART_COUNT, (LPARAM)right);
}

/* The toolbar across the top, the picture filling the client area above the
 * status bar. */
static void layout_children(void)
{
    RECT rc;
    int bottom, top = 0;
    if (!g_display) return;
    GetClientRect(g_hwnd, &rc);
    bottom = rc.bottom - statusbar_height();
    if (bottom < 0) bottom = 0;
    if (g_toolbar && !g_fullscreen) {
        top = zx_toolbar_height(zx_window_dpi(g_hwnd));
        MoveWindow(g_toolbar, 0, 0, rc.right, top, TRUE);
        ShowWindow(g_toolbar, SW_SHOW);
    } else if (g_toolbar) {
        ShowWindow(g_toolbar, SW_HIDE);
    }
    MoveWindow(g_display, 0, top, rc.right, bottom - top > 0 ? bottom - top : 0, TRUE);
}

/* ---- the machine ----------------------------------------------------------------- */

static void read_display_settings(void);

/* Power-cycle with the current settings: the session decides whether that is
 * a power cycle of the console alone or a restart of FujiNet, audio and the
 * gamepads with it. */
static void restart_session(void)
{
    if (zxsession_restart(g_session) != 0)
        zx_message(g_hwnd, zxsession_last_error(g_session), "Could not start", MB_ICONWARNING | MB_OK);
    read_display_settings();        /* a new machine can be another shape */
    zx_controllers_window_refresh();
    zx_keyboard_window_refresh();
    update_status();
}

static void restart_power(void)
{
    restart_session();
}

static void run_sysaction(int sa)
{
    switch (sa) {
    case ZX_SYSACT_POWER_CYCLE:
        restart_session();
        break;
    case ZX_SYSACT_DEBUG_STOP:
        /* Showing the debugger attaches it, and attaching stops the machine. */
        zx_debugger_show(g_hwnd, g_session);
        break;
    case ZX_SYSACT_CARD_MODE:
        /* a switch with no card in the slot does nothing */
        if (zxsession_card_mode(g_session) == ZX_CARD_OFF) break;
        zxsession_sysaction(g_session, sa);
        zx_controllers_window_refresh();
        break;
    default:
        zxsession_sysaction(g_session, sa);
        break;
    }
}

/* Files, dropped or named on the command line or chosen from File > Open: a
 * tape, a snapshot or a +3 disk goes to FUSE, anything else to the SD folder
 * for CONFIG to mount. */
static void load_media(const char *const *paths, int n)
{
    char note[600];
    if (zx_open_media(g_hwnd, g_session, paths, n, note, sizeof note) > 0 && note[0])
        notice(note);
    zx_controllers_window_refresh();
    zx_keyboard_window_refresh();
    read_display_settings();
    update_status();
}

/* ---- the clipboard ------------------------------------------------------------ */

static void copy_screen_text(void)
{
    static char text[16384];
    wchar_t *wide;
    size_t n = 0, nl = 0;
    HGLOBAL mem;
    int len = zxsession_screen_text(g_session, text, sizeof text,
                                    zxsession_card_running_mode(g_session) == ZX_CARD_SPECTRANET);
    if (len <= 0) return;
    for (const char *p = text; *p; p++) nl += *p == '\n';
    wide = zx_wide_dup(text);
    if (!wide) return;
    mem = GlobalAlloc(GMEM_MOVEABLE, (wcslen(wide) + nl + 1) * sizeof(wchar_t));
    if (mem) {
        wchar_t *dst = GlobalLock(mem);
        for (const wchar_t *p = wide; *p; p++) {
            if (*p == L'\n') dst[n++] = L'\r';
            dst[n++] = *p;
        }
        dst[n] = 0;
        GlobalUnlock(mem);
        if (OpenClipboard(g_hwnd)) {
            EmptyClipboard();
            if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
            CloseClipboard();
        } else {
            GlobalFree(mem);
        }
    }
    free(wide);
}

static void paste_clipboard(void)
{
    HANDLE h;
    if (!OpenClipboard(g_hwnd)) return;
    h = GetClipboardData(CF_UNICODETEXT);
    if (h) {
        const wchar_t *w = GlobalLock(h);
        if (w) {
            const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
            char *utf8 = n > 0 ? malloc((size_t)n) : NULL;
            if (utf8) {
                WideCharToMultiByte(CP_UTF8, 0, w, -1, utf8, n, NULL, NULL);
                zxsession_paste(g_session, utf8);
                free(utf8);
            }
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
}

/* ---- File and the tape and disk menus ------------------------------------------ */

static void file_open(void)
{
    char path[MAX_PATH];
    const char *one[1];
    if (!zx_pick_open(g_hwnd, path, sizeof path)) return;
    one[0] = path;
    load_media(one, 1);
}

static void save_snapshot(void)
{
    char path[MAX_PATH];
    if (!zx_pick_snapshot_save(g_hwnd, path, sizeof path)) return;
    if (zxsession_save_snapshot(g_session, path) != 0)
        zx_message(g_hwnd, zxsession_last_error(g_session), "Could not save", MB_ICONWARNING | MB_OK);
    else
        notice("Snapshot saved");
}

static void tape_insert(void)
{
    char path[MAX_PATH];
    if (!zx_pick_tape(g_hwnd, path, sizeof path)) return;
    if (zxsession_tape_insert(g_session, path) != 0)
        zx_message(g_hwnd, zxsession_last_error(g_session), "Could not insert", MB_ICONWARNING | MB_OK);
    update_status();
}

static void disk_insert(void)
{
    char path[MAX_PATH];
    if (!zx_pick_disk(g_hwnd, path, sizeof path)) return;
    if (zxsession_disk_insert(g_session, 0, path) != 0)
        zx_message(g_hwnd, zxsession_last_error(g_session), "Could not insert", MB_ICONWARNING | MB_OK);
    update_status();
}

/* ---- status ------------------------------------------------------------------------- */

static void set_text_utf8(HWND h, const char *text, int statusbar)
{
    wchar_t w[512];
    MultiByteToWideChar(CP_UTF8, 0, text, -1, w, 512);
    if (statusbar) SendMessageW(h, SB_SETTEXTW, 1, (LPARAM)w);   /* part 1: the text */
    else SetWindowTextW(h, w);
}

static void set_part(int part, const char *text)
{
    wchar_t w[1024];
    static char last[PART_COUNT][1024];
    if (strcmp(last[part], text) == 0) return;
    snprintf(last[part], sizeof last[part], "%s", text);
    MultiByteToWideChar(CP_UTF8, 0, text, -1, w, 1024);
    SendMessageW(g_statusbar, SB_SETTEXTW, (WPARAM)part, (LPARAM)w);
}

static void update_status(void)
{
    char st[160], line[700], tape[300], paste[48];
    zx_tape_state ts;
    int pending, m;

    if (!zxsession_is_running(g_session)) {
        set_text_utf8(g_hwnd, APP_TITLE " \xe2\x80\x94 stopped", 0);
        snprintf(st, sizeof st, "stopped");
    } else {
        set_text_utf8(g_hwnd, APP_TITLE, 0);
        st[0] = '\0';
        zxsession_card_status(g_session, st, sizeof st);
    }
    if (!g_statusbar) return;
    zx_toolbar_refresh();
    m = zxsession_machine(g_session);
    /* Part 0 is the link dot, drawn in WM_DRAWITEM from this item data. */
    SendMessageA(g_statusbar, SB_SETTEXTA, SBT_OWNERDRAW | PART_DOT,
                 (LPARAM)(zxsession_card_link_up(g_session) == 1));
    if (g_notice[0] && GetTickCount() < g_notice_until) {
        snprintf(line, sizeof line, "%s", g_notice);
    } else {
        g_notice[0] = '\0';
        snprintf(line, sizeof line, "%s \xe2\x80\x94 %s%s", zx_machine_name(m >= 0 && m < ZX_MACHINE_COUNT ? m : 1), st,
                 zxsession_fujinet_external(g_session) ? " (external)"
                 : zxsession_fujinet_running(g_session) ? "" : " (runtime not running)");
    }
    set_part(PART_TEXT, line);
    set_part(PART_KEYS, zxsession_key_mode(g_session) == ZX_KEYMODE_POSITIONAL ? "Positional" : "Natural");
    zxsession_tape_state(g_session, &ts);
    tape[0] = '\0';
    if (ts.loaded)
        snprintf(tape, sizeof tape, "Tape: %s %d/%d%s", ts.name, ts.block + 1, ts.blocks, ts.playing ? " playing" : "");
    set_part(PART_TAPE, tape);
    pending = zxsession_paste_pending(g_session);
    paste[0] = '\0';
    if (pending > 0) snprintf(paste, sizeof paste, "Pasting: %d left", pending);
    set_part(PART_PASTE, paste);
}

/* The link dot: the accent while the card's link to FujiNet is up, grey
 * otherwise. */
static void draw_status_dot(const DRAWITEMSTRUCT *di)
{
    const int up = di->itemData != 0;
    const int size = S(10);
    RECT r = di->rcItem;
    const int x = r.left + ((r.right - r.left) - size) / 2;
    const int y = r.top + ((r.bottom - r.top) - size) / 2;
    HGDIOBJ oldb = SelectObject(di->hDC, up ? (HGDIOBJ)g_accent_brush : GetStockObject(GRAY_BRUSH));
    HGDIOBJ oldp = SelectObject(di->hDC, GetStockObject(NULL_PEN));
    Ellipse(di->hDC, x, y, x + size + 1, y + size + 1);
    SelectObject(di->hDC, oldp);
    SelectObject(di->hDC, oldb);
}

/* Gamepad hot-plug: the session bumps a generation on every add/remove and
 * keeps the last event as text; show it for a few seconds. */
static void poll_gamepads(void)
{
    const unsigned gen = zxsession_gamepad_generation(g_session);
    char text[160];
    if (gen == g_pad_generation) return;
    g_pad_generation = gen;
    if (zxsession_gamepad_last_event(g_session, text, sizeof text) > 0)
        notice(text);
    zx_controllers_window_refresh();
    zx_prefs_gamepads_changed();
}

/* ---- menu ----------------------------------------------------------------------------- */

static void sync_machine_menu(void)
{
    HMENU m = GetMenu(g_hwnd);
    zx_tape_state ts;
    int i, machine, mode, border;
    unsigned card;
    if (!m) return;
    machine = zxsession_machine(g_session);
    mode = zxsession_card_mode(g_session);
    border = zxsession_get_int(g_session, "border", ZX_BORDER_FULL);
    card = zxsession_card_settings(g_session);
    CheckMenuItem(m, IDM_PAUSE, MF_BYCOMMAND | (zxsession_is_paused(g_session) ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuRadioItem(m, IDM_MODEL_FIRST, IDM_MODEL_FIRST + ZX_MACHINE_COUNT - 1, IDM_MODEL_FIRST + machine, MF_BYCOMMAND);
    CheckMenuRadioItem(m, IDM_CARD_FIRST, IDM_CARD_FIRST + ZX_CARD_MODE_COUNT - 1, IDM_CARD_FIRST + mode, MF_BYCOMMAND);
    CheckMenuRadioItem(m, IDM_BORDER_FIRST, IDM_BORDER_FIRST + ZX_BORDER_COUNT - 1, IDM_BORDER_FIRST + border, MF_BYCOMMAND);
    CheckMenuItem(m, IDM_CARD_RST8, MF_BYCOMMAND | (card & ZX_CARD_SET_RST8 ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(m, IDM_CARD_PRINTER, MF_BYCOMMAND | (card & ZX_CARD_SET_ZXPRINTER ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(m, IDM_CARD_KEMPSTON, MF_BYCOMMAND | (card & ZX_CARD_SET_KEMPSTON ? MF_CHECKED : MF_UNCHECKED));
    for (i = IDM_CARD_BUTTON; i <= IDM_CARD_KEMPSTON; i++)
        EnableMenuItem(m, i, MF_BYCOMMAND | (mode == ZX_CARD_OFF ? MF_GRAYED : MF_ENABLED));
    CheckMenuRadioItem(m, IDM_KEYS_NATURAL, IDM_KEYS_POSITION,
                       zxsession_key_mode(g_session) == ZX_KEYMODE_POSITIONAL ? IDM_KEYS_POSITION : IDM_KEYS_NATURAL,
                       MF_BYCOMMAND);
    zxsession_tape_state(g_session, &ts);
    EnableMenuItem(m, IDM_TAPE_PLAY, MF_BYCOMMAND | (ts.loaded ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(m, IDM_TAPE_REWIND, MF_BYCOMMAND | (ts.loaded ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(m, IDM_TAPE_EJECT, MF_BYCOMMAND | (ts.loaded ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(m, IDM_DISK_INSERT, MF_BYCOMMAND | (zx_machine_has_disk(machine) ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(m, IDM_DISK_EJECT, MF_BYCOMMAND | (zx_machine_has_disk(machine) &&
                   zxsession_disk_loaded(g_session, 0, NULL, 0) ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(m, IDM_PASTE_CANCEL, MF_BYCOMMAND | (zxsession_paste_pending(g_session) > 0 ? MF_ENABLED : MF_GRAYED));
}

static void sync_menu_checks(void)
{
    sync_machine_menu();
}

static void build_menu(HWND hwnd)
{
    HMENU bar = CreateMenu();
    HMENU file = CreatePopupMenu();
    HMENU edit = CreatePopupMenu();
    HMENU machine = CreatePopupMenu();
    HMENU model = CreatePopupMenu();
    HMENU card = CreatePopupMenu();
    HMENU tape = CreatePopupMenu();
    HMENU disk = CreatePopupMenu();
    HMENU view = CreatePopupMenu();
    HMENU border = CreatePopupMenu();
    HMENU keys = CreatePopupMenu();
    HMENU fuji = CreatePopupMenu();
    HMENU help = CreatePopupMenu();
    int i;

    AppendMenuA(file, MF_STRING, IDM_OPEN, "&Open...");
    AppendMenuA(file, MF_STRING, IDM_SAVE_SNAPSHOT, "&Save Snapshot...");
    AppendMenuA(file, MF_SEPARATOR, 0, NULL);
    AppendMenuA(file, MF_STRING, IDM_IMPORT_SD, "&Import to SD...\tCtrl+Shift+I");
    AppendMenuA(file, MF_STRING, IDM_OPEN_SD, "Open &SD Folder");
    AppendMenuA(file, MF_SEPARATOR, 0, NULL);
    AppendMenuA(file, MF_STRING, IDM_EXIT, "E&xit\tCtrl+Shift+Q");

    AppendMenuA(edit, MF_STRING, IDM_COPY_TEXT, "&Copy Screen Text\tCtrl+Shift+C");
    AppendMenuA(edit, MF_STRING, IDM_PASTE, "&Paste\tCtrl+Shift+V");
    AppendMenuA(edit, MF_STRING, IDM_PASTE_CANCEL, "Cancel Pa&ste");
    AppendMenuA(edit, MF_SEPARATOR, 0, NULL);
    AppendMenuA(edit, MF_STRING, IDM_SETTINGS, "Pre&ferences...\tCtrl+Shift+,");

    for (i = 0; i < ZX_MACHINE_COUNT; i++)
        AppendMenuA(model, MF_STRING, (UINT_PTR)(IDM_MODEL_FIRST + i), zx_machine_name(i));
    for (i = 0; i < ZX_CARD_MODE_COUNT; i++)
        AppendMenuA(card, MF_STRING, (UINT_PTR)(IDM_CARD_FIRST + i), zx_card_mode_name(i));
    AppendMenuA(card, MF_SEPARATOR, 0, NULL);
    AppendMenuA(card, MF_STRING, IDM_CARD_BUTTON, "Card &Button (NMI)");
    AppendMenuA(card, MF_STRING, IDM_CARD_RST8, "&% Statements");
    AppendMenuA(card, MF_STRING, IDM_CARD_PRINTER, "ZX &Printer");
    AppendMenuA(card, MF_STRING, IDM_CARD_KEMPSTON, "&Kempston Port");
    AppendMenuA(machine, MF_POPUP, (UINT_PTR)model, "&Model");
    AppendMenuA(machine, MF_POPUP, (UINT_PTR)card, "&Card");
    AppendMenuA(machine, MF_SEPARATOR, 0, NULL);
    AppendMenuA(machine, MF_STRING, IDM_RESET, "&Reset");
    AppendMenuA(machine, MF_STRING, IDM_POWER_CYCLE, "Power &Cycle\tCtrl+Shift+R");
    AppendMenuA(machine, MF_STRING, IDM_PAUSE, "&Pause");

    AppendMenuA(tape, MF_STRING, IDM_TAPE_INSERT, "&Insert...");
    AppendMenuA(tape, MF_STRING, IDM_TAPE_PLAY, "&Play/Stop\tCtrl+Shift+P");
    AppendMenuA(tape, MF_STRING, IDM_TAPE_REWIND, "&Rewind");
    AppendMenuA(tape, MF_STRING, IDM_TAPE_EJECT, "&Eject");
    AppendMenuA(disk, MF_STRING, IDM_DISK_INSERT, "&Insert...");
    AppendMenuA(disk, MF_STRING, IDM_DISK_EJECT, "&Eject");

    for (i = 0; i < ZX_BORDER_COUNT; i++)
        AppendMenuA(border, MF_STRING, (UINT_PTR)(IDM_BORDER_FIRST + i), zx_border_name(i));
    AppendMenuA(keys, MF_STRING, IDM_KEYS_NATURAL, "&Natural");
    AppendMenuA(keys, MF_STRING, IDM_KEYS_POSITION, "&Positional");
    AppendMenuA(view, MF_STRING, IDM_CONTROLLERS, "&Controllers\tF9");
    AppendMenuA(view, MF_STRING, IDM_KEYBOARD, "&Keyboard\tF10");
    AppendMenuA(view, MF_STRING, IDM_DEBUGGER, "&Debugger\tF12");
    AppendMenuA(view, MF_STRING, IDM_FULLSCREEN, "&Full Screen\tF11");
    AppendMenuA(view, MF_SEPARATOR, 0, NULL);
    AppendMenuA(view, MF_POPUP, (UINT_PTR)border, "&Border");
    AppendMenuA(view, MF_POPUP, (UINT_PTR)keys, "Key &Mode");

    AppendMenuA(fuji, MF_STRING, IDM_FUJINET_CONFIG, "Open &Web UI");
    AppendMenuA(fuji, MF_STRING, IDM_FUJINET_LOG, "Console &Log");
    AppendMenuA(fuji, MF_STRING, IDM_FUJINET_RESTART, "&Restart FujiNet");

    AppendMenuA(help, MF_STRING, IDM_HELP, APP_TITLE " &Help\tCtrl+Shift+H");
    AppendMenuA(help, MF_SEPARATOR, 0, NULL);
    AppendMenuA(help, MF_STRING, IDM_ABOUT, "&About " APP_TITLE);

    AppendMenuA(bar, MF_POPUP, (UINT_PTR)file, "&File");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)edit, "&Edit");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)machine, "&Machine");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)tape, "&Tape");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)disk, "&Disk");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)view, "&View");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)fuji, "F&ujiNet");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)help, "&Help");
    SetMenu(hwnd, bar);
    sync_machine_menu();
}

/* ---- Preferences glue -------------------------------------------------------------------- */

/* The client size the picture wants for the display area: three times the
 * frame in height (two for the tallest), at the chosen shape, at dpi. */
static void picture_size(int dpi, int *cw, int *ch)
{
    static const int heights[ZX_BORDER_COUNT] = { 240, 216, 192 };
    const int border = zxsession_get_int(g_session, "border", ZX_BORDER_FULL);
    const int fh = heights[border >= 0 && border < ZX_BORDER_COUNT ? border : 0];
    const int h = fh * 3 <= 720 ? fh * 3 : fh * 2;
    int num = 4, den = 3;
    zxsession_display_aspect(border, !g_aspect, &num, &den);
    *cw = zx_scale((int)((double)h * num / (den ? den : 1) + 0.5), dpi);
    *ch = zx_scale(h, dpi);
}

/* The window follows a new display area: its client becomes the picture's
 * size again (not when it is full screen, maximized or minimized). */
static void resize_for_picture(void)
{
    int cw, ch;
    SIZE outer;
    RECT r;
    if (g_fullscreen || IsZoomed(g_hwnd) || IsIconic(g_hwnd)) return;
    picture_size(zx_window_dpi(g_hwnd), &cw, &ch);
    outer = zx_outer_size(g_hwnd, cw, ch + statusbar_height() + (g_toolbar ? zx_toolbar_height(zx_window_dpi(g_hwnd)) : 0), TRUE);
    GetWindowRect(g_hwnd, &r);
    SetWindowPos(g_hwnd, NULL, r.left, r.top, outer.cx, outer.cy, SWP_NOZORDER | SWP_NOACTIVATE);
}

/* The picture options live in the settings: Preferences writes them and says
 * so. */
static void read_display_settings(void)
{
    const int border = zxsession_get_int(g_session, "border", ZX_BORDER_FULL);
    const int aspect = zxsession_get_int(g_session, "aspect", 0) == 0;
    const int changed = border != g_border || aspect != g_aspect;
    g_aspect = aspect;
    g_smooth = zxsession_get_int(g_session, "smooth", 0) != 0;
    zx_display_set_options(g_aspect, g_smooth);
    if (changed && g_border >= 0) {
        g_border = border;
        resize_for_picture();
    }
    g_border = border;
    zx_controllers_window_refresh();
    zx_keyboard_window_refresh();
    sync_menu_checks();
}

static void prefs_closed(int dirty)
{
    if (!dirty) return;
    restart_session();
    notice("Preferences applied: the machine was power-cycled");
}

static void open_controllers(void)
{
    if (!zx_controllers_window_visible()) zx_controllers_window_toggle(g_hwnd, g_session);
}

static void show_prefs(void)
{
    static const zx_prefs_hooks hooks = { read_display_settings, prefs_closed, open_controllers };
    zx_prefs_show(g_hwnd, g_session, &hooks);
}

static void open_web_ui(HWND owner)
{
    if (zxsession_fujinet_external(g_session)) {
        zx_message(owner, "FujiNet is external: use the web UI of the instance this app dials.", "FujiNet",
                   MB_ICONINFORMATION | MB_OK);
        return;
    }
    if (!zxsession_fujinet_running(g_session)) {
        zx_message(owner, "FujiNet is not running.", "FujiNet", MB_ICONINFORMATION | MB_OK);
        return;
    }
    ShellExecuteA(owner, "open", zxsession_fujinet_webui_url(g_session), NULL, NULL, SW_SHOWNORMAL);
}

static void show_log(void)
{
    if (zxsession_fujinet_external(g_session)) {
        zx_message(g_hwnd, "FujiNet is external: its console output is in the process that is running it.",
                   "FujiNet", MB_ICONINFORMATION | MB_OK);
        return;
    }
    zx_fujilog_show(g_hwnd, g_session);
}

static void show_about(void)
{
    zx_message(g_hwnd,
        APP_TITLE " " ZX_VERSION_STRING "\n"
        "A ZX Spectrum (16K to +3) with the FujiNet card in the edge connector\n\n"
        "The Spectrum is FUSE 1.10.2 with libspectrum 1.9.0 (GPL-2.0+). The\n"
        "FujiNet firmware (GPL-3.0+) runs inside the app, and the card runs its\n"
        "own firmware: CONFIG, or the real SpectraNet. The Spectrum ROMs are\n"
        "built in.\n\n"
        "Copyright \xc2\xa9 2026 Thomas Cherryhomes \xe2\x80\x94 GPL-3.0-or-later\n"
        "https://fujinet.online/\n"
        "Issues: https://github.com/FujiNetWIFI/fujinet-go-spectrum-desktop/issues",
        "About " APP_TITLE, MB_ICONINFORMATION | MB_OK);
}

/* ---- window ---------------------------------------------------------------------------------- */

static void toggle_fullscreen(HWND hwnd)
{
    DWORD style = GetWindowLong(hwnd, GWL_STYLE);
    if (!g_fullscreen) {
        MONITORINFO mi;
        memset(&mi, 0, sizeof mi);
        mi.cbSize = sizeof mi;
        g_placement.length = sizeof g_placement;
        GetWindowPlacement(hwnd, &g_placement);
        if (GetMonitorInfo(MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY), &mi)) {
            SetWindowLong(hwnd, GWL_STYLE, style & ~WS_OVERLAPPEDWINDOW);
            SetMenu(hwnd, NULL);
            ShowWindow(g_statusbar, SW_HIDE);
            g_fullscreen = 1;
            SetWindowPos(hwnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top,
                         mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top,
                         SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        }
    } else {
        SetWindowLong(hwnd, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
        build_menu(hwnd);
        ShowWindow(g_statusbar, SW_SHOW);
        g_fullscreen = 0;
        SetWindowPlacement(hwnd, &g_placement);
        SetWindowPos(hwnd, NULL, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    }
    layout_children();
}

static LRESULT CALLBACK wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg >= 0xC000 && msg == zx_import_help_msg() && g_importing) {
        zx_help_show(hwnd, "media");
        return 0;
    }
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        if (g_statusbar) SendMessageA(g_statusbar, WM_SIZE, 0, 0);
        layout_status_parts();
        layout_children();
        /* minimized: nothing to draw, so the render thread sleeps (the
         * machine, the audio and FujiNet run on) */
        zx_display_set_active(wp != SIZE_MINIMIZED);
        return 0;
    case WM_DRAWITEM:
        if (wp == IDC_STATUSBAR) { draw_status_dot((const DRAWITEMSTRUCT *)lp); return TRUE; }
        break;
    case WM_INITMENUPOPUP:
        sync_machine_menu();
        break;
    case WM_ENTERMENULOOP:
        /* The menu takes the keyboard: whatever was held lets go now rather
         * than staying down until the key is pressed again. */
        zxsession_release_all(g_session);
        zx_toolbar_release();
        memset(g_sysact_down, 0, sizeof g_sysact_down);
        break;
    case WM_DPICHANGED: {
        const RECT *r = (const RECT *)lp;
        SetWindowPos(hwnd, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }

    /* WM_SYSKEY* as well: Windows reports Alt -- and every key pressed while
     * it is down -- as a system key. One that drives the console (a bound
     * key) is the console's; the rest (Alt+F4, the menu mnemonics, Alt+Esc)
     * stay Windows'. */
    case WM_KEYDOWN: case WM_SYSKEYDOWN: {
        uint32_t ks;
        int sa;
        const int repeat = (lp & (1 << 30)) != 0;
        if (zx_controllers_map_key(msg, wp, lp)) return 0;
        if (zx_keyboard_map_key(msg, wp, lp)) return 0;
        if (wp == VK_F9) { if (!repeat) zx_controllers_window_toggle(hwnd, g_session); return 0; }
        if (wp == VK_F10) { if (!repeat) zx_keyboard_window_toggle(hwnd, g_session); return 0; }
        if (wp == VK_F12) { if (!repeat) zx_debugger_toggle(hwnd, g_session); return 0; }
        if (wp == VK_F11) { if (!repeat) toggle_fullscreen(hwnd); return 0; }
        if (msg == WM_KEYDOWN && zx_app_key(wp)) {
            /* Ctrl+Shift+H and F1 are the Help's, taken before the message reaches here */
            if (repeat) return 0;
            if (GetKeyState(VK_SHIFT) & 0x8000) {
                switch (wp) {
                case 'I': PostMessage(hwnd, WM_COMMAND, IDM_IMPORT_SD, 0); break;
                case 'Q': PostMessage(hwnd, WM_COMMAND, IDM_EXIT, 0); break;
                case 'C': PostMessage(hwnd, WM_COMMAND, IDM_COPY_TEXT, 0); break;
                case 'V': PostMessage(hwnd, WM_COMMAND, IDM_PASTE, 0); break;
                case 'R': PostMessage(hwnd, WM_COMMAND, IDM_POWER_CYCLE, 0); break;
                case 'P': PostMessage(hwnd, WM_COMMAND, IDM_TAPE_PLAY, 0); break;
                case VK_OEM_COMMA: PostMessage(hwnd, WM_COMMAND, IDM_SETTINGS, 0); break;
                default: break;
                }
            }
            return 0;
        }
        if (msg == WM_SYSKEYDOWN) {
            /* the session's own actions never fire from a system key */
            if (zx_forward_key(g_session, msg, wp, lp)) return 0;
            break;
        }
        ks = zx_keysym_from_msg(wp, lp);
        if (!ks) break;
        /* The session's own actions first; then the machine, through the
         * bindings like every other key. */
        sa = zxsession_key_sysaction(g_session, ks);
        if (sa >= 0) {
            if (!repeat && !g_sysact_down[sa]) {
                g_sysact_down[sa] = 1;
                run_sysaction(sa);
                update_status();
            }
            return 0;
        }
        if (zx_forward_key(g_session, msg, wp, lp)) return 0;
        break;
    }
    case WM_KEYUP: case WM_SYSKEYUP: {
        uint32_t ks;
        int sa;
        if (zx_controllers_map_key(msg, wp, lp)) return 0;
        if (zx_keyboard_map_key(msg, wp, lp)) return 0;
        if (wp == VK_F10) return 0;
        ks = zx_keysym_from_msg(wp, lp);
        if (!ks) break;
        sa = zxsession_key_sysaction(g_session, ks);
        if (sa >= 0) {
            g_sysact_down[sa] = 0;
            zxsession_sysaction_release(g_session, sa);
            return 0;
        }
        /* A bound Alt's release stops here, so it does not also put the menu
         * bar into keyboard mode. */
        if (zx_forward_key(g_session, msg, wp, lp)) return 0;
        break;
    }
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE) {
            zxsession_release_all(g_session);
            zx_toolbar_release();
            memset(g_sysact_down, 0, sizeof g_sysact_down);
        }
        return 0;

    case WM_TIMER:
        if (wp == IDT_STATUS) {
            update_status();
        } else if (wp == IDT_SYSACT) {
            int sa;
            while (zxsession_sysaction_take(g_session, &sa)) {
                run_sysaction(sa);
                update_status();
            }
            poll_gamepads();
        }
        return 0;

    case WM_COMMAND: {
        const int id = LOWORD(wp);
        if (id >= IDM_MODEL_FIRST && id < IDM_MODEL_FIRST + ZX_MACHINE_COUNT) {
            zxsession_set_int(g_session, "machine", id - IDM_MODEL_FIRST);
            restart_session();
            return 0;
        }
        if (id >= IDM_CARD_FIRST && id < IDM_CARD_FIRST + ZX_CARD_MODE_COUNT) {
            zxsession_set_card_mode(g_session, id - IDM_CARD_FIRST);
            zx_controllers_window_refresh();
            update_status();
            return 0;
        }
        if (id >= IDM_BORDER_FIRST && id < IDM_BORDER_FIRST + ZX_BORDER_COUNT) {
            zxsession_set_border(g_session, id - IDM_BORDER_FIRST);
            read_display_settings();
            return 0;
        }
        switch (id) {
        case IDM_OPEN: file_open(); return 0;
        case IDM_SAVE_SNAPSHOT: save_snapshot(); return 0;
        case IDM_IMPORT_SD:
            g_importing = 1;
            zx_import_to_sd(hwnd, g_session);
            g_importing = 0;
            return 0;
        case IDM_OPEN_SD: zx_open_sd_folder(hwnd, g_session); return 0;
        case IDM_TAPE_INSERT: tape_insert(); return 0;
        case IDM_TAPE_PLAY: zxsession_tape_play(g_session); update_status(); return 0;
        case IDM_TAPE_REWIND: zxsession_tape_rewind(g_session); update_status(); return 0;
        case IDM_TAPE_EJECT: zxsession_tape_eject(g_session); update_status(); return 0;
        case IDM_DISK_INSERT: disk_insert(); return 0;
        case IDM_DISK_EJECT: zxsession_disk_eject(g_session, 0); update_status(); return 0;
        case IDM_COPY_TEXT: copy_screen_text(); return 0;
        case IDM_PASTE: paste_clipboard(); update_status(); return 0;
        case IDM_PASTE_CANCEL: zxsession_paste_cancel(g_session); update_status(); return 0;
        case IDM_RESET: zxsession_reset(g_session); return 0;
        case IDM_POWER_CYCLE: run_sysaction(ZX_SYSACT_POWER_CYCLE); return 0;
        case IDM_CARD_BUTTON:
            /* a menu pick is a press and a release: a tap of the card's NMI button */
            zxsession_card_button(g_session, 1);
            Sleep(60);
            zxsession_card_button(g_session, 0);
            return 0;
        case IDM_CARD_RST8:
        case IDM_CARD_PRINTER:
        case IDM_CARD_KEMPSTON: {
            const unsigned bit = id == IDM_CARD_RST8 ? ZX_CARD_SET_RST8
                               : id == IDM_CARD_PRINTER ? ZX_CARD_SET_ZXPRINTER : ZX_CARD_SET_KEMPSTON;
            const int on = (zxsession_card_settings(g_session) & bit) != 0;
            zxsession_card_set_settings(g_session, on ? 0 : bit, on ? bit : 0);
            return 0;
        }
        case IDM_FUJINET_RESTART: restart_session(); return 0;
        case IDM_PAUSE: zxsession_set_paused(g_session, !zxsession_is_paused(g_session)); return 0;
        case IDM_KEYS_NATURAL:
            zxsession_set_key_mode(g_session, ZX_KEYMODE_NATURAL);
            update_status();
            return 0;
        case IDM_KEYS_POSITION:
            zxsession_set_key_mode(g_session, ZX_KEYMODE_POSITIONAL);
            update_status();
            return 0;
        case IDM_CONTROLLERS: zx_controllers_window_toggle(hwnd, g_session); return 0;
        case IDM_KEYBOARD: zx_keyboard_window_toggle(hwnd, g_session); return 0;
        case IDM_DEBUGGER: zx_debugger_toggle(hwnd, g_session); return 0;
        case IDM_FULLSCREEN: toggle_fullscreen(hwnd); return 0;
        case IDM_SETTINGS: show_prefs(); return 0;
        case IDM_FUJINET_LOG: show_log(); return 0;
        case IDM_FUJINET_CONFIG: open_web_ui(hwnd); return 0;
        case IDM_HELP: zx_help_for(hwnd); return 0;
        case IDM_ABOUT: show_about(); return 0;
        case IDM_EXIT: PostMessage(hwnd, WM_CLOSE, 0, 0); return 0;
        default: break;
        }
        break;
    }

    case WM_HELP:
        /* the Help button of the import chooser's message boxes (F1 is the machine's) */
        if (g_importing) { zx_help_show(hwnd, "media"); return TRUE; }
        break;

    case WM_DROPFILES: {
        const UINT n = DragQueryFileA((HDROP)wp, 0xFFFFFFFFu, NULL, 0);
        static char names[32][MAX_PATH];
        const char *list[32];
        UINT i, count = 0;
        for (i = 0; i < n && count < 32; i++)
            if (DragQueryFileA((HDROP)wp, i, names[count], MAX_PATH)) { list[count] = names[count]; count++; }
        DragFinish((HDROP)wp);
        if (count) load_media(list, (int)count);
        return 0;
    }

    /* a second launch hands its file to this one */
    case WM_COPYDATA: {
        const COPYDATASTRUCT *cd = (const COPYDATASTRUCT *)lp;
        if (cd && cd->dwData == 1 && cd->lpData && cd->cbData > 1 && cd->cbData < MAX_PATH) {
            char path[MAX_PATH];
            memcpy(path, cd->lpData, cd->cbData);
            path[sizeof path - 1] = '\0';
            const char *one[1];
            one[0] = path;
            if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
            load_media(one, 1);
        }
        return TRUE;
    }

    case WM_CLOSE:
        zx_prefs_abandon();
        break;
    case WM_DESTROY:
        KillTimer(hwnd, IDT_STATUS);
        KillTimer(hwnd, IDT_SYSACT);
        PostQuitMessage(0);
        return 0;
    default: break;
    }
    return DefWindowProc(hwnd, msg, wp, lp);
}

/* The path on the command line, quotes and all. */
static int command_line_path(const char *cmdline, char *out, size_t outsz)
{
    const char *p = cmdline;
    size_t n;
    if (!cmdline || !*cmdline) return 0;
    if (*p == '"') p++;
    snprintf(out, outsz, "%s", p);
    n = strlen(out);
    while (n && (out[n - 1] == '"' || out[n - 1] == ' ')) out[--n] = '\0';
    return out[0] != '\0';
}

/* One copy of the app: a second launch brings the first forward and hands it
 * the file it was started with. 1 when this process should exit. */
static int hand_over_to_running_instance(const char *path)
{
    HANDLE mutex = CreateMutexA(NULL, FALSE, INSTANCE_MUTEX);
    HWND other;
    if (!mutex || GetLastError() != ERROR_ALREADY_EXISTS)
        return 0;
    other = FindWindowA(WIN_CLASS, NULL);
    if (!other)
        return 0;
    if (path && path[0]) {
        COPYDATASTRUCT cd;
        cd.dwData = 1;
        cd.cbData = (DWORD)strlen(path) + 1;
        cd.lpData = (void *)path;
        SendMessageA(other, WM_COPYDATA, (WPARAM)g_hwnd, (LPARAM)&cd);
    }
    if (IsIconic(other)) ShowWindow(other, SW_RESTORE);
    SetForegroundWindow(other);
    return 1;
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmdline, int show)
{
    WNDCLASSEX wc;
    MSG msg;
    zxsession_start_opts opts;
    RECT want;
    INITCOMMONCONTROLSEX icc = { sizeof icc, ICC_BAR_CLASSES | ICC_TAB_CLASSES | ICC_STANDARD_CLASSES };
    char media[MAX_PATH];
    int have_media, dpi;
    (void)prev;

    have_media = command_line_path(cmdline, media, sizeof media);
    if (hand_over_to_running_instance(have_media ? media : NULL))
        return 0;

    InitCommonControlsEx(&icc);
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);     /* the folder browser */

    g_session = zxsession_new(NULL);
    if (!g_session) {
        MessageBoxA(NULL, "Could not create the session (unusable config or data directories?)",
                    APP_TITLE, MB_ICONERROR | MB_OK);
        return 1;
    }
    g_accent_brush = CreateSolidBrush(RGB((ZXSESSION_ACCENT_RGB >> 16) & 0xff,
                                          (ZXSESSION_ACCENT_RGB >> 8) & 0xff,
                                          ZXSESSION_ACCENT_RGB & 0xff));

    /* "aspect": 0 (the default) the television's shape, 1 square dots --
     * the family's meaning, shared with the other frontends */
    g_aspect = zxsession_get_int(g_session, "aspect", 0) == 0;
    g_border = zxsession_get_int(g_session, "border", ZX_BORDER_FULL);
    g_smooth = zxsession_get_int(g_session, "smooth", 0);

    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = wndproc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = WIN_CLASS;
    wc.hIcon = LoadIcon(inst, MAKEINTRESOURCE(IDI_APPICON));
    wc.hIconSm = wc.hIcon;
    RegisterClassEx(&wc);

    /* The picture's size for the display area, plus chrome, at the screen's DPI. */
    dpi = zx_system_dpi();
    {
        int cw, ch;
        picture_size(dpi, &cw, &ch);
        SetRect(&want, 0, 0, cw, ch);
    }
    AdjustWindowRectEx(&want, WS_OVERLAPPEDWINDOW, TRUE, WS_EX_ACCEPTFILES);
    g_hwnd = CreateWindowEx(WS_EX_ACCEPTFILES, WIN_CLASS, APP_TITLE, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                            CW_USEDEFAULT, CW_USEDEFAULT, want.right - want.left,
                            want.bottom - want.top + zx_scale(24, dpi) + zx_toolbar_height(dpi), NULL, NULL, inst, NULL);
    if (!g_hwnd) return 1;
    build_menu(g_hwnd);
    g_statusbar = CreateWindowExA(0, STATUSCLASSNAMEA, "", WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP,
                                  0, 0, 0, 0, g_hwnd, (HMENU)(INT_PTR)IDC_STATUSBAR, inst, NULL);
    layout_status_parts();
    zx_help_set_context(g_hwnd, "main", 1);
    {
        static const zx_toolbar_hooks tb = { update_status, restart_power };
        g_toolbar = zx_toolbar_create(g_hwnd, g_session, &tb);
    }
    g_display = zx_display_create(g_hwnd, g_session);
    zx_display_set_options(g_aspect, g_smooth);
    layout_children();
    ShowWindow(g_hwnd, show);

    zxsession_default_opts(g_session, &opts);
    if (zxsession_start(g_session, &opts) != 0)
        zx_message(g_hwnd, zxsession_last_error(g_session), APP_TITLE, MB_ICONWARNING | MB_OK);
    if (have_media) {
        const char *one[1];
        one[0] = media;
        load_media(one, 1);
    }
    g_pad_generation = zxsession_gamepad_generation(g_session);
    SetTimer(g_hwnd, IDT_STATUS, 250, NULL);
    SetTimer(g_hwnd, IDT_SYSACT, 100, NULL);
    update_status();

    if (env_on("ZXS_OPEN_CONTROLLERS")) zx_controllers_window_toggle(g_hwnd, g_session);
    if (env_on("ZXS_OPEN_KEYBOARD")) zx_keyboard_window_toggle(g_hwnd, g_session);
    if (env_on("ZXS_OPEN_DEBUGGER")) zx_debugger_show(g_hwnd, g_session);
    if (env_on("ZXS_OPEN_SETTINGS")) show_prefs();

    while (GetMessage(&msg, NULL, 0, 0) > 0) {
        /* Before TranslateMessage, so the sub-windows' keys reach them
         * regardless of which child control has the focus. */
        if (zx_prefs_pretranslate(&msg)) continue;     /* first: it may be capturing a key */
        if (zx_help_pretranslate(&msg)) continue;
        if (zx_debugger_pretranslate(&msg)) continue;
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    zx_display_destroy();
    zxsession_stop(g_session);
    zxsession_free(g_session);
    DeleteObject(g_accent_brush);
    CoUninitialize();
    return (int)msg.wParam;
}
