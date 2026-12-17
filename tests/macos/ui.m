#import "../../src/macos/App.h"
#import "../../src/macos/Settings.h"
#import "../../src/macos/Watcher.h"
#import "../../src/macos/Palette.h"
#import "../../src/macos/ShortcutsHint.h"
#import "../../src/macos/Calendar.h"
#import "../../src/macos/MarkdownBridge.h"
#include <stdio.h>
#include <sys/stat.h>

@interface NSView (PaletteTests)
- (NSInteger)hit:(NSPoint)point;
@end
@interface JNApp (Tests)
- (void)installMenu;
- (void)screenChanged:(NSNotification *)notification;
- (void)restore;
@end
@interface JNBrowser (Tests)
- (void)toggleCalendar:(id)sender;
- (void)chooseDay:(NSUInteger)day rect:(NSRect)rect;
- (void)closeDay;
- (void)sidebarMode:(id)sender;
- (void)trashSelected:(id)sender;
- (BOOL)windowShouldClose:(NSWindow *)window;
@end
static unsigned checks;
static void check(BOOL ok, const char *label) {
    ++checks; if (!ok) { fprintf(stderr,"FAIL UI: %s\n",label); exit(1); }
}
static void pump(NSTimeInterval seconds) {
    NSDate *end=[NSDate dateWithTimeIntervalSinceNow:seconds];
    while (end.timeIntervalSinceNow>0) {
        NSEvent *event=[NSApp nextEventMatchingMask:NSEventMaskAny untilDate:[NSDate dateWithTimeIntervalSinceNow:0.01] inMode:NSDefaultRunLoopMode dequeue:YES];
        if (event) [NSApp sendEvent:event];
        [NSApp updateWindows];
    }
}
static void capture(NSView *view, NSString *name) {
    [view layoutSubtreeIfNeeded]; [view displayIfNeeded];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    CGImageRef image=CGWindowListCreateImage(CGRectNull,kCGWindowListOptionIncludingWindow,(CGWindowID)view.window.windowNumber,kCGWindowImageBoundsIgnoreFraming);
#pragma clang diagnostic pop
    NSBitmapImageRep *bitmap;
    if(image) { bitmap=[[NSBitmapImageRep alloc] initWithCGImage:image]; CGImageRelease(image); }
    else { bitmap=[view bitmapImageRepForCachingDisplayInRect:view.bounds]; [view cacheDisplayInRect:view.bounds toBitmapImageRep:bitmap]; }
    NSString *directory=@"build/macos/ui-snapshots"; [NSFileManager.defaultManager createDirectoryAtPath:directory withIntermediateDirectories:YES attributes:nil error:NULL];
    check([[bitmap representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:[directory stringByAppendingPathComponent:name] atomically:YES],"capture real AppKit rendering");
}
static NSMenuItem *command(NSInteger tag) { NSMenuItem *item=[NSMenuItem new]; item.tag=tag; return item; }
static void setText(JNNote *note, NSString *text) {
    [note.editor insertText:text replacementRange:NSMakeRange(0,note.editor.string.length)];
    [note.editor.undoManager removeAllActions];
}
static void undo(JNNote *note) { check(note.editor.undoManager.canUndo,"command registers undo"); [note.editor.undoManager undo]; }
static void redo(JNNote *note) { check(note.editor.undoManager.canRedo,"command registers redo"); [note.editor.undoManager redo]; }
static NSEvent *key(NSWindow *window, NSString *characters, unsigned short code, NSEventModifierFlags modifiers) {
    return [NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:modifiers timestamp:0 windowNumber:window.windowNumber context:nil characters:characters charactersIgnoringModifiers:characters isARepeat:NO keyCode:code];
}
static void rightClickPalettes(JNNote *note) {
    NSRect original=note.window.frame;
    for(NSScreen *screen in NSScreen.screens) {
        NSRect frame=original; frame.origin=NSMakePoint(NSMinX(screen.visibleFrame)+32,NSMinY(screen.visibleFrame)+32);
        [note.window setFrame:JNConstrainFrame(frame,screen.visibleFrame) display:YES];
        for(NSUInteger i=0;i<12;++i) {
            [note.window makeKeyAndOrderFront:nil]; [note.window makeFirstResponder:note.editor];
            NSRange selection=NSMakeRange(0,i%2 ? MIN(5,note.editor.string.length) : 0);
            note.editor.selectedRange=selection;
            NSPoint point=[note.editor convertPoint:NSMakePoint(40,20) toView:nil];
            NSEvent *event=[NSEvent mouseEventWithType:NSEventTypeRightMouseDown location:point modifierFlags:0 timestamp:0 windowNumber:note.window.windowNumber context:nil eventNumber:0 clickCount:1 pressure:1];
            [note.window sendEvent:event];
            JNPalette *picker=[note valueForKey:@"picker"];
            check(picker.window.visible && picker.window.parentWindow==note.window,"right-click opens an attached palette");
            check(picker.window.screen==screen && NSContainsRect(screen.visibleFrame,picker.window.frame),"right-click palette stays on its screen");
            check(NSEqualRanges(note.editor.selectedRange,selection),"right-click preserves text selection");
            check([((NSTextField *)[picker valueForKey:@"mode"]).stringValue isEqual:@"Note color"],"right-click always targets note background color");
            if(i%3) {
                [picker step:1]; [picker choose:0];
                check([note.record.settings[@"palette"] integerValue]==picker.palette,"right-click applies background palette");
            } else [picker cancel:nil];
            check(!picker.window.visible && !picker.window.parentWindow,"right-click palette closes cleanly for repeated use");
        }
    }
    [note.window setFrame:original display:YES]; note.editor.selectedRange=NSMakeRange(0,0);
}
static NSView *findView(NSView *root, Class cls) {
    if([root isKindOfClass:cls]) return root;
    for(NSView *child in root.subviews) { NSView *found=findView(child,cls); if(found) return found; } return nil;
}
static void answerAlert(NSString *buttonTitle, void (^edit)(NSWindow *)) {
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,50*NSEC_PER_MSEC),dispatch_get_main_queue(),^{
        NSWindow *window=NSApp.modalWindow; check(window!=nil,"native dialog is modal"); if(edit) edit(window);
        NSMutableArray *pending=[NSMutableArray arrayWithObject:window.contentView];
        while(pending.count) { NSView *v=pending.lastObject; [pending removeLastObject]; if([v isKindOfClass:NSButton.class] && [((NSButton *)v).title isEqual:buttonTitle]) { [(NSButton *)v performClick:nil]; return; } [pending addObjectsFromArray:v.subviews]; }
        check(NO,"dialog button exists");
    });
}
static void denseBrowserChecks(void) {
    NSURL *root=[[NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES] URLByAppendingPathComponent:NSUUID.UUID.UUIDString];
    [NSFileManager.defaultManager createDirectoryAtURL:root withIntermediateDirectories:YES attributes:nil error:NULL];
    NSMutableDictionary *notesState=[NSMutableDictionary dictionary];
    for(NSUInteger i=0;i<300;++i) {
        NSString *identifier=[NSString stringWithFormat:@"20260101-120000-%04lx",(unsigned long)i];
        NSString *md=[NSString stringWithFormat:@"---\nid: %@\ntags: [work]\n---\n\nA realistic note preview\nWith another line.\n",identifier];
        check([md writeToURL:[root URLByAppendingPathComponent:[identifier stringByAppendingPathExtension:@"md"]] atomically:NO encoding:NSUTF8StringEncoding error:NULL],"write dense-grid .md fixture");
        notesState[identifier]=@{@"open":@NO};
    }
    NSData *state=[NSJSONSerialization dataWithJSONObject:@{@"sync_root":NSNull.null,@"local_routes":@{},@"window_state":notesState} options:0 error:NULL];
    [state writeToURL:[root URLByAppendingPathComponent:@"local_config.json"] atomically:NO];
    NSError *error=nil; JNApp *app=[JNApp new]; app.store=[[JNStore alloc] initWithDirectory:root error:&error];
    check(app.store.records.count==300,"dense browser loads 300 notes"); [app browse:nil]; pump(0.1);
    JNBrowser *browser=[app valueForKey:@"browser"]; NSCollectionView *cards=[browser valueForKey:@"cards"];
    const CGFloat widths[]={660,850,1200,710,850};
    for(NSUInteger w=0;w<sizeof(widths)/sizeof(widths[0]);++w) {
        [browser.window setContentSize:NSMakeSize(widths[w],520)]; pump(0.05);
        NSRect frames[300]; BOOL separated=YES,valid=YES;
        for(NSUInteger i=0;i<300;++i) {
            NSCollectionViewLayoutAttributes *attributes=[cards.collectionViewLayout layoutAttributesForItemAtIndexPath:[NSIndexPath indexPathForItem:i inSection:0]];
            if(!attributes) { valid=NO; break; }
            frames[i]=attributes.frame;
            valid=valid && frames[i].size.width>0 && frames[i].size.height>0 && NSMinX(frames[i])>=0 && NSMaxX(frames[i])<=cards.bounds.size.width+1;
            for(NSUInteger j=0;j<i;++j) {
                if(NSIntersectsRect(frames[i],frames[j])) separated=NO;
                if(fabs(NSMinY(frames[i])-NSMinY(frames[j]))<1 && fabs(NSMinX(frames[i])-NSMinX(frames[j]))-frames[i].size.width<3.9) separated=NO;
                if(fabs(NSMinX(frames[i])-NSMinX(frames[j]))<1 && fabs(NSMinY(frames[i])-NSMinY(frames[j]))-frames[i].size.height<3.9) separated=NO;
            }
        }
        check(valid && separated,"dense native grid keeps all rows and columns separated after resize");
    }
    [browser toggleCalendar:nil]; [browser toggleCalendar:nil]; pump(0.05);
    check([cards numberOfItemsInSection:0]==300 && cards.visibleItems.count>0,"dense grid returns from calendar with visible cards");
    [browser windowShouldClose:browser.window]; [NSFileManager.defaultManager removeItemAtURL:root error:NULL];
}
static void hiddenScrollChecks(JNNote *note) {
    NSScrollView *scroll=note.editor.enclosingScrollView;
    check(!scroll.hasVerticalScroller && !scroll.hasHorizontalScroller,"note never displays a scrollbar");
    check(fabs(scroll.contentSize.width-scroll.bounds.size.width)<0.5,"hidden scrollbar reserves no gutter");
}
static void scrollingAndRecallChecks(void) {
    NSURL *root=[[NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES] URLByAppendingPathComponent:NSUUID.UUID.UUIDString];
    NSError *error=nil; JNApp *app=[JNApp new]; app.store=[[JNStore alloc] initWithDirectory:root error:&error];
    check(app.store!=nil,"isolated scrolling archive");
    [app newNote:nil]; JNNote *note=app.notes.allValues.firstObject;
    [note.editor insertText:@"Short note" replacementRange:NSMakeRange(0,0)];
    check([note flush:&error] && !note.scrolling,"legacy default remains bounded");
    NSString *identifier=note.record.identifier;
    NSMutableString *longText=[NSMutableString string];
    for (NSUInteger i=0;i<160;++i) [longText appendFormat:@"Line %lu — Caffè 🌿\n",(unsigned long)i];
    NSPasteboard *clipboard=[NSPasteboard pasteboardWithUniqueName];
    [clipboard setString:longText forType:NSPasteboardTypeString];
    note.editor.selectedRange=NSMakeRange(0,note.editor.string.length);
    answerAlert(@"OK",nil); [note.editor readSelectionFromPasteboard:clipboard type:NSPasteboardTypeString];
    check([note.editor.string isEqual:@"Short note"],"rejected paste explains overflow and preserves text");
    answerAlert(@"Cancel",nil); [note toggleScrolling:nil]; check(!note.scrolling,"scrolling scope can be cancelled");
    answerAlert(@"Only this note",nil); [note toggleScrolling:nil];
    check(note.scrolling && ![app.store.preferences[@"scroll"] boolValue],"per-note scrolling leaves default unchanged");
    [app newNote:nil]; JNNote *other=nil;
    for(JNNote *candidate in app.notes.allValues) if(candidate!=note) other=candidate;
    check(other && !other.scrolling,"other notes retain bounded mode");
    answerAlert(@"Only this note",nil); [note toggleScrolling:nil];
    check(!note.scrolling,"short text can return to bounded mode");
    answerAlert(@"This note and new notes",nil); [note toggleScrolling:nil];
    check(note.scrolling && [app.store.preferences[@"scroll"] boolValue] && !other.scrolling,"saved default does not alter existing notes");
    note.editor.selectedRange=NSMakeRange(0,note.editor.string.length);
    [note.editor readSelectionFromPasteboard:clipboard type:NSPasteboardTypeString];
    check([note.editor.string isEqual:longText],"scrollable notes accept complete long paste");
    check([note resizeTo:NSMakeSize(240,180)],"scrollable note can shrink without clipping its document");
    hiddenScrollChecks(note);
    [note.editor moveToBeginningOfDocument:nil]; [note.editor scrollRangeToVisible:note.editor.selectedRange];
    NSScrollView *scroll=note.editor.enclosingScrollView;
    CGFloat top=scroll.contentView.bounds.origin.y;
    CGEventRef wheel=CGEventCreateScrollWheelEvent(NULL,kCGScrollEventUnitLine,1,-5);
    [note.editor scrollWheel:[NSEvent eventWithCGEvent:wheel]]; CFRelease(wheel); pump(0.1);
    check(scroll.contentView.bounds.origin.y>top,"native wheel scrolls with no visible scrollbar");
    [note.editor moveToEndOfDocument:nil]; [note.editor scrollRangeToVisible:note.editor.selectedRange];
    check(scroll.contentView.bounds.origin.y>top,"native end navigation reveals the end");
    [note.editor moveToBeginningOfDocument:nil]; [note.editor scrollRangeToVisible:note.editor.selectedRange];
    check(scroll.contentView.bounds.origin.y<1,"native home navigation returns to the top");
    [note.editor keyDown:key(note.window,[NSString stringWithFormat:@"%C",(unichar)NSPageDownFunctionKey],121,NSEventModifierFlagFunction)]; pump(0.2);
    check(scroll.contentView.bounds.origin.y>top,"Page Down scrolls the native document");
    [note.editor keyDown:key(note.window,[NSString stringWithFormat:@"%C",(unichar)NSPageUpFunctionKey],116,NSEventModifierFlagFunction)]; pump(0.2);
    hiddenScrollChecks(note); capture(note.window.contentView,@"scrolling-no-bars.png");
    answerAlert(@"OK",nil); [note toggleScrolling:nil]; check(note.scrolling,"overflow blocks disabling scrolling without losing text");
    [note fold:nil]; [note fold:nil]; hiddenScrollChecks(note);
    [note showAtPointer:NO activate:YES];
    check([app flush:&error],"save recent identity, long note and scrolling default");
    [note close]; pump(0.1); check(!app.notes[identifier],"close recent note into archive");
    app.store.preferences[@"last_note"]=identifier;
    [app recallNote:nil]; note=app.notes[identifier];
    check(note && note.window.visible && note.scrolling && [note.editor.string isEqual:longText],"recall reopens same archived long note");
    [other detach]; [app.notes removeObjectForKey:other.record.identifier];
    [note showAtPointer:NO activate:YES]; check([app flush:&error],"persist recent note before reload");
    [note detach]; [app.notes removeAllObjects];
    check([app.store reload:&error],"read settings back from disk");
    [app restore]; note=app.notes[identifier];
    check(note.scrolling && [app.store.preferences[@"scroll"] boolValue] && [app.store.preferences[@"last_note"] isEqual:identifier],
          "restoration preserves per-note mode, default and last-note identity");
    hiddenScrollChecks(note);
    [app newNote:nil]; JNNote *fresh=nil;
    for(JNNote *candidate in app.notes.allValues) if(candidate!=note) fresh=candidate;
    check(fresh.scrolling,"new note inherits reloaded default");
    [note showAtPointer:NO activate:YES]; [note fold:nil]; [note.window orderOut:nil];
    NSUInteger count=app.notes.count; [app installMenu];
    NSStatusItem *status=[app valueForKey:@"status"]; [status.button performClick:nil];
    check(!note.window.visible,"single status click waits for double-click interval");
    pump(NSEvent.doubleClickInterval+0.1);
    check(note.window.visible && !note.collapsed && app.notes.count==count,"single status click recalls and unfolds without creating a note");
    [note.window orderOut:nil]; pump(NSEvent.doubleClickInterval+0.1);
    check(!note.window.visible,"status click timer does not repeat");
    [note detach]; [app.notes removeObjectForKey:identifier];
    check([app.store remove:note.record error:&error],"delete recent note fixture");
    app.store.preferences[@"last_note"]=identifier; [app recallNote:nil];
    JNBrowser *browser=[app valueForKey:@"browser"];
    check(browser.window.visible && !app.notes[identifier],"missing recent note opens explorer without recreating it");

    for(JNNote *n in app.notes.allValues) [n detach];
    [browser.window orderOut:nil]; [clipboard releaseGlobally];
    [NSFileManager.defaultManager removeItemAtURL:root error:NULL];
}
static void markdownEditorChecks(void) {
    NSURL *root=[[NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES] URLByAppendingPathComponent:NSUUID.UUID.UUIDString];
    NSError *error=nil; JNApp *app=[JNApp new]; app.store=[[JNStore alloc] initWithDirectory:root error:&error];
    check(app.store!=nil,"isolated markdown editor archive");
    [app installMenu];
    [app newNote:nil]; JNNote *note=app.notes.allValues.firstObject;
    [note resizeTo:NSMakeSize(420,340)];
    [note showAtPointer:NO activate:YES];

    /* Live typing '# ', '## ', '### ' and Enter resetting next line to Body */
    [note.editor insertText:@"# " replacementRange:NSMakeRange(0,0)];
    check([[note.editor.typingAttributes objectForKey:JNBlockTypeAttributeName] integerValue]==MD_BLOCK_H1,"typing '# ' activates H1");
    [note.editor insertText:@"Titolo" replacementRange:note.editor.selectedRange];
    check([[note.editor.textStorage attribute:JNBlockTypeAttributeName atIndex:0 effectiveRange:NULL] integerValue]==MD_BLOCK_H1,"H1 attribute on typed heading");
    check([note insertNewlineWithShift:NO],"Enter on heading handled");
    check([[note.editor.typingAttributes objectForKey:JNBlockTypeAttributeName] integerValue]==MD_BLOCK_PARAGRAPH,"Enter after heading resets next line to Body");

    /* Heading menu commands Cmd+2, Cmd+3, Cmd+0 and undo/redo */
    [note.editor insertText:@"Sub" replacementRange:note.editor.selectedRange];
    [note.editor.undoManager removeAllActions];
    check([NSApp.mainMenu performKeyEquivalent:key(note.window,@"2",19,NSEventModifierFlagCommand)],"Cmd+2 applies H2");
    NSUInteger subIdx=[note.editor.string rangeOfString:@"Sub"].location;
    check([[note.editor.textStorage attribute:JNBlockTypeAttributeName atIndex:subIdx effectiveRange:NULL] integerValue]==MD_BLOCK_H2,"line becomes H2");
    undo(note);
    check([[note.editor.textStorage attribute:JNBlockTypeAttributeName atIndex:subIdx effectiveRange:NULL] integerValue]==MD_BLOCK_PARAGRAPH,"H2 undo restores paragraph");
    redo(note);
    check([[note.editor.textStorage attribute:JNBlockTypeAttributeName atIndex:subIdx effectiveRange:NULL] integerValue]==MD_BLOCK_H2,"H2 redo reapplies H2");

    /* Backspace at col 0 resets heading to Body */
    note.editor.selectedRange=NSMakeRange(subIdx,0);
    [note.editor doCommandBySelector:@selector(deleteBackward:)];
    check([[note.editor.textStorage attribute:JNBlockTypeAttributeName atIndex:subIdx effectiveRange:NULL] integerValue]==MD_BLOCK_PARAGRAPH,"heading reset to paragraph on Backspace");
    check([NSApp.mainMenu performKeyEquivalent:key(note.window,@"3",20,NSEventModifierFlagCommand)],"Cmd+3 applies H3");
    check([[note.editor.textStorage attribute:JNBlockTypeAttributeName atIndex:subIdx effectiveRange:NULL] integerValue]==MD_BLOCK_H3,"line becomes H3");

    /* Live typing '- [ ] ' and '- [x] ', Cmd+L toggle, and checking without ~~ in .md */
    [note.editor moveToEndOfDocument:nil];
    [note.editor insertText:@"\n- [ ] " replacementRange:note.editor.selectedRange];
    check([note.editor.string hasSuffix:@"\n\u2610 "],"typing '- [ ] ' converts to unchecked box");
    [note.editor insertText:@"Fare" replacementRange:note.editor.selectedRange];
    [note.editor insertText:@"\n- [x] " replacementRange:note.editor.selectedRange];
    check([note.editor.string hasSuffix:@"\n\u2611 "],"typing '- [x] ' converts to checked box");
    [note.editor insertText:@"Fatto" replacementRange:note.editor.selectedRange];
    [note.editor moveToEndOfDocument:nil];
    [note.editor insertText:@"\nNormale" replacementRange:note.editor.selectedRange];
    check([NSApp.mainMenu performKeyEquivalent:key(note.window,@"l",37,NSEventModifierFlagCommand)],"Cmd+L toggles line into checklist");
    check([note.editor.string hasSuffix:@"\n\u2610 Normale"],"Cmd+L adds checkbox prefix");
    [note toggleChecklistLine:nil];
    check([note.editor.string hasSuffix:@"\nNormale"],"toggleChecklistLine removes checkbox prefix");

    /* Inline styles + flush to .md */
    NSRange normalRange=[note.editor.string rangeOfString:@"Normale"];
    note.editor.selectedRange=NSMakeRange(normalRange.location,3);
    [note format:command(1)];
    [note format:command(2)];
    note.editor.selectedRange=NSMakeRange(normalRange.location+4,3);
    [note format:command(3)];
    [note format:command(4)];
    check([note flush:&error],"flush markdown note");
    NSString *expectedDateTitle=[NSString stringWithFormat:@"%@ - Titolo.md",[note.record.identifier substringToIndex:8]];
    check([note.record.filename isEqualToString:expectedDateTitle],"saved note uses YYYYMMDD - Title.md filename");
    NSString *disk=[NSString stringWithContentsOfURL:[app.store URLForRecord:note.record] encoding:NSUTF8StringEncoding error:&error];
    check([disk containsString:@"# Titolo\n### Sub\n- [ ] Fare\n- [x] Fatto\n"],"saved .md contains headings and checklists without spurious strike");
    check(![disk containsString:@"~~Fatto~~"],"checked item has no strikethrough marker in .md");
    check([disk containsString:@"***Nor***m~~<u>ale</u>~~"],"saved .md contains bold/italic/underline/strike markers");

    /* Regression: re-selecting formatted text toggles bold/italic/underline/strike OFF, including across reload, boundary whitespace, checklist lines, and mixed runs */
    JNRecord *savedRec=note.record;
    [note close]; pump(0.05);
    [app openRecord:savedRec activate:YES];
    note=app.notes[savedRec.identifier];
    check(note!=nil,"reopen note to verify inline style toggle off");
    NSRange norRange=[note.editor.string rangeOfString:@"Nor"];
    note.editor.selectedRange=norRange;
    [note format:command(1)];
    [note format:command(2)];
    NSRange aleRange=[note.editor.string rangeOfString:@"ale"];
    note.editor.selectedRange=aleRange;
    [note format:command(3)];
    [note format:command(4)];
    check([note flush:&error],"flush toggled-off inline styles");
    disk=[NSString stringWithContentsOfURL:[app.store URLForRecord:note.record] encoding:NSUTF8StringEncoding error:&error];
    check([disk containsString:@"Normale"],"toggling bold/italic/underline/strike off restores plain text");

    /* Checklist line with bold/italic/underline: selecting whole line including checkbox prefix toggles formatting off */
    NSRange fareLine=[note.editor.string lineRangeForRange:[note.editor.string rangeOfString:@"Fare"]];
    note.editor.selectedRange=[note.editor.string rangeOfString:@"Fare"];
    [note format:command(1)];
    [note format:command(2)];
    [note format:command(3)];
    note.editor.selectedRange=fareLine;
    [note format:command(1)];
    [note format:command(2)];
    [note format:command(3)];
    check([note flush:&error],"flush checklist line after toggling styles off across prefix");
    disk=[NSString stringWithContentsOfURL:[app.store URLForRecord:note.record] encoding:NSUTF8StringEncoding error:&error];
    check([disk containsString:@"- [ ] Fare\n"],"selecting entire checklist line toggles inline styles off cleanly");

    /* Boundary whitespace around formatted text + mixed selection toggle */
    [note.editor insertText:@"\nplain bolded end" replacementRange:NSMakeRange(note.editor.string.length,0)];
    NSRange boldedRange=[note.editor.string rangeOfString:@"bolded"];
    note.editor.selectedRange=boldedRange;
    [note format:command(1)];
    check([note flush:&error],"flush bolded word");
    NSRange withSpaces=NSMakeRange(boldedRange.location-1,boldedRange.length+2);
    note.editor.selectedRange=withSpaces;
    [note format:command(1)];
    check(([[note.editor.textStorage attribute:JNInlineStyleAttributeName atIndex:boldedRange.location effectiveRange:NULL] unsignedCharValue]&MD_STYLE_BOLD)==0,"selection including boundary spaces toggles bold off");
    NSRange mixedLine=[note.editor.string lineRangeForRange:[note.editor.string rangeOfString:@"plain bolded end"]];
    note.editor.selectedRange=boldedRange;
    [note format:command(1)];
    note.editor.selectedRange=mixedLine;
    [note format:command(1)];
    check(([[note.editor.textStorage attribute:JNInlineStyleAttributeName atIndex:mixedLine.location effectiveRange:NULL] unsignedCharValue]&MD_STYLE_BOLD)!=0,"first Cmd+B on mixed selection applies bold to all");
    [note format:command(1)];
    check(([[note.editor.textStorage attribute:JNInlineStyleAttributeName atIndex:boldedRange.location effectiveRange:NULL] unsignedCharValue]&MD_STYLE_BOLD)==0,"second Cmd+B on newly bolded line removes bold from all");

    /* External .md without frontmatter appears in Explorer with derived title */
    check(JNWrite([@"# Esterna\nContenuto **esterno**\n" dataUsingEncoding:NSUTF8StringEncoding],[root URLByAppendingPathComponent:@"ai-note.md"],&error),"write external .md");
    [app reload:nil];
    [app browse:nil]; pump(0.15);
    JNBrowser *browser=[app valueForKey:@"browser"];
    BOOL foundExternal=NO;
    for(NSDictionary *entry in [browser valueForKey:@"results"]) {
        if([entry[@"filename"] isEqual:@"ai-note.md"] && [entry[@"title"] isEqual:@"Esterna"]) foundExternal=YES;
    }
    check(foundExternal,"external .md without frontmatter appears in Explorer with derived title");

    /* Also verify renaming title via Rename command updates YYYYMMDD - Title.md on disk */
    NSURL *beforeRenameURL=[app.store URLForRecord:note.record];
    answerAlert(@"Save",^(NSWindow *w){ ((NSTextField *)w.initialFirstResponder).stringValue=@"Titolo Rinominato"; });
    [note rename:nil];
    check([note flush:&error],"flush renamed note");
    NSString *renamedFilename=[NSString stringWithFormat:@"%@ - Titolo Rinominato.md",[note.record.identifier substringToIndex:8]];
    check([note.record.filename isEqualToString:renamedFilename] &&
          [NSFileManager.defaultManager fileExistsAtPath:[root URLByAppendingPathComponent:renamedFilename].path] &&
          ![NSFileManager.defaultManager fileExistsAtPath:beforeRenameURL.path],
          "renaming note updates YYYYMMDD - Title.md on disk and removes old file");

    for(JNNote *n in app.notes.allValues) [n detach];
    [browser.window orderOut:nil];
    [NSFileManager.defaultManager removeItemAtURL:root error:NULL];
}
static void routingAndSettingsUIChecks(void) {
    NSURL *base=[[NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES] URLByAppendingPathComponent:NSUUID.UUID.UUIDString isDirectory:YES];
    NSURL *profile=[base URLByAppendingPathComponent:@"profile" isDirectory:YES];
    NSURL *syncRoot=[base URLByAppendingPathComponent:@"CloudSync" isDirectory:YES];
    NSURL *clientDir=[syncRoot URLByAppendingPathComponent:@"Clienti/Acme" isDirectory:YES];
    NSURL *localDir=[base URLByAppendingPathComponent:@"LocalDrafts" isDirectory:YES];
    NSFileManager *fm=NSFileManager.defaultManager;
    NSError *error=nil;
    [fm createDirectoryAtURL:profile withIntermediateDirectories:YES attributes:nil error:NULL];
    [fm createDirectoryAtURL:syncRoot withIntermediateDirectories:YES attributes:nil error:NULL];
    [fm createDirectoryAtURL:clientDir withIntermediateDirectories:YES attributes:nil error:NULL];
    [fm createDirectoryAtURL:localDir withIntermediateDirectories:YES attributes:nil error:NULL];

    JNApp *app=[JNApp new];
    app.store=[[JNStore alloc] initWithLocalConfigURL:[profile URLByAppendingPathComponent:@"local_config.json"]
                                    fallbackDirectory:[profile URLByAppendingPathComponent:@"notes" isDirectory:YES]
                                                error:&error];
    check(app.store!=nil,"isolated M4 UI store");
    [app installMenu];
    check([app applySyncRoot:syncRoot error:&error],"configure sync_root via app");

    [app showSettings:nil];
    JNSettings *settings=[app valueForKey:@"settings"];
    check(settings.window.visible && [settings.syncRootLabel.stringValue containsString:syncRoot.lastPathComponent],"settings window displays sync_root");

    /* Assign cloud route inside sync_root (no alert) */
    check([settings assignTag:@"acme" toFolderURL:clientDir],"assign cloud route inside sync_root");
    check(app.store.configuredRoutes.count==1 && app.store.configuredRoutes.firstObject.origin==JNRouteOriginShared,"cloud route recorded in routes.json");

    /* Assign local route outside sync_root: Cancel first, then Confirm */
    answerAlert(@"Cancel",nil);
    check(![settings assignTag:@"bozze" toFolderURL:localDir],"cancelling outside sync_root alert skips route creation");
    check(app.store.configuredRoutes.count==1,"cancelled local route not added");
    answerAlert(@"Use Local Folder",nil);
    check([settings assignTag:@"bozze" toFolderURL:localDir],"confirming outside sync_root adds local route");
    check(app.store.configuredRoutes.count==2,"routes table has both shared and local routes");
    check([settings.routesTable numberOfRows]==2,"routes table reflects both routes");

    /* Create note in Inbox, then tag with #acme via Cmd+T -> physically moves and filters in Folders mode */
    [app newNote:nil];
    JNNote *note=app.notes.allValues.firstObject;
    [note.editor insertText:@"Contratto Acme" replacementRange:NSMakeRange(0,0)];
    check([note flush:&error],"save note to Inbox");
    NSURL *inboxFile=[[syncRoot URLByAppendingPathComponent:@"Jotilla-MD/Inbox" isDirectory:YES] URLByAppendingPathComponent:note.record.filename];
    check([fm fileExistsAtPath:inboxFile.path],"new note created in Inbox");

    answerAlert(@"Save",^(NSWindow *w){ NSTokenField *field=(NSTokenField *)findView(w.contentView,NSTokenField.class); field.objectValue=@[@"acme"]; });
    [note showAtPointer:NO activate:YES];
    check([NSApp.mainMenu performKeyEquivalent:key(note.window,@"t",17,NSEventModifierFlagCommand)],"Cmd+T updates tags and routes note");
    NSURL *movedFile=[clientDir URLByAppendingPathComponent:note.record.filename];
    check([fm fileExistsAtPath:movedFile.path] && ![fm fileExistsAtPath:inboxFile.path],"Cmd+T tag change physically moves .md to Clienti/Acme");

    /* Unified Explorer Folders sidebar filter + search composition */
    [app browse:nil];
    JNBrowser *browser=[app valueForKey:@"browser"];
    NSSegmentedControl *modes=[browser valueForKey:@"modes"];
    check(modes.segmentCount==3,"explorer has Dates, Tags, Folders segments");
    modes.selectedSegment=2;
    [browser sidebarMode:modes];
    pump(0.05);
    NSArray *sidebarItems=[browser valueForKey:@"sidebarItems"];
    check(sidebarItems.count>=4,"Folders sidebar lists All folders + Inbox + Acme + LocalDrafts");
    NSUInteger acmeRow=[sidebarItems indexOfObjectPassingTest:^BOOL(NSDictionary *item,NSUInteger idx,BOOL *stop){ (void)idx;(void)stop;return [item[@"name"] containsString:@"#acme"]; }];
    check(acmeRow!=NSNotFound,"#acme folder appears in Folders sidebar");
    NSTableView *sidebar=[browser valueForKey:@"sidebar"];
    [sidebar selectRowIndexes:[NSIndexSet indexSetWithIndex:acmeRow] byExtendingSelection:NO];
    pump(0.05);
    check([[browser valueForKey:@"results"] count]==1,"filtering by #acme folder shows moved note");
    NSSearchField *search=[browser valueForKey:@"search"];
    search.stringValue=@"Contratto";
    [browser refresh];
    pump(0.15);
    check([[browser valueForKey:@"results"] count]==1,"folder filter composes with full-text search");
    search.stringValue=@"";
    [browser refresh];

    /* Regression: open note created BEFORE adding a route must rebind cleanly and not duplicate on Cmd+T */
    NSURL *preDir=[syncRoot URLByAppendingPathComponent:@"Clienti/PreExisting" isDirectory:YES];
    [fm createDirectoryAtURL:preDir withIntermediateDirectories:YES attributes:nil error:NULL];
    [app newNote:nil];
    JNNote *preNote=nil;
    for(JNNote *n in app.notes.allValues) if(n!=note) preNote=n;
    check(preNote!=nil,"create note before adding route");
    [preNote.editor insertText:@"Nota preesistente" replacementRange:NSMakeRange(0,0)];
    check([preNote flush:&error],"save pre-existing note to Inbox");
    NSUInteger countBefore=app.store.records.count;
    NSURL *preInboxFile=[[syncRoot URLByAppendingPathComponent:@"Jotilla-MD/Inbox" isDirectory:YES] URLByAppendingPathComponent:preNote.record.filename];
    check([fm fileExistsAtPath:preInboxFile.path],"pre-existing note saved to Inbox");

    check([settings assignTag:@"preexisting" toFolderURL:preDir],"assign #preexisting route while note is already open");
    answerAlert(@"Save",^(NSWindow *w){ NSTokenField *field=(NSTokenField *)findView(w.contentView,NSTokenField.class); field.objectValue=@[@"preexisting"]; });
    [preNote showAtPointer:NO activate:YES];
    check([NSApp.mainMenu performKeyEquivalent:key(preNote.window,@"t",17,NSEventModifierFlagCommand)],"Cmd+T moves pre-existing open note");
    NSURL *preMovedFile=[preDir URLByAppendingPathComponent:preNote.record.filename];
    check([fm fileExistsAtPath:preMovedFile.path] && ![fm fileExistsAtPath:preInboxFile.path],"pre-existing note physically moved to PreExisting");
    check(app.store.records.count==countBefore,"no ghost duplicate record created after route addition + Cmd+T");
    [browser refresh];
    pump(0.05);
    modes.selectedSegment=0;
    [browser sidebarMode:modes];
    pump(0.05);
    check([[browser valueForKey:@"results"] count]==countBefore,"explorer shows exact note count without ghost duplicate");

    /* Regression: tagging an open note BEFORE creating its folder route relocates it when route is assigned */
    NSURL *jotillaDir=[syncRoot URLByAppendingPathComponent:@"Progetti/JotillaFork" isDirectory:YES];
    [fm createDirectoryAtURL:jotillaDir withIntermediateDirectories:YES attributes:nil error:NULL];
    [app newNote:nil];
    JNNote *taggedFirst=nil;
    for(JNNote *n in app.notes.allValues) if(n!=note && n!=preNote) taggedFirst=n;
    check(taggedFirst!=nil,"create note to tag before route exists");
    [taggedFirst.editor insertText:@"Contenuto fork" replacementRange:NSMakeRange(0,0)];
    check([taggedFirst flush:&error],"save note before tagging");
    answerAlert(@"Save",^(NSWindow *w){ NSTokenField *field=(NSTokenField *)findView(w.contentView,NSTokenField.class); field.objectValue=@[@"jotilla-fork"]; });
    [taggedFirst showAtPointer:NO activate:YES];
    check([NSApp.mainMenu performKeyEquivalent:key(taggedFirst.window,@"t",17,NSEventModifierFlagCommand)],"Cmd+T tags note with #jotilla-fork while still in Inbox");
    NSURL *taggedInboxFile=[[syncRoot URLByAppendingPathComponent:@"Jotilla-MD/Inbox" isDirectory:YES] URLByAppendingPathComponent:taggedFirst.record.filename];
    check([fm fileExistsAtPath:taggedInboxFile.path],"note stays in Inbox before route is configured");

    NSUInteger totalBeforeRoute=app.store.records.count;
    check([settings assignTag:@"jotilla-fork" toFolderURL:jotillaDir],"assign #jotilla-fork route in Sync & Folders");
    NSURL *taggedMovedFile=[jotillaDir URLByAppendingPathComponent:taggedFirst.record.filename];
    check([fm fileExistsAtPath:taggedMovedFile.path] && ![fm fileExistsAtPath:taggedInboxFile.path],"existing #jotilla-fork note moves immediately to JotillaFork without editing again");
    check([settings.statusLabel.stringValue containsString:@"moved 1 note"],"settings status reports moved note count");

    [taggedFirst.editor insertText:@" aggiornato" replacementRange:NSMakeRange(taggedFirst.editor.string.length,0)];
    check([taggedFirst flush:&error],"subsequent edit on rebound note saves cleanly in JotillaFork");
    check(app.store.records.count==totalBeforeRoute,"no duplicate record created after route assignment + save");

    modes.selectedSegment=2;
    [browser sidebarMode:modes];
    pump(0.05);
    sidebarItems=[browser valueForKey:@"sidebarItems"];
    NSUInteger jfRow=[sidebarItems indexOfObjectPassingTest:^BOOL(NSDictionary *item,NSUInteger idx,BOOL *stop){ (void)idx;(void)stop;return [item[@"name"] containsString:@"#jotilla-fork"]; }];
    check(jfRow!=NSNotFound,"#jotilla-fork folder appears in Folders sidebar");
    [sidebar selectRowIndexes:[NSIndexSet indexSetWithIndex:jfRow] byExtendingSelection:NO];
    pump(0.05);
    check([[browser valueForKey:@"results"] count]==1,"filtering by #jotilla-fork folder shows relocated note");

    [settings.window orderOut:nil];

    for(JNNote *n in app.notes.allValues) [n detach];
    [browser.window orderOut:nil];
    [fm removeItemAtURL:base error:NULL];
}

