//
//  Created by ktiays on 2026/9/18.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "PlatformTests/LightmorphTestSupport.h"
#import "Bridge/LightmorphLayerRenderer+Private.h"
#import "include/LightmorphBackdropLayer.h"
#import "include/LightmorphBlurFilter.h"
#import "include/LightmorphGlassForegroundFilter.h"
#import "include/LightmorphLayerOutputContent.h"
#import "include/LightmorphMultiplyColorFilter.h"
#import "include/LightmorphOpacityPairFilter.h"
#import "include/LightmorphPortalLayer.h"
#import "include/LightmorphSDFLayer.h"
#import "include/LightmorphVibrantColorMatrixFilter.h"
#import <XCTest/XCTest.h>

static LightmorphLayer *solidPortalTestLayer(CGRect frame, simd_float4 color) {
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = frame;
    layer.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:frame.size color:color];
    return layer;
}

/// Gives a portal whose anchor point is (0, 0) the bounds that put its replay's top left at its own,
/// since replay is centered on the portal's bounds size times its anchor point.
static void alignReplayToOrigin(LightmorphLayer *portal) {
    const CGSize size = portal.bounds.size;
    portal.bounds = CGRectMake(-size.width / 2, -size.height / 2, size.width, size.height);
}

@interface LightmorphPortalTests : XCTestCase
@end
@implementation LightmorphPortalTests
- (void)testDetachedSourceReplaysAtEachPortalAndUpdates {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 96, 32);
    LightmorphLayer *source = [LightmorphLayer new];
    source.frame = CGRectMake(200, 100, 24, 24);
    LightmorphSolidColorContent *color = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(24, 24) color:simd_make_float4(1, 0, 0, 1)];
    source.content = color;
    for (CGFloat x : {4.0, 52.0}) {
        LightmorphPortalLayer *portal = [LightmorphPortalLayer new];
        portal.frame = CGRectMake(x, 4, 24, 24);
        portal.sourceLayer = source;
        [root addSublayer:portal];
    }
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    [harness render];
    XCTAssertEqualWithAccuracy([harness.output pixelAtX:12 y:12].r, 1, .01);
    XCTAssertEqualWithAccuracy([harness.output pixelAtX:60 y:12].r, 1, .01);
    XCTAssertEqualWithAccuracy([harness.output pixelAtX:40 y:12].a, 0, .01);
    color.color = simd_make_float4(0, 1, 0, 1);
    [[NSNotificationCenter defaultCenter] postNotificationName:LightmorphLayerContentDidChangeNotification object:color];
    [harness render];
    XCTAssertEqualWithAccuracy([harness.output pixelAtX:12 y:12].g, 1, .01);
    XCTAssertEqualWithAccuracy([harness.output pixelAtX:60 y:12].g, 1, .01);
}
- (void)testBackdropReplaysAtDestinationInsteadOfCopyingSourcePixels {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 96, 32);
    for (int index = 0; index < 2; ++index) {
        LightmorphLayer *background = [LightmorphLayer new];
        background.frame = CGRectMake(index * 48, 0, 48, 32);
        background.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(48, 32)
            color:index ? simd_make_float4(0, 1, 0, 1) : simd_make_float4(1, 0, 0, 1)];
        [root addSublayer:background];
    }
    LightmorphBackdropLayer *source = [LightmorphBackdropLayer new];
    source.frame = CGRectMake(4, 4, 24, 24);
    LightmorphMultiplyColorFilter *multiply = [LightmorphMultiplyColorFilter new];
    multiply.color = LightmorphColorMake(.5, .5, .5, 1);
    source.filters = @[multiply];
    [root addSublayer:source];
    LightmorphPortalLayer *portal = [LightmorphPortalLayer new];
    portal.frame = CGRectMake(52, 4, 24, 24);
    portal.sourceLayer = source;
    [root addSublayer:portal];
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    [harness render];
    XCTAssertEqualWithAccuracy([harness.output pixelAtX:12 y:12].r, .5, .01);
    XCTAssertEqualWithAccuracy([harness.output pixelAtX:60 y:12].g, .5, .01);
    XCTAssertEqualWithAccuracy([harness.output pixelAtX:60 y:12].r, 0, .01);
}

- (void)testNestedPortalIgnoresSourceRootTransformAndOpacityButPreservesClip {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *source = [LightmorphLayer new];
    source.frame = CGRectMake(200, 100, 24, 24);
    source.transform = CATransform3DMakeScale(3, 3, 1);
    source.opacity = .5;
    source.clipToBounds = YES;
    LightmorphLayer *child = [LightmorphLayer new];
    child.frame = CGRectMake(12, 0, 24, 24);
    child.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(24, 24) color:LightmorphRed];
    [source addSublayer:child];
    LightmorphPortalLayer *inner = [LightmorphPortalLayer new];
    inner.frame = CGRectMake(200, 100, 24, 24);
    inner.sourceLayer = source;
    LightmorphPortalLayer *outer = [LightmorphPortalLayer new];
    outer.frame = CGRectMake(4, 4, 24, 24);
    outer.sourceLayer = inner;
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 48, 32);
    [root addSublayer:outer];
    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    [h render];
    // Without matchesOpacity the replay is opaque: the source's own opacity does not reach it.
    LightmorphAssertPixel(h.output, 20, 12, LightmorphRed, .01);
    LightmorphAssertPixel(h.output, 32, 12, LightmorphClear, .01);
    LightmorphAssertPixel(h.output, 8, 12, LightmorphClear, .01);
}
- (void)testTransformedPortalCompositesEveryReplayedChild {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 96, 64);
    LightmorphLayer *source = [LightmorphLayer new];
    source.frame = CGRectMake(0, 0, 32, 32);
    for (int index = 0; index < 2; ++index) {
        LightmorphLayer *child = [LightmorphLayer new];
        child.frame = CGRectMake(index * 16, 0, 16, 32);
        child.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:child.bounds.size color:index ? LightmorphGreen : LightmorphRed];
        [source addSublayer:child];
    }
    LightmorphPortalLayer *portal = [LightmorphPortalLayer new];
    portal.anchorPoint = CGPointZero;
    portal.frame = CGRectMake(16, 16, 32, 32);
    alignReplayToOrigin(portal);
    portal.transform = CATransform3DMakeScale(2, .5, 1);
    portal.sourceLayer = source;
    [root addSublayer:portal];
    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    [h render];
    LightmorphAssertPixel(h.output, 24, 20, LightmorphRed, .01);
    LightmorphAssertPixel(h.output, 64, 20, LightmorphGreen, .01);
    LightmorphAssertPixel(h.output, 64, 40, LightmorphClear, .01);
}

- (void)testTransformedBackdropPortalCapturesDestinationInPainterOrder {
    LIGHTMORPH_REQUIRE_METAL();
    for (NSNumber *scale in @[@1, @2]) {
        LightmorphLayer *root = [LightmorphLayer new];
        root.frame = CGRectMake(0, 0, 128, 64);
        root.content = [[LightmorphQuadrantContent alloc] initWithPixelSize:root.bounds.size
            topLeft:LightmorphRed topRight:LightmorphGreen bottomLeft:LightmorphRed bottomRight:LightmorphGreen];
        LightmorphBackdropLayer *source = [LightmorphBackdropLayer new];
        source.frame = CGRectMake(200, 100, 32, 32);
        LightmorphMultiplyColorFilter *multiply = [LightmorphMultiplyColorFilter new];
        multiply.color = LightmorphColorMake(.5, .5, .5, 1);
        source.filters = @[multiply];
        LightmorphPortalLayer *portal = [LightmorphPortalLayer new];
        portal.anchorPoint = CGPointZero;
        portal.frame = CGRectMake(48, 16, 32, 32);
        alignReplayToOrigin(portal);
        portal.transform = CATransform3DMakeScale(2, .5, 1);
        portal.sourceLayer = source;
        [root addSublayer:portal];
        LightmorphLayer *cover = [LightmorphLayer new];
        cover.frame = CGRectMake(80, 16, 8, 16);
        cover.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:cover.bounds.size color:LightmorphBlue];
        [root addSublayer:cover];
        LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:scale.doubleValue];
        const NSUInteger factor = scale.unsignedIntegerValue;
        for (int frame = 0; frame < 3; ++frame) {
            [h render];
            LightmorphAssertPixel(h.output, 56 * factor, 24 * factor, simd_make_float4(.5, 0, 0, 1), .01);
            LightmorphAssertPixel(h.output, 72 * factor, 24 * factor, simd_make_float4(0, .5, 0, 1), .01);
            LightmorphAssertPixel(h.output, 84 * factor, 24 * factor, LightmorphBlue, .01);
            LightmorphAssertPixel(h.output, 100 * factor, 24 * factor, simd_make_float4(0, .5, 0, 1), .01);
            LightmorphAssertPixel(h.output, 100 * factor, 40 * factor, LightmorphGreen, .01);
        }
        portal.transform = CATransform3DMakeScale(.5, 1, 1);
        [h render];
        LightmorphAssertPixel(h.output, 56 * factor, 24 * factor, simd_make_float4(.5, 0, 0, 1), .01);
        LightmorphAssertPixel(h.output, 72 * factor, 24 * factor, LightmorphGreen, .01);
    }
}

