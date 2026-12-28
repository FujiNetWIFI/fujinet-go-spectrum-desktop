/*
 * ZxAppDelegate -- the window, the toolbar, the menu bar and the session's
 * lifetime.
 *
 * Keys: every key goes to zxsession_key_event with the unshifted keysym of
 * its position, the character it typed and the modifiers; Control is the
 * Spectrum's SYMBOL SHIFT in natural key mode (ZX_MOD_CTRL) and is never part
 * of an app shortcut. The app's own shortcuts are Command ones, which the
 * menus take before a key reaches the view, plus F1, F9, F10, F11 and F12
 * (handleAppKey:).
 *
 * The toolbar carries the FujiNet | SpectraNet switch (zxsession_set_card_mode:
 * it power-cycles), the card's NMI button (held while the mouse is), Reset and
 * Power Cycle. The status bar: the model, the card's state and link, the tape.
 *
 * Written to the family's AppKit pattern; built and verified on CI only (no
 * Apple toolchain here).
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#import "AppDelegate.h"

#import <QuartzCore/QuartzCore.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import "DisplayView.h"
#import "KeyForward.h"
#import "SettingsWindow.h"
#import "controllers/ControllersWindow.h"
#import "debugger/DebuggerWindow.h"
#import "help/HelpWindow.h"

#include <stdlib.h>
#include <string.h>

#ifndef ZX_VERSION_STRING
#define ZX_VERSION_STRING "unknown"
#endif

#define APP_TITLE @"FujiNet Go ZX Spectrum"


#define WEBSITE_URL "https://fujinet.online/"
#define ISSUES_URL  "https://github.com/FujiNetWIFI/fujinet-go-spectrum-desktop/issues"

/* How long a gamepad connect/disconnect or file message stays over the
 * picture. */
#define TOAST_SECONDS 3.0

#define STATUS_H 22.0           /* the status bar under the picture */
#define STATUS_RIGHT_W 380.0    /* its right-hand part */

/* The card's NMI press from a menu or a gamepad: how long it is held. */
#define CARD_TAP_SECONDS 0.15

static NSString *ZxNsstr(const char *s)
{
    NSString *r = s ? [NSString stringWithUTF8String:s] : nil;
    return r ? r : @"";
}

/* The open panels' filters: a type per extension (a dynamic one for an
 * extension nothing has registered, which still matches by extension). */
static NSArray<UTType *> *ZxTypesForExtensions(NSArray<NSString *> *exts)
{
    NSMutableArray<UTType *> *types = [NSMutableArray array];
    for (NSString *ext in exts) {
        UTType *t = [UTType typeWithFilenameExtension:ext];
        if (t) [types addObject:t];
    }
    return types;
}

/* The kinds File > Open takes, by extension (zxsession_media_kind agrees). */
#define EXTS_TAPE      @[@"tap", @"tzx", @"pzx", @"csw", @"wav"]
#define EXTS_SNAPSHOT  @[@"sna", @"z80", @"szx", @"sp", @"snp", @"zxs"]
#define EXTS_DISK      @[@"dsk"]

static NSArray<NSString *> *ZxConcat(NSArray<NSString *> *a, NSArray<NSString *> *b)
{
    return [a arrayByAddingObjectsFromArray:b];
}

@class ZxAppDelegate;

/* The content view sits between AppKit and the session: it forwards keys
 * and the drop, and leaves the display purely about pixels. */
@interface ZxContentView : NSView
@property (nonatomic) zxsession *session;
@property (nonatomic, weak) ZxAppDelegate *owner;
@end

/* The strip under the picture: the window's own colour and a hairline. */
@interface ZxStatusBarView : NSView
@end

@implementation ZxStatusBarView
- (void)drawRect:(NSRect)dirty
{
    (void)dirty;
    [[NSColor windowBackgroundColor] setFill];
    NSRectFill([self bounds]);
    [[NSColor separatorColor] setFill];
    NSRectFill(NSMakeRect(0, NSMaxY([self bounds]) - 1.0, [self bounds].size.width, 1.0));
}
@end

/* The toolbar's NMI button: the card's button is down while the mouse is, so
 * a press opens the menu and a 2 second hold takes SpectraNet back to
 * FujiNet, as on the card. */
@interface ZxCardButton : NSButton
@property (nonatomic) zxsession *session;
@end

@implementation ZxCardButton
- (void)mouseDown:(NSEvent *)event
{
    (void)event;
    if (!self.enabled || !self.session) return;
    zxsession_card_button(self.session, 1);
    self.highlighted = YES;
    /* track to the release */
    for (;;) {
        NSEvent *e = [self.window nextEventMatchingMask:(NSEventMaskLeftMouseUp | NSEventMaskLeftMouseDragged)
                                              untilDate:[NSDate distantFuture]
                                                 inMode:NSEventTrackingRunLoopMode
                                                dequeue:YES];
        if (!e || [e type] == NSEventTypeLeftMouseUp) break;
    }
    self.highlighted = NO;
    zxsession_card_button(self.session, 0);
}
@end

@interface ZxAppDelegate () <NSMenuItemValidation, NSToolbarDelegate>
- (void)runSysaction:(int)sa autoRelease:(BOOL)autoRelease;
- (void)loadMediaPaths:(NSArray<NSString *> *)paths;
- (BOOL)handleAppKey:(uint32_t)keysym repeat:(BOOL)repeat;
@end

static NSString *const kToolbarMode = @"zx.mode";
static NSString *const kToolbarNmi = @"zx.nmi";
static NSString *const kToolbarReset = @"zx.reset";
static NSString *const kToolbarPower = @"zx.power";

@implementation ZxContentView

- (BOOL)acceptsFirstResponder { return YES; }

- (void)keyDown:(NSEvent *)e
{
    const NSEventModifierFlags flags = [e modifierFlags];
    /* Cmd shortcuts are the menus'. One no menu claims still arrives here,
     * but AppKit sends no keyUp while Command is down, so forwarding it
     * would leave the machine holding the key. */
    if (flags & NSEventModifierFlagCommand) return;
    const uint32_t ks = ZxKeysymFromEvent(e);
    if (!ks) return;
    const BOOL repeat = [e isARepeat];
    if ([self.owner handleAppKey:ks repeat:repeat]) return;
    zxsession_key_event(self.session, ks, ZxUnicodeFromEvent(e), 1, ZxModsFromFlags(flags), repeat ? 1 : 0);
}

- (void)keyUp:(NSEvent *)e
{
    const uint32_t ks = ZxKeysymFromEvent(e);
    if (!ks) return;
    /* the card's button is a held action: a key bound to it lets go here */
    if (zxsession_key_sysaction(self.session, ks) == ZX_SYSACT_CARD_BUTTON)
        zxsession_sysaction_release(self.session, ZX_SYSACT_CARD_BUTTON);
    zxsession_key_event(self.session, ks, ZxUnicodeFromEvent(e), 0, ZxModsFromFlags([e modifierFlags]), 0);
}

/* Modifier keys arrive as flagsChanged, not keyDown/keyUp; a binding moved
 * onto Shift, Control or Option would otherwise never press. */
