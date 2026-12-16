/*
 * ZxSettingsWindow -- see the header.
 *
 * Same keys and defaults as the other frontends' Preferences, so a machine
 * configured in one comes up the same in another. The border, the aspect,
 * smooth scaling, the volume, the key mode, the joystick interfaces and the
 * card's three settings apply live; every other option (the model, the card
 * mode, the tape options, Issue 2, audio on/off, the AY's stereo, gamepads,
 * FujiNet) is applied by ONE zxsession_restart when the window closes, which
 * the app does when told the window closed with changes. The key and gamepad
 * bindings are edited in the Controllers and Keyboard windows (Map).
 *
 * Written to the family's AppKit pattern; built and verified on CI only (no
 * Apple toolchain here).
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#import "SettingsWindow.h"

#import "help/HelpWindow.h"

#include <string.h>

#define WINDOW_W 640.0
#define WINDOW_H 560.0
#define NUM_PAGES 5

/* The Help topic of each page, in tab order. */
static NSString *const kPageContexts[NUM_PAGES] = {
    @"prefs/Machine", @"prefs/Display", @"prefs/Audio", @"prefs/Input", @"prefs/FujiNet"
};

static NSString *ZxNsstr(const char *s)
{
    NSString *r = s ? [NSString stringWithUTF8String:s] : nil;
    return r ? r : @"";
}

@implementation ZxSettingsWindow {
    zxsession *_session;
    __weak id<ZxSettingsDelegate> _delegate;
    NSWindow *_window;
    BOOL _dirty;                 /* an option changed that a power cycle applies */

    NSPopUpButton *_machinePopup, *_cardModePopup;
    NSButton *_boxRst8, *_boxPrinter, *_boxKempston;
    NSPopUpButton *_borderPopup;
    NSPopUpButton *_aspectPopup;
    NSButton *_smoothBox;
    NSPopUpButton *_keyModePopup;
    NSPopUpButton *_joyPopup[ZX_PLAYERS];
    NSPopUpButton *_padList, *_padPort;
    NSTextField *_webUiLabel, *_externalField;
    NSTimer *_padTimer;
    unsigned _padGeneration;
}

- (instancetype)initWithSession:(zxsession *)session delegate:(id<ZxSettingsDelegate>)delegate
{
    self = [super init];
    if (!self) return nil;
    _session = session;
    _delegate = delegate;
    return self;
}

- (void)dealloc
{
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    [_padTimer invalidate];
}

/* ---- small builders ----------------------------------------------------------------- */

- (NSTextField *)label:(NSString *)text
{
    return [NSTextField labelWithString:text];
}

- (NSTextField *)heading:(NSString *)text
{
    NSTextField *l = [NSTextField labelWithString:text];
    l.font = [NSFont boldSystemFontOfSize:NSFont.systemFontSize];
    return l;
}

- (NSTextField *)note:(NSString *)text
{
    NSTextField *n = [NSTextField wrappingLabelWithString:text];
    n.font = [NSFont systemFontOfSize:NSFont.smallSystemFontSize];
    n.textColor = NSColor.secondaryLabelColor;
    n.preferredMaxLayoutWidth = 400;
    return n;
}

- (NSButton *)checkBoxForKey:(const char *)key title:(NSString *)title fallback:(int)def
{
    NSButton *box = [NSButton checkboxWithTitle:title target:self action:@selector(settingChanged:)];
    box.state = zxsession_get_int(_session, key, def) ? NSControlStateValueOn : NSControlStateValueOff;
    box.identifier = ZxNsstr(key);
    return box;
}

/* A popup over the strings, its identifier the key it sets. */
- (NSPopUpButton *)popupForKey:(const char *)key items:(NSArray<NSString *> *)items
{
    NSPopUpButton *p = [[NSPopUpButton alloc] init];
    for (NSString *t in items) [[p menu] addItemWithTitle:t action:nil keyEquivalent:@""];
    p.identifier = ZxNsstr(key);
    p.target = self;
    p.action = @selector(popupChanged:);
    return p;
}

/* A page: a two-column grid (labels trailing, controls leading) at the top
 * left of a plain view, preceded by any extra views stacked above it, and the
 * page's Help button at the bottom left. */
