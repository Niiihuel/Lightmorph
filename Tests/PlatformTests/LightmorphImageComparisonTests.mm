//
//  Created by ktiays on 2026/9/27.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "PlatformTests/LightmorphTestSupport.h"

static LightmorphLayer *comparisonScene(simd_float4 inner, CGFloat cornerRadius) {
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 48, 32);
    root.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:root.frame.size color:LightmorphWhite];
    LightmorphLayer *card = [LightmorphLayer new];
    card.frame = CGRectMake(6, 4, 30, 22);
    card.cornerRadius = cornerRadius;
    card.clipToBounds = YES;
    card.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:card.frame.size color:inner];
    [root addSublayer:card];
    return root;
}

@interface LightmorphImageComparisonTests : XCTestCase
@end

@implementation LightmorphImageComparisonTests

- (void)testReadbacksCompareInTheirOwnFormat {
    LIGHTMORPH_REQUIRE_METAL();
    for (NSNumber *format in @[ @(MTLPixelFormatBGRA8Unorm), @(MTLPixelFormatRGBA16Float) ]) {
        LightmorphTestHarness *first = [LightmorphTestHarness harnessWithLayer:comparisonScene(LightmorphBlue, 6) renderScale:2];
        LightmorphTestHarness *second = [LightmorphTestHarness harnessWithLayer:comparisonScene(LightmorphBlue, 6) renderScale:2];
        first.output.pixelFormat = (MTLPixelFormat)format.unsignedIntegerValue;
        second.output.pixelFormat = (MTLPixelFormat)format.unsignedIntegerValue;
        LightmorphTextureReadback *a = [[LightmorphTextureReadback alloc] initWithTexture:[first render].texture device:first.device];
        LightmorphTextureReadback *b = [[LightmorphTextureReadback alloc] initWithTexture:[second render].texture device:second.device];
        XCTAssertTrue(lightmorph::testing::compareRaw(a.imageView, b.imageView).equal(), @"format %@", format);
    }
}

- (void)testAOneLevelChangeFailsRawEqualityAndPassesTheDisplayGate {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphTestHarness *exact = [LightmorphTestHarness harnessWithLayer:comparisonScene(LightmorphBlue, 6) renderScale:2];
    LightmorphTestHarness *changed =
        [LightmorphTestHarness harnessWithLayer:comparisonScene(simd_make_float4(0, 0, 254.0f / 255, 1), 6) renderScale:2];
    LightmorphTextureReadback *a = [[LightmorphTextureReadback alloc] initWithTexture:[exact render].texture device:exact.device];
    LightmorphTextureReadback *b = [[LightmorphTextureReadback alloc] initWithTexture:[changed render].texture device:changed.device];
    const auto raw = lightmorph::testing::compareRaw(b.imageView, a.imageView);
    XCTAssertFalse(raw.equal());
    XCTAssertGreaterThan(raw.differingPixels, 0u);
    const auto display = lightmorph::testing::compareDisplaySpace(b.imageView, a.imageView);
    XCTAssertLessThanOrEqual(display.worst().maxLevels, 1);
    XCTAssertTrue(display.withinGate());
    // A different corner radius moves antialiased edge pixels by many levels.
    LightmorphTestHarness *square = [LightmorphTestHarness harnessWithLayer:comparisonScene(LightmorphBlue, 0) renderScale:2];
    LightmorphTextureReadback *c = [[LightmorphTextureReadback alloc] initWithTexture:[square render].texture device:square.device];
    XCTAssertFalse(lightmorph::testing::compareDisplaySpace(c.imageView, a.imageView).withinGate());
}

@end
