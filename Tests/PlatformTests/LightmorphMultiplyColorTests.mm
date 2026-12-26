//
//  Created by ktiays on 2026/9/13.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include <algorithm>
#include <cmath>
#include <vector>

#import "PlatformTests/LightmorphTestSupport.h"
#import "include/LightmorphColorMatrixFilter.h"
#import "include/LightmorphMultiplyColorFilter.h"
#import "include/LightmorphBackdropLayer.h"
#import "include/LightmorphLayerImageContent.h"
#import "include/LightmorphSDFLayer.h"

/// LightmorphMultiplyColorFilter: the premultiplied product, pass-through, invalidation, rejected
/// inputs, backdrops, and region-wise evaluation.
@interface LightmorphMultiplyColorTests : XCTestCase
@end

@implementation LightmorphMultiplyColorTests

static LightmorphLayer *LightmorphMultiplySolidLayer(CGRect frame, simd_float4 color) {
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = frame;
    layer.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:frame.size color:color];
    return layer;
}

static LightmorphMultiplyColorFilter *LightmorphMultiplyFilter(LightmorphColor color) {
    LightmorphMultiplyColorFilter *filter = [LightmorphMultiplyColorFilter new];
    filter.color = color;
    return filter;
}

// The texel's premultiplied channels are multiplied by the color premultiplied by its alpha.
- (void)testMultipliesPremultipliedChannels {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphLayer *half = LightmorphMultiplySolidLayer(CGRectMake(0, 0, 32, 32), simd_make_float4(0.5f, 0, 0, 0.5f));
    LightmorphLayer *grey = LightmorphMultiplySolidLayer(CGRectMake(32, 0, 32, 32), simd_make_float4(0.5f, 0.5f, 0.5f, 1));
    LightmorphLayer *tint = LightmorphMultiplySolidLayer(CGRectMake(0, 32, 32, 32), simd_make_float4(0.05f, 0.1f, 0.2f, 0.25f));
    for (LightmorphLayer *layer in @[ half, grey, tint ]) {
        layer.filters = @[ LightmorphMultiplyFilter(LightmorphColorMake(0.5f, 1, 0.25f, 1)) ];
        [root addSublayer:layer];
    }
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(out, 16, 16, simd_make_float4(0.25f, 0, 0, 0.5f), .01f);
    LightmorphAssertPixel(out, 48, 16, simd_make_float4(0.25f, 0.5f, 0.125f, 1), .01f);
    LightmorphAssertPixel(out, 16, 48, simd_make_float4(0.025f, 0.1f, 0.05f, 0.25f), .01f);

    // The color's alpha scales the texel's alpha and, through premultiplication, its color.
    for (LightmorphLayer *layer in @[ half, grey, tint ]) {
        layer.filters = @[ LightmorphMultiplyFilter(LightmorphColorMake(0.5f, 0.5f, 0.5f, 0.5f)) ];
    }
    out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(out, 16, 16, simd_make_float4(0.125f, 0, 0, 0.25f), .01f);
    LightmorphAssertPixel(out, 48, 16, simd_make_float4(0.125f, 0.125f, 0.125f, 0.5f), .01f);
    LightmorphAssertPixel(out, 16, 48, simd_make_float4(0.0125f, 0.025f, 0.05f, 0.125f), .01f);
}

// Opaque white passes the input through; opaque black keeps only the alpha; a transparent color
// erases everything.
- (void)testWhiteBlackAndTransparent {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphLayer *layer = LightmorphMultiplySolidLayer(CGRectMake(24, 24, 16, 16), simd_make_float4(0.5f, 0, 0, 0.5f));
    layer.filters = @[ [LightmorphMultiplyColorFilter new] ];
    [root addSublayer:layer];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(out, 32, 32, simd_make_float4(0.5f, 0, 0, 0.5f), .01f);
    LightmorphAssertPixel(out, 23, 32, LightmorphClear, .01f);
    layer.filters = @[ LightmorphMultiplyFilter(LightmorphColorMake(0, 0, 0, 1)) ];
    out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(out, 32, 32, simd_make_float4(0, 0, 0, 0.5f), .01f);
    layer.filters = @[ LightmorphMultiplyFilter(LightmorphColorMake(1, 1, 1, 0)) ];
    out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(out, 32, 32, LightmorphClear, .01f);
}