- (NSView *)pageWithRows:(NSArray<NSArray<NSView *> *> *)rows extras:(NSArray<NSView *> *)extras
                    help:(NSString *)context
{
    NSGridView *grid = [NSGridView gridViewWithViews:rows];
    grid.rowSpacing = 8;
    grid.columnSpacing = 12;
    [grid columnAtIndex:0].xPlacement = NSGridCellPlacementTrailing;

    NSMutableArray<NSView *> *views = [NSMutableArray array];
    [views addObject:grid];
    for (NSView *v in extras) [views addObject:v];
    NSStackView *stack = [NSStackView stackViewWithViews:views];
    stack.orientation = NSUserInterfaceLayoutOrientationVertical;
    stack.alignment = NSLayoutAttributeLeading;
    stack.spacing = 12;
    stack.translatesAutoresizingMaskIntoConstraints = NO;

    NSView *holder = [[NSView alloc] init];
    [holder addSubview:stack];
    [stack.leadingAnchor constraintEqualToAnchor:holder.leadingAnchor constant:20].active = YES;
    [stack.topAnchor constraintEqualToAnchor:holder.topAnchor constant:20].active = YES;

    NSButton *help = ZxHelpButton(context);
    help.translatesAutoresizingMaskIntoConstraints = NO;
    [holder addSubview:help];
    [help.leadingAnchor constraintEqualToAnchor:holder.leadingAnchor constant:20].active = YES;
    [help.bottomAnchor constraintEqualToAnchor:holder.bottomAnchor constant:-16].active = YES;
    return holder;
}

/* ---- the machine ---------------------------------------------------------------------- */

- (int)currentMachine
{
    const int m = zxsession_get_int(_session, "machine", ZX_MACHINE_48K);
    return m >= 0 && m < ZX_MACHINE_COUNT ? m : ZX_MACHINE_48K;
}

/* A card setting box: applied at once (zxsession_card_set_settings). */
- (NSButton *)cardBoxMask:(unsigned)mask title:(NSString *)title
{
    NSButton *box = [NSButton checkboxWithTitle:title target:self action:@selector(cardSettingChanged:)];
    box.tag = (NSInteger)mask;
    box.state = (zxsession_card_settings(_session) & mask) ? NSControlStateValueOn : NSControlStateValueOff;
    return box;
}

- (void)cardSettingChanged:(NSButton *)box
{
    const unsigned mask = (unsigned)box.tag;
    if (box.state == NSControlStateValueOn) zxsession_card_set_settings(_session, mask, 0);
    else zxsession_card_set_settings(_session, 0, mask);
}

/* The card's three settings follow the card (CONFIG changes them too). */
- (void)syncCardSettings
{
    const unsigned set = zxsession_card_settings(_session);
    _boxRst8.state = (set & ZX_CARD_SET_RST8) ? NSControlStateValueOn : NSControlStateValueOff;
    _boxPrinter.state = (set & ZX_CARD_SET_ZXPRINTER) ? NSControlStateValueOn : NSControlStateValueOff;
    _boxKempston.state = (set & ZX_CARD_SET_KEMPSTON) ? NSControlStateValueOn : NSControlStateValueOff;
}

