//
//  Created by ktiays on 2026/9/20.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "PlatformTests/LightmorphTestSupport.h"
#import "Bridge/LightmorphLayer+Private.h"
#import "Bridge/LightmorphLayerRenderer+Private.h"
#import "include/LightmorphSDFLayer.h"
#import "include/LightmorphBackdropLayer.h"
#import "include/LightmorphColorMatrixFilter.h"
#include <cmath>
#include <algorithm>
#include <vector>

static LightmorphLayer *cornerSolid(CGRect frame) {
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = frame;
    layer.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:frame.size color:simd_make_float4(1, 1, 1, 1)];
    return layer;
}

@interface LightmorphContinuousCornerTests : XCTestCase
@end

@implementation LightmorphContinuousCornerTests

- (void)testDefaultsValidationAndInvalidation {
    LightmorphLayer *layer = [LightmorphLayer new];
    XCTAssertEqual(layer.cornerCurve, LightmorphCornerCurveContinuous);
    XCTAssertEqual(layer.cornerRadius, 0);
    auto core = [layer _cppLayer];
    const auto initial = core->rasterRevision();
    layer.cornerCurve = LightmorphCornerCurveContinuous;
    layer.cornerRadius = 0;
    XCTAssertEqual(core->rasterRevision(), initial);
    layer.cornerRadius = 16;
    XCTAssertGreaterThan(core->rasterRevision(), initial);
    const auto changed = core->rasterRevision();
    layer.cornerCurve = LightmorphCornerCurveCircular;
    XCTAssertGreaterThan(core->rasterRevision(), changed);
    XCTAssertThrowsSpecificNamed(layer.cornerRadius = NAN, NSException, NSInvalidArgumentException);
    XCTAssertThrowsSpecificNamed(layer.cornerRadius = -1, NSException, NSInvalidArgumentException);
    XCTAssertEqual(layer.cornerRadius, 16);
    layer.cornerRadii = LightmorphCornerRadiiMake(0, 12, 28, 44);
    XCTAssertTrue(std::isnan(layer.cornerRadius));
    XCTAssertEqual(core->cornerRadii().bottomRight, 28);
    XCTAssertThrowsSpecificNamed(layer.cornerRadii = LightmorphCornerRadiiMake(1, 2, NAN, 4), NSException, NSInvalidArgumentException);
    XCTAssertEqual(layer.cornerRadii.topLeft, 0);
    XCTAssertEqual(layer.cornerRadii.topRight, 44);
    core->setCornerRadii({4, 8, 16, 32});
    XCTAssertEqual(layer.cornerRadii.bottomLeft, 8);
    XCTAssertEqual(layer.cornerRadii.topRight, 32);
    layer.cornerRadius = 7;
    XCTAssertEqual(layer.cornerRadius, 7);
    XCTAssertEqual(layer.cornerRadii.bottomRight, 7);
    XCTAssertEqual(layer.cornerRadii.topRight, 7);
}

- (void)testLayerContourSwitchAndZeroRadiusWithoutExtraPasses {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *layer = cornerSolid(CGRectMake(0, 0, 100, 100));
    layer.cornerRadius = 24;
    layer.clipToBounds = YES;
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:layer renderScale:2];
    [harness.renderer _setRecordsFrameMetrics:YES];
    [harness render];
    XCTAssertLessThan([harness.output pixelAtX:0 y:0].w, .01f);
    XCTAssertGreaterThan([harness.output pixelAtX:100 y:100].w, .99f);
    NSData *continuous = [[harness.output readback] copy];
    auto first = [harness.renderer _lastFrameMetrics];
    layer.cornerCurve = LightmorphCornerCurveCircular;
    [harness render];
    XCTAssertNotEqualObjects(continuous, [harness.output readback]);
    auto second = [harness.renderer _lastFrameMetrics];
    XCTAssertEqual(first.compositePasses, second.compositePasses);
    // Content alone carries the rounded shape itself, so neither curve takes the MaskCorners bracket or a
    // surface; the content is one entry in its rounded clip. The circular clip's composite may split into
    // pieces, so the draw counts are not compared.
    XCTAssertEqual(first.cornerMasks, 0u);
    XCTAssertEqual(second.cornerMasks, 0u);
    XCTAssertEqual(first.offscreenGroups, 0u);
    XCTAssertEqual(second.offscreenGroups, 0u);
    XCTAssertEqual(second.atlasRasterAttempts, 0u);
    layer.cornerRadius = 0;
    [harness render];
    XCTAssertGreaterThan([harness.output pixelAtX:0 y:0].w, .99f);
}