- (void)testTransformedGlassPortalPreservesDispersionAndMarginWidths {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 160, 128);
    root.content = [[LightmorphQuadrantContent alloc] initWithPixelSize:root.bounds.size
        topLeft:simd_make_float4(0, 0, 0, 1) topRight:LightmorphWhite bottomLeft:simd_make_float4(0, 0, 0, 1) bottomRight:LightmorphWhite];
    LightmorphBackdropLayer *source = [LightmorphBackdropLayer new];
    source.frame = CGRectMake(0, 0, 64, 128);
    LightmorphSDFLayer *shape = [LightmorphSDFLayer new];
    shape.frame = source.bounds;
    shape.effect = [LightmorphSDFOutputEffect new];
    [shape addSublayer:LightmorphMakeSDFElement(CGRectMake(8, 8, 48, 112), 0, LightmorphCornerCurveCircular)];
    shape.compositesInParent = NO;
    [source addSublayer:shape];
    LightmorphGlassForegroundFilter *glass = [LightmorphGlassForegroundFilter new];
    glass.shape = shape;
    glass.refractionAmount = 0;
    glass.aberrationHeight = 0;
    glass.edgeEnd = 0;
    glass.edgeOpacityStart = 1;
    glass.edgeOpacityEnd = 0;
    // The 64 x 128 point source surface halves the horizontal dispersion.
    glass.aberrationAmount = 18;
    glass.aberrationAngle = M_PI_2;
    glass.aberrationOffset = 40;
    glass.edgeStart = -28;
    LightmorphIdentityFilter *capture = [LightmorphIdentityFilter new];
    source.filters = @[capture, glass];
    LightmorphPortalLayer *portal = [LightmorphPortalLayer new];
    portal.anchorPoint = CGPointZero;
    portal.frame = CGRectMake(16, 16, 64, 128);
    alignReplayToOrigin(portal);
    portal.transform = CATransform3DMakeScale(2, .5, 1);
    portal.sourceLayer = source;
    [root addSublayer:portal];
    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:2];
    [h render];
    // The capture covers the source's bounds; the foreground's dispersion does not widen it.
    XCTAssertEqualWithAccuracy(CGRectGetWidth(capture.capturedInput.frame), 64, 1e-9);
    const simd_float4 dispersed = [h.output pixelAtX:144 y:96];
    XCTAssertGreaterThan(dispersed.z, dispersed.y + .02);
    XCTAssertGreaterThan(dispersed.y, dispersed.x + .005);
    glass.aberrationAmount = 0;
    [h render];
    const simd_float4 neutral = [h.output pixelAtX:144 y:96];
    XCTAssertEqualWithAccuracy(neutral.x, neutral.z, .003);
}

- (void)testTransformedPortalRetainsIsolationFiltersAndGroupedOpacity {
    LIGHTMORPH_REQUIRE_METAL();
    for (BOOL isolated : {NO, YES}) {
        LightmorphLayer *root = [LightmorphLayer new];
        root.frame = CGRectMake(0, 0, 96, 64);
        root.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:root.bounds.size color:LightmorphRed];
        LightmorphLayer *source = [LightmorphLayer new];
        source.frame = CGRectMake(0, 0, 32, 32);
        if (isolated) {
            source.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:source.bounds.size color:LightmorphGreen];
        }
        LightmorphBackdropLayer *backdrop = [LightmorphBackdropLayer new];
        backdrop.frame = source.bounds;
        LightmorphMultiplyColorFilter *half = [LightmorphMultiplyColorFilter new];
        half.color = LightmorphColorMake(.5, .5, .5, 1);
        backdrop.filters = @[half];
        [source addSublayer:backdrop];
        LightmorphPortalLayer *portal = [LightmorphPortalLayer new];
        portal.anchorPoint = CGPointZero;
        portal.frame = CGRectMake(16, 16, 32, 32);
        alignReplayToOrigin(portal);
        portal.sourceLayer = source;
        portal.transform = CATransform3DMakeScale(2, .5, 1);
        portal.opacity = .5;
        portal.filters = @[half];
        portal.isolatesCompositing = isolated;
        [root addSublayer:portal];
        LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
        [h render];
        LightmorphAssertPixel(h.output, 32, 24, isolated ? simd_make_float4(.5, .125, 0, 1) : simd_make_float4(.625, 0, 0, 1), .01);
        LightmorphAssertPixel(h.output, 32, 40, LightmorphRed, .01);
    }
}

- (void)testTransformedBackdropPortalInsideClippedGroupUsesEnclosingCaptureOffset {
    LIGHTMORPH_REQUIRE_METAL();
    for (CATransform3D transform : {CATransform3DMakeScale(2, .5, 1), CATransform3DMakeScale(-2, .5, 1), CATransform3DMakeRotation(M_PI_2, 0, 0, 1)}) {
        LightmorphLayer *root = [LightmorphLayer new];
        root.frame = CGRectMake(0, 0, 128, 80);
        root.content = [[LightmorphQuadrantContent alloc] initWithPixelSize:root.bounds.size
            topLeft:LightmorphRed topRight:LightmorphGreen bottomLeft:LightmorphRed bottomRight:LightmorphGreen];
        LightmorphBackdropLayer *source = [LightmorphBackdropLayer new];
        source.frame = CGRectMake(0, 0, 32, 32);
        LightmorphMultiplyColorFilter *half = [LightmorphMultiplyColorFilter new];
        half.color = LightmorphColorMake(.5, .5, .5, 1);
        source.filters = @[half];
        LightmorphLayer *group = [LightmorphLayer new];
        group.frame = CGRectMake(40, 8, 48, 48);
        group.clipToBounds = YES;
        group.opacity = .5;
        group.filters = @[[LightmorphIdentityFilter new]];
        LightmorphPortalLayer *portal = [LightmorphPortalLayer new];
        portal.frame = CGRectMake(16, 16, 32, 32);
        portal.sourceLayer = source;
        portal.transform = transform;
        [group addSublayer:portal];
        [root addSublayer:group];
        LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
        h.output.textureUsage = MTLTextureUsageRenderTarget;
        [h render];
        LightmorphAssertPixel(h.output, 72, 40, simd_make_float4(0, .75, 0, 1), .01);
        LightmorphAssertPixel(h.output, 92, 40, LightmorphGreen, .01);
        LightmorphAssertPixel(h.output, 32, 40, LightmorphRed, .01);
        portal.transform = CATransform3DMakeScale(0, 1, 1);
        [h render];
        LightmorphAssertPixel(h.output, 72, 40, LightmorphGreen, .01);
    }
}

