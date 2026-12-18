#import "App.h"
#import "Search.h"
#import "Calendar.h"
#import "MarkdownBridge.h"
#include "../core/md_doc.h"
#include "../core/md_format.h"

@interface JNBrowser () <NSCollectionViewDataSource, NSCollectionViewDelegate, NSTableViewDataSource, NSTableViewDelegate, NSSearchFieldDelegate, NSWindowDelegate>
- (void)layoutViews;
- (void)openSelected:(id)sender;
- (void)trashSelected:(id)sender;
- (void)closeDay;
- (void)filterTag:(NSString *)tag;
- (void)sidebarHoverAtWindowPoint:(NSPoint)windowPoint;
- (void)updateSidebarHoverRow:(NSInteger)row immediate:(BOOL)immediate;
- (void)hideSidebarTooltip;
@end
@interface JNBrowserContent : NSView
@property(nonatomic, weak) JNBrowser *browser;
@end
@implementation JNBrowserContent
- (void)resizeSubviewsWithOldSize:(NSSize)oldSize { [super resizeSubviewsWithOldSize:oldSize]; [self.browser layoutViews]; }
- (void)drawRect:(NSRect)dirty { [JNColor(RGB(244,238,226)) setFill]; NSRectFill(dirty); }
@end
@interface JNCard : NSView
@property(nonatomic, copy) NSDictionary *entry, *preview;
@property(nonatomic, weak) JNBrowser *browser;
@property(nonatomic) BOOL selected;
@end
@implementation JNCard
- (BOOL)isFlipped { return YES; }
- (void)setEntry:(NSDictionary *)entry { _entry=entry; self.needsDisplay=YES; self.accessibilityLabel=entry[@"title"] ?: @"Note"; self.accessibilityRole=NSAccessibilityButtonRole; }
- (void)setPreview:(NSDictionary *)preview { _preview=preview; self.needsDisplay=YES; self.accessibilityLabel=[NSString stringWithFormat:@"%@ %@",preview[@"title"] ?: @"",preview[@"body"] ?: @""]; }
- (void)setSelected:(BOOL)selected { _selected=selected; self.needsDisplay=YES; }
- (void)mouseDown:(NSEvent *)event {
    NSPoint point=[self convertPoint:event.locationInWindow fromView:nil];
    if(event.clickCount==1 && point.y>=self.bounds.size.height-27 && point.y<self.bounds.size.height-9) {
        CGFloat x=14;
        for(NSString *tag in [_entry[@"tags"] componentsSeparatedByString:@";"]) {
            NSString *label=[@"#" stringByAppendingString:tag]; CGFloat width=[label sizeWithAttributes:@{NSFontAttributeName:[NSFont systemFontOfSize:11]}].width;
            if(tag.length && point.x>=x && point.x<x+width) { [self.browser filterTag:tag]; return; } x+=width+6;
        }
    }
    [super mouseDown:event];
}
- (void)drawRect:(NSRect)dirty {
    (void)dirty; NSInteger p=MAX(0,MIN(PALETTE_COUNT-1,[_entry[@"palette"] integerValue])); NSInteger c=MAX(0,MIN(PALETTE_SIZES[p]-1,[_entry[@"color"] integerValue]));
    NSRect card=NSInsetRect(self.bounds,4,4),bar=NSMakeRect(card.origin.x,card.origin.y,card.size.width,28);
    [JNColor(PALETTES[p][c]) setFill]; NSRectFill(card); [JNColor(palette_bar(PALETTES[p][c])) setFill]; NSRectFill(bar);
    [(_selected ? JNColor(palette_ink((int)p,(int)c)) : NSColor.blackColor) setStroke]; NSBezierPath *border=[NSBezierPath bezierPathWithRect:NSInsetRect(card,0.5,0.5)]; border.lineWidth=_selected?2:0.5; [border stroke];
    NSMutableParagraphStyle *single=[NSMutableParagraphStyle new]; single.lineBreakMode=NSLineBreakByTruncatingTail;
    NSDictionary *titleStyle=@{NSFontAttributeName:JNFont(12,YES),NSForegroundColorAttributeName:JNColor(palette_bar_ink((int)p,(int)c)),NSParagraphStyleAttributeName:single};
    NSString *title=_preview[@"title"] ?: _entry[@"title"] ?: @"";
    NSInteger origin=[_entry[@"folderOrigin"] integerValue];
    NSRect titleRect=NSMakeRect(bar.origin.x+9,bar.origin.y+5,bar.size.width-(origin!=JNRouteOriginDefault?34:18),bar.size.height-10);
    [title drawInRect:titleRect withAttributes:titleStyle];
    if(origin!=JNRouteOriginDefault) {
        NSString *symName=(origin==JNRouteOriginShared)?@"icloud":@"folder";
        NSImage *badge=[[NSImage imageWithSystemSymbolName:symName accessibilityDescription:nil]
            imageWithSymbolConfiguration:[NSImageSymbolConfiguration configurationWithPointSize:11 weight:NSFontWeightRegular]];
        if(badge) {
            badge=[badge copy];
            [badge lockFocus];
            [JNColor(palette_bar_ink((int)p,(int)c)) set];
            NSRectFillUsingOperation(NSMakeRect(0,0,badge.size.width,badge.size.height),NSCompositingOperationSourceAtop);
            [badge unlockFocus];
            [badge drawInRect:NSMakeRect(NSMaxX(bar)-22,bar.origin.y+7,14,14) fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:0.85 respectFlipped:YES hints:nil];
        }
    }
    NSColor *ink=JNColor(palette_ink((int)p,(int)c));
    NSMutableAttributedString *rich=nil;
    if(_entry[@"excerpt"]) {
        rich=[[NSMutableAttributedString alloc] initWithString:_entry[@"excerpt"] attributes:@{NSFontAttributeName:JNFont(12,NO),NSForegroundColorAttributeName:ink}];
    } else if(_preview[@"attributed"]) {
        rich=[_preview[@"attributed"] mutableCopy];
        [rich addAttribute:NSForegroundColorAttributeName value:ink range:NSMakeRange(0,rich.length)];
    } else {
        rich=[[NSMutableAttributedString alloc] initWithString:(_preview[@"body"] ?: @"") attributes:@{NSFontAttributeName:JNFont(12,NO),NSForegroundColorAttributeName:ink}];
    }
    NSString *plainText=rich.string;
    for(NSString *term in _entry[@"terms"]) {
        NSRange search=NSMakeRange(0,plainText.length);
        while(search.length) { NSRange hit=[plainText rangeOfString:term options:NSCaseInsensitiveSearch|NSDiacriticInsensitiveSearch range:search]; if(hit.location==NSNotFound || !hit.length) break;
            [rich addAttribute:NSBackgroundColorAttributeName value:[ink colorWithAlphaComponent:0.18] range:hit]; search=NSMakeRange(NSMaxRange(hit),plainText.length-NSMaxRange(hit)); }
    }
    NSRect bodyRect=NSMakeRect(card.origin.x+10,NSMaxY(bar)+7,card.size.width-20,card.size.height-65);
    [NSGraphicsContext saveGraphicsState];
    NSRectClip(bodyRect);
    [rich drawWithRect:bodyRect options:NSStringDrawingUsesLineFragmentOrigin|NSStringDrawingTruncatesLastVisibleLine];
    [NSGraphicsContext restoreGraphicsState];
    NSString *tags=[_entry[@"tags"] stringByReplacingOccurrencesOfString:@";" withString:@"  #"];
    if(tags.length) tags=[@"#" stringByAppendingString:tags];
    [tags drawInRect:NSMakeRect(card.origin.x+10,NSMaxY(card)-23,card.size.width-20,18) withAttributes:@{NSFontAttributeName:[NSFont systemFontOfSize:11],NSForegroundColorAttributeName:JNColor(palette_ink((int)p,(int)c)),NSParagraphStyleAttributeName:single}];
}
@end
@interface JNCardItem : NSCollectionViewItem @end
@implementation JNCardItem
- (void)loadView { self.view=[[JNCard alloc] initWithFrame:NSMakeRect(0,0,230,180)]; }
- (void)setSelected:(BOOL)selected { [super setSelected:selected]; ((JNCard *)self.view).selected=selected; }
@end
@interface JNCards : NSCollectionView
@property(nonatomic, weak) JNBrowser *browser;
@end
@implementation JNCards
- (void)mouseDown:(NSEvent *)event {
    [super mouseDown:event];
    if(event.clickCount==2 && !(event.modifierFlags&(NSEventModifierFlagCommand|NSEventModifierFlagShift))) {
        NSPoint point=[self convertPoint:event.locationInWindow fromView:nil];
        NSIndexPath *hit=[self indexPathForItemAtPoint:point];
        if(hit) {
            self.selectionIndexPaths=[NSSet setWithObject:hit];
            [self.browser openSelected:nil];
        }
    }
}
- (void)keyDown:(NSEvent *)event {
    if(event.keyCode==36 || event.keyCode==76) { [self.browser openSelected:nil]; return; }
    if(event.keyCode==51 || event.keyCode==117) { [self.browser trashSelected:nil]; return; }
    if(event.keyCode==96) { [self.browser.app reload:nil]; return; }
    [super keyDown:event];
}
- (NSMenu *)menuForEvent:(NSEvent *)event { (void)event; NSMenu *menu=[NSMenu new]; NSMenuItem *item=[menu addItemWithTitle:@"Move selected notes to Trash" action:@selector(trashSelected:) keyEquivalent:@""]; item.target=self.browser; return menu; }
@end
@interface JNDayTable : NSTableView
@property(nonatomic, weak) JNBrowser *browser;
@end
@implementation JNDayTable
- (void)keyDown:(NSEvent *)event {
    if(event.keyCode==53) { [self.browser closeDay]; return; }
    if(event.keyCode==36 || event.keyCode==76) { [self.browser openSelected:self]; return; }
    if(event.keyCode==115 || event.keyCode==119 || event.keyCode==116 || event.keyCode==121) {
        NSInteger row=event.keyCode==115?0:event.keyCode==119?self.numberOfRows-1:self.selectedRow+(event.keyCode==116?-8:8);
        if(self.numberOfRows) { row=MAX(0,MIN(self.numberOfRows-1,row)); [self selectRowIndexes:[NSIndexSet indexSetWithIndex:(NSUInteger)row] byExtendingSelection:NO]; [self scrollRowToVisible:row]; } return;
    }
    [super keyDown:event];
}
@end
@interface JNSidebarRowView : NSTableRowView
@end
@implementation JNSidebarRowView
- (NSBackgroundStyle)interiorBackgroundStyle { return NSBackgroundStyleNormal; }
- (void)drawSelectionInRect:(NSRect)dirtyRect {
    (void)dirtyRect;
    if (self.selectionHighlightStyle == NSTableViewSelectionHighlightStyleNone || !self.selected) return;
    NSRect pill = NSInsetRect(self.bounds, 4.5, 2.5);
    NSColor *fill = self.emphasized ? JNColor(RGB(214, 198, 170)) : JNColor(RGB(223, 213, 195));
    NSColor *stroke = self.emphasized ? JNColor(RGB(186, 166, 134)) : JNColor(RGB(204, 192, 172));
    NSBezierPath *path = [NSBezierPath bezierPathWithRoundedRect:pill xRadius:6.0 yRadius:6.0];
    [fill setFill];
    [path fill];
    [stroke setStroke];
    path.lineWidth = 1.0;
    [path stroke];
}
@end
@interface JNSidebarCellView : NSTableCellView
@property(nonatomic, strong) NSTextField *countField;
@end
@implementation JNSidebarCellView
@end

