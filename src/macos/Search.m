#import "Search.h"
#import "Store.h"
#include "../core/md_doc.h"
#include "../core/md_format.h"

static NSString *fold(NSString *text) {
    return [text stringByFoldingWithOptions:NSCaseInsensitiveSearch | NSDiacriticInsensitiveSearch
                                   locale:[NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"]];
}
@implementation JNQuery {
    NSArray<NSString *> *_terms, *_tags;
    BOOL _untagged;
    NSUInteger _overlap;
}
- (instancetype)initWithText:(NSString *)text {
    if (!(self = [super init]) || text.length > 512) return nil;
    NSMutableArray *terms = [NSMutableArray array], *tags = [NSMutableArray array];
    NSCharacterSet *space = NSCharacterSet.whitespaceAndNewlineCharacterSet;
    NSUInteger i = 0;
    while (i < text.length) {
        while (i < text.length && [space characterIsMember:[text characterAtIndex:i]]) ++i;
        if (i == text.length) break;
        NSMutableString *term = [NSMutableString string]; BOOL quote = NO;
        while (i < text.length) {
            unichar c = [text characterAtIndex:i];
            if (c == '"') { quote = !quote; ++i; continue; }
            if (!quote && [space characterIsMember:c]) break;
            [term appendFormat:@"%C", c]; ++i;
        }
        if (quote) return nil;
        if ([term isEqual:@"-#"]) _untagged = YES;
        else if ([term hasPrefix:@"#"] && term.length > 1) [tags addObject:fold([term substringFromIndex:1])];
        else if (term.length) { NSString *normal = fold(term); [terms addObject:normal]; _overlap = MAX(_overlap, normal.length); }
        if (terms.count + tags.count + (_untagged ? 1u : 0u) > 16) return nil;
    }
    _terms = terms; _tags = tags; return self;
}
- (BOOL)acceptsTags:(NSString *)tags {
    if (_untagged && tags.length) return NO;
    if (!_tags.count) return YES;
    NSArray *names = [fold(tags) componentsSeparatedByString:@";"];
    for (NSString *tag in _tags) if (![names containsObject:tag]) return NO;
    return YES;
}
- (BOOL)requiresText { return _terms.count != 0; }
- (NSArray<NSString *> *)terms { return _terms; }
- (BOOL)matchesFile:(NSURL *)url cancelled:(BOOL (^)(void))cancelled error:(NSError **)error {
    return [self matchesFile:url cancelled:cancelled excerpt:NULL error:error];
}

- (BOOL)matchWindow:(NSString *)window foundMask:(unsigned *)foundMask excerpt:(NSString **)snippet {
    unsigned all = (1u << (unsigned)_terms.count) - 1;
    for (NSUInteger t = 0; t < _terms.count; ++t) {
        NSRange match = [window rangeOfString:_terms[t] options:NSCaseInsensitiveSearch | NSDiacriticInsensitiveSearch];
        if (match.location != NSNotFound) {
            *foundMask |= 1u << t;
            if (snippet && !*snippet) {
                NSUInteger start = match.location > 80 ? match.location - 80 : 0;
                NSUInteger end = MIN(window.length, NSMaxRange(match) + 240);
                NSRange range = [window rangeOfComposedCharacterSequencesForRange:NSMakeRange(start, end - start)];
                *snippet = [NSString stringWithFormat:@"%@%@%@",
                    start ? @"…" : @"",
                    [window substringWithRange:range],
                    end < window.length ? @"…" : @""];
            }
        }
    }
    return *foundMask == all;
}

- (BOOL)matchesFile:(NSURL *)url cancelled:(BOOL (^)(void))cancelled excerpt:(NSString **)excerpt error:(NSError **)error {
    if (!_terms.count) return YES;
    if (cancelled()) return NO;

    NSNumber *fileSize = nil;
    if (![url getResourceValue:&fileSize forKey:NSURLFileSizeKey error:error]) return NO;

    if (fileSize.unsignedLongLongValue <= 512 * 1024) {
        NSData *data = [NSData dataWithContentsOfURL:url options:0 error:error];
        if (!data) return NO;
        if (cancelled()) return NO;
        NSString *utf8Check = [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
        if (!utf8Check) {
            if (error) {
                *error = [NSError errorWithDomain:NSCocoaErrorDomain
                                             code:NSFileReadInapplicableStringEncodingError
                                         userInfo:@{NSFilePathErrorKey: url.path}];
            }
            return NO;
        }
        MdDoc doc;
        if (md_doc_parse(data.bytes, data.length, &doc) != MD_OK) {
            md_doc_free(&doc);
            return NO;
        }
        char *plain = NULL;
        size_t plainLen = 0;
        NSString *bodyText = @"";
        if (md_format_to_plain(md_doc_body(&doc), doc.body_len, &plain, &plainLen) == MD_OK && plain) {
            bodyText = [[NSString alloc] initWithBytes:plain length:plainLen encoding:NSUTF8StringEncoding] ?: @"";
            free(plain);
        }
        NSString *titleText = doc.title ? [NSString stringWithUTF8String:doc.title] : @"";
        md_doc_free(&doc);

        NSString *haystack = titleText.length ? [NSString stringWithFormat:@"%@\n%@", titleText, bodyText] : bodyText;
        unsigned found = 0;
        NSString *snippet = nil;
        if ([self matchWindow:haystack foundMask:&found excerpt:excerpt ? &snippet : NULL]) {
            if (excerpt) *excerpt = snippet;
            return YES;
        }
        return NO;
    }

    NSInputStream *stream = [NSInputStream inputStreamWithURL:url];
    [stream open];
    unsigned found = 0;
    unsigned char bytes[8192 + 4];
    NSUInteger pending = 0;
    NSString *tail = @"", *snippet = nil;
    BOOL headerResolved = NO;
    NSMutableData *headerBuf = [NSMutableData data];

    while (!cancelled()) {
        NSInteger read = [stream read:bytes + pending maxLength:8192];
        if (read < 0) { if (error) *error = stream.streamError; break; }
        NSUInteger length = pending + (NSUInteger)read;
        if (!length) break;
        NSUInteger usable = length;
        if (read > 0) {
            NSUInteger lead = length - 1;
            while (lead && (bytes[lead] & 0xc0) == 0x80) --lead;
            unsigned char c = bytes[lead];
            NSUInteger width = c < 0x80 ? 1 : c >= 0xc2 && c <= 0xdf ? 2 : c <= 0xef && c >= 0xe0 ? 3 : c >= 0xf0 && c <= 0xf4 ? 4 : 1;
            if (length - lead < width) usable = lead;
        }
        if (read > 0 && usable && bytes[usable - 1] == '\r') --usable;
        NSString *chunk = [[NSString alloc] initWithBytes:bytes length:usable encoding:NSUTF8StringEncoding];
        /* Return errors outside the per-chunk pool so they remain alive for the caller. */
        if (!chunk) {
            if (error) {
                *error = [NSError errorWithDomain:NSCocoaErrorDomain
                                             code:NSFileReadInapplicableStringEncodingError
                                         userInfo:@{NSFilePathErrorKey: url.path}];
            }
            [stream close];
            return NO;
        }

        if (!headerResolved) {
            [headerBuf appendBytes:bytes length:usable];
            const char *hb = headerBuf.bytes;
            size_t hl = headerBuf.length;
            size_t off = (hl >= 3 && (unsigned char)hb[0] == 0xEF && (unsigned char)hb[1] == 0xBB && (unsigned char)hb[2] == 0xBF) ? 3 : 0;
            BOOL startsFM = (hl - off >= 4 && memcmp(hb + off, "---\n", 4) == 0) ||
                            (hl - off >= 5 && memcmp(hb + off, "---\r\n", 5) == 0);
            if (startsFM) {
                MdDoc fmDoc;
                if (md_doc_parse(hb, hl, &fmDoc) == MD_OK && fmDoc.has_frontmatter) {
                    headerResolved = YES;
                    if (fmDoc.title) {
                        tail = [NSString stringWithUTF8String:fmDoc.title] ?: @"";
                    }
                    chunk = [[NSString alloc] initWithBytes:md_doc_body(&fmDoc) length:fmDoc.body_len encoding:NSUTF8StringEncoding] ?: @"";
                    md_doc_free(&fmDoc);
                } else {
                    md_doc_free(&fmDoc);
                    if (hl < 65536 && read > 0) {
                        pending = length - usable;
                        if (pending) memmove(bytes, bytes + usable, pending);
                        continue;
                    }
                    headerResolved = YES;
                    chunk = [[NSString alloc] initWithData:headerBuf encoding:NSUTF8StringEncoding] ?: chunk;
                }
            } else if (hl - off < 5 && read > 0) {
                pending = length - usable;
                if (pending) memmove(bytes, bytes + usable, pending);
                continue;
            } else {
                headerResolved = YES;
                chunk = [[NSString alloc] initWithData:headerBuf encoding:NSUTF8StringEncoding] ?: chunk;
            }
            [headerBuf setLength:0];
        }

        BOOL matched = NO;
        @autoreleasepool {
            NSString *window = [tail stringByAppendingString:JNPlain(chunk)];
            NSString *plainWindow = window;
            NSData *wData = [window dataUsingEncoding:NSUTF8StringEncoding];
            if (wData.length) {
                char *wPlain = NULL;
                size_t wPlainLen = 0;
                if (md_format_to_plain(wData.bytes, wData.length, &wPlain, &wPlainLen) == MD_OK && wPlain) {
                    plainWindow = [[NSString alloc] initWithBytes:wPlain length:wPlainLen encoding:NSUTF8StringEncoding] ?: window;
                    free(wPlain);
                }
            }
            matched = [self matchWindow:plainWindow foundMask:&found excerpt:excerpt ? &snippet : NULL];
            if (!matched) {
                NSUInteger overlap = MAX(1024, _overlap * 4);
                NSUInteger start = window.length > overlap ? window.length - overlap : 0;
                if (start) start = [window rangeOfComposedCharacterSequenceAtIndex:start].location;
                tail = [window substringFromIndex:start];
            }
        }
        if (matched) {
            if (excerpt) *excerpt = snippet;
            [stream close];
            return YES;
        }
        pending = length - usable;
        if (pending) memmove(bytes, bytes + usable, pending);
        if (!read) break;
    }
    [stream close];
    return NO;
}
@end
