#import "Store.h"
#import "MarkdownBridge.h"
#include "../date.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

static NSString *const kStateFileName = @".jotilla-state.json";

NSURL *JNProfileRoot(NSURL *support) {
    NSURL *current = [support URLByAppendingPathComponent:@"Jotilla" isDirectory:YES];
    NSURL *previous = [support URLByAppendingPathComponent:@"Jotila" isDirectory:YES];
    NSFileManager *files = NSFileManager.defaultManager;
    /* Retain an established profile in place, including a disconnected archive
       reference. An explicit new profile always takes priority. */
    return ![files fileExistsAtPath:current.path] && [files fileExistsAtPath:previous.path] ? previous : current;
}

static NSError *failure(NSString *message) {
    return [NSError errorWithDomain:@"Jotilla" code:1 userInfo:@{NSLocalizedDescriptionKey:message}];
}
static BOOL fail(NSError **error, NSString *message) {
    if (error) *error = failure(message);
    return NO;
}
static NSString *version(NSURL *url) {
    struct stat info;
    if (lstat(url.fileSystemRepresentation, &info)) return @"missing";
    return [NSString stringWithFormat:@"%llu:%llu:%lld:%ld:%lld:%ld",
        (unsigned long long)info.st_ino,
        (unsigned long long)info.st_size,
        (long long)info.st_mtimespec.tv_sec, info.st_mtimespec.tv_nsec,
        (long long)info.st_ctimespec.tv_sec, info.st_ctimespec.tv_nsec];
}
NSString *JNPlain(NSString *text) {
    return [[text stringByReplacingOccurrencesOfString:@"\r\n" withString:@"\n"]
            stringByReplacingOccurrencesOfString:@"\r" withString:@"\n"];
}

BOOL JNWrite(NSData *data, NSURL *url, NSError **error) {
    NSString *pattern = [url.path stringByAppendingString:@".XXXXXX"];
    char *temporary = strdup(pattern.fileSystemRepresentation);
    if (!temporary) return fail(error, @"Not enough memory to save the archive.");
    int fd = mkstemp(temporary), saved = 0;
    if (fd < 0) saved = errno;
    const unsigned char *bytes = data.bytes;
    size_t left = data.length;
    while (!saved && left) {
        ssize_t count = write(fd, bytes, left);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) { saved = count < 0 ? errno : EIO; break; }
        bytes += count; left -= (size_t)count;
    }
    if (!saved && fsync(fd)) saved = errno;
    if (fd >= 0 && close(fd) && !saved) saved = errno;
    if (!saved && rename(temporary, url.fileSystemRepresentation)) saved = errno;
    if (saved && fd >= 0) unlink(temporary);
    free(temporary);
    if (!saved) {
        int parent = open(url.URLByDeletingLastPathComponent.fileSystemRepresentation, O_RDONLY);
        if (parent >= 0) { (void)fsync(parent); close(parent); }
        return YES;
    }
    if (error) *error = [NSError errorWithDomain:NSPOSIXErrorDomain code:saved userInfo:@{NSFilePathErrorKey:url.path}];
    return NO;
}

NSString *JNNormalizeTags(NSString *text, NSError **error) {
    NSMutableArray<NSString *> *ordered = [NSMutableArray array];
    NSMutableSet<NSString *> *seen = [NSMutableSet set];
    NSCharacterSet *space = NSCharacterSet.whitespaceAndNewlineCharacterSet;
    NSCharacterSet *invalid = [NSCharacterSet characterSetWithCharactersInString:@"\"#\r\n\t"];
    NSLocale *posix = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
    for (NSString *part in [text componentsSeparatedByString:@";"]) {
        NSString *name = [part stringByTrimmingCharactersInSet:space];
        if ([name hasPrefix:@"#"]) {
            name = [[name substringFromIndex:1] stringByTrimmingCharactersInSet:space];
        }
        name = [[name precomposedStringWithCanonicalMapping] lowercaseStringWithLocale:posix];
        if (!name.length) continue;
        if (name.length >= 64 ||
            [name rangeOfCharacterFromSet:invalid].location != NSNotFound ||
            [name rangeOfCharacterFromSet:NSCharacterSet.controlCharacterSet].location != NSNotFound) {
            fail(error, @"Tags must be shorter than 64 characters and cannot contain quotes, # or control characters.");
            return nil;
        }
        if (![seen containsObject:name]) {
            [seen addObject:name];
            [ordered addObject:name];
        }
    }
    if (ordered.count > 24) { fail(error, @"A note can have at most 24 tags."); return nil; }
    return [ordered componentsJoinedByString:@";"];
}

