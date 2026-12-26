//
//  Created by ktiays on 2026/9/6.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "PlatformTests/LightmorphTestSupport.h"
#import "include/LightmorphBackdropLayer.h"
#include <algorithm>
#include <cmath>

/// Filter inputs: source layers routed to a filter, and backdrop layers.
@interface LightmorphFilterInputTests : XCTestCase
@end

@implementation LightmorphFilterInputTests

static LightmorphLayer *LightmorphSolidLayer(CGRect frame, simd_float4 color) {
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = frame;
    layer.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:frame.size color:color];
    return layer;
}

// A source remains visible while its local output is also supplied to the filter.
- (void)testSourceReferencePreservesOrdinaryComposition {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphLayer *host = LightmorphSolidLayer(CGRectMake(0, 0, 64, 64), LightmorphGreen); [root addSublayer:host];
    LightmorphLayer *source = LightmorphSolidLayer(CGRectMake(8, 8, 16, 16), LightmorphRed); [host addSublayer:source];
    LightmorphIdentityFilter *capture = [LightmorphIdentityFilter new]; capture.sourceLayers = @[source];
    host.filters = @[capture];

    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    LightmorphTestOutput *out = [h render];
    LightmorphAssertPixel(out, 16, 16, LightmorphRed, .01f);
    LightmorphLayerRenderContent *result = [capture.capturedSources objectForKey:source];
    XCTAssertNotNil(result);
    XCTAssertTrue(CGRectEqualToRect(result.frame, CGRectMake(8, 8, 16, 16)), @"%@", NSStringFromRect(result.frame));
    XCTAssertEqual(result.encoding.kind, LightmorphRenderContentKindColor);
    LightmorphTextureReadback *texels = [[LightmorphTextureReadback alloc] initWithTexture:result.texture device:h.device];
    XCTAssertTrue(LightmorphPixelEquals([texels pixelAtX:4 y:4], LightmorphRed, .01f));

    NSUInteger frames = out.frameCount, applied = capture.applyCount;
    source.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(16, 16) color:LightmorphBlue];
    [h.renderer renderIfNeeded];
    XCTAssertEqual(out.frameCount, frames + 1);
    XCTAssertEqual(capture.applyCount, applied + 1);
    LightmorphAssertPixel(out, 16, 16, LightmorphBlue, .01f);
    source.compositesInParent = NO;
    [h render];
    LightmorphAssertPixel(out, 16, 16, LightmorphGreen, .01f);
    XCTAssertNotNil([capture.capturedSources objectForKey:source]);
}

// Sibling sources and multiple consumers share a result without changing painter order.
- (void)testSourcesMayBeSiblingsAndHaveMultipleConsumers {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphLayer *a = LightmorphSolidLayer(CGRectMake(0, 0, 32, 32), LightmorphRed); [root addSublayer:a];
    LightmorphLayer *b = LightmorphSolidLayer(CGRectMake(32, 0, 32, 32), LightmorphBlue); [root addSublayer:b];
    LightmorphIdentityFilter *sibling = [LightmorphIdentityFilter new]; sibling.sourceLayers = @[b]; a.filters = @[sibling];

    LightmorphLayer *c = LightmorphSolidLayer(CGRectMake(0, 32, 64, 32), LightmorphGreen); [root addSublayer:c];
    LightmorphLayer *d = LightmorphSolidLayer(CGRectMake(0, 0, 8, 8), LightmorphWhite); [c addSublayer:d];
    LightmorphIdentityFilter *first = [LightmorphIdentityFilter new]; first.sourceLayers = @[d];
    LightmorphIdentityFilter *second = [LightmorphIdentityFilter new]; second.sourceLayers = @[d];
    c.filters = @[first, second];

    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    LightmorphAssertPixel(out, 16, 16, LightmorphRed, .01f);
    LightmorphAssertPixel(out, 48, 16, LightmorphBlue, .01f);
    XCTAssertEqual(sibling.applyCount, 1u);
    LightmorphAssertPixel(out, 32, 48, LightmorphGreen, .01f);
    XCTAssertEqual(first.applyCount, 1u);
    XCTAssertEqual(second.applyCount, 1u);
    XCTAssertEqual([first.capturedSources objectForKey:d].texture, [second.capturedSources objectForKey:d].texture);
}

