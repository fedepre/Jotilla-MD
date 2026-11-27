#import "App.h"

NS_ASSUME_NONNULL_BEGIN

@interface JNShortcutsHint : NSWindowController
@property(nonatomic, readonly) BOOL visible;
@property(nonatomic, readonly) BOOL pinned;
@property(nonatomic, copy, readonly) NSString *summaryText;
- (instancetype)initWithNote:(JNNote *)note;
- (void)showRelativeToRect:(NSRect)screenRect pinned:(BOOL)pinned;
- (void)hide;
- (void)noteButtonHoverChanged:(BOOL)hovered anchorRect:(NSRect)screenRect;
- (void)togglePinnedRelativeToRect:(NSRect)screenRect;
+ (NSString *)accessibilitySummary;
@end

NS_ASSUME_NONNULL_END
