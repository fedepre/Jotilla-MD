#import "App.h"
#import "MarkdownBridge.h"
#import "Settings.h"
#import "Watcher.h"
#import <Carbon/Carbon.h>
#import <ServiceManagement/ServiceManagement.h>

/* A template image stays legible in both menu-bar appearances and at Retina
   scale. Do not use a font glyph: its weight and advance vary by system font. */
static NSImage *statusIcon(void) {
    NSImage *image=[NSImage imageWithSize:NSMakeSize(18,18) flipped:NO drawingHandler:^BOOL(NSRect rect) {
        (void)rect; [NSColor.blackColor setStroke];
        NSBezierPath *note=[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(1.5,1.5,15,15) xRadius:1 yRadius:1];
        note.lineWidth=1.5; [note stroke];
        NSBezierPath *bar=[NSBezierPath bezierPath]; bar.lineWidth=1.5;
        [bar moveToPoint:NSMakePoint(2,12.5)]; [bar lineToPoint:NSMakePoint(16,12.5)]; [bar stroke];
        NSBezierPath *iota=[NSBezierPath bezierPath]; iota.lineWidth=2; iota.lineCapStyle=NSLineCapStyleRound;
        [iota moveToPoint:NSMakePoint(7,9.5)]; [iota lineToPoint:NSMakePoint(9,10)]; [iota lineToPoint:NSMakePoint(9,5.5)];
        [iota curveToPoint:NSMakePoint(12,5.5) controlPoint1:NSMakePoint(9,3.5) controlPoint2:NSMakePoint(11.5,3.5)]; [iota stroke];
        return YES;
    }];
    image.template=YES; image.accessibilityDescription=@"Jotilla MD notes"; return image;
}