- (void)testDetachedSourceIsReleasedAfterFrameAndClearsPortal {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphPortalLayer *portal = [LightmorphPortalLayer new];
    portal.frame = CGRectMake(0, 0, 24, 24);
    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:portal renderScale:1];
    @autoreleasepool {
        LightmorphLayer *source = [LightmorphLayer new];
        source.frame = portal.frame;
        source.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:source.bounds.size color:LightmorphRed];
        portal.sourceLayer = source;
        [h render];
        LightmorphAssertPixel(h.output, 12, 12, LightmorphRed, .01);
    }
    XCTAssertNil(portal.sourceLayer);
    NSUInteger frames = h.output.frameCount;
    [h.renderer renderIfNeeded];
    XCTAssertEqual(h.output.frameCount, frames + 1);
    LightmorphAssertPixel(h.output, 12, 12, LightmorphClear, .01);
}
- (void)testRecursivePortalsLeaveIndependentContentVisible {
    LIGHTMORPH_REQUIRE_METAL();
    for (BOOL indirect : {NO, YES}) {
        LightmorphLayer *root = [LightmorphLayer new];
        root.frame = CGRectMake(0, 0, 64, 32);
        LightmorphPortalLayer *a = [LightmorphPortalLayer new];
        a.frame = CGRectMake(0, 0, 24, 24);
        LightmorphPortalLayer *b = [LightmorphPortalLayer new];
        b.frame = a.frame;
        a.sourceLayer = indirect ? b : a;
        b.sourceLayer = a;
        [root addSublayer:a];
        LightmorphLayer *valid = [LightmorphLayer new];
        valid.frame = CGRectMake(32, 0, 24, 24);
        valid.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:valid.bounds.size color:LightmorphGreen];
        [root addSublayer:valid];
        LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
        [h render];
        LightmorphAssertPixel(h.output, 40, 12, LightmorphGreen, .01);
        auto pixel = [h.output pixelAtX:8 y:12];
        XCTAssertEqualWithAccuracy(pixel.g, 0, .01);
        XCTAssertEqualWithAccuracy(pixel.r, pixel.b, .01);
        XCTAssertEqualWithAccuracy(pixel.a, 1, .01);
    }
}

- (void)testProjectedBackdropSiblingsCaptureEarlierSiblingResults {
    LIGHTMORPH_REQUIRE_METAL();
    for (NSNumber *renderScale in @[@1, @2]) {
        for (NSNumber *scale in @[@1, @1.000001, @1.3]) {
            LightmorphLayer *root = [LightmorphLayer new];
            root.frame = CGRectMake(0, 0, 128, 64);
            root.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:root.bounds.size color:LightmorphWhite];
            LightmorphLayer *source = [LightmorphLayer new];
            source.frame = CGRectMake(0, 0, 48, 32);
            LightmorphBackdropLayer *first = nil;
            for (int index = 0; index < 2; ++index) {
                LightmorphBackdropLayer *backdrop = [LightmorphBackdropLayer new];
                backdrop.frame = source.bounds;
                LightmorphMultiplyColorFilter *filter = [LightmorphMultiplyColorFilter new];
                filter.color = LightmorphColorMake(.5, .5, .5, 1);
                backdrop.filters = @[filter];
                [source addSublayer:backdrop];
                if (index == 0) {
                    first = backdrop;
                }
            }
            LightmorphPortalLayer *portal = [LightmorphPortalLayer new];
            portal.frame = CGRectMake(32, 16, 48, 32);
            portal.sourceLayer = source;
            portal.transform = CATransform3DMakeScale(scale.doubleValue, 1, 1);
            [root addSublayer:portal];
            LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:renderScale.doubleValue];
            const NSUInteger factor = renderScale.unsignedIntegerValue;
            [h render];
            LightmorphAssertPixel(h.output, 56 * factor, 32 * factor, simd_make_float4(.25, .25, .25, 1), .01);
            LightmorphAssertPixel(h.output, 4 * factor, 4 * factor, LightmorphWhite, .01);
            first.opacity = .5;
            [h render];
            LightmorphAssertPixel(h.output, 56 * factor, 32 * factor, simd_make_float4(.375, .375, .375, 1), .01);
        }
    }
}

// A translucent or filtered replay uses an offscreen group. Its backdrop must
// sample the preceding local fill, not replace it with the destination below
// the group.
- (void)testOffscreenPortalBackdropIncludesEarlierLocalFill {
    LIGHTMORPH_REQUIRE_METAL();
    for (NSNumber *renderScale in @[ @1, @2 ]) {
        for (NSNumber *scale in @[ @1, @1.2 ]) {
            for (NSNumber *filtered in @[ @NO, @YES ]) {
                LightmorphLayer *root = [LightmorphLayer new];
                root.frame = CGRectMake(0, 0, 128, 64);
                root.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:root.bounds.size
                                                                         color:LightmorphBlue];
                LightmorphLayer *source = [LightmorphLayer new];
                source.frame = CGRectMake(0, 0, 48, 32);
                LightmorphLayer *fill = [LightmorphLayer new];
                fill.frame = source.bounds;
                fill.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:fill.bounds.size color:LightmorphRed];
                [source addSublayer:fill];
                LightmorphBackdropLayer *backdrop = [LightmorphBackdropLayer new];
                backdrop.frame = source.bounds;
                [source addSublayer:backdrop];
                LightmorphPortalLayer *portal = [LightmorphPortalLayer new];
                portal.frame = CGRectMake(32, 16, 48, 32);
                portal.sourceLayer = source;
                portal.transform = CATransform3DMakeScale(scale.doubleValue, 1, 1);
                portal.opacity = .5;
                if (filtered.boolValue) {
                    LightmorphOpacityPairFilter *pair = [LightmorphOpacityPairFilter new];
                    pair.amount = .5;
                    portal.filters = @[ pair ];
                }
                [root addSublayer:portal];
                LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root
                                                         renderScale:renderScale.doubleValue];
                const NSUInteger factor = renderScale.unsignedIntegerValue;
                [h render];
                LightmorphAssertPixel(h.output, 56 * factor, 32 * factor, simd_make_float4(.5, 0, .5, 1), .01);
                LightmorphAssertPixel(h.output, 4 * factor, 4 * factor, LightmorphBlue, .01);
                fill.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:fill.bounds.size
                                                                         color:LightmorphGreen];
                [h render];
                LightmorphAssertPixel(h.output, 56 * factor, 32 * factor, simd_make_float4(0, .5, .5, 1), .01);
            }
        }
    }
}

// Ordinary offscreen ancestors must preserve preceding children just like portal replay.
// Otherwise a falling lens can replace the track with the ancestor's older backdrop.
- (void)testOffscreenGroupBackdropIncludesEarlierLocalFill {
    LIGHTMORPH_REQUIRE_METAL();
    for (NSNumber *renderScale in @[ @1, @2 ]) {
        for (NSNumber *rounded in @[ @NO, @YES ]) {
            LightmorphLayer *root = solidPortalTestLayer(CGRectMake(0, 0, 128, 64), LightmorphBlue);
            LightmorphLayer *group = [LightmorphLayer new];
            group.frame = CGRectMake(32, 16, 64, 32);
            group.opacity = .5;
            if (rounded.boolValue) {
                group.clipToBounds = YES;
                group.cornerRadius = 8;
            }
            LightmorphLayer *fill = solidPortalTestLayer(CGRectMake(0, 0, 32, 32), LightmorphRed);
            [group addSublayer:fill];
            LightmorphBackdropLayer *backdrop = [LightmorphBackdropLayer new];
            backdrop.frame = group.bounds;
            [group addSublayer:backdrop];
            [root addSublayer:group];
            LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root
                                                     renderScale:renderScale.doubleValue];
            const NSUInteger factor = renderScale.unsignedIntegerValue;
            [h render];
            LightmorphAssertPixel(h.output, 48 * factor, 32 * factor, simd_make_float4(.5, 0, .5, 1), .01);
            LightmorphAssertPixel(h.output, 80 * factor, 32 * factor, LightmorphBlue, .01);
            LightmorphAssertPixel(h.output, 4 * factor, 4 * factor, LightmorphBlue, .01);
            fill.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:fill.bounds.size color:LightmorphGreen];
            [h render];
            LightmorphAssertPixel(h.output, 48 * factor, 32 * factor, simd_make_float4(0, .5, .5, 1), .01);
        }
    }
}

