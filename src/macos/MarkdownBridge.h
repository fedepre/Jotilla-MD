#import <AppKit/AppKit.h>
#include "../core/md_doc.h"
#include "../core/md_format.h"

NS_ASSUME_NONNULL_BEGIN

FOUNDATION_EXPORT NSAttributedStringKey const JNBlockTypeAttributeName;
FOUNDATION_EXPORT NSAttributedStringKey const JNInlineStyleAttributeName;

FOUNDATION_EXPORT NSFont *JNMarkdownFont(MdBlockType blockType, uint8_t style);
FOUNDATION_EXPORT NSDictionary<NSAttributedStringKey, id> *JNMarkdownAttributes(MdBlockType blockType, uint8_t style, NSColor *ink);
FOUNDATION_EXPORT uint8_t JNInferInlineStyle(NSDictionary<NSAttributedStringKey, id> *attrs, MdBlockType blockType);
FOUNDATION_EXPORT NSAttributedString *JNMarkdownToAttributedString(const char *markdown, size_t len, NSColor *ink);
FOUNDATION_EXPORT NSAttributedString *JNMarkdownToAttributedStringScaled(const char *markdown, size_t len, NSColor *ink, CGFloat scale);
FOUNDATION_EXPORT NSString *JNAttributedStringToMarkdown(NSAttributedString *text);

FOUNDATION_EXPORT NSString *JNColorNameForPalette(NSInteger palette, NSInteger color);
FOUNDATION_EXPORT BOOL JNParseColorName(NSString * _Nullable name, NSInteger *outPalette, NSInteger *outColor);
FOUNDATION_EXPORT NSString *JNFormatUTCTimestamp(NSDate *date);

NS_ASSUME_NONNULL_END
