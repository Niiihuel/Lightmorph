//
//  Created by ktiays on 2026/9/7.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

//
//  LightmorphShapeLayer: fill color and fractional coverage, stroke over fill (opaque and translucent),
//  snapshot semantics of `path`, and invalidation on bounds change.
//

#import "PlatformTests/LightmorphTestSupport.h"
#import "Bridge/LightmorphLayerRenderer+Private.h"

#import "include/LightmorphPath.h"
#import "include/LightmorphShapeLayer.h"

@interface LightmorphShapeLayerTests : XCTestCase
@end

@implementation LightmorphShapeLayerTests

- (LightmorphTestOutput *)_renderShape:(void (^)(LightmorphShapeLayer *shape))configure {
    LightmorphLayer *root = [[LightmorphLayer alloc] init];
    root.frame = CGRectMake(0, 0, 100, 100);
    LightmorphShapeLayer *shape = [[LightmorphShapeLayer alloc] init];
    shape.frame = CGRectMake(10, 10, 80, 80);
    configure(shape);
    [root addSublayer:shape];
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    return [harness render];
}

- (void)testFillColorAndFractionalCoverage {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphTestOutput *output = [self _renderShape:^(LightmorphShapeLayer *shape) {
        // Local rect (5.5, 5, 40, 40): its left edge covers half of the pixel column at x = 15.
        shape.path = [LightmorphPath pathWithRect:CGRectMake(5.5, 5, 40, 40)];
        shape.fillColor = LightmorphTestColor(simd_make_float4(1, 0, 0, 1));
    }];
    LightmorphAssertPixel(output, 30, 30, LightmorphRed, 1.0 / 255.0);
    LightmorphAssertPixel(output, 5, 5, LightmorphClear, 1.0 / 255.0);
    LightmorphAssertPixel(output, 15, 30, simd_make_float4(0.5, 0, 0, 0.5), 1.5 / 255.0);
    LightmorphAssertPixel(output, 14, 30, LightmorphClear, 1.0 / 255.0);
    LightmorphAssertPixel(output, 16, 30, LightmorphRed, 1.0 / 255.0);
}

- (void)testStrokeOverFill {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphTestOutput *opaque = [self _renderShape:^(LightmorphShapeLayer *shape) {
        shape.path = [LightmorphPath pathWithRect:CGRectMake(10, 10, 40, 40)];
        shape.fillColor = LightmorphTestColor(simd_make_float4(1, 0, 0, 1));
        shape.stroke = [[LightmorphPathStrokeStyle alloc] initWithWidth:4];
        shape.strokeColor = LightmorphTestColor(simd_make_float4(0, 1, 0, 1));
    }];
    // Stroke band [8, 12] around the rect's left edge at x = 10 (local): pixel 20 in the output.
    LightmorphAssertPixel(opaque, 20, 40, LightmorphGreen, 1.0 / 255.0);
    LightmorphAssertPixel(opaque, 19, 40, LightmorphGreen, 1.0 / 255.0);
    LightmorphAssertPixel(opaque, 22, 40, LightmorphRed, 1.0 / 255.0);
    LightmorphAssertPixel(opaque, 17, 40, LightmorphClear, 1.0 / 255.0);
    LightmorphTestOutput *translucent = [self _renderShape:^(LightmorphShapeLayer *shape) {
        shape.path = [LightmorphPath pathWithRect:CGRectMake(10, 10, 40, 40)];
        shape.fillColor = LightmorphTestColor(simd_make_float4(1, 0, 0, 1));
        shape.stroke = [[LightmorphPathStrokeStyle alloc] initWithWidth:4];
        shape.strokeColor = LightmorphTestColor(simd_make_float4(0, 1, 0, 0.5));
    }];
    // Inside the fill under the stroke: 0.5 green over red = (0.5, 0.5, 0, 1). Outside: half green.
    LightmorphAssertPixel(translucent, 21, 40, simd_make_float4(0.5, 0.5, 0, 1), 1.5 / 255.0);
    LightmorphAssertPixel(translucent, 18, 40, simd_make_float4(0, 0.5, 0, 0.5), 1.5 / 255.0);
    LightmorphTestOutput *strokeOnly = [self _renderShape:^(LightmorphShapeLayer *shape) {
        shape.path = [LightmorphPath pathWithRect:CGRectMake(10, 10, 40, 40)];
        shape.fills = NO;
        shape.stroke = [[LightmorphPathStrokeStyle alloc] initWithWidth:4];
        shape.strokeColor = LightmorphTestColor(simd_make_float4(0, 1, 0, 1));
    }];
    LightmorphAssertPixel(strokeOnly, 30, 40, LightmorphClear, 1.0 / 255.0);
    LightmorphAssertPixel(strokeOnly, 20, 40, LightmorphGreen, 1.0 / 255.0);
}

