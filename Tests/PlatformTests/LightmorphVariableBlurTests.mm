//
//  Created by ktiays on 2026/9/13.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include <algorithm>
#include <cmath>
#include <vector>

#import "PlatformTests/LightmorphTestSupport.h"
#import "include/LightmorphVariableBlurFilter.h"
#import "include/LightmorphBackdropLayer.h"
#import "include/LightmorphLayerImageContent.h"
#import "include/LightmorphSDFLayer.h"

@interface LightmorphVariableBlurTests : XCTestCase
@end

@implementation LightmorphVariableBlurTests

static LightmorphLayer *LightmorphVariableBlurSolidLayer(CGRect frame, simd_float4 color) {
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = frame;
    layer.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:frame.size color:color];
    return layer;
}

/// An 8-bit premultiplied sRGB image whose straight RGBA at (x, y) is given by `fill`.
static CGImageRef LightmorphVariableBlurCreateImage(size_t width, size_t height, void (^fill)(size_t x, size_t y, float *rgba)) {
    std::vector<uint8_t> pixels(width * height * 4);
    for (size_t y = 0; y < height; ++y) {
        for (size_t x = 0; x < width; ++x) {
            float c[4] = {0, 0, 0, 0};
            fill(x, y, c);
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
    return image;
}

static LightmorphLayer *LightmorphVariableBlurImageLayer(CGRect frame, CGImageRef image) {
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = frame;
    layer.content = [[LightmorphLayerImageContent alloc] initWithCGImage:image];
    CGImageRelease(image);
    return layer;
}

/// A mask layer of `frame` whose alpha at each of its pixels is `alpha`; black, so any color of it
/// that leaked into the output would show.
static LightmorphLayer *LightmorphVariableBlurMask(CGRect frame, float (^alpha)(size_t x, size_t y)) {
    return LightmorphVariableBlurImageLayer(frame, LightmorphVariableBlurCreateImage((size_t)frame.size.width, (size_t)frame.size.height, ^(size_t x, size_t y, float *rgba) {
        rgba[3] = alpha(x, y);
    }));
}

/// An opaque image: white left of `edge`, black from it on.
static CGImageRef LightmorphVariableBlurStepImage(size_t width, size_t height, size_t edge) {
    return LightmorphVariableBlurCreateImage(width, height, ^(size_t x, size_t, float *rgba) {
        rgba[0] = rgba[1] = rgba[2] = x < edge ? 1 : 0;
        rgba[3] = 1;
    });
}

/// An opaque image of vertical stripes: 4 px white, 4 px black.
static CGImageRef LightmorphVariableBlurStripesImage(size_t width, size_t height) {
    return LightmorphVariableBlurCreateImage(width, height, ^(size_t x, size_t, float *rgba) {
        rgba[0] = rgba[1] = rgba[2] = (x / 4) % 2 ? 1 : 0;
        rgba[3] = 1;
    });
}

static LightmorphVariableBlurFilter *LightmorphVariableBlur(CGFloat radius, LightmorphLayer *mask) {
    LightmorphVariableBlurFilter *filter = [LightmorphVariableBlurFilter new];
    filter.radius = radius;
    mask.compositesInParent = NO;
    filter.mask = mask;
    return filter;
}

/// A variable blur of `radius` under a constant opaque mask, added to `layer` as its sublayer:
/// applies full blur strength everywhere (an unbound mask draws nothing).
static LightmorphVariableBlurFilter *LightmorphVariableBlurOpaque(LightmorphLayer *layer, CGFloat radius) {
    LightmorphLayer *mask = LightmorphVariableBlurMask(
        CGRectMake(0, 0, layer.bounds.size.width, layer.bounds.size.height), ^float(size_t, size_t) {
          return 1;
        }
    );
    [layer addSublayer:mask];
    return LightmorphVariableBlur(radius, mask);
}

/// The Gaussian step response: a white-to-black edge at `edge` seen at pixel `x`.
static double LightmorphVariableBlurStep(double x, double edge, double sigma) {
    return 0.5 * erfc((x + 0.5 - edge) / (sigma * M_SQRT2));
}

/// The Gaussian blur of an opaque span [lo, hi) along one axis, seen at pixel `t`.
static double LightmorphVariableBlurSpan(double t, double lo, double hi, double sigma) {
    return LightmorphVariableBlurStep(t, hi, sigma) - LightmorphVariableBlurStep(t, lo, sigma);
}

struct LightmorphVariableBlurModel {
    double radius = 0;
    double fillRadius = 0;
    double darken = 0, lighten = 0, normal = 0;
    bool normalizes = false;
    bool fade = false;
    int anchorX = 0, anchorY = 0;
};

using LightmorphPixels = std::vector<simd_float4>;

static LightmorphPixels LightmorphVariableBlurModelApply(
    const LightmorphPixels &input,
    int width,
    int height,
    const LightmorphVariableBlurModel &p,
    float (^amount)(int x, int y),
    float (^fillWeight)(int x, int y)
) {
    const bool fills = p.darken > 0 || p.lighten > 0 || p.normal > 0;
    const double largest = std::max(p.radius, fills ? p.fillRadius : 0.0);
    const auto lodForSigma = [](double sigma) {
        return sigma > 0.0 ? 0.5 * std::log2(1.0 + (12.0 / 11.0) * sigma * sigma) : 0.0;
    };
    const int bySide = (int)std::floor(std::log2((double)std::max(width, height))) + 1;
    const int byRadius = largest > 0.0 ? std::max(2, (int)std::ceil(lodForSigma(2.0 * largest)) + 1) : 1;
    const int levels = std::min(bySide, byRadius);
    const double alignment = std::ldexp(1.0, std::min(levels, 6)), outset = 3.0 * largest;
    const int minX = (int)(std::floor((p.anchorX - outset) / alignment) * alignment) - p.anchorX;
    const int minY = (int)(std::floor((p.anchorY - outset) / alignment) * alignment) - p.anchorY;
    const int maxX = (int)(std::ceil((p.anchorX + width + outset) / alignment) * alignment) - p.anchorX;
    const int maxY = (int)(std::ceil((p.anchorY + height + outset) / alignment) * alignment) - p.anchorY;
    const auto half = [](simd_float4 v) {
        const auto unorm16 = [](float c) {
            return (float)(std::lround(std::clamp(c, 0.0f, 1.0f) * 65535.0) / 65535.0);
        };
        return simd_make_float4(unorm16(v.x), unorm16(v.y), unorm16(v.z), unorm16(v.w));
    };

    struct Level {
        int w, h;
        LightmorphPixels texels;

        simd_float4 at(int x, int y) const {
            return texels[std::clamp(y, 0, h - 1) * w + std::clamp(x, 0, w - 1)];
        }

        // Bilinear at texel coordinates (centres at i + 0.5), clamped to the edge.
        simd_float4 sample(double x, double y) const {
            x -= 0.5;
            y -= 0.5;
            const int x0 = (int)std::floor(x), y0 = (int)std::floor(y);
            const float fx = (float)(x - x0), fy = (float)(y - y0);
            return simd_mix(
                simd_mix(at(x0, y0), at(x0 + 1, y0), fx), simd_mix(at(x0, y0 + 1), at(x0 + 1, y0 + 1), fx), fy
            );
        }
    };

    std::vector<Level> chain(1, Level{maxX - minX, maxY - minY, {}});
    chain[0].texels.assign((size_t)chain[0].w * chain[0].h, simd_make_float4(0, 0, 0, 0));
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            chain[0].texels[(size_t)(y - minY) * chain[0].w + (x - minX)] =
                half(input[(size_t)y * width + x]);
        }
    }
    for (int level = 1; level < levels; ++level) {
        const Level &above = chain.back();
        Level next{above.w / 2, above.h / 2, {}};
        next.texels.resize((size_t)next.w * next.h);
        for (int j = 0; j < next.h; ++j) {
            for (int i = 0; i < next.w; ++i) {
                const auto tap = [&](double ox, double oy) {
                    return above.sample(2 * (i + 0.5 + ox), 2 * (j + 0.5 + oy));
                };
                simd_float4 v = 0.25f * tap(0, 0) +
                                0.125f * (tap(-1, 0) + tap(1, 0) + tap(0, -1) + tap(0, 1)) +
                                0.0625f * (tap(-1, -1) + tap(-1, 1) + tap(1, -1) + tap(1, 1));
                next.texels[(size_t)j * next.w + i] = half(v);
            }
        }
        chain.push_back(std::move(next));
    }
    // Trilinear at normalized coordinates and a level of detail clamped to the chain.
    const auto sample = [&](double u, double v, double lod) {
        lod = std::clamp(lod, 0.0, (double)(levels - 1));
        const int l0 = (int)std::floor(lod);
        const int l1 = std::min(l0 + 1, levels - 1);
        const float f = (float)(lod - l0);
        const simd_float4 a = chain[l0].sample(u * chain[l0].w, v * chain[l0].h);
        const simd_float4 b = chain[l1].sample(u * chain[l1].w, v * chain[l1].h);
        return simd_mix(a, b, f);
    };
    LightmorphPixels output((size_t)width * height);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const double m = amount ? amount(x, y) : 1.0;
            const double sigma = 2.0 * p.radius * m;
            const double lod = lodForSigma(sigma);
            const double u = (x + 0.5 - minX) / chain[0].w, v = (y + 0.5 - minY) / chain[0].h;
            simd_float4 blur = sample(u, v, lod);
            if (p.normalizes) {
                const float a = std::max(0.001f, blur.w);
                blur = simd_make_float4(blur.x / a, blur.y / a, blur.z / a, 1);
            }
            if (fills) {
                const double fillLod = lodForSigma(2.0 * p.fillRadius);
                const simd_float4 fill = sample(u, v, fillLod);
                const float fa = std::max(fill.w, 1e-6f), ba = std::max(blur.w, 1e-6f);
                const double weight = fillWeight ? fillWeight(x, y) : 1.0;
                const double darken = weight * p.darken, lighten = weight * p.lighten,
                             normal = weight * p.normal;
                for (int c = 0; c < 3; ++c) {
                    const double color = blur[c] / ba, fillColor = fill[c] / fa;
                    double blended = darken * std::min(color, fillColor) +
                                     lighten * std::max(color, fillColor) + (1 - darken - lighten) * color;
                    blended += normal * (fillColor - blended);
                    blur[c] = (float)(blended * blur.w);
                }
            }
            if (p.fade) {
                const double t = std::clamp(sigma / 0.25, 0.0, 1.0);
                blur *= (float)(t * t * (3.0 - 2.0 * t));
            }
            output[(size_t)y * width + x] = blur;
        }
    }
    return output;
}

