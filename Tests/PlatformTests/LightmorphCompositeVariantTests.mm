//
//  Created by ktiays on 2026/9/27.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "PlatformTests/LightmorphTestSupport.h"
#import "Bridge/LightmorphLayerRenderer+Private.h"
#import "include/LightmorphPath.h"
#import "include/LightmorphShapeLayer.h"
#include "Metal/LayerRenderer.h"

static LightmorphLayer *quadrants(CGRect frame) {
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = frame;
    layer.content = [[LightmorphQuadrantContent alloc] initWithPixelSize:CGSizeMake(frame.size.width * 3, frame.size.height * 3)
                                                          topLeft:LightmorphRed
                                                         topRight:LightmorphGreen
                                                       bottomLeft:LightmorphBlue
                                                      bottomRight:simd_make_float4(0.5, 0.25, 0, 0.75)];
    return layer;
}

static LightmorphLayer *solid(CGRect frame, simd_float4 color) {
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = frame;
    layer.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:frame.size color:color];
    return layer;
}

static LightmorphLayer *roundedContainer(CGRect frame, CGFloat radius, LightmorphCornerCurve curve) {
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = frame;
    layer.cornerRadius = radius;
    layer.cornerCurve = curve;
    layer.clipToBounds = YES;
    return layer;
}

static LightmorphShapeLayer *filledRect(CGRect frame, simd_float4 color) {
    LightmorphShapeLayer *shape = [LightmorphShapeLayer new];
    shape.frame = frame;
    shape.path = [LightmorphPath pathWithRect:CGRectMake(0, 0, frame.size.width, frame.size.height)];
    shape.fillColor = LightmorphTestColor(color);
    return shape;
}

/// Entries of every coverage class: clips omitted over the whole quad, split quads, clips a
/// band keeps, nested circular and continuous clips, edge antialiasing, fractional placements and
/// translucency.
static LightmorphLayer *variantScene() {
    LightmorphLayer *root = solid(CGRectMake(0, 0, 200, 160), simd_make_float4(0.1, 0.2, 0.3, 1));
    LightmorphLayer *large = roundedContainer(CGRectMake(10.25, 8.5, 120, 90), 14, LightmorphCornerCurveContinuous);
    large.content = [[LightmorphQuadrantContent alloc] initWithPixelSize:CGSizeMake(240, 180)
                                                          topLeft:LightmorphWhite
                                                         topRight:LightmorphGreen
                                                       bottomLeft:LightmorphBlue
                                                      bottomRight:LightmorphRed];
    [large addSublayer:quadrants(CGRectMake(-3.5, 5.25, 60, 40))];
    [large addSublayer:solid(CGRectMake(40, 30, 20, 20), simd_make_float4(0.5, 0, 0.5, 0.5))];
    LightmorphLayer *faded = quadrants(CGRectMake(70.3, 60.7, 60, 40));
    faded.opacity = 0.6;
    [large addSublayer:faded];
    [root addSublayer:large];

    LightmorphLayer *outer = roundedContainer(CGRectMake(130.5, 10, 60, 60), 9, LightmorphCornerCurveCircular);
    LightmorphLayer *inner = roundedContainer(CGRectMake(4.25, 6.75, 50, 50), 12, LightmorphCornerCurveContinuous);
    [inner addSublayer:quadrants(CGRectMake(-2, -2, 54, 30))];
    [inner addSublayer:solid(CGRectMake(15, 15, 20, 20), LightmorphWhite)];
    [outer addSublayer:inner];
    [root addSublayer:outer];

    LightmorphLayer *antialiased = quadrants(CGRectMake(20.3, 110.6, 50.2, 30.7));
    antialiased.allowsEdgeAntialiasing = YES;
    [root addSublayer:antialiased];
    LightmorphLayer *clippedAntialiased = roundedContainer(CGRectMake(90, 105, 90, 50), 10, LightmorphCornerCurveCircular);
    LightmorphLayer *edge = quadrants(CGRectMake(10.4, 5.2, 70.1, 40.3));
    edge.allowsEdgeAntialiasing = YES;
    edge.edgeAntialiasingMask = 0x5;
    [clippedAntialiased addSublayer:edge];
    [root addSublayer:clippedAntialiased];
    return root;
}

