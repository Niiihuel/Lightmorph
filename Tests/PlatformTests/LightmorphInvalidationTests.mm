//
//  Created by ktiays on 2026/9/5.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "PlatformTests/LightmorphTestSupport.h"
#import "include/LightmorphSDFLayer.h"
#import "include/LightmorphGlassBackgroundFilter.h"
#import "include/LightmorphBackdropLayer.h"
#import "include/LightmorphLayerImageContent.h"

/// An output that mutates a layer from inside the draw callback.
@interface LightmorphMutatingOutput : LightmorphTestOutput
@property (nonatomic, strong) LightmorphLayer *layerToMutate;
@property (nonatomic, assign) BOOL didMutate;
@end
@implementation LightmorphMutatingOutput
- (void)renderInContext:(LightmorphRenderContext *)renderContext drawActions:(void (NS_NOESCAPE ^)(id<MTLTexture>))drawingActions {
    [super renderInContext:renderContext drawActions:drawingActions];
    if (!_didMutate) {
        _didMutate = YES;
        _layerToMutate.opacity = 0.25;   // raised during the output callback
    }
}
@end

@interface LightmorphInvalidationTests : XCTestCase
@end

@implementation LightmorphInvalidationTests

static NSUInteger LightmorphCountDifferingPixels(LightmorphTestOutput *output, NSData *before) {
    NSData *after = [output readback];
    if (before.length != after.length) {
        return NSUIntegerMax;
    }
    const uint8_t *a = static_cast<const uint8_t *>(before.bytes);
    const uint8_t *b = static_cast<const uint8_t *>(after.bytes);
    NSUInteger count = 0;
    for (NSUInteger i = 0; i < before.length; i += 4) {
        if (memcmp(a + i, b + i, 4) != 0) {
            count += 1;
        }
    }
    return count;
}

// A setter change must produce a new frame through renderIfNeeded with no manual request.
- (void)testSetterChangesRedrawWithoutManualRequest {
    LIGHTMORPH_REQUIRE_METAL();

    LightmorphLayer *root = [[LightmorphLayer alloc] init];
    root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphLayer *L = [[LightmorphLayer alloc] init];
    L.frame = CGRectMake(0, 0, 32, 32);
    L.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(32, 32) color:LightmorphWhite];
    [root addSublayer:L];

    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    LightmorphTestOutput *output = [harness render];
    NSUInteger frames = output.frameCount;

    [harness.renderer renderIfNeeded];
    XCTAssertEqual(output.frameCount, frames, @"no request, no frame");

    L.opacity = 0.5;
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(output.frameCount, frames + 1);
    LightmorphAssertPixel(output, 16, 16, simd_make_float4(0.5f, 0.5f, 0.5f, 0.5f), 1.5f / 255.0f);

    L.position = CGPointMake(48, 48);
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(output.frameCount, frames + 2);
    LightmorphAssertPixel(output, 16, 16, LightmorphClear, 0.01f);

    harness.renderer.renderScale = 2;
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(output.frameCount, frames + 3);
    XCTAssertEqual(output.texture.width, 128u);
}

