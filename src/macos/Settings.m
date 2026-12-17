#import "Settings.h"
#import "App.h"
#include "../core/config_routes.h"

@interface JNSettingsContent : NSView
@property(nonatomic, weak) JNSettings *settings;
@end

@implementation JNSettingsContent
- (void)resizeSubviewsWithOldSize:(NSSize)oldSize {
    [super resizeSubviewsWithOldSize:oldSize];
    SEL layoutSel = NSSelectorFromString(@"layoutViews");
    if ([self.settings respondsToSelector:layoutSel]) {
        ((void (*)(id, SEL))[self.settings methodForSelector:layoutSel])(self.settings, layoutSel);
    }
}
- (void)drawRect:(NSRect)dirty {
    [JNColor(RGB(244, 238, 226)) setFill];
    NSRectFill(dirty);
}
@end

@implementation JNSettings {
    NSTextField *_syncHeader;
    NSTextField *_inboxHeader;
    NSTextField *_routesHeader;
    NSTextField *_hintLabel;
    NSScrollView *_tableScroll;
    NSArray<JNFolderInfo *> *_routes;
}

@synthesize app = _app, syncRootLabel = _syncRootLabel, defaultInboxLabel = _defaultInboxLabel,
            statusLabel = _statusLabel, tagField = _tagField, routesTable = _routesTable,
            chooseSyncRootButton = _chooseSyncRootButton,
            revealSyncRootButton = _revealSyncRootButton,
            chooseInboxButton = _chooseInboxButton,
            revealInboxButton = _revealInboxButton,
            addRouteButton = _addRouteButton,
            removeButton = _removeButton,
            revealButton = _revealButton;

