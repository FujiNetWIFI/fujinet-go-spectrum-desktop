/*
 * ZxControllersWindow -- the AppKit Controllers and Keyboard panels.
 *
 * Controllers: the strip of the selected model's own case (its badge, the
 * rainbow flash, the +2's datacorder, the +3's drive, RESET and POWER, the
 * FujiNet card's FujiNet | SpectraNet switch and its NMI button) over the two
 * Competition Pro joysticks, each under the socket it is plugged into with a
 * combo box for its interface; the gamepads and the joystick each drives; and
 * Map mode. Keyboard: the model's keyboard (the rubber 48K, the Plus, the +2's
 * grey Amstrad, the +2A/+3's black) with every legend of its keys.
 *
 * Both are drawn from the session's layouts (zxsession_controls_layout,
 * zxsession_keyboard_layout) with NSBezierPath, so every frontend shows the
 * same machine; one custom-drawn view (ZxConsoleView) paints the skin and
 * takes the mouse. The layout, the hit tests (zxsession_controls_hit,
 * zxsession_keyboard_hit) and the stick maths (zxsession_stick_from_vector)
 * are the core's. Parts the machine sees held -- host keyboard, gamepads and
 * the mouse -- are filled with the accent, so the panels double as an input
 * tester.
 *
 * Mouse: a press on a key (zxsession_keycap_press: both its targets), an
 * arrow or a fire button holds it until the button is released
 * (zxsession_pointer_press); a drag from a stick's plate is the joystick,
 * eight ways (zxsession_pointer_joy); RESET, POWER, the switch and the NMI
 * button are system actions the app does (the NMI one held while the mouse
 * is). The pointer is its own input source, so the panel lets go of
 * everything it holds when it is hidden, rebuilt or loses key status. Keys
 * typed with the panel key go to the Spectrum as in the main window; no view
 * here takes the keyboard, so the panel itself is the first responder.
 *
 * FIXED SIZE: an NSPanel without a resize mask, sized from its contents. Only
 * a rebuild resizes it; the top edge stays put. Hidden at start, ordered out
 * rather than closed, so its position survives. The 30 Hz poll runs only
 * while the panel can be seen.
 *
 * MAP MODE: Map arms a two-step rebind -- click a part on the picture or
 * choose one from the list (the joysticks and the system actions in
 * Controllers, the 40 keys in Keyboard), then press a key or a gamepad
 * button; the next one is bound and whatever held it is told so in the status
 * line. Esc cancels the pick; Clear unbinds the picked control; typed keys are
 * not typed while Map is armed. Rebinding steals the key from its old target.
 *
 * Written to the family's AppKit pattern; built and verified on CI only (no
 * Apple toolchain here).
 *
 * Copyright (C) 2026 Thomas Cherryhomes
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#import "ControllersWindow.h"

#import "../KeyForward.h"
#import "../help/HelpWindow.h"

#include <math.h>
#include <string.h>

#define UNIT_CTL    34.0    /* points per layout unit (a key's pitch), Controllers */
#define UNIT_KBD    40.0    /* ... and Keyboard (the Spectrum+/128 keys are stacked: bigger) */
#define UNIT_KBD_PLUS 46.0
#define MARGIN      14.0
#define MAX_CTL     128     /* room for the core's controls and keycaps */
#define TITLE_H     18.0
#define ROW_H       26.0
#define EFF_W      130.0
#define POPUP_W    120.0
#define BTN_H       28.0
#define COMBO_H     30.0    /* the joystick interface row under the layout */
#define MIN_PANEL_W 640.0
#define MAX_PAD_ROWS 3
#define SLOW_TICKS   8      /* the 30 Hz tick's 250 ms part */

static NSString *ZxNsstr(const char *s)
{
    NSString *r = s ? [NSString stringWithUTF8String:s] : nil;
    return r ? r : @"";
}

static NSString *ZxKeyName(uint32_t keysym)
{
    char name[48];
    name[0] = '\0';
    if (keysym) zxsession_keysym_name(keysym, name, (int)sizeof name);
    return ZxNsstr(name);
}

static NSColor *ZxRgb(uint32_t v)
{
    return [NSColor colorWithSRGBRed:((v >> 16) & 0xff) / 255.0
                               green:((v >> 8) & 0xff) / 255.0
                                blue:(v & 0xff) / 255.0
                               alpha:1.0];
}

static NSColor *ZxRgba(uint32_t v, CGFloat alpha)
{
    return [NSColor colorWithSRGBRed:((v >> 16) & 0xff) / 255.0
                               green:((v >> 8) & 0xff) / 255.0
                                blue:(v & 0xff) / 255.0
                               alpha:alpha];
}

/* A colour a part of the way (0..1) toward another. */
static NSColor *ZxMix(uint32_t a, uint32_t b, double t)
{
    const double ar = ((a >> 16) & 0xff), ag = ((a >> 8) & 0xff), ab = (a & 0xff);
    const double br = ((b >> 16) & 0xff), bg = ((b >> 8) & 0xff), bb = (b & 0xff);
    return [NSColor colorWithSRGBRed:(ar + (br - ar) * t) / 255.0
                               green:(ag + (bg - ag) * t) / 255.0
                                blue:(ab + (bb - ab) * t) / 255.0
                               alpha:1.0];
}

/* How light a colour is, 0..1. */
static double ZxLuma(uint32_t v)
{
    return (0.299 * ((v >> 16) & 0xff) + 0.587 * ((v >> 8) & 0xff) + 0.114 * (v & 0xff)) / 255.0;
}

/* Lines of text in r, aligned as asked, the font shrunk (to minSize) until
 * they fit the width and the height; centred vertically. */
static void ZxDrawAligned(NSString *text, NSRect r, CGFloat size, CGFloat minSize, NSFontWeight weight,
                          NSColor *ink, CGFloat kern, NSTextAlignment align)
{
    if (![text length] || r.size.width <= 0 || r.size.height <= 0) return;
    NSArray<NSString *> *lines = [text componentsSeparatedByString:@"\n"];
    const CGFloat nlines = (CGFloat)[lines count];
    NSMutableParagraphStyle *para = [[NSMutableParagraphStyle alloc] init];
    para.alignment = align;
    para.lineBreakMode = NSLineBreakByClipping;
    NSDictionary *attrs = nil;
    CGFloat lineH = 0;
    for (;;) {
        NSFont *font = [NSFont systemFontOfSize:size weight:weight];
        attrs = @{ NSFontAttributeName: font,
                   NSParagraphStyleAttributeName: para,
                   NSKernAttributeName: @(kern),
                   NSForegroundColorAttributeName: ink };
        CGFloat w = 0;
        lineH = 0;
        for (NSString *l in lines) {
            const NSSize s = [l sizeWithAttributes:attrs];
            if (s.width > w) w = s.width;
            if (s.height > lineH) lineH = s.height;
        }
        if ((w <= r.size.width && lineH * nlines <= r.size.height + 2) || size <= minSize) break;
        size -= 0.5;
    }
    CGFloat y = r.origin.y + floor((r.size.height - lineH * nlines) / 2);
    for (NSString *l in lines) {
        [l drawInRect:NSMakeRect(r.origin.x, y, r.size.width, lineH) withAttributes:attrs];
        y += lineH;
    }
}

/* Centred, shrunk to 5 pt at the least. */
static void ZxDrawFitted(NSString *text, NSRect r, CGFloat size, NSFontWeight weight, NSColor *ink,
                         CGFloat kern)
{
    ZxDrawAligned(text, r, size, 5, weight, ink, kern, NSTextAlignmentCenter);
}

/* An arrow head in r, pointing the way act says (1 << ZX_JOY_*). */
static NSBezierPath *ZxArrowPath(NSRect r, unsigned act)
{
    const CGFloat cx = NSMidX(r), cy = NSMidY(r);
    const CGFloat s = fmin(r.size.width, r.size.height) * 0.34;
    NSBezierPath *p = [NSBezierPath bezierPath];
    if (act & (1u << ZX_JOY_UP)) {
        [p moveToPoint:NSMakePoint(cx, cy - s)];
        [p lineToPoint:NSMakePoint(cx + s, cy + s)];
        [p lineToPoint:NSMakePoint(cx - s, cy + s)];
    } else if (act & (1u << ZX_JOY_DOWN)) {
        [p moveToPoint:NSMakePoint(cx, cy + s)];
        [p lineToPoint:NSMakePoint(cx + s, cy - s)];
        [p lineToPoint:NSMakePoint(cx - s, cy - s)];
    } else if (act & (1u << ZX_JOY_LEFT)) {
        [p moveToPoint:NSMakePoint(cx - s, cy)];
        [p lineToPoint:NSMakePoint(cx + s, cy - s)];
        [p lineToPoint:NSMakePoint(cx + s, cy + s)];
    } else {
        [p moveToPoint:NSMakePoint(cx + s, cy)];
        [p lineToPoint:NSMakePoint(cx - s, cy - s)];
        [p lineToPoint:NSMakePoint(cx - s, cy + s)];
    }
    [p closePath];
    return p;
}

/* A soft highlight along the top of a shape: strips of white, fading. */
static void ZxTopSheen(NSBezierPath *clip, NSRect r, CGFloat fraction, CGFloat alpha)
{
    [NSGraphicsContext saveGraphicsState];
    [clip addClip];
    const int steps = 10;
    const CGFloat h = r.size.height * fraction / steps;
    for (int i = 0; i < steps; i++) {
        [ZxRgba(0xFFFFFF, alpha * (1.0 - (double)i / steps)) setFill];
        NSRectFillUsingOperation(NSMakeRect(r.origin.x, r.origin.y + i * h, r.size.width, h + 0.5),
                                 NSCompositingOperationSourceOver);
    }
    [NSGraphicsContext restoreGraphicsState];
}

/* A legend with its ink: the style's colour for it (zx_ink_rgb); the two chip
 * inks put the letters on a small black or white chip. */
static void ZxDrawInk(NSString *text, NSRect r, CGFloat size, CGFloat minSize, NSFontWeight weight,
                      int style, int ink, NSTextAlignment align)
{
    if (![text length]) return;
    const uint32_t rgb = zx_ink_rgb(style, ink);
    if (ink == ZX_INK_BLACK_ON_WHITE || ink == ZX_INK_WHITE_ON_BLACK) {
        const CGFloat w = fmin(r.size.width, (CGFloat)[text length] * size * 0.62 + 6);
        const NSRect chip = NSMakeRect(NSMidX(r) - w / 2, r.origin.y + 0.5, w, r.size.height - 1);
        [ZxRgb(ink == ZX_INK_WHITE_ON_BLACK ? 0x050505 : 0xF2F2F2) setFill];
        [[NSBezierPath bezierPathWithRoundedRect:chip xRadius:2 yRadius:2] fill];
    }
    ZxDrawAligned(text, r, size, minSize, weight, ZxRgb(rgb), 0, align);
}

