#import "Watcher.h"
#import <CoreServices/CoreServices.h>

static NSString *canonicalPathString(NSString *path, BOOL isDirectory) {
    if (!path.length) return @"";
    NSURL *url = [NSURL fileURLWithPath:path isDirectory:isDirectory];
    NSURL *parent = url.URLByDeletingLastPathComponent.URLByStandardizingPath.URLByResolvingSymlinksInPath;
    NSString *last = url.lastPathComponent;
    if (isDirectory) {
        NSURL *resolved = url.URLByStandardizingPath.URLByResolvingSymlinksInPath;
        if (resolved.path.length) return resolved.path;
    }
    if (parent.path.length && last.length) {
        return [parent URLByAppendingPathComponent:last isDirectory:isDirectory].path;
    }
    return url.URLByStandardizingPath.path ?: path;
}

static NSString *lowercaseKey(NSString *path) {
    return [path lowercaseStringWithLocale:[NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"]] ?: @"";
}

static BOOL pathIsEqualOrDescendant(NSString *candidateKey, NSString *parentKey) {
    if ([candidateKey isEqual:parentKey]) return YES;
    NSString *prefix = [parentKey hasSuffix:@"/"] ? parentKey : [parentKey stringByAppendingString:@"/"];
    return [candidateKey hasPrefix:prefix];
}

static NSString * _Nullable nearestExistingAncestor(NSString *dirPath) {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSString *cur = dirPath;
    while (cur.length > 1) {
        BOOL isDir = NO;
        if ([fm fileExistsAtPath:cur isDirectory:&isDir] && isDir) {
            return canonicalPathString(cur, YES);
        }
        NSString *parent = cur.stringByDeletingLastPathComponent;
        if (!parent.length || [parent isEqual:cur]) break;
        cur = parent;
    }
    BOOL isDir = NO;
    if ([fm fileExistsAtPath:@"/" isDirectory:&isDir] && isDir) return @"/";
    return nil;
}

@implementation JNWatcher {
    void (^_handler)(NSSet<NSString *> * _Nullable changedPaths);
    dispatch_queue_t _queue;
    dispatch_source_t _debounceTimer;
    FSEventStreamRef _stream;
    NSArray<NSURL *> *_watchedDirectories;
    NSArray<NSString *> *_targetDirPaths;
    NSSet<NSString *> *_targetDirKeys;
    NSArray<NSString *> *_streamRoots;
    NSMutableSet<NSString *> *_pendingPaths;
    BOOL _needsFullRescan;
    BOOL _running;
    uint64_t _generation;
}

@synthesize watchedDirectories = _watchedDirectories, running = _running;

static void fsEventsCallback(ConstFSEventStreamRef streamRef,
                             void *clientCallBackInfo,
                             size_t numEvents,
                             void *eventPaths,
                             const FSEventStreamEventFlags eventFlags[],
                             const FSEventStreamEventId eventIds[]) {
    (void)streamRef;
    (void)eventIds;
    JNWatcher *watcher = (__bridge JNWatcher *)clientCallBackInfo;
    if (!watcher) return;
    NSArray<NSString *> *paths = (__bridge NSArray<NSString *> *)eventPaths;
    [watcher handleStreamEvents:paths flags:eventFlags count:numEvents];
}

- (instancetype)initWithHandler:(void (^)(NSSet<NSString *> * _Nullable changedPaths))handler {
    if (!(self = [super init])) return nil;
    _handler = [handler copy];
    _latency = 0.15;
    _debounceInterval = 0.25;
    _queue = dispatch_queue_create("com.jotilla.fsevents", DISPATCH_QUEUE_SERIAL);
    dispatch_queue_set_specific(_queue, (__bridge const void *)self, (__bridge void *)self, NULL);
    _watchedDirectories = @[];
    _targetDirPaths = @[];
    _targetDirKeys = [NSSet set];
    _streamRoots = @[];
    _pendingPaths = [NSMutableSet set];
    return self;
}

- (void)dealloc {
    [self stop];
}

- (void)stop {
    if (_stream) {
        FSEventStreamStop(_stream);
        FSEventStreamInvalidate(_stream);
        FSEventStreamRelease(_stream);
        _stream = NULL;
    }
    _running = NO;
    if (_queue && dispatch_get_specific((__bridge const void *)self) == (__bridge void *)self) {
        if (_debounceTimer) {
            dispatch_source_cancel(_debounceTimer);
            _debounceTimer = nil;
        }
        [_pendingPaths removeAllObjects];
        _needsFullRescan = NO;
        ++_generation;
    } else if (_queue) {
        dispatch_sync(_queue, ^{
            if (self->_debounceTimer) {
                dispatch_source_cancel(self->_debounceTimer);
                self->_debounceTimer = nil;
            }
            [self->_pendingPaths removeAllObjects];
            self->_needsFullRescan = NO;
            ++self->_generation;
        });
    }
    _watchedDirectories = @[];
    _targetDirPaths = @[];
    _targetDirKeys = [NSSet set];
    _streamRoots = @[];
}

- (void)watchDirectories:(NSArray<NSURL *> *)directories {
    NSMutableArray<NSURL *> *canonDirs = [NSMutableArray array];
    NSMutableArray<NSString *> *targetPaths = [NSMutableArray array];
    NSMutableSet<NSString *> *targetKeys = [NSMutableSet set];

    for (NSURL *dir in directories) {
        if (!dir.isFileURL || !dir.path.length) continue;
        NSString *canon = canonicalPathString(dir.path, YES);
        NSString *key = lowercaseKey(canon);
        if (!canon.length || [targetKeys containsObject:key]) continue;
        [targetKeys addObject:key];
        [targetPaths addObject:canon];
        [canonDirs addObject:[NSURL fileURLWithPath:canon isDirectory:YES]];
    }

    NSArray<NSString *> *sortedTargets = [targetPaths sortedArrayUsingSelector:@selector(compare:)];

    /* Resolve existing stream roots and collapse redundant subdirectories. */
    NSMutableArray<NSString *> *candidates = [NSMutableArray array];
    NSMutableSet<NSString *> *candidateKeys = [NSMutableSet set];
    for (NSString *target in sortedTargets) {
        NSString *root = nearestExistingAncestor(target);
        if (!root.length) continue;
        NSString *key = lowercaseKey(root);
        if ([candidateKeys containsObject:key]) continue;
        [candidateKeys addObject:key];
        [candidates addObject:root];
    }

    NSArray<NSString *> *sortedCandidates = [candidates sortedArrayUsingComparator:^NSComparisonResult(NSString *a, NSString *b) {
        if (a.length != b.length) return a.length < b.length ? NSOrderedAscending : NSOrderedDescending;
        return [a compare:b];
    }];

    NSMutableArray<NSString *> *streamRoots = [NSMutableArray array];
    NSMutableArray<NSString *> *streamRootKeys = [NSMutableArray array];
    for (NSString *cand in sortedCandidates) {
        NSString *candKey = lowercaseKey(cand);
        BOOL covered = NO;
        for (NSString *existingKey in streamRootKeys) {
            if (pathIsEqualOrDescendant(candKey, existingKey)) {
                covered = YES;
                break;
            }
        }
        if (!covered) {
            [streamRoots addObject:cand];
            [streamRootKeys addObject:candKey];
        }
    }

    if (_running && [_targetDirPaths isEqual:sortedTargets] && [_streamRoots isEqual:streamRoots]) {
        return;
    }

    [self stop];

    _watchedDirectories = [canonDirs copy];
    _targetDirPaths = sortedTargets;
    _targetDirKeys = [targetKeys copy];
    _streamRoots = [streamRoots copy];

    if (!_streamRoots.count) return;

    FSEventStreamContext ctx = {0, (__bridge void *)self, NULL, NULL, NULL};
    FSEventStreamCreateFlags flags = kFSEventStreamCreateFlagFileEvents |
                                     kFSEventStreamCreateFlagUseCFTypes |
                                     kFSEventStreamCreateFlagNoDefer;
    _stream = FSEventStreamCreate(kCFAllocatorDefault,
                                  fsEventsCallback,
                                  &ctx,
                                  (__bridge CFArrayRef)_streamRoots,
                                  kFSEventStreamEventIdSinceNow,
                                  (CFTimeInterval)_latency,
                                  flags);
    if (!_stream) return;

    FSEventStreamSetDispatchQueue(_stream, _queue);
    if (!FSEventStreamStart(_stream)) {
        FSEventStreamInvalidate(_stream);
        FSEventStreamRelease(_stream);
        _stream = NULL;
        return;
    }
    _running = YES;
}

- (void)handleStreamEvents:(NSArray<NSString *> *)paths
                     flags:(const FSEventStreamEventFlags *)flags
                     count:(size_t)count {
    BOOL relevant = NO;
    NSArray<NSString *> *targetKeys = _targetDirKeys.allObjects;

    for (size_t i = 0; i < count; ++i) {
        if (i >= paths.count) break;
        NSString *rawPath = paths[i];
        FSEventStreamEventFlags f = flags[i];
        NSString *canon = canonicalPathString(rawPath, NO);
        NSString *canonKey = lowercaseKey(canon);

        if (f & (kFSEventStreamEventFlagMustScanSubDirs |
                 kFSEventStreamEventFlagUserDropped |
                 kFSEventStreamEventFlagKernelDropped |
                 kFSEventStreamEventFlagRootChanged)) {
            for (NSString *tKey in targetKeys) {
                if (pathIsEqualOrDescendant(canonKey, tKey) || pathIsEqualOrDescendant(tKey, canonKey)) {
                    _needsFullRescan = YES;
                    relevant = YES;
                    break;
                }
            }
            continue;
        }

        NSString *last = canon.lastPathComponent;
        if ([last hasPrefix:@"."]) continue;

        if ([_targetDirKeys containsObject:canonKey]) {
            if (f & (kFSEventStreamEventFlagItemCreated |
                     kFSEventStreamEventFlagItemRemoved |
                     kFSEventStreamEventFlagItemRenamed)) {
                [_pendingPaths addObject:canon];
                relevant = YES;
            }
            continue;
        }

        NSString *parent = canon.stringByDeletingLastPathComponent;
        NSString *parentKey = lowercaseKey(parent);
        if ([_targetDirKeys containsObject:parentKey]) {
            NSString *ext = last.pathExtension.lowercaseString;
            NSString *lowerName = last.lowercaseString;
            if ([ext isEqual:@"md"] || [lowerName isEqual:@"routes.json"]) {
                [_pendingPaths addObject:canon];
                relevant = YES;
            }
        }
    }

    if (relevant) {
        [self scheduleDebouncedDelivery];
    }
}

- (void)scheduleDebouncedDelivery {
    if (_debounceTimer) {
        dispatch_source_cancel(_debounceTimer);
        _debounceTimer = nil;
    }

    uint64_t expectedGen = _generation;
    dispatch_source_t timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, _queue);
    if (!timer) return;
    _debounceTimer = timer;

    uint64_t delayNs = (uint64_t)(MAX(0.05, _debounceInterval) * (double)NSEC_PER_SEC);
    dispatch_source_set_timer(timer, dispatch_time(DISPATCH_TIME_NOW, (int64_t)delayNs), DISPATCH_TIME_FOREVER, 20 * NSEC_PER_MSEC);

    __weak JNWatcher *weakSelf = self;
    dispatch_source_set_event_handler(timer, ^{
        JNWatcher *strong = weakSelf;
        if (!strong) return;
        if (strong->_debounceTimer == timer) {
            dispatch_source_cancel(timer);
            strong->_debounceTimer = nil;
        }
        if (strong->_generation != expectedGen) return;

        NSSet<NSString *> *paths = strong->_needsFullRescan ? nil : [strong->_pendingPaths copy];
        [strong->_pendingPaths removeAllObjects];
        strong->_needsFullRescan = NO;

        void (^handler)(NSSet<NSString *> * _Nullable) = strong->_handler;
        if (!handler) return;

        dispatch_async(dispatch_get_main_queue(), ^{
            JNWatcher *mainStrong = weakSelf;
            if (!mainStrong || !mainStrong->_running || mainStrong->_generation != expectedGen) return;
            handler(paths);
        });
    });

    dispatch_resume(timer);
}
@end
