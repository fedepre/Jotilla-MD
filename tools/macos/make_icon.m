/* Reproducible macOS CoreGraphics/CoreText generator for Jotilla's B-38
   Obsidian Indigo icon assets (1024x1024 PNG, 9-frame multi-res ICO) and
   the repository evolution banner (Jotilla -> Jotilla.md). */
#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreText/CoreText.h>
#import <stdint.h>
#import <stdio.h>
#import <stdlib.h>
#import <string.h>

static CGColorRef srgbColor(CGFloat r, CGFloat g, CGFloat b, CGFloat a) {
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGFloat comps[4] = {r, g, b, a};
    CGColorRef c = CGColorCreate(cs, comps);
    CGColorSpaceRelease(cs);
    return c;
}

static CGColorRef hexColor(uint32_t rgb, CGFloat a) {
    return srgbColor(((rgb >> 16) & 0xFF) / 255.0,
                     ((rgb >> 8) & 0xFF) / 255.0,
                     (rgb & 0xFF) / 255.0,
                     a);
}

static CGMutablePathRef createIotaPath(void) {
    CGMutablePathRef path = CGPathCreateMutable();
    CGPathMoveToPoint(path, NULL, 42.6, 38.4);
    CGPathAddLineToPoint(path, NULL, 49.7, 36.5);
    CGPathAddLineToPoint(path, NULL, 48.6, 65.5);
    CGPathAddCurveToPoint(path, NULL, 47.3, 79.5, 62.2, 80.2, 65.3, 71.7);
    return path;
}

