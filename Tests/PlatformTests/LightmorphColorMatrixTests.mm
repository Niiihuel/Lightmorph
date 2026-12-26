//
//  Created by ktiays on 2026/9/13.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include <algorithm>
#include <cmath>
#include <vector>

#import "PlatformTests/LightmorphTestSupport.h"
#import "include/LightmorphColorMatrixFilter.h"
#import "include/LightmorphBlurFilter.h"
#import "include/LightmorphBackdropLayer.h"
#import "include/LightmorphLayerImageContent.h"
#import "include/LightmorphSDFLayer.h"

/// LightmorphColorMatrixFilter: straight-value semantics, the unclamped straight result, the constant
/// column on transparent texels, pass-through, invalidation, rejected inputs, chains, backdrops,
/// and region-wise matrix evaluations.
@interface LightmorphColorMatrixTests : XCTestCase
@end

@implementation LightmorphColorMatrixTests

static LightmorphLayer *LightmorphColorMatrixSolidLayer(CGRect frame, simd_float4 color) {
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = frame;
    layer.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:frame.size color:color];
    return layer;
}

static LightmorphColorMatrixFilter *LightmorphColorMatrixFilterWithMatrix(LightmorphColorMatrix matrix) {
    LightmorphColorMatrixFilter *filter = [LightmorphColorMatrixFilter new];
    filter.colorMatrix = matrix;
    return filter;
}

static LightmorphColorMatrix LightmorphSwapRedGreen(void) {
    LightmorphColorMatrix matrix = LightmorphColorMatrixIdentity;
    matrix.m11 = 0;
    matrix.m12 = 1;
    matrix.m21 = 1;
    matrix.m22 = 0;
    return matrix;
}

static const simd_float4 LightmorphHalfRed = { 0.5f, 0, 0, 0.5f };   // premultiplied (1, 0, 0, 0.5)

// MARK: - Semantics

// The identity matrix leaves every pixel untouched, inside and outside the layer.
- (void)testIdentityPassesThrough {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphLayer *layer = LightmorphColorMatrixSolidLayer(CGRectMake(24, 24, 16, 16), LightmorphHalfRed);
    layer.filters = @[ LightmorphColorMatrixFilterWithMatrix(LightmorphColorMatrixIdentity) ];
    [root addSublayer:layer];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(out, 32, 32, LightmorphHalfRed, .01f);
    LightmorphAssertPixel(out, 24, 24, LightmorphHalfRed, .01f);
    LightmorphAssertPixel(out, 39, 39, LightmorphHalfRed, .01f);
    LightmorphAssertPixel(out, 23, 32, LightmorphClear, .01f);
    LightmorphAssertPixel(out, 40, 32, LightmorphClear, .01f);
}

// The matrix reads straight values and the result is premultiplied by the new alpha: a constant
// green of 0.5 on half-transparent red stores a quarter of green.
- (void)testMatrixReadsStraightValuesAndPremultipliesResult {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphLayer *half = LightmorphColorMatrixSolidLayer(CGRectMake(0, 0, 32, 64), LightmorphHalfRed);
    LightmorphLayer *opaque = LightmorphColorMatrixSolidLayer(CGRectMake(32, 0, 32, 64), simd_make_float4(0.5f, 0.5f, 0.5f, 1));
    LightmorphColorMatrix matrix = LightmorphColorMatrixIdentity;
    matrix.m25 = 0.5f;
    half.filters = @[ LightmorphColorMatrixFilterWithMatrix(matrix) ];
    opaque.filters = @[ LightmorphColorMatrixFilterWithMatrix(matrix) ];
    [root addSublayer:half];
    [root addSublayer:opaque];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(out, 16, 32, simd_make_float4(0.5f, 0.25f, 0, 0.5f), .01f);
    LightmorphAssertPixel(out, 48, 32, simd_make_float4(0.5f, 1, 0.5f, 1), .01f);

    // Scaling alpha scales the stored color with it.
    matrix = LightmorphColorMatrixIdentity;
    matrix.m44 = 0.5f;
    half.filters = @[ LightmorphColorMatrixFilterWithMatrix(matrix) ];
    opaque.filters = @[ LightmorphColorMatrixFilterWithMatrix(matrix) ];
    out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(out, 16, 32, simd_make_float4(0.25f, 0, 0, 0.25f), .01f);
    LightmorphAssertPixel(out, 48, 32, simd_make_float4(0.25f, 0.25f, 0.25f, 0.5f), .01f);
}

