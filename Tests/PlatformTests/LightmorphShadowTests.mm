//
//  Created by ktiays on 2026/9/6.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "PlatformTests/LightmorphTestSupport.h"

/// A layer's image shadow (a shadow without a path): growth past
/// the bounds, clipping, offset and colour, transforms and invalidation.
@interface LightmorphShadowTests : XCTestCase
@end

@implementation LightmorphShadowTests

static LightmorphLayer *LightmorphShadowSolidLayer(CGRect frame, simd_float4 color) {
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = frame;
    layer.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:frame.size color:color];
    return layer;
}

/// Gives `layer` an image shadow: no path, `shadowPathIsBounds` off.
static void LightmorphCastShadow(LightmorphLayer *layer, CGFloat radius, CGSize offset, simd_float4 color, float opacity) {
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceExtendedSRGB);
    const CGFloat components[] = {color.x, color.y, color.z, color.w};
    CGColorRef cgColor = CGColorCreate(space, components);
    layer.shadowColor = cgColor;
    layer.shadowRadius = radius;
    layer.shadowOffset = offset;
    layer.shadowOpacity = opacity;
    CGColorRelease(cgColor);
    CGColorSpaceRelease(space);
}

// The shadow reaches past the layer's frame and is cropped by clipToBounds.
- (void)testShadowDrawsBeyondFrameAndClipsToBounds {
    LIGHTMORPH_REQUIRE_METAL();
    for (BOOL clipped : {NO, YES}) {
        LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
        LightmorphLayer *layer = LightmorphShadowSolidLayer(CGRectMake(24, 24, 16, 16), LightmorphRed);
        layer.clipToBounds = clipped;
        LightmorphCastShadow(layer, 4, CGSizeZero, simd_make_float4(0, 0, 0, 1), 1);
        [root addSublayer:layer];
        LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
        LightmorphAssertPixel(out, 32, 32, LightmorphRed, .01f);            // the content is untouched
        LightmorphAssertPixel(out, 24, 32, LightmorphRed, .01f);            // and still at its place
        simd_float4 outside = [out pixelAtX:20 y:32];        // 4 px past the left edge
        if (clipped) {
            XCTAssertTrue(LightmorphPixelEquals(outside, LightmorphClear, .01f), @"%f", outside.w);
        } else {
            XCTAssertGreaterThan(outside.w, 0.1f);            // a Gaussian at one sigma: ~0.16 for a half plane
            XCTAssertLessThan(outside.w, 0.3f);
            XCTAssertLessThan(outside.x + outside.y + outside.z, .01f);   // black
            simd_float4 farther = [out pixelAtX:16 y:32];
            XCTAssertLessThan(farther.w, outside.w);          // monotonic falloff
        }
        LightmorphAssertPixel(out, 4, 4, LightmorphClear, .01f);
    }
}

- (void)testShadowOffsetColorAndOpacity {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphLayer *layer = LightmorphShadowSolidLayer(CGRectMake(24, 24, 16, 16), LightmorphRed);
    LightmorphCastShadow(layer, 1, CGSizeMake(8, 0), LightmorphBlue, .5);
    [root addSublayer:layer];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(out, 44, 32, simd_make_float4(0, 0, .5, .5), .02f);   // inside the shifted copy, past the content
    LightmorphAssertPixel(out, 20, 32, LightmorphClear, .01f);                        // nothing on the far side
    LightmorphAssertPixel(out, 32, 32, LightmorphRed, .01f);                          // opaque content hides the shadow
}