/* Draws the confirmed B-38 icon into `rect` (in unflipped bottom-left user space). */
static void drawNewIconInContext(CGContextRef ctx, CGRect rect, BOOL withShadow) {
    CGFloat scale = rect.size.width / 100.0;
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);

    CGContextSaveGState(ctx);
    CGContextTranslateCTM(ctx, rect.origin.x, rect.origin.y + rect.size.height);
    CGContextScaleCTM(ctx, scale, -scale);

    CGPathRef framePath = CGPathCreateWithRoundedRect(CGRectMake(7.0, 7.0, 86.0, 86.0), 4.0, 4.0, NULL);

    if (withShadow) {
        CGContextSaveGState(ctx);
        CGColorRef shadowCol = srgbColor(0.0, 0.0, 0.0, 0.34);
        CGContextSetShadowWithColor(ctx, CGSizeMake(0.0, -2.0 * scale), 4.4 * scale, shadowCol);
        CGColorRelease(shadowCol);
        CGColorRef fillCol = hexColor(0x0F172A, 1.0);
        CGContextSetFillColorWithColor(ctx, fillCol);
        CGColorRelease(fillCol);
        CGContextAddPath(ctx, framePath);
        CGContextFillPath(ctx);
        CGContextRestoreGState(ctx);
    }

    /* Clipped interior */
    CGContextSaveGState(ctx);
    CGContextAddPath(ctx, framePath);
    CGContextClip(ctx);

    /* Obsidian Indigo 135-deg linear gradient */
    CGColorRef g1 = hexColor(0x0F172A, 1.0);
    CGColorRef g2 = hexColor(0x1E1B4B, 1.0);
    CGColorRef g3 = hexColor(0x312E81, 1.0);
    const void *gradCols[3] = {g1, g2, g3};
    CFArrayRef gradArr = CFArrayCreate(NULL, gradCols, 3, &kCFTypeArrayCallBacks);
    CGFloat locs[3] = {0.0, 0.52, 1.0};
    CGGradientRef bgGrad = CGGradientCreateWithColors(cs, gradArr, locs);
    CGContextDrawLinearGradient(ctx, bgGrad, CGPointMake(7.0, 7.0), CGPointMake(93.0, 93.0),
                                kCGGradientDrawsBeforeStartLocation | kCGGradientDrawsAfterEndLocation);
    CGGradientRelease(bgGrad);
    CFRelease(gradArr);
    CGColorRelease(g1);
    CGColorRelease(g2);
    CGColorRelease(g3);

    /* Radial top-left sheen */
    CGColorRef s1 = hexColor(0x6366F1, 0.18);
    CGColorRef s2 = hexColor(0x6366F1, 0.0);
    const void *sheenCols[2] = {s1, s2};
    CFArrayRef sheenArr = CFArrayCreate(NULL, sheenCols, 2, &kCFTypeArrayCallBacks);
    CGFloat sheenLocs[2] = {0.0, 1.0};
    CGGradientRef sheenGrad = CGGradientCreateWithColors(cs, sheenArr, sheenLocs);
    CGPoint sheenCenter = CGPointMake(7.0 + 0.22 * 86.0, 7.0 + 0.18 * 86.0);
    CGContextDrawRadialGradient(ctx, sheenGrad, sheenCenter, 0.0, sheenCenter, 0.72 * 86.0,
                                kCGGradientDrawsAfterEndLocation);
    CGGradientRelease(sheenGrad);
    CFRelease(sheenArr);
    CGColorRelease(s1);
    CGColorRelease(s2);

    /* Titlebar translucent fill */
    CGColorRef tbFill = srgbColor(1.0, 1.0, 1.0, 0.09);
    CGContextSetFillColorWithColor(ctx, tbFill);
    CGColorRelease(tbFill);
    CGContextFillRect(ctx, CGRectMake(7.0, 7.0, 86.0, 18.0));

    /* Titlebar divider */
    CGColorRef divCol = hexColor(0xC7D2FE, 0.55);
    CGContextSetStrokeColorWithColor(ctx, divCol);
    CGColorRelease(divCol);
    CGContextSetLineWidth(ctx, 1.5);
    CGContextMoveToPoint(ctx, 7.0, 25.0);
    CGContextAddLineToPoint(ctx, 93.0, 25.0);
    CGContextStrokePath(ctx);

    /* Titlebar controls (- and x) */
    CGColorRef ctrlCol = srgbColor(1.0, 1.0, 1.0, 0.82);
    CGContextSetStrokeColorWithColor(ctx, ctrlCol);
    CGColorRelease(ctrlCol);
    CGContextSetLineCap(ctx, kCGLineCapRound);

    CGContextSetLineWidth(ctx, 1.8);
    CGContextMoveToPoint(ctx, 63.2, 16.5);
    CGContextAddLineToPoint(ctx, 70.8, 16.5);
    CGContextStrokePath(ctx);

    CGContextSetLineWidth(ctx, 1.7);
    CGContextMoveToPoint(ctx, 77.8, 13.0);
    CGContextAddLineToPoint(ctx, 84.6, 19.8);
    CGContextMoveToPoint(ctx, 77.8, 19.8);
    CGContextAddLineToPoint(ctx, 84.6, 13.0);
    CGContextStrokePath(ctx);

    /* White iota/J Bezier path: translate(38, 58) scale(0.90) translate(-50, -56) */
    CGContextSaveGState(ctx);
    CGContextTranslateCTM(ctx, 38.0, 58.0);
    CGContextScaleCTM(ctx, 0.90, 0.90);
    CGContextTranslateCTM(ctx, -50.0, -56.0);
    CGMutablePathRef iota = createIotaPath();
    CGColorRef whiteCol = srgbColor(1.0, 1.0, 1.0, 1.0);
    CGContextSetStrokeColorWithColor(ctx, whiteCol);
    CGColorRelease(whiteCol);
    CGContextSetLineWidth(ctx, 7.0);
    CGContextSetLineCap(ctx, kCGLineCapRound);
    CGContextSetLineJoin(ctx, kCGLineJoinRound);
    CGContextAddPath(ctx, iota);
    CGContextStrokePath(ctx);
    CGPathRelease(iota);
    CGContextRestoreGState(ctx);

    /* Geometric dot + "md" */
    CGColorRef mdCol = srgbColor(1.0, 1.0, 1.0, 0.88);
    CGContextSetFillColorWithColor(ctx, mdCol);
    CGColorRelease(mdCol);
    CGContextFillEllipseInRect(ctx, CGRectMake(55.5 - 1.75, 53.3 - 1.75, 3.5, 3.5));

    NSFont *mdFont = [NSFont monospacedSystemFontOfSize:14.8 weight:NSFontWeightBold];
    NSDictionary *mdAttrs = @{
        NSFontAttributeName: mdFont,
        NSForegroundColorAttributeName: [NSColor colorWithSRGBRed:1.0 green:1.0 blue:1.0 alpha:0.88],
        NSKernAttributeName: @(-0.5)
    };
    NSAttributedString *mdStr = [[NSAttributedString alloc] initWithString:@"md" attributes:mdAttrs];
    CTLineRef mdLine = CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)mdStr);
    CGContextSetTextMatrix(ctx, CGAffineTransformMakeScale(1.0, -1.0));
    CGContextSetTextPosition(ctx, 58.8, 55.5);
    CTLineDraw(mdLine, ctx);
    CFRelease(mdLine);

    CGContextRestoreGState(ctx); /* End clip */

    /* Thin light-indigo outer border */
    CGColorRef borderCol = hexColor(0xC7D2FE, 1.0);
    CGContextSetStrokeColorWithColor(ctx, borderCol);
    CGColorRelease(borderCol);
    CGContextSetLineWidth(ctx, 2.0);
    CGContextAddPath(ctx, framePath);
    CGContextStrokePath(ctx);

    CGPathRelease(framePath);
    CGContextRestoreGState(ctx);
    CGColorSpaceRelease(cs);
}