// The straight color is not clamped before premultiplication: red plus alpha on half-transparent
// red stores 0.75 red at 0.5 alpha. The new alpha is: a constant alpha of 1 leaves opaque texels
// as they are instead of doubling their color. The stored result is bounded to [0, 1].
- (void)testStraightColorIsNotClampedButAlphaIs {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphLayer *half = LightmorphColorMatrixSolidLayer(CGRectMake(0, 0, 32, 64), LightmorphHalfRed);
    LightmorphLayer *full = LightmorphColorMatrixSolidLayer(CGRectMake(32, 0, 32, 64), simd_make_float4(0.6f, 0.2f, 0.3f, 1));
    LightmorphColorMatrix redPlusAlpha = LightmorphColorMatrixIdentity;
    redPlusAlpha.m14 = 1;
    LightmorphColorMatrix redTwice = LightmorphColorMatrixIdentity;
    redTwice.m11 = 2;
    half.filters = @[ LightmorphColorMatrixFilterWithMatrix(redPlusAlpha) ];
    full.filters = @[ LightmorphColorMatrixFilterWithMatrix(redTwice) ];
    [root addSublayer:half];
    [root addSublayer:full];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(out, 16, 32, simd_make_float4(0.75f, 0, 0, 0.5f), .01f);
    LightmorphAssertPixel(out, 48, 32, simd_make_float4(1, 0.2f, 0.3f, 1), .01f);

    LightmorphColorMatrix opaque = LightmorphColorMatrixIdentity;
    opaque.m45 = 1;
    LightmorphColorMatrix negativeAlpha = LightmorphColorMatrixIdentity;
    negativeAlpha.m45 = -0.75f;
    half.filters = @[ LightmorphColorMatrixFilterWithMatrix(opaque) ];
    full.filters = @[ LightmorphColorMatrixFilterWithMatrix(negativeAlpha) ];
    out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(out, 16, 32, LightmorphRed, .01f);
    LightmorphAssertPixel(out, 48, 32, simd_make_float4(0.15f, 0.05f, 0.075f, 0.25f), .01f);
}

// A constant alpha reaches the transparent texels of the layer's domain (a clear quadrant of the
// content) and nothing beyond it (the empty bounds around a small child).
- (void)testConstantAlphaReachesTransparentTexels {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphColorMatrix matrix = LightmorphColorMatrixIdentity;
    matrix.m45 = 0.5f;

    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = CGRectMake(16, 16, 32, 32);
    layer.content = [[LightmorphQuadrantContent alloc] initWithPixelSize:CGSizeMake(32, 32) topLeft:LightmorphClear topRight:LightmorphRed bottomLeft:LightmorphHalfRed bottomRight:LightmorphRed];
    layer.filters = @[ LightmorphColorMatrixFilterWithMatrix(matrix) ];
    [root addSublayer:layer];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(out, 24, 24, simd_make_float4(0, 0, 0, 0.5f), .01f);         // clear texel, tinted
    LightmorphAssertPixel(out, 40, 24, LightmorphRed, .01f);                                 // opaque stays opaque
    LightmorphAssertPixel(out, 24, 40, LightmorphRed, .01f);                                 // (1, 0, 0, 0.5) becomes opaque red
    LightmorphAssertPixel(out, 8, 8, LightmorphClear, .01f);                                 // outside the raster
    LightmorphAssertPixel(out, 56, 56, LightmorphClear, .01f);

    LightmorphLayer *root2 = [LightmorphLayer new];
    root2.frame = CGRectMake(0, 0, 64, 64);
    LightmorphLayer *parent = [LightmorphLayer new];
    parent.frame = CGRectMake(16, 16, 32, 32);
    parent.filters = @[ LightmorphColorMatrixFilterWithMatrix(matrix) ];
    [parent addSublayer:LightmorphColorMatrixSolidLayer(CGRectMake(12, 12, 8, 8), LightmorphGreen)];
    [root2 addSublayer:parent];
    out = [[LightmorphTestHarness harnessWithLayer:root2 renderScale:1] render];
    // The matrix keeps its input's domain, so the parent's empty bounds stay clear.
    LightmorphAssertPixel(out, 32, 32, LightmorphGreen, .01f);
    LightmorphAssertPixel(out, 18, 18, LightmorphClear, .01f);
    LightmorphAssertPixel(out, 45, 45, LightmorphClear, .01f);
    LightmorphAssertPixel(out, 14, 14, LightmorphClear, .01f);
    LightmorphAssertPixel(out, 49, 49, LightmorphClear, .01f);
}

