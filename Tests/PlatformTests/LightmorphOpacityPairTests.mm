//
//  Created by ktiays on 2026/9/22.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "PlatformTests/LightmorphTestSupport.h"
#import "include/LightmorphOpacityPairFilter.h"
#import "include/LightmorphSDFLayer.h"
#include <algorithm>
#include <cmath>
#include <limits>

@interface LightmorphOpacityPairTests : XCTestCase
@end

@implementation LightmorphOpacityPairTests

static LightmorphLayer *LightmorphPairLayer(CGRect frame, simd_float4 color) {
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = frame;
    layer.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:frame.size color:color];
    return layer;
}

- (void)testOpacityPairFormulaAndTransparentCutoff {
    LIGHTMORPH_REQUIRE_METAL();
    const float transparentCutoff = 1.0f - 0.5f / 255.0f;
    const float amounts[] = {-1, 0, .25f, .5f, .75f, .99f, .998f, transparentCutoff, .9981f, 1, 2};
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 96, 32);
    LightmorphOpacityPairFilter *filter = [LightmorphOpacityPairFilter new];
    for (int i = 0; i < 4; ++i) {
        float alpha = i / 3.0f;
        LightmorphLayer *layer =
            LightmorphPairLayer(CGRectMake(16 + i * 16, 8, 16, 16), simd_make_float4(alpha, 0, 0, alpha));
        layer.filters = @[ filter ];
        [root addSublayer:layer];
    }
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    harness.output.pixelFormat = MTLPixelFormatRGBA16Unorm;
    for (float amount : amounts) {
        filter.amount = amount;
        LightmorphTestOutput *output = [harness render];
        const float clamped = std::clamp(amount, 0.0f, 1.0f);
        for (int i = 0; i < 4; ++i) {
            const float alpha = i / 3.0f;
            const float expected =
                clamped > transparentCutoff ? 0.0f : alpha * (1.0f - clamped) / (1.0f - clamped * alpha);
            LightmorphAssertPixel(output, 24 + i * 16, 16, simd_make_float4(expected, 0, 0, expected), .001f);
        }
        LightmorphAssertPixel(output, 4, 16, simd_make_float4(0, 0, 0, 0), .0001f);
    }
    filter.amount = .5;
    filter.amount = std::numeric_limits<double>::infinity();
    XCTAssertEqual(filter.amount, .5);
    filter.amount = std::numeric_limits<double>::quiet_NaN();
    XCTAssertEqual(filter.amount, .5);
}

- (void)testPairedSourceOverPreservesPremultipliedColor {
    LIGHTMORPH_REQUIRE_METAL();
    for (float alpha : {0.0f, .1f, .5f, .9f, 1.0f}) {
        simd_float4 color = simd_make_float4(.2f * alpha, .6f * alpha, .8f * alpha, alpha);
        // The content fixture uploads BGRA8. Compare with that quantized source, not ideal floats.
        for (int channel = 0; channel < 4; ++channel) {
            color[channel] = std::round(color[channel] * 255.0f) / 255.0f;
        }
        LightmorphLayer *root = [LightmorphLayer new];
        root.frame = CGRectMake(0, 0, 32, 32);
        LightmorphLayer *lower = LightmorphPairLayer(root.frame, color);
        LightmorphLayer *upper = LightmorphPairLayer(root.frame, color);
        LightmorphOpacityPairFilter *filter = [LightmorphOpacityPairFilter new];
        lower.filters = @[ filter ];
        [root addSublayer:lower];
        [root addSublayer:upper];
        LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
        harness.output.pixelFormat = MTLPixelFormatRGBA16Unorm;
        for (float amount : {0.0f, .25f, .5f, .75f, .99f, 1.0f}) {
            filter.amount = amount;
            upper.opacity = amount;
            LightmorphTestOutput *output = [harness render];
            LightmorphAssertPixel(output, 16, 16, color, .001f);
        }
    }
}

- (void)testDistanceFieldInputAtIdentityPreparesNoNode {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphSDFLayer *sdf = [LightmorphSDFLayer new];
    sdf.frame = CGRectMake(8, 8, 48, 48);
    [root addSublayer:sdf];
    sdf.effect = [LightmorphSDFOutputEffect new];
    [sdf addSublayer:LightmorphMakeSDFElement(CGRectMake(8, 8, 32, 32), 4, LightmorphCornerCurveCircular)];
    LightmorphTestOutput *plain = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    const simd_float4 field = [plain pixelAtX:32 y:32];
    // At its identity the pair prepares no node: the field is drawn
    // as without filters. Away from it the node's input must be color: the layer is not drawn.
    LightmorphOpacityPairFilter *pair = [LightmorphOpacityPairFilter new];
    sdf.filters = @[ pair ];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(out, 32, 32, field, .001f);
}

@end
