//
//  Created by ktiays on 2026/10/3.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "PlatformTests/LightmorphTestSupport.h"
#import "Bridge/LightmorphLayer+Private.h"
#import "Bridge/LightmorphLayerRenderer+Private.h"
#import "include/LightmorphBackdropLayer.h"
#import "include/LightmorphColorMatrixFilter.h"
#import "include/LightmorphLayerImageContent.h"
#include "Scene/Color.h"
#include "Scene/Layer.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>


namespace {

constexpr CGFloat kRadius = 16;

LightmorphLayer *solid(CGRect frame, simd_float4 color) {
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = frame;
    layer.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:frame.size color:color];
    return layer;
}

/// A 120 × 90 pt root over a gradient page.
LightmorphLayer *page() {
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = CGRectMake(0, 0, 120, 90);
    CGImageRef image = LightmorphCreateTestImage(360, 270, LightmorphTestImageGradient);
    layer.content = [[LightmorphLayerImageContent alloc] initWithCGImage:image];
    CGImageRelease(image);
    return layer;
}

LightmorphLayer *roundedContainer(CGRect frame, LightmorphCornerCurve curve, NSArray<LightmorphLayer *> *sublayers) {
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = frame;
    layer.cornerRadius = kRadius;
    layer.cornerCurve = curve;
    layer.clipToBounds = YES;
    for (LightmorphLayer *sublayer in sublayers) {
        [layer addSublayer:sublayer];
    }
    return layer;
}

/// Two translucent squares overlapping in the top-left corner, a translucent square over an
/// opaque one in the top-right corner, one square alone in the bottom-left corner and nothing in
/// the bottom-right one, in a 64 × 48 pt container: the two top corners are masked. Overlapping
/// translucent entries cross the straight edges only inside the corners' regions: outside them each
/// entry is cropped to the clip's edges on its own, which differs from a group's clip where two
/// such entries cross an edge between pixels.
NSArray<LightmorphLayer *> *cornerChildren() {
    return @[
        solid(CGRectMake(-6, -6, 30, 24), simd_make_float4(0.45, 0.05, 0.05, 0.5)),
        solid(CGRectMake(-4, -8, 20, 24), simd_make_float4(0.05, 0.35, 0.05, 0.5)),
        solid(CGRectMake(40, -4, 30, 28), simd_make_float4(0.2, 0.4, 0.9, 1)),
        solid(CGRectMake(48, -8, 22, 22), simd_make_float4(0.45, 0.4, 0.05, 0.5)),
        solid(CGRectMake(-6, 30, 26, 24), simd_make_float4(0.9, 0.5, 0.1, 1)),
    ];
}

/// A backdrop that reads the destination and draws nothing: its filter makes every pixel
/// transparent. A container with it in a masked corner copies and restores the corner.
LightmorphBackdropLayer *transparentBackdrop(CGRect frame) {
    LightmorphBackdropLayer *backdrop = [LightmorphBackdropLayer new];
    backdrop.frame = frame;
    LightmorphColorMatrixFilter *clear = [LightmorphColorMatrixFilter new];
    clear.colorMatrix = (LightmorphColorMatrix){};
    backdrop.filters = @[ clear ];
    return backdrop;
}

/// `cornerChildren` in a container at `frame` over a page; with `readsDestination`, a backdrop that
/// draws nothing reaches the top-left corner.
LightmorphLayer *cornerScene(CGRect frame, LightmorphCornerCurve curve, bool readsDestination, bool isolated) {
    LightmorphLayer *root = page();
    NSMutableArray<LightmorphLayer *> *children = [cornerChildren() mutableCopy];
    if (readsDestination) {
        [children insertObject:transparentBackdrop(CGRectMake(-6, -6, 20, 20)) atIndex:1];
    }
    LightmorphLayer *container = roundedContainer(frame, curve, children);
    container.isolatesCompositing = isolated;
    [root addSublayer:container];
    return root;
}

struct Rendering {
    LightmorphTextureReadback *readback = nil;
    lightmorph::FrameMetrics metrics;
};

Rendering render(LightmorphLayer *layer, CGFloat scale) {
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:layer renderScale:scale];
    [harness.renderer _setRecordsFrameMetrics:YES];
    Rendering rendering;
    rendering.readback = [[LightmorphTextureReadback alloc] initWithTexture:[harness render].texture device:harness.device];
    rendering.metrics = [harness.renderer _lastFrameMetrics];
    return rendering;
}