// A zero alpha row stores nothing; an inverted alpha makes clear texels opaque black and opaque
// texels clear.
- (void)testAlphaRowRewritesCoverage {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = CGRectMake(16, 16, 32, 32);
    layer.content = [[LightmorphQuadrantContent alloc] initWithPixelSize:CGSizeMake(32, 32) topLeft:LightmorphClear topRight:LightmorphRed bottomLeft:LightmorphHalfRed bottomRight:LightmorphWhite];
    LightmorphColorMatrix zero = LightmorphColorMatrixIdentity;
    zero.m44 = 0;
    layer.filters = @[ LightmorphColorMatrixFilterWithMatrix(zero) ];
    [root addSublayer:layer];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    for (NSUInteger x : {24u, 40u}) {
        for (NSUInteger y : {24u, 40u}) {
            LightmorphAssertPixel(out, x, y, LightmorphClear, .01f);
        }
    }

    LightmorphColorMatrix invert = LightmorphColorMatrixIdentity;
    invert.m44 = -1;
    invert.m45 = 1;
    layer.filters = @[ LightmorphColorMatrixFilterWithMatrix(invert) ];
    out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(out, 24, 24, simd_make_float4(0, 0, 0, 1), .01f);
    LightmorphAssertPixel(out, 40, 24, LightmorphClear, .01f);
    LightmorphAssertPixel(out, 24, 40, LightmorphHalfRed, .01f);
    LightmorphAssertPixel(out, 40, 40, LightmorphClear, .01f);
}

// MARK: - Model

// A non-finite entry is ignored and the previous matrix kept.
- (void)testNonFiniteMatrixIsIgnored {
    LightmorphColorMatrixFilter *filter = [LightmorphColorMatrixFilter new];
    XCTAssertTrue(LightmorphColorMatrixEqualToMatrix(filter.colorMatrix, LightmorphColorMatrixIdentity));
    LightmorphColorMatrix swap = LightmorphSwapRedGreen();
    filter.colorMatrix = swap;
    XCTAssertTrue(LightmorphColorMatrixEqualToMatrix(filter.colorMatrix, swap));
    LightmorphColorMatrix invalid = swap;
    invalid.m35 = NAN;
    filter.colorMatrix = invalid;
    XCTAssertTrue(LightmorphColorMatrixEqualToMatrix(filter.colorMatrix, swap));
    invalid.m35 = INFINITY;
    filter.colorMatrix = invalid;
    XCTAssertTrue(LightmorphColorMatrixEqualToMatrix(filter.colorMatrix, swap));
}

// A matrix change requests a frame and changes the output; an unchanged matrix does not.
- (void)testMatrixChangeRequestsFrame {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphLayer *layer = LightmorphColorMatrixSolidLayer(CGRectMake(24, 24, 16, 16), LightmorphRed);
    LightmorphColorMatrixFilter *filter = LightmorphColorMatrixFilterWithMatrix(LightmorphColorMatrixIdentity);
    layer.filters = @[ filter ];
    [root addSublayer:layer];
    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    LightmorphTestOutput *out = [h render];
    LightmorphAssertPixel(out, 32, 32, LightmorphRed, .01f);
    NSUInteger frames = out.frameCount;
    filter.colorMatrix = LightmorphColorMatrixIdentity;
    [h.renderer renderIfNeeded];
    XCTAssertEqual(out.frameCount, frames, @"no change, no frame");
    filter.colorMatrix = LightmorphSwapRedGreen();
    [h.renderer renderIfNeeded];
    XCTAssertEqual(out.frameCount, frames + 1);
    LightmorphAssertPixel(out, 32, 32, LightmorphGreen, .01f);
}

// A field is not color: the layer is not drawn.
- (void)testFieldInputIsRejected {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphSDFLayer *sdf = [LightmorphSDFLayer new];
    sdf.frame = CGRectMake(8, 8, 48, 48);
    [root addSublayer:sdf];
    sdf.effect = [LightmorphSDFOutputEffect new];
    [sdf addSublayer:LightmorphMakeSDFElement(CGRectMake(8, 8, 32, 32), 4, LightmorphCornerCurveCircular)];
    sdf.filters = @[ LightmorphColorMatrixFilterWithMatrix(LightmorphSwapRedGreen()) ];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(out, 32, 32, LightmorphClear, .01f);
}

