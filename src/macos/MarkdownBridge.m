#import "MarkdownBridge.h"
#include "../colors.h"

NSAttributedStringKey const JNBlockTypeAttributeName = @"JNBlockType";
NSAttributedStringKey const JNInlineStyleAttributeName = @"JNInlineStyle";

static BOOL isHeadingBlock(MdBlockType blockType) {
    return blockType == MD_BLOCK_H1 || blockType == MD_BLOCK_H2 || blockType == MD_BLOCK_H3;
}

static CGFloat fontSizeForBlock(MdBlockType blockType) {
    switch (blockType) {
    case MD_BLOCK_H1: return 22.0;
    case MD_BLOCK_H2: return 19.0;
    case MD_BLOCK_H3: return 16.0;
    default:          return 14.0;
    }
}

static NSFont *markdownFontScaled(MdBlockType blockType, uint8_t style, CGFloat scale) {
    CGFloat effectiveScale = (scale > 0.0) ? scale : 1.0;
    CGFloat size = round(fontSizeForBlock(blockType) * effectiveScale * 2.0) / 2.0;
    BOOL bold = isHeadingBlock(blockType) || (style & MD_STYLE_BOLD) != 0;
    NSFontWeight weight = bold ? NSFontWeightBold : NSFontWeightRegular;
    NSFont *font = [NSFont monospacedSystemFontOfSize:size weight:weight];
    if (style & MD_STYLE_ITALIC) {
        NSFontManager *manager = NSFontManager.sharedFontManager;
        NSFont *italic = [manager convertFont:font toHaveTrait:NSItalicFontMask];
        if (([manager traitsOfFont:italic] & NSItalicFontMask) != 0) {
            return italic;
        }
        NSFontDescriptor *desc = [font.fontDescriptor fontDescriptorWithSymbolicTraits:
            font.fontDescriptor.symbolicTraits | NSFontDescriptorTraitItalic];
        NSFont *fromDesc = desc ? [NSFont fontWithDescriptor:desc size:size] : nil;
        if (fromDesc && ([manager traitsOfFont:fromDesc] & NSItalicFontMask) != 0) {
            return fromDesc;
        }
        NSString *menloName = bold ? @"Menlo-BoldItalic" : @"Menlo-Italic";
        NSFont *menlo = [NSFont fontWithName:menloName size:size];
        if (menlo) {
            return menlo;
        }
    }
    return font;
}

static NSDictionary<NSAttributedStringKey, id> *markdownAttributesScaled(MdBlockType blockType, uint8_t style, NSColor *ink, CGFloat scale) {
    BOOL underline = (style & MD_STYLE_UNDERLINE) != 0;
    BOOL strike = (style & MD_STYLE_STRIKE) != 0 || blockType == MD_BLOCK_CHECKBOX_CHECKED;
    return @{
        NSFontAttributeName: markdownFontScaled(blockType, style, scale),
        NSForegroundColorAttributeName: ink ?: NSColor.blackColor,
        JNBlockTypeAttributeName: @(blockType),
        JNInlineStyleAttributeName: @(style),
        NSUnderlineStyleAttributeName: @(underline ? NSUnderlineStyleSingle : 0),
        NSStrikethroughStyleAttributeName: @(strike ? NSUnderlineStyleSingle : 0)
    };
}

NSFont *JNMarkdownFont(MdBlockType blockType, uint8_t style) {
    return markdownFontScaled(blockType, style, 1.0);
}

NSDictionary<NSAttributedStringKey, id> *JNMarkdownAttributes(MdBlockType blockType, uint8_t style, NSColor *ink) {
    return markdownAttributesScaled(blockType, style, ink, 1.0);
}