/// The premultiplied pixels of an opaque or translucent 8-bit image as `LightmorphVariableBlurCreateImage`
/// stores them.
static LightmorphPixels
LightmorphVariableBlurPixels(size_t width, size_t height, void (^fill)(size_t x, size_t y, float *rgba)) {
    LightmorphPixels pixels(width * height);
    for (size_t y = 0; y < height; ++y) {
        for (size_t x = 0; x < width; ++x) {
            float c[4] = {0, 0, 0, 0};
            fill(x, y, c);
            pixels[y * width + x] = simd_make_float4(
                lroundf(c[0] * c[3] * 255) / 255.0f,
                lroundf(c[1] * c[3] * 255) / 255.0f,
                lroundf(c[2] * c[3] * 255) / 255.0f,
                lroundf(c[3] * 255) / 255.0f
            );
        }
    }
    return pixels;
}

/// Asserts that the output's pixels over `width` x `height` from (`x0`, `y0`) equal the model's
/// within `tolerance`.
- (void)_assertOutput:(LightmorphTestOutput *)out
              matches:(const LightmorphPixels &)model
                width:(int)width
               height:(int)height
                    x:(NSUInteger)x0
                    y:(NSUInteger)y0
            tolerance:(float)tolerance
                label:(NSString *)label {
    float worst = 0;
    int worstX = 0, worstY = 0;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const simd_float4 difference =
                simd_abs([out pixelAtX:x0 + x y:y0 + y] - model[(size_t)y * width + x]);
            const float largest = simd_reduce_max(difference);
            if (largest > worst) {
                worst = largest;
                worstX = x;
                worstY = y;
            }
        }
    }
    XCTAssertLessThanOrEqual(
        worst, tolerance, @"%@: largest difference %.4f at (%d, %d)", label, worst, worstX, worstY
    );
}

/// The largest difference between the lightest and darkest straight red over `count` pixels from
/// `x0` (the straight color is unaffected by the fade at the raster's edges).
static float LightmorphVariableBlurContrast(LightmorphTestOutput *out, NSUInteger x0, NSUInteger count, NSUInteger y) {
    float lo = 1, hi = 0;
    for (NSUInteger x = x0; x < x0 + count; ++x) {
        const simd_float4 pixel = [out pixelAtX:x y:y];
        const float value = pixel.w > 0 ? pixel.x / pixel.w : 0;
        lo = std::min(lo, value);
        hi = std::max(hi, value);
    }
    return hi - lo;
}

// MARK: - The kernel