- (void)testFilterAndContentNotificationsRedraw {
    LIGHTMORPH_REQUIRE_METAL();

    LightmorphLayer *root = [[LightmorphLayer alloc] init];
    root.frame = CGRectMake(0, 0, 128, 128);

    LightmorphLayer *content = [[LightmorphLayer alloc] init];
    content.frame = CGRectMake(0, 0, 128, 128);
    // A ramp reveals radial displacement even when it stays within the same quadrant.
    CGImageRef ramp = LightmorphCreateTestImage(256, 256, LightmorphTestImageGradient);
    content.content = [[LightmorphLayerImageContent alloc] initWithCGImage:ramp];
    CGImageRelease(ramp);
    [root addSublayer:content];
    LightmorphBackdropLayer *panel = [[LightmorphBackdropLayer alloc] init];
    panel.frame = CGRectMake(0, 0, 128, 128);
    [root addSublayer:panel];
    LightmorphSDFLayer *shape = [[LightmorphSDFLayer alloc] init];
    shape.frame = CGRectMake(0, 0, 128, 128);
    shape.effect = [LightmorphSDFOutputEffect new];
    LightmorphSDFElementLayer *element = LightmorphMakeSDFCircle(CGPointMake(64, 64), 40);
    [shape addSublayer:element];
    [panel addSublayer:shape];
    LightmorphGlassBackgroundFilter *glassFilter = [[LightmorphGlassBackgroundFilter alloc] init];
    glassFilter.shape = shape;
    panel.filters = @[ glassFilter ];

    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    LightmorphTestOutput *output = [harness render];
    NSUInteger frames = output.frameCount;
    NSData *before = [[output readback] copy];

    // Glass parameter (filter notification): any value other than the default.
    {
        auto configuration = glassFilter.innerRefraction;
        configuration.amount = 30;
        glassFilter.innerRefraction = configuration;
    }
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(output.frameCount, frames + 1);
    XCTAssertGreaterThan(LightmorphCountDifferingPixels(output, before), 0u);

    // SDF layer smoothness.
    before = [[output readback] copy];
    shape.smoothness = 1;
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(output.frameCount, frames + 2);

    // Element shape: the same circle with radius 20.
    before = [[output readback] copy];
    element.cornerRadius = 20;
    element.frame = CGRectMake(44, 44, 40, 40);
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(output.frameCount, frames + 3);
    XCTAssertGreaterThan(LightmorphCountDifferingPixels(output, before), 0u);

    before = [[output readback] copy];
    {
        auto configuration = glassFilter.innerRefraction;
        configuration.height = 8;
        glassFilter.innerRefraction = configuration;
    }
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(output.frameCount, frames + 4);
    XCTAssertGreaterThan(LightmorphCountDifferingPixels(output, before), 0u);
    {
        auto configuration = glassFilter.innerRefraction;
        configuration.height = 8;
        glassFilter.innerRefraction = configuration;
    }
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(output.frameCount, frames + 4);
    element.gradientOvalization = 0.5;
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(output.frameCount, frames + 5);
    {
        auto configuration = glassFilter.blur;
        configuration.radius = 6;
        glassFilter.blur = configuration;
    }
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(output.frameCount, frames + 6);
    {
        auto configuration = glassFilter.blur;
        configuration.widths = (LightmorphBlurWidths){1, 1, 1, 1};
        glassFilter.blur = configuration;
    }
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(output.frameCount, frames + 7);
    {
        auto configuration = glassFilter.blur;
        configuration.distances = (LightmorphBlurDistances){-30, -20, -10, 0};
        glassFilter.blur = configuration;
    }
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(output.frameCount, frames + 8);
    {
        auto configuration = glassFilter.blur;
        configuration.distances = (LightmorphBlurDistances){-30, -20, -10, 0};
        glassFilter.blur = configuration;
    }
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(output.frameCount, frames + 8);
    {
        auto configuration = glassFilter.face;
        configuration.colorTransfer.black = 0.3;
        glassFilter.face = configuration;
    }
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(output.frameCount, frames + 9);
    {
        auto configuration = glassFilter.outerRefraction;
        configuration.opacity = 0.4;
        glassFilter.outerRefraction = configuration;
    }
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(output.frameCount, frames + 10);
    {
        auto configuration = glassFilter.bleed;
        configuration.opacity = 0.4;
        glassFilter.bleed = configuration;
    }
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(output.frameCount, frames + 11);
    {
        auto configuration = glassFilter.bleed;
        configuration.blurRadius = 5;
        glassFilter.bleed = configuration;
    }
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(output.frameCount, frames + 12);
    {
        auto configuration = glassFilter.bleed;
        configuration.blurRadius = 5;
        glassFilter.bleed = configuration;
    }
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(output.frameCount, frames + 12);
}

