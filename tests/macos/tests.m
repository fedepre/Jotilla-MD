#import "../../src/macos/App.h"
#import "../../src/macos/Search.h"
#import "../../src/macos/MarkdownBridge.h"
#import "../../src/macos/Watcher.h"
#include <stdio.h>
#include <sys/stat.h>

static unsigned checks;
static void require(BOOL condition, const char *message) {
    ++checks;
    if (!condition) { fprintf(stderr,"FAIL: %s\n",message); exit(1); }
}
static NSAttributedString *rich(NSString *text) {
    return JNMarkdownToAttributedString(text.UTF8String, strlen(text.UTF8String), NSColor.blackColor);
}
static BOOL matches(JNQuery *query, NSURL *file) {
    NSError *error=nil;
    BOOL result=[query matchesFile:file cancelled:^BOOL { return NO; } error:&error];
    require(!error,"streaming search has no I/O or encoding failure"); return result;
}
static void emptyArchives(void) {
    NSURL *root=[[NSURL fileURLWithPath:NSTemporaryDirectory()] URLByAppendingPathComponent:NSUUID.UUID.UUIDString];
    NSError *error=nil; require([NSFileManager.defaultManager createDirectoryAtURL:root withIntermediateDirectories:YES attributes:nil error:&error],"create blank-note fixture");
    NSString *padding=[@"" stringByPaddingToLength:255 withString:@" " startingAtIndex:0];
    NSDictionary *files=@{
        @"empty":@"",
        @"spaces":@" \t\r\n\u00a0\u2003",
        @"bom":@"\uFEFF  \n",
        @"fm-empty":@"---\nid: fm-empty\ntitle: \"  \"\n---\n\n  \n",
        @"title":@"---\nid: title\ntitle: Only title\n---\n",
        @"body":@"Only text",
        @"later":[padding stringByAppendingString:@"🌿"],
        @"long-spaces":[padding stringByAppendingString:@"\u2003\u00a0\n"]
    };
    for(NSString *name in files) require(JNWrite([files[name] dataUsingEncoding:NSUTF8StringEncoding],[root URLByAppendingPathComponent:[name stringByAppendingPathExtension:@"md"]],&error),"write .md note fixture");
    const unsigned char invalid[]={0xf0,0x9f}; require(JNWrite([NSData dataWithBytes:invalid length:sizeof(invalid)],[root URLByAppendingPathComponent:@"invalid.md"],&error),"invalid note remains discoverable");
    JNStore *store=[[JNStore alloc] initWithDirectory:root error:&error]; require(store!=nil,"load archive with blank .md files");
    NSMutableSet *ids=[NSMutableSet set]; for(JNRecord *record in store.records) [ids addObject:record.identifier];
    require([ids isEqual:[NSSet setWithArray:@[@"title",@"body",@"later",@"invalid"]]],"reload excludes blank files and blank frontmatter notes; retains title-only, body-only, split UTF-8 and invalid files");
    require([NSFileManager.defaultManager fileExistsAtPath:[root URLByAppendingPathComponent:@"empty.md"].path],"loading does not delete blank files");
    require([store reload:&error] && store.records.count==4,"blank notes stay excluded after another reload");
    require([NSFileManager.defaultManager removeItemAtURL:root error:&error],"remove blank-note fixture");
}
static void brandingProfiles(void) {
    NSURL *support=[[NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES] URLByAppendingPathComponent:NSUUID.UUID.UUIDString];
    NSURL *current=[support URLByAppendingPathComponent:@"Jotilla" isDirectory:YES];
    NSURL *previous=[support URLByAppendingPathComponent:@"Jotila" isDirectory:YES];
    NSURL *config=[previous URLByAppendingPathComponent:@"archive.path"];
    NSFileManager *files=NSFileManager.defaultManager; NSError *error=nil;
    require([JNProfileRoot(support) isEqual:current],"fresh installations use the new brand's profile");
    require([files createDirectoryAtURL:previous withIntermediateDirectories:YES attributes:nil error:&error],"create previous-brand profile fixture");
    NSData *saved=[@"/Volumes/Disconnected/notes" dataUsingEncoding:NSUTF8StringEncoding];
    require(JNWrite(saved,config,&error),"remember a disconnected archive in the old profile");
    require([JNProfileRoot(support) isEqual:previous] && [[NSData dataWithContentsOfURL:config] isEqual:saved],
            "renaming preserves the existing archive preference even when its drive is disconnected");
    require(![files fileExistsAtPath:current.path],"discovering an old profile does not create a replacement");
    require([files createDirectoryAtURL:current withIntermediateDirectories:YES attributes:nil error:&error],"create explicit new-brand profile");
    require([JNProfileRoot(support) isEqual:current],"an explicit new-brand profile takes priority");
    require([files removeItemAtURL:support error:&error],"remove private branding fixtures");
}
static void markdownBridgeChecks(void) {
    /* Verify boundary-whitespace trimming for inline markers. */
    NSMutableAttributedString *attr = [[NSMutableAttributedString alloc] initWithString:@"word "
        attributes:JNMarkdownAttributes(MD_BLOCK_PARAGRAPH, MD_STYLE_BOLD, NSColor.blackColor)];
    NSString *md = JNAttributedStringToMarkdown(attr);
    require([md isEqual:@"**word** \n"], "boundary whitespace trimmed outside bold markers");

    /* Verify checked checkbox does NOT emit ~~strike~~ unless explicitly styled. */
    const char *cbSrc = "- [x] done\n- [x] ~~explicit~~\n  - [ ] sub\n";
    NSAttributedString *cbAttr = JNMarkdownToAttributedString(cbSrc, strlen(cbSrc), NSColor.blackColor);
    NSString *cbOut = JNAttributedStringToMarkdown(cbAttr);
    require([cbOut isEqual:@"- [x] done\n- [x] ~~explicit~~\n  - [ ] sub\n"], "checkbox round-trip preserves checked without spurious strike");

    /* Verify color mapping. */
    require([JNColorNameForPalette(0, 0) isEqual:@"yellow"] && [JNColorNameForPalette(0, 5) isEqual:@"orange"], "pastel color names");
    require([JNColorNameForPalette(3, 2) isEqual:@"3:2"], "non-pastel palette:color encoding");
    NSInteger p = -1, c = -1;
    require(JNParseColorName(@"PINK", &p, &c) && p == 0 && c == 3, "case-insensitive pastel color parsing");
    require(JNParseColorName(@"3:2", &p, &c) && p == 3 && c == 2, "indexed color parsing");
    require(!JNParseColorName(@"999:0", &p, &c) && !JNParseColorName(@"unknown", &p, &c), "invalid color names rejected");
}
static void routingAndDualConfigChecks(void) {
    NSURL *base=[[NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES] URLByAppendingPathComponent:[@"Jotilla-m4-" stringByAppendingString:NSUUID.UUID.UUIDString] isDirectory:YES];
    NSURL *profileMac1=[base URLByAppendingPathComponent:@"profile-mac1" isDirectory:YES];
    NSURL *profileMac2=[base URLByAppendingPathComponent:@"profile-mac2" isDirectory:YES];
    NSURL *syncRoot=[base URLByAppendingPathComponent:@"CloudDrive" isDirectory:YES];
    NSURL *localOutside=[base URLByAppendingPathComponent:@"LocalOnly" isDirectory:YES];
    NSFileManager *fm=NSFileManager.defaultManager;
    NSError *error=nil;
    require([fm createDirectoryAtURL:profileMac1 withIntermediateDirectories:YES attributes:nil error:&error] &&
            [fm createDirectoryAtURL:profileMac2 withIntermediateDirectories:YES attributes:nil error:&error] &&
            [fm createDirectoryAtURL:syncRoot withIntermediateDirectories:YES attributes:nil error:&error] &&
            [fm createDirectoryAtURL:localOutside withIntermediateDirectories:YES attributes:nil error:&error],"create M4 routing test directories");

    NSURL *cfg1=[profileMac1 URLByAppendingPathComponent:@"local_config.json"];
    NSURL *fallback1=[profileMac1 URLByAppendingPathComponent:@"notes" isDirectory:YES];
    JNStore *store=[[JNStore alloc] initWithLocalConfigURL:cfg1 fallbackDirectory:fallback1 error:&error];
    require(store!=nil,"init store with local_config.json");

    /* First-device sync_root onboarding creates routes.json and Jotilla/Inbox */
    BOOL detected=YES;
    require([store setSyncRoot:syncRoot detectedExistingRoutes:&detected error:&error] && !detected,"first device creates fresh routes.json");
    NSURL *routesFile=[syncRoot URLByAppendingPathComponent:@"Jotilla/routes.json"];
    NSURL *inboxDir=[syncRoot URLByAppendingPathComponent:@"Jotilla/Inbox" isDirectory:YES];
    require([fm fileExistsAtPath:routesFile.path] && [fm fileExistsAtPath:inboxDir.path],"routes.json and default Inbox created");

    /* Classify & assign shared route inside sync_root vs local route outside sync_root */
    NSURL *clientADir=[syncRoot URLByAppendingPathComponent:@"Clienti/ClienteA/_notes" isDirectory:YES];
    NSURL *personalDir=[syncRoot URLByAppendingPathComponent:@"Note/Personale" isDirectory:YES];
    NSString *stored=nil;
    require([store classifyFolderURL:clientADir storedPath:&stored]==JNRouteOriginShared && [stored isEqual:@"Clienti/ClienteA/_notes"],"inside sync_root classified as shared relative path");
    require([store classifyFolderURL:localOutside storedPath:&stored]==JNRouteOriginLocal,"outside sync_root classified as local");

    JNRouteOrigin assignedOrigin=JNRouteOriginDefault;
    require([store assignTag:@"cliente-a" toFolderURL:clientADir outOrigin:&assignedOrigin error:&error] && assignedOrigin==JNRouteOriginShared,"assign shared route #cliente-a");
    require([store assignTag:@"personale" toFolderURL:personalDir outOrigin:&assignedOrigin error:&error] && assignedOrigin==JNRouteOriginShared,"assign shared route #personale");
    require([store assignTag:@"bozze-locali" toFolderURL:localOutside outOrigin:&assignedOrigin error:&error] && assignedOrigin==JNRouteOriginLocal,"assign local route #bozze-locali");

    NSString *routesJSON=[NSString stringWithContentsOfURL:routesFile encoding:NSUTF8StringEncoding error:&error];
    require([routesJSON containsString:@"\"cliente-a\": \"Clienti/ClienteA/_notes\""] && ![routesJSON containsString:@"bozze-locali"],"routes.json stores only relative cloud paths");
    NSString *localJSON=[NSString stringWithContentsOfURL:cfg1 encoding:NSUTF8StringEncoding error:&error];
    require([localJSON containsString:@"bozze-locali"] && ![localJSON containsString:@"\"cliente-a\""],"local_config.json stores sync_root and local_routes");

    /* New note starts in Inbox, then physically moves on tag change, priority local > shared, first mapped tag wins */
    JNRecord *note=[store newRecord];
    note.title=@"Piano Q4";
    require([store save:note text:rich(@"Contenuto iniziale") error:&error],"save untagged note in Inbox");
    NSURL *inboxFile=[inboxDir URLByAppendingPathComponent:note.filename];
    require([fm fileExistsAtPath:inboxFile.path] && note.routeOrigin==JNRouteOriginDefault,"untagged note written to Inbox");

    note.tags=@"cliente-a;personale";
    require([store save:note text:rich(@"Contenuto cliente A") error:&error],"save note after adding #cliente-a;#personale");
    NSURL *clientAFile=[clientADir URLByAppendingPathComponent:note.filename];
    require([fm fileExistsAtPath:clientAFile.path] && ![fm fileExistsAtPath:inboxFile.path],"note physically moved from Inbox to Clienti/ClienteA/_notes (first mapped tag)");

    /* Local override shadows shared route for same tag */
    NSURL *overrideDir=[base URLByAppendingPathComponent:@"OverrideLocal" isDirectory:YES];
    require([store assignTag:@"cliente-a" toFolderURL:overrideDir outOrigin:&assignedOrigin error:&error] && assignedOrigin==JNRouteOriginLocal,"assign local override for #cliente-a");
    note=[store.records filteredArrayUsingPredicate:[NSPredicate predicateWithFormat:@"identifier == %@",note.identifier]].firstObject;
    require(note!=nil,"note still indexed after adding local override");
    require([store save:note text:rich(@"Spostata su override") error:&error],"save triggers move to local override");
    NSURL *overrideFile=[overrideDir URLByAppendingPathComponent:note.filename];
    require([fm fileExistsAtPath:overrideFile.path] && ![fm fileExistsAtPath:clientAFile.path],"local_routes overrides routes.json");

    /* Reorder tags: #personale first moves note to Note/Personale */
    note.tags=@"personale;cliente-a";
    require([store save:note text:rich(@"Spostata su personale") error:&error],"save after reordering tags");
    NSURL *personalFile=[personalDir URLByAppendingPathComponent:note.filename];
    require([fm fileExistsAtPath:personalFile.path] && ![fm fileExistsAtPath:overrideFile.path],"note moved to first mapped tag #personale");

    /* Removing local override restores shared route for #cliente-a */
    require([store removeRouteForTag:@"cliente-a" origin:JNRouteOriginLocal error:&error],"remove local override");
    note=[store.records filteredArrayUsingPredicate:[NSPredicate predicateWithFormat:@"identifier == %@",note.identifier]].firstObject;
    require(note!=nil,"note remains indexed after removing local override");
    note.tags=@"cliente-a;personale";
    require([store save:note text:rich(@"Torna su shared cliente-a") error:&error],"save after removing local override moves to shared #cliente-a");
    require([fm fileExistsAtPath:clientAFile.path] && ![fm fileExistsAtPath:personalFile.path],"shared route restored after local override removal");

    /* Removing mapped tags moves note back to Inbox */
    note.tags=@"senza-rotta";
    require([store save:note text:rich(@"Torna in Inbox") error:&error],"save after removing mapped tags");
    require([fm fileExistsAtPath:[inboxDir URLByAppendingPathComponent:note.filename].path] && ![fm fileExistsAtPath:clientAFile.path],"unmapped note moves back to Inbox");

    /* Filename collision protection on move */
    NSURL *existingInClientA=[clientADir URLByAppendingPathComponent:@"shared-name.md"];
    require(JNWrite([@"---\nid: other-note\ntitle: Esistente\ntags: [cliente-a]\n---\n\nOriginale\n" dataUsingEncoding:NSUTF8StringEncoding],existingInClientA,&error),"write existing file in ClienteA");
    NSURL *externalInbox=[inboxDir URLByAppendingPathComponent:@"shared-name.md"];
    require(JNWrite([@"# Esterna inbox\nCorpo esterno\n" dataUsingEncoding:NSUTF8StringEncoding],externalInbox,&error),"write colliding external file in Inbox");
    require([store reload:&error],"reload detects both notes");
    JNRecord *movingExt=nil;
    for(JNRecord *r in store.records) if([r.folderURL.lastPathComponent isEqual:@"Inbox"] && [r.filename isEqual:@"shared-name.md"]) movingExt=r;
    require(movingExt!=nil,"locate Inbox external note");
    NSAttributedString *extBody=[store read:movingExt error:&error];
    movingExt.tags=@"cliente-a";
    require([store save:movingExt text:extBody error:&error],"save colliding move");
    require(![movingExt.filename isEqual:@"shared-name.md"] && [fm fileExistsAtPath:existingInClientA.path] && [fm fileExistsAtPath:[clientADir URLByAppendingPathComponent:movingExt.filename].path],"collision resolved safely without overwriting existing note");

    /* External .md without frontmatter in routed folder infers route tag and stays in folder on save */
    NSURL *extClientFile=[clientADir URLByAppendingPathComponent:@"ai-brief.md"];
    require(JNWrite([@"# Brief AI\nAnalisi progetto\n" dataUsingEncoding:NSUTF8StringEncoding],extClientFile,&error),"write external .md without frontmatter in routed folder");
    require([store reload:&error],"reload indexes external .md in routed folder");
    JNRecord *aiRec=nil;
    for(JNRecord *r in store.records) if([r.filename isEqual:@"ai-brief.md"]) aiRec=r;
    require(aiRec!=nil && [aiRec.tags isEqual:@"cliente-a"] && aiRec.routeOrigin==JNRouteOriginShared,"external .md in routed folder infers tag #cliente-a");
    NSAttributedString *aiBody=[store read:aiRec error:&error];
    require([store save:aiRec text:aiBody error:&error],"save external .md writes inferred tag into frontmatter");
    require([fm fileExistsAtPath:extClientFile.path],"external .md remains in routed folder after save");

    /* Window state saved in local_config.json with x, y, w, h, open, extras and without palette/color */
    note=[store.records filteredArrayUsingPredicate:[NSPredicate predicateWithFormat:@"identifier == %@",note.identifier]].firstObject;
    note.settings[@"mac_x"]=@"120"; note.settings[@"mac_y"]=@"80"; note.settings[@"mac_width"]=@"360"; note.settings[@"mac_height"]=@"420";
    note.settings[@"open"]=@"1"; note.settings[@"scroll"]=@"1"; note.settings[@"palette"]=@"2"; note.settings[@"color"]=@"3";
    require([store saveMetadata:&error],"save window_state into local_config.json");
    localJSON=[NSString stringWithContentsOfURL:cfg1 encoding:NSUTF8StringEncoding error:&error];
    require([localJSON containsString:@"\"window_state\""] && [localJSON containsString:@"\"open\": true"] && [localJSON containsString:@"\"w\": 360"],"local_config.json serializes window_state");
    require(![localJSON containsString:@"\"palette\""],"palette/color stay in YAML frontmatter, not local_config.json");

    /* Second device onboarding: fresh profile detects routes.json and loads all shared notes */
    store=nil;
    NSURL *cfg2=[profileMac2 URLByAppendingPathComponent:@"local_config.json"];
    NSURL *fallback2=[profileMac2 URLByAppendingPathComponent:@"notes" isDirectory:YES];
    JNStore *store2=[[JNStore alloc] initWithLocalConfigURL:cfg2 fallbackDirectory:fallback2 error:&error];
    require(store2!=nil,"init second device store");
    BOOL detected2=NO;
    require([store2 setSyncRoot:syncRoot detectedExistingRoutes:&detected2 error:&error] && detected2,"second device detects existing routes.json");
    require(store2.records.count>=4 && store2.folders.count>=3,"second device loads all shared folders and notes immediately");

    store2=nil;
    require([fm removeItemAtURL:base error:&error],"remove M4 routing test base directory");
}

