//
//  Created by ktiays on 2026/9/27.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "PlatformTests/LightmorphTestSupport.h"
#import "Bridge/LightmorphLayerRenderer+Private.h"
#import "include/LightmorphBlurFilter.h"
#import "include/LightmorphColorMatrixFilter.h"
#import "include/LightmorphPath.h"
#import "include/LightmorphShapeLayer.h"
#include "Metal/LayerRenderer.h"
#include "Rendering/Occlusion.h"

static LightmorphLayer *solid(CGRect frame, simd_float4 color) {
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = frame;
    layer.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:frame.size color:color];
    return layer;
}

static LightmorphLayer *quadrants(CGRect frame) {
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = frame;
    layer.content = [[LightmorphQuadrantContent alloc] initWithPixelSize:CGSizeMake(frame.size.width * 3, frame.size.height * 3)
                                                          topLeft:LightmorphRed
                                                         topRight:LightmorphGreen
                                                       bottomLeft:LightmorphBlue
                                                      bottomRight:simd_make_float4(0.5, 0.25, 0, 0.75)];
    return layer;
}

static LightmorphShapeLayer *filledRect(CGRect frame, simd_float4 color) {
    LightmorphShapeLayer *shape = [LightmorphShapeLayer new];
    shape.frame = frame;
    shape.path = [LightmorphPath pathWithRect:CGRectMake(0, 0, frame.size.width, frame.size.height)];
    shape.fillColor = LightmorphTestColor(color);
    return shape;
}

/// A desaturating matrix that also scales and lowers alpha.
static LightmorphColorMatrixFilter *tint(void) {
    LightmorphColorMatrix matrix = LightmorphColorMatrixIdentity;
    matrix.m11 = 0.4f;
    matrix.m12 = 0.5f;
    matrix.m13 = 0.1f;
    matrix.m21 = 0.3f;
    matrix.m22 = 0.6f;
    matrix.m23 = 0.1f;
    matrix.m25 = 0.1f;
    matrix.m33 = 0.7f;
    matrix.m35 = -0.05f;
    matrix.m44 = 0.8f;
    matrix.m45 = -0.02f;
    LightmorphColorMatrixFilter *filter = [LightmorphColorMatrixFilter new];
    filter.colorMatrix = matrix;
    return filter;
}

@interface LightmorphFilterPassTests : XCTestCase
@end

@implementation LightmorphFilterPassTests

- (LightmorphTextureReadback *)render:(LightmorphLayer *)root
                         scale:(CGFloat)scale
                        format:(MTLPixelFormat)format
                       metrics:(lightmorph::FrameMetrics *)metrics {
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:scale];
    harness.output.pixelFormat = format;
    [harness.renderer _setRecordsFrameMetrics:YES];
    [harness.renderer _setRecordsPasses:YES];
    [harness.renderer _setRasterCacheEnabled:NO];
    id<MTLTexture> texture = [harness render].texture;
    if (metrics) {
        *metrics = [harness.renderer _lastFrameMetrics];
    }
    return [[LightmorphTextureReadback alloc] initWithTexture:texture device:harness.device];
}

// Overlapping translucent children blend with each other in the group's input surface; the matrix, the chain's
// last node, draws into the destination where that surface is composited.
- (void)testOverlappingTranslucentChildrenKeepTheOffscreenPath {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = solid(CGRectMake(0, 0, 120, 100), simd_make_float4(1, 1, 1, 1));
    LightmorphLayer *group = [LightmorphLayer new];
    group.frame = CGRectMake(10, 10, 100, 80);
    LightmorphLayer *a = solid(CGRectMake(0, 0, 60, 50), simd_make_float4(1, 0, 0, 1));
    a.opacity = 0.5;
    LightmorphLayer *b = solid(CGRectMake(30, 25, 60, 50), simd_make_float4(0, 0, 1, 1));
    b.opacity = 0.5;
    [group addSublayer:a];
    [group addSublayer:b];
    group.filters = @[tint()];
    [root addSublayer:group];
    lightmorph::FrameMetrics metrics;
    [self render:root scale:2 format:MTLPixelFormatBGRA8Unorm metrics:&metrics];
    XCTAssertEqual(metrics.filterApplications, 0u);
    XCTAssertEqual(metrics.filterNodesInDestination, 1u);
}

// Filters with no effect prepare no node: a layer carrying only such filters draws the bytes it draws without
// filters, with no offscreen output; one that is offscreen for another reason runs no filter there.
- (void)testIdentityFiltersAreSkipped {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphBlurFilter *blur = [LightmorphBlurFilter new];
    blur.radius = 0;
    NSArray *identities = @[[LightmorphColorMatrixFilter new], blur];
    const auto scene = [&](NSArray *filters, float opacity) {
        LightmorphLayer *root = solid(CGRectMake(0, 0, 120, 100), simd_make_float4(0.2, 0.3, 0.4, 1));
        LightmorphLayer *group = [LightmorphLayer new];
        group.frame = CGRectMake(10.5, 10.25, 100, 80);
        group.opacity = opacity;
        [group addSublayer:quadrants(CGRectMake(0, 0, 60, 50))];
        [group addSublayer:quadrants(CGRectMake(30, 25, 60, 50))];
        group.filters = filters;
        [root addSublayer:group];
        return root;
    };
    for (const float opacity : {1.0f, 0.6f}) {
        lightmorph::FrameMetrics plain;
        lightmorph::FrameMetrics skipped;
        LightmorphTextureReadback *expected = [self render:scene(@[], opacity)
                                              scale:2
                                             format:MTLPixelFormatBGRA8Unorm
                                            metrics:&plain];
        LightmorphTextureReadback *actual = [self render:scene(identities, opacity)
                                            scale:2
                                           format:MTLPixelFormatBGRA8Unorm
                                          metrics:&skipped];
        const auto raw = lightmorph::testing::compareRaw(actual.imageView, expected.imageView);
        XCTAssertTrue(raw.equal(), @"opacity %g: %zu differing pixels, first at (%zu, %zu)", opacity, raw.differingPixels,
            raw.firstX, raw.firstY);
        XCTAssertEqual(skipped.filterApplications, 0u);
        XCTAssertEqual(skipped.passes.size(), plain.passes.size(), @"opacity %g", opacity);
    }
}