// At full strength the variable blur reads the binomial mip chain at sigma = 2 * radius. Verifies the GPU
// output against the CPU pyramid model and checks step-response symmetry and monotonicity.
- (void)testFullStrengthMatchesPyramidModel {
    LIGHTMORPH_REQUIRE_METAL();
    for (CGFloat radius : {2.0, 4.0}) {
        LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 256, 64);
        LightmorphLayer *layer = LightmorphVariableBlurImageLayer(root.frame, LightmorphVariableBlurStepImage(256, 64, 128));
        layer.filters = @[ LightmorphVariableBlurOpaque(layer, radius) ];
        [root addSublayer:layer];
        LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
        LightmorphVariableBlurModel blur;
        blur.radius = radius;
        const LightmorphPixels model = LightmorphVariableBlurModelApply(
            LightmorphVariableBlurPixels(
                256,
                64,
                ^(size_t x, size_t, float *rgba) {
                  rgba[0] = rgba[1] = rgba[2] = x < 128 ? 1 : 0;
                  rgba[3] = 1;
                }
            ),
            256,
            64,
            blur,
            nil,
            nil
        );
        [self _assertOutput:out
                    matches:model
                      width:256
                     height:64
                          x:0
                          y:0
                  tolerance:0.01f
                      label:[NSString stringWithFormat:@"radius %.0f", radius]];
        if (radius == 2) {
            for (NSUInteger i = 1; i < 24; ++i) {
                const float prev = [out pixelAtX:116 + i - 1 y:32].x;
                const float curr = [out pixelAtX:116 + i y:32].x;
                XCTAssertLessThanOrEqual(curr, prev + 0.005f, @"monotonic at x = %lu", (unsigned long)(116 + i));
            }
            for (NSUInteger i = 0; i < 12; ++i) {
                const float left = [out pixelAtX:116 + i y:32].x;
                const float right = [out pixelAtX:139 - i y:32].x;
                XCTAssertEqualWithAccuracy(left + right, 1.0f, 0.02f, @"symmetric at pair %lu", (unsigned long)i);
            }
        }
    }
}

// The chain is aligned on the target's pixel grid, not the raster's origin. A layer at x = 37
// matches the model anchored at 37, and differs from one anchored at its own origin.
- (void)testChainAlignsToTheTargetsPixelGrid {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 320, 64);
    LightmorphLayer *layer =
        LightmorphVariableBlurImageLayer(CGRectMake(37, 0, 256, 64), LightmorphVariableBlurStepImage(256, 64, 100));
    layer.filters = @[ LightmorphVariableBlurOpaque(layer, 16) ];
    [root addSublayer:layer];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphVariableBlurModel blur;
    blur.radius = 16;
    const LightmorphPixels input = LightmorphVariableBlurPixels(256, 64, ^(size_t x, size_t, float *rgba) {
      rgba[0] = rgba[1] = rgba[2] = x < 100 ? 1 : 0;
      rgba[3] = 1;
    });
    blur.anchorX = 37;
    [self _assertOutput:out
                matches:LightmorphVariableBlurModelApply(input, 256, 64, blur, nil, nil)
                  width:256
                 height:64
                      x:37
                      y:0
              tolerance:0.01f
                  label:@"anchored at 37"];
    const LightmorphPixels target = LightmorphVariableBlurModelApply(input, 256, 64, blur, nil, nil);
    blur.anchorX = 0;
    const LightmorphPixels raster = LightmorphVariableBlurModelApply(input, 256, 64, blur, nil, nil);
    // The anchor moves the coarse levels' texels by 5 pixels; the output is the target-anchored
    // model's, not the raster-anchored one's, over the row's sum of differences.
    double fromTarget = 0, fromRaster = 0, between = 0;
    for (int x = 0; x < 256; ++x) {
        const float value = [out pixelAtX:37 + x y:32].x;
        fromTarget += std::fabs(value - target[32 * 256 + x].x);
        fromRaster += std::fabs(value - raster[32 * 256 + x].x);
        between += std::fabs(target[32 * 256 + x].x - raster[32 * 256 + x].x);
    }
    XCTAssertGreaterThan(between, 0.1, @"the two anchors differ on this row");
    XCTAssertLessThan(
        fromTarget,
        fromRaster,
        @"closer to the target-anchored chain (%.4f against %.4f)",
        fromTarget,
        fromRaster
    );
}

- (void)testLargeRadiusKeepsEveryLevel {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 1024, 16);
    LightmorphLayer *layer = LightmorphVariableBlurImageLayer(root.frame, LightmorphVariableBlurStepImage(1024, 16, 512));
    layer.filters = @[ LightmorphVariableBlurOpaque(layer, 160) ];
    [root addSublayer:layer];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphVariableBlurModel blur;
    blur.radius = 160;
    const LightmorphPixels model = LightmorphVariableBlurModelApply(
        LightmorphVariableBlurPixels(
            1024,
            16,
            ^(size_t x, size_t, float *rgba) {
              rgba[0] = rgba[1] = rgba[2] = x < 512 ? 1 : 0;
              rgba[3] = 1;
            }
        ),
        1024,
        16,
        blur,
        nil,
        nil
    );
    [self _assertOutput:out matches:model width:1024 height:16 x:0 y:0 tolerance:0.01f label:@"radius 160"];
}

// Under a scale the layer's raster lies in its space (`rastersInLayerSpace`) and its chain in that
// space's pixels, which share no grid with the target's: the chain aligns on the scaled space's own
// grid, where a layer at x = 37 lies at 37, wherever the container is placed. Moving the container
// by whole pixels moves the output by as many, unchanged.
- (void)testScaledSpaceChainAlignsToTheSpacesGrid {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 352, 32);
    LightmorphLayer *container = [LightmorphLayer new];
    container.frame = CGRectMake(80, 0, 160, 32);
    container.transform = CATransform3DMakeScale(2, 1, 1);
    LightmorphLayer *layer =
        LightmorphVariableBlurImageLayer(CGRectMake(37, 0, 96, 32), LightmorphVariableBlurStepImage(96, 32, 40));
    LightmorphVariableBlurFilter *filter = LightmorphVariableBlurOpaque(layer, 8);
    filter.normalizesEdges = YES;
    layer.filters = @[ filter ];
    [container addSublayer:layer];
    [root addSublayer:container];
    LightmorphTestOutput *placed = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphVariableBlurModel blur;
    blur.radius = 8;
    blur.normalizes = true;
    const LightmorphPixels input = LightmorphVariableBlurPixels(96, 32, ^(size_t x, size_t, float *rgba) {
      rgba[0] = rgba[1] = rgba[2] = x < 40 ? 1 : 0;
      rgba[3] = 1;
    });
    // The layer's 96 pixels magnified over 74 to 266, sampled as the per-axis test does.
    const auto distance = [&](const LightmorphPixels &model) {
        double total = 0;
        for (int x = 82; x < 258; ++x) {
            const double source = (x - 74 + 0.5) / 2 - 0.5;
            const int left = std::clamp((int)std::floor(source), 0, 95), right = std::min(left + 1, 95);
            const float f = (float)(source - std::floor(source));
            total += std::fabs(
                [placed pixelAtX:x y:16].x -
                ((1 - f) * model[16 * 96 + left].x + f * model[16 * 96 + right].x)
            );
        }
        return total;
    };
    blur.anchorX = 37;
    const double fromSpace = distance(LightmorphVariableBlurModelApply(input, 96, 32, blur, nil, nil));
    blur.anchorX = 74;
    const double fromTarget = distance(LightmorphVariableBlurModelApply(input, 96, 32, blur, nil, nil));
    XCTAssertLessThan(
        fromSpace,
        fromTarget,
        @"closer to the chain anchored in the scaled space (%.4f against %.4f)",
        fromSpace,
        fromTarget
    );

    container.position = CGPointMake(container.position.x + 3, container.position.y);
    LightmorphTestOutput *moved = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    for (int x = 0; x < 349; ++x) {
        XCTAssertEqual([moved pixelAtX:x + 3 y:16].x, [placed pixelAtX:x y:16].x, @"x = %d", x);
    }
}

