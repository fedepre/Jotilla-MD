#import "Store.h"
#import "MarkdownBridge.h"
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
static NSString *const kDefaultRelativeInbox = @"Jotilla/Inbox";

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

static NSString *canonicalFolderKey(NSURL *url) {
    NSURL *canon = canonicalFolderURL(url);
    char *norm = NULL;
    if (cfg_path_normalize(canon.path.UTF8String, CFG_SEP_POSIX, &norm) == CFG_OK && norm) {
        NSString *key = [[NSString stringWithUTF8String:norm] lowercaseStringWithLocale:[NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"]];
        free(norm);
        if (key) return key;
    }
    return [canon.path lowercaseStringWithLocale:[NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"]] ?: @"";
}

static bool fileExistsInDirectory(const char *filename, void *ctx) {
    NSURL *dir = (__bridge NSURL *)ctx;
    NSString *name = [NSString stringWithUTF8String:filename];
    if (!name.length) return false;
    NSURL *candidate = [dir URLByAppendingPathComponent:name];
    return [NSFileManager.defaultManager fileExistsAtPath:candidate.path] ? true : false;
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

@implementation JNStore {
    NSURL *_localConfigURL;
    NSURL *_fallbackDirectory;
    NSURL *_syncRootURL;
    NSURL *_routesFileURL;
    NSString *_defaultRelativeDir;
    NSArray<JNFolderInfo *> *_folders;
    NSArray<JNFolderInfo *> *_configuredRoutes;
    CfgLocalConfig _localConfig;
    CfgSharedRoutes _sharedRoutes;
    NSMutableArray<JNRecord *> *_items;
    NSMutableDictionary<NSString *, NSString *> *_stateApp;
    NSMutableDictionary<NSString *, NSMutableDictionary<NSString *, NSString *> *> *_stateNotes;
    NSData *_stateSnapshot;
    NSString *_stateVersion;
    NSMutableDictionary<NSString *, NSString *> *_versions;
    NSDictionary *_savedState;
    int _lock;
}

@synthesize directory = _directory, localConfigURL = _localConfigURL, syncRootURL = _syncRootURL,
            routesFileURL = _routesFileURL, defaultRelativeDir = _defaultRelativeDir,
            folders = _folders, configuredRoutes = _configuredRoutes;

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

    NSURL *cfgParent = canonicalFolderURL(localConfigURL.URLByDeletingLastPathComponent);
    if (![NSFileManager.defaultManager createDirectoryAtURL:cfgParent withIntermediateDirectories:YES attributes:nil error:error]) return nil;
    _localConfigURL = [cfgParent URLByAppendingPathComponent:localConfigURL.lastPathComponent];
    _fallbackDirectory = fallbackDirectory ? canonicalFolderURL(fallbackDirectory) : nil;

    /* Keep the lock name shared with older releases: two brands must never
       write to the same archive concurrently. */
    NSURL *lockURL = [cfgParent URLByAppendingPathComponent:@".jotila.lock"];
    _lock = open(lockURL.fileSystemRepresentation, O_CREAT | O_RDWR, 0600);
    if (_lock < 0 || flock(_lock, LOCK_EX | LOCK_NB)) {
        fail(error, @"This archive is unavailable or already open in another Jotilla process.");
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
    return JNWrite(data, url, error);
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

        char *routesPath = NULL;
        if (cfg_routes_file_path(localCfg.sync_root, CFG_SEP_POSIX, &routesPath) != CFG_OK || !routesPath) {
            free(routesPath);
            cfg_local_free(&localCfg);
            cfg_shared_free(&sharedCfg);
            return fail(error, @"Could not resolve routes.json path.");
        }
        routesFileURL = [NSURL fileURLWithPath:[NSString stringWithUTF8String:routesPath] isDirectory:NO];
        free(routesPath);

        if ([NSFileManager.defaultManager fileExistsAtPath:routesFileURL.path]) {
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
            if (routesData.length) {
                CfgResult r = cfg_shared_parse(routesData.bytes, routesData.length, &sharedCfg);
                if (r != CFG_OK) {
                    cfg_local_free(&localCfg);
                    cfg_shared_free(&sharedCfg);
                    return fail(error, cfgErrorMessage(r, @"The shared routes.json file is invalid."));
                }
            }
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

    NSMutableArray<JNFolderInfo *> *folders = [NSMutableArray array];
    NSMutableSet<NSString *> *seenKeys = [NSMutableSet set];

    if (hasSync) {
        CfgFolderList cFolders;
        CfgResult cr = cfg_collect_folders(&localCfg, &sharedCfg, CFG_SEP_POSIX, true, &cFolders);
        if (cr != CFG_OK) {
            cfg_local_free(&localCfg);
            cfg_shared_free(&sharedCfg);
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
        if (cfg_collect_folders(&localCfg, NULL, CFG_SEP_POSIX, true, &cFolders) == CFG_OK) {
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
        for (size_t i = 0; i < sharedCfg.route_count; ++i) {
            const char *tag = sharedCfg.routes[i].tag;
            const char *rel = sharedCfg.routes[i].path;
            char *resolved = NULL;
            if (cfg_path_resolve(localCfg.sync_root, rel, CFG_SEP_POSIX, &resolved) != CFG_OK || !resolved) {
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
            info.shadowed = cfg_local_get_route(&localCfg, tag) != NULL;
            info.displayName = info.relativePath ?: dirURL.path;
            [configuredRoutes addObject:info];
        }
    }
    for (size_t i = 0; i < localCfg.local_route_count; ++i) {
        const char *tag = localCfg.local_routes[i].tag;
        const char *absP = localCfg.local_routes[i].path;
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

    NSMutableArray<JNRecord *> *items = [NSMutableArray array];
    NSMutableSet<NSString *> *seenIDs = [NSMutableSet set];
    NSMutableDictionary<NSString *, NSString *> *versions = [NSMutableDictionary dictionary];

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
    }

    [items sortUsingComparator:^NSComparisonResult(JNRecord *a, JNRecord *b) {
        return a.createdDay == b.createdDay
            ? [b.identifier compare:a.identifier]
            : (a.createdDay > b.createdDay ? NSOrderedAscending : NSOrderedDescending);
    }];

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
    _defaultRelativeDir = (sharedCfg.default_dir && sharedCfg.default_dir[0])
                              ? ([NSString stringWithUTF8String:sharedCfg.default_dir] ?: kDefaultRelativeInbox)
                              : kDefaultRelativeInbox;
    _folders = [folders copy];
    _configuredRoutes = [configuredRoutes copy];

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

- (BOOL)saveMetadata:(NSError **)error {
    if (![version(_localConfigURL) isEqual:_stateVersion]) {
        return fail(error, @"Archive metadata changed outside Jotilla. Reload the archive before editing further.");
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
    NSURL *currentURL = [self URLForRecord:record];
    NSString *expected = _versions[record.identifier] ?: @"missing";
    if (![version(currentURL) isEqual:expected]) {
        return fail(error, @"This note changed outside Jotilla. Export your edit as a copy, then reload the archive.");
    }
    if (![version(_localConfigURL) isEqual:_stateVersion]) {
        return fail(error, @"Archive metadata changed outside Jotilla. Export your edit as a copy, then reload the archive.");
    }

    NSString *bodyMarkdown = JNAttributedStringToMarkdown(text);
    if (!trimWhitespace(record.title).length && !trimWhitespace(bodyMarkdown).length) {
        if ([expected isEqual:@"missing"]) return YES;
        if (![self remove:record error:error]) return NO;
        record.day = 0;
        return YES;
    }

    JNRouteOrigin destOrigin = JNRouteOriginDefault;
    NSString *destTag = nil;
    NSURL *destDirURL = [self destinationDirectoryForTags:record.tags origin:&destOrigin matchedTag:&destTag];
    if (![NSFileManager.defaultManager createDirectoryAtURL:destDirURL withIntermediateDirectories:YES attributes:nil error:error]) {
        return NO;
    }

    NSURL *currentDir = canonicalFolderURL(record.folderURL ?: _directory);
    BOOL isNewFile = [expected isEqual:@"missing"];
    BOOL dirChanged = !isNewFile && !cfg_paths_equal(currentDir.path.UTF8String, destDirURL.path.UTF8String, true);

    NSString *desiredName = record.filename.length ? record.filename : [record.identifier stringByAppendingPathExtension:@"md"];
    NSString *targetFilename = desiredName;
    if (isNewFile || dirChanged) {
        char *resolvedName = NULL;
        CfgResult cr = cfg_resolve_filename_collision(desiredName.UTF8String,
                                                      record.identifier.UTF8String,
                                                      fileExistsInDirectory,
                                                      (__bridge void *)destDirURL,
                                                      &resolvedName);
        if (cr != CFG_OK || !resolvedName) {
            free(resolvedName);
            return fail(error, cfgErrorMessage(cr, @"Could not resolve destination filename."));
        }
        targetFilename = [NSString stringWithUTF8String:resolvedName] ?: desiredName;
        free(resolvedName);
    }

    NSURL *targetURL = [destDirURL URLByAppendingPathComponent:targetFilename];

    NSString *nowISO = JNFormatUTCTimestamp(NSDate.date);
    if (!record.createdISO.length) record.createdISO = nowISO;
    record.updatedISO = nowISO;

    NSData *mdData = [self serializedMarkdownFor:record text:text error:error];
    if (!mdData) return NO;
    if (!JNWrite(mdData, targetURL, error)) return NO;

    if (dirChanged && [NSFileManager.defaultManager fileExistsAtPath:currentURL.path]) {
        NSError *removeErr = nil;
        if (![NSFileManager.defaultManager removeItemAtURL:currentURL error:&removeErr]) {
            [NSFileManager.defaultManager removeItemAtURL:targetURL error:NULL];
            if (error) *error = removeErr;
            return NO;
        }
    }

    record.folderURL = destDirURL;
    record.filename = targetFilename;
    record.routeOrigin = destOrigin;
    record.routeTag = destTag;
    record.folderKey = canonicalFolderKey(destDirURL);

    _versions[record.identifier] = version(targetURL);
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
    if (![version(_localConfigURL) isEqual:_stateVersion]) {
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

- (BOOL)setSyncRoot:(nullable NSURL *)syncRootURL
    detectedExistingRoutes:(nullable BOOL *)outDetected
                     error:(NSError **)error {
    if (![version(_localConfigURL) isEqual:_stateVersion]) {
        return fail(error, @"Archive metadata changed outside Jotilla. Reload before changing sync settings.");
    }
    if (outDetected) *outDetected = NO;

    CfgLocalConfig nextLocal;
    if (!buildCfgFromState(&_localConfig, _stateApp ?: @{}, _stateNotes ?: @{}, &nextLocal, error)) return NO;

    if (syncRootURL) {
        NSURL *canon = canonicalFolderURL(syncRootURL);
        if (![NSFileManager.defaultManager createDirectoryAtURL:canon withIntermediateDirectories:YES attributes:nil error:error]) {
            cfg_local_free(&nextLocal);
            return NO;
        }
        CfgResult r = cfg_local_set_sync_root(&nextLocal, canon.path.UTF8String);
        if (r != CFG_OK) {
            cfg_local_free(&nextLocal);
            return fail(error, cfgErrorMessage(r, @"Could not set sync_root."));
        }

        char *routesPath = NULL;
        r = cfg_routes_file_path(nextLocal.sync_root, CFG_SEP_POSIX, &routesPath);
        if (r != CFG_OK || !routesPath) {
            free(routesPath);
            cfg_local_free(&nextLocal);
            return fail(error, @"Could not resolve routes.json path.");
        }
        NSURL *routesURL = [NSURL fileURLWithPath:[NSString stringWithUTF8String:routesPath] isDirectory:NO];
        free(routesPath);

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
    cfg_shared_init(&nextShared);
    if (_sharedRoutes.default_dir) cfg_shared_set_default(&nextShared, _sharedRoutes.default_dir);
    for (size_t i = 0; i < _sharedRoutes.route_count; ++i) {
        cfg_shared_set_route(&nextShared, _sharedRoutes.routes[i].tag, _sharedRoutes.routes[i].path);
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

- (BOOL)assignTag:(NSString *)tag
      toFolderURL:(NSURL *)folderURL
        outOrigin:(JNRouteOrigin *)outOrigin
            error:(NSError **)error {
    if (![version(_localConfigURL) isEqual:_stateVersion]) {
        return fail(error, @"Archive metadata changed outside Jotilla. Reload before changing routes.");
    }
    NSURL *canonFolder = canonicalFolderURL(folderURL);
    if (![NSFileManager.defaultManager createDirectoryAtURL:canonFolder withIntermediateDirectories:YES attributes:nil error:error]) {
        return NO;
    }

    CfgLocalConfig nextLocal;
    if (!buildCfgFromState(&_localConfig, _stateApp ?: @{}, _stateNotes ?: @{}, &nextLocal, error)) return NO;

    CfgSharedRoutes nextShared;
    cfg_shared_init(&nextShared);
    if (_sharedRoutes.default_dir) cfg_shared_set_default(&nextShared, _sharedRoutes.default_dir);
    for (size_t i = 0; i < _sharedRoutes.route_count; ++i) {
        cfg_shared_set_route(&nextShared, _sharedRoutes.routes[i].tag, _sharedRoutes.routes[i].path);
    }

    CfgRouteOrigin cOrigin = CFG_ORIGIN_LOCAL;
    CfgResult r = cfg_assign_tag_folder(&nextLocal, &nextShared, tag.UTF8String, canonFolder.path.UTF8String, true, &cOrigin, NULL);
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
    return [self reload:error];
}

- (BOOL)removeRouteForTag:(NSString *)tag origin:(JNRouteOrigin)origin error:(NSError **)error {
    if (![version(_localConfigURL) isEqual:_stateVersion]) {
        return fail(error, @"Archive metadata changed outside Jotilla. Reload before changing routes.");
    }
    if (origin == JNRouteOriginShared) {
        if (!_routesFileURL) return fail(error, @"No sync root configured.");
        CfgSharedRoutes nextShared;
        cfg_shared_init(&nextShared);
        if (_sharedRoutes.default_dir) cfg_shared_set_default(&nextShared, _sharedRoutes.default_dir);
        for (size_t i = 0; i < _sharedRoutes.route_count; ++i) {
            cfg_shared_set_route(&nextShared, _sharedRoutes.routes[i].tag, _sharedRoutes.routes[i].path);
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
