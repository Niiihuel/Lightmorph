//
//  Created by ktiays on 2026/10/2.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "PlatformTests/LightmorphTestSupport.h"
#import "Bridge/LightmorphLayerRenderer+Private.h"
#import "include/LightmorphLayerImageContent.h"
#import "include/LightmorphPath.h"
#import "include/LightmorphShapeLayer.h"
#include "Metal/LayerRenderer.h"

/// Opaque drawing: a `Plain` composite instance
/// whose source alpha and opacity are 1 draws without blending, and the bytes are those of blended
/// drawing (source-over of an alpha-1 source is the source). Every case is compared byte for byte
/// with drawing every composite through the blended general variant.
@interface LightmorphOpaqueDrawingTests : XCTestCase
@end

@implementation LightmorphOpaqueDrawingTests

/// A filled rectangle, drawn from its color (a solid fill).
static LightmorphShapeLayer *solid(CGRect frame, simd_float4 color) {
    LightmorphShapeLayer *shape = [LightmorphShapeLayer new];
    shape.frame = frame;
    shape.path = [LightmorphPath pathWithRect:CGRectMake(0, 0, frame.size.width, frame.size.height)];
    shape.fillColor = LightmorphTestColor(color);
    return shape;
}

/// A CGImage of `width` x `height` with the given alpha info, every pixel opaque.
static CGImageRef opaqueImage(size_t width, size_t height, CGImageAlphaInfo alpha) {
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef context = CGBitmapContextCreate(nullptr, width, height, 8, width * 4, space, (CGBitmapInfo)alpha);
    CGColorSpaceRelease(space);
    CGContextSetRGBFillColor(context, 0.2, 0.6, 0.9, 1);
    CGContextFillRect(context, CGRectMake(0, 0, width, height));
    CGContextSetRGBFillColor(context, 0.9, 0.3, 0.1, 1);
    CGContextFillRect(context, CGRectMake(0, 0, width / 2, height));
    CGImageRef image = CGBitmapContextCreateImage(context);
    CGContextRelease(context);
    return image;
}

static lightmorph::FrameMetrics renderMetrics(LightmorphLayer *root, CGFloat scale) {
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:scale];
    [harness.renderer _setRecordsFrameMetrics:YES];
    [harness.renderer _setRasterCacheEnabled:NO];
    [harness render];
    return [harness.renderer _lastFrameMetrics];
}

static void assertMatchesBlending(LightmorphLayer *root, CGFloat scale) {
    for (const MTLPixelFormat format : {MTLPixelFormatBGRA8Unorm, MTLPixelFormatRGBA16Unorm}) {
        const auto comparison = LightmorphCompareCompositeVariants(root, scale, format);
        XCTAssertTrue(comparison.equal(), @"format %lu: %zu pixels differ from blended drawing, first (%zu, %zu)",
            (unsigned long)format, comparison.differingPixels, comparison.firstX, comparison.firstY);
    }
}

// Opaque solid fills draw unblended; a translucent fill, a fill at opacity below 1 and a
// destination-out entry after them stay blended, and destination-out still erases what the
// unblended fill wrote.
- (void)testOpaqueSolidFillsDrawUnblendedAndMatchBlending {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 96, 64);
    [root addSublayer:solid(CGRectMake(0, 0, 96, 64), LightmorphGreen)];
    [root addSublayer:solid(CGRectMake(8, 8, 40, 24), simd_make_float4(0.5, 0, 0, 0.5))];
    LightmorphShapeLayer *faded = solid(CGRectMake(40, 20, 40, 30), LightmorphRed);
    faded.opacity = 0.5;
    [root addSublayer:faded];
    [root addSublayer:solid(CGRectMake(60, 4, 30, 20), simd_make_float4(0, 0, 1, 1))];
    LightmorphShapeLayer *eraser = solid(CGRectMake(64, 8, 12, 12), LightmorphRed);
    eraser.compositingMode = LightmorphCompositingModeDestinationOut;
    [root addSublayer:eraser];
    const auto metrics = renderMetrics(root, 2);
    XCTAssertGreaterThanOrEqual(metrics.opaqueInstances, 2u, @"the opaque fills");
    XCTAssertGreaterThanOrEqual(metrics.blendedInstances, 3u, @"translucent, faded and destination-out");
    XCTAssertGreaterThan(metrics.opaqueShadedPixels, 0u);
    assertMatchesBlending(root, 2);
}

// Nothing that writes a fragment with alpha below 1 is drawn unblended.
- (void)testTranslucentAndFadedEntriesStayBlended {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 64, 64);
    [root addSublayer:solid(CGRectMake(0, 0, 64, 64), simd_make_float4(0, 0.4, 0, 0.4))];
    LightmorphShapeLayer *faded = solid(CGRectMake(8, 8, 32, 32), LightmorphRed);
    faded.opacity = 0.99;
    [root addSublayer:faded];
    const auto metrics = renderMetrics(root, 2);
    XCTAssertEqual(metrics.opaqueInstances, 0u);
    XCTAssertGreaterThan(metrics.blendedInstances, 0u);
}