NSAttributedString *JNMarkdownToAttributedStringScaled(const char *markdown, size_t len, NSColor *ink, CGFloat scale) {
    if (!markdown || !len) {
        return [[NSAttributedString alloc] initWithString:@""];
    }
    MdBlockList blocks;
    if (md_format_parse(markdown, len, &blocks) != MD_OK) {
        NSString *fallback = [[NSString alloc] initWithBytes:markdown length:len encoding:NSUTF8StringEncoding] ?: @"";
        return [[NSAttributedString alloc] initWithString:fallback attributes:markdownAttributesScaled(MD_BLOCK_PARAGRAPH, MD_STYLE_NONE, ink, scale)];
    }
    NSMutableAttributedString *result = [NSMutableAttributedString new];
    MdBlockType prevType = MD_BLOCK_PARAGRAPH;
    for (size_t bi = 0; bi < blocks.count; ++bi) {
        const MdBlock *blk = &blocks.items[bi];
        if (bi > 0) {
            NSDictionary *nlAttrs = markdownAttributesScaled(prevType, MD_STYLE_NONE, ink, scale);
            if (prevType == MD_BLOCK_CHECKBOX_CHECKED) {
                NSMutableDictionary *clean = [nlAttrs mutableCopy];
                clean[NSStrikethroughStyleAttributeName] = @(0);
                nlAttrs = clean;
            }
            [result appendAttributedString:[[NSAttributedString alloc] initWithString:@"\n" attributes:nlAttrs]];
        }
        if (blk->type == MD_BLOCK_CHECKBOX_UNCHECKED || blk->type == MD_BLOCK_CHECKBOX_CHECKED) {
            NSMutableString *prefix = [NSMutableString stringWithCapacity:blk->indent + 2];
            for (uint8_t s = 0; s < blk->indent; ++s) {
                [prefix appendString:@" "];
            }
            [prefix appendString:(blk->type == MD_BLOCK_CHECKBOX_CHECKED) ? @"\u2611 " : @"\u2610 "];
            NSMutableDictionary *prefixAttrs = [markdownAttributesScaled(MD_BLOCK_PARAGRAPH, MD_STYLE_NONE, ink, scale) mutableCopy];
            prefixAttrs[JNBlockTypeAttributeName] = @(blk->type);
            [result appendAttributedString:[[NSAttributedString alloc] initWithString:prefix attributes:prefixAttrs]];
        }
        for (size_t si = 0; si < blk->span_count; ++si) {
            const MdSpan *sp = &blk->spans[si];
            if (!sp->len) continue;
            NSString *str = [[NSString alloc] initWithBytes:sp->text length:sp->len encoding:NSUTF8StringEncoding];
            if (!str) continue;
            [result appendAttributedString:[[NSAttributedString alloc] initWithString:str attributes:markdownAttributesScaled(blk->type, sp->style, ink, scale)]];
        }
        prevType = blk->type;
    }
    md_blocks_free(&blocks);
    return result;
}

NSAttributedString *JNMarkdownToAttributedString(const char *markdown, size_t len, NSColor *ink) {
    return JNMarkdownToAttributedStringScaled(markdown, len, ink, 1.0);
}

uint8_t JNInferInlineStyle(NSDictionary<NSAttributedStringKey, id> *attrs, MdBlockType blockType) {
    NSNumber *explicit = attrs[JNInlineStyleAttributeName];
    if (explicit) {
        return (uint8_t)[explicit unsignedCharValue];
    }
    uint8_t st = MD_STYLE_NONE;
    NSFont *font = attrs[NSFontAttributeName];
    if (font) {
        NSFontTraitMask traits = [NSFontManager.sharedFontManager traitsOfFont:font];
        if (!isHeadingBlock(blockType) && (traits & NSBoldFontMask)) {
            st |= MD_STYLE_BOLD;
        }
        if (traits & NSItalicFontMask) {
            st |= MD_STYLE_ITALIC;
        }
    }
    if ([attrs[NSUnderlineStyleAttributeName] integerValue] != 0) {
        st |= MD_STYLE_UNDERLINE;
    }
    if (blockType != MD_BLOCK_CHECKBOX_CHECKED && [attrs[NSStrikethroughStyleAttributeName] integerValue] != 0) {
        st |= MD_STYLE_STRIKE;
    }
    return st;
}

static void trimStyleBoundarySpaces(const char *bytes, uint8_t *styles, size_t len, uint8_t bit) {
    size_t i = 0;
    while (i < len) {
        if ((styles[i] & bit) == 0) {
            ++i;
            continue;
        }
        size_t s = i;
        size_t e = i;
        while (e < len && (styles[e] & bit) != 0) {
            ++e;
        }
        size_t next = e;
        while (s < e && (bytes[s] == ' ' || bytes[s] == '\t')) {
            styles[s] &= (uint8_t)(~bit);
            ++s;
        }
        while (e > s && (bytes[e - 1] == ' ' || bytes[e - 1] == '\t')) {
            --e;
            styles[e] &= (uint8_t)(~bit);
        }
        i = next;
    }
}

