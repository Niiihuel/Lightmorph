//
//  Created by ktiays on 2026/9/5.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "PlatformTests/LightmorphTestSupport.h"
@interface LightmorphGravityTests : XCTestCase
@end

@implementation LightmorphGravityTests

// Child 16x16 at (24,24) inside a 64x64 root, with quadrant content. Expected rect is the
// content's rect in root points; the quadrant colors confirm orientation and stretching.
- (void)_checkGravity:(LightmorphLayerContentGravity)gravity
          renderScale:(CGFloat)scale
            pixelSize:(CGSize)pixelSize
         expectedRect:(CGRect)expectedRect {
    LightmorphLayer *root = [[LightmorphLayer alloc] init];
    root.frame = CGRectMake(0, 0, 64, 64);

    LightmorphLayer *child = [[LightmorphLayer alloc] init];
    child.frame = CGRectMake(24, 24, 16, 16);
    child.contentGravity = gravity;
    child.content = [[LightmorphQuadrantContent alloc] initWithPixelSize:pixelSize
                                                          topLeft:LightmorphRed
                                                         topRight:LightmorphGreen
                                                       bottomLeft:LightmorphBlue
                                                      bottomRight:LightmorphWhite];
    [root addSublayer:child];

    LightmorphTestOutput *output = [[LightmorphTestHarness harnessWithLayer:root renderScale:scale] render];

    // Sample just inside each corner of the expected rect (in pixels) and just outside.
    CGRect px = CGRectMake(expectedRect.origin.x * scale, expectedRect.origin.y * scale,
                           expectedRect.size.width * scale, expectedRect.size.height * scale);
    NSUInteger minX = (NSUInteger)lround(CGRectGetMinX(px));
    NSUInteger minY = (NSUInteger)lround(CGRectGetMinY(px));
    NSUInteger maxX = (NSUInteger)lround(CGRectGetMaxX(px)) - 1;
    NSUInteger maxY = (NSUInteger)lround(CGRectGetMaxY(px)) - 1;

    LightmorphAssertPixel(output, minX, minY, LightmorphRed, 0.02f);
    LightmorphAssertPixel(output, maxX, minY, LightmorphGreen, 0.02f);
    LightmorphAssertPixel(output, minX, maxY, LightmorphBlue, 0.02f);
    LightmorphAssertPixel(output, maxX, maxY, LightmorphWhite, 0.02f);
    if (minY > 0) LightmorphAssertPixel(output, minX, minY - 1, LightmorphClear, 0.02f);
    if (maxY + 1 < output.texture.height) LightmorphAssertPixel(output, maxX, maxY + 1, LightmorphClear, 0.02f);
    if (minX > 0) {
        LightmorphAssertPixel(output, minX - 1, minY, LightmorphClear, 0.02f);
    }
    if (maxX + 1 < output.texture.width) {
        LightmorphAssertPixel(output, maxX + 1, maxY, LightmorphClear, 0.02f);
    }
}

- (void)testResizeAtScale1And2 {
    LIGHTMORPH_REQUIRE_METAL();
    [self _checkGravity:LightmorphLayerContentGravityResize renderScale:1 pixelSize:CGSizeMake(32, 32) expectedRect:CGRectMake(24, 24, 16, 16)];
    [self _checkGravity:LightmorphLayerContentGravityResize renderScale:2 pixelSize:CGSizeMake(32, 32) expectedRect:CGRectMake(24, 24, 16, 16)];
}

- (void)testCenterUsesPointsAtEveryScale {
    LIGHTMORPH_REQUIRE_METAL();
    // 32 px content is 32 pt at 1x: centred in 16 pt bounds → (-8, -8, 32, 32) local.
    [self _checkGravity:LightmorphLayerContentGravityCenter renderScale:1 pixelSize:CGSizeMake(32, 32) expectedRect:CGRectMake(16, 16, 32, 32)];
    // 32 px content is 16 pt at 2x: fills the bounds exactly.
    [self _checkGravity:LightmorphLayerContentGravityCenter renderScale:2 pixelSize:CGSizeMake(32, 32) expectedRect:CGRectMake(24, 24, 16, 16)];
}

- (void)testCornersUsePoints {
    LIGHTMORPH_REQUIRE_METAL();
    [self _checkGravity:LightmorphLayerContentGravityTopLeft renderScale:1 pixelSize:CGSizeMake(32, 32) expectedRect:CGRectMake(24, 24, 32, 32)];
    [self _checkGravity:LightmorphLayerContentGravityBottomRight renderScale:1 pixelSize:CGSizeMake(32, 32) expectedRect:CGRectMake(8, 8, 32, 32)];
    [self _checkGravity:LightmorphLayerContentGravityTopLeft renderScale:2 pixelSize:CGSizeMake(32, 32) expectedRect:CGRectMake(24, 24, 16, 16)];
    [self _checkGravity:LightmorphLayerContentGravityBottomRight renderScale:2 pixelSize:CGSizeMake(32, 32) expectedRect:CGRectMake(24, 24, 16, 16)];
}

