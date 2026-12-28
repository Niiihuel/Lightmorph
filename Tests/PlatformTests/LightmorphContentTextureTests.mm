//
//  Created by ktiays on 2026/9/25.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "PlatformTests/LightmorphTestSupport.h"
#import "Bridge/LightmorphLayerRenderer+Private.h"
#include "Metal/LayerRenderer.h"
#import "include/LightmorphPath.h"
#import "include/LightmorphShapeLayer.h"
#include "Diagnostics/Diagnostics.h"
#include <string>
#include <vector>

/// Collects the diagnostics reported while it is alive.
class CollectedDiagnostics {
public:
    CollectedDiagnostics() : sink_([this](const lightmorph::Diagnostic &diagnostic) {
        messages_.emplace_back(diagnostic.message);
    }) {}

    bool contains(const char *text) const {
        for (const auto &message : messages_) {
            if (message.find(text) != std::string::npos) {
                return true;
            }
        }
        return false;
    }

    void clear() {
        messages_.clear();
    }

private:
    std::vector<std::string> messages_;
    lightmorph::ScopedDiagnosticSink sink_;
};

static LightmorphLayer *contentLayer(CGRect frame, CGSize pixelSize, simd_float4 color) {
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.frame = frame;
    layer.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:pixelSize color:color];
    return layer;
}

static const simd_float4 LightmorphYellow = {1, 1, 0, 1};
static const simd_float4 LightmorphCyan = {0, 1, 1, 1};
static const simd_float4 LightmorphMagenta = {1, 0, 1, 1};

@interface LightmorphContentTextureTests : XCTestCase
@end

@implementation LightmorphContentTextureTests

// A content larger than half the shared atlas limit takes a texture of its own size, and the
// shared atlas keeps only what it admits.
- (void)testOversizedContentTakesADedicatedTextureBesideNormalContent {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 64, 64);
    [root addSublayer:contentLayer(CGRectMake(0, 0, 16, 16), CGSizeMake(8, 8), LightmorphRed)];
    LightmorphLayer *tall = contentLayer(CGRectMake(20, 0, 16, 40), CGSizeMake(64, 5000), LightmorphBlue);
    [root addSublayer:tall];
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    [harness.renderer _setRecordsFrameMetrics:YES];

    LightmorphTestOutput *output = [harness render];
    LightmorphAssertPixel(output, 8, 8, LightmorphRed, 0.02f);
    LightmorphAssertPixel(output, 28, 20, LightmorphBlue, 0.02f);
    auto metrics = [harness.renderer _lastFrameMetrics];
    XCTAssertEqual(metrics.dedicatedSlots, 1u);
    XCTAssertGreaterThanOrEqual(metrics.dedicatedSlotBytes, 64u * 5000u * 4u);
    XCTAssertLessThan(metrics.dedicatedSlotBytes, 2u * 64u * 5000u * 4u, @"the dedicated texture has the slot's size, not a power-of-two square");
    XCTAssertLessThan(metrics.atlasBytes, 1u << 20, @"the shared atlas holds only the 8 x 8 content");

    [harness render];
    XCTAssertEqual([harness.renderer _lastFrameMetrics].atlasRasterAttempts, 0u, @"a kept dedicated slot is not rasterized again");

    // Once it is small enough, the content moves into the shared atlas and its texture is released.
    tall.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(16, 40) color:LightmorphGreen];
    output = [harness render];
    LightmorphAssertPixel(output, 8, 8, LightmorphRed, 0.02f);
    LightmorphAssertPixel(output, 28, 20, LightmorphGreen, 0.02f);
    metrics = [harness.renderer _lastFrameMetrics];
    XCTAssertEqual(metrics.dedicatedSlots, 0u);
    XCTAssertEqual(metrics.dedicatedSlotBytes, 0u);
}