- (void)flagsChanged:(NSEvent *)e
{
    int down = 0;
    const uint32_t ks = ZxKeysymFromFlagsChange(e, &down);
    if (ks)
        zxsession_key_event(self.session, ks, 0, down, ZxModsFromFlags([e modifierFlags]), 0);
}

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)sender
{
    (void)sender;
    return NSDragOperationCopy;
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender
{
    NSArray *urls = [[sender draggingPasteboard] readObjectsForClasses:@[[NSURL class]]
        options:@{ NSPasteboardURLReadingFileURLsOnlyKey: @YES }];
    if ([urls count] == 0) return NO;
    NSMutableArray<NSString *> *paths = [NSMutableArray array];
    for (NSURL *u in urls) [paths addObject:[u path]];
    /* after the drag session: what the drop does can be an alert */
    dispatch_async(dispatch_get_main_queue(), ^{ [self.owner loadMediaPaths:paths]; });
    return YES;
}
@end

@implementation ZxAppDelegate {
    zxsession *_session;
    const char *_mediaPath;
    NSString *_pendingMedia;     /* a file Finder handed over before launch finished */
    BOOL _launched;
    NSWindow *_window;
    ZxDisplayView *_display;
    id<NSObject> _activity;          /* no App Nap, no timer coalescing while we run */
    ZxContentView *_content;
    NSTimer *_statusTimer;
    NSTimer *_sysactTimer;

    /* the toolbar */
    NSToolbar *_toolbar;
    NSSegmentedControl *_modeSeg;
    ZxCardButton *_nmiButton;
    NSButton *_resetButton;
    NSButton *_powerButton;

    /* the status bar */
    ZxStatusBarView *_statusBar;
    NSTextField *_statusLeft;
    NSTextField *_statusRight;
    NSString *_statusLeftShown;
    NSString *_statusRightShown;

    /* the transient message over the picture */
    NSTextField *_toast;
    unsigned _toastGeneration;
    NSUInteger _toastSerial;

    NSMenuItem *_aspectItem;
    NSMenuItem *_smoothItem;

    /* an open panel with an "All files" choice, while it runs */
    NSOpenPanel *_panel;
    NSArray<UTType *> *_panelTypes;
    NSArray<NSDictionary *> *_panelGroups;   /* the filter choices: title + extensions */

    ZxSettingsWindow *_settings;
    BOOL _terminating;
    ZxControllersWindow *_controllers;
    ZxControllersWindow *_keyboard;

    NSWindow *_logWindow;
    NSTextView *_logView;
    NSTimer *_logTimer;
}

- (instancetype)initWithSession:(zxsession *)session mediaPath:(const char *)mediaPath
{
    self = [super init];
    if (!self) return nil;
    _session = session;
    _mediaPath = mediaPath;
    return self;
}

- (NSString *)lastError
{
    const char *e = zxsession_last_error(_session);
    return (e && e[0]) ? ZxNsstr(e) : @"The machine is not running.";
}

/* The model running now (a snapshot may switch it). */
- (int)currentMachine
{
    const int m = zxsession_machine(_session);
    return m >= 0 && m < ZX_MACHINE_COUNT ? m : ZX_MACHINE_48K;
}

- (void)applicationDidFinishLaunching:(NSNotification *)note
{
    (void)note;

    /* An emulator is latency-critical work: App Nap must not throttle the
     * machine thread or coalesce its timers when the window is behind
     * another, and Game Mode (Info.plist) asks the system to favour it. */
    _activity = [[NSProcessInfo processInfo]
        beginActivityWithOptions:(NSActivityUserInitiated | NSActivityLatencyCritical)
                          reason:@"Emulating a ZX Spectrum"];

    /* 640x480 for the picture (a 4:3 TV shows the border at this shape), and
     * a status bar under it. */
    _window = [[NSWindow alloc]
        initWithContentRect:NSMakeRect(0, 0, 640, 480 + STATUS_H)
                  styleMask:(NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                             NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable)
                    backing:NSBackingStoreBuffered
                      defer:NO];
    [_window setTitle:APP_TITLE];
    /* NSWindow's default is to release itself on close, which ARC then does
     * a second time: the window is kept, and closing it quits (below) */
    [_window setReleasedWhenClosed:NO];
    [_window setCollectionBehavior:NSWindowCollectionBehaviorFullScreenPrimary];
    [_window setContentMinSize:NSMakeSize(320, 240 + STATUS_H)];
    [_window center];

    _content = [[ZxContentView alloc] initWithFrame:[[_window contentView] bounds]];
    _content.session = _session;
    _content.owner = self;
    [_content setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
    [_content registerForDraggedTypes:@[NSPasteboardTypeFileURL]];
    /* layer-backed, so the display's layer and the labels over it composite
     * in the order they were added */
    [_content setWantsLayer:YES];

    const NSRect cb = [_content bounds];
    _display = [[ZxDisplayView alloc] initWithSession:_session];
    [_display setFrame:NSMakeRect(0, STATUS_H, cb.size.width, cb.size.height - STATUS_H)];
    [_display setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
    [self applyDisplayShape];
    [_display setSmooth:zxsession_get_int(_session, "smooth", 0) != 0];
    [_content addSubview:_display];

    /* The status bar: the model, the card's link and status on the left; the
     * key mode, the tape and paste on the right. */
    _statusBar = [[ZxStatusBarView alloc] initWithFrame:NSMakeRect(0, 0, cb.size.width, STATUS_H)];
    [_statusBar setAutoresizingMask:NSViewWidthSizable | NSViewMaxYMargin];
    const CGFloat leftW = cb.size.width - STATUS_RIGHT_W - 12;
    _statusLeft = [NSTextField labelWithString:@""];
    _statusLeft.font = [NSFont systemFontOfSize:NSFont.smallSystemFontSize];
    _statusLeft.lineBreakMode = NSLineBreakByTruncatingTail;
    [_statusLeft setFrame:NSMakeRect(8, 2, leftW > 40 ? leftW : 40, 16)];
    [_statusLeft setAutoresizingMask:NSViewWidthSizable];
    [_statusBar addSubview:_statusLeft];
    _statusRight = [NSTextField labelWithString:@""];
    _statusRight.font = [NSFont systemFontOfSize:NSFont.smallSystemFontSize];
    _statusRight.alignment = NSTextAlignmentRight;
    _statusRight.textColor = NSColor.secondaryLabelColor;
    _statusRight.lineBreakMode = NSLineBreakByTruncatingHead;
    [_statusRight setFrame:NSMakeRect(cb.size.width - STATUS_RIGHT_W - 8, 2, STATUS_RIGHT_W, 16)];
    [_statusRight setAutoresizingMask:NSViewMinXMargin];
    [_statusBar addSubview:_statusRight];
    [_content addSubview:_statusBar];

    /* The toast: a label over the top of the picture that fades. */
    _toast = [NSTextField labelWithString:@""];
    _toast.font = [NSFont boldSystemFontOfSize:13];
    _toast.textColor = NSColor.whiteColor;
    _toast.drawsBackground = YES;
    _toast.backgroundColor = [NSColor colorWithWhite:0.0 alpha:0.7];
    _toast.alignment = NSTextAlignmentCenter;
    _toast.alphaValue = 0.0;
    [_toast setFrame:NSMakeRect(0, cb.size.height - 34, cb.size.width, 26)];
    [_toast setAutoresizingMask:NSViewWidthSizable | NSViewMinYMargin];
    [_content addSubview:_toast];

    [_window setContentView:_content];
    ZxSetHelpContext(_window, @"main");
    [self buildToolbar];
    [self buildMenu];
    [_window makeKeyAndOrderFront:nil];
    [_window makeFirstResponder:_content];
    [_window setDelegate:self];
    [_display updateVisibility];

    __weak ZxAppDelegate *weakSelf = self;
    ZxAppKeyHandler appKeys = ^BOOL(uint32_t ks) {
        return [weakSelf handleAppKey:ks repeat:NO];
    };
    ZxSysactionHandler sysacts = ^(int sa, BOOL down) {
        [weakSelf panelSysaction:sa down:down];
    };
    _controllers = [[ZxControllersWindow alloc] initWithSession:_session appKeys:appKeys
                                                     sysactions:sysacts keyboard:NO];
    _keyboard = [[ZxControllersWindow alloc] initWithSession:_session appKeys:appKeys
                                                  sysactions:sysacts keyboard:YES];

    /* A file from the command line or from Finder is opened as File > Open
     * would: it waits for the machine to be up. */
    NSString *media = _pendingMedia;
    if (!media && _mediaPath)
        media = [[NSFileManager defaultManager] stringWithFileSystemRepresentation:_mediaPath
                                                                            length:strlen(_mediaPath)];
    _pendingMedia = nil;

    zxsession_start_opts opts;
    zxsession_default_opts(_session, &opts);
    const BOOL started = zxsession_start(_session, &opts) == 0;
    [self applyDisplayShape];
    _launched = YES;
    _toastGeneration = zxsession_gamepad_generation(_session);
    if (!started) [self alert:@"Could not start" text:[self lastError]];
    if (media) [self loadMediaPaths:@[media]];

    /* The family's launch hooks, for when the app misbehaves before a menu
     * is reachable. */
    if (getenv("ZXS_OPEN_CONTROLLERS")) [_controllers toggle];
    if (getenv("ZXS_OPEN_KEYBOARD")) [_keyboard toggle];
    if (getenv("ZXS_OPEN_DEBUGGER")) [ZxDebuggerWindow showForSession:_session];
    if (getenv("ZXS_OPEN_SETTINGS")) [self showSettings:nil];

    /* The timers below run only while the machine's window can be seen: they
     * follow the same notices the display's frame clock does. */
    NSNotificationCenter *nc = [NSNotificationCenter defaultCenter];
    for (NSString *name in @[NSWindowDidChangeOcclusionStateNotification, NSWindowDidMiniaturizeNotification,
                             NSWindowDidDeminiaturizeNotification, NSApplicationDidHideNotification,
                             NSApplicationDidUnhideNotification])
        [nc addObserver:self selector:@selector(visibilityChanged:) name:name object:nil];
    [self updateStatus];
    [self updateTimers];
}

/* ---- the toolbar ------------------------------------------------------------------------ */

- (void)buildToolbar
{
    _toolbar = [[NSToolbar alloc] initWithIdentifier:@"zx.toolbar"];
    _toolbar.delegate = self;
    _toolbar.displayMode = NSToolbarDisplayModeIconOnly;
    _toolbar.allowsUserCustomization = NO;
    _window.toolbar = _toolbar;
    _window.toolbarStyle = NSWindowToolbarStyleUnified;
}

- (NSArray<NSToolbarItemIdentifier> *)toolbarDefaultItemIdentifiers:(NSToolbar *)toolbar
{
    (void)toolbar;
    return @[kToolbarMode, kToolbarNmi, NSToolbarFlexibleSpaceItemIdentifier, kToolbarReset, kToolbarPower];
}

- (NSArray<NSToolbarItemIdentifier> *)toolbarAllowedItemIdentifiers:(NSToolbar *)toolbar
{
    return [self toolbarDefaultItemIdentifiers:toolbar];
}

- (NSToolbarItem *)toolbar:(NSToolbar *)toolbar itemForItemIdentifier:(NSToolbarItemIdentifier)ident
 willBeInsertedIntoToolbar:(BOOL)flag
{
    (void)toolbar; (void)flag;
    NSToolbarItem *item = [[NSToolbarItem alloc] initWithItemIdentifier:ident];
    if ([ident isEqualToString:kToolbarMode]) {
        /* the easy switch: FujiNet | SpectraNet */
        _modeSeg = [NSSegmentedControl segmentedControlWithLabels:@[@"FujiNet", @"SpectraNet"]
                                                     trackingMode:NSSegmentSwitchTrackingSelectOne
                                                           target:self action:@selector(modeSegmentClicked:)];
        [_modeSeg setWidth:84 forSegment:0];
        [_modeSeg setWidth:96 forSegment:1];
        _modeSeg.toolTip = @"The FujiNet card's mode (it power-cycles the Spectrum)";
        item.view = _modeSeg;
        item.label = @"Card";
        item.paletteLabel = @"Card mode";
    } else if ([ident isEqualToString:kToolbarNmi]) {
        _nmiButton = [[ZxCardButton alloc] initWithFrame:NSMakeRect(0, 0, 52, 28)];
        _nmiButton.session = _session;
        _nmiButton.title = @"NMI";
        _nmiButton.bezelStyle = NSBezelStyleRounded;
        _nmiButton.toolTip = @"The card's button: a press opens its menu; hold 2 seconds to leave SpectraNet";
        [_nmiButton setRefusesFirstResponder:YES];
        item.view = _nmiButton;
        item.label = @"NMI";
        item.paletteLabel = @"Card button";
    } else if ([ident isEqualToString:kToolbarReset]) {
        _resetButton = [NSButton buttonWithTitle:@"Reset" target:self action:@selector(resetItem:)];
        _resetButton.bezelStyle = NSBezelStyleRounded;
        [_resetButton setRefusesFirstResponder:YES];
        item.view = _resetButton;
        item.label = @"Reset";
        item.paletteLabel = @"Reset";
    } else if ([ident isEqualToString:kToolbarPower]) {
        _powerButton = [NSButton buttonWithTitle:@"Power Cycle" target:self action:@selector(powerCycleItem:)];
        _powerButton.bezelStyle = NSBezelStyleRounded;
        [_powerButton setRefusesFirstResponder:YES];
        item.view = _powerButton;
        item.label = @"Power Cycle";
        item.paletteLabel = @"Power Cycle";
    } else {
        return nil;
    }
    return item;
}

- (void)modeSegmentClicked:(NSSegmentedControl *)seg
{
    const NSInteger i = seg.selectedSegment;
    if (i < 0 || !zxsession_is_running(_session)) {
        [self updateStatus];
        return;
    }
    zxsession_set_card_mode(_session, i == 0 ? ZX_CARD_FUJINET : ZX_CARD_SPECTRANET);
    [self afterRestart];
    [self showToast:[NSString stringWithFormat:@"%@: power-cycled.", ZxNsstr(zx_card_mode_name(zxsession_card_mode(_session)))]];
}

/* What follows any power cycle: the border may have changed, the Controllers
 * window redraws for the model and the switch, the status shows the card. */
- (void)afterRestart
{
    [self applyDisplayShape];
    [_controllers refresh];
    [_keyboard refresh];
    [self updateStatus];
}

/* The picture's shape: the border setting, at the chosen aspect. */
- (void)applyDisplayShape
{
    int border = zxsession_get_int(_session, "border", ZX_BORDER_FULL);
    if (border < 0 || border >= ZX_BORDER_COUNT) border = ZX_BORDER_FULL;
    [_display setBorder:border squarePixels:zxsession_get_int(_session, "aspect", 0) != 0];
}

/* What the 10 Hz timer does: system actions the gamepad thread resolved (it
 * cannot touch AppKit), and gamepads coming and going. */
- (void)sysactTick
{
    int sa;
    while (zxsession_sysaction_take(_session, &sa)) [self runSysaction:sa autoRelease:YES];
    const unsigned gen = zxsession_gamepad_generation(_session);
    if (gen != _toastGeneration) {
        _toastGeneration = gen;
        char msg[160];
        if (zxsession_gamepad_last_event(_session, msg, sizeof msg) > 0)
            [self showToast:ZxNsstr(msg)];
    }
}

- (BOOL)windowCanBeSeen:(NSWindow *)w
{
    return w && [w isVisible] && ![w isMiniaturized] &&
           ([w occlusionState] & NSWindowOcclusionStateVisible) && ![NSApp isHidden];
}

/* The status and system-action timers, and the console log's, run while their
 * windows can be seen; they catch up once when they start again. */
- (void)updateTimers
{
    const BOOL want = _launched && [self windowCanBeSeen:_window];
    if (want && !_sysactTimer) {
        __weak ZxAppDelegate *weakSelf = self;
        _statusTimer = [NSTimer scheduledTimerWithTimeInterval:0.25 repeats:YES
            block:^(NSTimer *t) { (void)t; [weakSelf updateStatus]; }];
        _statusTimer.tolerance = 0.1;
        _sysactTimer = [NSTimer scheduledTimerWithTimeInterval:0.1 repeats:YES
            block:^(NSTimer *t) { (void)t; [weakSelf sysactTick]; }];
        _sysactTimer.tolerance = 0.05;
        [self updateStatus];
        [self sysactTick];
    } else if (!want && _sysactTimer) {
        [_statusTimer invalidate];
        [_sysactTimer invalidate];
        _statusTimer = nil;
        _sysactTimer = nil;
    }
    [self updateLogTimer];
}

- (void)visibilityChanged:(NSNotification *)note
{
    (void)note;
    [self updateTimers];
}

- (void)showToast:(NSString *)text
{
    if (!text) return;
    _toast.stringValue = text;
    _toast.alphaValue = 1.0;
    const NSUInteger serial = ++_toastSerial;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(TOAST_SECONDS * NSEC_PER_SEC)),
                   dispatch_get_main_queue(), ^{
        /* a newer message restarts the clock */
        if (serial != self->_toastSerial) return;
        [NSAnimationContext runAnimationGroup:^(NSAnimationContext *ctx) {
            ctx.duration = 0.5;
            self->_toast.animator.alphaValue = 0.0;
        } completionHandler:nil];
    });
}

/* A power cycle with the settings as they are now (Machine > Power Cycle, the
 * bound key, Preferences closing with a machine option changed). */
- (BOOL)powerCycle
{
    const BOOL ok = zxsession_restart(_session) == 0;
    if (!ok) [self alert:@"Could not start" text:[self lastError]];
    [self afterRestart];
    return ok;
}

/* A system action: the ones that need the app (a power cycle refreshes the
 * windows, the debugger is a window) are done here, the rest by the session.
 * The card's button is a held action: autoRelease taps it (a gamepad or a menu
 * has no release to give); a key's own release is let go in keyUp. */
- (void)runSysaction:(int)sa autoRelease:(BOOL)autoRelease
{
    switch (sa) {
    case ZX_SYSACT_POWER_CYCLE:
        [self powerCycle];
        break;
    case ZX_SYSACT_DEBUG_STOP:
        /* the debugger window attaches, which stops the machine */
        [ZxDebuggerWindow showForSession:_session];
        break;
    case ZX_SYSACT_CARD_MODE:
        zxsession_sysaction(_session, sa);
        [self afterRestart];
        break;
    case ZX_SYSACT_CARD_BUTTON: {
        zxsession_sysaction(_session, sa);
        if (autoRelease) {
            zxsession *s = _session;
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(CARD_TAP_SECONDS * NSEC_PER_SEC)),
                           dispatch_get_main_queue(), ^{
                if (self->_session == s) zxsession_sysaction_release(s, sa);
            });
        }
        break;
    }
    default:
        zxsession_sysaction(_session, sa);
        break;
    }
    [self updateStatus];
}

