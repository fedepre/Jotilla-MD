#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

/* Real-time FSEvents watcher across all mapped note folders and routes.json. */
@interface JNWatcher : NSObject
@property(nonatomic, copy, readonly) NSArray<NSURL *> *watchedDirectories;
@property(nonatomic) NSTimeInterval latency;
@property(nonatomic) NSTimeInterval debounceInterval;
@property(nonatomic, readonly, getter=isRunning) BOOL running;

- (instancetype)initWithHandler:(void (^)(NSSet<NSString *> * _Nullable changedPaths))handler;
- (void)watchDirectories:(NSArray<NSURL *> *)directories;
- (void)stop;
@end

NS_ASSUME_NONNULL_END
