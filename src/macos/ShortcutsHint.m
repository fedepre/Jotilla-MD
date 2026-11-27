#import "ShortcutsHint.h"

static const CGFloat kHintWidth = 432.0;
static const CGFloat kHintHeight = 288.0;
static const CGFloat kHintHeaderHeight = 28.0;
static const CGFloat kHintRowHeight = 20.0;
static const NSTimeInterval kShowDelay = 0.12;
static const NSTimeInterval kHideDelay = 0.18;

typedef struct {
    __unsafe_unretained NSString *keys;
    __unsafe_unretained NSString *label;
} JNShortcutItem;

static const JNShortcutItem kLeftShortcuts[] = {
    { @"⌘B",            @"Bold" },
    { @"⌘I",            @"Italic" },
    { @"⌘U",            @"Underline" },
    { @"⌘⇧X",           @"Strikethrough" },
    { @"⌘1–⌘3",         @"Heading 1–3" },
    { @"⌘0",            @"Body text" },
    { @"⌘L",            @"Checklist" },
    { @"# / ## / ###",  @"Live heading" },
    { @"- [ ]",         @"Live checklist" },
    { @"⇧↩ on *",       @"Start checklist" },
    { @"⇧↩ on #Title",  @"Set note title" },
};

static const JNShortcutItem kRightShortcuts[] = {
    { @"⌘N",        @"New note" },
    { @"⌃⌥⌘N",      @"Global new note" },
    { @"⌘T",        @"Tags" },
    { @"⌘D",        @"Assign day" },
    { @"⌘P",        @"Color palette" },
    { @"⌘+ / ⌘−",   @"Resize note" },
    { @"⌘S",        @"Save all notes" },
    { @"⌘E",        @"Note explorer" },
    { @"⌘F",        @"Search notes" },
    { @"⌘R / F5",   @"Reload edits" },
    { @"⌘,",        @"Sync & Folders" },
};

@interface JNShortcutsHint ()
@property(nonatomic) NSRect anchorScreenRect;
- (void)panelHoverChanged:(BOOL)hovered;
@end

@interface JNShortcutsPanel : NSPanel @end
@implementation JNShortcutsPanel
- (BOOL)canBecomeKeyWindow { return NO; }
- (BOOL)canBecomeMainWindow { return NO; }
@end

@interface JNShortcutsContentView : NSView
@property(nonatomic, weak) JNShortcutsHint *hint;
@property(nonatomic) BOOL pinned;
@property(nonatomic, copy) NSString *summaryText;
@end

@implementation JNShortcutsContentView {
    NSTrackingArea *_tracking;
}

- (BOOL)isFlipped { return YES; }

- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    if (_tracking) [self removeTrackingArea:_tracking];
    _tracking = [[NSTrackingArea alloc] initWithRect:NSZeroRect
                                             options:NSTrackingMouseEnteredAndExited | NSTrackingActiveAlways | NSTrackingInVisibleRect
                                               owner:self
                                            userInfo:nil];
    [self addTrackingArea:_tracking];
}

- (void)mouseEntered:(NSEvent *)event {
    (void)event;
    [self.hint panelHoverChanged:YES];
}

- (void)mouseExited:(NSEvent *)event {
    (void)event;
    [self.hint panelHoverChanged:NO];
}

- (NSString *)accessibilityRole { return NSAccessibilityPopoverRole; }
- (NSString *)accessibilityLabel { return @"Keyboard shortcuts"; }
- (id)accessibilityValue { return self.summaryText ?: @""; }

