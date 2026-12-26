//
//  Created by ktiays on 2026/9/19.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "PlatformTests/LightmorphTestSupport.h"
#import "include/LightmorphBackdropLayer.h"
#import "include/LightmorphPortalLayer.h"
#import "include/LightmorphMultiplyColorFilter.h"
#import "include/LightmorphLayerOutputContent.h"

static LightmorphLayer *colorLayer(CGRect frame, simd_float4 color) {
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = frame;
    layer.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:frame.size color:color];
    return layer;
}

@interface LightmorphCompositingTests : XCTestCase
@end

@implementation LightmorphCompositingTests

- (void)testDestinationOutUsesSourceAlphaAndOpacityOnceForSubtree {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = colorLayer(CGRectMake(0, 0, 64, 32), LightmorphRed);
    LightmorphLayer *mask = [LightmorphLayer new];
    mask.frame = root.bounds;
    mask.opacity = 0.5;
    mask.compositingMode = LightmorphCompositingModeDestinationOut;
    [mask addSublayer:colorLayer(CGRectMake(4, 4, 24, 24), LightmorphBlue)];
    [mask addSublayer:colorLayer(CGRectMake(16, 4, 24, 24), LightmorphBlue)];
    [mask addSublayer:colorLayer(CGRectMake(44, 4, 12, 24), simd_make_float4(0, 0.5, 0, 0.5))];
    [root addSublayer:mask];
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    LightmorphTestOutput *output = [harness render];
    LightmorphAssertPixel(output, 8, 12, (simd_make_float4(0.5, 0, 0, 0.5)), .01);
    LightmorphAssertPixel(output, 20, 12, (simd_make_float4(0.5, 0, 0, 0.5)), .01);
    LightmorphAssertPixel(output, 48, 12, (simd_make_float4(0.75, 0, 0, 0.75)), .01);
    LightmorphAssertPixel(output, 60, 12, LightmorphRed, .01);
    mask.compositingMode = LightmorphCompositingModeSourceOver;
    [harness render];
    LightmorphAssertPixel(output, 20, 12, (simd_make_float4(0.5, 0, 0.5, 1)), .01);
    mask.compositingMode = LightmorphCompositingModeDestinationOut;
    [harness render];
    LightmorphAssertPixel(output, 20, 12, (simd_make_float4(0.5, 0, 0, 0.5)), .01);
}

// Destination-out and source-over entries under a rounded clip in an isolated group: every
// compositing mode's variants write the bytes of its general composite.
- (void)testCompositeVariantsAreByteIdenticalForEveryCompositingMode {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = colorLayer(CGRectMake(0, 0, 160, 120), simd_make_float4(0.2, 0.3, 0.4, 1));
    LightmorphLayer *group = [LightmorphLayer new];
    group.frame = CGRectMake(6.5, 4.25, 148, 110);
    group.cornerRadius = 12;
    group.clipToBounds = YES;
    group.isolatesCompositing = YES;
    [group addSublayer:colorLayer(CGRectMake(-4, -4, 156, 118), simd_make_float4(0.9, 0.6, 0.1, 1))];
    LightmorphLayer *eraser = colorLayer(CGRectMake(20.3, 18.6, 100, 80), simd_make_float4(0, 0, 0, 0.75));
    eraser.compositingMode = LightmorphCompositingModeDestinationOut;
    [group addSublayer:eraser];
    [group addSublayer:colorLayer(CGRectMake(60.25, 40.5, 30, 30), simd_make_float4(0, 0.5, 0.5, 0.5))];
    [root addSublayer:group];
    for (NSNumber *format in @[@(MTLPixelFormatBGRA8Unorm), @(MTLPixelFormatRGBA16Float)]) {
        for (NSNumber *scale in @[@1, @2, @3]) {
            const auto raw = LightmorphCompareCompositeVariants(root, scale.doubleValue, (MTLPixelFormat)format.unsignedIntegerValue);
            XCTAssertTrue(raw.equal(), @"format %@ scale %@: %zu differing pixels, first at (%zu, %zu)", format, scale,
                raw.differingPixels, raw.firstX, raw.firstY);
        }
    }
}