/* Draws the original Jotilla yellow note icon into `rect` (unflipped user space). */
static void drawOriginalIconInContext(CGContextRef ctx, CGRect rect, BOOL withShadow) {
    CGFloat scale = rect.size.width / 100.0;

    CGContextSaveGState(ctx);
    CGContextTranslateCTM(ctx, rect.origin.x, rect.origin.y + rect.size.height);
    CGContextScaleCTM(ctx, scale, -scale);

    if (withShadow) {
        CGContextSaveGState(ctx);
        CGColorRef shadowCol = srgbColor(0.0, 0.0, 0.0, 0.34);
        CGContextSetShadowWithColor(ctx, CGSizeMake(0.0, -2.0 * scale), 4.4 * scale, shadowCol);
        CGColorRelease(shadowCol);
        CGColorRef fillCol = hexColor(0x20201B, 1.0);
        CGContextSetFillColorWithColor(ctx, fillCol);
        CGColorRelease(fillCol);
        CGContextFillRect(ctx, CGRectMake(7.0, 7.0, 86.0, 86.0));
        CGContextRestoreGState(ctx);
    }

    /* Body & titlebar fill */
    CGColorRef bodyCol = hexColor(0xFFEE97, 1.0);
    CGContextSetFillColorWithColor(ctx, bodyCol);
    CGColorRelease(bodyCol);
    CGContextFillRect(ctx, CGRectMake(7.0, 7.0, 86.0, 86.0));

    CGColorRef tbCol = hexColor(0xEFDF8D, 1.0);
    CGContextSetFillColorWithColor(ctx, tbCol);
    CGColorRelease(tbCol);
    CGContextFillRect(ctx, CGRectMake(9.7, 9.7, 80.6, 13.8));

    /* Outer frame + divider */
    CGColorRef inkCol = hexColor(0x20201B, 1.0);
    CGContextSetStrokeColorWithColor(ctx, inkCol);
    CGContextSetLineJoin(ctx, kCGLineJoinMiter);
    CGContextSetLineWidth(ctx, 2.7);
    CGContextStrokeRect(ctx, CGRectMake(8.35, 8.35, 83.3, 83.3));
    CGContextMoveToPoint(ctx, 7.0, 24.85);
    CGContextAddLineToPoint(ctx, 93.0, 24.85);
    CGContextStrokePath(ctx);

    /* Controls (- and x) */
    CGContextSetLineCap(ctx, kCGLineCapRound);
    CGContextSetLineWidth(ctx, 1.8);
    CGContextMoveToPoint(ctx, 63.2, 16.8);
    CGContextAddLineToPoint(ctx, 70.8, 16.8);
    CGContextStrokePath(ctx);

    CGContextSetLineWidth(ctx, 1.6);
    CGContextMoveToPoint(ctx, 78.2, 13.1);
    CGContextAddLineToPoint(ctx, 85.0, 19.9);
    CGContextMoveToPoint(ctx, 78.2, 19.9);
    CGContextAddLineToPoint(ctx, 85.0, 13.1);
    CGContextStrokePath(ctx);

    /* Original iota path */
    CGMutablePathRef iota = createIotaPath();
    CGContextSetLineWidth(ctx, 6.8);
    CGContextSetLineJoin(ctx, kCGLineJoinRound);
    CGContextAddPath(ctx, iota);
    CGContextStrokePath(ctx);
    CGPathRelease(iota);

    CGColorRelease(inkCol);
    CGContextRestoreGState(ctx);
}

