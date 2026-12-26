//
//  Created by ktiays on 2026/9/5.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "PlatformTests/LightmorphTestSupport.h"
#import "include/LightmorphLayerImageContent.h"
#import "include/LightmorphGlassBackgroundFilter.h"
#import "include/LightmorphBackdropLayer.h"
#import "include/LightmorphSDFLayer.h"

@interface LightmorphCountingImage : LightmorphLayerImageContent
@property NSUInteger atlasWrites;
@property CGSize lastSlotSize;
@property NSMutableSet<id<MTLTexture>> *standaloneTextures;
@end
@implementation LightmorphCountingImage
- (BOOL)renderContentToTexture:(id<MTLTexture>)texture atlasRect:(CGRect)rect inContext:(LightmorphRenderContext *)context {
    _atlasWrites++;
    _lastSlotSize = rect.size;
    return [super renderContentToTexture:texture atlasRect:rect inContext:context];
}
- (id<MTLTexture>)standaloneTextureForTargetPixelSize:(CGSize)size inContext:(LightmorphRenderContext *)context {
    id<MTLTexture> texture = [super standaloneTextureForTargetPixelSize:size inContext:context];
    if (!_standaloneTextures) _standaloneTextures = [NSMutableSet set];
    if (texture) [_standaloneTextures addObject:texture];
    return texture;
}
@end

@interface LightmorphRenderingRegressionTests : XCTestCase
@end
@implementation LightmorphRenderingRegressionTests

- (void)testStandaloneSelectionPrecedesAtlasAndSharesAcrossSizes {
    LIGHTMORPH_REQUIRE_METAL();
    CGImageRef image = LightmorphCreateTestImage(256, 256, LightmorphTestImageChecker);
    LightmorphCountingImage *content = [[LightmorphCountingImage alloc] initWithCGImage:image]; CGImageRelease(image);
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 512, 256);
    // Large use appears first: resource selection must consider the entire frame.
    LightmorphLayer *large = [LightmorphLayer new]; large.frame = CGRectMake(0, 0, 256, 256); large.content = content;
    LightmorphLayer *small = [LightmorphLayer new]; small.frame = CGRectMake(300, 0, 32, 32); small.content = content;
    // Both sample trilinearly, so the minified use's mip chain serves the large one too.
    large.minificationFilter = LightmorphLayerContentFilterTrilinear;
    small.minificationFilter = LightmorphLayerContentFilterTrilinear;
    [root addSublayer:large]; [root addSublayer:small];
    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:2];
    [h render];
    XCTAssertEqual(content.atlasWrites, 0u);
    XCTAssertEqual(content.standaloneTextures.count, 1u);
    [small removeFromSuperlayer]; content.scale = 1.5;
    [h render];
    XCTAssertEqual(content.atlasWrites, 0u);
    XCTAssertEqual(content.standaloneTextures.count, 1u);
}

- (void)testImageAtlasKeepsNativePixelsAtRetinaScale {
    LIGHTMORPH_REQUIRE_METAL();
    CGImageRef image = LightmorphCreateTestImage(32, 32, LightmorphTestImageGradient);
    LightmorphCountingImage *content = [[LightmorphCountingImage alloc] initWithCGImage:image]; CGImageRelease(image);
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 32, 32); root.content = content;
    [[LightmorphTestHarness harnessWithLayer:root renderScale:2] render];
    XCTAssertEqual(content.lastSlotSize.width, 32);
    XCTAssertEqual(content.lastSlotSize.height, 32);
}

- (void)testImageScaleInvalidatesLayoutWithoutReupload {
    LIGHTMORPH_REQUIRE_METAL();
    CGImageRef image = LightmorphCreateTestImage(32, 32, LightmorphTestImageGradient);
    LightmorphCountingImage *content = [[LightmorphCountingImage alloc] initWithCGImage:image]; CGImageRelease(image);
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    root.content = content; root.contentGravity = LightmorphLayerContentGravityTopLeft;
    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:2];
    LightmorphTestOutput *out = [h render];
    XCTAssertEqual(content.atlasWrites, 1u);
    NSUInteger frames = out.frameCount;
    content.scale = 2;
    [h.renderer renderIfNeeded];
    XCTAssertEqual(out.frameCount, frames + 1);
    XCTAssertEqual(content.atlasWrites, 1u);
    XCTAssertGreaterThan([out pixelAtX:30 y:8].w, .99);
    XCTAssertLessThan([out pixelAtX:34 y:8].w, .01);
    h.renderer.renderScale = 3; [h.renderer renderIfNeeded];
    XCTAssertEqual(out.frameCount, frames + 2);
    XCTAssertEqual(content.atlasWrites, 1u);
}

