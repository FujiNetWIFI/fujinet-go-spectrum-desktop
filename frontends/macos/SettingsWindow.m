/*
 * ZxSettingsWindow -- see SettingsWindow.h.
 *
 * Same keys and defaults as the other frontends' Preferences, so a machine
 * configured in one comes up the same in another. The picture, the volume, the
 * card's settings, the key mode, the joysticks' interfaces and the joystick a
 * gamepad drives apply at once; every other option is applied by one power
 * cycle when the window closes.
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#import "SettingsWindow.h"

#import "help/HelpWindow.h"

FUJI_SETTINGS_STORE(store, zxsession);
FUJI_SETTINGS_PADS(pads, zxsession);

/* The joysticks' interfaces, in the order the pop-ups offer them. */
static const int joyTypes[] = { ZX_JOYTYPE_KEMPSTON, ZX_JOYTYPE_SINCLAIR1, ZX_JOYTYPE_SINCLAIR2,
                                ZX_JOYTYPE_CURSOR, ZX_JOYTYPE_NONE };
#define JOY_TYPES ((int)(sizeof joyTypes / sizeof joyTypes[0]))

@implementation ZxSettingsWindow {
    zxsession *_session;
    NSArray<NSButton *> *_cardBoxes;
    NSPopUpButton *_border, *_keyMode, *_joys[ZX_PLAYERS];
}

+ (NSArray<NSString *> *)paneNames
{
    return @[ @"Machine", @"Display", @"Audio", @"Input", @"FujiNet" ];
}

- (instancetype)initWithSession:(zxsession *)session
{
    self = [super initWithSession:session store:&store pads:&pads];
    if (!self) return nil;
    _session = session;
    return self;
}

- (NSButton *)helpButton { return ZxHelpButton(nil); }
- (void)setHelpContext:(NSString *)context { ZxSetHelpContext(self.window, context); }
- (void)resetBindings { zxsession_bindings_reset(_session); }

- (void)set:(NSString *)key value:(int)value
{
    if ([key isEqual:@"volume"]) {
        zxsession_set_volume(_session, value);
    } else if ([key isEqual:@"border"]) {
        zxsession_set_border(_session, value);
        if (self.onDisplay) self.onDisplay();
    } else {
        [super set:key value:value];
    }
}

/* ---- Machine ------------------------------------------------------------- */

/* The card's own settings: CONFIG and the Machine menu change them too. */
- (void)cardChanged:(NSButton *)box
{
    const unsigned mask = (unsigned)box.tag;
    const BOOL on = box.state == NSControlStateValueOn;
    zxsession_card_set_settings(_session, on ? mask : 0, on ? 0 : mask);
}

- (void)refreshCard
{
    const unsigned on = zxsession_card_settings(_session);
    for (NSButton *box in _cardBoxes)
        box.state = on & (unsigned)box.tag ? NSControlStateValueOn : NSControlStateValueOff;
}

/* The ROMs the app has built in, with their checksums. */
- (NSString *)romList
{
    NSMutableArray<NSString *> *lines = [NSMutableArray array];
    for (int i = 0; i < zxsession_rom_item_count(); i++) {
        const zx_rom_item *item = zxsession_rom_item(i);
        if (item) [lines addObject:[NSString stringWithFormat:@"%s: %s, %s, %u bytes, CRC %08X", item->name,
                                    item->file, item->machines, (unsigned)item->size, (unsigned)item->crc]];
    }
    return [lines componentsJoinedByString:@"\n"];
}

- (NSView *)buildMachinePane
{
    FujiSettingsForm *form = [self form];
    [form addLabel:@"Model" control:[self popUp:FujiSettingsCountedNames(zx_machine_name, ZX_MACHINE_COUNT)
                                            key:@"machine" fallback:ZX_MACHINE_48K]];
    [form addLabel:@"Card" control:[self popUp:FujiSettingsCountedNames(zx_card_mode_name, ZX_CARD_MODE_COUNT)
                                           key:@"card_mode" fallback:ZX_CARD_FUJINET]];
    [form addLabel:nil control:[self box:@"Tape traps" key:@"tape_traps" fallback:1]];
    [form addNote:@"LOAD and SAVE through the ROM."];
    [form addLabel:nil control:[self box:@"Fast loading" key:@"fastload" fallback:1]];
    [form addNote:@"Run flat out while a tape plays."];
    [form addLabel:nil control:[self box:@"Accelerate loaders" key:@"accelerate_loader" fallback:1]];
    [form addLabel:nil control:[self box:@"Issue 2 keyboard (48K)" key:@"issue2" fallback:0]];
    [form beginGroup];
    [form addNote:@"These apply with a power cycle when this window closes."];
    [form addHeading:@"Card settings"];
    NSMutableArray<NSButton *> *boxes = [NSMutableArray array];
    NSArray<NSString *> *titles = @[ @"% statements (RST 8)", @"ZX Printer on port FBh",
                                     @"Kempston joystick on the card's DE9" ];
    const unsigned masks[] = { ZX_CARD_SET_RST8, ZX_CARD_SET_ZXPRINTER, ZX_CARD_SET_KEMPSTON };
    for (NSUInteger i = 0; i < titles.count; i++) {
        NSButton *box = FujiSettingsCheckBox(titles[i], NO, self, @selector(cardChanged:));
        box.tag = (NSInteger)masks[i];
        [form addLabel:nil control:box];
        [boxes addObject:box];
    }
    _cardBoxes = boxes;
    [form addNote:@"These apply at once. CONFIG changes them too."];
    [form addHeading:@"Built-in ROMs"];
    [form addNote:[self romList]];
    return form;
}