static CGContextRef createBitmapContext(int width, int height) {
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef ctx = CGBitmapContextCreate(NULL, (size_t)width, (size_t)height, 8, (size_t)width * 4, cs,
                                             kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
    CGColorSpaceRelease(cs);
    if (ctx) {
        CGContextSetAllowsAntialiasing(ctx, true);
        CGContextSetShouldAntialias(ctx, true);
        CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
    }
    return ctx;
}

static NSData *encodeContextPNG(CGContextRef ctx) {
    CGImageRef cgImg = CGBitmapContextCreateImage(ctx);
    if (!cgImg) return nil;
    NSBitmapImageRep *rep = [[NSBitmapImageRep alloc] initWithCGImage:cgImg];
    CGImageRelease(cgImg);
    return [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
}

static NSData *renderNewIconPNG(int size) {
    CGContextRef ctx = createBitmapContext(size, size);
    if (!ctx) return nil;
    drawNewIconInContext(ctx, CGRectMake(0.0, 0.0, (CGFloat)size, (CGFloat)size), size >= 32);
    NSData *png = encodeContextPNG(ctx);
    CGContextRelease(ctx);
    return png;
}

static void drawCenteredAttrString(CGContextRef ctx, NSAttributedString *str, CGFloat centerX, CGFloat baselineY) {
    CTLineRef line = CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)str);
    CGRect bounds = CTLineGetBoundsWithOptions(line, 0);
    CGFloat x = centerX - (bounds.origin.x + bounds.size.width * 0.5);
    CGContextSetTextMatrix(ctx, CGAffineTransformIdentity);
    CGContextSetTextPosition(ctx, x, baselineY);
    CTLineDraw(line, ctx);
    CFRelease(line);
}