- (void)drawColumnItems:(const JNShortcutItem *)items
                  count:(NSUInteger)count
                  title:(NSString *)title
                      x:(CGFloat)x
                      y:(CGFloat)y
                  width:(CGFloat)width {
    NSDictionary *sectionAttrs = @{
        NSFontAttributeName: [NSFont systemFontOfSize:10.5 weight:NSFontWeightSemibold],
        NSForegroundColorAttributeName: [NSColor.blackColor colorWithAlphaComponent:0.65],
    };
    [title drawInRect:NSMakeRect(x, y, width, 15) withAttributes:sectionAttrs];

    [[NSColor.blackColor colorWithAlphaComponent:0.15] setFill];
    NSRectFill(NSMakeRect(x, y + 17, width, 1));

    NSColor *pillFill = JNColor(RGB(238, 232, 215));
    NSColor *pillStroke = [NSColor.blackColor colorWithAlphaComponent:0.18];
    NSFont *keyFont = JNFont(10.0, YES);
    NSFont *labelFont = [NSFont systemFontOfSize:11.0 weight:NSFontWeightRegular];

    NSMutableParagraphStyle *keyStyle = [NSMutableParagraphStyle new];
    keyStyle.alignment = NSTextAlignmentCenter;
    keyStyle.lineBreakMode = NSLineBreakByTruncatingTail;

    NSMutableParagraphStyle *labelStyle = [NSMutableParagraphStyle new];
    labelStyle.lineBreakMode = NSLineBreakByTruncatingTail;

    NSDictionary *keyAttrs = @{
        NSFontAttributeName: keyFont,
        NSForegroundColorAttributeName: NSColor.blackColor,
        NSParagraphStyleAttributeName: keyStyle,
    };
    NSDictionary *labelAttrs = @{
        NSFontAttributeName: labelFont,
        NSForegroundColorAttributeName: [NSColor.blackColor colorWithAlphaComponent:0.88],
        NSParagraphStyleAttributeName: labelStyle,
    };

    const CGFloat keyColWidth = 94.0;
    const CGFloat gap = 6.0;
    CGFloat rowY = y + 21.0;

    for (NSUInteger i = 0; i < count; ++i) {
        NSRect pillRect = NSMakeRect(x, rowY + 1.5, keyColWidth, 16.0);
        NSBezierPath *pill = [NSBezierPath bezierPathWithRoundedRect:pillRect xRadius:3.0 yRadius:3.0];
        [pillFill setFill];
        [pill fill];
        [pillStroke setStroke];
        pill.lineWidth = 0.75;
        [pill stroke];

        [items[i].keys drawInRect:NSMakeRect(x + 2.0, rowY + 2.5, keyColWidth - 4.0, 14.0) withAttributes:keyAttrs];
        [items[i].label drawInRect:NSMakeRect(x + keyColWidth + gap, rowY + 2.0, width - keyColWidth - gap, 16.0) withAttributes:labelAttrs];
        rowY += kHintRowHeight;
    }
}

- (void)drawRect:(NSRect)dirty {
    (void)dirty;

    [JNColor(RGB(252, 249, 240)) setFill];
    NSRectFill(self.bounds);

    [JNColor(RGB(242, 236, 219)) setFill];
    NSRectFill(NSMakeRect(0, 0, self.bounds.size.width, kHintHeaderHeight));

    [NSColor.blackColor setFill];
    NSRectFill(NSMakeRect(0, kHintHeaderHeight - 1.0, self.bounds.size.width, 1.0));

    NSDictionary *headerTitleAttrs = @{
        NSFontAttributeName: JNFont(12.0, YES),
        NSForegroundColorAttributeName: NSColor.blackColor,
    };
    [@"Keyboard shortcuts" drawInRect:NSMakeRect(12.0, 6.5, 190.0, 18.0) withAttributes:headerTitleAttrs];

    NSMutableParagraphStyle *rightStyle = [NSMutableParagraphStyle new];
    rightStyle.alignment = NSTextAlignmentRight;
    NSDictionary *hintAttrs = @{
        NSFontAttributeName: [NSFont systemFontOfSize:10.0 weight:NSFontWeightRegular],
        NSForegroundColorAttributeName: [NSColor.blackColor colorWithAlphaComponent:0.55],
        NSParagraphStyleAttributeName: rightStyle,
    };
    NSString *statusText = self.pinned ? @"Pinned — click ? or Esc" : @"Click ? to pin";
    [statusText drawInRect:NSMakeRect(212.0, 8.0, self.bounds.size.width - 224.0, 14.0) withAttributes:hintAttrs];

    [[NSColor.blackColor colorWithAlphaComponent:0.12] setFill];
    NSRectFill(NSMakeRect(216.0, kHintHeaderHeight + 10.0, 1.0, self.bounds.size.height - kHintHeaderHeight - 20.0));

    CGFloat topY = kHintHeaderHeight + 10.0;
    [self drawColumnItems:kLeftShortcuts
                    count:sizeof(kLeftShortcuts) / sizeof(kLeftShortcuts[0])
                    title:@"Formatting & Markdown"
                        x:12.0
                        y:topY
                    width:196.0];
    [self drawColumnItems:kRightShortcuts
                    count:sizeof(kRightShortcuts) / sizeof(kRightShortcuts[0])
                    title:@"Note & App"
                        x:224.0
                        y:topY
                    width:196.0];

    [NSColor.blackColor setStroke];
    NSBezierPath *border = [NSBezierPath bezierPathWithRect:NSInsetRect(self.bounds, 0.5, 0.5)];
    border.lineWidth = 1.0;
    [border stroke];
}

