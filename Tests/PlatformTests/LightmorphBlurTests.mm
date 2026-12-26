//
//  Created by ktiays on 2026/9/7.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include <algorithm>

#import "PlatformTests/LightmorphTestSupport.h"
#import "include/LightmorphBlurFilter.h"
#import "include/LightmorphBackdropLayer.h"
#import "include/LightmorphSDFLayer.h"

/// LightmorphBlurFilter: the halo past the bounds, clipping, backdrop captures with their margin, target
/// edges, drawn children, pass-through, invalidation and rejected inputs.
@interface LightmorphBlurTests : XCTestCase
@end

@implementation LightmorphBlurTests

static LightmorphLayer *LightmorphBlurSolidLayer(CGRect frame, simd_float4 color) {
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = frame;
    layer.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:frame.size color:color];
    return layer;
}

static LightmorphBlurFilter *LightmorphBlur(CGFloat radius) {
    LightmorphBlurFilter *blur = [LightmorphBlurFilter new];
    blur.radius = radius;
    return blur;
}

static LightmorphBackdropLayer *LightmorphBlurBackdrop(CGRect frame, CGFloat radius) {
    LightmorphBackdropLayer *layer = [LightmorphBackdropLayer new];
    layer.frame = frame;
    layer.filters = @[ LightmorphBlur(radius) ];
    return layer;
}

// MARK: - Ordinary layers

// The halo reaches past the layer's frame, falls off monotonically, keeps the input's hue, and
// is cropped by clipToBounds.
- (void)testBlurDrawsBeyondFrameAndClipsToBounds {
    LIGHTMORPH_REQUIRE_METAL();
    for (BOOL clipped : {NO, YES}) {
        LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
        LightmorphLayer *layer = LightmorphBlurSolidLayer(CGRectMake(24, 24, 16, 16), LightmorphRed);
        layer.clipToBounds = clipped;
        layer.filters = @[ LightmorphBlur(4) ];
        [root addSublayer:layer];
        LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];

        simd_float4 centre = [out pixelAtX:32 y:32];
        XCTAssertGreaterThan(centre.w, 0.85f);                           // 2 sigma to every edge
        XCTAssertEqualWithAccuracy(centre.x, centre.w, .02f);            // premultiplied red
        XCTAssertLessThan(centre.y + centre.z, .02f);
        simd_float4 edge = [out pixelAtX:24 y:32];
        simd_float4 outside = [out pixelAtX:20 y:32];                    // 4 px past the left edge
        if (clipped) {
            XCTAssertTrue(LightmorphPixelEquals(outside, LightmorphClear, .01f), @"%f", outside.w);
            XCTAssertGreaterThan(edge.w, 0.3f);                          // half plane at the crop
            XCTAssertLessThan(edge.w, 0.7f);
        } else {
            XCTAssertGreaterThan(outside.w, 0.05f);
            XCTAssertLessThan(outside.w, 0.4f);
            XCTAssertEqualWithAccuracy(outside.x, outside.w, .02f);
            XCTAssertLessThan(outside.y + outside.z, .02f);
            simd_float4 farther = [out pixelAtX:16 y:32];
            XCTAssertLessThan(farther.w, outside.w);                     // monotonic falloff
            XCTAssertGreaterThan(farther.w, 0.0f);
            XCTAssertEqualWithAccuracy([out pixelAtX:43 y:32].w, outside.w, .03f);   // symmetric
        }
        LightmorphAssertPixel(out, 4, 4, LightmorphClear, .01f);
    }
}

// Below half a pixel the input passes through untouched.
- (void)testZeroRadiusPassesThrough {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphLayer *layer = LightmorphBlurSolidLayer(CGRectMake(24, 24, 16, 16), LightmorphRed);
    layer.filters = @[ LightmorphBlur(0) ];
    [root addSublayer:layer];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(out, 32, 32, LightmorphRed, .01f);
    LightmorphAssertPixel(out, 24, 24, LightmorphRed, .01f);
    LightmorphAssertPixel(out, 39, 39, LightmorphRed, .01f);
    LightmorphAssertPixel(out, 23, 32, LightmorphClear, .01f);
    LightmorphAssertPixel(out, 40, 32, LightmorphClear, .01f);

    // On a backdrop the pass-through is the target itself: nothing is drawn.
    LightmorphLayer *root2 = [LightmorphLayer new]; root2.frame = CGRectMake(0, 0, 64, 64);
    [root2 addSublayer:LightmorphBlurSolidLayer(CGRectMake(0, 0, 64, 64), LightmorphGreen)];
    [root2 addSublayer:LightmorphBlurBackdrop(CGRectMake(24, 24, 16, 16), 0)];
    out = [[LightmorphTestHarness harnessWithLayer:root2 renderScale:1] render];
    LightmorphAssertPixel(out, 32, 32, LightmorphGreen, .01f);
    LightmorphAssertPixel(out, 24, 24, LightmorphGreen, .01f);
}