// A sublayer's blend stays inside its superlayer, which draws as a group while it allows group
// blending; without it the blend erases
// the target beneath the superlayer, unless the superlayer isolates its compositing.
- (void)testGroupBlendingAndIsolationLimitErasureAndCanBeChangedAfterRendering {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = colorLayer(CGRectMake(0, 0, 64, 32), LightmorphRed);
    LightmorphLayer *group = [LightmorphLayer new];
    group.frame = root.bounds;
    [group addSublayer:colorLayer(CGRectMake(4, 4, 40, 24), LightmorphBlue)];
    LightmorphLayer *mask = colorLayer(CGRectMake(16, 4, 40, 24), LightmorphRed);
    mask.compositingMode = LightmorphCompositingModeDestinationOut;
    [group addSublayer:mask];
    [root addSublayer:group];
    XCTAssertTrue(group.allowsGroupBlending);
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    LightmorphTestOutput *output = [harness render];
    LightmorphAssertPixel(output, 8, 12, LightmorphBlue, .01);
    LightmorphAssertPixel(output, 24, 12, LightmorphRed, .01);
    LightmorphAssertPixel(output, 48, 12, LightmorphRed, .01);
    group.allowsGroupBlending = NO;
    [harness render];
    LightmorphAssertPixel(output, 8, 12, LightmorphBlue, .01);
    LightmorphAssertPixel(output, 24, 12, LightmorphClear, .01);
    LightmorphAssertPixel(output, 48, 12, LightmorphClear, .01);
    group.isolatesCompositing = YES;
    [harness render];
    LightmorphAssertPixel(output, 24, 12, LightmorphRed, .01);
    LightmorphAssertPixel(output, 48, 12, LightmorphRed, .01);
    group.isolatesCompositing = NO;
    [harness render];
    LightmorphAssertPixel(output, 24, 12, LightmorphClear, .01);
    group.allowsGroupBlending = YES;
    [harness render];
    LightmorphAssertPixel(output, 24, 12, LightmorphRed, .01);
    LightmorphAssertPixel(output, 48, 12, LightmorphRed, .01);
}

- (void)testAncestorClipRestrictsErasureWithoutGroupBlending {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = colorLayer(CGRectMake(0, 0, 64, 32), LightmorphRed);
    LightmorphLayer *group = [LightmorphLayer new];
    group.frame = CGRectMake(16, 4, 16, 24);
    group.clipToBounds = YES;
    group.allowsGroupBlending = NO;
    LightmorphLayer *mask = colorLayer(CGRectMake(-8, 0, 40, 24), LightmorphBlue);
    mask.compositingMode = LightmorphCompositingModeDestinationOut;
    [group addSublayer:mask];
    [root addSublayer:group];
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1.5];
    LightmorphTestOutput *output = [harness render];
    LightmorphAssertPixel(output, 18, 18, LightmorphRed, .01);
    LightmorphAssertPixel(output, 36, 18, LightmorphClear, .01);
    LightmorphAssertPixel(output, 54, 18, LightmorphRed, .01);
    // With group blending the eraser reaches only what its superlayer draws: nothing here.
    group.allowsGroupBlending = YES;
    [harness render];
    LightmorphAssertPixel(output, 36, 18, LightmorphRed, .01);
}

