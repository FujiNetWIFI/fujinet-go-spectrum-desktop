/*
 * help_test -- the Help covers what the app has: every context a Help button
 * opens, every setting the app writes, the seven models and their ROMs, the
 * card's modes, the joystick interfaces, the borders, the ports, the
 * debugger's tabs and every command of its prompt (read from
 * core/debugger/prompt.c, so a new command fails here until it is
 * documented), and the app's shortcuts as a PC and a Mac show them. Every
 * miss is listed before it fails.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "zxhelp.h"
#include "zxsession.h"

static const unsigned platforms[] = {ZXHELP_GNOME, ZXHELP_KDE, ZXHELP_WINDOWS, ZXHELP_MACOS};
static const char *const platform_names[] = {"GNOME", "KDE", "Windows", "macOS"};

/* What the frontends' Help buttons and menus open (UI-SPEC). */
static const char *const contexts[] = {
    "main", "media", "card", "controllers", "keyboard", "fujilog",
    "prefs/Machine", "prefs/Display", "prefs/Audio", "prefs/Input", "prefs/FujiNet",
    "debugger/console", "debugger/disassembly", "debugger/memory", "debugger/breakpoints",
    "debugger/watches", "debugger/card", "debugger/trace", "debugger/history",
    "debugger/video", "debugger/sound", "debugger/symbols", "debugger/basic",
    "debugger/fujinet",
};

/* Every key the settings file can hold. */
static const char *const settings_keys[] = {
    "machine", "card_mode", "card_settings", "tape_traps", "fastload", "accelerate_loader",
    "issue2", "tape_name", "border", "aspect", "smooth", "volume", "enable_audio", "ay_stereo",
    "key_mode", "joy1_type", "joy2_type", "enable_gamepad", "pad_assign", "bindings",
    "enable_fujinet", "fujinet_external", "fujinet_external_addr",
};

/* The app's shortcuts: a PC's, and a Mac's. */
static const struct {
    const char *pc, *mac;
} shortcuts[] = {
    {"Ctrl+Shift+I", "⌘⇧I"}, {"Ctrl+Shift+C", "⌘C"}, {"Ctrl+Shift+V", "⌘V"},
    {"Ctrl+Shift+R", "⌘⇧R"}, {"Ctrl+Shift+P", "⌘⇧P"}, {"Ctrl+Shift+H", "⌘?"},
    {"F9", "F9"},            {"F10", "F10"},           {"F11", "F11"},
    {"F12", "F12"},
};

/* The tabs, as the Debugger titles them. */
static const char *const tabs[] = {
    "Console", "Disassembly", "Memory", "Breakpoints", "Watches", "Card and I/O", "Trace",
    "History", "Video", "Sound", "Symbols", "BASIC", "FujiNet",
};

static int misses;
static char all[1 << 20];

static void gather(unsigned platform)
{
    size_t n = 0;
    all[0] = 0;
    for (int t = 0; t < zxhelp_topic_count(); t++)
    {
        static char part[1 << 17];
        int len = zxhelp_plain_text(platform, t, -1, part, sizeof part);
        if (n + (size_t)len + 2 >= sizeof all)
            break;
        memcpy(all + n, part, (size_t)len);
        n += (size_t)len;
        all[n++] = '\n';
        all[n] = 0;
    }
}

static void require(int p, const char *what, const char *text)
{
    if (!text || !*text)
        return;
    if (!strstr(all, text))
    {
        fprintf(stderr, "MISSING (%s) %s: \"%s\"\n", platform_names[p], what, text);
        misses++;
    }
}

/* The prompt's command names: the quoted strings of commands[] in prompt.c. */
static int read_commands(char names[][24], int max)
{
    char path[1024], line[512];
    int n = 0, in = 0;
    FILE *f;
    snprintf(path, sizeof path, "%s/core/debugger/prompt.c", ZX_SOURCE_DIR);
    f = fopen(path, "r");
    if (!f)
        return -1;
    while (fgets(line, sizeof line, f))
    {
        const char *s = line;
        if (!in)
        {
            if (strstr(line, "commands[] = {"))
                in = 1;
            continue;
        }
        while ((s = strchr(s, '"')) != NULL)
        {
            const char *e = strchr(s + 1, '"');
            size_t len;
            if (!e)
                break;
            len = (size_t)(e - s - 1);
            if (len > 0 && len < 24 && n < max)
            {
                memcpy(names[n], s + 1, len);
                names[n][len] = 0;
                n++;
            }
            s = e + 1;
        }
        if (strstr(line, "NULL"))
            break;
    }
    fclose(f);
    return n;
}