/// Filled rectangles, drawn from their color when solid fills are enabled: opaque and
/// translucent, clipped, projected, and under a translucent group.
static LightmorphLayer *solidFillScene() {
    LightmorphLayer *root = solid(CGRectMake(0, 0, 160, 120), simd_make_float4(0.9, 0.9, 0.8, 1));
    [root addSublayer:filledRect(CGRectMake(5.5, 5.25, 40, 30), simd_make_float4(0.2, 0.4, 0.8, 1))];
    [root addSublayer:filledRect(CGRectMake(30, 20, 50.5, 40), simd_make_float4(0.8, 0.1, 0.1, 0.5))];
    LightmorphLayer *clip = roundedContainer(CGRectMake(90, 10, 60, 50), 12, LightmorphCornerCurveContinuous);
    [clip addSublayer:filledRect(CGRectMake(-5, -5, 70, 60), simd_make_float4(0.1, 0.7, 0.3, 1))];
    [root addSublayer:clip];
    LightmorphShapeLayer *rotated = filledRect(CGRectMake(20, 70, 40, 30), simd_make_float4(0.6, 0.3, 0.9, 0.8));
    rotated.transform = CATransform3DMakeRotation(0.3, 0, 0, 1);
    [root addSublayer:rotated];
    LightmorphLayer *group = [LightmorphLayer new];
    group.frame = CGRectMake(90, 70, 60, 40);
    group.opacity = 0.7;
    group.isolatesCompositing = YES;
    [group addSublayer:filledRect(CGRectMake(0, 0, 40, 30), simd_make_float4(1, 0.5, 0, 1))];
    [group addSublayer:filledRect(CGRectMake(20, 10, 40, 30), simd_make_float4(0, 0.5, 1, 1))];
    [root addSublayer:group];
    return root;
}

@interface LightmorphCompositeVariantTests : XCTestCase
@end

@implementation LightmorphCompositeVariantTests

- (LightmorphTextureReadback *)render:(LightmorphLayer *)root
                         scale:(CGFloat)scale
                        format:(MTLPixelFormat)format
                      variants:(BOOL)variants
                    solidFills:(BOOL)solidFills
                       metrics:(lightmorph::FrameMetrics *)metrics {
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:scale];
    harness.output.pixelFormat = format;
    [harness.renderer _setRecordsFrameMetrics:YES];
    [harness.renderer _setRasterCacheEnabled:NO];
    [harness.renderer _cppRenderer].setCompositeVariantsEnabled(variants);
    [harness.renderer _cppRenderer].setSolidFillsEnabled(solidFills);
    id<MTLTexture> texture = [harness render].texture;
    if (metrics) {
        *metrics = [harness.renderer _lastFrameMetrics];
    }
    return [[LightmorphTextureReadback alloc] initWithTexture:texture device:harness.device];
}

// Variants, omitted clips and split quads write the bytes the general composite writes.
- (void)testVariantsAreByteIdenticalToTheGeneralComposite {
    LIGHTMORPH_REQUIRE_METAL();
    for (NSNumber *format in @[@(MTLPixelFormatBGRA8Unorm), @(MTLPixelFormatRGBA16Float)]) {
        for (NSNumber *scale in @[@1, @2, @3]) {
            LightmorphLayer *root = variantScene();
            lightmorph::FrameMetrics general;
            lightmorph::FrameMetrics specialized;
            LightmorphTextureReadback *expected = [self render:root scale:scale.doubleValue format:(MTLPixelFormat)format.unsignedIntegerValue
                                               variants:NO solidFills:NO metrics:&general];
            LightmorphTextureReadback *actual = [self render:root scale:scale.doubleValue format:(MTLPixelFormat)format.unsignedIntegerValue
                                             variants:YES solidFills:NO metrics:&specialized];
            const auto raw = lightmorph::testing::compareRaw(actual.imageView, expected.imageView);
            XCTAssertTrue(raw.equal(), @"format %@ scale %@: %zu differing pixels, first at (%zu, %zu)", format, scale,
                raw.differingPixels, raw.firstX, raw.firstY);
            XCTAssertEqual(general.compositeOmittedClips, 0u);
            XCTAssertEqual(general.compositeSplitEntries, 0u);
            // At scale 1 the rounded containers' interiors are below the split threshold.
            if (scale.doubleValue >= 2) {
                XCTAssertGreaterThan(specialized.compositeOmittedClips, 0u, @"scale %@", scale);
                XCTAssertGreaterThan(specialized.compositeSplitEntries, 0u, @"scale %@", scale);
            }
        }
    }
}

// Solid fills are a declared approximation of the 4x4 raster they replace (its storage rounding):
// within the display-space gate, with no atlas raster for them.
- (void)testSolidFillsMatchTheirRasterWithinTheDisplayGate {
    LIGHTMORPH_REQUIRE_METAL();
    for (NSNumber *scale in @[@1, @2, @3]) {
        LightmorphLayer *root = solidFillScene();
        lightmorph::FrameMetrics rastered;
        lightmorph::FrameMetrics direct;
        LightmorphTextureReadback *expected = [self render:root scale:scale.doubleValue format:MTLPixelFormatBGRA8Unorm
                                           variants:YES solidFills:NO metrics:&rastered];
        LightmorphTextureReadback *actual = [self render:root scale:scale.doubleValue format:MTLPixelFormatBGRA8Unorm
                                         variants:YES solidFills:YES metrics:&direct];
        const auto display = lightmorph::testing::compareDisplaySpace(actual.imageView, expected.imageView);
        XCTAssertTrue(display.withinGate(), @"scale %@: max %d levels, p99.9 %d", scale, display.worst().maxLevels,
            display.worst().p999Levels);
        XCTAssertEqual(rastered.solidFillEntries, 0u);
        XCTAssertGreaterThanOrEqual(direct.solidFillEntries, 5u, @"scale %@", scale);
    }
}

@end