// A radius change requests a frame and changes the output.
- (void)testRadiusChangeRequestsFrame {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphLayer *layer = LightmorphBlurSolidLayer(CGRectMake(24, 24, 16, 16), LightmorphRed);
    LightmorphBlurFilter *blur = LightmorphBlur(2);
    layer.filters = @[ blur ];
    [root addSublayer:layer];
    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    LightmorphTestOutput *out = [h render];
    const float narrow = [out pixelAtX:20 y:32].w;
    NSUInteger frames = out.frameCount;
    [h.renderer renderIfNeeded];
    XCTAssertEqual(out.frameCount, frames, @"no request, no frame");
    blur.radius = 6;
    [h.renderer renderIfNeeded];
    XCTAssertEqual(out.frameCount, frames + 1);
    XCTAssertGreaterThan([out pixelAtX:20 y:32].w, narrow + 0.05f);
}

// A pooled raster keeps stale texels beyond its valid region: a later, smaller blur in the same
// bucket must not pick up the earlier frame's color.
- (void)testBlurNeverReadsStalePoolTexels {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphLayer *large = LightmorphBlurSolidLayer(CGRectMake(12, 12, 40, 40), LightmorphRed);   // raster 64 px
    large.filters = @[ LightmorphBlur(4) ];
    [root addSublayer:large];
    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    [h render];
    [large removeFromSuperlayer];
    LightmorphLayer *small = LightmorphBlurSolidLayer(CGRectMake(22, 22, 20, 20), LightmorphWhite);   // raster 44 px, same bucket
    small.filters = @[ LightmorphBlur(4) ];
    [root addSublayer:small];
    LightmorphTestOutput *out = [h render];
    for (NSUInteger x = 8; x < 56; x += 3) {
        for (NSUInteger y = 8; y < 56; y += 3) {
            simd_float4 pixel = [out pixelAtX:x y:y];
            XCTAssertEqualWithAccuracy(pixel.x, pixel.y, .02f, @"(%lu, %lu)", (unsigned long)x, (unsigned long)y);   // white, never red
            XCTAssertEqualWithAccuracy(pixel.z, pixel.w, .02f, @"(%lu, %lu)", (unsigned long)x, (unsigned long)y);
        }
    }
    XCTAssertGreaterThan([out pixelAtX:32 y:32].w, 0.9f);
}

// A field is not color: the layer is not drawn.
- (void)testFieldInputIsRejected {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphSDFLayer *sdf = [LightmorphSDFLayer new]; sdf.frame = CGRectMake(8, 8, 48, 48); [root addSublayer:sdf];
    sdf.effect = [LightmorphSDFOutputEffect new];
    [sdf addSublayer:LightmorphMakeSDFElement(CGRectMake(8, 8, 32, 32), 4, LightmorphCornerCurveCircular)];
    sdf.filters = @[ LightmorphBlur(4) ];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(out, 32, 32, LightmorphClear, .01f);
}

// MARK: - Backdrop layers

// The requirement: a blurred window over a uniform backdrop stays opaque to its corners, because
// the capture extends past the window by the blur's reach.
- (void)testBackdropBlurKeepsEdgesOpaque {
    LIGHTMORPH_REQUIRE_METAL();
    for (BOOL sampleable : {YES, NO}) {
        LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
        [root addSublayer:LightmorphBlurSolidLayer(CGRectMake(0, 0, 64, 64), LightmorphGreen)];
        [root addSublayer:LightmorphBlurBackdrop(CGRectMake(24, 24, 16, 16), 4)];
        LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
        if (!sampleable) h.output.textureUsage = MTLTextureUsageRenderTarget;   // the engine's full-frame path
        LightmorphTestOutput *out = [h render];
        for (NSUInteger x : {24u, 32u, 39u}) {
            for (NSUInteger y : {24u, 32u, 39u}) {
                LightmorphAssertPixel(out, x, y, LightmorphGreen, .02f);
            }
        }
        LightmorphAssertPixel(out, 8, 8, LightmorphGreen, .01f);
    }
}

