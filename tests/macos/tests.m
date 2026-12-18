#import "../../src/macos/App.h"
#import "../../src/macos/Search.h"
#import "../../src/macos/MarkdownBridge.h"
#import "../../src/macos/Watcher.h"
#include <stdio.h>
#include <sys/stat.h>

@interface JNBrowser (SidebarTests)
- (void)sidebarMode:(id)sender;
- (void)updateSidebarHoverRow:(NSInteger)row immediate:(BOOL)immediate;
- (void)hideSidebarTooltip;
@end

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
    NSURL *current=[support URLByAppendingPathComponent:@"Jotilla-MD" isDirectory:YES];
    NSURL *prevJotilla=[support URLByAppendingPathComponent:@"Jotilla" isDirectory:YES];
    NSURL *olderJotila=[support URLByAppendingPathComponent:@"Jotila" isDirectory:YES];
    NSURL *config=[olderJotila URLByAppendingPathComponent:@"archive.path"];
    NSFileManager *files=NSFileManager.defaultManager; NSError *error=nil;
    require([JNProfileRoot(support) isEqual:current],"fresh installations use the new brand's profile");
    require([files createDirectoryAtURL:olderJotila withIntermediateDirectories:YES attributes:nil error:&error],"create older-brand profile fixture");
    NSData *saved=[@"/Volumes/Disconnected/notes" dataUsingEncoding:NSUTF8StringEncoding];
    require(JNWrite(saved,config,&error),"remember a disconnected archive in the old profile");
    require([JNProfileRoot(support) isEqual:olderJotila] && [[NSData dataWithContentsOfURL:config] isEqual:saved],
            "renaming preserves the existing archive preference even when its drive is disconnected");
    require(![files fileExistsAtPath:current.path],"discovering an old profile does not create a replacement");
    require([files createDirectoryAtURL:prevJotilla withIntermediateDirectories:YES attributes:nil error:&error],"create previous Jotilla profile");
    require([JNProfileRoot(support) isEqual:prevJotilla],"Jotilla profile takes priority over Jotila");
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

    /* Verify nested <u> + * + ** round-trip preserves clean rendered text & styles */
    const char *interSrc = "- [ ] *<u>**in nomi dei file che genera hanno la data e va bene, possiamo** inserisce **anche il titolo della nota?**</u>*\n";
    NSAttributedString *interAttr = JNMarkdownToAttributedString(interSrc, strlen(interSrc), NSColor.blackColor);
    require(![interAttr.string containsString:@"<u>"] && ![interAttr.string containsString:@"</u>"] && ![interAttr.string containsString:@"*"],
            "nested italic+underline+bold leaves no raw markup markers");
    NSRange boldPart1 = [interAttr.string rangeOfString:@"possiamo"];
    NSRange midPart = [interAttr.string rangeOfString:@"inserisce"];
    NSRange boldPart2 = [interAttr.string rangeOfString:@"nota?"];
    require(boldPart1.location != NSNotFound && midPart.location != NSNotFound && boldPart2.location != NSNotFound, "rendered text preserves all words");
    require([interAttr.string rangeOfString:@"possiamo inserisce"].location != NSNotFound, "spaces preserved between bold and non-bold spans");
    uint8_t st1 = [(interAttr ? [interAttr attribute:JNInlineStyleAttributeName atIndex:boldPart1.location effectiveRange:NULL] : @0) unsignedCharValue];
    uint8_t stMid = [(interAttr ? [interAttr attribute:JNInlineStyleAttributeName atIndex:midPart.location effectiveRange:NULL] : @0) unsignedCharValue];
    uint8_t st2 = [(interAttr ? [interAttr attribute:JNInlineStyleAttributeName atIndex:boldPart2.location effectiveRange:NULL] : @0) unsignedCharValue];
    require(st1 == (MD_STYLE_BOLD | MD_STYLE_ITALIC | MD_STYLE_UNDERLINE), "first part is bold+italic+underline");
    require(stMid == (MD_STYLE_ITALIC | MD_STYLE_UNDERLINE), "middle part is italic+underline only");
    require(st2 == (MD_STYLE_BOLD | MD_STYLE_ITALIC | MD_STYLE_UNDERLINE), "last part is bold+italic+underline");
    NSAttributedString *interRT = JNMarkdownToAttributedString(JNAttributedStringToMarkdown(interAttr).UTF8String,
                                                               strlen(JNAttributedStringToMarkdown(interAttr).UTF8String),
                                                               NSColor.blackColor);
    require([interRT.string isEqualToString:interAttr.string], "nested italic+underline+bold attributed string survives serialize+reparse");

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

    /* First-device sync_root onboarding creates Jotilla-MD/routes.json and Jotilla-MD/Inbox */
    BOOL detected=YES;
    require([store setSyncRoot:syncRoot detectedExistingRoutes:&detected error:&error] && !detected,"first device creates fresh routes.json");
    NSURL *routesFile=[syncRoot URLByAppendingPathComponent:@"Jotilla-MD/routes.json"];
    NSURL *inboxDir=[syncRoot URLByAppendingPathComponent:@"Jotilla-MD/Inbox" isDirectory:YES];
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

    /* Existing note tagged #jotilla-fork before route creation relocates immediately when route is assigned */
    JNRecord *preTagged=[store newRecord];
    preTagged.title=@"Bug jotilla-fork";
    preTagged.tags=@"jotilla-fork";
    require([store save:preTagged text:rich(@"Nota già taggata prima della rotta") error:&error],"save pre-tagged note in Inbox");
    NSURL *preTaggedInbox=[inboxDir URLByAppendingPathComponent:preTagged.filename];
    require([fm fileExistsAtPath:preTaggedInbox.path] && preTagged.routeOrigin==JNRouteOriginDefault,"pre-tagged note starts in Inbox");

    NSURL *jotillaDir=[syncRoot URLByAppendingPathComponent:@"Progetti/JotillaFork" isDirectory:YES];
    NSUInteger movedCount=0;
    require([store assignTag:@"jotilla-fork" toFolderURL:jotillaDir outOrigin:&assignedOrigin movedCount:&movedCount error:&error] && assignedOrigin==JNRouteOriginShared,"assign #jotilla-fork route");
    require(movedCount==1,"assignTag reports 1 relocated note");
    JNRecord *relocatedPre=nil;
    for(JNRecord *r in store.records) if([r.identifier isEqual:preTagged.identifier]) relocatedPre=r;
    require(relocatedPre!=nil && relocatedPre.routeOrigin==JNRouteOriginShared && [relocatedPre.folderURL.lastPathComponent isEqual:@"JotillaFork"],"relocated record points to JotillaFork");
    require([fm fileExistsAtPath:[jotillaDir URLByAppendingPathComponent:relocatedPre.filename].path] && ![fm fileExistsAtPath:preTaggedInbox.path],"pre-tagged note physically moved to JotillaFork");

    /* Collision-safe relocation when destination already contains a file with the same name */
    NSURL *collideDir=[syncRoot URLByAppendingPathComponent:@"Progetti/CollideTarget" isDirectory:YES];
    require([fm createDirectoryAtURL:collideDir withIntermediateDirectories:YES attributes:nil error:&error],"create collision target folder");
    NSURL *existingTarget=[collideDir URLByAppendingPathComponent:@"same-file.md"];
    require(JNWrite([@"---\nid: target-existing\ntitle: Target\ntags: [collide-tag]\n---\n\nEsistente\n" dataUsingEncoding:NSUTF8StringEncoding],existingTarget,&error),"write existing file in collision target");
    NSURL *inboxCollider=[inboxDir URLByAppendingPathComponent:@"same-file.md"];
    require(JNWrite([@"---\nid: inbox-moving\ntitle: Moving\ntags: [collide-tag]\n---\n\nIn arrivo\n" dataUsingEncoding:NSUTF8StringEncoding],inboxCollider,&error),"write colliding file in Inbox");
    require([store reload:&error],"reload detects colliding Inbox note");
    NSUInteger collideMoved=0;
    require([store assignTag:@"collide-tag" toFolderURL:collideDir outOrigin:NULL movedCount:&collideMoved error:&error] && collideMoved==1,"assign #collide-tag relocates colliding note");
    JNRecord *movedCollider=nil;
    for(JNRecord *r in store.records) if([r.identifier isEqual:@"inbox-moving"]) movedCollider=r;
    require(movedCollider!=nil && ![movedCollider.filename isEqual:@"same-file.md"] && [fm fileExistsAtPath:existingTarget.path] && [fm fileExistsAtPath:[collideDir URLByAppendingPathComponent:movedCollider.filename].path] && ![fm fileExistsAtPath:inboxCollider.path],"collision-safe relocation preserves both notes");

    /* Second device onboarding: fresh profile detects routes.json and loads all shared notes */
    store=nil;
    NSURL *cfg2=[profileMac2 URLByAppendingPathComponent:@"local_config.json"];
    NSURL *fallback2=[profileMac2 URLByAppendingPathComponent:@"notes" isDirectory:YES];
    JNStore *store2=[[JNStore alloc] initWithLocalConfigURL:cfg2 fallbackDirectory:fallback2 error:&error];
    require(store2!=nil,"init second device store");
    BOOL detected2=NO;
    require([store2 setSyncRoot:syncRoot detectedExistingRoutes:&detected2 error:&error] && detected2,"second device detects existing routes.json");
    require(store2.records.count>=7 && store2.folders.count>=5,"second device loads all shared folders and notes immediately");

    /* Local routes inside a newly widened sync_root are detected as promotable and promoted cleanly to routes.json */
    NSURL *dtsDir=[syncRoot URLByAppendingPathComponent:@"Progetti/DTS/07_NOTES" isDirectory:YES];
    require([fm createDirectoryAtURL:dtsDir withIntermediateDirectories:YES attributes:nil error:&error],"create promotable DTS folder");
    NSURL *cfg3=[base URLByAppendingPathComponent:@"profile-mac3/local_config.json"];
    NSURL *fallback3=[base URLByAppendingPathComponent:@"profile-mac3/notes" isDirectory:YES];
    require([fm createDirectoryAtURL:cfg3.URLByDeletingLastPathComponent withIntermediateDirectories:YES attributes:nil error:&error],"create mac3 profile");
    JNStore *store3=[[JNStore alloc] initWithLocalConfigURL:cfg3 fallbackDirectory:fallback3 error:&error];
    require(store3!=nil,"init store3 without sync_root");
    JNRouteOrigin preSyncOrigin=JNRouteOriginShared;
    require([store3 assignTag:@"dts" toFolderURL:dtsDir outOrigin:&preSyncOrigin error:&error] && preSyncOrigin==JNRouteOriginLocal,"route created before sync_root is local");
    require([store3 assignTag:@"outside-only" toFolderURL:localOutside outOrigin:&preSyncOrigin error:&error] && preSyncOrigin==JNRouteOriginLocal,"outside route is local");
    BOOL detected3=NO;
    require([store3 setSyncRoot:syncRoot detectedExistingRoutes:&detected3 error:&error] && detected3,"store3 adopts syncRoot");
    NSArray<JNFolderInfo *> *promotable=[store3 promotableLocalRoutes];
    require(promotable.count==1 && [promotable.firstObject.routeTag isEqual:@"dts"] && [promotable.firstObject.relativePath isEqual:@"Progetti/DTS/07_NOTES"],"only local route inside sync_root is promotable");
    NSUInteger promotedCount=0;
    require([store3 promoteLocalRoutesToCloud:nil promotedCount:&promotedCount error:&error] && promotedCount==1,"promoteLocalRoutesToCloud moves #dts to routes.json");
    require([store3 promotableLocalRoutes].count==0,"no promotable local routes left after promotion");
    NSString *updatedRoutes=[NSString stringWithContentsOfURL:routesFile encoding:NSUTF8StringEncoding error:&error];
    require([updatedRoutes containsString:@"\"dts\": \"Progetti/DTS/07_NOTES\""],"promoted #dts written to shared routes.json");
    NSString *updatedLocal3=[NSString stringWithContentsOfURL:cfg3 encoding:NSUTF8StringEncoding error:&error];
    require(![updatedLocal3 containsString:@"\"dts\""] && [updatedLocal3 containsString:@"\"outside-only\""],"promoted #dts removed from local_routes while outside route stays local");
    store3=nil;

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
    NSURL *inboxDir=[syncRoot URLByAppendingPathComponent:@"Jotilla-MD/Inbox" isDirectory:YES];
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
    NSURL *routesFile=[syncRoot URLByAppendingPathComponent:@"Jotilla-MD/routes.json"];
    NSString *newRoutes=@"{\n  \"default\": \"Jotilla-MD/Inbox\",\n  \"routes\": {\n    \"cliente-a\": \"Clienti/ClienteA/_notes\",\n    \"cliente-b\": \"Clienti/ClienteB/_notes\"\n  }\n}\n";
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

