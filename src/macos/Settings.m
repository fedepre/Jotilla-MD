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

typedef NS_ENUM(NSInteger, JNSettingsRowKind) {
    JNSettingsRowCloudOK = 0,
    JNSettingsRowCloudMissing = 1,
    JNSettingsRowLocalPromotable = 2,
    JNSettingsRowLocalOnly = 3,
    JNSettingsRowSharedTagOnly = 4
};

@interface JNSettingsRow : NSObject
@property(nonatomic) JNSettingsRowKind kind;
@property(nonatomic, copy) NSString *tag;
@property(nonatomic, strong, nullable) JNFolderInfo *folderInfo;
@property(nonatomic, copy, nullable) NSString *promotableRelativePath;
@end

@implementation JNSettingsRow
@end

@implementation JNSettings {
    NSTextField *_syncHeader;
    NSTextField *_inboxHeader;
    NSTextField *_routesHeader;
    NSTextField *_hintLabel;
    NSScrollView *_tableScroll;
    NSArray<JNSettingsRow *> *_rows;
    NSUInteger _promotableCount;
}

@synthesize app = _app, syncRootLabel = _syncRootLabel, defaultInboxLabel = _defaultInboxLabel,
            statusLabel = _statusLabel, tagField = _tagField, routesTable = _routesTable,
            chooseSyncRootButton = _chooseSyncRootButton,
            revealSyncRootButton = _revealSyncRootButton,
            chooseInboxButton = _chooseInboxButton,
            revealInboxButton = _revealInboxButton,
            addRouteButton = _addRouteButton,
            actionButton = _actionButton,
            removeButton = _removeButton,
            revealButton = _revealButton;

- (instancetype)initWithApp:(JNApp *)app {
    NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(220, 200, 660, 515)
                                                   styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable
                                                     backing:NSBackingStoreBuffered
                                                       defer:NO];
    if (!(self = [super initWithWindow:window])) return nil;
    _app = app;
    _rows = @[];
    window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameAqua];
    window.title = @"Sync & Folders";
    window.minSize = NSMakeSize(560, 420);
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

    _actionButton = [NSButton buttonWithTitle:@"Move to Cloud" target:self action:@selector(performRowAction:)];
    [content addSubview:_actionButton];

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

    _statusLabel.frame = NSMakeRect(m, 14, MAX(80, w - 2 * m - 376), 18);
    _actionButton.frame = NSMakeRect(w - m - 368, 10, 136, 28);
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

    NSFileManager *fm = NSFileManager.defaultManager;
    NSMutableArray<JNSettingsRow *> *rows = [NSMutableArray array];
    NSMutableSet<NSString *> *routedTags = [NSMutableSet set];
    NSUInteger promotableCount = 0;

    for (JNFolderInfo *info in (store.configuredRoutes ?: @[])) {
        if (!info.routeTag.length) continue;
        [routedTags addObject:info.routeTag];
        JNSettingsRow *row = [JNSettingsRow new];
        row.tag = info.routeTag;
        row.folderInfo = info;
        if (info.origin == JNRouteOriginShared) {
            BOOL isDir = NO;
            BOOL exists = info.directoryURL && [fm fileExistsAtPath:info.directoryURL.path isDirectory:&isDir] && isDir;
            row.kind = exists ? JNSettingsRowCloudOK : JNSettingsRowCloudMissing;
        } else {
            NSString *relPath = nil;
            if (store.syncRootURL && info.directoryURL &&
                [store classifyFolderURL:info.directoryURL storedPath:&relPath] == JNRouteOriginShared && relPath.length) {
                row.kind = JNSettingsRowLocalPromotable;
                row.promotableRelativePath = relPath;
                ++promotableCount;
            } else {
                row.kind = JNSettingsRowLocalOnly;
            }
        }
        [rows addObject:row];
    }

    for (NSString *tag in (store.sharedTags ?: @[])) {
        if (!tag.length || [routedTags containsObject:tag]) continue;
        JNSettingsRow *row = [JNSettingsRow new];
        row.tag = tag;
        row.kind = JNSettingsRowSharedTagOnly;
        [rows addObject:row];
    }

    _rows = rows;
    _promotableCount = promotableCount;
    [_routesTable reloadData];
    [self updateSelectionButtons];
}