static void pumpRunLoop(NSTimeInterval seconds) {
    NSDate *end=[NSDate dateWithTimeIntervalSinceNow:seconds];
    while(end.timeIntervalSinceNow>0) {
        [NSRunLoop.currentRunLoop runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.02]];
    }
}

static void watcherAndSyncConflictChecks(void) {
    NSURL *base=[[NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES] URLByAppendingPathComponent:[@"Jotilla-m5-" stringByAppendingString:NSUUID.UUID.UUIDString] isDirectory:YES];
    NSURL *profile=[base URLByAppendingPathComponent:@"profile" isDirectory:YES];
    NSURL *syncRoot=[base URLByAppendingPathComponent:@"CloudDrive" isDirectory:YES];
    NSURL *clientADir=[syncRoot URLByAppendingPathComponent:@"Clienti/ClienteA/_notes" isDirectory:YES];
    NSURL *clientBDir=[syncRoot URLByAppendingPathComponent:@"Clienti/ClienteB/_notes" isDirectory:YES];
    NSFileManager *fm=NSFileManager.defaultManager;
    NSError *error=nil;
    require([fm createDirectoryAtURL:profile withIntermediateDirectories:YES attributes:nil error:&error] &&
            [fm createDirectoryAtURL:syncRoot withIntermediateDirectories:YES attributes:nil error:&error] &&
            [fm createDirectoryAtURL:clientADir withIntermediateDirectories:YES attributes:nil error:&error] &&
            [fm createDirectoryAtURL:clientBDir withIntermediateDirectories:YES attributes:nil error:&error],"create M5 test directories");

    JNStore *store=[[JNStore alloc] initWithLocalConfigURL:[profile URLByAppendingPathComponent:@"local_config.json"]
                                         fallbackDirectory:[profile URLByAppendingPathComponent:@"notes" isDirectory:YES]
                                                     error:&error];
    require(store!=nil,"init M5 store");
    BOOL detected=NO;
    require([store setSyncRoot:syncRoot detectedExistingRoutes:&detected error:&error],"set M5 syncRoot");
    require([store assignTag:@"cliente-a" toFolderURL:clientADir outOrigin:NULL error:&error],"assign #cliente-a");

    /* 1. Hidden temp file atomic JNWrite leaves no .jotilla-tmp.* files */
    NSURL *inboxDir=[syncRoot URLByAppendingPathComponent:@"Jotilla/Inbox" isDirectory:YES];
    JNRecord *note=[store newRecord];
    note.title=@"Watcher Base";
    require([store save:note text:rich(@"Contenuto base") error:&error],"save base note");
    NSArray<NSURL *> *inboxFiles=[fm contentsOfDirectoryAtURL:inboxDir includingPropertiesForKeys:nil options:0 error:&error];
    for(NSURL *f in inboxFiles) {
        require(![f.lastPathComponent hasPrefix:@".jotilla-tmp"],"no leftover .jotilla-tmp files after JNWrite");
    }

    /* 2. Self-write detection (save, identical-content rewrite with new ino/mtime, tag move, trash) */
    JNExternalChangeSet *cs=[store reconcileExternalChangesAtPaths:nil isRecordDirty:nil error:&error];
    require(cs!=nil && !cs.hasChanges,"reconcile right after own save produces zero changes");

    NSURL *noteURL=[store URLForRecord:note];
    NSData *exactBytes=[NSData dataWithContentsOfURL:noteURL];
    require(JNWrite(exactBytes,noteURL,&error),"rewrite identical bytes with new ino/mtime");
    cs=[store reconcileExternalChangesAtPaths:[NSSet setWithObject:noteURL.path] isRecordDirty:nil error:&error];
    require(cs!=nil && !cs.hasChanges,"identical-content rewrite ignored by self-write hash check");
    require([store save:note text:rich(@"Modifica locale dopo touch") error:&error],"save succeeds after identical-content metadata touch");

    note.tags=@"cliente-a";
    NSURL *oldInboxURL=[inboxDir URLByAppendingPathComponent:note.filename];
    require([store save:note text:rich(@"Spostata in cliente-a") error:&error],"move note via tag");
    NSURL *movedURL=[store URLForRecord:note];
    cs=[store reconcileExternalChangesAtPaths:[NSSet setWithArray:@[oldInboxURL.path,movedURL.path]] isRecordDirty:nil error:&error];
    require(cs!=nil && !cs.hasChanges,"self tag-move ignored by reconcile");

    JNRecord *trashMe=[store newRecord];
    trashMe.title=@"Da cestinare";
    require([store save:trashMe text:rich(@"bye") error:&error],"save note to trash");
    NSURL *trashURL=[store URLForRecord:trashMe];
    require([store remove:trashMe error:&error],"trash note");
    cs=[store reconcileExternalChangesAtPaths:[NSSet setWithObject:trashURL.path] isRecordDirty:nil error:&error];
    require(cs!=nil && !cs.hasChanges,"self trash ignored by reconcile");

    /* 3. External .md creation without frontmatter in routed folder -> addedRecords with inferred tag */
    NSURL *aiFile=[clientADir URLByAppendingPathComponent:@"ai-notes.md"];
    require(JNWrite([@"# Analisi AI\nGenerata da agente\n" dataUsingEncoding:NSUTF8StringEncoding],aiFile,&error),"write external AI .md");
    cs=[store reconcileExternalChangesAtPaths:[NSSet setWithObject:aiFile.path] isRecordDirty:nil error:&error];
    require(cs.addedRecords.count==1,"external .md detected as added");
    JNRecord *aiRec=cs.addedRecords.firstObject;
    require([aiRec.displayTitle isEqual:@"Analisi AI"] && [aiRec.tags isEqual:@"cliente-a"],"external .md infers tag and derived title");

    /* 4. External edit on clean note -> updatedRecords */
    NSUInteger prevRev=aiRec.revision;
    require(JNWrite([@"# Analisi AI\nAggiornata da agente\n" dataUsingEncoding:NSUTF8StringEncoding],aiFile,&error),"external edit on clean note");
    cs=[store reconcileExternalChangesAtPaths:[NSSet setWithObject:aiFile.path] isRecordDirty:^BOOL(JNRecord *r){ (void)r; return NO; } error:&error];
    require(cs.updatedRecords.count==1 && cs.updatedRecords.firstObject==aiRec && aiRec.revision>prevRev,"clean note reports update and bumps revision");
    require([[store read:aiRec error:&error].string containsString:@"Aggiornata da agente"],"clean note reads updated content");

    /* 5. External edit on dirty note -> conflictedRecords, stale save blocked, forceSave / reloadRecord */
    require(JNWrite([@"# Analisi AI\nVersione esterna v2\n" dataUsingEncoding:NSUTF8StringEncoding],aiFile,&error),"external edit on dirty note");
    cs=[store reconcileExternalChangesAtPaths:[NSSet setWithObject:aiFile.path] isRecordDirty:^BOOL(JNRecord *r){ return r==aiRec; } error:&error];
    require(cs.conflictedRecords.count==1 && cs.conflictedRecords.firstObject==aiRec && ![cs.deletedConflictIDs containsObject:aiRec.identifier],"dirty note reports modification conflict");
    require(![store save:aiRec text:rich(@"Bozza locale") error:&error],"stale save blocked while conflict exists"); error=nil;
    require([store forceSave:aiRec text:rich(@"Bozza locale vincente") error:&error],"forceSave overwrites external version");
    require([[NSString stringWithContentsOfURL:aiFile encoding:NSUTF8StringEncoding error:&error] containsString:@"Bozza locale vincente"],"forceSave persisted local content");

    require(JNWrite([@"# Analisi AI\nVersione esterna v3\n" dataUsingEncoding:NSUTF8StringEncoding],aiFile,&error),"external edit v3");
    cs=[store reconcileExternalChangesAtPaths:[NSSet setWithObject:aiFile.path] isRecordDirty:^BOOL(JNRecord *r){ return r==aiRec; } error:&error];
    require(cs.conflictedRecords.count==1,"dirty conflict detected again");
    NSAttributedString *reloaded=[store reloadRecord:aiRec error:&error];
    require([reloaded.string containsString:@"Versione esterna v3"],"reloadRecord loads external content");

    /* 6. External deletion on clean vs dirty note */
    require([fm removeItemAtURL:aiFile error:&error],"delete clean note externally");
    cs=[store reconcileExternalChangesAtPaths:[NSSet setWithObject:aiFile.path] isRecordDirty:^BOOL(JNRecord *r){ (void)r; return NO; } error:&error];
    require(cs.removedRecords.count==1 && ![store.records containsObject:aiRec],"clean external deletion removes record");

    require([fm removeItemAtURL:movedURL error:&error],"delete dirty note externally");
    cs=[store reconcileExternalChangesAtPaths:[NSSet setWithObject:movedURL.path] isRecordDirty:^BOOL(JNRecord *r){ return r==note; } error:&error];
    require(cs.conflictedRecords.count==1 && [cs.deletedConflictIDs containsObject:note.identifier],"dirty external deletion reports deletedConflictID");
    [store discardConflictedDeletedRecord:note];
    require(![store.records containsObject:note],"discardConflictedDeletedRecord removes record");

    /* 7. External routes.json update adding #cliente-b + note */
    NSURL *routesFile=[syncRoot URLByAppendingPathComponent:@"Jotilla/routes.json"];
    NSString *newRoutes=@"{\n  \"default\": \"Jotilla/Inbox\",\n  \"routes\": {\n    \"cliente-a\": \"Clienti/ClienteA/_notes\",\n    \"cliente-b\": \"Clienti/ClienteB/_notes\"\n  }\n}\n";
    require(JNWrite([newRoutes dataUsingEncoding:NSUTF8StringEncoding],routesFile,&error),"update routes.json externally");
    NSURL *bFile=[clientBDir URLByAppendingPathComponent:@"b-note.md"];
    require(JNWrite([@"# Nota Cliente B\nContenuto B\n" dataUsingEncoding:NSUTF8StringEncoding],bFile,&error),"write note in newly added route folder");
    cs=[store reconcileExternalChangesAtPaths:[NSSet setWithObject:routesFile.path] isRecordDirty:nil error:&error];
    require(cs.routesChanged && cs.addedRecords.count==1 && [cs.addedRecords.firstObject.tags isEqual:@"cliente-b"],"external routes.json update indexes new route and note");

    /* 8. Real JNWatcher FSEvents callback ignores .jotilla-tmp.* and fires on .md creation */
    __block NSMutableSet<NSString *> *observed=[NSMutableSet set];
    JNWatcher *watcher=[[JNWatcher alloc] initWithHandler:^(NSSet<NSString *> * _Nullable changedPaths) {
        if (changedPaths) [observed unionSet:changedPaths];
        else [observed addObject:@"*"];
    }];
    watcher.latency=0.05;
    watcher.debounceInterval=0.1;
    [watcher watchDirectories:@[inboxDir,clientADir,clientBDir,routesFile.URLByDeletingLastPathComponent]];
    require(watcher.running,"JNWatcher started");
    pumpRunLoop(0.25);
    [observed removeAllObjects];

    NSURL *hiddenTmp=[clientBDir URLByAppendingPathComponent:@".jotilla-tmp.123456"];
    require([@"tmp" writeToURL:hiddenTmp atomically:NO encoding:NSUTF8StringEncoding error:&error],"write hidden tmp file");
    pumpRunLoop(0.35);
    require(observed.count==0,"JNWatcher ignores .jotilla-tmp.* hidden files");
    [fm removeItemAtURL:hiddenTmp error:NULL];

    NSURL *liveFile=[clientBDir URLByAppendingPathComponent:@"live-fs.md"];
    require(JNWrite([@"# Live FSEvents\nTesto\n" dataUsingEncoding:NSUTF8StringEncoding],liveFile,&error),"write live .md file for FSEvents");
    NSDate *deadline=[NSDate dateWithTimeIntervalSinceNow:4.0];
    while(observed.count==0 && deadline.timeIntervalSinceNow>0) {
        pumpRunLoop(0.05);
    }
    require(observed.count>0,"JNWatcher receives FSEvents notification for new .md file");
    [watcher stop];
    require(!watcher.running,"JNWatcher stops cleanly");

    store=nil;
    require([fm removeItemAtURL:base error:&error],"remove M5 test base directory");
}