- (NSView *)machinePage
{
    NSMutableArray<NSString *> *names = [NSMutableArray array];
    for (int i = 0; i < ZX_MACHINE_COUNT; i++) [names addObject:ZxNsstr(zx_machine_name(i))];
    _machinePopup = [self popupForKey:"machine" items:names];
    [_machinePopup selectItemAtIndex:[self currentMachine]];

    NSMutableArray<NSString *> *modes = [NSMutableArray array];
    for (int i = 0; i < ZX_CARD_MODE_COUNT; i++) [modes addObject:ZxNsstr(zx_card_mode_name(i))];
    _cardModePopup = [self popupForKey:"card_mode" items:modes];
    int mode = zxsession_get_int(_session, "card_mode", ZX_CARD_FUJINET);
    if (mode < 0 || mode >= ZX_CARD_MODE_COUNT) mode = ZX_CARD_FUJINET;
    [_cardModePopup selectItemAtIndex:mode];

    _boxRst8 = [self cardBoxMask:ZX_CARD_SET_RST8 title:@"% statements (RST 8)"];
    _boxPrinter = [self cardBoxMask:ZX_CARD_SET_ZXPRINTER title:@"ZX Printer on port FBh"];
    _boxKempston = [self cardBoxMask:ZX_CARD_SET_KEMPSTON title:@"Kempston joystick on the card's DE9"];

    /* the built-in ROMs, read-only */
    NSMutableString *roms = [NSMutableString string];
    for (int i = 0; i < zxsession_rom_item_count(); i++) {
        const zx_rom_item *item = zxsession_rom_item(i);
        if (!item) continue;
        [roms appendFormat:@"%@\n    %@   %@   %u bytes   CRC %08X\n", ZxNsstr(item->name), ZxNsstr(item->file),
                           ZxNsstr(item->machines), (unsigned)item->size, (unsigned)item->crc];
    }
    NSScrollView *scroll = [[NSScrollView alloc] initWithFrame:NSMakeRect(0, 0, 580, 120)];
    scroll.hasVerticalScroller = YES;
    scroll.borderType = NSBezelBorder;
    NSTextView *tv = [[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, 560, 120)];
    tv.editable = NO;
    tv.richText = NO;
    tv.font = [NSFont monospacedSystemFontOfSize:10.5 weight:NSFontWeightRegular];
    tv.string = roms;
    tv.autoresizingMask = NSViewWidthSizable;
    scroll.documentView = tv;
    scroll.translatesAutoresizingMaskIntoConstraints = NO;
    [scroll.widthAnchor constraintEqualToConstant:580].active = YES;
    [scroll.heightAnchor constraintEqualToConstant:120].active = YES;

    NSArray<NSArray<NSView *> *> *rows = @[
        @[ [self heading:@"Machine"], [self note:@"applied with one power cycle when this window closes"] ],
        @[ [self label:@"Model"], _machinePopup ],
        @[ [self label:@"Card"], _cardModePopup ],
        @[ [self label:@""], [self checkBoxForKey:"tape_traps" title:@"Tape traps (LOAD and SAVE through the ROM)" fallback:1] ],
        @[ [self label:@""], [self checkBoxForKey:"fastload" title:@"Fast loading (run flat out while a tape plays)" fallback:1] ],
        @[ [self label:@""], [self checkBoxForKey:"accelerate_loader" title:@"Accelerate loaders" fallback:1] ],
        @[ [self label:@""], [self checkBoxForKey:"issue2" title:@"Issue 2 keyboard (48K)" fallback:0] ],
        @[ [self heading:@"Card settings"], [self note:@"apply at once; CONFIG changes them too"] ],
        @[ [self label:@""], _boxRst8 ],
        @[ [self label:@""], _boxPrinter ],
        @[ [self label:@""], _boxKempston ],
        @[ [self heading:@"Built-in ROMs"], [self label:@""] ],
    ];
    return [self pageWithRows:rows extras:@[scroll] help:kPageContexts[0]];
}

/* ---- display and audio ---------------------------------------------------------------------- */

- (void)syncDisplay
{
    int border = zxsession_get_int(_session, "border", ZX_BORDER_FULL);
    if (border < 0 || border >= ZX_BORDER_COUNT) border = ZX_BORDER_FULL;
    [_borderPopup selectItemAtIndex:border];
    [_aspectPopup selectItemAtIndex:(zxsession_get_int(_session, "aspect", 0) ? 1 : 0)];
    _smoothBox.state = zxsession_get_int(_session, "smooth", 0) ? NSControlStateValueOn : NSControlStateValueOff;
}

- (void)syncInput
{
    [_keyModePopup selectItemAtIndex:(zxsession_key_mode(_session) == ZX_KEYMODE_POSITIONAL ? 1 : 0)];
    for (int p = 0; p < ZX_PLAYERS; p++) [self selectJoyType:zxsession_joy_type(_session, p) in:_joyPopup[p]];
}

- (void)volumeChanged:(NSSlider *)sender
{
    zxsession_set_volume(_session, (int)sender.integerValue);
}