- (LightmorphTextureReadback *)render:(LightmorphLayer *)root scale:(CGFloat)scale culls:(BOOL)culls metrics:(lightmorph::FrameMetrics *)metrics {
    lightmorph::rendering::setOcclusionCullingEnabled(culls);
    LightmorphTextureReadback *readback = [self render:root
                                          scale:scale
                                         format:MTLPixelFormatBGRA8Unorm
                                        metrics:metrics];
    lightmorph::rendering::setOcclusionCullingEnabled(true);
    return readback;
}

// Entries entirely under a later opaque fill are skipped without changing a byte; a fill that is
// clipped, antialiased or translucent hides nothing.
- (void)testPixelAlignedCoincidentBackgroundsPreservePixels {
    LIGHTMORPH_REQUIRE_METAL();
    for (NSNumber *scale in @[ @1, @2, @3 ]) {
        const auto scene = [] {
            LightmorphLayer *root = quadrants(CGRectMake(0, 0, 200, 150));
            [root addSublayer:filledRect(CGRectMake(0, 0, 200, 150), simd_make_float4(0.1, 0.2, 0.3, 1))];
            return root;
        };
        lightmorph::FrameMetrics drawn;
        lightmorph::FrameMetrics culled;
        LightmorphTextureReadback *expected = [self render:scene() scale:scale.doubleValue culls:NO metrics:&drawn];
        LightmorphTextureReadback *actual = [self render:scene() scale:scale.doubleValue culls:YES metrics:&culled];
        XCTAssertTrue(lightmorph::testing::compareRaw(actual.imageView, expected.imageView).equal());
        XCTAssertGreaterThan(culled.occludedEntries, 0u);
        XCTAssertLessThan(culled.compositeInstances, drawn.compositeInstances);
    }
}

- (void)testOcclusionCullingSkipsOnlyHiddenEntries {
    LIGHTMORPH_REQUIRE_METAL();
    const auto scene = [](void (^configureCover)(LightmorphLayer *cover)) {
        LightmorphLayer *root = quadrants(CGRectMake(0, 0, 200, 150));
        [root addSublayer:quadrants(CGRectMake(30, 30, 40, 30))];
        [root addSublayer:filledRect(CGRectMake(40.5, 40.25, 20, 20), simd_make_float4(0, 0.5, 0, 0.5))];
        LightmorphLayer *cover = filledRect(CGRectMake(10.25, 10.5, 150, 110), simd_make_float4(0.1, 0.2, 0.3, 1));
        if (configureCover) {
            configureCover(cover);
        }
        [root addSublayer:cover];
        [root addSublayer:quadrants(CGRectMake(50, 50, 40, 30))];
        return root;
    };
    for (NSNumber *scale in @[@1, @2, @3]) {
        lightmorph::FrameMetrics drawn;
        lightmorph::FrameMetrics culled;
        LightmorphTextureReadback *expected = [self render:scene(nil) scale:scale.doubleValue culls:NO metrics:&drawn];
        LightmorphTextureReadback *actual = [self render:scene(nil) scale:scale.doubleValue culls:YES metrics:&culled];
        const auto raw = lightmorph::testing::compareRaw(actual.imageView, expected.imageView);
        XCTAssertTrue(raw.equal(), @"scale %@: %zu differing pixels, first at (%zu, %zu)", scale, raw.differingPixels, raw.firstX,
            raw.firstY);
        XCTAssertEqual(drawn.occludedEntries, 0u);
        XCTAssertEqual(culled.occludedEntries, 2u, @"scale %@", scale);
        XCTAssertLessThan(culled.compositeInstances, drawn.compositeInstances, @"scale %@", scale);
    }
    NSArray<void (^)(LightmorphLayer *)> *nonCovers = @[
        ^(LightmorphLayer *cover) {
            cover.opacity = 0.99;
        },
        ^(LightmorphLayer *cover) {
            cover.cornerRadius = 8;
            cover.clipToBounds = YES;
        },
        ^(LightmorphLayer *cover) {
            cover.allowsEdgeAntialiasing = YES;
        },
    ];
    for (void (^configure)(LightmorphLayer *) in nonCovers) {
        lightmorph::FrameMetrics metrics;
        [self render:scene(configure) scale:2 culls:YES metrics:&metrics];
        XCTAssertEqual(metrics.occludedEntries, 0u);
    }
}

@end