// Under a non-uniform scale the variable blur is drawn projected: blurred in local
// layer pixels, then resampled bilinearly.
- (void)testPerAxisScaleBlursInTheLayersPixels {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 256, 32);
    LightmorphLayer *container = [LightmorphLayer new];
    container.frame = CGRectMake(64, 0, 128, 32);
    container.transform = CATransform3DMakeScale(2, 1, 1);
    LightmorphLayer *layer =
        LightmorphVariableBlurImageLayer(CGRectMake(0, 0, 128, 32), LightmorphVariableBlurStepImage(128, 32, 64));
    LightmorphVariableBlurFilter *filter = LightmorphVariableBlurOpaque(layer, 4);
    filter.normalizesEdges = YES;
    layer.filters = @[ filter ];
    [container addSublayer:layer];
    [root addSublayer:container];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphVariableBlurModel blur;
    blur.radius = 4;
    blur.normalizes = true;
    const LightmorphPixels model = LightmorphVariableBlurModelApply(
        LightmorphVariableBlurPixels(
            128,
            32,
            ^(size_t x, size_t, float *rgba) {
              rgba[0] = rgba[1] = rgba[2] = x < 64 ? 1 : 0;
              rgba[3] = 1;
            }
        ),
        128,
        32,
        blur,
        nil,
        nil
    );
    for (int x = 8; x < 248; ++x) {
        const double source = (x + 0.5) / 2 - 0.5;
        const int left = std::clamp((int)std::floor(source), 0, 127), right = std::min(left + 1, 127);
        const float f = (float)(source - std::floor(source));
        const float expected = (1 - f) * model[16 * 128 + left].x + f * model[16 * 128 + right].x;
        XCTAssertEqualWithAccuracy([out pixelAtX:x y:16].x, expected, 0.02, @"x = %d", x);
    }
}

// The mask's alpha scales the radius whose level of detail the pixel reads.
- (void)testMaskAlphaScalesTheRadius {
    LIGHTMORPH_REQUIRE_METAL();
    for (float alpha : {0.5f, 0.25f, 1.0f}) {
        LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 256, 64);
        LightmorphLayer *layer = LightmorphVariableBlurImageLayer(root.frame, LightmorphVariableBlurStepImage(256, 64, 128));
        LightmorphLayer *mask = LightmorphVariableBlurMask(root.frame, ^float(size_t, size_t) { return alpha; });
        [layer addSublayer:mask];
        layer.filters = @[ LightmorphVariableBlur(8, mask) ];
        [root addSublayer:layer];
        LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
        LightmorphVariableBlurModel blur;
        blur.radius = 8;
        const float quantized = lroundf(alpha * 255) / 255.0f;
        const LightmorphPixels model = LightmorphVariableBlurModelApply(
            LightmorphVariableBlurPixels(
                256,
                64,
                ^(size_t x, size_t, float *rgba) {
                  rgba[0] = rgba[1] = rgba[2] = x < 128 ? 1 : 0;
                  rgba[3] = 1;
                }
            ),
            256,
            64,
            blur,
            ^float(int, int) {
              return quantized;
            },
            nil
        );
        [self _assertOutput:out
                    matches:model
                      width:256
                     height:64
                          x:0
                          y:0
                  tolerance:0.01f
                      label:[NSString stringWithFormat:@"alpha %.2f", alpha]];
    }
}

- (void)testBlurFillBlendModes {
    LIGHTMORPH_REQUIRE_METAL();
    struct Case {
        CGFloat lighten, darken, normal;
        float maskAlpha;
    };

    for (const Case blend :
         {Case{0, 0, 1, 1},
          Case{1, 0, 0, 1},
          Case{0, 1, 0, 1},
          Case{0.6, 0.4, 0.25, 1},
          Case{0.8, 0.6, 0, 1},
          Case{0, 0, 1, 0.5f}}) {
        LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 512, 64);
        LightmorphLayer *layer = LightmorphVariableBlurImageLayer(root.frame, LightmorphVariableBlurStepImage(512, 64, 256));
        LightmorphVariableBlurFilter *filter = LightmorphVariableBlurOpaque(layer, 0.1);
        filter.normalizesEdges = YES;
        filter.fillRadius = 4;
        filter.fillLightenOpacity = blend.lighten;
        filter.fillDarkenOpacity = blend.darken;
        filter.fillNormalOpacity = blend.normal;
        if (blend.maskAlpha < 1) {
            LightmorphLayer *mask = LightmorphVariableBlurMask(root.frame, ^float(size_t, size_t) { return blend.maskAlpha; });
            mask.compositesInParent = NO;
            [layer addSublayer:mask];
            filter.fillMask = mask;
        }
        layer.filters = @[ filter ];
        [root addSublayer:layer];
        LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
        LightmorphVariableBlurModel blur;
        blur.radius = 0.1;
        blur.normalizes = true;
        blur.fillRadius = 4;
        const double sum = blend.lighten + blend.darken;
        blur.lighten = sum > 1 ? blend.lighten / sum : blend.lighten;
        blur.darken = sum > 1 ? blend.darken / sum : blend.darken;
        blur.normal = blend.normal;
        const float weight = blend.maskAlpha < 1 ? lroundf(blend.maskAlpha * 255) / 255.0f : 1;
        const LightmorphPixels model = LightmorphVariableBlurModelApply(
            LightmorphVariableBlurPixels(
                512,
                64,
                ^(size_t x, size_t, float *rgba) {
                  rgba[0] = rgba[1] = rgba[2] = x < 256 ? 1 : 0;
                  rgba[3] = 1;
                }
            ),
            512,
            64,
            blur,
            nil,
            ^float(int, int) {
              return weight;
            }
        );
        [self _assertOutput:out
                    matches:model
                      width:512
                     height:64
                          x:0
                          y:0
                  tolerance:0.01f
                      label:[NSString stringWithFormat:@"blend (%.1f, %.1f, %.2f, %.2f)",
                                                       blend.lighten,
                                                       blend.darken,
                                                       blend.normal,
                                                       blend.maskAlpha]];
    }
}

// The blur gathers with the destination pixel's own amount: across a mask step the sharp side is
// untouched to the last pixel and the blurred side is fully blurred past its first level texel
// (two pixels at a 6 px deviation), which averages in the sharp side.
- (void)testSharpRegionStaysUntouchedAcrossAMaskStep {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 256, 64);
    LightmorphLayer *plain = LightmorphVariableBlurImageLayer(root.frame, LightmorphVariableBlurStripesImage(256, 64));
    [root addSublayer:plain];
    LightmorphTestOutput *reference = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    [plain removeFromSuperlayer];
    LightmorphLayer *layer = LightmorphVariableBlurImageLayer(root.frame, LightmorphVariableBlurStripesImage(256, 64));
    LightmorphLayer *mask = LightmorphVariableBlurMask(root.frame, ^float(size_t x, size_t) { return x < 128 ? 0.0f : 1.0f; });
    [layer addSublayer:mask];
    layer.filters = @[ LightmorphVariableBlur(3, mask) ];
    [root addSublayer:layer];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    for (NSUInteger x = 0; x < 128; ++x) {
        LightmorphAssertPixel(out, x, 32, [reference pixelAtX:x y:32], 0.005f);
    }
    for (NSUInteger x = 130; x < 224; ++x) {
        XCTAssertEqualWithAccuracy([out pixelAtX:x y:32].x, 0.5f, 0.06f, @"x = %lu is blurred flat", (unsigned long)x);
    }
    XCTAssertEqualWithAccuracy([out pixelAtX:128 y:32].x, 0.5f, 0.2f, @"the first level texel mixes the sharp side in");
}