- (void)testSourceHidingPreservesDirectReplaysAndOutputConsumers {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 160, 32);
    LightmorphLayer *container = [LightmorphLayer new];
    container.frame = CGRectMake(0, 0, 24, 24);
    container.filters = @[ [LightmorphIdentityFilter new] ];
    [root addSublayer:container];
    LightmorphLayer *source = solidPortalTestLayer(CGRectMake(0, 0, 24, 24), LightmorphRed);
    [container addSublayer:source];
    LightmorphPortalLayer *first = [LightmorphPortalLayer new];
    first.frame = CGRectMake(32, 0, 24, 24);
    first.sourceLayer = source;
    [root addSublayer:first];
    LightmorphPortalLayer *second = [LightmorphPortalLayer new];
    second.frame = CGRectMake(64, 0, 24, 24);
    second.sourceLayer = source;
    [root addSublayer:second];
    LightmorphPortalLayer *ancestor = [LightmorphPortalLayer new];
    ancestor.frame = CGRectMake(96, 0, 24, 24);
    ancestor.sourceLayer = container;
    [root addSublayer:ancestor];
    LightmorphLayer *output = [LightmorphLayer new];
    output.frame = CGRectMake(128, 0, 24, 24);
    output.content = [[LightmorphLayerOutputContent alloc]
        initWithOutput:[[LightmorphLayerOutput alloc] initWithSourceLayer:source
                                                        updateMode:LightmorphLayerOutputUpdateModeLive]];
    [root addSublayer:output];
    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    for (int frame = 0; frame < 4; ++frame) {
        [h render];
    }
    XCTAssertFalse(first.hidesSourceLayer);
    XCTAssertFalse(first.hidesSourceLayerInOtherPortals);
    first.hidesSourceLayer = YES;
    [h render];
    LightmorphAssertPixel(h.output, 12, 12, LightmorphClear, .01);
    for (NSUInteger x : {44, 76, 108, 140}) {
        LightmorphAssertPixel(h.output, x, 12, LightmorphRed, .01);
    }
    first.hidesSourceLayerInOtherPortals = YES;
    for (int frame = 0; frame < 4; ++frame) {
        [h render];
        LightmorphAssertPixel(h.output, 12, 12, LightmorphClear, .01);
        LightmorphAssertPixel(h.output, 108, 12, LightmorphClear, .01);
        for (NSUInteger x : {44, 76, 140}) {
            LightmorphAssertPixel(h.output, x, 12, LightmorphRed, .01);
        }
    }
    second.hidesSourceLayer = YES;
    [first removeFromSuperlayer];
    [h render];
    LightmorphAssertPixel(h.output, 12, 12, LightmorphClear, .01);
    LightmorphAssertPixel(h.output, 76, 12, LightmorphRed, .01);
    LightmorphAssertPixel(h.output, 108, 12, LightmorphRed, .01);
    second.sourceLayer = nil;
    [h render];
    LightmorphAssertPixel(h.output, 12, 12, LightmorphRed, .01);
    LightmorphAssertPixel(h.output, 76, 12, LightmorphClear, .01);
    LightmorphAssertPixel(h.output, 140, 12, LightmorphRed, .01);
    XCTAssertTrue(source.compositesInParent);
    LightmorphLayer *replacement = solidPortalTestLayer(CGRectMake(0, 0, 24, 24), LightmorphGreen);
    [root addSublayer:replacement];
    second.sourceLayer = replacement;
    [h render];
    LightmorphAssertPixel(h.output, 12, 12, LightmorphGreen, .01);
    LightmorphAssertPixel(h.output, 76, 12, LightmorphClear, .01);
    LightmorphAssertPixel(h.output, 140, 12, LightmorphRed, .01);
    // Once the portal follows its source, it replays and hides it.
    [second removeFromSuperlayer];
    [root addSublayer:second];
    [h render];
    LightmorphAssertPixel(h.output, 12, 12, LightmorphRed, .01);
    LightmorphAssertPixel(h.output, 76, 12, LightmorphGreen, .01);
    LightmorphAssertPixel(h.output, 140, 12, LightmorphRed, .01);
}

- (void)testHiddenBackdropSourceStillCapturesAtBothConsumerPositions {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 96, 32);
    [root addSublayer:solidPortalTestLayer(CGRectMake(0, 0, 32, 32), LightmorphRed)];
    [root addSublayer:solidPortalTestLayer(CGRectMake(32, 0, 64, 32), LightmorphGreen)];
    LightmorphBackdropLayer *source = [LightmorphBackdropLayer new];
    source.frame = CGRectMake(0, 0, 24, 24);
    LightmorphMultiplyColorFilter *multiply = [LightmorphMultiplyColorFilter new];
    multiply.color = LightmorphColorMake(.5, .5, .5, 1);
    source.filters = @[ multiply ];
    [root addSublayer:source];
    LightmorphPortalLayer *portal = [LightmorphPortalLayer new];
    portal.frame = CGRectMake(32, 0, 24, 24);
    portal.sourceLayer = source;
    portal.hidesSourceLayer = YES;
    [root addSublayer:portal];
    LightmorphLayer *output = [LightmorphLayer new];
    output.frame = CGRectMake(64, 0, 24, 24);
    output.content = [[LightmorphLayerOutputContent alloc]
        initWithOutput:[[LightmorphLayerOutput alloc] initWithSourceLayer:source
                                                        updateMode:LightmorphLayerOutputUpdateModeLive]];
    [root addSublayer:output];
    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    [h render];
    LightmorphAssertPixel(h.output, 12, 12, LightmorphRed, .01);
    LightmorphAssertPixel(h.output, 44, 12, simd_make_float4(0, .5, 0, 1), .01);
    LightmorphAssertPixel(h.output, 76, 12, simd_make_float4(.5, 0, 0, 1), .01);
}

- (void)testSourceHidingResolvesInsideDetachedReplay {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 64, 32);
    LightmorphLayer *container = [LightmorphLayer new];
    container.frame = root.bounds;
    LightmorphLayer *source = solidPortalTestLayer(CGRectMake(0, 0, 24, 24), LightmorphRed);
    [container addSublayer:source];
    LightmorphPortalLayer *inner = [LightmorphPortalLayer new];
    inner.frame = CGRectMake(32, 0, 24, 24);
    inner.sourceLayer = source;
    inner.hidesSourceLayer = YES;
    [container addSublayer:inner];
    LightmorphPortalLayer *outer = [LightmorphPortalLayer new];
    outer.frame = root.bounds;
    outer.sourceLayer = container;
    [root addSublayer:outer];
    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    [h render];
    LightmorphAssertPixel(h.output, 12, 12, LightmorphClear, .01);
    LightmorphAssertPixel(h.output, 44, 12, LightmorphRed, .01);
    inner.hidesSourceLayer = NO;
    [h render];
    LightmorphAssertPixel(h.output, 12, 12, LightmorphRed, .01);
    LightmorphAssertPixel(h.output, 44, 12, LightmorphRed, .01);
}

- (void)testExternalSourceContentChangeReRasterizesOnlyThatContent {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 96, 32);
    LightmorphLayer *sibling = solidPortalTestLayer(CGRectMake(52, 4, 24, 24), LightmorphBlue);
    [root addSublayer:sibling];
    LightmorphLayer *source = solidPortalTestLayer(CGRectMake(200, 100, 24, 24), LightmorphRed);
    LightmorphPortalLayer *portal = [LightmorphPortalLayer new];
    portal.frame = CGRectMake(4, 4, 24, 24);
    portal.sourceLayer = source;
    [root addSublayer:portal];
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    [harness.renderer _setRecordsFrameMetrics:YES];
    [harness render];
    LightmorphAssertPixel(harness.output, 12, 12, LightmorphRed, .01);
    LightmorphAssertPixel(harness.output, 60, 12, LightmorphBlue, .01);
    // Same-size content change in a source that is not attached to the renderer's tree.
    ((LightmorphSolidColorContent *)source.content).color = LightmorphGreen;
    [[NSNotificationCenter defaultCenter] postNotificationName:LightmorphLayerContentDidChangeNotification object:source.content];
    NSUInteger frames = harness.output.frameCount;
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(harness.output.frameCount, frames + 1, @"an external source change requests a frame");
    LightmorphAssertPixel(harness.output, 12, 12, LightmorphGreen, .01);
    LightmorphAssertPixel(harness.output, 60, 12, LightmorphBlue, .01);
    XCTAssertEqual([harness.renderer _lastFrameMetrics].atlasRasterAttempts, 1u, @"only the changed content is rasterized again");
    XCTAssertEqual([harness.renderer _lastFrameMetrics].atlasRebuilds, 0u);
    // Portal geometry changes over a static source touch no content at all.
    NSData *before = [[harness.output readback] copy];
    for (NSUInteger frame = 1; frame <= 4; ++frame) {
        portal.position = CGPointMake(16 + frame, 16);
        [harness render];
        XCTAssertEqual([harness.renderer _lastFrameMetrics].atlasRasterAttempts, 0u, @"frame %lu", (unsigned long)frame);
        XCTAssertEqual([harness.renderer _lastFrameMetrics].atlasRebuilds, 0u);
        LightmorphAssertPixel(harness.output, 12 + frame, 12, LightmorphGreen, .01);
        LightmorphAssertPixel(harness.output, 60, 12, LightmorphBlue, .01);
    }
    portal.position = CGPointMake(16, 16);
    [harness render];
    XCTAssertEqualObjects(before, [harness.output readback], @"moving back restores identical pixels");
    // Replacing the source shows the new source on the next frame.
    LightmorphLayer *replacement = solidPortalTestLayer(CGRectMake(0, 0, 24, 24), LightmorphWhite);
    portal.sourceLayer = replacement;
    [harness render];
    LightmorphAssertPixel(harness.output, 12, 12, LightmorphWhite, .01);
    ((LightmorphSolidColorContent *)replacement.content).color = LightmorphRed;
    [[NSNotificationCenter defaultCenter] postNotificationName:LightmorphLayerContentDidChangeNotification object:replacement.content];
    [harness render];
    LightmorphAssertPixel(harness.output, 12, 12, LightmorphRed, .01);
    ((LightmorphSolidColorContent *)source.content).color = LightmorphBlue;
    [[NSNotificationCenter defaultCenter] postNotificationName:LightmorphLayerContentDidChangeNotification object:source.content];
    frames = harness.output.frameCount;
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(harness.output.frameCount, frames, @"a detached previous source no longer drives the renderer");
}

