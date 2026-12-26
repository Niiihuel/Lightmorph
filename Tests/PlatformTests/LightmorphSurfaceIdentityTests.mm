//
//  Created by ktiays on 2026/11/8.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import <XCTest/XCTest.h>
#import "PlatformTests/LightmorphTestSupport.h"
#import "Bridge/LightmorphLayerRenderer+Private.h"
#import "include/LightmorphBlurFilter.h"
#include "Metal/LayerRenderer.h"

namespace {

LightmorphLayer *solid(CGRect frame, simd_float4 color) {
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = frame;
    layer.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:frame.size color:color];
    return layer;
}

} // namespace

@interface LightmorphSurfaceIdentityTests : XCTestCase
@end

@implementation LightmorphSurfaceIdentityTests

namespace {

LightmorphLayer *scene(LightmorphLayer **translucentOut) {
    LightmorphLayer *root = solid(CGRectMake(0, 0, 128, 128), LightmorphWhite);
    LightmorphLayer *blurred = [LightmorphLayer new];
    blurred.frame = CGRectMake(16, 16, 64, 64);
    [blurred addSublayer:solid(CGRectMake(0, 0, 32, 32), LightmorphRed)];
    [blurred addSublayer:solid(CGRectMake(24, 24, 32, 32), LightmorphBlue)];
    LightmorphBlurFilter *blur = [LightmorphBlurFilter new];
    blur.radius = 3;
    blurred.filters = @[ blur ];
    [root addSublayer:blurred];
    LightmorphLayer *translucent = [LightmorphLayer new];
    translucent.frame = CGRectMake(64, 64, 48, 48);
    translucent.opacity = 0.5;
    [translucent addSublayer:solid(CGRectMake(0, 0, 32, 32), LightmorphGreen)];
    [translucent addSublayer:solid(CGRectMake(16, 16, 32, 32), LightmorphRed)];
    [root addSublayer:translucent];
    *translucentOut = translucent;
    return root;
}

} // namespace

// Frames that acquire pooled surfaces (a blurred group and a translucent group) hold their identities
// only while something refers to them: without a cache no frame surface survives the frame. The
// atlases the renderer keeps across frames are external surfaces and stay live.
- (void)testFrameSurfacesEndWithTheirFrame {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *translucent = nil;
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:scene(&translucent) renderScale:1];
    [harness.renderer _setRasterCacheEnabled:NO];
    [harness.renderer _setRecordsFrameMetrics:YES];
    auto &registry = [harness.renderer _cppRenderer].surfaceTable().registry();
    for (int frame = 0; frame < 8; ++frame) {
        translucent.opacity = frame % 2 ? 0.4 : 0.6;
        [harness render];
        XCTAssertGreaterThan([harness.renderer _lastFrameMetrics].poolAcquisitions, 0u);
        XCTAssertEqual(registry.liveCount(lightmorph::rendering::SurfaceLifetime::frame), 0u, @"frame %d", frame);
        XCTAssertEqual(registry.liveCount(lightmorph::rendering::SurfaceLifetime::persistent), 0u, @"frame %d", frame);
    }
}

// A raster cache entry takes its surface out of the pool: the surface becomes persistent and stays
// live, and no frame surface outlives its frame.
- (void)testCachedRasterSurfacesArePersistent {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *translucent = nil;
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:scene(&translucent) renderScale:1];
    [harness.renderer _setRasterCacheEnabled:YES];
    auto &registry = [harness.renderer _cppRenderer].surfaceTable().registry();
    for (int frame = 0; frame < 4; ++frame) {
        [harness render];
    }
    XCTAssertGreaterThan(registry.liveCount(lightmorph::rendering::SurfaceLifetime::persistent), 0u);
    XCTAssertEqual(registry.liveCount(lightmorph::rendering::SurfaceLifetime::frame), 0u);
}

@end
