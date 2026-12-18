#import "App.h"
#import "Palette.h"
#import "ShortcutsHint.h"
#import "Tags.h"
#import "MarkdownBridge.h"
#include <wchar.h>

NSColor *JNColor(COLORREF color) {
    return [NSColor colorWithSRGBRed:GetRValue(color)/255.0 green:GetGValue(color)/255.0 blue:GetBValue(color)/255.0 alpha:1];
}
void JNError(NSError *error) { if (error) [NSApp presentError:error]; }
void JNActivate(void) {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    /* Accessory (menu-bar) apps need non-cooperative activation on macOS 14+
       so Note Explorer and notes reliably surface on manual launch or hotkey. */
    [NSApp activateIgnoringOtherApps:YES];
#pragma clang diagnostic pop
}
NSString *JNAsk(NSString *title, NSString *value) {
    NSAlert *alert = [NSAlert new]; alert.messageText = title;
    [alert addButtonWithTitle:@"Save"]; [alert addButtonWithTitle:@"Cancel"];
    NSTextField *field = [[NSTextField alloc] initWithFrame:NSMakeRect(0,0,360,24)]; field.stringValue = value;
    alert.accessoryView = field; alert.window.initialFirstResponder = field;
    NSModalResponse response=[alert runModal]; [alert.window makeFirstResponder:nil];
    return response==NSAlertFirstButtonReturn ? field.stringValue : nil;
}
static NSInteger bounded(NSString *value, NSInteger fallback, NSInteger low, NSInteger high) {
    NSInteger number = value ? value.integerValue : fallback;
    return MAX(low, MIN(high, number));
}
NSString *JNPaletteName(NSInteger index) {
    const wchar_t *p = PALETTE_NAMES[index];
    return [[NSString alloc] initWithBytes:p length:wcslen(p)*sizeof(*p) encoding:NSUTF32LittleEndianStringEncoding];
}

NSFont *JNFont(CGFloat size, BOOL bold) {
    return [NSFont monospacedSystemFontOfSize:size weight:bold ? NSFontWeightBold : NSFontWeightRegular];
}
NSRect JNConstrainFrame(NSRect frame, NSRect visible) {
    frame.size.width=MIN(frame.size.width,visible.size.width); frame.size.height=MIN(frame.size.height,visible.size.height);
    frame.origin.x=MAX(NSMinX(visible),MIN(frame.origin.x,NSMaxX(visible)-frame.size.width));
    frame.origin.y=MAX(NSMinY(visible),MIN(frame.origin.y,NSMaxY(visible)-frame.size.height)); return frame;
}
@interface JNBorder : NSView @end
@implementation JNBorder
- (NSView *)hitTest:(NSPoint)point { (void)point; return nil; }
- (void)drawRect:(NSRect)dirty { (void)dirty; [NSColor.blackColor setStroke]; NSBezierPath *p=[NSBezierPath bezierPathWithRect:NSInsetRect(self.bounds,0.5,0.5)]; p.lineWidth=1; if(self.bounds.size.height>32) { [p moveToPoint:NSMakePoint(1,self.bounds.size.height-32.5)]; [p lineToPoint:NSMakePoint(self.bounds.size.width-1,self.bounds.size.height-32.5)]; } [p stroke]; }
@end
@interface JNConflictBar : NSView @end
@implementation JNConflictBar
- (BOOL)isFlipped { return YES; }
- (void)drawRect:(NSRect)dirty {
    [JNColor(RGB(247, 224, 178)) setFill];
    NSRectFill(NSIntersectionRect(dirty, self.bounds));
    [NSColor.blackColor setFill];
    NSRectFill(NSMakeRect(0, self.bounds.size.height - 1, self.bounds.size.width, 1));
}
@end
@interface JNBarButton : NSButton
@property(nonatomic) BOOL hovered, folded, assigned, pinned;
@property(nonatomic, strong) NSColor *ink;
@property(nonatomic, copy, nullable) void (^onHoverChanged)(BOOL hovered);
@end
@implementation JNBarButton { NSTrackingArea *_tracking; }
- (void)updateTrackingAreas {
    [super updateTrackingAreas]; if(_tracking) [self removeTrackingArea:_tracking];
    _tracking=[[NSTrackingArea alloc] initWithRect:NSZeroRect options:NSTrackingMouseEnteredAndExited|NSTrackingActiveAlways|NSTrackingInVisibleRect owner:self userInfo:nil]; [self addTrackingArea:_tracking];
}
- (void)mouseEntered:(NSEvent *)e { (void)e; _hovered=YES; self.needsDisplay=YES; if(self.onHoverChanged) self.onHoverChanged(YES); }
- (void)mouseExited:(NSEvent *)e { (void)e; _hovered=NO; self.needsDisplay=YES; if(self.onHoverChanged) self.onHoverChanged(NO); }
- (void)drawRect:(NSRect)dirty {
    (void)dirty; if(_hovered) { [(self.tag==2 ? [NSColor colorWithSRGBRed:0.92 green:0.63 blue:0.59 alpha:1] : [_ink colorWithAlphaComponent:0.1]) setFill]; NSRectFill(self.bounds); }
    [(_hovered && self.tag==2 ? NSColor.blackColor : _ink) setStroke];
    NSBezierPath *p=[NSBezierPath bezierPath]; p.lineWidth=1;
    if(self.tag==0) {
        [p appendBezierPathWithRect:NSMakeRect(10,10,12,11)]; [p moveToPoint:NSMakePoint(10,17)]; [p lineToPoint:NSMakePoint(22,17)];
        for(NSInteger x=13;x<=19;x+=6) { [p moveToPoint:NSMakePoint(x,19)]; [p lineToPoint:NSMakePoint(x,23)]; }
        if(_assigned) [p appendBezierPathWithRect:NSMakeRect(13,12,3,3)];
    } else if(self.tag==1 && _folded) [p appendBezierPathWithRect:NSMakeRect(11,12,10,8)];
    else if(self.tag==1) { [p moveToPoint:NSMakePoint(11,16)]; [p lineToPoint:NSMakePoint(21,16)]; }
    else if(self.tag==3) {
        p.lineWidth=1.15; p.lineCapStyle=NSLineCapStyleRound; p.lineJoinStyle=NSLineJoinStyleRound;
        [p moveToPoint:NSMakePoint(13.2,13.0)];
        [p curveToPoint:NSMakePoint(16.0,10.5) controlPoint1:NSMakePoint(13.2,11.4) controlPoint2:NSMakePoint(14.4,10.5)];
        [p curveToPoint:NSMakePoint(18.8,13.0) controlPoint1:NSMakePoint(17.6,10.5) controlPoint2:NSMakePoint(18.8,11.4)];
        [p curveToPoint:NSMakePoint(16.0,16.0) controlPoint1:NSMakePoint(18.8,14.8) controlPoint2:NSMakePoint(16.0,14.8)];
        [p lineToPoint:NSMakePoint(16.0,17.6)];
        [_ink setFill];
        [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(15.2,19.7,1.6,1.6)] fill];
    } else if(self.tag==4) {
        NSColor *lineColor = _pinned ? _ink : [_ink colorWithAlphaComponent:0.75];
        [lineColor setStroke];
        NSBezierPath *ground = [NSBezierPath bezierPath];
        ground.lineWidth = 1.15;
        ground.lineCapStyle = NSLineCapStyleRound;
        [ground moveToPoint:NSMakePoint(10.5, 22.0)];
        [ground lineToPoint:NSMakePoint(21.5, 22.0)];
        [ground stroke];

        NSBezierPath *body = [NSBezierPath bezierPath];
        body.lineWidth = 1.15;
        body.lineCapStyle = NSLineCapStyleRound;
        body.lineJoinStyle = NSLineJoinStyleRound;
        [body moveToPoint:NSMakePoint(-3.2, -9.6)];
        [body lineToPoint:NSMakePoint(3.2, -9.6)];
        [body lineToPoint:NSMakePoint(2.2, -8.5)];
        [body lineToPoint:NSMakePoint(2.2, -5.0)];
        [body lineToPoint:NSMakePoint(3.8, -3.2)];
        [body lineToPoint:NSMakePoint(-3.8, -3.2)];
        [body lineToPoint:NSMakePoint(-2.2, -5.0)];
        [body lineToPoint:NSMakePoint(-2.2, -8.5)];
        [body closePath];

        NSBezierPath *needle = [NSBezierPath bezierPath];
        needle.lineWidth = 1.15;
        needle.lineCapStyle = NSLineCapStyleRound;
        [needle moveToPoint:NSMakePoint(0.0, -3.2)];
        [needle lineToPoint:NSMakePoint(0.0, 0.0)];

        [NSGraphicsContext saveGraphicsState];
        NSAffineTransform *t = [NSAffineTransform transform];
        if (_pinned) {
            [t translateXBy:16.0 yBy:22.0];
        } else {
            [t translateXBy:16.0 yBy:14.8];
            [t rotateByDegrees:28.0];
            [t translateXBy:0.0 yBy:4.8];
        }
        [t concat];
        if (_pinned) {
            [[_ink colorWithAlphaComponent:0.22] setFill];
            [body fill];
        }
        [_ink setStroke];
        [body stroke];
        [needle stroke];
        [NSGraphicsContext restoreGraphicsState];
        return;
    } else { [p moveToPoint:NSMakePoint(12,12)]; [p lineToPoint:NSMakePoint(20,20)]; [p moveToPoint:NSMakePoint(20,12)]; [p lineToPoint:NSMakePoint(12,20)]; }
    [p stroke];
}
@end

@interface JNPanel : NSPanel @end
@implementation JNPanel
- (BOOL)canBecomeKeyWindow { return YES; }
- (BOOL)canBecomeMainWindow { return NO; }
@end
@interface JNBar : NSView
@property(nonatomic, weak) JNNote *note;
@property(nonatomic, strong) NSColor *paper;
@property(nonatomic, strong) NSColor *ink;
@property(nonatomic, copy) NSString *caption;
@end
@implementation JNBar
- (BOOL)isFlipped { return YES; }
- (void)drawRect:(NSRect)dirty {
    [self.paper setFill]; NSRectFill(NSIntersectionRect(dirty,self.bounds));
    NSMutableParagraphStyle *style=[NSMutableParagraphStyle new]; style.lineBreakMode=NSLineBreakByTruncatingTail;
    [self.caption drawInRect:NSMakeRect(36,7,MAX(0,self.bounds.size.width-170),22)
        withAttributes:@{NSFontAttributeName:JNFont(14,YES), NSForegroundColorAttributeName:self.ink, NSParagraphStyleAttributeName:style}];
    [NSColor.blackColor setFill]; NSRectFill(NSMakeRect(0,31,self.bounds.size.width,1));
}
- (void)mouseDown:(NSEvent *)event {
    if (event.clickCount == 2) [self.note rename:nil];
    else [self.window performWindowDragWithEvent:event];
}
- (void)rightMouseDown:(NSEvent *)event { [NSMenu popUpContextMenu:self.note.contextMenu withEvent:event forView:self]; }
@end
@interface JNText : NSTextView
@property(nonatomic, weak) JNNote *note;
@property(nonatomic) BOOL pasting, pasteOverflow;
@end
@implementation JNText { CGFloat _wheelAmount, _pinchAmount; NSRange _lastSelection; }
- (void)rightMouseDown:(NSEvent *)event { [self.note showPalette:event]; }
- (void)keyDown:(NSEvent *)event {
    if(event.keyCode==36 || event.keyCode==76) {
        if([self.note insertNewlineWithShift:(event.modifierFlags&NSEventModifierFlagShift)!=0]) return;
    }
    if((event.modifierFlags&NSEventModifierFlagCommand) && ([event.charactersIgnoringModifiers isEqual:@"="] || [event.charactersIgnoringModifiers isEqual:@"+"])) { [self.note resizeBy:1]; return; }
    if(event.keyCode==96) { [self.note.app reload:nil]; return; }
    [super keyDown:event];
}
- (void)scrollWheel:(NSEvent *)event {
    if(!(event.modifierFlags&NSEventModifierFlagCommand)) { [super scrollWheel:event]; return; }
    if(!NSEqualRanges(_lastSelection,self.selectedRange) || event.phase==NSEventPhaseBegan) _wheelAmount=0;
    _lastSelection=self.selectedRange; _wheelAmount+=event.scrollingDeltaY/(event.hasPreciseScrollingDeltas?10:1);
    while(fabs(_wheelAmount)>=1) { CGFloat step=_wheelAmount>0?1:-1; [self.note resizeBy:step]; _wheelAmount-=step; }
}
- (void)magnifyWithEvent:(NSEvent *)event {
    if(!NSEqualRanges(_lastSelection,self.selectedRange) || event.phase==NSEventPhaseBegan) _pinchAmount=0;
    _lastSelection=self.selectedRange; _pinchAmount+=event.magnification*10;
    while(fabs(_pinchAmount)>=1) { CGFloat step=_pinchAmount>0?1:-1; [self.note resizeBy:step]; _pinchAmount-=step; }
}
- (void)paste:(id)sender { [self pasteAsPlainText:sender]; }
- (BOOL)readSelectionFromPasteboard:(NSPasteboard *)pasteboard type:(NSPasteboardType)type {
    self.pasting=YES; self.pasteOverflow=NO;
    BOOL result=[super readSelectionFromPasteboard:pasteboard type:type];
    self.pasting=NO;
    if (self.pasteOverflow) {
        NSAlert *alert=[NSAlert new]; alert.messageText=@"The pasted text does not fit in this note";
        alert.informativeText=@"Enlarge the note, paste less text, or enable Scrollable text from the note bar menu.";
        [alert addButtonWithTitle:@"OK"]; [alert runModal];
    }
    return result;
}
- (void)mouseDown:(NSEvent *)event {
    NSPoint point = [self convertPoint:event.locationInWindow fromView:nil];
    NSUInteger index = [self characterIndexForInsertionAtPoint:point];
    if (index < self.string.length) {
        unichar c = [self.string characterAtIndex:index];
        if (c == 0x2610 || c == 0x2611) {
            NSRect glyph = [self firstRectForCharacterRange:NSMakeRange(index,1) actualRange:NULL];
            NSPoint screen = [self.window convertPointToScreen:event.locationInWindow];
            if (NSPointInRect(screen,glyph)) { [self.note toggleChecklistAt:index]; return; }
        }
    }
    [super mouseDown:event];
}
@end