// Detail of a sharp region below a mask step must not ride through the blurred rows above as
// streaks: the sharp rows are blurred across the pass as strongly as the rows that gather them,
// while their own pixels stay exact.
- (void)testSharpRowsBelowAMaskStepDoNotStreak {
    LIGHTMORPH_REQUIRE_METAL();
    for (CGFloat radius : {8.0, 16.0, 24.0}) {
        LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 256, 256);
        LightmorphLayer *layer = LightmorphVariableBlurImageLayer(root.frame, LightmorphVariableBlurCreateImage(256, 256, ^(size_t x, size_t y, float *rgba) {
            // 12 px strokes at a period of 32, 12 to 62 px below the step at row 128.
            const bool stroke = y >= 140 && y < 190 && (x % 32) < 12;
            rgba[0] = stroke ? 1 : 0.65f; rgba[1] = stroke ? 1 : 0.3f; rgba[2] = stroke ? 1 : 0.9f;
            rgba[3] = 1;
        }));
        LightmorphLayer *mask = LightmorphVariableBlurMask(root.frame, ^float(size_t, size_t y) { return y < 128 ? 1 : 0; });   // the rows above the step are blurred
        [layer addSublayer:mask];
        layer.filters = @[ LightmorphVariableBlur(radius, mask) ];
        [root addSublayer:layer];
        LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
        for (NSUInteger y = 140; y < 190; y += 10) {
            // White strokes over red 0.65: a contrast of 0.35 is the untouched value.
            XCTAssertEqualWithAccuracy(LightmorphVariableBlurContrast(out, 32, 128, y), 0.35f, 0.01f, @"the sharp rows keep their strokes (row %lu)", (unsigned long)y);
        }
        for (NSUInteger y = 96; y < 128; y += 4) {
            XCTAssertLessThan(LightmorphVariableBlurContrast(out, 32, 128, y), 0.03f, @"radius %.0f, row %lu", radius, (unsigned long)y);
        }
    }
}

// Outside the mask's frame the amount is zero; inside a mask child smaller than the layer the
// blur applies. Without a mask the whole raster is blurred.
- (void)testMaskFrameBoundsTheBlur {
    LIGHTMORPH_REQUIRE_METAL();
    for (BOOL masked : {YES, NO}) {
        LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 256, 64);
        LightmorphLayer *layer = LightmorphVariableBlurImageLayer(root.frame, LightmorphVariableBlurStripesImage(256, 64));
        LightmorphLayer *mask = nil;
        if (masked) {
            mask = LightmorphVariableBlurMask(CGRectMake(96, 0, 64, 64), ^float(size_t, size_t) { return 1; });
            [layer addSublayer:mask];
        }
        layer.filters = @[ LightmorphVariableBlur(3, mask) ];
        [root addSublayer:layer];
        LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
        XCTAssertEqualWithAccuracy(LightmorphVariableBlurContrast(out, 112, 32, 32), 0, 0.06, @"under the mask");
        if (masked) {
            XCTAssertGreaterThan(LightmorphVariableBlurContrast(out, 32, 48, 32), 0.98f, @"left of the mask");
            XCTAssertGreaterThan(LightmorphVariableBlurContrast(out, 176, 48, 32), 0.98f, @"right of the mask");
        } else {
            XCTAssertEqualWithAccuracy(LightmorphVariableBlurContrast(out, 32, 48, 32), 0, 0.06);
            XCTAssertEqualWithAccuracy(LightmorphVariableBlurContrast(out, 176, 48, 32), 0, 0.06);
        }
    }
}

// MARK: - Edges

// The blur reads transparency beyond the raster: a raster's edge fades, confined to the frame.
// Normalised, the raster is opaque to its edge, a translucent raster becomes its straight color, and
// where the blurred alpha is zero the result is opaque black.
- (void)testEdgesFadeUnlessNormalized {
    LIGHTMORPH_REQUIRE_METAL();
    for (BOOL normalized : {NO, YES}) {
        LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 256, 64);
        LightmorphLayer *layer = LightmorphVariableBlurSolidLayer(CGRectMake(64, 16, 128, 32), LightmorphWhite);
        LightmorphVariableBlurFilter *blur = LightmorphVariableBlurOpaque(layer, 4);
        blur.normalizesEdges = normalized;
        layer.filters = @[ blur ];
        [root addSublayer:layer];
        LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
        LightmorphAssertPixel(out, 63, 32, LightmorphClear, 0.005f);
        LightmorphAssertPixel(out, 192, 32, LightmorphClear, 0.005f);
        LightmorphAssertPixel(out, 128, 15, LightmorphClear, 0.005f);
        if (normalized) {
            for (NSUInteger x : {64u, 65u, 96u, 128u, 191u}) {
                LightmorphAssertPixel(out, x, 32, LightmorphWhite, 0.005f);
                LightmorphAssertPixel(out, x, 16, LightmorphWhite, 0.005f);
            }
        } else {
            // Transparency beyond the raster fades its edges as the blur chain reads outside bounds.
            LightmorphVariableBlurModel model;
            model.radius = 4;
            const LightmorphPixels expected = LightmorphVariableBlurModelApply(
                LightmorphVariableBlurPixels(
                    128,
                    32,
                    ^(size_t, size_t, float *rgba) {
                      rgba[0] = rgba[1] = rgba[2] = rgba[3] = 1;
                    }
                ),
                128,
                32,
                model,
                nil,
                nil
            );
            [self _assertOutput:out
                        matches:expected
                          width:128
                         height:32
                              x:64
                              y:16
                      tolerance:0.01f
                          label:@"not normalized"];
        }
    }
    // A uniform half-alpha orange raster normalised is opaque orange.
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 256, 64);
    LightmorphLayer *orange = LightmorphVariableBlurSolidLayer(CGRectMake(64, 16, 128, 32), simd_make_float4(0.5f, 0.25f, 0, 0.5f));
    LightmorphVariableBlurFilter *blur = LightmorphVariableBlurOpaque(orange, 4);
    blur.normalizesEdges = YES;
    orange.filters = @[ blur ];
    [root addSublayer:orange];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(out, 128, 32, simd_make_float4(1, 0.5f, 0, 1), 0.01f);
    LightmorphAssertPixel(out, 64, 16, simd_make_float4(1, 0.5f, 0, 1), 0.01f);
    // An image with a 32 px transparent border: deep in the border the blurred alpha is zero.
    [orange removeFromSuperlayer];
    LightmorphLayer *bordered = LightmorphVariableBlurImageLayer(CGRectMake(64, 16, 128, 32), LightmorphVariableBlurCreateImage(128, 32, ^(size_t x, size_t y, float *rgba) {
        rgba[0] = 1; rgba[1] = 0.5f; rgba[2] = 0;
        rgba[3] = (x >= 32 && x < 96 && y >= 8 && y < 24) ? 1 : 0;
    }));
    bordered.filters = @[ LightmorphVariableBlurOpaque(bordered, 1) ];
    ((LightmorphVariableBlurFilter *)bordered.filters.firstObject).normalizesEdges = YES;
    [root addSublayer:bordered];
    out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(out, 66, 32, simd_make_float4(0, 0, 0, 1), 0.005f);
    LightmorphAssertPixel(out, 128, 32, simd_make_float4(1, 0.5f, 0, 1), 0.01f);
    LightmorphAssertPixel(out, 63, 32, LightmorphClear, 0.005f);
}

