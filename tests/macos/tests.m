#import "../../src/macos/App.h"
#import "../../src/macos/Search.h"
#import "../../src/macos/MarkdownBridge.h"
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
int main(void) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        emptyArchives();
        brandingProfiles();
        markdownBridgeChecks();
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
        NSURL *stateURL=[root URLByAppendingPathComponent:@".jotilla-state.json"];
        require(JNWrite([@"{\"app\":{\"external\":\"1\"},\"notes\":{}}" dataUsingEncoding:NSUTF8StringEncoding],stateURL,&error),"simulate external state JSON");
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
        require([NSFileManager.defaultManager contentsEqualAtPath:stateURL.path andPath:[moved URLByAppendingPathComponent:@".jotilla-state.json"].path],"migration preserves state JSON bytes");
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