// Components clamp to [0, 1]; non-finite colors are ignored; a change requests a frame.
- (void)testModelAndInvalidation {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphMultiplyColorFilter *filter = [LightmorphMultiplyColorFilter new];
    XCTAssertTrue(LightmorphColorEqualToColor(filter.color, LightmorphColorMake(1, 1, 1, 1)));
    filter.color = LightmorphColorMake(-0.5f, 2, 1, 1);
    XCTAssertTrue(LightmorphColorEqualToColor(filter.color, LightmorphColorMake(0, 1, 1, 1)));
    filter.color = LightmorphColorMake(NAN, 1, 1, 1);
    XCTAssertTrue(LightmorphColorEqualToColor(filter.color, LightmorphColorMake(0, 1, 1, 1)));

    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphLayer *layer = LightmorphMultiplySolidLayer(CGRectMake(24, 24, 16, 16), LightmorphWhite);
    layer.filters = @[ filter ];
    [root addSublayer:layer];
    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    LightmorphTestOutput *out = [h render];
    LightmorphAssertPixel(out, 32, 32, simd_make_float4(0, 1, 1, 1), .01f);
    NSUInteger frames = out.frameCount;
    filter.color = LightmorphColorMake(0, 1, 1, 1);
    [h.renderer renderIfNeeded];
    XCTAssertEqual(out.frameCount, frames, @"no change, no frame");
    filter.color = LightmorphColorMake(1, 0, 0, 1);
    [h.renderer renderIfNeeded];
    XCTAssertEqual(out.frameCount, frames + 1);
    LightmorphAssertPixel(out, 32, 32, LightmorphRed, .01f);
}

// A field is not color: the layer is not drawn.
- (void)testFieldInputTakesTheFold {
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
    // A first `multiplyColor` builds no filter node: it folds into the layer's draw color, which a field's data does not take, as it takes no opacity.
    sdf.filters = @[ LightmorphMultiplyFilter(LightmorphColorMake(1, 0, 0, 1)) ];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(out, 32, 32, field, .01f);
    // After another node it is a matrix node, whose input must be color: the layer is not drawn.
    LightmorphColorMatrixFilter *swap = [LightmorphColorMatrixFilter new];
    LightmorphColorMatrix matrix = LightmorphColorMatrixIdentity;
    matrix.m11 = 0;
    matrix.m12 = 1;
    swap.colorMatrix = matrix;
    sdf.filters = @[ swap, LightmorphMultiplyFilter(LightmorphColorMake(1, 0, 0, 1)) ];
    out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(out, 32, 32, LightmorphClear, .01f);
}

// On a backdrop layer the product maps the capture beneath the window.
- (void)testBackdropCaptureIsMapped {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 64, 64);
    [root addSublayer:LightmorphMultiplySolidLayer(CGRectMake(0, 0, 64, 64), LightmorphWhite)];
    LightmorphBackdropLayer *backdrop = [LightmorphBackdropLayer new];
    backdrop.frame = CGRectMake(24, 24, 16, 16);
    backdrop.filters = @[ LightmorphMultiplyFilter(LightmorphColorMake(1, 0.5f, 0, 1)) ];
    [root addSublayer:backdrop];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(out, 32, 32, simd_make_float4(1, 0.5f, 0, 1), .01f);
    LightmorphAssertPixel(out, 23, 32, LightmorphWhite, .01f);
}