// With `fade` the result is scaled by smoothstep(0, 0.25, sigma): nothing is drawn where the
// mask is transparent, and the fade reaches one smoothly by sigma = 0.25 px.
- (void)testFadeFollowsTheRadius {
    LIGHTMORPH_REQUIRE_METAL();
    for (BOOL fade : {NO, YES}) {
        LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 256, 64);
        LightmorphLayer *layer = LightmorphVariableBlurSolidLayer(CGRectMake(64, 16, 128, 32), simd_make_float4(1, 0.5f, 0, 1));
        float (^ramp)(size_t, size_t) = ^float(size_t x, size_t) {
          return x < 32 ? 0 : x >= 96 ? 1 : (x - 32) / 64.0f;
        };
        LightmorphLayer *mask = LightmorphVariableBlurMask(CGRectMake(0, 0, 128, 32), ramp);
        [layer addSublayer:mask];
        LightmorphVariableBlurFilter *filter = LightmorphVariableBlur(2, mask);
        filter.fade = fade;
        layer.filters = @[ filter ];
        [root addSublayer:layer];
        LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
        LightmorphVariableBlurModel blur;
        blur.radius = 2;
        blur.fade = fade;
        const LightmorphPixels model = LightmorphVariableBlurModelApply(
            LightmorphVariableBlurPixels(
                128,
                32,
                ^(size_t, size_t, float *rgba) {
                  rgba[0] = 1;
                  rgba[1] = 0.5f;
                  rgba[2] = 0;
                  rgba[3] = 1;
                }
            ),
            128,
            32,
            blur,
            ^float(int x, int y) {
              return lroundf(ramp((size_t)x, (size_t)y) * 255) / 255.0f;
            },
            nil
        );
        [self _assertOutput:out
                    matches:model
                      width:128
                     height:32
                          x:64
                          y:16
                  tolerance:0.01f
                      label:fade ? @"fade" : @"no fade"];
        if (fade) {
            LightmorphAssertPixel(out, 80, 32, LightmorphClear, 0.005f);
        }
    }
}

// Unlike `LightmorphBlurFilter`, the output never leaves the raster: no halo, and the interior fades
// toward the edges instead.
- (void)testOutputStaysWithinTheFrame {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphLayer *layer = LightmorphVariableBlurSolidLayer(CGRectMake(24, 24, 16, 16), LightmorphRed);
    layer.filters = @[ LightmorphVariableBlurOpaque(layer, 4) ];
    [root addSublayer:layer];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    for (NSUInteger x : {0u, 16u, 23u, 40u, 48u, 63u}) {
        LightmorphAssertPixel(out, x, 32, LightmorphClear, 0.005f);
        LightmorphAssertPixel(out, 32, x, LightmorphClear, 0.005f);
    }
    simd_float4 centre = [out pixelAtX:32 y:32];
    XCTAssertGreaterThan(centre.w, 0.3f); XCTAssertLessThan(centre.w, 0.95f);
    XCTAssertEqualWithAccuracy(centre.x, centre.w, 0.01, @"red stays red");
    XCTAssertLessThan([out pixelAtX:24 y:24].w, centre.w);
}

// Where the mask is transparent the level of detail is zero and the four reads land on the pixel's
// own texel: the input passes through unchanged; normalised, as its straight color; with `fade`,
// not at all.
- (void)testZeroAmountReadsTheInput {
    LIGHTMORPH_REQUIRE_METAL();

    struct Case {
        BOOL fade, normalizes;
        simd_float4 expected;
    };

    for (const Case c :
         {Case{NO, NO, simd_make_float4(0.5f, 0, 0, 0.5f)},
          Case{NO, YES, simd_make_float4(1, 0, 0, 1)},
          Case{YES, NO, LightmorphClear}}) {
        LightmorphLayer *root = [LightmorphLayer new];
        root.frame = CGRectMake(0, 0, 64, 64);
        LightmorphLayer *layer =
            LightmorphVariableBlurSolidLayer(CGRectMake(24, 24, 16, 16), simd_make_float4(0.5f, 0, 0, 0.5f));
        LightmorphLayer *mask = LightmorphVariableBlurMask(CGRectMake(0, 0, 16, 16), ^float(size_t, size_t) {
          return 0;
        });
        [layer addSublayer:mask];
        LightmorphVariableBlurFilter *blur = LightmorphVariableBlur(4, mask);
        blur.fade = c.fade;
        blur.normalizesEdges = c.normalizes;
        layer.filters = @[ blur ];
        [root addSublayer:layer];
        LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
        for (NSUInteger x : {24u, 32u, 39u}) {
            LightmorphAssertPixel(out, x, x, c.expected, 0.005f);
        }
        LightmorphAssertPixel(out, 23, 32, LightmorphClear, 0.005f);
    }
}

// MARK: - Backdrop layers