/* A system-action control in the Controllers window (RESET, POWER, the
 * switch, the card's NMI button). */
- (void)panelSysaction:(int)sa down:(BOOL)down
{
    if (sa == ZX_SYSACT_CARD_BUTTON) {
        if (down) zxsession_sysaction(_session, sa);
        else zxsession_sysaction_release(_session, sa);
        return;
    }
    if (down) [self runSysaction:sa autoRelease:NO];
}

/* F1, F9, F10, F11 and F12 are the app's, not bindable; then a key bound to a
 * system action. YES when taken. */
- (BOOL)handleAppKey:(uint32_t)ks repeat:(BOOL)repeat
{
    const BOOL own = ks == ZX_KEYSYM_F1 || ks == ZX_KEYSYM_F9 || ks == ZX_KEYSYM_F10 ||
                     ks == ZX_KEYSYM_F11 || ks == ZX_KEYSYM_F12;
    const int sa = own ? -1 : zxsession_key_sysaction(_session, ks);
    if (!own && sa < 0) return NO;
    if (repeat) return YES;                  /* taken, and not again */
    if (ks == ZX_KEYSYM_F1) [self openHelp:nil];
    else if (ks == ZX_KEYSYM_F9) [_controllers toggle];
    else if (ks == ZX_KEYSYM_F10) [_keyboard toggle];
    else if (ks == ZX_KEYSYM_F11) [_window toggleFullScreen:nil];
    else if (ks == ZX_KEYSYM_F12) [ZxDebuggerWindow toggleForSession:_session];
    else [self runSysaction:sa autoRelease:NO];
    return YES;
}

