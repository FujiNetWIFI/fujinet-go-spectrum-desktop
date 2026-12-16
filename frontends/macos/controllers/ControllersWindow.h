/*
 * The Controllers (F9 / Cmd+J) and Keyboard (F10 / Cmd+K) panels: the
 * model's case strip with the two Competition Pro joysticks and the card's
 * switch and button (zxsession_controls_*), or the model's keyboard with its
 * own legends (zxsession_keyboard_*), drawn from the session's layouts; the
 * gamepads with their assignments (Controllers); and Map mode for rebinding.
 * Hidden at start; fixed-size floating NSPanels.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#import <Cocoa/Cocoa.h>

#include "zxsession.h"

/* The keys the app itself owns (F1, F9, F10, F11, F12): called with the
 * keysym of one typed with the panel key; returns YES when it took it. */
typedef BOOL (^ZxAppKeyHandler)(uint32_t keysym);

/* A system-action control clicked in the Controllers panel (RESET, POWER,
 * the FujiNet | SpectraNet switch, the card's NMI button): the action
 * (zx_sysaction) and whether the mouse went down or up. The app does it. */
typedef void (^ZxSysactionHandler)(int sysact, BOOL down);

@interface ZxControllersWindow : NSObject
/* keyboard NO: the Controllers panel; YES: the Keyboard panel. */
- (instancetype)initWithSession:(zxsession *)session appKeys:(ZxAppKeyHandler)appKeys
                     sysactions:(ZxSysactionHandler)sysactions keyboard:(BOOL)keyboard;
/* Show, or hide when showing. */
- (void)toggle;
- (void)hide;
- (BOOL)isVisible;
/* The machine changed (Settings, a restart): the panel is rebuilt for it. */
- (void)refresh;
@end