- (void)testResizeAspectAndFill {
    LIGHTMORPH_REQUIRE_METAL();
    // A 2:1 image in square bounds must letterbox for aspect-fit and overflow for aspect-fill.
    // At both scales, stretch (16x16), fit (16x8), and fill (32x16) are distinguishable.
    for (CGFloat scale : {1.0, 2.0}) {
        [self _checkGravity:LightmorphLayerContentGravityResize renderScale:scale pixelSize:CGSizeMake(64, 32)
              expectedRect:CGRectMake(24, 24, 16, 16)];
        [self _checkGravity:LightmorphLayerContentGravityResizeAspect renderScale:scale pixelSize:CGSizeMake(64, 32)
              expectedRect:CGRectMake(24, 28, 16, 8)];
        [self _checkGravity:LightmorphLayerContentGravityResizeAspectFill renderScale:scale pixelSize:CGSizeMake(64, 32)
              expectedRect:CGRectMake(16, 24, 32, 16)];
    }
}

// Content rect honours bounds.origin (content is laid out inside `bounds`, which is offset).
- (void)testBoundsOriginOffsetsContentAndSublayers {
    LIGHTMORPH_REQUIRE_METAL();

    LightmorphLayer *root = [[LightmorphLayer alloc] init];
    root.frame = CGRectMake(0, 0, 64, 64);

    LightmorphLayer *L = [[LightmorphLayer alloc] init];
    L.position = CGPointMake(32, 32);
    L.bounds = CGRectMake(10, 0, 32, 32);   // frame is (16,16,32,32); local origin lands at (6,16)
    L.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(32, 32) color:LightmorphGreen];
    [root addSublayer:L];

    LightmorphLayer *child = [[LightmorphLayer alloc] init];
    child.frame = CGRectMake(10, 0, 8, 8);   // local (10,0) → root (16,16)
    child.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(8, 8) color:LightmorphRed];
    [L addSublayer:child];

    LightmorphTestOutput *output = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    // L's content covers bounds (10,0,32,32) local → root (16,16)-(48,48).
    LightmorphAssertPixel(output, 16, 24, LightmorphGreen, 0.02f);
    LightmorphAssertPixel(output, 47, 47, LightmorphGreen, 0.02f);
    LightmorphAssertPixel(output, 15, 24, LightmorphClear, 0.02f);
    // child at local (10,0) → root (16,16), drawn above L's content.
    LightmorphAssertPixel(output, 16, 16, LightmorphRed, 0.02f);
    LightmorphAssertPixel(output, 23, 23, LightmorphRed, 0.02f);
    LightmorphAssertPixel(output, 24, 16, LightmorphGreen, 0.02f);
}

// Edge antialiasing (`allowsEdgeAntialiasing`): a contents
// rectangle whose edges fall inside pixels widens to the pixels it touches, and each boundary
// pixel takes the fraction it covers; without it an edge covers the pixels whose centers it covers.
- (void)testEdgeAntialiasingCoversBoundaryPixelsByArea {
    LIGHTMORPH_REQUIRE_METAL();
    for (BOOL allows : {NO, YES}) {
        LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 20, 20);
        LightmorphLayer *layer = [LightmorphLayer new];
        // At scale 2 the content spans pixels 4.6 .. 14.8 horizontally and 6.6 .. 13.0 vertically.
        layer.frame = CGRectMake(2.3, 3.3, 5.1, 3.2);
        layer.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(8, 8) color:LightmorphRed];
        layer.allowsEdgeAntialiasing = allows;
        XCTAssertEqual(layer.edgeAntialiasingMask, 15u);
        [root addSublayer:layer];
        LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:2] render];
        auto red = [](float alpha) { return simd_make_float4(alpha, 0, 0, alpha); };
        if (allows) {
            LightmorphAssertPixel(out, 4, 9, red(0.4f), 0.02f);
            LightmorphAssertPixel(out, 14, 9, red(0.8f), 0.02f);
            LightmorphAssertPixel(out, 9, 6, red(0.4f), 0.02f);
            LightmorphAssertPixel(out, 4, 6, red(0.16f), 0.02f);
            LightmorphAssertPixel(out, 9, 9, red(1), 0.02f);
            LightmorphAssertPixel(out, 9, 13, LightmorphClear, 0.02f);
            LightmorphAssertPixel(out, 15, 9, LightmorphClear, 0.02f);
        } else {
            LightmorphAssertPixel(out, 4, 9, LightmorphClear, 0.02f);
            LightmorphAssertPixel(out, 5, 9, red(1), 0.02f);
            LightmorphAssertPixel(out, 14, 9, red(1), 0.02f);
            LightmorphAssertPixel(out, 9, 6, LightmorphClear, 0.02f);
            LightmorphAssertPixel(out, 9, 7, red(1), 0.02f);
        }
    }
    // A mask without the left edge leaves that edge on its pixel centers.
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 20, 20);
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = CGRectMake(2.3, 3.3, 5.1, 3.2);
    layer.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(8, 8) color:LightmorphRed];
    layer.allowsEdgeAntialiasing = YES;
    layer.edgeAntialiasingMask = 2 | 4 | 8;
    [root addSublayer:layer];
    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:2] render];
    LightmorphAssertPixel(out, 4, 9, LightmorphClear, 0.02f);
    LightmorphAssertPixel(out, 14, 9, simd_make_float4(0.8f, 0, 0, 0.8f), 0.02f);
}

@end
