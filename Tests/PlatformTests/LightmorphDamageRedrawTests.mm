//
//  Created by ktiays on 2026/11/14.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "PlatformTests/LightmorphTestSupport.h"
#import "Bridge/LightmorphLayerRenderer+Private.h"
#import "include/LightmorphBackdropLayer.h"
#import "include/LightmorphBlurFilter.h"
#import "include/LightmorphColorMatrixFilter.h"
#include "Rendering/FrameMetrics.h"
#include <array>

/// Damage redraw verification on Metal: a frame that redraws only its damage into the retained frame target
/// matches a full redraw of the same tree byte for byte. The scene: a white root
/// whose left half is red, a blurred group, a backdrop that maps red to blue, a translucent group, and a small
/// translucent marker drawn last, moved away from the backdrop, over the blurred group and over the backdrop
/// (which captures again).

@interface LightmorphDamageRedrawTests : XCTestCase
@end

@implementation LightmorphDamageRedrawTests

static LightmorphLayer *damageSolid(CGRect frame, simd_float4 color) {
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = frame;
    layer.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:frame.size color:color];
    return layer;
}

static LightmorphLayer *damageScene(CGPoint marker, LightmorphLayer *__autoreleasing *markerLayer) {
    LightmorphLayer *root = damageSolid(CGRectMake(0, 0, 64, 64), LightmorphWhite);
    [root addSublayer:damageSolid(CGRectMake(0, 0, 32, 64), LightmorphRed)];
    LightmorphLayer *blurred = damageSolid(CGRectMake(36, 4, 20, 20), simd_make_float4(0, 0.6f, 0, 1));
    [blurred addSublayer:damageSolid(CGRectMake(4, 4, 8, 8), LightmorphBlue)];
    LightmorphBlurFilter *blur = [LightmorphBlurFilter new];
    blur.radius = 3;
    blurred.filters = @[blur];
    [root addSublayer:blurred];
    LightmorphBackdropLayer *backdrop = [LightmorphBackdropLayer new];
    backdrop.frame = CGRectMake(20, 36, 24, 20);
    LightmorphColorMatrixFilter *redToBlue = [LightmorphColorMatrixFilter new];
    LightmorphColorMatrix matrix = LightmorphColorMatrixIdentity;
    matrix.m11 = 0;
    matrix.m31 = 1;
    redToBlue.colorMatrix = matrix;
    backdrop.filters = @[redToBlue];
    [root addSublayer:backdrop];
    LightmorphLayer *group = damageSolid(CGRectMake(4, 40, 12, 12), simd_make_float4(1, 1, 0, 1));
    [group addSublayer:damageSolid(CGRectMake(4, 4, 12, 12), simd_make_float4(0, 1, 1, 1))];
    group.opacity = 0.5;
    [root addSublayer:group];
    LightmorphLayer *pointer = damageSolid(CGRectMake(marker.x, marker.y, 6, 6), simd_make_float4(0.2f, 0.2f, 0.2f, 0.6f));
    pointer.cornerRadius = 3;
    [root addSublayer:pointer];
    if (markerLayer) {
        *markerLayer = pointer;
    }
    return root;
}

- (void)testDamageRedrawMatchesFullRedraw {
    LIGHTMORPH_REQUIRE_METAL();
    const std::array<CGPoint, 4> path{CGPointMake(50, 50), CGPointMake(54, 30), CGPointMake(40, 12), CGPointMake(28, 44)};
    LightmorphLayer *marker = nil;
    LightmorphLayer *root = damageScene(path[0], &marker);
    LightmorphTestHarness *incremental = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    [incremental.renderer _setRecordsFrameMetrics:YES];
    [incremental render];
    for (size_t step = 1; step < path.size(); ++step) {
        marker.position = CGPointMake(path[step].x + 3, path[step].y + 3);
        // A layer change asks for a frame; `-[LightmorphTestHarness render]` would ask for a whole one.
        [incremental.renderer renderIfNeeded];
        NSData *redrawn = [[incremental.output readback] copy];
        const lightmorph::FrameMetrics metrics = [incremental.renderer _lastFrameMetrics];
        XCTAssertLessThan(metrics.damageDrawnPixels, 64u * 64u, @"step %zu redraws only its damage", step);
        if (step < 3) {
            // Over the backdrop, the group's capture region joins the drawn region and every layer reaches it.
            XCTAssertGreaterThan(metrics.culledLayers, 0u, @"step %zu culls layers outside its damage", step);
        }
        LightmorphTestHarness *whole = [LightmorphTestHarness harnessWithLayer:damageScene(path[step], nullptr) renderScale:1];
        NSData *expected = [[whole render] readback];
        XCTAssertEqualObjects(redrawn, expected, @"step %zu matches a full redraw", step);
    }
}

@end