- (void)updateSelectionButtons {
    NSInteger rowIdx = _routesTable.selectedRow;
    BOOL valid = (rowIdx >= 0 && rowIdx < (NSInteger)_rows.count);
    JNSettingsRow *row = valid ? _rows[(NSUInteger)rowIdx] : nil;

    if (row && row.kind == JNSettingsRowLocalPromotable) {
        _actionButton.title = @"Move to Cloud";
        _actionButton.enabled = YES;
    } else if (row && row.kind == JNSettingsRowCloudMissing) {
        _actionButton.title = @"Create Folder";
        _actionButton.enabled = YES;
    } else if (row && row.kind == JNSettingsRowSharedTagOnly) {
        _actionButton.title = @"Assign Folder…";
        _actionButton.enabled = YES;
    } else if (_promotableCount > 0) {
        _actionButton.title = _promotableCount == 1
            ? @"Move 1 to Cloud"
            : [NSString stringWithFormat:@"Move %lu to Cloud", (unsigned long)_promotableCount];
        _actionButton.enabled = YES;
    } else {
        _actionButton.title = @"Move to Cloud";
        _actionButton.enabled = NO;
    }

    BOOL hasRoute = (row != nil && row.folderInfo != nil);
    _removeButton.enabled = hasRoute;
    BOOL hasExistingDir = NO;
    if (hasRoute && row.folderInfo.directoryURL) {
        BOOL isDir = NO;
        hasExistingDir = [NSFileManager.defaultManager fileExistsAtPath:row.folderInfo.directoryURL.path isDirectory:&isDir] && isDir;
    }
    _revealButton.enabled = hasExistingDir;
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

    NSArray<JNFolderInfo *> *promotable = [self.app.store promotableLocalRoutes];
    if (promotable.count > 0) {
        NSMutableArray<NSString *> *tagNames = [NSMutableArray arrayWithCapacity:promotable.count];
        for (JNFolderInfo *info in promotable) {
            if (info.routeTag.length) [tagNames addObject:[@"#" stringByAppendingString:info.routeTag]];
        }
        NSAlert *alert = [NSAlert new];
        alert.messageText = @"Move local routes to Cloud Sync?";
        alert.informativeText = [NSString stringWithFormat:
            @"%lu local folder %@ inside your Cloud Sync folder:\n%@\n\n"
            @"Move %@ to routes.json so your other devices (Mac/Windows) see them automatically?",
            (unsigned long)promotable.count,
            promotable.count == 1 ? @"route is" : @"routes are",
            [tagNames componentsJoinedByString:@", "],
            promotable.count == 1 ? @"it" : @"them"];
        [alert addButtonWithTitle:@"Move to Cloud Sync"];
        [alert addButtonWithTitle:@"Keep Local"];
        if ([alert runModal] == NSAlertFirstButtonReturn) {
            NSUInteger promoted = 0;
            if (![self.app.store promoteLocalRoutesToCloud:nil promotedCount:&promoted error:&error]) {
                JNError(error);
            } else {
                [self.app didUpdateRoutes];
                _statusLabel.stringValue = [NSString stringWithFormat:@"Moved %lu %@ to Cloud Sync (routes.json).",
                    (unsigned long)promoted, promoted == 1 ? @"route" : @"routes"];
                [self refresh];
                return;
            }
        }
    }

    [self refresh];
    if (detected) {
        NSUInteger cloudOK = 0, cloudMissing = 0, tagOnly = 0;
        for (JNSettingsRow *r in _rows) {
            if (r.kind == JNSettingsRowCloudOK) ++cloudOK;
            else if (r.kind == JNSettingsRowCloudMissing) ++cloudMissing;
            else if (r.kind == JNSettingsRowSharedTagOnly) ++tagOnly;
        }
        NSMutableArray<NSString *> *parts = [NSMutableArray array];
        [parts addObject:[NSString stringWithFormat:@"%lu cloud %@", (unsigned long)(cloudOK + cloudMissing), (cloudOK + cloudMissing) == 1 ? @"route" : @"routes"]];
        if (cloudMissing > 0) [parts addObject:[NSString stringWithFormat:@"%lu missing", (unsigned long)cloudMissing]];
        if (tagOnly > 0) [parts addObject:[NSString stringWithFormat:@"%lu tag-only in Inbox", (unsigned long)tagOnly]];
        _statusLabel.stringValue = [NSString stringWithFormat:@"Loaded routes.json: %@.", [parts componentsJoinedByString:@", "]];
    } else {
        _statusLabel.stringValue = @"Sync root configured (Inbox created at Jotilla/Inbox).";
    }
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

- (void)performRowAction:(id)sender {
    (void)sender;
    NSInteger rowIdx = _routesTable.selectedRow;
    JNSettingsRow *row = (rowIdx >= 0 && rowIdx < (NSInteger)_rows.count) ? _rows[(NSUInteger)rowIdx] : nil;

    NSError *error = nil;
    if (row && row.kind == JNSettingsRowLocalPromotable) {
        if (![self.app flush:&error]) { JNError(error); return; }
        NSUInteger promoted = 0;
        if (![self.app.store promoteLocalRoutesToCloud:@[row.tag] promotedCount:&promoted error:&error]) {
            JNError(error);
            return;
        }
        _statusLabel.stringValue = [NSString stringWithFormat:@"Moved #%@ to Cloud Sync (routes.json).", row.tag];
        [self.app didUpdateRoutes];
        [self refresh];
        return;
    }

    if (row && row.kind == JNSettingsRowCloudMissing && row.folderInfo.directoryURL) {
        if (![NSFileManager.defaultManager createDirectoryAtURL:row.folderInfo.directoryURL withIntermediateDirectories:YES attributes:nil error:&error]) {
            JNError(error);
            return;
        }
        if (![self.app.store reload:&error]) { JNError(error); return; }
        _statusLabel.stringValue = [NSString stringWithFormat:@"Created folder for #%@.", row.tag];
        [self.app didUpdateRoutes];
        [self refresh];
        return;
    }

    if (row && row.kind == JNSettingsRowSharedTagOnly) {
        NSOpenPanel *panel = [NSOpenPanel openPanel];
        panel.canChooseDirectories = YES;
        panel.canChooseFiles = NO;
        panel.canCreateDirectories = YES;
        panel.treatsFilePackagesAsDirectories = YES;
        panel.directoryURL = self.app.store.syncRootURL ?: self.app.store.directory;
        panel.message = [NSString stringWithFormat:@"Choose the folder for #%@", row.tag];
        if ([panel runModal] != NSModalResponseOK || !panel.URL) return;
        [self assignTag:row.tag toFolderURL:panel.URL];
        return;
    }

    if (_promotableCount > 0) {
        if (![self.app flush:&error]) { JNError(error); return; }
        NSUInteger promoted = 0;
        if (![self.app.store promoteLocalRoutesToCloud:nil promotedCount:&promoted error:&error]) {
            JNError(error);
            return;
        }
        _statusLabel.stringValue = [NSString stringWithFormat:@"Moved %lu %@ to Cloud Sync (routes.json).",
            (unsigned long)promoted, promoted == 1 ? @"route" : @"routes"];
        [self.app didUpdateRoutes];
        [self refresh];
    }
}

- (void)removeSelectedRoute:(id)sender {
    (void)sender;
    NSInteger rowIdx = _routesTable.selectedRow;
    if (rowIdx < 0 || rowIdx >= (NSInteger)_rows.count) return;
    JNSettingsRow *row = _rows[(NSUInteger)rowIdx];
    JNFolderInfo *info = row.folderInfo;
    if (!info || !info.routeTag.length) return;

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
    NSInteger rowIdx = _routesTable.selectedRow;
    if (rowIdx < 0 || rowIdx >= (NSInteger)_rows.count) return;
    JNFolderInfo *info = _rows[(NSUInteger)rowIdx].folderInfo;
    if (info.directoryURL) {
        [NSWorkspace.sharedWorkspace openURL:info.directoryURL];
    }
}

- (NSInteger)numberOfRowsInTableView:(NSTableView *)tableView {
    (void)tableView;
    return (NSInteger)_rows.count;
}

- (void)tableViewSelectionDidChange:(NSNotification *)notification {
    (void)notification;
    [self updateSelectionButtons];
}

- (NSView *)tableView:(NSTableView *)tableView viewForTableColumn:(NSTableColumn *)tableColumn row:(NSInteger)rowIdx {
    JNSettingsRow *row = _rows[(NSUInteger)rowIdx];
    JNFolderInfo *info = row.folderInfo;
    NSString *ident = tableColumn.identifier;

    if ([ident isEqual:@"origin"]) {
        NSImageView *iv = [tableView makeViewWithIdentifier:@"origin" owner:self];
        if (!iv) {
            iv = [[NSImageView alloc] initWithFrame:NSMakeRect(0, 0, 20, 20)];
            iv.identifier = @"origin";
            iv.imageScaling = NSImageScaleProportionallyDown;
        }
        NSString *symName = @"folder";
        NSString *desc = @"Local folder — not synced";
        NSColor *tint = JNColor(RGB(96, 88, 76));
        if (row.kind == JNSettingsRowCloudOK) {
            symName = @"icloud";
            desc = @"Synced via routes.json";
            tint = [NSColor systemBlueColor];
        } else if (row.kind == JNSettingsRowCloudMissing) {
            symName = @"exclamationmark.icloud";
            desc = @"Cloud route — folder missing on this Mac";
            tint = [NSColor systemOrangeColor];
        } else if (row.kind == JNSettingsRowLocalPromotable) {
            symName = @"icloud.and.arrow.up";
            desc = @"Local route inside Sync Folder — click Move to Cloud to sync";
            tint = [NSColor systemOrangeColor];
        } else if (row.kind == JNSettingsRowSharedTagOnly) {
            symName = @"tag";
            desc = @"Shared tag without folder route — notes use Default Inbox";
            tint = JNColor(RGB(122, 112, 98));
        }
        NSImage *img = [NSImage imageWithSystemSymbolName:symName accessibilityDescription:desc];
        img = [img imageWithSymbolConfiguration:[NSImageSymbolConfiguration configurationWithPointSize:13 weight:NSFontWeightRegular]];
        iv.image = img;
        iv.contentTintColor = tint;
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
        field.stringValue = row.tag.length ? [@"#" stringByAppendingString:row.tag] : @"";
        field.textColor = (row.kind == JNSettingsRowSharedTagOnly) ? JNColor(RGB(110, 100, 86)) : JNColor(RGB(58, 52, 43));
    } else {
        if (row.kind == JNSettingsRowCloudOK) {
            NSString *rel = info.relativePath ?: info.directoryURL.path;
            field.stringValue = info.shadowed ? [rel stringByAppendingString:@" (overridden locally)"] : rel;
            field.textColor = JNColor(RGB(58, 52, 43));
            field.toolTip = info.directoryURL.path;
        } else if (row.kind == JNSettingsRowCloudMissing) {
            NSString *rel = info.relativePath ?: info.directoryURL.path;
            field.stringValue = [rel stringByAppendingString:@" — folder missing on this Mac"];
            field.textColor = [NSColor systemOrangeColor];
            field.toolTip = info.directoryURL.path;
        } else if (row.kind == JNSettingsRowLocalPromotable) {
            NSString *rel = row.promotableRelativePath ?: info.directoryURL.path;
            field.stringValue = [rel stringByAppendingString:@" (Local — inside Sync Folder)"];
            field.textColor = [NSColor systemOrangeColor];
            field.toolTip = info.directoryURL.path;
        } else if (row.kind == JNSettingsRowSharedTagOnly) {
            field.stringValue = @"No folder route — uses Default Inbox";
            field.textColor = JNColor(RGB(110, 100, 86));
            field.toolTip = @"Shared tag from routes.json without a dedicated folder. Select and click Assign Folder… to map it.";
        } else {
            field.stringValue = info.directoryURL.path;
            field.textColor = JNColor(RGB(58, 52, 43));
            field.toolTip = info.directoryURL.path;
        }
    }
    return field;
}
@end