- (void)testExternalSourceChangeInvalidatesCachedGroupAboveNestedPortals {
    LIGHTMORPH_REQUIRE_METAL();
    for (int nested = 0; nested < 2; ++nested) {
        LightmorphLayer *root = [LightmorphLayer new];
        root.frame = CGRectMake(0, 0, 128, 128);
        LightmorphLayer *group = [LightmorphLayer new];
        group.frame = CGRectMake(16, 16, 64, 64);
        LightmorphBlurFilter *blur = [LightmorphBlurFilter new];
        blur.radius = 2;
        group.filters = @[blur];
        [root addSublayer:group];
        LightmorphLayer *source = solidPortalTestLayer(CGRectMake(300, 300, 48, 48), LightmorphRed);
        LightmorphLayer *replayed = source;
        if (nested) {
            // external container -> inner portal -> external source
            LightmorphLayer *container = [LightmorphLayer new];
            container.frame = CGRectMake(400, 400, 48, 48);
            LightmorphPortalLayer *inner = [LightmorphPortalLayer new];
            inner.frame = CGRectMake(0, 0, 48, 48);
            inner.sourceLayer = source;
            [container addSublayer:inner];
            replayed = container;
        }
        LightmorphPortalLayer *portal = [LightmorphPortalLayer new];
        portal.frame = CGRectMake(8, 8, 48, 48);
        portal.sourceLayer = replayed;
        [group addSublayer:portal];
        LightmorphLayer *sibling = solidPortalTestLayer(CGRectMake(100, 100, 16, 16), LightmorphGreen);
        [root addSublayer:sibling];
        LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
        [harness.renderer _setRecordsFrameMetrics:YES];
        [harness render];
        [harness render];
        XCTAssertGreaterThan([harness.renderer _lastFrameMetrics].rasterCacheBytes, 0u, @"nested %d", nested);
        sibling.opacity = 0.5;
        [harness render];
        XCTAssertEqual([harness.renderer _lastFrameMetrics].rasterCacheHits, 1u, @"warm cache, nested %d", nested);
        LightmorphAssertPixel(harness.output, 48, 48, LightmorphRed, .02);
        ((LightmorphSolidColorContent *)source.content).color = LightmorphBlue;
        [[NSNotificationCenter defaultCenter] postNotificationName:LightmorphLayerContentDidChangeNotification object:source.content];
        [harness render];
        XCTAssertEqual([harness.renderer _lastFrameMetrics].rasterCacheHits, 0u, @"source change misses the group's cache, nested %d", nested);
        LightmorphAssertPixel(harness.output, 48, 48, LightmorphBlue, .02);
        [harness render];
        [harness render];
        XCTAssertEqual([harness.renderer _lastFrameMetrics].rasterCacheHits, 1u, @"cache re-admits the new pixels, nested %d", nested);
        LightmorphAssertPixel(harness.output, 48, 48, LightmorphBlue, .02);
    }
}

- (void)testNestedExternalSourceIsReleasedWhileRendererLives {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 48, 48);
    LightmorphLayer *container = [LightmorphLayer new];
    container.frame = CGRectMake(0, 0, 48, 48);
    LightmorphPortalLayer *inner = [LightmorphPortalLayer new];
    inner.frame = CGRectMake(0, 0, 24, 24);
    [container addSublayer:inner];
    LightmorphPortalLayer *outer = [LightmorphPortalLayer new];
    outer.frame = root.bounds;
    outer.sourceLayer = container;
    [root addSublayer:outer];
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    @autoreleasepool {
        LightmorphLayer *source = solidPortalTestLayer(CGRectMake(0, 0, 24, 24), LightmorphRed);
        inner.sourceLayer = source;
        [harness render];
        LightmorphAssertPixel(harness.output, 12, 12, LightmorphRed, .01);
    }
    XCTAssertNil(inner.sourceLayer);
    NSUInteger frames = harness.output.frameCount;
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(harness.output.frameCount, frames + 1, @"losing a nested source requests a redraw");
    LightmorphAssertPixel(harness.output, 12, 12, LightmorphClear, .01);
    inner.position = CGPointMake(20, 20);
    [harness render];
    LightmorphAssertPixel(harness.output, 12, 12, LightmorphClear, .01);
}

- (void)testLayoutChangeInsideExternalSourceTouchesNoContent {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 96, 48);
    LightmorphLayer *source = [LightmorphLayer new];
    source.frame = CGRectMake(200, 200, 48, 48);
    LightmorphLayer *a = solidPortalTestLayer(CGRectMake(0, 0, 16, 16), LightmorphRed);
    LightmorphLayer *b = solidPortalTestLayer(CGRectMake(24, 0, 16, 16), LightmorphBlue);
    [source addSublayer:a];
    [source addSublayer:b];
    LightmorphPortalLayer *portal = [LightmorphPortalLayer new];
    portal.frame = CGRectMake(0, 0, 48, 48);
    portal.sourceLayer = source;
    [root addSublayer:portal];
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    [harness.renderer _setRecordsFrameMetrics:YES];
    [harness render];
    LightmorphAssertPixel(harness.output, 8, 8, LightmorphRed, .01);
    LightmorphAssertPixel(harness.output, 32, 8, LightmorphBlue, .01);
    for (NSUInteger frame = 1; frame <= 3; ++frame) {
        b.position = CGPointMake(32, 8 + frame * 4);
        b.opacity = 1 - frame * 0.1;
        [harness render];
        XCTAssertEqual([harness.renderer _lastFrameMetrics].atlasRasterAttempts, 0u, @"frame %lu: layout changes inside the source must not re-rasterize", (unsigned long)frame);
        LightmorphAssertPixel(harness.output, 8, 8, LightmorphRed, .01);
    }
}

// MARK: - Match flags

/// A reparenting portal that hides its source and matches the source's position and transform.
static LightmorphPortalLayer *reparentingPortal(LightmorphLayer *source, CGRect frame) {
    LightmorphPortalLayer *portal = [LightmorphPortalLayer new];
    portal.frame = frame;
    portal.sourceLayer = source;
    portal.hidesSourceLayer = YES;
    portal.matchesPosition = YES;
    portal.matchesTransform = YES;
    return portal;
}

