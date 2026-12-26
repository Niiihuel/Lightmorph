//
//  Created by ktiays on 2026/9/18.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "PlatformTests/LightmorphTestSupport.h"
#import "Bridge/LightmorphLayerRenderer+Private.h"
#import "include/LightmorphSDFLayer.h"
#import "include/LightmorphLayerImageContent.h"
#import "include/LightmorphBackdropLayer.h"
#import "include/LightmorphPortalLayer.h"
#import "include/LightmorphColorMatrixFilter.h"
#import "include/LightmorphVibrantColorMatrixFilter.h"
#include <cmath>
#include <algorithm>

static LightmorphSDFLayer *highlightField() {
    LightmorphSDFLayer *field = [LightmorphSDFLayer new];
    field.frame = CGRectMake(0, 0, 128, 128);
    [field addSublayer:LightmorphMakeSDFElement(CGRectMake(16, 16, 96, 96), 48, LightmorphCornerCurveCircular)];
    return field;
}

// Default highlight configuration with both lights from above (angle 0).
static LightmorphSDFKeyFillHighlightEffect *highlightFromAbove() {
    LightmorphSDFKeyFillHighlightEffect *effect = [LightmorphSDFKeyFillHighlightEffect new];
    effect.keyAngle = 0;
    effect.fillAngle = 0;
    return effect;
}

@interface LightmorphKeyFillHighlightTests : XCTestCase
@end

@implementation LightmorphKeyFillHighlightTests

- (void)testBoundedPortalHighlightMatchesFullDomain {
    LIGHTMORPH_REQUIRE_METAL();
    for (CGFloat scale : {1.0, 2.0}) {
        LightmorphLayer *root = [LightmorphLayer new];
        root.frame = CGRectMake(0, 0, 200, 180);
        CGImageRef image = LightmorphCreateTestImage(200, 180, LightmorphTestImageChecker, 12);
        root.content = [[LightmorphLayerImageContent alloc] initWithCGImage:image];
        CGImageRelease(image);
        LightmorphSDFLayer *source = highlightField();
        source.effect = highlightFromAbove();
        // Root placement is deliberately different from the replay destination.
        source.position = CGPointMake(900, 700);
        // The portal's replay is the coverage of an ordinary layer drawing a vibrant matrix.
        LightmorphLayer *panel = [LightmorphLayer new];
        panel.frame = CGRectMake(30.25, 20.75, 128, 128);
        [root addSublayer:panel];
        LightmorphPortalLayer *portal = [LightmorphPortalLayer new];
        portal.frame = panel.bounds;
        portal.sourceLayer = source;
        [panel addSublayer:portal];
        LightmorphVibrantColorMatrixFilter *vibrant = [LightmorphVibrantColorMatrixFilter new];
        LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:scale];
        panel.filters = @[ vibrant ];
        portal.filters = @[[LightmorphColorMatrixFilter new]];
        [harness render];
        NSData *reference = [[harness.output readback] copy];
        portal.filters = @[];
        [harness render];
        NSData *actual = [harness.output readback];
        XCTAssertEqual(reference.length, actual.length);
        const auto *a = static_cast<const uint8_t *>(reference.bytes);
        const auto *b = static_cast<const uint8_t *>(actual.bytes);
        int maximum = 0;
        for (NSUInteger i = 0; i < reference.length; ++i) {
            maximum = std::max(maximum, std::abs(int(a[i]) - int(b[i])));
        }
        XCTAssertLessThanOrEqual(maximum, 1, @"scale=%g", scale);
    }
}

- (void)testIdentityVibrantHighlightDoesNotPaintWhite {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 128, 128);
    CGImageRef image = LightmorphCreateTestImage(128, 128, LightmorphTestImageChecker, 16);
    root.content = [[LightmorphLayerImageContent alloc] initWithCGImage:image];
    CGImageRelease(image);
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:2];
    [harness render];
    NSData *before = [[harness.output readback] copy];
    LightmorphLayer *overlay = [LightmorphLayer new];
    overlay.frame = root.bounds;
    LightmorphSDFLayer *highlight = highlightField();
    highlight.effect = highlightFromAbove();
    [overlay addSublayer:highlight];
    LightmorphVibrantColorMatrixFilter *vibrant = [LightmorphVibrantColorMatrixFilter new];
    vibrant.clampLimit = 1;
    overlay.filters = @[vibrant];
    [root addSublayer:overlay];
    [harness render];
    NSData *after = [harness.output readback];
    const uint8_t *a = (const uint8_t *)before.bytes;
    const uint8_t *b = (const uint8_t *)after.bytes;
    for (NSUInteger i = 0; i < before.length; ++i) {
        XCTAssertLessThanOrEqual(std::abs((int)a[i] - (int)b[i]), 1);
    }
}

@end