static BOOL waitUntil(NSTimeInterval timeout, BOOL (^condition)(void)) {
    NSDate *deadline=[NSDate dateWithTimeIntervalSinceNow:timeout];
    while(deadline.timeIntervalSinceNow>0) {
        if(condition()) return YES;
        pump(0.05);
    }
    return condition();
}

static void fileWatcherAndConflictUIChecks(void) {
    NSURL *base=[[NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES] URLByAppendingPathComponent:[@"Jotilla-m5-ui-" stringByAppendingString:NSUUID.UUID.UUIDString] isDirectory:YES];
    NSURL *profile=[base URLByAppendingPathComponent:@"profile" isDirectory:YES];
    NSURL *syncRoot=[base URLByAppendingPathComponent:@"CloudSync" isDirectory:YES];
    NSURL *clientDir=[syncRoot URLByAppendingPathComponent:@"Clienti/Acme" isDirectory:YES];
    NSURL *betaDir=[syncRoot URLByAppendingPathComponent:@"Clienti/Beta" isDirectory:YES];
    NSFileManager *fm=NSFileManager.defaultManager;
    NSError *error=nil;
    [fm createDirectoryAtURL:profile withIntermediateDirectories:YES attributes:nil error:NULL];
    [fm createDirectoryAtURL:syncRoot withIntermediateDirectories:YES attributes:nil error:NULL];
    [fm createDirectoryAtURL:clientDir withIntermediateDirectories:YES attributes:nil error:NULL];
    [fm createDirectoryAtURL:betaDir withIntermediateDirectories:YES attributes:nil error:NULL];

    JNApp *app=[JNApp new];
    app.store=[[JNStore alloc] initWithLocalConfigURL:[profile URLByAppendingPathComponent:@"local_config.json"]
                                    fallbackDirectory:[profile URLByAppendingPathComponent:@"notes" isDirectory:YES]
                                                error:&error];
    check(app.store!=nil,"isolated M5 UI store");
    [app installMenu];
    check([app applySyncRoot:syncRoot error:&error],"configure M5 sync_root");
    check([app.store assignTag:@"acme" toFolderURL:clientDir outOrigin:NULL error:&error],"assign #acme route");
    [app didUpdateRoutes];
    [app browse:nil];
    JNBrowser *browser=[app valueForKey:@"browser"];
    pump(0.15);

    /* 1. AI agent creates external .md in routed folder -> appears automatically in store & explorer */
    NSURL *aiFile=[clientDir URLByAppendingPathComponent:@"ai-agent.md"];
    check(JNWrite([@"# Nota Agente\nPrima riga\n" dataUsingEncoding:NSUTF8StringEncoding],aiFile,&error),"AI writes external .md");
    check(waitUntil(4.0, ^BOOL {
        for(NSDictionary *entry in [browser valueForKey:@"results"]) {
            if([entry[@"filename"] isEqual:@"ai-agent.md"] && [entry[@"title"] isEqual:@"Nota Agente"]) return YES;
        }
        return NO;
    }),"external .md appears automatically in explorer via FSEvents");

    JNRecord *aiRec=nil;
    for(JNRecord *r in app.store.records) if([r.filename isEqual:@"ai-agent.md"]) aiRec=r;
    check(aiRec!=nil && [aiRec.tags isEqual:@"acme"],"external .md has inferred #acme tag");

    /* 2. Open clean note -> external edit -> silent reload without conflict banner */
    [app openRecord:aiRec activate:YES];
    JNNote *note=app.notes[aiRec.identifier];
    check(note!=nil && !note.dirty && !note.externalConflict,"note opens clean");
    check(JNWrite([@"# Nota Agente\nAggiornamento silenzioso\n" dataUsingEncoding:NSUTF8StringEncoding],aiFile,&error),"external edit on clean note");
    check(waitUntil(4.0, ^BOOL {
        return [note.editor.string containsString:@"Aggiornamento silenzioso"];
    }),"clean note silently reloads external edit");
    check(!note.externalConflict && !note.dirty,"clean reload shows no conflict banner");

    /* 3. Dirty note -> external edit -> conflict banner appears; Reload loads external text */
    [note.editor insertText:@"Modifica locale non salvata" replacementRange:NSMakeRange(0,note.editor.string.length)];
    check(note.dirty,"note marked dirty after local edit");
    check(JNWrite([@"# Nota Agente\nVersione cloud in conflitto\n" dataUsingEncoding:NSUTF8StringEncoding],aiFile,&error),"external edit while note is dirty");
    check(waitUntil(4.0, ^BOOL { return note.externalConflict && !note.externalDeleted; }),"conflict banner shown for dirty note");
    pump(0.9);
    NSString *diskStillExternal=[NSString stringWithContentsOfURL:aiFile encoding:NSUTF8StringEncoding error:&error];
    check([diskStillExternal containsString:@"Versione cloud in conflitto"],"debounce timer does not overwrite external file during conflict");
    [note resolveConflictReload:nil];
    check(!note.externalConflict && !note.dirty && [note.editor.string containsString:@"Versione cloud in conflitto"],"Reload resolves conflict with external text");

    /* 4. Dirty note -> external edit -> Keep overwrites disk without self-write reload loop */
    [note.editor insertText:@"Testo locale da tenere" replacementRange:NSMakeRange(0,note.editor.string.length)];
    check(note.dirty,"dirty again");
    check(JNWrite([@"# Nota Agente\nAltra modifica esterna\n" dataUsingEncoding:NSUTF8StringEncoding],aiFile,&error),"second external edit");
    check(waitUntil(4.0, ^BOOL { return note.externalConflict; }),"conflict banner shown again");
    [note resolveConflictKeep:nil];
    check(!note.externalConflict && !note.dirty,"Keep clears conflict banner and dirty state");
    pump(0.4);
    check([note.editor.string isEqual:@"Testo locale da tenere"] && !note.externalConflict,"Keep does not cause self-write reload loop");

    /* 5. Dirty note -> external delete -> conflict banner (deleted) -> Keep recreates file */
    [note.editor insertText:@"Nota salvata dal conflitto" replacementRange:NSMakeRange(0,note.editor.string.length)];
    check(note.dirty,"dirty before external delete");
    check([fm removeItemAtURL:aiFile error:&error],"delete file externally while dirty");
    check(waitUntil(4.0, ^BOOL { return note.externalConflict && note.externalDeleted; }),"removed-externally conflict banner shown");
    [note resolveConflictKeep:nil];
    check(!note.externalConflict && [fm fileExistsAtPath:aiFile.path],"Keep recreates deleted file on disk");

    /* 6. Clean note -> external delete -> closes automatically and disappears from Explorer */
    check(!note.dirty,"note is clean before external delete");
    check([fm removeItemAtURL:aiFile error:&error],"delete clean note externally");
    check(waitUntil(4.0, ^BOOL { return app.notes[aiRec.identifier]==nil && app.store.records.count==0; }),"clean external delete closes note and removes from store");

    /* 7. External routes.json update + new .md in new route folder -> watcher picks up both */
    NSURL *routesFile=[syncRoot URLByAppendingPathComponent:@"Jotilla-MD/routes.json"];
    NSString *updatedRoutes=@"{\n  \"default\": \"Jotilla-MD/Inbox\",\n  \"routes\": {\n    \"acme\": \"Clienti/Acme\",\n    \"beta\": \"Clienti/Beta\"\n  }\n}\n";
    check(JNWrite([updatedRoutes dataUsingEncoding:NSUTF8StringEncoding],routesFile,&error),"update routes.json externally");
    NSURL *betaFile=[betaDir URLByAppendingPathComponent:@"beta-note.md"];
    check(JNWrite([@"# Beta Note\nContenuto beta\n" dataUsingEncoding:NSUTF8StringEncoding],betaFile,&error),"write note in new beta route");
    check(waitUntil(4.0, ^BOOL {
        for(NSDictionary *entry in [browser valueForKey:@"results"]) {
            if([entry[@"filename"] isEqual:@"beta-note.md"]) return YES;
        }
        return NO;
    }),"external routes.json update adds watcher folder and surfaces new note in explorer");

    /* 8. Debounce timing check: rapid edit does not flush immediately (<200ms), then flushes within 1.2s */
    [app newNote:nil];
    JNNote *debounced=nil;
    for(JNNote *n in app.notes.allValues) if(![n.record.identifier isEqual:aiRec.identifier]) debounced=n;
    check(debounced!=nil,"new note for debounce timing check");
    [debounced.editor insertText:@"Debounce test" replacementRange:NSMakeRange(0,0)];
    NSURL *debouncedURL=[app.store URLForRecord:debounced.record];
    pump(0.2);
    check(![fm fileExistsAtPath:debouncedURL.path],"edit does not flush before 750ms debounce");
    check(waitUntil(1.5, ^BOOL { return [fm fileExistsAtPath:debouncedURL.path] && !debounced.dirty; }),"debounced edit flushes within ~1s");

    for(JNNote *n in app.notes.allValues) [n detach];
    [app.notes removeAllObjects];
    [app.watcher stop];
    [browser.window orderOut:nil];
    [fm removeItemAtURL:base error:NULL];
}