/* ---- views --------------------------------------------------------------------- */

/* Laid out from the top, like the other frontends' panels. */
@interface ZxFlippedView : NSView
@end

@implementation ZxFlippedView
- (BOOL)isFlipped { return YES; }
@end

/* Keys typed with the panel key go to its owner. */
@class ZxControllersWindow;
@interface ZxControllersPanel : NSPanel
@property (nonatomic, weak) ZxControllersWindow *owner;
@end

@interface ZxControllersWindow () <NSWindowDelegate>
- (void)mapPick:(int)target;
- (NSString *)legendForTarget:(int)target;
- (void)panelKeyDown:(NSEvent *)e;
- (void)panelKeyUp:(NSEvent *)e;
- (void)panelFlagsChanged:(NSEvent *)e;
- (void)sysaction:(int)sa down:(BOOL)down;
@end

/* The skin: the case strip and the joysticks, or the keyboard. Everything on
 * it is drawn here and hit-tested by the core. */
@interface ZxConsoleView : ZxFlippedView
@property (nonatomic) zxsession *session;
@property (nonatomic, weak) ZxControllersWindow *owner;
@property (nonatomic) BOOL keyboard;         /* the Keyboard panel, not the Controllers */
@property (nonatomic) BOOL mapping;          /* Map armed: bindings shown, nothing lit */
@property (nonatomic) int mapTarget;         /* the part waiting for a key, or -1 */
@property (nonatomic) BOOL showKeys;         /* the bound host key as the small legend */
@property (nonatomic, readonly) NSSize contentSize;
- (void)configureForMachine:(int)machine;
/* The layout for the current port types (a combo box changed one). */
- (void)reloadLayout;
/* The rectangle of the part drawing `kind` for `port` (view points). */
- (BOOL)joystickExtent:(int)port socket:(NSRect *)socket bottom:(CGFloat *)bottom;
/* Reads what the machine sees held; redraws when anything changed. */
- (void)poll;
/* Lets go of everything the pointer holds. */
- (void)letGo;
@end

@implementation ZxConsoleView {
    int _machine;
    int _style;                      /* zx_keyboard_style (Keyboard) */
    const zx_control *_ctl;
    const zx_keycap *_caps;
    const zx_kbd_part *_parts;
    int _nparts;
    int _n;
    float _lw, _lh;
    NSSize _size;
    BOOL _lit[MAX_CTL];
    unsigned _dirs[ZX_PLAYERS];      /* each stick's held directions */
    int _mode;                       /* the card's mode, for the switch */

    /* the mouse */
    int _downIdx;                /* the part pressed, or -1 */
    int _downTarget;             /* the target the pointer holds down, or -1 */
    int _downPort;               /* the stick being dragged, or -1 */
    int _downSysact;             /* the system action the mouse holds, or -1 */
    unsigned _downMask;
}

- (instancetype)initWithFrame:(NSRect)frame
{
    self = [super initWithFrame:frame];
    if (!self) return nil;
    _downIdx = -1;
    _downTarget = -1;
    _downPort = -1;
    _downSysact = -1;
    _mapTarget = -1;
    return self;
}

- (BOOL)isOpaque { return NO; }
- (BOOL)acceptsFirstMouse:(NSEvent *)e { (void)e; return YES; }
- (BOOL)mouseDownCanMoveWindow { return NO; }

- (NSSize)contentSize { return _size; }

- (double)ku { return _style == ZX_KBD_PLUS ? UNIT_KBD_PLUS : UNIT_KBD; }

- (void)reloadLayout
{
    if (self.keyboard) {
        _style = zx_keyboard_style_for(_machine);
        _caps = zxsession_keyboard_layout(_style, &_n, &_lw, &_lh);
        _parts = zxsession_keyboard_parts(_style, &_nparts);
        if (!_caps) _n = 0;
        if (!_parts) _nparts = 0;
        _size = NSMakeSize(ceil(_lw * [self ku]) + 2 * MARGIN, ceil(_lh * [self ku]) + 2 * MARGIN);
    } else {
        _ctl = zxsession_controls_layout(_session, _machine, &_n, &_lw, &_lh);
        if (!_ctl) _n = 0;
        _size = NSMakeSize(ceil(_lw * UNIT_CTL) + 2 * MARGIN, ceil(_lh * UNIT_CTL) + 2 * MARGIN + COMBO_H);
    }
    if (_n > MAX_CTL) _n = MAX_CTL;
    memset(_lit, 0, sizeof _lit);
    memset(_dirs, 0, sizeof _dirs);
    [self setNeedsDisplay:YES];
}

- (void)configureForMachine:(int)machine
{
    _machine = machine;
    _mode = zxsession_card_mode(_session);
    [self reloadLayout];
}

/* ---- geometry ------------------------------------------------------------------ */

- (NSRect)rectOf:(const zx_control *)c
{
    const double u = UNIT_CTL;
    return NSMakeRect(MARGIN + c->x * u, MARGIN + c->y * u, c->w * u, c->h * u);
}

- (NSRect)rectOfCap:(const zx_keycap *)c
{
    const double u = [self ku];
    return NSMakeRect(MARGIN + c->x * u, MARGIN + c->y * u, c->w * u, c->h * u);
}

/* The STICK of a joystick: its centre and its radius, in view points. */
- (BOOL)stickOfPort:(int)port centre:(NSPoint *)centre radius:(CGFloat *)radius
{
    for (int i = 0; i < _n; i++) {
        const zx_control *c = &_ctl[i];
        if (c->kind != ZX_CTL_STICK || c->port != port) continue;
        const NSRect r = [self rectOf:c];
        *centre = NSMakePoint(NSMidX(r), NSMidY(r));
        *radius = r.size.width / 2;
        return YES;
    }
    return NO;
}

/* A joystick's socket label rectangle and the bottom of its base: where the
 * window puts the interface combo box. */
- (BOOL)joystickExtent:(int)port socket:(NSRect *)socket bottom:(CGFloat *)bottom
{
    if (self.keyboard) return NO;
    BOOL found = NO;
    CGFloat low = 0;
    for (int i = 0; i < _n; i++) {
        const zx_control *c = &_ctl[i];
        if (c->port != port) continue;
        const NSRect r = [self rectOf:c];
        if (c->kind == ZX_CTL_SOCKET) {
            *socket = r;
            found = YES;
        }
        if (NSMaxY(r) > low) low = NSMaxY(r);
    }
    *bottom = low;
    return found;
}

/* ---- the held state --------------------------------------------------------------- */

- (BOOL)heldTarget:(int)t
{
    return t >= 0 && zxsession_target_held(_session, t) != 0;
}

- (void)poll
{
    BOOL dirty = NO;
    unsigned dirs[ZX_PLAYERS] = { 0, 0 };
    for (int i = 0; i < _n; i++) {
        BOOL on = NO;
        if (self.keyboard) {
            const zx_keycap *k = &_caps[i];
            if (!self.mapping) {
                on = [self heldTarget:k->target];
                if (on && k->target2 >= 0) on = [self heldTarget:k->target2];
                if (k->target < 0 && k->target2 >= 0) on = [self heldTarget:k->target2];
            }
        } else {
            const zx_control *c = &_ctl[i];
            switch (c->kind) {
            case ZX_CTL_JOY_DIR:
            case ZX_CTL_JOY_FIRE:
                on = !self.mapping && [self heldTarget:c->target];
                break;
            case ZX_CTL_BUTTON:
            case ZX_CTL_MODE_SWITCH:
            case ZX_CTL_CARD_BUTTON:
                on = !self.mapping && i == _downIdx;
                break;
            default:
                break;
            }
            if (on && c->kind == ZX_CTL_JOY_DIR && c->port >= 0 && c->port < ZX_PLAYERS)
                dirs[c->port] |= c->act_mask;
        }
        if (on != _lit[i]) {
            _lit[i] = on;
            dirty = YES;
        }
    }
    if (self.keyboard) {
        /* the two halves of the L-shaped ENTER light together */
        for (int i = 0; i < _n; i++) {
            const int j = _caps[i].join;
            if (j >= 0 && j < _n && _lit[i] != _lit[j]) {
                _lit[i] = _lit[j] = _lit[i] || _lit[j];
                dirty = YES;
            }
        }
    }
    for (int p = 0; p < ZX_PLAYERS; p++) {
        if (dirs[p] != _dirs[p]) {
            _dirs[p] = dirs[p];
            dirty = YES;
        }
    }
    const int mode = zxsession_card_mode(_session);
    if (mode != _mode) {
        _mode = mode;
        dirty = YES;
    }
    if (dirty) [self setNeedsDisplay:YES];
}

/* ---- drawing: shared -------------------------------------------------------------------- */

- (BOOL)selectedTarget:(int)target
{
    return self.mapping && target >= 0 && target == self.mapTarget;
}

/* The case and its colours for a model. */
- (void)caseColours:(uint32_t *)body edge:(uint32_t *)edge text:(uint32_t *)text
{
    zx_case_colours(_machine, body, edge, text);
}

/* ---- drawing: the Controllers ---------------------------------------------------------- */

- (void)drawRainbow:(NSRect)r
{
    static const uint32_t col[4] = { ZX_SKIN_RAINBOW_RED, ZX_SKIN_RAINBOW_YELLOW, ZX_SKIN_RAINBOW_GREEN,
                                     ZX_SKIN_RAINBOW_CYAN };
    const CGFloat h = r.size.height;
    const CGFloat t = fmax((r.size.width - h) / 4.0, 1.0);
    [NSGraphicsContext saveGraphicsState];
    NSRectClip(r);
    for (int i = 0; i < 4; i++) {
        /* a stripe leaning like "/": its top shifted right by the height */
        const CGFloat x0 = r.origin.x + i * t;
        NSBezierPath *p = [NSBezierPath bezierPath];
        [p moveToPoint:NSMakePoint(x0 + h, r.origin.y)];
        [p lineToPoint:NSMakePoint(x0 + t + h, r.origin.y)];
        [p lineToPoint:NSMakePoint(x0 + t, NSMaxY(r))];
        [p lineToPoint:NSMakePoint(x0, NSMaxY(r))];
        [p closePath];
        [ZxRgb(col[i]) setFill];
        [p fill];
    }
    [NSGraphicsContext restoreGraphicsState];
}

- (void)drawGrille:(NSRect)r
{
    NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:r xRadius:3 yRadius:3];
    [ZxRgb(0x2C2C30) setFill];
    [p fill];
    const int bars = (int)floor(r.size.width / 7.0);
    const CGFloat pitch = r.size.width / (CGFloat)(bars > 1 ? bars : 1);
    for (int i = 0; i < bars; i++) {
        [ZxRgb(0x0A0A0C) setFill];
        NSRectFill(NSMakeRect(r.origin.x + i * pitch + pitch * 0.25, r.origin.y + 3, pitch * 0.5, r.size.height - 6));
    }
}