- (void)testContentSetBeforeAttachRendersOnFirstFrame {
    LIGHTMORPH_REQUIRE_METAL();

    LightmorphLayer *child = [[LightmorphLayer alloc] init];
    child.frame = CGRectMake(0, 0, 16, 16);
    child.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(16, 16) color:LightmorphRed];

    LightmorphLayer *root = [[LightmorphLayer alloc] init];
    root.frame = CGRectMake(0, 0, 32, 32);
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    [harness render];
    [root addSublayer:child];   // attached after the renderer exists, content set before
    [harness.renderer renderIfNeeded];
    LightmorphAssertPixel(harness.output, 8, 8, LightmorphRed, 0.02f);
}

- (void)testDetachMutateReattach {
    LIGHTMORPH_REQUIRE_METAL();

    LightmorphLayer *root = [[LightmorphLayer alloc] init];
    root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphSDFLayer *sdf = [[LightmorphSDFLayer alloc] init];
    sdf.frame = CGRectMake(0, 0, 64, 64);
    sdf.effect = [LightmorphSDFOutputEffect new];
    LightmorphSDFElementLayer *element = LightmorphMakeSDFCircle(CGPointMake(16, 32), 10);
    [sdf addSublayer:element];
    LightmorphIdentityFilter *capture = [[LightmorphIdentityFilter alloc] init];
    // The filter input is borrowed; copy it while valid for readback after the frame.
    capture.snapshotsInput = YES;
    sdf.filters = @[ capture ];
    [root addSublayer:sdf];

    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    [harness render];
    LightmorphTextureReadback *fieldPixels = [[LightmorphTextureReadback alloc] initWithTexture:capture.inputSnapshot
                                                                           device:harness.device];
    XCTAssertLessThan([fieldPixels distanceAtX:16 y:32], 0.0);

    [element removeFromSuperlayer];
    element.frame = CGRectMake(38, 22, 20, 20); // the same circle around (48, 32)
    [sdf addSublayer:element];
    [harness.renderer renderIfNeeded];
    fieldPixels = [[LightmorphTextureReadback alloc] initWithTexture:capture.inputSnapshot device:harness.device];
    XCTAssertGreaterThan([fieldPixels distanceAtX:16 y:32], 0.0);
    XCTAssertLessThan([fieldPixels distanceAtX:48 y:32], 0.0);
}

- (void)testRemovingAllContentClearsTheFrame {
    LIGHTMORPH_REQUIRE_METAL();

    LightmorphLayer *root = [[LightmorphLayer alloc] init];
    root.frame = CGRectMake(0, 0, 32, 32);
    LightmorphLayer *L = [[LightmorphLayer alloc] init];
    L.frame = CGRectMake(0, 0, 32, 32);
    L.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(32, 32) color:LightmorphRed];
    [root addSublayer:L];

    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    LightmorphAssertPixel([harness render], 16, 16, LightmorphRed, 0.02f);
    [L removeFromSuperlayer];
    [harness.renderer renderIfNeeded];
    LightmorphAssertPixel(harness.output, 16, 16, LightmorphClear, 0.02f);
}