struct Comparison {
    /// The largest channel difference outside the corner squares.
    int outsideMaximum = 0;
    /// The largest channel difference inside them and their 99.9th percentile.
    int insideMaximum = 0;
    int insideP999 = 0;
};

/// Compares two readbacks of a scene whose rounded container covers `container` in root points,
/// separating the corner squares (the corner's extent along each side, and two pixels of margin).
Comparison compare(LightmorphTextureReadback *actual, LightmorphTextureReadback *expected, CGRect container, CGSize extent, CGFloat scale) {
    Comparison comparison;
    const auto *a = static_cast<const uint8_t *>(actual.data.bytes);
    const auto *b = static_cast<const uint8_t *>(expected.data.bytes);
    const CGFloat margin = 2 / scale;
    std::vector<int> inside;
    for (NSUInteger y = 0; y < actual.height; ++y) {
        for (NSUInteger x = 0; x < actual.width; ++x) {
            const CGFloat px = (x + 0.5) / scale;
            const CGFloat py = (y + 0.5) / scale;
            const bool nearX = std::abs(px - CGRectGetMinX(container)) <= extent.width + margin ||
                std::abs(px - CGRectGetMaxX(container)) <= extent.width + margin;
            const bool nearY = std::abs(py - CGRectGetMinY(container)) <= extent.height + margin ||
                std::abs(py - CGRectGetMaxY(container)) <= extent.height + margin;
            for (size_t channel = 0; channel < 4; ++channel) {
                const size_t index = (y * actual.width + x) * 4 + channel;
                const int difference = std::abs(int(a[index]) - int(b[index]));
                if (nearX && nearY) {
                    inside.push_back(difference);
                } else {
                    comparison.outsideMaximum = std::max(comparison.outsideMaximum, difference);
                }
            }
        }
    }
    if (!inside.empty()) {
        comparison.insideMaximum = *std::max_element(inside.begin(), inside.end());
        std::nth_element(inside.begin(), inside.begin() + inside.size() * 999 / 1000, inside.end());
        comparison.insideP999 = inside[inside.size() * 999 / 1000];
    }
    return comparison;
}

CGSize cornerExtent(LightmorphCornerCurve curve, CGSize scale) {
    const CGFloat extent = kRadius * (curve == LightmorphCornerCurveContinuous ? 1.516390 : 1);
    return CGSizeMake(extent * scale.width, extent * scale.height);
}

const char *curveName(LightmorphCornerCurve curve) {
    return curve == LightmorphCornerCurveContinuous ? "continuous" : "circular";
}

} // namespace

@interface LightmorphCornerMaskTests : XCTestCase
@end

@implementation LightmorphCornerMaskTests

/// With or without a destination reader in a corner, the container masks its four corners in place,
/// without a group; outside the corners it matches the isolated group on whole-pixel frames.
- (void)testRoundedContainersMaskTheirCornersInPlace {
    LIGHTMORPH_REQUIRE_METAL();
    for (const CGRect frame : {CGRectMake(28, 20, 64, 48), CGRectMake(28.4, 20.3, 64, 48)}) {
        for (const bool readsDestination : {false, true}) {
            for (const LightmorphCornerCurve curve : {LightmorphCornerCurveCircular, LightmorphCornerCurveContinuous}) {
                for (const CGFloat scale : {1.0, 2.0, 3.0}) {
                    const auto mask = render(cornerScene(frame, curve, readsDestination, false), scale);
                    const auto reference = render(cornerScene(frame, curve, readsDestination, true), scale);
                    NSString *name = [NSString stringWithFormat:@"%s %.0fx at %.1f, %.1f%s", curveName(curve), scale,
                        frame.origin.x, frame.origin.y, readsDestination ? ", copy and restore" : ""];
                    XCTAssertEqual(mask.metrics.cornerMasks, 1u, @"%@", name);
                    XCTAssertEqual(mask.metrics.cornerMaskRegions, 4u, @"%@: begin skips no corner", name);
                    // Only the backdrop's own group: the clip takes no surface.
                    XCTAssertEqual(mask.metrics.offscreenGroups, readsDestination ? 1u : 0u, @"%@", name);
                    // Composites alone keep the destination's pass: the saved copy aliases its
                    // auxiliary attachment. The backdrop's capture would end that pass first.
                    XCTAssertEqual(mask.metrics.cornerMaskAliases, readsDestination ? 0u : 1u, @"%@", name);
                    if (readsDestination) {
                        // The backdrop's capture ends the pass; the copy shares that end and the
                        // restoration the children's pass.
                        XCTAssertLessThanOrEqual(mask.metrics.frameTargetSegments, 3u, @"%@", name);
                    }
                    if (frame.origin.x == std::floor(frame.origin.x)) {
                        const auto comparison = compare(mask.readback, reference.readback, frame, cornerExtent(curve, CGSizeMake(1, 1)), scale);
                        XCTAssertLessThanOrEqual(comparison.outsideMaximum, 1, @"%@: outside the corner regions", name);
                    }
                }
            }
        }
    }
}