int main(void)
{
    static char names[96][24];
    int ncmd = read_commands(names, 96);

    if (ncmd < 30)
    {
        fprintf(stderr, "help_test: read %d prompt commands from prompt.c\n", ncmd);
        return 1;
    }
    for (size_t i = 0; i < sizeof contexts / sizeof contexts[0]; i++)
    {
        int t, b;
        static char text[1 << 16];
        if (zxhelp_find(contexts[i], &t, &b) != 0)
        {
            fprintf(stderr, "MISSING context %s\n", contexts[i]);
            misses++;
        }
        else if (zxhelp_plain_text(ZXHELP_GNOME, t, b, text, sizeof text) < 40)
        {
            fprintf(stderr, "EMPTY context %s\n", contexts[i]);
            misses++;
        }
    }
    for (int p = 0; p < 4; p++)
    {
        char buf[64];
        gather(platforms[p]);
        for (size_t i = 0; i < sizeof settings_keys / sizeof settings_keys[0]; i++)
            require(p, "setting", settings_keys[i]);
        for (int i = 0; i < ncmd; i++)
            require(p, "prompt command", names[i]);
        for (int m = 0; m < ZX_MACHINE_COUNT; m++)
            require(p, "model", zx_machine_name(m));
        for (int i = 0; i < zxsession_rom_item_count(); i++)
            require(p, "ROM", zxsession_rom_item(i)->name);
        for (int m = 0; m < ZX_CARD_MODE_COUNT; m++)
            require(p, "card mode", zx_card_mode_name(m));
        for (int j = 1; j < ZX_JOYTYPE_COUNT; j++)
            require(p, "joystick interface", zx_joytype_name(j));
        for (int b = 0; b < ZX_BORDER_COUNT; b++)
        {
            /* the table names the border, the setting adds its size */
            static const char *const border[] = {"Full", "Small", "None"};
            require(p, "border", border[b]);
            {
                char size[32];
                snprintf(size, sizeof size, "%s", strchr(zx_border_name(b), '(') + 1);
                *strchr(size, ')') = 0;
                require(p, "border size", size);
            }
        }
        static const char *const keys[] = {"CAPS SHIFT", "SYMBOL SHIFT", "BREAK", "ENTER", "SPACE",
                                           "DELETE", "NATURAL", "Natural", "Positional"};
        for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++)
            if (strcmp(keys[i], "NATURAL"))
                require(p, "key", keys[i]);
        static const char *const card[] = {"% Statements", "ZX Printer", "Kempston Port", "NMI",
                                           "CONFIG", "SpectraNet", "%info", "%mount", "%boot",
                                           "RST 8", "DE9", "Import to SD", "Save Snapshot",
                                           "Tape traps", "Controllers", "Keyboard"};
        for (size_t i = 0; i < sizeof card / sizeof card[0]; i++)
            require(p, "card and media", card[i]);
        snprintf(buf, sizeof buf, "%d", ZXSESSION_BOIP_PORT);
        require(p, "BoIP port", buf);
        snprintf(buf, sizeof buf, "%d", ZXSESSION_WEBUI_PORT);
        require(p, "web UI port", buf);
        for (size_t i = 0; i < sizeof shortcuts / sizeof shortcuts[0]; i++)
            require(p, "shortcut", platforms[p] == ZXHELP_MACOS ? shortcuts[i].mac : shortcuts[i].pc);
        for (size_t i = 0; i < sizeof tabs / sizeof tabs[0]; i++)
            require(p, "debugger tab", tabs[i]);
    }
    if (misses)
    {
        fprintf(stderr, "help_test: %d miss(es)\n", misses);
        return 1;
    }
    printf("help_test: OK (%d prompt commands)\n", ncmd);
    return 0;
}