- (void)testMipmapLevelsKeepTheImageFormat {
    LIGHTMORPH_REQUIRE_METAL();
    CGImageRef image = LightmorphCreateTestImage(256, 256, LightmorphTestImageChecker);
    LightmorphCountingImage *content = [[LightmorphCountingImage alloc] initWithCGImage:image]; CGImageRelease(image);
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 32, 32); root.content = content;
    root.minificationFilter = LightmorphLayerContentFilterTrilinear;
    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1]; [h render];
    id<MTLTexture> texture = content.standaloneTextures.anyObject;
    XCTAssertNotNil(texture);
    XCTAssertEqual(texture.pixelFormat, MTLPixelFormatBGRA8Unorm);
    XCTAssertEqual(texture.mipmapLevelCount, 9u);
    LightmorphTextureReadback *mip = [[LightmorphTextureReadback alloc] initWithTexture:texture device:h.device mipLevel:texture.mipmapLevelCount - 1];
    const double level = [mip pixelAtX:0 y:0].x * 255.0;
    XCTAssertEqualWithAccuracy(level, std::round(level), 1e-3);
    XCTAssertEqualWithAccuracy(level, 127.5, 0.5 + 1e-3);
}

- (void)testImageCanBeSharedByRenderersAndDevices {
    LIGHTMORPH_REQUIRE_METAL();
    CGImageRef image = LightmorphCreateTestImage(64, 64, LightmorphTestImageChecker);
    LightmorphCountingImage *content = [[LightmorphCountingImage alloc] initWithCGImage:image]; CGImageRelease(image);
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 8, 8); root.content = content;
    root.minificationFilter = LightmorphLayerContentFilterTrilinear;
    LightmorphBackdropLayer *panel = [LightmorphBackdropLayer new]; panel.frame = root.frame; [root addSublayer:panel];
    LightmorphSDFLayer *sdf = [LightmorphSDFLayer new];
    sdf.frame = root.frame;
    sdf.effect = [LightmorphSDFOutputEffect new];
    [sdf addSublayer:LightmorphMakeSDFCircle(CGPointMake(4, 4), 2)];
    [panel addSublayer:sdf];
    LightmorphGlassBackgroundFilter *glass = [LightmorphGlassBackgroundFilter new];
    {
        auto configuration = glass.innerRefraction;
        configuration.amount = 0;
        glass.innerRefraction = configuration;
    }
    glass.shape = sdf;
    panel.filters = @[glass];
    // Iterate the actual available devices; on a single-GPU host also exercise new renderers.
    #if TARGET_OS_OSX
    NSArray<id<MTLDevice>> *devices = MTLCopyAllDevices();
    #else
    NSArray<id<MTLDevice>> *devices = @[MTLCreateSystemDefaultDevice()];
    #endif
    for (id<MTLDevice> device in devices) {
        for (int pass = 0; pass < 2; ++pass) {
            LightmorphLayerRenderer *renderer = [[LightmorphLayerRenderer alloc] initWithDevice:device];
            renderer.waitsForCompletion = YES;
            LightmorphTestOutput *out = [LightmorphTestOutput new]; renderer.layer = root; renderer.output = out;
            [renderer renderIfNeeded];
            XCTAssertEqualWithAccuracy([out pixelAtX:4 y:4].x, .5f, .01f);
        }
    }
    XCTAssertEqual(content.standaloneTextures.count, devices.count);
    XCTAssertEqual(content.atlasWrites, 0u);
}