- (void)drawTape:(NSRect)r
{
    NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:r xRadius:4 yRadius:4];
    [ZxRgb(0x24242A) setFill];
    [p fill];
    [ZxRgb(0x3C3C44) setStroke];
    p.lineWidth = 1;
    [p stroke];
    /* the cassette's window with its two spools */
    const NSRect win = NSMakeRect(r.origin.x + r.size.width * 0.16, r.origin.y + r.size.height * 0.10,
                                  r.size.width * 0.68, r.size.height * 0.50);
    NSBezierPath *wp = [NSBezierPath bezierPathWithRoundedRect:win xRadius:4 yRadius:4];
    [ZxRgb(0x4A4E56) setFill];
    [wp fill];
    const CGFloat sr = win.size.height * 0.36;
    for (int i = 0; i < 2; i++) {
        const NSPoint c = NSMakePoint(win.origin.x + win.size.width * (i == 0 ? 0.27 : 0.73), NSMidY(win));
        [ZxRgb(0xD8D8DC) setFill];
        [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(c.x - sr, c.y - sr, 2 * sr, 2 * sr)] fill];
        [ZxRgb(0x24242A) setFill];
        [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(c.x - sr * 0.45, c.y - sr * 0.45, sr * 0.9, sr * 0.9)] fill];
    }
    /* the piano keys along the bottom */
    const int keys = 5;
    const CGFloat kw = (r.size.width - 12) / keys;
    for (int i = 0; i < keys; i++) {
        const NSRect k = NSMakeRect(r.origin.x + 6 + i * kw + 1, r.origin.y + r.size.height * 0.68, kw - 2,
                                    r.size.height * 0.24);
        [ZxRgb(0xB8BAC0) setFill];
        [[NSBezierPath bezierPathWithRoundedRect:k xRadius:1.5 yRadius:1.5] fill];
    }
}

- (void)drawDrive:(NSRect)r
{
    NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:r xRadius:3 yRadius:3];
    [ZxRgb(0x2A2A2F) setFill];
    [p fill];
    [ZxRgb(0x44444C) setStroke];
    p.lineWidth = 1;
    [p stroke];
    /* the disk slot, the eject button and the light */
    [ZxRgb(0x050506) setFill];
    NSRectFill(NSMakeRect(r.origin.x + 8, r.origin.y + r.size.height * 0.30, r.size.width * 0.70, 3.5));
    [ZxRgb(0x9A9CA2) setFill];
    [[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(NSMaxX(r) - 24, r.origin.y + r.size.height * 0.58, 16, 8)
                                      xRadius:2 yRadius:2] fill];
    [ZxRgb(0x3E9C35) setFill];
    [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(r.origin.x + 10, r.origin.y + r.size.height * 0.62, 5, 5)] fill];
}

/* RESET and POWER: small plastic buttons, the label on them. */
- (void)drawButton:(const zx_control *)c lit:(BOOL)lit text:(uint32_t)text caseBody:(uint32_t)body
{
    NSColor *accent = ZxRgb(ZXSESSION_ACCENT_RGB);
    const NSRect r = [self rectOf:c];
    const BOOL on = lit || [self selectedTarget:c->target];
    NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(r, 0.5, 0.5) xRadius:4 yRadius:4];
    const uint32_t face = ZxLuma(body) > 0.4 ? 0x4A4C52 : 0x3A3A40;
    [(on ? accent : ZxRgb(face)) setFill];
    [p fill];
    if (!on) ZxTopSheen(p, r, 0.5, 0.18);
    [(on ? [NSColor whiteColor] : ZxMix(face, 0x000000, 0.5)) setStroke];
    p.lineWidth = on ? 2 : 1;
    [p stroke];
    NSString *label = ZxNsstr(c->label);
    if (self.mapping || self.showKeys) {
        NSString *key = [self.owner legendForTarget:c->target];
        if (key.length) label = key;
    }
    ZxDrawFitted(label, NSInsetRect(r, 2, 1), 9, NSFontWeightSemibold,
                 on ? ZxRgb(0x101820) : ZxRgb(0xEAEAEE), 0.4);
    (void)text;
}

/* The FujiNet | SpectraNet slide switch: a track with both names and a knob on
 * the one the card is in; dimmed with no card. */
- (void)drawSwitch:(const zx_control *)c lit:(BOOL)lit
{
    NSColor *accent = ZxRgb(ZXSESSION_ACCENT_RGB);
    const NSRect r = [self rectOf:c];
    const BOOL off = _mode == ZX_CARD_OFF;
    const BOOL selected = [self selectedTarget:c->target];
    NSBezierPath *track = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(r, 0.5, 0.5) xRadius:5 yRadius:5];
    [ZxRgb(0x1B1B1F) setFill];
    [track fill];
    [(selected ? accent : ZxRgb(0x56565E)) setStroke];
    track.lineWidth = selected ? 2 : 1;
    [track stroke];
    const CGFloat half = r.size.width / 2;
    const NSRect left = NSMakeRect(r.origin.x, r.origin.y, half, r.size.height);
    const NSRect right = NSMakeRect(r.origin.x + half, r.origin.y, half, r.size.height);
    const BOOL spectra = _mode == ZX_CARD_SPECTRANET;
    if (!off) {
        const NSRect knob = NSInsetRect(spectra ? right : left, 2, 2);
        NSBezierPath *kp = [NSBezierPath bezierPathWithRoundedRect:knob xRadius:4 yRadius:4];
        [(lit ? accent : ZxRgb(0x8A8E98)) setFill];
        [kp fill];
        ZxTopSheen(kp, knob, 0.5, 0.28);
    }
    NSColor *dim = ZxRgb(0x8C8C94);
    ZxDrawFitted(@"FujiNet", NSInsetRect(left, 3, 2), 9, NSFontWeightSemibold,
                 off ? ZxRgb(0x55555B) : (!spectra ? ZxRgb(0x0C1014) : dim), 0.2);
    ZxDrawFitted(@"SpectraNet", NSInsetRect(right, 3, 2), 9, NSFontWeightSemibold,
                 off ? ZxRgb(0x55555B) : (spectra ? ZxRgb(0x0C1014) : dim), 0.2);
}

/* The card's NMI button: round, red, held in the accent. */
- (void)drawCardButton:(const zx_control *)c lit:(BOOL)lit
{
    NSColor *accent = ZxRgb(ZXSESSION_ACCENT_RGB);
    const NSRect r = [self rectOf:c];
    const BOOL on = lit || [self selectedTarget:c->target];
    const BOOL off = _mode == ZX_CARD_OFF;
    NSBezierPath *outer = [NSBezierPath bezierPathWithOvalInRect:NSInsetRect(r, 0.5, 0.5)];
    [ZxRgb(0x3A0E10) setFill];
    [outer fill];
    NSBezierPath *face = [NSBezierPath bezierPathWithOvalInRect:NSInsetRect(r, 2.5, 2.5)];
    [(on ? accent : (off ? ZxRgb(0x5A4446) : ZxRgb(0xC2272D))) setFill];
    [face fill];
    if (!on && !off) {
        [ZxRgba(0xFFFFFF, 0.35) setFill];
        [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(r.origin.x + r.size.width * 0.28,
                                                           r.origin.y + r.size.height * 0.16,
                                                           r.size.width * 0.34, r.size.height * 0.2)] fill];
    }
    [(on ? [NSColor whiteColor] : ZxRgb(0x15151A)) setStroke];
    outer.lineWidth = on ? 2 : 1;
    [outer stroke];
    NSString *label = ZxNsstr(c->label);
    if (self.mapping || self.showKeys) {
        NSString *key = [self.owner legendForTarget:c->target];
        if (key.length) label = key;
    }
    ZxDrawFitted(label, NSInsetRect(r, 3, r.size.height * 0.28), 8, NSFontWeightBold,
                 on ? ZxRgb(0x101820) : [NSColor whiteColor], 0.3);
}

/* The width of a port's JOY_BASE: the unit the stick's parts are fractions of. */
- (CGFloat)baseWidthOfPort:(int)port
{
    for (int i = 0; i < _n; i++)
        if (_ctl[i].kind == ZX_CTL_JOY_BASE && _ctl[i].port == port) return [self rectOf:&_ctl[i]].size.width;
    return 7.6 * UNIT_CTL;
}

/* The Competition Pro's glossy black base: a rounded square with a lit rim. */
- (void)drawJoyBase:(const zx_control *)c
{
    const NSRect r = [self rectOf:c];
    const CGFloat rad = r.size.width * 0.11;
    NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:r xRadius:rad yRadius:rad];
    [ZxRgb(ZX_SKIN_STICK_BASE_RGB) setFill];
    [p fill];
    ZxTopSheen(p, r, 0.30, 0.13);
    [ZxRgb(ZX_SKIN_STICK_RIM_RGB) setStroke];
    p.lineWidth = 1.5;
    [p stroke];
}

/* The raised top plate with its drop edge, the black dome, the chrome shaft and
 * the red ball leaning the way the stick is held. */
- (void)drawStick:(const zx_control *)c
{
    const NSRect r = [self rectOf:c];
    const CGFloat cx = NSMidX(r), cy = NSMidY(r), W = [self baseWidthOfPort:c->port];
    NSBezierPath *plate = [NSBezierPath bezierPathWithRoundedRect:r xRadius:W * 0.02 yRadius:W * 0.02];
    [ZxRgb(ZX_SKIN_STICK_EDGE_RGB) setFill];
    [[NSBezierPath bezierPathWithRoundedRect:NSOffsetRect(r, 0, 1.5) xRadius:W * 0.02 yRadius:W * 0.02] fill];
    [ZxRgb(ZX_SKIN_STICK_TOP_RGB) setFill];
    [plate fill];
    [ZxRgb(ZX_SKIN_STICK_RIM_RGB) setStroke];
    plate.lineWidth = 1;
    [plate stroke];
    const unsigned d = (c->port >= 0 && c->port < ZX_PLAYERS) ? _dirs[c->port] : 0;
    const double dx = (double)((d >> ZX_JOY_RIGHT) & 1u) - (double)((d >> ZX_JOY_LEFT) & 1u);
    const double dy = (double)((d >> ZX_JOY_DOWN) & 1u) - (double)((d >> ZX_JOY_UP) & 1u);
    const double k = (dx != 0 && dy != 0) ? 0.7071 : 1.0;
    const CGFloat dr = ZX_STICK_DOME_R * W;
    [ZxRgb(ZX_SKIN_STICK_DOME_RGB) setFill];
    [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(cx - dr, cy - dr, 2 * dr, 2 * dr)] fill];
    /* the ball: above the dome's centre at rest, moved toward the held direction */
    const CGFloat br = ZX_STICK_BALL_R * W;
    const CGFloat bx = cx + dx * k * ZX_STICK_TRAVEL * W;
    const CGFloat by = cy - ZX_STICK_BALL_DY * W + dy * k * ZX_STICK_TRAVEL * W;
    /* the chrome shaft from the dome to the ball */
    NSBezierPath *shaft = [NSBezierPath bezierPath];
    shaft.lineWidth = br * 0.32;
    shaft.lineCapStyle = NSLineCapStyleRound;
    [shaft moveToPoint:NSMakePoint(cx, cy)];
    [shaft lineToPoint:NSMakePoint(bx, by)];
    [ZxRgb(ZX_SKIN_STICK_SHAFT_RGB) setStroke];
    [shaft stroke];
    [ZxRgb(ZX_SKIN_STICK_BALL_RGB) setFill];
    [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(bx - br, by - br, 2 * br, 2 * br)] fill];
    [ZxRgb(ZX_SKIN_STICK_HILITE_RGB) setFill];
    [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(bx - br * 0.62, by - br * 0.72, br * 0.6, br * 0.42)] fill];
}