static NSUInteger countLeadingSpaces(NSString *str, NSUInteger start, NSUInteger end) {
    NSUInteger sp = 0;
    while (start + sp < end && [str characterAtIndex:start + sp] == ' ' && sp < 255) ++sp;
    return sp;
}

static BOOL lineHasCheckbox(NSString *str, NSRange lineContentRange, NSUInteger *outIndent, BOOL *outChecked, NSUInteger *outPrefixLen) {
    NSUInteger end = NSMaxRange(lineContentRange);
    NSUInteger sp = countLeadingSpaces(str, lineContentRange.location, end);
    NSUInteger boxPos = lineContentRange.location + sp;
    if (boxPos < end) {
        unichar ch = [str characterAtIndex:boxPos];
        if (ch == 0x2610 || ch == 0x2611) {
            NSUInteger rem = end - boxPos;
            if (rem == 1 || [str characterAtIndex:boxPos + 1] == ' ') {
                if (outIndent) *outIndent = sp;
                if (outChecked) *outChecked = (ch == 0x2611);
                if (outPrefixLen) *outPrefixLen = (rem == 1 ? 1 : 2);
                return YES;
            }
        }
    }
    return NO;
}

static const NSTimeInterval kSaveDebounceInterval = 0.75;
static const CGFloat kConflictBarHeight = 28.0;

@implementation JNNote {
    JNBar *_bar;
    JNBorder *_border;
    JNConflictBar *_conflictBar;
    NSTextField *_conflictLabel;
    NSButton *_conflictPrimaryButton, *_conflictSecondaryButton;
    NSScrollView *_scroll;
    NSTimer *_saveTimer;
    BOOL _dirty, _layoutDirty, _ready, _collapsed, _pinned, _transforming;
    BOOL _externalConflict, _externalDeleted;
    BOOL _showingConflictAlert, _conflictAlertDismissed;
    CGFloat _expandedHeight;
    NSInteger _palette, _color;
    BOOL _saveFailed, _scrolling;
    JNPalette *_picker;
    JNShortcutsHint *_shortcutsHint;
    JNBarButton *_foldButton, *_dateButton, *_helpButton, *_pinButton, *_closeButton;
    NSTextStorage *_measureText;
    NSLayoutManager *_measureLayout;
    NSTextContainer *_measureContainer;
}
- (BOOL)scrolling { return _scrolling; }
- (BOOL)collapsed { return _collapsed; }
- (BOOL)pinned { return _pinned; }
- (BOOL)dirty { return _dirty; }
- (BOOL)saveFailed { return _saveFailed; }
- (BOOL)externalConflict { return _externalConflict; }
- (BOOL)externalDeleted { return _externalDeleted; }
- (BOOL)conflictAlertDismissed { return _conflictAlertDismissed; }

- (NSColor *)currentInk {
    return JNColor(palette_ink((int)_palette, (int)_color));
}

- (NSDictionary<NSAttributedStringKey, id> *)checkboxPrefixAttributesForType:(MdBlockType)blockType {
    NSMutableDictionary *attrs = [JNMarkdownAttributes(MD_BLOCK_PARAGRAPH, MD_STYLE_NONE, [self currentInk]) mutableCopy];
    attrs[JNBlockTypeAttributeName] = @(blockType);
    return attrs;
}