@end

@implementation JNShortcutsHint {
    __weak JNNote *_note;
    JNShortcutsContentView *_content;
    NSTimer *_showTimer;
    NSTimer *_hideTimer;
    id _outsideMonitor;
    BOOL _visible;
    BOOL _pinned;
    BOOL _buttonHovered;
    BOOL _panelHovered;
}

@synthesize visible = _visible, pinned = _pinned, summaryText = _summaryText;

+ (NSString *)accessibilitySummary {
    static NSString *cached;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        NSMutableArray<NSString *> *parts = [NSMutableArray array];
        NSUInteger leftCount = sizeof(kLeftShortcuts) / sizeof(kLeftShortcuts[0]);
        for (NSUInteger i = 0; i < leftCount; ++i) {
            [parts addObject:[NSString stringWithFormat:@"%@: %@", kLeftShortcuts[i].keys, kLeftShortcuts[i].label]];
        }
        NSUInteger rightCount = sizeof(kRightShortcuts) / sizeof(kRightShortcuts[0]);
        for (NSUInteger i = 0; i < rightCount; ++i) {
            [parts addObject:[NSString stringWithFormat:@"%@: %@", kRightShortcuts[i].keys, kRightShortcuts[i].label]];
        }
        cached = [parts componentsJoinedByString:@"; "];
    });
    return cached;
}

- (instancetype)initWithNote:(JNNote *)note {
    JNShortcutsPanel *panel = [[JNShortcutsPanel alloc] initWithContentRect:NSMakeRect(0, 0, kHintWidth, kHintHeight)
                                                                  styleMask:NSWindowStyleMaskBorderless
                                                                    backing:NSBackingStoreBuffered
                                                                      defer:NO];
    if (!(self = [super initWithWindow:panel])) return nil;
    _note = note;
    _summaryText = [[self class] accessibilitySummary];

    panel.appearance = [NSAppearance appearanceNamed:NSAppearanceNameAqua];
    panel.opaque = YES;
    panel.backgroundColor = JNColor(RGB(252, 249, 240));
    panel.hasShadow = YES;
    panel.level = NSPopUpMenuWindowLevel;
    panel.releasedWhenClosed = NO;
    panel.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorFullScreenAuxiliary;

    _content = [[JNShortcutsContentView alloc] initWithFrame:NSMakeRect(0, 0, kHintWidth, kHintHeight)];
    _content.hint = self;
    _content.summaryText = _summaryText;
    panel.contentView = _content;
    return self;
}

- (void)dealloc {
    [_showTimer invalidate];
    [_hideTimer invalidate];
    if (_outsideMonitor) {
        [NSEvent removeMonitor:_outsideMonitor];
        _outsideMonitor = nil;
    }
}

- (void)cancelTimers {
    [_showTimer invalidate];
    _showTimer = nil;
    [_hideTimer invalidate];
    _hideTimer = nil;
}

- (void)installOutsideMonitor {
    if (_outsideMonitor) {
        [NSEvent removeMonitor:_outsideMonitor];
        _outsideMonitor = nil;
    }
    __weak JNShortcutsHint *weakSelf = self;
    _outsideMonitor = [NSEvent addLocalMonitorForEventsMatchingMask:(NSEventMaskLeftMouseDown | NSEventMaskRightMouseDown | NSEventMaskKeyDown)
                                                            handler:^NSEvent *(NSEvent *event) {
        JNShortcutsHint *hint = weakSelf;
        if (!hint || !hint.visible) return event;
        if (event.type == NSEventTypeKeyDown) {
            if (event.keyCode == 53) {
                [hint hide];
                return nil;
            }
            return event;
        }
        if (event.window == hint.window) return event;
        JNNote *note = hint->_note;
        if (note && event.window == note.window) {
            NSPoint screenPt = [note.window convertPointToScreen:event.locationInWindow];
            if (NSPointInRect(screenPt, hint.anchorScreenRect)) return event;
        }
        [hint hide];
        return event;
    }];
}