// MARK: - Chains and backdrops

// After a blur the matrix maps the blurred raster, halo included.
- (void)testAppliesAfterBlur {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphLayer *layer = LightmorphColorMatrixSolidLayer(CGRectMake(24, 24, 16, 16), LightmorphRed);
    LightmorphBlurFilter *blur = [LightmorphBlurFilter new];
    blur.radius = 2;
    layer.filters = @[ blur, LightmorphColorMatrixFilterWithMatrix(LightmorphSwapRedGreen()) ];
    [root addSublayer:layer];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    simd_float4 centre = [out pixelAtX:32 y:32];
    XCTAssertGreaterThan(centre.w, 0.95f);
    XCTAssertEqualWithAccuracy(centre.y, centre.w, .02f);
    XCTAssertLessThan(centre.x + centre.z, .02f);
    simd_float4 halo = [out pixelAtX:22 y:32];
    XCTAssertGreaterThan(halo.w, 0.05f);
    XCTAssertLessThan(halo.w, 0.5f);
    XCTAssertEqualWithAccuracy(halo.y, halo.w, .02f);
    XCTAssertLessThan(halo.x + halo.z, .02f);
}

// On a backdrop layer the matrix maps the capture beneath the window.
- (void)testBackdropCaptureIsMapped {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 64, 64);
    [root addSublayer:LightmorphColorMatrixSolidLayer(CGRectMake(0, 0, 64, 64), LightmorphGreen)];
    LightmorphBackdropLayer *backdrop = [LightmorphBackdropLayer new];
    backdrop.frame = CGRectMake(24, 24, 16, 16);
    backdrop.filters = @[ LightmorphColorMatrixFilterWithMatrix(LightmorphSwapRedGreen()) ];
    [root addSublayer:backdrop];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(out, 32, 32, LightmorphRed, .01f);
    LightmorphAssertPixel(out, 24, 24, LightmorphRed, .01f);
    LightmorphAssertPixel(out, 39, 39, LightmorphRed, .01f);
    LightmorphAssertPixel(out, 23, 32, LightmorphGreen, .01f);
    LightmorphAssertPixel(out, 40, 32, LightmorphGreen, .01f);
}

// MARK: - Matrix evaluation cases

static simd_float4 LightmorphExpectedColorMatrix(simd_float4 premultiplied, LightmorphColorMatrix m) {
    const float a = premultiplied.w;
    const simd_float3 straight = a > 0.0f ? premultiplied.xyz / a : simd_make_float3(0, 0, 0);
    const simd_float4 src = simd_make_float4(straight, a);
    const simd_float4 mapped = simd_make_float4(
        m.m11 * src.x + m.m12 * src.y + m.m13 * src.z + m.m14 * src.w + m.m15,
        m.m21 * src.x + m.m22 * src.y + m.m23 * src.z + m.m24 * src.w + m.m25,
        m.m31 * src.x + m.m32 * src.y + m.m33 * src.z + m.m34 * src.w + m.m35,
        m.m41 * src.x + m.m42 * src.y + m.m43 * src.z + m.m44 * src.w + m.m45
    );
    const float outAlpha = std::clamp(mapped.w, 0.0f, 1.0f);
    return simd_make_float4(simd_clamp(mapped.xyz * outAlpha, 0.0f, 1.0f), outAlpha);
}

