//
//  Created by ktiays on 2026/9/5.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "PlatformTests/LightmorphTestSupport.h"
@interface LightmorphCoordinateTests : XCTestCase
@end

@implementation LightmorphCoordinateTests

// (b) Reported bug: a sublayer overflowing its parent's bounds top-left, with and without an
// offscreen (filtered) pass. Nothing may shift.
- (void)_runOverflowTestWithFilter:(BOOL)useFilter {
    LightmorphLayer *root = [[LightmorphLayer alloc] init];
    root.frame = CGRectMake(0, 0, 100, 100);

    LightmorphLayer *L = [[LightmorphLayer alloc] init];
    L.frame = CGRectMake(40, 40, 20, 20);
    L.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(20, 20) color:LightmorphGreen];
    if (useFilter) {
        L.filters = @[ [[LightmorphIdentityFilter alloc] init] ];
    }
    [root addSublayer:L];

    LightmorphLayer *child = [[LightmorphLayer alloc] init];
    child.frame = CGRectMake(-30, -30, 10, 10);
    child.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(10, 10) color:LightmorphRed];
    [L addSublayer:child];

    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1.0];
    LightmorphTestOutput *output = [harness render];

    // Child occupies (10,10)-(20,20) in root space.
    LightmorphAssertPixel(output, 10, 10, LightmorphRed, 0.01f);
    LightmorphAssertPixel(output, 19, 19, LightmorphRed, 0.01f);
    LightmorphAssertPixel(output, 9, 9, LightmorphClear, 0.01f);
    LightmorphAssertPixel(output, 20, 20, LightmorphClear, 0.01f);
    // L's own content occupies (40,40)-(60,60).
    LightmorphAssertPixel(output, 40, 40, LightmorphGreen, 0.01f);
    LightmorphAssertPixel(output, 59, 59, LightmorphGreen, 0.01f);
    LightmorphAssertPixel(output, 39, 39, LightmorphClear, 0.01f);
    LightmorphAssertPixel(output, 60, 60, LightmorphClear, 0.01f);
}

- (void)testOverflowingSublayerWithAndWithoutFilter {
    LIGHTMORPH_REQUIRE_METAL();
    [self _runOverflowTestWithFilter:NO];
    [self _runOverflowTestWithFilter:YES];
}

// (c) Pool bucketing: an offscreen layer whose size does not match a pool bucket must not be
// scaled by the padding.
- (void)testOffscreenLayerAtNonBucketSize {
    LIGHTMORPH_REQUIRE_METAL();

    LightmorphLayer *root = [[LightmorphLayer alloc] init];
    root.frame = CGRectMake(0, 0, 320, 240);

    LightmorphLayer *L = [[LightmorphLayer alloc] init];
    L.frame = CGRectMake(0, 0, 300, 200);
    L.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(300, 200) color:LightmorphBlue];
    L.filters = @[ [[LightmorphIdentityFilter alloc] init] ];
    [root addSublayer:L];

    LightmorphTestOutput *output = [[LightmorphTestHarness harnessWithLayer:root renderScale:1.0] render];
    LightmorphAssertPixel(output, 0, 0, LightmorphBlue, 0.01f);
    LightmorphAssertPixel(output, 299, 199, LightmorphBlue, 0.01f);
    LightmorphAssertPixel(output, 300, 199, LightmorphClear, 0.01f);
    LightmorphAssertPixel(output, 299, 200, LightmorphClear, 0.01f);
}

- (void)testOpacityAppliedOnceAtRootAndOffscreenGroup {
    LIGHTMORPH_REQUIRE_METAL();
    for (BOOL offscreen : {NO, YES}) {
        LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 32, 32);
        LightmorphLayer *target = root;
        if (offscreen) {
            target = [LightmorphLayer new]; target.frame = root.frame;
            target.filters = @[ [LightmorphIdentityFilter new] ]; [root addSublayer:target];
            LightmorphLayer *child = [LightmorphLayer new]; child.frame = target.frame;
            child.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(32, 32) color:LightmorphWhite];
            [target addSublayer:child];
        } else {
            target.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(32, 32) color:LightmorphWhite];
        }
        target.opacity = 0.5;
        LightmorphTestOutput *output = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
        LightmorphAssertPixel(output, 16, 16, simd_make_float4(.5, .5, .5, .5), 1.5f / 255);
    }
}

@end