- (instancetype)initWithApp:(JNApp *)app {
    NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(220, 200, 620, 505)
                                                   styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable
                                                     backing:NSBackingStoreBuffered
                                                       defer:NO];
    if (!(self = [super initWithWindow:window])) return nil;
    _app = app;
    _routes = @[];
    window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameAqua];
    window.title = @"Sync & Folders";
    window.minSize = NSMakeSize(520, 420);
    window.delegate = self;
    window.releasedWhenClosed = NO;

    JNSettingsContent *content = [[JNSettingsContent alloc] initWithFrame:window.contentView.bounds];
    content.settings = self;
    window.contentView = content;

    _syncHeader = [NSTextField labelWithString:@"Cloud Sync Root (top folder of Google Drive / OneDrive / iCloud — syncs any subfolder inside it)"];
    _syncHeader.font = [NSFont boldSystemFontOfSize:12];
    _syncHeader.textColor = JNColor(RGB(58, 52, 43));
    [content addSubview:_syncHeader];

    _syncRootLabel = [NSTextField labelWithString:@""];
    _syncRootLabel.font = [NSFont systemFontOfSize:12];
    _syncRootLabel.lineBreakMode = NSLineBreakByTruncatingMiddle;
    _syncRootLabel.textColor = NSColor.blackColor;
    [content addSubview:_syncRootLabel];

    _chooseSyncRootButton = [NSButton buttonWithTitle:@"Choose Sync Folder…" target:self action:@selector(chooseSyncRoot:)];
    [content addSubview:_chooseSyncRootButton];

    _revealSyncRootButton = [NSButton buttonWithTitle:@"Reveal" target:self action:@selector(revealSyncRoot:)];
    [content addSubview:_revealSyncRootButton];

    _inboxHeader = [NSTextField labelWithString:@"Default Inbox Folder (where untagged notes are saved)"];
    _inboxHeader.font = [NSFont boldSystemFontOfSize:12];
    _inboxHeader.textColor = JNColor(RGB(58, 52, 43));
    [content addSubview:_inboxHeader];

    _defaultInboxLabel = [NSTextField labelWithString:@""];
    _defaultInboxLabel.font = [NSFont systemFontOfSize:12];
    _defaultInboxLabel.lineBreakMode = NSLineBreakByTruncatingMiddle;
    _defaultInboxLabel.textColor = NSColor.blackColor;
    [content addSubview:_defaultInboxLabel];

    _chooseInboxButton = [NSButton buttonWithTitle:@"Choose Inbox…" target:self action:@selector(chooseDefaultInbox:)];
    [content addSubview:_chooseInboxButton];

    _revealInboxButton = [NSButton buttonWithTitle:@"Reveal" target:self action:@selector(revealDefaultInbox:)];
    [content addSubview:_revealInboxButton];

    _routesHeader = [NSTextField labelWithString:@"Tag-to-Folder Routes"];
    _routesHeader.font = [NSFont boldSystemFontOfSize:12];
    _routesHeader.textColor = JNColor(RGB(58, 52, 43));
    [content addSubview:_routesHeader];

    _hintLabel = [NSTextField labelWithString:@"Inside sync root: synced via routes.json (cloud). Outside sync root: local-only on this Mac."];
    _hintLabel.font = [NSFont systemFontOfSize:11];
    _hintLabel.textColor = JNColor(RGB(96, 88, 76));
    [content addSubview:_hintLabel];

    _tagField = [[NSTextField alloc] initWithFrame:NSZeroRect];
    _tagField.placeholderString = @"Tag (e.g. cliente-a)";
    [_tagField setAccessibilityLabel:@"Route tag"];
    [content addSubview:_tagField];

    _addRouteButton = [NSButton buttonWithTitle:@"Assign Folder…" target:self action:@selector(addRoute:)];
    [content addSubview:_addRouteButton];

    _tableScroll = [[NSScrollView alloc] initWithFrame:NSZeroRect];
    _tableScroll.hasVerticalScroller = YES;
    _tableScroll.borderType = NSBezelBorder;

    _routesTable = [[NSTableView alloc] initWithFrame:NSZeroRect];
    _routesTable.rowHeight = 24;
    _routesTable.delegate = self;
    _routesTable.dataSource = self;
    _routesTable.usesAlternatingRowBackgroundColors = YES;

    NSTableColumn *originCol = [[NSTableColumn alloc] initWithIdentifier:@"origin"];
    originCol.title = @"";
    originCol.width = 28;
    originCol.minWidth = 28;
    originCol.maxWidth = 28;
    [_routesTable addTableColumn:originCol];

    NSTableColumn *tagCol = [[NSTableColumn alloc] initWithIdentifier:@"tag"];
    tagCol.title = @"Tag";
    tagCol.width = 130;
    tagCol.minWidth = 80;
    [_routesTable addTableColumn:tagCol];

    NSTableColumn *pathCol = [[NSTableColumn alloc] initWithIdentifier:@"path"];
    pathCol.title = @"Folder";
    pathCol.width = 400;
    pathCol.minWidth = 180;
    [_routesTable addTableColumn:pathCol];

    _tableScroll.documentView = _routesTable;
    [content addSubview:_tableScroll];

    _statusLabel = [NSTextField labelWithString:@""];
    _statusLabel.font = [NSFont systemFontOfSize:11];
    _statusLabel.lineBreakMode = NSLineBreakByTruncatingTail;
    _statusLabel.textColor = JNColor(RGB(58, 52, 43));
    [content addSubview:_statusLabel];

    _revealButton = [NSButton buttonWithTitle:@"Reveal Folder" target:self action:@selector(revealSelectedRoute:)];
    [content addSubview:_revealButton];

    _removeButton = [NSButton buttonWithTitle:@"Remove Route" target:self action:@selector(removeSelectedRoute:)];
    [content addSubview:_removeButton];

    [self layoutViews];
    [self refresh];
    [window setFrame:JNConstrainFrame(window.frame, NSScreen.mainScreen.visibleFrame) display:NO];
    return self;
}

- (void)layoutViews {
    NSSize size = self.window.contentView.bounds.size;
    CGFloat w = size.width, h = size.height;
    CGFloat m = 16;

    _syncHeader.frame = NSMakeRect(m, h - 34, w - 2 * m, 18);
    _chooseSyncRootButton.frame = NSMakeRect(w - m - 234, h - 66, 156, 26);
    _revealSyncRootButton.frame = NSMakeRect(w - m - 72, h - 66, 72, 26);
    _syncRootLabel.frame = NSMakeRect(m, h - 62, MAX(80, w - 2 * m - 244), 20);

    _inboxHeader.frame = NSMakeRect(m, h - 98, w - 2 * m, 18);
    _chooseInboxButton.frame = NSMakeRect(w - m - 234, h - 130, 156, 26);
    _revealInboxButton.frame = NSMakeRect(w - m - 72, h - 130, 72, 26);
    _defaultInboxLabel.frame = NSMakeRect(m, h - 126, MAX(80, w - 2 * m - 244), 20);

    _routesHeader.frame = NSMakeRect(m, h - 166, w - 2 * m, 18);
    _hintLabel.frame = NSMakeRect(m, h - 186, w - 2 * m, 16);

    _tagField.frame = NSMakeRect(m, h - 220, MAX(140, w - 2 * m - 146), 24);
    _addRouteButton.frame = NSMakeRect(w - m - 136, h - 222, 136, 28);

    _tableScroll.frame = NSMakeRect(m, 48, w - 2 * m, MAX(100, h - 280));
    NSTableColumn *pathCol = [_routesTable tableColumnWithIdentifier:@"path"];
    if (pathCol) pathCol.width = MAX(180, _tableScroll.contentSize.width - 170);

    _statusLabel.frame = NSMakeRect(m, 14, MAX(100, w - 2 * m - 234), 18);
    _revealButton.frame = NSMakeRect(w - m - 226, 10, 108, 28);
    _removeButton.frame = NSMakeRect(w - m - 112, 10, 112, 28);
}