int main(void) { @autoreleasepool {
        [NSApplication sharedApplication];
        emptyArchives();
        brandingProfiles();
        markdownBridgeChecks();
        routingAndDualConfigChecks();
        watcherAndSyncConflictChecks();
        NSURL *root=[[NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES] URLByAppendingPathComponent:[@"Jotilla-tests-" stringByAppendingString:NSUUID.UUID.UUIDString] isDirectory:YES];
        NSError *error=nil;
        JNStore *store=[[JNStore alloc] initWithDirectory:root error:&error];
        require(store!=nil,"create isolated archive");
        require([[JNStore alloc] initWithDirectory:root error:&error]==nil,"second writer cannot acquire archive");
        error=nil;
        JNRecord *note=[store newRecord];
        require(note.identifier.length==20 && [note.identifier characterAtIndex:8]=='-' && [note.identifier characterAtIndex:15]=='-',"record ID uses YYYYMMDD-HHMMSS-xxxx format");
        require([note.filename hasSuffix:@".md"],"record filename uses .md extension");
        require([store save:note text:rich(@"   \n") error:&error],"blank fresh note remains ephemeral");
        require(store.records.count==0,"blank note stays out of explorer");
        require(![NSFileManager.defaultManager fileExistsAtPath:[store URLForRecord:note].path],"blank note has no .md file");
        note.title=@" \t\u00a0";
        require([store save:note text:rich(@"\u2003\n") error:&error] && store.records.count==0,"whitespace title and body stay unsaved");
        note.title=@"Caffè 🌿"; note.tags=JNNormalizeTags(@"#Work; CAFÉ; cafe\u0301; work",&error); note.day=20280229;
        require([note.tags isEqual:@"work;café"],"tags are normalized, order-preserved and deduplicated");
        require(JNNormalizeTags(@"bad\"tag",&error)==nil,"invalid tag rejected"); error=nil;
        note.settings[@"palette"]=@"0"; note.settings[@"color"]=@"0";
        [note.yamlExtras addObject:@[@"priority", @"priority: high"]];
        [note.yamlExtras addObject:@[@"meta", @"meta:\n  owner: mario"]];
        NSString *mdBody = @"# Obiettivi\n## Sotto\n### Sezione\n- [ ] fare\n- [x] fatto\n  - [ ] indentato\n**grassetto** *corsivo* ~~barrato~~ <u>sott</u> ***bi***";
        NSAttributedString *text=rich(mdBody);
        require([store save:note text:text error:&error],"save rich markdown note");
        NSString *savedMD=[NSString stringWithContentsOfURL:[store URLForRecord:note] encoding:NSUTF8StringEncoding error:&error];
        require([savedMD hasPrefix:@"---\n"] && [savedMD containsString:@"title: Caffè 🌿\n"] && [savedMD containsString:@"date: 2028-02-29\n"] && [savedMD containsString:@"tags: [work, café]\n"] && [savedMD containsString:@"color: yellow\n"],"YAML frontmatter fields written");
        require([savedMD containsString:@"priority: high\nmeta:\n  owner: mario\n"],"extra YAML keys serialized");
        require([savedMD containsString:@"# Obiettivi\n## Sotto\n### Sezione\n- [ ] fare\n- [x] fatto\n  - [ ] indentato\n"],"Markdown blocks written cleanly without spurious strike");
        require(![NSFileManager.defaultManager fileExistsAtPath:[root URLByAppendingPathComponent:@"notes.ini"].path],"no legacy notes.ini created");
        require(![NSFileManager.defaultManager fileExistsAtPath:[store URLFor:note extension:@"txt"].path],"no legacy .txt created");
        require(![NSFileManager.defaultManager fileExistsAtPath:[store URLFor:note extension:@"rtf"].path],"no legacy .rtf created");

        require([store reload:&error],"reload archive snapshot"); note=store.records.firstObject;
        NSAttributedString *loaded=[store read:note error:&error];
        require([JNAttributedStringToMarkdown(loaded) isEqual:[mdBody stringByAppendingString:@"\n"]],"Markdown body round-trip");
        require([note.title isEqual:@"Caffè 🌿"] && note.day==20280229 && [note.tags isEqual:@"work;café"],"title, leap day and ordered tags survive reload");
        require(note.yamlExtras.count==2 && [note.yamlExtras[1][1] isEqual:@"meta:\n  owner: mario"],"unknown multi-line YAML metadata survives");

        /* Color edit & save with non-pastel palette */
        note.settings[@"palette"]=@"3"; note.settings[@"color"]=@"2";
        require([store save:note text:loaded error:&error],"save non-pastel color");
        savedMD=[NSString stringWithContentsOfURL:[store URLForRecord:note] encoding:NSUTF8StringEncoding error:&error];
        require([savedMD containsString:@"color: \"3:2\"\n"] || [savedMD containsString:@"color: 3:2\n"],"non-pastel color persisted in YAML");
        require([store reload:&error] && [store.records.firstObject.settings[@"palette"] isEqual:@"3"] && [store.records.firstObject.settings[@"color"] isEqual:@"2"],"non-pastel color survives reload");
        note=store.records.firstObject;

        /* External .md file without frontmatter */
        NSURL *externalURL=[root URLByAppendingPathComponent:@"external-note.md"];
        require(JNWrite([@"# Titolo esterno\nTesto **importante**\n" dataUsingEncoding:NSUTF8StringEncoding],externalURL,&error),"write external .md without frontmatter");
        require([store reload:&error],"reload picks up external .md");
        JNRecord *ext=nil; for(JNRecord *r in store.records) if([r.filename isEqual:@"external-note.md"]) ext=r;
        require(ext!=nil && !ext.hasFrontmatter && [ext.displayTitle isEqual:@"Titolo esterno"],"external .md indexed with derived title");
        NSAttributedString *extLoaded=[store read:ext error:&error];
        require([extLoaded.string isEqual:@"Titolo esterno\nTesto importante"],"external .md reads cleanly");
        require([store save:ext text:extLoaded error:&error],"saving external .md writes frontmatter in place");
        require([NSFileManager.defaultManager fileExistsAtPath:externalURL.path],"external filename preserved after save");
        NSString *extSaved=[NSString stringWithContentsOfURL:externalURL encoding:NSUTF8StringEncoding error:&error];
        require([extSaved hasPrefix:@"---\n"] && [extSaved containsString:@"# Titolo esterno\n"],"external .md gains frontmatter on save");

        /* Conflict checks on .md and .jotilla-state.json */
        require(JNWrite([@"external replacement" dataUsingEncoding:NSUTF8StringEncoding],[store URLForRecord:note],&error),"simulate external .md replacement");
        require(![store save:note text:text error:&error],"stale editor cannot overwrite external .md"); error=nil;
        loaded=[store read:note error:&error];
        require([loaded.string isEqual:@"external replacement"],"reload reads external .md content");
        note.title=@"";
        require([store save:note text:rich(@"safe replacement") error:&error],"save after explicit reload");
        NSURL *stateURL=[root URLByAppendingPathComponent:@"local_config.json"];
        require(JNWrite([@"{\"sync_root\":null,\"local_routes\":{},\"window_state\":{},\"app_state\":{\"external\":\"1\"}}" dataUsingEncoding:NSUTF8StringEncoding],stateURL,&error),"simulate external state JSON");
        require(![store saveMetadata:&error],"state conflict does not overwrite outside changes"); error=nil;
        require([store reload:&error],"recover by reloading external state JSON");
        require([store.preferences[@"external"] isEqual:@"1"],"external key remains intact");

        /* Search checks on .md (including frontmatter exclusion & large >512KB streaming boundary) */
        NSURL *search=[root URLByAppendingPathComponent:@"search.md"];
        NSString *fmSearch=@"---\nid: search\ntitle: Piano Café\ntags: [work]\ncolor: yellow\npriority: secret_yaml_token\n---\n\n";
        NSMutableString *large=[NSMutableString stringWithString:fmSearch];
        for (NSUInteger i=0;i<600000;++i) [large appendString:@"x"];
        [large appendString:@"🌿 **release** *plan* fin"];
        require(JNWrite([large dataUsingEncoding:NSUTF8StringEncoding],search,&error),"create >512KB streaming .md fixture");
        JNQuery *query=[[JNQuery alloc] initWithText:@"#work café \"release plan\" 🌿"];
        require([query acceptsTags:@"personal;work"] && ![query acceptsTags:@"personal"],"tag prefilter");
        require(matches(query,search),"accent folding, frontmatter title, and markdown body streaming");
        require(!matches([[JNQuery alloc] initWithText:@"secret_yaml_token"],search) && !matches([[JNQuery alloc] initWithText:@"yellow"],search),"frontmatter metadata excluded from streaming body search");

        NSURL *smallSearch=[root URLByAppendingPathComponent:@"small-search.md"];
        NSString *smallContent=@"---\nid: small\ntitle: Titolo\ncolor: yellow\n---\n\n**release** *plan* café 🌿\n";
        require(JNWrite([smallContent dataUsingEncoding:NSUTF8StringEncoding],smallSearch,&error),"create small .md search fixture");
        require(!matches([[JNQuery alloc] initWithText:@"yellow"],smallSearch),"frontmatter color excluded from fast search");
        require(matches([[JNQuery alloc] initWithText:@"\"release plan\" titolo café"],smallSearch),"fast search matches title and formatted markdown body");
        require(!matches([[JNQuery alloc] initWithText:@"missing"],smallSearch),"missing term");
        require(![[JNQuery alloc] initWithText:@"\"unclosed"],"unclosed phrase rejected");
        JNQuery *tagOnly=[[JNQuery alloc] initWithText:@"-#"];
        require([tagOnly acceptsTags:@""] && ![tagOnly acceptsTags:@"work"],"untagged filter");
        require(matches(tagOnly,[root URLByAppendingPathComponent:@"absent.md"]),"tag-only query reads no .md");
        require(![query matchesFile:search cancelled:^BOOL { return YES; } error:&error],"search cancellation");
        NSURL *bad=[root URLByAppendingPathComponent:@"invalid.md"];
        unsigned char invalid[]={0xf0,0x9f};
        require(JNWrite([NSData dataWithBytes:invalid length:sizeof(invalid)],bad,&error),"invalid UTF-8 fixture");
        require(![query matchesFile:bad cancelled:^BOOL { return NO; } error:&error] && error!=nil,"truncated UTF-8 reports failure");
        require([error.domain isEqual:NSCocoaErrorDomain] && error.code==NSFileReadInapplicableStringEncodingError &&
            [error.userInfo[NSFilePathErrorKey] isEqual:bad.path],"encoding error survives search"); error=nil;

        NSString *excerpt=nil;
        require([[[JNQuery alloc] initWithText:@"release"] terms].count==1,"parsed search terms available for highlighting");
        require([[[JNQuery alloc] initWithText:@"release"] matchesFile:search cancelled:^BOOL{return NO;} excerpt:&excerpt error:&error] && [excerpt containsString:@"release"],"bounded search excerpt includes match across chunk boundary");
        require(excerpt.length<400,"search excerpt stays bounded");

        NSURL *moved=[root.URLByDeletingLastPathComponent URLByAppendingPathComponent:[@"Jotilla-moved-" stringByAppendingString:NSUUID.UUID.UUIDString]];
        JNStore *copy=[store copyToDirectory:moved error:&error]; require(copy!=nil,"copy archive into locked empty folder");
        require([NSFileManager.defaultManager contentsEqualAtPath:stateURL.path andPath:[moved URLByAppendingPathComponent:@"local_config.json"].path],"migration preserves local_config.json bytes");
        require([NSFileManager.defaultManager contentsEqualAtPath:smallSearch.path andPath:[moved URLByAppendingPathComponent:@"small-search.md"].path],"migration preserves .md bytes");
        require([store copyToDirectory:[root URLByAppendingPathComponent:@"child"] error:&error]==nil,"migration rejects nested destination"); error=nil;
        require([store copyToDirectory:root.URLByDeletingLastPathComponent error:&error]==nil,"migration rejects parent destination"); error=nil;
        require([store copyToDirectory:moved error:&error]==nil,"migration rejects destination in use"); error=nil;
        require([store removeTransferredFiles:copy error:&error],"verified originals are removed after switching");
        require(![NSFileManager.defaultManager fileExistsAtPath:smallSearch.path] && [NSFileManager.defaultManager fileExistsAtPath:[moved URLByAppendingPathComponent:@"small-search.md"].path],"migration leaves authoritative files at destination");
        store=copy;
        JNRecord *erasable=[store newRecord]; require([store save:erasable text:rich(@"temporary") error:&error],"create note for clear and undo");
        require([store save:erasable text:rich(@"") error:&error],"clearing saved note removes it from archive");
        require(![store.records containsObject:erasable],"cleared note absent from explorer snapshot");
        require([store save:erasable text:rich(@"restored by undo") error:&error],"undo after clear can save same identifier again");
        require([[store read:erasable error:&error].string isEqual:@"restored by undo"],"restored note round trip");
        require([NSFileManager.defaultManager removeItemAtURL:moved error:&error],"remove migration test directory");
        store=[[JNStore alloc] initWithDirectory:root error:&error]; require(store!=nil,"original directory reusable after migration");

        unsigned date=20000101;
        for (unsigned i=0;i<146097;++i) { require(date_valid(date),"Gregorian cycle valid"); require(date_weekday(date)>=0 && date_weekday(date)<7,"weekday range"); date=date_shift(date,1); }
        require(date==24000101,"Gregorian 400-year cycle");
        for (int p=0;p<PALETTE_COUNT;++p) { require(PALETTE_SIZES[p]>=1 && PALETTE_SIZES[p]<=COLOR_COUNT,"palette bounds"); require(PALETTE_NAMES[p]!=NULL,"palette names"); }
        require(GetRValue(PALETTES[0][0])==255 && GetGValue(PALETTES[0][0])==238 && GetBValue(PALETTES[0][0])==151,"shared RGB byte order");

        JNApp *app=[JNApp new]; app.store=store;
        JNRecord *fresh=[store newRecord];
        JNNote *window=[[JNNote alloc] initWithRecord:fresh app:app fresh:YES error:&error];
        require(window!=nil && window.window.canBecomeKeyWindow,"native note accepts keyboard focus");
        require(window.window.level==NSFloatingWindowLevel,"note floats");
        CGFloat height=window.window.frame.size.height; [window fold:nil];
        require(window.window.frame.size.height==32,"folded title bar height"); [window fold:nil];
        require(fabs(window.window.frame.size.height-height)<1,"expand restores height");
        require([window flush:&error],"empty note layout does not create archive content");
        [window.window orderOut:nil]; window=nil; app=nil; store=nil;
        require([NSFileManager.defaultManager removeItemAtURL:root error:&error],"remove isolated test directory");
        printf("PASS: %u checks (Markdown storage, YAML frontmatter, conflicts, search, Gregorian dates, palettes, native note).\n",checks);
    }
    return 0;
}