- (instancetype)initWithRecord:(JNRecord *)record app:(JNApp *)app fresh:(BOOL)fresh error:(NSError **)error {
    NSDictionary *s = record.settings;
    CGFloat width = bounded(s[@"mac_width"] ?: s[@"width"],300,180,4096);
    CGFloat height = bounded(s[@"mac_height"] ?: s[@"height"],240,100,4096);
    NSRect frame = NSMakeRect(120 + app.notes.count*24,120 + app.notes.count*24,width,height);
    if (s[@"mac_x"] && s[@"mac_y"]) frame.origin = NSMakePoint([s[@"mac_x"] doubleValue],[s[@"mac_y"] doubleValue]);
    JNPanel *panel = [[JNPanel alloc] initWithContentRect:frame styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskResizable
        backing:NSBackingStoreBuffered defer:NO];
    if (!(self = [super initWithWindow:panel])) return nil;
    _record = record; _app = app; _expandedHeight = height;
    _scrolling=[(fresh ? app.store.preferences[@"scroll"] : s[@"scroll"]) boolValue];
    _pinned = s[@"pinned"] ? [s[@"pinned"] boolValue] : YES;
    _palette = bounded(s[@"palette"],0,0,PALETTE_COUNT-1);
    _color = bounded(s[@"color"],0,0,PALETTE_SIZES[_palette]-1);
    panel.appearance=[NSAppearance appearanceNamed:NSAppearanceNameAqua]; panel.title = @"Jotilla MD"; panel.hasShadow=YES; panel.level = _pinned ? NSFloatingWindowLevel : NSNormalWindowLevel;
    panel.hidesOnDeactivate = NO; panel.releasedWhenClosed = NO; panel.delegate = self;
    panel.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorFullScreenNone;
    panel.minSize = NSMakeSize(180,100); panel.alphaValue = bounded(s[@"opacity"],100,60,100)/100.0;
    _bar = [[JNBar alloc] initWithFrame:NSMakeRect(0,height-32,width,32)];
    _bar.note = self; _bar.autoresizingMask = NSViewWidthSizable | NSViewMinYMargin;
    [panel.contentView addSubview:_bar];
    NSArray *actions = @[NSStringFromSelector(@selector(chooseDate:)),NSStringFromSelector(@selector(toggleShortcutsHint:)),NSStringFromSelector(@selector(togglePin:)),NSStringFromSelector(@selector(fold:)),NSStringFromSelector(@selector(close))];
    NSInteger tags[] = {0, 3, 4, 1, 2};
    CGFloat xs[] = {0, width - 128, width - 96, width - 64, width - 32};
    NSArray *tips = @[@"Assign a day", NSNull.null, @"Pinned on top — click to unpin", @"Fold or expand", @"Close and keep in archive"];
    NSArray *a11yLabels = @[@"Assign a day", @"Keyboard shortcuts", @"Pin note on top", @"Fold or expand", @"Close and keep in archive"];
    for (NSUInteger i = 0; i < 5; ++i) {
        JNBarButton *button = [[JNBarButton alloc] initWithFrame:NSMakeRect(xs[i], 0, 32, 32)];
        button.target = self;
        button.action = NSSelectorFromString(actions[i]);
        button.tag = tags[i];
        button.bordered = NO;
        button.autoresizingMask = i == 0 ? NSViewMaxXMargin : NSViewMinXMargin;
        if (tips[i] != NSNull.null) button.toolTip = tips[i];
        [button setAccessibilityLabel:a11yLabels[i]];
        if (tags[i] == 3) {
            [button setAccessibilityHelp:[JNShortcutsHint accessibilitySummary]];
            __weak JNNote *weakSelf = self;
            button.onHoverChanged = ^(BOOL hovered) {
                [weakSelf helpButtonHoverChanged:hovered];
            };
            _helpButton = button;
        } else if (tags[i] == 0) {
            _dateButton = button;
        } else if (tags[i] == 4) {
            _pinButton = button;
        } else if (tags[i] == 1) {
            _foldButton = button;
        } else if (tags[i] == 2) {
            _closeButton = button;
        }
        [_bar addSubview:button];
    }
    _conflictBar = [[JNConflictBar alloc] initWithFrame:NSMakeRect(1, height - 32 - kConflictBarHeight, width - 2, kConflictBarHeight)];
    _conflictBar.autoresizingMask = NSViewWidthSizable | NSViewMinYMargin;
    _conflictBar.hidden = YES;
    _conflictLabel = [NSTextField labelWithString:@"Changed externally"];
    _conflictLabel.font = [NSFont systemFontOfSize:11 weight:NSFontWeightSemibold];
    _conflictLabel.textColor = NSColor.blackColor;
    _conflictLabel.lineBreakMode = NSLineBreakByTruncatingTail;
    [_conflictBar addSubview:_conflictLabel];
    _conflictPrimaryButton = [NSButton buttonWithTitle:@"Reload" target:self action:@selector(resolveConflictReload:)];
    _conflictPrimaryButton.controlSize = NSControlSizeMini;
    _conflictPrimaryButton.bezelStyle = NSBezelStyleRounded;
    _conflictPrimaryButton.font = [NSFont systemFontOfSize:11];
    [_conflictBar addSubview:_conflictPrimaryButton];
    _conflictSecondaryButton = [NSButton buttonWithTitle:@"Keep" target:self action:@selector(resolveConflictKeep:)];
    _conflictSecondaryButton.controlSize = NSControlSizeMini;
    _conflictSecondaryButton.bezelStyle = NSBezelStyleRounded;
    _conflictSecondaryButton.font = [NSFont systemFontOfSize:11];
    [_conflictBar addSubview:_conflictSecondaryButton];
    [panel.contentView addSubview:_conflictBar];
    _scroll = [[NSScrollView alloc] initWithFrame:NSMakeRect(1,1,width-2,height-33)];
    _scroll.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable; _scroll.hasVerticalScroller = NO;
    JNText *editor = [[JNText alloc] initWithFrame:_scroll.contentView.bounds]; editor.note = self;
    editor.minSize = NSMakeSize(0,0); editor.maxSize = NSMakeSize(CGFLOAT_MAX,CGFLOAT_MAX);
    editor.verticallyResizable = YES; editor.horizontallyResizable = NO;
    editor.autoresizingMask = NSViewWidthSizable;
    editor.textContainer.containerSize = NSMakeSize(width,CGFLOAT_MAX); editor.textContainer.widthTracksTextView = YES;
    editor.textContainerInset = NSMakeSize(10,8); editor.richText = YES; editor.importsGraphics = NO;
    editor.allowsUndo = YES; editor.delegate = self;
    editor.automaticQuoteSubstitutionEnabled = NO; editor.automaticDashSubstitutionEnabled = NO;
    _editor = editor; _scroll.documentView = editor; [panel.contentView addSubview:_scroll];
    NSAttributedString *text = fresh ? [[NSAttributedString alloc] initWithString:@""] : [app.store read:record error:error];
    if (!text) return nil;
    if (!fresh) {
        _palette = bounded(record.settings[@"palette"], 0, 0, PALETTE_COUNT - 1);
        _color = bounded(record.settings[@"color"], 0, 0, PALETTE_SIZES[_palette] - 1);
    }
    [editor.textStorage setAttributedString:text];
    if (!text.length) {
        editor.typingAttributes = JNMarkdownAttributes(MD_BLOCK_PARAGRAPH, MD_STYLE_NONE, [self currentInk]);
    }
    _border=[[JNBorder alloc] initWithFrame:panel.contentView.bounds]; _border.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable; [panel.contentView addSubview:_border];
    [self layoutContentViews];
    [self applyTheme]; [editor.undoManager removeAllActions];
    NSRect visible = (NSScreen.mainScreen ?: NSScreen.screens.firstObject).visibleFrame;
    for (NSScreen *screen in NSScreen.screens) if (NSIntersectsRect(NSMakeRect(frame.origin.x,NSMaxY(frame)-32,width,32),screen.visibleFrame)) { visible = screen.visibleFrame; break; }
    frame.size.width = MIN(frame.size.width,visible.size.width); frame.size.height = MIN(frame.size.height,visible.size.height);
    frame.origin.x = MAX(NSMinX(visible),MIN(frame.origin.x,NSMaxX(visible)-frame.size.width));
    frame.origin.y = MAX(NSMinY(visible),MIN(frame.origin.y,NSMaxY(visible)-frame.size.height));
    [panel setFrame:frame display:NO]; _expandedHeight = frame.size.height;
    if ([s[@"collapsed"] boolValue]) [self fold:nil];
    /* Native scrolling needs no scroller or reserved gutter, including for
       imported notes whose text is taller than this display. */
    _scroll.hasVerticalScroller=NO; _scroll.hasHorizontalScroller=NO;
    _ready = YES; _layoutDirty = fresh;
    return self;
}
- (void)dealloc { [_saveTimer invalidate]; [_shortcutsHint hide]; }
- (void)detach {
    [_shortcutsHint hide];
    [_picker close];
    _ready = NO; [_saveTimer invalidate]; _saveTimer = nil;
    [_editor.undoManager removeAllActions]; _editor.delegate = nil; self.window.delegate = nil;
    [self.window orderOut:nil];
}
- (NSRect)helpButtonScreenRect {
    if (!_helpButton || !self.window) return NSZeroRect;
    NSRect winRect = [_helpButton convertRect:_helpButton.bounds toView:nil];
    return [self.window convertRectToScreen:winRect];
}
- (JNShortcutsHint *)ensureShortcutsHint {
    if (!_shortcutsHint) _shortcutsHint = [[JNShortcutsHint alloc] initWithNote:self];
    return _shortcutsHint;
}
- (void)helpButtonHoverChanged:(BOOL)hovered {
    if (!_ready) return;
    if (hovered) {
        [[self ensureShortcutsHint] noteButtonHoverChanged:YES anchorRect:[self helpButtonScreenRect]];
    } else {
        [_shortcutsHint noteButtonHoverChanged:NO anchorRect:[self helpButtonScreenRect]];
    }
}
- (void)toggleShortcutsHint:(id)sender {
    (void)sender;
    if (!_ready) return;
    [[self ensureShortcutsHint] togglePinnedRelativeToRect:[self helpButtonScreenRect]];
}
- (void)layoutContentViews {
    NSView *content = self.window.contentView;
    if (!content) return;
    CGFloat w = content.bounds.size.width;
    CGFloat h = content.bounds.size.height;
    if (_externalConflict && !_collapsed && h > 33 + kConflictBarHeight) {
        CGFloat cw = MAX(0, w - 2);
        _conflictBar.hidden = NO;
        _conflictBar.frame = NSMakeRect(1, h - 32 - kConflictBarHeight, cw, kConflictBarHeight);
        CGFloat secW = 54, priW = 58;
        _conflictSecondaryButton.frame = NSMakeRect(MAX(0, cw - 6 - secW), 4, secW, 20);
        _conflictPrimaryButton.frame = NSMakeRect(MAX(0, cw - 6 - secW - 4 - priW), 4, priW, 20);
        _conflictLabel.frame = NSMakeRect(8, 6, MAX(20, cw - 6 - secW - 4 - priW - 12), 16);
        _scroll.frame = NSMakeRect(1, 1, cw, MAX(20, h - 33 - kConflictBarHeight));
    } else {
        _conflictBar.hidden = YES;
        _scroll.frame = NSMakeRect(1, 1, MAX(0, w - 2), MAX(20, h - 33));
    }
}
- (void)applyTheme {
    NSColor *paper = JNColor(PALETTES[_palette][_color]), *ink = [self currentInk];
    self.window.backgroundColor = paper; _editor.backgroundColor = paper; _scroll.backgroundColor = paper;
    [_editor.undoManager disableUndoRegistration];
    [_editor.textStorage addAttribute:NSForegroundColorAttributeName value:ink range:NSMakeRange(0,_editor.string.length)];
    [_editor.undoManager enableUndoRegistration];
    _editor.insertionPointColor = ink;
    NSMutableDictionary *typing = [_editor.typingAttributes mutableCopy];
    typing[NSForegroundColorAttributeName] = ink;
    if (!typing[JNBlockTypeAttributeName]) typing[JNBlockTypeAttributeName] = @(MD_BLOCK_PARAGRAPH);
    if (!typing[JNInlineStyleAttributeName]) typing[JNInlineStyleAttributeName] = @(MD_STYLE_NONE);
    if (!typing[NSFontAttributeName]) typing[NSFontAttributeName] = JNMarkdownFont(MD_BLOCK_PARAGRAPH, MD_STYLE_NONE);
    _editor.typingAttributes = typing;
    BOOL conflictHeader = _externalConflict && _collapsed;
    _bar.paper = conflictHeader ? JNColor(RGB(247, 224, 178)) : JNColor(_saveFailed ? RGB(235,161,151) : palette_bar(PALETTES[_palette][_color]));
    _bar.ink = (conflictHeader || _saveFailed) ? NSColor.blackColor : JNColor(palette_bar_ink((int)_palette,(int)_color));
    _record.settings[@"palette"]=@(_palette).stringValue; _record.settings[@"color"]=@(_color).stringValue;
    NSString *caption = _record.displayTitle.length ? _record.displayTitle : _record.title;
    self.window.title = caption.length ? caption : @"Jotilla MD";
    _bar.caption = conflictHeader ? (_externalDeleted ? @"Removed externally" : @"Changed externally") : (_saveFailed ? @"Save failed — retry from menu" : caption);
    _bar.needsDisplay = YES;
    for (JNBarButton *button in _bar.subviews) { button.ink=_bar.ink; button.needsDisplay=YES; }
    _foldButton.folded=_collapsed; _pinButton.pinned=_pinned; _dateButton.assigned=_record.day!=0;
    _pinButton.toolTip=_pinned ? @"Pinned on top — click to unpin" : @"Unpinned — click to keep on top";
    _dateButton.toolTip=_record.day ? [NSString stringWithFormat:@"%04lu-%02lu-%02lu — change day",(unsigned long)(_record.day/10000),(unsigned long)(_record.day/100%100),(unsigned long)(_record.day%100)] : @"Assign a day";
}
- (void)schedule {
    [_saveTimer invalidate];
    _saveTimer = nil;
    if (_externalConflict) {
        if (_conflictAlertDismissed || _showingConflictAlert) return;
        __weak JNNote *weakSelf = self;
        _saveTimer = [NSTimer scheduledTimerWithTimeInterval:kSaveDebounceInterval repeats:NO block:^(NSTimer *timer) {
            (void)timer;
            JNNote *note = weakSelf;
            if (note) [note presentConflictAlertIfNeeded];
        }];
        return;
    }
    __weak JNNote *weakSelf = self;
    _saveTimer = [NSTimer scheduledTimerWithTimeInterval:kSaveDebounceInterval repeats:NO block:^(NSTimer *timer) {
        (void)timer; NSError *error = nil; JNNote *note = weakSelf;
        if (note && ![note flush:&error]) {
            if (note.externalConflict) {
                [note presentConflictAlertIfNeeded];
            } else {
                note->_bar.caption = @"Save failed — retry from menu";
                note->_bar.needsDisplay = YES;
                JNError(error);
            }
        }
    }];
}

- (void)tryMarkdownInputTrigger {
    NSRange sel = _editor.selectedRange;
    if (sel.length != 0 || sel.location == 0) return;
    NSString *str = _editor.string;
    if ([str characterAtIndex:sel.location - 1] != ' ') return;

    NSRange fullLine = [str lineRangeForRange:sel];
    BOOL hasNL = fullLine.length > 0 && [str characterAtIndex:NSMaxRange(fullLine) - 1] == '\n';
    NSUInteger lineEnd = NSMaxRange(fullLine) - (hasNL ? 1 : 0);
    NSUInteger prefixLen = sel.location - fullLine.location;
    NSString *prefix = [str substringWithRange:NSMakeRange(fullLine.location, prefixLen)];

    if (lineHasCheckbox(str, NSMakeRange(fullLine.location, lineEnd - fullLine.location), NULL, NULL, NULL)) return;

    MdBlockType targetBlock = MD_BLOCK_PARAGRAPH;
    NSUInteger triggerLen = 0;
    NSUInteger indent = 0;
    if ([prefix isEqual:@"# "]) { targetBlock = MD_BLOCK_H1; triggerLen = 2; }
    else if ([prefix isEqual:@"## "]) { targetBlock = MD_BLOCK_H2; triggerLen = 3; }
    else if ([prefix isEqual:@"### "]) { targetBlock = MD_BLOCK_H3; triggerLen = 4; }
    else {
        indent = countLeadingSpaces(str, fullLine.location, sel.location);
        NSString *afterIndent = [prefix substringFromIndex:indent];
        if ([afterIndent isEqual:@"- [ ] "]) { targetBlock = MD_BLOCK_CHECKBOX_UNCHECKED; triggerLen = 6; }
        else if ([afterIndent isEqual:@"- [x] "] || [afterIndent isEqual:@"- [X] "]) { targetBlock = MD_BLOCK_CHECKBOX_CHECKED; triggerLen = 6; }
    }
    if (targetBlock == MD_BLOCK_PARAGRAPH) return;

    NSColor *ink = [self currentInk];
    NSRange replaceTarget = NSMakeRange(fullLine.location, lineEnd - fullLine.location);
    NSMutableAttributedString *replacement = [NSMutableAttributedString new];
    NSUInteger newCaretOffset = 0;

    if (targetBlock == MD_BLOCK_CHECKBOX_UNCHECKED || targetBlock == MD_BLOCK_CHECKBOX_CHECKED) {
        NSMutableString *boxPrefix = [NSMutableString stringWithCapacity:indent + 2];
        for (NSUInteger i = 0; i < indent; ++i) [boxPrefix appendString:@" "];
        [boxPrefix appendString:(targetBlock == MD_BLOCK_CHECKBOX_CHECKED) ? @"\u2611 " : @"\u2610 "];
        [replacement appendAttributedString:[[NSAttributedString alloc] initWithString:boxPrefix attributes:[self checkboxPrefixAttributesForType:targetBlock]]];
        newCaretOffset = indent + 2;
    }

    NSUInteger restStart = fullLine.location + indent + triggerLen;
    if (restStart < lineEnd) {
        NSRange restRange = NSMakeRange(restStart, lineEnd - restStart);
        [_editor.textStorage enumerateAttributesInRange:restRange options:0 usingBlock:^(NSDictionary<NSAttributedStringKey,id> *attrs, NSRange sub, BOOL *stop) {
            (void)stop;
            uint8_t st = (uint8_t)[(attrs[JNInlineStyleAttributeName] ?: @(MD_STYLE_NONE)) unsignedCharValue];
            [replacement appendAttributedString:[[NSAttributedString alloc] initWithString:[str substringWithRange:sub]
                                                                                attributes:JNMarkdownAttributes(targetBlock, st, ink)]];
        }];
    }

    _transforming = YES;
    [_editor breakUndoCoalescing];
    [self replaceRange:replaceTarget with:replacement];
    _editor.selectedRange = NSMakeRange(fullLine.location + newCaretOffset, 0);
    _editor.typingAttributes = JNMarkdownAttributes(targetBlock, MD_STYLE_NONE, ink);
    _transforming = NO;
}

- (void)textDidChange:(NSNotification *)notification {
    (void)notification;
    if (!_ready) return;
    _dirty = YES;
    if (_externalConflict && _conflictAlertDismissed) _conflictAlertDismissed = NO;
    if (!_transforming && ![_editor.undoManager isUndoing] && ![_editor.undoManager isRedoing] && !_editor.hasMarkedText) {
        [self tryMarkdownInputTrigger];
    }
    [self schedule];
}