@interface JNSidebarTableView : NSTableView
@property(nonatomic, weak) JNBrowser *browser;
@end
@implementation JNSidebarTableView {
    NSTrackingArea *_hoverArea;
}
- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    if (_hoverArea) {
        [self removeTrackingArea:_hoverArea];
        _hoverArea = nil;
    }
    NSTrackingAreaOptions options = NSTrackingMouseEnteredAndExited | NSTrackingMouseMoved | NSTrackingActiveAlways | NSTrackingInVisibleRect;
    _hoverArea = [[NSTrackingArea alloc] initWithRect:NSZeroRect options:options owner:self userInfo:nil];
    [self addTrackingArea:_hoverArea];
}
- (void)mouseEntered:(NSEvent *)event {
    [self.browser sidebarHoverAtWindowPoint:event.locationInWindow];
    [super mouseEntered:event];
}
- (void)mouseMoved:(NSEvent *)event {
    [self.browser sidebarHoverAtWindowPoint:event.locationInWindow];
    [super mouseMoved:event];
}
- (void)mouseExited:(NSEvent *)event {
    [self.browser hideSidebarTooltip];
    [super mouseExited:event];
}
- (void)mouseDown:(NSEvent *)event {
    [self.browser hideSidebarTooltip];
    [super mouseDown:event];
}
- (void)scrollWheel:(NSEvent *)event {
    [self.browser hideSidebarTooltip];
    [super scrollWheel:event];
}
@end

@interface JNSidebarTooltipPanel : NSPanel
@end
@implementation JNSidebarTooltipPanel
- (BOOL)canBecomeKeyWindow { return NO; }
- (BOOL)canBecomeMainWindow { return NO; }
@end

@interface JNSidebarTooltipView : NSView
@property(nonatomic, copy) NSString *titleText;
@property(nonatomic, copy) NSString *detailText;
- (NSSize)fittingSizeForMaxWidth:(CGFloat)maxWidth;
@end
@implementation JNSidebarTooltipView
- (BOOL)isFlipped { return YES; }
- (NSDictionary *)titleAttributes {
    NSMutableParagraphStyle *para = [NSMutableParagraphStyle new];
    para.lineBreakMode = NSLineBreakByWordWrapping;
    return @{
        NSFontAttributeName: [NSFont systemFontOfSize:12 weight:NSFontWeightMedium],
        NSForegroundColorAttributeName: JNColor(RGB(42, 37, 30)),
        NSParagraphStyleAttributeName: para
    };
}
- (NSDictionary *)detailAttributes {
    NSMutableParagraphStyle *para = [NSMutableParagraphStyle new];
    para.lineBreakMode = NSLineBreakByTruncatingMiddle;
    return @{
        NSFontAttributeName: [NSFont systemFontOfSize:10.5 weight:NSFontWeightRegular],
        NSForegroundColorAttributeName: JNColor(RGB(108, 98, 84)),
        NSParagraphStyleAttributeName: para
    };
}
- (NSSize)fittingSizeForMaxWidth:(CGFloat)maxWidth {
    CGFloat padX = 10.0, padY = 6.0, gap = 2.0;
    CGFloat innerMax = MAX(60.0, maxWidth - padX * 2.0);
    NSString *title = _titleText ?: @"";
    NSRect titleRect = [title boundingRectWithSize:NSMakeSize(innerMax, 240.0)
                                           options:NSStringDrawingUsesLineFragmentOrigin | NSStringDrawingUsesFontLeading
                                        attributes:[self titleAttributes]
                                           context:nil];
    CGFloat titleW = ceil(titleRect.size.width);
    CGFloat titleH = ceil(titleRect.size.height);
    CGFloat detailW = 0.0, detailH = 0.0;
    if (_detailText.length) {
        NSSize detailSize = [_detailText sizeWithAttributes:[self detailAttributes]];
        detailW = MIN(ceil(detailSize.width), innerMax);
        detailH = ceil(detailSize.height);
    }
    CGFloat totalW = MAX(40.0, ceil(MAX(titleW, detailW) + padX * 2.0));
    CGFloat totalH = ceil(padY * 2.0 + titleH + (_detailText.length ? gap + detailH : 0.0));
    return NSMakeSize(totalW, totalH);
}
- (void)drawRect:(NSRect)dirty {
    (void)dirty;
    [NSColor.clearColor setFill];
    NSRectFill(self.bounds);
    NSRect card = NSInsetRect(self.bounds, 0.5, 0.5);
    NSBezierPath *path = [NSBezierPath bezierPathWithRoundedRect:card xRadius:6.0 yRadius:6.0];
    [JNColor(RGB(252, 249, 241)) setFill];
    [path fill];
    [JNColor(RGB(186, 166, 134)) setStroke];
    path.lineWidth = 1.0;
    [path stroke];

    CGFloat padX = 10.0, padY = 6.0, gap = 2.0;
    CGFloat innerW = MAX(1.0, self.bounds.size.width - padX * 2.0);
    NSString *title = _titleText ?: @"";
    NSDictionary *tAttrs = [self titleAttributes];
    NSRect titleBounds = [title boundingRectWithSize:NSMakeSize(innerW, 240.0)
                                             options:NSStringDrawingUsesLineFragmentOrigin | NSStringDrawingUsesFontLeading
                                          attributes:tAttrs
                                             context:nil];
    CGFloat titleH = ceil(titleBounds.size.height);
    [title drawWithRect:NSMakeRect(padX, padY, innerW, titleH)
                options:NSStringDrawingUsesLineFragmentOrigin | NSStringDrawingUsesFontLeading
             attributes:tAttrs
                context:nil];
    if (_detailText.length) {
        NSDictionary *dAttrs = [self detailAttributes];
        CGFloat detailH = ceil([_detailText sizeWithAttributes:dAttrs].height);
        [_detailText drawInRect:NSMakeRect(padX, padY + titleH + gap, innerW, detailH) withAttributes:dAttrs];
    }
}
@end