- (void)showWindow:(id)sender {
    [self refresh];
    [super showWindow:sender];
    [self.window makeKeyAndOrderFront:nil];
}

- (BOOL)windowShouldClose:(NSWindow *)sender {
    [sender orderOut:nil];
    return NO;
}

- (void)refresh {
    JNStore *store = self.app.store;
    if (!store) return;

    if (store.syncRootURL) {
        _syncRootLabel.stringValue = store.syncRootURL.path;
        _revealSyncRootButton.enabled = YES;
        _defaultInboxLabel.stringValue = store.defaultRelativeDir ?: @"Jotilla/Inbox";
        _chooseInboxButton.enabled = YES;
        _revealInboxButton.enabled = (store.directory != nil);
        if (!self.statusLabel.stringValue.length) {
            _statusLabel.stringValue = [NSString stringWithFormat:@"Sync root: %@", store.syncRootURL.path];
        }
    } else {
        _syncRootLabel.stringValue = @"Not configured (notes stored in local folder)";
        _revealSyncRootButton.enabled = NO;
        _defaultInboxLabel.stringValue = store.directory.path ?: @"";
        _chooseInboxButton.enabled = NO;
        _revealInboxButton.enabled = (store.directory != nil);
        _statusLabel.stringValue = [NSString stringWithFormat:@"Local archive: %@", store.directory.path];
    }

    _routes = store.configuredRoutes ?: @[];
    [_routesTable reloadData];
    [self updateSelectionButtons];
}

- (void)updateSelectionButtons {
    NSInteger row = _routesTable.selectedRow;
    BOOL valid = (row >= 0 && row < (NSInteger)_routes.count);
    _removeButton.enabled = valid;
    _revealButton.enabled = valid;
}

- (void)chooseSyncRoot:(id)sender {
    (void)sender;
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    panel.canChooseDirectories = YES;
    panel.canChooseFiles = NO;
    panel.canCreateDirectories = YES;
    panel.treatsFilePackagesAsDirectories = YES;
    panel.message = @"Select your Cloud Sync root folder (e.g. Google Drive, OneDrive, or iCloud Drive).";
    if ([panel runModal] != NSModalResponseOK || !panel.URL) return;

    NSError *error = nil;
    BOOL detected = NO;
    if (![self.app applySyncRoot:panel.URL detectedExistingRoutes:&detected error:&error]) {
        JNError(error);
        return;
    }
    _statusLabel.stringValue = detected
        ? @"Detected existing routes.json — loaded shared folders and notes."
        : @"Sync root configured (Inbox created at Jotilla/Inbox).";
    [self refresh];
}

- (void)revealSyncRoot:(id)sender {
    (void)sender;
    if (self.app.store.syncRootURL) {
        [NSWorkspace.sharedWorkspace openURL:self.app.store.syncRootURL];
    }
}