/* The status bar: the model, the card's link dot and status on the left; the
 * pause, the key mode, the tape and the paste on the right. The toolbar's
 * switch follows the card's mode. */
- (void)updateStatus
{
    NSMutableAttributedString *left = [[NSMutableAttributedString alloc] init];
    NSMutableArray<NSString *> *right = [NSMutableArray array];
    NSDictionary *plain = @{ NSFontAttributeName: [NSFont systemFontOfSize:NSFont.smallSystemFontSize],
                             NSForegroundColorAttributeName: NSColor.labelColor };
    NSString *model = ZxNsstr(zx_machine_name([self currentMachine]));
    const BOOL running = zxsession_is_running(_session);
    if (!running) {
        [left appendAttributedString:[[NSAttributedString alloc]
            initWithString:[model stringByAppendingString:@" - stopped"] attributes:plain]];
    } else {
        const int linkUp = zxsession_card_link_up(_session);
        if (linkUp >= 0) {
            NSDictionary *dot = @{ NSFontAttributeName: [NSFont systemFontOfSize:NSFont.smallSystemFontSize],
                                   NSForegroundColorAttributeName:
                                       linkUp > 0 ? NSColor.systemGreenColor : NSColor.secondaryLabelColor };
            [left appendAttributedString:[[NSAttributedString alloc]
                initWithString:(linkUp > 0 ? @"● " : @"○ ") attributes:dot]];
        }
        char st[160];
        st[0] = '\0';
        zxsession_card_status(_session, st, (int)sizeof st);
        [left appendAttributedString:[[NSAttributedString alloc]
            initWithString:[NSString stringWithFormat:@"%@  ·  %s", model, st] attributes:plain]];
        if (zxsession_is_paused(_session)) [right addObject:@"Paused"];
        [right addObject:zxsession_key_mode(_session) == ZX_KEYMODE_POSITIONAL
            ? @"Positional keys" : @"Natural keys"];
        zx_tape_state tape;
        memset(&tape, 0, sizeof tape);
        zxsession_tape_state(_session, &tape);
        if (tape.loaded) {
            NSString *name = ZxNsstr(tape.name);
            NSString *blk = tape.blocks > 0
                ? [NSString stringWithFormat:@" block %d/%d", tape.block + 1, tape.blocks] : @"";
            [right addObject:[NSString stringWithFormat:@"Tape: %@%@%@", name, blk,
                              tape.playing ? @" (playing)" : @""]];
        }
        const int pending = zxsession_paste_pending(_session);
        if (pending > 0) [right addObject:[NSString stringWithFormat:@"Paste: %d left", pending]];
    }
    /* set only on a change: a label that is rewritten flickers and drops a selection */
    if (![_statusLeftShown isEqualToString:[left string]]) {
        _statusLeftShown = [left string];
        _statusLeft.attributedStringValue = left;
    }
    NSString *rtext = [right componentsJoinedByString:@"  ·  "];
    if (![_statusRightShown isEqualToString:rtext]) {
        _statusRightShown = rtext;
        _statusRight.stringValue = rtext;
    }
    NSString *title = zxsession_is_paused(_session) ? APP_TITLE @" — Paused" : APP_TITLE;
    if (![[_window title] isEqualToString:title]) [_window setTitle:title];
    if (![[_window subtitle] isEqualToString:model]) [_window setSubtitle:model];

    /* the toolbar: the switch shows the mode, looks off with no card */
    const int mode = zxsession_card_mode(_session);
    if (_modeSeg) {
        _modeSeg.enabled = running && mode != ZX_CARD_OFF;
        for (NSInteger i = 0; i < 2; i++) {
            const BOOL on = (mode == ZX_CARD_FUJINET && i == 0) || (mode == ZX_CARD_SPECTRANET && i == 1);
            if ([_modeSeg isSelectedForSegment:i] != on) [_modeSeg setSelected:on forSegment:i];
        }
    }
    _nmiButton.enabled = running && mode != ZX_CARD_OFF;
    _resetButton.enabled = running;
    _powerButton.enabled = running;
}

/* Losing key status with keys held would leave the machine believing they
 * are still down. */