static LightmorphBackdropLayer *LightmorphBackdrop(CGRect frame, LightmorphIdentityFilter *filter) {
    LightmorphBackdropLayer *layer = [LightmorphBackdropLayer new];
    layer.frame = frame;
    layer.filters = filter ? @[filter] : @[];
    return layer;
}

static LightmorphLayer *LightmorphQuadrants(CGRect frame) {
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = frame;
    layer.content = [[LightmorphQuadrantContent alloc] initWithPixelSize:frame.size topLeft:LightmorphRed topRight:LightmorphBlue bottomLeft:LightmorphGreen bottomRight:LightmorphWhite];
    return layer;
}

// MARK: - Backdrop layers

- (void)testBackdropLayerFiltersItsGroupsBuffer {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    [root addSublayer:LightmorphQuadrants(CGRectMake(0, 0, 64, 64))];
    LightmorphIdentityFilter *capture = [LightmorphIdentityFilter new];
    LightmorphBackdropLayer *backdrop = LightmorphBackdrop(CGRectMake(8, 8, 16, 16), capture); [root addSublayer:backdrop];

    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    XCTAssertEqual(capture.applyCount, 1u);
    XCTAssertTrue(capture.capturedTexture != out.texture);
    XCTAssertEqual(capture.capturedTexture.width, 64u);
    XCTAssertEqual(capture.capturedTexture.height, 64u);
    XCTAssertTrue(CGRectEqualToRect(capture.capturedInput.frame, CGRectMake(0, 0, 16, 16)), @"%@", NSStringFromRect(capture.capturedInput.frame));
    CGRect atlas = capture.capturedInput.atlasRect;
    XCTAssertEqualWithAccuracy(atlas.origin.x, 0, 1e-9);
    XCTAssertEqualWithAccuracy(atlas.origin.y, 0, 1e-9);
    XCTAssertEqualWithAccuracy(atlas.size.width, 16.0 / 64, 1e-9);
    XCTAssertEqualWithAccuracy(atlas.size.height, 16.0 / 64, 1e-9);
    LightmorphAssertPixel(out, 12, 12, LightmorphRed, .01f);
    LightmorphAssertPixel(out, 40, 12, LightmorphBlue, .01f);
    LightmorphAssertPixel(out, 12, 40, LightmorphGreen, .01f);
    LightmorphAssertPixel(out, 40, 40, LightmorphWhite, .01f);
    XCTAssertNil(backdrop.content);
    XCTAssertThrowsSpecificNamed(backdrop.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(4, 4) color:LightmorphRed], NSException, NSInvalidArgumentException);
}

// The capture holds what was appended before the backdrop, over its bounds: a filter's reach does
// not widen it; later siblings are not in it and draw over the output.
- (void)testBackdropCaptureFollowsDrawOrder {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    [root addSublayer:LightmorphSolidLayer(CGRectMake(0, 0, 28, 64), LightmorphRed)];
    LightmorphIdentityFilter *capture = [LightmorphIdentityFilter new]; capture.inputMargin = 10; capture.snapshotsInput = YES;
    [root addSublayer:LightmorphBackdrop(CGRectMake(24, 0, 16, 64), capture)];
    [root addSublayer:LightmorphSolidLayer(CGRectMake(32, 0, 32, 64), LightmorphGreen)];

    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    LightmorphTestOutput *out = [h render];
    XCTAssertEqual(capture.applyCount, 1u);
    XCTAssertTrue(CGRectEqualToRect(capture.capturedInput.frame, CGRectMake(0, 0, 16, 64)), @"%@", NSStringFromRect(capture.capturedInput.frame));
    LightmorphTextureReadback *texels = [[LightmorphTextureReadback alloc] initWithTexture:capture.inputSnapshot device:h.device];
    XCTAssertTrue(LightmorphPixelEquals([texels pixelAtX:1 y:32], LightmorphRed, .01f));      // root x = 25: the red sibling
    XCTAssertTrue(LightmorphPixelEquals([texels pixelAtX:12 y:32], LightmorphClear, .01f));   // root x = 36: green not yet drawn
    LightmorphAssertPixel(out, 44, 32, LightmorphGreen, .01f);
    LightmorphAssertPixel(out, 28, 32, LightmorphClear, .01f);
    LightmorphAssertPixel(out, 8, 32, LightmorphRed, .01f);
}

