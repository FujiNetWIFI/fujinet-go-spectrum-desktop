/*
 * KeyForward -- see the header.
 *
 * Written to the family's AppKit pattern; built and verified on CI only (no
 * Apple toolchain here).
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#import "KeyForward.h"

#import <Carbon/Carbon.h>   /* kVK_* virtual key codes */

#include "zxsession.h"

uint32_t ZxKeysymFromEvent(NSEvent *event)
{
    const uint32_t ks = zxsession_keysym_from_macos_keycode([event keyCode]);
    if (ks) return ks;

    switch ([event keyCode]) {
    case kVK_UpArrow:    return ZX_KEYSYM_UP;
    case kVK_DownArrow:  return ZX_KEYSYM_DOWN;
    case kVK_LeftArrow:  return ZX_KEYSYM_LEFT;
    case kVK_RightArrow: return ZX_KEYSYM_RIGHT;
    case kVK_Tab:        return ZX_KEYSYM_TAB;
    case kVK_Escape:     return ZX_KEYSYM_ESCAPE;
    case kVK_Return:     return ZX_KEYSYM_RETURN;
    case kVK_Space:      return ZX_KEYSYM_SPACE;
    case kVK_Delete:     return ZX_KEYSYM_BACKSPACE;
    default: break;
    }

    /* Anything the table does not know: the character typed. */
    NSString *chars = [event charactersIgnoringModifiers];
    if ([chars length] == 1) {
        const unichar c = [chars characterAtIndex:0];
        if (c >= 0x20 && c <= 0x7e) {
            if (c >= 'A' && c <= 'Z') return (uint32_t)(c - 'A' + 'a');
            return (uint32_t)c;
        }
        if (c >= NSF1FunctionKey && c <= NSF12FunctionKey)
            return ZX_KEYSYM_F1 + (uint32_t)(c - NSF1FunctionKey);
    }
    return 0;
}

/* The device-dependent bits of an event's modifier flags, one per side (IOKit's
 * NX_DEVICE*KEYMASK): the pair's own flag stays set while either side is held,
 * so a release of one with the other down would read as a press. */
#define ZX_DEV_LCTL   0x00000001UL
#define ZX_DEV_LSHIFT 0x00000002UL
#define ZX_DEV_RSHIFT 0x00000004UL
#define ZX_DEV_LALT   0x00000020UL
#define ZX_DEV_RALT   0x00000040UL
#define ZX_DEV_RCTL   0x00002000UL
#define ZX_DEV_ANY    (ZX_DEV_LCTL | ZX_DEV_LSHIFT | ZX_DEV_RSHIFT | ZX_DEV_LALT | ZX_DEV_RALT | ZX_DEV_RCTL)

/* Whether a modifier key is down: its group flag is set and, when the event
 * carries the per-side bits (a synthetic one may not), its own bit is. */
static int ZxModifierDown(NSUInteger flags, NSUInteger group, NSUInteger side)
{
    if (!(flags & group)) return 0;
    if (!(flags & ZX_DEV_ANY)) return 1;
    return (flags & side) != 0;
}

/* Modifier keys arrive as flagsChanged, not keyDown/keyUp. The key code
 * says which key; its flag says whether it went down. */
uint32_t ZxKeysymFromFlagsChange(NSEvent *event, int *down)
{
    const NSUInteger f = (NSUInteger)[event modifierFlags];
    switch ([event keyCode]) {
    case kVK_Shift:        *down = ZxModifierDown(f, NSEventModifierFlagShift, ZX_DEV_LSHIFT);   return ZX_KEYSYM_LSHIFT;
    case kVK_RightShift:   *down = ZxModifierDown(f, NSEventModifierFlagShift, ZX_DEV_RSHIFT);   return ZX_KEYSYM_RSHIFT;
    case kVK_Control:      *down = ZxModifierDown(f, NSEventModifierFlagControl, ZX_DEV_LCTL);   return ZX_KEYSYM_LCTRL;
    case kVK_RightControl: *down = ZxModifierDown(f, NSEventModifierFlagControl, ZX_DEV_RCTL);   return ZX_KEYSYM_RCTRL;
    /* Option is where a Mac keyboard puts the key a PC calls Alt; a binding
     * can sit on it like on Shift and Control. */
    case kVK_Option:       *down = ZxModifierDown(f, NSEventModifierFlagOption, ZX_DEV_LALT);   return ZX_KEYSYM_LALT;
    case kVK_RightOption:  *down = ZxModifierDown(f, NSEventModifierFlagOption, ZX_DEV_RALT);   return ZX_KEYSYM_RALT;
    default: *down = 0; return 0;
    }
}

unsigned ZxModsFromFlags(NSEventModifierFlags flags)
{
    unsigned m = 0;
    if (flags & NSEventModifierFlagShift)   m |= ZX_MOD_SHIFT;
    if (flags & NSEventModifierFlagControl) m |= ZX_MOD_CTRL;
    if (flags & NSEventModifierFlagOption)  m |= ZX_MOD_ALT;
    if (flags & NSEventModifierFlagCommand) m |= ZX_MOD_META;
    return m;
}

uint32_t ZxUnicodeFromEvent(NSEvent *event)
{
    if ([event type] != NSEventTypeKeyDown && [event type] != NSEventTypeKeyUp) return 0;
    NSString *chars = [event characters];
    if ([event modifierFlags] & NSEventModifierFlagControl) {
        /* Control turns a letter into a control code: ask for the key's own */
        if ([chars length] == 1 && [chars characterAtIndex:0] < 0x20)
            chars = [event charactersIgnoringModifiers];
    }
    if ([chars length] == 0) return 0;
    const unichar c = [chars characterAtIndex:0];
    if (c < 0x20 || c == 0x7f) return 0;                 /* control codes: the keysym says it */
    if (c >= 0xF700 && c <= 0xF8FF) return 0;            /* AppKit's function-key range */
    if (c >= 0xD800 && c <= 0xDFFF) return 0;            /* half a surrogate pair */
    return (uint32_t)c;
}

static NSColor *ZxColorFromRgb(uint32_t rgb)
{
    return [NSColor colorWithSRGBRed:((rgb >> 16) & 0xff) / 255.0
                               green:((rgb >> 8) & 0xff) / 255.0
                                blue:(rgb & 0xff) / 255.0
                               alpha:1.0];
}

NSColor *ZxAccentColor(void)
{
    return ZxColorFromRgb(ZXSESSION_ACCENT_RGB);
}

NSColor *ZxAccentTextColor(void)
{
    static NSColor *color;
    if (!color) {
        /* Resolved per appearance at draw time, so it follows a switch
         * between light and dark while the app runs. */
        color = [NSColor colorWithName:@"ZxAccentText" dynamicProvider:^NSColor *(NSAppearance *a) {
            NSAppearanceName best = [a bestMatchFromAppearancesWithNames:@[NSAppearanceNameAqua,
                                                                           NSAppearanceNameDarkAqua]];
            return ZxColorFromRgb([best isEqualToString:NSAppearanceNameDarkAqua]
                                    ? ZXSESSION_ACCENT_RGB : ZXSESSION_ACCENT_DARK_RGB);
        }];
    }
    return color;
}