- (void)drawArrow:(const zx_control *)c lit:(BOOL)lit
{
    NSColor *accent = ZxRgb(ZXSESSION_ACCENT_RGB);
    const NSRect r = [self rectOf:c];
    const BOOL on = lit || [self selectedTarget:c->target];
    if (on) {
        NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(r, 0.5, 0.5) xRadius:4 yRadius:4];
        [accent setFill];
        [p fill];
        [[NSColor whiteColor] setStroke];
        p.lineWidth = 1.5;
        [p stroke];
    }
    [(on ? ZxRgb(0x101820) : ZxRgb(0x8E8E96)) setFill];
    [ZxArrowPath(r, c->act_mask) fill];
    if (self.mapping || self.showKeys) {
        NSString *key = [self.owner legendForTarget:c->target];
        if (key.length)
            ZxDrawFitted(key, NSMakeRect(r.origin.x - 10, NSMaxY(r) + 1, r.size.width + 20, 10), 8,
                         NSFontWeightRegular, [NSColor secondaryLabelColor], 0);
    }
}

/* A fire button: the black barrel, the red ring at 0.78 of it, the cap at
 * 0.59 (darker while pressed). */
- (void)drawFire:(const zx_control *)c lit:(BOOL)lit
{
    const NSRect r = [self rectOf:c];
    const BOOL picked = [self selectedTarget:c->target];
    const CGFloat cx = NSMidX(r), cy = NSMidY(r), d = r.size.width;
    NSBezierPath *barrel = [NSBezierPath bezierPathWithOvalInRect:NSInsetRect(r, 0.5, 0.5)];
    [ZxRgb(ZX_SKIN_FIRE_BARREL_RGB) setFill];
    [barrel fill];
    [ZxRgb(ZX_SKIN_FIRE_RING_RGB) setFill];
    [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(cx - d * 0.39, cy - d * 0.39, d * 0.78, d * 0.78)] fill];
    [ZxRgb(0x0D0C0A) setFill];
    [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(cx - d * 0.34, cy - d * 0.34, d * 0.68, d * 0.68)] fill];
    [ZxRgb(lit ? ZX_SKIN_FIRE_DOWN_RGB : ZX_SKIN_FIRE_CAP_RGB) setFill];
    [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(cx - d * 0.295, cy - d * 0.295, d * 0.59, d * 0.59)] fill];
    if (!lit) {
        [ZxRgba(0xFFFFFF, 0.30) setFill];
        [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(cx - d * 0.18, cy - d * 0.24, d * 0.26, d * 0.14)] fill];
    }
    if (lit || picked) {
        [ZxRgb(ZXSESSION_ACCENT_RGB) setStroke];
        barrel.lineWidth = 2.5;
        [barrel stroke];
    }
    if (self.mapping || self.showKeys) {
        NSString *key = [self.owner legendForTarget:c->target];
        if (key.length)
            ZxDrawFitted(key, NSInsetRect(r, 5, r.size.height * 0.3), 8, NSFontWeightBold, [NSColor whiteColor], 0);
    }
}

- (void)drawControls
{
    uint32_t body = 0, edge = 0, text = 0;
    [self caseColours:&body edge:&edge text:&text];
    for (int i = 0; i < _n; i++) {
        const zx_control *c = &_ctl[i];
        const BOOL lit = _lit[i];
        const NSRect r = [self rectOf:c];
        switch (c->kind) {
        case ZX_CTL_CASE: {
            NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:r xRadius:10 yRadius:10];
            [ZxRgb(body) setFill];
            [p fill];
            ZxTopSheen(p, r, 0.3, ZxLuma(body) > 0.4 ? 0.12 : 0.06);
            [ZxRgb(edge) setStroke];
            p.lineWidth = 3;
            [[NSGraphicsContext currentContext] saveGraphicsState];
            [p addClip];
            [p stroke];
            [[NSGraphicsContext currentContext] restoreGraphicsState];
            break;
        }
        case ZX_CTL_BADGE:
            ZxDrawAligned(ZxNsstr(c->label), r, 22, 8, NSFontWeightHeavy, ZxRgb(text), 0.5, NSTextAlignmentLeft);
            break;
        case ZX_CTL_RAINBOW:
            [self drawRainbow:r];
            break;
        case ZX_CTL_GRILLE:
            [self drawGrille:r];
            break;
        case ZX_CTL_TAPE:
            [self drawTape:r];
            break;
        case ZX_CTL_DRIVE:
            [self drawDrive:r];
            break;
        case ZX_CTL_BUTTON:
            [self drawButton:c lit:lit text:text caseBody:body];
            break;
        case ZX_CTL_MODE_SWITCH:
            [self drawSwitch:c lit:lit];
            break;
        case ZX_CTL_CARD_BUTTON:
            [self drawCardButton:c lit:lit];
            break;
        case ZX_CTL_SOCKET:
            ZxDrawAligned(ZxNsstr(c->label), r, 11, 7, NSFontWeightBold, [NSColor labelColor], 0.4,
                          NSTextAlignmentLeft);
            break;
        case ZX_CTL_CAPTION:
            ZxDrawAligned(ZxNsstr(c->label), r, 11, 7, NSFontWeightRegular, [NSColor secondaryLabelColor], 0,
                          NSTextAlignmentLeft);
            break;
        case ZX_CTL_JOY_BASE:
            [self drawJoyBase:c];
            break;
        case ZX_CTL_STICK:
            [self drawStick:c];
            break;
        case ZX_CTL_JOY_DIR:
            [self drawArrow:c lit:lit];
            break;
        case ZX_CTL_JOY_FIRE:
            [self drawFire:c lit:lit];
            break;
        default:
            break;
        }
    }
}

/* ---- drawing: the Keyboard --------------------------------------------------------------- */

/* The digit's graphic block: a small square, the quarters in ink. */
- (void)drawBlock:(int)bits in:(NSRect)sq ink:(uint32_t)rgb
{
    const CGFloat hw = sq.size.width / 2, hh = sq.size.height / 2;
    [ZxRgb(rgb) setFill];
    if (bits & ZX_BLOCK_TL) NSRectFill(NSMakeRect(sq.origin.x, sq.origin.y, hw, hh));
    if (bits & ZX_BLOCK_TR) NSRectFill(NSMakeRect(sq.origin.x + hw, sq.origin.y, hw, hh));
    if (bits & ZX_BLOCK_BL) NSRectFill(NSMakeRect(sq.origin.x, sq.origin.y + hh, hw, hh));
    if (bits & ZX_BLOCK_BR) NSRectFill(NSMakeRect(sq.origin.x + hw, sq.origin.y + hh, hw, hh));
    [ZxRgb(rgb) setStroke];
    NSBezierPath *o = [NSBezierPath bezierPathWithRect:sq];
    o.lineWidth = 0.7;
    [o stroke];
}