/// A rounded container whose only entry is a rounded container of the same frame: both bracket their
/// corners in place, the inner one inside the outer one's capture and restoration.
- (void)testNestedContainersEachMaskTheirCorners {
    LIGHTMORPH_REQUIRE_METAL();
    const auto scene = [](CGRect frame, LightmorphCornerCurve curve, bool isolated) {
        LightmorphLayer *root = page();
        NSMutableArray<LightmorphLayer *> *children = [cornerChildren() mutableCopy];
        [children insertObject:transparentBackdrop(CGRectMake(-6, -6, 20, 20)) atIndex:1];
        LightmorphLayer *inner = roundedContainer(CGRectMake(0, 0, frame.size.width, frame.size.height), curve, children);
        LightmorphLayer *outer = roundedContainer(frame, curve, @[ inner ]);
        outer.isolatesCompositing = isolated;
        [root addSublayer:outer];
        return root;
    };
    for (const CGRect frame : {CGRectMake(28, 20, 64, 48), CGRectMake(28.4, 20.3, 64, 48)}) {
        for (const LightmorphCornerCurve curve : {LightmorphCornerCurveCircular, LightmorphCornerCurveContinuous}) {
            for (const CGFloat scale : {1.0, 3.0}) {
                const auto mask = render(scene(frame, curve, false), scale);
                const auto reference = render(scene(frame, curve, true), scale);
                NSString *name = [NSString stringWithFormat:@"%s %.0fx at %.1f, %.1f", curveName(curve), scale, frame.origin.x, frame.origin.y];
                XCTAssertEqual(mask.metrics.cornerMasks, 2u, @"%@: the inner and the outer container mask", name);
                if (frame.origin.x == std::floor(frame.origin.x)) {
                    const auto comparison = compare(mask.readback, reference.readback, frame, cornerExtent(curve, CGSizeMake(1, 1)), scale);
                    XCTAssertLessThanOrEqual(comparison.outsideMaximum, 1, @"%@: outside the corner regions", name);
                }
            }
        }
    }
}

/// The last column of an oversized child must not leak past a pill ending on a pixel center.
- (void)testPillExcludesRightEdgeAtPixelCenter {
    LIGHTMORPH_REQUIRE_METAL();
    const auto background = simd_make_float4(0, 0, 0, 1);
    const auto fill = simd_make_float4(0, 1, 0, 1);
    LightmorphLayer *root = solid(CGRectMake(0, 0, 96, 60), background);
    LightmorphLayer *pill = roundedContainer(CGRectMake(12.5, 16, 63, 28), LightmorphCornerCurveContinuous, @[
        solid(CGRectMake(0, 0, 80, 32), fill),
    ]);
    pill.cornerRadius = 14;
    [root addSublayer:pill];
    const auto result = render(root, 3);
    XCTAssertEqual(result.metrics.cornerMasks, 1u);
    // The right edge is at 226.5 px. Check the column beside both corners and the center.
    for (NSUInteger y : {54u, 90u, 126u}) {
        LightmorphAssertPixel(result.readback, 226, y, background, 0);
    }
    LightmorphAssertPixel(result.readback, 222, 90, fill, 0);
}

