/*
 * Win32 key messages to X11/xkb keysyms, by hardware scan code through the
 * session's HID table -- the same physical-key route the other frontends
 * take, so a binding names the key whatever Shift or the layout is doing --
 * and the rule every window of the app shares for handing a key to the
 * console.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <stdint.h>
#include <windows.h>

#include "zxsession.h"

static inline uint32_t zx_keysym_from_msg(WPARAM vk, LPARAM lp)
{
    const unsigned scancode = (unsigned)((lp >> 16) & 0xff);
    const int extended = (lp >> 24) & 1;
    uint32_t ks = zxsession_keysym_from_win_scancode(scancode, extended);
    if (ks) return ks;
    /* Fallbacks for keys the scan-code table has no usage for. */
    switch (vk) {
    case VK_UP: return ZX_KEYSYM_UP;
    case VK_DOWN: return ZX_KEYSYM_DOWN;
    case VK_LEFT: return ZX_KEYSYM_LEFT;
    case VK_RIGHT: return ZX_KEYSYM_RIGHT;
    case VK_ESCAPE: return ZX_KEYSYM_ESCAPE;
    case VK_RETURN: return ZX_KEYSYM_RETURN;
    case VK_SPACE: return ZX_KEYSYM_SPACE;
    case VK_TAB: return ZX_KEYSYM_TAB;
    case VK_BACK: return ZX_KEYSYM_BACKSPACE;
    default: break;
    }
    if (vk >= VK_F1 && vk <= VK_F12) return ZX_KEYSYM_F1 + (uint32_t)(vk - VK_F1);
    if (vk >= '0' && vk <= '9') return (uint32_t)vk;
    if (vk >= 'A' && vk <= 'Z') return (uint32_t)(vk - 'A' + 'a');
    /* The numeric keypad keeps its own keysyms. */
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return ZX_KEYSYM_KP_0 + (uint32_t)(vk - VK_NUMPAD0);
    return 0;
}

/* The app's own keys, never the console's: F1, F9, F11, F12 (the debugger's
 * F5-F8 are its own window's) and Ctrl+Shift+anything. Ctrl is SYMBOL SHIFT
 * in the Natural key mode, so plain Ctrl+letter is never the app's. */
static inline int zx_app_key(WPARAM vk)
{
    const int ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    const int shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    if (vk == VK_F1 || vk == VK_F9 || vk == VK_F11 || vk == VK_F12) return 1;
    if (ctrl && shift && vk != VK_CONTROL && vk != VK_SHIFT && vk != VK_LCONTROL &&
        vk != VK_RCONTROL && vk != VK_LSHIFT && vk != VK_RSHIFT)
        return 1;
    return 0;
}

/* The modifiers as ZX_MOD_*; AltGr (Ctrl+Alt on Windows) is no modifier at
 * all, it makes characters. */
static inline unsigned zx_current_mods(void)
{
    const int ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    const int alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
    unsigned m = 0;
    if (GetKeyState(VK_SHIFT) & 0x8000) m |= ZX_MOD_SHIFT;
    if (ctrl && alt) return m;
    if (ctrl) m |= ZX_MOD_CTRL;
    if (alt) m |= ZX_MOD_ALT;
    if ((GetKeyState(VK_LWIN) | GetKeyState(VK_RWIN)) & 0x8000) m |= ZX_MOD_META;
    return m;
}

/* The character a key press types under the current layout and modifiers
 * (0: none; a control code from Ctrl is none). The keyboard state is not
 * changed (flag 4), so a dead key still works for the window's own WM_CHAR. */
static inline uint32_t zx_key_unicode(WPARAM vk, LPARAM lp)
{
    BYTE state[256];
    WCHAR buf[8];
    const UINT scan = (UINT)((lp >> 16) & 0xff);
    int n;
    if (!GetKeyboardState(state)) return 0;
    if ((state[VK_CONTROL] & 0x80) && (state[VK_MENU] & 0x80) == 0)
        state[VK_CONTROL] = 0, state[VK_LCONTROL] = 0, state[VK_RCONTROL] = 0;
    n = ToUnicode((UINT)vk, scan, state, buf, 8, 0x4);
    if (n == 1 && buf[0] >= 0x20 && buf[0] != 0x7f) return (uint32_t)buf[0];
    if (n >= 2 && buf[0] >= 0xD800 && buf[0] < 0xDC00)
        return 0x10000u + (((uint32_t)buf[0] - 0xD800u) << 10) + ((uint32_t)buf[1] - 0xDC00u);
    return 0;
}

/* A key press or release for the console from any of the app's windows: 1
 * when the console took it. Windows reports Alt, and every key pressed while
 * Alt is down, as a system key; one that drives the console is the console's
 * and the rest (Alt+F4, the menu mnemonics, Alt+Esc) stay Windows'. */
static inline int zx_forward_key(zxsession *s, UINT msg, WPARAM vk, LPARAM lp)
{
    const int down = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN;
    const uint32_t ks = zx_keysym_from_msg(vk, lp);
    if (!ks) return 0;
    if (!down)      /* always: a key let go after a shortcut must not stick */
        return zxsession_key_event(s, ks, 0, 0, zx_current_mods(), 0) != 0;
    if (zx_app_key(vk) || (msg == WM_SYSKEYDOWN && vk == VK_F4)) return 0;
    return zxsession_key_event(s, ks, zx_key_unicode(vk, lp), 1, zx_current_mods(),
                                (lp & (1 << 30)) != 0) != 0;
}