static void shortcutsHintUIChecks(void) {
    NSURL *root=[[NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES] URLByAppendingPathComponent:[@"Jotilla-m6-ui-" stringByAppendingString:NSUUID.UUID.UUIDString] isDirectory:YES];
    NSError *error=nil; JNApp *app=[JNApp new];
    app.store=[[JNStore alloc] initWithDirectory:root error:&error];
    check(app.store!=nil,"isolated M6 UI store");
    [app installMenu];
    [app newNote:nil];
    JNNote *note=app.notes.allValues.firstObject;
    [note showAtPointer:NO activate:YES];
    pump(0.05);

    /* 1. Titlebar buttons layout, ordering, and non-overlap across widths & fold */
    NSView *bar=[note valueForKey:@"bar"];
    NSButton *dateBtn=[note valueForKey:@"dateButton"];
    NSButton *helpBtn=[note valueForKey:@"helpButton"];
    NSButton *pinBtn=[note valueForKey:@"pinButton"];
    NSButton *foldBtn=[note valueForKey:@"foldButton"];
    NSButton *closeBtn=[note valueForKey:@"closeButton"];
    check(bar.subviews.count==5 && dateBtn && helpBtn && pinBtn && foldBtn && closeBtn,"titlebar contains 5 buttons including ? and pin");
    check(dateBtn.tag==0 && helpBtn.tag==3 && pinBtn.tag==4 && foldBtn.tag==1 && closeBtn.tag==2,"titlebar button tags match expected roles");
    check([helpBtn.accessibilityLabel isEqual:@"Keyboard shortcuts"],"help button has accessible label");
    check(helpBtn.accessibilityHelp.length>0,"help button exposes shortcut summary for VoiceOver");
    check(helpBtn.toolTip==nil,"help button avoids overlapping native tooltip");

    const CGFloat testWidths[]={300, 180, 540};
    for(NSUInteger i=0;i<sizeof(testWidths)/sizeof(testWidths[0]);++i) {
        check([note resizeTo:NSMakeSize(testWidths[i],240)],"resize note for titlebar layout check");
        [bar layoutSubtreeIfNeeded];
        NSRect dr=dateBtn.frame, hr=helpBtn.frame, pr=pinBtn.frame, fr=foldBtn.frame, cr=closeBtn.frame;
        check(!NSIntersectsRect(dr,hr) && !NSIntersectsRect(hr,pr) && !NSIntersectsRect(pr,fr) && !NSIntersectsRect(fr,cr),"titlebar buttons never overlap");
        check(NSMaxX(dr)<=NSMinX(hr) && NSMaxX(hr)<=NSMinX(pr) && NSMaxX(pr)<=NSMinX(fr) && NSMaxX(fr)<=NSMinX(cr),"titlebar buttons ordered left-to-right");
        check(fabs(NSMaxX(cr)-bar.bounds.size.width)<0.5,"close button stays flush to right edge");
    }
    check(note.pinned && note.window.level==NSFloatingWindowLevel,"note starts pinned");
    [pinBtn performClick:nil];
    check(!note.pinned && note.window.level==NSNormalWindowLevel,"clicking pin button unpins note to normal window level");
    [pinBtn performClick:nil];
    check(note.pinned && note.window.level==NSFloatingWindowLevel,"clicking pin button again restores floating window level");

    [note resizeTo:NSMakeSize(300,240)];
    [note showAtPointer:NO activate:YES];
    pump(0.05);

    /* 2. Hover enter shows hint without stealing focus from editor */
    NSEvent *enterBtn=[NSEvent enterExitEventWithType:NSEventTypeMouseEntered location:NSZeroPoint modifierFlags:0 timestamp:0 windowNumber:note.window.windowNumber context:nil eventNumber:0 trackingNumber:0 userData:NULL];
    [helpBtn mouseEntered:enterBtn];
    pump(0.2);
    JNShortcutsHint *hint=[note valueForKey:@"shortcutsHint"];
    check(hint!=nil && hint.visible && !hint.pinned,"hovering ? reveals shortcuts hint");
    check(hint.window.parentWindow==note.window,"shortcuts hint attaches as child window");
    NSScreen *screen=note.window.screen ?: NSScreen.mainScreen;
    check(NSContainsRect(screen.visibleFrame,hint.window.frame),"shortcuts hint stays inside visible screen frame");
    if(NSMaxY(note.window.frame)+hint.window.frame.size.height+4<=NSMaxY(screen.visibleFrame)) {
        check(NSMinY(hint.window.frame)>=NSMaxY(note.window.frame),"shortcuts hint defaults to above the note titlebar");
    }
    check(note.window.keyWindow && note.window.firstResponder==note.editor,"shortcuts hint does not steal focus from editor");

    /* Verify shortcut summary covers all major categories */
    for(NSString *tok in @[@"⌘B",@"⌘I",@"⌘U",@"⌘⇧X",@"⌘1",@"⌘L",@"⌘T",@"⌘D",@"⌘P",@"⌘N",@"⌘E",@"⌘F",@"⌘S",@"⌘R",@"⌘,"]) {
        check([hint.summaryText containsString:tok],"shortcuts hint lists core shortcut");
    }

    capture(hint.window.contentView,@"shortcuts-hint.png");

    /* 3. Moving pointer onto hint panel keeps it visible; exiting panel dismisses */
    NSEvent *enterPanel=[NSEvent enterExitEventWithType:NSEventTypeMouseEntered location:NSZeroPoint modifierFlags:0 timestamp:0 windowNumber:hint.window.windowNumber context:nil eventNumber:0 trackingNumber:0 userData:NULL];
    NSEvent *exitBtn=[NSEvent enterExitEventWithType:NSEventTypeMouseExited location:NSZeroPoint modifierFlags:0 timestamp:0 windowNumber:note.window.windowNumber context:nil eventNumber:0 trackingNumber:0 userData:NULL];
    [hint.window.contentView mouseEntered:enterPanel];
    [helpBtn mouseExited:exitBtn];
    pump(0.25);
    check(hint.visible,"hint remains visible while pointer hovers hint card");
    NSEvent *exitPanel=[NSEvent enterExitEventWithType:NSEventTypeMouseExited location:NSZeroPoint modifierFlags:0 timestamp:0 windowNumber:hint.window.windowNumber context:nil eventNumber:0 trackingNumber:0 userData:NULL];
    [hint.window.contentView mouseExited:exitPanel];
    pump(0.25);
    check(!hint.visible && !hint.window.parentWindow,"hint hides after pointer exits panel");

    /* 4. Clicking ? pins hint across hover-exit and toggles off on second click */
    [helpBtn performClick:nil];
    check(hint.visible && hint.pinned,"clicking ? pins shortcuts hint");
    [helpBtn mouseExited:exitBtn];
    pump(0.25);
    check(hint.visible && hint.pinned,"pinned hint stays visible after hover exit");
    [helpBtn performClick:nil];
    check(!hint.visible && !hint.pinned,"second click on ? unpins and hides hint");

    /* 5. Opening palette hides hint */
    [helpBtn performClick:nil];
    check(hint.visible,"hint visible before opening palette");
    [note showPalette:nil];
    check(!hint.visible,"opening palette hides shortcuts hint");
    JNPalette *picker=[note valueForKey:@"picker"];
    [picker cancel:nil];

    /* 6. Fold hides hint and allows reopening while folded */
    [helpBtn performClick:nil];
    check(hint.visible,"hint visible before folding");
    [note fold:nil];
    check(!hint.visible && note.collapsed,"folding note hides active shortcuts hint");
    [helpBtn performClick:nil];
    check(hint.visible && NSContainsRect(screen.visibleFrame,hint.window.frame),"shortcuts hint can open while note is folded");
    [note fold:nil];
    check(!hint.visible && !note.collapsed,"unfolding note hides shortcuts hint");

    /* 7. Top screen edge flips hint below titlebar */
    NSRect nearTop=note.window.frame;
    nearTop.origin.y=NSMaxY(screen.visibleFrame)-nearTop.size.height-4;
    [note.window setFrame:nearTop display:YES];
    [helpBtn performClick:nil];
    check(hint.visible && NSContainsRect(screen.visibleFrame,hint.window.frame),"near-top note flips hint inside visible frame");
    check(NSMaxY(hint.window.frame)<=NSMaxY(note.window.frame),"flipped hint opens below top-edge note titlebar");

    /* 8. Detaching note cleanly hides hint */
    [note detach];
    check(!hint.visible && !hint.window.parentWindow,"detaching note hides shortcuts hint");
    [app.notes removeAllObjects];
    [NSFileManager.defaultManager removeItemAtURL:root error:NULL];
}