- (void)testIndependentCornersMatchUniformReferencesAndInvalidateCachedGroups {
    LIGHTMORPH_REQUIRE_METAL();
    const CGFloat radii[4] = {0, 12, 28, 44};
    for (LightmorphCornerCurve curve : {LightmorphCornerCurveCircular, LightmorphCornerCurveContinuous}) {
        LightmorphLayer *layer = cornerSolid(CGRectMake(0, 0, 100, 100));
        layer.clipToBounds = YES;
        layer.cornerCurve = curve;
        layer.cornerRadii = LightmorphCornerRadiiMake(radii[0], radii[1], radii[2], radii[3]);
        // An isolated group cached across renders: re-applying identical radii preserves the cached output.
        layer.isolatesCompositing = YES;
        LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:layer renderScale:2];
        [harness render];
        NSData *mixed = [[harness.output readback] copy];
        layer.cornerRadii = LightmorphCornerRadiiMake(0, 12, 28, 44);
        [harness render];
        [harness render];
        [harness render];
        XCTAssertEqualObjects(mixed, [harness.output readback]);
        layer.cornerRadii = LightmorphCornerRadiiMakeUniform(0);
        [harness render];
        XCTAssertGreaterThan([harness.output pixelAtX:199 y:0].w, .99f);
        XCTAssertNotEqualObjects(mixed, [harness.output readback]);
    }
}

- (void)testOverlappingChildrenReceiveOneParentEdgeCoverage {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *parent = [LightmorphLayer new];
    parent.frame = CGRectMake(0, 0, 100, 100);
    parent.clipToBounds = YES;
    parent.cornerRadius = 24;
    [parent addSublayer:cornerSolid(parent.bounds)];
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:parent renderScale:2];
    [harness render];
    NSData *single = [[harness.output readback] copy];
    [parent addSublayer:cornerSolid(parent.bounds)];
    [harness render];
    NSData *overlapping = [harness.output readback];
    const auto *a = static_cast<const uint8_t *>(single.bytes);
    const auto *b = static_cast<const uint8_t *>(overlapping.bytes);
    int maximum = 0;
    for (NSUInteger index = 0; index < single.length; ++index) {
        maximum = std::max(maximum, std::abs(int(a[index]) - int(b[index])));
    }
    XCTAssertLessThanOrEqual(maximum, 1);
}

// Continuous and circular corner clips, independent radii, nested clips and a displaced bounds
// origin: omitted clips and split quads write the bytes of the general composite.
- (void)testCornerClipOmissionIsByteIdenticalToTheGeneralComposite {
    LIGHTMORPH_REQUIRE_METAL();
    for (LightmorphCornerCurve curve : {LightmorphCornerCurveContinuous, LightmorphCornerCurveCircular}) {
        LightmorphLayer *root = [LightmorphLayer new];
        root.frame = CGRectMake(0, 0, 160, 160);
        LightmorphLayer *parent = [LightmorphLayer new];
        parent.frame = CGRectMake(5.5, 7.25, 150, 145);
        parent.bounds = CGRectMake(17, 23, 150, 145);
        parent.cornerRadii = LightmorphCornerRadiiMake(30, 0, 16, 40);
        parent.cornerCurve = curve;
        parent.clipToBounds = YES;
        [parent addSublayer:cornerSolid(CGRectMake(12.25, 20.5, 160, 150))];
        LightmorphLayer *child = cornerSolid(CGRectMake(40.3, 50.6, 110, 100));
        // A continuous corner's curved extent is about 1.53 times its radius; keep an interior
        // large enough to split.
        child.cornerRadius = curve == LightmorphCornerCurveContinuous ? 12 : 20;
        child.cornerCurve = curve;
        child.clipToBounds = YES;
        LightmorphLayer *grandchild = [LightmorphLayer new];
        grandchild.frame = CGRectMake(-4, -4, 118, 108);
        grandchild.content = [[LightmorphQuadrantContent alloc] initWithPixelSize:CGSizeMake(236, 216)
                                                                   topLeft:LightmorphRed topRight:LightmorphGreen
                                                                bottomLeft:LightmorphBlue bottomRight:LightmorphWhite];
        [child addSublayer:grandchild];
        [parent addSublayer:child];
        [root addSublayer:parent];
        for (NSNumber *format in @[@(MTLPixelFormatBGRA8Unorm), @(MTLPixelFormatRGBA16Float)]) {
            for (NSNumber *scale in @[@1, @2, @3]) {
                uint64_t omitted = 0;
                const auto raw = LightmorphCompareCompositeVariants(root, scale.doubleValue,
                    (MTLPixelFormat)format.unsignedIntegerValue, &omitted);
                XCTAssertTrue(raw.equal(), @"curve %ld format %@ scale %@: %zu differing pixels, first at (%zu, %zu)",
                    (long)curve, format, scale, raw.differingPixels, raw.firstX, raw.firstY);
                if (scale.doubleValue >= 2) {
                    XCTAssertGreaterThan(omitted, 0u, @"curve %ld scale %@", (long)curve, scale);
                }
            }
        }
    }
}