- (void)windowDidResignKey:(NSNotification *)note
{
    if (_session && note.object == _window) zxsession_release_all(_session);
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app
{
    (void)app;
    return YES;
}

- (void)applicationWillTerminate:(NSNotification *)note
{
    (void)note;
    _terminating = YES;
    /* Close the windows while the session is alive: AppKit closes them after
     * this returns, and their resign-key / will-close handlers use it. */
    _window.delegate = nil;
    for (NSWindow *w in [[NSApp windows] copy])
        if (w != _window) [w close];
    [_statusTimer invalidate];
    [_sysactTimer invalidate];
    [_logTimer invalidate];
    [_display stop];
    if (_activity) {
        [[NSProcessInfo processInfo] endActivity:_activity];
        _activity = nil;
    }
    zxsession_stop(_session);
    zxsession_free(_session);
    _session = NULL;
}

- (BOOL)application:(NSApplication *)app openFile:(NSString *)filename
{
    (void)app;
    /* Opening a file from Finder launches the app and delivers the file
     * before applicationDidFinishLaunching:, when there is no machine yet
     * to load it into: hold it until there is. */
    if (!_launched) {
        _pendingMedia = filename;
        return YES;
    }
    [self loadMediaPaths:@[filename]];
    return YES;
}

/* ---- menu ------------------------------------------------------------------------- */

/* A menu item with a Command-based equivalent (mods are added to Command), or
 * none (key @""). Control is never used: it is SYMBOL SHIFT. */
- (NSMenuItem *)item:(NSMenu *)menu title:(NSString *)title action:(SEL)sel key:(NSString *)key
                mods:(NSEventModifierFlags)mods
{
    NSMenuItem *it = [menu addItemWithTitle:title action:sel keyEquivalent:key];
    if ([key length]) [it setKeyEquivalentModifierMask:NSEventModifierFlagCommand | mods];
    [it setTarget:self];
    return it;
}

- (NSMenuItem *)item:(NSMenu *)menu title:(NSString *)title action:(SEL)sel key:(NSString *)key
{
    return [self item:menu title:title action:sel key:key mods:0];
}

/* A top-level menu, added to the bar. */
- (NSMenu *)submenu:(NSString *)title of:(NSMenu *)bar
{
    NSMenuItem *holder = [[NSMenuItem alloc] init];
    NSMenu *m = [[NSMenu alloc] initWithTitle:title];
    [holder setSubmenu:m];
    [bar addItem:holder];
    return m;
}

/* A submenu inside a menu. */
- (NSMenu *)nested:(NSString *)title in:(NSMenu *)menu
{
    NSMenuItem *holder = [menu addItemWithTitle:title action:nil keyEquivalent:@""];
    NSMenu *m = [[NSMenu alloc] initWithTitle:title];
    [holder setSubmenu:m];
    return m;
}

- (void)buildMenu
{
    NSMenu *bar = [[NSMenu alloc] init];

    NSMenuItem *appItem = [[NSMenuItem alloc] init];
    NSMenu *appMenu = [[NSMenu alloc] init];
    [self item:appMenu title:@"About " APP_TITLE action:@selector(showAbout:) key:@""];
    [appMenu addItem:[NSMenuItem separatorItem]];
    [self item:appMenu title:@"Preferences…" action:@selector(showSettings:) key:@","];
    [appMenu addItem:[NSMenuItem separatorItem]];
    [appMenu addItemWithTitle:@"Hide " APP_TITLE action:@selector(hide:) keyEquivalent:@"h"];
    NSMenuItem *others = [appMenu addItemWithTitle:@"Hide Others"
                                            action:@selector(hideOtherApplications:) keyEquivalent:@"h"];
    [others setKeyEquivalentModifierMask:NSEventModifierFlagOption | NSEventModifierFlagCommand];
    [appMenu addItemWithTitle:@"Show All" action:@selector(unhideAllApplications:) keyEquivalent:@""];
    [appMenu addItem:[NSMenuItem separatorItem]];
    [appMenu addItemWithTitle:@"Quit " APP_TITLE action:@selector(terminate:) keyEquivalent:@"q"];
    [appItem setSubmenu:appMenu];
    [bar addItem:appItem];

    /* File */
    NSMenu *file = [self submenu:@"File" of:bar];
    [self item:file title:@"Open…" action:@selector(openFile:) key:@"o"];
    [self item:file title:@"Save Snapshot…" action:@selector(saveSnapshot:) key:@"s"];
    [file addItem:[NSMenuItem separatorItem]];
    [self item:file title:@"Import to SD…" action:@selector(importToSd:) key:@"i" mods:NSEventModifierFlagShift];
    [self item:file title:@"Open SD Folder" action:@selector(openSdFolder:) key:@""];

    /* Edit */
    NSMenu *edit = [self submenu:@"Edit" of:bar];
    /* copy: and paste: with no target: a text field or the debugger's text in
     * front gets the Command-C and Command-V first; the machine's window,
     * having no text, passes them on to this delegate. */
    [[self item:edit title:@"Copy Screen Text" action:@selector(copy:) key:@"c"] setTarget:nil];
    [[self item:edit title:@"Paste" action:@selector(paste:) key:@"v"] setTarget:nil];
    [self item:edit title:@"Cancel Paste" action:@selector(cancelPaste:) key:@""];

    /* Machine */
    NSMenu *machine = [self submenu:@"Machine" of:bar];
    NSMenu *model = [self nested:@"Model" in:machine];
    for (int i = 0; i < ZX_MACHINE_COUNT; i++) {
        NSMenuItem *mi = [self item:model title:ZxNsstr(zx_machine_name(i)) action:@selector(selectModel:) key:@""];
        mi.tag = i;
    }
    NSMenu *card = [self nested:@"Card" in:machine];
    for (int i = 0; i < ZX_CARD_MODE_COUNT; i++) {
        NSMenuItem *mi = [self item:card title:ZxNsstr(zx_card_mode_name(i)) action:@selector(selectCardMode:) key:@""];
        mi.tag = i;
    }
    [card addItem:[NSMenuItem separatorItem]];
    [self item:card title:@"Card Button (NMI)" action:@selector(cardButtonItem:) key:@""];
    [card addItem:[NSMenuItem separatorItem]];
    NSMenuItem *rst8 = [self item:card title:@"% Statements" action:@selector(toggleCardSetting:) key:@""];
    rst8.tag = ZX_CARD_SET_RST8;
    NSMenuItem *prn = [self item:card title:@"ZX Printer" action:@selector(toggleCardSetting:) key:@""];
    prn.tag = ZX_CARD_SET_ZXPRINTER;
    NSMenuItem *kemp = [self item:card title:@"Kempston Port" action:@selector(toggleCardSetting:) key:@""];
    kemp.tag = ZX_CARD_SET_KEMPSTON;
    [machine addItem:[NSMenuItem separatorItem]];
    [self item:machine title:@"Reset" action:@selector(resetItem:) key:@"r"];
    [self item:machine title:@"Power Cycle" action:@selector(powerCycleItem:) key:@"r"
          mods:NSEventModifierFlagShift];
    [machine addItem:[NSMenuItem separatorItem]];
    [self item:machine title:@"Pause" action:@selector(togglePause:) key:@""];

    /* Tape */
    NSMenu *tape = [self submenu:@"Tape" of:bar];
    [self item:tape title:@"Insert…" action:@selector(tapeInsert:) key:@"t"];
    [self item:tape title:@"Play" action:@selector(tapePlay:) key:@"p" mods:NSEventModifierFlagShift];
    [self item:tape title:@"Rewind" action:@selector(tapeRewind:) key:@""];
    [self item:tape title:@"Eject" action:@selector(tapeEject:) key:@""];

    /* Disk (the +3's drive) */
    NSMenu *disk = [self submenu:@"Disk" of:bar];
    [self item:disk title:@"Insert…" action:@selector(diskInsert:) key:@"d" mods:NSEventModifierFlagShift];
    [self item:disk title:@"Eject" action:@selector(diskEject:) key:@""];

    /* View */
    NSMenu *view = [self submenu:@"View" of:bar];
    [self item:view title:@"Controllers (F9)" action:@selector(toggleControllers:) key:@"j"];
    [self item:view title:@"Keyboard (F10)" action:@selector(toggleKeyboard:) key:@"k"];
    [self item:view title:@"Debugger (F12)" action:@selector(toggleDebugger:) key:@"d"];
    [view addItem:[NSMenuItem separatorItem]];
    NSMenu *border = [self nested:@"Border" in:view];
    for (int i = 0; i < ZX_BORDER_COUNT; i++) {
        NSMenuItem *mi = [self item:border title:ZxNsstr(zx_border_name(i)) action:@selector(selectBorder:) key:@""];
        mi.tag = i;
    }
    NSMenu *keys = [self nested:@"Key Mode" in:view];
    NSMenuItem *nat = [self item:keys title:@"Natural" action:@selector(selectKeyMode:) key:@""];
    nat.tag = ZX_KEYMODE_NATURAL;
    NSMenuItem *pos = [self item:keys title:@"Positional" action:@selector(selectKeyMode:) key:@""];
    pos.tag = ZX_KEYMODE_POSITIONAL;
    [view addItem:[NSMenuItem separatorItem]];
    _aspectItem = [self item:view title:@"TV Shape" action:@selector(toggleAspect:) key:@""];
    [_aspectItem setState:(zxsession_get_int(_session, "aspect", 0) == 0 ? NSControlStateValueOn : NSControlStateValueOff)];
    _smoothItem = [self item:view title:@"Smooth Scaling" action:@selector(toggleSmooth:) key:@""];
    [_smoothItem setState:(zxsession_get_int(_session, "smooth", 0) ? NSControlStateValueOn : NSControlStateValueOff)];
    /* F11 toggles it too, from the machine's window (handleAppKey:). */
    [self item:view title:@"Enter Full Screen" action:@selector(toggleFullScreen:) key:@"f"
          mods:NSEventModifierFlagShift];

    /* FujiNet */
    NSMenu *fuji = [self submenu:@"FujiNet" of:bar];
    [self item:fuji title:@"Open Web UI" action:@selector(openWebUI:) key:@""];
    [self item:fuji title:@"Console Log" action:@selector(showFujiNetLog:) key:@""];
    [self item:fuji title:@"Restart FujiNet" action:@selector(restartFujiNet:) key:@""];

    /* Window and Help: AppKit fills these in (the window list, the Help
     * search field) once they are registered as such. */
    NSMenu *windows = [self submenu:@"Window" of:bar];
    [windows addItemWithTitle:@"Minimize" action:@selector(performMiniaturize:) keyEquivalent:@"m"];
    [windows addItemWithTitle:@"Zoom" action:@selector(performZoom:) keyEquivalent:@""];
    [windows addItem:[NSMenuItem separatorItem]];
    [windows addItemWithTitle:@"Bring All to Front" action:@selector(arrangeInFront:) keyEquivalent:@""];

    /* openHelp:, not showHelp: (AppKit's: "Help isn't available") */
    NSMenu *help = [self submenu:@"Help" of:bar];
    [self item:help title:APP_TITLE @" Help (F1)" action:@selector(openHelp:) key:@"?"];
    [help addItem:[NSMenuItem separatorItem]];
    [self item:help title:@"About " APP_TITLE action:@selector(showAbout:) key:@""];

    [NSApp setMainMenu:bar];
    [NSApp setWindowsMenu:windows];
    [NSApp setHelpMenu:help];
    /* the Help menu's search field finds the Help's sections too */
    [NSApp registerUserInterfaceItemSearchHandler:[ZxHelpWindow shared]];
}

/* ---- actions ------------------------------------------------------------------------ */

- (void)alert:(NSString *)title text:(NSString *)text
{
    NSAlert *a = [[NSAlert alloc] init];
    [a setMessageText:title];
    if (text) [a setInformativeText:text];
    [a runModal];
}

- (void)showAbout:(id)sender
{
    (void)sender;
    NSMutableParagraphStyle *para = [[NSMutableParagraphStyle alloc] init];
    para.alignment = NSTextAlignmentCenter;
    NSString *text = @"Sinclair ZX Spectrum, 16K to +3, with the FujiNet card in its edge connector\n\n"
                      WEBSITE_URL "\n"
                      "Report issues: " ISSUES_URL "\n\n"
                      "Licensed under the GNU General Public License, version 3 or later "
                      "(GPL-3.0-or-later).\n\n"
                      "The machine is FUSE 1.10.2 (the Free Unix Spectrum Emulator) with "
                      "libspectrum 1.9.0, run on a paced thread of its own. The FujiNet "
                      "firmware, the card and SpectraNet support: Thomas Cherryhomes and "
                      "the FujiNet contributors.";
    NSMutableAttributedString *credits = [[NSMutableAttributedString alloc]
        initWithString:text
            attributes:@{ NSFontAttributeName: [NSFont systemFontOfSize:NSFont.smallSystemFontSize],
                          NSForegroundColorAttributeName: NSColor.labelColor,
                          NSParagraphStyleAttributeName: para }];
    /* the two addresses as links */
    for (NSString *url in @[@WEBSITE_URL, @ISSUES_URL]) {
        const NSRange r = [text rangeOfString:url];
        if (r.location != NSNotFound)
            [credits addAttribute:NSLinkAttributeName value:[NSURL URLWithString:url] range:r];
    }
    [NSApp orderFrontStandardAboutPanelWithOptions:@{
        NSAboutPanelOptionApplicationName: APP_TITLE,
        NSAboutPanelOptionApplicationVersion: ZxNsstr(ZX_VERSION_STRING),
        NSAboutPanelOptionVersion: @"",
        NSAboutPanelOptionCredits: credits,
    }];
}

/* Open, a drop, Finder, the command line: a tape, a snapshot or a +3 disk
 * (or a zip of one) goes to the machine (zxsession_open_file). The toast says
 * what happened. */
- (void)loadMediaPaths:(NSArray<NSString *> *)paths
{
    NSMutableArray<NSString *> *said = [NSMutableArray array];
    for (NSString *p in paths) {
        const char *fs = [p fileSystemRepresentation];
        const int kind = zxsession_media_kind(fs);
        if (zxsession_open_file(_session, fs) != 0) {
            [self alert:@"Could not open the file" text:[self lastError]];
            continue;
        }
        NSString *name = [p lastPathComponent];
        if (kind == 1) [said addObject:[NSString stringWithFormat:@"Loading %@.", name]];
        else if (kind == 2) [said addObject:[NSString stringWithFormat:@"Snapshot %@ loaded.", name]];
        else if (kind == 3) [said addObject:[NSString stringWithFormat:@"%@ is in drive A.", name]];
        else [said addObject:[NSString stringWithFormat:@"Opened %@.", name]];
    }
    if ([said count] == 1) [self showToast:said[0]];
    else if ([said count] > 1)
        [self showToast:[NSString stringWithFormat:@"%lu files opened.", (unsigned long)[said count]]];
    [self afterRestart];
}

/* Runs an open panel as a sheet on the key window (the machine's window if
 * none; a window nobody can see gets the panel alone) and calls done with
 * the chosen paths, after the sheet has gone. */
- (void)runPanel:(NSOpenPanel *)p then:(void (^)(NSArray<NSString *> *paths))done
{
    void (^finish)(NSModalResponse) = ^(NSModalResponse r) {
        self->_panel = nil;
        if (r != NSModalResponseOK) return;
        NSMutableArray<NSString *> *paths = [NSMutableArray array];
        for (NSURL *u in [p URLs]) [paths addObject:[u path]];
        dispatch_async(dispatch_get_main_queue(), ^{ done(paths); });
    };
    NSWindow *host = [NSApp keyWindow];
    if (!host) host = _window;
    if (host && [host isVisible] && ![host isMiniaturized])
        [p beginSheetModalForWindow:host completionHandler:finish];
    else
        finish([p runModal]);
}

/* groups: the filter choices, each a dictionary of "title" and "exts" (the
 * first is the initial one); an "All files" choice is always added when there
 * is more than one, or when allFiles is set. helpContext: a Help button in
 * the accessory. types nil and no groups: every file. */
- (void)pickFiles:(NSString *)title groups:(NSArray<NSDictionary *> *)groups allFiles:(BOOL)allFiles
         multiple:(BOOL)multiple help:(NSString *)helpContext
             then:(void (^)(NSArray<NSString *> *paths))done
{
    NSOpenPanel *p = [NSOpenPanel openPanel];
    [p setTitle:title];
    [p setMessage:title];
    [p setAllowsMultipleSelection:multiple];
    _panelGroups = groups;
    if ([groups count]) {
        _panelTypes = ZxTypesForExtensions(groups[0][@"exts"]);
        p.allowedContentTypes = _panelTypes;
    }
    NSMutableArray<NSView *> *acc = [NSMutableArray array];
    if ([groups count] && ([groups count] > 1 || allFiles)) {
        NSPopUpButton *kind = [[NSPopUpButton alloc] init];
        for (NSDictionary *g in groups) [[kind menu] addItemWithTitle:g[@"title"] action:nil keyEquivalent:@""];
        if (allFiles) [[kind menu] addItemWithTitle:@"All files" action:nil keyEquivalent:@""];
        kind.target = self;
        kind.action = @selector(panelKindChanged:);
        [acc addObject:[NSTextField labelWithString:@"Show"]];
        [acc addObject:kind];
    }
    if (helpContext) [acc addObject:ZxHelpButton(helpContext)];
    if ([acc count]) {
        NSStackView *view = [NSStackView stackViewWithViews:acc];
        view.orientation = NSUserInterfaceLayoutOrientationHorizontal;
        view.edgeInsets = NSEdgeInsetsMake(8, 12, 8, 12);
        [view setFrameSize:view.fittingSize];
        p.accessoryView = view;
        p.accessoryViewDisclosed = YES;
    }
    _panel = [groups count] ? p : nil;
    [self runPanel:p then:done];
}

- (void)panelKindChanged:(NSPopUpButton *)sender
{
    const NSInteger i = sender.indexOfSelectedItem;
    /* an empty list allows every file */
    if (i < 0 || i >= (NSInteger)[_panelGroups count]) _panel.allowedContentTypes = @[];
    else _panel.allowedContentTypes = ZxTypesForExtensions(_panelGroups[(NSUInteger)i][@"exts"]);
}

/* File > Open: a tape, a snapshot or a +3 disk; one filter for all of them
 * and one per kind. */
- (void)openFile:(id)sender
{
    (void)sender;
    NSArray<NSString *> *all = ZxConcat(ZxConcat(EXTS_TAPE, EXTS_SNAPSHOT), ZxConcat(EXTS_DISK, @[@"zip"]));
    [self pickFiles:@"Open" groups:@[
        @{ @"title": @"All Spectrum files", @"exts": all },
        @{ @"title": @"Tapes (.tap .tzx .pzx .csw .wav)", @"exts": EXTS_TAPE },
        @{ @"title": @"Snapshots (.sna .z80 .szx .sp .snp .zxs)", @"exts": EXTS_SNAPSHOT },
        @{ @"title": @"Disks (.dsk)", @"exts": ZxConcat(EXTS_DISK, @[@"zip"]) },
    ] allFiles:YES multiple:NO help:@"media" then:^(NSArray<NSString *> *paths) {
        if ([paths count]) [self loadMediaPaths:paths];
    }];
}

/* File > Save Snapshot…: .szx, .z80 or .sna by the name typed. */
- (void)saveSnapshot:(id)sender
{
    (void)sender;
    NSSavePanel *p = [NSSavePanel savePanel];
    [p setTitle:@"Save Snapshot"];
    [p setMessage:@"Save the machine's state as .szx, .z80 or .sna"];
    p.allowedContentTypes = ZxTypesForExtensions(@[@"szx", @"z80", @"sna"]);
    p.allowsOtherFileTypes = NO;
    p.nameFieldStringValue = @"snapshot.szx";
    void (^finish)(NSModalResponse) = ^(NSModalResponse r) {
        if (r != NSModalResponseOK) return;
        NSString *path = [[p URL] path];
        dispatch_async(dispatch_get_main_queue(), ^{
            if (zxsession_save_snapshot(self->_session, [path fileSystemRepresentation]) != 0)
                [self alert:@"Could not save the snapshot" text:[self lastError]];
            else
                [self showToast:[NSString stringWithFormat:@"Saved %@.", [path lastPathComponent]]];
        });
    };
    NSWindow *host = [NSApp keyWindow];
    if (!host) host = _window;
    if (host && [host isVisible] && ![host isMiniaturized])
        [p beginSheetModalForWindow:host completionHandler:finish];
    else
        finish([p runModal]);
}

/* File > Import to SD…: any file (a cartridge .rom, a disk image, a tape),
 * any number, into FujiNet's SD folder for CONFIG to mount. */
- (void)importToSd:(id)sender
{
    (void)sender;
    [self pickFiles:@"Import to SD" groups:@[] allFiles:NO multiple:YES help:@"media"
               then:^(NSArray<NSString *> *paths) {
        int done = 0;
        NSString *last = nil;
        for (NSString *path in paths) {
            char dest[1024];
            dest[0] = '\0';
            if (zxsession_import_to_sd(self->_session, [path fileSystemRepresentation], dest,
                                       (int)sizeof dest) != 0) {
                [self alert:@"Import failed" text:[self lastError]];
                continue;
            }
            done++;
            last = [ZxNsstr(dest) lastPathComponent];
        }
        if (done == 1)
            [self showToast:[NSString stringWithFormat:@"%@ is on the SD card. Mount it from CONFIG.", last]];
        else if (done > 1)
            [self showToast:[NSString stringWithFormat:@"%d files are on the SD card. Mount them from CONFIG.", done]];
    }];
}

/* FujiNet's SD folder in Finder. */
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

/* ---- the tape and the disk ----------------------------------------------------------------- */

- (void)tapeInsert:(id)sender
{
    (void)sender;
    [self pickFiles:@"Insert Tape" groups:@[
        @{ @"title": @"Tapes (.tap .tzx .pzx .csw .wav)", @"exts": EXTS_TAPE },
    ] allFiles:YES multiple:NO help:@"media" then:^(NSArray<NSString *> *paths) {
        if ([paths count] == 0) return;
        if (zxsession_tape_insert(self->_session, [paths[0] fileSystemRepresentation]) != 0)
            [self alert:@"Could not insert the tape" text:[self lastError]];
        else
            [self showToast:[NSString stringWithFormat:@"%@ is in the tape deck. LOAD \"\", then Tape > Play.",
                             [paths[0] lastPathComponent]]];
        [self updateStatus];
    }];
}

- (void)tapePlay:(id)sender
{
    (void)sender;
    zxsession_tape_play(_session);        /* Play, or Stop while it plays */
    [self updateStatus];
}

- (void)tapeRewind:(id)sender
{
    (void)sender;
    zxsession_tape_rewind(_session);
    [self updateStatus];
}

- (void)tapeEject:(id)sender
{
    (void)sender;
    zxsession_tape_eject(_session);
    [self updateStatus];
}

- (void)diskInsert:(id)sender
{
    (void)sender;
    [self pickFiles:@"Insert Disk" groups:@[
        @{ @"title": @"Disks (.dsk)", @"exts": ZxConcat(EXTS_DISK, @[@"zip"]) },
    ] allFiles:YES multiple:NO help:@"media" then:^(NSArray<NSString *> *paths) {
        if ([paths count] == 0) return;
        if (zxsession_disk_insert(self->_session, 0, [paths[0] fileSystemRepresentation]) != 0)
            [self alert:@"Could not insert the disk" text:[self lastError]];
        else
            [self showToast:[NSString stringWithFormat:@"%@ is in drive A.", [paths[0] lastPathComponent]]];
        [self updateStatus];
    }];
}

- (void)diskEject:(id)sender
{
    (void)sender;
    zxsession_disk_eject(_session, 0);
    [self updateStatus];
}

/* ---- edit ---------------------------------------------------------------------------------- */

- (void)copy:(id)sender
{
    (void)sender;
    static char buf[16384];
    const int sn42 = zxsession_card_running_mode(_session) == ZX_CARD_SPECTRANET;
    const int n = zxsession_screen_text(_session, buf, (int)sizeof buf, sn42);
    if (n <= 0) return;
    NSString *text = [[NSString alloc] initWithBytes:buf length:(NSUInteger)n encoding:NSUTF8StringEncoding];
    if (!text) return;
    NSPasteboard *pb = [NSPasteboard generalPasteboard];
    [pb clearContents];
    [pb setString:text forType:NSPasteboardTypeString];
    [self showToast:@"Screen text copied."];
}

- (void)paste:(id)sender
{
    (void)sender;
    NSString *text = [[NSPasteboard generalPasteboard] stringForType:NSPasteboardTypeString];
    if (![text length]) return;
    const int queued = zxsession_paste(_session, text.UTF8String);
    if (queued > 0)
        [self showToast:[NSString stringWithFormat:@"Typing %d characters. Edit > Cancel Paste stops it.", queued]];
    [self updateStatus];
}

- (void)cancelPaste:(id)sender
{
    (void)sender;
    zxsession_paste_cancel(_session);
    [self updateStatus];
}

/* ---- the machine ---------------------------------------------------------------------------- */

- (void)togglePause:(id)sender
{
    (void)sender;
    zxsession_set_paused(_session, !zxsession_is_paused(_session));
    [self updateStatus];
}

/* The model: the setting, then a power cycle. */
- (void)selectModel:(NSMenuItem *)item
{
    zxsession_set_int(_session, "machine", (int)item.tag);
    if ([self powerCycle])
        [self showToast:[NSString stringWithFormat:@"%@.", ZxNsstr(zx_machine_name((int)item.tag))]];
}

/* The card mode: the session power-cycles by itself. */
- (void)selectCardMode:(NSMenuItem *)item
{
    zxsession_set_card_mode(_session, (int)item.tag);
    [self afterRestart];
    [self showToast:[NSString stringWithFormat:@"%@: power-cycled.", ZxNsstr(zx_card_mode_name((int)item.tag))]];
}

/* A press of the card's button from the menu: a tap. */
- (void)cardButtonItem:(id)sender
{
    (void)sender;
    zxsession_card_button(_session, 1);
    zxsession *s = _session;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(CARD_TAP_SECONDS * NSEC_PER_SEC)),
                   dispatch_get_main_queue(), ^{
        if (self->_session == s) zxsession_card_button(s, 0);
    });
}

