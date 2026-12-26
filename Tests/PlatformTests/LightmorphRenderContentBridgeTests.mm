//
//  Created by ktiays on 2026/9/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import <XCTest/XCTest.h>
#import "Bridge/LightmorphLayer+Private.h"
#import "Bridge/LightmorphLayerRenderContent+Private.h"
#import "Bridge/Filters/LightmorphFilter+Private.h"
#import "PlatformTests/LightmorphTestSupport.h"
#include <type_traits>

@interface LightmorphRenderContentBridgeTests : XCTestCase
@end

@implementation LightmorphRenderContentBridgeTests

- (void)testEncodingConversionPreservesIndependentAPITypes {
    static_assert(!std::is_same_v<LightmorphContentEncoding, lightmorph::ContentEncoding>);
    static_assert(!std::is_same_v<LightmorphRenderContentKind, lightmorph::RenderContentKind>);
    const LightmorphContentEncoding encodings[] = {
        LightmorphContentEncodingMakeColor(),
        LightmorphContentEncodingMakeField(false),
        LightmorphContentEncodingMakeField(true),
        {static_cast<LightmorphRenderContentKind>(127), false},
    };
    for (const auto &encoding : encodings) {
        const auto native = lightmorph::bridge::cppEncoding(encoding);
        XCTAssertEqual(static_cast<unsigned>(native.kind), static_cast<unsigned>(encoding.kind));
        XCTAssertEqual(native.empty, encoding.empty);
        const auto restored = lightmorph::bridge::objcEncoding(native);
        XCTAssertEqual(restored.kind, encoding.kind);
        XCTAssertEqual(restored.empty, encoding.empty);
    }
    XCTAssertEqual(LightmorphContentEncodingMakeColor().kind, LightmorphRenderContentKindColor);
    XCTAssertEqual(LightmorphContentEncodingMakeField(true).kind, LightmorphRenderContentKindField);
}

- (void)testDeferredCopiesRetainNestedResultsWithoutRetainingLayer {
    LightmorphLayerRenderContent *copy;
    std::weak_ptr<lightmorph::metal::RenderContent> retainedChild;
    std::weak_ptr<lightmorph::metal::DeferredGroup> retainedGroup;
    std::weak_ptr<lightmorph::Layer> weakLayer;
    @autoreleasepool {
        LightmorphLayerRenderContent *barrier = [LightmorphLayerRenderContent new];
        auto group = std::make_shared<lightmorph::metal::DeferredGroup>();
        auto layer = std::make_shared<lightmorph::Layer>();
        weakLayer = layer;
        group->layer = layer;
        group->capturesBackdrop = true;
        group->context.mapping = lightmorph::rendering::ContextMapping::translation({12, 24});
        auto child = std::make_shared<lightmorph::metal::RenderContent>();
        child->deferredGroup = std::make_shared<lightmorph::metal::DeferredGroup>();
        group->children.push_back(child);
        retainedChild = child;
        retainedGroup = group;
        [barrier _cppRenderContent]->deferredGroup = group;
        copy = [barrier copy];
        XCTAssertTrue([copy _cppRenderContent]->deferredGroup == group);
    }
    XCTAssertTrue(weakLayer.expired());
    XCTAssertFalse(retainedChild.expired());
    XCTAssertFalse(retainedGroup.expired());
    auto &group = [copy _cppRenderContent]->deferredGroup;
    XCTAssertTrue(group->capturesBackdrop);
    XCTAssertTrue(group->children.front()->deferredGroup != nullptr);
    auto executionContext = group->context;
    executionContext.mapping.offset.x = 99;
    XCTAssertEqual(group->context.mapping.offset.x, 12);
    copy = nil;
    XCTAssertTrue(retainedGroup.expired());
    XCTAssertTrue(retainedChild.expired());
}

