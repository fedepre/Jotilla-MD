#import <AppKit/AppKit.h>

NS_ASSUME_NONNULL_BEGIN
FOUNDATION_EXPORT NSURL *JNProfileRoot(NSURL *support);
FOUNDATION_EXPORT NSString *JNPlain(NSString *text);
FOUNDATION_EXPORT BOOL JNWrite(NSData *data, NSURL *url, NSError * _Nullable * _Nullable error);
FOUNDATION_EXPORT NSString * _Nullable JNNormalizeTags(NSString *text, NSError * _Nullable * _Nullable error);

typedef NS_ENUM(NSInteger, JNRouteOrigin) {
    JNRouteOriginDefault = 0,
    JNRouteOriginShared = 1,
    JNRouteOriginLocal = 2
};

@interface JNFolderInfo : NSObject
@property(nonatomic) JNRouteOrigin origin;
@property(nonatomic, copy, nullable) NSString *routeTag;
@property(nonatomic, strong) NSURL *directoryURL;
@property(nonatomic, copy, nullable) NSString *relativePath;
@property(nonatomic, copy) NSString *displayName;
@property(nonatomic, copy) NSString *folderKey;
@property(nonatomic) BOOL shadowed;
@end

@interface JNRecord : NSObject
@property(nonatomic, copy) NSString *identifier;
@property(nonatomic, copy) NSString *filename;
@property(nonatomic, copy) NSString *title;
@property(nonatomic, copy) NSString *displayTitle;
@property(nonatomic, copy) NSString *tags;
@property(nonatomic) NSUInteger day;
@property(nonatomic) NSUInteger createdDay, revision;
@property(nonatomic) BOOL persisted;
@property(nonatomic) BOOL hasFrontmatter;
@property(nonatomic, copy, nullable) NSString *createdISO;
@property(nonatomic, copy, nullable) NSString *updatedISO;
@property(nonatomic, strong, nullable) NSURL *folderURL;
@property(nonatomic) JNRouteOrigin routeOrigin;
@property(nonatomic, copy, nullable) NSString *routeTag;
@property(nonatomic, copy, nullable) NSString *folderKey;
@property(nonatomic, strong) NSMutableDictionary<NSString *, NSString *> *settings;
@property(nonatomic, strong) NSMutableArray<NSArray<NSString *> *> *yamlExtras;
@end

@interface JNExternalChangeSet : NSObject
@property(nonatomic) BOOL routesChanged;
@property(nonatomic, strong) NSArray<JNRecord *> *addedRecords;
@property(nonatomic, strong) NSArray<JNRecord *> *updatedRecords;
@property(nonatomic, strong) NSArray<JNRecord *> *removedRecords;
@property(nonatomic, strong) NSArray<JNRecord *> *conflictedRecords;
@property(nonatomic, strong) NSSet<NSString *> *deletedConflictIDs;
@property(nonatomic, readonly) BOOL hasChanges;
@end

/* Main-thread metadata snapshot. Search takes an immutable copy and reads .md
   files on its one serial queue; editor contents never enter the search cache. */
@interface JNStore : NSObject
@property(nonatomic, strong, readonly) NSURL *directory;
@property(nonatomic, strong, readonly) NSURL *localConfigURL;
@property(nonatomic, strong, readonly, nullable) NSURL *syncRootURL;
@property(nonatomic, strong, readonly, nullable) NSURL *routesFileURL;
@property(nonatomic, copy, readonly) NSString *defaultRelativeDir;
@property(nonatomic, strong, readonly) NSArray<JNFolderInfo *> *folders;
@property(nonatomic, strong, readonly) NSArray<JNFolderInfo *> *configuredRoutes;
@property(nonatomic, copy, readonly) NSArray<NSString *> *sharedTags;
@property(nonatomic, strong, readonly) NSArray<JNRecord *> *records;
@property(nonatomic, strong, readonly) NSMutableDictionary<NSString *, NSString *> *preferences;
@property(nonatomic, readonly) BOOL lastSaveConflict;