- (void)testDeferredBackdropRespectsParentAndOwnCorners {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = cornerSolid(CGRectMake(0, 0, 100, 100));
    LightmorphLayer *parent = [LightmorphLayer new];
    parent.frame = root.bounds;
    parent.cornerRadii = LightmorphCornerRadiiMake(30, 0, 16, 40);
    parent.clipToBounds = YES;
    LightmorphBackdropLayer *backdrop = [LightmorphBackdropLayer new];
    backdrop.frame = parent.bounds;
    backdrop.cornerRadius = 20;
    backdrop.clipToBounds = YES;
    LightmorphColorMatrixFilter *filter = [LightmorphColorMatrixFilter new];
    LightmorphColorMatrix matrix = LightmorphColorMatrixIdentity;
    matrix.m11 = 0;
    matrix.m33 = 0;
    filter.colorMatrix = matrix;
    backdrop.filters = @[filter];
    [parent addSublayer:backdrop];
    [root addSublayer:parent];
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:2];
    [harness render];
    LightmorphAssertPixel(harness.output, 0, 0, simd_make_float4(1, 1, 1, 1), .01);
    LightmorphAssertPixel(harness.output, 100, 100, simd_make_float4(0, 1, 0, 1), .01);
}

- (void)testNestedClipsBoundsOriginProjectionAndCache {
    LIGHTMORPH_REQUIRE_METAL();
    for (BOOL projected : {NO, YES}) {
        LightmorphLayer *root = [LightmorphLayer new];
        root.frame = CGRectMake(0, 0, 120, 120);
        LightmorphLayer *parent = [LightmorphLayer new];
        parent.frame = CGRectMake(10, 10, 100, 100);
        parent.bounds = CGRectMake(17, 23, 100, 100);
        parent.cornerRadii = LightmorphCornerRadiiMake(30, 0, 16, 40);
        parent.clipToBounds = YES;
        LightmorphLayer *child = cornerSolid(CGRectMake(17, 23, 100, 100));
        child.cornerRadius = 20;
        child.clipToBounds = YES;
        if (projected) {
            parent.transform = CATransform3DMakeRotation(.08, 0, 0, 1);
        }
        [parent addSublayer:child];
        [root addSublayer:parent];
        LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:2];
        [harness.renderer _setRecordsFrameMetrics:YES];
        [harness render];
        XCTAssertLessThan([harness.output pixelAtX:21 y:21].w, .05f);
        XCTAssertGreaterThan([harness.output pixelAtX:120 y:120].w, .99f);
        NSData *first = [[harness.output readback] copy];
        [harness render];
        XCTAssertEqualObjects(first, [harness.output readback]);
        parent.isolatesCompositing = YES;
        [harness render];
        XCTAssertLessThan([harness.output pixelAtX:21 y:21].w, .05f);
        first = [[harness.output readback] copy];
        [harness render];
        XCTAssertEqualObjects(first, [harness.output readback]);
        [harness render];
        XCTAssertGreaterThan([harness.renderer _lastFrameMetrics].rasterCacheHits, 0u);
        XCTAssertEqualObjects(first, [harness.output readback]);
    }
}

- (void)testCornerPerformance {
    LIGHTMORPH_REQUIRE_METAL();
    if (!getenv("LIGHTMORPH_BENCHMARK_CORNERS")) {
        XCTSkip(@"Enable LIGHTMORPH_BENCHMARK_CORNERS for release GPU measurements.");
    }
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 1024, 1024);
    NSMutableArray<LightmorphLayer *> *layers = [NSMutableArray array];
    id<LightmorphLayerContent> content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(64, 64) color:simd_make_float4(1, 1, 1, 1)];
    for (NSUInteger index = 0; index < 256; ++index) {
        LightmorphLayer *layer = [LightmorphLayer new];
        layer.frame = CGRectMake((index % 16) * 64, (index / 16) * 64, 60, 60);
        layer.content = content;
        layer.clipToBounds = YES;
        layer.cornerRadius = 16;
        [root addSublayer:layer];
        [layers addObject:layer];
    }
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:2];
    [harness.renderer _setRecordsFrameMetrics:YES];
    std::vector<double> samples[2];
    for (int sample = 0; sample < 600; ++sample) {
        for (int curve = 0; curve < 2; ++curve) {
            for (LightmorphLayer *layer in layers) {
                layer.cornerCurve = curve ? LightmorphCornerCurveContinuous : LightmorphCornerCurveCircular;
            }
            [harness render];
            auto metrics = [harness.renderer _lastFrameMetrics];
            XCTAssertEqual(metrics.offscreenGroups, 0u);
            XCTAssertEqual(metrics.compositePasses, 1u);
            if (sample >= 100 && metrics.gpuTimeAvailable) {
                samples[curve].push_back(metrics.gpuMS);
            }
        }
    }
    for (int curve = 0; curve < 2; ++curve) {
        auto &values = samples[curve];
        std::sort(values.begin(), values.end());
        XCTAssertFalse(values.empty());
        if (!values.empty()) {
            NSLog(@"CORNER_GPU device=%@ curve=%s median_ms=%.6f p95_ms=%.6f samples=%zu", harness.device.name,
                curve ? "continuous" : "circular", values[values.size() / 2], values[values.size() * 95 / 100], values.size());
        }
    }
}
@end