// Analytic evaluation for colorMatrix across six 16 x 16 RGBA test regions:
// (1, 0, 0, 1), (1, 0, 0, 0.5), (0.5, 0.5, 0.5, 1), (0.6, 0.2, 0.3, 1), clear, and (0.2, 0.4, 0.8, 0.25).
- (void)testColorMatrixReferenceCases {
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
        LightmorphColorMatrix matrix;
    } LightmorphColorMatrixCase;
    LightmorphColorMatrix identity = LightmorphColorMatrixIdentity;
    LightmorphColorMatrix greenBias = identity;
    greenBias.m25 = 0.5f;
    LightmorphColorMatrix alphaZero = identity;
    alphaZero.m44 = 0;
    LightmorphColorMatrix redTwice = identity;
    redTwice.m11 = 2;
    LightmorphColorMatrix alphaBias = identity;
    alphaBias.m45 = 0.5f;
    LightmorphColorMatrix half = identity;
    half.m11 = half.m22 = half.m33 = 0.5f;
    LightmorphColorMatrix invertAlpha = identity;
    invertAlpha.m44 = -1;
    invertAlpha.m45 = 1;
    LightmorphColorMatrix redPlusAlpha = identity;
    redPlusAlpha.m14 = 1;
    LightmorphColorMatrix alphaHalf = identity;
    alphaHalf.m44 = 0.5f;
    LightmorphColorMatrix negativeRed = identity;
    negativeRed.m11 = -1;
    negativeRed.m15 = 0.25f;
    LightmorphColorMatrix swap = LightmorphSwapRedGreen();
    LightmorphColorMatrix alphaFromRed = identity;
    alphaFromRed.m41 = 1;
    alphaFromRed.m44 = 0;
    LightmorphColorMatrix greenBiasAlphaHalf = greenBias;
    greenBiasAlphaHalf.m44 = 0.5f;
    LightmorphColorMatrix redBiasAlphaHalf = identity;
    redBiasAlphaHalf.m15 = 0.25f;
    redBiasAlphaHalf.m44 = 0.5f;
    LightmorphColorMatrix alphaMinus = identity;
    alphaMinus.m45 = -0.75f;
    LightmorphColorMatrix alphaFromRedTwice = identity;
    alphaFromRedTwice.m41 = 2;
    alphaFromRedTwice.m44 = 0;
    LightmorphColorMatrix alphaScaled = identity;
    alphaScaled.m44 = 8;
    alphaScaled.m45 = -1;
    const LightmorphColorMatrixCase cases[] = {
        {"identity", identity},
        {"green bias 0.5", greenBias},
        {"alpha row zero", alphaZero},
        {"red x2", redTwice},
        {"alpha bias 0.5", alphaBias},
        {"rgb x0.5", half},
        {"invert alpha", invertAlpha},
        {"red += alpha", redPlusAlpha},
        {"alpha x0.5", alphaHalf},
        {"red = 0.25 - red", negativeRed},
        {"swap R,G", swap},
        {"alpha = red", alphaFromRed},
        {"green bias 0.5 + alpha x0.5", greenBiasAlphaHalf},
        {"red bias 0.25 + alpha x0.5", redBiasAlphaHalf},
        {"alpha - 0.75", alphaMinus},
        {"alpha = 2 red", alphaFromRedTwice},
        {"alpha x8 - 1", alphaScaled},
    };
    for (const LightmorphColorMatrixCase &testCase : cases) {
        LightmorphLayer *root = [LightmorphLayer new];
        root.frame = CGRectMake(0, 0, width, height);
        LightmorphLayer *layer = [LightmorphLayer new];
        layer.frame = root.frame;
        layer.content = [[LightmorphLayerImageContent alloc] initWithCGImage:image];
        layer.filters = @[ LightmorphColorMatrixFilterWithMatrix(testCase.matrix) ];
        [root addSublayer:layer];
        LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
        for (size_t region = 0; region < 6; ++region) {
            simd_float4 actual = [out pixelAtX:region * 16 + 8 y:8];
            simd_float4 expected = LightmorphExpectedColorMatrix(quantizedRegions[region], testCase.matrix);
            XCTAssertTrue(LightmorphPixelEquals(actual, expected, 2.5f / 255.f),
                @"%s, region %zu: (%.4f, %.4f, %.4f, %.4f), expected (%.4f, %.4f, %.4f, %.4f)", testCase.name, region,
                actual.x, actual.y, actual.z, actual.w, expected.x, expected.y, expected.z, expected.w);
        }
    }

    // Alpha saturates to 0 even for diagonal matrices with negative m44, so nothing is stored.
    LightmorphColorMatrix negateRedAlpha = identity;
    negateRedAlpha.m11 = -1;
    negateRedAlpha.m44 = -1;
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, width, height);
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = root.frame;
    layer.content = [[LightmorphLayerImageContent alloc] initWithCGImage:image];
    layer.filters = @[ LightmorphColorMatrixFilterWithMatrix(negateRedAlpha) ];
    [root addSublayer:layer];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    for (size_t region = 0; region < 6; ++region) {
        LightmorphAssertPixel(out, region * 16 + 8, 8, LightmorphClear, .01f);
    }
    CGImageRelease(image);
}

@end
