#import "Store.h"

NS_ASSUME_NONNULL_BEGIN
@class JNApp;

@interface JNSettings : NSWindowController <NSTableViewDataSource, NSTableViewDelegate, NSWindowDelegate>
@property(nonatomic, weak) JNApp *app;
@property(nonatomic, strong, readonly) NSTextField *syncRootLabel;
@property(nonatomic, strong, readonly) NSTextField *defaultInboxLabel;
@property(nonatomic, strong, readonly) NSTextField *statusLabel;
@property(nonatomic, strong, readonly) NSTextField *tagField;
@property(nonatomic, strong, readonly) NSTableView *routesTable;
@property(nonatomic, strong, readonly) NSButton *chooseSyncRootButton;
@property(nonatomic, strong, readonly) NSButton *revealSyncRootButton;
@property(nonatomic, strong, readonly) NSButton *chooseInboxButton;
@property(nonatomic, strong, readonly) NSButton *revealInboxButton;
@property(nonatomic, strong, readonly) NSButton *addRouteButton;
@property(nonatomic, strong, readonly) NSButton *actionButton;
@property(nonatomic, strong, readonly) NSButton *removeButton;
@property(nonatomic, strong, readonly) NSButton *revealButton;

- (instancetype)initWithApp:(JNApp *)app;
- (void)refresh;
- (void)chooseSyncRoot:(nullable id)sender;
- (void)revealSyncRoot:(nullable id)sender;
- (void)chooseDefaultInbox:(nullable id)sender;
- (void)revealDefaultInbox:(nullable id)sender;
- (void)addRoute:(nullable id)sender;
- (BOOL)assignTag:(NSString *)tag toFolderURL:(NSURL *)folderURL;
- (void)performRowAction:(nullable id)sender;
- (void)removeSelectedRoute:(nullable id)sender;
- (void)revealSelectedRoute:(nullable id)sender;
@end
NS_ASSUME_NONNULL_END