static OSStatus hotkey(EventHandlerCallRef handler, EventRef event, void *context) {
    (void)handler; (void)event;
    JNApp *app = (__bridge JNApp *)context;
    [app newNote:@"pointer"]; return noErr;
}
@implementation JNApp {
    NSStatusItem *_status;
    JNBrowser *_browser;
    JNSettings *_settings;
    NSWindow *_aboutWindow;
    EventHotKeyRef _hotkey, _hotkeyPlus, _hotkeyShiftPlus;
    EventHandlerRef _handler;
    BOOL _launched, _quitting;
    NSURL *_configuration, *_localConfigURL;
    NSInteger _sessionPalette, _nextColor, _colorsLeft;
    unsigned char _colorBag[COLOR_COUNT];
    BOOL _shuffle;
    NSMenu *_tray;
    NSTimer *_trayClick;
    BOOL _recentDirty;
    JNWatcher *_watcher;
}
@synthesize store=_store, watcher=_watcher;
- (NSInteger)sessionPalette { return _sessionPalette; }
- (void)setStore:(JNStore *)store {
    _recentDirty=NO;
    _store=store;
    if (!store) {
        [_watcher stop];
        return;
    }
    NSString *favorite=store.preferences[@"favorite_palette"];
    NSInteger p=favorite && favorite.integerValue>=0 ? favorite.integerValue : [store.preferences[@"palette"] integerValue];
    _sessionPalette=MAX(0,MIN(PALETTE_COUNT-1,p)); _shuffle=favorite && favorite.integerValue>=0;
    _nextColor=MAX(0,[store.preferences[@"next_color"] integerValue])%PALETTE_SIZES[_sessionPalette]; _colorsLeft=0;
    if (!_watcher) {
        __weak JNApp *weakSelf = self;
        _watcher = [[JNWatcher alloc] initWithHandler:^(NSSet<NSString *> * _Nullable changedPaths) {
            [weakSelf handleExternalFileChanges:changedPaths];
        }];
    }
    [self updateWatcher];
}
- (void)dealloc {
    [_watcher stop];
}
- (void)updateWatcher {
    if (!self.store || !_watcher) {
        [_watcher stop];
        return;
    }
    NSMutableArray<NSURL *> *dirs = [NSMutableArray array];
    for (JNFolderInfo *folder in self.store.folders) {
        if (folder.directoryURL) [dirs addObject:folder.directoryURL];
    }
    if (self.store.routesFileURL) {
        NSURL *routesDir = self.store.routesFileURL.URLByDeletingLastPathComponent;
        if (routesDir) [dirs addObject:routesDir];
    }
    [_watcher watchDirectories:dirs];
}
- (void)usePalette:(NSInteger)palette {
    if(palette<0 || palette>=PALETTE_COUNT) return;
    if(_sessionPalette!=palette || !_shuffle) _colorsLeft=0;
    _sessionPalette=palette; _shuffle=YES;
}
- (void)defaultPalette:(NSMenuItem *)item {
    if(item.tag<0 || item.tag>=DEFAULT_PALETTE_COUNT) return;
    _sessionPalette=item.tag; _shuffle=NO; _nextColor=_colorsLeft=0;
    self.store.preferences[@"palette"]=@(item.tag).stringValue; self.store.preferences[@"next_color"]=@"0";
    NSError *error=nil; if(![self.store saveMetadata:&error]) JNError(error);
}
- (NSInteger)nextColor {
    if(!_shuffle) return _nextColor;
    if(!_colorsLeft) {
        for(NSInteger i=0;i<PALETTE_SIZES[_sessionPalette];++i) {
            BOOL duplicate=NO; for(NSInteger j=0;j<_colorsLeft;++j) if(PALETTES[_sessionPalette][_colorBag[j]]==PALETTES[_sessionPalette][i]) duplicate=YES;
            if(!duplicate) _colorBag[_colorsLeft++]=(unsigned char)i;
        }
        for(NSInteger i=_colorsLeft-1;i>0;--i) { NSInteger j=arc4random_uniform((uint32_t)i+1); unsigned char t=_colorBag[i]; _colorBag[i]=_colorBag[j]; _colorBag[j]=t; }
    }
    return _colorBag[_colorsLeft-1];
}
- (void)revealArchive:(id)sender { (void)sender; [NSWorkspace.sharedWorkspace openURL:self.store.directory]; }
- (instancetype)init { if ((self=[super init])) _notes=[NSMutableDictionary dictionary]; return self; }
- (NSURL *)pickDirectory {
    NSOpenPanel *panel=[NSOpenPanel openPanel]; panel.canChooseDirectories=YES; panel.canChooseFiles=NO;
    panel.canCreateDirectories=YES; panel.treatsFilePackagesAsDirectories=YES;
    panel.message=self.portable ? @"Choose the portable notes folder. Notes and settings stay in this folder." : @"Open or create a notes archive. The current archive is retained.";
    return [panel runModal]==NSModalResponseOK ? panel.URL : nil;
}
- (void)applicationWillFinishLaunching:(NSNotification *)notification {
    (void)notification;
    self.portable=self.portable || [[NSBundle.mainBundle objectForInfoDictionaryKey:@"JotillaPortable"] boolValue];
}
- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    (void)notification; NSError *error=nil;
    NSAppleEventDescriptor *launch = [NSAppleEventManager.sharedAppleEventManager.currentAppleEvent paramDescriptorForKeyword:keyAEPropData];
    self.startup = self.startup || launch.enumCodeValue == keyAELaunchedAsLogInItem;
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    NSURL *directory=self.initialDirectory;
    BOOL hasLocalConfig=NO;
    if (!self.portable && !directory) {
        NSURL *support=[NSFileManager.defaultManager URLForDirectory:NSApplicationSupportDirectory inDomain:NSUserDomainMask appropriateForURL:nil create:YES error:&error];
        NSURL *root=support ? JNProfileRoot(support) : nil;
        if (!support || ![NSFileManager.defaultManager createDirectoryAtURL:root withIntermediateDirectories:YES attributes:nil error:&error]) { JNError(error); [NSApp terminate:nil]; return; }
        _configuration=[root URLByAppendingPathComponent:@"archive.path"];
        _localConfigURL=[root URLByAppendingPathComponent:@"local_config.json"];
        hasLocalConfig=[NSFileManager.defaultManager fileExistsAtPath:_localConfigURL.path];
        NSString *saved=[NSString stringWithContentsOfURL:_configuration encoding:NSUTF8StringEncoding error:NULL];
        saved=[saved stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
        NSURL *fallback=[root URLByAppendingPathComponent:@"notes" isDirectory:YES];
        if (!hasLocalConfig && saved.length) {
            NSURL *legacy=[NSURL fileURLWithPath:saved isDirectory:YES];
            BOOL isDirectory=NO;
            if (![NSFileManager.defaultManager fileExistsAtPath:legacy.path isDirectory:&isDirectory] || !isDirectory) {
                JNError([NSError errorWithDomain:@"Jotilla" code:1 userInfo:@{NSLocalizedDescriptionKey:@"The configured archive is unavailable. Reconnect its drive. Its location has not been changed."}]); [NSApp terminate:nil]; return;
            }
            fallback=legacy;
        }
        self.store=[[JNStore alloc] initWithLocalConfigURL:_localConfigURL fallbackDirectory:fallback error:&error];
        if (!self.store) { JNError(error); [NSApp terminate:nil]; return; }
        if (!hasLocalConfig && !saved.length && !self.startup) {
            NSAlert *onboarding=[NSAlert new];
            onboarding.messageText=@"Welcome to Jotilla MD";
            onboarding.informativeText=@"Choose your Cloud Drive folder (Google Drive, OneDrive, or iCloud Drive) to sync Markdown notes and tag folders across your devices, or start with a local folder on this Mac.";
            [onboarding addButtonWithTitle:@"Choose Cloud Folder…"];
            [onboarding addButtonWithTitle:@"Use Local Folder"];
            if ([onboarding runModal]==NSAlertFirstButtonReturn) {
                NSOpenPanel *panel=[NSOpenPanel openPanel]; panel.canChooseDirectories=YES; panel.canChooseFiles=NO;
                panel.canCreateDirectories=YES; panel.treatsFilePackagesAsDirectories=YES;
                panel.message=@"Select your Cloud Drive folder (e.g. Google Drive, OneDrive, or iCloud Drive).";
                if ([panel runModal]==NSModalResponseOK && panel.URL) {
                    BOOL detected=NO;
                    if (![self.store setSyncRoot:panel.URL detectedExistingRoutes:&detected error:&error]) JNError(error);
                    else [self updateWatcher];
                } else {
                    [self.store saveMetadata:NULL];
                }
            } else {
                [self.store saveMetadata:NULL];
            }
        }
    } else {
        if (!directory) directory=[self pickDirectory];
        if (!directory) { [NSApp terminate:nil]; return; }
        self.store=[[JNStore alloc] initWithDirectory:directory error:&error];
        if (!self.store) { JNError(error); [NSApp terminate:nil]; return; }
    }
    [self installMenu];
    EventTypeSpec spec={kEventClassKeyboard,kEventHotKeyPressed};
    OSStatus status=InstallEventHandler(GetApplicationEventTarget(),hotkey,1,&spec,(__bridge void *)self,&_handler);
    if (status==noErr) status=RegisterEventHotKey(kVK_ANSI_N,controlKey|optionKey|cmdKey,(EventHotKeyID){0x4a6f746c,1},GetApplicationEventTarget(),0,&_hotkey);
    RegisterEventHotKey(kVK_ANSI_Equal,controlKey|optionKey,(EventHotKeyID){0x4a6f746c,2},GetApplicationEventTarget(),0,&_hotkeyPlus);
    RegisterEventHotKey(kVK_ANSI_Equal,controlKey|optionKey|shiftKey,(EventHotKeyID){0x4a6f746c,3},GetApplicationEventTarget(),0,&_hotkeyShiftPlus);
    if (status!=noErr) NSLog(@"Jotilla: global shortcut unavailable (%d); use the menu bar item.",(int)status);
    if (!self.startup && !self.portable && !self.initialDirectory && (!hasLocalConfig || !self.store.records.count)) {
        [self createWelcomeNoteIfNeeded];
    }
    /* Restoring an existing session never activates the app or creates a note. */
    [self restore]; _launched=YES;
    if (!self.startup) {
        dispatch_async(dispatch_get_main_queue(), ^{
            if (self->_quitting) return;
            [self browse:nil];
            if (!self.notes.count) [self newNote:nil];
        });
    }
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(screenChanged:) name:NSApplicationDidChangeScreenParametersNotification object:nil];
}
- (void)restore {
    for (JNRecord *record in self.store.records)
        if (!record.settings[@"open"] || [record.settings[@"open"] boolValue]) [self openRecord:record activate:NO];
    if (!self.store.preferences[@"last_note"].length && self.notes.count) {
        NSString *identifier=[[self.notes.allKeys sortedArrayUsingSelector:@selector(compare:)] lastObject];
        [self rememberNote:self.notes[identifier]];
    }
}
- (void)installMenu {
    NSMenu *main=[NSMenu new], *appMenu=[NSMenu new], *file=[NSMenu new], *edit=[NSMenu new], *format=[NSMenu new];
    NSArray *menus=@[appMenu,file,edit,format]; NSArray *titles=@[@"Jotilla MD",@"File",@"Edit",@"Format"];
    for (NSUInteger i=0;i<menus.count;++i) [main addItemWithTitle:titles[i] action:nil keyEquivalent:@""].submenu=menus[i];
    NSMenuItem *about=[appMenu addItemWithTitle:@"About Jotilla MD" action:@selector(showAbout:) keyEquivalent:@""]; about.target=self;
    NSMenuItem *prefs=[appMenu addItemWithTitle:@"Sync & Folders…" action:@selector(showSettings:) keyEquivalent:@","]; prefs.target=self;
    NSMenuItem *login=[appMenu addItemWithTitle:@"Start at login" action:@selector(toggleLogin:) keyEquivalent:@""]; login.target=self;
    login.state=SMAppService.mainAppService.status==SMAppServiceStatusEnabled ? NSControlStateValueOn : NSControlStateValueOff;
    [appMenu addItem:NSMenuItem.separatorItem]; [appMenu addItemWithTitle:@"Quit Jotilla MD" action:@selector(terminate:) keyEquivalent:@"q"];
    NSArray *commands=@[@"New note",@"Note explorer",@"Search notes",@"Open archive…",@"Sync & Folders…",@"Reload external edits"];
    NSArray *keys=@[@"n",@"e",@"f",@"o",@"",@"r"];
    SEL actions[]={@selector(newNote:),@selector(browse:),@selector(search:),@selector(chooseArchive:),@selector(showSettings:),@selector(reload:)};
    for (NSUInteger i=0;i<commands.count;++i) { NSMenuItem *item=[file addItemWithTitle:commands[i] action:actions[i] keyEquivalent:keys[i]]; item.target=self; }
    NSArray *editNames=@[@"Undo",@"Redo",@"Cut",@"Copy",@"Paste",@"Select all"];
    NSArray *editKeys=@[@"z",@"Z",@"x",@"c",@"v",@"a"];
    SEL editActions[]={@selector(undo:),@selector(redo:),@selector(cut:),@selector(copy:),@selector(paste:),@selector(selectAll:)};
    for (NSUInteger i=0;i<editNames.count;++i) [edit addItemWithTitle:editNames[i] action:editActions[i] keyEquivalent:editKeys[i]];
    NSArray *styleNames=@[@"Bold",@"Italic",@"Underline",@"Strikethrough"];
    NSArray *styleKeys=@[@"b",@"i",@"u",@"X"];
    for (NSUInteger i=0;i<styleNames.count;++i) { NSMenuItem *item=[format addItemWithTitle:styleNames[i] action:@selector(noteCommand:) keyEquivalent:styleKeys[i]]; item.target=self; item.tag=(NSInteger)i+1; }
    [format addItem:NSMenuItem.separatorItem];
    NSArray *blockNames=@[@"Heading 1",@"Heading 2",@"Heading 3",@"Body text",@"Checklist"];
    NSArray *blockKeys=@[@"1",@"2",@"3",@"0",@"l"];
    NSInteger blockTags[]={11,12,13,14,15};
    for (NSUInteger i=0;i<blockNames.count;++i) { NSMenuItem *item=[format addItemWithTitle:blockNames[i] action:@selector(noteCommand:) keyEquivalent:blockKeys[i]]; item.target=self; item.tag=blockTags[i]; }
    [format addItem:NSMenuItem.separatorItem];
    NSArray *noteNames=@[@"Increase size",@"Decrease size",@"Tags…",@"Assign day…",@"Rename…",@"Fold / expand"];
    NSArray *noteKeys=@[@"+",@"-",@"t",@"d",@"",@""];
    for (NSUInteger i=0;i<noteNames.count;++i) { NSMenuItem *item=[format addItemWithTitle:noteNames[i] action:@selector(noteCommand:) keyEquivalent:noteKeys[i]]; item.target=self; item.tag=(NSInteger)i+5; }
    NSMenuItem *palette=[format addItemWithTitle:@"Color palette…" action:@selector(paletteCommand:) keyEquivalent:@"p"]; palette.target=self;
    NSMenuItem *save=[file addItemWithTitle:@"Save all notes" action:@selector(saveAll:) keyEquivalent:@"s"]; save.target=self;
    [edit addItemWithTitle:@"Redo" action:@selector(redo:) keyEquivalent:@"y"].hidden=YES;
    NSMenuItem *findAlias=[file addItemWithTitle:@"Search notes" action:@selector(search:) keyEquivalent:@"F"]; findAlias.target=self; findAlias.hidden=YES;
    NSApp.mainMenu=main;
    _status=[NSStatusBar.systemStatusBar statusItemWithLength:NSSquareStatusItemLength];
    _status.autosaveName=@"JotilaMenuBar"; _status.visible=YES; /* Stable menu-bar position preference. */
    _status.button.title=@""; _status.button.image=statusIcon(); _status.button.imagePosition=NSImageOnly;
    _status.button.toolTip=@"Jotilla MD — last note; double-click for explorer"; [_status.button setAccessibilityLabel:@"Jotilla MD notes"];
    NSMenu *tray=[file copy]; [tray addItem:NSMenuItem.separatorItem];
    NSMenuItem *trayAbout=[tray addItemWithTitle:@"About Jotilla MD…" action:@selector(showAbout:) keyEquivalent:@""]; trayAbout.target=self;
    [tray addItemWithTitle:@"Quit Jotilla MD" action:@selector(terminate:) keyEquivalent:@"q"]; _tray=tray;
    _status.button.target=self; _status.button.action=@selector(statusClicked:); [_status.button sendActionOn:NSEventMaskLeftMouseUp|NSEventMaskRightMouseUp];
}
- (void)statusClicked:(id)sender {
    (void)sender; NSEvent *event=NSApp.currentEvent;
    if(event.type==NSEventTypeRightMouseUp || (event.modifierFlags&NSEventModifierFlagControl)) {
        [_trayClick invalidate]; [_tray popUpMenuPositioningItem:nil atLocation:NSMakePoint(0,0) inView:_status.button];
    /* Accessibility/keyboard activation may have a non-mouse current event;
       asking that event for clickCount raises an AppKit exception. */
    } else if(event.type==NSEventTypeLeftMouseUp && event.clickCount>1) { [_trayClick invalidate]; [self browse:nil]; }
    else { [_trayClick invalidate]; __weak JNApp *weakSelf=self; _trayClick=[NSTimer scheduledTimerWithTimeInterval:NSEvent.doubleClickInterval repeats:NO block:^(NSTimer *timer) { (void)timer; [weakSelf recallNote:nil]; }]; }
}
- (BOOL)validateMenuItem:(NSMenuItem *)item {
    if (item.action==@selector(toggleLogin:)) return !self.portable && [NSBundle.mainBundle.bundlePath hasPrefix:@"/Applications/"];
    if (item.action==@selector(noteCommand:)) return [NSApp.keyWindow.windowController isKindOfClass:JNNote.class];
    return YES;
}
- (void)toggleLogin:(NSMenuItem *)item {
    NSError *error=nil; SMAppService *service=SMAppService.mainAppService;
    BOOL ok=service.status==SMAppServiceStatusEnabled ? [service unregisterAndReturnError:&error] : [service registerAndReturnError:&error];
    if (!ok) JNError(error);
    item.state=service.status==SMAppServiceStatusEnabled ? NSControlStateValueOn : NSControlStateValueOff;
    if (service.status==SMAppServiceStatusRequiresApproval) [SMAppService openSystemSettingsLoginItems];
}
- (void)paletteCommand:(id)sender { (void)sender; JNNote *note=(JNNote *)NSApp.keyWindow.windowController; if([note isKindOfClass:JNNote.class]) [note showPalette:nil]; }
- (void)saveAll:(id)sender {
    (void)sender;
    NSError *error = nil;
    if (![self flushNonConflicted:&error] && error) {
        BOOL handledConflict = NO;
        for (JNNote *note in self.notes.allValues) {
            if (note.externalConflict && !note.conflictAlertDismissed) {
                [note presentConflictAlertIfNeeded];
                handledConflict = YES;
            }
        }
        if (!handledConflict) JNError(error);
    }
}
- (void)noteCommand:(NSMenuItem *)item {
    JNNote *note=(JNNote *)NSApp.keyWindow.windowController;
    if (![note isKindOfClass:JNNote.class]) return;
    if (item.tag<=4) [note format:item];
    else if (item.tag<=6) [note resizeBy:item.tag==5 ? 1 : -1];
    else if (item.tag==7) [note tags:nil];
    else if (item.tag==8) [note chooseDate:nil];
    else if (item.tag==9) [note rename:nil];
    else if (item.tag==10) [note fold:nil];
    else if (item.tag>=11 && item.tag<=14) [note setHeadingLevel:item.tag==14 ? 0 : item.tag-10];
    else if (item.tag==15) [note toggleChecklistLine:nil];
}
- (void)newNote:(id)sender {
    if (!self.store) return;
    JNRecord *record=[self.store newRecord];
    record.settings[@"palette"]=@(_sessionPalette).stringValue;
    record.settings[@"color"]=@([self nextColor]).stringValue;
    NSError *error=nil; JNNote *note=[[JNNote alloc] initWithRecord:record app:self fresh:YES error:&error];
    if (!note) { JNError(error); return; }
    self.notes[record.identifier]=note;
    if(_shuffle) --_colorsLeft; else { _nextColor=(_nextColor+1)%PALETTE_SIZES[_sessionPalette]; self.store.preferences[@"next_color"]=@(_nextColor).stringValue; }
    [note showAtPointer:[sender isKindOfClass:NSString.class] activate:YES];
}
- (void)rememberNote:(JNNote *)note {
    if (![self.store.preferences[@"last_note"] isEqual:note.record.identifier]) {
        self.store.preferences[@"last_note"]=note.record.identifier;
        _recentDirty=YES;
    }
}
- (void)recallNote:(id)sender {
    (void)sender;
    NSString *identifier=self.store.preferences[@"last_note"];
    JNNote *note=identifier ? self.notes[identifier] : nil;
    if (note) {
        if (note.collapsed) [note fold:nil];
        [note showAtPointer:NO activate:YES]; return;
    }
    for (JNRecord *record in self.store.records) if ([record.identifier isEqual:identifier]) {
        [self openRecord:record activate:YES];
        note=self.notes[record.identifier];
        if (note.collapsed) [note fold:nil];
        return;
    }
    [self browse:nil];
}
- (void)openRecord:(JNRecord *)record activate:(BOOL)activate {
    if (!record) return;
    JNNote *note=self.notes[record.identifier];
    if (!note) {
        NSError *error=nil; note=[[JNNote alloc] initWithRecord:record app:self fresh:NO error:&error];
        if (!note) { JNError(error); return; }
        self.notes[record.identifier]=note;
        if (activate) { record.settings[@"open"]=@"1"; if (![self.store saveMetadata:&error]) JNError(error); }
    }
    [note showAtPointer:NO activate:activate];
}
- (void)closeNote:(JNNote *)note {
    /* Retain the controller until the window's close callback has returned. */
    dispatch_async(dispatch_get_main_queue(), ^{
        if (self.notes[note.record.identifier] == note) [self.notes removeObjectForKey:note.record.identifier];
        [self changed];
    });
}
- (void)changed { [_browser refresh]; }
- (void)changedRecord:(JNRecord *)record { [_browser recordChanged:record]; }
- (void)browse:(id)sender {
    (void)sender;
    [self flushNonConflicted:NULL];
    if (!_browser) _browser=[[JNBrowser alloc] initWithApp:self];
    JNActivate(); [_browser showNotes]; [_browser showWindow:nil]; [_browser.window makeKeyAndOrderFront:nil];
}
- (void)search:(id)sender { [self browse:sender]; [_browser focusSearch]; }
- (BOOL)flush:(NSError **)error {
    for (JNNote *note in self.notes.allValues) if (![note flush:error]) return NO;
    if (_recentDirty) {
        if (![self.store saveMetadata:error]) return NO;
        _recentDirty=NO;
    }
    return YES;
}
- (BOOL)flushNonConflicted:(NSError **)error {
    BOOL ok = YES;
    for (JNNote *note in self.notes.allValues) {
        if (note.externalConflict || note.saveFailed) continue;
        if (![note flush:error]) ok = NO;
    }
    if (ok && _recentDirty) {
        if (![self.store saveMetadata:error]) return NO;
        _recentDirty = NO;
    }
    return ok;
}
- (BOOL)switchDirectory:(NSURL *)directory {
    if ([directory.URLByResolvingSymlinksInPath.URLByStandardizingPath isEqual:self.store.directory]) return YES;
    NSError *error=nil;
    if (![self flush:&error]) { JNError(error); return NO; }
    JNStore *next=[[JNStore alloc] initWithDirectory:directory error:&error];
    if (!next) { JNError(error); return NO; }
    if (_configuration && !JNWrite([next.directory.path dataUsingEncoding:NSUTF8StringEncoding],_configuration,&error)) { JNError(error); return NO; }
    for (JNNote *note in self.notes.allValues) [note detach];
    [self.notes removeAllObjects]; self.store=next; [_browser invalidate]; [self restore]; [self changed]; return YES;
}
- (void)chooseArchive:(id)sender {
    (void)sender; NSAlert *alert=[NSAlert new]; alert.messageText=@"Choose where your notes live"; alert.informativeText=self.store.directory.path;
    [alert addButtonWithTitle:@"Open or create archive"]; [alert addButtonWithTitle:@"Move current archive"]; [alert addButtonWithTitle:@"Cancel"];
    NSModalResponse response=[alert runModal]; if(response==NSAlertThirdButtonReturn) return;
    NSURL *directory=[self pickDirectory]; if(!directory) return;
    if(response==NSAlertFirstButtonReturn) { if([self switchDirectory:directory]) [self browse:nil]; return; }
    NSError *error=nil; if(![self flush:&error]) { JNError(error); return; }
    JNStore *previous=self.store, *next=[previous copyToDirectory:directory error:&error];
    if(!next) { JNError(error); return; }
    if(_configuration && !JNWrite([next.directory.path dataUsingEncoding:NSUTF8StringEncoding],_configuration,&error)) { JNError(error); return; }
    for(JNNote *note in self.notes.allValues) [note detach]; [self.notes removeAllObjects]; self.store=next;
    if(![previous removeTransferredFiles:next error:&error]) JNError(error);
    [_browser invalidate]; [self restore]; [self browse:nil];
}
- (void)showSettings:(id)sender {
    (void)sender;
    if (!self.store) return;
    if (!_settings) _settings=[[JNSettings alloc] initWithApp:self];
    JNActivate(); [_settings showWindow:nil];
}
- (BOOL)applySyncRoot:(NSURL *)syncRootURL error:(NSError **)error {
    return [self applySyncRoot:syncRootURL detectedExistingRoutes:NULL error:error];
}
- (BOOL)applySyncRoot:(NSURL *)syncRootURL
    detectedExistingRoutes:(BOOL *)outDetected
                     error:(NSError **)error {
    if (![self flush:error]) return NO;
    BOOL detected=NO;
    if (![self.store setSyncRoot:syncRootURL detectedExistingRoutes:&detected error:error]) return NO;
    if (outDetected) *outDetected=detected;
    for (JNNote *note in self.notes.allValues) [note detach];
    [self.notes removeAllObjects];
    [_browser invalidate];
    [self restore];
    [self changed];
    [_settings refresh];
    [self updateWatcher];
    return YES;
}
- (void)didUpdateRoutes {
    NSMutableDictionary<NSString *, JNRecord *> *byID=[NSMutableDictionary dictionaryWithCapacity:self.store.records.count];
    for (JNRecord *rec in self.store.records) {
        byID[rec.identifier]=rec;
    }
    for (JNNote *note in self.notes.allValues) {
        JNRecord *fresh=byID[note.record.identifier];
        if (fresh) {
            [note rebindRecord:fresh];
        } else if (!note.record.persisted) {
            note.record.folderURL=self.store.directory;
        }
    }
    [_browser invalidate];
    [_settings refresh];
    [self updateWatcher];
}
- (void)reload:(id)sender {
    (void)sender; NSError *error=nil;
    if (![self flush:&error]) {
        NSAlert *alert=[NSAlert new]; alert.messageText=@"Reload and discard unsaved edits?";
        alert.informativeText=[error.localizedDescription stringByAppendingString:@"\nCancel to export a Markdown copy from the note menu first."];
        [alert addButtonWithTitle:@"Cancel"]; [alert addButtonWithTitle:@"Discard and reload"];
        if ([alert runModal]!=NSAlertSecondButtonReturn) return;
    }
    /* Close only after the new snapshot has been read successfully. */
    if (![self.store reload:&error]) { JNError(error); return; }
    for (JNNote *note in self.notes.allValues) [note detach];
    [self.notes removeAllObjects]; [_browser invalidate]; [self restore]; [self changed]; [self updateWatcher];
}
- (void)handleExternalFileChanges:(nullable NSSet<NSString *> *)changedPaths {
    if (_quitting || !self.store) return;
    NSError *error = nil;
    JNExternalChangeSet *changes = [self.store reconcileExternalChangesAtPaths:changedPaths
                                                                 isRecordDirty:^BOOL(JNRecord *record) {
        JNNote *note = self.notes[record.identifier];
        return note ? (note.dirty || note.externalConflict) : NO;
    } error:&error];
    if (!changes || !changes.hasChanges) return;

    if (changes.routesChanged) {
        [self updateWatcher];
        [_settings refresh];
    }

    for (JNRecord *rec in changes.updatedRecords) {
        JNNote *note = self.notes[rec.identifier];
        if (note && !note.dirty) {
            [note reloadFromStore:NULL];
        }
    }

    for (JNRecord *rec in changes.removedRecords) {
        JNNote *note = self.notes[rec.identifier];
        if (note && !note.dirty) {
            [note detach];
            [self.notes removeObjectForKey:rec.identifier];
        }
    }

    for (JNRecord *rec in changes.conflictedRecords) {
        JNNote *note = self.notes[rec.identifier];
        if (note) {
            BOOL deleted = [changes.deletedConflictIDs containsObject:rec.identifier];
            [note notifyExternalConflictDeleted:deleted];
        }
    }

    if (changes.routesChanged || changes.addedRecords.count || changes.removedRecords.count || changes.updatedRecords.count > 1) {
        [_browser invalidate];
    } else if (changes.updatedRecords.count == 1) {
        [self changedRecord:changes.updatedRecords.firstObject];
    }
}
- (void)screenChanged:(NSNotification *)notification {
    (void)notification;
    if(_browser.window.visible) [_browser.window setFrame:JNConstrainFrame(_browser.window.frame,(_browser.window.screen ?: NSScreen.mainScreen).visibleFrame) display:YES];
    for (JNNote *note in self.notes.allValues) {
        NSRect frame=note.window.frame; NSScreen *target=NSScreen.mainScreen;
        for(NSScreen *screen in NSScreen.screens) if(NSIntersectsRect(NSMakeRect(frame.origin.x,NSMaxY(frame)-32,frame.size.width,32),screen.visibleFrame)) { target=screen; break; }
        if(target) [note.window setFrame:JNConstrainFrame(frame,target.visibleFrame) display:YES];
    }
}
- (BOOL)applicationShouldHandleReopen:(NSApplication *)app hasVisibleWindows:(BOOL)visible { (void)app; (void)visible; [self browse:nil]; return NO; }
- (void)application:(NSApplication *)application openURLs:(NSArray<NSURL *> *)urls {
    (void)application; if (!urls.count) return;
    if (!_launched) self.initialDirectory=urls.firstObject;
    else [self switchDirectory:urls.firstObject];
}
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)sender {
    (void)sender; NSError *error=nil;
    if (![self flushNonConflicted:&error]) {
        BOOL onlyConflict = NO;
        for (JNNote *note in self.notes.allValues) {
            if (note.externalConflict) { onlyConflict = YES; break; }
        }
        if (!onlyConflict) { JNError(error); return NSTerminateCancel; }
    }
    _quitting=YES; return NSTerminateNow;
}
- (BOOL)createWelcomeNoteIfNeeded {
    if (!self.store) return NO;
    if ([self.store.preferences[@"welcome_created"] isEqual:@"1"]) return NO;

    for (JNRecord *existing in self.store.records) {
        NSString *title = existing.title.length ? existing.title : existing.displayTitle;
        if (title && [title caseInsensitiveCompare:@"Welcome to Jotilla MD"] == NSOrderedSame) {
            existing.settings[@"open"] = @"1";
            existing.settings[@"scroll"] = @"1";
            if (!existing.settings[@"w"]) existing.settings[@"w"] = @"360";
            if (!existing.settings[@"h"]) existing.settings[@"h"] = @"420";
            self.store.preferences[@"welcome_created"] = @"1";
            [self.store saveMetadata:NULL];
            return YES;
        }
    }

    NSString *body =
        @"# Welcome to Jotilla MD\n"
        @"\n"
        @"Your sticky notes are plain **Markdown (.md)** files you own forever.\n"
        @"\n"
        @"## Quick Start (3 steps)\n"
        @"- [ ] **1. Sync across devices:** Open *Sync & Folders* from the menu bar to pick your **Cloud Drive Folder** (Google Drive, OneDrive, or iCloud Drive).\n"
        @"- [ ] **2. Default Inbox:** New notes are saved automatically in your **Default Notes Folder (Jotilla-MD/Inbox)**.\n"
        @"- [ ] **3. Tag Folders:** Link a #tag to any folder in *Sync & Folders*. A **blue cloud** means it syncs everywhere; an **orange icon** means it stays local on this Mac.\n"
        @"\n"
        @"## Try formatting right here\n"
        @"Use **bold**, *italic*, ~~strikethrough~~, or click the **?** button in the top bar anytime to see all keyboard shortcuts.\n";

    JNRecord *record = [self.store newRecord];
    record.title = @"Welcome to Jotilla MD";
    record.settings[@"palette"] = @(_sessionPalette).stringValue;
    record.settings[@"color"] = @"0";
    record.settings[@"open"] = @"1";
    record.settings[@"scroll"] = @"1";
    record.settings[@"w"] = @"360";
    record.settings[@"h"] = @"420";

    NSData *bodyData = [body dataUsingEncoding:NSUTF8StringEncoding];
    NSAttributedString *attr = JNMarkdownToAttributedString(bodyData.bytes, bodyData.length, JNColor(RGB(34, 30, 26)));
    if (![self.store save:record text:attr error:NULL]) return NO;
    self.store.preferences[@"welcome_created"] = @"1";
    [self.store saveMetadata:NULL];
    return YES;
}
- (void)openUpstreamGitHub:(id)sender {
    (void)sender;
    [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@"https://github.com/GarauGarau/Jotilla"]];
}
- (void)closeAbout:(id)sender {
    (void)sender;
    [_aboutWindow orderOut:nil];
}
- (void)showAbout:(id)sender {
    (void)sender;
    if (!_aboutWindow) {
        NSWindow *win = [[NSWindow alloc] initWithContentRect:NSMakeRect(260, 220, 520, 440)
                                                    styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
                                                      backing:NSBackingStoreBuffered
                                                        defer:NO];
        win.appearance = [NSAppearance appearanceNamed:NSAppearanceNameAqua];
        win.title = @"About Jotilla MD";
        win.releasedWhenClosed = NO;

        NSView *content = [[NSView alloc] initWithFrame:win.contentView.bounds];
        content.wantsLayer = YES;
        content.layer.backgroundColor = JNColor(RGB(244, 238, 226)).CGColor;
        win.contentView = content;

        NSImageView *iconView = [[NSImageView alloc] initWithFrame:NSMakeRect(20, 356, 64, 64)];
        iconView.image = NSApp.applicationIconImage;
        iconView.imageScaling = NSImageScaleProportionallyUpOrDown;
        [content addSubview:iconView];

        NSString *ver = [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleShortVersionString"] ?: @"1.10.0";
        NSTextField *titleLabel = [NSTextField labelWithString:[NSString stringWithFormat:@"Jotilla MD  v%@", ver]];
        titleLabel.frame = NSMakeRect(98, 394, 400, 24);
        titleLabel.font = [NSFont boldSystemFontOfSize:18];
        titleLabel.textColor = JNColor(RGB(34, 30, 26));
        [content addSubview:titleLabel];

        NSTextField *subLabel = [NSTextField labelWithString:@"Markdown sticky notes with Cloud Drive sync & tag folders"];
        subLabel.frame = NSMakeRect(98, 372, 400, 18);
        subLabel.font = [NSFont systemFontOfSize:12];
        subLabel.textColor = JNColor(RGB(82, 74, 64));
        [content addSubview:subLabel];

        NSTextField *creditLabel = [NSTextField wrappingLabelWithString:
            @"Open-source (MIT) fork of GarauGarau/Jotilla by Alessio Garau. "
            @"Built with gratitude on top of the original Jotilla architecture."];
        creditLabel.frame = NSMakeRect(98, 336, 400, 32);
        creditLabel.font = [NSFont systemFontOfSize:11];
        creditLabel.textColor = JNColor(RGB(96, 88, 76));
        [content addSubview:creditLabel];

        NSTextField *licHdr = [NSTextField labelWithString:@"MIT License"];
        licHdr.frame = NSMakeRect(20, 310, 480, 16);
        licHdr.font = [NSFont boldSystemFontOfSize:11];
        licHdr.textColor = JNColor(RGB(58, 52, 43));
        [content addSubview:licHdr];

        NSScrollView *scroll = [[NSScrollView alloc] initWithFrame:NSMakeRect(20, 56, 480, 248)];
        scroll.hasVerticalScroller = YES;
        scroll.borderType = NSBezelBorder;

        NSTextView *tv = [[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, 464, 248)];
        tv.editable = NO;
        tv.selectable = YES;
        tv.font = [NSFont monospacedSystemFontOfSize:10.5 weight:NSFontWeightRegular];
        tv.textColor = JNColor(RGB(42, 38, 34));
        tv.backgroundColor = [NSColor whiteColor];
        tv.textContainerInset = NSMakeSize(8, 8);
        tv.string =
            @"MIT License\n\n"
            @"Copyright (c) 2026 Alessio Garau\n\n"
            @"Permission is hereby granted, free of charge, to any person obtaining a copy "
            @"of this software and associated documentation files (the \"Software\"), to deal "
            @"in the Software without restriction, including without limitation the rights "
            @"to use, copy, modify, merge, publish, distribute, sublicense, and/or sell "
            @"copies of the Software, and to permit persons to whom the Software is "
            @"furnished to do so, subject to the following conditions:\n\n"
            @"The above copyright notice and this permission notice shall be included in all "
            @"copies or substantial portions of the Software.\n\n"
            @"THE SOFTWARE IS PROVIDED \"AS IS\", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR "
            @"IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, "
            @"FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE "
            @"AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER "
            @"LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, "
            @"OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE "
            @"SOFTWARE.";
        scroll.documentView = tv;
        [content addSubview:scroll];

        NSButton *upstreamBtn = [NSButton buttonWithTitle:@"Original Jotilla on GitHub" target:self action:@selector(openUpstreamGitHub:)];
        upstreamBtn.frame = NSMakeRect(20, 14, 196, 28);
        [content addSubview:upstreamBtn];

        NSButton *closeBtn = [NSButton buttonWithTitle:@"Close" target:self action:@selector(closeAbout:)];
        closeBtn.frame = NSMakeRect(420, 14, 80, 28);
        closeBtn.keyEquivalent = @"\r";
        [content addSubview:closeBtn];

        [win setFrame:JNConstrainFrame(win.frame, NSScreen.mainScreen.visibleFrame) display:NO];
        _aboutWindow = win;
    }
    JNActivate();
    [_aboutWindow makeKeyAndOrderFront:nil];
}
- (void)applicationWillTerminate:(NSNotification *)notification {
    (void)notification; (void)_quitting;
    [_watcher stop];
    if (_hotkey) UnregisterEventHotKey(_hotkey);
    if (_hotkeyPlus) UnregisterEventHotKey(_hotkeyPlus);
    if (_hotkeyShiftPlus) UnregisterEventHotKey(_hotkeyShiftPlus);
    if (_handler) RemoveEventHandler(_handler);
    [NSNotificationCenter.defaultCenter removeObserver:self];
}
@end