// A window over a seam blends the two sides it captures; composited over the target, its edges,
// where the blur reads transparency beyond the capture, show the target, so the frame stays opaque;
// outside the window nothing changes, and at the target's edge too. A mask child is read, not
// drawn.
- (void)testBackdropBlendsWhatItCaptures {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    [root addSublayer:LightmorphVariableBlurSolidLayer(CGRectMake(0, 0, 32, 64), LightmorphRed)];
    [root addSublayer:LightmorphVariableBlurSolidLayer(CGRectMake(32, 0, 32, 64), LightmorphBlue)];
    LightmorphBackdropLayer *window = [LightmorphBackdropLayer new];
    window.frame = CGRectMake(24, 0, 16, 64);
    LightmorphLayer *mask = LightmorphVariableBlurSolidLayer(CGRectMake(0, 0, 16, 64), LightmorphWhite);
    [window addSublayer:mask];
    window.filters = @[ LightmorphVariableBlur(2, mask) ];
    [root addSublayer:window];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    simd_float4 seam = [out pixelAtX:31 y:32];
    XCTAssertGreaterThan(seam.x, 0.3f); XCTAssertLessThan(seam.x, 0.7f);
    XCTAssertGreaterThan(seam.z, 0.3f); XCTAssertLessThan(seam.z, 0.7f);
    XCTAssertEqualWithAccuracy(seam.w, 1.0f, 0.005f);
    XCTAssertLessThan(seam.y, 0.01f, @"the white mask is not drawn");
    simd_float4 left = [out pixelAtX:24 y:32];
    XCTAssertGreaterThan(left.x, 0.95f);
    XCTAssertEqualWithAccuracy(left.w, 1.0f, 0.005f);
    simd_float4 right = [out pixelAtX:39 y:32];
    XCTAssertGreaterThan(right.z, 0.95f);
    XCTAssertEqualWithAccuracy(right.w, 1.0f, 0.005f);
    for (NSUInteger x : {24u, 31u, 39u}) {
        XCTAssertEqualWithAccuracy([out pixelAtX:x y:0].w, 1.0f, 0.005f, @"the window's top edge stays opaque");
        XCTAssertEqualWithAccuracy([out pixelAtX:x y:63].w, 1.0f, 0.005f);
    }
    LightmorphAssertPixel(out, 16, 32, LightmorphRed, 0.005f);
    LightmorphAssertPixel(out, 47, 32, LightmorphBlue, 0.005f);

    LightmorphLayer *root2 = [LightmorphLayer new]; root2.frame = CGRectMake(0, 0, 64, 64);
    [root2 addSublayer:LightmorphVariableBlurSolidLayer(CGRectMake(0, 0, 64, 64), LightmorphGreen)];
    LightmorphBackdropLayer *corner = [LightmorphBackdropLayer new];
    corner.frame = CGRectMake(0, 0, 16, 16);
    corner.filters = @[ LightmorphVariableBlurOpaque(corner, 2) ];
    [root2 addSublayer:corner];
    out = [[LightmorphTestHarness harnessWithLayer:root2 renderScale:1] render];
    for (NSUInteger x : {0u, 8u, 15u}) {
        for (NSUInteger y : {0u, 8u, 15u}) {
            LightmorphAssertPixel(out, x, y, LightmorphGreen, 0.02f);
        }
    }
}

// A window with a drawn child and normalized edges stays
// smooth where the window, the child or the target's edge cuts the blur short: the blur reads only
// the window's capture and divides by the coverage inside it, so the sharp target never shows through.
// The steepest legitimate slope is the child's edge, 0.02 per pixel.
- (void)testBackdropWithChildAtTheTargetEdgeShowsNoSeam {
    LIGHTMORPH_REQUIRE_METAL();
    const CGRect windows[] = { CGRectMake(40, 30, 80, 60), CGRectMake(100, 30, 80, 60), CGRectMake(-20, 40, 80, 60), CGRectMake(-20, -20, 200, 160) };
    for (const CGRect &frame : windows) {
        LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 160, 120);
        LightmorphLayer *ground = [LightmorphLayer new]; ground.frame = root.frame;
        ground.content = [[LightmorphQuadrantContent alloc] initWithPixelSize:root.frame.size topLeft:LightmorphBlue topRight:LightmorphRed bottomLeft:LightmorphGreen bottomRight:LightmorphWhite];
        [root addSublayer:ground];
        LightmorphBackdropLayer *window = [LightmorphBackdropLayer new];
        window.frame = frame;
        [window addSublayer:LightmorphVariableBlurSolidLayer(CGRectMake(24, 20, 32, 20), LightmorphWhite)];
        LightmorphVariableBlurFilter *blur = LightmorphVariableBlurOpaque(window, 10); // a 60 pt reach
        blur.normalizesEdges = YES;
        window.filters = @[ blur ];
        [root addSublayer:window];
        LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
        const CGRect visible = CGRectIntersection(frame, root.frame);
        // The child is drawn unblurred over the blurred buffer (the blur is the group's merged
        // filter), so its own edge is left out.
        const CGRect child = CGRectOffset(CGRectMake(24, 20, 32, 20), frame.origin.x, frame.origin.y);
        float largestStep = 0;
        for (NSUInteger y = CGRectGetMinY(visible); y + 1 < CGRectGetMaxY(visible); ++y) {
            for (NSUInteger x = CGRectGetMinX(visible); x + 1 < CGRectGetMaxX(visible); ++x) {
                if (CGRectIntersectsRect(CGRectMake((CGFloat)x - 1, (CGFloat)y - 1, 3, 3), child) &&
                    !CGRectContainsRect(child, CGRectMake((CGFloat)x - 1, (CGFloat)y - 1, 3, 3))) {
                    continue;
                }
                simd_float4 here = [out pixelAtX:x y:y], right = [out pixelAtX:x + 1 y:y], below = [out pixelAtX:x y:y + 1];
                largestStep = std::max({ largestStep, simd_reduce_max(simd_abs(here - right)), simd_reduce_max(simd_abs(here - below)) });
            }
        }
        XCTAssertLessThan(largestStep, 0.03f, @"window %@", NSStringFromRect(frame));
    }
}

// A backdrop's variable blur reads only its capture: blue just outside the window never reaches the window's red,
// whose edges are normalised by the coverage inside.
- (void)testBackdropBlurReadsNothingBeyondItsBounds {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 160, 120);
    LightmorphLayer *ground = LightmorphVariableBlurSolidLayer(root.frame, LightmorphRed);
    [root addSublayer:ground];
    [root addSublayer:LightmorphVariableBlurSolidLayer(CGRectMake(100, 0, 60, 120), LightmorphBlue)];
    [root addSublayer:LightmorphVariableBlurSolidLayer(CGRectMake(0, 0, 160, 30), LightmorphBlue)];
    LightmorphBackdropLayer *window = [LightmorphBackdropLayer new];
    window.frame = CGRectMake(40, 30, 60, 40);
    LightmorphVariableBlurFilter *blur = LightmorphVariableBlurOpaque(window, 4);
    blur.normalizesEdges = YES;
    window.filters = @[ blur ];
    [root addSublayer:window];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:2] render];
    for (const CGPoint point :
         {CGPointMake(99.5, 50), CGPointMake(70, 30.5), CGPointMake(99.5, 30.5), CGPointMake(70, 50)}) {
        LightmorphAssertPixel(out, (NSUInteger)(point.x * 2), (NSUInteger)(point.y * 2), LightmorphRed, 0.02f);
    }
}

// MARK: - Large deviations

// A deviation of 32 px is blurred three halvings down; the step response stays a Gaussian.
- (void)testLargeDeviationsUseTheReducedLevels {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 512, 256);
    LightmorphLayer *layer = LightmorphVariableBlurImageLayer(root.frame, LightmorphVariableBlurStepImage(512, 256, 256));
    layer.filters = @[ LightmorphVariableBlurOpaque(layer, 16) ];
    [root addSublayer:layer];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    for (NSUInteger x = 128; x < 384; x += 2) {
        simd_float4 pixel = [out pixelAtX:x y:128];
        XCTAssertEqualWithAccuracy(pixel.x, LightmorphVariableBlurStep(x, 256, 32), 0.03, @"x = %lu", (unsigned long)x);
        XCTAssertGreaterThan(pixel.w, 0.98f);
    }
}