/* One keycap: the key face and its legends. */
- (void)drawCap:(const zx_keycap *)k lit:(BOOL)lit colours:(const uint32_t *)col
{
    /* col: body, plate, key, key edge, key text */
    NSColor *accent = ZxRgb(ZXSESSION_ACCENT_RGB);
    const NSRect r = [self rectOfCap:k];
    const BOOL mappable = k->target >= 0 && k->target2 < 0;
    const BOOL picked = [self selectedTarget:k->target];
    const BOOL on = lit || picked;
    const BOOL dimmed = self.mapping && !mappable;
    const BOOL stacked = k->stacked != 0;
    NSString *mainText = k->main ? ZxNsstr(k->main) : @"";
    NSString *keyword = k->keyword ? ZxNsstr(k->keyword) : @"";
    NSString *symbol = k->symbol ? ZxNsstr(k->symbol) : @"";
    NSString *colour = k->colour ? ZxNsstr(k->colour) : @"";
    NSString *above = k->above ? ZxNsstr(k->above) : @"";
    NSString *below = k->below ? ZxNsstr(k->below) : @"";

    if (!stacked) {
        /* the legends on the plate above and below the key; a colour name is
         * the line over the extended word */
        if (colour.length && above.length) {
            ZxDrawInk(colour, NSMakeRect(r.origin.x - 4, r.origin.y - 22, r.size.width + 8, 10), 7, 4.5,
                      NSFontWeightSemibold, _style, k->colour_ink, NSTextAlignmentCenter);
            ZxDrawInk(above, NSMakeRect(r.origin.x - 4, r.origin.y - 12, r.size.width + 8, 11), 8, 5,
                      NSFontWeightSemibold, _style, k->above_ink, NSTextAlignmentCenter);
        } else if (colour.length || above.length) {
            ZxDrawInk(colour.length ? colour : above,
                      NSMakeRect(r.origin.x - 4, r.origin.y - 12, r.size.width + 8, 11), 8, 5,
                      NSFontWeightSemibold, _style, colour.length ? k->colour_ink : k->above_ink,
                      NSTextAlignmentCenter);
        }
        if (below.length)
            ZxDrawInk(below, NSMakeRect(r.origin.x - 4, NSMaxY(r) + 1, r.size.width + 8, 11), 8, 5,
                      NSFontWeightSemibold, _style, k->below_ink, NSTextAlignmentCenter);
    }

    /* a joined key (the L-shaped ENTER) has its face drawn once, in drawJoin */
    BOOL joined = k->join >= 0;
    for (int q = 0; q < _n && !joined; q++)
        if (_caps[q].join == (int)(k - _caps)) joined = YES;
    if (!joined) {
        NSBezierPath *path = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(r, 0.5, 0.5) xRadius:4 yRadius:4];
        [(on ? accent : ZxRgb(col[2])) setFill];
        [path fill];
        if (!on) ZxTopSheen(path, r, 0.4, 0.10);
        [(on ? [NSColor whiteColor] : (picked ? accent : ZxRgb(col[3]))) setStroke];
        path.lineWidth = on ? 2 : 1;
        [path stroke];
    }

    const uint32_t textRgb = on ? 0x101820 : col[4];
    const BOOL showBinding = (self.mapping || self.showKeys) && k->target >= 0;
    if (showBinding) {
        NSString *key = [self.owner legendForTarget:k->target];
        keyword = key.length ? [@"[" stringByAppendingString:[key stringByAppendingString:@"]"]] : @"";
    }
    const NSRect inner = NSInsetRect(r, 3, 2);
    NSRect topArea = inner, dish = NSZeroRect;
    if (stacked) {
        /* the lines over the dish, then a darker dish in the lower part */
        const CGFloat topH = floor(inner.size.height * 0.40);
        const CGFloat lh = topH / 3.0;
        NSString *lines[3] = { colour, above, below };
        const int inks[3] = { k->colour_ink, k->above_ink, k->below_ink };
        for (int i = 0; i < 3; i++) {
            if (!lines[i].length) continue;
            const NSRect lr = NSMakeRect(inner.origin.x, inner.origin.y + i * lh, inner.size.width, lh);
            if (on) ZxDrawAligned(lines[i], lr, 6, 3.5, NSFontWeightSemibold, ZxRgb(textRgb), 0, NSTextAlignmentCenter);
            else ZxDrawInk(lines[i], lr, 6, 3.5, NSFontWeightSemibold, _style, inks[i], NSTextAlignmentCenter);
        }
        dish = NSMakeRect(r.origin.x + 2, r.origin.y + r.size.height * 0.40, r.size.width - 4, r.size.height * 0.56);
        [(on ? ZxMix(ZXSESSION_ACCENT_RGB, 0x000000, 0.25) : ZxMix(col[2], 0x000000, 0.45)) setFill];
        [[NSBezierPath bezierPathWithRoundedRect:dish xRadius:4 yRadius:4] fill];
        topArea = NSInsetRect(dish, 3, 1);
    }

    NSColor *plainInk = dimmed && !on ? ZxRgba(col[4], 0.45) : ZxRgb(textRgb);
    const BOOL multi = [mainText rangeOfString:@"\n"].location != NSNotFound || [mainText length] > 2;
    if (stacked) {
        /* keyword top-left small, symbol right, main bottom-centre large */
        const CGFloat h = topArea.size.height;
        if (keyword.length)
            ZxDrawAligned(keyword, NSMakeRect(topArea.origin.x, topArea.origin.y, topArea.size.width * 0.62, h * 0.38),
                          6.5, 4, NSFontWeightRegular, plainInk, 0, NSTextAlignmentLeft);
        if (symbol.length) {
            NSRect sr = NSMakeRect(topArea.origin.x + topArea.size.width * 0.45, topArea.origin.y,
                                   topArea.size.width * 0.55, h * 0.5);
            if (on) ZxDrawAligned(symbol, sr, 9, 5, NSFontWeightBold, ZxRgb(textRgb), 0, NSTextAlignmentRight);
            else ZxDrawInk(symbol, sr, 9, 5, NSFontWeightBold, _style, k->symbol_ink, NSTextAlignmentRight);
        }
        NSRect mr = NSMakeRect(topArea.origin.x, topArea.origin.y + h * 0.40, topArea.size.width, h * 0.60);
        if (on) ZxDrawAligned(mainText, mr, multi ? 8.5 : 14, 5, NSFontWeightSemibold, ZxRgb(textRgb), 0, NSTextAlignmentCenter);
        else ZxDrawInk(mainText, mr, multi ? 8.5 : 14, 5, NSFontWeightSemibold, _style, k->main_ink, NSTextAlignmentCenter);
    } else {
        const CGFloat topH = floor(inner.size.height * 0.52);
        const CGFloat botH = inner.size.height - topH;
        CGFloat blockW = 0;
        if (k->block) {
            blockW = fmax(floor(r.size.width * 0.22), 6);
            [self drawBlock:k->block in:NSMakeRect(NSMaxX(r) - blockW - 3, r.origin.y + 3, blockW, blockW)
                        ink:on ? 0x101820 : col[4]];
        }
        /* the character, top left; a long word shrinks to fit */
        NSRect mr = NSMakeRect(inner.origin.x, inner.origin.y, inner.size.width * (symbol.length ? 0.62 : 1.0), topH);
        if (multi) mr.size.height = inner.size.height * 0.62;
        if (on) ZxDrawAligned(mainText, mr, multi ? 8.5 : 14, 5, NSFontWeightSemibold, ZxRgb(textRgb), 0, NSTextAlignmentLeft);
        else ZxDrawInk(mainText, mr, multi ? 8.5 : 14, 5, NSFontWeightSemibold, _style, k->main_ink, NSTextAlignmentLeft);
        /* the symbol, top right (left of the block) */
        if (symbol.length) {
            NSRect sr = NSMakeRect(inner.origin.x + inner.size.width * 0.5, inner.origin.y,
                                   inner.size.width * 0.5 - (blockW > 0 ? blockW + 2 : 0), topH);
            if (on) ZxDrawAligned(symbol, sr, 9, 5, NSFontWeightBold, ZxRgb(textRgb), 0, NSTextAlignmentRight);
            else ZxDrawInk(symbol, sr, 9, 5, NSFontWeightBold, _style, k->symbol_ink, NSTextAlignmentRight);
        }
        /* the keyword, small, along the bottom (or in Map mode the host key) */
        if (keyword.length) {
            NSRect kr = NSMakeRect(inner.origin.x, inner.origin.y + topH, inner.size.width, botH);
            ZxDrawAligned(keyword, kr, 7.5, 4.5, showBinding ? NSFontWeightBold : NSFontWeightRegular,
                          showBinding ? (on ? ZxRgb(0x101820) : ZxRgb(ZXSESSION_ACCENT_RGB)) : plainInk, 0,
                          NSTextAlignmentCenter);
        }
    }
    (void)dimmed;
}

/* The L-shaped ENTER is one key: both rects filled (the stem reaches down
 * into the foot), the outline stroked round the pair, and the inside of the
 * strokes covered again so no edge shows between the halves. */
- (void)drawJoin:(int)i lit:(BOOL)lit colours:(const uint32_t *)col
{
    const zx_keycap *a = &_caps[i];
    const int j = a->join;
    if (j < 0 || j >= _n) return;
    const zx_keycap *b = &_caps[j];
    const NSRect ra = [self rectOfCap:a], rb = [self rectOfCap:b];
    const BOOL on = lit || [self selectedTarget:a->target] || [self selectedTarget:b->target];
    NSColor *face = on ? ZxRgb(ZXSESSION_ACCENT_RGB) : ZxRgb(col[2]);
    NSColor *edge = on ? [NSColor whiteColor] : ZxRgb(col[3]);
    NSBezierPath *pa = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(ra, 0.5, 0.5) xRadius:4 yRadius:4];
    NSBezierPath *pb = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(rb, 0.5, 0.5) xRadius:4 yRadius:4];
    [face setFill];
    [pa fill];
    [pb fill];
    [edge setStroke];
    pa.lineWidth = pb.lineWidth = on ? 2 : 1;
    [pa stroke];
    [pb stroke];
    /* cover the strokes inside the union */
    const CGFloat w = on ? 2.0 : 1.0;
    [face setFill];
    NSRectFill(NSInsetRect(ra, w, w));
    NSRectFill(NSInsetRect(rb, w, w));
    /* the seam where the halves meet or the stem ends over the foot */
    const NSRect inter = NSIntersectionRect(NSInsetRect(ra, 0, -w), NSInsetRect(rb, 0, -w));
    if (!NSIsEmptyRect(inter)) NSRectFill(NSInsetRect(inter, w, 0));
    const NSRect interX = NSIntersectionRect(NSInsetRect(ra, -w, 0), NSInsetRect(rb, -w, 0));
    if (!NSIsEmptyRect(interX)) NSRectFill(NSInsetRect(interX, 0, w));
    if (!on) ZxTopSheen(pa, ra, 0.4, 0.10);
}

- (void)drawKeyboard
{
    uint32_t col[5];
    zx_keyboard_colours(_style, &col[0], &col[1], &col[2], &col[3], &col[4]);
    const double u = [self ku];
    NSRect bodyRect = NSZeroRect;
    for (int i = 0; i < _nparts; i++) {
        const zx_kbd_part *pt = &_parts[i];
        const NSRect r = NSMakeRect(MARGIN + pt->x * u, MARGIN + pt->y * u, pt->w * u, pt->h * u);
        if (pt->kind == 0) {
            bodyRect = r;
            NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:r xRadius:10 yRadius:10];
            [ZxRgb(col[0]) setFill];
            [p fill];
            ZxTopSheen(p, r, 0.18, 0.06);
            [ZxRgb(col[3]) setStroke];
            p.lineWidth = 2;
            [p stroke];
        } else if (pt->kind == 1) {
            /* the badge strip: the plate's colour, its name on it */
            NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:r xRadius:4 yRadius:4];
            const BOOL same = col[0] == col[1];
            [(same ? ZxMix(col[0], 0xFFFFFF, 0.10) : ZxRgb(col[1])) setFill];
            [p fill];
            const BOOL lightPlate = ZxLuma(col[1]) > 0.55 && !same;
            ZxDrawAligned(ZxNsstr(pt->label), NSInsetRect(r, 10, 2), 20, 8, NSFontWeightHeavy,
                          lightPlate ? ZxRgb(0x121214) : ZxRgb(col[4]), 0.6, NSTextAlignmentLeft);
        } else if (pt->kind == 3) {
            /* the rainbow: four parallelogram bands, clipped to the body; it
             * runs under the keys */
            static const uint32_t band[4] = { ZX_SKIN_RAINBOW_RED, ZX_SKIN_RAINBOW_YELLOW,
                                              ZX_SKIN_RAINBOW_GREEN, ZX_SKIN_RAINBOW_CYAN };
            [NSGraphicsContext saveGraphicsState];
            if (!NSIsEmptyRect(bodyRect))
                [[NSBezierPath bezierPathWithRoundedRect:bodyRect xRadius:10 yRadius:10] addClip];
            const CGFloat bw = r.size.width / 4.0, lean = pt->lean * u;
            for (int b = 0; b < 4; b++) {
                NSBezierPath *bp = [NSBezierPath bezierPath];
                const CGFloat x0 = r.origin.x + b * bw;
                [bp moveToPoint:NSMakePoint(x0 + lean, r.origin.y)];
                [bp lineToPoint:NSMakePoint(x0 + bw + lean, r.origin.y)];
                [bp lineToPoint:NSMakePoint(x0 + bw, NSMaxY(r))];
                [bp lineToPoint:NSMakePoint(x0, NSMaxY(r))];
                [bp closePath];
                [ZxRgb(band[b]) setFill];
                [bp fill];
            }
            [NSGraphicsContext restoreGraphicsState];
        } else if (pt->label && pt->label[0]) {
            ZxDrawAligned(ZxNsstr(pt->label), r, 11, 7, NSFontWeightRegular, [NSColor secondaryLabelColor], 0,
                          NSTextAlignmentLeft);
        }
    }
    for (int i = 0; i < _n; i++)
        if (_caps[i].join > i) [self drawJoin:i lit:_lit[i] colours:col];
    for (int i = 0; i < _n; i++) [self drawCap:&_caps[i] lit:_lit[i] colours:col];
}