- (void)testPartialFieldDoesNotRefractItsRectangularBoundary {
    LIGHTMORPH_REQUIRE_METAL();
    for (double scale : {1.0, 1.5, 2.0}) for (double phase : {0.0, 0.5, 1.0, 1.25}) {
        LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 128, 96);
        CGImageRef image = LightmorphCreateTestImage(128, 128, LightmorphTestImageGradient);
        LightmorphLayer *bg = [LightmorphLayer new]; bg.frame = root.frame; bg.content = [[LightmorphLayerImageContent alloc] initWithCGImage:image]; CGImageRelease(image);
        [root addSublayer:bg];
        LightmorphBackdropLayer *panel = [LightmorphBackdropLayer new]; panel.frame = root.frame; [root addSublayer:panel];
        LightmorphSDFLayer *sdf = [LightmorphSDFLayer new];
        sdf.frame = root.frame;
        sdf.effect = [LightmorphSDFOutputEffect new];
        // Bounds-based element rectangle offset by phase.
        [sdf addSublayer:LightmorphMakeSDFElement(CGRectMake(27 + phase, 29 + phase, 72, 36), 12, LightmorphCornerCurveCircular)];
        [panel addSublayer:sdf];
        LightmorphGlassBackgroundFilter *glass = [LightmorphGlassBackgroundFilter new];
        {
            auto configuration = glass.innerRefraction;
            configuration.amount = 16;
            glass.innerRefraction = configuration;
        }
        glass.shape = sdf;
        panel.filters = @[glass];
        LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:scale];
        LightmorphTestOutput *output = [h render]; NSData *refracted = [output.readback copy];
        {
            auto configuration = glass.innerRefraction;
            configuration.amount = 0;
            glass.innerRefraction = configuration;
        }
        output = [h render];
        NSData *original = output.readback;
        const uint8_t *a = (const uint8_t *)refracted.bytes, *b = (const uint8_t *)original.bytes;
        NSUInteger bad = 0;
        for (NSUInteger y = 0; y < output.texture.height; ++y) for (NSUInteger x = 0; x < output.texture.width; ++x) {
            double px = (x + .5) / scale, py = (y + .5) / scale;
            // Outside even the shape's bounding box, with a two-point AA margin.
            if (px >= 25 + phase && px <= 101 + phase && py >= 27 + phase && py <= 67 + phase) continue;
            for (int c = 0; c < 4; ++c) if (abs(a[(y * output.texture.width + x) * 4 + c] - b[(y * output.texture.width + x) * 4 + c]) > 1) { bad++; break; }
        }
        XCTAssertEqual(bad, 0u, @"scale %.2f phase %.2f", scale, phase);
    }
}

// An empty shape draws no glass; the panel's own content still draws on top with the inherited opacity.
- (void)testEmptyShapeLeavesForegroundAndOpacityUntouched {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64); root.opacity = .5;
    LightmorphLayer *panel = [LightmorphLayer new]; panel.frame = root.frame; [root addSublayer:panel];
    LightmorphBackdropLayer *backdrop = [LightmorphBackdropLayer new]; backdrop.frame = root.frame; [panel addSublayer:backdrop];
    LightmorphSDFLayer *sdf = [LightmorphSDFLayer new];
    sdf.frame = root.frame;
    sdf.effect = [LightmorphSDFOutputEffect new];
    [backdrop addSublayer:sdf];
    LightmorphGlassBackgroundFilter *glass = [LightmorphGlassBackgroundFilter new]; glass.shape = sdf; backdrop.filters = @[glass];
    LightmorphLayer *fg = [LightmorphLayer new]; fg.frame = root.frame; fg.opacity = .5;
    fg.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(64, 64) color:LightmorphRed]; [panel addSublayer:fg];
    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1.5];
    simd_float4 expected = { .25, 0, 0, .25 };
    LightmorphAssertPixel([h render], 30, 30, expected, 1.0f / 255);
    // With an element the glass draws its face, opaque even over the transparent backdrop, under
    // the half-opaque foreground and the root's opacity.
    LightmorphSDFElementLayer *element = LightmorphMakeSDFElement(CGRectMake(10, 10, 44, 44), 8, LightmorphCornerCurveCircular);
    [sdf addSublayer:element];
    LightmorphAssertPixel([h render], 30, 30, simd_make_float4(0.25, 0, 0, 0.5), 1.0f / 255);
    [element removeFromSuperlayer];
    LightmorphAssertPixel([h render], 30, 30, expected, 1.0f / 255);
}