- (void)testBackdropInsideIsolationCapturesLocalEarlierSiblings {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = colorLayer(CGRectMake(0, 0, 64, 32), LightmorphRed);
    LightmorphLayer *group = [LightmorphLayer new];
    group.frame = CGRectMake(8, 4, 48, 24);
    group.isolatesCompositing = YES;
    [group addSublayer:colorLayer(CGRectMake(0, 0, 24, 24), LightmorphBlue)];
    LightmorphBackdropLayer *backdrop = [LightmorphBackdropLayer new];
    backdrop.frame = group.bounds;
    LightmorphMultiplyColorFilter *filter = [LightmorphMultiplyColorFilter new];
    filter.color = LightmorphColorMake(.5, .5, .5, 1);
    backdrop.filters = @[filter];
    [group addSublayer:backdrop];
    [root addSublayer:group];
    LightmorphTestOutput *output = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(output, 16, 12, (simd_make_float4(0, 0, .5, 1)), .01);
    LightmorphAssertPixel(output, 40, 12, LightmorphRed, .01);
}

- (void)testBackdropDestinationOutWithoutFilters {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = colorLayer(CGRectMake(0, 0, 32, 32), LightmorphRed);
    LightmorphBackdropLayer *mask = [LightmorphBackdropLayer new];
    mask.frame = CGRectMake(8, 8, 16, 16);
    mask.compositingMode = LightmorphCompositingModeDestinationOut;
    mask.opacity = .5;
    [root addSublayer:mask];
    LightmorphTestOutput *output = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(output, 16, 16, (simd_make_float4(.5, 0, 0, .5)), .01);
    LightmorphAssertPixel(output, 4, 4, LightmorphRed, .01);
}

- (void)testFilteredProjectedPortalCompositesAsAnEraser {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *source = colorLayer(CGRectMake(100, 100, 16, 16), LightmorphBlue);
    LightmorphLayer *root = colorLayer(CGRectMake(0, 0, 64, 32), LightmorphRed);
    LightmorphPortalLayer *portal = [LightmorphPortalLayer new];
    portal.frame = CGRectMake(16, 8, 16, 16);
    portal.sourceLayer = source;
    portal.filters = @[[LightmorphIdentityFilter new]];
    portal.transform = CATransform3DMakeTranslation(8, 0, 0);
    portal.compositingMode = LightmorphCompositingModeDestinationOut;
    [root addSublayer:portal];
    LightmorphTestOutput *output = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(output, 28, 16, LightmorphClear, .01);
    LightmorphAssertPixel(output, 20, 16, LightmorphRed, .01);
    LightmorphAssertPixel(output, 44, 16, LightmorphRed, .01);
}

- (void)testIsolatedConsumerWaitsForExternalBackdropOutput {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = colorLayer(CGRectMake(0, 0, 64, 32), LightmorphRed);
    LightmorphBackdropLayer *source = [LightmorphBackdropLayer new];
    source.frame = CGRectMake(0, 0, 16, 16);
    LightmorphMultiplyColorFilter *filter = [LightmorphMultiplyColorFilter new];
    filter.color = LightmorphColorMake(.5, .5, .5, 1);
    source.filters = @[filter];
    [root addSublayer:source];
    LightmorphLayerOutput *reference = [[LightmorphLayerOutput alloc] initWithSourceLayer:source updateMode:LightmorphLayerOutputUpdateModeLive];
    LightmorphLayer *group = [LightmorphLayer new];
    group.frame = CGRectMake(32, 0, 32, 32);
    group.isolatesCompositing = YES;
    LightmorphLayer *copy = [LightmorphLayer new];
    copy.frame = CGRectMake(0, 0, 16, 16);
    copy.isolatesCompositing = YES;
    copy.content = [[LightmorphLayerOutputContent alloc] initWithOutput:reference];
    [group addSublayer:copy];
    LightmorphBackdropLayer *local = [LightmorphBackdropLayer new];
    local.frame = CGRectMake(0, 0, 32, 32);
    local.filters = @[filter];
    [group addSublayer:local];
    [root addSublayer:group];
    LightmorphTestOutput *output = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(output, 8, 8, (simd_make_float4(.5, 0, 0, 1)), .01);
    LightmorphAssertPixel(output, 40, 8, (simd_make_float4(.25, 0, 0, 1)), .01);
    LightmorphAssertPixel(output, 56, 8, LightmorphRed, .01);
}

@end