- (void)testShadowFollowsTransformAndParentClip {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphLayer *parent = [LightmorphLayer new]; parent.frame = CGRectMake(0, 0, 44, 64); parent.clipToBounds = YES; [root addSublayer:parent];
    LightmorphLayer *layer = LightmorphShadowSolidLayer(CGRectMake(24, 24, 16, 16), LightmorphRed);
    LightmorphCastShadow(layer, 4, CGSizeZero, simd_make_float4(0, 0, 0, 1), 1);
    [parent addSublayer:layer];
    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    LightmorphTestOutput *out = [h render];
    XCTAssertGreaterThan([out pixelAtX:20 y:32].w, 0.1f);
    XCTAssertGreaterThan([out pixelAtX:42 y:32].w, 0.1f);   // inside the parent
    LightmorphAssertPixel(out, 45, 32, LightmorphClear, .01f);           // the parent's clip crops the shadow
    layer.transform = CATransform3DMakeTranslation(-10, 0, 0);
    [h.renderer renderIfNeeded];
    LightmorphAssertPixel(out, 22, 32, LightmorphRed, .01f);             // the content moved
    XCTAssertGreaterThan([out pixelAtX:10 y:32].w, 0.1f);  // and so did its shadow
    XCTAssertLessThan([out pixelAtX:36 y:32].w, 0.05f);
}

- (void)testShadowParameterChangeRedraws {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphLayer *layer = LightmorphShadowSolidLayer(CGRectMake(24, 24, 16, 16), LightmorphRed);
    LightmorphCastShadow(layer, 1, CGSizeZero, simd_make_float4(0, 0, 0, 1), 1);
    [root addSublayer:layer];
    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    LightmorphTestOutput *out = [h render];
    const float before = [out pixelAtX:20 y:32].w;
    NSUInteger frames = out.frameCount;
    layer.shadowRadius = 6;
    [h.renderer renderIfNeeded];
    XCTAssertEqual(out.frameCount, frames + 1);
    XCTAssertGreaterThan([out pixelAtX:20 y:32].w, before);
    layer.shadowOpacity = 0;
    [h.renderer renderIfNeeded];
    LightmorphAssertPixel(out, 20, 32, LightmorphClear, .01f);
    LightmorphAssertPixel(out, 32, 32, LightmorphRed, .01f);
}

// Large radii take the blur's downsampled levels; the result stays a soft, monotonic falloff.
- (void)testLargeRadiusShadowIsSmooth {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 128, 128);
    LightmorphLayer *layer = LightmorphShadowSolidLayer(CGRectMake(48, 48, 32, 32), LightmorphRed);
    LightmorphCastShadow(layer, 12, CGSizeZero, simd_make_float4(0, 0, 0, 1), 1);
    [root addSublayer:layer];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:2] render];   // sigma 24 px
    float previous = 1.0f;
    for (NSUInteger x = 96; x >= 20; x -= 4) {   // from the left edge (96 px) outwards
        const float alpha = [out pixelAtX:x y:128].w;
        XCTAssertLessThanOrEqual(alpha, previous + 0.002f, @"x = %lu", (unsigned long)x);
        previous = alpha;
    }
    XCTAssertGreaterThan([out pixelAtX:80 y:128].w, 0.2f);
    XCTAssertLessThan([out pixelAtX:20 y:128].w, 0.02f);
}

// A projected layer with an ungrouped image shadow composites both the shadow and the layer content before projection.
- (void)testProjectedLayerImageShadowDrawsContentAndShadow {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 96, 96);
    LightmorphLayer *layer = LightmorphShadowSolidLayer(CGRectMake(32, 32, 32, 32), LightmorphRed);
    LightmorphCastShadow(layer, 6, CGSizeZero, simd_make_float4(0, 0, 0, 1), 0.5f);
    layer.transform = CATransform3DMakeRotation(0.25, 0, 0, 1);
    [root addSublayer:layer];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(out, 48, 48, LightmorphRed, .01f);
    simd_float4 outside = [out pixelAtX:24 y:48];
    XCTAssertGreaterThan(outside.w, 0.05f);
    XCTAssertLessThan(outside.x + outside.y + outside.z, .02f);
    LightmorphAssertPixel(out, 4, 4, LightmorphClear, .01f);
}

@end