/// A pill: a continuous corner's extent is capped at (height + 1) / 2, so the top and bottom corners'
/// quads meet. begin captures each corner on its own, without merging, with or without a destination
/// reader at one end.
- (void)testPillCornersAreCapturedSeparately {
    LIGHTMORPH_REQUIRE_METAL();
    for (const CGRect frame : {CGRectMake(12, 30, 96, 32), CGRectMake(12.4, 30.3, 96, 32)})
    for (const bool readsDestination : {false, true}) {
        const auto scene = [&](bool isolated) {
            LightmorphLayer *root = page();
            NSMutableArray<LightmorphLayer *> *children = [@[
                solid(CGRectMake(-4, -4, 30, 40), simd_make_float4(0.45, 0.05, 0.05, 0.5)),
                solid(CGRectMake(-2, -6, 20, 44), simd_make_float4(0.05, 0.35, 0.05, 0.5)),
                solid(CGRectMake(70, -4, 30, 40), simd_make_float4(0.2, 0.4, 0.9, 1)),
                solid(CGRectMake(80, -6, 20, 44), simd_make_float4(0.45, 0.4, 0.05, 0.5)),
            ] mutableCopy];
            if (readsDestination) {
                [children insertObject:transparentBackdrop(CGRectMake(-4, -4, 20, 40)) atIndex:1];
            }
            LightmorphLayer *container = roundedContainer(frame, LightmorphCornerCurveContinuous, children);
            container.isolatesCompositing = isolated;
            [root addSublayer:container];
            return root;
        };
        const auto mask = render(scene(false), 3);
        const auto reference = render(scene(true), 3);
        NSString *name = [NSString stringWithFormat:@"%s at %.1f, %.1f", readsDestination ? "reader" : "no reader", frame.origin.x, frame.origin.y];
        XCTAssertEqual(mask.metrics.cornerMasks, 1u, @"%@", name);
        XCTAssertEqual(mask.metrics.cornerMaskRegions, 4u, @"%@: one capture per corner", name);
        if (frame.origin.x == std::floor(frame.origin.x)) {
            // The corners span the whole height: compare the ends as corner regions.
            const auto comparison = compare(mask.readback, reference.readback, frame, CGSizeMake(16 * 1.516390, 16), 3);
            XCTAssertLessThanOrEqual(comparison.outsideMaximum, 1, @"%@", name);
        }
    }
}

/// A sublayer that erases (destination-out) in a masked corner reads the destination: the corner is
/// copied and restored, so it erases the same pixels inside the region as outside it, as an
/// unrounded container's sublayer erases them. The container does not allow group blending, so the
/// eraser reaches the destination; with group blending the container is a group and erases only itself.
- (void)testAnErasingSublayerInAMaskedCornerErasesTheDestination {
    LIGHTMORPH_REQUIRE_METAL();
    const auto scene = [](CGFloat radius) {
        LightmorphLayer *root = page();
        LightmorphLayer *eraser = solid(CGRectMake(-4, -4, 44, 30), simd_make_float4(1, 1, 1, 1));
        eraser.compositingMode = LightmorphCompositingModeDestinationOut;
        LightmorphLayer *container = roundedContainer(CGRectMake(28, 20, 64, 48), LightmorphCornerCurveContinuous, @[
            solid(CGRectMake(-6, -6, 30, 24), simd_make_float4(0.9, 0.2, 0.2, 1)),
            eraser,
        ]);
        container.cornerRadius = radius;
        container.allowsGroupBlending = NO;
        [root addSublayer:container];
        return root;
    };
    const auto rounded = render(scene(kRadius), 3);
    const auto square = render(scene(0), 3);
    XCTAssertEqual(rounded.metrics.cornerMasks, 1u, @"the erasing entry is a destination reader");
    // Inside the top-left corner's region, away from the curve, and outside the region: erased as
    // by the unrounded container.
    for (const CGPoint point : {CGPointMake(28 + 14, 20 + 14), CGPointMake(28 + 34, 20 + 10)}) {
        const NSUInteger x = (NSUInteger)(point.x * 3);
        const NSUInteger y = (NSUInteger)(point.y * 3);
        const size_t index = (y * rounded.readback.width + x) * 4;
        const auto *a = static_cast<const uint8_t *>(rounded.readback.data.bytes) + index;
        const auto *b = static_cast<const uint8_t *>(square.readback.data.bytes) + index;
        XCTAssertEqual(std::memcmp(a, b, 4), 0, @"at %.0f, %.0f: %d,%d,%d,%d against %d,%d,%d,%d", point.x, point.y,
            a[0], a[1], a[2], a[3], b[0], b[1], b[2], b[3]);
    }
}