static BOOL writeRepositoryBanner(NSString *outPath) {
    const int W = 1280, H = 520;
    CGContextRef ctx = createBitmapContext(W, H);
    if (!ctx) return NO;
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);

    /* Rounded card (20, 20, 1240, 480, rx=28) */
    CGPathRef cardPath = CGPathCreateWithRoundedRect(CGRectMake(20.0, 20.0, 1240.0, 480.0), 28.0, 28.0, NULL);

    CGContextSaveGState(ctx);
    CGContextAddPath(ctx, cardPath);
    CGContextClip(ctx);

    /* Dark slate-indigo background gradient */
    CGColorRef b1 = hexColor(0x0B1020, 1.0);
    CGColorRef b2 = hexColor(0x11162B, 1.0);
    CGColorRef b3 = hexColor(0x161B38, 1.0);
    const void *bgCols[3] = {b1, b2, b3};
    CFArrayRef bgArr = CFArrayCreate(NULL, bgCols, 3, &kCFTypeArrayCallBacks);
    CGFloat bgLocs[3] = {0.0, 0.5, 1.0};
    CGGradientRef bgGrad = CGGradientCreateWithColors(cs, bgArr, bgLocs);
    CGContextDrawLinearGradient(ctx, bgGrad, CGPointMake(20.0, 260.0), CGPointMake(1260.0, 260.0),
                                kCGGradientDrawsBeforeStartLocation | kCGGradientDrawsAfterEndLocation);
    CGGradientRelease(bgGrad);
    CFRelease(bgArr);
    CGColorRelease(b1);
    CGColorRelease(b2);
    CGColorRelease(b3);

    /* Subtle ambient radial glow behind left icon (#FDE68A at 8%) */
    CGColorRef lg1 = hexColor(0xFDE68A, 0.08);
    CGColorRef lg2 = hexColor(0xFDE68A, 0.0);
    const void *lgCols[2] = {lg1, lg2};
    CFArrayRef lgArr = CFArrayCreate(NULL, lgCols, 2, &kCFTypeArrayCallBacks);
    CGFloat lgLocs[2] = {0.0, 1.0};
    CGGradientRef lgGrad = CGGradientCreateWithColors(cs, lgArr, lgLocs);
    CGPoint leftCenter = CGPointMake(340.0, H - 210.0);
    CGContextDrawRadialGradient(ctx, lgGrad, leftCenter, 0.0, leftCenter, 220.0, kCGGradientDrawsAfterEndLocation);
    CGGradientRelease(lgGrad);
    CFRelease(lgArr);
    CGColorRelease(lg1);
    CGColorRelease(lg2);

    /* Subtle ambient radial glow behind right icon (#6366F1 at 18%) */
    CGColorRef rg1 = hexColor(0x6366F1, 0.18);
    CGColorRef rg2 = hexColor(0x6366F1, 0.0);
    const void *rgCols[2] = {rg1, rg2};
    CFArrayRef rgArr = CFArrayCreate(NULL, rgCols, 2, &kCFTypeArrayCallBacks);
    CGFloat rgLocs[2] = {0.0, 1.0};
    CGGradientRef rgGrad = CGGradientCreateWithColors(cs, rgArr, rgLocs);
    CGPoint rightCenter = CGPointMake(940.0, H - 210.0);
    CGContextDrawRadialGradient(ctx, rgGrad, rightCenter, 0.0, rightCenter, 240.0, kCGGradientDrawsAfterEndLocation);
    CGGradientRelease(rgGrad);
    CFRelease(rgArr);
    CGColorRelease(rg1);
    CGColorRelease(rg2);

    /* Left block: Original Jotilla icon (196x196 centered at x=340, yTop=210 -> yBottom=212) */
    drawOriginalIconInContext(ctx, CGRectMake(340.0 - 98.0, H - (210.0 + 98.0), 196.0, 196.0), YES);

    /* Right block: New B 38 Jotilla icon (196x196 centered at x=940, yTop=210 -> yBottom=212) */
    drawNewIconInContext(ctx, CGRectMake(940.0 - 98.0, H - (210.0 + 98.0), 196.0, 196.0), YES);

    /* Center transition arrow: x=548..732 at yTop=210 (yBottom=310) */
    CGFloat arrowY = H - 210.0;
    CGFloat arrowStartX = 548.0, arrowEndX = 724.0;
    CGContextSaveGState(ctx);
    CGContextMoveToPoint(ctx, arrowStartX, arrowY);
    CGContextAddLineToPoint(ctx, arrowEndX, arrowY);
    CGContextSetLineWidth(ctx, 4.0);
    CGContextSetLineCap(ctx, kCGLineCapRound);
    CGContextReplacePathWithStrokedPath(ctx);
    CGContextClip(ctx);

    CGColorRef a1 = hexColor(0xFDE68A, 0.85);
    CGColorRef a2 = hexColor(0xC7D2FE, 0.95);
    const void *aCols[2] = {a1, a2};
    CFArrayRef aArr = CFArrayCreate(NULL, aCols, 2, &kCFTypeArrayCallBacks);
    CGFloat aLocs[2] = {0.0, 1.0};
    CGGradientRef aGrad = CGGradientCreateWithColors(cs, aArr, aLocs);
    CGContextDrawLinearGradient(ctx, aGrad, CGPointMake(arrowStartX, arrowY), CGPointMake(736.0, arrowY),
                                kCGGradientDrawsBeforeStartLocation | kCGGradientDrawsAfterEndLocation);
    CGGradientRelease(aGrad);
    CFRelease(aArr);
    CGColorRelease(a1);
    CGColorRelease(a2);
    CGContextRestoreGState(ctx);

    /* Crisp arrowhead at (734, arrowY) */
    CGColorRef headCol = hexColor(0xC7D2FE, 0.95);
    CGContextSetStrokeColorWithColor(ctx, headCol);
    CGColorRelease(headCol);
    CGContextSetLineWidth(ctx, 4.0);
    CGContextSetLineCap(ctx, kCGLineCapRound);
    CGContextSetLineJoin(ctx, kCGLineJoinRound);
    CGContextMoveToPoint(ctx, 714.0, arrowY + 11.0);
    CGContextAddLineToPoint(ctx, 730.0, arrowY);
    CGContextAddLineToPoint(ctx, 714.0, arrowY - 11.0);
    CGContextStrokePath(ctx);

    /* Pill badge below arrow ("fork · .md") at yTop=252 -> yBottom=268 */
    CGRect pillRect = CGRectMake(640.0 - 62.0, H - (252.0 + 16.0), 124.0, 32.0);
    CGPathRef pillPath = CGPathCreateWithRoundedRect(pillRect, 16.0, 16.0, NULL);
    CGColorRef pillFill = srgbColor(1.0, 1.0, 1.0, 0.08);
    CGContextSetFillColorWithColor(ctx, pillFill);
    CGColorRelease(pillFill);
    CGContextAddPath(ctx, pillPath);
    CGContextFillPath(ctx);

    CGColorRef pillStroke = hexColor(0xC7D2FE, 0.28);
    CGContextSetStrokeColorWithColor(ctx, pillStroke);
    CGColorRelease(pillStroke);
    CGContextSetLineWidth(ctx, 1.2);
    CGContextAddPath(ctx, pillPath);
    CGContextStrokePath(ctx);
    CGPathRelease(pillPath);

    NSAttributedString *pillText = [[NSAttributedString alloc]
        initWithString:@"fork · .md"
            attributes:@{
                NSFontAttributeName: [NSFont monospacedSystemFontOfSize:14.0 weight:NSFontWeightSemibold],
                NSForegroundColorAttributeName: [NSColor colorWithSRGBRed:199/255.0 green:210/255.0 blue:254/255.0 alpha:1.0]
            }];
    drawCenteredAttrString(ctx, pillText, 640.0, H - 257.0);

    /* Left titles */
    NSAttributedString *leftTitle = [[NSAttributedString alloc]
        initWithString:@"Jotilla"
            attributes:@{
                NSFontAttributeName: [NSFont systemFontOfSize:38.0 weight:NSFontWeightBold],
                NSForegroundColorAttributeName: [NSColor colorWithSRGBRed:248/255.0 green:250/255.0 blue:252/255.0 alpha:1.0]
            }];
    drawCenteredAttrString(ctx, leftTitle, 340.0, H - 372.0);

    NSAttributedString *leftSub = [[NSAttributedString alloc]
        initWithString:@"Original · Native Sticky Notes"
            attributes:@{
                NSFontAttributeName: [NSFont systemFontOfSize:17.0 weight:NSFontWeightMedium],
                NSForegroundColorAttributeName: [NSColor colorWithSRGBRed:148/255.0 green:163/255.0 blue:184/255.0 alpha:1.0]
            }];
    drawCenteredAttrString(ctx, leftSub, 340.0, H - 408.0);

    /* Right title ("Jotilla.md") */
    NSMutableAttributedString *rightTitle = [[NSMutableAttributedString alloc] init];
    [rightTitle appendAttributedString:[[NSAttributedString alloc]
        initWithString:@"Jotilla"
            attributes:@{
                NSFontAttributeName: [NSFont systemFontOfSize:38.0 weight:NSFontWeightBold],
                NSForegroundColorAttributeName: [NSColor whiteColor]
            }]];
    [rightTitle appendAttributedString:[[NSAttributedString alloc]
        initWithString:@".md"
            attributes:@{
                NSFontAttributeName: [NSFont monospacedSystemFontOfSize:34.0 weight:NSFontWeightBold],
                NSForegroundColorAttributeName: [NSColor colorWithSRGBRed:199/255.0 green:210/255.0 blue:254/255.0 alpha:1.0]
            }]];
    drawCenteredAttrString(ctx, rightTitle, 940.0, H - 372.0);

    NSAttributedString *rightSub = [[NSAttributedString alloc]
        initWithString:@"Markdown-Native · YAML · Tag Routing"
            attributes:@{
                NSFontAttributeName: [NSFont systemFontOfSize:17.0 weight:NSFontWeightMedium],
                NSForegroundColorAttributeName: [NSColor colorWithSRGBRed:203/255.0 green:213/255.0 blue:225/255.0 alpha:1.0]
            }];
    drawCenteredAttrString(ctx, rightSub, 940.0, H - 408.0);

    CGContextRestoreGState(ctx); /* End card clip */

    /* Subtle 1.5px light-indigo outer card border */
    CGColorRef cardBorder = hexColor(0xC7D2FE, 0.18);
    CGContextSetStrokeColorWithColor(ctx, cardBorder);
    CGColorRelease(cardBorder);
    CGContextSetLineWidth(ctx, 1.5);
    CGContextAddPath(ctx, cardPath);
    CGContextStrokePath(ctx);
    CGPathRelease(cardPath);

    NSData *png = encodeContextPNG(ctx);
    CGContextRelease(ctx);
    CGColorSpaceRelease(cs);
    return png ? [png writeToFile:outPath atomically:YES] : NO;
}