// A rounded-clipped opaque fill is split: its clip-free interior draws unblended, its corner and
// edge pieces blend, and the composed result is the unsplit blended draw.
- (void)testInteriorOfARoundedOpaqueFillIsUnblended {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 128, 96);
    [root addSublayer:solid(CGRectMake(0, 0, 128, 96), simd_make_float4(0.1, 0.1, 0.1, 1))];
    LightmorphLayer *card = [LightmorphLayer new];
    card.frame = CGRectMake(10, 10, 100, 70);
    card.cornerRadius = 12;
    card.clipToBounds = YES;
    [card addSublayer:solid(CGRectMake(0, 0, 100, 70), LightmorphGreen)];
    [root addSublayer:card];
    const auto metrics = renderMetrics(root, 3);
    XCTAssertGreaterThanOrEqual(metrics.opaqueInstances, 2u, @"the background and the card's interior");
    XCTAssertGreaterThan(metrics.blendedInstances, 0u, @"the card's corner and edge pieces");
    assertMatchesBlending(root, 3);
}

// An image without an alpha channel, drawn at its pixel size, is opaque; one with an alpha
// channel is not, even when every pixel happens to be opaque (the source states it, not the pixels
// alone).
- (void)testOpacityOfImagesFollowsTheSourceAndItsPixels {
    LIGHTMORPH_REQUIRE_METAL();
    uint64_t opaque[2];
    for (int alpha = 0; alpha < 2; ++alpha) {
        LightmorphLayer *root = [LightmorphLayer new];
        root.frame = CGRectMake(0, 0, 64, 48);
        LightmorphLayer *picture = [LightmorphLayer new];
        picture.frame = root.frame;
        CGImageRef image = opaqueImage(64, 48, alpha ? kCGImageAlphaPremultipliedLast : kCGImageAlphaNoneSkipLast);
        picture.content = [[LightmorphLayerImageContent alloc] initWithCGImage:image];
        CGImageRelease(image);
        [root addSublayer:picture];
        opaque[alpha] = renderMetrics(root, 1).opaqueInstances;
        assertMatchesBlending(root, 1);
    }
    XCTAssertEqual(opaque[0], 1u, @"no alpha channel: drawn unblended");
    XCTAssertEqual(opaque[1], 0u, @"an alpha channel: blended");
}

// An edge-antialiased fill at a fractional frame: the pieces that evaluate edge coverage blend; the
// composed result is the blended draw's.
- (void)testEdgeAntialiasedPiecesStayBlended {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 96, 72);
    LightmorphShapeLayer *fill = solid(CGRectMake(5.25, 3.5, 60.5, 40.25), LightmorphGreen);
    fill.allowsEdgeAntialiasing = YES;
    [root addSublayer:fill];
    const auto metrics = renderMetrics(root, 2);
    XCTAssertGreaterThan(metrics.blendedInstances, 0u, @"the antialiased edges blend");
    assertMatchesBlending(root, 2);
}

// An opaque image drawn magnified, minified (above the mipmap threshold, still from the atlas) and
// at a fractional frame: wherever the opacity claim is made, the bytes are the blended draw's.
- (void)testOpaqueImagesAtOtherSizesMatchBlending {
    LIGHTMORPH_REQUIRE_METAL();
    struct Case { const char *name; CGRect frame; uint64_t opaque; };
    const Case cases[] = {
        {"magnified", CGRectMake(4, 4, 96, 72), 1},
        {"minified", CGRectMake(4, 4, 48, 36), 1},
        {"fractional", CGRectMake(4.3, 3.6, 50.5, 37.25), 1},
    };
    for (const auto &item : cases) {
        LightmorphLayer *root = [LightmorphLayer new];
        root.frame = CGRectMake(0, 0, 112, 84);
        [root addSublayer:solid(root.frame, simd_make_float4(0.1, 0.1, 0.1, 1))];
        LightmorphLayer *picture = [LightmorphLayer new];
        picture.frame = item.frame;
        CGImageRef image = opaqueImage(64, 48, kCGImageAlphaNoneSkipLast);
        picture.content = [[LightmorphLayerImageContent alloc] initWithCGImage:image];
        CGImageRelease(image);
        [root addSublayer:picture];
        const auto metrics = renderMetrics(root, 2);
        XCTAssertEqual(metrics.opaqueInstances, 1 + item.opaque, @"%s: the background and the image", item.name);
        assertMatchesBlending(root, 2);
    }
}

@end