- (void)drawRect:(NSRect)dirty
{
    (void)dirty;
    /* the window's own colour behind (the captions sit on it) */
    [[NSColor windowBackgroundColor] setFill];
    NSRectFill([self bounds]);
    if (self.keyboard) [self drawKeyboard];
    else [self drawControls];
}

/* ---- the mouse ------------------------------------------------------------------------- */

/* The part under a point (view points), or -1. */
- (int)partAt:(NSPoint)p
{
    if (self.keyboard)
        return zxsession_keyboard_hit(_style, (float)((p.x - MARGIN) / [self ku]), (float)((p.y - MARGIN) / [self ku]));
    if (!_ctl) return -1;
    return zxsession_controls_hit(_session, _machine, (float)((p.x - MARGIN) / UNIT_CTL),
                                  (float)((p.y - MARGIN) / UNIT_CTL));
}

- (void)setStickMask:(unsigned)mask
{
    if (mask == _downMask) return;
    _downMask = mask;
    zxsession_pointer_joy(_session, _downPort, mask);
}

- (void)letGo
{
    if (_downTarget >= 0) zxsession_pointer_press(_session, _downTarget, 0);
    if (_downPort >= 0) zxsession_pointer_joy(_session, _downPort, 0);
    if (_downSysact == ZX_SYSACT_CARD_BUTTON) [self.owner sysaction:_downSysact down:NO];
    if (self.keyboard && _downIdx >= 0 && _downIdx < _n) zxsession_keycap_press(_session, &_caps[_downIdx], 0);
    _downTarget = -1;
    _downPort = -1;
    _downSysact = -1;
    _downMask = 0;
    _downIdx = -1;
}

- (void)mouseDown:(NSEvent *)e
{
    [self letGo];
    const NSPoint p = [self convertPoint:[e locationInWindow] fromView:nil];
    const int idx = [self partAt:p];
    if (idx < 0 || idx >= _n) return;

    if (self.keyboard) {
        const zx_keycap *k = &_caps[idx];
        if (self.mapping) {
            if (k->target >= 0 && k->target2 < 0) [self.owner mapPick:k->target];
            return;
        }
        _downIdx = idx;
        zxsession_keycap_press(_session, k, 1);
        [self poll];
        return;
    }

    const zx_control *c = &_ctl[idx];
    switch (c->kind) {
    case ZX_CTL_JOY_DIR:
    case ZX_CTL_JOY_FIRE:
        if (c->target < 0) return;
        if (self.mapping) {
            [self.owner mapPick:c->target];
            return;
        }
        _downIdx = idx;
        _downTarget = c->target;
        zxsession_pointer_press(_session, c->target, 1);
        break;
    case ZX_CTL_BUTTON:
    case ZX_CTL_MODE_SWITCH:
    case ZX_CTL_CARD_BUTTON: {
        if (c->target < 0) return;
        if (self.mapping) {
            [self.owner mapPick:c->target];
            return;
        }
        const int sa = c->target - ZX_TARGET_SYSACT(0);
        _downIdx = idx;
        _downSysact = sa;
        [self.owner sysaction:sa down:YES];
        /* a click is done at once; the card's button is held with the mouse */
        if (sa != ZX_SYSACT_CARD_BUTTON) _downSysact = -1;
        break;
    }
    case ZX_CTL_STICK:
        if (self.mapping || c->port < 0) return;
        _downIdx = idx;
        _downPort = c->port;
        [self dragTo:p];
        break;
    default:
        return;
    }
    [self poll];
}

- (void)dragTo:(NSPoint)p
{
    if (_downIdx < 0) return;
    if (_downPort >= 0) {
        NSPoint ctr;
        CGFloat R;
        if (![self stickOfPort:_downPort centre:&ctr radius:&R]) return;
        [self setStickMask:zxsession_stick_from_vector((float)(p.x - ctr.x), (float)(p.y - ctr.y), (float)R)];
        [self poll];
        return;
    }
    /* a key or button: dragging off it lets go */
    const NSRect r = self.keyboard ? [self rectOfCap:&_caps[_downIdx]] : [self rectOf:&_ctl[_downIdx]];
    if (!NSPointInRect(p, r)) {
        [self letGo];
        [self poll];
    }
}

- (void)mouseDragged:(NSEvent *)e
{
    [self dragTo:[self convertPoint:[e locationInWindow] fromView:nil]];
}

- (void)mouseUp:(NSEvent *)e
{
    (void)e;
    if (_downIdx < 0) return;
    [self letGo];
    [self poll];
}
@end

@implementation ZxControllersPanel
- (void)keyDown:(NSEvent *)e { [self.owner panelKeyDown:e]; }
- (void)keyUp:(NSEvent *)e { [self.owner panelKeyUp:e]; }
- (void)flagsChanged:(NSEvent *)e { [self.owner panelFlagsChanged:e]; }
/* Escape is a Spectrum key (BREAK; or cancels a Map pick), not "close the panel". */
- (void)cancelOperation:(id)sender { (void)sender; }
@end

/* ---- the panel ------------------------------------------------------------------- */

@implementation ZxControllersWindow {
    zxsession *_session;
    ZxAppKeyHandler _appKeys;
    ZxSysactionHandler _sysactions;
    BOOL _keyboardPanel;
    ZxControllersPanel *_panel;
    ZxFlippedView *_content;
    ZxConsoleView *_console;
    NSPopUpButton *_joyCombo[ZX_PLAYERS];   /* each joystick's interface (Controllers) */
    NSTextField *_padsTitle;
    NSTextField *_noPads;
    NSTextField *_padName[MAX_PAD_ROWS];
    NSTextField *_padEff[MAX_PAD_ROWS];     /* each pad's "drives player N" */
    NSPopUpButton *_padAssign[MAX_PAD_ROWS];
    int _padRows;
    unsigned _padGeneration;
    NSButton *_mapButton;
    NSButton *_defaultsButton;
    NSButton *_clearButton;
    NSButton *_showKeysBox;
    NSTextField *_pickLabel;
    NSPopUpButton *_pickPopup;              /* every valid target, for Map */
    NSMutableArray<NSNumber *> *_pickTargets;   /* the target of each popup item */
    NSButton *_helpButton;
    NSTextField *_hint;
    NSTimer *_timer;
    int _slow;
    int _builtMachine;
    int _builtJoy[ZX_PLAYERS];
    uint32_t _swallowKey;                   /* the key Map took: its repeats and release too */
    /* -2 idle, -1 armed and waiting for a control, >= 0 waiting for a key or
     * gamepad button to bind to that target */
    int _mapState;
    BOOL _placed;
}