/* ---- Display and Audio --------------------------------------------------- */

- (void)refreshDisplay
{
    [super refreshDisplay];
    const int border = [self get:@"border" fallback:ZX_BORDER_FULL];
    [_border selectItemAtIndex:border >= 0 && border < ZX_BORDER_COUNT ? border : ZX_BORDER_FULL];
}

- (NSView *)buildDisplayPane
{
    FujiSettingsForm *form = [self form];
    _border = [self popUp:FujiSettingsCountedNames(zx_border_name, ZX_BORDER_COUNT) key:@"border" fallback:ZX_BORDER_FULL];
    [form addLabel:@"Border" control:_border];
    [self addAspects:@[ @"TV shape (4:3)", @"Square dots" ] key:@"aspect" smooth:@"smooth" into:form];
    [form addNote:@"These apply at once."];
    return form;
}

- (NSView *)buildAudioPane
{
    FujiSettingsForm *form = [self form];
    [self addVolumeInto:form];
    [form addNote:@"Applies at once."];
    [form beginGroup];
    [form addLabel:@"AY stereo" control:[self popUp:@[ @"Mono", @"ACB", @"ABC" ] key:@"ay_stereo" fallback:1]];
    [form addNote:@"The 128K family's AY-3-8912: Mono, or the left-centre-right order of its three "
                  @"channels."];
    [form addLabel:nil control:[self box:@"Enable audio" key:@"enable_audio" fallback:1]];
    [form addNote:@"These apply with a power cycle when this window closes."];
    return form;
}

/* ---- Input --------------------------------------------------------------- */

- (void)keyModeChanged:(NSPopUpButton *)sender
{
    if (_onKeyMode) _onKeyMode((int)sender.indexOfSelectedItem);
}

/* A joystick's interface; the Controllers window follows. */
- (void)joyChanged:(NSPopUpButton *)sender
{
    zxsession_set_joy_type(_session, (int)sender.tag, joyTypes[sender.indexOfSelectedItem]);
    if (self.onInput) self.onInput();
}

- (void)refreshInput
{
    [_keyMode selectItemAtIndex:zxsession_key_mode(_session) == ZX_KEYMODE_POSITIONAL ? 1 : 0];
    for (int stick = 0; stick < ZX_PLAYERS; stick++)
        for (int i = 0; i < JOY_TYPES; i++)
            if (joyTypes[i] == zxsession_joy_type(_session, stick)) [_joys[stick] selectItemAtIndex:i];
}

- (NSView *)buildInputPane
{
    FujiSettingsForm *form = [self form];
    _keyMode = FujiSettingsPopUp(@[ @"Natural", @"Positional" ], 0, self, @selector(keyModeChanged:));
    [form addLabel:@"Keys" control:_keyMode];
    [form addNote:@"Natural: what you type is what the Spectrum gets; Shift is CAPS SHIFT, Control and "
                  @"Option are SYMBOL SHIFT. Positional: keys by their place on the Spectrum's matrix "
                  @"(the Keyboard window's bindings), for games."];
    [form beginGroup];
    NSMutableArray<NSString *> *names = [NSMutableArray array];
    for (int i = 0; i < JOY_TYPES; i++) [names addObject:@(zx_joytype_name(joyTypes[i]))];
    for (int stick = 0; stick < ZX_PLAYERS; stick++) {
        _joys[stick] = FujiSettingsPopUp(names, 0, self, @selector(joyChanged:));
        _joys[stick].tag = stick;
        [form addLabel:[NSString stringWithFormat:@"Joystick %d", stick + 1] control:_joys[stick]];
    }
    [form beginGroup];
    [self addPads:@[ @"Automatic", @"Joystick 1", @"Joystick 2" ] label:@"Drives" into:form];
    [form addNote:@"These apply at once."];
    [form beginGroup];
    [form addLabel:nil control:[self box:@"Enable gamepads" key:@"enable_gamepad" fallback:1]];
    [form addNote:@"Applies with a power cycle when this window closes."];
    [form beginGroup];
    [self addControlsInto:form];
    return form;
}

- (NSView *)buildFujiNetPane
{
    FujiSettingsForm *form = [self form];
    [form addLabel:nil control:[self box:@"Enable FujiNet" key:@"enable_fujinet" fallback:1]];
    [form beginGroup];
    [self addExternal:@"127.0.0.1:11530" into:form];
    [form addNote:@"Where the other FujiNet listens: its [BOIP] port."];
    [form beginGroup];
    [form addNote:@"These apply with a power cycle when this window closes."];
    [form beginGroup];
    [self addWebUIInto:form];
    [form beginGroup];
    [self addSdFolder:zxsession_sd_path(_session) into:form];
    return form;
}

- (NSView *)buildPane:(NSString *)name
{
    if ([name isEqual:@"Machine"]) return [self buildMachinePane];
    if ([name isEqual:@"Display"]) return [self buildDisplayPane];
    if ([name isEqual:@"Audio"]) return [self buildAudioPane];
    if ([name isEqual:@"Input"]) return [self buildInputPane];
    return [self buildFujiNetPane];
}

- (void)panesBuilt
{
    [super panesBuilt];
    [self refreshDisplay];
    [self refreshInput];
    [self refreshCard];
}

- (void)tick
{
    [super tick];
    [self refreshCard];
}
@end