- (void)testGlassUsesMipmapsForBackground {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 32, 32);
    CGImageRef image = LightmorphCreateTestImage(256, 256, LightmorphTestImageChecker);
    LightmorphLayer *bg = [LightmorphLayer new]; bg.frame = root.frame; bg.content = [[LightmorphLayerImageContent alloc] initWithCGImage:image]; CGImageRelease(image); [root addSublayer:bg];
    // The glass filter's own mip chain is under test; the checkerboard reaches it averaged.
    bg.minificationFilter = LightmorphLayerContentFilterTrilinear;
    LightmorphSDFLayer *sdf = [LightmorphSDFLayer new];
    sdf.frame = root.frame;
    sdf.effect = [LightmorphSDFOutputEffect new];
    [sdf addSublayer:LightmorphMakeSDFElement(CGRectMake(4, 4, 24, 24), 6, LightmorphCornerCurveCircular)];
    LightmorphBackdropLayer *panel = [LightmorphBackdropLayer new]; panel.frame = root.frame; [root addSublayer:panel];
    [panel addSublayer:sdf];
    LightmorphGlassBackgroundFilter *glass = [LightmorphGlassBackgroundFilter new]; glass.shape = sdf; panel.filters = @[glass];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1.5] render];
    for (NSUInteger y = 3; y < 44; y += 3) for (NSUInteger x = 3; x < 44; x += 3) {
        simd_float4 p = [out pixelAtX:x y:y];
        XCTAssertEqualWithAccuracy(p.x, .5f, .08f, @"(%lu, %lu)", x, y);
    }
}

- (void)testGlassRimTracksCircularProfileDuringSubpixelMotion {
    LIGHTMORPH_REQUIRE_METAL();
    CGImageRef image = LightmorphCreateTestImage(1024, 1024, LightmorphTestImageGradient);
    LightmorphLayerImageContent *content = [[LightmorphLayerImageContent alloc] initWithCGImage:image]; CGImageRelease(image);
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 128, 96); root.content = content;
    LightmorphSDFLayer *shape = [LightmorphSDFLayer new];
    shape.frame = root.frame;
    shape.effect = [LightmorphSDFOutputEffect new];
    [root addSublayer:shape];
    LightmorphSDFElementLayer *circle = LightmorphMakeSDFCircle(CGPointMake(96.25 - 35, 48.25), 35);
    [shape addSublayer:circle];
    LightmorphGlassBackgroundFilter *glass = [LightmorphGlassBackgroundFilter new]; glass.shape = shape;
    {
        auto configuration = glass.innerRefraction;
        configuration.height = 12;
        configuration.amount = -32;
        glass.innerRefraction = configuration;
    }
    root.filters = @[glass];
    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:2];
    h.output.pixelFormat = MTLPixelFormatRGBA16Unorm;
    double previous = 0;
    for (int phase = 0; phase < 4; ++phase) {
        double depthPx = .05 + phase * .25;
        const CGPoint center = CGPointMake(96.25 - 35 + depthPx / 2, 48.25);
        circle.frame = CGRectMake(center.x - 35, center.y - 35, 70, 70);
        simd_float4 p = [[h render] pixelAtX:192 y:96];
        XCTAssertGreaterThan(p.w, .4f);
        double lookupPx = (p.z / p.w) * 256;
        XCTAssertTrue(isfinite(lookupPx));
        double t = depthPx / 24.0;
        double expectedLookup = 192.5 - 64.0 * (1.0 - sqrt(t * (2.0 - t)));
        XCTAssertEqualWithAccuracy(lookupPx, expectedLookup, 1.0);
        if (phase > 0) {
            XCTAssertGreaterThanOrEqual(lookupPx, previous - 0.05);
        }
        previous = lookupPx;
    }
}

// The default path samples the pixel centre once, then applies analytic coverage.
// Moving that lookup across a color boundary changes color without changing coverage.
- (void)testGlassRimUsesCenterColorAndIndependentCoverage {
    LIGHTMORPH_REQUIRE_METAL();
    CGImageRef image = LightmorphCreateTestImage(1024, 1024, LightmorphTestImageHalves);
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 128, 96);
    root.content = [[LightmorphLayerImageContent alloc] initWithCGImage:image]; CGImageRelease(image);
    LightmorphSDFLayer *shape = [LightmorphSDFLayer new];
    shape.frame = root.frame;
    shape.effect = [LightmorphSDFOutputEffect new];
    [root addSublayer:shape];
    [shape addSublayer:LightmorphMakeSDFCircle(CGPointMake(67.225, 48.25), 35)];
    LightmorphGlassBackgroundFilter *glass = [LightmorphGlassBackgroundFilter new]; glass.shape = shape;
    {
        auto configuration = glass.innerRefraction;
        configuration.height = 12;
        glass.innerRefraction = configuration;
    }
    root.filters = @[glass];
    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:2];
    h.output.pixelFormat = MTLPixelFormatRGBA16Unorm;
    for (double amount : {-33.0, -35.0}) {
        {
            auto configuration = glass.innerRefraction;
            configuration.amount = amount;
            glass.innerRefraction = configuration;
        }
        simd_float4 p = [[h render] pixelAtX:64 y:96];
        XCTAssertEqualWithAccuracy(p.w, .55, .02);
        if (amount == -33.0) {
            XCTAssertGreaterThan(p.x / p.w, .99f);
            XCTAssertLessThan(p.z / p.w, .01f);
        } else {
            XCTAssertLessThan(p.x / p.w, .01f);
            XCTAssertGreaterThan(p.z / p.w, .99f);
        }
        XCTAssertEqualWithAccuracy(p.x + p.z, p.w, .001);
    }
}

