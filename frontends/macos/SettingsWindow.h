/*
 * The Preferences window: Machine, Display, Audio, Input and FujiNet pages,
 * the same settings (keys and defaults) as the other frontends' Preferences.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#import <Cocoa/Cocoa.h>

#include "zxsession.h"

/* What the window needs the app to do for it. */
@protocol ZxSettingsDelegate <NSObject>
/* Live display changes (the app's menu and view follow). */
- (void)settingsSetBorder:(int)border;
- (void)settingsSetAspect:(int)aspect;
- (void)settingsSetSmooth:(BOOL)smooth;
/* Natural or Positional (zx_keymode): live; the menu follows. */
- (void)settingsSetKeyMode:(int)mode;
- (void)settingsOpenWebUI;
- (void)settingsOpenControllers;
/* The window closed. needsRestart: a machine or host option changed, so the
 * Spectrum is power-cycled (zxsession_restart), once, and a toast says so. */
- (void)settingsClosed:(BOOL)needsRestart;
@end

@interface ZxSettingsWindow : NSObject <NSWindowDelegate, NSTabViewDelegate>
- (instancetype)initWithSession:(zxsession *)session delegate:(id<ZxSettingsDelegate>)delegate;
- (void)show;
/* The Web UI line, after a restart. */
- (void)refresh;
/* The View menu changed the picture: the popups and the box follow. */
- (void)syncDisplay;
/* The Machine menu changed the key mode: the popup follows. */
- (void)syncInput;
@end
