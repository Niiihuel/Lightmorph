//
//  Created by ktiays on 2026/9/5.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "PlatformTests/LightmorphTestSupport.h"
#include "Rendering/CompositeBatcher.h"

@interface LightmorphClipAndOrderTests : XCTestCase
@end

@implementation LightmorphClipAndOrderTests

- (void)testBatchRetainsCppResultUntilReset {
    lightmorph::rendering::CompositeBatcher batcher;
    std::weak_ptr<lightmorph::rendering::RenderContent> retained;
    {
        auto item = std::make_shared<lightmorph::rendering::RenderContent>();
        item->frame = {0, 0, 4, 4};
        item->opacity = 0.75;
        retained = item;
        batcher.append(item);
    }
    XCTAssertFalse(retained.expired());
    XCTAssertEqual(batcher.batches().front().items.front()->opacity, 0.75);
    batcher.reset();
    XCTAssertTrue(retained.expired());
}

// (e) clipToBounds crops an overflowing child, with and without an offscreen pass.
- (void)_runClipTestWithFilter:(BOOL)useFilter {
    LightmorphLayer *root = [[LightmorphLayer alloc] init];
    root.frame = CGRectMake(0, 0, 64, 64);

    LightmorphLayer *L = [[LightmorphLayer alloc] init];
    L.frame = CGRectMake(16, 16, 32, 32);
    L.clipToBounds = YES;
    if (useFilter) {
        L.filters = @[ [[LightmorphIdentityFilter alloc] init] ];
    }
    [root addSublayer:L];

    LightmorphLayer *child = [[LightmorphLayer alloc] init];
    child.frame = CGRectMake(-16, -16, 64, 64);   // overflows on every side
    child.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(64, 64) color:LightmorphRed];
    [L addSublayer:child];

    LightmorphTestOutput *output = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(output, 16, 16, LightmorphRed, 0.02f);
    LightmorphAssertPixel(output, 47, 47, LightmorphRed, 0.02f);
    LightmorphAssertPixel(output, 15, 16, LightmorphClear, 0.02f);
    LightmorphAssertPixel(output, 16, 15, LightmorphClear, 0.02f);
    LightmorphAssertPixel(output, 48, 47, LightmorphClear, 0.02f);
    LightmorphAssertPixel(output, 47, 48, LightmorphClear, 0.02f);
}

// Clip omission and splits under rectangular and rounded clips at fractional placements write
// the bytes of the general composite, in every target format, with painter's order intact.
- (void)testClipOmissionAndSplitsAreByteIdenticalToTheGeneralComposite {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 180, 150);
    LightmorphLayer *rectangular = [LightmorphLayer new];
    rectangular.frame = CGRectMake(4.3, 6.6, 110.2, 90.4);
    rectangular.clipToBounds = YES;
    for (int index = 0; index < 4; ++index) {
        LightmorphLayer *child = [LightmorphLayer new];
        child.frame = CGRectMake(-6.5 + index * 30.25, 10.75 + index * 12.5, 48.3, 40.1);
        child.content = [[LightmorphQuadrantContent alloc] initWithPixelSize:CGSizeMake(97, 81)
                                                              topLeft:LightmorphRed topRight:LightmorphGreen
                                                           bottomLeft:LightmorphBlue bottomRight:LightmorphWhite];
        child.opacity = index == 2 ? 0.7 : 1;
        [rectangular addSublayer:child];
    }
    [root addSublayer:rectangular];
    LightmorphLayer *rounded = [LightmorphLayer new];
    rounded.frame = CGRectMake(100.5, 60.25, 76, 86);
    rounded.cornerRadius = 11;
    rounded.clipToBounds = YES;
    LightmorphLayer *inside = [LightmorphLayer new];
    inside.frame = CGRectMake(-3.25, -2.5, 82, 91);
    inside.content = [[LightmorphQuadrantContent alloc] initWithPixelSize:CGSizeMake(164, 182)
                                                           topLeft:LightmorphWhite topRight:LightmorphBlue
                                                        bottomLeft:LightmorphGreen bottomRight:LightmorphRed];
    [rounded addSublayer:inside];
    [root addSublayer:rounded];
    for (NSNumber *format in @[@(MTLPixelFormatBGRA8Unorm), @(MTLPixelFormatRGBA16Float), @(MTLPixelFormatRGBA16Unorm)]) {
        for (NSNumber *scale in @[@1, @2, @3]) {
            uint64_t omitted = 0;
            uint64_t split = 0;
            const auto raw = LightmorphCompareCompositeVariants(root, scale.doubleValue, (MTLPixelFormat)format.unsignedIntegerValue,
                &omitted, &split);
            XCTAssertTrue(raw.equal(), @"format %@ scale %@: %zu differing pixels, first at (%zu, %zu)", format, scale,
                raw.differingPixels, raw.firstX, raw.firstY);
            // Rectangular clips are applied to the geometry; at scale 1 the rounded clip's
            // interior is below the split threshold.
            if (scale.doubleValue >= 2) {
                XCTAssertGreaterThan(omitted, 0u, @"scale %@", scale);
                XCTAssertGreaterThan(split, 0u, @"scale %@", scale);
            }
        }
    }
}