/// Under a scale the corner squares follow the container's mapping: a container scaled by 1.5, with a
/// destination reader in its top-left corner, draws as the same container laid out at 1.5 times its
/// size and radius.
- (void)testCornerMasksFollowAScaledContainer {
    LIGHTMORPH_REQUIRE_METAL();
    for (const LightmorphCornerCurve curve : {LightmorphCornerCurveCircular, LightmorphCornerCurveContinuous}) {
        // Scaled about its center (52, 40), the container covers (4, 4)–(100, 76) in the root.
        LightmorphLayer *scaled = page();
        NSMutableArray<LightmorphLayer *> *scaledChildren = [cornerChildren() mutableCopy];
        [scaledChildren insertObject:transparentBackdrop(CGRectMake(-6, -6, 20, 20)) atIndex:1];
        LightmorphLayer *container = roundedContainer(CGRectMake(20, 16, 64, 48), curve, scaledChildren);
        container.transform = CATransform3DMakeScale(1.5, 1.5, 1);
        [scaled addSublayer:container];
        LightmorphLayer *laidOut = page();
        NSMutableArray<LightmorphLayer *> *children = [NSMutableArray array];
        for (LightmorphLayer *child in cornerChildren()) {
            const CGRect frame = child.frame;
            LightmorphLayer *large = solid(CGRectMake(frame.origin.x * 1.5, frame.origin.y * 1.5, frame.size.width * 1.5,
                frame.size.height * 1.5), static_cast<LightmorphSolidColorContent *>(child.content).color);
            [children addObject:large];
        }
        [children insertObject:transparentBackdrop(CGRectMake(-9, -9, 30, 30)) atIndex:1];
        LightmorphLayer *large = roundedContainer(CGRectMake(4, 4, 96, 72), curve, children);
        large.cornerRadius = kRadius * 1.5;
        [laidOut addSublayer:large];
        const auto mask = render(scaled, 2);
        const auto reference = render(laidOut, 2);
        XCTAssertEqual(mask.metrics.cornerMasks, 1u, @"%s", curveName(curve));
        XCTAssertEqual(mask.metrics.cornerMaskRegions, 4u, @"%s", curveName(curve));
        XCTAssertEqual(mask.metrics.projectionPasses, 0u);
        const auto comparison = compare(mask.readback, reference.readback, CGRectMake(4, 4, 96, 72),
            cornerExtent(curve, CGSizeMake(1.5, 1.5)), 2);
        XCTAssertLessThanOrEqual(comparison.outsideMaximum, 1, @"%s", curveName(curve));
        XCTAssertLessThanOrEqual(comparison.insideMaximum, 2, @"%s", curveName(curve));
        XCTAssertLessThanOrEqual(comparison.insideP999, 1, @"%s", curveName(curve));
    }
}

/// The container's own background counts as an entry: with a destination reader over a corner the
/// corner is masked in place, and the background is covered once there — matching the container
/// without the reader (whose background is the only entry and clipped once). An isolated group
/// would cover it twice (its rounded shape, then the group's clip).
- (void)testBackgroundAndAReaderMaskTheirCorner {
    LIGHTMORPH_REQUIRE_METAL();
    const auto scene = [](bool reader) {
        LightmorphLayer *root = page();
        LightmorphLayer *container = roundedContainer(CGRectMake(28, 20, 64, 48), LightmorphCornerCurveCircular,
            reader ? @[ transparentBackdrop(CGRectMake(-6, -6, 24, 24)) ] : @[]);
        [container _cppLayer]->setBackgroundColor(lightmorph::Color{0.95f, 0.95f, 0.95f, 1});
        [root addSublayer:container];
        return root;
    };
    const auto rendering = render(scene(true), 3);
    const auto reference = render(scene(false), 3);
    XCTAssertEqual(rendering.metrics.cornerMasks, 1u);
    XCTAssertEqual(reference.metrics.offscreenGroups, 0u);
    const auto comparison = compare(rendering.readback, reference.readback, CGRectMake(28, 20, 64, 48),
        cornerExtent(LightmorphCornerCurveCircular, CGSizeMake(1, 1)), 3);
    XCTAssertLessThanOrEqual(comparison.outsideMaximum, 1);
    XCTAssertLessThanOrEqual(comparison.insideMaximum, 2);
    XCTAssertLessThanOrEqual(comparison.insideP999, 1);
}

