//
//  Created by ktiays on 2026/9/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import <XCTest/XCTest.h>
#import "Bridge/LightmorphLayer+Private.h"
#import "Bridge/LightmorphLayerRenderer+Private.h"
#import "PlatformTests/LightmorphTestSupport.h"

@interface LightmorphLayerBridgeChild : LightmorphLayer
@property (nonatomic) NSUInteger attachmentCount;
@end

@implementation LightmorphLayerBridgeChild
@end

@interface LightmorphLayerBridgeTests : XCTestCase
@end

@implementation LightmorphLayerBridgeTests

- (void)testExplicitPropertyMatchingUsesCoreValuesAndWeakSources {
    LightmorphLayer *target = [LightmorphLayer new];
    __weak LightmorphLayer *weakSource;
    @autoreleasepool {
        LightmorphLayer *source = [LightmorphLayer new];
        weakSource = source;
        source.cornerRadius = 12;
        [target matchProperties:LightmorphLayerPropertyCornerRadii | LightmorphLayerPropertyClipToBounds fromLayer:source];
        XCTAssertEqual(target.cornerRadius, 12);
        XCTAssertEqual([target propertyMatchSource:LightmorphLayerPropertyCornerRadii], source);
        [source _cppLayer]->setCornerRadius(20);
        source.clipToBounds = YES;
        XCTAssertEqual(target.cornerRadius, 20);
        XCTAssertTrue(target.clipToBounds);
        XCTAssertThrowsSpecificNamed([source matchProperties:LightmorphLayerPropertyCornerRadii fromLayer:target], NSException, NSInvalidArgumentException);
        [target removePropertyMatches:LightmorphLayerPropertyCornerRadii];
        source.cornerRadius = 30;
        XCTAssertEqual(target.cornerRadius, 20);
    }
    XCTAssertNil(weakSource);
    XCTAssertNil([target propertyMatchSource:LightmorphLayerPropertyClipToBounds]);
    XCTAssertTrue(target.clipToBounds);
}

- (void)testCppReparentingPreservesSubclassIdentityAndReleasesDetachedWrapper {
    LightmorphLayer *left = [LightmorphLayer new];
    LightmorphLayer *right = [LightmorphLayer new];
    std::shared_ptr<lightmorph::Layer> core;
    __weak LightmorphLayerBridgeChild *weakChild;
    @autoreleasepool {
        LightmorphLayerBridgeChild *child = [LightmorphLayerBridgeChild new];
        weakChild = child;
        core = [child _cppLayer];
        [left addSublayer:child];
        [right _cppLayer]->addSublayer(core);
        XCTAssertTrue([left _cppLayer]->sublayers().empty());
        XCTAssertEqual([right _sublayers].front(), child);
        XCTAssertEqual(child.superlayer, right);
        XCTAssertEqual([LightmorphLayer _bridgeForCppLayer:core], child);
    }
    XCTAssertNotNil(weakChild);
    @autoreleasepool {
        core->removeFromSuperlayer();
    }
    XCTAssertTrue([right _sublayers].empty());
    XCTAssertNil(weakChild);
    XCTAssertEqual(core->superlayer(), nullptr);
}

- (void)testParentDestructionClearsSurvivingChildAncestry {
    LightmorphLayer *child = [LightmorphLayer new];
    __weak LightmorphLayer *weakParent;
    @autoreleasepool {
        LightmorphLayer *parent = [LightmorphLayer new];
        weakParent = parent;
        [parent addSublayer:child];
    }
    XCTAssertNil(weakParent);
    XCTAssertNil(child.superlayer);
    XCTAssertEqual([child _cppLayer]->superlayer(), nullptr);
}

- (void)testCppTreeCanBeWrappedAndKeepsChildOrder {
    auto core = std::make_shared<lightmorph::Layer>();
    auto first = std::make_shared<lightmorph::Layer>();
    auto second = std::make_shared<lightmorph::Layer>();
    core->addSublayer(first);
    core->addSublayer(second);
    LightmorphLayer *bridge = [LightmorphLayer _bridgeForCppLayer:core];
    XCTAssertTrue([[bridge _sublayers].front() _cppLayer] == first);
    core->addSublayer(first);
    XCTAssertTrue([[bridge _sublayers].front() _cppLayer] == second);
    XCTAssertTrue([[bridge _sublayers].back() _cppLayer] == first);
}

- (void)testReaddingAChildRegeneratesItsContent {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 32, 32);
    LightmorphLayer *child = [LightmorphLayer new];
    child.frame = root.frame;
    child.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(32, 32) color:simd_make_float4(1, 0, 0, 1)];
    [root addSublayer:child];
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    [harness.renderer _setRecordsFrameMetrics:YES];
    [harness render];
    [harness render];
    XCTAssertEqual([harness.renderer _lastFrameMetrics].atlasRasterAttempts, 0u);
    [root addSublayer:child];
    [harness render];
    XCTAssertEqual([harness.renderer _lastFrameMetrics].atlasRasterAttempts, 1u);
    [root _cppLayer]->addSublayer([child _cppLayer]);
    [harness render];
    XCTAssertEqual([harness.renderer _lastFrameMetrics].atlasRasterAttempts, 1u);
}