// Along a mask ramp the level of detail rises continuously through the chain's levels.
- (void)testRampMaskFollowsTheChain {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 512, 64);
    LightmorphLayer *layer = LightmorphVariableBlurImageLayer(root.frame, LightmorphVariableBlurStripesImage(512, 64));
    float (^ramp)(size_t, size_t) = ^float(size_t x, size_t) {
      return x / 511.0f;
    };
    LightmorphLayer *mask = LightmorphVariableBlurMask(root.frame, ramp);
    [layer addSublayer:mask];
    LightmorphVariableBlurFilter *filter = LightmorphVariableBlur(12, mask);
    filter.normalizesEdges = YES;
    layer.filters = @[ filter ];
    [root addSublayer:layer];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphVariableBlurModel blur;
    blur.radius = 12;
    blur.normalizes = true;
    const LightmorphPixels model = LightmorphVariableBlurModelApply(
        LightmorphVariableBlurPixels(
            512,
            64,
            ^(size_t x, size_t, float *rgba) {
              rgba[0] = rgba[1] = rgba[2] = (x / 4) % 2 ? 1 : 0;
              rgba[3] = 1;
            }
        ),
        512,
        64,
        blur,
        ^float(int x, int y) {
          return lroundf(ramp((size_t)x, (size_t)y) * 255) / 255.0f;
        },
        nil
    );
    [self _assertOutput:out matches:model width:512 height:64 x:0 y:0 tolerance:0.01f label:@"ramp"];
    // Independently of the model, the contrast never rises by more than 0.01 from one 16-pixel
    // window to the next, radii of 6 to 12 px leave no ripple, and the tail is flat. Below r = 2
    // the shader reads level log2(1 + r / 2), so even the ramp's first 0.03 of mask softens
    // 4-pixel stripes.
    float previous = 2;
    for (NSUInteger x0 = 0; x0 < 512; x0 += 16) {
        const float contrast = LightmorphVariableBlurContrast(out, x0, 16, 32);
        XCTAssertLessThanOrEqual(contrast, previous + 0.01f, @"column %lu", (unsigned long)x0);
        previous = contrast;
    }
    XCTAssertLessThan(
        LightmorphVariableBlurContrast(out, 128, 128, 32), 0.02f, @"radii of 6 to 12 px leave no ripple"
    );
    XCTAssertGreaterThan(
        LightmorphVariableBlurContrast(out, 0, 16, 32), 0.96f, @"nearly sharp where the mask is nearly clear"
    );
    XCTAssertLessThan(LightmorphVariableBlurContrast(out, 400, 96, 32), 0.03f, @"flat where the mask is opaque");
}

// MARK: - Invalidation and rejected inputs

// Radius, mask and edge changes request a frame and change the output.
- (void)testParameterChangesRequestFrames {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphLayer *layer = LightmorphVariableBlurSolidLayer(CGRectMake(24, 24, 16, 16), LightmorphRed);
    LightmorphVariableBlurFilter *blur = LightmorphVariableBlurOpaque(layer, 1);
    layer.filters = @[ blur ];
    [root addSublayer:layer];
    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    LightmorphTestOutput *out = [h render];
    const float narrow = [out pixelAtX:24 y:32].w;
    NSUInteger frames = out.frameCount;
    [h.renderer renderIfNeeded];
    XCTAssertEqual(out.frameCount, frames, @"no request, no frame");
    blur.radius = 4;
    [h.renderer renderIfNeeded];
    XCTAssertEqual(out.frameCount, frames + 1);
    XCTAssertLessThan([out pixelAtX:24 y:32].w, narrow - 0.05f);
    blur.normalizesEdges = YES;
    [h.renderer renderIfNeeded];
    XCTAssertEqual(out.frameCount, frames + 2);
    LightmorphAssertPixel(out, 24, 32, LightmorphRed, 0.005f);
    LightmorphLayer *mask = LightmorphVariableBlurMask(CGRectMake(0, 0, 16, 16), ^float(size_t, size_t) { return 0; });
    [layer addSublayer:mask];
    mask.compositesInParent = NO;
    blur.mask = mask;
    [h.renderer renderIfNeeded];
    XCTAssertGreaterThanOrEqual(out.frameCount, frames + 3);
    LightmorphAssertPixel(out, 24, 32, LightmorphRed, 0.005f);
    LightmorphAssertPixel(out, 32, 32, LightmorphRed, 0.005f);
    blur.radius = -4;
    XCTAssertEqual(blur.radius, 0);
    blur.radius = NAN;
    XCTAssertEqual(blur.radius, 0, @"a non-finite radius is ignored");
}

// Without a mask, an active variable blur draws nothing (a backdrop leaves background content intact).
// With zero radius and no active blur fill, the filter is a no-op and the layer draws unchanged.
- (void)testWithoutAMaskDrawsNothing {
    LIGHTMORPH_REQUIRE_METAL();

    struct Case {
        CGFloat radius, fillRadius, normal, lighten;
        bool drawn;
    };

    for (const Case c :
         {Case{8, 0, 0, 0, false},
          Case{0, 8, 1, 0, false},
          Case{0, 8, 0, 1, false},
          Case{0, 8, 0, 0, true},
          Case{0, 0, 0, 0, true}}) {
        LightmorphLayer *root = [LightmorphLayer new];
        root.frame = CGRectMake(0, 0, 64, 64);
        LightmorphLayer *layer = LightmorphVariableBlurSolidLayer(CGRectMake(16, 16, 32, 32), LightmorphRed);
        LightmorphVariableBlurFilter *filter = LightmorphVariableBlur(c.radius, nil);
        filter.fillRadius = c.fillRadius;
        filter.fillNormalOpacity = c.normal;
        filter.fillLightenOpacity = c.lighten;
        layer.filters = @[ filter ];
        [root addSublayer:layer];
        LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
        LightmorphAssertPixel(out, 32, 32, c.drawn ? LightmorphRed : LightmorphClear, 0.005f);
    }
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphLayer *beneath = LightmorphVariableBlurImageLayer(root.frame, LightmorphVariableBlurStepImage(64, 64, 32));
    [root addSublayer:beneath];
    LightmorphBackdropLayer *backdrop = [LightmorphBackdropLayer new];
    backdrop.frame = root.frame;
    backdrop.filters = @[ LightmorphVariableBlur(8, nil) ];
    [root addSublayer:backdrop];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(out, 31, 32, LightmorphWhite, 0.005f);
    LightmorphAssertPixel(out, 32, 32, simd_make_float4(0, 0, 0, 1), 0.005f);
}

// A field is not color: the layer is not drawn.
- (void)testFieldInputIsRejected {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphSDFLayer *sdf = [LightmorphSDFLayer new]; sdf.frame = CGRectMake(8, 8, 48, 48); [root addSublayer:sdf];
    sdf.effect = [LightmorphSDFOutputEffect new];
    [sdf addSublayer:LightmorphMakeSDFElement(CGRectMake(8, 8, 32, 32), 4, LightmorphCornerCurveCircular)];
    sdf.filters = @[ LightmorphVariableBlur(4, nil) ];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(out, 32, 32, LightmorphClear, 0.005f);
}

@end