static void titleFilenameChecks(void) {
    NSURL *root = [[NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES] URLByAppendingPathComponent:[@"Jotilla-fn-" stringByAppendingString:NSUUID.UUID.UUIDString] isDirectory:YES];
    NSFileManager *fm = NSFileManager.defaultManager;
    NSError *error = nil;
    JNStore *store = [[JNStore alloc] initWithDirectory:root error:&error];
    require(store != nil, "init title-filename test store");

    /* 1. Frontmatter title -> YYYYMMDD - Title.md */
    JNRecord *r1 = [store newRecord];
    NSString *d1 = [r1.identifier substringToIndex:8];
    r1.title = @"Piano Q4";
    require([store save:r1 text:rich(@"Contenuto piano") error:&error], "save note with frontmatter title");
    NSString *expected1 = [NSString stringWithFormat:@"%@ - Piano Q4.md", d1];
    require([r1.filename isEqualToString:expected1], "frontmatter title produces YYYYMMDD - Title.md filename");
    require([fm fileExistsAtPath:[root URLByAppendingPathComponent:expected1].path], "YYYYMMDD - Title.md written on disk");
    NSString *saved1 = [NSString stringWithContentsOfURL:[store URLForRecord:r1] encoding:NSUTF8StringEncoding error:&error];
    require([saved1 containsString:[NSString stringWithFormat:@"id: %@\n", r1.identifier]], "YAML frontmatter preserves id");

    /* 2. H1 heading without frontmatter title -> YYYYMMDD - H1.md */
    JNRecord *r2 = [store newRecord];
    NSString *d2 = [r2.identifier substringToIndex:8];
    require([store save:r2 text:rich(@"# Task bugfix\nDettagli") error:&error], "save note with H1 heading");
    NSString *expected2 = [NSString stringWithFormat:@"%@ - Task bugfix.md", d2];
    require([r2.filename isEqualToString:expected2], "H1 heading produces YYYYMMDD - H1.md filename");

    /* 3. Untitled -> <id>.md, then adding # H1 renames & deletes old file, changing H1 renames again without external conflict */
    JNRecord *r3 = [store newRecord];
    NSString *d3 = [r3.identifier substringToIndex:8];
    require([store save:r3 text:rich(@"Solo corpo senza titolo") error:&error], "save untitled note");
    require([r3.filename isEqualToString:[r3.identifier stringByAppendingPathExtension:@"md"]], "untitled note uses <id>.md");
    NSURL *url3a = [store URLForRecord:r3];
    require([store save:r3 text:rich(@"# Lista spesa\nLatte") error:&error], "add H1 heading to untitled note");
    NSString *expected3b = [NSString stringWithFormat:@"%@ - Lista spesa.md", d3];
    NSURL *url3b = [root URLByAppendingPathComponent:expected3b];
    require([r3.filename isEqualToString:expected3b] && [fm fileExistsAtPath:url3b.path] && ![fm fileExistsAtPath:url3a.path], "adding H1 renames file and removes old <id>.md");
    require([store save:r3 text:rich(@"# Lista spesa settimanale\nLatte") error:&error], "edit H1 heading");
    NSString *expected3c = [NSString stringWithFormat:@"%@ - Lista spesa settimanale.md", d3];
    NSURL *url3c = [root URLByAppendingPathComponent:expected3c];
    require([r3.filename isEqualToString:expected3c] && [fm fileExistsAtPath:url3c.path] && ![fm fileExistsAtPath:url3b.path], "editing H1 renames file cleanly");
    JNExternalChangeSet *cs = [store reconcileExternalChangesAtPaths:[NSSet setWithArray:@[url3b.path, url3c.path]] isRecordDirty:nil error:&error];
    require(cs != nil && !cs.hasChanges, "reconcile ignores self title-driven rename");

    /* 4. Case-only rename on APFS preserves file and content */
    r3.title = @"lista spesa settimanale";
    require([store save:r3 text:rich(@"Contenuto case-only") error:&error], "save lowercase title");
    NSString *lowerName = [NSString stringWithFormat:@"%@ - lista spesa settimanale.md", d3];
    require([r3.filename isEqualToString:lowerName], "case-only rename updates filename to lowercase");
    r3.title = @"Lista Spesa Settimanale";
    require([store save:r3 text:rich(@"Contenuto case-only") error:&error], "save TitleCase rename");
    NSString *upperName = [NSString stringWithFormat:@"%@ - Lista Spesa Settimanale.md", d3];
    NSURL *upperURL = [root URLByAppendingPathComponent:upperName];
    require([r3.filename isEqualToString:upperName] && [fm fileExistsAtPath:upperURL.path], "case-only rename keeps file on disk");
    require([[NSString stringWithContentsOfURL:upperURL encoding:NSUTF8StringEncoding error:&error] containsString:@"Contenuto case-only"], "case-only rename preserves file content");

    /* 5. Clearing title falls back to <id>.md */
    r3.title = @"";
    require([store save:r3 text:rich(@"Testo senza titolo") error:&error], "clear title");
    require([r3.filename isEqualToString:[r3.identifier stringByAppendingPathExtension:@"md"]] && ![fm fileExistsAtPath:upperURL.path], "clearing title falls back to <id>.md");

    /* 6. Special chars, slash, emoji, and >80-char truncation */
    JNRecord *r4 = [store newRecord];
    NSString *d4 = [r4.identifier substringToIndex:8];
    r4.title = @"Q3/Q4: Caffè 🌿 *draft*?";
    require([store save:r4 text:rich(@"Note") error:&error], "save note with special chars in title");
    require([r4.filename hasPrefix:[NSString stringWithFormat:@"%@ - ", d4]] &&
            [r4.filename containsString:@"Q3-Q4"] &&
            [r4.filename containsString:@"Caffè 🌿"] &&
            ![r4.filename containsString:@"*"] &&
            ![r4.filename containsString:@"?"], "slash and illegal chars sanitized while keeping YYYYMMDD prefix and UTF-8 emoji");

    JNRecord *r5 = [store newRecord];
    NSString *d5 = [r5.identifier substringToIndex:8];
    NSMutableString *longTitle = [@"Titolo molto lungo " mutableCopy];
    while (longTitle.length < 95) [longTitle appendString:@"abc🌿"];
    r5.title = longTitle;
    require([store save:r5 text:rich(@"Long") error:&error], "save note with >80 char + emoji title");
    NSString *stem5 = r5.filename.stringByDeletingPathExtension;
    require([stem5 hasPrefix:[NSString stringWithFormat:@"%@ - ", d5]] &&
            (stem5.length - (d5.length + 3)) <= 80 &&
            [r5.filename hasSuffix:@".md"], "long title truncated safely within <=80 title chars");

    /* 7. Same-day duplicate titles get -<id>.md and re-saving stays stable without -2 */
    JNRecord *dupA = [store newRecord];
    dupA.title = @"Meeting";
    require([store save:dupA text:rich(@"A") error:&error], "save first Meeting note");
    JNRecord *dupB = [store newRecord];
    dupB.title = @"Meeting";
    require([store save:dupB text:rich(@"B") error:&error], "save second Meeting note same day");
    NSString *expectedDupB = [NSString stringWithFormat:@"%@ - Meeting-%@.md", [dupB.identifier substringToIndex:8], dupB.identifier];
    require([dupB.filename isEqualToString:expectedDupB], "duplicate title appends -<id>.md");
    require([store save:dupB text:rich(@"B updated") error:&error] && [dupB.filename isEqualToString:expectedDupB], "re-saving colliding note keeps stable filename without -2");

    /* 8. External .md and manually Finder-renamed note preserve filenames */
    NSURL *extURL = [root URLByAppendingPathComponent:@"external-custom.md"];
    require(JNWrite([@"# Esterno\nBody\n" dataUsingEncoding:NSUTF8StringEncoding], extURL, &error), "write external custom file");
    JNRecord *manual = [store newRecord];
    require([store save:manual text:rich(@"Iniziale") error:&error], "save managed note before manual Finder rename");
    NSURL *manualRenamed = [root URLByAppendingPathComponent:@"custom-finder-name.md"];
    require([fm moveItemAtURL:[store URLForRecord:manual] toURL:manualRenamed error:&error], "simulate manual Finder rename");
    require([store reload:&error], "reload after external + manual rename");
    JNRecord *extRec = nil, *manualRec = nil;
    for (JNRecord *rec in store.records) {
        if ([rec.filename isEqualToString:@"external-custom.md"]) extRec = rec;
        if ([rec.identifier isEqualToString:manual.identifier]) manualRec = rec;
    }
    require(extRec != nil && manualRec != nil && [manualRec.filename isEqualToString:@"custom-finder-name.md"], "locate external and manually renamed records");
    extRec.title = @"Nuovo titolo esterno";
    require([store save:extRec text:rich(@"Body") error:&error] && [extRec.filename isEqualToString:@"external-custom.md"], "external .md preserves filename");
    manualRec.title = @"Titolo dopo rename manuale";
    require([store save:manualRec text:rich(@"Body") error:&error] && [manualRec.filename isEqualToString:@"custom-finder-name.md"], "manually renamed note preserves custom filename");

    store = nil;
    require([fm removeItemAtURL:root error:&error], "remove title-filename test directory");
}

