//
//  Created by ktiays on 2026/9/19.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "PlatformTests/LightmorphTestSupport.h"
#import "include/LightmorphGlassForegroundFilter.h"
#import "include/LightmorphBackdropLayer.h"
#import "include/LightmorphColorMatrixFilter.h"
#import "Bridge/LightmorphLayerRenderer+Private.h"
#include <cmath>

@interface LightmorphGlassForegroundTests : XCTestCase
@end

@implementation LightmorphGlassForegroundTests

static LightmorphSDFLayer *foregroundShape(void) {
    LightmorphSDFLayer *shape = [LightmorphSDFLayer new];
    shape.frame = CGRectMake(0, 0, 64, 128);
    shape.effect = [LightmorphSDFOutputEffect new];
    shape.compositesInParent = NO;
    [shape addSublayer:LightmorphMakeSDFElement(CGRectMake(8, 8, 48, 112), 0, LightmorphCornerCurveCircular)];
    return shape;
}

/// A foreground with every key set: no refraction and no aberration, step profiles (zero heights), and
/// the edge ramp from -14 (opacity 1) to 0 (opacity 0); the tests set what they exercise.
static LightmorphGlassForegroundFilter *foregroundFilter(LightmorphSDFLayer *shape) {
    LightmorphGlassForegroundFilter *filter = [LightmorphGlassForegroundFilter new];
    filter.shape = shape;
    filter.refractionAmount = 0;
    filter.refractionHeight = 0;
    filter.refractionOffset = 0;
    filter.refractionAngle = 0;
    filter.aberrationAmount = 0;
    filter.aberrationHeight = 0;
    filter.aberrationOffset = 0;
    filter.aberrationAngle = 0;
    filter.edgeStart = -14;
    filter.edgeEnd = 0;
    filter.edgeOpacityStart = 1;
    filter.edgeOpacityEnd = 0;
    return filter;
}

static LightmorphLayer *foregroundInput(void) {
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = CGRectMake(0, 0, 64, 128);
    const simd_float4 black = {0, 0, 0, 0.25};
    const simd_float4 white = {0.75, 0.75, 0.75, 0.75};
    layer.content = [[LightmorphQuadrantContent alloc] initWithPixelSize:layer.bounds.size
        topLeft:black topRight:white bottomLeft:black bottomRight:white];
    return layer;
}

- (void)testFiveSampleWeightsAndMeanAlphaAtMultipleScales {
    LIGHTMORPH_REQUIRE_METAL();
    for (NSNumber *scale in @[@1, @2, @3]) {
        LightmorphLayer *layer = foregroundInput();
        LightmorphSDFLayer *shape = foregroundShape();
        [layer addSublayer:shape];
        LightmorphGlassForegroundFilter *filter = foregroundFilter(shape);
        // On the left edge normal (-1, 0), angle pi/2 disperses radially (horizontally) in point space.
        // At x = 28 (4 pt left of the black/white split at x = 32), amount 10 places taps
        // {-1, -0.5} on white and {0, +0.5, +1} on black at every render scale.
        filter.aberrationAmount = 10;
        filter.aberrationOffset = 40;
        filter.aberrationAngle = M_PI_2;
        filter.edgeOpacityStart = 0;
        layer.filters = @[filter];
        LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:layer renderScale:scale.doubleValue];
        harness.output.pixelFormat = MTLPixelFormatRGBA16Float;
        LightmorphTestOutput *output = [harness render];
        const float alpha = (3 * 0.25f + 2 * 0.75f) / 5.0f;
        const simd_float4 expected = {0, alpha * 0.25f, alpha, alpha};
        const NSUInteger x = 28 * scale.unsignedIntegerValue;
        const NSUInteger y = 64 * scale.unsignedIntegerValue;
        LightmorphAssertPixel(output, x, y, expected, .003);
        NSUInteger frames = output.frameCount;
        filter.aberrationAmount = 0;
        [harness.renderer renderIfNeeded];
        XCTAssertEqual(output.frameCount, frames + 1);
        LightmorphAssertPixel(output, x, y, ((simd_float4){0, 0, 0, .25}), .003);
        filter.refractionOffset = 40;
        filter.refractionAmount = -6;
        [harness render];
        LightmorphAssertPixel(output, x, y, ((simd_float4){.75, .75, .75, .75}), .003);
        filter.refractionAmount = 0;
        filter.aberrationAmount = -10;
        [harness render];
        LightmorphAssertPixel(output, x, y, ((simd_float4){alpha, alpha * 0.25f, 0, alpha}), .003);
        // Rotating dispersion to angle 0 aligns it tangentially (parallel to the vertical split), returning black.
        filter.aberrationAngle = 0;
        [harness render];
        LightmorphAssertPixel(output, x, y, ((simd_float4){0, 0, 0, .25}), .003);
    }
}