- (nullable instancetype)initWithDirectory:(NSURL *)directory error:(NSError * _Nullable * _Nullable)error;
- (nullable instancetype)initWithLocalConfigURL:(NSURL *)localConfigURL
                              fallbackDirectory:(nullable NSURL *)fallbackDirectory
                                          error:(NSError * _Nullable * _Nullable)error;
- (BOOL)reload:(NSError * _Nullable * _Nullable)error;
- (JNRecord *)newRecord;
- (nullable NSAttributedString *)read:(JNRecord *)record error:(NSError * _Nullable * _Nullable)error;
- (nullable NSAttributedString *)reloadRecord:(JNRecord *)record error:(NSError * _Nullable * _Nullable)error;
- (BOOL)recordChangedOnDisk:(JNRecord *)record;
- (BOOL)save:(JNRecord *)record text:(NSAttributedString *)text error:(NSError * _Nullable * _Nullable)error;
- (BOOL)forceSave:(JNRecord *)record text:(NSAttributedString *)text error:(NSError * _Nullable * _Nullable)error;
- (void)discardConflictedDeletedRecord:(JNRecord *)record;
- (nullable JNExternalChangeSet *)reconcileExternalChangesAtPaths:(nullable NSSet<NSString *> *)changedPaths
                                                     isRecordDirty:(BOOL (^ _Nullable)(JNRecord *record))isDirty
                                                             error:(NSError * _Nullable * _Nullable)error;
- (nullable NSData *)serializedMarkdownFor:(JNRecord *)record text:(NSAttributedString *)text error:(NSError * _Nullable * _Nullable)error;
- (BOOL)saveMetadata:(NSError * _Nullable * _Nullable)error;
- (BOOL)remove:(JNRecord *)record error:(NSError * _Nullable * _Nullable)error;
- (NSURL *)URLForRecord:(JNRecord *)record;
- (NSURL *)URLFor:(JNRecord *)record extension:(NSString *)extension;

- (BOOL)setSyncRoot:(nullable NSURL *)syncRootURL
    detectedExistingRoutes:(nullable BOOL *)outDetected
                     error:(NSError * _Nullable * _Nullable)error;
- (BOOL)setDefaultRelativeDirectory:(NSString *)relPath error:(NSError * _Nullable * _Nullable)error;
- (JNRouteOrigin)classifyFolderURL:(NSURL *)folderURL storedPath:(NSString * _Nullable * _Nullable)outStoredPath;
- (BOOL)assignTag:(NSString *)tag
      toFolderURL:(NSURL *)folderURL
        outOrigin:(nullable JNRouteOrigin *)outOrigin
            error:(NSError * _Nullable * _Nullable)error;
- (BOOL)assignTag:(NSString *)tag
      toFolderURL:(NSURL *)folderURL
        outOrigin:(nullable JNRouteOrigin *)outOrigin
       movedCount:(nullable NSUInteger *)outMovedCount
            error:(NSError * _Nullable * _Nullable)error;
- (BOOL)removeRouteForTag:(NSString *)tag origin:(JNRouteOrigin)origin error:(NSError * _Nullable * _Nullable)error;
- (NSArray<JNFolderInfo *> *)promotableLocalRoutes;
- (BOOL)promoteLocalRoutesToCloud:(nullable NSArray<NSString *> *)tags
                    promotedCount:(nullable NSUInteger *)outCount
                            error:(NSError * _Nullable * _Nullable)error;
- (NSURL *)destinationDirectoryForTags:(NSString *)tags
                                origin:(nullable JNRouteOrigin *)outOrigin
                            matchedTag:(NSString * _Nullable * _Nullable)outMatchedTag;

- (nullable JNStore *)copyToDirectory:(NSURL *)directory error:(NSError * _Nullable * _Nullable)error;
- (BOOL)removeTransferredFiles:(JNStore *)destination error:(NSError * _Nullable * _Nullable)error;
@end
NS_ASSUME_NONNULL_END