- (void)testCopyRetainsTextureAndCopiesRegionState {
    LIGHTMORPH_REQUIRE_METAL();
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    MTLTextureDescriptor *descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:64 height:32 mipmapped:NO];
    id<MTLTexture> texture = [device newTextureWithDescriptor:descriptor];
    LightmorphLayerRenderContent *result = [LightmorphLayerRenderContent new];
    auto core = [result _cppRenderContent];
    core->surface = lightmorph::metal::SurfaceTable::fallback().surface(texture);
    core->frame = {1.25, -2.5, 16, 8};
    core->atlasRect = {0.25, 0.25, 0.5, 0.5};
    core->sampleRect = {0, 0, 1, 1};
    core->opacity = 0.5;
    core->state = lightmorph::RenderState::Empty;
    core->encoding = lightmorph::fieldEncoding(true);
    LightmorphLayerRenderContent *copy = [result copy];
    auto copied = [copy _cppRenderContent];
    XCTAssertTrue(copied != core);
    XCTAssertEqual(copy.texture, texture);
    XCTAssertEqual(copied->state, lightmorph::RenderState::Empty);
    XCTAssertEqual(copy.encoding.kind, LightmorphRenderContentKindField);
    XCTAssertTrue(copy.encoding.empty);
    copied->frame.origin.x = 100;
    XCTAssertEqual(result.frame.origin.x, 1.25);
    const auto region = [result regionWithRenderScale:2];
    XCTAssertEqual(region.frameMinPx.x, 2.5);
    XCTAssertEqual(region.frameMinPx.y, -5);
    XCTAssertEqual(region.sourcePixelWidth, 32);
    XCTAssertEqual(region.sourcePixelHeight, 16);
    XCTAssertEqual(region.scaleX, 1);
    XCTAssertEqual(region.scaleY, 1);
}

- (void)testWeakLayerReferenceDoesNotRecreateReleasedWrapper {
    LightmorphLayerRenderContent *result = [LightmorphLayerRenderContent new];
    std::shared_ptr<lightmorph::Layer> coreLayer;
    __weak LightmorphLayer *released;
    @autoreleasepool {
        LightmorphLayer *layer = [LightmorphLayer new];
        coreLayer = [layer _cppLayer];
        released = layer;
        [result _setLayer:layer];
        XCTAssertEqual(result.layer, layer);
    }
    XCTAssertNil(released);
    XCTAssertNil(result.layer);
    XCTAssertFalse([result _cppRenderContent]->layer.expired());
    coreLayer.reset();
    XCTAssertTrue([result _cppRenderContent]->layer.expired());
}

- (void)testCppBindingsAreTheFilterInputLookupAuthority {
    LightmorphLayer *layer = [LightmorphLayer new];
    LightmorphLayerRenderContent *result = [LightmorphLayerRenderContent new];
    LightmorphLayerRenderContent *source = [LightmorphLayerRenderContent new];
    LightmorphFilterInputs *inputs = [[LightmorphFilterInputs alloc] initWithResult:result];
    [inputs _setSource:source forLayer:layer];
    XCTAssertEqual(inputs.result, result);
    XCTAssertEqual([inputs sourceForLayer:layer], source);
    XCTAssertTrue([inputs _cppFilterInputs].sourceForLayer([layer _cppLayer]) == [source _cppRenderContent]);
    auto replacement = std::make_shared<lightmorph::metal::RenderContent>();
    replacement->opacity = 0.25;
    [inputs _cppFilterInputs].setSource(replacement, [layer _cppLayer]);
    LightmorphLayerRenderContent *wrapped = [inputs sourceForLayer:layer];
    XCTAssertTrue([wrapped _cppRenderContent] == replacement);
    XCTAssertEqual(wrapped.opacity, 0.25);
    XCTAssertEqual([inputs sourceForLayer:layer], wrapped);
    [inputs _cppFilterInputs].setSource(nullptr, [layer _cppLayer]);
    XCTAssertNil([inputs sourceForLayer:layer]);
    [inputs _cppFilterInputs].result = replacement;
    XCTAssertTrue([inputs.result _cppRenderContent] == replacement);
}

- (void)testCppInputsRetainSourceLayersWithoutRetainingTheirParents {
    lightmorph::metal::FilterInputs inputs;
    auto parent = std::make_shared<lightmorph::Layer>();
    auto layer = std::make_shared<lightmorph::Layer>();
    parent->addSublayer(layer);
    std::weak_ptr<lightmorph::Layer> retained = layer;
    inputs.setSource(std::make_shared<lightmorph::metal::RenderContent>(), layer);
    layer.reset();
    parent.reset();
    XCTAssertFalse(retained.expired());
    XCTAssertEqual(retained.lock()->superlayer(), nullptr);
    inputs.sources.clear();
    XCTAssertTrue(retained.expired());
}

@end
