/*
 * The application delegate: the window, the menu bar, and the session.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#import <Cocoa/Cocoa.h>

#include "zxsession.h"

@interface ZxAppDelegate : NSObject <NSApplicationDelegate, NSWindowDelegate>
/* mediaPath: a file named on the command line (a tape, a snapshot or a +3
 * disk, opened as File > Open does), or NULL. */
- (instancetype)initWithSession:(zxsession *)session mediaPath:(const char *)mediaPath;
@end