- (void)removeOutsideMonitor {
    if (_outsideMonitor) {
        [NSEvent removeMonitor:_outsideMonitor];
        _outsideMonitor = nil;
    }
}

- (void)showRelativeToRect:(NSRect)screenRect pinned:(BOOL)pinned {
    [self cancelTimers];
    _anchorScreenRect = screenRect;
    _pinned = pinned;
    _content.pinned = pinned;
    _content.needsDisplay = YES;

    JNNote *note = _note;
    NSScreen *screen = note.window.screen ?: NSScreen.mainScreen ?: NSScreen.screens.firstObject;
    NSPoint anchorMid = NSMakePoint(NSMidX(screenRect), NSMidY(screenRect));
    for (NSScreen *candidate in NSScreen.screens) {
        if (NSPointInRect(anchorMid, candidate.frame)) {
            screen = candidate;
            break;
        }
    }
    NSRect visible = screen ? screen.visibleFrame : NSMakeRect(0, 0, 1440, 900);

    CGFloat rightEdge = note.window ? NSMaxX(note.window.frame) : NSMaxX(screenRect);
    CGFloat x = rightEdge - kHintWidth;
    CGFloat y = NSMaxY(screenRect) + 4.0;
    if (y + kHintHeight > NSMaxY(visible)) {
        y = NSMinY(screenRect) - kHintHeight - 4.0;
    }
    NSRect frame = JNConstrainFrame(NSMakeRect(x, y, kHintWidth, kHintHeight), visible);
    [self.window setFrame:frame display:YES];

    if (note.window && self.window.parentWindow != note.window) {
        [note.window addChildWindow:self.window ordered:NSWindowAbove];
    }
    [self.window orderFront:nil];
    _visible = YES;

    if (pinned) {
        [self installOutsideMonitor];
    } else {
        [self removeOutsideMonitor];
    }
}

- (void)hide {
    [self cancelTimers];
    [self removeOutsideMonitor];
    if (self.window.parentWindow) {
        [self.window.parentWindow removeChildWindow:self.window];
    }
    [self.window orderOut:nil];
    _visible = NO;
    _pinned = NO;
    _panelHovered = NO;
    _content.pinned = NO;
}

- (void)scheduleHide {
    [_hideTimer invalidate];
    _hideTimer = nil;
    if (!_visible || _pinned || _buttonHovered || _panelHovered) return;
    __weak JNShortcutsHint *weakSelf = self;
    _hideTimer = [NSTimer scheduledTimerWithTimeInterval:kHideDelay repeats:NO block:^(NSTimer *timer) {
        (void)timer;
        JNShortcutsHint *hint = weakSelf;
        if (hint && !hint->_pinned && !hint->_buttonHovered && !hint->_panelHovered) {
            [hint hide];
        }
    }];
}

- (void)noteButtonHoverChanged:(BOOL)hovered anchorRect:(NSRect)screenRect {
    _anchorScreenRect = screenRect;
    _buttonHovered = hovered;
    if (hovered) {
        [_hideTimer invalidate];
        _hideTimer = nil;
        if (_visible) {
            [self showRelativeToRect:screenRect pinned:_pinned];
        } else if (!_showTimer) {
            __weak JNShortcutsHint *weakSelf = self;
            _showTimer = [NSTimer scheduledTimerWithTimeInterval:kShowDelay repeats:NO block:^(NSTimer *timer) {
                (void)timer;
                JNShortcutsHint *hint = weakSelf;
                if (!hint) return;
                hint->_showTimer = nil;
                if (hint->_buttonHovered && !hint->_visible) {
                    [hint showRelativeToRect:hint.anchorScreenRect pinned:NO];
                }
            }];
        }
    } else {
        [_showTimer invalidate];
        _showTimer = nil;
        [self scheduleHide];
    }
}

- (void)panelHoverChanged:(BOOL)hovered {
    _panelHovered = hovered;
    if (hovered) {
        [_hideTimer invalidate];
        _hideTimer = nil;
    } else {
        [self scheduleHide];
    }
}

- (void)togglePinnedRelativeToRect:(NSRect)screenRect {
    [self cancelTimers];
    if (_visible && _pinned) {
        [self hide];
    } else {
        [self showRelativeToRect:screenRect pinned:YES];
    }
}

@end