static NSString *trimWhitespace(NSString *s) {
    return [s stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
}

static NSMutableDictionary<NSString *, NSString *> *uiStateFromSettings(NSDictionary<NSString *, NSString *> *settings) {
    NSMutableDictionary<NSString *, NSString *> *filtered = [NSMutableDictionary dictionary];
    for (NSString *key in settings) {
        if ([key isEqual:@"palette"] || [key isEqual:@"color"] ||
            [key isEqual:@"has_title"] || [key isEqual:@"custom_ink"]) {
            continue;
        }
        NSString *val = settings[key];
        if (val) filtered[key] = val;
    }
    return filtered;
}

static void populateRecordFromDoc(JNRecord *record, const MdDoc *doc, NSString *filenameHint) {
    record.hasFrontmatter = doc->has_frontmatter ? YES : NO;
    record.title = doc->title ? [NSString stringWithUTF8String:doc->title] : @"";

    char *derived = NULL;
    if (md_doc_derive_title(doc, doc->has_frontmatter ? NULL : filenameHint.UTF8String, &derived) == MD_OK && derived) {
        record.displayTitle = [NSString stringWithUTF8String:derived] ?: @"";
        free(derived);
    } else {
        record.displayTitle = record.title;
    }

    record.createdISO = doc->created ? [NSString stringWithUTF8String:doc->created] : nil;
    record.updatedISO = doc->updated ? [NSString stringWithUTF8String:doc->updated] : nil;

    unsigned ymd = 0;
    if (doc->date && md_doc_date_to_ymd(doc->date, &ymd) && date_valid(ymd)) {
        record.day = ymd;
    } else {
        record.day = 0;
    }

    if (doc->tag_count > 0) {
        NSMutableArray<NSString *> *tagList = [NSMutableArray arrayWithCapacity:doc->tag_count];
        for (size_t i = 0; i < doc->tag_count; ++i) {
            NSString *t = [NSString stringWithUTF8String:doc->tags[i]];
            if (t.length) [tagList addObject:t];
        }
        record.tags = [tagList componentsJoinedByString:@";"];
    } else {
        record.tags = @"";
    }

    [record.yamlExtras removeAllObjects];
    for (size_t i = 0; i < doc->extra_count; ++i) {
        NSString *k = [NSString stringWithUTF8String:doc->extras[i].key];
        NSString *v = [NSString stringWithUTF8String:doc->extras[i].raw_block];
        if (k && v) [record.yamlExtras addObject:@[k, v]];
    }

    NSInteger palette = 0, color = 0;
    if (doc->color) {
        NSString *cStr = [NSString stringWithUTF8String:doc->color];
        JNParseColorName(cStr, &palette, &color);
    }
    record.settings[@"palette"] = @(palette).stringValue;
    record.settings[@"color"] = @(color).stringValue;
}

@implementation JNRecord
- (instancetype)init {
    if ((self = [super init])) {
        NSDate *now = NSDate.date;
        NSCalendar *cal = [[NSCalendar alloc] initWithCalendarIdentifier:NSCalendarIdentifierGregorian];
        cal.timeZone = [NSTimeZone timeZoneWithAbbreviation:@"UTC"];
        NSDateComponents *c = [cal components:NSCalendarUnitYear|NSCalendarUnitMonth|NSCalendarUnitDay|NSCalendarUnitHour|NSCalendarUnitMinute|NSCalendarUnitSecond fromDate:now];
        char idBuf[21];
        md_doc_format_id((int)c.year, (int)c.month, (int)c.day, (int)c.hour, (int)c.minute, (int)c.second, (uint16_t)(arc4random() & 0xFFFFu), idBuf);
        _identifier = [NSString stringWithUTF8String:idBuf];
        _filename = [_identifier stringByAppendingPathExtension:@"md"];
        _createdISO = JNFormatUTCTimestamp(now);
        _createdDay = (NSUInteger)(c.year * 10000 + c.month * 100 + c.day);
        _title = @"";
        _displayTitle = @"";
        _tags = @"";
        _settings = [NSMutableDictionary dictionary];
        _yamlExtras = [NSMutableArray array];
    }
    return self;
}
@end

@implementation JNStore {
    NSMutableArray<JNRecord *> *_items;
    NSMutableDictionary<NSString *, NSString *> *_stateApp;
    NSMutableDictionary<NSString *, NSMutableDictionary<NSString *, NSString *> *> *_stateNotes;
    NSData *_stateSnapshot;
    NSString *_stateVersion;
    NSMutableDictionary<NSString *, NSString *> *_versions;
    NSDictionary *_savedState;
    int _lock;
}

- (instancetype)initWithDirectory:(NSURL *)directory error:(NSError **)error {
    if (!(self = [super init])) return nil;
    _lock = -1;
    _directory = directory.URLByStandardizingPath.URLByResolvingSymlinksInPath;
    if (![NSFileManager.defaultManager createDirectoryAtURL:_directory withIntermediateDirectories:YES attributes:nil error:error]) return nil;
    /* Keep the lock name shared with older releases: two brands must never
       write to the same archive concurrently. */
    NSURL *lockURL = [_directory URLByAppendingPathComponent:@".jotila.lock"];
    _lock = open(lockURL.fileSystemRepresentation, O_CREAT | O_RDWR, 0600);
    if (_lock < 0 || flock(_lock, LOCK_EX | LOCK_NB)) {
        fail(error, @"This archive is unavailable or already open in another Jotilla process.");
        return nil;
    }
    if (![self reload:error]) return nil;
    return self;
}

- (void)dealloc { if (_lock >= 0) close(_lock); }
- (NSArray<JNRecord *> *)records { return [_items copy]; }
- (NSMutableDictionary<NSString *, NSString *> *)preferences { return _stateApp; }

- (NSURL *)URLForRecord:(JNRecord *)record {
    NSString *name = record.filename.length ? record.filename : [record.identifier stringByAppendingPathExtension:@"md"];
    return [_directory URLByAppendingPathComponent:name];
}

- (NSURL *)URLFor:(JNRecord *)record extension:(NSString *)extension {
    if ([extension.lowercaseString isEqual:@"md"]) return [self URLForRecord:record];
    return [_directory URLByAppendingPathComponent:[record.identifier stringByAppendingPathExtension:extension]];
}

- (void)rememberState {
    NSMutableDictionary *notesCopy = [NSMutableDictionary dictionaryWithCapacity:_stateNotes.count];
    for (NSString *key in _stateNotes) {
        if (_stateNotes[key].count) notesCopy[key] = [_stateNotes[key] copy];
    }
    _savedState = @{
        @"app": [_stateApp copy] ?: @{},
        @"notes": notesCopy
    };
}

- (BOOL)reload:(NSError **)error {
    NSURL *stateURL = [_directory URLByAppendingPathComponent:kStateFileName];
    NSString *stateVersion = version(stateURL);
    NSData *stateData = [NSData dataWithContentsOfURL:stateURL options:0 error:error];
    if (!stateData && [NSFileManager.defaultManager fileExistsAtPath:stateURL.path]) return NO;
    if (error) *error = nil;
    if (stateData.length > 64 * 1024 * 1024) return fail(error, @"The state metadata file is too large.");

    NSMutableDictionary<NSString *, NSString *> *stateApp = [NSMutableDictionary dictionary];
    NSMutableDictionary<NSString *, NSMutableDictionary<NSString *, NSString *> *> *stateNotes = [NSMutableDictionary dictionary];
    if (stateData.length) {
        id parsed = [NSJSONSerialization JSONObjectWithData:stateData options:0 error:error];
        if (!parsed || ![parsed isKindOfClass:NSDictionary.class]) {
            if (error && !*error) *error = failure(@"The state metadata file is invalid.");
            return NO;
        }
        NSDictionary *root = parsed;
        if ([root[@"app"] isKindOfClass:NSDictionary.class]) {
            NSDictionary *appDict = root[@"app"];
            for (id k in appDict) {
                id v = appDict[k];
                if ([k isKindOfClass:NSString.class]) {
                    stateApp[k] = [v isKindOfClass:NSString.class] ? v : [v description];
                }
            }
        }
        if ([root[@"notes"] isKindOfClass:NSDictionary.class]) {
            NSDictionary *notesDict = root[@"notes"];
            for (id nid in notesDict) {
                id entry = notesDict[nid];
                if ([nid isKindOfClass:NSString.class] && [entry isKindOfClass:NSDictionary.class]) {
                    NSMutableDictionary<NSString *, NSString *> *clean = [NSMutableDictionary dictionary];
                    for (id k in (NSDictionary *)entry) {
                        id v = entry[k];
                        if ([k isKindOfClass:NSString.class] &&
                            ![k isEqual:@"palette"] && ![k isEqual:@"color"]) {
                            clean[k] = [v isKindOfClass:NSString.class] ? v : [v description];
                        }
                    }
                    if (clean.count) stateNotes[nid] = clean;
                }
            }
        }
    }

    NSArray<NSURL *> *files = [NSFileManager.defaultManager contentsOfDirectoryAtURL:_directory
        includingPropertiesForKeys:@[NSURLIsRegularFileKey, NSURLIsSymbolicLinkKey, NSURLCreationDateKey, NSURLFileSizeKey]
        options:NSDirectoryEnumerationSkipsHiddenFiles error:error];
    if (!files) return NO;

    NSMutableArray<JNRecord *> *items = [NSMutableArray array];
    NSMutableSet<NSString *> *seenIDs = [NSMutableSet set];
    NSMutableDictionary<NSString *, NSString *> *versions = [NSMutableDictionary dictionary];

    for (NSURL *file in files) {
        if (![file.pathExtension.lowercaseString isEqual:@"md"]) continue;
        NSNumber *regular = nil, *symlink = nil;
        if (![file getResourceValue:&regular forKey:NSURLIsRegularFileKey error:error] ||
            ![file getResourceValue:&symlink forKey:NSURLIsSymbolicLinkKey error:error]) return NO;
        if (!regular.boolValue || symlink.boolValue) continue;

        NSString *filename = file.lastPathComponent;
        NSString *stem = filename.stringByDeletingPathExtension;
        NSNumber *size = nil;
        [file getResourceValue:&size forKey:NSURLFileSizeKey error:NULL];
        if (size && size.unsignedLongLongValue == 0) continue;

        NSString *fileVer = version(file);
        if (size.unsignedLongLongValue > 64 * 1024 * 1024) {
            JNRecord *rec = [JNRecord new];
            rec.identifier = stem;
            rec.filename = filename;
            rec.displayTitle = stem;
            rec.persisted = YES;
            versions[rec.identifier] = fileVer;
            [items addObject:rec];
            continue;
        }

        NSData *data = [NSData dataWithContentsOfURL:file];
        if (!data || ![[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding]) {
            JNRecord *rec = [JNRecord new];
            rec.identifier = stem;
            rec.filename = filename;
            rec.displayTitle = stem;
            rec.persisted = YES;
            versions[rec.identifier] = fileVer;
            [items addObject:rec];
            continue;
        }

        MdDoc doc;
        if (md_doc_parse(data.bytes, data.length, &doc) != MD_OK) {
            md_doc_free(&doc);
            continue;
        }

        NSString *rawTitle = doc.title ? [NSString stringWithUTF8String:doc.title] : @"";
        NSString *rawBody = [[NSString alloc] initWithBytes:md_doc_body(&doc) length:doc.body_len encoding:NSUTF8StringEncoding] ?: @"";
        if (!trimWhitespace(rawTitle).length && !trimWhitespace(rawBody).length) {
            md_doc_free(&doc);
            continue;
        }

        NSString *candidateID = (doc.id && doc.id[0]) ? [NSString stringWithUTF8String:doc.id] : stem;
        if (!candidateID.length || [seenIDs containsObject:candidateID]) {
            candidateID = stem;
            NSUInteger suffix = 2;
            while ([seenIDs containsObject:candidateID]) {
                candidateID = [NSString stringWithFormat:@"%@~%lu", stem, (unsigned long)suffix++];
            }
        }
        [seenIDs addObject:candidateID];

        JNRecord *record = [JNRecord new];
        record.identifier = candidateID;
        record.filename = filename;
        record.persisted = YES;
        record.settings = stateNotes[candidateID] ? [stateNotes[candidateID] mutableCopy] : [NSMutableDictionary dictionary];
        populateRecordFromDoc(record, &doc, filename);

        unsigned createdYMD = 0;
        if (doc.created && strlen(doc.created) >= 10) {
            char datePrefix[11];
            memcpy(datePrefix, doc.created, 10);
            datePrefix[10] = '\0';
            md_doc_date_to_ymd(datePrefix, &createdYMD);
        }
        if (date_valid(createdYMD)) {
            record.createdDay = createdYMD;
        } else {
            unsigned idDay = candidateID.length >= 8 ? (unsigned)[[candidateID substringToIndex:8] integerValue] : 0;
            if (date_valid(idDay)) {
                record.createdDay = idDay;
            } else {
                NSDate *created = nil;
                if ([file getResourceValue:&created forKey:NSURLCreationDateKey error:NULL] && created) {
                    NSDateComponents *c = [[[NSCalendar alloc] initWithCalendarIdentifier:NSCalendarIdentifierGregorian]
                        components:NSCalendarUnitYear|NSCalendarUnitMonth|NSCalendarUnitDay fromDate:created];
                    record.createdDay = (NSUInteger)(c.year * 10000 + c.month * 100 + c.day);
                }
            }
        }

        md_doc_free(&doc);
        versions[record.identifier] = fileVer;
        [items addObject:record];
    }

    [items sortUsingComparator:^NSComparisonResult(JNRecord *a, JNRecord *b) {
        return a.createdDay == b.createdDay
            ? [b.identifier compare:a.identifier]
            : (a.createdDay > b.createdDay ? NSOrderedAscending : NSOrderedDescending);
    }];

    if (![stateVersion isEqual:version(stateURL)]) {
        return fail(error, @"Metadata changed while it was being read. Try reloading again.");
    }

    _stateApp = stateApp;
    _stateNotes = stateNotes;
    _items = items;
    _stateSnapshot = stateData;
    _stateVersion = stateVersion;
    [self rememberState];
    _versions = versions;
    return YES;
}

- (JNRecord *)newRecord {
    return [JNRecord new];
}

- (nullable NSAttributedString *)read:(JNRecord *)record error:(NSError **)error {
    NSURL *url = [self URLForRecord:record];
    NSString *fileVersion = version(url);
    NSNumber *size = nil;
    if (![url getResourceValue:&size forKey:NSURLFileSizeKey error:error]) return nil;
    if (size.unsignedLongLongValue > 64 * 1024 * 1024) {
        fail(error, @"The note is too large.");
        return nil;
    }
    NSData *data = [NSData dataWithContentsOfURL:url options:0 error:error];
    if (!data) return nil;
    NSString *utf8Check = [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
    if (!utf8Check) {
        if (error) {
            *error = [NSError errorWithDomain:NSCocoaErrorDomain
                                         code:NSFileReadInapplicableStringEncodingError
                                     userInfo:@{NSFilePathErrorKey: url.path}];
        }
        return nil;
    }
    if (![fileVersion isEqual:version(url)]) {
        fail(error, @"The note changed while it was being read. Try reopening it.");
        return nil;
    }
    _versions[record.identifier] = fileVersion;

    MdDoc doc;
    if (md_doc_parse(data.bytes, data.length, &doc) != MD_OK) {
        md_doc_free(&doc);
        fail(error, @"The note could not be parsed.");
        return nil;
    }
    populateRecordFromDoc(record, &doc, record.filename);
    NSAttributedString *attributed = JNMarkdownToAttributedString(md_doc_body(&doc), doc.body_len, NSColor.blackColor);
    md_doc_free(&doc);
    return attributed;
}

- (BOOL)saveMetadata:(NSError **)error {
    NSURL *url = [_directory URLByAppendingPathComponent:kStateFileName];
    if (![version(url) isEqual:_stateVersion]) {
        return fail(error, @"Archive metadata changed outside Jotilla. Reload the archive before editing further.");
    }
    NSMutableDictionary *cleanNotes = [NSMutableDictionary dictionary];
    for (NSString *nid in _stateNotes) {
        NSDictionary *entry = _stateNotes[nid];
        if (entry.count) cleanNotes[nid] = entry;
    }
    NSDictionary *payload = @{
        @"app": _stateApp ?: @{},
        @"notes": cleanNotes
    };
    NSData *data = [NSJSONSerialization dataWithJSONObject:payload options:NSJSONWritingSortedKeys error:error];
    if (!data) return NO;
    if ([data isEqual:_stateSnapshot]) {
        [self rememberState];
        return YES;
    }
    if (!JNWrite(data, url, error)) return NO;
    _stateSnapshot = data;
    _stateVersion = version(url);
    [self rememberState];
    return YES;
}

- (nullable NSData *)serializedMarkdownFor:(JNRecord *)record text:(NSAttributedString *)text error:(NSError **)error {
    NSString *bodyMarkdown = JNAttributedStringToMarkdown(text);
    MdDoc doc;
    md_doc_init(&doc);

    if (record.identifier.length) md_doc_set_id(&doc, record.identifier.UTF8String);
    if (record.title.length) md_doc_set_title(&doc, record.title.UTF8String);

    NSString *nowISO = JNFormatUTCTimestamp(NSDate.date);
    NSString *created = record.createdISO.length ? record.createdISO : nowISO;
    NSString *updated = record.updatedISO.length ? record.updatedISO : nowISO;
    md_doc_set_created(&doc, created.UTF8String);
    md_doc_set_updated(&doc, updated.UTF8String);

    if (record.day && date_valid((unsigned)record.day)) {
        char dateBuf[11];
        if (md_doc_ymd_to_date((unsigned)record.day, dateBuf)) {
            md_doc_set_date(&doc, dateBuf);
        }
    }

    if (record.tags.length) {
        for (NSString *tag in [record.tags componentsSeparatedByString:@";"]) {
            if (tag.length) md_doc_add_tag(&doc, tag.UTF8String);
        }
    }

    NSInteger palette = [record.settings[@"palette"] integerValue];
    NSInteger color = [record.settings[@"color"] integerValue];
    NSString *colorName = JNColorNameForPalette(palette, color);
    md_doc_set_color(&doc, colorName.UTF8String);

    for (NSArray<NSString *> *pair in record.yamlExtras) {
        if (pair.count == 2) {
            md_doc_set_extra(&doc, pair[0].UTF8String, pair[1].UTF8String);
        }
    }

    NSData *bodyUTF8 = [bodyMarkdown dataUsingEncoding:NSUTF8StringEncoding];
    if (!bodyUTF8) {
        md_doc_free(&doc);
        fail(error, @"The text could not be encoded.");
        return nil;
    }
    if (md_doc_set_body(&doc, bodyUTF8.bytes, bodyUTF8.length) != MD_OK) {
        md_doc_free(&doc);
        fail(error, @"Not enough memory to prepare the note.");
        return nil;
    }

    char *outBuf = NULL;
    size_t outLen = 0;
    MdResult res = md_doc_serialize(&doc, &outBuf, &outLen);
    md_doc_free(&doc);
    if (res != MD_OK || !outBuf) {
        free(outBuf);
        fail(error, @"The note could not be serialized.");
        return nil;
    }
    NSData *result = [NSData dataWithBytesNoCopy:outBuf length:outLen freeWhenDone:YES];
    return result;
}

- (BOOL)save:(JNRecord *)record text:(NSAttributedString *)text error:(NSError **)error {
    NSURL *url = [self URLForRecord:record];
    NSString *expected = _versions[record.identifier] ?: @"missing";
    if (![version(url) isEqual:expected]) {
        return fail(error, @"This note changed outside Jotilla. Export your edit as a copy, then reload the archive.");
    }
    if (![version([_directory URLByAppendingPathComponent:kStateFileName]) isEqual:_stateVersion]) {
        return fail(error, @"Archive metadata changed outside Jotilla. Export your edit as a copy, then reload the archive.");
    }

    NSString *bodyMarkdown = JNAttributedStringToMarkdown(text);
    if (!trimWhitespace(record.title).length && !trimWhitespace(bodyMarkdown).length) {
        if ([expected isEqual:@"missing"]) return YES;
        if (![self remove:record error:error]) return NO;
        record.day = 0;
        return YES;
    }

    NSString *nowISO = JNFormatUTCTimestamp(NSDate.date);
    if (!record.createdISO.length) record.createdISO = nowISO;
    record.updatedISO = nowISO;

    NSData *mdData = [self serializedMarkdownFor:record text:text error:error];
    if (!mdData) return NO;
    if (!JNWrite(mdData, url, error)) return NO;

    _versions[record.identifier] = version(url);
    record.persisted = YES;
    record.hasFrontmatter = YES;
    ++record.revision;

    MdDoc titleDoc;
    md_doc_init(&titleDoc);
    if (record.title.length) md_doc_set_title(&titleDoc, record.title.UTF8String);
    NSData *bodyUTF8 = [bodyMarkdown dataUsingEncoding:NSUTF8StringEncoding];
    if (bodyUTF8.length) md_doc_set_body(&titleDoc, bodyUTF8.bytes, bodyUTF8.length);
    char *derived = NULL;
    if (md_doc_derive_title(&titleDoc, NULL, &derived) == MD_OK && derived) {
        record.displayTitle = [NSString stringWithUTF8String:derived] ?: @"";
        free(derived);
    } else {
        record.displayTitle = record.title;
    }
    md_doc_free(&titleDoc);

    if (![_items containsObject:record]) [_items addObject:record];

    NSMutableDictionary<NSString *, NSString *> *uiState = uiStateFromSettings(record.settings);
    if (uiState.count) {
        _stateNotes[record.identifier] = uiState;
    } else {
        [_stateNotes removeObjectForKey:record.identifier];
    }

    NSDictionary *savedNote = _savedState[@"notes"][record.identifier] ?: @{};
    NSDictionary *savedApp = _savedState[@"app"] ?: @{};
    if ([uiState isEqual:savedNote] && [_stateApp isEqual:savedApp]) {
        return YES;
    }
    return [self saveMetadata:error];
}

- (BOOL)remove:(JNRecord *)record error:(NSError **)error {
    if (![version([_directory URLByAppendingPathComponent:kStateFileName]) isEqual:_stateVersion]) {
        return fail(error, @"Archive metadata changed outside Jotilla. Reload before removing notes.");
    }
    NSURL *url = [self URLForRecord:record];
    NSURL *trash = nil;
    BOOL trashedFile = NO;
    if ([NSFileManager.defaultManager fileExistsAtPath:url.path]) {
        if (![NSFileManager.defaultManager trashItemAtURL:url resultingItemURL:&trash error:error]) {
            return NO;
        }
        trashedFile = YES;
    }
    NSUInteger index = [_items indexOfObject:record];
    NSMutableDictionary *savedNoteState = _stateNotes[record.identifier];
    [_items removeObject:record];
    [_stateNotes removeObjectForKey:record.identifier];
    if (![self saveMetadata:error]) {
        if (index != NSNotFound) [_items insertObject:record atIndex:index];
        if (savedNoteState) _stateNotes[record.identifier] = savedNoteState;
        if (trashedFile && trash) [NSFileManager.defaultManager moveItemAtURL:trash toURL:url error:NULL];
        return NO;
    }
    [_versions removeObjectForKey:record.identifier];
    record.persisted = NO;
    return YES;
}

/* Copy into an exclusively locked empty archive. The caller changes its
   preference only after this returns, then removes verified original files. */
- (JNStore *)copyToDirectory:(NSURL *)directory error:(NSError **)error {
    directory = directory.URLByStandardizingPath.URLByResolvingSymlinksInPath;
    NSString *sourcePrefix = [_directory.path stringByAppendingString:@"/"];
    NSString *targetPrefix = [directory.path stringByAppendingString:@"/"];
    if ([sourcePrefix hasPrefix:targetPrefix] || [targetPrefix hasPrefix:sourcePrefix]) {
        fail(error, @"Choose a separate folder, outside the current archive and its parent folders.");
        return nil;
    }
    JNStore *next = [[JNStore alloc] initWithDirectory:directory error:error];
    if (!next) return nil;
    NSFileManager *fm = NSFileManager.defaultManager;
    NSArray *existing = [fm contentsOfDirectoryAtURL:directory includingPropertiesForKeys:nil options:0 error:error];
    if (!existing) return nil;
    for (NSURL *file in existing) {
        if (![@[@".jotila.lock", @".DS_Store"] containsObject:file.lastPathComponent]) {
            fail(error, @"To move the archive, choose an empty folder.");
            return nil;
        }
    }
    NSArray *files = [fm contentsOfDirectoryAtURL:_directory includingPropertiesForKeys:@[NSURLIsRegularFileKey, NSURLIsSymbolicLinkKey] options:0 error:error];
    if (!files) return nil;
    NSMutableArray *copied = [NSMutableArray array];
    BOOL ok = YES;
    for (NSURL *file in files) {
        if ([@[@".jotila.lock", @".DS_Store"] containsObject:file.lastPathComponent]) continue;
        NSNumber *regular = nil, *link = nil;
        if (![file getResourceValue:&regular forKey:NSURLIsRegularFileKey error:error] ||
            ![file getResourceValue:&link forKey:NSURLIsSymbolicLinkKey error:error]) { ok = NO; break; }
        if (!regular.boolValue || link.boolValue) {
            fail(error, @"The archive contains a folder or symbolic link. Move it separately before transferring the archive.");
            ok = NO; break;
        }
        NSURL *target = [directory URLByAppendingPathComponent:file.lastPathComponent];
        if (![fm copyItemAtURL:file toURL:target error:error]) { ok = NO; break; }
        [copied addObject:target];
        int fd = open(target.fileSystemRepresentation, O_RDONLY);
        int status = fd < 0 ? -1 : fsync(fd);
        if (fd >= 0) close(fd);
        if (status || ![fm contentsEqualAtPath:file.path andPath:target.path]) {
            fail(error, @"An archive copy could not be verified. The original archive is unchanged.");
            ok = NO; break;
        }
    }
    if (ok) ok = [next reload:error];
    if (!ok) {
        for (NSURL *target in copied) [fm removeItemAtURL:target error:NULL];
        return nil;
    }
    return next;
}

- (BOOL)removeTransferredFiles:(JNStore *)destination error:(NSError **)error {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSArray *files = [fm contentsOfDirectoryAtURL:_directory includingPropertiesForKeys:nil options:0 error:error];
    if (!files) return NO;
    for (NSURL *file in files) {
        if ([@[@".jotila.lock", @".DS_Store"] containsObject:file.lastPathComponent]) continue;
        NSURL *copy = [destination.directory URLByAppendingPathComponent:file.lastPathComponent];
        if (![fm contentsEqualAtPath:file.path andPath:copy.path]) {
            return fail(error, @"The new archive is active. A changed original has been kept in the previous folder.");
        }
        if (![fm removeItemAtURL:file error:error]) return NO;
    }
    return YES;
}
@end