@implementation JNBrowser {
    NSSearchField *_search;
    JNCards *_cards;
    NSScrollView *_scroll,*_sidebarScroll,*_calendarScroll;
    JNSidebarTableView *_sidebar;
    JNSidebarTooltipPanel *_sidebarTooltipPanel;
    JNSidebarTooltipView *_sidebarTooltipView;
    NSTimer *_sidebarTooltipTimer;
    NSInteger _hoveredSidebarRow;
    NSSegmentedControl *_modes;
    NSButton *_settingsButton,*_calendarButton,*_openButton,*_trashButton,*_previousYear,*_nextYear,*_today;
    NSTextField *_status,*_year;
    JNCalendar *_calendar;
    NSMutableArray<NSDictionary *> *_results;
    NSArray<NSDictionary *> *_filtered,*_sidebarItems,*_dayItems;
    NSDictionary<NSString *,NSNumber *> *_recordIndices;
    NSDictionary<NSString *,JNRecord *> *_records;
    NSOperationQueue *_queue,*_previewQueue;
    NSCache<NSString *,NSDictionary *> *_previewCache;
    NSMutableSet<NSString *> *_pendingPreviews;
    NSTimer *_debounce;
    NSUInteger _generation, _cacheEpoch, _previewLoads;
    BOOL _calendarVisible,_needsRefresh,_rebuilding,_updatingCardLayout;
    NSString *_sidebarFilter;
    NSPopover *_dayPopover;
    JNDayTable *_dayTable;
}
- (instancetype)initWithApp:(JNApp *)app {
    NSWindow *window=[[NSWindow alloc] initWithContentRect:NSMakeRect(180,160,850,640) styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskResizable|NSWindowStyleMaskMiniaturizable backing:NSBackingStoreBuffered defer:NO];
    if(!(self=[super initWithWindow:window])) return nil;
    _app=app; window.appearance=[NSAppearance appearanceNamed:NSAppearanceNameAqua]; window.title=@"Jotilla MD — Notes"; window.minSize=NSMakeSize(660,480); window.delegate=self; window.releasedWhenClosed=NO;
    window.level=NSNormalWindowLevel; window.collectionBehavior=NSWindowCollectionBehaviorMoveToActiveSpace|NSWindowCollectionBehaviorFullScreenNone;
    JNBrowserContent *content=[[JNBrowserContent alloc] initWithFrame:window.contentView.bounds]; content.browser=self; window.contentView=content;
    _queue=[NSOperationQueue new]; _queue.maxConcurrentOperationCount=1; _queue.qualityOfService=NSQualityOfServiceUserInitiated;
    _previewQueue=[NSOperationQueue new]; _previewQueue.maxConcurrentOperationCount=1; _previewQueue.qualityOfService=NSQualityOfServiceUtility;
    _previewCache=[NSCache new]; _previewCache.countLimit=256; _previewCache.totalCostLimit=1024*1024; _pendingPreviews=[NSMutableSet set];
    _search=[[NSSearchField alloc] initWithFrame:NSZeroRect]; _search.placeholderString=@"Search notes, #tags, \"phrases\", -#"; _search.delegate=self; _search.drawsBackground=YES; _search.backgroundColor=NSColor.whiteColor; [content addSubview:_search];
    _modes=[NSSegmentedControl segmentedControlWithLabels:@[@"Dates",@"Tags",@"Folders"] trackingMode:NSSegmentSwitchTrackingSelectOne target:self action:@selector(sidebarMode:)]; _modes.selectedSegment=0; [content addSubview:_modes];
    _settingsButton=[NSButton buttonWithTitle:@"Sync & Folders…" target:app action:@selector(showSettings:)]; [content addSubview:_settingsButton];
    _calendarButton=[NSButton buttonWithImage:[[NSImage imageWithSystemSymbolName:@"calendar" accessibilityDescription:@"Calendar"] imageWithSymbolConfiguration:[NSImageSymbolConfiguration configurationWithPointSize:16 weight:NSFontWeightMedium]] target:self action:@selector(toggleCalendar:)];
    _calendarButton.title=@""; _calendarButton.buttonType=NSButtonTypePushOnPushOff; _calendarButton.imagePosition=NSImageOnly;
    _calendarButton.bezelStyle=NSBezelStyleToolbar; _calendarButton.imageScaling=NSImageScaleNone;
    _calendarButton.toolTip=@"Calendar / notes"; [_calendarButton setAccessibilityLabel:_calendarButton.toolTip]; [content addSubview:_calendarButton];
    _hoveredSidebarRow=-1;
    _sidebarScroll=[[NSScrollView alloc] initWithFrame:NSZeroRect]; _sidebarScroll.hasVerticalScroller=YES; _sidebarScroll.drawsBackground=YES; _sidebarScroll.backgroundColor=JNColor(RGB(235,226,209));
    _sidebar=[[JNSidebarTableView alloc] initWithFrame:NSZeroRect]; _sidebar.browser=self; _sidebar.allowsExpansionToolTips=NO; _sidebar.headerView=nil; _sidebar.rowHeight=28; _sidebar.backgroundColor=_sidebarScroll.backgroundColor; _sidebar.selectionHighlightStyle=NSTableViewSelectionHighlightStyleRegular; _sidebar.delegate=self; _sidebar.dataSource=self;
    NSTableColumn *column=[[NSTableColumn alloc] initWithIdentifier:@"filter"]; column.width=202; [_sidebar addTableColumn:column]; _sidebarScroll.documentView=_sidebar; [content addSubview:_sidebarScroll];
    _sidebarScroll.contentView.postsBoundsChangedNotifications=YES;
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(sidebarScrolled:) name:NSViewBoundsDidChangeNotification object:_sidebarScroll.contentView];
    _scroll=[[NSScrollView alloc] initWithFrame:NSZeroRect]; _scroll.hasVerticalScroller=YES; _scroll.drawsBackground=NO;
    _cards=[[JNCards alloc] initWithFrame:NSZeroRect]; _cards.browser=self; _cards.dataSource=self; _cards.delegate=self; _cards.selectable=YES; _cards.allowsMultipleSelection=YES; _cards.backgroundColors=@[JNColor(RGB(244,238,226))];
    NSCollectionViewFlowLayout *flow=[NSCollectionViewFlowLayout new]; flow.minimumInteritemSpacing=4; flow.minimumLineSpacing=4; flow.sectionInset=NSEdgeInsetsMake(0,0,8,0); _cards.collectionViewLayout=flow;
    [_cards registerClass:JNCardItem.class forItemWithIdentifier:@"note"]; _scroll.documentView=_cards; [content addSubview:_scroll];
    _scroll.contentView.postsFrameChangedNotifications=YES;
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(scrollContentFrameChanged:) name:NSViewFrameDidChangeNotification object:_scroll.contentView];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(scrollContentFrameChanged:) name:NSPreferredScrollerStyleDidChangeNotification object:nil];
    _calendarScroll=[[NSScrollView alloc] initWithFrame:NSZeroRect]; _calendarScroll.hasVerticalScroller=YES; _calendarScroll.hidden=YES;
    _calendar=[[JNCalendar alloc] initWithFrame:NSMakeRect(0,0,800,580)]; _calendar.year=[[[NSCalendar alloc] initWithCalendarIdentifier:NSCalendarIdentifierGregorian] component:NSCalendarUnitYear fromDate:NSDate.date];
    __weak JNBrowser *weakSelf=self; _calendar.choose=^(NSUInteger day,NSRect rect) { [weakSelf chooseDay:day rect:rect]; }; _calendarScroll.documentView=_calendar; [content addSubview:_calendarScroll];
    _year=[[NSTextField alloc] initWithFrame:NSZeroRect]; _year.stringValue=[NSString stringWithFormat:@"%ld",(long)_calendar.year]; _year.target=self; _year.action=@selector(changeYear:); _year.alignment=NSTextAlignmentCenter; [_year setAccessibilityLabel:@"Calendar year"]; [content addSubview:_year];
    _calendar.yearChanged=^(NSInteger year) { JNBrowser *b=weakSelf; if(b) b->_year.stringValue=[NSString stringWithFormat:@"%ld",(long)year]; };
    _previousYear=[NSButton buttonWithTitle:@"‹" target:self action:@selector(yearStep:)]; _previousYear.tag=-1;
    _nextYear=[NSButton buttonWithTitle:@"›" target:self action:@selector(yearStep:)]; _nextYear.tag=1;
    _today=[NSButton buttonWithTitle:@"Today" target:self action:@selector(today:)];
    for(NSView *v in @[_previousYear,_nextYear,_today]) [content addSubview:v];
    _status=[NSTextField labelWithString:@""]; _status.font=[NSFont systemFontOfSize:11]; _status.textColor=JNColor(RGB(58,52,43)); [content addSubview:_status];
    _openButton=[NSButton buttonWithTitle:@"Open" target:self action:@selector(openSelected:)]; _trashButton=[NSButton buttonWithTitle:@"Trash" target:self action:@selector(trashSelected:)]; [content addSubview:_openButton]; [content addSubview:_trashButton];
    _needsRefresh=YES; [self layoutViews];
    [window setFrame:JNConstrainFrame(window.frame,NSScreen.mainScreen.visibleFrame) display:NO]; return self;
}
- (void)layoutViews {
    NSSize size=self.window.contentView.bounds.size; CGFloat w=size.width,h=size.height,sidebar=210;
    _modes.frame=NSMakeRect(10,h-39,sidebar,28); _search.frame=NSMakeRect(_calendarVisible?10:sidebar+20,h-39,w-(_calendarVisible?178:sidebar+188),28);
    _settingsButton.frame=NSMakeRect(w-160,h-40,116,30); _calendarButton.frame=NSMakeRect(w-39,h-40,30,30);
    _sidebarScroll.frame=NSMakeRect(10,40,sidebar,h-88); [_sidebarScroll tile]; _sidebar.tableColumns.firstObject.width=MAX(1.0,floor(_sidebarScroll.contentSize.width));
    _scroll.frame=NSMakeRect(sidebar+20,40,w-sidebar-30,h-88);
    [self updateCardLayout];
    _calendarScroll.frame=NSMakeRect(10,40,w-20,h-124); NSInteger cols=_calendarScroll.contentSize.width>=960?4:3;
    _calendar.frame=NSMakeRect(0,0,_calendarScroll.contentSize.width,MAX(_calendarScroll.contentSize.height,12/cols*128));
    _previousYear.frame=NSMakeRect(w/2-104,h-78,32,28); _year.frame=NSMakeRect(w/2-68,h-76,82,24); _nextYear.frame=NSMakeRect(w/2+18,h-78,32,28); _today.frame=NSMakeRect(w/2+58,h-78,70,28);
    _status.frame=NSMakeRect(14,12,w-200,18); _openButton.frame=NSMakeRect(w-178,6,78,28); _trashButton.frame=NSMakeRect(w-94,6,84,28);
    _sidebarScroll.hidden=_modes.hidden=_scroll.hidden=_calendarVisible;
    _calendarScroll.hidden=_year.hidden=_previousYear.hidden=_nextYear.hidden=_today.hidden=!_calendarVisible;
    _openButton.hidden=_trashButton.hidden=_calendarVisible;
}
- (void)scrollContentFrameChanged:(NSNotification *)notification {
    (void)notification;
    if(!_calendarVisible) {
        [_sidebarScroll tile];
        _sidebar.tableColumns.firstObject.width=MAX(1.0,floor(_sidebarScroll.contentSize.width));
        [self updateCardLayout];
    }
}
- (void)updateCardLayout {
    if(_updatingCardLayout) return;
    _updatingCardLayout=YES;
    NSCollectionViewFlowLayout *flow=(NSCollectionViewFlowLayout *)_cards.collectionViewLayout;
    for(int pass=0; pass<2; ++pass) {
        [_scroll tile];
        CGFloat available=_scroll.contentSize.width;
        if(_scroll.contentView.bounds.size.width>0) available=MIN(available,_scroll.contentView.bounds.size.width);
        available=floor(available);
        if(available<1) break;
        NSInteger columns=MAX(1,(NSInteger)(available/220));
        CGFloat itemW=MAX(1,floor((available-(columns-1)*4)/columns));
        NSSize targetItemSize=NSMakeSize(itemW,182);
        BOOL widthChanged=fabs(_cards.frame.size.width-available)>0.5;
        BOOL itemChanged=fabs(flow.itemSize.width-targetItemSize.width)>0.5 || fabs(flow.itemSize.height-targetItemSize.height)>0.5;
        flow.itemSize=targetItemSize;
        if(widthChanged) _cards.frame=NSMakeRect(0,0,available,MAX(_scroll.contentSize.height,_cards.frame.size.height));
        if(widthChanged || itemChanged) {
            [flow invalidateLayout];
            [_cards layoutSubtreeIfNeeded];
        }
        CGFloat contentH=MAX(_scroll.contentSize.height,flow.collectionViewContentSize.height);
        if(fabs(_cards.frame.size.width-available)>0.5 || fabs(_cards.frame.size.height-contentH)>0.5) {
            _cards.frame=NSMakeRect(0,0,available,contentH);
        }
        [_scroll tile];
        CGFloat afterWidth=_scroll.contentSize.width;
        if(_scroll.contentView.bounds.size.width>0) afterWidth=MIN(afterWidth,_scroll.contentView.bounds.size.width);
        afterWidth=floor(afterWidth);
        if(fabs(afterWidth-available)<=0.5) break;
    }
    _updatingCardLayout=NO;
}
- (void)dealloc { [NSNotificationCenter.defaultCenter removeObserver:self]; [_queue cancelAllOperations]; [_previewQueue cancelAllOperations]; [_debounce invalidate]; [_sidebarTooltipTimer invalidate]; [_sidebarTooltipPanel orderOut:nil]; }
- (void)showWindow:(id)sender {
    [self.window deminiaturize:nil]; [super showWindow:sender]; [self.window orderFrontRegardless]; [self.window makeKeyAndOrderFront:nil];
    [self updateCardLayout];
    if(_needsRefresh) [self refresh];
}
- (void)showNotes { if(_calendarVisible) [self toggleCalendar:nil]; }
- (BOOL)windowShouldClose:(NSWindow *)sender { [self hideSidebarTooltip]; [self closeDay]; [sender orderOut:nil]; [_queue cancelAllOperations]; [_previewQueue cancelAllOperations]; [_pendingPreviews removeAllObjects]; ++_generation; _needsRefresh=YES; return NO; }
- (void)windowDidMiniaturize:(NSNotification *)notification { (void)notification; [self windowShouldClose:self.window]; }
- (void)windowDidResignKey:(NSNotification *)notification { (void)notification; [self hideSidebarTooltip]; }
- (void)windowWillMove:(NSNotification *)notification { (void)notification; [self hideSidebarTooltip]; }
- (void)windowWillStartLiveResize:(NSNotification *)notification { (void)notification; [self hideSidebarTooltip]; }
- (void)focusSearch { [self showNotes]; _sidebarFilter=nil; [self showWindow:nil]; [self.window makeFirstResponder:_search]; [_search selectText:nil]; }
- (void)invalidate { ++_cacheEpoch; [_previewQueue cancelAllOperations]; [_pendingPreviews removeAllObjects]; [_previewCache removeAllObjects]; [self refresh]; }
- (void)controlTextDidChange:(NSNotification *)notification {
    if(notification.object!=_search) return; [_debounce invalidate]; __weak JNBrowser *weakSelf=self;
    _debounce=[NSTimer scheduledTimerWithTimeInterval:0.15 repeats:NO block:^(NSTimer *timer) { (void)timer; [weakSelf refresh]; }];
}
- (void)filterTag:(NSString *)tag { _modes.selectedSegment=1; _sidebarFilter=tag; [self showNotes]; [self refresh]; }
- (void)sidebarMode:(id)sender { (void)sender; [self hideSidebarTooltip]; _sidebarFilter=nil; [self refresh]; }
- (void)sidebarScrolled:(NSNotification *)notification { (void)notification; [self hideSidebarTooltip]; }
- (BOOL)sidebarRowNeedsTooltip:(NSInteger)row title:(NSString **)outTitle detail:(NSString **)outDetail {
    if(row<0 || row>=(NSInteger)_sidebarItems.count) return NO;
    NSDictionary *item=_sidebarItems[(NSUInteger)row];
    NSString *rawName=item[@"name"] ?: @"";
    NSString *trimmedName=[rawName stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
    NSString *countStr=item[@"count"] ?: @"";
    NSString *pathTip=item[@"tooltip"] ?: @"";
    BOOL truncated=NO;
    JNSidebarCellView *cell=(JNSidebarCellView *)[_sidebar viewAtColumn:0 row:row makeIfNecessary:NO];
    if([cell isKindOfClass:JNSidebarCellView.class] && cell.textField) {
        [cell layoutSubtreeIfNeeded];
        NSSize ideal=[cell.textField.cell cellSizeForBounds:NSMakeRect(0,0,CGFLOAT_MAX,MAX(20.0,cell.textField.bounds.size.height))];
        truncated=(cell.textField.bounds.size.width>1.0) && (ideal.width>cell.textField.bounds.size.width+1.0);
    }
    if(!truncated && !pathTip.length) return NO;
    if(outTitle) *outTitle=countStr.length ? [NSString stringWithFormat:@"%@ (%@)",trimmedName,countStr] : trimmedName;
    if(outDetail) *outDetail=pathTip.length ? pathTip : nil;
    return YES;
}
- (void)ensureSidebarTooltipPanel {
    if(_sidebarTooltipPanel) return;
    _sidebarTooltipPanel=[[JNSidebarTooltipPanel alloc] initWithContentRect:NSMakeRect(0,0,120,32) styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
    _sidebarTooltipPanel.appearance=[NSAppearance appearanceNamed:NSAppearanceNameAqua];
    _sidebarTooltipPanel.opaque=NO;
    _sidebarTooltipPanel.backgroundColor=NSColor.clearColor;
    _sidebarTooltipPanel.hasShadow=YES;
    _sidebarTooltipPanel.ignoresMouseEvents=YES;
    _sidebarTooltipPanel.level=NSPopUpMenuWindowLevel;
    _sidebarTooltipPanel.releasedWhenClosed=NO;
    _sidebarTooltipPanel.collectionBehavior=NSWindowCollectionBehaviorMoveToActiveSpace|NSWindowCollectionBehaviorFullScreenNone;
    _sidebarTooltipView=[[JNSidebarTooltipView alloc] initWithFrame:NSMakeRect(0,0,120,32)];
    _sidebarTooltipPanel.contentView=_sidebarTooltipView;
}
- (void)presentSidebarTooltipForRow:(NSInteger)row {
    if(!self.window.visible || _calendarVisible || row<0 || row>=(NSInteger)_sidebarItems.count) {
        [self hideSidebarTooltip]; return;
    }
    NSString *title=nil,*detail=nil;
    if(![self sidebarRowNeedsTooltip:row title:&title detail:&detail]) {
        [self hideSidebarTooltip]; return;
    }
    [self ensureSidebarTooltipPanel];
    _sidebarTooltipView.titleText=title;
    _sidebarTooltipView.detailText=detail;
    NSSize tipSize=[_sidebarTooltipView fittingSizeForMaxWidth:440.0];
    NSRect rowRect=[_sidebar rectOfRow:row];
    NSRect visibleRowRect=NSIntersectionRect(rowRect,_sidebar.visibleRect);
    if(NSIsEmptyRect(visibleRowRect)) { [self hideSidebarTooltip]; return; }
    NSRect winRect=[_sidebar convertRect:visibleRowRect toView:nil];
    NSRect screenRowRect=[self.window convertRectToScreen:winRect];
    CGFloat x=NSMaxX(screenRowRect)+6.0;
    CGFloat y=round(NSMidY(screenRowRect)-tipSize.height/2.0);
    NSScreen *screen=self.window.screen ?: NSScreen.mainScreen;
    NSRect bounds=screen ? NSInsetRect(screen.visibleFrame,8.0,8.0) : NSMakeRect(0,0,1440,900);
    if(x+tipSize.width>NSMaxX(bounds)) x=NSMinX(screenRowRect)-tipSize.width-6.0;
    x=MAX(NSMinX(bounds),MIN(x,MAX(NSMinX(bounds),NSMaxX(bounds)-tipSize.width)));
    y=MAX(NSMinY(bounds),MIN(y,MAX(NSMinY(bounds),NSMaxY(bounds)-tipSize.height)));
    _sidebarTooltipView.frame=NSMakeRect(0,0,tipSize.width,tipSize.height);
    _sidebarTooltipView.needsDisplay=YES;
    [_sidebarTooltipPanel setFrame:NSMakeRect(x,y,tipSize.width,tipSize.height) display:YES];
    [_sidebarTooltipPanel orderFront:nil];
}
- (void)sidebarHoverAtWindowPoint:(NSPoint)windowPoint {
    if(!self.window.visible || _calendarVisible) { [self hideSidebarTooltip]; return; }
    NSPoint pt=[_sidebar convertPoint:windowPoint fromView:nil];
    NSInteger row=NSPointInRect(pt,_sidebar.visibleRect) ? [_sidebar rowAtPoint:pt] : -1;
    [self updateSidebarHoverRow:row immediate:NO];
}
- (void)updateSidebarHoverRow:(NSInteger)row immediate:(BOOL)immediate {
    if(row<0 || row>=(NSInteger)_sidebarItems.count) { [self hideSidebarTooltip]; return; }
    if(![self sidebarRowNeedsTooltip:row title:NULL detail:NULL]) { [self hideSidebarTooltip]; return; }
    if(row==_hoveredSidebarRow && (_sidebarTooltipPanel.visible || (_sidebarTooltipTimer && !immediate))) return;
    _hoveredSidebarRow=row;
    [_sidebarTooltipTimer invalidate]; _sidebarTooltipTimer=nil;
    if(immediate || _sidebarTooltipPanel.visible) {
        [self presentSidebarTooltipForRow:row];
    } else {
        __weak JNBrowser *weakSelf=self;
        _sidebarTooltipTimer=[NSTimer scheduledTimerWithTimeInterval:0.25 repeats:NO block:^(NSTimer *timer) {
            (void)timer;
            JNBrowser *b=weakSelf;
            if(b && b->_hoveredSidebarRow==row) [b presentSidebarTooltipForRow:row];
        }];
    }
}
- (void)hideSidebarTooltip {
    [_sidebarTooltipTimer invalidate]; _sidebarTooltipTimer=nil;
    _hoveredSidebarRow=-1;
    [_sidebarTooltipPanel orderOut:nil];
}
- (void)rebuildSidebar:(NSArray *)snapshot {
    NSMutableArray *items=[NSMutableArray arrayWithObject:@{@"name":_modes.selectedSegment==2?@"All folders":@"All notes",@"count":@"",@"filter":@"",@"origin":@(-1),@"synced":@(NO),@"tooltip":@""}]; NSMutableDictionary<NSString *,NSNumber *> *counts=[NSMutableDictionary dictionary];
    if(_modes.selectedSegment==2) {
        for(NSDictionary *entry in snapshot) { NSString *fkey=entry[@"folderKey"] ?: @""; counts[fkey]=@([counts[fkey] unsignedIntegerValue]+1); }
        BOOL synced=(self.app.store.syncRootURL!=nil);
        for(JNFolderInfo *folder in self.app.store.folders) {
            NSUInteger count=[counts[folder.folderKey] unsignedIntegerValue];
            NSString *label=folder.origin==JNRouteOriginDefault
                ? folder.displayName
                : [NSString stringWithFormat:@"#%@ — %@",folder.routeTag ?: @"",folder.relativePath ?: folder.directoryURL.lastPathComponent];
            [items addObject:@{@"name":label,@"count":[NSString stringWithFormat:@"%lu",(unsigned long)count],@"filter":folder.folderKey,@"origin":@(folder.origin),@"synced":@(synced),@"tooltip":folder.directoryURL.path}];
        }
    } else if(_modes.selectedSegment==1) {
        NSUInteger untagged=0;
        for(NSDictionary *entry in snapshot) { NSString *tags=entry[@"tags"]; if(!tags.length) ++untagged; else for(NSString *tag in [tags componentsSeparatedByString:@";"]) counts[tag]=@([counts[tag] unsignedIntegerValue]+1); }
        for(JNFolderInfo *folder in self.app.store.configuredRoutes) { if(folder.routeTag.length && !counts[folder.routeTag]) counts[folder.routeTag]=@0; }
        for(NSString *tag in self.app.store.sharedTags) { if(tag.length && !counts[tag]) counts[tag]=@0; }
        [items addObject:@{@"name":@"Untagged",@"count":[NSString stringWithFormat:@"%lu",(unsigned long)untagged],@"filter":@"-#"}];
        for(NSString *tag in [counts.allKeys sortedArrayUsingSelector:@selector(localizedCaseInsensitiveCompare:)]) [items addObject:@{@"name":[NSString stringWithFormat:@"#%@",tag],@"count":[counts[tag] stringValue],@"filter":tag}];
    } else {
        for(NSDictionary *entry in snapshot) { NSString *month=[NSString stringWithFormat:@"%06lu",(unsigned long)([entry[@"created"] unsignedIntegerValue]/100)]; counts[month]=@([counts[month] unsignedIntegerValue]+1); }
        NSString *year=@""; NSDateFormatter *formatter=[NSDateFormatter new]; formatter.locale=NSLocale.currentLocale;
        for(NSString *month in [[counts.allKeys sortedArrayUsingSelector:@selector(compare:)] reverseObjectEnumerator]) {
            NSString *y=[month substringToIndex:4]; if(![year isEqual:y]) { year=y; [items addObject:@{@"name":y,@"count":@"",@"filter":y}]; }
            NSInteger index=[[month substringFromIndex:4] integerValue]-1;
            if(index>=0 && index<12) [items addObject:@{@"name":[NSString stringWithFormat:@"   %@",formatter.monthSymbols[index]],@"count":[counts[month] stringValue],@"filter":month}];
        }
    }
    [self hideSidebarTooltip]; _sidebarItems=items; _rebuilding=YES; [_sidebar reloadData]; NSUInteger selected=[items indexOfObjectPassingTest:^BOOL(NSDictionary *item,NSUInteger i,BOOL *stop) { (void)i;(void)stop;return [item[@"filter"] isEqual:self->_sidebarFilter ?: @""]; }];
    if(selected==NSNotFound) { selected=0; _sidebarFilter=nil; } [_sidebar selectRowIndexes:[NSIndexSet indexSetWithIndex:selected] byExtendingSelection:NO]; [self updateSidebarSelectionStyles]; _rebuilding=NO;
}
- (NSDictionary *)entryForRecord:(JNRecord *)r {
    return @{@"id":r.identifier,@"filename":r.filename,@"url":[self.app.store URLForRecord:r],@"tags":r.tags,@"day":@(r.day),@"created":@(r.createdDay),@"title":r.displayTitle.length?r.displayTitle:r.title,@"palette":r.settings[@"palette"] ?: @"0",@"color":r.settings[@"color"] ?: @"0",@"folderKey":r.folderKey ?: @"",@"folderOrigin":@(r.routeOrigin),@"routeTag":r.routeTag ?: @"",@"folderName":r.folderURL.lastPathComponent ?: @"",@"cache":[NSString stringWithFormat:@"%lu:%@:%lu",(unsigned long)_cacheEpoch,r.identifier,(unsigned long)r.revision]};
}
- (void)recordChanged:(JNRecord *)record {
    if(!self.window.visible) { _needsRefresh=YES; return; }
    NSNumber *index=_recordIndices[record.identifier];
    if(!record.persisted || !index || _search.stringValue.length || _sidebarFilter.length || ![_results[index.unsignedIntegerValue][@"tags"] isEqual:record.tags] || ![_results[index.unsignedIntegerValue][@"folderKey"] isEqual:(record.folderKey ?: @"")]) { [self refresh]; return; }
    NSDictionary *previous=_results[index.unsignedIntegerValue], *entry=[self entryForRecord:record];
    _results[index.unsignedIntegerValue]=entry; _filtered=_results;
    if(![previous[@"day"] isEqual:entry[@"day"]]) {
        NSMutableDictionary *counts=[_calendar.counts mutableCopy]; NSNumber *old=previous[@"day"], *day=entry[@"day"];
        if(old.unsignedIntegerValue) { NSUInteger count=[counts[old] unsignedIntegerValue]; if(count<=1) [counts removeObjectForKey:old]; else counts[old]=@(count-1); }
        if(day.unsignedIntegerValue) counts[day]=@([counts[day] unsignedIntegerValue]+1); _calendar.counts=counts;
        if(_dayPopover.shown) [self closeDay];
    }
    for(JNCardItem *item in _cards.visibleItems) { JNCard *card=(JNCard *)item.view; if([card.entry[@"id"] isEqual:record.identifier]) { card.entry=entry; card.preview=[_previewCache objectForKey:entry[@"cache"]]; [self requestPreview:entry]; } }
}
- (void)refresh {
    _needsRefresh=YES; if(!self.window.visible) return; _needsRefresh=NO;
    [_debounce invalidate]; [_queue cancelAllOperations]; NSUInteger generation=++_generation;
    JNQuery *query=[[JNQuery alloc] initWithText:_search.stringValue];
    if(!query) { _filtered=@[]; [self applyResults]; _status.stringValue=@"Use at most 16 terms and close quoted phrases."; return; }
    NSMutableArray *snapshot=[NSMutableArray array]; NSMutableDictionary *records=[NSMutableDictionary dictionary];
    for(JNRecord *r in self.app.store.records) {
        records[r.identifier]=r;
        [snapshot addObject:[self entryForRecord:r]];
    }
    _records=records; [self rebuildSidebar:snapshot]; NSMutableArray *candidates=[NSMutableArray array];
    for(NSDictionary *entry in snapshot) {
        if(![query acceptsTags:entry[@"tags"]]) continue;
        if(_sidebarFilter.length && !_calendarVisible) {
            if(_modes.selectedSegment==2) { if(![entry[@"folderKey"] isEqual:_sidebarFilter]) continue; }
            else if(_modes.selectedSegment==1) { NSArray *tags=[entry[@"tags"] componentsSeparatedByString:@";"]; if([_sidebarFilter isEqual:@"-#"] ? [entry[@"tags"] length]!=0 : ![tags containsObject:_sidebarFilter]) continue; }
            else if(![[entry[@"created"] stringValue] hasPrefix:_sidebarFilter]) continue;
        }
        [candidates addObject:entry];
    }
    if(!query.requiresText) { _filtered=candidates; [self applyResults]; return; }
    _status.stringValue=@"Searching…"; __weak JNBrowser *weakSelf=self;
    NSBlockOperation *operation=[NSBlockOperation new]; __weak NSBlockOperation *weakOperation=operation;
    [operation addExecutionBlock:^{
        NSMutableArray *hits=[NSMutableArray array]; NSUInteger unreadable=0;
        for(NSDictionary *entry in candidates) { @autoreleasepool {
            if(weakOperation.cancelled) return;
            NSError *error=nil; NSURL *url=entry[@"url"];
            NSString *excerpt=nil;
            if([query matchesFile:url cancelled:^BOOL { return weakOperation.cancelled; } excerpt:&excerpt error:&error]) { NSMutableDictionary *hit=[entry mutableCopy]; if(excerpt) hit[@"excerpt"]=excerpt; hit[@"terms"]=query.terms; [hits addObject:hit]; } else if(error) ++unreadable;
        } }
        if(weakOperation.cancelled) return;
        dispatch_async(dispatch_get_main_queue(),^{ JNBrowser *b=weakSelf; if(!b || generation!=b->_generation) return; b->_filtered=hits; [b applyResults]; if(unreadable) b->_status.stringValue=[b->_status.stringValue stringByAppendingFormat:@" — %lu unreadable files",(unsigned long)unreadable]; });
    }]; [_queue addOperation:operation];
}
- (void)applyResults {
    NSMutableSet *selection=[NSMutableSet set]; for(NSIndexPath *index in _cards.selectionIndexPaths) if(index.item<(NSInteger)_results.count) [selection addObject:_results[index.item][@"id"]];
    _results=[_filtered mutableCopy]; NSMutableDictionary *indices=[NSMutableDictionary dictionaryWithCapacity:_results.count];
    [_results enumerateObjectsUsingBlock:^(NSDictionary *entry,NSUInteger i,BOOL *stop) { (void)stop; indices[entry[@"id"]]=@(i); }]; _recordIndices=indices;
    NSMutableDictionary *counts=[NSMutableDictionary dictionary];
    for(NSDictionary *entry in _results) if([entry[@"day"] unsignedIntegerValue]) counts[entry[@"day"]]=@([counts[entry[@"day"]] unsignedIntegerValue]+1);
    _calendar.counts=counts; [_cards reloadData]; NSMutableSet *paths=[NSMutableSet set];
    [_results enumerateObjectsUsingBlock:^(NSDictionary *entry,NSUInteger i,BOOL *stop) { (void)stop; if([selection containsObject:entry[@"id"]]) [paths addObject:[NSIndexPath indexPathForItem:i inSection:0]]; }]; _cards.selectionIndexPaths=paths;
    _status.stringValue=_results.count ? [NSString stringWithFormat:@"%lu %@",(unsigned long)_results.count,_results.count==1?@"note":@"notes"] : @"No matching notes"; [self layoutViews];
}
- (NSInteger)collectionView:(NSCollectionView *)view numberOfItemsInSection:(NSInteger)section { (void)view;(void)section;return (NSInteger)_results.count; }
- (NSCollectionViewItem *)collectionView:(NSCollectionView *)view itemForRepresentedObjectAtIndexPath:(NSIndexPath *)path {
    JNCardItem *item=[view makeItemWithIdentifier:@"note" forIndexPath:path]; JNCard *card=(JNCard *)item.view; NSDictionary *entry=_results[path.item];
    card.entry=entry; card.browser=self; card.preview=[_previewCache objectForKey:entry[@"cache"]]; [self requestPreview:entry]; return item;
}
- (void)requestPreview:(NSDictionary *)entry {
    NSString *key=entry[@"cache"]; if([_previewCache objectForKey:key] || [_pendingPreviews containsObject:key]) return;
    ++_previewLoads; [_pendingPreviews addObject:key]; NSURL *url=entry[@"url"]; NSString *filename=entry[@"filename"]; __weak JNBrowser *weakSelf=self;
    [_previewQueue addOperationWithBlock:^{ @autoreleasepool {
        NSFileHandle *file=[NSFileHandle fileHandleForReadingFromURL:url error:NULL]; NSData *data=[file readDataUpToLength:4096 error:NULL];
        if(data.length==4096) {
            MdDoc probe;
            if(md_doc_parse(data.bytes,data.length,&probe)==MD_OK && !probe.has_frontmatter) {
                const char *p=data.bytes;
                size_t off=(data.length>=3 && (unsigned char)p[0]==0xEF && (unsigned char)p[1]==0xBB && (unsigned char)p[2]==0xBF)?3:0;
                if(data.length-off>=3 && memcmp(p+off,"---",3)==0) {
                    NSData *more=[file readDataUpToLength:12288 error:NULL];
                    if(more.length) { NSMutableData *combined=[data mutableCopy]; [combined appendData:more]; data=combined; }
                }
            }
            md_doc_free(&probe);
        }
        [file closeAndReturnError:NULL];
        NSString *text=nil; NSUInteger usableLen=0;
        for(NSUInteger trim=0;trim<4 && trim<=data.length && !text && data;++trim) {
            usableLen=data.length-trim;
            text=[[NSString alloc] initWithBytes:data.bytes length:usableLen encoding:NSUTF8StringEncoding];
        }
        NSString *title=entry[@"title"] ?: @"";
        NSString *body=@"Preview unavailable";
        NSData *markdownData=nil;
        if(text && data) {
            MdDoc doc;
            if(md_doc_parse(data.bytes,usableLen,&doc)==MD_OK) {
                char *derived=NULL;
                if(md_doc_derive_title(&doc,doc.has_frontmatter?NULL:filename.UTF8String,&derived)==MD_OK && derived) {
                    if(derived[0]) title=[NSString stringWithUTF8String:derived] ?: title;
                    free(derived);
                }
                if(doc.body_len) markdownData=[NSData dataWithBytes:md_doc_body(&doc) length:doc.body_len];
                char *plain=NULL; size_t plainLen=0;
                if(md_format_to_plain(md_doc_body(&doc),doc.body_len,&plain,&plainLen)==MD_OK && plain) {
                    body=[[NSString alloc] initWithBytes:plain length:plainLen encoding:NSUTF8StringEncoding] ?: @"";
                    free(plain);
                } else {
                    body=@"";
                }
                md_doc_free(&doc);
            }
        }
        dispatch_async(dispatch_get_main_queue(),^{ JNBrowser *b=weakSelf; if(!b) return; [b->_pendingPreviews removeObject:key];
            NSAttributedString *attributed=nil;
            if(markdownData.length) attributed=JNMarkdownToAttributedStringScaled(markdownData.bytes,markdownData.length,NSColor.blackColor,12.0/14.0);
            NSMutableDictionary *preview=[NSMutableDictionary dictionaryWithDictionary:@{@"title":title ?: @"",@"body":body ?: @""}];
            if(attributed) preview[@"attributed"]=attributed;
            [b->_previewCache setObject:preview forKey:key cost:(body.length+title.length)*2+attributed.length*4];
            for(JNCardItem *item in b->_cards.visibleItems) { JNCard *card=(JNCard *)item.view; if([card.entry[@"cache"] isEqual:key]) card.preview=preview; }
            if(b->_dayPopover.shown) [b->_dayTable reloadData];
        });
    } }];
}
- (NSInteger)numberOfRowsInTableView:(NSTableView *)table { return (NSInteger)(table==_sidebar?_sidebarItems.count:_dayItems.count); }
- (NSTableRowView *)tableView:(NSTableView *)table rowViewForRow:(NSInteger)row {
    (void)row;
    if(table!=_sidebar) return nil;
    JNSidebarRowView *rowView=[table makeViewWithIdentifier:@"sidebarRow" owner:self];
    if(!rowView) {
        rowView=[[JNSidebarRowView alloc] initWithFrame:NSZeroRect];
        rowView.identifier=@"sidebarRow";
    }
    return rowView;
}
- (void)configureSidebarCell:(JNSidebarCellView *)cell forRow:(NSInteger)row {
    if(row<0 || row>=(NSInteger)_sidebarItems.count) return;
    NSDictionary *item=_sidebarItems[(NSUInteger)row];
    BOOL selected=(row==_sidebar.selectedRow);
    NSColor *ink=selected ? JNColor(RGB(42,37,30)) : JNColor(RGB(58,52,43));
    NSFont *font=[NSFont systemFontOfSize:12 weight:selected ? NSFontWeightSemibold : NSFontWeightRegular];
    NSTextField *field=cell.textField;
    field.font=font;
    field.textColor=ink;
    NSString *pathTip=item[@"tooltip"];
    NSString *accHelp=pathTip.length ? [NSString stringWithFormat:@"%@\n%@",item[@"name"] ?: @"",pathTip] : (item[@"name"] ?: @"");
    cell.toolTip=nil; field.toolTip=nil; cell.countField.toolTip=nil;
    cell.accessibilityHelp=accHelp;
    NSString *countStr=item[@"count"] ?: @"";
    cell.countField.stringValue=countStr;
    cell.countField.hidden=(countStr.length==0);
    cell.countField.font=[NSFont monospacedDigitSystemFontOfSize:11 weight:selected ? NSFontWeightMedium : NSFontWeightRegular];
    cell.countField.textColor=selected ? JNColor(RGB(82,73,60)) : JNColor(RGB(122,112,97));
    NSInteger origin=item[@"origin"] ? [item[@"origin"] integerValue] : -1;
    if(_modes.selectedSegment==2 && origin>=0) {
        BOOL isCloud=(origin==JNRouteOriginShared) || (origin==JNRouteOriginDefault && [item[@"synced"] boolValue]);
        NSImage *sym=[[NSImage imageWithSystemSymbolName:isCloud?@"icloud":@"folder" accessibilityDescription:nil]
            imageWithSymbolConfiguration:[NSImageSymbolConfiguration configurationWithPointSize:11 weight:selected ? NSFontWeightMedium : NSFontWeightRegular]];
        NSMutableParagraphStyle *single=[NSMutableParagraphStyle new];
        single.lineBreakMode=NSLineBreakByTruncatingTail;
        NSMutableAttributedString *attr=[NSMutableAttributedString new];
        if(sym) {
            NSImage *tinted=[sym copy];
            [tinted lockFocus];
            [ink set];
            NSRectFillUsingOperation(NSMakeRect(0,0,tinted.size.width,tinted.size.height),NSCompositingOperationSourceAtop);
            [tinted unlockFocus];
            NSTextAttachment *att=[NSTextAttachment new];
            att.image=tinted;
            att.bounds=NSMakeRect(0,-2,13,12);
            [attr appendAttributedString:[NSAttributedString attributedStringWithAttachment:att]];
            [attr appendAttributedString:[[NSAttributedString alloc] initWithString:@" "]];
        }
        [attr appendAttributedString:[[NSAttributedString alloc] initWithString:item[@"name"] attributes:@{NSFontAttributeName:font,NSForegroundColorAttributeName:ink}]];
        [attr addAttribute:NSParagraphStyleAttributeName value:single range:NSMakeRange(0,attr.length)];
        field.attributedStringValue=attr;
    } else {
        field.stringValue=item[@"name"];
    }
}
- (void)updateSidebarSelectionStyles {
    for(NSInteger r=0;r<_sidebar.numberOfRows;++r) {
        NSView *view=[_sidebar viewAtColumn:0 row:r makeIfNecessary:NO];
        if([view isKindOfClass:JNSidebarCellView.class]) [self configureSidebarCell:(JNSidebarCellView *)view forRow:r];
    }
}
- (NSView *)tableView:(NSTableView *)table viewForTableColumn:(NSTableColumn *)column row:(NSInteger)row {
    if(table==_sidebar) {
        JNSidebarCellView *cell=[table makeViewWithIdentifier:@"sidebarCell" owner:self];
        if(!cell) {
            cell=[[JNSidebarCellView alloc] initWithFrame:NSMakeRect(0,0,column.width,table.rowHeight)];
            cell.identifier=@"sidebarCell";
            NSTextField *field=[NSTextField labelWithString:@""];
            field.maximumNumberOfLines=1;
            field.usesSingleLineMode=YES;
            field.lineBreakMode=NSLineBreakByTruncatingTail;
            field.cell.truncatesLastVisibleLine=YES;
            field.font=[NSFont systemFontOfSize:12];
            field.translatesAutoresizingMaskIntoConstraints=NO;
            [field setContentCompressionResistancePriority:NSLayoutPriorityDefaultLow forOrientation:NSLayoutConstraintOrientationHorizontal];
            [field setContentHuggingPriority:NSLayoutPriorityDefaultLow forOrientation:NSLayoutConstraintOrientationHorizontal];
            [cell addSubview:field];
            cell.textField=field;

            NSTextField *countField=[NSTextField labelWithString:@""];
            countField.maximumNumberOfLines=1;
            countField.usesSingleLineMode=YES;
            countField.alignment=NSTextAlignmentRight;
            countField.font=[NSFont monospacedDigitSystemFontOfSize:11 weight:NSFontWeightRegular];
            countField.translatesAutoresizingMaskIntoConstraints=NO;
            [countField setContentCompressionResistancePriority:NSLayoutPriorityRequired forOrientation:NSLayoutConstraintOrientationHorizontal];
            [countField setContentHuggingPriority:NSLayoutPriorityRequired forOrientation:NSLayoutConstraintOrientationHorizontal];
            [cell addSubview:countField];
            cell.countField=countField;

            [NSLayoutConstraint activateConstraints:@[
                [field.leadingAnchor constraintEqualToAnchor:cell.leadingAnchor constant:10.0],
                [field.centerYAnchor constraintEqualToAnchor:cell.centerYAnchor],
                [countField.leadingAnchor constraintGreaterThanOrEqualToAnchor:field.trailingAnchor constant:6.0],
                [countField.trailingAnchor constraintEqualToAnchor:cell.trailingAnchor constant:-10.0],
                [countField.centerYAnchor constraintEqualToAnchor:cell.centerYAnchor]
            ]];
        }
        [self configureSidebarCell:cell forRow:row];
        return cell;
    }
    NSTextField *field=[table makeViewWithIdentifier:column.identifier owner:self]; if(!field) { field=[NSTextField labelWithString:@""]; field.identifier=column.identifier; field.lineBreakMode=NSLineBreakByTruncatingTail; field.font=[NSFont systemFontOfSize:12]; }
    NSDictionary *entry=_dayItems[(NSUInteger)row],*preview=[_previewCache objectForKey:entry[@"cache"]]; NSString *title=preview[@"title"]; if(!title.length) title=entry[@"title"]; if(!title.length) title=[preview[@"body"] componentsSeparatedByString:@"\n"].firstObject; field.stringValue=title.length?title:@"Untitled"; [self requestPreview:entry];
    return field;
}
- (void)tableViewSelectionDidChange:(NSNotification *)notification { if(notification.object==_sidebar && !_rebuilding && _sidebar.selectedRow>=0) { _sidebarFilter=_sidebarItems[(NSUInteger)_sidebar.selectedRow][@"filter"]; [self updateSidebarSelectionStyles]; [self refresh]; } }
- (void)toggleCalendar:(id)sender { (void)sender; [self hideSidebarTooltip]; [self closeDay]; _calendarVisible=!_calendarVisible; _calendarButton.state=_calendarVisible?NSControlStateValueOn:NSControlStateValueOff; [self layoutViews]; [self refresh]; }
- (void)changeYear:(id)sender { (void)sender; _calendar.year=_year.integerValue; _year.stringValue=[NSString stringWithFormat:@"%ld",(long)_calendar.year]; [self closeDay]; }
- (void)yearStep:(NSButton *)sender { _year.integerValue=_calendar.year+sender.tag; [self changeYear:nil]; }
- (void)today:(id)sender { (void)sender; NSDateComponents *c=[[[NSCalendar alloc] initWithCalendarIdentifier:NSCalendarIdentifierGregorian] components:NSCalendarUnitYear|NSCalendarUnitMonth|NSCalendarUnitDay fromDate:NSDate.date]; _calendar.year=c.year; _year.stringValue=[NSString stringWithFormat:@"%ld",(long)c.year]; _calendar.selected=(NSUInteger)(c.year*10000+c.month*100+c.day); [_calendar scrollRectToVisible:[_calendar cell:(unsigned)_calendar.selected]]; }
- (void)chooseDay:(NSUInteger)day rect:(NSRect)rect {
    [self closeDay]; NSMutableArray *items=[NSMutableArray array]; for(NSDictionary *entry in _results) if([entry[@"day"] unsignedIntegerValue]==day) [items addObject:entry];
    if(items.count==1) { [self.app openRecord:_records[items[0][@"id"]] activate:YES]; return; } if(!items.count) return; _dayItems=items;
    NSViewController *controller=[NSViewController new]; NSScrollView *scroll=[[NSScrollView alloc] initWithFrame:NSMakeRect(0,0,300,MIN(300,items.count*28+8))]; scroll.hasVerticalScroller=YES;
    _dayTable=[[JNDayTable alloc] initWithFrame:scroll.bounds]; _dayTable.browser=self; _dayTable.headerView=nil; _dayTable.rowHeight=28; _dayTable.delegate=self; _dayTable.dataSource=self; _dayTable.target=self; _dayTable.doubleAction=@selector(openSelected:);
    NSTableColumn *column=[[NSTableColumn alloc] initWithIdentifier:@"day"]; column.width=280; [_dayTable addTableColumn:column]; scroll.documentView=_dayTable; controller.view=scroll;
    _dayPopover=[NSPopover new]; _dayPopover.behavior=NSPopoverBehaviorTransient; _dayPopover.contentViewController=controller; [_dayPopover showRelativeToRect:rect ofView:_calendar preferredEdge:NSMaxYEdge];
    [_dayTable selectRowIndexes:[NSIndexSet indexSetWithIndex:0] byExtendingSelection:NO]; [_dayTable.window makeFirstResponder:_dayTable];
}
- (void)closeDay { [_dayPopover close]; _dayPopover=nil; _dayItems=nil; if(_calendarVisible) [self.window makeFirstResponder:_calendar]; }
- (void)openSelected:(id)sender {
    if(sender==_dayTable) { NSInteger row=_dayTable.selectedRow; if(row>=0 && row<(NSInteger)_dayItems.count) { JNRecord *record=_records[_dayItems[(NSUInteger)row][@"id"]]; [self closeDay]; [self.app openRecord:record activate:YES]; } return; }
    for(NSIndexPath *path in _cards.selectionIndexPaths) if(path.item<(NSInteger)_results.count) [self.app openRecord:_records[_results[path.item][@"id"]] activate:YES];
}
- (void)trashSelected:(id)sender {
    (void)sender; NSMutableArray *records=[NSMutableArray array]; for(NSIndexPath *path in _cards.selectionIndexPaths) if(path.item<(NSInteger)_results.count) [records addObject:_records[_results[path.item][@"id"]]]; if(!records.count) return;
    NSAlert *alert=[NSAlert new]; alert.messageText=[NSString stringWithFormat:@"Move %lu note(s) to Trash?",(unsigned long)records.count]; [alert addButtonWithTitle:@"Cancel"]; [alert addButtonWithTitle:@"Move to Trash"]; if([alert runModal]!=NSAlertSecondButtonReturn) return;
    for(JNRecord *record in records) {
        NSError *error=nil;
        JNNote *note=self.app.notes[record.identifier];
        if (note && !note.externalConflict && !note.saveFailed) {
            if (![note flush:&error] && !note.externalConflict) { JNError(error); break; }
        }
        if (![self.app.store remove:record error:&error]) { JNError(error); break; }
        [note detach]; [self.app.notes removeObjectForKey:record.identifier];
    }
    [self refresh];
}
@end