- (instancetype)initWithSession:(zxsession *)session appKeys:(ZxAppKeyHandler)appKeys
                     sysactions:(ZxSysactionHandler)sysactions keyboard:(BOOL)keyboard
{
    self = [super init];
    if (!self) return nil;
    _session = session;
    _appKeys = [appKeys copy];
    _sysactions = [sysactions copy];
    _keyboardPanel = keyboard;
    _mapState = -2;
    _builtMachine = -1;
    _builtJoy[0] = _builtJoy[1] = -1;
    _padGeneration = (unsigned)-1;

    _panel = [[ZxControllersPanel alloc]
        initWithContentRect:NSMakeRect(0, 0, 700, 560)
                  styleMask:(NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskUtilityWindow)
                    backing:NSBackingStoreBuffered
                      defer:NO];
    [_panel setTitle:keyboard ? @"Keyboard" : @"Controllers"];
    /* Floats above the machine's window, a full-screen one too. */
    [_panel setLevel:NSFloatingWindowLevel];
    [_panel setCollectionBehavior:NSWindowCollectionBehaviorFullScreenAuxiliary];
    [_panel setReleasedWhenClosed:NO];
    [_panel setBecomesKeyOnlyIfNeeded:NO];
    _panel.owner = self;
    [_panel setDelegate:self];
    NSString *helpContext = keyboard ? @"keyboard" : @"controllers";
    ZxSetHelpContext(_panel, helpContext);

    _content = [[ZxFlippedView alloc] initWithFrame:NSMakeRect(0, 0, 700, 560)];
    [_content setAutoresizesSubviews:NO];
    [_panel setContentView:_content];

    _console = [[ZxConsoleView alloc] initWithFrame:NSZeroRect];
    _console.owner = self;
    _console.session = _session;
    _console.keyboard = keyboard;
    _console.mapTarget = -1;
    {
        /* the older spellings are read when the key is absent */
        int saved = zxsession_get_int(_session, "controllers_show_bindings", -1);
        if (saved < 0) saved = zxsession_get_int(_session, "controllers_bindings", -1);
        if (saved < 0) saved = zxsession_get_int(_session, "controllers_key_names", -1);
        if (saved < 0) saved = zxsession_get_int(_session, "show_bindings", -1);
        _console.showKeys = saved > 0;
    }
    [_content addSubview:_console];

    if (!keyboard) {
        /* each joystick's interface, under it */
        static const int order[] = { ZX_JOYTYPE_KEMPSTON, ZX_JOYTYPE_SINCLAIR1, ZX_JOYTYPE_SINCLAIR2,
                                     ZX_JOYTYPE_CURSOR, ZX_JOYTYPE_NONE };
        for (int p = 0; p < ZX_PLAYERS; p++) {
            _joyCombo[p] = [[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:NO];
            for (size_t i = 0; i < sizeof order / sizeof order[0]; i++) {
                NSMenuItem *mi = [[_joyCombo[p] menu] addItemWithTitle:ZxNsstr(zx_joytype_name(order[i]))
                                                                action:nil keyEquivalent:@""];
                mi.tag = order[i];
            }
            _joyCombo[p].tag = p;
            _joyCombo[p].target = self;
            _joyCombo[p].action = @selector(joyTypeChanged:);
            [_joyCombo[p] setRefusesFirstResponder:YES];
            [_content addSubview:_joyCombo[p]];
        }

        /* Gamepads: one row per pad, its name, the player it drives and the one it
         * is set to; rows reserved, so pads coming and going keep the size. */
        _padsTitle = [NSTextField labelWithString:@"Gamepads"];
        [_padsTitle setFont:[NSFont boldSystemFontOfSize:12]];
        [_content addSubview:_padsTitle];
        _noPads = [NSTextField labelWithString:@"No gamepads connected"];
        [_noPads setTextColor:[NSColor secondaryLabelColor]];
        [_content addSubview:_noPads];
        for (int i = 0; i < MAX_PAD_ROWS; i++) {
            _padName[i] = [NSTextField labelWithString:@""];
            [_padName[i] setLineBreakMode:NSLineBreakByTruncatingTail];
            [_content addSubview:_padName[i]];
            _padEff[i] = [NSTextField labelWithString:@""];
            [_padEff[i] setTextColor:[NSColor secondaryLabelColor]];
            [_padEff[i] setAlignment:NSTextAlignmentRight];
            [_content addSubview:_padEff[i]];
            /* -1 = automatic (connection order), 0 and 1 = that player */
            _padAssign[i] = [[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:NO];
            [_padAssign[i] addItemsWithTitles:@[@"Automatic", @"Joystick 1", @"Joystick 2"]];
            _padAssign[i].tag = i;
            _padAssign[i].target = self;
            _padAssign[i].action = @selector(padAssignChanged:);
            [_padAssign[i] setRefusesFirstResponder:YES];
            [_content addSubview:_padAssign[i]];
        }
    }

    _mapButton = [NSButton buttonWithTitle:@"Map" target:self action:@selector(toggleMap:)];
    [_mapButton setRefusesFirstResponder:YES];
    [_content addSubview:_mapButton];
    _defaultsButton = [NSButton buttonWithTitle:@"Reset Controls" target:self action:@selector(restoreDefaults:)];
    [_defaultsButton setRefusesFirstResponder:YES];
    [_content addSubview:_defaultsButton];
    _clearButton = [NSButton buttonWithTitle:@"Clear" target:self action:@selector(clearBinding:)];
    [_clearButton setRefusesFirstResponder:YES];
    [_content addSubview:_clearButton];
    _showKeysBox = [NSButton checkboxWithTitle:@"Show bindings" target:self action:@selector(toggleShowKeys:)];
    [_showKeysBox setState:_console.showKeys ? NSControlStateValueOn : NSControlStateValueOff];
    [_showKeysBox setRefusesFirstResponder:YES];
    [_content addSubview:_showKeysBox];
    _pickLabel = [NSTextField labelWithString:@"Control"];
    [_content addSubview:_pickLabel];
    _pickPopup = [[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:NO];
    _pickTargets = [NSMutableArray array];
    for (int t = 0; t < ZX_TARGET_COUNT; t++) {
        if (!zx_target_valid(t)) continue;
        /* the keys live in the Keyboard window, the joysticks and the system
         * actions in the Controllers */
        if ((t < ZX_KEY_TARGETS) != (keyboard ? YES : NO)) continue;
        [_pickTargets addObject:@(t)];
        [[_pickPopup menu] addItemWithTitle:ZxNsstr(zx_target_name(t)) action:nil keyEquivalent:@""];
    }
    _pickPopup.target = self;
    _pickPopup.action = @selector(pickChanged:);
    [_pickPopup setRefusesFirstResponder:YES];
    [_content addSubview:_pickPopup];
    _helpButton = ZxHelpButton(helpContext);
    [_helpButton setRefusesFirstResponder:YES];
    [_content addSubview:_helpButton];
    _hint = [NSTextField wrappingLabelWithString:@""];
    [_hint setFont:[NSFont systemFontOfSize:[NSFont smallSystemFontSize]]];
    [_hint setTextColor:[NSColor secondaryLabelColor]];
    [_hint setMaximumNumberOfLines:2];
    [[_hint cell] setTruncatesLastVisibleLine:YES];
    [_content addSubview:_hint];

    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(occlusionChanged:)
                                                 name:NSWindowDidChangeOcclusionStateNotification
                                               object:_panel];

    [self setMapState:-2];
    [self rebuild];
    return self;
}

- (void)dealloc
{
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    [_timer invalidate];
    [_panel setDelegate:nil];
}

/* ---- the console ------------------------------------------------------------------- */

- (int)machineNow
{
    const int m = zxsession_machine(_session);
    return m >= 0 && m < ZX_MACHINE_COUNT ? m : ZX_MACHINE_48K;
}

/* A new content size with the top-left corner where it was. */
- (void)fitPanel:(NSSize)size
{
    const NSRect frame = [_panel frame];
    NSRect content = [_panel contentRectForFrameRect:frame];
    if (NSEqualSizes(content.size, size)) return;
    content.size = size;
    NSRect next = [_panel frameRectForContentRect:content];
    next.origin.x = frame.origin.x;
    next.origin.y = NSMaxY(frame) - next.size.height;
    [_panel setFrame:next display:YES];
}

/* The interface combo boxes follow the session's port types. */
- (void)syncJoyCombos
{
    if (_keyboardPanel) return;
    for (int p = 0; p < ZX_PLAYERS; p++) {
        const int type = zxsession_joy_type(_session, p);
        const NSInteger i = [_joyCombo[p] indexOfItemWithTag:type];
        if (i >= 0 && _joyCombo[p].indexOfSelectedItem != i) [_joyCombo[p] selectItemAtIndex:i];
        _builtJoy[p] = type;
    }
}

- (void)relayout
{
    const NSSize cs = _console.contentSize;
    const CGFloat w = fmax(cs.width, MIN_PANEL_W);
    const CGFloat inner = w - 2 * MARGIN;
    CGFloat y = cs.height + MARGIN;
    CGFloat padsY = y, rowsY = y;
    if (!_keyboardPanel) {
        padsY = y;
        rowsY = padsY + TITLE_H;
        y = rowsY + MAX_PAD_ROWS * ROW_H + 8;
    }
    const CGFloat mapY = y;
    const CGFloat pickY = mapY + BTN_H + 6;
    const CGFloat hintY = pickY + 28;
    const CGFloat total = hintY + 34 + MARGIN;

    [self fitPanel:NSMakeSize(w, total)];
    const CGFloat cx = floor((w - cs.width) / 2);
    [_console setFrame:NSMakeRect(cx, 0, cs.width, cs.height)];
    if (!_keyboardPanel) {
        for (int p = 0; p < ZX_PLAYERS; p++) {
            NSRect sock = NSZeroRect;
            CGFloat bottom = 0;
            if ([_console joystickExtent:p socket:&sock bottom:&bottom]) {
                const CGFloat pw = fmin(sock.size.width, 220);
                [_joyCombo[p] setFrame:NSMakeRect(cx + sock.origin.x, bottom + 6, pw, 25)];
            }
        }
        [_padsTitle setFrame:NSMakeRect(MARGIN, padsY, 200, 16)];
        [_noPads setFrame:NSMakeRect(MARGIN, rowsY + 4, inner, 18)];
        for (int i = 0; i < MAX_PAD_ROWS; i++) {
            const CGFloat ry = rowsY + i * ROW_H;
            [_padName[i] setFrame:NSMakeRect(MARGIN, ry + 4, inner - POPUP_W - EFF_W - 16, 18)];
            [_padEff[i] setFrame:NSMakeRect(MARGIN + inner - POPUP_W - EFF_W - 8, ry + 4, EFF_W, 18)];
            [_padAssign[i] setFrame:NSMakeRect(MARGIN + inner - POPUP_W, ry, POPUP_W, 25)];
        }
    }
    [_mapButton setFrame:NSMakeRect(MARGIN, mapY, 64, BTN_H)];
    [_defaultsButton setFrame:NSMakeRect(MARGIN + 70, mapY, 112, BTN_H)];
    [_clearButton setFrame:NSMakeRect(MARGIN + 188, mapY, 60, BTN_H)];
    [_showKeysBox setFrame:NSMakeRect(MARGIN + 260, mapY + 3, 130, 22)];
    [_helpButton setFrameOrigin:NSMakePoint(w - MARGIN - _helpButton.frame.size.width, mapY + 2)];
    [_pickLabel setFrame:NSMakeRect(MARGIN, pickY + 4, 50, 18)];
    [_pickPopup setFrame:NSMakeRect(MARGIN + 54, pickY, 260, 25)];
    [_hint setFrame:NSMakeRect(MARGIN, hintY, inner, 34)];
    [_console setNeedsDisplay:YES];
}

- (void)rebuild
{
    [self letGo];
    _builtMachine = [self machineNow];
    [_console configureForMachine:_builtMachine];
    [self syncJoyCombos];
    [self relayout];
    [self refreshLabels];
}

/* A joystick's interface chosen in its combo box: the layout is redrawn for
 * the new socket label and caption. */
- (void)joyTypeChanged:(NSPopUpButton *)sender
{
    [self letGo];
    zxsession_set_joy_type(_session, (int)sender.tag, (int)sender.selectedItem.tag);
    _builtJoy[sender.tag] = (int)sender.selectedItem.tag;
    [_console reloadLayout];
    [self relayout];
}

/* Lets go of what the mouse holds in this panel. */
- (void)letGo
{
    [_console letGo];
}

/* A system-action control: the app does it. */
- (void)sysaction:(int)sa down:(BOOL)down
{
    if (_sysactions) _sysactions(sa, down);
}

/* ---- Map mode --------------------------------------------------------------------- */

- (NSString *)legendForTarget:(int)target
{
    return ZxKeyName(zxsession_binding_get(_session, target).keysym);
}

/* What is bound to a target, for the status line. */
- (NSString *)bindingText:(int)target
{
    const zx_binding b = zxsession_binding_get(_session, target);
    NSString *key = ZxKeyName(b.keysym);
    NSString *text = key.length ? key : @"no key";
    if (b.button != ZX_PAD_BTN_NONE)
        text = [NSString stringWithFormat:@"%@, pad %@", text, ZxNsstr(zx_pad_button_name(b.button))];
    return text;
}

/* In Map mode nothing is lit and every control shows what is bound to it. */
- (void)refreshLabels
{
    const BOOL mapping = _mapState != -2;
    _console.mapping = mapping;
    _console.mapTarget = _mapState >= 0 ? _mapState : -1;
    [_console setNeedsDisplay:YES];
    [_console poll];
}

- (void)setMapState:(int)state
{
    _mapState = state;
    if (state >= 0) {
        [self letGo];
        zxsession_gamepad_capture_begin(_session);
        _hint.stringValue = [NSString stringWithFormat:@"Press a key or a gamepad button for %@ (now: %@). Esc cancels.",
                             ZxNsstr(zx_target_name(state)), [self bindingText:state]];
    } else {
        zxsession_gamepad_capture_cancel(_session);
        _hint.stringValue = state == -1
            ? (_keyboardPanel ? @"Click a key (one that is a single Spectrum key), or choose one from the list, to remap it."
                              : @"Click a control, or choose one from the list, to remap it.")
            : (_keyboardPanel
                ? @"Click and hold keys; held keys and typed keys light up."
                : @"Click and hold arrows and fire; drag a stick's plate for the joystick. RESET, POWER, the "
                  @"switch and NMI act at once. Held keys and gamepad buttons light up.");
    }
    [_mapButton setTitle:(state == -2 ? @"Map" : @"Done")];
    _mapButton.bezelColor = state == -2 ? nil : ZxRgb(ZXSESSION_ACCENT_RGB);
    _pickPopup.enabled = state != -2;
    _clearButton.enabled = state >= 0;
    if (state >= 0) {
        const NSUInteger at = [_pickTargets indexOfObject:@(state)];
        if (at != NSNotFound) [_pickPopup selectItemAtIndex:(NSInteger)at];
    }
    [self refreshLabels];
}

/* A control clicked on the picture in Map mode. */
- (void)mapPick:(int)target
{
    if (_mapState != -2) [self setMapState:target];
}

- (void)pickChanged:(NSPopUpButton *)sender
{
    if (_mapState == -2) return;
    const NSInteger i = sender.indexOfSelectedItem;
    if (i >= 0 && i < (NSInteger)[_pickTargets count]) [self setMapState:[_pickTargets[(NSUInteger)i] intValue]];
}

- (void)showBound:(NSString *)name target:(int)target stolen:(const char *)stolen
{
    NSString *what = ZxNsstr(zx_target_name(target));
    _hint.stringValue = stolen[0]
        ? [NSString stringWithFormat:@"%@ is now %@ (it was %@)", what, name, ZxNsstr(stolen)]
        : [NSString stringWithFormat:@"%@ is now %@", what, name];
}

- (void)bindKey:(uint32_t)keysym swallow:(BOOL)swallow
{
    char stolen[128];
    stolen[0] = '\0';
    const int target = _mapState;
    zxsession_binding_set_key(_session, target, keysym, stolen, (int)sizeof stolen);
    if (swallow) _swallowKey = keysym;
    [self setMapState:-1];   /* stay armed: remapping several in a row is normal */
    [self showBound:ZxKeyName(keysym) target:target stolen:stolen];
}

- (void)pollCapture
{
    int button = ZX_PAD_BTN_NONE;
    char stolen[128];
    if (_mapState < 0 || !zxsession_gamepad_capture_poll(_session, &button)) return;
    stolen[0] = '\0';
    const int target = _mapState;
    zxsession_binding_set_button(_session, target, button, stolen, (int)sizeof stolen);
    [self setMapState:-1];
    [self showBound:ZxNsstr(zx_pad_button_name(button)) target:target stolen:stolen];
}

- (void)toggleMap:(id)sender
{
    (void)sender;
    [self setMapState:(_mapState == -2 ? -1 : -2)];
}

- (void)restoreDefaults:(id)sender
{
    (void)sender;
    zxsession_bindings_reset(_session);
    [self refreshLabels];
    _hint.stringValue = @"Default bindings restored";
}

/* Clear: the picked control loses its key and its gamepad button. */
- (void)clearBinding:(id)sender
{
    (void)sender;
    if (_mapState < 0) return;
    char stolen[128];
    stolen[0] = '\0';
    const int target = _mapState;
    zxsession_binding_set_key(_session, target, 0, stolen, (int)sizeof stolen);
    zxsession_binding_set_button(_session, target, ZX_PAD_BTN_NONE, stolen, (int)sizeof stolen);
    [self setMapState:-1];
    _hint.stringValue = [NSString stringWithFormat:@"%@ is now unbound", ZxNsstr(zx_target_name(target))];
}

- (void)toggleShowKeys:(id)sender
{
    (void)sender;
    const BOOL on = [_showKeysBox state] == NSControlStateValueOn;
    zxsession_set_int(_session, "controllers_show_bindings", on ? 1 : 0);
    _console.showKeys = on;
    [_console setNeedsDisplay:YES];
}

/* ---- gamepads ----------------------------------------------------------------------- */

- (void)refreshPadPorts
{
    for (int i = 0; i < _padRows; i++) {
        const int eff = zxsession_gamepad_effective_port(_session, i);
        NSString *text = eff >= 0 ? [NSString stringWithFormat:@"drives joystick %d", eff + 1] : @"drives nothing";
        if (![_padEff[i].stringValue isEqualToString:text]) _padEff[i].stringValue = text;
    }
}

- (void)refreshPads
{
    if (_keyboardPanel) return;
    const int n = zxsession_gamepad_count(_session);
    _padGeneration = zxsession_gamepad_generation(_session);
    _padRows = n < MAX_PAD_ROWS ? (n > 0 ? n : 0) : MAX_PAD_ROWS;
    _noPads.hidden = n > 0;
    for (int i = 0; i < MAX_PAD_ROWS; i++) {
        const BOOL shown = i < _padRows;
        _padName[i].hidden = !shown;
        _padEff[i].hidden = !shown;
        _padAssign[i].hidden = !shown;
        if (!shown) continue;
        char name[128];
        name[0] = '\0';
        zxsession_gamepad_name(_session, i, name, (int)sizeof name);
        _padName[i].stringValue = ZxNsstr(name);
        _padName[i].toolTip = ZxNsstr(name);
        const int assign = zxsession_gamepad_assignment(_session, i);
        [_padAssign[i] selectItemAtIndex:(assign < 0 || assign >= ZX_PLAYERS ? 0 : assign + 1)];
    }
    [self refreshPadPorts];
}

- (void)padAssignChanged:(NSPopUpButton *)sender
{
    const int sel = (int)sender.indexOfSelectedItem;
    zxsession_gamepad_assign(_session, (int)sender.tag, sel <= 0 ? -1 : sel - 1);
    [self refreshPadPorts];
}

/* ---- the poll ----------------------------------------------------------------------- */

/* 30 Hz while the panel can be seen: what is held and the gamepad capture;
 * every 250 ms the hot-plugged pads, auto-assignment, and a machine or
 * joystick-interface change made in Preferences. */
- (void)tick
{
    if (_mapState >= 0) [self pollCapture];
    if (++_slow >= SLOW_TICKS) {
        _slow = 0;
        if (!_keyboardPanel) {
            if (zxsession_gamepad_generation(_session) != _padGeneration) [self refreshPads];
            else [self refreshPadPorts];
        }
        if ([self machineNow] != _builtMachine) {
            [self rebuild];
        } else if (!_keyboardPanel) {
            for (int p = 0; p < ZX_PLAYERS; p++) {
                if (zxsession_joy_type(_session, p) != _builtJoy[p]) {
                    [self letGo];
                    [_console reloadLayout];
                    [self syncJoyCombos];
                    [self relayout];
                    break;
                }
            }
        }
    }
    [_console poll];
}

/* The timer runs only while the panel is on screen and not occluded or
 * hidden with its app. */
- (void)updateTimer
{
    const BOOL want = [_panel isVisible] && ([_panel occlusionState] & NSWindowOcclusionStateVisible);
    if (want && !_timer) {
        __weak ZxControllersWindow *weakSelf = self;
        _timer = [NSTimer scheduledTimerWithTimeInterval:1.0 / 30 repeats:YES block:^(NSTimer *t) {
            (void)t;
            [weakSelf tick];
        }];
        _timer.tolerance = 0.005;
    } else if (!want && _timer) {
        [_timer invalidate];
        _timer = nil;
    }
}

- (void)occlusionChanged:(NSNotification *)note
{
    (void)note;
    [self updateTimer];
}

/* ---- the keyboard ------------------------------------------------------------------- */

- (void)panelKeyDown:(NSEvent *)e
{
    if ([e modifierFlags] & NSEventModifierFlagCommand) return;
    const uint32_t ks = ZxKeysymFromEvent(e);
    if (!ks) return;
    if (_swallowKey && ks == _swallowKey) return;
    if ([e isARepeat] && _mapState != -2) return;
    if (ks == ZX_KEYSYM_F1 || ks == ZX_KEYSYM_F9 || ks == ZX_KEYSYM_F10 || ks == ZX_KEYSYM_F11 ||
        ks == ZX_KEYSYM_F12) {
        if ([e isARepeat]) return;
        if (_appKeys) _appKeys(ks);
        return;
    }
    if (_mapState >= 0) {
        /* the next key is the binding; Esc backs out of the pick */
        if (ks == ZX_KEYSYM_ESCAPE) [self setMapState:-1];
        else [self bindKey:ks swallow:YES];
        return;
    }
    if (_mapState == -1) return;    /* armed: typing does nothing */
    /* a key bound to a system action goes to the app's queue, as a gamepad's does */
    const int sa = zxsession_key_sysaction(_session, ks);
    if (sa >= 0) {
        if (![e isARepeat]) zxsession_sysaction_post(_session, sa);
        return;
    }
    zxsession_key_event(_session, ks, ZxUnicodeFromEvent(e), 1, ZxModsFromFlags([e modifierFlags]),
                        [e isARepeat] ? 1 : 0);
}

- (void)panelKeyUp:(NSEvent *)e
{
    const uint32_t ks = ZxKeysymFromEvent(e);
    if (!ks) return;
    if (_swallowKey && ks == _swallowKey) {
        _swallowKey = 0;
        return;
    }
    zxsession_key_event(_session, ks, ZxUnicodeFromEvent(e), 0, ZxModsFromFlags([e modifierFlags]), 0);
}

/* Shift, Control and Option bind too (Command is the menus'); otherwise
 * they are the machine's. A release always goes through. */
- (void)panelFlagsChanged:(NSEvent *)e
{
    int down = 0;
    const uint32_t ks = ZxKeysymFromFlagsChange(e, &down);
    if (!ks) return;
    if (_mapState >= 0 && down) {
        [self bindKey:ks swallow:NO];
        return;
    }
    if (_mapState != -2 && down) return;
    zxsession_key_event(_session, ks, 0, down, ZxModsFromFlags([e modifierFlags]), 0);
}

/* ---- the window --------------------------------------------------------------------- */

/* Hidden: Map disarmed, nothing held, no polling. */
- (void)quiesce
{
    [self setMapState:-2];
    [self letGo];
    _swallowKey = 0;
    [_timer invalidate];
    _timer = nil;
}

- (void)show
{
    if ([self machineNow] != _builtMachine) [self rebuild];
    else if (!_keyboardPanel) {
        [_console reloadLayout];
        [self syncJoyCombos];
        [self relayout];
    }
    [self refreshPads];
    [self setMapState:-2];
    if (!_placed) {
        [_panel center];
        if (_keyboardPanel) {
            /* beside the Controllers panel, not on it */
            NSRect f = [_panel frame];
            f.origin.x += 48;
            f.origin.y -= 48;
            [_panel setFrame:f display:NO];
        }
        _placed = YES;
    }
    [_panel makeFirstResponder:nil];    /* the panel itself takes the keys */
    [_panel makeKeyAndOrderFront:nil];
    [self updateTimer];
}

- (void)hide
{
    [_panel orderOut:nil];
    [self quiesce];
}

- (void)toggle
{
    if ([self isVisible]) [self hide];
    else [self show];
}

- (BOOL)isVisible
{
    return [_panel isVisible];
}

- (void)refresh
{
    if ([self isVisible]) {
        [self rebuild];
        [self refreshPads];
    } else {
        _builtMachine = -1;     /* rebuilt when next shown */
    }
}

/* Only what this panel's mouse holds: the main window releases its own. */
- (void)windowDidResignKey:(NSNotification *)note
{
    (void)note;
    [self letGo];
    _swallowKey = 0;    /* its release goes elsewhere */
}

- (void)windowWillClose:(NSNotification *)note
{
    (void)note;
    [self quiesce];
}
@end