static void explorerTwoCardAndRichPreviewChecks(void) {
    NSURL *root=[[NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES] URLByAppendingPathComponent:NSUUID.UUID.UUIDString];
    [NSFileManager.defaultManager createDirectoryAtURL:root withIntermediateDirectories:YES attributes:nil error:NULL];
    NSString *md1=@"---\nid: 20260101-100000-0001\ntitle: Titolo\ntags: [freedom-kit]\n---\n\n# Titolo\n## Sezione\nTesto **bold** *italic* ~~strike~~\n- [ ] todo\n- [x] done\n";
    NSString *md2=@"---\nid: 20260101-100000-0002\n---\n\nSeconda nota di prova\n";
    check([md1 writeToURL:[root URLByAppendingPathComponent:@"20260101-100000-0001.md"] atomically:NO encoding:NSUTF8StringEncoding error:NULL],"write first formatted fixture");
    check([md2 writeToURL:[root URLByAppendingPathComponent:@"20260101-100000-0002.md"] atomically:NO encoding:NSUTF8StringEncoding error:NULL],"write second fixture");
    NSData *state=[NSJSONSerialization dataWithJSONObject:@{@"sync_root":NSNull.null,@"local_routes":@{},@"window_state":@{@"20260101-100000-0001":@{@"open":@NO},@"20260101-100000-0002":@{@"open":@NO}}} options:0 error:NULL];
    [state writeToURL:[root URLByAppendingPathComponent:@"local_config.json"] atomically:NO];
    NSError *error=nil; JNApp *app=[JNApp new]; app.store=[[JNStore alloc] initWithDirectory:root error:&error];
    check(app.store.records.count==2,"two-card archive loads 2 notes");
    [app browse:nil]; pump(0.3);
    JNBrowser *browser=[app valueForKey:@"browser"]; NSCollectionView *cards=[browser valueForKey:@"cards"];
    check([cards numberOfItemsInSection:0]==2,"explorer displays 2 cards");
    NSCollectionViewLayoutAttributes *a0=[cards.collectionViewLayout layoutAttributesForItemAtIndexPath:[NSIndexPath indexPathForItem:0 inSection:0]];
    NSCollectionViewLayoutAttributes *a1=[cards.collectionViewLayout layoutAttributesForItemAtIndexPath:[NSIndexPath indexPathForItem:1 inSection:0]];
    check(a0!=nil && a1!=nil,"two-card layout attributes exist");
    NSRect f0=a0.frame, f1=a1.frame;
    check(fabs(NSMinY(f0)-NSMinY(f1))<1 && NSMinX(f0)<1 && NSMinX(f1)>=NSMaxX(f0)+3.5 && NSMaxX(f1)<=cards.bounds.size.width+1,
          "two cards align side by side in 2 columns on initial open");
    NSView *cardView=nil;
    for(NSCollectionViewItem *item in cards.visibleItems) {
        NSDictionary *entry=[item.view valueForKey:@"entry"];
        if([entry[@"id"] isEqual:@"20260101-100000-0001"]) { cardView=item.view; break; }
    }
    check(cardView!=nil,"formatted card is visible");
    NSDictionary *preview=[cardView valueForKey:@"preview"];
    NSAttributedString *attributed=preview[@"attributed"];
    check(attributed!=nil && attributed.length>0,"card preview includes attributed markdown");
    NSUInteger h1Idx=[attributed.string rangeOfString:@"Titolo"].location;
    NSUInteger bodyIdx=[attributed.string rangeOfString:@"Testo"].location;
    NSUInteger boldIdx=[attributed.string rangeOfString:@"bold"].location;
    NSUInteger strikeIdx=[attributed.string rangeOfString:@"strike"].location;
    NSFont *h1Font=[attributed attribute:NSFontAttributeName atIndex:h1Idx effectiveRange:NULL];
    NSFont *bodyFont=[attributed attribute:NSFontAttributeName atIndex:bodyIdx effectiveRange:NULL];
    NSFont *boldFont=[attributed attribute:NSFontAttributeName atIndex:boldIdx effectiveRange:NULL];
    check(h1Font.pointSize>bodyFont.pointSize,"card preview keeps heading size larger than body");
    check(([NSFontManager.sharedFontManager traitsOfFont:boldFont]&NSBoldFontMask)!=0,"card preview preserves bold text");
    check([[attributed attribute:NSStrikethroughStyleAttributeName atIndex:strikeIdx effectiveRange:NULL] integerValue]!=0,"card preview preserves strikethrough");
    NSTableView *sidebar=[browser valueForKey:@"sidebar"];
    [sidebar layoutSubtreeIfNeeded];
    NSTableRowView *rowView=[sidebar rowViewAtRow:0 makeIfNecessary:NO];
    check(rowView!=nil && [NSStringFromClass(rowView.class) isEqualToString:@"JNSidebarRowView"] &&
          rowView.interiorBackgroundStyle==NSBackgroundStyleNormal,"sidebar uses custom high-contrast row highlight without white inversion");
    NSTableCellView *selCell=[sidebar viewAtColumn:0 row:0 makeIfNecessary:NO];
    NSTextField *selField=[selCell isKindOfClass:NSTableCellView.class] ? selCell.textField : (NSTextField *)selCell;
    [selCell layoutSubtreeIfNeeded];
    NSColor *selRGB=[selField.textColor colorUsingColorSpace:NSColorSpace.sRGBColorSpace];
    check(selField!=nil && selRGB.brightnessComponent<0.4 &&
          [selField.font.fontDescriptor objectForKey:NSFontTraitsAttribute][NSFontWeightTrait]!=nil,"selected sidebar row uses crisp dark ink");
    check(fabs(NSMidY(selField.frame)-NSMidY(selCell.bounds))<=1.5,"sidebar label is vertically centered inside row");
    if(sidebar.numberOfRows>1) {
        NSTableCellView *otherCell=[sidebar viewAtColumn:0 row:1 makeIfNecessary:NO];
        NSTextField *otherField=[otherCell isKindOfClass:NSTableCellView.class] ? otherCell.textField : (NSTextField *)otherCell;
        double wSel=[[selField.font.fontDescriptor objectForKey:NSFontTraitsAttribute][NSFontWeightTrait] doubleValue];
        double wOther=[[otherField.font.fontDescriptor objectForKey:NSFontTraitsAttribute][NSFontWeightTrait] doubleValue];
        check(wSel>wOther,"selected sidebar label uses heavier weight than unselected rows");
    }
    [browser windowShouldClose:browser.window]; [NSFileManager.defaultManager removeItemAtURL:root error:NULL];
}