- (void)chooseDefaultInbox:(id)sender {
    (void)sender;
    JNStore *store = self.app.store;
    if (!store.syncRootURL) return;

    NSOpenPanel *panel = [NSOpenPanel openPanel];
    panel.canChooseDirectories = YES;
    panel.canChooseFiles = NO;
    panel.canCreateDirectories = YES;
    panel.treatsFilePackagesAsDirectories = YES;
    panel.directoryURL = store.directory;
    panel.message = @"Choose Default Inbox folder (must be inside your Cloud Sync Root).";
    if ([panel runModal] != NSModalResponseOK || !panel.URL) return;

    NSString *relPath = nil;
    JNRouteOrigin origin = [store classifyFolderURL:panel.URL storedPath:&relPath];
    if (origin != JNRouteOriginShared || !relPath.length) {
        NSAlert *alert = [NSAlert new];
        alert.messageText = @"Folder outside Sync Root";
        alert.informativeText = [NSString stringWithFormat:
            @"Default Inbox must stay inside your Cloud Sync Root:\n%@\n\n"
            @"To put your Inbox elsewhere in your cloud drive, first set Cloud Sync Root to a higher folder (such as your Google Drive, OneDrive, or iCloud Drive root).",
            store.syncRootURL.path];
        [alert runModal];
        return;
    }

    NSError *error = nil;
    if (![self.app flush:&error]) { JNError(error); return; }
    if (![store setDefaultRelativeDirectory:relPath error:&error]) { JNError(error); return; }
    _statusLabel.stringValue = [NSString stringWithFormat:@"Saved Default Inbox -> %@", store.defaultRelativeDir];
    [self.app didUpdateRoutes];
    [self refresh];
}

- (void)revealDefaultInbox:(id)sender {
    (void)sender;
    if (self.app.store.directory) {
        [NSWorkspace.sharedWorkspace openURL:self.app.store.directory];
    }
}