- (void)testGlassRefractionDepthTransitionHasNoPixelHoles {
    LIGHTMORPH_REQUIRE_METAL();
    CGImageRef image = LightmorphCreateTestImage(1024, 1024, LightmorphTestImageChecker, 128);
    LightmorphLayerImageContent *content = [[LightmorphLayerImageContent alloc] initWithCGImage:image];
    CGImageRelease(image);
    for (double scale : {1.0, 1.5, 2.0}) for (double phase : {0.0, 0.25, 0.5, 1.25}) {
        LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 128, 96);
        root.content = content;
        LightmorphSDFLayer *sdf = [LightmorphSDFLayer new];
        sdf.frame = root.frame;
        sdf.effect = [LightmorphSDFOutputEffect new];
        [sdf addSublayer:LightmorphMakeSDFCircle(CGPointMake(64 + phase, 48 + phase), 35)];
        LightmorphBackdropLayer *panel = [LightmorphBackdropLayer new]; panel.frame = root.frame; [root addSublayer:panel];
        [panel addSublayer:sdf];
        LightmorphGlassBackgroundFilter *glass = [LightmorphGlassBackgroundFilter new]; glass.shape = sdf;
        {
            auto configuration = glass.innerRefraction;
            configuration.height = 12;
            configuration.amount = 32;
            glass.innerRefraction = configuration;
        }
        panel.filters = @[glass];
        LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:scale];
        LightmorphTestOutput *out = [h render]; NSData *filtered = [out.readback copy];
        [panel removeFromSuperlayer]; out = [h render];
        const uint8_t *a = (const uint8_t *)filtered.bytes;
        NSUInteger bad = 0, checked = 0;
        for (NSUInteger y = 0; y < out.texture.height; ++y) for (NSUInteger x = 0; x < out.texture.width; ++x) {
            double px = (x + .5) / scale, py = (y + .5) / scale;
            double depth = 35 - hypot(px - 64 - phase, py - 48 - phase);
            // Just beyond the refraction band's inner edge the lookup is the identity and must stay so.
            if (depth < 12.5 || depth > 14) continue;
            // Stay in a flat check with room for the footprint of the pixels around the join.
            // A wrong coarse mip blends neighbouring checks to grey at this internal join.
            double cellX = fmod(px, 16), cellY = fmod(py, 12);
            if (cellX < 3 || cellX > 13 || cellY < 3 || cellY > 9) continue;
            simd_float4 expected = [out pixelAtX:x y:y];
            NSUInteger i = (y * out.texture.width + x) * 4;
            if (abs(a[i] - lround(expected.z * 255)) > 1 ||
                abs(a[i+1] - lround(expected.y * 255)) > 1 ||
                abs(a[i+2] - lround(expected.x * 255)) > 1 || a[i+3] != 255) ++bad;
            ++checked;
        }
        XCTAssertGreaterThan(checked, 50u);
        XCTAssertEqual(bad, 0u, @"depth transition scale %.2f phase %.2f", scale, phase);
    }
}