static void writeU16(NSMutableData *buf, uint16_t v) {
    uint8_t b[2] = {(uint8_t)(v & 0xFF), (uint8_t)((v >> 8) & 0xFF)};
    [buf appendBytes:b length:2];
}

static void writeU32(NSMutableData *buf, uint32_t v) {
    uint8_t b[4] = {(uint8_t)(v & 0xFF), (uint8_t)((v >> 8) & 0xFF),
                    (uint8_t)((v >> 16) & 0xFF), (uint8_t)((v >> 24) & 0xFF)};
    [buf appendBytes:b length:4];
}

static BOOL writeIconAssets(void) {
    NSData *png1024 = renderNewIconPNG(1024);
    if (!png1024 || ![png1024 writeToFile:@"assets/jotilla.png" atomically:YES]) {
        fprintf(stderr, "Failed to write assets/jotilla.png\n");
        return NO;
    }

    const int sizes[] = {16, 20, 24, 32, 40, 48, 64, 128, 256};
    const int count = (int)(sizeof(sizes) / sizeof(sizes[0]));
    NSMutableArray<NSData *> *frames = [NSMutableArray arrayWithCapacity:(NSUInteger)count];
    for (int i = 0; i < count; ++i) {
        NSData *frame = renderNewIconPNG(sizes[i]);
        if (!frame) {
            fprintf(stderr, "Failed to render %dx%d ICO frame\n", sizes[i], sizes[i]);
            return NO;
        }
        [frames addObject:frame];
    }

    NSMutableData *ico = [NSMutableData data];
    writeU16(ico, 0);
    writeU16(ico, 1);
    writeU16(ico, (uint16_t)count);

    uint32_t offset = 6 + (uint32_t)count * 16;
    for (int i = 0; i < count; ++i) {
        uint8_t dim = (sizes[i] >= 256) ? 0 : (uint8_t)sizes[i];
        uint32_t len = (uint32_t)frames[(NSUInteger)i].length;
        [ico appendBytes:&dim length:1];
        [ico appendBytes:&dim length:1];
        uint8_t zero = 0;
        [ico appendBytes:&zero length:1];
        [ico appendBytes:&zero length:1];
        writeU16(ico, 1);
        writeU16(ico, 32);
        writeU32(ico, len);
        writeU32(ico, offset);
        offset += len;
    }
    for (NSData *frame in frames) {
        [ico appendData:frame];
    }

    if (![ico writeToFile:@"assets/jotilla.ico" atomically:YES]) {
        fprintf(stderr, "Failed to write assets/jotilla.ico\n");
        return NO;
    }
    return YES;
}

int main(int argc, const char *argv[]) {
    @autoreleasepool {
        NSString *bannerPath = nil;
        for (int i = 1; i < argc; ++i) {
            if (strcmp(argv[i], "--banner") == 0 && i + 1 < argc) {
                bannerPath = [NSString stringWithUTF8String:argv[++i]];
            } else if (strcmp(argv[i], "--icons") == 0) {
                continue;
            } else {
                fprintf(stderr, "Usage: %s [--icons] [--banner <output.png>]\n", argv[0]);
                return 1;
            }
        }

        if (!writeIconAssets()) return 1;
        if (bannerPath && !writeRepositoryBanner(bannerPath)) {
            fprintf(stderr, "Failed to write banner to %s\n", bannerPath.UTF8String);
            return 1;
        }
    }
    return 0;
}