- (void)testFalloffBoundaryAndRasterField {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *layer = foregroundInput();
    LightmorphSDFLayer *shape = foregroundShape();
    [layer addSublayer:shape];
    LightmorphGlassForegroundFilter *filter = foregroundFilter(shape);
    filter.edgeOpacityStart = 0;
    filter.aberrationAmount = 10;
    filter.aberrationAngle = M_PI_2;
    // The pixel lies 20.5 points inside the shape; test just above and below that depth cutoff.
    filter.aberrationOffset = 20.55;
    layer.filters = @[filter];
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:layer renderScale:1];
    LightmorphTestOutput *output = [harness render];
    const float alpha = (3 * .25f + 2 * .75f) / 5.0f;
    const simd_float4 dispersed = {0, alpha * 0.25f, alpha, alpha};
    LightmorphAssertPixel(output, 28, 64, dispersed, .005);
    filter.aberrationOffset = 20.45;
    [harness render];
    LightmorphAssertPixel(output, 28, 64, ((simd_float4){0, 0, 0, .25}), .005);
    filter.aberrationAmount = 0;
    filter.refractionAmount = -12;
    filter.refractionOffset = 19;
    filter.refractionHeight = 6;
    [harness render];
    LightmorphAssertPixel(output, 28, 64, ((simd_float4){.75, .75, .75, .75}), .005);
    filter.refractionHeight = 3;
    [harness render];
    LightmorphAssertPixel(output, 28, 64, ((simd_float4){0, 0, 0, .25}), .005);
    filter.refractionAmount = 0;
    filter.aberrationAmount = 10;
    filter.aberrationOffset = 40;
    // An identity filter on the shape receives its field as a surface.
    shape.filters = @[[LightmorphIdentityFilter new]];
    [harness render];
    LightmorphAssertPixel(output, 28, 64, dispersed, .005);
}

- (void)testEdgeMaskEmptyShapeAndShapeInvalidation {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = CGRectMake(0, 0, 64, 128);
    layer.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:layer.bounds.size color:LightmorphWhite];
    LightmorphSDFLayer *shape = [LightmorphSDFLayer new];
    shape.frame = CGRectMake(0, 0, 64, 128);
    shape.effect = [LightmorphSDFOutputEffect new];
    shape.compositesInParent = NO;
    LightmorphSDFElementLayer *element = LightmorphMakeSDFElement(CGRectMake(8, 8, 48, 112), 0, LightmorphCornerCurveCircular);
    [shape addSublayer:element];
    [layer addSublayer:shape];
    LightmorphGlassForegroundFilter *filter = foregroundFilter(shape);
    layer.filters = @[filter];
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:layer renderScale:1];
    LightmorphTestOutput *output = [harness render];
    LightmorphAssertPixel(output, 4, 64, LightmorphClear, .003);
    LightmorphAssertPixel(output, 28, 64, LightmorphClear, .003);
    const float edge = 1 - 6.5f / 14;
    LightmorphAssertPixel(output, 14, 64, ((simd_float4){edge, edge, edge, edge}), .005);
    filter.edgeOpacityStart = 0;
    [harness render];
    LightmorphAssertPixel(output, 28, 64, LightmorphWhite, .003);
    NSUInteger frames = output.frameCount;
    element.frame = CGRectMake(40, 8, 16, 112);
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(output.frameCount, frames + 1);
    LightmorphAssertPixel(output, 28, 64, LightmorphClear, .003);
    [element removeFromSuperlayer];
    [harness render];
    LightmorphAssertPixel(output, 48, 64, LightmorphClear, .003);
}

