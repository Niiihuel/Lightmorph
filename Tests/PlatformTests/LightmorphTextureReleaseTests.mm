//
//  Created by ktiays on 2026/9/23.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "PlatformTests/LightmorphTestSupport.h"
#import "Bridge/LightmorphLayerRenderer+Private.h"
#include "Metal/LayerRenderer.h"
#import "include/LightmorphBlurFilter.h"
#import "include/LightmorphVariableBlurFilter.h"
#import "include/LightmorphGlassBackgroundFilter.h"
#import "include/LightmorphColorMatrixFilter.h"
#import "include/LightmorphBackdropLayer.h"
#import "include/LightmorphPortalLayer.h"
#import "include/LightmorphSDFLayer.h"
#import "include/LightmorphLayerImageContent.h"

/// Mid-frame release of pooled textures: a texture returned to the pool while its frame is still
/// encoding may be reissued to a later pass of the same frame. These tests render the scenes that
/// exercise every release site with released textures poisoned (cleared to magenta on release)
/// and a pool budget of one byte (every idle texture evicted at frame end), and require the
/// pixels to match an unpoisoned, unbudgeted render: a read encoded after a release would show.

static LightmorphLayer *releaseSolid(CGRect frame, simd_float4 color) {
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = frame;
    layer.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:frame.size color:color];
    return layer;
}

static LightmorphBlurFilter *releaseBlur(CGFloat radius) {
    LightmorphBlurFilter *blur = [LightmorphBlurFilter new];
    blur.radius = radius;
    return blur;
}

@interface LightmorphTextureReleaseTests : XCTestCase
@end

@implementation LightmorphTextureReleaseTests

