/*
 * settings_test: every pane of the Settings window is laid out cleanly; what applies
 * at once does; changes that wait for the window restart once when it closes;
 * and the controls still work when it is opened again.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#import "SettingsWindow.h"
#import "settings/SettingsChecks.h"

#include <string.h>

static void test(BOOL window, NSString *config, NSString *data, NSString *folder)
{
    zxsession_paths paths;
    memset(&paths, 0, sizeof paths);
    paths.config_dir = config.fileSystemRepresentation;
    paths.data_dir = data.fileSystemRepresentation;
    paths.fujinet_lib = "";
    zxsession *session = zxsession_new(&paths);
    check(session != NULL, @"a session");
    if (!session) return;

    __block int restarts = 0, displays = 0, opened = 0;
    ZxSettingsWindow *settings = [[ZxSettingsWindow alloc] initWithSession:session];
    settings.onRestart = ^{ restarts++; };
    settings.onDisplay = ^{ displays++; };
    settings.onControls = ^(BOOL open) { opened += open; };

    __block int mode = 0;
    settings.onKeyMode = ^(int picked) { mode = picked; };
    __block int inputs = 0;
    settings.onInput = ^{ inputs++; };
    checkPanes(settings, window, folder, @"spectrum");
    if (window) {
        [settings showPane:@"Display"];
        check(choose(settings.pane, @"Square dots") && displays == 1 &&
              zxsession_get_int(session, "aspect", 0) == 1, @"the aspect ratio applies at once");
        zxsession_set_int(session, "smooth", 1);
        [settings refreshDisplay];
        check(toggle(settings.pane, @"Smooth scaling") && zxsession_get_int(session, "smooth", 1) == 0,
              @"the pane followed the View menu");
        check(choose(settings.pane, @(zx_border_name(ZX_BORDER_COUNT - 1))) && displays == 3 &&
              zxsession_get_int(session, "border", ZX_BORDER_FULL) == ZX_BORDER_COUNT - 1, @"so does the border");
        [settings showPane:@"Input"];
        check(choose(settings.pane, @"Positional") && mode == 1, @"the key mode applies at once");
        check(choose(settings.pane, @(zx_joytype_name(ZX_JOYTYPE_CURSOR))) && inputs == 1 &&
              zxsession_joy_type(session, 0) == ZX_JOYTYPE_CURSOR, @"a joystick's interface applies at once");
        [settings.window close];
        check(restarts == 0, @"what applies at once restarts nothing");

        [settings showPane:@"FujiNet"];
        check(toggle(settings.pane, @"Use external FujiNet") && restarts == 0,
              @"nothing restarts while the window is open");
        [settings.window close];
        check(restarts == 1, @"closing restarts once");
        [settings showPane:@"Input"];
        check(toggle(settings.pane, @"Open Controllers") && opened == 1,
              @"the Input pane works after the window was closed");
        [settings.window close];
        check(restarts == 1, @"closing with nothing to apply restarts nothing");
    }
    zxsession_free(session);
}

int main(int argc, const char *argv[])
{
    return settingsTestMain(argc, argv, test);
}