static void browserOrderAndResponsiveChecks(void) {
    NSURL *root = [[NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES] URLByAppendingPathComponent:[@"Jotilla-order-" stringByAppendingString:NSUUID.UUID.UUIDString] isDirectory:YES];
    NSFileManager *fm = NSFileManager.defaultManager;
    NSError *error = nil;
    JNStore *store = [[JNStore alloc] initWithDirectory:root error:&error];
    require(store != nil, "init ordering test store");

    /* 1. Saving older then newer notes maintains newest-first order immediately before reload */
    JNRecord *older = [store newRecord];
    older.identifier = @"20261125-100000-0001";
    older.filename = @"20261125-100000-0001.md";
    older.createdISO = @"2026-11-25T10:00:00Z";
    older.createdDay = 20261125;
    require([store save:older text:rich(@"Older note") error:&error], "save older note");

    JNRecord *newer = [store newRecord];
    newer.identifier = @"20261127-100000-0002";
    newer.filename = @"20261127-100000-0002.md";
    newer.createdISO = @"2026-11-27T10:00:00Z";
    newer.createdDay = 20261127;
    require([store save:newer text:rich(@"Newer note") error:&error], "save newer note");

    JNRecord *newest = [store newRecord];
    newest.identifier = @"20261127-120000-0003";
    newest.filename = @"20261127-120000-0003.md";
    newest.createdISO = @"2026-11-27T12:00:00Z";
    newest.createdDay = 20261127;
    require([store save:newest text:rich(@"Newest same-day note") error:&error], "save newest same-day note");

    require(store.records.count == 3, "three notes recorded");
    require([store.records[0].identifier isEqualToString:@"20261127-120000-0003"] &&
            [store.records[1].identifier isEqualToString:@"20261127-100000-0002"] &&
            [store.records[2].identifier isEqualToString:@"20261125-100000-0001"],
            "newly saved notes are sorted newest-first immediately before reload");

    require([store reload:&error], "reload ordering archive");
    require([store.records[0].identifier isEqualToString:@"20261127-120000-0003"] &&
            [store.records[1].identifier isEqualToString:@"20261127-100000-0002"] &&
            [store.records[2].identifier isEqualToString:@"20261125-100000-0001"],
            "reload preserves identical newest-first order");

    /* 2. Add enough notes to force vertical scrollbar and check responsive grid across breakpoint widths */
    for (int i = 4; i <= 18; ++i) {
        JNRecord *r = [store newRecord];
        r.identifier = [NSString stringWithFormat:@"20261120-%06d-%04x", 100000 + i, (unsigned)i];
        r.filename = [r.identifier stringByAppendingPathExtension:@"md"];
        r.createdISO = @"2026-11-20T10:00:00Z";
        r.createdDay = 20261120;
        require([store save:r text:rich([NSString stringWithFormat:@"# Nota %d\nCorpo nota %d", i, i]) error:&error], "save responsive fixture note");
    }

    JNApp *app = [JNApp new];
    app.store = store;
    JNBrowser *browser = [[JNBrowser alloc] initWithApp:app];
    [browser showWindow:nil];
    [browser.window layoutIfNeeded];
    NSScrollView *scroll = [browser valueForKey:@"scroll"];
    NSCollectionView *cards = [browser valueForKey:@"cards"];
    require([[browser valueForKey:@"results"] count] == 18, "explorer shows all 18 notes");

    const CGFloat widths[] = {660, 665, 670, 680, 685, 690, 700, 850, 895, 900, 910, 920, 1120, 1200};
    for (NSUInteger wi = 0; wi < sizeof(widths) / sizeof(widths[0]); ++wi) {
        [browser.window setContentSize:NSMakeSize(widths[wi], 520)];
        [browser.window layoutIfNeeded];
        [cards layoutSubtreeIfNeeded];
        require(cards.frame.size.width <= scroll.contentSize.width + 0.5, "cards frame width fits inside scroll contentSize at breakpoint width");

        CGFloat avail = scroll.contentSize.width;
        if (scroll.contentView.bounds.size.width > 0) avail = MIN(avail, scroll.contentView.bounds.size.width);
        NSInteger expectedCols = MAX(1, (NSInteger)(floor(avail) / 220));

        NSRect frames[18];
        NSInteger row0Count = 0;
        for (NSUInteger i = 0; i < 18; ++i) {
            NSCollectionViewLayoutAttributes *attrs = [cards.collectionViewLayout layoutAttributesForItemAtIndexPath:[NSIndexPath indexPathForItem:(NSInteger)i inSection:0]];
            require(attrs != nil, "card layout attributes exist");
            frames[i] = attrs.frame;
            require(frames[i].size.width > 0 && frames[i].size.height > 0 &&
                    NSMinX(frames[i]) >= -0.5 && NSMaxX(frames[i]) <= cards.bounds.size.width + 0.5,
                    "card frame fits inside cards view bounds");
            if (fabs(NSMinY(frames[i]) - NSMinY(frames[0])) < 1.0) ++row0Count;
            if (i > 0) {
                BOOL sameRowRight = (fabs(NSMinY(frames[i]) - NSMinY(frames[i - 1])) < 1.0 &&
                                     NSMinX(frames[i]) >= NSMaxX(frames[i - 1]) + 3.5);
                BOOL nextRow = (NSMinY(frames[i]) >= NSMaxY(frames[i - 1]) + 3.5);
                require(sameRowRight || nextRow, "cards follow strict left-to-right top-to-bottom reading order");
            }
            for (NSUInteger j = 0; j < i; ++j) {
                require(!NSIntersectsRect(frames[i], frames[j]), "cards never overlap");
            }
        }
        require(row0Count == expectedCols, "row 0 has expected column count across breakpoint widths");
    }

    [browser.window orderOut:nil];
    browser = nil; app = nil; store = nil;
    require([fm removeItemAtURL:root error:&error], "remove ordering test directory");
}