- (void)testMatchedReplayDrawsOverItsHiddenSourceWhereverThePortalIs {
    LIGHTMORPH_REQUIRE_METAL();
    for (NSNumber *scale in @[ @1, @2 ]) {
        LightmorphLayer *root = [LightmorphLayer new];
        root.frame = CGRectMake(0, 0, 128, 64);
        root.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:root.bounds.size color:LightmorphWhite];
        LightmorphLayer *group = [LightmorphLayer new];
        group.anchorPoint = CGPointZero;
        group.frame = CGRectMake(64, 16, 16, 16);
        group.transform = CATransform3DMakeScale(2, 2, 1);
        LightmorphLayer *source = solidPortalTestLayer(CGRectMake(0, 0, 16, 16), LightmorphRed);
        [group addSublayer:source];
        [root addSublayer:group];
        LightmorphLayer *host = [LightmorphLayer new];
        host.frame = CGRectMake(8, 4, 48, 48);
        host.opacity = .5;
        [host addSublayer:reparentingPortal(source, CGRectMake(4, 4, 32, 32))];
        [root addSublayer:host];
        LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:scale.doubleValue];
        const NSUInteger factor = scale.unsignedIntegerValue;
        [h render];
        // The replay covers the source's 32 x 32 points at (64, 16), at the host's opacity; the source's
        // own placement is hidden.
        LightmorphAssertPixel(h.output, 66 * factor, 18 * factor, simd_make_float4(1, .5, .5, 1), .01);
        LightmorphAssertPixel(h.output, 94 * factor, 46 * factor, simd_make_float4(1, .5, .5, 1), .01);
        LightmorphAssertPixel(h.output, 98 * factor, 30 * factor, LightmorphWhite, .01);
        LightmorphAssertPixel(h.output, 20 * factor, 20 * factor, LightmorphWhite, .01);
        // The replay follows the source when only the source's superlayer moves.
        group.position = CGPointMake(32, 16);
        [h render];
        LightmorphAssertPixel(h.output, 34 * factor, 18 * factor, simd_make_float4(1, .5, .5, 1), .01);
        LightmorphAssertPixel(h.output, 80 * factor, 30 * factor, LightmorphWhite, .01);
    }
}

- (void)testReplayIgnoresSourceOpacityUnlessMatchedButKeepsItsHiddenState {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 96, 32);
    LightmorphLayer *source = solidPortalTestLayer(CGRectMake(200, 100, 24, 24), LightmorphRed);
    source.opacity = 0;
    LightmorphPortalLayer *portal = [LightmorphPortalLayer new];
    portal.frame = CGRectMake(4, 4, 24, 24);
    portal.sourceLayer = source;
    [root addSublayer:portal];
    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    [h render];
    LightmorphAssertPixel(h.output, 16, 16, LightmorphRed, .01);
    source.compositesInParent = NO;
    [h render];
    LightmorphAssertPixel(h.output, 16, 16, LightmorphClear, .01);
    source.compositesInParent = YES;
    source.opacity = .5;
    portal.matchesOpacity = YES;
    [h render];
    LightmorphAssertPixel(h.output, 16, 16, simd_make_float4(.5, 0, 0, .5), .01);
}

/// Menu morph: the root-level container below everything holds a backdrop; two reparenting
/// portals of it, at different depths and complementary group opacities, each with an `opacityPair` filter
/// at amount 0, draw it where it is.
static LightmorphLayer *
complementaryReplayScene(CGFloat barOpacity, BOOL opacityPair, LightmorphLayer *__strong *containerOut) {
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 128, 64);
    root.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:root.bounds.size color:LightmorphRed];
    LightmorphLayer *container = [LightmorphLayer new];
    container.frame = root.bounds;
    LightmorphBackdropLayer *glass = [LightmorphBackdropLayer new];
    glass.frame = CGRectMake(32, 16, 32, 32);
    LightmorphMultiplyColorFilter *half = [LightmorphMultiplyColorFilter new];
    half.color = LightmorphColorMake(.5, .5, .5, 1);
    glass.filters = @[ half ];
    [container addSublayer:glass];
    [root addSublayer:container];
    LightmorphLayer * (^reparenting)(CGRect, CGFloat) = ^LightmorphLayer *(CGRect hostFrame, CGFloat opacity) {
      LightmorphLayer *host = [LightmorphLayer new];
      host.frame = hostFrame;
      LightmorphLayer *view = [LightmorphLayer new];
      view.frame = host.bounds;
      view.opacity = opacity;
      if (opacityPair) {
          view.filters = @[ [LightmorphOpacityPairFilter new] ];
      }
      [view addSublayer:reparentingPortal(container, view.bounds)];
      [host addSublayer:view];
      return host;
    };
    [root addSublayer:reparenting(CGRectMake(0, 0, 100, 40), barOpacity)];
    LightmorphLayer *cover = solidPortalTestLayer(CGRectMake(48, 16, 16, 32), LightmorphBlue);
    [root addSublayer:cover];
    [root addSublayer:reparenting(CGRectMake(12, 6, 104, 52), 1 - barOpacity)];
    if (containerOut) {
        *containerOut = container;
    }
    return root;
}

- (void)testComplementaryReplaysOfOneBackdropEachCaptureWhatIsBeneathThem {
    LIGHTMORPH_REQUIRE_METAL();
    const CGFloat b = .25;
    for (NSNumber *scale in @[ @1, @2 ]) {
        LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:complementaryReplayScene(b, YES, nil)
                                                 renderScale:scale.doubleValue];
        const NSUInteger factor = scale.unsignedIntegerValue;
        [h render];
        // The bar replay captures the red ground: 1 − b/2. The menu replay captures that, halves it and
        // composites at 1 − b over it: (1 − b/2)(1 + b)/2.
        const float left = (1 - b / 2) * (1 + b) / 2;
        LightmorphAssertPixel(h.output, 40 * factor, 32 * factor, simd_make_float4(left, 0, 0, 1), .01);
        // Under the cover only the menu replay is seen: it captures the blue cover, b + (1 − b)/2.
        LightmorphAssertPixel(h.output, 56 * factor, 32 * factor, simd_make_float4(0, 0, b + (1 - b) / 2, 1), .01);
        // The container's own placement is hidden, and the replays draw nothing outside the glass.
        LightmorphAssertPixel(h.output, 8 * factor, 8 * factor, LightmorphRed, .01);
        LightmorphAssertPixel(h.output, 80 * factor, 32 * factor, LightmorphRed, .01);
    }
}

- (void)testOpacityPairAtZeroOnAReparentingViewIsTheIdentity {
    LIGHTMORPH_REQUIRE_METAL();
    for (NSNumber *scale in @[ @1, @2 ]) {
        for (NSNumber *opacity in @[ @0, @.3, @1 ]) {
            LightmorphTestHarness *plain =
                [LightmorphTestHarness harnessWithLayer:complementaryReplayScene(opacity.doubleValue, NO, nil)
                                     renderScale:scale.doubleValue];
            LightmorphTestHarness *paired =
                [LightmorphTestHarness harnessWithLayer:complementaryReplayScene(opacity.doubleValue, YES, nil)
                                     renderScale:scale.doubleValue];
            [plain render];
            [paired render];
            XCTAssertEqualObjects(
                [plain.output readback], [paired.output readback], @"scale %@ opacity %@", scale, opacity
            );
        }
    }
}

- (void)testNestedReplayWithHiddenSourcesDrawsItsBackdropInsideTheOuterReplay {
    LIGHTMORPH_REQUIRE_METAL();
    for (NSNumber *scale in @[ @1, @2 ]) {
        LightmorphLayer *root = [LightmorphLayer new];
        root.frame = CGRectMake(0, 0, 128, 64);
        root.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:root.bounds.size color:LightmorphRed];
        // The menu list content, placed elsewhere and hidden by the blob's portal of it.
        LightmorphLayer *list = [LightmorphLayer new];
        list.frame = CGRectMake(96, 0, 32, 32);
        LightmorphBackdropLayer *material = [LightmorphBackdropLayer new];
        material.frame = list.bounds;
        LightmorphMultiplyColorFilter *half = [LightmorphMultiplyColorFilter new];
        half.color = LightmorphColorMake(.5, .5, .5, 1);
        material.filters = @[ half ];
        [list addSublayer:material];
        [list addSublayer:solidPortalTestLayer(CGRectMake(0, 0, 8, 8), LightmorphGreen)];
        // The morph container below everything: a blob holding a portal of the list.
        LightmorphLayer *container = [LightmorphLayer new];
        container.frame = root.bounds;
        LightmorphLayer *blob = [LightmorphLayer new];
        blob.frame = CGRectMake(16, 16, 32, 32);
        LightmorphPortalLayer *inner = [LightmorphPortalLayer new];
        inner.frame = blob.bounds;
        inner.sourceLayer = list;
        inner.hidesSourceLayer = YES;
        [blob addSublayer:inner];
        [container addSublayer:blob];
        [root addSublayer:container];
        [root addSublayer:list];
        LightmorphLayer *host = [LightmorphLayer new];
        host.frame = CGRectMake(8, 4, 112, 56);
        [host addSublayer:reparentingPortal(container, host.bounds)];
        [root addSublayer:host];
        LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:scale.doubleValue];
        const NSUInteger factor = scale.unsignedIntegerValue;
        [h render];
        // The list's own placement is hidden.
        LightmorphAssertPixel(h.output, 112 * factor, 16 * factor, LightmorphRed, .01);
        // Inside the outer replay, on the container's blob, the list replays: its backdrop captures what
        // is beneath that replay, and its content draws over it.
        LightmorphAssertPixel(h.output, 40 * factor, 40 * factor, simd_make_float4(.5, 0, 0, 1), .01);
        LightmorphAssertPixel(h.output, 20 * factor, 20 * factor, LightmorphGreen, .01);
        LightmorphAssertPixel(h.output, 8 * factor, 8 * factor, LightmorphRed, .01);
    }
}

