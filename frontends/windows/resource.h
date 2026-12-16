/* Menu command, control and timer IDs, and the icon.
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#define IDI_APPICON        101

/* File menu */
#define IDM_OPEN           1001
#define IDM_SAVE_SNAPSHOT  1002
#define IDM_IMPORT_SD      1003
#define IDM_OPEN_SD        1004
#define IDM_EXIT           1007
/* Edit menu */
#define IDM_COPY_TEXT      1010
#define IDM_PASTE          1011
#define IDM_PASTE_CANCEL   1012
#define IDM_SETTINGS       1013
/* Machine menu */
#define IDM_RESET          1020
#define IDM_POWER_CYCLE    1021
#define IDM_PAUSE          1022
#define IDM_CARD_BUTTON    1023
#define IDM_CARD_RST8      1024
#define IDM_CARD_PRINTER   1025
#define IDM_CARD_KEMPSTON  1026
#define IDM_MODEL_FIRST    1100         /* + zx_machine */
#define IDM_CARD_FIRST     1120         /* + zx_card_mode */
/* Tape and Disk menus */
#define IDM_TAPE_INSERT    1030
#define IDM_TAPE_PLAY      1031
#define IDM_TAPE_REWIND    1032
#define IDM_TAPE_EJECT     1033
#define IDM_DISK_INSERT    1034
#define IDM_DISK_EJECT     1035
/* View menu */
#define IDM_CONTROLLERS    1040
#define IDM_KEYBOARD       1041
#define IDM_DEBUGGER       1042
#define IDM_FULLSCREEN     1043
#define IDM_BORDER_FIRST   1130         /* + zx_border */
#define IDM_KEYS_NATURAL   1044
#define IDM_KEYS_POSITION  1045
/* FujiNet and Help menus */
#define IDM_FUJINET_CONFIG 1050
#define IDM_FUJINET_LOG    1051
#define IDM_FUJINET_RESTART 1052
#define IDM_HELP           1059
#define IDM_ABOUT          1060

/* The main window's status bar */
#define IDC_STATUSBAR      2003
#define IDC_LOG_EDIT       2004
#define IDC_LOG_HELP       2005

/* Timers */
#define IDT_LOG_REFRESH    1
#define IDT_STATUS         2
#define IDT_SYSACT         3