- (void)addRoute:(id)sender {
    (void)sender;
    NSString *tag = [_tagField.stringValue stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    if (!tag.length) {
        tag = JNAsk(@"Tag name for folder route", @"");
        if (!tag) return;
    }
    char *norm = NULL;
    if (cfg_normalize_tag(tag.UTF8String, &norm) != CFG_OK || !norm) {
        free(norm);
        JNError([NSError errorWithDomain:@"Jotilla" code:1 userInfo:@{NSLocalizedDescriptionKey:@"Tags must be 1–63 characters and cannot contain quotes, # or control characters."}]);
        return;
    }
    NSString *normTag = [NSString stringWithUTF8String:norm];
    free(norm);

    NSOpenPanel *panel = [NSOpenPanel openPanel];
    panel.canChooseDirectories = YES;
    panel.canChooseFiles = NO;
    panel.canCreateDirectories = YES;
    panel.treatsFilePackagesAsDirectories = YES;
    panel.message = [NSString stringWithFormat:@"Choose the folder for #%@", normTag];
    if ([panel runModal] != NSModalResponseOK || !panel.URL) return;

    if ([self assignTag:normTag toFolderURL:panel.URL]) {
        _tagField.stringValue = @"";
    }
}

- (BOOL)assignTag:(NSString *)tag toFolderURL:(NSURL *)folderURL {
    char *norm = NULL;
    if (cfg_normalize_tag(tag.UTF8String, &norm) != CFG_OK || !norm) {
        free(norm);
        JNError([NSError errorWithDomain:@"Jotilla" code:1 userInfo:@{NSLocalizedDescriptionKey:@"Invalid tag name."}]);
        return NO;
    }
    NSString *normTag = [NSString stringWithUTF8String:norm];
    free(norm);

    JNStore *store = self.app.store;
    NSString *stored = nil;
    JNRouteOrigin origin = [store classifyFolderURL:folderURL storedPath:&stored];
    if (origin == JNRouteOriginLocal) {
        NSAlert *alert = [NSAlert new];
        alert.messageText = @"Local folder (not synced)";
        if (store.syncRootURL) {
            alert.informativeText = [NSString stringWithFormat:@"Questa cartella è fuori dalla Sync Root configurata:\n%@\n\nVerrà salvata solo su questo Mac in local_config.json.", store.syncRootURL.path];
        } else {
            alert.informativeText = @"Questa cartella è locale e non verrà sincronizzata sugli altri dispositivi.\n\nThis folder is outside your sync root and will be saved only on this Mac in local_config.json.";
        }
        [alert addButtonWithTitle:@"Use Local Folder"];
        [alert addButtonWithTitle:@"Cancel"];
        if ([alert runModal] != NSAlertFirstButtonReturn) return NO;
    }

    NSError *error = nil;
    if (![self.app flush:&error]) {
        JNError(error);
        return NO;
    }

    JNRouteOrigin finalOrigin = JNRouteOriginLocal;
    NSUInteger movedCount = 0;
    if (![store assignTag:normTag toFolderURL:folderURL outOrigin:&finalOrigin movedCount:&movedCount error:&error]) {
        JNError(error);
        return NO;
    }

    NSString *baseStatus = finalOrigin == JNRouteOriginShared
        ? [NSString stringWithFormat:@"Saved shared cloud route #%@ -> %@", normTag, stored ?: folderURL.lastPathComponent]
        : [NSString stringWithFormat:@"Saved local-only route #%@ -> %@", normTag, folderURL.path];
    _statusLabel.stringValue = movedCount > 0
        ? [baseStatus stringByAppendingFormat:@" — moved %lu %@", (unsigned long)movedCount, movedCount == 1 ? @"note" : @"notes"]
        : baseStatus;
    [self.app didUpdateRoutes];
    [self refresh];
    return YES;
}

- (void)removeSelectedRoute:(id)sender {
    (void)sender;
    NSInteger row = _routesTable.selectedRow;
    if (row < 0 || row >= (NSInteger)_routes.count) return;
    JNFolderInfo *info = _routes[(NSUInteger)row];
    if (!info.routeTag.length) return;

    NSError *error = nil;
    if (![self.app flush:&error]) { JNError(error); return; }
    if (![self.app.store removeRouteForTag:info.routeTag origin:info.origin error:&error]) {
        JNError(error);
        return;
    }
    _statusLabel.stringValue = [NSString stringWithFormat:@"Removed route for #%@", info.routeTag];
    [self.app didUpdateRoutes];
    [self refresh];
}

- (void)revealSelectedRoute:(id)sender {
    (void)sender;
    NSInteger row = _routesTable.selectedRow;
    if (row < 0 || row >= (NSInteger)_routes.count) return;
    JNFolderInfo *info = _routes[(NSUInteger)row];
    [NSWorkspace.sharedWorkspace openURL:info.directoryURL];
}

- (NSInteger)numberOfRowsInTableView:(NSTableView *)tableView {
    (void)tableView;
    return (NSInteger)_routes.count;
}

- (void)tableViewSelectionDidChange:(NSNotification *)notification {
    (void)notification;
    [self updateSelectionButtons];
}

- (NSView *)tableView:(NSTableView *)tableView viewForTableColumn:(NSTableColumn *)tableColumn row:(NSInteger)row {
    JNFolderInfo *info = _routes[(NSUInteger)row];
    NSString *ident = tableColumn.identifier;

    if ([ident isEqual:@"origin"]) {
        NSImageView *iv = [tableView makeViewWithIdentifier:@"origin" owner:self];
        if (!iv) {
            iv = [[NSImageView alloc] initWithFrame:NSMakeRect(0, 0, 20, 20)];
            iv.identifier = @"origin";
            iv.imageScaling = NSImageScaleProportionallyDown;
        }
        BOOL isCloud = (info.origin == JNRouteOriginShared);
        NSString *symName = isCloud ? @"icloud" : @"folder";
        NSString *desc = isCloud ? @"Synced via routes.json" : @"Local folder — not synced";
        NSImage *img = [NSImage imageWithSystemSymbolName:symName accessibilityDescription:desc];
        img = [img imageWithSymbolConfiguration:[NSImageSymbolConfiguration configurationWithPointSize:13 weight:NSFontWeightRegular]];
        iv.image = img;
        iv.contentTintColor = isCloud ? [NSColor systemBlueColor] : JNColor(RGB(96, 88, 76));
        iv.toolTip = desc;
        return iv;
    }

    NSTextField *field = [tableView makeViewWithIdentifier:ident owner:self];
    if (!field) {
        field = [NSTextField labelWithString:@""];
        field.identifier = ident;
        field.lineBreakMode = NSLineBreakByTruncatingMiddle;
        field.font = [NSFont systemFontOfSize:12];
        field.textColor = JNColor(RGB(58, 52, 43));
    }

    if ([ident isEqual:@"tag"]) {
        field.stringValue = info.routeTag ? [@"#" stringByAppendingString:info.routeTag] : @"";
    } else {
        if (info.origin == JNRouteOriginShared) {
            NSString *rel = info.relativePath ?: info.directoryURL.path;
            field.stringValue = info.shadowed ? [rel stringByAppendingString:@" (overridden locally)"] : rel;
        } else {
            field.stringValue = info.directoryURL.path;
        }
        field.toolTip = info.directoryURL.path;
    }
    return field;
}
@end