- (void)windowDidBecomeKey:(NSNotification *)notification {
    (void)notification;
    if (_ready) {
        [self.app rememberNote:self];
        [self reloadIfChangedExternallyWhileClean];
    }
}
- (void)windowDidResignKey:(NSNotification *)notification {
    (void)notification;
    [_shortcutsHint hide];
    if (_ready && !_externalConflict && !_showingConflictAlert) {
        NSError *error = nil;
        if (![self flush:&error]) {
            if (_externalConflict) [self presentConflictAlertIfNeeded];
            else JNError(error);
        }
    }
}
- (void)windowDidChangeScreen:(NSNotification *)notification { (void)notification; [_shortcutsHint hide]; [_picker close]; }
- (void)windowDidResize:(NSNotification *)notification { (void)notification; [_shortcutsHint hide]; [self layoutContentViews]; [self geometryChanged]; }
- (void)windowDidMove:(NSNotification *)notification { (void)notification; [_shortcutsHint hide]; [self geometryChanged]; }
- (void)geometryChanged { if (_ready) { _layoutDirty = YES; [self schedule]; } }
- (void)populateSettingsFromWindow {
    NSRect frame = self.window.frame;
    if (!_collapsed) _expandedHeight = frame.size.height;
    NSMutableDictionary *s = _record.settings;
    s[@"mac_x"] = @((NSInteger)llround(frame.origin.x)).stringValue; s[@"mac_y"] = @((NSInteger)llround(frame.origin.y)).stringValue;
    s[@"mac_width"] = @((NSInteger)llround(frame.size.width)).stringValue; s[@"mac_height"] = @((NSInteger)llround(_expandedHeight)).stringValue;
    s[@"open"] = @"1"; s[@"collapsed"] = _collapsed ? @"1" : @"0"; s[@"pinned"] = _pinned ? @"1" : @"0";
    s[@"palette"] = @(_palette).stringValue; s[@"color"] = @(_color).stringValue;
    s[@"scroll"] = _scrolling ? @"1" : @"0";
    s[@"opacity"] = @((int)round(self.window.alphaValue*100)).stringValue;
}
- (BOOL)flush:(NSError **)error {
    [_saveTimer invalidate]; _saveTimer = nil;
    if (_externalConflict) {
        if (error) {
            *error = [NSError errorWithDomain:@"Jotilla" code:1 userInfo:@{NSLocalizedDescriptionKey:@"This note changed outside Jotilla MD. Reload from Disk, Overwrite Disk, or Keep Open to resolve the conflict."}];
        }
        return NO;
    }
    if (!_dirty && !_layoutDirty) return YES;
    [self populateSettingsFromWindow];
    BOOL exists = [NSFileManager.defaultManager fileExistsAtPath:[self.app.store URLForRecord:_record].path];
    BOOL ok = _dirty ? [self.app.store save:_record text:_editor.textStorage error:error] : !exists || [self.app.store saveMetadata:error];
    if (!ok && _dirty && self.app.store.lastSaveConflict) {
        BOOL deleted = ![NSFileManager.defaultManager fileExistsAtPath:[self.app.store URLForRecord:_record].path];
        _saveFailed = YES;
        [self notifyExternalConflictDeleted:deleted];
        return NO;
    }
    _saveFailed=!ok;
    if(!ok) [self applyTheme];
    if (ok) { BOOL changed = _dirty; _dirty = _layoutDirty = NO; [self applyTheme]; if (changed) [self.app changedRecord:_record]; }
    return ok;
}
- (void)rebindRecord:(JNRecord *)record {
    _record = record;
    if (!_dirty) {
        _palette = bounded(record.settings[@"palette"], _palette, 0, PALETTE_COUNT - 1);
        _color = bounded(record.settings[@"color"], _color, 0, PALETTE_SIZES[_palette] - 1);
    }
    [self applyTheme];
}
- (BOOL)reloadFromStore:(NSError **)error {
    NSAttributedString *text = [self.app.store reloadRecord:_record error:error];
    if (!text) return NO;

    NSRange savedSel = _editor.selectedRange;
    NSPoint savedScroll = _scroll.contentView.bounds.origin;

    _palette = bounded(_record.settings[@"palette"], 0, 0, PALETTE_COUNT - 1);
    _color = bounded(_record.settings[@"color"], 0, 0, PALETTE_SIZES[_palette] - 1);

    _ready = NO;
    [_saveTimer invalidate]; _saveTimer = nil;
    [_editor.textStorage setAttributedString:text];
    _measureText = nil;
    [_editor.undoManager removeAllActions];

    NSUInteger clampedLoc = MIN(savedSel.location, _editor.string.length);
    _editor.selectedRange = NSMakeRange(clampedLoc, 0);
    if (!_editor.string.length) {
        _editor.typingAttributes = JNMarkdownAttributes(MD_BLOCK_PARAGRAPH, MD_STYLE_NONE, [self currentInk]);
    } else {
        NSUInteger attrIdx = clampedLoc > 0 ? clampedLoc - 1 : 0;
        NSDictionary *attrs = [_editor.textStorage attributesAtIndex:attrIdx effectiveRange:NULL];
        if (attrs.count) _editor.typingAttributes = attrs;
    }

    _dirty = NO;
    _layoutDirty = NO;
    _saveFailed = NO;
    _externalConflict = NO;
    _externalDeleted = NO;
    _conflictAlertDismissed = NO;
    _ready = YES;

    [self layoutContentViews];
    [self applyTheme];

    if (_scrolling) {
        CGFloat maxY = MAX(0, _editor.bounds.size.height - _scroll.contentSize.height);
        NSPoint target = NSMakePoint(0, MIN(savedScroll.y, maxY));
        [_scroll.contentView scrollToPoint:target];
        [_scroll reflectScrolledClipView:_scroll.contentView];
    }
    return YES;
}
- (BOOL)reloadIfChangedExternallyWhileClean {
    if (!_ready || _dirty || _externalConflict || !_record.persisted) return NO;
    if (![self.app.store recordChangedOnDisk:_record]) return NO;
    if (![self reloadFromStore:NULL]) return NO;
    [self.app changedRecord:_record];
    return YES;
}
- (void)notifyExternalConflictDeleted:(BOOL)deleted {
    [_saveTimer invalidate];
    _saveTimer = nil;
    _externalConflict = YES;
    _externalDeleted = deleted;
    if (deleted) {
        _conflictLabel.stringValue = @"Removed externally";
        _conflictPrimaryButton.title = @"Keep";
        _conflictPrimaryButton.action = @selector(resolveConflictKeep:);
        _conflictSecondaryButton.title = @"Close";
        _conflictSecondaryButton.action = @selector(resolveConflictClose:);
    } else {
        _conflictLabel.stringValue = @"Changed externally";
        _conflictPrimaryButton.title = @"Reload";
        _conflictPrimaryButton.action = @selector(resolveConflictReload:);
        _conflictSecondaryButton.title = @"Keep";
        _conflictSecondaryButton.action = @selector(resolveConflictKeep:);
    }
    [self layoutContentViews];
    [self applyTheme];
}
- (void)presentConflictAlertIfNeeded {
    if (!_externalConflict || _showingConflictAlert || _conflictAlertDismissed) return;
    _showingConflictAlert = YES;
    JNConflictChoice choice = JNConflictChoiceKeepOpen;
    if (self.app.conflictPromptHandler) {
        choice = self.app.conflictPromptHandler(self, _externalDeleted);
    } else {
        NSAlert *alert = [NSAlert new];
        alert.alertStyle = NSAlertStyleWarning;
        if (_externalDeleted) {
            alert.messageText = @"This note was removed outside Jotilla MD";
            alert.informativeText = @"Choose how to resolve the conflict:\n• Overwrite Disk recreates the file with your edits.\n• Close Note discards your edits and closes this window.\n• Keep Open closes this alert without retrying autosave.";
            [alert addButtonWithTitle:@"Overwrite Disk"];
            [alert addButtonWithTitle:@"Close Note"];
            [alert addButtonWithTitle:@"Keep Open"];
            NSModalResponse r = [alert runModal];
            if (r == NSAlertFirstButtonReturn) choice = JNConflictChoiceOverwrite;
            else if (r == NSAlertSecondButtonReturn) choice = JNConflictChoiceReload;
            else choice = JNConflictChoiceKeepOpen;
        } else {
            alert.messageText = @"This note changed outside Jotilla MD";
            alert.informativeText = @"Choose how to resolve the conflict:\n• Reload from Disk discards your unsaved edits and loads the updated file.\n• Overwrite Disk saves your edits over the file on disk.\n• Keep Open closes this alert without retrying autosave.";
            [alert addButtonWithTitle:@"Reload from Disk"];
            [alert addButtonWithTitle:@"Overwrite Disk"];
            [alert addButtonWithTitle:@"Keep Open"];
            NSModalResponse r = [alert runModal];
            if (r == NSAlertFirstButtonReturn) choice = JNConflictChoiceReload;
            else if (r == NSAlertSecondButtonReturn) choice = JNConflictChoiceOverwrite;
            else choice = JNConflictChoiceKeepOpen;
        }
    }
    _showingConflictAlert = NO;
    NSError *error = nil;
    if (![self applyConflictChoice:choice error:&error] && error) {
        JNError(error);
    }
}
- (BOOL)applyConflictChoice:(JNConflictChoice)choice error:(NSError **)error {
    if (choice == JNConflictChoiceKeepOpen) {
        [_saveTimer invalidate];
        _saveTimer = nil;
        _conflictAlertDismissed = YES;
        return YES;
    }
    if (choice == JNConflictChoiceReload) {
        if (_externalDeleted) {
            [self resolveConflictClose:nil];
            return YES;
        }
        if (![self reloadFromStore:error]) return NO;
        [self.app changedRecord:_record];
        return YES;
    }
    [_saveTimer invalidate];
    _saveTimer = nil;
    [self populateSettingsFromWindow];
    BOOL ok = [self.app.store forceSave:_record text:_editor.textStorage error:error];
    _saveFailed = !ok;
    if (!ok) {
        [self applyTheme];
        return NO;
    }
    _dirty = NO;
    _layoutDirty = NO;
    _externalConflict = NO;
    _externalDeleted = NO;
    _conflictAlertDismissed = NO;
    [self layoutContentViews];
    [self applyTheme];
    [self.app changedRecord:_record];
    return YES;
}
- (void)resolveConflictReload:(id)sender {
    (void)sender;
    NSError *error = nil;
    if (![self applyConflictChoice:JNConflictChoiceReload error:&error]) {
        JNError(error);
    }
}
- (void)resolveConflictKeep:(id)sender {
    (void)sender;
    NSError *error = nil;
    if (![self applyConflictChoice:JNConflictChoiceOverwrite error:&error]) {
        JNError(error);
    }
}
- (void)resolveConflictClose:(id)sender {
    (void)sender;
    [_saveTimer invalidate];
    _saveTimer = nil;
    _dirty = NO;
    _layoutDirty = NO;
    _saveFailed = NO;
    _externalConflict = NO;
    _externalDeleted = NO;
    _conflictAlertDismissed = NO;
    [self.app.store discardConflictedDeletedRecord:_record];
    [self detach];
    [self.app closeNote:self];
    [self.window close];
}
- (void)showAtPointer:(BOOL)pointer activate:(BOOL)activate {
    if (pointer) {
        NSPoint mouse = NSEvent.mouseLocation; NSRect f = self.window.frame;
        NSScreen *screen = NSScreen.mainScreen;
        for (NSScreen *candidate in NSScreen.screens) if (NSPointInRect(mouse,candidate.frame)) { screen = candidate; break; }
        NSRect v = screen.visibleFrame;
        f.origin = NSMakePoint(MAX(NSMinX(v),MIN(mouse.x,NSMaxX(v)-f.size.width)),MAX(NSMinY(v),MIN(mouse.y-f.size.height,NSMaxY(v)-f.size.height)));
        [self.window setFrame:f display:NO];
    }
    if (activate) { [self.app rememberNote:self]; JNActivate(); [self.window makeKeyAndOrderFront:nil]; [self.window makeFirstResponder:_editor]; }
    else [self.window orderFront:nil];
}
- (BOOL)windowShouldClose:(NSWindow *)sender {
    (void)sender;
    if (_externalConflict || _saveFailed) {
        [_saveTimer invalidate];
        _saveTimer = nil;
        BOOL wasDeleted = _externalDeleted;
        _dirty = NO;
        _layoutDirty = NO;
        _saveFailed = NO;
        _externalConflict = NO;
        _externalDeleted = NO;
        _conflictAlertDismissed = NO;
        if (wasDeleted) {
            [self.app.store discardConflictedDeletedRecord:_record];
        } else {
            _record.settings[@"open"] = @"0";
            [self.app.store saveMetadata:NULL];
        }
        [self detach];
        [self.app closeNote:self];
        return YES;
    }
    NSError *error = nil;
    if (![self flush:&error]) {
        if (_externalConflict) {
            [self presentConflictAlertIfNeeded];
            if (!_externalConflict && !_dirty && self.window.isVisible) {
                _record.settings[@"open"] = @"0";
                [self.app.store saveMetadata:NULL];
                [self detach];
                [self.app closeNote:self];
                return YES;
            }
            return NO;
        }
        JNError(error);
        return NO;
    }
    _record.settings[@"open"] = @"0";
    if (![self.app.store saveMetadata:&error]) { _record.settings[@"open"] = @"1"; JNError(error); return NO; }
    [self detach]; [self.app closeNote:self]; return YES;
}
- (void)close { if ([self windowShouldClose:self.window]) [self.window close]; }
- (void)togglePin:(id)sender {
    (void)sender;
    _pinned = !_pinned;
    self.window.level = _pinned ? NSFloatingWindowLevel : NSNormalWindowLevel;
    [self applyTheme];
    [self geometryChanged];
}
- (void)fold:(id)sender {
    (void)sender; [_shortcutsHint hide]; NSRect f = self.window.frame;
    if (!_collapsed) _expandedHeight = f.size.height;
    CGFloat height = _collapsed ? _expandedHeight : 32;
    f.origin.y += f.size.height-height; f.size.height = height; _collapsed = !_collapsed;
    _scroll.hidden = _collapsed; self.window.minSize = NSMakeSize(180,_collapsed ? 32 : 100);
    [self.window setFrame:f display:YES]; [self layoutContentViews]; [self applyTheme]; [self geometryChanged];
}
- (void)rename:(id)sender {
    (void)sender; NSString *title = JNAsk(@"Note title",_record.title);
    if (!title) return;
    [self setTitleValue:[[JNPlain(title) componentsSeparatedByString:@"\n"] componentsJoinedByString:@" "]];
    _dirty = YES;
    if (_externalConflict && _conflictAlertDismissed) _conflictAlertDismissed = NO;
    [self applyTheme]; [self schedule];
}
- (void)tags:(id)sender {
    (void)sender;
    [self reloadIfChangedExternallyWhileClean];
    NSString *input = JNEditTags(_record,self.app.store);
    if (!input) return; NSError *error = nil;
    NSString *tags = JNNormalizeTags(input,&error);
    if (!tags) { JNError(error); return; }
    _record.tags = tags; _dirty = YES;
    if (_externalConflict && _conflictAlertDismissed) _conflictAlertDismissed = NO;
    NSString *trimmedTitle = [_record.title stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    NSString *trimmedBody = [_editor.string stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    if (_record.persisted || trimmedTitle.length || trimmedBody.length) {
        if (![self flush:&error]) {
            if (_externalConflict) [self presentConflictAlertIfNeeded];
            else JNError(error);
        }
    } else {
        [self schedule];
    }
}
- (void)chooseDate:(id)sender {
    (void)sender;
    if(![_record.title stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet].length && ![_editor.string stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet].length) { JNError([NSError errorWithDomain:@"Jotilla" code:1 userInfo:@{NSLocalizedDescriptionKey:@"Add a title or some text before assigning a day."}]); return; }
    NSAlert *alert = [NSAlert new]; alert.messageText = @"Assign a day";
    [alert addButtonWithTitle:@"Save"]; [alert addButtonWithTitle:@"Remove day"]; [alert addButtonWithTitle:@"Cancel"];
    NSDatePicker *picker = [[NSDatePicker alloc] initWithFrame:NSMakeRect(0,0,300,170)];
    picker.datePickerStyle = NSDatePickerStyleClockAndCalendar; picker.datePickerElements = NSDatePickerElementFlagYearMonthDay;
    NSCalendar *calendar = [[NSCalendar alloc] initWithCalendarIdentifier:NSCalendarIdentifierGregorian];
    picker.calendar = calendar;
    if (_record.day) { NSDateComponents *c = [NSDateComponents new]; c.year = _record.day/10000; c.month = _record.day/100%100; c.day = _record.day%100; picker.dateValue = [calendar dateFromComponents:c]; }
    else picker.dateValue = NSDate.date;
    NSView *accessory=[[NSView alloc] initWithFrame:NSMakeRect(0,0,300,210)]; [accessory addSubview:picker];
    NSDatePicker *typed=[[NSDatePicker alloc] initWithFrame:NSMakeRect(30,180,240,26)]; typed.datePickerStyle=NSDatePickerStyleTextFieldAndStepper; typed.datePickerElements=NSDatePickerElementFlagYearMonthDay; typed.calendar=calendar;
    [typed bind:NSValueBinding toObject:picker withKeyPath:@"dateValue" options:nil]; [accessory addSubview:typed];
    alert.accessoryView = accessory; NSModalResponse response = [alert runModal]; [alert.window makeFirstResponder:nil]; [typed unbind:NSValueBinding];
    if (response == NSAlertThirdButtonReturn) return;
    NSDateComponents *c = [calendar components:NSCalendarUnitYear|NSCalendarUnitMonth|NSCalendarUnitDay fromDate:picker.dateValue];
    unsigned day = response == NSAlertSecondButtonReturn ? 0 : (unsigned)(c.year*10000+c.month*100+c.day);
    if (day && !date_valid(day)) { NSBeep(); return; }
    _record.day = day; _dirty = YES; [self schedule];
}
- (void)replaceRange:(NSRange)range with:(NSAttributedString *)replacement {
    NSAttributedString *before = [_editor.textStorage attributedSubstringFromRange:range];
    NSUInteger nextLength = replacement.length;
    if(!_scrolling && ![_editor.undoManager isUndoing] && ![_editor.undoManager isRedoing]) {
        NSSize size=NSMakeSize(self.window.frame.size.width,_collapsed ? _expandedHeight : self.window.frame.size.height);
        [self prepareMeasure]; [_measureText setAttributedString:_editor.textStorage]; CGFloat beforeHeight=[self measuredHeightAtWidth:size.width];
        NSMutableAttributedString *candidate=[_editor.textStorage mutableCopy]; [candidate replaceCharactersInRange:range withAttributedString:replacement];
        [_measureText setAttributedString:candidate]; CGFloat afterHeight=[self measuredHeightAtWidth:size.width];
        if(afterHeight>size.height+0.5 && afterHeight>beforeHeight+0.5 && candidate.length>=_editor.string.length) { NSBeep(); return; }
    }
    [[_editor.undoManager prepareWithInvocationTarget:self] replaceRange:NSMakeRange(range.location,nextLength) with:before];
    [_editor.textStorage replaceCharactersInRange:range withAttributedString:replacement]; _measureText=nil;
    [_editor setSelectedRange:NSMakeRange(range.location,nextLength)];
    _dirty = YES; [self schedule];
}
- (void)format:(id)sender {
    if(_collapsed) return;
    NSRange range = _editor.selectedRange;
    NSInteger command = [sender tag];
    uint8_t bit = MD_STYLE_NONE;
    switch (command) {
    case 1: bit = MD_STYLE_BOLD; break;
    case 2: bit = MD_STYLE_ITALIC; break;
    case 3: bit = MD_STYLE_UNDERLINE; break;
    case 4: bit = MD_STYLE_STRIKE; break;
    default: return;
    }
    NSColor *ink = [self currentInk];
    if (range.length == 0) {
        MdBlockType bt = (MdBlockType)[(_editor.typingAttributes[JNBlockTypeAttributeName] ?: @(MD_BLOCK_PARAGRAPH)) integerValue];
        uint8_t cur = JNInferInlineStyle(_editor.typingAttributes, bt);
        uint8_t next = (uint8_t)(cur ^ bit);
        [self setTypingStyle:JNMarkdownAttributes(bt, next, ink)];
        return;
    }

    NSString *str = _editor.string;
    NSCharacterSet *nonWS = NSCharacterSet.whitespaceAndNewlineCharacterSet.invertedSet;
    __block BOOL foundContent = NO, allContentHaveBit = YES;
    __block BOOL foundNonWS = NO, allNonWSHaveBit = YES;
    [_editor.textStorage enumerateAttributesInRange:range options:0 usingBlock:^(NSDictionary<NSAttributedStringKey,id> *attrs, NSRange sub, BOOL *stop) {
        (void)stop;
        MdBlockType bt = (MdBlockType)[(attrs[JNBlockTypeAttributeName] ?: @(MD_BLOCK_PARAGRAPH)) integerValue];
        uint8_t cur = JNInferInlineStyle(attrs, bt);
        NSUInteger pos = sub.location;
        NSUInteger end = NSMaxRange(sub);
        while (pos < end) {
            NSRange lineRange = [str lineRangeForRange:NSMakeRange(pos, 0)];
            BOOL hasNL = lineRange.length > 0 && [str characterAtIndex:NSMaxRange(lineRange) - 1] == '\n';
            NSUInteger contentEnd = NSMaxRange(lineRange) - (hasNL ? 1 : 0);
            NSUInteger segEnd = MIN(end, NSMaxRange(lineRange));

            NSUInteger indent = 0, pLen = 0;
            if (lineHasCheckbox(str, NSMakeRange(lineRange.location, contentEnd - lineRange.location), &indent, NULL, &pLen)) {
                NSUInteger prefixEnd = lineRange.location + indent + pLen;
                if (pos < prefixEnd) pos = MIN(segEnd, prefixEnd);
            }
            NSUInteger bodyEnd = MIN(segEnd, contentEnd);
            if (pos < bodyEnd) {
                foundContent = YES;
                if ((cur & bit) == 0) allContentHaveBit = NO;
                NSString *chunk = [str substringWithRange:NSMakeRange(pos, bodyEnd - pos)];
                if ([chunk rangeOfCharacterFromSet:nonWS].location != NSNotFound) {
                    foundNonWS = YES;
                    if ((cur & bit) == 0) allNonWSHaveBit = NO;
                }
            }
            pos = segEnd;
        }
    }];
    if (!foundContent) return;
    BOOL remove = foundNonWS ? allNonWSHaveBit : allContentHaveBit;

    NSMutableAttributedString *selection = [[NSMutableAttributedString alloc] initWithAttributedString:[_editor.textStorage attributedSubstringFromRange:range]];
    [_editor.textStorage enumerateAttributesInRange:range options:0 usingBlock:^(NSDictionary<NSAttributedStringKey,id> *attrs, NSRange sub, BOOL *stop) {
        (void)stop;
        MdBlockType bt = (MdBlockType)[(attrs[JNBlockTypeAttributeName] ?: @(MD_BLOCK_PARAGRAPH)) integerValue];
        uint8_t cur = JNInferInlineStyle(attrs, bt);
        uint8_t next = remove ? (uint8_t)(cur & (uint8_t)(~bit)) : (uint8_t)(cur | bit);

        NSUInteger pos = sub.location;
        NSUInteger end = NSMaxRange(sub);
        while (pos < end) {
            NSRange lineRange = [str lineRangeForRange:NSMakeRange(pos, 0)];
            BOOL hasNL = lineRange.length > 0 && [str characterAtIndex:NSMaxRange(lineRange) - 1] == '\n';
            NSUInteger contentEnd = NSMaxRange(lineRange) - (hasNL ? 1 : 0);
            NSUInteger segEnd = MIN(end, NSMaxRange(lineRange));

            NSUInteger indent = 0, pLen = 0;
            if (lineHasCheckbox(str, NSMakeRange(lineRange.location, contentEnd - lineRange.location), &indent, NULL, &pLen)) {
                NSUInteger prefixEnd = lineRange.location + indent + pLen;
                if (pos < prefixEnd) {
                    NSUInteger pChunkEnd = MIN(segEnd, prefixEnd);
                    NSRange localP = NSMakeRange(pos - range.location, pChunkEnd - pos);
                    [selection setAttributes:[self checkboxPrefixAttributesForType:bt] range:localP];
                    pos = pChunkEnd;
                }
            }
            NSUInteger bodyEnd = MIN(segEnd, contentEnd);
            if (pos < bodyEnd) {
                NSRange localBody = NSMakeRange(pos - range.location, bodyEnd - pos);
                [selection setAttributes:JNMarkdownAttributes(bt, next, ink) range:localBody];
                pos = bodyEnd;
            }
            if (pos < segEnd) {
                NSRange localNL = NSMakeRange(pos - range.location, segEnd - pos);
                NSMutableDictionary *nlAttrs = [JNMarkdownAttributes(bt, MD_STYLE_NONE, ink) mutableCopy];
                if (bt == MD_BLOCK_CHECKBOX_CHECKED) nlAttrs[NSStrikethroughStyleAttributeName] = @(0);
                [selection setAttributes:nlAttrs range:localNL];
                pos = segEnd;
            }
        }
    }];
    [self replaceRange:range with:selection];
}

- (void)setHeadingLevel:(NSInteger)level {
    if (_collapsed) return;
    MdBlockType targetType = MD_BLOCK_PARAGRAPH;
    if (level == 1) targetType = MD_BLOCK_H1;
    else if (level == 2) targetType = MD_BLOCK_H2;
    else if (level == 3) targetType = MD_BLOCK_H3;

    NSColor *ink = [self currentInk];
    NSRange sel = _editor.selectedRange;
    NSString *str = _editor.string;
    NSRange linesRange = [str lineRangeForRange:sel];

    if (linesRange.length == 0) {
        MdBlockType curBT = (MdBlockType)[(_editor.typingAttributes[JNBlockTypeAttributeName] ?: @(MD_BLOCK_PARAGRAPH)) integerValue];
        uint8_t curSt = (uint8_t)[(_editor.typingAttributes[JNInlineStyleAttributeName] ?: @(MD_STYLE_NONE)) unsignedCharValue];
        MdBlockType finalType = (targetType != MD_BLOCK_PARAGRAPH && curBT == targetType) ? MD_BLOCK_PARAGRAPH : targetType;
        [self setTypingStyle:JNMarkdownAttributes(finalType, curSt, ink)];
        return;
    }

    NSMutableArray<NSValue *> *lineRanges = [NSMutableArray array];
    BOOL allMatch = (targetType != MD_BLOCK_PARAGRAPH);
    NSUInteger pos = linesRange.location;
    NSUInteger limit = NSMaxRange(linesRange);
    while (pos < limit) {
        NSRange lr = [str lineRangeForRange:NSMakeRange(pos, 0)];
        [lineRanges addObject:[NSValue valueWithRange:lr]];
        MdBlockType bt = (MdBlockType)[([_editor.textStorage attribute:JNBlockTypeAttributeName atIndex:lr.location effectiveRange:NULL] ?: @(MD_BLOCK_PARAGRAPH)) integerValue];
        if (bt != targetType) allMatch = NO;
        pos = NSMaxRange(lr);
    }
    MdBlockType finalType = allMatch ? MD_BLOCK_PARAGRAPH : targetType;

    NSMutableAttributedString *replacement = [NSMutableAttributedString new];
    for (NSValue *val in lineRanges) {
        NSRange lr = val.rangeValue;
        BOOL hasNL = lr.length > 0 && [str characterAtIndex:NSMaxRange(lr) - 1] == '\n';
        NSUInteger contentEnd = NSMaxRange(lr) - (hasNL ? 1 : 0);
        NSUInteger start = lr.location;
        NSUInteger indent = 0, pLen = 0;
        if (lineHasCheckbox(str, NSMakeRange(lr.location, contentEnd - lr.location), &indent, NULL, &pLen)) {
            if (indent > 0) {
                [replacement appendAttributedString:[[NSAttributedString alloc] initWithString:[str substringWithRange:NSMakeRange(lr.location, indent)]
                                                                                    attributes:JNMarkdownAttributes(finalType, MD_STYLE_NONE, ink)]];
            }
            start = lr.location + indent + pLen;
        }
        if (start < contentEnd) {
            [_editor.textStorage enumerateAttributesInRange:NSMakeRange(start, contentEnd - start) options:0 usingBlock:^(NSDictionary<NSAttributedStringKey,id> *attrs, NSRange sub, BOOL *stop) {
                (void)stop;
                uint8_t st = (uint8_t)[(attrs[JNInlineStyleAttributeName] ?: @(MD_STYLE_NONE)) unsignedCharValue];
                [replacement appendAttributedString:[[NSAttributedString alloc] initWithString:[str substringWithRange:sub]
                                                                                    attributes:JNMarkdownAttributes(finalType, st, ink)]];
            }];
        }
        if (hasNL) {
            [replacement appendAttributedString:[[NSAttributedString alloc] initWithString:@"\n"
                                                                                attributes:JNMarkdownAttributes(finalType, MD_STYLE_NONE, ink)]];
        }
    }

    [_editor breakUndoCoalescing];
    [self replaceRange:linesRange with:replacement];
    NSUInteger newCaret = MIN(linesRange.location + replacement.length, sel.location);
    if (sel.length == 0) {
        _editor.selectedRange = NSMakeRange(newCaret, 0);
    }
    _editor.typingAttributes = JNMarkdownAttributes(finalType, MD_STYLE_NONE, ink);
}

- (void)headingCommand:(NSMenuItem *)sender {
    [self setHeadingLevel:sender.tag];
}

- (void)toggleChecklistLine:(id)sender {
    (void)sender;
    if (_collapsed) return;
    NSColor *ink = [self currentInk];
    NSRange sel = _editor.selectedRange;
    NSString *str = _editor.string;
    NSRange linesRange = [str lineRangeForRange:sel];

    if (linesRange.length == 0) {
        NSAttributedString *box = [[NSAttributedString alloc] initWithString:@"\u2610 " attributes:[self checkboxPrefixAttributesForType:MD_BLOCK_CHECKBOX_UNCHECKED]];
        [_editor breakUndoCoalescing];
        [self replaceRange:NSMakeRange(sel.location, 0) with:box];
        _editor.selectedRange = NSMakeRange(sel.location + 2, 0);
        _editor.typingAttributes = JNMarkdownAttributes(MD_BLOCK_CHECKBOX_UNCHECKED, MD_STYLE_NONE, ink);
        return;
    }

    NSMutableArray<NSValue *> *lineRanges = [NSMutableArray array];
    BOOL allCheckboxes = YES;
    NSUInteger pos = linesRange.location;
    NSUInteger limit = NSMaxRange(linesRange);
    while (pos < limit) {
        NSRange lr = [str lineRangeForRange:NSMakeRange(pos, 0)];
        [lineRanges addObject:[NSValue valueWithRange:lr]];
        BOOL hasNL = lr.length > 0 && [str characterAtIndex:NSMaxRange(lr) - 1] == '\n';
        NSUInteger contentEnd = NSMaxRange(lr) - (hasNL ? 1 : 0);
        if (!lineHasCheckbox(str, NSMakeRange(lr.location, contentEnd - lr.location), NULL, NULL, NULL)) {
            allCheckboxes = NO;
        }
        pos = NSMaxRange(lr);
    }

    NSMutableAttributedString *replacement = [NSMutableAttributedString new];
    for (NSValue *val in lineRanges) {
        NSRange lr = val.rangeValue;
        BOOL hasNL = lr.length > 0 && [str characterAtIndex:NSMaxRange(lr) - 1] == '\n';
        NSUInteger contentEnd = NSMaxRange(lr) - (hasNL ? 1 : 0);
        NSUInteger indent = 0, pLen = 0;
        BOOL checked = NO;
        BOOL isCB = lineHasCheckbox(str, NSMakeRange(lr.location, contentEnd - lr.location), &indent, &checked, &pLen);

        if (allCheckboxes) {
            if (indent > 0) {
                [replacement appendAttributedString:[[NSAttributedString alloc] initWithString:[str substringWithRange:NSMakeRange(lr.location, indent)]
                                                                                    attributes:JNMarkdownAttributes(MD_BLOCK_PARAGRAPH, MD_STYLE_NONE, ink)]];
            }
            NSUInteger bodyStart = lr.location + indent + pLen;
            if (bodyStart < contentEnd) {
                [_editor.textStorage enumerateAttributesInRange:NSMakeRange(bodyStart, contentEnd - bodyStart) options:0 usingBlock:^(NSDictionary<NSAttributedStringKey,id> *attrs, NSRange sub, BOOL *stop) {
                    (void)stop;
                    uint8_t st = (uint8_t)[(attrs[JNInlineStyleAttributeName] ?: @(MD_STYLE_NONE)) unsignedCharValue];
                    [replacement appendAttributedString:[[NSAttributedString alloc] initWithString:[str substringWithRange:sub]
                                                                                        attributes:JNMarkdownAttributes(MD_BLOCK_PARAGRAPH, st, ink)]];
                }];
            }
            if (hasNL) {
                [replacement appendAttributedString:[[NSAttributedString alloc] initWithString:@"\n"
                                                                                    attributes:JNMarkdownAttributes(MD_BLOCK_PARAGRAPH, MD_STYLE_NONE, ink)]];
            }
        } else if (isCB) {
            [replacement appendAttributedString:[_editor.textStorage attributedSubstringFromRange:lr]];
        } else {
            NSUInteger sp = countLeadingSpaces(str, lr.location, contentEnd);
            NSMutableString *prefixStr = [NSMutableString stringWithCapacity:sp + 2];
            for (NSUInteger i = 0; i < sp; ++i) [prefixStr appendString:@" "];
            [prefixStr appendString:@"\u2610 "];
            [replacement appendAttributedString:[[NSAttributedString alloc] initWithString:prefixStr
                                                                                attributes:[self checkboxPrefixAttributesForType:MD_BLOCK_CHECKBOX_UNCHECKED]]];
            NSUInteger bodyStart = lr.location + sp;
            if (bodyStart < contentEnd) {
                [_editor.textStorage enumerateAttributesInRange:NSMakeRange(bodyStart, contentEnd - bodyStart) options:0 usingBlock:^(NSDictionary<NSAttributedStringKey,id> *attrs, NSRange sub, BOOL *stop) {
                    (void)stop;
                    uint8_t st = (uint8_t)[(attrs[JNInlineStyleAttributeName] ?: @(MD_STYLE_NONE)) unsignedCharValue];
                    [replacement appendAttributedString:[[NSAttributedString alloc] initWithString:[str substringWithRange:sub]
                                                                                        attributes:JNMarkdownAttributes(MD_BLOCK_CHECKBOX_UNCHECKED, st, ink)]];
                }];
            }
            if (hasNL) {
                [replacement appendAttributedString:[[NSAttributedString alloc] initWithString:@"\n"
                                                                                    attributes:JNMarkdownAttributes(MD_BLOCK_CHECKBOX_UNCHECKED, MD_STYLE_NONE, ink)]];
            }
        }
    }

    [_editor breakUndoCoalescing];
    [self replaceRange:linesRange with:replacement];
    MdBlockType afterType = allCheckboxes ? MD_BLOCK_PARAGRAPH : MD_BLOCK_CHECKBOX_UNCHECKED;
    if (sel.length == 0) {
        NSInteger delta = allCheckboxes ? -2 : 2;
        NSInteger targetCaret = (NSInteger)sel.location + (lineRanges.count == 1 ? delta : 0);
        targetCaret = MAX((NSInteger)linesRange.location, MIN((NSInteger)(linesRange.location + replacement.length), targetCaret));
        _editor.selectedRange = NSMakeRange((NSUInteger)targetCaret, 0);
    }
    _editor.typingAttributes = JNMarkdownAttributes(afterType, MD_STYLE_NONE, ink);
}

- (void)setTypingStyle:(NSDictionary *)attributes { [[_editor.undoManager prepareWithInvocationTarget:self] setTypingStyle:_editor.typingAttributes]; _editor.typingAttributes=attributes; }
- (void)resizeBy:(CGFloat)amount {
    NSSize size=self.window.frame.size; if(_collapsed) size.height=_expandedHeight;
    CGFloat factor=amount>0?1.1:1/1.1;
    NSSize available=(self.window.screen ?: NSScreen.mainScreen).visibleFrame.size; factor=MIN(factor,MIN(available.width/size.width,available.height/size.height));
    [self resizeTo:NSMakeSize(size.width*factor,size.height*factor)];
}
- (void)setTitleValue:(NSString *)title {
    [[_editor.undoManager prepareWithInvocationTarget:self] setTitleValue:_record.title];
    _record.title=title; _record.displayTitle=title; _dirty=YES; [self applyTheme]; [self schedule];
}
- (BOOL)insertNewlineWithShift:(BOOL)shift {
    NSTextView *text=_editor; NSRange selection=text.selectedRange;
    if(selection.length) return NO;
    NSRange line=[text.string lineRangeForRange:selection];
    NSString *whole=[[text.string substringWithRange:line] stringByTrimmingCharactersInSet:NSCharacterSet.newlineCharacterSet];
    NSString *prefix=[text.string substringWithRange:NSMakeRange(line.location,selection.location-line.location)];
    if(shift && line.location==0 && [whole hasPrefix:@"#"] && ![whole hasPrefix:@"# "] && whole.length>1) {
        [text breakUndoCoalescing]; [text.undoManager beginUndoGrouping]; [self setTitleValue:[whole substringFromIndex:1]];
        [self replaceRange:line with:[[NSAttributedString alloc] initWithString:@""]];
        [text.undoManager endUndoGrouping]; text.selectedRange=NSMakeRange(0,0); return YES;
    }

    NSColor *ink = [self currentInk];
    BOOL start=shift && [whole isEqual:@"*"] && selection.location==NSMaxRange(line);
    NSUInteger indent = 0, pLen = 0;
    BOOL checked = NO;
    BOOL hasNL = line.length > 0 && [text.string characterAtIndex:NSMaxRange(line) - 1] == '\n';
    NSUInteger contentEnd = NSMaxRange(line) - (hasNL ? 1 : 0);
    BOOL todo = lineHasCheckbox(text.string, NSMakeRange(line.location, contentEnd - line.location), &indent, &checked, &pLen);

    if (shift && todo && prefix.length >= indent + pLen) {
        NSMutableAttributedString *replacement = [NSMutableAttributedString new];
        [replacement appendAttributedString:[[NSAttributedString alloc] initWithString:@"\n"
                                                                            attributes:JNMarkdownAttributes(MD_BLOCK_PARAGRAPH, MD_STYLE_NONE, ink)]];
        NSRange replaceTarget = NSMakeRange(selection.location, contentEnd - selection.location);
        if (selection.location < contentEnd) {
            MdBlockType srcBlock = checked ? MD_BLOCK_CHECKBOX_CHECKED : MD_BLOCK_CHECKBOX_UNCHECKED;
            [text.textStorage enumerateAttributesInRange:replaceTarget options:0 usingBlock:^(NSDictionary<NSAttributedStringKey,id> *attrs, NSRange sub, BOOL *stop) {
                (void)stop;
                uint8_t st = JNInferInlineStyle(attrs, srcBlock);
                [replacement appendAttributedString:[[NSAttributedString alloc] initWithString:[text.string substringWithRange:sub]
                                                                                    attributes:JNMarkdownAttributes(MD_BLOCK_PARAGRAPH, st, ink)]];
            }];
        }
        [text breakUndoCoalescing];
        [self replaceRange:replaceTarget with:replacement];
        NSUInteger newCaret = MIN(selection.location + 1, text.string.length);
        text.selectedRange = NSMakeRange(newCaret, 0);
        text.typingAttributes = JNMarkdownAttributes(MD_BLOCK_PARAGRAPH, MD_STYLE_NONE, ink);
        return YES;
    }

    if (start || (!shift && todo && prefix.length >= indent + pLen)) {
        NSRange range;
        NSMutableAttributedString *value = [NSMutableAttributedString new];
        if (start) {
            range = NSMakeRange(line.location, whole.length);
            [value appendAttributedString:[[NSAttributedString alloc] initWithString:@"\u2610 "
                                                                          attributes:[self checkboxPrefixAttributesForType:MD_BLOCK_CHECKBOX_UNCHECKED]]];
        } else if (whole.length == indent + pLen) {
            range = NSMakeRange(line.location, whole.length);
            [text breakUndoCoalescing];
            [self replaceRange:range with:[[NSAttributedString alloc] initWithString:@""]];
            text.selectedRange = NSMakeRange(line.location, 0);
            text.typingAttributes = JNMarkdownAttributes(MD_BLOCK_PARAGRAPH, MD_STYLE_NONE, ink);
            return YES;
        } else {
            range = selection;
            NSMutableString *nlBox = [NSMutableString stringWithCapacity:1 + indent + 2];
            [nlBox appendString:@"\n"];
            for (NSUInteger i = 0; i < indent; ++i) [nlBox appendString:@" "];
            [nlBox appendString:@"\u2610 "];
            [value appendAttributedString:[[NSAttributedString alloc] initWithString:nlBox
                                                                          attributes:[self checkboxPrefixAttributesForType:MD_BLOCK_CHECKBOX_UNCHECKED]]];
        }
        [text breakUndoCoalescing];
        [self replaceRange:range with:value];
        text.selectedRange = NSMakeRange(range.location + value.length, 0);
        text.typingAttributes = JNMarkdownAttributes(MD_BLOCK_CHECKBOX_UNCHECKED, MD_STYLE_NONE, ink);
        return YES;
    }

    if (!shift) {
        MdBlockType curBT = MD_BLOCK_PARAGRAPH;
        if (line.length > 0) {
            curBT = (MdBlockType)[([text.textStorage attribute:JNBlockTypeAttributeName atIndex:line.location effectiveRange:NULL] ?: @(MD_BLOCK_PARAGRAPH)) integerValue];
        } else {
            curBT = (MdBlockType)[(text.typingAttributes[JNBlockTypeAttributeName] ?: @(MD_BLOCK_PARAGRAPH)) integerValue];
        }
        if (curBT == MD_BLOCK_H1 || curBT == MD_BLOCK_H2 || curBT == MD_BLOCK_H3) {
            [text breakUndoCoalescing];
            [self replaceRange:selection with:[[NSAttributedString alloc] initWithString:@"\n" attributes:JNMarkdownAttributes(curBT, MD_STYLE_NONE, ink)]];
            text.selectedRange = NSMakeRange(selection.location + 1, 0);
            text.typingAttributes = JNMarkdownAttributes(MD_BLOCK_PARAGRAPH, MD_STYLE_NONE, ink);
            return YES;
        }
    }
    return NO;
}
- (BOOL)textView:(NSTextView *)text doCommandBySelector:(SEL)selector {
    if(selector==@selector(insertNewline:) || selector==@selector(insertLineBreak:)) return [self insertNewlineWithShift:selector==@selector(insertLineBreak:)];
    if(selector==@selector(deleteBackward:) && !text.selectedRange.length) {
        NSRange line=[text.string lineRangeForRange:text.selectedRange];
        BOOL hasNL = line.length > 0 && [text.string characterAtIndex:NSMaxRange(line) - 1] == '\n';
        NSUInteger contentEnd = NSMaxRange(line) - (hasNL ? 1 : 0);
        NSUInteger indent = 0, pLen = 0;
        if (lineHasCheckbox(text.string, NSMakeRange(line.location, contentEnd - line.location), &indent, NULL, &pLen) &&
            text.selectedRange.location == line.location + indent + pLen) {
            NSColor *ink = [self currentInk];
            NSMutableAttributedString *replacement = [NSMutableAttributedString new];
            if (indent > 0) {
                [replacement appendAttributedString:[[NSAttributedString alloc] initWithString:[text.string substringWithRange:NSMakeRange(line.location, indent)]
                                                                                    attributes:JNMarkdownAttributes(MD_BLOCK_PARAGRAPH, MD_STYLE_NONE, ink)]];
            }
            NSUInteger bodyStart = line.location + indent + pLen;
            if (bodyStart < contentEnd) {
                [text.textStorage enumerateAttributesInRange:NSMakeRange(bodyStart, contentEnd - bodyStart) options:0 usingBlock:^(NSDictionary<NSAttributedStringKey,id> *attrs, NSRange sub, BOOL *stop) {
                    (void)stop;
                    uint8_t st = (uint8_t)[(attrs[JNInlineStyleAttributeName] ?: @(MD_STYLE_NONE)) unsignedCharValue];
                    [replacement appendAttributedString:[[NSAttributedString alloc] initWithString:[text.string substringWithRange:sub]
                                                                                        attributes:JNMarkdownAttributes(MD_BLOCK_PARAGRAPH, st, ink)]];
                }];
            }
            if (hasNL) {
                [replacement appendAttributedString:[[NSAttributedString alloc] initWithString:@"\n"
                                                                                    attributes:JNMarkdownAttributes(MD_BLOCK_PARAGRAPH, MD_STYLE_NONE, ink)]];
            }
            [self replaceRange:line with:replacement];
            text.selectedRange = NSMakeRange(line.location + indent, 0);
            text.typingAttributes = JNMarkdownAttributes(MD_BLOCK_PARAGRAPH, MD_STYLE_NONE, ink);
            return YES;
        }
        if (text.selectedRange.location == line.location) {
            MdBlockType bt = MD_BLOCK_PARAGRAPH;
            if (line.length > 0) {
                bt = (MdBlockType)[([text.textStorage attribute:JNBlockTypeAttributeName atIndex:line.location effectiveRange:NULL] ?: @(MD_BLOCK_PARAGRAPH)) integerValue];
            } else {
                bt = (MdBlockType)[(text.typingAttributes[JNBlockTypeAttributeName] ?: @(MD_BLOCK_PARAGRAPH)) integerValue];
            }
            if (bt == MD_BLOCK_H1 || bt == MD_BLOCK_H2 || bt == MD_BLOCK_H3) {
                [self setHeadingLevel:0];
                return YES;
            }
        }
    }
    return NO;
}
- (void)toggleChecklistAt:(NSUInteger)index {
    if(index>=_editor.string.length) return;
    NSRange line=[_editor.string lineRangeForRange:NSMakeRange(index,0)];
    BOOL hasNL = line.length > 0 && [_editor.string characterAtIndex:NSMaxRange(line) - 1] == '\n';
    NSUInteger contentEnd = NSMaxRange(line) - (hasNL ? 1 : 0);
    NSUInteger indent = 0, pLen = 0;
    BOOL wasChecked = NO;
    if (!lineHasCheckbox(_editor.string, NSMakeRange(line.location, contentEnd - line.location), &indent, &wasChecked, &pLen)) return;
    if (index != line.location + indent) return;

    NSRange selection = _editor.selectedRange;
    BOOL checked = !wasChecked;
    MdBlockType newType = checked ? MD_BLOCK_CHECKBOX_CHECKED : MD_BLOCK_CHECKBOX_UNCHECKED;
    NSColor *ink = [self currentInk];

    NSMutableAttributedString *replacement = [NSMutableAttributedString new];
    NSMutableString *prefix = [NSMutableString stringWithCapacity:indent + pLen];
    for (NSUInteger i = 0; i < indent; ++i) [prefix appendString:@" "];
    [prefix appendString:checked ? @"\u2611" : @"\u2610"];
    if (pLen > 1) [prefix appendString:@" "];
    [replacement appendAttributedString:[[NSAttributedString alloc] initWithString:prefix attributes:[self checkboxPrefixAttributesForType:newType]]];

    NSUInteger bodyStart = line.location + indent + pLen;
    if (bodyStart < contentEnd) {
        [_editor.textStorage enumerateAttributesInRange:NSMakeRange(bodyStart, contentEnd - bodyStart) options:0 usingBlock:^(NSDictionary<NSAttributedStringKey,id> *attrs, NSRange sub, BOOL *stop) {
            (void)stop;
            uint8_t st = (uint8_t)[(attrs[JNInlineStyleAttributeName] ?: @(MD_STYLE_NONE)) unsignedCharValue];
            [replacement appendAttributedString:[[NSAttributedString alloc] initWithString:[_editor.string substringWithRange:sub]
                                                                                attributes:JNMarkdownAttributes(newType, st, ink)]];
        }];
    }
    if (hasNL) {
        NSMutableDictionary *nlAttrs = [JNMarkdownAttributes(newType, MD_STYLE_NONE, ink) mutableCopy];
        nlAttrs[NSStrikethroughStyleAttributeName] = @(0);
        [replacement appendAttributedString:[[NSAttributedString alloc] initWithString:@"\n" attributes:nlAttrs]];
    }

    [_editor breakUndoCoalescing];
    [self replaceRange:line with:replacement];
    _editor.selectedRange = selection;
}
- (void)prepareMeasure {
    if(_measureText) return;
    _measureText=[[NSTextStorage alloc] initWithAttributedString:_editor.textStorage]; _measureLayout=[NSLayoutManager new];
    _measureContainer=[[NSTextContainer alloc] initWithContainerSize:NSMakeSize(100,CGFLOAT_MAX)];
    _measureContainer.lineFragmentPadding=_editor.textContainer.lineFragmentPadding;
    [_measureText addLayoutManager:_measureLayout]; [_measureLayout addTextContainer:_measureContainer];
}
- (CGFloat)measuredHeightAtWidth:(CGFloat)width {
    _measureContainer.containerSize=NSMakeSize(MAX(1,width-2-2*_editor.textContainerInset.width),CGFLOAT_MAX);
    [_measureLayout ensureLayoutForTextContainer:_measureContainer];
    CGFloat height=NSMaxY([_measureLayout usedRectForTextContainer:_measureContainer]);
    if(_measureLayout.extraLineFragmentTextContainer) height=MAX(height,NSMaxY(_measureLayout.extraLineFragmentRect));
    return height+2*_editor.textContainerInset.height+33+(_externalConflict ? kConflictBarHeight : 0);
}
- (BOOL)fitsText:(NSAttributedString *)text size:(NSSize)size {
    [self prepareMeasure]; [_measureText setAttributedString:text]; return [self measuredHeightAtWidth:size.width]<=size.height+0.5;
}
- (BOOL)textView:(NSTextView *)text shouldChangeTextInRange:(NSRange)range replacementString:(NSString *)replacement {
    if(!replacement || !_ready || _scrolling || text.hasMarkedText) return YES;
    [self prepareMeasure];
    if(![_measureText.string isEqual:text.string]) [_measureText setAttributedString:text.textStorage];
    CGFloat available=_collapsed ? _expandedHeight : self.window.frame.size.height;
    CGFloat before=[self measuredHeightAtWidth:self.window.frame.size.width];
    NSAttributedString *previous=[_measureText attributedSubstringFromRange:range];
    [_measureText replaceCharactersInRange:range withAttributedString:[[NSAttributedString alloc] initWithString:replacement attributes:text.typingAttributes]];
    CGFloat after=[self measuredHeightAtWidth:self.window.frame.size.width];
    if(after<=available+0.5 || after<before || replacement.length<range.length) return YES;
    [_measureText replaceCharactersInRange:NSMakeRange(range.location,replacement.length) withAttributedString:previous];
    JNText *editor=(JNText *)text;
    if (editor.pasting) editor.pasteOverflow=YES; else NSBeep();
    return NO;
}
- (BOOL)resizeTo:(NSSize)size {
    NSRect visible=(self.window.screen ?: NSScreen.mainScreen).visibleFrame;
    size.width=MIN(size.width,visible.size.width); size.height=MIN(size.height,visible.size.height);
    if(size.width<180 || size.height<100 || (!_scrolling && ![self fitsText:_editor.textStorage size:size])) return NO;
    _expandedHeight=size.height;
    NSRect frame=self.window.frame; CGFloat height=_collapsed?32:size.height;
    frame.origin.y+=frame.size.height-height; frame.size=NSMakeSize(size.width,height);
    [self.window setFrame:JNConstrainFrame(frame,visible) display:YES]; [self geometryChanged]; return YES;
}
- (NSSize)windowWillResize:(NSWindow *)sender toSize:(NSSize)size {
    if(_collapsed) { size.height=32; return size; }
    return _scrolling || [self fitsText:_editor.textStorage size:size] || (size.width>=sender.frame.size.width && size.height>=sender.frame.size.height) ? size : sender.frame.size;
}
- (void)toggleScrolling:(id)sender {
    (void)sender;
    BOOL enabled=!_scrolling;
    NSSize size=NSMakeSize(self.window.frame.size.width,_collapsed ? _expandedHeight : self.window.frame.size.height);
    if (!enabled && ![self fitsText:_editor.textStorage size:size]) {
        NSAlert *alert=[NSAlert new]; alert.messageText=@"The text does not fit without scrolling";
        alert.informativeText=@"Enlarge the note or shorten its text before turning scrolling off.";
        [alert addButtonWithTitle:@"OK"]; [alert runModal]; return;
    }
    NSAlert *alert=[NSAlert new]; alert.messageText=enabled ? @"Enable scrollable text" : @"Disable scrollable text";
    alert.informativeText=@"Apply this to the current note, or also use it as the saved default for new notes. Other existing notes keep their setting.";
    [alert addButtonWithTitle:@"Only this note"]; [alert addButtonWithTitle:@"This note and new notes"]; [alert addButtonWithTitle:@"Cancel"];
    NSModalResponse response=[alert runModal];
    if (response==NSAlertThirdButtonReturn) return;
    NSError *error=nil;
    if (![self flush:&error]) { JNError(error); return; }
    NSString *previous=_record.settings[@"scroll"], *previousDefault=self.app.store.preferences[@"scroll"];
    _record.settings[@"scroll"]=enabled ? @"1" : @"0";
    if (response==NSAlertSecondButtonReturn) self.app.store.preferences[@"scroll"]=_record.settings[@"scroll"];
    if (![self.app.store saveMetadata:&error]) {
        if (previous) _record.settings[@"scroll"]=previous; else [_record.settings removeObjectForKey:@"scroll"];
        if (previousDefault) self.app.store.preferences[@"scroll"]=previousDefault; else [self.app.store.preferences removeObjectForKey:@"scroll"];
        JNError(error); return;
    }
    _scrolling=enabled;
    [_editor scrollRangeToVisible:_editor.selectedRange];
}
- (void)showPalette:(id)sender {
    [_shortcutsHint hide]; [_picker close]; _picker=[[JNPalette alloc] initWithNote:self];
    NSPoint point=[sender isKindOfClass:NSEvent.class] ? [self.window convertPointToScreen:[sender locationInWindow]] : NSMakePoint(NSMidX(self.window.frame),NSMaxY(self.window.frame)-80);
    [_picker showAtPoint:point];
}
- (void)presetSize:(NSMenuItem *)sender {
    NSSize sizes[]={ {240,180},{300,240},{420,340},{540,440},{300,300} };
    if(sender.tag>=0 && sender.tag<5 && ![self resizeTo:sizes[sender.tag]]) NSBeep();
}
- (void)selectColor:(NSMenuItem *)item {
    NSInteger palette = item.tag/COLOR_COUNT, color = item.tag%COLOR_COUNT;
    if(palette<0 || palette>=PALETTE_COUNT || color<0 || color>=PALETTE_SIZES[palette]) return;
    [self.app usePalette:palette];
    _palette = palette; _color = color;
    [self applyTheme];
    _dirty = _layoutDirty = YES;
    [self schedule];
}
- (void)favorite:(NSMenuItem *)item {
    NSInteger palette = item.tag;
    if(palette < -1 || palette>=PALETTE_COUNT) return;
    NSString *previous = self.app.store.preferences[@"favorite_palette"];
    self.app.store.preferences[@"favorite_palette"] = @(palette).stringValue;
    NSError *error = nil;
    if (![self.app.store saveMetadata:&error]) {
        if (previous) self.app.store.preferences[@"favorite_palette"] = previous;
        else [self.app.store.preferences removeObjectForKey:@"favorite_palette"];
        JNError(error); return;
    }
    if (palette >= 0) { [self.app usePalette:palette]; if (_palette != palette) _color = 0; _palette = palette; _dirty = _layoutDirty = YES; [self applyTheme]; [self schedule]; }
}
- (void)opacity:(NSMenuItem *)item { self.window.alphaValue = item.tag/100.0; [self geometryChanged]; }
- (void)retry:(id)sender {
    (void)sender;
    if (_externalConflict) {
        _conflictAlertDismissed = NO;
        [self presentConflictAlertIfNeeded];
        return;
    }
    NSError *error = nil;
    if (![self flush:&error]) {
        if (_externalConflict) [self presentConflictAlertIfNeeded];
        else JNError(error);
    }
}
- (void)exportCopy:(id)sender {
    (void)sender; NSSavePanel *panel = [NSSavePanel savePanel];
    panel.nameFieldStringValue = _record.title.length ? [_record.title stringByAppendingPathExtension:@"md"] : @"Note copy.md";
    if ([panel runModal] != NSModalResponseOK) return;
    NSError *error = nil;
    NSData *data = [self.app.store serializedMarkdownFor:_record text:_editor.textStorage error:&error];
    if (!data || !JNWrite(data,panel.URL,&error)) JNError(error);
}
- (void)revealFolder:(id)sender {
    (void)sender;
    NSURL *dir = _record.folderURL ?: self.app.store.directory;
    if (dir) [NSWorkspace.sharedWorkspace openURL:dir];
}
- (NSMenu *)contextMenu {
    NSMenu *menu = [NSMenu new];
    NSArray *names = @[@"Rename…",@"Tags…",@"Assign day…",@"Fold / expand",@"Save now",@"Export a Markdown copy…"];
    SEL actions[] = {@selector(rename:),@selector(tags:),@selector(chooseDate:),@selector(fold:),@selector(retry:),@selector(exportCopy:)};
    for (NSUInteger i=0;i<names.count;++i) { NSMenuItem *item = [menu addItemWithTitle:names[i] action:actions[i] keyEquivalent:@""]; item.target = self; }
    NSMenuItem *scrolling=[menu addItemWithTitle:@"Scrollable text" action:@selector(toggleScrolling:) keyEquivalent:@""];
    scrolling.target=self; scrolling.state=_scrolling ? NSControlStateValueOn : NSControlStateValueOff;
    NSMenuItem *pinItem=[menu addItemWithTitle:@"Pin on top" action:@selector(togglePin:) keyEquivalent:@""];
    pinItem.target=self; pinItem.state=_pinned ? NSControlStateValueOn : NSControlStateValueOff;
    [menu addItem:NSMenuItem.separatorItem];
    NSArray *styles = @[@"Bold",@"Italic",@"Underline",@"Strikethrough"];
    for (NSUInteger i=0;i<styles.count;++i) { NSMenuItem *item = [menu addItemWithTitle:styles[i] action:@selector(format:) keyEquivalent:@""]; item.target = self; item.tag = (NSInteger)i+1; }
    NSMenu *headings = [NSMenu new]; [menu addItemWithTitle:@"Heading" action:nil keyEquivalent:@""].submenu = headings;
    NSArray *headingTitles = @[@"Heading 1", @"Heading 2", @"Heading 3", @"Body text"];
    NSInteger headingTags[] = {1, 2, 3, 0};
    for (NSUInteger i=0; i<4; ++i) { NSMenuItem *item = [headings addItemWithTitle:headingTitles[i] action:@selector(headingCommand:) keyEquivalent:@""]; item.target = self; item.tag = headingTags[i]; }
    NSMenuItem *checklist = [menu addItemWithTitle:@"Checklist" action:@selector(toggleChecklistLine:) keyEquivalent:@""]; checklist.target = self;
    NSMenuItem *wheel=[menu addItemWithTitle:@"Color palette…" action:@selector(showPalette:) keyEquivalent:@""]; wheel.target=self;
    NSMenu *sizes=[NSMenu new]; [menu addItemWithTitle:@"Note size" action:nil keyEquivalent:@""].submenu=sizes;
    NSArray *sizeNames=@[@"Small",@"Medium",@"Large",@"Extra large",@"Square"];
    for(NSInteger i=0;i<5;++i) { NSMenuItem *item=[sizes addItemWithTitle:sizeNames[i] action:@selector(presetSize:) keyEquivalent:@""]; item.target=self; item.tag=i; }
    NSMenu *defaults=[NSMenu new]; [menu addItemWithTitle:@"New note palette" action:nil keyEquivalent:@""].submenu=defaults;
    for(NSInteger p=0;p<DEFAULT_PALETTE_COUNT;++p) { NSMenuItem *item=[defaults addItemWithTitle:JNPaletteName(p) action:@selector(defaultPalette:) keyEquivalent:@""]; item.target=self.app; item.tag=p; item.state=self.app.sessionPalette==p?NSControlStateValueOn:NSControlStateValueOff; }
    NSMenu *opacity = [NSMenu new]; [menu addItemWithTitle:@"Opacity" action:nil keyEquivalent:@""].submenu = opacity;
    for (NSInteger percent=100;percent>=60;percent-=10) { NSMenuItem *item = [opacity addItemWithTitle:[NSString stringWithFormat:@"%ld%%",(long)percent] action:@selector(opacity:) keyEquivalent:@""]; item.target = self; item.tag = percent; }
    NSMenuItem *reveal=[menu addItemWithTitle:@"Open notes folder" action:@selector(revealFolder:) keyEquivalent:@""]; reveal.target=self;
    NSMenuItem *archive = [menu addItemWithTitle:@"Note explorer" action:@selector(browse:) keyEquivalent:@""]; archive.target = self.app;
    return menu;
}
@end