- (void)testZeroRefractionMatchesDirectImageAtEveryPixel {
    LIGHTMORPH_REQUIRE_METAL();
    // Several-pixel checks distinguish incorrect mip levels; one-texel checks average to
    // the same grey at every mip and cannot expose a corrupt footprint.
    CGImageRef image = LightmorphCreateTestImage(1024, 1024, LightmorphTestImageChecker, 32);
    LightmorphLayerImageContent *content = [[LightmorphLayerImageContent alloc] initWithCGImage:image]; CGImageRelease(image);
    for (double scale : {1.0, 1.5, 2.0}) for (double phase : {0.0, 0.25, 0.5, 1.25}) {
        LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 128, 96); root.content = content;
        LightmorphSDFLayer *sdf = [LightmorphSDFLayer new];
        sdf.frame = root.frame;
        sdf.effect = [LightmorphSDFOutputEffect new];
        [sdf addSublayer:LightmorphMakeSDFCircle(CGPointMake(64 + phase, 48 + phase), 35)];
        LightmorphBackdropLayer *panel = [LightmorphBackdropLayer new]; panel.frame = root.frame; [root addSublayer:panel];
        [panel addSublayer:sdf];
        LightmorphGlassBackgroundFilter *glass = [LightmorphGlassBackgroundFilter new]; glass.shape = sdf;
        {
            auto configuration = glass.innerRefraction;
            configuration.height = 12;
            configuration.amount = 0;
            glass.innerRefraction = configuration;
        }
        panel.filters = @[glass];
        LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:scale];
        NSData *filtered = [[h render].readback copy];
        [panel removeFromSuperlayer];
        NSData *direct = [h render].readback;
        const uint8_t *a = (const uint8_t *)filtered.bytes, *b = (const uint8_t *)direct.bytes;
        NSUInteger bad = 0; int maximum = 0;
        for (NSUInteger i = 0; i < direct.length; ++i) {
            int error = abs(a[i] - b[i]); maximum = MAX(maximum, error); if (error > 1) ++bad;
        }
        XCTAssertEqual(bad, 0u, @"scale %.2f phase %.2f max channel error %d", scale, phase, maximum);
    }
}

// An invalid shape is a failure, not an empty panel: the chain is skipped, the backdrop and the
// siblings stay, and the panel recovers once the shape is valid. A shape under the default
// visualization effect draws color instead of a distance field, which the glass rejects.
- (void)testInvalidShapeSkipsGlassAndCanRecover {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 80, 64);
    // Left half red, right half blue; the color boundary lands at panel-local x = 20.
    LightmorphLayer *bg = [LightmorphLayer new]; bg.frame = CGRectMake(4, 0, 64, 64);
    bg.content = [[LightmorphQuadrantContent alloc] initWithPixelSize:CGSizeMake(64, 64) topLeft:LightmorphRed topRight:LightmorphBlue bottomLeft:LightmorphRed bottomRight:LightmorphBlue];
    [root addSublayer:bg];
    LightmorphLayer *sibling = [LightmorphLayer new]; sibling.frame = CGRectMake(0, 0, 8, 8);
    sibling.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(8, 8) color:LightmorphGreen]; [root addSublayer:sibling];
    LightmorphBackdropLayer *panel = [LightmorphBackdropLayer new]; panel.frame = CGRectMake(16, 0, 64, 64); [root addSublayer:panel];
    LightmorphSDFLayer *sdf = [LightmorphSDFLayer new];
    sdf.frame = CGRectMake(0, 0, 64, 64);
    // One point inside the circle's left edge lies at panel-local x = 13.
    LightmorphSDFElementLayer *element = LightmorphMakeSDFCircle(CGPointMake(32, 32), 20);
    [sdf addSublayer:element];
    [panel addSublayer:sdf];
    LightmorphGlassBackgroundFilter *glass = [LightmorphGlassBackgroundFilter new]; glass.shape = sdf; panel.filters = @[glass];
    // Sample across the color boundary while remaining inside the background.
    {
        auto configuration = glass.innerRefraction;
        configuration.amount = -12;
        glass.innerRefraction = configuration;
    }
    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    LightmorphAssertPixel([h render], 29, 32, LightmorphRed, 1.0f / 255);
    LightmorphAssertPixel(h.output, 2, 2, LightmorphGreen, 1.0f / 255);
    LightmorphAssertPixel(h.output, 60, 32, LightmorphBlue, 1.0f / 255);
    // The shape becomes a field: the refraction reaches across the color boundary.
    sdf.effect = [LightmorphSDFOutputEffect new];
    simd_float4 refracted = [[h render] pixelAtX:29 y:32];
    XCTAssertGreaterThan(refracted.z, refracted.x);
    XCTAssertEqualWithAccuracy(refracted.w, 1.0f, 1.0f / 255);
    [element removeFromSuperlayer];
    LightmorphAssertPixel([h render], 29, 32, LightmorphRed, 1.0f / 255);
}
@end