- (void)testBackdropSamplesEarlierContentAndPreservesInterior {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 64, 128);
    [root addSublayer:foregroundInput()];
    LightmorphBackdropLayer *backdrop = [LightmorphBackdropLayer new];
    backdrop.frame = CGRectMake(16, 0, 32, 128);
    // Clipped to the 64 x 128 point target, the capture margin makes the source surface 64 x 128.
    backdrop.marginWidth = 48;
    LightmorphSDFLayer *shape = foregroundShape();
    shape.frame = CGRectMake(-16, 0, 64, 128);
    [backdrop addSublayer:shape];
    LightmorphGlassForegroundFilter *filter = foregroundFilter(shape);
    filter.aberrationAmount = 10;
    filter.aberrationAngle = M_PI_2;
    filter.aberrationOffset = 40;
    filter.edgeStart = -28;
    LightmorphIdentityFilter *capture = [LightmorphIdentityFilter new];
    backdrop.filters = @[capture, filter];
    [root addSublayer:backdrop];
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    LightmorphTestOutput *output = [harness render];
    XCTAssertGreaterThanOrEqual(CGRectGetWidth(capture.capturedInput.frame), 52);
    simd_float4 dispersed = [output pixelAtX:28 y:64];
    XCTAssertGreaterThan(dispersed.z, dispersed.y + .02);
    XCTAssertGreaterThan(dispersed.z, dispersed.x + .02);
    filter.aberrationAmount = 0;
    [harness render];
    simd_float4 neutral = [output pixelAtX:28 y:64];
    XCTAssertEqualWithAccuracy(neutral.x, neutral.z, .003);
    // Later content remains above the foreground rather than entering its input.
    LightmorphLayer *cover = [LightmorphLayer new];
    cover.frame = CGRectMake(24, 60, 8, 8);
    cover.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:cover.bounds.size color:LightmorphGreen];
    [root addSublayer:cover];
    [harness render];
    LightmorphAssertPixel(output, 28, 64, LightmorphGreen, .003);
}

// Dispersion operates in isotropic point space regardless of source surface aspect ratio (64 x 128).
// White above y = 64 and black below; on the left edge (normal (-1, 0)), angle 0 aligns dispersion
// tangentially along (0, -1). At y = 62 (2 pt above the split), amount 5 places taps
// {-1, -0.5} on black (below y = 64) and {0, +0.5, +1} on white (above y = 64).
- (void)testVerticalDispersionIsIsotropicInPointSpace {
    LIGHTMORPH_REQUIRE_METAL();
    for (NSNumber *scale in @[@1, @2]) {
        LightmorphLayer *layer = [LightmorphLayer new];
        layer.frame = CGRectMake(0, 0, 64, 128);
        const simd_float4 white = {0.75, 0.75, 0.75, 0.75};
        const simd_float4 black = {0, 0, 0, 0.25};
        layer.content = [[LightmorphQuadrantContent alloc] initWithPixelSize:CGSizeMake(64 * scale.doubleValue, 128 * scale.doubleValue)
            topLeft:white topRight:white bottomLeft:black bottomRight:black];
        LightmorphSDFLayer *shape = foregroundShape();
        [layer addSublayer:shape];
        LightmorphGlassForegroundFilter *filter = foregroundFilter(shape);
        filter.aberrationAmount = 5;
        filter.aberrationAngle = 0;
        filter.aberrationOffset = 40;
        filter.edgeOpacityStart = 0;
        layer.filters = @[filter];
        LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:layer renderScale:scale.doubleValue];
        harness.output.pixelFormat = MTLPixelFormatRGBA16Float;
        LightmorphTestOutput *output = [harness render];
        const float alpha = (3 * .75f + 2 * .25f) / 5.0f;
        LightmorphAssertPixel(
            output,
            12 * scale.unsignedIntegerValue,
            62 * scale.unsignedIntegerValue,
            ((simd_float4){alpha, alpha * 0.75f, 0, alpha}),
            .003
        );
    }
}