// The atlas is allocated outside the frame pool, so an offscreen texture of the same size can
// never be handed the live atlas.
- (void)testAtlasSurvivesOffscreenBucketCollision {
    LIGHTMORPH_REQUIRE_METAL();

    LightmorphLayer *root = [[LightmorphLayer alloc] init];
    root.frame = CGRectMake(0, 0, 256, 256);
    LightmorphLayer *A = [[LightmorphLayer alloc] init];
    A.frame = CGRectMake(0, 0, 256, 256);
    A.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(256, 256) color:LightmorphRed];
    [root addSublayer:A];
    LightmorphLayer *B = [[LightmorphLayer alloc] init];
    B.frame = CGRectMake(0, 0, 256, 256);
    B.filters = @[ [[LightmorphIdentityFilter alloc] init] ];
    [root addSublayer:B];
    LightmorphLayer *C = [[LightmorphLayer alloc] init];
    C.frame = CGRectMake(0, 0, 8, 8);
    C.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(8, 8) color:LightmorphBlue];
    [B addSublayer:C];

    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    [harness render];
    [root setNeedsRedraw];
    [harness.renderer renderIfNeeded];
    [root setNeedsRedraw];
    LightmorphTestOutput *output = [harness render];
    LightmorphAssertPixel(output, 128, 128, LightmorphRed, 0.02f);
    LightmorphAssertPixel(output, 4, 4, LightmorphBlue, 0.02f);
}

- (void)testSharedFilterAcrossLayers {
    LIGHTMORPH_REQUIRE_METAL();

    LightmorphLayer *root = [[LightmorphLayer alloc] init];
    root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphIdentityFilter *shared = [[LightmorphIdentityFilter alloc] init];
    LightmorphLayer *A = [[LightmorphLayer alloc] init];
    A.frame = CGRectMake(0, 0, 32, 32);
    A.filters = @[ shared ];
    [root addSublayer:A];
    LightmorphLayer *B = [[LightmorphLayer alloc] init];
    B.frame = CGRectMake(32, 32, 32, 32);
    B.filters = @[ shared ];
    [root addSublayer:B];

    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    LightmorphTestOutput *output = [harness render];
    NSUInteger frames = output.frameCount;

    [[NSNotificationCenter defaultCenter] postNotificationName:LightmorphFilterDidChangeNotification object:shared];
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(output.frameCount, frames + 1, @"both layers observe; a frame is produced");

    A.filters = @[];   // A stops observing; B still does
    [harness.renderer renderIfNeeded];
    frames = output.frameCount;
    [[NSNotificationCenter defaultCenter] postNotificationName:LightmorphFilterDidChangeNotification object:shared];
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(output.frameCount, frames + 1);
}

- (void)testRequestDuringOutputCallbackIsKept {
    LIGHTMORPH_REQUIRE_METAL();

    LightmorphLayer *root = [[LightmorphLayer alloc] init];
    root.frame = CGRectMake(0, 0, 32, 32);
    LightmorphLayer *L = [[LightmorphLayer alloc] init];
    L.frame = CGRectMake(0, 0, 32, 32);
    L.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(32, 32) color:LightmorphWhite];
    [root addSublayer:L];

    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    LightmorphMutatingOutput *output = [[LightmorphMutatingOutput alloc] init];
    output.layerToMutate = L;
    harness.renderer.output = output;
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(output.frameCount, 1u);
    LightmorphAssertPixel(output, 16, 16, LightmorphWhite, 0.02f);
    // The request raised inside the callback survives the frame.
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(output.frameCount, 2u);
    LightmorphAssertPixel(output, 16, 16, simd_make_float4(0.25f, 0.25f, 0.25f, 0.25f), 1.5f / 255.0f);
}

static void LightmorphSpinMainRunLoop(NSTimeInterval seconds) {
    [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:seconds]];
}

// Setters within one run-loop turn become one frame at the end of the turn, with no flush.
- (void)testSettersCoalesceIntoOneFramePerRunLoopTurn {
    LIGHTMORPH_REQUIRE_METAL();

    LightmorphLayer *root = [[LightmorphLayer alloc] init];
    root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphLayer *L = [[LightmorphLayer alloc] init];
    L.frame = CGRectMake(0, 0, 32, 32);
    L.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(32, 32) color:LightmorphWhite];
    [root addSublayer:L];

    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    LightmorphMutatingOutput *output = [[LightmorphMutatingOutput alloc] init];   // mutates L from the first frame
    output.layerToMutate = L;
    harness.renderer.output = output;

    L.position = CGPointMake(48, 48);
    harness.renderer.renderScale = 2;
    XCTAssertEqual(output.frameCount, 0u, @"setters do not render synchronously");

    LightmorphSpinMainRunLoop(0.05);
    XCTAssertEqual(output.frameCount, 2u, @"one frame for the turn, one for the request raised inside it");
    XCTAssertEqual(output.texture.width, 128u);
    LightmorphAssertPixel(output, 96, 96, simd_make_float4(0.25f, 0.25f, 0.25f, 0.25f), 1.5f / 255.0f);
    LightmorphAssertPixel(output, 16, 16, LightmorphClear, 0.01f);

    LightmorphSpinMainRunLoop(0.02);
    XCTAssertEqual(output.frameCount, 2u, @"no change, no frame");
}