// Admitted contents that do not fit together within the shared atlas limit: the ones left out
// take dedicated textures and every content, including the small one, stays drawn.
- (void)testContentsThatDoNotFitTogetherKeepEveryContentDrawn {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 64, 128);
    const simd_float4 colors[5] = {LightmorphRed, LightmorphGreen, LightmorphBlue, LightmorphYellow, LightmorphMagenta};
    for (int index = 0; index < 129; ++index) {
        [root addSublayer:contentLayer(CGRectMake(index % 12 * 5, index / 12 * 5, 4, 4), CGSizeMake(500, 250), colors[index % 5])];
    }
    [root addSublayer:contentLayer(CGRectMake(0, 100, 8, 8), CGSizeMake(8, 8), LightmorphCyan)];
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    [harness.renderer _setRecordsFrameMetrics:YES];

    LightmorphTestOutput *output = [harness render];
    for (int index = 0; index < 129; ++index) {
        LightmorphAssertPixel(output, (NSUInteger)(index % 12 * 5 + 2), (NSUInteger)(index / 12 * 5 + 2), colors[index % 5], 0.02f);
    }
    LightmorphAssertPixel(output, 4, 104, LightmorphCyan, 0.02f);
    const auto metrics = [harness.renderer _lastFrameMetrics];
    XCTAssertEqual(metrics.dedicatedSlots, 1u, @"128 slots of 500 x 250 px fill the 4096 px atlas; the last takes its own texture");
    XCTAssertLessThanOrEqual(metrics.atlasBytes, 4096u * 4096u * 4u + (1u << 20), @"the shared atlas stops at its limit");
}

// A failed atlas allocation keeps the previous atlas and the contents it draws; new contents fall
// back to dedicated textures, and a content whose texture cannot be allocated either is retried.
- (void)testFailedAllocationsKeepDrawnContent {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 64, 64);
    [root addSublayer:contentLayer(CGRectMake(0, 0, 8, 8), CGSizeMake(8, 8), LightmorphRed)];
    [root addSublayer:contentLayer(CGRectMake(12, 0, 8, 8), CGSizeMake(8, 8), LightmorphGreen)];
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    [harness.renderer _setRecordsFrameMetrics:YES];
    LightmorphTestOutput *output = [harness render];
    LightmorphAssertPixel(output, 4, 4, LightmorphRed, 0.02f);
    LightmorphAssertPixel(output, 16, 4, LightmorphGreen, 0.02f);
    const uint64_t atlasBytes = [harness.renderer _lastFrameMetrics].atlasBytes;

    auto &renderer = [harness.renderer _cppRenderer];
    id<MTLDevice> device = renderer.device();
    CollectedDiagnostics diagnostics;
    // Growing the atlas fails; smaller textures are still created.
    renderer.setContentTextureAllocator([device](MTLTextureDescriptor *descriptor) -> id<MTLTexture> {
        if (descriptor.width >= 64) {
            return nil;
        }
        return [device newTextureWithDescriptor:descriptor];
    });
    [root addSublayer:contentLayer(CGRectMake(24, 0, 8, 8), CGSizeMake(40, 40), LightmorphBlue)];
    output = [harness render];
    LightmorphAssertPixel(output, 4, 4, LightmorphRed, 0.02f);
    LightmorphAssertPixel(output, 16, 4, LightmorphGreen, 0.02f);
    LightmorphAssertPixel(output, 28, 4, LightmorphBlue, 0.02f);
    auto metrics = [harness.renderer _lastFrameMetrics];
    XCTAssertEqual(metrics.atlasBytes, atlasBytes, @"the previous atlas is kept");
    XCTAssertEqual(metrics.dedicatedSlots, 1u);
    XCTAssertTrue(diagnostics.contains("could not allocate a 64 px content atlas"));

    // Every allocation fails: the drawn contents stay drawn and the added one is not drawn.
    diagnostics.clear();
    renderer.setContentTextureAllocator([](MTLTextureDescriptor *) -> id<MTLTexture> {
        return nil;
    });
    [root addSublayer:contentLayer(CGRectMake(36, 0, 8, 8), CGSizeMake(30, 30), LightmorphYellow)];
    output = [harness render];
    LightmorphAssertPixel(output, 4, 4, LightmorphRed, 0.02f);
    LightmorphAssertPixel(output, 16, 4, LightmorphGreen, 0.02f);
    LightmorphAssertPixel(output, 28, 4, LightmorphBlue, 0.02f);
    LightmorphAssertPixel(output, 40, 4, LightmorphClear, 0.02f);
    XCTAssertTrue(diagnostics.contains("could not allocate dedicated textures for 1 content(s)"));

    // With allocation restored, the next frame draws it.
    renderer.setContentTextureAllocator(nullptr);
    output = [harness render];
    LightmorphAssertPixel(output, 4, 4, LightmorphRed, 0.02f);
    LightmorphAssertPixel(output, 28, 4, LightmorphBlue, 0.02f);
    LightmorphAssertPixel(output, 40, 4, LightmorphYellow, 0.02f);
}

