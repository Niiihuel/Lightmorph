//
//  Created by ktiays on 2026/9/13.
//  Copyright (c) 2026 ktiays. All rights reserved.
//


#import "PlatformTests/LightmorphTestSupport.h"
#import "include/LightmorphBlurFilter.h"
#import "Bridge/LightmorphLayerRenderer+Private.h"
#include "Metal/LayerRenderer.h"
#include "Metal/ShaderResources.h"
#include "Diagnostics/Diagnostics.h"
#include <string>
#include <vector>

/// The shared shader library, pipeline cache and samplers of a device.
@interface LightmorphShaderResourcesTests : XCTestCase
@end

@implementation LightmorphShaderResourcesTests

- (void)testPipelinesAreCachedByFunctionAndFormat {
    LIGHTMORPH_REQUIRE_METAL();
    lightmorph::metal::ShaderResources resources(MTLCreateSystemDefaultDevice());
    const size_t preparedCount = resources.fullScreenPipelineCount();
    // The color-matrix stage of the device's precision family is prepared with the resources.
    NSString *fragment = resources.usesHalfPrecisionShaders() ? lightmorph::metal::shaderFunction::colorMatrixHalfFragment
                                                              : lightmorph::metal::shaderFunction::colorMatrixFragment;
    id<MTLRenderPipelineState> first = resources.fullScreenPipeline(fragment, MTLPixelFormatRGBA16Unorm);
    XCTAssertNotNil(first);
    XCTAssertEqual(first, resources.fullScreenPipeline(fragment, MTLPixelFormatRGBA16Unorm));
    XCTAssertNotEqual(first, resources.fullScreenPipeline(fragment, MTLPixelFormatBGRA8Unorm));
    XCTAssertEqual(resources.fullScreenPipelineCount(), preparedCount, @"both intermediate formats of 8- and 16-bit destinations are prepared");
    // An extended-range destination's intermediate format is made on first use, once.
    id<MTLRenderPipelineState> extended = resources.fullScreenPipeline(fragment, MTLPixelFormatRGBA16Float);
    XCTAssertNotEqual(first, extended);
    XCTAssertEqual(extended, resources.fullScreenPipeline(fragment, MTLPixelFormatRGBA16Float));
    XCTAssertEqual(resources.fullScreenPipelineCount(), preparedCount + 1);
    XCTAssertNotNil(resources.sampler(false));
    XCTAssertNotNil(resources.sampler(true));
    XCTAssertNotEqual(resources.sampler(false), resources.sampler(true));
    XCTAssertNotNil(resources.fullScreenQuadBuffer());
    XCTAssertEqual(resources.computePipeline(lightmorph::metal::shaderFunction::pathFieldKernel), resources.computePipeline(lightmorph::metal::shaderFunction::pathFieldKernel));
}

- (void)testPathFieldThreadgroupMemoryFitsMinimumBudget {
    LIGHTMORPH_REQUIRE_METAL();
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    lightmorph::metal::ShaderResources resources(device);
    id<MTLComputePipelineState> pipeline =
        resources.computePipeline(lightmorph::metal::shaderFunction::pathFieldKernel);
    XCTAssertNotNil(pipeline);
    XCTAssertLessThanOrEqual(pipeline.staticThreadgroupMemoryLength, (NSUInteger)(16 * 1024));
    XCTAssertLessThanOrEqual(pipeline.staticThreadgroupMemoryLength, device.maxThreadgroupMemoryLength);
}

- (void)testMissingFunctionIsReportedOnce {
    LIGHTMORPH_REQUIRE_METAL();
    std::vector<std::string> captured;
    lightmorph::ScopedDiagnosticSink sink([&](const lightmorph::Diagnostic &diagnostic) {
        if (diagnostic.level == lightmorph::DiagnosticLevel::Error) {
            captured.push_back(std::string(diagnostic.message));
        }
    });
    lightmorph::metal::ShaderResources resources(MTLCreateSystemDefaultDevice());
    XCTAssertNil(resources.fullScreenPipeline(@"noSuchFunction", MTLPixelFormatRGBA16Unorm));
    XCTAssertNil(resources.fullScreenPipeline(@"noSuchFunction", MTLPixelFormatRGBA16Unorm));
    XCTAssertNil(resources.computePipeline(@"noSuchFunction"));
    XCTAssertEqual(captured.size(), 1u);
}

// Every blur in a scene runs on the pipelines the renderer prepares with its shader resources.
- (void)testFiltersShareTheRendererPipelines {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 64, 64);
    auto addBlurredLayer = [&](CGRect frame) {
        LightmorphLayer *layer = [LightmorphLayer new];
        layer.frame = frame;
        layer.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:frame.size color:LightmorphRed];
        LightmorphBlurFilter *blur = [LightmorphBlurFilter new];
        blur.radius = 2;
        layer.filters = @[ blur ];
        [root addSublayer:layer];
    };
    addBlurredLayer(CGRectMake(4, 4, 16, 16));
    addBlurredLayer(CGRectMake(32, 4, 16, 16));
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    const auto resources = [harness.renderer _cppRenderer].shaderResources();
    const size_t pipelines = resources->fullScreenPipelineCount();
    [harness render];
    XCTAssertEqual(resources->fullScreenPipelineCount(), pipelines);
    XCTAssertGreaterThan(pipelines, 0u);
    addBlurredLayer(CGRectMake(4, 32, 16, 16));
    [harness render];
    XCTAssertEqual(resources->fullScreenPipelineCount(), pipelines);
}

@end