- (void)toggleCardSetting:(NSMenuItem *)item
{
    const unsigned mask = (unsigned)item.tag;
    if (zxsession_card_settings(_session) & mask) zxsession_card_set_settings(_session, 0, mask);
    else zxsession_card_set_settings(_session, mask, 0);
}

- (void)resetItem:(id)sender
{
    (void)sender;
    zxsession_reset(_session);
    [self showToast:@"Reset."];
    [self updateStatus];
}

- (void)powerCycleItem:(id)sender
{
    (void)sender;
    if ([self powerCycle]) [self showToast:@"Power cycled."];
}

- (void)setKeyMode:(int)mode
{
    zxsession_set_key_mode(_session, mode);
    [_settings refreshInput];
    [self updateStatus];
}

- (void)selectKeyMode:(NSMenuItem *)item { [self setKeyMode:(int)item.tag]; }

/* Items follow the machine's state: checks, radio marks and what can be done
 * now. */
- (BOOL)validateMenuItem:(NSMenuItem *)item
{
    const SEL a = [item action];
    const BOOL running = zxsession_is_running(_session);
    if (a == @selector(selectModel:)) {
        [item setState:([self currentMachine] == item.tag ? NSControlStateValueOn : NSControlStateValueOff)];
        return running;
    }
    if (a == @selector(selectCardMode:)) {
        [item setState:(zxsession_card_mode(_session) == item.tag ? NSControlStateValueOn : NSControlStateValueOff)];
        return running;
    }
    if (a == @selector(cardButtonItem:)) return running && zxsession_card_mode(_session) != ZX_CARD_OFF;
    if (a == @selector(toggleCardSetting:)) {
        [item setState:((zxsession_card_settings(_session) & (unsigned)item.tag) ? NSControlStateValueOn : NSControlStateValueOff)];
        return running && zxsession_card_mode(_session) != ZX_CARD_OFF;
    }
    if (a == @selector(resetItem:) || a == @selector(powerCycleItem:) || a == @selector(restartFujiNet:) ||
        a == @selector(saveSnapshot:))
        return running;
    if (a == @selector(togglePause:)) {
        [item setState:(zxsession_is_paused(_session) ? NSControlStateValueOn : NSControlStateValueOff)];
        return running;
    }
    if (a == @selector(selectKeyMode:)) {
        [item setState:(zxsession_key_mode(_session) == item.tag ? NSControlStateValueOn : NSControlStateValueOff)];
        return YES;
    }
    if (a == @selector(selectBorder:)) {
        int border = zxsession_get_int(_session, "border", ZX_BORDER_FULL);
        if (border < 0 || border >= ZX_BORDER_COUNT) border = ZX_BORDER_FULL;
        [item setState:(border == item.tag ? NSControlStateValueOn : NSControlStateValueOff)];
        return YES;
    }
    if (a == @selector(copy:) || a == @selector(paste:)) return running;
    if (a == @selector(cancelPaste:)) return zxsession_paste_pending(_session) > 0;
    if (a == @selector(tapeInsert:)) return running;
    if (a == @selector(tapePlay:) || a == @selector(tapeRewind:) || a == @selector(tapeEject:)) {
        zx_tape_state t;
        memset(&t, 0, sizeof t);
        if (running) zxsession_tape_state(_session, &t);
        if (a == @selector(tapePlay:)) [item setTitle:(t.playing ? @"Stop" : @"Play")];
        return running && t.loaded;
    }
    if (a == @selector(diskInsert:)) return running && zx_machine_has_disk([self currentMachine]);
    if (a == @selector(diskEject:))
        return running && zx_machine_has_disk([self currentMachine]) &&
               zxsession_disk_loaded(_session, 0, NULL, 0);
    return YES;
}