/// A backdrop reaching a masked corner keeps its own capture and reads the container's entries
/// drawn so far in place: the corner is masked by a copy of the destination's corner restored
/// after the entries; the container still takes no surface.
- (void)testBackdropInAMaskedCornerKeepsItsCapture {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphBackdropLayer *backdrop = [LightmorphBackdropLayer new];
    backdrop.frame = CGRectMake(-6, -6, 30, 26);
    LightmorphColorMatrixFilter *halving = [LightmorphColorMatrixFilter new];
    LightmorphColorMatrix matrix = LightmorphColorMatrixIdentity;
    matrix.m11 = matrix.m22 = matrix.m33 = 0.5;
    halving.colorMatrix = matrix;
    backdrop.filters = @[ halving ];
    LightmorphLayer *root = page();
    LightmorphLayer *container = roundedContainer(CGRectMake(28, 20, 64, 48), LightmorphCornerCurveContinuous, @[
        solid(CGRectMake(-4, -4, 20, 20), simd_make_float4(0.9, 0.2, 0.2, 1)),
        backdrop,
    ]);
    [root addSublayer:container];
    const auto rendering = render(root, 3);
    container.clipToBounds = NO;
    const auto unclipped = render(root, 3);
    XCTAssertEqual(rendering.metrics.cornerMasks, 1u);
    XCTAssertEqual(rendering.metrics.offscreenGroups, unclipped.metrics.offscreenGroups, @"the clip adds no group");
    XCTAssertEqual(rendering.metrics.cornerMaskFallbacks, 0u);
    XCTAssertGreaterThanOrEqual(rendering.metrics.backdropCaptures, 1u);
    // The backdrop halves the red square: inside the container, away from the corner's curve.
    const auto *bytes = static_cast<const uint8_t *>(rendering.readback.data.bytes);
    const NSUInteger x = (NSUInteger)((28 + 10) * 3);
    const NSUInteger y = (NSUInteger)((20 + 10) * 3);
    const size_t index = (y * rendering.readback.width + x) * 4;
    XCTAssertEqualWithAccuracy(bytes[index + 2], 115, 3, @"red channel of the halved square (BGRA)");
}

/// The textures a corner mask's entries consume are released after the pass they keep open for the
/// restoration has ended, so `LIGHTMORPH_POISON_RELEASED` overwrites them as it does in any list: the mask
/// poisons as many released textures as the same container unclipped, and its pixels are the same
/// poisoned or not.
- (void)testTexturesConsumedUnderAMaskedCornerArePoisonedOnRelease {
    LIGHTMORPH_REQUIRE_METAL();
    const auto scene = [](bool clips) {
        LightmorphLayer *group = [LightmorphLayer new];
        group.frame = CGRectMake(20, 8, 30, 30);
        group.opacity = 0.6;
        [group addSublayer:solid(CGRectMake(0, 0, 20, 20), simd_make_float4(0.9, 0.2, 0.2, 1))];
        [group addSublayer:solid(CGRectMake(8, 8, 20, 20), simd_make_float4(0.2, 0.2, 0.9, 1))];
        LightmorphLayer *root = page();
        LightmorphLayer *container = roundedContainer(CGRectMake(28, 20, 64, 48), LightmorphCornerCurveContinuous, @[
            solid(CGRectMake(-4, -4, 20, 20), simd_make_float4(0.9, 0.6, 0.2, 1)),
            transparentBackdrop(CGRectMake(-6, -6, 20, 20)),
            group,
        ]);
        container.clipToBounds = clips;
        [root addSublayer:container];
        return root;
    };
    const auto poisoned = [&](bool clips, bool poisons) {
        LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:scene(clips) renderScale:3];
        [harness.renderer _setRecordsFrameMetrics:YES];
        [harness.renderer _setPoisonsReleasedTextures:poisons];
        Rendering rendering;
        rendering.readback = [[LightmorphTextureReadback alloc] initWithTexture:[harness render].texture device:harness.device];
        rendering.metrics = [harness.renderer _lastFrameMetrics];
        return rendering;
    };
    const auto masked = poisoned(true, true);
    const auto unclipped = poisoned(false, true);
    const auto clean = poisoned(true, false);
    XCTAssertEqual(masked.metrics.cornerMasks, 1u);
    const auto poison = (size_t)lightmorph::RenderPassReason::poison;
    XCTAssertGreaterThan(unclipped.metrics.reasons[poison].passes, 0u);
    XCTAssertEqual(masked.metrics.reasons[poison].passes, unclipped.metrics.reasons[poison].passes);
    XCTAssertTrue(lightmorph::testing::compareRaw(masked.readback.imageView, clean.readback.imageView).equal());
}