// Analytic premultiplied multiplyColor output across six 16 x 16 RGBA test regions:
// (1, 0, 0, 1), (1, 0, 0, 0.5), (0.5, 0.5, 0.5, 1), (0.6, 0.2, 0.3, 1), clear, and (0.2, 0.4, 0.8, 0.25).
- (void)testMultiplyColorRegions {
    LIGHTMORPH_REQUIRE_METAL();
    static const float regions[6][4] = {
        {1, 0, 0, 1}, {1, 0, 0, 0.5f}, {0.5f, 0.5f, 0.5f, 1}, {0.6f, 0.2f, 0.3f, 1}, {0, 0, 0, 0}, {0.2f, 0.4f, 0.8f, 0.25f},
    };
    simd_float4 quantizedRegions[6];
    for (size_t i = 0; i < 6; ++i) {
        const float *c = regions[i];
        quantizedRegions[i] = simd_make_float4(
            lroundf(c[0] * c[3] * 255) / 255.0f,
            lroundf(c[1] * c[3] * 255) / 255.0f,
            lroundf(c[2] * c[3] * 255) / 255.0f,
            lroundf(c[3] * 255) / 255.0f
        );
    }
    const size_t width = 96, height = 16;
    std::vector<uint8_t> pixels(width * height * 4);
    for (size_t y = 0; y < height; ++y) {
        for (size_t x = 0; x < width; ++x) {
            const float *c = regions[x / 16];
            uint8_t *p = pixels.data() + (y * width + x) * 4;
            p[0] = (uint8_t)lroundf(c[0] * c[3] * 255);
            p[1] = (uint8_t)lroundf(c[1] * c[3] * 255);
            p[2] = (uint8_t)lroundf(c[2] * c[3] * 255);
            p[3] = (uint8_t)lroundf(c[3] * 255);
        }
    }
    CGColorSpaceRef colorSpace = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef bitmap = CGBitmapContextCreate(pixels.data(), width, height, 8, width * 4, colorSpace, kCGImageAlphaPremultipliedLast);
    CGImageRef image = CGBitmapContextCreateImage(bitmap);
    CGContextRelease(bitmap);
    CGColorSpaceRelease(colorSpace);

    typedef struct {
        const char *name;
        LightmorphColor color;
    } LightmorphMultiplyCase;
    const LightmorphMultiplyCase cases[] = {
        {"(0.5, 1, 0.25, 1)", LightmorphColorMake(0.5f, 1, 0.25f, 1)},
        {"(1, 1, 1, 0.5)", LightmorphColorMake(1, 1, 1, 0.5f)},
        {"(0.5, 0.5, 0.5, 0.5)", LightmorphColorMake(0.5f, 0.5f, 0.5f, 0.5f)},
        {"(0, 0, 0, 1)", LightmorphColorMake(0, 0, 0, 1)},
        {"(0, 0, 0, 0)", LightmorphColorMake(0, 0, 0, 0)},
        {"(1, 1, 1, 1)", LightmorphColorMake(1, 1, 1, 1)},
        {"(-0.5, 2, 1, 1) clamped to (0, 1, 1, 1)", LightmorphColorMake(-0.5f, 2, 1, 1)},
    };
    for (const LightmorphMultiplyCase &testCase : cases) {
        LightmorphLayer *root = [LightmorphLayer new];
        root.frame = CGRectMake(0, 0, width, height);
        LightmorphLayer *layer = [LightmorphLayer new];
        layer.frame = root.frame;
        layer.content = [[LightmorphLayerImageContent alloc] initWithCGImage:image];
        layer.filters = @[ LightmorphMultiplyFilter(testCase.color) ];
        [root addSublayer:layer];
        LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
        const float ca = std::clamp(testCase.color.alpha, 0.0f, 1.0f);
        const simd_float4 factor = simd_make_float4(
            std::clamp(testCase.color.red, 0.0f, 1.0f) * ca,
            std::clamp(testCase.color.green, 0.0f, 1.0f) * ca,
            std::clamp(testCase.color.blue, 0.0f, 1.0f) * ca,
            ca
        );
        for (size_t region = 0; region < 6; ++region) {
            simd_float4 actual = [out pixelAtX:region * 16 + 8 y:8];
            simd_float4 expected = quantizedRegions[region] * factor;
            XCTAssertTrue(LightmorphPixelEquals(actual, expected, 2.5f / 255.f),
                @"%s, region %zu: (%.4f, %.4f, %.4f, %.4f), expected (%.4f, %.4f, %.4f, %.4f)", testCase.name, region,
                actual.x, actual.y, actual.z, actual.w, expected.x, expected.y, expected.z, expected.w);
        }
    }
    CGImageRelease(image);
}

@end