- (void)toggleControllers:(id)sender { (void)sender; [_controllers toggle]; }
- (void)toggleKeyboard:(id)sender { (void)sender; [_keyboard toggle]; }
- (void)toggleDebugger:(id)sender { (void)sender; [ZxDebuggerWindow toggleForSession:_session]; }

/* The border: live (the next frame shows it) and kept as "border". */
- (void)setBorder:(int)border
{
    zxsession_set_border(_session, border);
    [self applyDisplayShape];
    [_settings refreshDisplay];
}

- (void)selectBorder:(NSMenuItem *)item { [self setBorder:(int)item.tag]; }

/* aspect 0: the TV's shape (the default); 1: square dots. */
- (void)setAspect:(int)aspect
{
    zxsession_set_int(_session, "aspect", aspect);
    [self applyDisplayShape];
    [_aspectItem setState:(aspect == 0 ? NSControlStateValueOn : NSControlStateValueOff)];
    [_settings refreshDisplay];
}

- (void)setSmooth:(BOOL)on
{
    zxsession_set_int(_session, "smooth", on ? 1 : 0);
    [_display setSmooth:on];
    [_smoothItem setState:(on ? NSControlStateValueOn : NSControlStateValueOff)];
    [_settings refreshDisplay];
}

- (void)toggleAspect:(id)sender
{
    (void)sender;
    [self setAspect:zxsession_get_int(_session, "aspect", 0) == 0 ? 1 : 0];
}