- (NSView *)displayPage
{
    NSMutableArray<NSString *> *borders = [NSMutableArray array];
    for (int i = 0; i < ZX_BORDER_COUNT; i++) [borders addObject:ZxNsstr(zx_border_name(i))];
    _borderPopup = [self popupForKey:"border" items:borders];

    _aspectPopup = [self popupForKey:"aspect" items:@[@"TV shape (4:3)", @"Square dots"]];
    _smoothBox = [self checkBoxForKey:"smooth" title:@"Smooth scaling" fallback:0];
    [self syncDisplay];

    NSArray<NSArray<NSView *> *> *rows = @[
        @[ [self heading:@"Display"], [self note:@"all of these apply at once"] ],
        @[ [self label:@"Border"], _borderPopup ],
        @[ [self label:@"Shape"], _aspectPopup ],
        @[ [self label:@""], _smoothBox ],
    ];
    return [self pageWithRows:rows extras:@[] help:kPageContexts[1]];
}

- (NSView *)audioPage
{
    NSSlider *volume = [NSSlider sliderWithValue:zxsession_get_int(_session, "volume", 100)
                                        minValue:0 maxValue:100 target:self action:@selector(volumeChanged:)];
    [volume.widthAnchor constraintEqualToConstant:220].active = YES;

    NSPopUpButton *stereo = [self popupForKey:"ay_stereo" items:@[@"Mono", @"ACB", @"ABC"]];
    int st = zxsession_get_int(_session, "ay_stereo", 1);
    if (st < 0 || st > 2) st = 1;
    [stereo selectItemAtIndex:st];

    NSArray<NSArray<NSView *> *> *rows = @[
        @[ [self heading:@"Audio"], [self note:@"the volume applies at once; the rest with the power cycle"] ],
        @[ [self label:@""], [self checkBoxForKey:"enable_audio" title:@"Enable audio" fallback:1] ],
        @[ [self label:@"Volume"], volume ],
        @[ [self label:@"AY stereo"], stereo ],
        @[ [self label:@""], [self note:@"The 128K family's AY-3-8912: Mono, or the left-centre-right order of "
                                         @"its three channels (ACB or ABC)."] ],
    ];
    return [self pageWithRows:rows extras:@[] help:kPageContexts[2]];
}

/* ---- input ------------------------------------------------------------------------------------ */

- (void)refreshPadList
{
    const NSInteger sel = _padList.indexOfSelectedItem;
    [_padList removeAllItems];
    const int n = zxsession_gamepad_count(_session);
    if (n == 0) [[_padList menu] addItemWithTitle:@"(no gamepads connected)" action:nil keyEquivalent:@""];
    for (int i = 0; i < n; i++) {
        char name[128];
        name[0] = '\0';
        const int eff = zxsession_gamepad_effective_port(_session, i);
        zxsession_gamepad_name(_session, i, name, (int)sizeof name);
        /* through the menu: a button's own addItemWithTitle: drops an earlier
         * item of the same title, and two pads can share a name */
        [[_padList menu] addItemWithTitle:(eff >= 0
            ? [NSString stringWithFormat:@"%d: %s  [joystick %d]", i + 1, name, eff + 1]
            : [NSString stringWithFormat:@"%d: %s  [unused]", i + 1, name])
                                   action:nil keyEquivalent:@""];
    }
    if (sel >= 0 && sel < n) [_padList selectItemAtIndex:sel];
    [self padSelected:nil];
}

- (void)padSelected:(id)sender
{
    (void)sender;
    const NSInteger sel = _padList.indexOfSelectedItem;
    const BOOL have = sel >= 0 && sel < zxsession_gamepad_count(_session);
    _padPort.enabled = have;
    if (have) [_padPort selectItemAtIndex:zxsession_gamepad_assignment(_session, (int)sel) + 1];
}

- (void)padPortChanged:(id)sender
{
    (void)sender;
    const NSInteger sel = _padList.indexOfSelectedItem;
    if (sel >= 0 && sel < zxsession_gamepad_count(_session))
        zxsession_gamepad_assign(_session, (int)sel, (int)_padPort.indexOfSelectedItem - 1);
    [self refreshPadList];
}

- (void)resetControls:(id)sender
{
    (void)sender;
    zxsession_bindings_reset(_session);
}

- (void)openControllers:(id)sender
{
    (void)sender;
    [_delegate settingsOpenControllers];
}

- (void)selectJoyType:(int)type in:(NSPopUpButton *)popup
{
    const NSInteger i = [popup indexOfItemWithTag:type];
    if (i >= 0) [popup selectItemAtIndex:i];
}