// A filter's reach leaves the capture: the buffer matches the backdrop's bounds, including at the
// target's edge.
- (void)testFilterReachLeavesTheCapture {
    LIGHTMORPH_REQUIRE_METAL();
    for (int atEdge = 0; atEdge < 2; ++atEdge) {
        LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
        LightmorphIdentityFilter *capture = [LightmorphIdentityFilter new]; capture.inputMargin = 4;
        [root addSublayer:LightmorphBackdrop(atEdge ? CGRectMake(0, 0, 16, 16) : CGRectMake(8, 8, 16, 16), capture)];
        [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
        CGRect expected = CGRectMake(0, 0, 16, 16);
        XCTAssertTrue(CGRectEqualToRect(capture.capturedInput.frame, expected), @"%@", NSStringFromRect(capture.capturedInput.frame));
        XCTAssertTrue(CGSizeEqualToSize(capture.capturedDrawableSize, CGSizeMake(16, 16)));
    }
}

- (void)testMarginWidthExtendsCapture {
    LIGHTMORPH_REQUIRE_METAL();
    const CGFloat supports[] = {2, 8};
    for (CGFloat support : supports) {
        LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
        LightmorphIdentityFilter *capture = [LightmorphIdentityFilter new]; capture.inputMargin = support;
        LightmorphBackdropLayer *backdrop = LightmorphBackdrop(CGRectMake(16, 16, 16, 16), capture);
        XCTAssertEqual(backdrop.marginWidth, 0);
        backdrop.marginWidth = -1;
        XCTAssertEqual(backdrop.marginWidth, -1);
        backdrop.marginWidth = 6;
        backdrop.marginWidth = NAN;
        backdrop.marginWidth = INFINITY;
        XCTAssertEqual(backdrop.marginWidth, 6);
        [root addSublayer:backdrop];
        [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
        const CGRect expected = CGRectMake(0, 0, 28, 28);
        XCTAssertTrue(CGRectEqualToRect(capture.capturedInput.frame, expected), @"%@", NSStringFromRect(capture.capturedInput.frame));
        XCTAssertTrue(CGSizeEqualToSize(capture.capturedDrawableSize, CGSizeMake(28, 28)));
    }
}

// Inside a filtered group the backdrop sees through to the frame beneath the group; the group's
// own earlier sublayers are not part of the capture.
- (void)testBackdropInsideFilteredGroupSeesThroughToTheFrame {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    [root addSublayer:LightmorphSolidLayer(CGRectMake(0, 0, 64, 64), LightmorphRed)];
    LightmorphLayer *group = [LightmorphLayer new]; group.frame = root.frame; group.filters = @[[LightmorphIdentityFilter new]]; [root addSublayer:group];
    [group addSublayer:LightmorphSolidLayer(CGRectMake(0, 0, 64, 64), LightmorphBlue)];
    LightmorphIdentityFilter *capture = [LightmorphIdentityFilter new]; capture.snapshotsInput = YES;
    [group addSublayer:LightmorphBackdrop(CGRectMake(32, 0, 32, 64), capture)];

    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    LightmorphTestOutput *out = [h render];
    XCTAssertEqual(capture.applyCount, 1u);
    LightmorphTextureReadback *texels = [[LightmorphTextureReadback alloc] initWithTexture:capture.inputSnapshot device:h.device];
    XCTAssertTrue(LightmorphPixelEquals([texels pixelAtX:8 y:32], LightmorphRed, .01f), @"the frame, not the group's blue");
    LightmorphAssertPixel(out, 16, 32, LightmorphBlue, .01f);
    LightmorphAssertPixel(out, 48, 32, LightmorphRed, .01f);   // the copied frame drawn into the group, over its blue
}

// Nested filtered groups add their raster origins; each capture covers its backdrop's bounds.
- (void)testNestedFilteredGroupsSumTheirOffsetsAndClampAtTheFrameEdge {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    [root addSublayer:LightmorphQuadrants(CGRectMake(0, 0, 64, 64))];
    LightmorphLayer *a = [LightmorphLayer new]; a.frame = CGRectMake(8, 8, 48, 48); a.filters = @[[LightmorphIdentityFilter new]]; [root addSublayer:a];
    LightmorphLayer *b = [LightmorphLayer new]; b.frame = CGRectMake(8, 8, 40, 40); b.filters = @[[LightmorphIdentityFilter new]]; [a addSublayer:b];
    LightmorphIdentityFilter *inner = [LightmorphIdentityFilter new]; inner.snapshotsInput = YES;
    [b addSublayer:LightmorphBackdrop(CGRectMake(8, 8, 16, 16), inner)];        // root (24, 24, 16, 16)
    LightmorphIdentityFilter *edge = [LightmorphIdentityFilter new]; edge.inputMargin = 8;
    [b addSublayer:LightmorphBackdrop(CGRectMake(0, 0, 16, 16), edge)];         // root (16, 16, 16, 16)

    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    [h render];
    LightmorphTextureReadback *texels = [[LightmorphTextureReadback alloc] initWithTexture:inner.inputSnapshot device:h.device];
    XCTAssertTrue(LightmorphPixelEquals([texels pixelAtX:4 y:4], LightmorphRed, .01f));      // root (28, 28)
    XCTAssertTrue(LightmorphPixelEquals([texels pixelAtX:12 y:12], LightmorphWhite, .01f));  // root (36, 36)
    XCTAssertTrue(CGRectEqualToRect(edge.capturedInput.frame, CGRectMake(0, 0, 16, 16)), @"%@", NSStringFromRect(edge.capturedInput.frame));
}

- (void)testTransformedBackdropAndAncestorCapture {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    [root addSublayer:LightmorphSolidLayer(CGRectMake(0, 0, 64, 64), LightmorphRed)];
    LightmorphIdentityFilter *rotated = [LightmorphIdentityFilter new];
    LightmorphBackdropLayer *backdrop = LightmorphBackdrop(CGRectMake(16, 16, 32, 32), rotated);
    backdrop.transform = CATransform3DMakeRotation(.3, 0, 0, 1);
    [backdrop addSublayer:LightmorphSolidLayer(CGRectMake(0, 0, 32, 32), LightmorphGreen)];
    [root addSublayer:backdrop];
    LightmorphLayer *container = [LightmorphLayer new]; container.frame = CGRectMake(16, 16, 32, 32);
    container.transform = CATransform3DMakeRotation(.3, 0, 0, 1); [root addSublayer:container];
    LightmorphIdentityFilter *underRotated = [LightmorphIdentityFilter new];
    [container addSublayer:LightmorphBackdrop(CGRectMake(0, 0, 32, 32), underRotated)];

    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    // A rotated backdrop captures what is beneath it as one under a rotated container does, and
    // its green sublayer draws over it; the later backdrop captures that green.
    XCTAssertEqual(rotated.applyCount, 1u);
    XCTAssertEqual(underRotated.applyCount, 1u);
    LightmorphAssertPixel(out, 32, 32, LightmorphGreen, .01f);
}

- (void)testBackdropSourcesResolveAtTheirOriginalPosition {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    [root addSublayer:LightmorphSolidLayer(CGRectMake(0, 0, 64, 64), LightmorphRed)];
    LightmorphLayer *host = [LightmorphLayer new]; host.frame = root.frame; [root addSublayer:host];
    LightmorphLayer *source = LightmorphSolidLayer(CGRectMake(0, 0, 32, 32), LightmorphGreen); [host addSublayer:source];
    LightmorphIdentityFilter *insideSource = [LightmorphIdentityFilter new];
    [source addSublayer:LightmorphBackdrop(CGRectMake(0, 0, 32, 32), insideSource)];
    LightmorphIdentityFilter *asSource = [LightmorphIdentityFilter new];
    LightmorphBackdropLayer *bound = LightmorphBackdrop(CGRectMake(32, 32, 32, 32), asSource); [host addSublayer:bound];
    LightmorphIdentityFilter *consumer = [LightmorphIdentityFilter new]; consumer.sourceLayers = @[source, bound]; host.filters = @[consumer];

    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    XCTAssertEqual(insideSource.applyCount, 1u);
    XCTAssertEqual(asSource.applyCount, 1u);
    XCTAssertNotNil([consumer.capturedSources objectForKey:source]);
    XCTAssertNotNil([consumer.capturedSources objectForKey:bound]);
    LightmorphAssertPixel(out, 16, 16, LightmorphRed, .01f);   // backdrop preserves the enclosing capture context
}

// A backdrop without filters copies the frame into the filtered group that contains it.
- (void)testUnfilteredBackdropCopiesTheFrameIntoAFilteredGroup {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    [root addSublayer:LightmorphSolidLayer(CGRectMake(0, 0, 32, 64), LightmorphRed)];
    LightmorphIdentityFilter *groupCapture = [LightmorphIdentityFilter new]; groupCapture.snapshotsInput = YES;
    LightmorphLayer *group = [LightmorphLayer new]; group.frame = root.frame; group.filters = @[groupCapture]; [root addSublayer:group];
    [group addSublayer:LightmorphBackdrop(CGRectMake(0, 0, 64, 64), nil)];

    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    LightmorphTestOutput *out = [h render];
    LightmorphTextureReadback *texels = [[LightmorphTextureReadback alloc] initWithTexture:groupCapture.inputSnapshot device:h.device];
    XCTAssertTrue(LightmorphPixelEquals([texels pixelAtX:8 y:32], LightmorphRed, .01f));
    XCTAssertTrue(LightmorphPixelEquals([texels pixelAtX:48 y:32], LightmorphClear, .01f));
    LightmorphAssertPixel(out, 8, 32, LightmorphRed, .01f);
    LightmorphAssertPixel(out, 48, 32, LightmorphClear, .01f);
}

// A failing filter on a deferred group hides the group; a failed child inside it hides only itself.
- (void)testDeferredGroupFailuresAreContained {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphLayer *outside = LightmorphSolidLayer(CGRectMake(0, 0, 32, 64), LightmorphRed); [root addSublayer:outside];

    LightmorphLayer *broken = [LightmorphLayer new]; broken.frame = CGRectMake(32, 0, 32, 32); [root addSublayer:broken];
    LightmorphIdentityFilter *bad = [LightmorphIdentityFilter new]; bad.sourceLayers = @[[LightmorphLayer new]]; broken.filters = @[bad];
    [broken addSublayer:LightmorphBackdrop(CGRectMake(0, 0, 32, 32), [LightmorphIdentityFilter new])];
    [broken addSublayer:LightmorphSolidLayer(CGRectMake(0, 0, 32, 32), LightmorphGreen)];

    LightmorphLayer *partial = [LightmorphLayer new]; partial.frame = CGRectMake(32, 32, 32, 32); partial.filters = @[[LightmorphIdentityFilter new]]; [root addSublayer:partial];
    LightmorphSolidColorContent *failing = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(16, 32) color:LightmorphBlue]; failing.failRendering = YES;
    LightmorphLayer *failed = [LightmorphLayer new]; failed.frame = CGRectMake(0, 0, 16, 32); failed.content = failing; [partial addSublayer:failed];
    [partial addSublayer:LightmorphBackdrop(CGRectMake(0, 0, 32, 32), [LightmorphIdentityFilter new])];
    [partial addSublayer:LightmorphSolidLayer(CGRectMake(16, 0, 16, 32), LightmorphGreen)];

    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    XCTAssertEqual(bad.applyCount, 0u);
    LightmorphAssertPixel(out, 48, 16, LightmorphClear, .01f);   // the broken group is not drawn
    LightmorphAssertPixel(out, 40, 48, LightmorphClear, .01f);   // the failed child is not drawn
    LightmorphAssertPixel(out, 56, 48, LightmorphGreen, .01f);   // its sibling is
    LightmorphAssertPixel(out, 16, 32, LightmorphRed, .01f);
}

// Sublayers of a backdrop layer draw over the capture before its filters; the output takes the layer's opacity.
- (void)testSublayersDrawOverTheCaptureBeforeFilters {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    [root addSublayer:LightmorphSolidLayer(CGRectMake(0, 0, 32, 64), LightmorphRed)];
    LightmorphIdentityFilter *copy = [LightmorphIdentityFilter new];
    LightmorphBackdropLayer *backdrop = LightmorphBackdrop(root.frame, copy); backdrop.opacity = .5; [root addSublayer:backdrop];
    [backdrop addSublayer:LightmorphSolidLayer(CGRectMake(16, 16, 32, 32), LightmorphGreen)];

    LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    XCTAssertEqual(copy.applyCount, 1u);
    XCTAssertTrue(copy.capturedTexture != out.texture, @"drawn sublayers need a raster of their own");
    LightmorphAssertPixel(out, 8, 8, LightmorphRed, .01f);
    simd_float4 leftExpected = { .5f, .5f, 0, 1 };
    simd_float4 rightExpected = { 0, .5f, 0, .5f };
    LightmorphAssertPixel(out, 24, 32, leftExpected, .01f);
    LightmorphAssertPixel(out, 40, 32, rightExpected, .01f);
    LightmorphAssertPixel(out, 56, 8, LightmorphClear, .01f);
}

// A filtered group containing a backdrop and content is filtered as one unit, bounded to the group.
- (void)testFilteredGroupFiltersTheBackdropAndContentTogether {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    [root addSublayer:LightmorphSolidLayer(CGRectMake(0, 0, 32, 64), LightmorphRed)];
    LightmorphLayer *panel = [LightmorphLayer new]; panel.frame = CGRectMake(0, 0, 64, 48); [root addSublayer:panel];
    LightmorphIdentityFilter *whole = [LightmorphIdentityFilter new]; whole.snapshotsInput = YES; panel.filters = @[whole];
    LightmorphIdentityFilter *copy = [LightmorphIdentityFilter new];
    [panel addSublayer:LightmorphBackdrop(CGRectMake(0, 0, 64, 48), copy)];
    [panel addSublayer:LightmorphSolidLayer(CGRectMake(16, 16, 32, 16), LightmorphGreen)];

    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    LightmorphTestOutput *out = [h render];
    XCTAssertEqual(copy.applyCount, 1u);
    XCTAssertEqual(whole.applyCount, 1u);
    XCTAssertTrue(CGSizeEqualToSize(whole.capturedDrawableSize, CGSizeMake(64, 48)));
    XCTAssertEqual(whole.capturedInput.encoding.kind, LightmorphRenderContentKindColor);
    LightmorphTextureReadback *texels = [[LightmorphTextureReadback alloc] initWithTexture:whole.inputSnapshot device:h.device];
    XCTAssertTrue(LightmorphPixelEquals([texels pixelAtX:8 y:8], LightmorphRed, .01f));       // the copied backdrop
    XCTAssertTrue(LightmorphPixelEquals([texels pixelAtX:24 y:24], LightmorphGreen, .01f));   // the panel's content over it
    XCTAssertTrue(LightmorphPixelEquals([texels pixelAtX:56 y:8], LightmorphClear, .01f));    // nothing beneath on the right
    LightmorphAssertPixel(out, 8, 8, LightmorphRed, .01f);
    LightmorphAssertPixel(out, 24, 24, LightmorphGreen, .01f);
    LightmorphAssertPixel(out, 40, 24, LightmorphGreen, .01f);
    LightmorphAssertPixel(out, 8, 56, LightmorphRed, .01f);      // below the panel: untouched backdrop
    LightmorphAssertPixel(out, 56, 8, LightmorphClear, .01f);
}

// A drawable without ShaderRead makes the frame render into one full-frame texture, copied at the end.
- (void)testFullFrameFallbackWhenTheDrawableCannotBeSampled {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    [root addSublayer:LightmorphQuadrants(CGRectMake(0, 0, 64, 64))];
    LightmorphIdentityFilter *capture = [LightmorphIdentityFilter new];
    [root addSublayer:LightmorphBackdrop(CGRectMake(8, 8, 16, 16), capture)];

    LightmorphTestHarness *h = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    h.output.textureUsage = MTLTextureUsageRenderTarget;
    LightmorphTestOutput *out = [h render];
    XCTAssertEqual(capture.applyCount, 1u);
    XCTAssertTrue(capture.capturedTexture != out.texture);
    LightmorphAssertPixel(out, 12, 12, LightmorphRed, .01f);
    LightmorphAssertPixel(out, 40, 12, LightmorphBlue, .01f);
    LightmorphAssertPixel(out, 12, 40, LightmorphGreen, .01f);
    LightmorphAssertPixel(out, 40, 40, LightmorphWhite, .01f);
}

// A filter that draws beyond its input grows the layer's raster and the enclosing boxes; the
// grown output still composites at the layer's place, and clipToBounds crops it to the bounds.
- (void)testFilterOutputGrowthEnlargesRasterAndAncestors {
    LIGHTMORPH_REQUIRE_METAL();
    for (BOOL clipped : {NO, YES}) {
        LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
        LightmorphLayer *parent = [LightmorphLayer new]; parent.frame = CGRectMake(16, 16, 32, 32);
        LightmorphIdentityFilter *parentCapture = [LightmorphIdentityFilter new]; parent.filters = @[parentCapture];
        [root addSublayer:parent];
        LightmorphLayer *layer = LightmorphSolidLayer(CGRectMake(0, 0, 32, 32), LightmorphRed); layer.clipToBounds = clipped;
        LightmorphIdentityFilter *growing = [LightmorphIdentityFilter new]; growing.outputGrowth = 4;
        LightmorphIdentityFilter *capture = [LightmorphIdentityFilter new];
        layer.filters = @[growing, capture]; [parent addSublayer:layer];

        LightmorphTestOutput *out = [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
        const CGFloat expected = clipped ? 32 : 40;
        XCTAssertTrue(CGSizeEqualToSize(capture.capturedDrawableSize, CGSizeMake(expected, expected)), @"%@", NSStringFromSize(capture.capturedDrawableSize));
        XCTAssertTrue(CGSizeEqualToSize(parentCapture.capturedDrawableSize, CGSizeMake(expected, expected)), @"%@", NSStringFromSize(parentCapture.capturedDrawableSize));
        LightmorphAssertPixel(out, 16, 16, LightmorphRed, .01f);
        LightmorphAssertPixel(out, 47, 47, LightmorphRed, .01f);
        LightmorphAssertPixel(out, 14, 14, LightmorphClear, .01f);   // the margin holds nothing for an identity chain
        LightmorphAssertPixel(out, 49, 49, LightmorphClear, .01f);
    }
}

- (void)testBackdropIgnoresOutputGrowth {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 64, 64);
    [root addSublayer:LightmorphSolidLayer(root.frame, LightmorphGreen)];
    LightmorphIdentityFilter *growing = [LightmorphIdentityFilter new]; growing.outputGrowth = 4;
    LightmorphBackdropLayer *backdrop = LightmorphBackdrop(CGRectMake(16, 16, 32, 32), growing); [root addSublayer:backdrop];
    [[LightmorphTestHarness harnessWithLayer:root renderScale:1] render];
    XCTAssertTrue(CGSizeEqualToSize(growing.capturedDrawableSize, CGSizeMake(32, 32)), @"%@", NSStringFromSize(growing.capturedDrawableSize));
}

@end
