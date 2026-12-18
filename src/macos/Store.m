#import "Store.h"
#import "MarkdownBridge.h"
#import <CommonCrypto/CommonDigest.h>
#include "../core/config_routes.h"
#include "../date.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdlib.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

static NSString *const kLocalConfigFileName = @"local_config.json";
static NSString *const kDefaultRelativeInbox = @"Jotilla-MD/Inbox";

NSURL *JNProfileRoot(NSURL *support) {
    NSURL *current = [support URLByAppendingPathComponent:@"Jotilla-MD" isDirectory:YES];
    NSURL *previous = [support URLByAppendingPathComponent:@"Jotilla" isDirectory:YES];
    NSURL *older = [support URLByAppendingPathComponent:@"Jotila" isDirectory:YES];
    NSFileManager *files = NSFileManager.defaultManager;
    /* Retain an established profile in place, including a disconnected archive
       reference. An explicit new profile always takes priority. */
    if ([files fileExistsAtPath:current.path]) return current;
    if ([files fileExistsAtPath:previous.path]) return previous;
    if ([files fileExistsAtPath:older.path]) return older;
    return current;
}

static NSError *failure(NSString *message) {
    return [NSError errorWithDomain:@"Jotilla" code:1 userInfo:@{NSLocalizedDescriptionKey:message}];
}
static BOOL fail(NSError **error, NSString *message) {
    if (error) *error = failure(message);
    return NO;
}
static NSString *cfgErrorMessage(CfgResult r, NSString *fallback) {
    switch (r) {
    case CFG_ERR_NOMEM: return @"Not enough memory to process configuration.";
    case CFG_ERR_SYNTAX: return @"The configuration JSON file is invalid.";
    case CFG_ERR_INVALID_PATH: return @"The folder path is invalid.";
    case CFG_ERR_NO_SYNC_ROOT: return @"No sync root folder is configured.";
    case CFG_ERR_COLLISION: return @"Too many conflicting note filenames in the destination folder.";
    default: return fallback;
    }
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

static NSURL *canonicalFolderURL(NSURL *url) {
    NSURL *resolved = url.URLByStandardizingPath.URLByResolvingSymlinksInPath;
    if (!resolved.path.length) return url;
    return [NSURL fileURLWithPath:resolved.path isDirectory:YES];
}

static BOOL isRegularFileAtURL(NSURL *url) {
    BOOL isDir = NO;
    return [NSFileManager.defaultManager fileExistsAtPath:url.path isDirectory:&isDir] && !isDir;
}

static BOOL isDirectoryAtURL(NSURL *url) {
    BOOL isDir = NO;
    return [NSFileManager.defaultManager fileExistsAtPath:url.path isDirectory:&isDir] && isDir;
}

static BOOL isCloudFolderName(NSString *name) {
    return [name caseInsensitiveCompare:@"Jotilla-MD"] == NSOrderedSame ||
           [name caseInsensitiveCompare:@"Jotilla"] == NSOrderedSame;
}

static NSURL * _Nullable resolveRoutesFileURLForSyncRoot(const char *syncRootUTF8) {
    if (!syncRootUTF8 || !syncRootUTF8[0]) return nil;
    char *primaryPath = NULL;
    if (cfg_routes_file_path(syncRootUTF8, CFG_SEP_POSIX, &primaryPath) != CFG_OK || !primaryPath) {
        free(primaryPath);
        return nil;
    }
    NSURL *primaryURL = [NSURL fileURLWithPath:[NSString stringWithUTF8String:primaryPath] isDirectory:NO];
    free(primaryPath);
    if (isRegularFileAtURL(primaryURL)) return primaryURL;

    char *legacyPath = NULL;
    if (cfg_legacy_routes_file_path(syncRootUTF8, CFG_SEP_POSIX, &legacyPath) == CFG_OK && legacyPath) {
        NSURL *legacyURL = [NSURL fileURLWithPath:[NSString stringWithUTF8String:legacyPath] isDirectory:NO];
        free(legacyPath);
        if (isRegularFileAtURL(legacyURL)) return legacyURL;
    } else {
        free(legacyPath);
    }
    return primaryURL;
}

static NSURL *resolveEffectiveSyncRootURL(NSURL *pickedURL) {
    NSURL *canon = canonicalFolderURL(pickedURL);
    NSURL *directMD = [[canon URLByAppendingPathComponent:@"Jotilla-MD" isDirectory:YES]
                       URLByAppendingPathComponent:@"routes.json" isDirectory:NO];
    if (isRegularFileAtURL(directMD)) return canon;
    NSURL *directLegacy = [[canon URLByAppendingPathComponent:@"Jotilla" isDirectory:YES]
                           URLByAppendingPathComponent:@"routes.json" isDirectory:NO];
    if (isRegularFileAtURL(directLegacy)) return canon;

    if (isCloudFolderName(canon.lastPathComponent) &&
        isRegularFileAtURL([canon URLByAppendingPathComponent:@"routes.json" isDirectory:NO])) {
        NSURL *parent = canonicalFolderURL(canon.URLByDeletingLastPathComponent);
        if (parent.path.length && ![parent.path isEqualToString:canon.path] && isDirectoryAtURL(parent)) {
            return parent;
        }
    }

    NSURL *parent = canonicalFolderURL(canon.URLByDeletingLastPathComponent);
    if (parent.path.length && ![parent.path isEqualToString:canon.path] &&
        isCloudFolderName(parent.lastPathComponent) &&
        isRegularFileAtURL([parent URLByAppendingPathComponent:@"routes.json" isDirectory:NO])) {
        NSURL *grandparent = canonicalFolderURL(parent.URLByDeletingLastPathComponent);
        if (grandparent.path.length && ![grandparent.path isEqualToString:parent.path] && isDirectoryAtURL(grandparent)) {
            return grandparent;
        }
    }
    return canon;
}

static NSArray<NSString *> *sharedTagsArrayFromCfg(const CfgSharedRoutes *shared) {
    if (!shared || !shared->tag_count) return @[];
    NSMutableArray<NSString *> *arr = [NSMutableArray arrayWithCapacity:shared->tag_count];
    for (size_t i = 0; i < shared->tag_count; ++i) {
        if (!shared->tags[i]) continue;
        NSString *s = [NSString stringWithUTF8String:shared->tags[i]];
        if (s.length) [arr addObject:s];
    }
    return [arr copy];
}

static NSString *canonicalPathKey(NSString *path) {
    char *norm = NULL;
    if (cfg_path_normalize(path.UTF8String, CFG_SEP_POSIX, &norm) == CFG_OK && norm) {
        NSString *key = [[NSString stringWithUTF8String:norm] lowercaseStringWithLocale:[NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"]];
        free(norm);
        if (key) return key;
    }
    return [path lowercaseStringWithLocale:[NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"]] ?: @"";
}

static NSString *canonicalFolderKey(NSURL *url) {
    return canonicalPathKey(canonicalFolderURL(url).path);
}

static NSString *canonicalFilePath(NSURL *url) {
    NSURL *parent = canonicalFolderURL(url.URLByDeletingLastPathComponent);
    NSString *name = url.lastPathComponent;
    return name.length ? [parent URLByAppendingPathComponent:name isDirectory:NO].path : parent.path;
}

static NSString *sha256Hex(NSData *data) {
    unsigned char digest[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256(data.bytes, (CC_LONG)data.length, digest);
    char hex[CC_SHA256_DIGEST_LENGTH * 2 + 1];
    static const char kHex[] = "0123456789abcdef";
    for (size_t i = 0; i < CC_SHA256_DIGEST_LENGTH; ++i) {
        hex[i * 2] = kHex[(digest[i] >> 4) & 0xF];
        hex[i * 2 + 1] = kHex[digest[i] & 0xF];
    }
    hex[CC_SHA256_DIGEST_LENGTH * 2] = '\0';
    return [NSString stringWithUTF8String:hex];
}

typedef struct {
    __unsafe_unretained NSURL *dir;
    __unsafe_unretained NSString *selfFilenameNFC; /* lowercased NFC, or nil */
    BOOL hasSelfStat;
    dev_t selfDev;
    ino_t selfIno;
} JNCollisionContext;

static bool fileExistsInDirectoryExcludingSelf(const char *filename, void *ctx) {
    JNCollisionContext *c = (JNCollisionContext *)ctx;
    NSString *name = [NSString stringWithUTF8String:filename];
    if (!name.length) return false;
    NSURL *candidate = [c->dir URLByAppendingPathComponent:name];
    if (![NSFileManager.defaultManager fileExistsAtPath:candidate.path]) return false;
    if (c->selfFilenameNFC.length) {
        NSLocale *posix = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
        NSString *candKey = [[name precomposedStringWithCanonicalMapping] lowercaseStringWithLocale:posix];
        if ([candKey isEqualToString:c->selfFilenameNFC]) {
            if (!c->hasSelfStat) return false;
            struct stat st;
            if (lstat(candidate.fileSystemRepresentation, &st) == 0 &&
                st.st_dev == c->selfDev && st.st_ino == c->selfIno) {
                return false;
            }
        }
    }
    return true;
}

static bool fileExistsInDirectory(const char *filename, void *ctx) {
    JNCollisionContext c = { (__bridge NSURL *)ctx, nil, NO, 0, 0 };
    return fileExistsInDirectoryExcludingSelf(filename, &c);
}

BOOL JNWrite(NSData *data, NSURL *url, NSError **error) {
    NSURL *parentURL = url.URLByDeletingLastPathComponent;
    NSString *pattern = [parentURL.path stringByAppendingPathComponent:@".jotilla-tmp.XXXXXX"];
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
    if (!saved && fsync(fd)) {
        if (errno != EINVAL && errno != ENOTSUP) saved = errno;
    }
    if (fd >= 0 && close(fd) && !saved) saved = errno;
    if (!saved) {
        for (int attempt = 0; attempt < 3; ++attempt) {
            if (rename(temporary, url.fileSystemRepresentation) == 0) {
                saved = 0;
                break;
            }
            saved = errno;
            if (saved != EBUSY && saved != EAGAIN) break;
            usleep(15000);
        }
    }
    if (saved && fd >= 0) unlink(temporary);
    free(temporary);
    if (!saved) {
        int parent = open(parentURL.fileSystemRepresentation, O_RDONLY);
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

static void populateRecordFromDoc(JNRecord *record, const MdDoc *doc, NSString *filenameHint, NSString * _Nullable inferredTag) {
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
    } else if (inferredTag.length && (!doc->has_frontmatter || doc->tag_count == 0)) {
        record.tags = inferredTag;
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

static BOOL isJotillaIdentifier(NSString *ident) {
    if (ident.length != 20) return NO;
    if ([ident characterAtIndex:8] != '-' || [ident characterAtIndex:15] != '-') return NO;
    for (NSUInteger i = 0; i < 20; ++i) {
        if (i == 8 || i == 15) continue;
        unichar c = [ident characterAtIndex:i];
        if (i < 15) {
            if (c < '0' || c > '9') return NO;
        } else {
            BOOL isHex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
            if (!isHex) return NO;
        }
    }
    return YES;
}

static NSString * _Nullable datePrefixForRecord(JNRecord *record) {
    if (isJotillaIdentifier(record.identifier)) {
        return [record.identifier substringToIndex:8];
    }
    if (record.createdDay && date_valid((unsigned)record.createdDay)) {
        return [NSString stringWithFormat:@"%08lu", (unsigned long)record.createdDay];
    }
    return nil;
}

static BOOL isManagedFilename(JNRecord *record, BOOL isNewFile) {
    if (!isJotillaIdentifier(record.identifier)) return NO;
    if (isNewFile || !record.filename.length) return YES;
    NSLocale *posix = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
    NSString *fnLower = [[record.filename precomposedStringWithCanonicalMapping] lowercaseStringWithLocale:posix];
    NSString *idLower = [record.identifier lowercaseStringWithLocale:posix];
    if ([fnLower isEqualToString:[idLower stringByAppendingString:@".md"]] ||
        [fnLower hasPrefix:[idLower stringByAppendingString:@"-"]]) {
        return YES;
    }
    NSString *datePrefix = datePrefixForRecord(record);
    if (datePrefix.length &&
        [fnLower hasPrefix:[[datePrefix stringByAppendingString:@" - "] lowercaseStringWithLocale:posix]]) {
        return YES;
    }
    return NO;
}

static NSString *sanitizedTitleComponent(NSString *rawTitle) {
    if (!rawTitle.length) return @"";
    NSString *norm = [rawTitle precomposedStringWithCanonicalMapping];
    NSCharacterSet *ws = NSCharacterSet.whitespaceAndNewlineCharacterSet;
    NSMutableString *out = [NSMutableString stringWithCapacity:norm.length];
    unichar lastChar = 0;
    for (NSUInteger i = 0; i < norm.length; ++i) {
        unichar c = [norm characterAtIndex:i];
        unichar mapped = c;
        if (c == '\r' || c == '\n' || c == '\t' || [ws characterIsMember:c]) {
            mapped = ' ';
        } else if (c < 0x20 || c == 0x7F ||
                   c == '<' || c == '>' || c == ':' || c == '"' ||
                   c == '/' || c == '\\' || c == '|' || c == '?' || c == '*') {
            mapped = '-';
        }
        if ((mapped == ' ' || mapped == '-') && mapped == lastChar) continue;
        [out appendFormat:@"%C", mapped];
        lastChar = mapped;
    }

    NSCharacterSet *trimSet = [NSCharacterSet characterSetWithCharactersInString:@" .-\t"];
    NSString *trimmed = [out stringByTrimmingCharactersInSet:trimSet];
    if (trimmed.length >= 3 && [trimmed.lowercaseString hasSuffix:@".md"]) {
        trimmed = [[trimmed substringToIndex:trimmed.length - 3] stringByTrimmingCharactersInSet:trimSet];
    }
    NSMutableString *clean = [trimmed mutableCopy];
    while (clean.length > 80 || [clean lengthOfBytesUsingEncoding:NSUTF8StringEncoding] > 180) {
        NSUInteger target = MIN(clean.length - 1, (NSUInteger)80);
        if (target == 0) {
            [clean setString:@""];
            break;
        }
        NSRange seq = [clean rangeOfComposedCharacterSequenceAtIndex:target];
        NSUInteger cut = (seq.location < clean.length && seq.location > 0) ? seq.location : target;
        [clean deleteCharactersInRange:NSMakeRange(cut, clean.length - cut)];
    }
    return [clean stringByTrimmingCharactersInSet:trimSet];
}

static NSString *desiredManagedFilename(JNRecord *record, NSString *derivedTitle) {
    NSString *cleanTitle = sanitizedTitleComponent(derivedTitle);
    NSString *datePrefix = datePrefixForRecord(record);
    if (cleanTitle.length && datePrefix.length) {
        return [NSString stringWithFormat:@"%@ - %@.md", datePrefix, cleanTitle];
    }
    return [record.identifier stringByAppendingPathExtension:@"md"];
}

@implementation JNFolderInfo
@end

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

@implementation JNExternalChangeSet
- (instancetype)init {
    if ((self = [super init])) {
        _addedRecords = @[];
        _updatedRecords = @[];
        _removedRecords = @[];
        _conflictedRecords = @[];
        _deletedConflictIDs = [NSSet set];
    }
    return self;
}
- (BOOL)hasChanges {
    return _routesChanged || _addedRecords.count || _updatedRecords.count || _removedRecords.count || _conflictedRecords.count;
}
@end

@implementation JNStore {
    NSURL *_localConfigURL;
    NSURL *_fallbackDirectory;
    NSURL *_syncRootURL;
    NSURL *_routesFileURL;
    NSString *_defaultRelativeDir;
    NSArray<JNFolderInfo *> *_folders;
    NSArray<JNFolderInfo *> *_configuredRoutes;
    NSArray<NSString *> *_sharedTags;
    CfgLocalConfig _localConfig;
    CfgSharedRoutes _sharedRoutes;
    NSMutableArray<JNRecord *> *_items;
    NSMutableDictionary<NSString *, NSString *> *_stateApp;
    NSMutableDictionary<NSString *, NSMutableDictionary<NSString *, NSString *> *> *_stateNotes;
    NSData *_stateSnapshot;
    NSString *_stateVersion;
    NSMutableDictionary<NSString *, NSString *> *_versions;
    NSMutableDictionary<NSString *, NSString *> *_hashes;
    NSMutableDictionary<NSString *, NSNumber *> *_selfDeletes;
    NSMutableDictionary<NSString *, NSDictionary *> *_pendingRelocations;
    NSString *_routesVersion;
    NSString *_routesHash;
    NSDictionary *_savedState;
    int _lock;
    BOOL _lastSaveConflict;
}

@synthesize directory = _directory, localConfigURL = _localConfigURL, syncRootURL = _syncRootURL,
            routesFileURL = _routesFileURL, defaultRelativeDir = _defaultRelativeDir,
            folders = _folders, configuredRoutes = _configuredRoutes, sharedTags = _sharedTags,
            lastSaveConflict = _lastSaveConflict;

- (nullable instancetype)initWithDirectory:(NSURL *)directory error:(NSError **)error {
    NSURL *canon = canonicalFolderURL(directory);
    NSURL *cfgURL = [canon URLByAppendingPathComponent:kLocalConfigFileName];
    return [self initWithLocalConfigURL:cfgURL fallbackDirectory:canon error:error];
}

- (nullable instancetype)initWithLocalConfigURL:(NSURL *)localConfigURL
                              fallbackDirectory:(nullable NSURL *)fallbackDirectory
                                          error:(NSError **)error {
    if (!(self = [super init])) return nil;
    _lock = -1;
    cfg_local_init(&_localConfig);
    cfg_shared_init(&_sharedRoutes);
    _defaultRelativeDir = kDefaultRelativeInbox;
    _folders = @[];
    _configuredRoutes = @[];
    _sharedTags = @[];
    _hashes = [NSMutableDictionary dictionary];
    _selfDeletes = [NSMutableDictionary dictionary];
    _pendingRelocations = [NSMutableDictionary dictionary];

    NSURL *cfgParent = canonicalFolderURL(localConfigURL.URLByDeletingLastPathComponent);
    if (![NSFileManager.defaultManager createDirectoryAtURL:cfgParent withIntermediateDirectories:YES attributes:nil error:error]) return nil;
    _localConfigURL = [cfgParent URLByAppendingPathComponent:localConfigURL.lastPathComponent];
    _fallbackDirectory = fallbackDirectory ? canonicalFolderURL(fallbackDirectory) : nil;

    /* Keep the lock name shared with older releases: two brands must never
       write to the same archive concurrently. */
    NSURL *lockURL = [cfgParent URLByAppendingPathComponent:@".jotila.lock"];
    _lock = open(lockURL.fileSystemRepresentation, O_CREAT | O_RDWR, 0600);
    if (_lock < 0 || flock(_lock, LOCK_EX | LOCK_NB)) {
        fail(error, @"This archive is unavailable or already open in another Jotilla MD process.");
        return nil;
    }
    if (![self reload:error]) return nil;
    return self;
}

- (void)dealloc {
    cfg_local_free(&_localConfig);
    cfg_shared_free(&_sharedRoutes);
    if (_lock >= 0) close(_lock);
}

- (NSArray<JNRecord *> *)records { return [_items copy]; }
- (NSMutableDictionary<NSString *, NSString *> *)preferences { return _stateApp; }

- (NSURL *)URLForRecord:(JNRecord *)record {
    NSString *name = record.filename.length ? record.filename : [record.identifier stringByAppendingPathExtension:@"md"];
    NSURL *dir = record.folderURL ?: _directory;
    return [dir URLByAppendingPathComponent:name];
}

- (NSURL *)URLFor:(JNRecord *)record extension:(NSString *)extension {
    if ([extension.lowercaseString isEqual:@"md"]) return [self URLForRecord:record];
    NSURL *dir = record.folderURL ?: _directory;
    return [dir URLByAppendingPathComponent:[record.identifier stringByAppendingPathExtension:extension]];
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

static BOOL buildCfgFromState(const CfgLocalConfig *base,
                              NSDictionary<NSString *, NSString *> *stateApp,
                              NSDictionary<NSString *, NSDictionary<NSString *, NSString *> *> *stateNotes,
                              CfgLocalConfig *outCfg,
                              NSError **error) {
    cfg_local_init(outCfg);
    if (base->sync_root && base->sync_root[0]) {
        CfgResult r = cfg_local_set_sync_root(outCfg, base->sync_root);
        if (r != CFG_OK) { fail(error, cfgErrorMessage(r, @"Invalid sync_root.")); cfg_local_free(outCfg); return NO; }
    }
    for (size_t i = 0; i < base->local_route_count; ++i) {
        CfgResult r = cfg_local_set_route(outCfg, base->local_routes[i].tag, base->local_routes[i].path);
        if (r != CFG_OK) { fail(error, cfgErrorMessage(r, @"Invalid local route.")); cfg_local_free(outCfg); return NO; }
    }

    NSArray<NSString *> *noteIDs = [stateNotes.allKeys sortedArrayUsingSelector:@selector(compare:)];
    for (NSString *nid in noteIDs) {
        NSDictionary<NSString *, NSString *> *entry = stateNotes[nid];
        if (!entry.count) continue;
        BOOL hasGeom = entry[@"mac_x"] && entry[@"mac_y"] && entry[@"mac_width"] && entry[@"mac_height"];
        int x = (int)llround([entry[@"mac_x"] doubleValue]);
        int y = (int)llround([entry[@"mac_y"] doubleValue]);
        int w = (int)llround([entry[@"mac_width"] doubleValue]);
        int h = (int)llround([entry[@"mac_height"] doubleValue]);
        BOOL hasOpen = entry[@"open"] != nil;
        bool isOpen = hasOpen ? [entry[@"open"] boolValue] : false;
        CfgResult r = cfg_local_set_window_state(outCfg, nid.UTF8String, hasGeom ? true : false, x, y, w, h, hasOpen ? true : false, isOpen);
        if (r != CFG_OK) { fail(error, cfgErrorMessage(r, @"Could not encode window state.")); cfg_local_free(outCfg); return NO; }

        NSArray<NSString *> *keys = [entry.allKeys sortedArrayUsingSelector:@selector(compare:)];
        for (NSString *k in keys) {
            if ([k isEqual:@"mac_x"] || [k isEqual:@"mac_y"] || [k isEqual:@"mac_width"] ||
                [k isEqual:@"mac_height"] || [k isEqual:@"open"] ||
                [k isEqual:@"palette"] || [k isEqual:@"color"] ||
                [k isEqual:@"x"] || [k isEqual:@"y"] || [k isEqual:@"w"] || [k isEqual:@"h"]) {
                continue;
            }
            NSString *val = entry[k];
            if (val) {
                r = cfg_local_set_window_extra(outCfg, nid.UTF8String, k.UTF8String, val.UTF8String);
                if (r != CFG_OK) { fail(error, cfgErrorMessage(r, @"Could not encode note UI metadata.")); cfg_local_free(outCfg); return NO; }
            }
        }
    }

    NSArray<NSString *> *appKeys = [stateApp.allKeys sortedArrayUsingSelector:@selector(compare:)];
    for (NSString *k in appKeys) {
        NSString *val = stateApp[k];
        if (val) {
            CfgResult r = cfg_local_set_app_state(outCfg, k.UTF8String, val.UTF8String);
            if (r != CFG_OK) { fail(error, cfgErrorMessage(r, @"Could not encode app preferences.")); cfg_local_free(outCfg); return NO; }
        }
    }
    return YES;
}

static NSData * _Nullable serializeLocalConfig(const CfgLocalConfig *cfg, NSError **error) {
    char *buf = NULL;
    size_t len = 0;
    CfgResult r = cfg_local_serialize(cfg, &buf, &len);
    if (r != CFG_OK || !buf) {
        free(buf);
        fail(error, cfgErrorMessage(r, @"Could not serialize local_config.json."));
        return nil;
    }
    return [NSData dataWithBytesNoCopy:buf length:len freeWhenDone:YES];
}

- (BOOL)writeSharedRoutes:(const CfgSharedRoutes *)shared atURL:(NSURL *)url error:(NSError **)error {
    NSURL *parent = url.URLByDeletingLastPathComponent;
    if (![NSFileManager.defaultManager createDirectoryAtURL:parent withIntermediateDirectories:YES attributes:nil error:error]) return NO;
    char *buf = NULL;
    size_t len = 0;
    CfgResult r = cfg_shared_serialize(shared, &buf, &len);
    if (r != CFG_OK || !buf) {
        free(buf);
        return fail(error, cfgErrorMessage(r, @"Could not serialize routes.json."));
    }
    NSData *data = [NSData dataWithBytesNoCopy:buf length:len freeWhenDone:YES];
    if (!JNWrite(data, url, error)) return NO;
    if (_routesFileURL && [canonicalPathKey(canonicalFilePath(url)) isEqual:canonicalPathKey(canonicalFilePath(_routesFileURL))]) {
        _routesVersion = version(url);
        _routesHash = sha256Hex(data);
    }
    return YES;
}

static void sortRecords(NSMutableArray<JNRecord *> *items) {
    [items sortUsingComparator:^NSComparisonResult(JNRecord *a, JNRecord *b) {
        return a.createdDay == b.createdDay
            ? [b.identifier compare:a.identifier]
            : (a.createdDay > b.createdDay ? NSOrderedAscending : NSOrderedDescending);
    }];
}

static NSUInteger resolveCreatedDay(const MdDoc *doc, NSString *candidateID, NSURL *file) {
    unsigned createdYMD = 0;
    if (doc && doc->created && strlen(doc->created) >= 10) {
        char datePrefix[11];
        memcpy(datePrefix, doc->created, 10);
        datePrefix[10] = '\0';
        md_doc_date_to_ymd(datePrefix, &createdYMD);
    }
    if (date_valid(createdYMD)) return createdYMD;

    unsigned idDay = candidateID.length >= 8 ? (unsigned)[[candidateID substringToIndex:8] integerValue] : 0;
    if (date_valid(idDay)) return idDay;

    NSDate *created = nil;
    if ([file getResourceValue:&created forKey:NSURLCreationDateKey error:NULL] && created) {
        NSDateComponents *c = [[[NSCalendar alloc] initWithCalendarIdentifier:NSCalendarIdentifierGregorian]
            components:NSCalendarUnitYear|NSCalendarUnitMonth|NSCalendarUnitDay fromDate:created];
        return (NSUInteger)(c.year * 10000 + c.month * 100 + c.day);
    }
    return 0;
}

static BOOL collectFoldersAndRoutes(const CfgLocalConfig *localCfg,
                                    const CfgSharedRoutes * _Nullable sharedCfg,
                                    NSURL *activeDir,
                                    NSArray<JNFolderInfo *> **outFolders,
                                    NSArray<JNFolderInfo *> **outConfiguredRoutes,
                                    NSError **error) {
    BOOL hasSync = (localCfg->sync_root && localCfg->sync_root[0] && sharedCfg != NULL);
    NSMutableArray<JNFolderInfo *> *folders = [NSMutableArray array];
    NSMutableSet<NSString *> *seenKeys = [NSMutableSet set];

    if (hasSync) {
        CfgFolderList cFolders;
        CfgResult cr = cfg_collect_folders(localCfg, sharedCfg, CFG_SEP_POSIX, true, &cFolders);
        if (cr != CFG_OK) {
            return fail(error, cfgErrorMessage(cr, @"Could not collect configured folders."));
        }
        for (size_t i = 0; i < cFolders.count; ++i) {
            const CfgFolderItem *it = &cFolders.items[i];
            NSString *resStr = [NSString stringWithUTF8String:it->resolved_dir];
            if (!resStr.length) continue;
            NSURL *dirURL = canonicalFolderURL([NSURL fileURLWithPath:resStr isDirectory:YES]);
            NSString *key = canonicalFolderKey(dirURL);
            if ([seenKeys containsObject:key]) continue;
            [seenKeys addObject:key];
            JNFolderInfo *info = [JNFolderInfo new];
            info.origin = (JNRouteOrigin)it->origin;
            info.routeTag = it->tag ? [NSString stringWithUTF8String:it->tag] : nil;
            info.directoryURL = dirURL;
            info.relativePath = it->relative_dir ? [NSString stringWithUTF8String:it->relative_dir] : nil;
            info.folderKey = key;
            if (info.origin == JNRouteOriginDefault) {
                info.displayName = dirURL.lastPathComponent.length ? dirURL.lastPathComponent : @"Inbox";
            } else {
                info.displayName = [NSString stringWithFormat:@"#%@ — %@", info.routeTag ?: @"", info.relativePath ?: dirURL.lastPathComponent];
            }
            [folders addObject:info];
        }
        cfg_folder_list_free(&cFolders);
    } else {
        JNFolderInfo *defInfo = [JNFolderInfo new];
        defInfo.origin = JNRouteOriginDefault;
        defInfo.directoryURL = activeDir;
        defInfo.folderKey = canonicalFolderKey(activeDir);
        defInfo.displayName = activeDir.lastPathComponent.length ? activeDir.lastPathComponent : @"Notes";
        [seenKeys addObject:defInfo.folderKey];
        [folders addObject:defInfo];

        CfgFolderList cFolders;
        if (cfg_collect_folders(localCfg, NULL, CFG_SEP_POSIX, true, &cFolders) == CFG_OK) {
            for (size_t i = 0; i < cFolders.count; ++i) {
                const CfgFolderItem *it = &cFolders.items[i];
                NSString *resStr = [NSString stringWithUTF8String:it->resolved_dir];
                if (!resStr.length) continue;
                NSURL *dirURL = canonicalFolderURL([NSURL fileURLWithPath:resStr isDirectory:YES]);
                NSString *key = canonicalFolderKey(dirURL);
                if ([seenKeys containsObject:key]) continue;
                [seenKeys addObject:key];
                JNFolderInfo *info = [JNFolderInfo new];
                info.origin = (JNRouteOrigin)it->origin;
                info.routeTag = it->tag ? [NSString stringWithUTF8String:it->tag] : nil;
                info.directoryURL = dirURL;
                info.folderKey = key;
                info.displayName = [NSString stringWithFormat:@"#%@ — %@", info.routeTag ?: @"", dirURL.lastPathComponent];
                [folders addObject:info];
            }
            cfg_folder_list_free(&cFolders);
        }
    }

    NSMutableArray<JNFolderInfo *> *configuredRoutes = [NSMutableArray array];
    if (hasSync) {
        for (size_t i = 0; i < sharedCfg->route_count; ++i) {
            const char *tag = sharedCfg->routes[i].tag;
            const char *rel = sharedCfg->routes[i].path;
            char *resolved = NULL;
            if (cfg_path_resolve(localCfg->sync_root, rel, CFG_SEP_POSIX, &resolved) != CFG_OK || !resolved) {
                free(resolved);
                continue;
            }
            NSURL *dirURL = canonicalFolderURL([NSURL fileURLWithPath:[NSString stringWithUTF8String:resolved] isDirectory:YES]);
            free(resolved);
            JNFolderInfo *info = [JNFolderInfo new];
            info.origin = JNRouteOriginShared;
            info.routeTag = [NSString stringWithUTF8String:tag];
            info.directoryURL = dirURL;
            info.relativePath = [NSString stringWithUTF8String:rel];
            info.folderKey = canonicalFolderKey(dirURL);
            info.shadowed = cfg_local_get_route(localCfg, tag) != NULL;
            info.displayName = info.relativePath ?: dirURL.path;
            [configuredRoutes addObject:info];
        }
    }
    for (size_t i = 0; i < localCfg->local_route_count; ++i) {
        const char *tag = localCfg->local_routes[i].tag;
        const char *absP = localCfg->local_routes[i].path;
        NSString *absStr = [NSString stringWithUTF8String:absP];
        if (!absStr.length) continue;
        NSURL *dirURL = canonicalFolderURL([NSURL fileURLWithPath:absStr isDirectory:YES]);
        JNFolderInfo *info = [JNFolderInfo new];
        info.origin = JNRouteOriginLocal;
        info.routeTag = [NSString stringWithUTF8String:tag];
        info.directoryURL = dirURL;
        info.folderKey = canonicalFolderKey(dirURL);
        info.displayName = dirURL.path;
        [configuredRoutes addObject:info];
    }

    *outFolders = [folders copy];
    *outConfiguredRoutes = [configuredRoutes copy];
    return YES;
}

- (BOOL)reload:(NSError **)error {
    NSString *stateVersion = version(_localConfigURL);
    NSData *stateData = [NSData dataWithContentsOfURL:_localConfigURL options:0 error:error];
    if (!stateData && [NSFileManager.defaultManager fileExistsAtPath:_localConfigURL.path]) return NO;
    if (error) *error = nil;
    if (stateData.length > 64 * 1024 * 1024) return fail(error, @"The local configuration file is too large.");

    CfgLocalConfig localCfg;
    cfg_local_init(&localCfg);
    if (stateData.length) {
        CfgResult r = cfg_local_parse(stateData.bytes, stateData.length, &localCfg);
        if (r != CFG_OK) {
            cfg_local_free(&localCfg);
            return fail(error, cfgErrorMessage(r, @"The local configuration file is invalid."));
        }
    }

    CfgSharedRoutes sharedCfg;
    cfg_shared_init(&sharedCfg);
    NSURL *syncRootURL = nil;
    NSURL *routesFileURL = nil;
    NSURL *activeDir = nil;
    NSString *routesVersion = nil;
    NSString *routesHash = nil;
    BOOL hasSync = (localCfg.sync_root && localCfg.sync_root[0]);

    if (hasSync) {
        NSString *srStr = [NSString stringWithUTF8String:localCfg.sync_root];
        NSURL *srURL = srStr ? canonicalFolderURL([NSURL fileURLWithPath:srStr isDirectory:YES]) : nil;
        BOOL isDir = NO;
        if (!srURL || ![NSFileManager.defaultManager fileExistsAtPath:srURL.path isDirectory:&isDir] || !isDir) {
            cfg_local_free(&localCfg);
            cfg_shared_free(&sharedCfg);
            return fail(error, @"The configured sync root is unavailable. Reconnect its drive or choose another folder in Sync & Folders.");
        }
        /* Re-normalize sync_root in memory so symlink aliases like /var vs /private/var match canonical URLs. */
        cfg_local_set_sync_root(&localCfg, srURL.path.UTF8String);
        syncRootURL = srURL;

        routesFileURL = resolveRoutesFileURLForSyncRoot(localCfg.sync_root);
        if (!routesFileURL) {
            cfg_local_free(&localCfg);
            cfg_shared_free(&sharedCfg);
            return fail(error, @"Could not resolve routes.json path.");
        }

        if ([NSFileManager.defaultManager fileExistsAtPath:routesFileURL.path]) {
            routesVersion = version(routesFileURL);
            NSData *routesData = [NSData dataWithContentsOfURL:routesFileURL options:0 error:error];
            if (!routesData) {
                cfg_local_free(&localCfg);
                cfg_shared_free(&sharedCfg);
                return NO;
            }
            if (routesData.length > 64 * 1024 * 1024) {
                cfg_local_free(&localCfg);
                cfg_shared_free(&sharedCfg);
                return fail(error, @"The shared routes.json file is too large.");
            }
            routesHash = sha256Hex(routesData);
            if (routesData.length) {
                CfgResult r = cfg_shared_parse(routesData.bytes, routesData.length, &sharedCfg);
                if (r != CFG_OK) {
                    cfg_local_free(&localCfg);
                    cfg_shared_free(&sharedCfg);
                    return fail(error, cfgErrorMessage(r, @"The shared routes.json file is invalid."));
                }
            }
        } else {
            routesVersion = @"missing";
        }

        const char *defRel = (sharedCfg.default_dir && sharedCfg.default_dir[0]) ? sharedCfg.default_dir : kDefaultRelativeInbox.UTF8String;
        char *defPath = NULL;
        CfgResult dr = cfg_path_resolve(localCfg.sync_root, defRel, CFG_SEP_POSIX, &defPath);
        if (dr != CFG_OK || !defPath) {
            free(defPath);
            cfg_local_free(&localCfg);
            cfg_shared_free(&sharedCfg);
            return fail(error, cfgErrorMessage(dr, @"Could not resolve default Inbox folder."));
        }
        activeDir = canonicalFolderURL([NSURL fileURLWithPath:[NSString stringWithUTF8String:defPath] isDirectory:YES]);
        free(defPath);
        if (![NSFileManager.defaultManager createDirectoryAtURL:activeDir withIntermediateDirectories:YES attributes:nil error:error]) {
            cfg_local_free(&localCfg);
            cfg_shared_free(&sharedCfg);
            return NO;
        }
    } else {
        if (!_fallbackDirectory) {
            cfg_local_free(&localCfg);
            cfg_shared_free(&sharedCfg);
            return fail(error, @"No notes folder is configured.");
        }
        activeDir = canonicalFolderURL(_fallbackDirectory);
        if (![NSFileManager.defaultManager createDirectoryAtURL:activeDir withIntermediateDirectories:YES attributes:nil error:error]) {
            cfg_local_free(&localCfg);
            cfg_shared_free(&sharedCfg);
            return NO;
        }
    }

    NSMutableDictionary<NSString *, NSString *> *stateApp = [NSMutableDictionary dictionary];
    for (size_t i = 0; i < localCfg.app_state_count; ++i) {
        NSString *k = [NSString stringWithUTF8String:localCfg.app_state[i].key];
        NSString *v = [NSString stringWithUTF8String:localCfg.app_state[i].value];
        if (k && v) stateApp[k] = v;
    }

    NSMutableDictionary<NSString *, NSMutableDictionary<NSString *, NSString *> *> *stateNotes = [NSMutableDictionary dictionary];
    for (size_t i = 0; i < localCfg.window_state_count; ++i) {
        const CfgWindowState *ws = &localCfg.window_states[i];
        NSString *nid = [NSString stringWithUTF8String:ws->note_id];
        if (!nid.length) continue;
        NSMutableDictionary<NSString *, NSString *> *clean = [NSMutableDictionary dictionary];
        if (ws->has_geometry) {
            clean[@"mac_x"] = @(ws->x).stringValue;
            clean[@"mac_y"] = @(ws->y).stringValue;
            clean[@"mac_width"] = @(ws->w).stringValue;
            clean[@"mac_height"] = @(ws->h).stringValue;
        }
        if (ws->has_open) {
            clean[@"open"] = ws->open ? @"1" : @"0";
        }
        for (size_t j = 0; j < ws->extra_count; ++j) {
            NSString *k = [NSString stringWithUTF8String:ws->extras[j].key];
            NSString *v = [NSString stringWithUTF8String:ws->extras[j].value];
            if (k.length && v && ![k isEqual:@"palette"] && ![k isEqual:@"color"]) {
                clean[k] = v;
            }
        }
        if (clean.count) stateNotes[nid] = clean;
    }

    NSArray<JNFolderInfo *> *folders = nil;
    NSArray<JNFolderInfo *> *configuredRoutes = nil;
    if (!collectFoldersAndRoutes(&localCfg, hasSync ? &sharedCfg : NULL, activeDir, &folders, &configuredRoutes, error)) {
        cfg_local_free(&localCfg);
        cfg_shared_free(&sharedCfg);
        return NO;
    }

    NSMutableArray<JNRecord *> *items = [NSMutableArray array];
    NSMutableSet<NSString *> *seenIDs = [NSMutableSet set];
    NSMutableDictionary<NSString *, NSString *> *versions = [NSMutableDictionary dictionary];
    NSMutableDictionary<NSString *, NSString *> *hashes = [NSMutableDictionary dictionary];

    for (JNFolderInfo *folder in folders) {
        BOOL isDir = NO;
        if (![NSFileManager.defaultManager fileExistsAtPath:folder.directoryURL.path isDirectory:&isDir] || !isDir) {
            continue;
        }
        NSArray<NSURL *> *files = [NSFileManager.defaultManager contentsOfDirectoryAtURL:folder.directoryURL
            includingPropertiesForKeys:@[NSURLIsRegularFileKey, NSURLIsSymbolicLinkKey, NSURLCreationDateKey, NSURLFileSizeKey]
            options:NSDirectoryEnumerationSkipsHiddenFiles error:error];
        if (!files) {
            cfg_local_free(&localCfg);
            cfg_shared_free(&sharedCfg);
            return NO;
        }

        const char *cInferred = cfg_infer_tag_for_folder(&localCfg, hasSync ? &sharedCfg : NULL, folder.directoryURL.path.UTF8String, true);
        NSString *inferredTag = cInferred ? [NSString stringWithUTF8String:cInferred] : nil;

        for (NSURL *file in files) {
            if (![file.pathExtension.lowercaseString isEqual:@"md"]) continue;
            NSNumber *regular = nil, *symlink = nil;
            if (![file getResourceValue:&regular forKey:NSURLIsRegularFileKey error:error] ||
                ![file getResourceValue:&symlink forKey:NSURLIsSymbolicLinkKey error:error]) {
                cfg_local_free(&localCfg);
                cfg_shared_free(&sharedCfg);
                return NO;
            }
            if (!regular.boolValue || symlink.boolValue) continue;

            NSString *filename = file.lastPathComponent;
            NSString *stem = filename.stringByDeletingPathExtension;
            NSNumber *size = nil;
            [file getResourceValue:&size forKey:NSURLFileSizeKey error:NULL];
            if (size && size.unsignedLongLongValue == 0) continue;

            NSString *fileVer = version(file);
            if (size.unsignedLongLongValue > 64 * 1024 * 1024) {
                NSString *candidateID = stem;
                NSUInteger suffix = 2;
                while ([seenIDs containsObject:candidateID]) {
                    candidateID = [NSString stringWithFormat:@"%@~%lu", stem, (unsigned long)suffix++];
                }
                [seenIDs addObject:candidateID];
                JNRecord *rec = [JNRecord new];
                rec.identifier = candidateID;
                rec.filename = filename;
                rec.displayTitle = stem;
                rec.persisted = YES;
                rec.folderURL = folder.directoryURL;
                rec.routeOrigin = folder.origin;
                rec.routeTag = inferredTag;
                rec.folderKey = folder.folderKey;
                versions[rec.identifier] = fileVer;
                [items addObject:rec];
                continue;
            }

            NSData *data = [NSData dataWithContentsOfURL:file];
            if (!data || ![[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding]) {
                NSString *candidateID = stem;
                NSUInteger suffix = 2;
                while ([seenIDs containsObject:candidateID]) {
                    candidateID = [NSString stringWithFormat:@"%@~%lu", stem, (unsigned long)suffix++];
                }
                [seenIDs addObject:candidateID];
                JNRecord *rec = [JNRecord new];
                rec.identifier = candidateID;
                rec.filename = filename;
                rec.displayTitle = stem;
                rec.persisted = YES;
                rec.folderURL = folder.directoryURL;
                rec.routeOrigin = folder.origin;
                rec.routeTag = inferredTag;
                rec.folderKey = folder.folderKey;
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
            record.folderURL = folder.directoryURL;
            record.routeOrigin = folder.origin;
            record.routeTag = inferredTag;
            record.folderKey = folder.folderKey;
            record.settings = stateNotes[candidateID] ? [stateNotes[candidateID] mutableCopy] : [NSMutableDictionary dictionary];
            populateRecordFromDoc(record, &doc, filename, inferredTag);

            NSUInteger createdDay = resolveCreatedDay(&doc, candidateID, file);
            if (createdDay) record.createdDay = createdDay;

            md_doc_free(&doc);
            versions[record.identifier] = fileVer;
            hashes[record.identifier] = sha256Hex(data);
            [items addObject:record];
        }
    }

    sortRecords(items);

    if (![stateVersion isEqual:version(_localConfigURL)]) {
        cfg_local_free(&localCfg);
        cfg_shared_free(&sharedCfg);
        return fail(error, @"Metadata changed while it was being read. Try reloading again.");
    }

    cfg_local_free(&_localConfig);
    cfg_shared_free(&_sharedRoutes);
    _localConfig = localCfg;
    _sharedRoutes = sharedCfg;
    _directory = activeDir;
    _syncRootURL = syncRootURL;
    _routesFileURL = routesFileURL;
    _routesVersion = routesVersion;
    _routesHash = routesHash;
    _defaultRelativeDir = (sharedCfg.default_dir && sharedCfg.default_dir[0])
                              ? ([NSString stringWithUTF8String:sharedCfg.default_dir] ?: kDefaultRelativeInbox)
                              : kDefaultRelativeInbox;
    _folders = [folders copy];
    _configuredRoutes = [configuredRoutes copy];
    _sharedTags = sharedTagsArrayFromCfg(&sharedCfg);

    _stateApp = stateApp;
    _stateNotes = stateNotes;
    _items = items;
    _stateSnapshot = stateData;
    _stateVersion = stateVersion;
    [self rememberState];
    _versions = versions;
    _hashes = hashes;
    [_selfDeletes removeAllObjects];
    [_pendingRelocations removeAllObjects];
    if (_syncRootURL && _routesFileURL && isRegularFileAtURL(_routesFileURL)) {
        [self syncAllTagsToShared];
    }
    return YES;
}

- (JNRecord *)newRecord {
    JNRecord *record = [JNRecord new];
    record.folderURL = _directory;
    record.routeOrigin = JNRouteOriginDefault;
    record.folderKey = canonicalFolderKey(_directory);
    return record;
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
    _hashes[record.identifier] = sha256Hex(data);

    MdDoc doc;
    if (md_doc_parse(data.bytes, data.length, &doc) != MD_OK) {
        md_doc_free(&doc);
        fail(error, @"The note could not be parsed.");
        return nil;
    }
    NSURL *folderURL = record.folderURL ?: _directory;
    const char *cInferred = cfg_infer_tag_for_folder(&_localConfig, _syncRootURL ? &_sharedRoutes : NULL, folderURL.path.UTF8String, true);
    NSString *inferredTag = cInferred ? [NSString stringWithUTF8String:cInferred] : nil;
    populateRecordFromDoc(record, &doc, record.filename, inferredTag);
    NSAttributedString *attributed = JNMarkdownToAttributedString(md_doc_body(&doc), doc.body_len, NSColor.blackColor);
    md_doc_free(&doc);
    return attributed;
}

- (nullable NSAttributedString *)reloadRecord:(JNRecord *)record error:(NSError **)error {
    NSDictionary *reloc = _pendingRelocations[record.identifier];
    if (reloc) {
        record.folderURL = reloc[@"folderURL"];
        record.filename = reloc[@"filename"];
        record.routeOrigin = (JNRouteOrigin)[reloc[@"origin"] integerValue];
        NSString *rtag = reloc[@"routeTag"];
        record.routeTag = rtag.length ? rtag : nil;
        record.folderKey = reloc[@"folderKey"];
        [_pendingRelocations removeObjectForKey:record.identifier];
    }
    NSAttributedString *attributed = [self read:record error:error];
    if (!attributed) return nil;
    ++record.revision;
    return attributed;
}

- (BOOL)recordChangedOnDisk:(JNRecord *)record {
    if (!record || !record.persisted) return NO;
    NSString *expected = _versions[record.identifier];
    if (!expected || [expected isEqual:@"missing"]) return NO;
    NSURL *currentURL = [self URLForRecord:record];
    NSString *diskVer = version(currentURL);
    if ([diskVer isEqual:@"missing"] || [diskVer isEqual:expected]) return NO;
    NSString *expectedHash = _hashes[record.identifier];
    if (expectedHash) {
        NSNumber *sz = nil;
        [currentURL getResourceValue:&sz forKey:NSURLFileSizeKey error:NULL];
        if (!sz || sz.unsignedLongLongValue <= 64 * 1024 * 1024) {
            NSData *diskData = [NSData dataWithContentsOfURL:currentURL];
            if (diskData && [sha256Hex(diskData) isEqual:expectedHash]) {
                _versions[record.identifier] = diskVer;
                return NO;
            }
        }
    }
    return YES;
}

- (BOOL)saveMetadata:(NSError **)error {
    if (![version(_localConfigURL) isEqual:_stateVersion]) {
        return fail(error, @"Archive metadata changed outside Jotilla MD. Reload the archive before editing further.");
    }
    NSMutableDictionary<NSString *, NSMutableDictionary<NSString *, NSString *> *> *workingNotes = [NSMutableDictionary dictionaryWithCapacity:_stateNotes.count];
    for (NSString *nid in _stateNotes) {
        NSDictionary *entry = _stateNotes[nid];
        if (entry.count) workingNotes[nid] = [entry mutableCopy];
    }
    for (JNRecord *rec in _items) {
        NSMutableDictionary<NSString *, NSString *> *ui = uiStateFromSettings(rec.settings);
        if (ui.count) workingNotes[rec.identifier] = ui;
        else [workingNotes removeObjectForKey:rec.identifier];
    }

    CfgLocalConfig outCfg;
    if (!buildCfgFromState(&_localConfig, _stateApp ?: @{}, workingNotes, &outCfg, error)) return NO;
    NSData *data = serializeLocalConfig(&outCfg, error);
    if (!data) { cfg_local_free(&outCfg); return NO; }

    if ([data isEqual:_stateSnapshot]) {
        cfg_local_free(&outCfg);
        _stateNotes = workingNotes;
        [self rememberState];
        return YES;
    }
    if (!JNWrite(data, _localConfigURL, error)) {
        cfg_local_free(&outCfg);
        return NO;
    }
    cfg_local_free(&_localConfig);
    _localConfig = outCfg;
    _stateNotes = workingNotes;
    _stateSnapshot = data;
    _stateVersion = version(_localConfigURL);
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
    return [NSData dataWithBytesNoCopy:outBuf length:outLen freeWhenDone:YES];
}

- (NSURL *)destinationDirectoryForTags:(NSString *)tags
                                origin:(JNRouteOrigin *)outOrigin
                            matchedTag:(NSString **)outMatchedTag {
    NSMutableArray<NSString *> *tagArray = [NSMutableArray array];
    for (NSString *t in [tags componentsSeparatedByString:@";"]) {
        if (t.length) [tagArray addObject:t];
    }
    const char **cTags = NULL;
    if (tagArray.count > 0) {
        cTags = calloc(tagArray.count, sizeof(char *));
        if (cTags) {
            for (NSUInteger i = 0; i < tagArray.count; ++i) cTags[i] = tagArray[i].UTF8String;
        }
    }

    CfgResolvedRoute resolved;
    CfgResult r = cfg_route_resolve(&_localConfig,
                                    _syncRootURL ? &_sharedRoutes : NULL,
                                    cTags,
                                    cTags ? tagArray.count : 0,
                                    CFG_SEP_POSIX,
                                    &resolved);
    free(cTags);

    NSURL *destURL = _directory;
    JNRouteOrigin origin = JNRouteOriginDefault;
    NSString *matched = nil;

    if (r == CFG_OK && resolved.resolved_dir) {
        NSString *pathStr = [NSString stringWithUTF8String:resolved.resolved_dir];
        if (pathStr.length) destURL = canonicalFolderURL([NSURL fileURLWithPath:pathStr isDirectory:YES]);
        origin = (JNRouteOrigin)resolved.origin;
        matched = resolved.matched_tag ? [NSString stringWithUTF8String:resolved.matched_tag] : nil;
    }
    cfg_resolved_route_free(&resolved);

    if (outOrigin) *outOrigin = origin;
    if (outMatchedTag) *outMatchedTag = matched;
    return destURL;
}

- (BOOL)save:(JNRecord *)record text:(NSAttributedString *)text error:(NSError **)error {
    _lastSaveConflict = NO;
    NSURL *currentURL = [self URLForRecord:record];
    NSString *expected = _versions[record.identifier] ?: @"missing";
    NSString *diskVer = version(currentURL);
    if (![diskVer isEqual:expected]) {
        BOOL sameContent = NO;
        if (![expected isEqual:@"missing"] && ![diskVer isEqual:@"missing"]) {
            NSString *expectedHash = _hashes[record.identifier];
            if (expectedHash) {
                NSNumber *sz = nil;
                [currentURL getResourceValue:&sz forKey:NSURLFileSizeKey error:NULL];
                if (!sz || sz.unsignedLongLongValue <= 64 * 1024 * 1024) {
                    NSData *diskData = [NSData dataWithContentsOfURL:currentURL];
                    if (diskData && [sha256Hex(diskData) isEqual:expectedHash]) {
                        sameContent = YES;
                        _versions[record.identifier] = diskVer;
                    }
                }
            }
        }
        if (!sameContent) {
            _lastSaveConflict = YES;
            return fail(error, @"This note changed outside Jotilla MD. Reload from Disk, Overwrite Disk, or Keep Open to resolve the conflict.");
        }
    }
    if (![version(_localConfigURL) isEqual:_stateVersion]) {
        return fail(error, @"Archive metadata changed outside Jotilla MD. Export your edit as a copy, then reload the archive.");
    }

    NSString *bodyMarkdown = JNAttributedStringToMarkdown(text);
    if (!trimWhitespace(record.title).length && !trimWhitespace(bodyMarkdown).length) {
        if ([expected isEqual:@"missing"]) return YES;
        if (![self remove:record error:error]) return NO;
        record.day = 0;
        return YES;
    }

    MdDoc titleDoc;
    md_doc_init(&titleDoc);
    if (record.title.length) md_doc_set_title(&titleDoc, record.title.UTF8String);
    NSData *bodyUTF8 = [bodyMarkdown dataUsingEncoding:NSUTF8StringEncoding];
    if (bodyUTF8.length) md_doc_set_body(&titleDoc, bodyUTF8.bytes, bodyUTF8.length);
    char *derived = NULL;
    NSString *derivedTitle = record.title ?: @"";
    if (md_doc_derive_title(&titleDoc, NULL, &derived) == MD_OK && derived) {
        derivedTitle = [NSString stringWithUTF8String:derived] ?: @"";
        free(derived);
    }
    md_doc_free(&titleDoc);

    JNRouteOrigin destOrigin = JNRouteOriginDefault;
    NSString *destTag = nil;
    NSURL *destDirURL = [self destinationDirectoryForTags:record.tags origin:&destOrigin matchedTag:&destTag];
    if (![NSFileManager.defaultManager createDirectoryAtURL:destDirURL withIntermediateDirectories:YES attributes:nil error:error]) {
        return NO;
    }

    NSURL *currentDir = canonicalFolderURL(record.folderURL ?: _directory);
    BOOL isNewFile = [expected isEqual:@"missing"];
    BOOL dirChanged = !isNewFile && !cfg_paths_equal(currentDir.path.UTF8String, destDirURL.path.UTF8String, true);

    NSString *currentFilename = record.filename.length ? record.filename : [record.identifier stringByAppendingPathExtension:@"md"];
    NSString *desiredName = isManagedFilename(record, isNewFile)
        ? desiredManagedFilename(record, derivedTitle)
        : currentFilename;

    NSLocale *posix = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
    NSString *curNFC = currentFilename.precomposedStringWithCanonicalMapping;
    NSString *desNFC = desiredName.precomposedStringWithCanonicalMapping;
    BOOL sameFilenameExact = !dirChanged && [curNFC isEqualToString:desNFC];
    BOOL sameFilenameCI = !dirChanged && [[curNFC lowercaseStringWithLocale:posix] isEqualToString:[desNFC lowercaseStringWithLocale:posix]];

    NSString *targetFilename = currentFilename;
    BOOL caseOnlyRename = NO;

    if (!isNewFile && sameFilenameExact) {
        /* keep currentFilename */
    } else if (!isNewFile && sameFilenameCI) {
        char *sanitized = NULL;
        CfgResult sr = cfg_sanitize_filename(desiredName.UTF8String, record.identifier.UTF8String, &sanitized);
        if (sr != CFG_OK || !sanitized) {
            free(sanitized);
            return fail(error, cfgErrorMessage(sr, @"Could not sanitize destination filename."));
        }
        NSString *candidateName = [NSString stringWithUTF8String:sanitized] ?: desiredName;
        free(sanitized);
        NSURL *candidateURL = [destDirURL URLByAppendingPathComponent:candidateName];
        struct stat stCur, stCand;
        BOOL canCaseRename = (lstat(candidateURL.fileSystemRepresentation, &stCand) != 0 && errno == ENOENT) ||
                             (lstat(currentURL.fileSystemRepresentation, &stCur) == 0 &&
                              lstat(candidateURL.fileSystemRepresentation, &stCand) == 0 &&
                              stCur.st_dev == stCand.st_dev && stCur.st_ino == stCand.st_ino);
        if (canCaseRename) {
            targetFilename = candidateName;
            if (![curNFC isEqualToString:candidateName.precomposedStringWithCanonicalMapping]) {
                caseOnlyRename = YES;
            }
        } else {
            JNCollisionContext ctx = { destDirURL, nil, NO, 0, 0 };
            char *resolvedName = NULL;
            CfgResult cr = cfg_resolve_filename_collision(desiredName.UTF8String,
                                                          record.identifier.UTF8String,
                                                          fileExistsInDirectoryExcludingSelf,
                                                          &ctx,
                                                          &resolvedName);
            if (cr != CFG_OK || !resolvedName) {
                free(resolvedName);
                return fail(error, cfgErrorMessage(cr, @"Could not resolve destination filename."));
            }
            targetFilename = [NSString stringWithUTF8String:resolvedName] ?: desiredName;
            free(resolvedName);
        }
    } else {
        struct stat stCur;
        BOOL hasSelfStat = (!isNewFile && !dirChanged && lstat(currentURL.fileSystemRepresentation, &stCur) == 0);
        NSString *selfNFCKey = (!isNewFile && !dirChanged) ? [curNFC lowercaseStringWithLocale:posix] : nil;
        JNCollisionContext ctx = {
            destDirURL,
            selfNFCKey,
            hasSelfStat,
            hasSelfStat ? stCur.st_dev : 0,
            hasSelfStat ? stCur.st_ino : 0
        };
        char *resolvedName = NULL;
        CfgResult cr = cfg_resolve_filename_collision(desiredName.UTF8String,
                                                      record.identifier.UTF8String,
                                                      fileExistsInDirectoryExcludingSelf,
                                                      &ctx,
                                                      &resolvedName);
        if (cr != CFG_OK || !resolvedName) {
            free(resolvedName);
            return fail(error, cfgErrorMessage(cr, @"Could not resolve destination filename."));
        }
        targetFilename = [NSString stringWithUTF8String:resolvedName] ?: desiredName;
        free(resolvedName);
        NSString *tgtNFC = targetFilename.precomposedStringWithCanonicalMapping;
        sameFilenameExact = !dirChanged && [curNFC isEqualToString:tgtNFC];
        sameFilenameCI = !dirChanged && [[curNFC lowercaseStringWithLocale:posix] isEqualToString:[tgtNFC lowercaseStringWithLocale:posix]];
        if (!isNewFile && sameFilenameCI && !sameFilenameExact) {
            NSURL *candURL = [destDirURL URLByAppendingPathComponent:targetFilename];
            struct stat stCand;
            if ((lstat(candURL.fileSystemRepresentation, &stCand) != 0 && errno == ENOENT) ||
                (hasSelfStat && lstat(candURL.fileSystemRepresentation, &stCand) == 0 &&
                 stCur.st_dev == stCand.st_dev && stCur.st_ino == stCand.st_ino)) {
                caseOnlyRename = YES;
            }
        }
    }

    NSURL *targetURL = [destDirURL URLByAppendingPathComponent:targetFilename];

    NSString *nowISO = JNFormatUTCTimestamp(NSDate.date);
    if (!record.createdISO.length) record.createdISO = nowISO;
    record.updatedISO = nowISO;

    NSData *mdData = [self serializedMarkdownFor:record text:text error:error];
    if (!mdData) return NO;

    if (caseOnlyRename) {
        if (!JNWrite(mdData, currentURL, error)) return NO;
        if (rename(currentURL.fileSystemRepresentation, targetURL.fileSystemRepresentation) != 0) {
            if (error) *error = [NSError errorWithDomain:NSPOSIXErrorDomain code:errno userInfo:@{NSFilePathErrorKey:targetURL.path}];
            return NO;
        }
    } else {
        if (!JNWrite(mdData, targetURL, error)) return NO;
        BOOL needsOldDelete = !isNewFile && (dirChanged || !sameFilenameExact) &&
                              ![canonicalPathKey(canonicalFilePath(currentURL)) isEqualToString:canonicalPathKey(canonicalFilePath(targetURL))];
        if (needsOldDelete && [NSFileManager.defaultManager fileExistsAtPath:currentURL.path]) {
            NSString *oldKey = canonicalPathKey(canonicalFilePath(currentURL));
            _selfDeletes[oldKey] = @(CFAbsoluteTimeGetCurrent());
            NSError *removeErr = nil;
            if (![NSFileManager.defaultManager removeItemAtURL:currentURL error:&removeErr]) {
                [_selfDeletes removeObjectForKey:oldKey];
                [NSFileManager.defaultManager removeItemAtURL:targetURL error:NULL];
                if (error) *error = removeErr;
                return NO;
            }
        }
    }

    record.folderURL = destDirURL;
    record.filename = targetFilename;
    record.routeOrigin = destOrigin;
    record.routeTag = destTag;
    record.folderKey = canonicalFolderKey(destDirURL);

    _versions[record.identifier] = version(targetURL);
    _hashes[record.identifier] = sha256Hex(mdData);
    [_selfDeletes removeObjectForKey:canonicalPathKey(canonicalFilePath(targetURL))];
    record.persisted = YES;
    record.hasFrontmatter = YES;
    ++record.revision;
    record.displayTitle = derivedTitle;

    NSUInteger existingIdx = [_items indexOfObjectPassingTest:^BOOL(JNRecord *item, NSUInteger idx, BOOL *stop) {
        (void)idx; (void)stop;
        return [item.identifier isEqual:record.identifier];
    }];
    if (existingIdx == NSNotFound) {
        [_items addObject:record];
        sortRecords(_items);
    } else if (_items[existingIdx] != record) {
        _items[existingIdx] = record;
    }

    NSMutableDictionary<NSString *, NSString *> *uiState = uiStateFromSettings(record.settings);
    if (uiState.count) {
        _stateNotes[record.identifier] = uiState;
    } else {
        [_stateNotes removeObjectForKey:record.identifier];
    }

    if (record.tags.length) [self mergeSharedTags:[record.tags componentsSeparatedByString:@";"]];
    NSDictionary *savedNote = _savedState[@"notes"][record.identifier] ?: @{};
    NSDictionary *savedApp = _savedState[@"app"] ?: @{};
    if ([uiState isEqual:savedNote] && [_stateApp isEqual:savedApp]) {
        return YES;
    }
    return [self saveMetadata:error];
}

- (BOOL)forceSave:(JNRecord *)record text:(NSAttributedString *)text error:(NSError **)error {
    NSDictionary *reloc = _pendingRelocations[record.identifier];
    NSURL *relocURL = nil;
    if (reloc) {
        NSURL *rDir = reloc[@"folderURL"];
        NSString *rName = reloc[@"filename"];
        if (rDir && rName.length) relocURL = [rDir URLByAppendingPathComponent:rName];
    }

    NSURL *currentURL = [self URLForRecord:record];
    NSString *curVer = version(currentURL);
    if ([curVer isEqual:@"missing"]) {
        [_versions removeObjectForKey:record.identifier];
    } else {
        _versions[record.identifier] = curVer;
    }

    BOOL ok = [self save:record text:text error:error];
    if (ok) {
        [_pendingRelocations removeObjectForKey:record.identifier];
        NSURL *finalURL = [self URLForRecord:record];
        if (relocURL && ![canonicalPathKey(canonicalFilePath(relocURL)) isEqual:canonicalPathKey(canonicalFilePath(finalURL))]) {
            if ([NSFileManager.defaultManager fileExistsAtPath:relocURL.path]) {
                _selfDeletes[canonicalPathKey(canonicalFilePath(relocURL))] = @(CFAbsoluteTimeGetCurrent());
                [NSFileManager.defaultManager removeItemAtURL:relocURL error:NULL];
            }
        }
    }
    return ok;
}

- (void)discardConflictedDeletedRecord:(JNRecord *)record {
    [_items removeObject:record];
    [_stateNotes removeObjectForKey:record.identifier];
    [_versions removeObjectForKey:record.identifier];
    [_hashes removeObjectForKey:record.identifier];
    [_pendingRelocations removeObjectForKey:record.identifier];
    record.persisted = NO;
}

- (nullable JNExternalChangeSet *)reconcileExternalChangesAtPaths:(nullable NSSet<NSString *> *)changedPaths
                                                     isRecordDirty:(BOOL (^ _Nullable)(JNRecord *record))isDirty
                                                             error:(NSError **)error {
    (void)error;
    CFAbsoluteTime now = CFAbsoluteTimeGetCurrent();
    for (NSString *key in _selfDeletes.allKeys) {
        if (now - [_selfDeletes[key] doubleValue] > 3.0) {
            [_selfDeletes removeObjectForKey:key];
        }
    }

    JNExternalChangeSet *changeSet = [JNExternalChangeSet new];

    NSMutableSet<NSString *> *changedKeys = nil;
    NSMutableSet<NSString *> *changedParentKeys = nil;
    if (changedPaths) {
        changedKeys = [NSMutableSet setWithCapacity:changedPaths.count];
        changedParentKeys = [NSMutableSet setWithCapacity:changedPaths.count];
        for (NSString *p in changedPaths) {
            if (!p.length) continue;
            NSURL *u = [NSURL fileURLWithPath:p];
            [changedKeys addObject:canonicalPathKey(canonicalFilePath(u))];
            [changedParentKeys addObject:canonicalFolderKey(u.URLByDeletingLastPathComponent)];
        }
    }

    if (_routesFileURL) {
        NSString *routesKey = canonicalPathKey(canonicalFilePath(_routesFileURL));
        NSString *routesParentKey = canonicalFolderKey(_routesFileURL.URLByDeletingLastPathComponent);
        BOOL checkRoutes = (!changedKeys || [changedKeys containsObject:routesKey] || [changedParentKeys containsObject:routesParentKey]);
        if (checkRoutes) {
            NSString *curRoutesVer = version(_routesFileURL);
            if (![curRoutesVer isEqual:(_routesVersion ?: @"missing")]) {
                if ([NSFileManager.defaultManager fileExistsAtPath:_routesFileURL.path]) {
                    NSData *routesData = [NSData dataWithContentsOfURL:_routesFileURL options:0 error:NULL];
                    if (routesData && routesData.length <= 64 * 1024 * 1024) {
                        NSString *curRoutesHash = sha256Hex(routesData);
                        if ([curRoutesHash isEqual:_routesHash]) {
                            _routesVersion = curRoutesVer;
                        } else {
                            CfgSharedRoutes nextShared;
                            cfg_shared_init(&nextShared);
                            if (cfg_shared_parse(routesData.bytes, routesData.length, &nextShared) == CFG_OK) {
                                const char *defRel = (nextShared.default_dir && nextShared.default_dir[0]) ? nextShared.default_dir : kDefaultRelativeInbox.UTF8String;
                                char *defPath = NULL;
                                if (cfg_path_resolve(_localConfig.sync_root, defRel, CFG_SEP_POSIX, &defPath) == CFG_OK && defPath) {
                                    NSURL *nextActiveDir = canonicalFolderURL([NSURL fileURLWithPath:[NSString stringWithUTF8String:defPath] isDirectory:YES]);
                                    [NSFileManager.defaultManager createDirectoryAtURL:nextActiveDir withIntermediateDirectories:YES attributes:nil error:NULL];
                                    NSArray<JNFolderInfo *> *nextFolders = nil;
                                    NSArray<JNFolderInfo *> *nextConfigured = nil;
                                    if (collectFoldersAndRoutes(&_localConfig, &nextShared, nextActiveDir, &nextFolders, &nextConfigured, NULL)) {
                                        cfg_shared_free(&_sharedRoutes);
                                        _sharedRoutes = nextShared;
                                        _directory = nextActiveDir;
                                        _defaultRelativeDir = (nextShared.default_dir && nextShared.default_dir[0])
                                            ? ([NSString stringWithUTF8String:nextShared.default_dir] ?: kDefaultRelativeInbox)
                                            : kDefaultRelativeInbox;
                                        _folders = nextFolders;
                                        _configuredRoutes = nextConfigured;
                                        _sharedTags = sharedTagsArrayFromCfg(&nextShared);
                                        _routesVersion = curRoutesVer;
                                        _routesHash = curRoutesHash;
                                        changeSet.routesChanged = YES;
                                        free(defPath);
                                        goto routes_done;
                                    }
                                }
                                free(defPath);
                            }
                            cfg_shared_free(&nextShared);
                        }
                    }
                } else {
                    _routesVersion = @"missing";
                }
            }
        }
    }
routes_done:;

    BOOL scanAll = (!changedKeys || changeSet.routesChanged);
    NSMutableArray<JNFolderInfo *> *foldersToScan = [NSMutableArray array];
    NSMutableSet<NSString *> *scannedFolderKeys = [NSMutableSet set];
    for (JNFolderInfo *folder in _folders) {
        if (scanAll || [changedKeys containsObject:folder.folderKey] || [changedParentKeys containsObject:folder.folderKey]) {
            [foldersToScan addObject:folder];
            [scannedFolderKeys addObject:folder.folderKey];
        }
    }
    if (!foldersToScan.count && !changeSet.routesChanged) {
        return changeSet;
    }

    NSMutableDictionary<NSString *, JNRecord *> *trackedByPathKey = [NSMutableDictionary dictionaryWithCapacity:_items.count];
    NSMutableSet<NSString *> *seenIDs = [NSMutableSet setWithCapacity:_items.count];
    for (JNRecord *rec in _items) {
        NSString *pKey = canonicalPathKey(canonicalFilePath([self URLForRecord:rec]));
        trackedByPathKey[pKey] = rec;
        [seenIDs addObject:rec.identifier];
    }

    NSMutableSet<NSString *> *seenExistingIDs = [NSMutableSet set];
    NSMutableArray<JNRecord *> *updated = [NSMutableArray array];
    NSMutableArray<JNRecord *> *conflicted = [NSMutableArray array];
    NSMutableSet<NSString *> *deletedConflictIDs = [NSMutableSet set];
    NSMutableArray<NSMutableDictionary *> *discovered = [NSMutableArray array];

    BOOL hasSync = (_syncRootURL != nil);

    void (^scanFolder)(JNFolderInfo *) = ^(JNFolderInfo *folder) {
        BOOL isDir = NO;
        if (![NSFileManager.defaultManager fileExistsAtPath:folder.directoryURL.path isDirectory:&isDir] || !isDir) {
            return;
        }
        NSArray<NSURL *> *files = [NSFileManager.defaultManager contentsOfDirectoryAtURL:folder.directoryURL
            includingPropertiesForKeys:@[NSURLIsRegularFileKey, NSURLIsSymbolicLinkKey, NSURLCreationDateKey, NSURLFileSizeKey]
            options:NSDirectoryEnumerationSkipsHiddenFiles error:NULL];
        if (!files) return;

        const char *cInferred = cfg_infer_tag_for_folder(&_localConfig, hasSync ? &_sharedRoutes : NULL, folder.directoryURL.path.UTF8String, true);
        NSString *inferredTag = cInferred ? [NSString stringWithUTF8String:cInferred] : nil;

        for (NSURL *file in files) {
            if (![file.pathExtension.lowercaseString isEqual:@"md"]) continue;
            NSNumber *regular = nil, *symlink = nil;
            if (![file getResourceValue:&regular forKey:NSURLIsRegularFileKey error:NULL] ||
                ![file getResourceValue:&symlink forKey:NSURLIsSymbolicLinkKey error:NULL]) continue;
            if (!regular.boolValue || symlink.boolValue) continue;

            NSString *filename = file.lastPathComponent;
            NSString *stem = filename.stringByDeletingPathExtension;
            NSNumber *size = nil;
            [file getResourceValue:&size forKey:NSURLFileSizeKey error:NULL];
            if (size && size.unsignedLongLongValue == 0) continue;

            NSString *fileVer = version(file);
            NSString *pKey = canonicalPathKey(canonicalFilePath(file));
            JNRecord *existing = trackedByPathKey[pKey];

            if (existing) {
                [seenExistingIDs addObject:existing.identifier];
                if ([fileVer isEqual:_versions[existing.identifier]]) {
                    continue;
                }
                if (size.unsignedLongLongValue > 64 * 1024 * 1024) {
                    BOOL dirty = isDirty ? isDirty(existing) : NO;
                    if (dirty) {
                        [conflicted addObject:existing];
                    } else {
                        _versions[existing.identifier] = fileVer;
                        [_hashes removeObjectForKey:existing.identifier];
                        ++existing.revision;
                        [updated addObject:existing];
                    }
                    continue;
                }
                NSData *data = [NSData dataWithContentsOfURL:file];
                if (!data || ![[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding]) {
                    BOOL dirty = isDirty ? isDirty(existing) : NO;
                    if (dirty) {
                        [conflicted addObject:existing];
                    } else {
                        _versions[existing.identifier] = fileVer;
                        [_hashes removeObjectForKey:existing.identifier];
                        ++existing.revision;
                        [updated addObject:existing];
                    }
                    continue;
                }
                NSString *hash = sha256Hex(data);
                if ([hash isEqual:_hashes[existing.identifier]]) {
                    _versions[existing.identifier] = fileVer;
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
                    [seenExistingIDs removeObject:existing.identifier];
                    continue;
                }
                BOOL dirty = isDirty ? isDirty(existing) : NO;
                if (dirty) {
                    [conflicted addObject:existing];
                } else {
                    populateRecordFromDoc(existing, &doc, existing.filename, inferredTag);
                    existing.routeOrigin = folder.origin;
                    existing.routeTag = inferredTag;
                    existing.folderKey = folder.folderKey;
                    _versions[existing.identifier] = fileVer;
                    _hashes[existing.identifier] = hash;
                    ++existing.revision;
                    [updated addObject:existing];
                }
                md_doc_free(&doc);
                continue;
            }

            if (size.unsignedLongLongValue > 64 * 1024 * 1024) {
                [discovered addObject:[@{
                    @"file": file,
                    @"folder": folder,
                    @"inferredTag": inferredTag ?: @"",
                    @"fileVer": fileVer,
                    @"stem": stem,
                    @"oversized": @YES
                } mutableCopy]];
                continue;
            }
            NSData *data = [NSData dataWithContentsOfURL:file];
            if (!data || ![[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding]) {
                [discovered addObject:[@{
                    @"file": file,
                    @"folder": folder,
                    @"inferredTag": inferredTag ?: @"",
                    @"fileVer": fileVer,
                    @"stem": stem,
                    @"invalidUTF8": @YES
                } mutableCopy]];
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
            NSString *docID = (doc.id && doc.id[0]) ? ([NSString stringWithUTF8String:doc.id] ?: @"") : @"";
            md_doc_free(&doc);
            [discovered addObject:[@{
                @"file": file,
                @"folder": folder,
                @"inferredTag": inferredTag ?: @"",
                @"fileVer": fileVer,
                @"hash": sha256Hex(data),
                @"data": data,
                @"stem": stem,
                @"docID": docID
            } mutableCopy]];
        }
    };

    for (JNFolderInfo *folder in foldersToScan) {
        scanFolder(folder);
    }

    /* Check if any tracked record in a scanned folder disappeared; if so, scan remaining folders
       to catch cross-folder external moves cleanly. */
    BOOL hasMissingInScanned = NO;
    for (JNRecord *rec in _items) {
        if ([scannedFolderKeys containsObject:rec.folderKey ?: @""] && ![seenExistingIDs containsObject:rec.identifier]) {
            hasMissingInScanned = YES;
            break;
        }
    }
    if (hasMissingInScanned && scannedFolderKeys.count < _folders.count) {
        for (JNFolderInfo *folder in _folders) {
            if (![scannedFolderKeys containsObject:folder.folderKey]) {
                [scannedFolderKeys addObject:folder.folderKey];
                scanFolder(folder);
            }
        }
    }

    NSMutableArray<JNRecord *> *missingRecords = [NSMutableArray array];
    for (JNRecord *rec in _items) {
        if ([scannedFolderKeys containsObject:rec.folderKey ?: @""] && ![seenExistingIDs containsObject:rec.identifier]) {
            [missingRecords addObject:rec];
        }
    }

    NSMutableArray<JNRecord *> *removed = [NSMutableArray array];
    for (JNRecord *rec in missingRecords) {
        NSUInteger matchIdx = [discovered indexOfObjectPassingTest:^BOOL(NSMutableDictionary *entry, NSUInteger idx, BOOL *stop) {
            (void)idx; (void)stop;
            NSString *docID = entry[@"docID"];
            return docID.length && [docID isEqual:rec.identifier];
        }];
        if (matchIdx != NSNotFound) {
            NSMutableDictionary *entry = discovered[matchIdx];
            [discovered removeObjectAtIndex:matchIdx];

            JNFolderInfo *destFolder = entry[@"folder"];
            NSURL *destFile = entry[@"file"];
            NSString *inferred = entry[@"inferredTag"];
            if (!inferred.length) inferred = nil;

            BOOL dirty = isDirty ? isDirty(rec) : NO;
            if (dirty) {
                _pendingRelocations[rec.identifier] = @{
                    @"folderURL": destFolder.directoryURL,
                    @"filename": destFile.lastPathComponent,
                    @"origin": @(destFolder.origin),
                    @"routeTag": inferred ?: @"",
                    @"folderKey": destFolder.folderKey
                };
                [conflicted addObject:rec];
            } else {
                NSData *data = entry[@"data"];
                MdDoc doc;
                if (data && md_doc_parse(data.bytes, data.length, &doc) == MD_OK) {
                    populateRecordFromDoc(rec, &doc, destFile.lastPathComponent, inferred);
                    md_doc_free(&doc);
                }
                rec.folderURL = destFolder.directoryURL;
                rec.filename = destFile.lastPathComponent;
                rec.routeOrigin = destFolder.origin;
                rec.routeTag = inferred;
                rec.folderKey = destFolder.folderKey;
                _versions[rec.identifier] = entry[@"fileVer"];
                if (entry[@"hash"]) _hashes[rec.identifier] = entry[@"hash"];
                ++rec.revision;
                [updated addObject:rec];
            }
        } else {
            BOOL dirty = isDirty ? isDirty(rec) : NO;
            if (dirty) {
                [conflicted addObject:rec];
                [deletedConflictIDs addObject:rec.identifier];
            } else {
                [_items removeObject:rec];
                [_stateNotes removeObjectForKey:rec.identifier];
                [_versions removeObjectForKey:rec.identifier];
                [_hashes removeObjectForKey:rec.identifier];
                [_pendingRelocations removeObjectForKey:rec.identifier];
                [seenIDs removeObject:rec.identifier];
                rec.persisted = NO;
                [removed addObject:rec];
            }
        }
    }

    NSMutableArray<JNRecord *> *added = [NSMutableArray array];
    for (NSMutableDictionary *entry in discovered) {
        NSURL *file = entry[@"file"];
        JNFolderInfo *folder = entry[@"folder"];
        NSString *stem = entry[@"stem"];
        NSString *inferred = entry[@"inferredTag"];
        if (!inferred.length) inferred = nil;

        if ([entry[@"oversized"] boolValue] || [entry[@"invalidUTF8"] boolValue]) {
            NSString *candidateID = stem;
            NSUInteger suffix = 2;
            while ([seenIDs containsObject:candidateID]) {
                candidateID = [NSString stringWithFormat:@"%@~%lu", stem, (unsigned long)suffix++];
            }
            [seenIDs addObject:candidateID];
            JNRecord *rec = [JNRecord new];
            rec.identifier = candidateID;
            rec.filename = file.lastPathComponent;
            rec.displayTitle = stem;
            rec.persisted = YES;
            rec.folderURL = folder.directoryURL;
            rec.routeOrigin = folder.origin;
            rec.routeTag = inferred;
            rec.folderKey = folder.folderKey;
            _versions[rec.identifier] = entry[@"fileVer"];
            [_items addObject:rec];
            [added addObject:rec];
            continue;
        }

        NSData *data = entry[@"data"];
        MdDoc doc;
        if (!data || md_doc_parse(data.bytes, data.length, &doc) != MD_OK) {
            if (data) md_doc_free(&doc);
            continue;
        }

        NSString *docID = entry[@"docID"];
        NSString *candidateID = docID.length ? docID : stem;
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
        record.filename = file.lastPathComponent;
        record.persisted = YES;
        record.folderURL = folder.directoryURL;
        record.routeOrigin = folder.origin;
        record.routeTag = inferred;
        record.folderKey = folder.folderKey;
        record.settings = _stateNotes[candidateID] ? [_stateNotes[candidateID] mutableCopy] : [NSMutableDictionary dictionary];
        populateRecordFromDoc(record, &doc, file.lastPathComponent, inferred);
        NSUInteger createdDay = resolveCreatedDay(&doc, candidateID, file);
        if (createdDay) record.createdDay = createdDay;
        md_doc_free(&doc);

        _versions[record.identifier] = entry[@"fileVer"];
        _hashes[record.identifier] = entry[@"hash"];
        [_items addObject:record];
        [added addObject:record];
    }

    if (added.count > 0) {
        sortRecords(_items);
    }

    changeSet.addedRecords = [added copy];
    changeSet.updatedRecords = [updated copy];
    changeSet.removedRecords = [removed copy];
    changeSet.conflictedRecords = [conflicted copy];
    changeSet.deletedConflictIDs = [deletedConflictIDs copy];
    return changeSet;
}

- (BOOL)remove:(JNRecord *)record error:(NSError **)error {
    if (![version(_localConfigURL) isEqual:_stateVersion]) {
        return fail(error, @"Archive metadata changed outside Jotilla MD. Reload before removing notes.");
    }
    NSURL *url = [self URLForRecord:record];
    NSURL *trash = nil;
    BOOL trashedFile = NO;
    NSString *pathKey = canonicalPathKey(canonicalFilePath(url));
    if ([NSFileManager.defaultManager fileExistsAtPath:url.path]) {
        _selfDeletes[pathKey] = @(CFAbsoluteTimeGetCurrent());
        if (![NSFileManager.defaultManager trashItemAtURL:url resultingItemURL:&trash error:error]) {
            [_selfDeletes removeObjectForKey:pathKey];
            return NO;
        }
        trashedFile = YES;
    }
    NSUInteger index = [_items indexOfObject:record];
    NSMutableDictionary *savedNoteState = _stateNotes[record.identifier];
    [_items removeObject:record];
    [_stateNotes removeObjectForKey:record.identifier];
    if (![self saveMetadata:error]) {
        [_selfDeletes removeObjectForKey:pathKey];
        if (index != NSNotFound) [_items insertObject:record atIndex:index];
        if (savedNoteState) _stateNotes[record.identifier] = savedNoteState;
        if (trashedFile && trash) [NSFileManager.defaultManager moveItemAtURL:trash toURL:url error:NULL];
        return NO;
    }
    [_versions removeObjectForKey:record.identifier];
    [_hashes removeObjectForKey:record.identifier];
    [_pendingRelocations removeObjectForKey:record.identifier];
    record.persisted = NO;
    return YES;
}

- (void)syncAllTagsToShared {
    if (!_syncRootURL || !_routesFileURL) return;
    NSMutableArray<NSString *> *allTags = [NSMutableArray array];
    for (size_t i = 0; i < _sharedRoutes.route_count; ++i) {
        NSString *t = [NSString stringWithUTF8String:_sharedRoutes.routes[i].tag];
        if (t.length) [allTags addObject:t];
    }
    for (JNRecord *rec in _items) {
        if (rec.tags.length) [allTags addObjectsFromArray:[rec.tags componentsSeparatedByString:@";"]];
    }
    [self mergeSharedTags:allTags];
}

- (void)mergeSharedTags:(NSArray<NSString *> *)tags {
    if (!_syncRootURL || !_routesFileURL || !tags.count) return;
    CfgSharedRoutes nextShared;
    if (cfg_shared_copy(&_sharedRoutes, &nextShared) != CFG_OK) return;
    BOOL anyAdded = NO;
    for (NSString *tag in tags) {
        if (!tag.length) continue;
        bool added = false;
        if (cfg_shared_add_tag(&nextShared, tag.UTF8String, &added) == CFG_OK && added) {
            anyAdded = YES;
        }
    }
    if (anyAdded && [self writeSharedRoutes:&nextShared atURL:_routesFileURL error:NULL]) {
        cfg_shared_free(&_sharedRoutes);
        _sharedRoutes = nextShared;
        _sharedTags = sharedTagsArrayFromCfg(&_sharedRoutes);
    } else {
        cfg_shared_free(&nextShared);
    }
}

- (BOOL)setSyncRoot:(nullable NSURL *)syncRootURL
    detectedExistingRoutes:(nullable BOOL *)outDetected
                     error:(NSError **)error {
    if (![version(_localConfigURL) isEqual:_stateVersion]) {
        return fail(error, @"Archive metadata changed outside Jotilla MD. Reload before changing sync settings.");
    }
    if (outDetected) *outDetected = NO;

    CfgLocalConfig nextLocal;
    if (!buildCfgFromState(&_localConfig, _stateApp ?: @{}, _stateNotes ?: @{}, &nextLocal, error)) return NO;

    if (syncRootURL) {
        NSURL *canon = resolveEffectiveSyncRootURL(syncRootURL);
        if (![NSFileManager.defaultManager createDirectoryAtURL:canon withIntermediateDirectories:YES attributes:nil error:error]) {
            cfg_local_free(&nextLocal);
            return NO;
        }
        CfgResult r = cfg_local_set_sync_root(&nextLocal, canon.path.UTF8String);
        if (r != CFG_OK) {
            cfg_local_free(&nextLocal);
            return fail(error, cfgErrorMessage(r, @"Could not set sync_root."));
        }

        NSURL *routesURL = resolveRoutesFileURLForSyncRoot(nextLocal.sync_root);
        if (!routesURL) {
            cfg_local_free(&nextLocal);
            return fail(error, @"Could not resolve routes.json path.");
        }

        if ([NSFileManager.defaultManager fileExistsAtPath:routesURL.path]) {
            NSData *routesData = [NSData dataWithContentsOfURL:routesURL options:0 error:error];
            if (!routesData) {
                cfg_local_free(&nextLocal);
                return NO;
            }
            CfgSharedRoutes probe;
            CfgResult pr = cfg_shared_parse(routesData.bytes, routesData.length, &probe);
            cfg_shared_free(&probe);
            if (pr != CFG_OK) {
                cfg_local_free(&nextLocal);
                return fail(error, cfgErrorMessage(pr, @"Existing routes.json in sync folder is invalid."));
            }
            if (outDetected) *outDetected = YES;
        } else {
            CfgSharedRoutes freshShared;
            cfg_shared_init(&freshShared);
            cfg_shared_set_default(&freshShared, kDefaultRelativeInbox.UTF8String);
            if (![self writeSharedRoutes:&freshShared atURL:routesURL error:error]) {
                cfg_shared_free(&freshShared);
                cfg_local_free(&nextLocal);
                return NO;
            }
            cfg_shared_free(&freshShared);
        }
    } else {
        cfg_local_set_sync_root(&nextLocal, NULL);
    }

    NSData *data = serializeLocalConfig(&nextLocal, error);
    cfg_local_free(&nextLocal);
    if (!data) return NO;
    if (!JNWrite(data, _localConfigURL, error)) return NO;
    return [self reload:error];
}

- (BOOL)setDefaultRelativeDirectory:(NSString *)relPath error:(NSError **)error {
    if (!_syncRootURL || !_routesFileURL) {
        return fail(error, @"Choose a sync root folder before changing the shared default folder.");
    }
    CfgSharedRoutes nextShared;
    if (cfg_shared_copy(&_sharedRoutes, &nextShared) != CFG_OK) {
        return fail(error, @"Not enough memory to update configuration.");
    }
    CfgResult r = cfg_shared_set_default(&nextShared, relPath.UTF8String);
    if (r != CFG_OK) {
        cfg_shared_free(&nextShared);
        return fail(error, cfgErrorMessage(r, @"The default path must be relative inside the sync root."));
    }
    BOOL ok = [self writeSharedRoutes:&nextShared atURL:_routesFileURL error:error];
    cfg_shared_free(&nextShared);
    if (!ok) return NO;
    return [self reload:error];
}

- (JNRouteOrigin)classifyFolderURL:(NSURL *)folderURL storedPath:(NSString **)outStoredPath {
    NSURL *canon = canonicalFolderURL(folderURL);
    CfgRouteOrigin origin = CFG_ORIGIN_LOCAL;
    char *stored = NULL;
    const char *syncPath = _syncRootURL ? _syncRootURL.path.UTF8String : NULL;
    CfgResult r = cfg_classify_folder(syncPath, canon.path.UTF8String, true, &origin, &stored);
    if (r == CFG_OK && stored) {
        if (outStoredPath) *outStoredPath = [NSString stringWithUTF8String:stored];
        free(stored);
        return (JNRouteOrigin)origin;
    }
    free(stored);
    if (outStoredPath) *outStoredPath = canon.path;
    return JNRouteOriginLocal;
}

- (BOOL)relocateRecordsMatchingTag:(NSString *)normTag
                        movedCount:(nullable NSUInteger *)outMovedCount
                             error:(NSError **)error {
    NSUInteger moved = 0;
    NSFileManager *fm = NSFileManager.defaultManager;
    for (JNRecord *rec in _items) {
        if (!rec.persisted || !rec.tags.length) continue;

        JNRouteOrigin destOrigin = JNRouteOriginDefault;
        NSString *destTag = nil;
        NSURL *destDirURL = [self destinationDirectoryForTags:rec.tags origin:&destOrigin matchedTag:&destTag];
        if (!destTag.length || ![destTag isEqualToString:normTag]) continue;

        NSURL *currentDir = canonicalFolderURL(rec.folderURL ?: _directory);
        if (cfg_paths_equal(currentDir.path.UTF8String, destDirURL.path.UTF8String, true)) continue;

        NSURL *currentURL = [self URLForRecord:rec];
        if (![fm fileExistsAtPath:currentURL.path]) continue;

        if (![fm createDirectoryAtURL:destDirURL withIntermediateDirectories:YES attributes:nil error:error]) {
            return NO;
        }

        NSData *data = [NSData dataWithContentsOfURL:currentURL options:0 error:error];
        if (!data) return NO;

        NSString *desiredName = rec.filename.length ? rec.filename : [rec.identifier stringByAppendingPathExtension:@"md"];
        char *resolvedName = NULL;
        CfgResult cr = cfg_resolve_filename_collision(desiredName.UTF8String,
                                                      rec.identifier.UTF8String,
                                                      fileExistsInDirectory,
                                                      (__bridge void *)destDirURL,
                                                      &resolvedName);
        if (cr != CFG_OK || !resolvedName) {
            free(resolvedName);
            return fail(error, cfgErrorMessage(cr, @"Could not resolve destination filename."));
        }
        NSString *targetFilename = [NSString stringWithUTF8String:resolvedName] ?: desiredName;
        free(resolvedName);

        NSURL *targetURL = [destDirURL URLByAppendingPathComponent:targetFilename];
        if (!JNWrite(data, targetURL, error)) return NO;

        NSString *oldKey = canonicalPathKey(canonicalFilePath(currentURL));
        _selfDeletes[oldKey] = @(CFAbsoluteTimeGetCurrent());
        NSError *removeErr = nil;
        if (![fm removeItemAtURL:currentURL error:&removeErr]) {
            [_selfDeletes removeObjectForKey:oldKey];
            [fm removeItemAtURL:targetURL error:NULL];
            if (error) *error = removeErr;
            return NO;
        }

        rec.folderURL = destDirURL;
        rec.filename = targetFilename;
        rec.routeOrigin = destOrigin;
        rec.routeTag = destTag;
        rec.folderKey = canonicalFolderKey(destDirURL);

        _versions[rec.identifier] = version(targetURL);
        _hashes[rec.identifier] = sha256Hex(data);
        [_selfDeletes removeObjectForKey:canonicalPathKey(canonicalFilePath(targetURL))];
        ++rec.revision;
        ++moved;
    }
    if (outMovedCount) *outMovedCount = moved;
    return YES;
}

- (BOOL)assignTag:(NSString *)tag
      toFolderURL:(NSURL *)folderURL
        outOrigin:(JNRouteOrigin *)outOrigin
            error:(NSError **)error {
    return [self assignTag:tag toFolderURL:folderURL outOrigin:outOrigin movedCount:NULL error:error];
}

- (BOOL)assignTag:(NSString *)tag
      toFolderURL:(NSURL *)folderURL
        outOrigin:(JNRouteOrigin *)outOrigin
       movedCount:(NSUInteger *)outMovedCount
            error:(NSError **)error {
    if (outMovedCount) *outMovedCount = 0;
    if (![version(_localConfigURL) isEqual:_stateVersion]) {
        return fail(error, @"Archive metadata changed outside Jotilla MD. Reload before changing routes.");
    }
    char *norm = NULL;
    CfgResult normRes = cfg_normalize_tag(tag.UTF8String, &norm);
    if (normRes != CFG_OK || !norm) {
        free(norm);
        return fail(error, cfgErrorMessage(normRes, @"Invalid tag name."));
    }
    NSString *normTag = [NSString stringWithUTF8String:norm];
    free(norm);
    if (!normTag.length) {
        return fail(error, @"Invalid tag name.");
    }

    NSURL *canonFolder = canonicalFolderURL(folderURL);
    if (![NSFileManager.defaultManager createDirectoryAtURL:canonFolder withIntermediateDirectories:YES attributes:nil error:error]) {
        return NO;
    }

    CfgLocalConfig nextLocal;
    if (!buildCfgFromState(&_localConfig, _stateApp ?: @{}, _stateNotes ?: @{}, &nextLocal, error)) return NO;

    CfgSharedRoutes nextShared;
    if (cfg_shared_copy(&_sharedRoutes, &nextShared) != CFG_OK) {
        cfg_local_free(&nextLocal);
        return fail(error, @"Not enough memory to update routes.");
    }

    CfgRouteOrigin cOrigin = CFG_ORIGIN_LOCAL;
    CfgResult r = cfg_assign_tag_folder(&nextLocal, &nextShared, normTag.UTF8String, canonFolder.path.UTF8String, true, &cOrigin, NULL);
    if (r != CFG_OK) {
        cfg_local_free(&nextLocal);
        cfg_shared_free(&nextShared);
        return fail(error, cfgErrorMessage(r, @"Could not assign tag route."));
    }

    if (cOrigin == CFG_ORIGIN_SHARED) {
        if (!_routesFileURL) {
            cfg_local_free(&nextLocal);
            cfg_shared_free(&nextShared);
            return fail(error, @"No sync root configured for shared route.");
        }
        if (![self writeSharedRoutes:&nextShared atURL:_routesFileURL error:error]) {
            cfg_local_free(&nextLocal);
            cfg_shared_free(&nextShared);
            return NO;
        }
    }

    NSData *localData = serializeLocalConfig(&nextLocal, error);
    cfg_local_free(&nextLocal);
    cfg_shared_free(&nextShared);
    if (!localData) return NO;
    if (!JNWrite(localData, _localConfigURL, error)) return NO;

    if (outOrigin) *outOrigin = (JNRouteOrigin)cOrigin;
    if (![self reload:error]) return NO;
    return [self relocateRecordsMatchingTag:normTag movedCount:outMovedCount error:error];
}

- (BOOL)removeRouteForTag:(NSString *)tag origin:(JNRouteOrigin)origin error:(NSError **)error {
    if (![version(_localConfigURL) isEqual:_stateVersion]) {
        return fail(error, @"Archive metadata changed outside Jotilla MD. Reload before changing routes.");
    }
    if (origin == JNRouteOriginShared) {
        if (!_routesFileURL) return fail(error, @"No sync root configured.");
        CfgSharedRoutes nextShared;
        if (cfg_shared_copy(&_sharedRoutes, &nextShared) != CFG_OK) {
            return fail(error, @"Not enough memory to update routes.");
        }
        bool removed = cfg_shared_remove_route(&nextShared, tag.UTF8String);
        if (removed && ![self writeSharedRoutes:&nextShared atURL:_routesFileURL error:error]) {
            cfg_shared_free(&nextShared);
            return NO;
        }
        cfg_shared_free(&nextShared);
        return removed ? [self reload:error] : YES;
    }

    if (origin == JNRouteOriginLocal) {
        CfgLocalConfig nextLocal;
        if (!buildCfgFromState(&_localConfig, _stateApp ?: @{}, _stateNotes ?: @{}, &nextLocal, error)) return NO;
        bool removed = cfg_local_remove_route(&nextLocal, tag.UTF8String);
        if (!removed) {
            cfg_local_free(&nextLocal);
            return YES;
        }
        NSData *localData = serializeLocalConfig(&nextLocal, error);
        cfg_local_free(&nextLocal);
        if (!localData) return NO;
        if (!JNWrite(localData, _localConfigURL, error)) return NO;
        return [self reload:error];
    }

    return YES;
}

- (NSArray<JNFolderInfo *> *)promotableLocalRoutes {
    if (!_syncRootURL) return @[];
    NSMutableArray<JNFolderInfo *> *result = [NSMutableArray array];
    for (JNFolderInfo *info in self.configuredRoutes) {
        if (info.origin != JNRouteOriginLocal || !info.routeTag.length || !info.directoryURL) continue;
        NSString *relPath = nil;
        if ([self classifyFolderURL:info.directoryURL storedPath:&relPath] == JNRouteOriginShared && relPath.length) {
            JNFolderInfo *copy = [JNFolderInfo new];
            copy.origin = JNRouteOriginLocal;
            copy.routeTag = info.routeTag;
            copy.directoryURL = info.directoryURL;
            copy.relativePath = relPath;
            copy.displayName = info.displayName;
            copy.folderKey = info.folderKey;
            copy.shadowed = info.shadowed;
            [result addObject:copy];
        }
    }
    return result;
}

- (BOOL)promoteLocalRoutesToCloud:(nullable NSArray<NSString *> *)tags
                    promotedCount:(nullable NSUInteger *)outCount
                            error:(NSError **)error {
    if (outCount) *outCount = 0;
    if (!_syncRootURL || !_routesFileURL) {
        return fail(error, @"Choose a Cloud Sync root folder before moving routes to Cloud Sync.");
    }
    if (![version(_localConfigURL) isEqual:_stateVersion]) {
        return fail(error, @"Archive metadata changed outside Jotilla MD. Reload before changing routes.");
    }

    NSSet<NSString *> *filter = nil;
    if (tags) {
        NSMutableSet<NSString *> *normSet = [NSMutableSet setWithCapacity:tags.count];
        for (NSString *t in tags) {
            char *norm = NULL;
            if (cfg_normalize_tag(t.UTF8String, &norm) == CFG_OK && norm) {
                NSString *ns = [NSString stringWithUTF8String:norm];
                if (ns.length) [normSet addObject:ns];
            }
            free(norm);
        }
        filter = normSet;
    }

    NSArray<JNFolderInfo *> *candidates = [self promotableLocalRoutes];
    if (!candidates.count) return YES;

    CfgLocalConfig nextLocal;
    if (!buildCfgFromState(&_localConfig, _stateApp ?: @{}, _stateNotes ?: @{}, &nextLocal, error)) return NO;

    CfgSharedRoutes nextShared;
    if (cfg_shared_copy(&_sharedRoutes, &nextShared) != CFG_OK) {
        cfg_local_free(&nextLocal);
        return fail(error, @"Not enough memory to update routes.");
    }

    NSUInteger promoted = 0;
    for (JNFolderInfo *info in candidates) {
        if (filter && ![filter containsObject:info.routeTag]) continue;
        if (!info.relativePath.length) continue;
        CfgResult sr = cfg_shared_set_route(&nextShared, info.routeTag.UTF8String, info.relativePath.UTF8String);
        if (sr != CFG_OK) {
            cfg_local_free(&nextLocal);
            cfg_shared_free(&nextShared);
            return fail(error, cfgErrorMessage(sr, @"Could not add cloud route."));
        }
        cfg_shared_add_tag(&nextShared, info.routeTag.UTF8String, NULL);
        cfg_local_remove_route(&nextLocal, info.routeTag.UTF8String);
        ++promoted;
    }

    if (promoted == 0) {
        cfg_local_free(&nextLocal);
        cfg_shared_free(&nextShared);
        return YES;
    }

    if (![self writeSharedRoutes:&nextShared atURL:_routesFileURL error:error]) {
        cfg_local_free(&nextLocal);
        cfg_shared_free(&nextShared);
        return NO;
    }

    NSData *localData = serializeLocalConfig(&nextLocal, error);
    cfg_local_free(&nextLocal);
    cfg_shared_free(&nextShared);
    if (!localData) return NO;
    if (!JNWrite(localData, _localConfigURL, error)) return NO;

    if (outCount) *outCount = promoted;
    return [self reload:error];
}

/* Copy into an exclusively locked empty archive. The caller changes its
   preference only after this returns, then removes verified original files. */
- (JNStore *)copyToDirectory:(NSURL *)directory error:(NSError **)error {
    directory = canonicalFolderURL(directory);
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