/* A joystick's interface: live; the Controllers window follows. */
- (void)joyTypeChanged:(NSPopUpButton *)sender
{
    zxsession_set_joy_type(_session, (int)sender.tag, (int)sender.selectedItem.tag);
}

- (NSView *)inputPage
{
    _keyModePopup = [self popupForKey:"key_mode" items:@[@"Natural", @"Positional"]];
    for (int p = 0; p < ZX_PLAYERS; p++) {
        /* tag = the port; the item's tag = the zx_joytype */
        _joyPopup[p] = [[NSPopUpButton alloc] init];
        static const int order[] = { ZX_JOYTYPE_KEMPSTON, ZX_JOYTYPE_SINCLAIR1, ZX_JOYTYPE_SINCLAIR2,
                                     ZX_JOYTYPE_CURSOR, ZX_JOYTYPE_NONE };
        for (size_t i = 0; i < sizeof order / sizeof order[0]; i++) {
            NSMenuItem *mi = [[_joyPopup[p] menu] addItemWithTitle:ZxNsstr(zx_joytype_name(order[i]))
                                                            action:nil keyEquivalent:@""];
            mi.tag = order[i];
        }
        _joyPopup[p].tag = p;
        _joyPopup[p].target = self;
        _joyPopup[p].action = @selector(joyTypeChanged:);
    }
    [self syncInput];

    _padList = [[NSPopUpButton alloc] init];
    _padList.target = self;
    _padList.action = @selector(padSelected:);
    _padPort = [[NSPopUpButton alloc] init];
    [_padPort addItemsWithTitles:@[@"Automatic", @"Joystick 1", @"Joystick 2"]];
    _padPort.target = self;
    _padPort.action = @selector(padPortChanged:);
    NSStackView *padRow = [NSStackView stackViewWithViews:@[_padList, _padPort]];
    padRow.orientation = NSUserInterfaceLayoutOrientationHorizontal;

    NSButton *reset = [NSButton buttonWithTitle:@"Reset Controls" target:self action:@selector(resetControls:)];
    NSButton *openCtl = [NSButton buttonWithTitle:@"Open Controllers" target:self action:@selector(openControllers:)];
    NSStackView *ctlRow = [NSStackView stackViewWithViews:@[reset, openCtl]];
    ctlRow.orientation = NSUserInterfaceLayoutOrientationHorizontal;

    NSArray<NSArray<NSView *> *> *rows = @[
        @[ [self heading:@"Keyboard"], [self note:@"applied immediately"] ],
        @[ [self label:@"Keys"], _keyModePopup ],
        @[ [self label:@""], [self note:@"Natural: what you type is what the Spectrum gets; Shift is CAPS SHIFT, "
                                         @"Control and Option are SYMBOL SHIFT. Positional: keys by their place on "
                                         @"the Spectrum's matrix (the Keyboard window's bindings), for games."] ],
        @[ [self heading:@"Joysticks"], [self note:@"apply at once"] ],
        @[ [self label:@"Joystick 1"], _joyPopup[0] ],
        @[ [self label:@"Joystick 2"], _joyPopup[1] ],
        @[ [self heading:@"Gamepads"], [self note:@"gamepads on/off applies with the power cycle"] ],
        @[ [self label:@""], [self checkBoxForKey:"enable_gamepad" title:@"Enable gamepads" fallback:1] ],
        @[ [self label:@"Gamepads"], padRow ],
        @[ [self label:@"Controls"], ctlRow ],
        @[ [self label:@""], [self note:@"Keys and gamepad buttons are re-mapped in the Controllers (F9) and "
                                         @"Keyboard (F10) windows: click Map, choose a control, then press "
                                         @"the key or the gamepad button. Reset Controls puts the defaults "
                                         @"back."] ],
    ];
    return [self pageWithRows:rows extras:@[] help:kPageContexts[3]];
}

/* ---- FujiNet -------------------------------------------------------------------------------- */

/* The external-FujiNet address field: valid text (or none, meaning
 * 127.0.0.1:11530) is saved; anything else is shown in red and not saved. */