- (void)testMatchedTransformedReplayOfABackdropCapturesTheDestination {
    LIGHTMORPH_REQUIRE_METAL();
    for (NSNumber *scale in @[ @1, @2 ]) {
        LightmorphLayer *root = [LightmorphLayer new];
        root.frame = CGRectMake(0, 0, 128, 64);
        root.content = [[LightmorphQuadrantContent alloc] initWithPixelSize:root.bounds.size
                                                             topLeft:LightmorphRed
                                                            topRight:LightmorphGreen
                                                          bottomLeft:LightmorphRed
                                                         bottomRight:LightmorphGreen];
        // The source is scaled by its superlayer; the matched replay takes that scale as its own transform.
        LightmorphLayer *group = [LightmorphLayer new];
        group.anchorPoint = CGPointZero;
        group.frame = CGRectMake(48, 16, 32, 32);
        group.transform = CATransform3DMakeScale(2, .5, 1);
        LightmorphLayer *source = [LightmorphLayer new];
        source.frame = group.bounds;
        LightmorphBackdropLayer *backdrop = [LightmorphBackdropLayer new];
        backdrop.frame = source.bounds;
        LightmorphMultiplyColorFilter *multiply = [LightmorphMultiplyColorFilter new];
        multiply.color = LightmorphColorMake(.5, .5, .5, 1);
        backdrop.filters = @[ multiply ];
        [source addSublayer:backdrop];
        [group addSublayer:source];
        [root addSublayer:group];
        [root addSublayer:reparentingPortal(source, CGRectMake(0, 0, 32, 32))];
        LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:scale.doubleValue];
        const NSUInteger factor = scale.unsignedIntegerValue;
        [h render];
        LightmorphAssertPixel(h.output, 56 * factor, 24 * factor, simd_make_float4(.5, 0, 0, 1), .01);
        LightmorphAssertPixel(h.output, 100 * factor, 24 * factor, simd_make_float4(0, .5, 0, 1), .01);
        LightmorphAssertPixel(h.output, 100 * factor, 40 * factor, LightmorphGreen, .01);
    }
}

- (void)testMatchedTransformedReplayOfAHiddenSourceBackdropDraws {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 128, 64);
    root.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:root.bounds.size color:LightmorphRed];
    LightmorphBackdropLayer *source = [LightmorphBackdropLayer new];
    source.frame = CGRectMake(48, 16, 32, 32);
    LightmorphMultiplyColorFilter *multiply = [LightmorphMultiplyColorFilter new];
    multiply.color = LightmorphColorMake(.5, .5, .5, 1);
    source.filters = @[ multiply ];
    [root addSublayer:source];
    // The portal's superlayer scales, so the matched replay of the backdrop carries the inverse scale.
    LightmorphLayer *host = [LightmorphLayer new];
    host.anchorPoint = CGPointZero;
    host.frame = CGRectMake(0, 0, 64, 32);
    host.transform = CATransform3DMakeScale(2, 2, 1);
    [host addSublayer:reparentingPortal(source, CGRectMake(0, 0, 32, 32))];
    [root addSublayer:host];
    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    [h render];
    LightmorphAssertPixel(h.output, 64, 32, simd_make_float4(.5, 0, 0, 1), .01);
    LightmorphAssertPixel(h.output, 8, 8, LightmorphRed, .01);
}

- (void)testMatchedTransformedReplayJoinsItsBackdropGroup {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 128, 64);
    root.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:root.bounds.size color:LightmorphRed];
    // A material held in place out of drawing, replayed locally and by a lift portal that matches it.
    LightmorphLayer *material = [LightmorphLayer new];
    material.anchorPoint = CGPointZero;
    material.frame = CGRectMake(48, 16, 32, 32);
    material.transform = CATransform3DMakeScale(1.25, 1.25, 1);
    LightmorphLayer *holder = [LightmorphLayer new];
    holder.compositesInParent = NO;
    LightmorphLayer *wrapper = [LightmorphLayer new];
    wrapper.frame = CGRectMake(0, 0, 32, 32);
    LightmorphBackdropLayer *resting = [LightmorphBackdropLayer new];
    resting.frame = wrapper.bounds;
    resting.groupName = @"resting";
    LightmorphMultiplyColorFilter *multiply = [LightmorphMultiplyColorFilter new];
    multiply.color = LightmorphColorMake(.5, .5, .5, 1);
    resting.filters = @[ multiply ];
    [wrapper addSublayer:resting];
    [holder addSublayer:wrapper];
    [material addSublayer:holder];
    LightmorphPortalLayer *local = [LightmorphPortalLayer new];
    local.frame = wrapper.frame;
    local.sourceLayer = wrapper;
    local.allowsBackdropGroups = YES;
    local.opacity = .5;
    [material addSublayer:local];
    [root addSublayer:material];
    LightmorphPortalLayer *lift = [LightmorphPortalLayer new];
    lift.frame = CGRectMake(0, 0, 32, 32);
    lift.sourceLayer = wrapper;
    lift.matchesPosition = YES;
    lift.matchesTransform = YES;
    lift.allowsBackdropGroups = YES;
    lift.opacity = .5;
    [root addSublayer:lift];
    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:2];
    [h render];
    // Both replays read the group's one capture of the red ground: .5 + .5 × .5 over red at .5 each.
    LightmorphAssertPixel(h.output, 64 * 2, 32 * 2, simd_make_float4(.625, 0, 0, 1), .02);
}

// MARK: - Transformed backdrops

/// A 32-point backdrop multiplying by one half over a ground red on the left and green on the right.
static LightmorphLayer *transformedBackdropScene(CATransform3D transform, LightmorphBackdropLayer *__strong *backdropOut) {
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 128, 64);
    root.content = [[LightmorphQuadrantContent alloc] initWithPixelSize:root.bounds.size
                                                         topLeft:LightmorphRed
                                                        topRight:LightmorphGreen
                                                      bottomLeft:LightmorphRed
                                                     bottomRight:LightmorphGreen];
    LightmorphBackdropLayer *backdrop = [LightmorphBackdropLayer new];
    backdrop.frame = CGRectMake(48, 16, 32, 32);
    backdrop.transform = transform;
    LightmorphMultiplyColorFilter *multiply = [LightmorphMultiplyColorFilter new];
    multiply.color = LightmorphColorMake(.5, .5, .5, 1);
    backdrop.filters = @[ multiply ];
    [root addSublayer:backdrop];
    if (backdropOut) {
        *backdropOut = backdrop;
    }
    return root;
}