- (void)testClipToBoundsWithAndWithoutFilter {
    LIGHTMORPH_REQUIRE_METAL();
    [self _runClipTestWithFilter:NO];
    [self _runClipTestWithFilter:YES];
}

// (e) Fractional bounds: width 20.2 → column 20 stays clear, column 19 is filled, with and
// without an offscreen pass, and with a child ending exactly at 20.2.
- (void)_runFractionalClipWithFilter:(BOOL)useFilter childWidth:(CGFloat)childWidth {
    LightmorphLayer *root = [[LightmorphLayer alloc] init];
    root.frame = CGRectMake(0, 0, 32, 32);

    LightmorphLayer *L = [[LightmorphLayer alloc] init];
    L.frame = CGRectMake(0, 0, 20.2, 32);
    L.clipToBounds = YES;
    if (useFilter) {
        L.filters = @[ [[LightmorphIdentityFilter alloc] init] ];
    }
    [root addSublayer:L];

    LightmorphLayer *child = [[LightmorphLayer alloc] init];
    child.frame = CGRectMake(0, 0, childWidth, 32);
    child.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(32, 32) color:LightmorphRed];
    [L addSublayer:child];

    LightmorphTestOutput *output = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(output, 19, 16, LightmorphRed, 0.02f);
    LightmorphAssertPixel(output, 20, 16, LightmorphClear, 0.02f);
    LightmorphAssertPixel(output, 21, 16, LightmorphClear, 0.02f);
}

- (void)testFractionalClip {
    LIGHTMORPH_REQUIRE_METAL();
    [self _runFractionalClipWithFilter:NO childWidth:32];
    [self _runFractionalClipWithFilter:YES childWidth:32];
    [self _runFractionalClipWithFilter:NO childWidth:20.2];
    [self _runFractionalClipWithFilter:YES childWidth:20.2];
}

// (e) A clipped gradient equals the unclipped render at the same pixels.
- (void)testClippedGradientMatchesUnclipped {
    LIGHTMORPH_REQUIRE_METAL();

    LightmorphTestOutput *outputs[2];
    for (int pass = 0; pass < 2; ++pass) {
        LightmorphLayer *root = [[LightmorphLayer alloc] init];
        root.frame = CGRectMake(0, 0, 64, 64);

        LightmorphLayer *L = [[LightmorphLayer alloc] init];
        L.frame = CGRectMake(0, 0, 64, 64);
        L.clipToBounds = (pass == 1);
        [root addSublayer:L];

        LightmorphLayer *child = [[LightmorphLayer alloc] init];
        child.frame = CGRectMake(0, 0, 64, 64);
        child.content = [[LightmorphQuadrantContent alloc] initWithPixelSize:CGSizeMake(64, 64)
                                                              topLeft:LightmorphRed topRight:LightmorphGreen
                                                           bottomLeft:LightmorphBlue bottomRight:LightmorphWhite];
        [L addSublayer:child];
        if (pass == 1) {
            L.frame = CGRectMake(0, 0, 40, 64);   // clip mid-way through the content
        }
        outputs[pass] = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    }
    for (NSUInteger x = 0; x < 40; ++x) {
        simd_float4 a = [outputs[0] pixelAtX:x y:20];
        simd_float4 b = [outputs[1] pixelAtX:x y:20];
        XCTAssertTrue(LightmorphPixelEquals(a, b, 0.5f / 255.0f), @"column %lu differs", (unsigned long)x);
    }
    LightmorphAssertPixel(outputs[1], 40, 20, LightmorphClear, 0.02f);
}