- (void)externalAddrChanged:(id)sender
{
    NSTextField *field = sender;
    NSString *text = [field.stringValue
        stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    char host[64];
    int port;
    if (text.length && zxsession_parse_hostport(text.UTF8String, host, (int)sizeof host, &port) != 0) {
        field.textColor = NSColor.systemRedColor;
        return;
    }
    field.textColor = NSColor.controlTextColor;
    zxsession_set_str(_session, "fujinet_external_addr", text.UTF8String);
    _dirty = YES;
}

- (void)openWebUI:(id)sender
{
    (void)sender;
    [_delegate settingsOpenWebUI];
}

- (void)openSdFolder:(id)sender
{
    (void)sender;
    const char *p = zxsession_sd_path(_session);
    if (!p || !p[0]) return;
    NSString *dir = ZxNsstr(p);
    [[NSFileManager defaultManager] createDirectoryAtPath:dir withIntermediateDirectories:YES
                                               attributes:nil error:nil];
    [[NSWorkspace sharedWorkspace] openURL:[NSURL fileURLWithPath:dir isDirectory:YES]];
}

- (void)refreshWebUi
{
    if (!_webUiLabel) return;
    const char *url = zxsession_fujinet_webui_url(_session);
    _webUiLabel.stringValue = zxsession_fujinet_external(_session)
        ? @"(FujiNet is external)"
        : (zxsession_fujinet_running(_session) && url && url[0])
            ? ZxNsstr(url) : @"(FujiNet is not running)";
}

- (NSView *)fujinetPage
{
    _externalField = [NSTextField textFieldWithString:ZxNsstr(zxsession_get_str(_session, "fujinet_external_addr", ""))];
    _externalField.placeholderString = [NSString stringWithFormat:@"127.0.0.1:%d", ZXSESSION_BOIP_PORT];
    [_externalField.widthAnchor constraintEqualToConstant:240].active = YES;
    _externalField.enabled = zxsession_get_int(_session, "fujinet_external", 0) != 0;
    _externalField.target = self;
    _externalField.action = @selector(externalAddrChanged:);
    [_externalField.cell setSendsActionOnEndEditing:YES];

    _webUiLabel = [self label:@""];
    _webUiLabel.selectable = YES;
    NSButton *open = [NSButton buttonWithTitle:@"Open" target:self action:@selector(openWebUI:)];
    NSStackView *webUiRow = [NSStackView stackViewWithViews:@[_webUiLabel, open]];
    webUiRow.orientation = NSUserInterfaceLayoutOrientationHorizontal;

    NSTextField *sdPath = [self label:ZxNsstr(zxsession_sd_path(_session))];
    sdPath.selectable = YES;
    sdPath.lineBreakMode = NSLineBreakByTruncatingMiddle;
    [sdPath.widthAnchor constraintLessThanOrEqualToConstant:360].active = YES;
    NSButton *openSd = [NSButton buttonWithTitle:@"Open" target:self action:@selector(openSdFolder:)];
    NSStackView *sdRow = [NSStackView stackViewWithViews:@[sdPath, openSd]];
    sdRow.orientation = NSUserInterfaceLayoutOrientationHorizontal;

    NSArray<NSArray<NSView *> *> *rows = @[
        @[ [self heading:@"FujiNet"], [self note:@"applied by power-cycling when this window closes"] ],
        @[ [self label:@""], [self checkBoxForKey:"enable_fujinet" title:@"Enable FujiNet" fallback:1] ],
        @[ [self label:@""], [self checkBoxForKey:"fujinet_external" title:@"Use external FujiNet" fallback:0] ],
        @[ [self label:@"Address"], _externalField ],
        @[ [self label:@"Web UI"], webUiRow ],
        @[ [self label:@"SD folder"], sdRow ],
    ];
    return [self pageWithRows:rows extras:@[] help:kPageContexts[4]];
}

/* ---- the window --------------------------------------------------------------------------------- */

- (void)refresh
{
    if (!_window) return;
    [self refreshWebUi];
    [self syncCardSettings];
    [self syncInput];
}

/* Hot-plugged gamepads, twice a second, while the window can be seen. */
- (void)updatePadTimer
{
    const BOOL want = _window && [_window isVisible] && ![_window isMiniaturized] &&
                      ([_window occlusionState] & NSWindowOcclusionStateVisible);
    if (want && !_padTimer) {
        _padGeneration = zxsession_gamepad_generation(_session);
        [self refreshPadList];
        __weak ZxSettingsWindow *weakSelf = self;
        _padTimer = [NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t) {
            (void)t;
            ZxSettingsWindow *s = weakSelf;
            if (!s) return;
            const unsigned gen = zxsession_gamepad_generation(s->_session);
            if (gen != s->_padGeneration) {
                s->_padGeneration = gen;
                [s refreshPadList];
            }
        }];
        _padTimer.tolerance = 0.25;
    } else if (!want && _padTimer) {
        [_padTimer invalidate];
        _padTimer = nil;
    }
}