- (void)testPathIsCopiedOnSetAndGet {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphPath *path = [LightmorphPath pathWithRect:CGRectMake(10, 10, 20, 20)];
    LightmorphTestOutput *output = [self _renderShape:^(LightmorphShapeLayer *shape) {
        shape.path = path;
        [path applyTransform:CGAffineTransformMakeTranslation(40, 0)];       // after set: no effect
        [shape.path applyTransform:CGAffineTransformMakeTranslation(40, 0)];  // a copy: no effect
        shape.fillColor = LightmorphTestColor(simd_make_float4(0, 0, 1, 1));
    }];
    LightmorphAssertPixel(output, 30, 30, LightmorphBlue, 1.0 / 255.0);
    LightmorphAssertPixel(output, 70, 30, LightmorphClear, 1.0 / 255.0);
}

- (void)testBoundsChangeRerenders {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [[LightmorphLayer alloc] init];
    root.frame = CGRectMake(0, 0, 100, 100);
    LightmorphShapeLayer *shape = [[LightmorphShapeLayer alloc] init];
    shape.frame = CGRectMake(0, 0, 100, 100);
    shape.path = [LightmorphPath pathWithRect:CGRectMake(10, 10, 20, 20)];
    shape.fillColor = LightmorphTestColor(simd_make_float4(1, 1, 1, 1));
    [root addSublayer:shape];
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    LightmorphTestOutput *first = [harness render];
    LightmorphAssertPixel(first, 20, 20, LightmorphWhite, 1.0 / 255.0);
    // Moving the bounds origin shifts the raster domain: the path stays at local (10, 10).
    shape.bounds = CGRectMake(10, 10, 100, 100);
    LightmorphTestOutput *second = [harness render];
    LightmorphAssertPixel(second, 10, 10, LightmorphWhite, 1.0 / 255.0);
    LightmorphAssertPixel(second, 25, 25, LightmorphClear, 1.0 / 255.0);
    XCTAssertEqual(second.frameCount, 2u);
}

- (void)testTransparentFillHasNoContentUntilItBecomesVisible {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 32, 32);
    root.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(32, 32) color:LightmorphRed];
    LightmorphShapeLayer *shape = [LightmorphShapeLayer new];
    shape.frame = CGRectMake(4, 4, 16, 16);
    shape.path = [LightmorphPath pathWithRect:CGRectMake(0, 0, 16, 16)];
    shape.fillColor = LightmorphColorMake(0, 0, 1, 0);
    [root addSublayer:shape];
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    [harness.renderer _setRecordsFrameMetrics:YES];
    [harness render];
    XCTAssertEqual([harness.renderer _lastFrameMetrics].atlasRasterAttempts, 1u, @"only the root's solid content is rasterized");
    LightmorphAssertPixel(harness.output, 8, 8, LightmorphRed, .01);
    shape.fillColor = LightmorphColorMake(0, 0, 1, 1);
    [harness render];
    LightmorphAssertPixel(harness.output, 8, 8, LightmorphBlue, .01);
    shape.fillColor = LightmorphColorMake(0, 0, 1, 0);
    [harness render];
    LightmorphAssertPixel(harness.output, 8, 8, LightmorphRed, .01);
    // Leaving the atlas repacks it (the root's content is rendered again); the empty shape itself
    // is never rasterized, so the following frame touches nothing.
    XCTAssertLessThanOrEqual([harness.renderer _lastFrameMetrics].atlasRasterAttempts, 1u);
    [root setNeedsRedraw];
    [harness render];
    XCTAssertEqual([harness.renderer _lastFrameMetrics].atlasRasterAttempts, 0u, @"a shape that draws nothing leaves the atlas untouched");
    LightmorphAssertPixel(harness.output, 8, 8, LightmorphRed, .01);
}

@end