/// Every release site in one scene: glass (pyramid and fill), plain blur (padded input), a filter
/// chain with a passthrough between two blurs and one ending in a passthrough, a shadow (coverage
/// pyramid), a variable blur (two pyramids, reach), an SDF field of two united elements, a projection (mip
/// chain), a portal over a blurred backdrop and a nested portal. `mover` is animated between frames.
- (LightmorphLayer *)_sceneWithMover:(LightmorphLayer *__strong *)mover {
    CGImageRef image = LightmorphCreateTestImage(256, 192, LightmorphTestImageGradient);
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 256, 192);
    root.content = [[LightmorphLayerImageContent alloc] initWithCGImage:image];
    CGImageRelease(image);

    // Glass over a rounded rectangle, with blur and blur fill so both pyramids are built.
    LightmorphSDFLayer *shape = [LightmorphSDFLayer new];
    shape.frame = root.frame;
    shape.effect = [LightmorphSDFOutputEffect new];
    [shape addSublayer:LightmorphMakeSDFElement(CGRectMake(16, 16, 96, 64), 12, LightmorphCornerCurveCircular)];
    [root addSublayer:shape];
    LightmorphBackdropLayer *glassBackdrop = [LightmorphBackdropLayer new];
    glassBackdrop.frame = CGRectMake(8, 8, 112, 80);
    LightmorphGlassBackgroundFilter *glass = [LightmorphGlassBackgroundFilter new];
    glass.shape = shape;
    LightmorphGlassBlur blur = glass.blur;
    blur.radius = 6;
    blur.widths = LightmorphGlassBlurDefault().widths;
    glass.blur = blur;
    LightmorphGlassBlurFill fill = glass.blurFill;
    fill.radius = 10;
    fill.normalOpacity = 0.5;
    glass.blurFill = fill;
    glassBackdrop.filters = @[glass];
    [root addSublayer:glassBackdrop];

    // A chain with a passthrough between two blurs, and one ending in a passthrough.
    LightmorphLayer *chain = [LightmorphLayer new];
    chain.frame = CGRectMake(130, 10, 60, 50);
    chain.filters = @[releaseBlur(2), [LightmorphIdentityFilter new], releaseBlur(3)];
    [chain addSublayer:releaseSolid(CGRectMake(6, 6, 30, 30), LightmorphRed)];
    [root addSublayer:chain];
    LightmorphLayer *trailing = [LightmorphLayer new];
    trailing.frame = CGRectMake(196, 10, 50, 50);
    trailing.filters = @[releaseBlur(2), [LightmorphIdentityFilter new]];
    [trailing addSublayer:releaseSolid(CGRectMake(4, 4, 30, 30), LightmorphBlue)];
    [root addSublayer:trailing];

    // Shadow and variable blur.
    LightmorphLayer *shadowed = releaseSolid(CGRectMake(20, 110, 40, 30), LightmorphRed);
    shadowed.shadowRadius = 6;
    shadowed.shadowOffset = CGSizeMake(3, 4);
    shadowed.shadowOpacity = 0.8;
    [root addSublayer:shadowed];
    LightmorphLayer *mask = releaseSolid(CGRectMake(0, 0, 60, 40), simd_make_float4(0, 0, 0, 1));
    mask.compositesInParent = NO;
    LightmorphBackdropLayer *variable = [LightmorphBackdropLayer new];
    variable.frame = CGRectMake(80, 100, 60, 40);
    [variable addSublayer:mask];
    LightmorphVariableBlurFilter *variableBlur = [LightmorphVariableBlurFilter new];
    variableBlur.radius = 5;
    variableBlur.mask = mask;
    variable.filters = @[variableBlur];
    [root addSublayer:variable];

    // A merged field visualised through glass on the right.
    LightmorphSDFLayer *merged = [LightmorphSDFLayer new];
    merged.frame = root.frame;
    merged.smoothness = 4;
    merged.effect = [LightmorphSDFOutputEffect new];
    for (CGPoint center : {CGPointMake(180, 130), CGPointMake(200, 140)}) {
        [merged addSublayer:LightmorphMakeSDFCircle(center, 14)];
    }
    [root addSublayer:merged];
    LightmorphBackdropLayer *mergedGlass = [LightmorphBackdropLayer new];
    mergedGlass.frame = CGRectMake(150, 100, 90, 70);
    LightmorphGlassBackgroundFilter *mergedFilter = [LightmorphGlassBackgroundFilter new];
    mergedFilter.shape = merged;
    mergedGlass.filters = @[mergedFilter];
    [root addSublayer:mergedGlass];

    // A rotated (projected) layer, a portal over a blurred backdrop and a nested portal.
    LightmorphLayer *projected = releaseSolid(CGRectMake(60, 150, 40, 24), LightmorphBlue);
    projected.transform = CATransform3DMakeRotation(0.4, 0, 0, 1);
    [root addSublayer:projected];
    LightmorphLayer *portalSource = [LightmorphLayer new];
    portalSource.frame = CGRectMake(0, 0, 40, 30);
    LightmorphBackdropLayer *sourceBackdrop = [LightmorphBackdropLayer new];
    sourceBackdrop.frame = CGRectMake(0, 0, 40, 30);
    sourceBackdrop.filters = @[releaseBlur(3)];
    [portalSource addSublayer:sourceBackdrop];
    [portalSource addSublayer:releaseSolid(CGRectMake(10, 8, 12, 12), LightmorphRed)];
    LightmorphPortalLayer *portal = [LightmorphPortalLayer new];
    portal.frame = CGRectMake(120, 150, 40, 30);
    portal.sourceLayer = portalSource;
    [root addSublayer:portal];
    LightmorphPortalLayer *nested = [LightmorphPortalLayer new];
    nested.frame = CGRectMake(200, 60, 40, 30);
    nested.sourceLayer = portal;
    [root addSublayer:nested];

    *mover = chain;
    return root;
}

