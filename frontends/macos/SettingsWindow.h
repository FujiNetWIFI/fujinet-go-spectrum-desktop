/*
 * ZxSettingsWindow -- the Settings window: Machine, Display, Audio, Input and
 * FujiNet. See SettingsWindow.m, and settings/ for what every machine shares.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#import "settings/SettingsPanes.h"

#include "zxsession.h"

@interface ZxSettingsWindow : FujiSettingsPanes
- (instancetype)initWithSession:(zxsession *)session;

/* The key mode was picked: it applies at once, and the menu follows. */
@property (nonatomic, copy) void (^onKeyMode)(int mode);
/* The Machine menu changed the key mode or a joystick: the pop-ups follow. */
- (void)refreshInput;
@end