/// The same container under a rotation, so that the backdrop reads an accumulated copy of the
/// projected subtree's destination: the copy's pass ends with its list although the masked
/// container's entries keep the container's pass open for the restoration. Away from the corner's
/// curve the halved square equals the unclipped container's.
- (void)testBackdropInAMaskedCornerUnderAProjectionEndsItsCapturePass {
    LIGHTMORPH_REQUIRE_METAL();
    const auto scene = [](bool clips, bool halves) {
        LightmorphBackdropLayer *backdrop = [LightmorphBackdropLayer new];
        backdrop.frame = CGRectMake(-6, -6, 30, 26);
        LightmorphColorMatrixFilter *halving = [LightmorphColorMatrixFilter new];
        LightmorphColorMatrix matrix = LightmorphColorMatrixIdentity;
        matrix.m11 = matrix.m22 = matrix.m33 = halves ? 0.5 : 1;
        halving.colorMatrix = matrix;
        backdrop.filters = @[ halving ];
        LightmorphLayer *root = page();
        LightmorphLayer *rotated = [LightmorphLayer new];
        rotated.frame = root.bounds;
        rotated.transform = CATransform3DMakeRotation(0.2, 0, 0, 1);
        LightmorphLayer *container = roundedContainer(CGRectMake(28, 20, 64, 48), LightmorphCornerCurveContinuous, @[
            solid(CGRectMake(-4, -4, 20, 20), simd_make_float4(0.9, 0.2, 0.2, 1)),
            backdrop,
        ]);
        container.clipToBounds = clips;
        [rotated addSublayer:container];
        [root addSublayer:rotated];
        return root;
    };
    const auto rendering = render(scene(true, true), 3);
    const auto unclipped = render(scene(false, true), 3);
    const auto unhalved = render(scene(true, false), 3);
    XCTAssertEqual(rendering.metrics.cornerMasks, 1u);
    XCTAssertGreaterThanOrEqual(rendering.metrics.projectionPasses, 1u);
    XCTAssertGreaterThanOrEqual(rendering.metrics.accumulatedCaptures, 1u);
    // The halved square's point (38, 30), rotated about the root's center.
    const double angle = 0.2;
    const double x = 60 + (38 - 60) * std::cos(angle) - (30 - 45) * std::sin(angle);
    const double y = 45 + (38 - 60) * std::sin(angle) + (30 - 45) * std::cos(angle);
    const size_t index = ((size_t)(y * 3) * rendering.readback.width + (size_t)(x * 3)) * 4;
    const auto red = [&](const Rendering &frame) {
        return (int)static_cast<const uint8_t *>(frame.readback.data.bytes)[index + 2];
    };
    XCTAssertLessThanOrEqual(std::abs(red(rendering) - red(unclipped)), 1);
    XCTAssertGreaterThan(red(unhalved) - red(rendering), 60, @"the point lies in the halved square");
    // Against the isolated group, projected as a whole: the corner children with a backdrop that
    // reads the destination and draws nothing, so isolation changes nothing it reads.
    const auto rotatedScene = [](bool isolated) {
        LightmorphLayer *root = page();
        LightmorphLayer *rotated = [LightmorphLayer new];
        rotated.frame = root.bounds;
        rotated.transform = CATransform3DMakeRotation(0.2, 0, 0, 1);
        NSMutableArray<LightmorphLayer *> *children = [cornerChildren() mutableCopy];
        [children insertObject:transparentBackdrop(CGRectMake(-6, -6, 20, 20)) atIndex:1];
        LightmorphLayer *container = roundedContainer(CGRectMake(28, 20, 64, 48), LightmorphCornerCurveContinuous, children);
        container.isolatesCompositing = isolated;
        [rotated addSublayer:container];
        [root addSublayer:rotated];
        return root;
    };
    const auto masked = render(rotatedScene(false), 3);
    const auto group = render(rotatedScene(true), 3);
    XCTAssertEqual(masked.metrics.cornerMasks, 1u);
    const auto display = lightmorph::testing::compareDisplaySpace(masked.readback.imageView, group.readback.imageView);
    XCTAssertTrue(display.withinGate(), @"max %d levels, p99.9 %d", display.worst().maxLevels, display.worst().p999Levels);
}

@end