- (void)testRotatedBackdropFiltersWhatIsBeneathItsShape {
    LIGHTMORPH_REQUIRE_METAL();
    for (NSNumber *scale in @[ @1, @2 ]) {
        LightmorphTestHarness *h = [LightmorphTestHarness
            harnessWithLayer:transformedBackdropScene(CATransform3DMakeRotation(M_PI_4, 0, 0, 1), nil)
                 renderScale:scale.doubleValue];
        const NSUInteger f = scale.unsignedIntegerValue;
        [h render];
        // The rotated square, centred on (64, 32), reaches 22.6 points along each axis.
        LightmorphAssertPixel(h.output, 54 * f, 32 * f, simd_make_float4(.5, 0, 0, 1), .02);
        LightmorphAssertPixel(h.output, 74 * f, 32 * f, simd_make_float4(0, .5, 0, 1), .02);
        LightmorphAssertPixel(h.output, 60 * f, 14 * f, simd_make_float4(.5, 0, 0, 1), .02);
        // Inside its bounding box but outside the diamond, the ground is untouched.
        LightmorphAssertPixel(h.output, 50 * f, 18 * f, LightmorphRed, .02);
        LightmorphAssertPixel(h.output, 78 * f, 46 * f, LightmorphGreen, .02);
    }
}

- (void)testScaledBackdropFiltersWhatIsBeneathItsShape {
    LIGHTMORPH_REQUIRE_METAL();
    for (NSNumber *scale in @[ @1, @2 ]) {
        LightmorphTestHarness *h =
            [LightmorphTestHarness harnessWithLayer:transformedBackdropScene(CATransform3DMakeScale(2, .5, 1), nil)
                                 renderScale:scale.doubleValue];
        const NSUInteger f = scale.unsignedIntegerValue;
        [h render];
        // Scaled about its centre (64, 32): 64 points wide, 16 tall.
        LightmorphAssertPixel(h.output, 34 * f, 32 * f, simd_make_float4(.5, 0, 0, 1), .02);
        LightmorphAssertPixel(h.output, 94 * f, 32 * f, simd_make_float4(0, .5, 0, 1), .02);
        LightmorphAssertPixel(h.output, 60 * f, 20 * f, LightmorphRed, .02);
        LightmorphAssertPixel(h.output, 28 * f, 32 * f, LightmorphRed, .02);
    }
}

/// A lens-like material: a glass backdrop with its distance-field shape and dispersion, and a
/// backdrop-aware vibrant row over it.
static LightmorphLayer *lensMaterial(LightmorphLayer *selectedRow) {
    LightmorphLayer *material = [LightmorphLayer new];
    material.frame = CGRectMake(0, 0, 64, 128);
    LightmorphBackdropLayer *glassLayer = [LightmorphBackdropLayer new];
    glassLayer.frame = material.bounds;
    LightmorphSDFLayer *shape = [LightmorphSDFLayer new];
    shape.frame = glassLayer.bounds;
    shape.effect = [LightmorphSDFOutputEffect new];
    [shape addSublayer:LightmorphMakeSDFElement(CGRectMake(8, 8, 48, 112), 0, LightmorphCornerCurveCircular)];
    shape.compositesInParent = NO;
    [glassLayer addSublayer:shape];
    LightmorphGlassForegroundFilter *glass = [LightmorphGlassForegroundFilter new];
    glass.shape = shape;
    glass.refractionAmount = 0;
    glass.aberrationHeight = 0;
    glass.edgeEnd = 0;
    glass.edgeOpacityStart = 1;
    glass.edgeOpacityEnd = 0;
    glass.aberrationAmount = 18;
    glass.aberrationAngle = M_PI_2;
    glass.aberrationOffset = 40;
    glass.edgeStart = -28;
    glassLayer.filters = @[ [LightmorphIdentityFilter new], glass ];
    [material addSublayer:glassLayer];
    LightmorphLayer *row = [LightmorphLayer new];
    row.frame = CGRectMake(16, 48, 32, 32);
    LightmorphVibrantColorMatrixFilter *vibrant = [LightmorphVibrantColorMatrixFilter new];
    LightmorphColorMatrix matrix = LightmorphColorMatrixIdentity;
    matrix.m11 = .5;
    vibrant.colorMatrix = matrix;
    vibrant.backdropAware = YES;
    row.filters = @[ vibrant ];
    [row addSublayer:solidPortalTestLayer(row.bounds, LightmorphWhite)];
    [material addSublayer:row];
    // The selected row, a backdrop elsewhere in the scene, replayed where it is: inside a transformed
    // replay of the material, its matched replay carries the inverse transform.
    LightmorphPortalLayer *content = [LightmorphPortalLayer new];
    content.frame = material.bounds;
    content.sourceLayer = selectedRow;
    content.hidesSourceLayer = YES;
    content.matchesOpacity = YES;
    content.matchesPosition = YES;
    content.matchesTransform = YES;
    [material addSublayer:content];
    return material;
}

static LightmorphBackdropLayer *selectedRow(void) {
    LightmorphBackdropLayer *row = [LightmorphBackdropLayer new];
    row.frame = CGRectMake(88, 84, 16, 8);
    LightmorphMultiplyColorFilter *multiply = [LightmorphMultiplyColorFilter new];
    multiply.color = LightmorphColorMake(.5, .5, .5, 1);
    row.filters = @[ multiply ];
    return row;
}

static LightmorphLayer *lensRoot(void) {
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 160, 128);
    root.content = [[LightmorphQuadrantContent alloc] initWithPixelSize:root.bounds.size
                                                         topLeft:simd_make_float4(0, 0, 0, 1)
                                                        topRight:LightmorphWhite
                                                      bottomLeft:LightmorphRed
                                                     bottomRight:LightmorphBlue];
    return root;
}

// The lift portal of a lens: a matched replay whose transform comes from the material's superlayer
// draws what a transformed portal of the same material draws.
- (void)testMatchedTransformedReplayOfALensMaterialDrawsAsATransformedPortal {
    LIGHTMORPH_REQUIRE_METAL();
    const CATransform3D scale = CATransform3DMakeScale(1.5, .75, 1);
    // The reference: the material replayed by a portal carrying the transform.
    LightmorphLayer *reference = lensRoot();
    LightmorphBackdropLayer *referenceRow = selectedRow();
    [reference addSublayer:referenceRow];
    LightmorphLayer *referenceMaterial = lensMaterial(referenceRow);
    LightmorphPortalLayer *transformed = [LightmorphPortalLayer new];
    transformed.anchorPoint = CGPointZero;
    transformed.frame = CGRectMake(16, 16, 64, 128);
    alignReplayToOrigin(transformed);
    transformed.transform = scale;
    transformed.sourceLayer = referenceMaterial;
    [reference addSublayer:transformed];
    // The lens: the material in place under a transformed superlayer, kept out of drawing, and
    // matched by a portal at the root.
    LightmorphLayer *lens = lensRoot();
    LightmorphBackdropLayer *row = selectedRow();
    [lens addSublayer:row];
    LightmorphLayer *group = [LightmorphLayer new];
    group.anchorPoint = CGPointZero;
    group.frame = CGRectMake(16, 16, 64, 128);
    group.transform = scale;
    group.compositesInParent = NO;
    LightmorphLayer *material = lensMaterial(row);
    [group addSublayer:material];
    [lens addSublayer:group];
    LightmorphPortalLayer *lift = [LightmorphPortalLayer new];
    lift.frame = CGRectMake(0, 0, 64, 128);
    lift.sourceLayer = material;
    lift.matchesPosition = YES;
    lift.matchesTransform = YES;
    [lens addSublayer:lift];
    LightmorphTestHarness *expected = [LightmorphTestHarness harnessWithLayer:reference renderScale:2];
    LightmorphTestHarness *actual = [LightmorphTestHarness harnessWithLayer:lens renderScale:2];
    [expected render];
    [actual render];
    size_t differing = 0;
    for (NSUInteger y = 0; y < 256; y += 2) {
        for (NSUInteger x = 0; x < 320; x += 2) {
            const simd_float4 a = [expected.output pixelAtX:x y:y];
            const simd_float4 b = [actual.output pixelAtX:x y:y];
            differing += simd_reduce_max(simd_abs(a - b)) > 2.0f / 255;
        }
    }
    XCTAssertEqual(differing, 0u);
    // And it is not black: the glass passes the ground through where it does not disperse.
    const simd_float4 inside = [actual.output pixelAtX:2 * 100 y:2 * 30];
    XCTAssertGreaterThan(inside.x + inside.y + inside.z, .5f);
    // The selected row replays inside the lens where it is, multiplying what is beneath it there.
    const simd_float4 replayed = [actual.output pixelAtX:2 * 96 y:2 * 88];
    XCTAssertLessThan(replayed.z, .75f);
}

@end