// Members of a backdrop group read one source surface over the union of their rects. Because
// dispersion is projected isotropically in point space, resizing the group union leaves the
// refracted/dispersed result invariant.
- (void)testGroupUnionPreservesPointSpaceDispersion {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 128, 128);
    [root addSublayer:foregroundInput()];
    LightmorphBackdropLayer *lens = [LightmorphBackdropLayer new];
    lens.frame = CGRectMake(0, 0, 64, 128);
    lens.groupName = @"lens";
    LightmorphSDFLayer *shape = foregroundShape();
    [lens addSublayer:shape];
    LightmorphGlassForegroundFilter *filter = foregroundFilter(shape);
    filter.aberrationAmount = 10;
    filter.aberrationAngle = M_PI_2;
    filter.aberrationOffset = 40;
    filter.edgeOpacityStart = 0;
    lens.filters = @[filter];
    [root addSublayer:lens];
    LightmorphBackdropLayer *member = [LightmorphBackdropLayer new];
    member.frame = CGRectMake(60, 0, 4, 8);
    member.groupName = @"lens";
    [root addSublayer:member];
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    harness.output.pixelFormat = MTLPixelFormatRGBA16Float;
    [harness.renderer _setRecordsFrameMetrics:YES];
    const float alpha = (3 * .25f + 2 * .75f) / 5.0f;
    const simd_float4 expected = {0, alpha * 0.25f, alpha, alpha + .25f * (1 - alpha)};
    for (int frame = 0; frame < 3; ++frame) {
        [harness render];
    }
    LightmorphAssertPixel(harness.output, 28, 64, expected, .003);
    // Widening the group union to 128 x 128 points keeps the identical point-space dispersion.
    member.frame = CGRectMake(100, 0, 8, 8);
    [harness render];
    LightmorphAssertPixel(harness.output, 28, 64, expected, .003);
}

// The group's union does not depend on how the renderer splits draw lists: a member inside a
// filtered container shares the frame's capture target while producing the same dispersion.
- (void)testGroupUnionSpansDrawLists {
    LIGHTMORPH_REQUIRE_METAL();
    for (int nested = 0; nested < 2; ++nested) {
        for (int memberFirst = 0; memberFirst < 2; ++memberFirst) {
            LightmorphLayer *root = [LightmorphLayer new];
            root.frame = CGRectMake(0, 0, 128, 128);
            [root addSublayer:foregroundInput()];
            LightmorphBackdropLayer *lens = [LightmorphBackdropLayer new];
            lens.frame = CGRectMake(0, 0, 64, 128);
            lens.groupName = @"lens";
            LightmorphSDFLayer *shape = foregroundShape();
            [lens addSublayer:shape];
            LightmorphGlassForegroundFilter *filter = foregroundFilter(shape);
            filter.aberrationAmount = 10;
            filter.aberrationAngle = M_PI_2;
            filter.aberrationOffset = 40;
            filter.edgeOpacityStart = 0;
            lens.filters = @[filter];
            LightmorphBackdropLayer *member = [LightmorphBackdropLayer new];
            member.groupName = @"lens";
            LightmorphLayer *memberLayer = member;
            if (nested) {
                LightmorphLayer *container = [LightmorphLayer new];
                container.frame = CGRectMake(96, 0, 16, 16);
                LightmorphColorMatrix matrix = LightmorphColorMatrixIdentity;
                matrix.m11 = .5f;
                LightmorphColorMatrixFilter *dim = [LightmorphColorMatrixFilter new];
                dim.colorMatrix = matrix;
                container.filters = @[dim];
                member.frame = CGRectMake(4, 0, 8, 8);
                [container addSublayer:member];
                memberLayer = container;
            } else {
                member.frame = CGRectMake(100, 0, 8, 8);
            }
            if (memberFirst) {
                [root addSublayer:memberLayer];
                [root addSublayer:lens];
            } else {
                [root addSublayer:lens];
                [root addSublayer:memberLayer];
            }
            LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
            harness.output.pixelFormat = MTLPixelFormatRGBA16Float;
            [harness render];
            const float alpha = (3 * .25f + 2 * .75f) / 5.0f;
            LightmorphAssertPixel(
                harness.output,
                28,
                64,
                ((simd_float4){0, alpha * 0.25f, alpha, alpha + .25f * (1 - alpha)}),
                .003
            );
        }
    }
}

@end