// The margin carries real content: what lies outside the window bleeds into it, and a seam
// inside the window is blurred.
- (void)testBackdropBlurReadsContentBeyondTheWindow {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    [root addSublayer:LightmorphBlurSolidLayer(CGRectMake(0, 0, 32, 64), LightmorphRed)];
    [root addSublayer:LightmorphBlurSolidLayer(CGRectMake(32, 0, 32, 64), LightmorphBlue)];
    [root addSublayer:LightmorphBlurBackdrop(CGRectMake(24, 0, 16, 64), 4)];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];

    simd_float4 seam = [out pixelAtX:31 y:32];
    XCTAssertGreaterThan(seam.x, 0.3f); XCTAssertLessThan(seam.x, 0.7f);
    XCTAssertGreaterThan(seam.z, 0.3f); XCTAssertLessThan(seam.z, 0.7f);
    XCTAssertEqualWithAccuracy(seam.w, 1.0f, .02f);
    simd_float4 left = [out pixelAtX:24 y:32];    // the window's edge: red from the margin, not transparent
    XCTAssertGreaterThan(left.x, 0.9f);
    XCTAssertEqualWithAccuracy(left.w, 1.0f, .02f);
    simd_float4 right = [out pixelAtX:39 y:32];
    XCTAssertGreaterThan(right.z, 0.9f);
    XCTAssertEqualWithAccuracy(right.w, 1.0f, .02f);
    LightmorphAssertPixel(out, 16, 32, LightmorphRed, .01f);    // outside the window: untouched
    LightmorphAssertPixel(out, 47, 32, LightmorphBlue, .01f);
}

// At the target's edge the capture cannot extend: its edge texels are extended instead.
- (void)testBackdropBlurExtendsTheTargetEdge {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    [root addSublayer:LightmorphBlurSolidLayer(CGRectMake(0, 0, 64, 64), LightmorphGreen)];
    [root addSublayer:LightmorphBlurBackdrop(CGRectMake(0, 0, 16, 16), 4)];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    for (NSUInteger x : {0u, 8u, 15u}) {
        for (NSUInteger y : {0u, 8u, 15u}) {
            LightmorphAssertPixel(out, x, y, LightmorphGreen, .02f);
        }
    }
}

// Sublayers draw over the capture before the blur, in a raster that keeps the margin.
- (void)testBackdropBlurDrawsChildrenOverTheBlurredCapture {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    [root addSublayer:LightmorphBlurSolidLayer(CGRectMake(0, 0, 64, 64), LightmorphGreen)];
    LightmorphBackdropLayer *backdrop = LightmorphBlurBackdrop(CGRectMake(24, 24, 16, 16), 2);
    [backdrop addSublayer:LightmorphBlurSolidLayer(CGRectMake(4, 4, 8, 8), LightmorphRed)];
    [root addSublayer:backdrop];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    // The blur is the group's merged filter: it runs on the buffer, and the child is drawn over the
    // draw-up unblurred so the child's edge stays a sharp step.
    LightmorphAssertPixel(out, 32, 32, LightmorphRed, .02f);
    LightmorphAssertPixel(out, 28, 32, LightmorphRed, .02f);
    LightmorphAssertPixel(out, 27, 32, LightmorphGreen, .02f);
    for (NSUInteger x : {24u, 39u}) {
        for (NSUInteger y : {24u, 39u}) {
            LightmorphAssertPixel(out, x, y, LightmorphGreen, .05f);    // the window's corners stay opaque
        }
    }
}

// A second render scale keeps the same geometry in points.
- (void)testBackdropBlurAtRenderScaleTwo {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    [root addSublayer:LightmorphBlurSolidLayer(CGRectMake(0, 0, 32, 64), LightmorphRed)];
    [root addSublayer:LightmorphBlurSolidLayer(CGRectMake(32, 0, 32, 64), LightmorphBlue)];
    [root addSublayer:LightmorphBlurBackdrop(CGRectMake(24, 0, 16, 64), 4)];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:2] render];
    simd_float4 seam = [out pixelAtX:63 y:64];
    XCTAssertGreaterThan(seam.x, 0.3f); XCTAssertLessThan(seam.x, 0.7f);
    XCTAssertEqualWithAccuracy(seam.w, 1.0f, .02f);
    simd_float4 left = [out pixelAtX:48 y:64];
    XCTAssertGreaterThan(left.x, 0.9f);
    XCTAssertEqualWithAccuracy(left.w, 1.0f, .02f);
    LightmorphAssertPixel(out, 32, 64, LightmorphRed, .01f);
}

@end