- (void)testPoisonedReleasesKeepPixelsIdentical {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *mover = nil;
    LightmorphLayer *root = [self _sceneWithMover:&mover];
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:2];
    harness.output.pixelFormat = MTLPixelFormatRGBA16Unorm;
    [harness.renderer _setRecordsFrameMetrics:YES];
    [harness.renderer _setRasterCacheEnabled:NO];
    const CGPoint rest = mover.position;
    NSMutableArray<NSData *> *references = [NSMutableArray array];
    for (int frame = 0; frame < 3; ++frame) {
        mover.position = CGPointMake(rest.x + frame, rest.y + frame);
        [harness render];
        [references addObject:[[harness.output readback] copy]];
    }
    // Eight filter applications; the shadow is a layer shadow, drawn without one.
    XCTAssertGreaterThanOrEqual([harness.renderer _lastFrameMetrics].filterApplications, 8u, @"the scene exercises the filters");

    [harness.renderer _setPoisonsReleasedTextures:YES];
    [harness.renderer _setTexturePoolBudget:1];
    for (int pass = 0; pass < 2; ++pass) {
        for (int frame = 0; frame < 3; ++frame) {
            mover.position = CGPointMake(rest.x + frame, rest.y + frame);
            [harness render];
            XCTAssertEqualObjects(references[frame], [harness.output readback], @"pass %d frame %d", pass, frame);
        }
    }
    // The raster cache path too: cached results are removed from the pool, never released into it.
    [harness.renderer _setRasterCacheEnabled:YES];
    for (int frame = 0; frame < 3; ++frame) {
        mover.position = CGPointMake(rest.x + frame, rest.y + frame);
        [harness render];
        [harness render];
        XCTAssertEqualObjects(references[frame], [harness.output readback], @"cached frame %d", frame);
    }
}

/// A chain releases each intermediate once the next filter replaced it: the peak in use does not
/// grow with the chain's length, and passthroughs hold nothing extra. The stages after the blur
/// are color matrices, which do not grow the raster, so every chain uses the same texture sizes.
- (void)testChainPeakDoesNotGrowWithLength {
    LIGHTMORPH_REQUIRE_METAL();
    const auto dim = ^LightmorphColorMatrixFilter *{
        LightmorphColorMatrixFilter *filter = [LightmorphColorMatrixFilter new];
        LightmorphColorMatrix matrix = {.m11 = 0.9, .m22 = 0.9, .m33 = 0.9, .m44 = 1};
        filter.colorMatrix = matrix;
        return filter;
    };
    const auto peakForFilters = ^uint64_t(NSArray<id<LightmorphFilter>> *filters) {
        LightmorphLayer *root = releaseSolid(CGRectMake(0, 0, 128, 96), LightmorphWhite);
        LightmorphLayer *group = [LightmorphLayer new];
        group.frame = CGRectMake(8, 8, 64, 64);
        group.filters = filters;
        [group addSublayer:releaseSolid(CGRectMake(4, 4, 40, 40), LightmorphRed)];
        [root addSublayer:group];
        LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:2];
        [harness.renderer _setRecordsFrameMetrics:YES];
        [harness.renderer _setRasterCacheEnabled:NO];
        [harness render];
        [harness render];
        return [harness.renderer _lastFrameMetrics].poolPeakInUseBytes;
    };
    const uint64_t two = peakForFilters(@[releaseBlur(2), dim(), dim()]);
    const uint64_t five = peakForFilters(@[releaseBlur(2), dim(), dim(), dim(), dim(), dim()]);
    XCTAssertGreaterThan(two, 0u);
    XCTAssertEqual(five, two, @"intermediates are returned as the chain advances");
    const uint64_t passthroughs = peakForFilters(@[releaseBlur(2), [LightmorphIdentityFilter new], dim(), [LightmorphIdentityFilter new], dim(), [LightmorphIdentityFilter new]]);
    XCTAssertEqual(passthroughs, two, @"passthroughs hold nothing and release nothing early");
}

/// A static projection allocates nothing after its first frame: the mip chain comes from the pool.
- (void)testStaticProjectionAllocatesNothingOnLaterFrames {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = releaseSolid(CGRectMake(0, 0, 128, 96), LightmorphWhite);
    LightmorphLayer *projected = releaseSolid(CGRectMake(30, 30, 40, 24), LightmorphBlue);
    projected.transform = CATransform3DMakeRotation(0.3, 0, 0, 1);
    [root addSublayer:projected];
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:2];
    [harness.renderer _setRecordsFrameMetrics:YES];
    [harness.renderer _setRasterCacheEnabled:NO];
    [harness render];
    NSData *first = [[harness.output readback] copy];
    [harness render];
    const auto metrics = [harness.renderer _lastFrameMetrics];
    XCTAssertGreaterThan(metrics.projectionPasses, 0u);
    XCTAssertEqual(metrics.textureAllocations, 0u, @"no out-of-pool textures");
    XCTAssertEqual(metrics.poolAllocations, 0u, @"the mip chain is reissued from the pool");
    XCTAssertEqualObjects(first, [harness.output readback]);
}

@end