- (void)testPropertiesUseTheCppLayerStorage {
    LightmorphLayer *layer = [LightmorphLayer new];
    layer.bounds = CGRectMake(-4, 7, 120, 80);
    layer.position = CGPointMake(30, 40);
    layer.anchorPoint = CGPointMake(-0.25, 1.5);
    layer.opacity = 0.375;
    layer.clipToBounds = YES;
    XCTAssertEqual([layer _cppLayer]->bounds().origin.x, -4);
    XCTAssertEqual([layer _cppLayer]->bounds().size.height, 80);
    XCTAssertEqual([layer _cppLayer]->position().y, 40);
    XCTAssertEqual([layer _cppLayer]->anchorPoint().x, -0.25);
    XCTAssertEqual([layer _cppLayer]->opacity(), 0.375);
    XCTAssertTrue([layer _cppLayer]->clipToBounds());

    // Reading through the bridge must observe core state, not a mirrored Objective-C property.
    [layer _cppLayer]->setBounds({8, 9, 10, 11});
    [layer _cppLayer]->setPosition({12, 13});
    [layer _cppLayer]->setAnchorPoint({0, 1});
    [layer _cppLayer]->setOpacity(0.75);
    [layer _cppLayer]->setClipToBounds(false);
    XCTAssertTrue(CGRectEqualToRect(layer.bounds, CGRectMake(8, 9, 10, 11)));
    XCTAssertTrue(CGPointEqualToPoint(layer.position, CGPointMake(12, 13)));
    XCTAssertTrue(CGPointEqualToPoint(layer.anchorPoint, CGPointMake(0, 1)));
    XCTAssertEqual(layer.opacity, 0.75);
    XCTAssertFalse(layer.clipToBounds);
}

- (void)testCppChangesInvalidateTheExistingHierarchy {
    LightmorphLayer *parent = [LightmorphLayer new];
    LightmorphLayer *child = [LightmorphLayer new];
    [parent addSublayer:child];
    const auto parentRevision = [parent _cppLayer]->rasterRevision();
    const auto childRevision = [child _cppLayer]->rasterRevision();
    [child _cppLayer]->setOpacity(0.5);
    XCTAssertEqual([parent _cppLayer]->rasterRevision(), parentRevision + 1);
    XCTAssertEqual([child _cppLayer]->rasterRevision(), childRevision);
    [child _cppLayer]->setBounds({0, 0, 20, 30});
    XCTAssertEqual([parent _cppLayer]->rasterRevision(), parentRevision + 2);
    XCTAssertEqual([child _cppLayer]->rasterRevision(), childRevision + 1);
    [child _cppLayer]->setBounds({0, 0, 20, 30});
    XCTAssertEqual([parent _cppLayer]->rasterRevision(), parentRevision + 2);
}

- (void)testCoreMayOutliveItsObjectiveCBridge {
    std::shared_ptr<lightmorph::Layer> core;
    __weak LightmorphLayer *released;
    @autoreleasepool {
        LightmorphLayer *layer = [LightmorphLayer new];
        released = layer;
        core = [layer _cppLayer];
    }
    XCTAssertNil(released);
    core->setOpacity(0.5);
    XCTAssertEqual(core->opacity(), 0.5);
}

- (void)testTransformAndGravityConversion {
    LightmorphLayer *layer = [LightmorphLayer new];
    const CATransform3D transform = {
        1, 2, 3, 4, 5, 6, 7, 8,
        9, 10, 11, 12, 13, 14, 15, 16,
    };
    layer.transform = transform;
    const auto entries = [layer _cppLayer]->transform().values();
    for (size_t index = 0; index < 16; ++index) {
        XCTAssertEqual(entries[index], index + 1);
    }
    XCTAssertTrue(CATransform3DEqualToTransform(layer.transform, transform));
    [layer _cppLayer]->setTransform({});
    XCTAssertTrue(CATransform3DIsIdentity(layer.transform));
    const std::pair<LightmorphLayerContentGravity, lightmorph::ContentGravity> gravities[] = {
        {LightmorphLayerContentGravityBottom, lightmorph::ContentGravity::Bottom},
        {LightmorphLayerContentGravityBottomLeft, lightmorph::ContentGravity::BottomLeft},
        {LightmorphLayerContentGravityBottomRight, lightmorph::ContentGravity::BottomRight},
        {LightmorphLayerContentGravityCenter, lightmorph::ContentGravity::Center},
        {LightmorphLayerContentGravityLeft, lightmorph::ContentGravity::Left},
        {LightmorphLayerContentGravityResize, lightmorph::ContentGravity::Resize},
        {LightmorphLayerContentGravityResizeAspect, lightmorph::ContentGravity::ResizeAspect},
        {LightmorphLayerContentGravityResizeAspectFill, lightmorph::ContentGravity::ResizeAspectFill},
        {LightmorphLayerContentGravityRight, lightmorph::ContentGravity::Right},
        {LightmorphLayerContentGravityTop, lightmorph::ContentGravity::Top},
        {LightmorphLayerContentGravityTopLeft, lightmorph::ContentGravity::TopLeft},
        {LightmorphLayerContentGravityTopRight, lightmorph::ContentGravity::TopRight},
    };
    for (const auto &[bridge, core] : gravities) {
        layer.contentGravity = bridge;
        XCTAssertTrue([layer _cppLayer]->contentGravity() == core);
        XCTAssertEqual(layer.contentGravity, bridge);
    }
}

@end