NSString *JNAttributedStringToMarkdown(NSAttributedString *text) {
    if (!text || !text.length) {
        return @"";
    }
    NSMutableAttributedString *source = nil;
    NSString *rawStr = text.string;
    if ([rawStr rangeOfString:@"\r"].location != NSNotFound) {
        source = [text mutableCopy];
        for (NSInteger i = (NSInteger)source.length - 1; i >= 0; --i) {
            if ([source.string characterAtIndex:(NSUInteger)i] == '\r') {
                BOOL pair = (NSUInteger)i + 1 < source.length && [source.string characterAtIndex:(NSUInteger)i + 1] == '\n';
                [source replaceCharactersInRange:NSMakeRange((NSUInteger)i, 1) withString:pair ? @"" : @"\n"];
            }
        }
        text = source;
        rawStr = text.string;
    }
    if (!rawStr.length) {
        return @"";
    }

    MdBlockList blocks;
    md_blocks_init(&blocks);

    NSUInteger pos = 0;
    NSUInteger totalLen = rawStr.length;
    while (pos <= totalLen) {
        NSRange nl = [rawStr rangeOfString:@"\n" options:0 range:NSMakeRange(pos, totalLen - pos)];
        NSUInteger lineEnd = nl.location == NSNotFound ? totalLen : nl.location;
        NSUInteger lineLen = lineEnd - pos;

        MdBlockType blockType = MD_BLOCK_PARAGRAPH;
        uint8_t indent = 0;
        NSUInteger contentStart = pos;

        NSUInteger sp = 0;
        while (sp < lineLen && [rawStr characterAtIndex:pos + sp] == ' ' && sp < 255) {
            ++sp;
        }
        if (sp < lineLen) {
            unichar ch = [rawStr characterAtIndex:pos + sp];
            if (ch == 0x2610 || ch == 0x2611) {
                NSUInteger rem = lineLen - sp;
                if (rem == 1 || [rawStr characterAtIndex:pos + sp + 1] == ' ') {
                    blockType = (ch == 0x2611) ? MD_BLOCK_CHECKBOX_CHECKED : MD_BLOCK_CHECKBOX_UNCHECKED;
                    indent = (uint8_t)sp;
                    contentStart = pos + sp + (rem == 1 ? 1 : 2);
                }
            }
        }

        if (blockType == MD_BLOCK_PARAGRAPH) {
            NSNumber *attrBlock = nil;
            if (lineLen > 0) {
                attrBlock = [text attribute:JNBlockTypeAttributeName atIndex:pos effectiveRange:NULL];
            } else if (nl.location != NSNotFound) {
                attrBlock = [text attribute:JNBlockTypeAttributeName atIndex:nl.location effectiveRange:NULL];
            }
            if (attrBlock) {
                MdBlockType t = (MdBlockType)[attrBlock integerValue];
                if (isHeadingBlock(t)) {
                    blockType = t;
                }
            }
        }

        MdBlock *blk = NULL;
        if (md_blocks_append(&blocks, blockType, indent, &blk) != MD_OK) {
            md_blocks_free(&blocks);
            return @"";
        }

        NSRange contentRange = NSMakeRange(contentStart, lineEnd - contentStart);
        if (contentRange.length > 0) {
            NSMutableData *lineBytes = [NSMutableData dataWithCapacity:contentRange.length];
            NSMutableData *lineStyles = [NSMutableData dataWithCapacity:contentRange.length];
            [text enumerateAttributesInRange:contentRange options:0 usingBlock:^(NSDictionary<NSAttributedStringKey,id> *attrs, NSRange range, BOOL *stop) {
                (void)stop;
                NSString *sub = [rawStr substringWithRange:range];
                NSData *utf8 = [sub dataUsingEncoding:NSUTF8StringEncoding];
                if (!utf8.length) return;
                uint8_t st = JNInferInlineStyle(attrs, blockType);
                [lineBytes appendData:utf8];
                NSUInteger prevLen = lineStyles.length;
                [lineStyles increaseLengthBy:utf8.length];
                memset((uint8_t *)lineStyles.mutableBytes + prevLen, st, utf8.length);
            }];

            const char *bytes = (const char *)lineBytes.bytes;
            uint8_t *styles = (uint8_t *)lineStyles.mutableBytes;
            size_t blen = (size_t)lineBytes.length;

            trimStyleBoundarySpaces(bytes, styles, blen, MD_STYLE_BOLD);
            trimStyleBoundarySpaces(bytes, styles, blen, MD_STYLE_ITALIC);
            trimStyleBoundarySpaces(bytes, styles, blen, MD_STYLE_STRIKE);

            size_t i = 0;
            while (i < blen) {
                uint8_t st = styles[i];
                size_t j = i + 1;
                while (j < blen && styles[j] == st) {
                    ++j;
                }
                if (md_block_append_span(blk, bytes + i, j - i, st) != MD_OK) {
                    md_blocks_free(&blocks);
                    return @"";
                }
                i = j;
            }
        }

        if (nl.location == NSNotFound) break;
        pos = nl.location + 1;
    }

    char *outBuf = NULL;
    size_t outLen = 0;
    NSString *markdown = @"";
    if (md_format_serialize(&blocks, &outBuf, &outLen) == MD_OK && outBuf) {
        markdown = [[NSString alloc] initWithBytes:outBuf length:outLen encoding:NSUTF8StringEncoding] ?: @"";
        free(outBuf);
    }
    md_blocks_free(&blocks);
    return markdown;
}