- (void)testRunLoopObserverDoesNotRetainRenderer {
    LIGHTMORPH_REQUIRE_METAL();

    __weak LightmorphLayerRenderer *weakRenderer = nil;
    @autoreleasepool {
        LightmorphLayerRenderer *renderer = [[LightmorphLayerRenderer alloc] initWithDevice:MTLCreateSystemDefaultDevice()];
        weakRenderer = renderer;
        LightmorphSpinMainRunLoop(0.01);
    }
    XCTAssertNil(weakRenderer);
    LightmorphSpinMainRunLoop(0.01);
}

- (void)testFailedContentRetriesOnlyOnRequestedFrame {
    LIGHTMORPH_REQUIRE_METAL();

    LightmorphLayer *root = [[LightmorphLayer alloc] init];
    root.frame = CGRectMake(0, 0, 16, 16);
    LightmorphSolidColorContent *content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(16, 16) color:LightmorphRed];
    content.failRendering = YES;
    root.content = content;
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    LightmorphTestOutput *output = [harness render];
    LightmorphAssertPixel(output, 8, 8, LightmorphClear, 0.02f);
    NSUInteger frames = output.frameCount;

    content.failRendering = NO;
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(output.frameCount, frames, @"a failure must not spin the renderer");

    [root setNeedsRedraw];
    [harness.renderer renderIfNeeded];
    XCTAssertEqual(output.frameCount, frames + 1);
    LightmorphAssertPixel(output, 8, 8, LightmorphRed, 0.02f);   // retried on the next requested frame
}

- (void)testRemovedLayerReleasesWhileRendererLives {
    LIGHTMORPH_REQUIRE_METAL();
    __weak LightmorphLayer *weakLayer = nil;
    __weak LightmorphLayer *weakRoot = nil;
    __weak id<LightmorphLayerContent> weakContent = nil;
    __weak LightmorphIdentityFilter *weakFilter = nil;
    @autoreleasepool {
        LightmorphLayer *root = [LightmorphLayer new]; root.frame = CGRectMake(0, 0, 16, 16);
        weakRoot = root;
        LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
        @autoreleasepool {
            LightmorphLayer *layer = [LightmorphLayer new]; layer.frame = root.frame;
            LightmorphIdentityFilter *filter = [LightmorphIdentityFilter new]; layer.filters = @[ filter ];
            layer.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(16, 16) color:LightmorphRed];
            weakLayer = layer; weakContent = layer.content; weakFilter = filter;
            [root addSublayer:layer]; [harness render];
            [layer removeFromSuperlayer];
            // Let the next frame update atlas ownership and drop previous-frame references.
            [harness.renderer renderIfNeeded];
        }
        XCTAssertNil(weakLayer);
        XCTAssertNil(weakContent);
        XCTAssertNil(weakFilter);
        // Renderer and root remain connected while removed children must already be released.
        XCTAssertTrue(harness.renderer.layer == root);
        LightmorphAssertPixel(harness.output, 8, 8, LightmorphClear, 0.02f);
        // Also retain the original root-detachment check after verifying child ownership.
        harness.renderer.layer = nil;
    }
    XCTAssertNil(weakRoot);
}

@end
