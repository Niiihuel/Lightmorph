//
//  Created by ktiays on 2026/9/15.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "PlatformTests/LightmorphTestSupport.h"
#import "include/LightmorphDisplacementMapFilter.h"
#import "include/LightmorphSDFLayer.h"
#import "include/LightmorphLayerImageContent.h"
#import "include/LightmorphBackdropLayer.h"
#include <cmath>
#include <vector>

static LightmorphSDFLayer *makeField(LightmorphSDFGlassDisplacementEffect *effect, LightmorphSDFElementLayer *__strong *elementOut = nullptr) {
    LightmorphSDFLayer *field = [LightmorphSDFLayer new];
    field.frame = CGRectMake(0, 0, 256, 256);
    LightmorphSDFElementLayer *element = LightmorphMakeSDFElement(CGRectMake(24, 24, 208, 208), 60, LightmorphCornerCurveCircular);
    [field addSublayer:element];
    field.effect = effect;
    if (elementOut) {
        *elementOut = element;
    }
    return field;
}

static LightmorphLayer *makeGradient(void) {
    std::vector<uint8_t> bytes(256 * 256 * 4);
    for (size_t y = 0; y < 256; ++y) {
        for (size_t x = 0; x < 256; ++x) {
            const size_t i = (y * 256 + x) * 4;
            bytes[i] = x;
            bytes[i + 1] = y;
            bytes[i + 3] = 255;
        }
    }
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef context = CGBitmapContextCreate(bytes.data(), 256, 256, 8, 1024, space, (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
    CGImageRef image = CGBitmapContextCreateImage(context);
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = CGRectMake(0, 0, 256, 256);
    layer.content = [[LightmorphLayerImageContent alloc] initWithCGImage:image];
    CGImageRelease(image);
    CGContextRelease(context);
    CGColorSpaceRelease(space);
    return layer;
}

@interface LightmorphDisplacementTests : XCTestCase
@end

@implementation LightmorphDisplacementTests

- (void)testGlassMapWarpsContentAtMultipleRenderScales {
    LIGHTMORPH_REQUIRE_METAL();
    for (CGFloat scale : {1.0, 2.0}) {
        LightmorphLayer *root = makeGradient();
        LightmorphSDFGlassDisplacementEffect *effect = [LightmorphSDFGlassDisplacementEffect new];
        effect.height = 36;
        LightmorphSDFElementLayer *element;
        LightmorphSDFLayer *field = makeField(effect, &element);
        [root addSublayer:field];
        LightmorphDisplacementMapFilter *warp = [LightmorphDisplacementMapFilter new];
        field.compositesInParent = NO;
        warp.map = field;
        warp.amount = -17.5;
        root.filters = @[warp];
        LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:scale];
        LightmorphTestOutput *output = [harness render];
        // Expected output at x=36 reads x=40; the unwarped center remains at x=128.
        XCTAssertEqualWithAccuracy([output pixelAtX:36 * scale y:128 * scale].x, 40.0 / 255, .008);
        XCTAssertEqualWithAccuracy([output pixelAtX:128 * scale y:128 * scale].x, 128.0 / 255, .008);
        XCTAssertEqualWithAccuracy([output pixelAtX:16 * scale y:128 * scale].w, 0, .001);
        warp.amount = 17.5;
        output = [harness render];
        XCTAssertLessThan([output pixelAtX:36 * scale y:128 * scale].x, 36.0 / 255);
        // A zero amount warps nothing but still masks by the map's coverage.
        warp.amount = 0;
        output = [harness render];
        XCTAssertEqualWithAccuracy([output pixelAtX:36 * scale y:128 * scale].x, 36.0 / 255, .008);
        XCTAssertEqualWithAccuracy([output pixelAtX:16 * scale y:128 * scale].w, 0, .001);
        warp.amount = -17.5;
        // A field without elements covers nothing.
        [element removeFromSuperlayer];
        output = [harness render];
        XCTAssertEqualWithAccuracy([output pixelAtX:128 * scale y:128 * scale].w, 0, .001);
        [field addSublayer:element];
        output = [harness render];
        XCTAssertEqualWithAccuracy([output pixelAtX:128 * scale y:128 * scale].w, 1, .001);
    }
}

- (void)testMapChannelsPlacementAndBackdropReach {
    LIGHTMORPH_REQUIRE_METAL();
    for (BOOL backdrop : {NO, YES}) {
        LightmorphLayer *root = makeGradient();
        LightmorphLayer *consumer = backdrop ? [LightmorphBackdropLayer new] : makeGradient();
        consumer.frame = CGRectMake(32, 32, 128, 128);
        [root addSublayer:consumer];
        LightmorphLayer *map = [LightmorphLayer new];
        map.frame = CGRectMake(16, 16, 96, 96);
        map.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:map.bounds.size color:simd_make_float4(1, 0, .5, 1)];
        [consumer addSublayer:map];
        LightmorphDisplacementMapFilter *warp = [LightmorphDisplacementMapFilter new];
        map.compositesInParent = NO;
        warp.map = map;
        warp.amount = -16;
        consumer.filters = @[warp];
        LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
        LightmorphTestOutput *output = [harness render];
        float source = 64.0f;
        float expected = .5f * source / 255 + .5f * 80 / 255;
        XCTAssertEqualWithAccuracy([output pixelAtX:80 y:80].x, expected, .01);
        // Outside the map, the consumer contributes nothing; its root background remains.
        XCTAssertEqualWithAccuracy([output pixelAtX:40 y:80].x, 40.0 / 255, .008);
        map.frame = CGRectMake(48, 16, 48, 96);
        output = [harness render];
        XCTAssertEqualWithAccuracy([output pixelAtX:64 y:80].x, 64.0 / 255, .008);
    }
}

@end