static NSString *const kPastelNames[6] = {
    @"yellow", @"blue", @"green", @"pink", @"purple", @"orange"
};

NSString *JNColorNameForPalette(NSInteger palette, NSInteger color) {
    if (palette < 0 || palette >= PALETTE_COUNT) palette = 0;
    if (color < 0 || color >= PALETTE_SIZES[palette]) color = 0;
    if (palette == 0) {
        return kPastelNames[color];
    }
    return [NSString stringWithFormat:@"%ld:%ld", (long)palette, (long)color];
}

BOOL JNParseColorName(NSString *name, NSInteger *outPalette, NSInteger *outColor) {
    if (!name.length) return NO;
    NSString *trimmed = [[name stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet] lowercaseString];
    if (!trimmed.length) return NO;
    for (NSInteger i = 0; i < 6; ++i) {
        if ([trimmed isEqual:kPastelNames[i]]) {
            if (outPalette) *outPalette = 0;
            if (outColor) *outColor = i;
            return YES;
        }
    }
    NSRange colon = [trimmed rangeOfString:@":"];
    if (colon.location != NSNotFound && colon.location > 0 && colon.location + 1 < trimmed.length) {
        NSString *pStr = [trimmed substringToIndex:colon.location];
        NSString *cStr = [trimmed substringFromIndex:colon.location + 1];
        NSScanner *ps = [NSScanner scannerWithString:pStr];
        NSScanner *cs = [NSScanner scannerWithString:cStr];
        NSInteger p = -1, c = -1;
        if ([ps scanInteger:&p] && ps.isAtEnd && [cs scanInteger:&c] && cs.isAtEnd) {
            if (p >= 0 && p < PALETTE_COUNT && c >= 0 && c < PALETTE_SIZES[p]) {
                if (outPalette) *outPalette = p;
                if (outColor) *outColor = c;
                return YES;
            }
        }
    }
    return NO;
}

NSString *JNFormatUTCTimestamp(NSDate *date) {
    static NSDateFormatter *formatter = nil;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        formatter = [NSDateFormatter new];
        formatter.locale = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
        formatter.timeZone = [NSTimeZone timeZoneWithAbbreviation:@"UTC"];
        formatter.calendar = [[NSCalendar alloc] initWithCalendarIdentifier:NSCalendarIdentifierGregorian];
        formatter.dateFormat = @"yyyy-MM-dd'T'HH:mm:ss'Z'";
    });
    return [formatter stringFromDate:date ?: NSDate.date];
}