int main(void) { @autoreleasepool {
        [NSApplication sharedApplication];
        emptyArchives();
        brandingProfiles();
        markdownBridgeChecks();
        routingAndDualConfigChecks();
        watcherAndSyncConflictChecks();
        titleFilenameChecks();
        browserOrderAndResponsiveChecks();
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
        const char *sample="# H1\n## H2\n**bold** *ital* ~~del~~\n- [x] done";
        NSAttributedString *scaled=JNMarkdownToAttributedStringScaled(sample,strlen(sample),NSColor.blackColor,12.0/14.0);
        NSFont *h1Font=[scaled attribute:NSFontAttributeName atIndex:0 effectiveRange:NULL];
        NSFont *h2Font=[scaled attribute:NSFontAttributeName atIndex:3 effectiveRange:NULL];
        NSUInteger boldIdx=[scaled.string rangeOfString:@"bold"].location;
        NSFont *boldFont=[scaled attribute:NSFontAttributeName atIndex:boldIdx effectiveRange:NULL];
        NSUInteger delIdx=[scaled.string rangeOfString:@"del"].location;
        NSUInteger doneIdx=[scaled.string rangeOfString:@"done"].location;
        require(h1Font.pointSize>h2Font.pointSize && h2Font.pointSize>boldFont.pointSize,"scaled preview preserves heading hierarchy");
        require(([NSFontManager.sharedFontManager traitsOfFont:boldFont]&NSBoldFontMask)!=0,"scaled preview preserves bold trait");
        require([[scaled attribute:NSStrikethroughStyleAttributeName atIndex:delIdx effectiveRange:NULL] integerValue]!=0,"scaled preview preserves strikethrough");
        require([scaled.string containsString:@"\u2611"] && [[scaled attribute:NSStrikethroughStyleAttributeName atIndex:doneIdx effectiveRange:NULL] integerValue]!=0,"scaled preview renders checked checkbox");
        JNRecord *fresh=[store newRecord];
        JNNote *window=[[JNNote alloc] initWithRecord:fresh app:app fresh:YES error:&error];
        require(window!=nil && window.window.canBecomeKeyWindow,"native note accepts keyboard focus");
        require(window.window.level==NSFloatingWindowLevel,"note floats");
        require((window.window.collectionBehavior & NSWindowCollectionBehaviorFullScreenAuxiliary)==0 &&
                (window.window.collectionBehavior & NSWindowCollectionBehaviorFullScreenNone)!=0,"note excludes fullscreen auxiliary spaces");
        require(window.pinned,"note is pinned on top by default");
        NSView *noteBar=[window valueForKey:@"bar"];
        NSButton *pinBtn=[window valueForKey:@"pinButton"];
        NSButton *helpBtn=[window valueForKey:@"helpButton"];
        NSButton *foldBtn=[window valueForKey:@"foldButton"];
        NSButton *closeBtn=[window valueForKey:@"closeButton"];
        NSButton *dateBtn=[window valueForKey:@"dateButton"];
        require(noteBar.subviews.count==5 && dateBtn && helpBtn && pinBtn && foldBtn && closeBtn,"note titlebar contains 5 buttons including pin");
        require(dateBtn.tag==0 && helpBtn.tag==3 && pinBtn.tag==4 && foldBtn.tag==1 && closeBtn.tag==2,"titlebar button tags match expected order");
        require([[pinBtn valueForKey:@"pinned"] boolValue],"pin button reflects pinned state");
        const CGFloat pinWidths[]={180,300,540};
        for(NSUInteger pw=0;pw<sizeof(pinWidths)/sizeof(pinWidths[0]);++pw) {
            require([window resizeTo:NSMakeSize(pinWidths[pw],240)],"resize note for 5-button titlebar layout");
            [noteBar layoutSubtreeIfNeeded];
            require(NSMaxX(dateBtn.frame)<=NSMinX(helpBtn.frame) && NSMaxX(helpBtn.frame)<=NSMinX(pinBtn.frame) && NSMaxX(pinBtn.frame)<=NSMinX(foldBtn.frame) && NSMaxX(foldBtn.frame)<=NSMinX(closeBtn.frame),"titlebar buttons stay ordered left-to-right without overlap");
        }
        [window resizeTo:NSMakeSize(300,240)];
        JNRecord *pinRec=[store newRecord];
        JNNote *pinWindow=[[JNNote alloc] initWithRecord:pinRec app:app fresh:YES error:&error];
        require(pinWindow!=nil && pinWindow.pinned && pinWindow.window.level==NSFloatingWindowLevel,"second note starts pinned");
        [pinWindow togglePin:nil];
        require(!pinWindow.pinned && pinWindow.window.level==NSNormalWindowLevel && ![[[pinWindow valueForKey:@"pinButton"] valueForKey:@"pinned"] boolValue],"togglePin lowers note window level to normal");
        [pinWindow.editor insertText:@"Pinned test" replacementRange:NSMakeRange(0,0)];
        require([pinWindow flush:&error] && [pinRec.settings[@"pinned"] isEqualToString:@"0"],"unpinned state persists in note settings");
        [pinWindow.window orderOut:nil]; pinWindow=nil;
        require([store reload:&error],"reload store to verify pin persistence");
        JNRecord *reloadedPinRec=nil;
        for(JNRecord *rec in store.records) if([rec.identifier isEqualToString:pinRec.identifier]) reloadedPinRec=rec;
        require(reloadedPinRec!=nil,"reloaded note found for pin persistence check");
        JNNote *reopenedPin=[[JNNote alloc] initWithRecord:reloadedPinRec app:app fresh:NO error:&error];
        require(reopenedPin!=nil && !reopenedPin.pinned && reopenedPin.window.level==NSNormalWindowLevel,"reopened unpinned note preserves NSNormalWindowLevel");
        [reopenedPin togglePin:nil];
        require(reopenedPin.pinned && reopenedPin.window.level==NSFloatingWindowLevel,"toggling pin back restores NSFloatingWindowLevel");
        [reopenedPin.window orderOut:nil]; reopenedPin=nil;
        require([store remove:reloadedPinRec error:&error],"clean up pin persistence test note");

        /* Shift+Enter on checklist lines inserts a plain blank line below instead of continuing checklist */
        JNRecord *cbNoteRec=[store newRecord];
        JNNote *cbNote=[[JNNote alloc] initWithRecord:cbNoteRec app:app fresh:YES error:&error];
        require(cbNote!=nil,"create checklist Shift+Enter test note");
        const char *cbInitial="- [ ] Primo\n- [ ] Secondo\n";
        [cbNote.editor.textStorage setAttributedString:JNMarkdownToAttributedString(cbInitial,strlen(cbInitial),NSColor.blackColor)];
        cbNote.editor.selectedRange=NSMakeRange([cbNote.editor.string rangeOfString:@"Primo"].location+5,0);
        require([cbNote insertNewlineWithShift:NO] && [cbNote.editor.string hasPrefix:@"\u2610 Primo\n\u2610 "],"plain Enter on checklist continues checklist");

        [cbNote.editor.textStorage setAttributedString:JNMarkdownToAttributedString(cbInitial,strlen(cbInitial),NSColor.blackColor)];
        cbNote.editor.selectedRange=NSMakeRange([cbNote.editor.string rangeOfString:@"Primo"].location+5,0);
        require([cbNote insertNewlineWithShift:YES],"Shift+Enter on checklist handled");
        require([[JNAttributedStringToMarkdown(cbNote.editor.textStorage) copy] isEqualToString:@"- [ ] Primo\n\n- [ ] Secondo\n"],"Shift+Enter inserts plain empty line below checklist item");
        require([cbNote.editor.typingAttributes[JNBlockTypeAttributeName] integerValue]==MD_BLOCK_PARAGRAPH &&
                [cbNote.editor.typingAttributes[JNInlineStyleAttributeName] unsignedCharValue]==MD_STYLE_NONE &&
                [cbNote.editor.typingAttributes[NSStrikethroughStyleAttributeName] integerValue]==0,"Shift+Enter sets plain paragraph typingAttributes");

        const char *cbChecked="- [x] Fatto\n";
        [cbNote.editor.textStorage setAttributedString:JNMarkdownToAttributedString(cbChecked,strlen(cbChecked),NSColor.blackColor)];
        cbNote.editor.selectedRange=NSMakeRange(cbNote.editor.string.length,0);
        require([cbNote insertNewlineWithShift:YES],"Shift+Enter at end of checked item handled");
        require([cbNote.editor.typingAttributes[JNBlockTypeAttributeName] integerValue]==MD_BLOCK_PARAGRAPH &&
                [cbNote.editor.typingAttributes[NSStrikethroughStyleAttributeName] integerValue]==0 &&
                [cbNote.editor.string isEqualToString:@"\u2611 Fatto\n"],"Shift+Enter after checked item inserts unstruck blank line");

        const char *cbMid="- [x] ciao mondo\n";
        [cbNote.editor.textStorage setAttributedString:JNMarkdownToAttributedString(cbMid,strlen(cbMid),NSColor.blackColor)];
        NSUInteger splitPos=[cbNote.editor.string rangeOfString:@"mondo"].location;
        cbNote.editor.selectedRange=NSMakeRange(splitPos,0);
        require([cbNote insertNewlineWithShift:YES] && [cbNote.editor.string isEqualToString:@"\u2611 ciao \nmondo"],"Shift+Enter mid checked line splits to plain paragraph");
        require([[cbNote.editor.textStorage attribute:JNBlockTypeAttributeName atIndex:[cbNote.editor.string rangeOfString:@"mondo"].location effectiveRange:NULL] integerValue]==MD_BLOCK_PARAGRAPH &&
                [[cbNote.editor.textStorage attribute:NSStrikethroughStyleAttributeName atIndex:[cbNote.editor.string rangeOfString:@"mondo"].location effectiveRange:NULL] integerValue]==0,"split portion after Shift+Enter on checked line drops checkbox strike");
        require([JNAttributedStringToMarkdown(cbNote.editor.textStorage) isEqualToString:@"- [x] ciao \nmondo\n"],"mid-line Shift+Enter round-trips cleanly to Markdown");

        [cbNote.editor.textStorage setAttributedString:[[NSAttributedString alloc] initWithString:@"*" attributes:JNMarkdownAttributes(MD_BLOCK_PARAGRAPH,MD_STYLE_NONE,NSColor.blackColor)]];
        cbNote.editor.selectedRange=NSMakeRange(1,0);
        require([cbNote insertNewlineWithShift:YES] && [cbNote.editor.string isEqualToString:@"\u2610 "],"asterisk + Shift+Enter still starts checklist");
        [cbNote.window orderOut:nil]; cbNote=nil;
        JNBrowser *browser=[[JNBrowser alloc] initWithApp:app];
        require(browser!=nil && browser.window.level==NSNormalWindowLevel,"explorer uses normal window level");
        require((browser.window.collectionBehavior & NSWindowCollectionBehaviorFullScreenAuxiliary)==0 &&
                (browser.window.collectionBehavior & NSWindowCollectionBehaviorFullScreenNone)!=0,"explorer excludes fullscreen auxiliary spaces");
        [browser showWindow:nil]; [browser.window layoutIfNeeded];
        NSScrollView *sidebarScroll=[browser valueForKey:@"sidebarScroll"];
        NSTableView *sidebar=[browser valueForKey:@"sidebar"];
        [sidebar layoutSubtreeIfNeeded];
        require(sidebar.tableColumns.firstObject.width<=sidebarScroll.contentSize.width+0.5,"sidebar column width fits within scroll content width without scrollbar clipping");
        NSTableRowView *rowView=[sidebar rowViewAtRow:0 makeIfNecessary:YES];
        require(rowView!=nil && [NSStringFromClass(rowView.class) isEqualToString:@"JNSidebarRowView"] && rowView.interiorBackgroundStyle==NSBackgroundStyleNormal,"sidebar row uses JNSidebarRowView with normal interiorBackgroundStyle");
        NSTableCellView *selCell=[sidebar viewAtColumn:0 row:0 makeIfNecessary:YES];
        [selCell layoutSubtreeIfNeeded];
        require([selCell isKindOfClass:NSTableCellView.class] && selCell.textField!=nil,"sidebar uses NSTableCellView with textField");
        require(fabs(NSMidY(selCell.textField.frame)-NSMidY(selCell.bounds))<=1.5,"sidebar label is vertically centered inside row");

        /* Long tag in sidebar must truncate cleanly on 1 line and keep count pinned on the right */
        JNRecord *longTagRec=[store newRecord];
        longTagRec.tags=@"super-long-project-tag-name-that-exceeds-sidebar-width";
        require([store save:longTagRec text:rich(@"Contenuto tag lungo") error:&error],"save note with very long tag");
        NSSegmentedControl *modes=[browser valueForKey:@"modes"];
        modes.selectedSegment=1;
        [browser sidebarMode:nil];
        [browser.window layoutIfNeeded];
        [sidebar layoutSubtreeIfNeeded];
        NSArray<NSDictionary *> *sbItems=[browser valueForKey:@"sidebarItems"];
        NSUInteger longRow=[sbItems indexOfObjectPassingTest:^BOOL(NSDictionary *item,NSUInteger idx,BOOL *stop){ (void)idx;(void)stop; return [item[@"filter"] isEqualToString:@"super-long-project-tag-name-that-exceeds-sidebar-width"]; }];
        require(longRow!=NSNotFound,"long tag appears in Tags sidebar");
        NSTableCellView *longCell=[sidebar viewAtColumn:0 row:(NSInteger)longRow makeIfNecessary:YES];
        [longCell layoutSubtreeIfNeeded];
        NSTextField *countField=[longCell valueForKey:@"countField"];
        require(longCell.textField.maximumNumberOfLines==1 && longCell.textField.usesSingleLineMode,"sidebar label enforces single-line mode");
        require(longCell.textField.frame.size.height<=20.0,"long tag stays on 1 line without wrapping");
        require(fabs(NSMidY(longCell.textField.frame)-NSMidY(longCell.bounds))<=1.5,"long tag label stays vertically centered");
        require(countField!=nil && [countField.stringValue isEqualToString:@"1"] &&
                NSMaxX(longCell.textField.frame)<=NSMinX(countField.frame)+0.5 &&
                NSMaxX(countField.frame)<=longCell.bounds.size.width+0.5,"count stays right-aligned without overlapping long tag");
        require(!sidebar.allowsExpansionToolTips && longCell.toolTip==nil &&
                [longCell.accessibilityHelp containsString:@"#super-long-project-tag-name-that-exceeds-sidebar-width"],
                "sidebar disables conflicting native tooltip and preserves accessibilityHelp");
        [browser updateSidebarHoverRow:(NSInteger)longRow immediate:YES];
        NSPanel *tipPanel=[browser valueForKey:@"sidebarTooltipPanel"];
        NSView *tipView=[browser valueForKey:@"sidebarTooltipView"];
        require(tipPanel!=nil && tipPanel.visible,"hovering truncated tag shows sidebar tooltip panel");
        require(tipPanel.ignoresMouseEvents && !tipPanel.canBecomeKeyWindow && tipPanel.level==NSPopUpMenuWindowLevel,"sidebar tooltip stays non-activating and above popup level");
        require((tipPanel.collectionBehavior & NSWindowCollectionBehaviorFullScreenAuxiliary)==0 &&
                (tipPanel.collectionBehavior & NSWindowCollectionBehaviorFullScreenNone)!=0,"sidebar tooltip excludes fullscreen auxiliary spaces");
        require([[tipView valueForKey:@"titleText"] isEqualToString:@"#super-long-project-tag-name-that-exceeds-sidebar-width (1)"],"sidebar tooltip shows full tag name and count");
        [browser updateSidebarHoverRow:0 immediate:YES];
        require(!tipPanel.visible,"hovering non-truncated header row hides sidebar tooltip");
        modes.selectedSegment=2;
        [browser sidebarMode:nil];
        [browser.window layoutIfNeeded];
        [sidebar layoutSubtreeIfNeeded];
        [browser updateSidebarHoverRow:1 immediate:YES];
        JNFolderInfo *firstFolder=store.folders.firstObject;
        require(firstFolder!=nil && tipPanel.visible &&
                [[tipView valueForKey:@"titleText"] containsString:firstFolder.displayName] &&
                [[tipView valueForKey:@"detailText"] isEqualToString:firstFolder.directoryURL.path],
                "hovering folder row shows folder name and directory path tooltip");
        [browser hideSidebarTooltip];
        require(!tipPanel.visible,"hideSidebarTooltip hides tooltip panel cleanly");
        require([store remove:longTagRec error:&error],"clean up long tag fixture");
        CGFloat height=window.window.frame.size.height; [window fold:nil];
        require(window.window.frame.size.height==32,"folded title bar height"); [window fold:nil];
        require(fabs(window.window.frame.size.height-height)<1,"expand restores height");
        require([window flush:&error],"empty note layout does not create archive content");
        /* M8: legacy Jotilla/routes.json fallback + first-launch Welcome note idempotency */
        {
            NSFileManager *fm = NSFileManager.defaultManager;
            NSURL *m8Root = [[NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES] URLByAppendingPathComponent:NSUUID.UUID.UUIDString];
            NSURL *legacyDrive = [m8Root URLByAppendingPathComponent:@"LegacyDrive" isDirectory:YES];
            NSURL *legacyJot = [legacyDrive URLByAppendingPathComponent:@"Jotilla" isDirectory:YES];
            NSURL *legacyRoutes = [legacyJot URLByAppendingPathComponent:@"routes.json"];
            NSURL *m8Cfg = [m8Root URLByAppendingPathComponent:@"local_config.json"];
            NSURL *m8Fb = [m8Root URLByAppendingPathComponent:@"fb" isDirectory:YES];
            require([fm createDirectoryAtURL:legacyJot withIntermediateDirectories:YES attributes:nil error:&error],"create legacy Jotilla dir");
            NSString *oldRoutes = @"{\"default\":\"Jotilla/Inbox\",\"routes\":{\"legacy\":\"OldFolder\"}}\n";
            require(JNWrite([oldRoutes dataUsingEncoding:NSUTF8StringEncoding], legacyRoutes, &error),"write legacy Jotilla/routes.json");
            JNStore *legacyStore = [[JNStore alloc] initWithLocalConfigURL:m8Cfg fallbackDirectory:m8Fb error:&error];
            require(legacyStore != nil,"init store for legacy fallback");
            BOOL detectedLegacy = NO;
            require([legacyStore setSyncRoot:legacyDrive detectedExistingRoutes:&detectedLegacy error:&error] && detectedLegacy,"detect legacy Jotilla/routes.json");
            require([legacyStore.routesFileURL.path hasSuffix:@"/Jotilla/routes.json"],"uses legacy Jotilla/routes.json when Jotilla-MD/routes.json is absent");

            JNApp *welcomeApp = [JNApp new];
            welcomeApp.store = legacyStore;
            require([welcomeApp createWelcomeNoteIfNeeded],"creates Welcome note on clean empty store");
            require(legacyStore.records.count == 1 && [legacyStore.records.firstObject.title isEqualToString:@"Welcome to Jotilla MD"],"Welcome note saved in Inbox");
            require(![welcomeApp createWelcomeNoteIfNeeded],"Welcome note is idempotent when notes exist");
            require([legacyStore remove:legacyStore.records.firstObject error:&error],"delete Welcome note");
            require(![welcomeApp createWelcomeNoteIfNeeded],"Welcome note is not recreated after deletion");
            welcomeApp = nil;
            legacyStore = nil;
            require([fm removeItemAtURL:m8Root error:&error],"remove M8 test fixture");
        }
        /* Regression: external save conflict dialog (Reload/Overwrite/Keep Open), no alert loop, unblocked close & trash, silent clean auto-reload */
        {
            NSFileManager *fm = NSFileManager.defaultManager;
            NSURL *cRoot = [[NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES] URLByAppendingPathComponent:NSUUID.UUID.UUIDString];
            require([fm createDirectoryAtURL:cRoot withIntermediateDirectories:YES attributes:nil error:&error],"create conflict regression dir");
            JNStore *cStore = [[JNStore alloc] initWithDirectory:cRoot error:&error];
            require(cStore != nil,"init conflict regression store");
            JNApp *cApp = [JNApp new];
            cApp.store = cStore;

            /* 1. Silent auto-reload when clean (!dirty) + subsequent #tag edit saves with no false conflict */
            JNRecord *cleanRec = [cStore newRecord];
            cleanRec.title = @"Project";
            require([cStore save:cleanRec text:rich(@"Initial body") error:&error],"save initial Project note");
            [cApp openRecord:cleanRec activate:NO];
            JNNote *cleanNote = cApp.notes[cleanRec.identifier];
            require(cleanNote != nil && !cleanNote.dirty && !cleanNote.externalConflict,"Project note opens clean");
            NSURL *projURL = [cStore URLForRecord:cleanRec];
            NSString *extClean = @"---\nid: ";
            extClean = [extClean stringByAppendingFormat:@"%@\ntitle: Project\n---\nEdited in CotEditor\n", cleanRec.identifier];
            require(JNWrite([extClean dataUsingEncoding:NSUTF8StringEncoding], projURL, &error),"external edit on clean Project.md");
            require([cStore recordChangedOnDisk:cleanRec],"store detects disk change on clean note");
            require([cleanNote reloadIfChangedExternallyWhileClean],"clean note silently reloads on focus/check");
            require(!cleanNote.externalConflict && !cleanNote.dirty && [cleanNote.editor.string containsString:@"Edited in CotEditor"],"clean reload updates editor without conflict");
            cleanRec.tags = @"work";
            [cleanNote.editor insertText:@" +tag" replacementRange:NSMakeRange(cleanNote.editor.string.length, 0)];
            require([cleanNote flush:&error] && !cleanNote.externalConflict,"editing and tagging after clean auto-reload saves without false conflict");

            /* 2. Conflict -> Keep Open -> no loop on resignKey -> Close (x) always unblocked */
            __block int promptCount = 0;
            __block JNConflictChoice nextChoice = JNConflictChoiceKeepOpen;
            cApp.conflictPromptHandler = ^JNConflictChoice(JNNote *n, BOOL deleted) {
                (void)n; (void)deleted;
                ++promptCount;
                return nextChoice;
            };
            NSString *extConflict1 = [NSString stringWithFormat:@"---\nid: %@\ntitle: Project\n---\nExternal edit 1\n", cleanRec.identifier];
            require(JNWrite([extConflict1 dataUsingEncoding:NSUTF8StringEncoding], [cStore URLForRecord:cleanRec], &error),"write external conflict 1");
            [cleanNote.editor insertText:@" local unsaved" replacementRange:NSMakeRange(cleanNote.editor.string.length, 0)];
            require(![cleanNote flush:&error] && cStore.lastSaveConflict && cleanNote.externalConflict && cleanNote.saveFailed,"flush detects external conflict and sets externalConflict/saveFailed");
            error = nil;
            [cleanNote presentConflictAlertIfNeeded];
            require(promptCount == 1 && cleanNote.conflictAlertDismissed && cleanNote.externalConflict,"Keep Open dismisses conflict prompt once");
            /* Focus loss & repeated prompt calls must NOT loop */
            [cleanNote windowDidResignKey:[NSNotification notificationWithName:NSWindowDidResignKeyNotification object:cleanNote.window]];
            [cleanNote presentConflictAlertIfNeeded];
            require(promptCount == 1,"no alert loop after Keep Open on focus loss");
            /* Close (x) must close cleanly without re-opening alert */
            require([cleanNote windowShouldClose:cleanNote.window],"close (x) is unblocked when note is in conflict state");
            require(promptCount == 1,"closing conflicted note does not re-trigger conflict alert");
            [cleanNote.window orderOut:nil];
            [cApp.notes removeObjectForKey:cleanRec.identifier];

            /* 3. Conflict -> Reload from Disk discards local edits and updates known version/hash */
            [cApp openRecord:cleanRec activate:NO];
            JNNote *reloadNote = cApp.notes[cleanRec.identifier];
            require(reloadNote != nil,"reopen Project note");
            NSString *extConflict2 = [NSString stringWithFormat:@"---\nid: %@\ntitle: Project\n---\nFresh from disk\n", cleanRec.identifier];
            require(JNWrite([extConflict2 dataUsingEncoding:NSUTF8StringEncoding], [cStore URLForRecord:cleanRec], &error),"write external conflict 2");
            [reloadNote.editor insertText:@" stale local" replacementRange:NSMakeRange(reloadNote.editor.string.length, 0)];
            require(![reloadNote flush:&error] && reloadNote.externalConflict,"detect conflict 2");
            error = nil;
            nextChoice = JNConflictChoiceReload;
            [reloadNote presentConflictAlertIfNeeded];
            require(promptCount == 2 && !reloadNote.externalConflict && !reloadNote.saveFailed && !reloadNote.dirty &&
                    [reloadNote.editor.string containsString:@"Fresh from disk"],"Reload from Disk restores disk content and clears conflict");
            [reloadNote.editor insertText:@" followup" replacementRange:NSMakeRange(reloadNote.editor.string.length, 0)];
            require([reloadNote flush:&error],"save after Reload from Disk succeeds");

            /* 4. Conflict -> Overwrite Disk force-saves local edits and updates known version/hash */
            NSString *extConflict3 = [NSString stringWithFormat:@"---\nid: %@\ntitle: Project\n---\nWill be overwritten\n", cleanRec.identifier];
            require(JNWrite([extConflict3 dataUsingEncoding:NSUTF8StringEncoding], [cStore URLForRecord:cleanRec], &error),"write external conflict 3");
            [reloadNote.editor insertText:@" keep mine" replacementRange:NSMakeRange(reloadNote.editor.string.length, 0)];
            require(![reloadNote flush:&error] && reloadNote.externalConflict,"detect conflict 3");
            error = nil;
            nextChoice = JNConflictChoiceOverwrite;
            [reloadNote presentConflictAlertIfNeeded];
            require(promptCount == 3 && !reloadNote.externalConflict && !reloadNote.saveFailed && !reloadNote.dirty,"Overwrite Disk resolves conflict");
            NSString *diskAfterOverwrite = [NSString stringWithContentsOfURL:[cStore URLForRecord:cleanRec] encoding:NSUTF8StringEncoding error:&error];
            require([diskAfterOverwrite containsString:@"keep mine"],"Overwrite Disk writes local content to disk");
            [reloadNote.editor insertText:@" after overwrite" replacementRange:NSMakeRange(reloadNote.editor.string.length, 0)];
            require([reloadNote flush:&error],"save after Overwrite Disk succeeds without false conflict");

            /* 5. Conflict -> Trash / remove while conflicted is always unblocked */
            NSString *extConflict4 = [NSString stringWithFormat:@"---\nid: %@\ntitle: Project\n---\nExternal before trash\n", cleanRec.identifier];
            require(JNWrite([extConflict4 dataUsingEncoding:NSUTF8StringEncoding], [cStore URLForRecord:cleanRec], &error),"write external conflict 4");
            [reloadNote.editor insertText:@" dirty before trash" replacementRange:NSMakeRange(reloadNote.editor.string.length, 0)];
            require(![reloadNote flush:&error] && reloadNote.externalConflict,"detect conflict 4");
            error = nil;
            require([cApp flushNonConflicted:&error],"flushNonConflicted does not fail on conflicted note");
            require([cStore remove:cleanRec error:&error],"trash/remove succeeds even when note is in conflict");
            [reloadNote detach];
            [cApp.notes removeObjectForKey:cleanRec.identifier];
            require(cStore.records.count == 0,"conflicted note removed cleanly");

            cApp = nil;
            cStore = nil;
            require([fm removeItemAtURL:cRoot error:&error],"remove conflict regression dir");
        }
        [browser.window orderOut:nil]; browser=nil;
        [window.window orderOut:nil]; window=nil; app=nil; store=nil;
        require([NSFileManager.defaultManager removeItemAtURL:root error:&error],"remove isolated test directory");
        printf("PASS: %u checks (Markdown storage, YAML frontmatter, conflicts, search, Gregorian dates, palettes, native note).\n",checks);
    }
    return 0;
}