static void profile(void) {
    NSURL *root=[[NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES] URLByAppendingPathComponent:NSUUID.UUID.UUIDString];
    [NSFileManager.defaultManager createDirectoryAtURL:root withIntermediateDirectories:YES attributes:nil error:NULL];
    NSMutableDictionary *notesState=[NSMutableDictionary dictionary];
    for(NSUInteger i=0;i<10000;++i) { @autoreleasepool {
        NSString *identifier=[NSString stringWithFormat:@"20260101-120000-%04lx",(unsigned long)i];
        NSString *body=[NSString stringWithFormat:@"---\nid: %@\ntitle: Note %lu\ntags: [%@]\ncolor: %@\n---\n\n%@ — café 🌿\n",
                        identifier,(unsigned long)i,i%5==0?@"work":@"personal",JNColorNameForPalette(0,(NSInteger)(i%6)),i%1000==0?@"Needle":@"Ordinary note"];
        [body writeToURL:[root URLByAppendingPathComponent:[identifier stringByAppendingPathExtension:@"md"]] atomically:NO encoding:NSUTF8StringEncoding error:NULL];
        notesState[identifier]=@{@"open":@NO};
    } }
    NSData *state=[NSJSONSerialization dataWithJSONObject:@{@"sync_root":NSNull.null,@"local_routes":@{},@"window_state":notesState} options:0 error:NULL];
    [state writeToURL:[root URLByAppendingPathComponent:@"local_config.json"] atomically:NO];
    CFAbsoluteTime started=CFAbsoluteTimeGetCurrent(); NSError *error=nil; JNApp *app=[JNApp new]; app.store=[[JNStore alloc] initWithDirectory:root error:&error];
    check(app.store.records.count==10000,"benchmark loads 10,000 metadata records"); double load=(CFAbsoluteTimeGetCurrent()-started)*1000;
    started=CFAbsoluteTimeGetCurrent(); [app browse:nil]; pump(0.25); JNBrowser *browser=[app valueForKey:@"browser"];
    NSUInteger previews=[[browser valueForKey:@"previewLoads"] unsignedIntegerValue]; NSCollectionView *cards=[browser valueForKey:@"cards"];
    check([[browser valueForKey:@"results"] count]==10000,"benchmark explorer includes all records");
    check(previews<50 && cards.visibleItems.count<50,"benchmark preview work is bounded by visible cards"); double first=(CFAbsoluteTimeGetCurrent()-started)*1000;
    NSSearchField *search=[browser valueForKey:@"search"]; search.stringValue=@"#work"; started=CFAbsoluteTimeGetCurrent(); [browser refresh];
    check([[browser valueForKey:@"results"] count]==2000,"benchmark tag-only search uses metadata"); double tags=(CFAbsoluteTimeGetCurrent()-started)*1000;
    search.stringValue=@"Needle"; started=CFAbsoluteTimeGetCurrent(); [browser refresh];
    NSOperationQueue *queue=[browser valueForKey:@"queue"]; NSDate *deadline=[NSDate dateWithTimeIntervalSinceNow:30]; while(queue.operationCount && deadline.timeIntervalSinceNow>0) pump(0.02); pump(0.05);
    check([[browser valueForKey:@"results"] count]==10,"benchmark streaming search finds sparse matches");
    double full=(CFAbsoluteTimeGetCurrent()-started)*1000;
    search.stringValue=@""; [browser refresh]; JNRecord *record=app.store.records.firstObject; [app openRecord:record activate:NO]; JNNote *note=app.notes[record.identifier];
    [note.editor insertText:@" first edit" replacementRange:NSMakeRange(note.editor.string.length,0)]; check([note flush:&error],"benchmark initializes native geometry"); pump(0.05);
    NSUInteger generation=[[browser valueForKey:@"generation"] unsignedIntegerValue]; NSURL *metadata=[root URLByAppendingPathComponent:@"local_config.json"]; struct stat before,after; stat(metadata.fileSystemRepresentation,&before);
    started=CFAbsoluteTimeGetCurrent(); [note.editor insertText:@" second edit" replacementRange:NSMakeRange(note.editor.string.length,0)]; check([note flush:&error],"benchmark saves a text edit"); double edit=(CFAbsoluteTimeGetCurrent()-started)*1000; stat(metadata.fileSystemRepresentation,&after);
    check(before.st_ino==after.st_ino && before.st_mtimespec.tv_nsec==after.st_mtimespec.tv_nsec,"body edit does not rewrite state JSON");
    check(generation==[[browser valueForKey:@"generation"] unsignedIntegerValue],"body edit updates one card without rebuilding search snapshot"); [note detach];
    printf("PROFILE body edit with 10000 notes: %.1f ms; no state JSON replacement or explorer rebuild.\n",edit);
    printf("PROFILE 10000 notes: metadata %.1f ms; first cards %.1f ms (includes 250 ms event pump); %lu preview loads; tag filter %.1f ms; full-text search %.1f ms.\n",load,first,(unsigned long)previews,tags,full);
    [browser windowShouldClose:browser.window]; [NSFileManager.defaultManager removeItemAtURL:root error:NULL];
}
int main(void) { @autoreleasepool {
    [NSApplication sharedApplication]; [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory]; [NSApp finishLaunching];
    /* The command-line test runner has no Finder launch to hand it focus.
       Activation is asynchronous, so establish it before checking key windows. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    [NSApp activateIgnoringOtherApps:YES];
#pragma clang diagnostic pop
    NSDate *activationDeadline=[NSDate dateWithTimeIntervalSinceNow:5];
    while(!NSApp.active && activationDeadline.timeIntervalSinceNow>0) pump(0.02);
    check(NSApp.active,"UI test process acquires application focus");
    NSURL *root=[[NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES] URLByAppendingPathComponent:NSUUID.UUID.UUIDString];
    NSError *error=nil; JNApp *app=[JNApp new]; app.store=[[JNStore alloc] initWithDirectory:root error:&error];
    check(app.store!=nil,"isolated UI archive");
    check(JNWrite([NSData data],[root URLByAppendingPathComponent:@"legacy-empty.md"],&error),"empty .md fixture");
    check([app.store reload:&error],"reload archive containing empty .md note");
    [app newNote:nil];
    JNNote *note=app.notes.allValues.firstObject;
    [app browse:nil];
    check([[[app valueForKey:@"browser"] valueForKey:@"results"] count]==0,"fresh and empty notes do not appear in explorer");
    answerAlert(@"Save",^(NSWindow *w){ ((NSTextField *)w.initialFirstResponder).stringValue=@"Title only"; }); [note rename:nil];
    check([note flush:&error] && app.store.records.count==1,"title alone is enough to save a note");
    check([[[app valueForKey:@"browser"] valueForKey:@"results"] count]==1,"title-only note appears in explorer");
    answerAlert(@"Save",^(NSWindow *w){ ((NSTextField *)w.initialFirstResponder).stringValue=@"  \t"; }); [note rename:nil];
    check([note flush:&error] && app.store.records.count==0,"cleared title with empty body removes archive entry");
    check([[[app valueForKey:@"browser"] valueForKey:@"results"] count]==0,"cleared note disappears immediately from explorer");
    answerAlert(@"Save",^(NSWindow *w){ ((NSTextField *)w.initialFirstResponder).stringValue=@""; }); [note rename:nil];
    [note showAtPointer:NO activate:YES];
    [note.editor insertText:@"First native note\nCaffè 🌿" replacementRange:NSMakeRange(0,0)];
    check([note flush:&error],"editor saves typed text"); check(app.store.records.count==1,"typed note enters archive");
    [app browse:nil]; pump(0.5);
    JNBrowser *browser=[app valueForKey:@"browser"];
    NSButton *calendarButton=[browser valueForKey:@"calendarButton"];
    check(calendarButton.image!=nil && calendarButton.title.length==0 && calendarButton.imagePosition==NSImageOnly,"browser calendar uses a native image instead of a font glyph");
    [calendarButton performClick:nil]; check([[browser valueForKey:@"calendarVisible"] boolValue] && calendarButton.state==NSControlStateValueOn,"calendar icon opens year view and shows selection");
    [calendarButton performClick:nil]; check(![[browser valueForKey:@"calendarVisible"] boolValue] && calendarButton.state==NSControlStateValueOff,"calendar icon returns to notes");
    pump(0.1);
    NSArray *results=[browser valueForKey:@"results"];
    check(browser.window.visible,"explorer visible"); check(results.count==1,"explorer shows saved note on first open");
    NSCollectionView *cards=[browser valueForKey:@"cards"];
    check([cards numberOfItemsInSection:0]==1 && cards.visibleItems.count==1,"explorer renders a visible note card");
    capture(browser.window.contentView,@"archive.png"); capture(note.window.contentView,@"note.png");
    [app installMenu]; [note.window makeKeyAndOrderFront:nil]; [note.window makeFirstResponder:note.editor]; pump(0.05);
    NSStatusItem *status=[app valueForKey:@"status"];
    check(status.visible && status.button.image.isTemplate && NSEqualSizes(status.button.image.size,NSMakeSize(18,18)),"menu-bar icon is a visible Retina-scalable template image");
    check(status.button.title.length==0 && status.length==NSSquareStatusItemLength && status.button.imagePosition==NSImageOnly,"menu-bar item reserves a square icon slot");
    check(status.button.image.TIFFRepresentation.length>0,"menu-bar vector icon renders");
    if(!NSIsEmptyRect(status.button.window.contentView.bounds)) capture(status.button.window.contentView,@"menu-bar.png");
    check(note.window.keyWindow && note.window.firstResponder==note.editor,"note accepts actual text focus");
    rightClickPalettes(note);
    check([NSApp.mainMenu performKeyEquivalent:key(note.window,@"e",14,NSEventModifierFlagCommand)],"Command E dispatches explorer");
    check(browser.window.keyWindow,"Command E focuses explorer");
    [note.window makeKeyAndOrderFront:nil]; [note.window makeFirstResponder:note.editor];
    check([NSApp.mainMenu performKeyEquivalent:key(note.window,@"f",3,NSEventModifierFlagCommand)],"Command F dispatches search");
    check([browser.window.firstResponder isKindOfClass:NSTextView.class],"search receives text focus");
    [note showAtPointer:NO activate:YES];
    for(NSInteger style=1;style<=4;++style) {
        note.editor.selectedRange=NSMakeRange(0,5); [note.editor.undoManager removeAllActions];
        NSAttributedString *before=[note.editor.textStorage copy]; [note format:command(style)];
        check(![before isEqualToAttributedString:note.editor.textStorage],"format changes selected attributes");
        undo(note); check([before isEqualToAttributedString:note.editor.textStorage],"format undo restores mixed attributes"); redo(note);
    }
    note.editor.selectedRange=NSMakeRange(0,5); NSSize oldSize=note.window.frame.size; [note resizeBy:1];
    check(note.window.frame.size.width>oldSize.width,"resizeBy resizes note window even with selection");
    [note fold:nil]; check(note.window.frame.size.height==32,"folded height"); [note resizeBy:1]; [note fold:nil]; check(note.window.frame.size.height>oldSize.height,"folded resize preserves expanded dimensions");
    check(![note resizeTo:NSMakeSize(100,50)],"minimum note size enforced");
    NSString *accepted=[note.editor.string copy]; NSMutableString *overflow=[NSMutableString string]; for(NSInteger i=0;i<100;++i) [overflow appendString:@"overflow\n"];
    [note.editor insertText:overflow replacementRange:NSMakeRange(note.editor.string.length,0)]; check([note.editor.string isEqual:accepted],"typing or paste cannot clip existing content");
    NSPasteboard *clipboard=[NSPasteboard pasteboardWithUniqueName]; note.editor.selectedRange=NSMakeRange(0,5);
    check([note.editor writeSelectionToPasteboard:clipboard types:note.editor.writablePasteboardTypes],"native copy exports selected Unicode text");
    check([[clipboard stringForType:NSPasteboardTypeString] isEqual:@"First"],"copied selection is exact");
    note.editor.selectedRange=NSMakeRange(note.editor.string.length,0); check([note.editor readSelectionFromPasteboard:clipboard type:NSPasteboardTypeString],"native paste reads plain text");
    [clipboard releaseGlobally];
    for(NSInteger opacity=60;opacity<=100;opacity+=10) { check([NSApp sendAction:NSSelectorFromString(@"opacity:") to:note from:command(opacity)],"opacity menu command dispatches"); check(fabs(note.window.alphaValue-opacity/100.0)<0.001,"opacity applied"); }

    check([note resizeTo:NSMakeSize(420,340)],"large note preset fits");
    NSRect detached=note.window.frame; detached.origin=NSMakePoint(-9000,5000); [note.window setFrame:detached display:NO]; [app screenChanged:nil];
    check(NSContainsRect(NSScreen.mainScreen.visibleFrame,note.window.frame),"disconnected display recovery keeps entire note reachable");
    NSRect secondary=NSMakeRect(-1920,0,1920,1080); check(NSContainsRect(secondary,JNConstrainFrame(NSMakeRect(-2500,900,900,500),secondary)),"window constraints support negative display coordinates");
    note.editor.selectedRange=NSMakeRange(0,5); CGFloat selectedFont=[[note.editor.textStorage attribute:NSFontAttributeName atIndex:0 effectiveRange:NULL] pointSize]; [note fold:nil]; [note resizeBy:1]; [note fold:nil];
    check([[note.editor.textStorage attribute:NSFontAttributeName atIndex:0 effectiveRange:NULL] pointSize]==selectedFont,"collapsed zoom changes note dimensions despite hidden selection");
    note.editor.selectedRange=NSMakeRange(0,0);

    setText(note,@"* on an ordinary line"); check(![note insertNewlineWithShift:YES],"only an isolated asterisk creates checklist");
    setText(note,@"*"); note.editor.selectedRange=NSMakeRange(1,0); check([note insertNewlineWithShift:YES] && [note.editor.string isEqual:@"☐ "],"Shift Enter starts checklist");
    [note.editor insertText:@"Task" replacementRange:note.editor.selectedRange];
    [note.editor.undoManager removeAllActions]; [note toggleChecklistAt:0];
    check([note.editor.string isEqual:@"☑ Task"] && [[note.editor.textStorage attribute:NSStrikethroughStyleAttributeName atIndex:2 effectiveRange:NULL] integerValue]!=0,"checkbox toggles and strikes whole task");
    undo(note); check([note.editor.string isEqual:@"☐ Task"],"checkbox undo restores text"); redo(note);
    note.editor.selectedRange=NSMakeRange(note.editor.string.length,0); check([note insertNewlineWithShift:NO] && [note.editor.string hasSuffix:@"\n☐ "],"Enter continues checklist unchecked");
    check([[note.editor.typingAttributes objectForKey:NSStrikethroughStyleAttributeName] integerValue]==0,"new item does not inherit strike");
    check([note insertNewlineWithShift:NO] && [note.editor.string hasSuffix:@"\n"],"Enter on empty checklist exits");
    setText(note,@"☑ Checked item"); note.editor.selectedRange=NSMakeRange(note.editor.string.length,0);
    check([note insertNewlineWithShift:YES] && [note.editor.string isEqual:@"☑ Checked item\n"] &&
          [[note.editor.typingAttributes objectForKey:NSStrikethroughStyleAttributeName] integerValue]==0,"Shift Enter on checklist inserts plain empty line below");
    setText(note,@"☐ Item"); note.editor.selectedRange=NSMakeRange(2,0); [note.editor doCommandBySelector:@selector(deleteBackward:)]; check([note.editor.string isEqual:@"Item"],"Backspace removes checklist marker");
    setText(note,@"#Project\nBody"); note.editor.selectedRange=NSMakeRange(8,0); NSString *oldTitle=note.record.title;
    check([note insertNewlineWithShift:YES] && [note.record.title isEqual:@"Project"] && [note.editor.string isEqual:@"Body"],"title promotion removes first line");
    undo(note); check([note.record.title isEqual:oldTitle] && [note.editor.string isEqual:@"#Project\nBody"],"title promotion undo is atomic"); redo(note);
    answerAlert(@"Save",^(NSWindow *w){ NSTextField *field=(NSTextField *)findView(w.contentView,NSTextField.class); (void)field; NSTextField *input=(NSTextField *)w.initialFirstResponder; input.stringValue=@"Renamed"; });
    [note rename:nil]; check([note.record.title isEqual:@"Renamed"],"rename dialog saves title");
    answerAlert(@"Cancel",nil); [note rename:nil]; check([note.record.title isEqual:@"Renamed"],"rename cancellation");
    answerAlert(@"Save",^(NSWindow *w){ NSTokenField *field=(NSTokenField *)findView(w.contentView,NSTokenField.class); field.objectValue=@[@"Work",@"café"]; });
    [note showAtPointer:NO activate:YES]; check([NSApp.mainMenu performKeyEquivalent:key(note.window,@"t",17,NSEventModifierFlagCommand)],"Command T opens tags"); check([note.record.tags isEqual:@"work;café"],"tag dialog normalizes tokens in order");
    note.editor.selectedRange=NSMakeRange(0,0); JNPalette *picker=[[JNPalette alloc] initWithNote:note]; [picker showAtPoint:NSMakePoint(500,500)]; pump(0.15); capture(picker.window.contentView,@"palette.png");
    NSInteger initial=picker.palette; [picker step:1]; [picker step:-1]; check(picker.palette==initial,"palette left/right navigation");
    for(NSInteger p=0;p<POPULAR_PALETTE_COUNT;++p) { NSInteger palette=picker.palette; check(palette>=3 && palette<PALETTE_COUNT,"all popular palettes reachable");
        NSView *wheel=[picker valueForKey:@"wheel"];
        for(NSInteger c=0;c<PALETTE_SIZES[palette];++c) { CGFloat angle=(90-(c+0.5)*360/PALETTE_SIZES[palette])*M_PI/180; check([wheel hit:NSMakePoint(110+50*cos(angle),110+50*sin(angle))]==c,"every color wedge hit matches its rendering"); }
        check(wheel.accessibilityChildren.count==PALETTE_SIZES[palette],"all palette colors exposed to accessibility"); [picker step:1]; }
    check(picker.palette==initial,"palette navigation wraps"); [picker choose:2];
    check([note.record.settings[@"palette"] integerValue]==initial && [note.record.settings[@"color"] integerValue]==2 && app.sessionPalette==initial,"background palette applies to note and session");
    picker=[[JNPalette alloc] initWithNote:note]; [picker toggleFavorite:nil]; check([app.store.preferences[@"favorite_palette"] integerValue]==picker.palette,"favorite persists");
    [picker toggleFavorite:nil]; check([app.store.preferences[@"favorite_palette"] integerValue]==-1,"favorite can be cleared");
    note.editor.selectedRange=NSMakeRange(0,MIN(2,note.editor.string.length));
    picker=[[JNPalette alloc] initWithNote:note]; [picker step:1]; NSInteger nextPal=picker.palette; [picker choose:1];
    check([note.record.settings[@"palette"] integerValue]==nextPal,"palette picker applies note color even with selection");
    check([note flush:&error],"rich edits save");
    answerAlert(@"Save",^(NSWindow *w){ NSDatePicker *date=(NSDatePicker *)findView(w.contentView,NSDatePicker.class); date.dateValue=[[[NSCalendar alloc] initWithCalendarIdentifier:NSCalendarIdentifierGregorian] dateFromComponents:({ NSDateComponents *c=[NSDateComponents new]; c.year=2028;c.month=2;c.day=29;c; })]; });
    [note showAtPointer:NO activate:YES]; check([NSApp.mainMenu performKeyEquivalent:key(note.window,@"d",2,NSEventModifierFlagCommand)],"Command D opens date picker"); check(note.record.day==20280229,"day picker assigns leap day"); check([note flush:&error],"calendar date saves");
    [app browse:nil]; [browser toggleCalendar:nil]; pump(0.1); JNCalendar *calendar=[browser valueForKey:@"calendar"]; calendar.year=2028; check(calendar.accessibilityChildren.count==366,"calendar exposes every leap-year day to accessibility"); capture(browser.window.contentView,@"calendar.png");
    for(NSInteger day=20280101;day<=20281231;day=date_shift((unsigned)day,1)) check(NSContainsRect(calendar.bounds,[calendar cell:(unsigned)day]),"every calendar day stays in its view");
    calendar.selected=20280228; [calendar moveSelection:1]; check(calendar.selected==20280229,"calendar keyboard navigation handles leap day"); [calendar moveSelection:1]; check(calendar.selected==20280301,"calendar crosses month");
    for(NSInteger width=660;width<=1200;width+=180) { [browser.window setContentSize:NSMakeSize(width,480)]; pump(0.02); NSScrollView *scroll=[browser valueForKey:@"calendarScroll"]; check(NSContainsRect(browser.window.contentView.bounds,scroll.frame),"calendar fits resized browser"); }
    [browser toggleCalendar:nil]; [browser.window setContentSize:NSMakeSize(850,640)];
    NSSearchField *search=[browser valueForKey:@"search"]; search.stringValue=@"missing-term"; [browser refresh]; pump(0.25); check([[browser valueForKey:@"results"] count]==0,"full-text search excludes missing text");
    search.stringValue=@"Body"; [browser refresh]; pump(0.25); check([[browser valueForKey:@"results"] count]==1,"full-text search returns saved note");
    search.stringValue=@"#work"; [browser refresh]; check([[browser valueForKey:@"results"] count]==1,"tag-only search resolves synchronously");
    search.stringValue=@"-#"; [browser refresh]; check([[browser valueForKey:@"results"] count]==0,"untagged filter"); search.stringValue=@""; [browser refresh];
    [browser.window performClose:nil]; [app browse:nil]; check([[browser valueForKey:@"results"] count]==1,"explorer reopens with notes");
    [note.window makeKeyAndOrderFront:nil]; [note.window makeFirstResponder:note.editor];
    NSUInteger count=app.notes.count; check([NSApp.mainMenu performKeyEquivalent:key(note.window,@"n",45,NSEventModifierFlagCommand)] && app.notes.count==count+1,"Command N creates note");
    JNNote *second=nil; for(JNNote *n in app.notes.allValues) if(n!=note) second=n;
    check(second!=nil,"new note controller exists");
    setText(second,@"Second note"); second.record.day=20280229; check([second flush:&error],"second note saves with same day");
    [app browse:nil]; [browser toggleCalendar:nil]; [browser chooseDay:20280229 rect:[calendar cell:20280229]]; pump(0.05);
    NSPopover *dayPopover=[browser valueForKey:@"dayPopover"]; NSTableView *dayTable=[browser valueForKey:@"dayTable"];
    check(dayPopover.shown && dayTable.numberOfRows==2,"day with multiple notes opens a title list");
    [dayTable keyDown:key(dayTable.window,@"",119,0)]; check(dayTable.selectedRow==1,"day list End selects last note");
    [dayTable keyDown:key(dayTable.window,@"",115,0)]; check(dayTable.selectedRow==0,"day list Home selects first note");
    [dayTable keyDown:key(dayTable.window,@"",121,0)]; check(dayTable.selectedRow==1,"day list Page Down");
    [dayTable keyDown:key(dayTable.window,@"",116,0)]; check(dayTable.selectedRow==0,"day list Page Up");
    [dayTable keyDown:key(dayTable.window,@"",53,0)]; NSDate *closeDeadline=[NSDate dateWithTimeIntervalSinceNow:2]; while(dayPopover.shown && closeDeadline.timeIntervalSinceNow>0) pump(0.02); check(!dayPopover.shown,"day list Escape returns to calendar");
    [browser chooseDay:20280229 rect:[calendar cell:20280229]]; dayTable=[browser valueForKey:@"dayTable"];
    [dayTable keyDown:key(dayTable.window,@"\r",36,0)]; check(![[browser valueForKey:@"dayPopover"] isShown],"day list Enter opens note and closes list");
    [note showAtPointer:NO activate:YES]; note.editor.selectedRange=NSMakeRange(0,1);
    for(NSString *shortcut in @[@"b",@"i",@"u",@"X",@"-",@"+"]) check([NSApp.mainMenu performKeyEquivalent:key(note.window,shortcut,0,NSEventModifierFlagCommand|([shortcut isEqual:@"X"]?NSEventModifierFlagShift:0))],"format keyboard shortcut dispatches");
    check([NSApp.mainMenu performKeyEquivalent:key(note.window,@"s",1,NSEventModifierFlagCommand)],"Command S saves all notes");
    NSString *saved=[note.editor.string copy]; JNRecord *record=note.record; [note close]; pump(0.05);
    check(!app.notes[record.identifier] && ![record.settings[@"open"] boolValue],"close archives note and removes controller");
    [app openRecord:record activate:YES]; note=app.notes[record.identifier]; check([note.editor.string isEqual:saved],"archived note reopens with content");
    [note.editor.undoManager removeAllActions]; note.editor.selectedRange=NSMakeRange(note.editor.string.length,0); NSFont *typingBefore=note.editor.typingAttributes[NSFontAttributeName]; [note format:command(2)];
    check(![note.editor.typingAttributes[NSFontAttributeName] isEqual:typingBefore],"format at caret updates typing style"); undo(note);
    [note.editor insertText:@" restored" replacementRange:note.editor.selectedRange]; check([note flush:&error],"typing after reopen saves");
    [note.editor.undoManager removeAllActions]; NSString *beforeClear=[note.editor.string copy]; [note.editor insertText:@"" replacementRange:NSMakeRange(0,note.editor.string.length)];
    // Remove the explicit title as well so the note is actually empty.
    answerAlert(@"Save",^(NSWindow *w){ ((NSTextField *)w.initialFirstResponder).stringValue=@""; }); [note rename:nil]; check([note flush:&error],"clear content and title");
    check(![app.store.records containsObject:note.record],"empty saved note disappears from archive");
    [note.editor insertText:beforeClear replacementRange:NSMakeRange(0,0)]; check([note flush:&error],"cleared note can be restored");
    [app browse:nil]; NSCollectionView *collection=[browser valueForKey:@"cards"];
    NSArray *current=[browser valueForKey:@"results"]; NSUInteger secondIndex=[current indexOfObjectPassingTest:^BOOL(NSDictionary *entry,NSUInteger i,BOOL *stop){(void)i;(void)stop;return [entry[@"id"] isEqual:second.record.identifier];}];
    collection.selectionIndexPaths=[NSSet setWithObject:[NSIndexPath indexPathForItem:secondIndex inSection:0]];
    answerAlert(@"Cancel",nil); [browser trashSelected:nil]; check([app.store.records containsObject:second.record],"delete cancellation retains note");
    answerAlert(@"Move to Trash",nil); [browser trashSelected:nil]; check(![app.store.records containsObject:second.record],"confirmed deletion removes selected note");
    [note showAtPointer:NO activate:YES]; check([NSApp.mainMenu performKeyEquivalent:key(note.window,@"p",35,NSEventModifierFlagCommand)],"Command P opens color wheel");
    JNPalette *keyboardPicker=[note valueForKey:@"picker"]; NSView *keyboardWheel=[keyboardPicker valueForKey:@"wheel"]; NSInteger keyboardPalette=keyboardPicker.palette;
    [keyboardWheel keyDown:key(keyboardPicker.window,@"",124,0)]; check(keyboardPicker.palette!=keyboardPalette,"wheel Right key changes palette");
    [keyboardWheel keyDown:key(keyboardPicker.window,@"",123,0)]; check(keyboardPicker.palette==keyboardPalette,"wheel Left key restores palette");
    [keyboardWheel keyDown:key(keyboardPicker.window,@"",125,0)]; [keyboardWheel keyDown:key(keyboardPicker.window,@"\r",36,0)]; check(!keyboardPicker.window.visible,"wheel Enter applies and dismisses");
    [note showPalette:nil]; keyboardPicker=[note valueForKey:@"picker"]; keyboardWheel=[keyboardPicker valueForKey:@"wheel"];
    [keyboardWheel keyDown:key(keyboardPicker.window,@"f",3,0)]; check([app.store.preferences[@"favorite_palette"] integerValue]==keyboardPicker.palette,"wheel F saves favorite");
    [keyboardWheel keyDown:key(keyboardPicker.window,@"f",3,0)]; check([app.store.preferences[@"favorite_palette"] integerValue]==-1,"wheel F clears favorite");
    [keyboardWheel keyDown:key(keyboardPicker.window,@"",53,0)]; check(!keyboardPicker.window.visible,"wheel Escape dismisses");
    check([note flush:&error],"flush before external reload");
    check(JNWrite([@"External edit\n" dataUsingEncoding:NSUTF8StringEncoding],[app.store URLForRecord:note.record],&error),"simulate external .md edit for reload shortcut");
    NSString *reloadedID=note.record.identifier; [note showAtPointer:NO activate:YES];
    check([NSApp.mainMenu performKeyEquivalent:key(note.window,@"r",15,NSEventModifierFlagCommand)],"Command R reloads external edits");
    check([app.notes[reloadedID].editor.string isEqual:@"External edit"],"reload reads changed .md content");
    for(JNNote *n in app.notes.allValues) { [n detach]; }
    [browser.window orderOut:nil];
    [NSFileManager.defaultManager removeItemAtURL:root error:NULL];
    denseBrowserChecks();
    scrollingAndRecallChecks();
    markdownEditorChecks();
    routingAndSettingsUIChecks();
    fileWatcherAndConflictUIChecks();
    shortcutsHintUIChecks();
    explorerTwoCardAndRichPreviewChecks();
    if(getenv("JOTILLA_PROFILE")) profile();
    printf("PASS: %u native UI checks.\n",checks);
} return 0; }