// (e) A clip that leaves less than one texel is safe.
- (void)testSubTexelClipIsSafe {
    LIGHTMORPH_REQUIRE_METAL();

    LightmorphLayer *root = [[LightmorphLayer alloc] init];
    root.frame = CGRectMake(0, 0, 32, 32);
    LightmorphLayer *L = [[LightmorphLayer alloc] init];
    L.frame = CGRectMake(0, 0, 0.25, 32);
    L.clipToBounds = YES;
    [root addSublayer:L];
    LightmorphLayer *child = [[LightmorphLayer alloc] init];
    child.frame = CGRectMake(0, 0, 32, 32);
    child.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(32, 32) color:LightmorphRed];
    [L addSublayer:child];

    LightmorphTestOutput *output = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    // The first pixel centre is x=0.5, outside the [0,0.25) clip.
    LightmorphAssertPixel(output, 0, 16, LightmorphClear, 0.02f);
    LightmorphAssertPixel(output, 1, 16, LightmorphClear, 0.02f);
}

// Interleaved textures (atlas, offscreen, atlas) with overlaps: three draws, later layers on top.
- (void)testInterleavedTexturesKeepPaintersOrder {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [[LightmorphLayer alloc] init];
    root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphLayer *a = [[LightmorphLayer alloc] init]; a.frame = CGRectMake(0, 0, 20, 20);
    a.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(20, 20) color:LightmorphRed];
    [root addSublayer:a];
    LightmorphLayer *b = [[LightmorphLayer alloc] init]; b.frame = CGRectMake(10, 10, 20, 20);
    b.filters = @[ [[LightmorphIdentityFilter alloc] init] ];   // its own texture
    LightmorphLayer *bContent = [[LightmorphLayer alloc] init]; bContent.frame = CGRectMake(0, 0, 20, 20);
    bContent.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(20, 20) color:LightmorphBlue];
    [b addSublayer:bContent];
    [root addSublayer:b];
    LightmorphLayer *c = [[LightmorphLayer alloc] init]; c.frame = CGRectMake(20, 20, 20, 20);
    c.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(20, 20) color:LightmorphGreen];
    [root addSublayer:c];
    LightmorphLayer *d = [[LightmorphLayer alloc] init]; d.frame = CGRectMake(40, 40, 10, 10);   // overlaps nothing: merges with an earlier atlas draw
    d.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(10, 10) color:LightmorphRed];
    [root addSublayer:d];

    LightmorphTestOutput *output = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(output, 5, 5, LightmorphRed, 0.02f);
    LightmorphAssertPixel(output, 15, 15, LightmorphBlue, 0.02f);    // B over A
    LightmorphAssertPixel(output, 25, 25, LightmorphGreen, 0.02f);   // C over B
    LightmorphAssertPixel(output, 35, 35, LightmorphGreen, 0.02f);
    LightmorphAssertPixel(output, 45, 45, LightmorphRed, 0.02f);
    LightmorphAssertPixel(output, 50, 50, LightmorphClear, 0.02f);
}

- (void)testTopmostOverlappingLayerWins {
    LIGHTMORPH_REQUIRE_METAL();

    LightmorphLayer *root = [[LightmorphLayer alloc] init];
    root.frame = CGRectMake(0, 0, 32, 32);
    simd_float4 colors[3] = { LightmorphRed, LightmorphGreen, LightmorphBlue };
    CGRect rects[3] = { CGRectMake(0, 0, 10, 10), CGRectMake(5, 5, 10, 10), CGRectMake(12, 12, 10, 10) };
    for (int i = 0; i < 3; ++i) {
        LightmorphLayer *L = [[LightmorphLayer alloc] init];
        L.frame = rects[i];
        L.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(10, 10) color:colors[i]];
        [root addSublayer:L];
    }
    LightmorphTestOutput *output = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(output, 2, 2, LightmorphRed, 0.02f);
    LightmorphAssertPixel(output, 7, 7, LightmorphGreen, 0.02f);    // B over A
    LightmorphAssertPixel(output, 13, 13, LightmorphBlue, 0.02f);   // C over B
}

// (c) Bucket boundary: 32.2 pt wide offscreen layer.
- (void)testBucketBoundaryOffscreen {
    LIGHTMORPH_REQUIRE_METAL();

    LightmorphLayer *root = [[LightmorphLayer alloc] init];
    root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphLayer *L = [[LightmorphLayer alloc] init];
    L.frame = CGRectMake(0, 0, 32.2, 32);
    L.clipToBounds = YES;
    L.filters = @[ [[LightmorphIdentityFilter alloc] init] ];
    [root addSublayer:L];
    LightmorphLayer *child = [[LightmorphLayer alloc] init];
    child.frame = CGRectMake(0, 0, 64, 32);
    child.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(64, 32) color:LightmorphRed];
    [L addSublayer:child];

    LightmorphTestOutput *output = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(output, 31, 16, LightmorphRed, 0.02f);
    LightmorphAssertPixel(output, 32, 16, LightmorphClear, 0.02f);
    LightmorphAssertPixel(output, 33, 16, LightmorphClear, 0.02f);
}

@end