// A content larger than the device's texture limit is reported and not drawn; the others are.
- (void)testContentBeyondTheTextureLimitIsReported {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 64, 64);
    [root addSublayer:contentLayer(CGRectMake(0, 0, 8, 8), CGSizeMake(8, 8), LightmorphRed)];
    [root addSublayer:contentLayer(CGRectMake(20, 0, 8, 40), CGSizeMake(64, 20000), LightmorphBlue)];
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    // After the harness, whose renderer installs the system log sink once per process.
    CollectedDiagnostics diagnostics;
    LightmorphTestOutput *output = [harness render];
    LightmorphAssertPixel(output, 4, 4, LightmorphRed, 0.02f);
    LightmorphAssertPixel(output, 24, 20, LightmorphClear, 0.02f);
    XCTAssertTrue(diagnostics.contains("1 content raster(s) exceed the"));
    XCTAssertTrue(diagnostics.contains("the largest is 64x20000 px"));
}

// The reported case: a 402 x 3000 point rounded background at 3x beside a normal shape. It no
// longer grows the shared atlas to 16384 px; it takes a texture of the screen's height and window.
- (void)testTallShapeTakesATextureBoundedByTheScreen {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 402, 874);
    LightmorphShapeLayer *tall = [LightmorphShapeLayer new];
    tall.frame = CGRectMake(0, 0, 402, 3000);
    tall.path = [LightmorphPath pathWithRoundedRect:tall.bounds cornerRadius:24];
    tall.fills = YES;
    tall.fillColor = LightmorphColorMake(1, 0, 0, 1);
    [root addSublayer:tall];
    LightmorphShapeLayer *normal = [LightmorphShapeLayer new];
    normal.frame = CGRectMake(300, 100, 40, 40);
    normal.path = [LightmorphPath pathWithEllipseInRect:normal.bounds];
    normal.fills = YES;
    normal.fillColor = LightmorphColorMake(0, 0, 1, 1);
    [root addSublayer:normal];
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:3];
    [harness.renderer _setRecordsFrameMetrics:YES];

    LightmorphTestOutput *output = [harness render];
    LightmorphAssertPixel(output, 600, 1200, LightmorphRed, 0.02f);
    LightmorphAssertPixel(output, 960, 360, LightmorphBlue, 0.02f);
    const auto metrics = [harness.renderer _lastFrameMetrics];
    XCTAssertEqual(metrics.dedicatedSlots, 1u);
    // The 2622 px screen, its sampling margin and the window's margin and granularity: 1206 x 3328
    // pixels at up to 8 bytes each, against 1 GiB for the 16384 px atlas before.
    XCTAssertLessThanOrEqual(metrics.dedicatedSlotBytes, 1206u * 3328u * 8u + (1u << 20));
    XCTAssertLessThan(metrics.atlasBytes, 16u << 20);
}

@end