- (void)visibilityChanged:(NSNotification *)note
{
    (void)note;
    [self updatePadTimer];
}

/* A popup. The border, the shape and the key mode apply at once; every other
 * option takes a power cycle, when the window closes. */
- (void)popupChanged:(NSPopUpButton *)sender
{
    const char *key = [sender.identifier UTF8String];
    const int sel = (int)sender.indexOfSelectedItem;
    if (sel < 0) return;
    if (!strcmp(key, "aspect")) {
        [_delegate settingsSetAspect:sel];
        return;
    }
    if (!strcmp(key, "key_mode")) {
        [_delegate settingsSetKeyMode:sel];
        return;
    }
    if (!strcmp(key, "border")) {
        [_delegate settingsSetBorder:sel];
        return;
    }
    zxsession_set_int(_session, key, sel);
    _dirty = YES;
}

/* A checkbox. Smooth scaling applies at once; every other option takes a
 * power cycle, when the window closes. */
- (void)settingChanged:(id)sender
{
    NSButton *box = sender;
    const char *key = [box.identifier UTF8String];
    const int value = box.state == NSControlStateValueOn ? 1 : 0;

    if (!strcmp(key, "smooth")) {
        [_delegate settingsSetSmooth:value != 0];
        return;
    }
    zxsession_set_int(_session, key, value);
    _dirty = YES;
    if (!strcmp(key, "fujinet_external")) _externalField.enabled = value != 0;
}

/* The Help button and Command+? open the page being shown. */
- (void)tabView:(NSTabView *)tabView didSelectTabViewItem:(NSTabViewItem *)item
{
    const NSInteger i = [tabView indexOfTabViewItem:item];
    if (i >= 0 && i < NUM_PAGES) ZxSetHelpContext(_window, kPageContexts[i]);
}

- (void)show
{
    if (!_window) {
        NSTabView *tabs = [[NSTabView alloc] initWithFrame:NSMakeRect(0, 0, WINDOW_W, WINDOW_H)];
        NSArray *pages = @[ @[@"Machine", [self machinePage]],
                            @[@"Display", [self displayPage]],
                            @[@"Audio", [self audioPage]],
                            @[@"Input", [self inputPage]], @[@"FujiNet", [self fujinetPage]] ];
        for (NSArray *page in pages) {
            NSTabViewItem *item = [[NSTabViewItem alloc] initWithIdentifier:page[0]];
            item.label = page[0];
            item.view = page[1];
            [tabs addTabViewItem:item];
        }
        tabs.delegate = self;
        _window = [[NSWindow alloc]
            initWithContentRect:NSMakeRect(0, 0, WINDOW_W, WINDOW_H)
                      styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable
                        backing:NSBackingStoreBuffered
                          defer:NO];
        _window.title = @"Preferences";
        _window.releasedWhenClosed = NO;
        _window.delegate = self;
        _window.contentView = tabs;
        ZxSetHelpContext(_window, kPageContexts[0]);
        [_window center];
        for (NSString *name in @[NSWindowDidChangeOcclusionStateNotification,
                                 NSWindowDidMiniaturizeNotification, NSWindowDidDeminiaturizeNotification])
            [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(visibilityChanged:)
                                                         name:name object:_window];
    }
    [self refresh];
    [self refreshPadList];
    [_window makeKeyAndOrderFront:nil];
    [self updatePadTimer];
}

- (void)windowWillClose:(NSNotification *)note
{
    if (note.object != _window) return;
    [_window makeFirstResponder:nil];   /* commit a field edit */
    [_padTimer invalidate];
    _padTimer = nil;
    const BOOL dirty = _dirty;
    _dirty = NO;
    [_delegate settingsClosed:dirty];
}
@end
