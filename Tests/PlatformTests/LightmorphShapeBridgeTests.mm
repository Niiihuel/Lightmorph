//
//  Created by ktiays on 2026/9/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "PlatformTests/LightmorphTestSupport.h"
#import "Bridge/LightmorphLayerRenderer+Private.h"
#import "Bridge/LightmorphLayer+Private.h"
#import "include/LightmorphShapeLayer.h"
#import "include/LightmorphBackdropLayer.h"
#import "Bridge/Shapes/LightmorphShapeLayer+Private.h"
#include "Scene/ShapeLayer.h"
#include "Scene/BackdropLayer.h"

@interface LightmorphShapeBridgeTests : XCTestCase
@end

@implementation LightmorphShapeBridgeTests
- (void)testShapeStateAndTopologySurviveWrapperRelease {
    std::shared_ptr<lightmorph::ShapeLayer> shape;
    __weak LightmorphShapeLayer *released;
    std::shared_ptr<const lightmorph::path::PathTopology> topology;
    @autoreleasepool {
        LightmorphShapeLayer *bridge = [LightmorphShapeLayer new];
        released = bridge;
        bridge.path = [LightmorphPath pathWithRect:CGRectMake(1, 2, 8, 9)];
        bridge.fillColor = LightmorphColorMake(0.25, 0.5, 0.75, 1);
        bridge.stroke = [[LightmorphPathStrokeStyle alloc] initWithWidth:2];
        shape = std::dynamic_pointer_cast<lightmorph::ShapeLayer>([bridge _cppLayer]);
        XCTAssertTrue(shape != nullptr);
        topology = shape->topology(1);
        XCTAssertTrue(topology->ok);
    }
    XCTAssertNil(released);
    XCTAssertTrue(shape->topology(1) == topology);
    LightmorphShapeLayer *restored = (LightmorphShapeLayer *)[LightmorphLayer _bridgeForCppLayer:shape];
    XCTAssertTrue([restored isKindOfClass:LightmorphShapeLayer.class]);
    XCTAssertEqual(restored.fillColor.green, 0.5f);
    XCTAssertEqual(restored.stroke.width, 2);
    LightmorphPath *copy = restored.path;
    [copy removeAllPoints];
    XCTAssertFalse(restored.path.empty);
    shape->setStroke(std::nullopt);
    XCTAssertNil(restored.stroke);
    auto backdrop = std::make_shared<lightmorph::BackdropLayer>();
    XCTAssertTrue([[LightmorphLayer _bridgeForCppLayer:backdrop] isKindOfClass:LightmorphBackdropLayer.class]);
}

- (void)testCppColorAndGeometryChangesPreserveCacheBoundaries {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphShapeLayer *bridge = [LightmorphShapeLayer new];
    bridge.frame = CGRectMake(0, 0, 32, 32);
    bridge.path = [LightmorphPath pathWithRect:CGRectMake(4, 4, 20, 20)];
    auto shape = std::dynamic_pointer_cast<lightmorph::ShapeLayer>([bridge _cppLayer]);
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:bridge renderScale:1];
    [harness render];
    NSData *before = [harness.output readback];
    auto content = (LightmorphShapeLayerContent *)bridge.content;
    const auto stats = [harness.renderer _pathCacheStatisticsForLayer:bridge];
    __block unsigned notifications = 0;
    id token = [[NSNotificationCenter defaultCenter] addObserverForName:LightmorphLayerContentDidChangeNotification object:content queue:nil usingBlock:^(NSNotification *note) {
        ++notifications;
    }];
    const auto revision = shape->rasterRevision();
    shape->setFillColor({1, 0, 0, 1});
    XCTAssertEqual(notifications, 1u);
    XCTAssertEqual(shape->rasterRevision(), revision + 1);
    [harness render];
    XCTAssertNotEqualObjects(before, [harness.output readback]);
    const auto recolored = [harness.renderer _pathCacheStatisticsForLayer:bridge];
    XCTAssertEqual(stats.preparations, recolored.preparations);
    XCTAssertEqual(stats.materializations, recolored.materializations);
    shape->setFillColor({1, 0, 0, 1});
    XCTAssertEqual(notifications, 1u);
    shape->setFills(false);
    XCTAssertEqual(notifications, 2u);
    [[NSNotificationCenter defaultCenter] removeObserver:token];
}
@end