- (void)toggleSmooth:(id)sender
{
    (void)sender;
    [self setSmooth:zxsession_get_int(_session, "smooth", 0) == 0];
}

/* ---- settings ------------------------------------------------------------------------------- */

- (void)showSettings:(id)sender
{
    (void)sender;
    if (!_settings) {
        __weak ZxAppDelegate *weakSelf = self;
        _settings = [[ZxSettingsWindow alloc] initWithSession:_session];
        _settings.onDisplay = ^{ [weakSelf settingsPicture]; };
        _settings.onInput = ^{ [weakSelf refreshControllers]; };
        _settings.onControls = ^(BOOL open) { [weakSelf controls:open]; };
        _settings.onKeyMode = ^(int mode) { [weakSelf setKeyMode:mode]; };
        _settings.onWebUI = ^{ [weakSelf openWebUI:nil]; };
        _settings.onRestart = ^{ [weakSelf settingsClosed:YES]; };
        _settings.onClose = ^{ [weakSelf settingsClosed:NO]; };
    }
    [_settings show];
}

/* The picture was changed there: the display and the View menu follow. */
- (void)settingsPicture
{
    [self setBorder:zxsession_get_int(_session, "border", ZX_BORDER_FULL)];
    [self setAspect:zxsession_get_int(_session, "aspect", 0)];
    [self setSmooth:zxsession_get_int(_session, "smooth", 0) != 0];
}

- (void)refreshControllers { [_controllers refresh]; }

/* The Settings window's Open Controllers and Reset Controls. */
- (void)controls:(BOOL)open
{
    if (open) {
        if (![_controllers isVisible]) [_controllers toggle];
        return;
    }
    [_controllers refresh];
    [_keyboard refresh];
    [self showToast:@"Default controls restored"];
}

/* ONE power cycle for every machine option changed while the window was
 * open (zxsession_restart: it tells a power cycle from a full restart). */
- (void)settingsClosed:(BOOL)needsRestart
{
    if (_terminating) return;
    if (needsRestart && [self powerCycle])
        [self showToast:@"Preferences applied: the Spectrum was power-cycled."];
    [_controllers refresh];
    [_keyboard refresh];
    [self updateStatus];
}

/* ---- FujiNet -------------------------------------------------------------------------------- */

/* There is no separate FujiNet restart in the session: zxsession_restart
 * power-cycles the machine, and does a full restart of FujiNet too when its
 * settings changed. */
- (void)restartFujiNet:(id)sender
{
    (void)sender;
    if ([self powerCycle]) [self showToast:@"FujiNet restarted."];
}

- (void)refreshLog:(NSTimer *)timer
{
    (void)timer;
    static char buf[128 * 1024];
    const int n = zxsession_fujinet_copy_log(_session, buf, sizeof buf);
    NSString *text = nil;
    if (n > 0) {
        /* UTF-8, or failing that Latin-1: one stray byte must not blank it */
        text = [[NSString alloc] initWithBytes:buf length:(NSUInteger)n encoding:NSUTF8StringEncoding];
        if (!text) text = [[NSString alloc] initWithBytes:buf length:(NSUInteger)n encoding:NSISOLatin1StringEncoding];
    }
    NSString *shown = text ?: @"(no FujiNet output yet)";
    /* nothing new: leave the text, and the reader's place in it, alone */
    if ([_logView.string isEqualToString:shown]) return;
    NSScrollView *scroll = (NSScrollView *)_logView.enclosingScrollView;
    const BOOL atEnd = !scroll || (NSMaxY(scroll.contentView.documentVisibleRect) >=
                                   NSMaxY(((NSView *)scroll.documentView).frame) - 4.0);
    [_logView setString:shown];
    if (atEnd) [_logView scrollRangeToVisible:NSMakeRange(_logView.string.length, 0)];
}

/* Running while the log window can be seen; one refresh when it starts. */
- (void)updateLogTimer
{
    const BOOL want = [self windowCanBeSeen:_logWindow];
    if (want && !_logTimer) {
        _logTimer = [NSTimer scheduledTimerWithTimeInterval:1.0 target:self
                                                   selector:@selector(refreshLog:) userInfo:nil repeats:YES];
        _logTimer.tolerance = 0.5;
        [self refreshLog:nil];
    } else if (!want && _logTimer) {
        [_logTimer invalidate];
        _logTimer = nil;
    }
}

- (void)windowWillClose:(NSNotification *)note
{
    if (note.object == _logWindow) {
        [_logTimer invalidate];
        _logTimer = nil;
    } else if (note.object == _window) {
        /* the machine's window is the app: with the debugger or Preferences
         * still open, "the last window closed" would never come */
        dispatch_async(dispatch_get_main_queue(), ^{ [NSApp terminate:nil]; });
    }
}

- (void)showFujiNetLog:(id)sender
{
    (void)sender;
    if (zxsession_fujinet_external(_session)) {
        [self alert:@"FujiNet is external" text:@"Its console output is in the process that is running it."];
        return;
    }
    if (_logWindow) {
        [_logWindow makeKeyAndOrderFront:nil];
        [self refreshLog:nil];
        [self updateLogTimer];
        return;
    }

    NSScrollView *scroll = [[NSScrollView alloc] initWithFrame:NSMakeRect(0, 36, 860, 564)];
    scroll.hasVerticalScroller = YES;
    scroll.autohidesScrollers = NO;
    scroll.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;

    _logView = [[NSTextView alloc] initWithFrame:scroll.bounds];
    _logView.editable = NO;
    _logView.richText = NO;
    _logView.font = [NSFont monospacedSystemFontOfSize:11 weight:NSFontWeightRegular];
    _logView.autoresizingMask = NSViewWidthSizable;
    scroll.documentView = _logView;

    _logWindow = [[NSWindow alloc]
        initWithContentRect:NSMakeRect(0, 0, 860, 600)
                  styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                            NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
                    backing:NSBackingStoreBuffered
                      defer:NO];
    _logWindow.title = @"FujiNet Console Log";
    _logWindow.releasedWhenClosed = NO;
    _logWindow.delegate = self;
    {
        /* the log over a strip with the Help button */
        NSView *box = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 860, 600)];
        NSButton *help = ZxHelpButton(@"fujilog");
        [help setFrameOrigin:NSMakePoint(10, 6)];
        help.autoresizingMask = NSViewMaxXMargin | NSViewMaxYMargin;
        [box addSubview:scroll];
        [box addSubview:help];
        _logWindow.contentView = box;
    }
    ZxSetHelpContext(_logWindow, @"fujilog");
    [_logWindow center];

    [self refreshLog:nil];
    [_logWindow makeKeyAndOrderFront:nil];
    [self updateLogTimer];
}

/* For the window in front: Preferences' page, the debugger's tab ... */
- (void)openHelp:(id)sender
{
    (void)sender;
    NSWindow *w = [NSApp keyWindow];
    [[ZxHelpWindow shared] showFor:(w ? w : _window)];
}

- (void)openWebUI:(id)sender
{
    (void)sender;
    if (zxsession_fujinet_external(_session)) {
        [self alert:@"FujiNet is external" text:@"Use the web UI of the FujiNet instance this app dials."];
        return;
    }
    if (!zxsession_fujinet_running(_session)) {
        [self alert:@"FujiNet is not running" text:nil];
        return;
    }
    [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:ZxNsstr(zxsession_fujinet_webui_url(_session))]];
}
@end
