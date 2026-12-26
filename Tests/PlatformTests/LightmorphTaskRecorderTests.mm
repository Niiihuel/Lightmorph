//
//  Created by ktiays on 2026/10/4.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "PlatformTests/LightmorphTestSupport.h"
#import "Bridge/Filters/LightmorphFilter+Private.h"
#import "Bridge/LightmorphLayerRenderContent+Private.h"
#import "Bridge/LightmorphLayerRenderer+Private.h"
#import "Bridge/LightmorphRenderContext+Private.h"
#import "include/LightmorphBlurFilter.h"
#import "include/LightmorphColorMatrixFilter.h"
#include "Metal/RenderContent.h"
#include "Metal/RenderContext.h"
#include "Metal/TaskRecorder.h"

using lightmorph::RenderPassReason;
using lightmorph::rendering::FrameOperationKind;
using lightmorph::metal::TaskRecorder;
using lightmorph::metal::TaskRecordingScope;

/// An external filter that encodes on the frame's command buffer it stored at entry: it clears a
/// texture of its own to blue (A), applies a built-in filter to that texture (B), then clears the
/// texture to green (C), and returns B's output. B sees blue only if the three are encoded in the
/// order the filter made them.
@interface LightmorphStoredBufferFilter : NSObject <LightmorphFilter>
@property (nonatomic, strong) LightmorphBuiltInFilter *inner;
@property (nonatomic, assign) BOOL sawEncoder;
@end

@implementation LightmorphStoredBufferFilter

static void LightmorphClearTexture(id<MTLCommandBuffer> buffer, id<MTLTexture> texture, MTLClearColor color) {
    MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture = texture;
    pass.colorAttachments[0].loadAction = MTLLoadActionClear;
    pass.colorAttachments[0].clearColor = color;
    pass.colorAttachments[0].storeAction = MTLStoreActionStore;
    [[buffer renderCommandEncoderWithDescriptor:pass] endEncoding];
}

- (LightmorphFilterOutput *)applyWithInputs:(LightmorphFilterInputs *)inputs context:(LightmorphRenderContext *)context {
    _sawEncoder = _sawEncoder || context.currentRenderCommandEncoder != nil;
    id<MTLCommandBuffer> buffer = context.currentCommandBuffer;
    const CGSize size = context.drawableSize;
    id<MTLTexture> own = [context acquireTemporaryTextureWithWidth:(NSUInteger)size.width
                                                            height:(NSUInteger)size.height
                                                       pixelFormat:MTLPixelFormatRGBA8Unorm
                                                             usage:MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead];
    if (!buffer || !own) {
        return nil;
    }
    LightmorphClearTexture(buffer, own, MTLClearColorMake(0, 0, 1, 1));
    auto content = std::make_shared<lightmorph::metal::RenderContent>(*[inputs _cppFilterInputs].result);
    content->surface = [context _cppRenderContext].surface(own);
    content->atlasRect = content->sampleRect = {0, 0, size.width / own.width, size.height / own.height};
    LightmorphFilterInputs *innerInputs = [[LightmorphFilterInputs alloc] initWithResult:[[LightmorphLayerRenderContent alloc] _initWithCppContent:content]];
    [innerInputs _cppFilterInputs] = [inputs _cppFilterInputs];
    [innerInputs _cppFilterInputs].result = content;
    LightmorphFilterOutput *output = [_inner applyWithInputs:innerInputs context:context];
    LightmorphClearTexture(buffer, own, MTLClearColorMake(0, 1, 0, 1));
    return output;
}

@end

@interface LightmorphTaskRecorderTests : XCTestCase
@end

@implementation LightmorphTaskRecorderTests

- (id<MTLTexture>)textureWithDevice:(id<MTLDevice>)device width:(NSUInteger)width height:(NSUInteger)height {
    MTLTextureDescriptor *descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                                          width:width
                                                                                         height:height
                                                                                      mipmapped:NO];
    descriptor.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    descriptor.storageMode = MTLStorageModePrivate;
    return [device newTextureWithDescriptor:descriptor];
}

- (void)recordClearOf:(id<MTLTexture>)texture color:(MTLClearColor)color commandBuffer:(id<MTLCommandBuffer>)commandBuffer {
    MTLRenderPassDescriptor *pass = lightmorph::metal::makeRenderPassDescriptor(nullptr);
    pass.colorAttachments[0].texture = texture;
    pass.colorAttachments[0].loadAction = MTLLoadActionClear;
    pass.colorAttachments[0].clearColor = color;
    pass.colorAttachments[0].storeAction = MTLStoreActionStore;
    lightmorph::metal::beginRenderPass(commandBuffer, pass, nullptr).end();
}

- (void)recordCopyFrom:(id<MTLTexture>)source to:(id<MTLTexture>)destination commandBuffer:(id<MTLCommandBuffer>)commandBuffer {
    lightmorph::metal::encodeBlitPass(commandBuffer, nullptr, {source}, [source, destination](id<MTLBlitCommandEncoder> blit) {
        [blit copyFromTexture:source toTexture:destination];
    });
}

- (simd_uchar4)firstPixelOf:(id<MTLTexture>)texture queue:(id<MTLCommandQueue>)queue {
    id<MTLBuffer> pixels = [queue.device newBufferWithLength:texture.width * texture.height * 4 options:MTLResourceStorageModeShared];
    id<MTLCommandBuffer> commandBuffer = [queue commandBuffer];
    id<MTLBlitCommandEncoder> blit = [commandBuffer blitCommandEncoder];
    [blit copyFromTexture:texture sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
               sourceSize:MTLSizeMake(texture.width, texture.height, 1) toBuffer:pixels destinationOffset:0
      destinationBytesPerRow:texture.width * 4 destinationBytesPerImage:texture.width * texture.height * 4];
    [blit endEncoding];
    [commandBuffer commit];
    [commandBuffer waitUntilCompleted];
    return *(const simd_uchar4 *)pixels.contents;
}

// Encoders opened in a recording scope reach the command buffer only when the recorder encodes,
// in recorded order; each task keeps its attribution, output and inputs.
- (void)testRecordedTasksEncodeInRecordedOrder {
    LIGHTMORPH_REQUIRE_METAL();
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    id<MTLCommandQueue> queue = [device newCommandQueue];
    id<MTLTexture> drawn = [self textureWithDevice:device width:4 height:4];
    id<MTLTexture> copied = [self textureWithDevice:device width:4 height:4];
    id<MTLTexture> kernelCopy = [self textureWithDevice:device width:4 height:4];
    id<MTLCommandBuffer> commandBuffer = [queue commandBuffer];
    TaskRecorder recorder;
    {
        const TaskRecordingScope scope(&recorder);
        {
            const lightmorph::metal::PassAttributionScope attribution(RenderPassReason::filter);
            [self recordClearOf:drawn color:MTLClearColorMake(1, 0, 0, 1) commandBuffer:commandBuffer];
        }
        [self recordCopyFrom:drawn to:copied commandBuffer:commandBuffer];
        [self recordCopyFrom:drawn to:kernelCopy commandBuffer:commandBuffer];
        [self recordClearOf:drawn color:MTLClearColorMake(0, 1, 0, 1) commandBuffer:commandBuffer];

        XCTAssertEqual(recorder.pendingTasks(), 4u);
        const auto &tasks = recorder.frame().operations();
        XCTAssertEqual(tasks[0].kind, FrameOperationKind::draw);
        XCTAssertEqual(tasks[0].reason, RenderPassReason::filter);
        XCTAssertEqual(lightmorph::metal::texture(tasks[0].output), drawn);
        XCTAssertEqual(tasks[0].outputWidth, 4u);
        XCTAssertEqual(tasks[0].outputHeight, 4u);
        XCTAssertEqual(tasks[0].output->description().backendFormat, (uint64_t)MTLPixelFormatRGBA8Unorm);
        XCTAssertTrue(tasks[0].clears);
        XCTAssertFalse(tasks[0].exclusive);
        XCTAssertEqual(tasks[1].kind, FrameOperationKind::blit);
        XCTAssertTrue(tasks[1].exclusive);
        XCTAssertEqual(tasks[1].reads.size(), 1u);
        XCTAssertEqual(lightmorph::metal::texture(tasks[1].reads[0]), drawn);
        XCTAssertEqual(tasks[2].kind, FrameOperationKind::blit);
        XCTAssertEqual(lightmorph::metal::texture(tasks[2].reads[0]), drawn);
        recorder.encode();
        XCTAssertEqual(recorder.pendingTasks(), 0u);
    }
    [commandBuffer commit];
    [commandBuffer waitUntilCompleted];
    const simd_uchar4 red = simd_make_uchar4(255, 0, 0, 255);
    const simd_uchar4 green = simd_make_uchar4(0, 255, 0, 255);
    XCTAssertTrue(simd_all([self firstPixelOf:copied queue:queue] == red));
    XCTAssertTrue(simd_all([self firstPixelOf:kernelCopy queue:queue] == red));
    XCTAssertTrue(simd_all([self firstPixelOf:drawn queue:queue] == green));
}

// A pass left open receives later draws, encoded on its encoder in order and given the task's
// placement: its own texture at the origin, whole.
- (void)testOpenPassEncodesLaterDrawsWithItsPlacement {
    LIGHTMORPH_REQUIRE_METAL();
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    id<MTLCommandQueue> queue = [device newCommandQueue];
    id<MTLTexture> drawn = [self textureWithDevice:device width:6 height:5];
    id<MTLCommandBuffer> commandBuffer = [queue commandBuffer];
    TaskRecorder recorder;
    std::vector<int> order;
    lightmorph::metal::TaskPlacement placement;
    {
        const TaskRecordingScope scope(&recorder);
        MTLRenderPassDescriptor *pass = lightmorph::metal::makeRenderPassDescriptor(nullptr);
        pass.colorAttachments[0].texture = drawn;
        pass.colorAttachments[0].loadAction = MTLLoadActionClear;
        pass.colorAttachments[0].storeAction = MTLStoreActionStore;
        const lightmorph::metal::RenderPassTask task = lightmorph::metal::beginRenderPass(commandBuffer, pass, nullptr);
        task.draw([&](id<MTLRenderCommandEncoder>, const lightmorph::metal::TaskPlacement &given) {
            order.push_back(1);
            placement = given;
        });
        task.draw([&](id<MTLRenderCommandEncoder>, const lightmorph::metal::TaskPlacement &) {
            order.push_back(2);
        });
        XCTAssertTrue(order.empty());
        recorder.encode();
        XCTAssertTrue(order.empty());   // still open
        task.end();
        recorder.encode();
    }
    [commandBuffer commit];
    [commandBuffer waitUntilCompleted];
    XCTAssertEqual(order, (std::vector<int>{1, 2}));
    XCTAssertTrue(placement.target == drawn);
    XCTAssertEqual(placement.originX, 0u);
    XCTAssertEqual(placement.originY, 0u);
    XCTAssertEqual(placement.width, 6u);
    XCTAssertEqual(placement.height, 5u);
}

// A suspension encodes what was recorded before it, its passes are encoded as they are made, and
// recording resumes after it; the scope's end drops what was not encoded.
- (void)testSuspensionEncodesFirstAndScopeEndDiscards {
    LIGHTMORPH_REQUIRE_METAL();
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    id<MTLCommandQueue> queue = [device newCommandQueue];
    id<MTLTexture> drawn = [self textureWithDevice:device width:4 height:4];
    id<MTLCommandBuffer> commandBuffer = [queue commandBuffer];
    TaskRecorder recorder;
    {
        const TaskRecordingScope scope(&recorder);
        [self recordClearOf:drawn color:MTLClearColorMake(1, 0, 0, 1) commandBuffer:commandBuffer];
        XCTAssertEqual(recorder.pendingTasks(), 1u);
        {
            const lightmorph::metal::TaskRecordingSuspension suspension;
            XCTAssertEqual(recorder.pendingTasks(), 0u);
            XCTAssertTrue(lightmorph::metal::currentTaskRecorder() == nullptr);
            MTLRenderPassDescriptor *pass = lightmorph::metal::makeRenderPassDescriptor(nullptr);
            pass.colorAttachments[0].texture = drawn;
            pass.colorAttachments[0].loadAction = MTLLoadActionClear;
            pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 1, 0, 1);
            pass.colorAttachments[0].storeAction = MTLStoreActionStore;
            const lightmorph::metal::RenderPassTask task = lightmorph::metal::beginRenderPass(commandBuffer, pass, nullptr);
            XCTAssertNotNil(task.immediateEncoder());
            task.end();
            XCTAssertEqual(recorder.pendingTasks(), 0u);
        }
        XCTAssertTrue(lightmorph::metal::currentTaskRecorder() == &recorder);
        XCTAssertFalse(recorder.failed());
        [self recordClearOf:drawn color:MTLClearColorMake(0, 0, 1, 1) commandBuffer:commandBuffer];
        XCTAssertEqual(recorder.pendingTasks(), 1u);
    }
    XCTAssertEqual(recorder.pendingTasks(), 0u);
    XCTAssertTrue(lightmorph::metal::currentTaskRecorder() == nullptr);
    [commandBuffer commit];
    [commandBuffer waitUntilCompleted];
    XCTAssertTrue(simd_all([self firstPixelOf:drawn queue:queue] == simd_make_uchar4(0, 255, 0, 255)));
}

// A render task still open where every task must be encoded (external code is about to run, or
// the frame ends) fails the recording; nothing from it on is encoded.
- (void)testOpenTaskBeforeASuspensionFailsTheRecording {
    LIGHTMORPH_REQUIRE_METAL();
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    id<MTLCommandQueue> queue = [device newCommandQueue];
    id<MTLTexture> drawn = [self textureWithDevice:device width:4 height:4];
    id<MTLCommandBuffer> commandBuffer = [queue commandBuffer];
    TaskRecorder recorder;
    {
        const TaskRecordingScope scope(&recorder);
        [self recordClearOf:drawn color:MTLClearColorMake(1, 0, 0, 1) commandBuffer:commandBuffer];
        MTLRenderPassDescriptor *pass = lightmorph::metal::makeRenderPassDescriptor(nullptr);
        pass.colorAttachments[0].texture = drawn;
        pass.colorAttachments[0].loadAction = MTLLoadActionLoad;
        pass.colorAttachments[0].storeAction = MTLStoreActionStore;
        const lightmorph::metal::RenderPassTask open = lightmorph::metal::beginRenderPass(commandBuffer, pass, nullptr);
        {
            const lightmorph::metal::TaskRecordingSuspension suspension;
        }
        XCTAssertTrue(recorder.failed());
        XCTAssertEqual(recorder.pendingTasks(), 1u);
        open.end();
        XCTAssertTrue(recorder.encodeAll("in the test"));
        XCTAssertTrue(recorder.failed(), @"the failure lasts until the frame ends");
    }
    XCTAssertFalse(recorder.failed());
    [commandBuffer commit];
    [commandBuffer waitUntilCompleted];
}

// A recorded handle belongs to its frame: the next frame records under a new generation, so the
// handle is stale there even where the new frame's task has the same index.
- (void)testHandlesOfAnEarlierFrameAreStale {
    LIGHTMORPH_REQUIRE_METAL();
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    id<MTLCommandQueue> queue = [device newCommandQueue];
    id<MTLTexture> drawn = [self textureWithDevice:device width:4 height:4];
    TaskRecorder recorder;
    MTLRenderPassDescriptor *(^clear)(void) = ^{
        MTLRenderPassDescriptor *pass = lightmorph::metal::makeRenderPassDescriptor(nullptr);
        pass.colorAttachments[0].texture = drawn;
        pass.colorAttachments[0].loadAction = MTLLoadActionClear;
        pass.colorAttachments[0].storeAction = MTLStoreActionStore;
        return pass;
    };
    lightmorph::metal::RenderPassTask earlier;
    {
        id<MTLCommandBuffer> commandBuffer = [queue commandBuffer];
        const TaskRecordingScope scope(&recorder);
        earlier = lightmorph::metal::beginRenderPass(commandBuffer, clear(), nullptr);
        XCTAssertFalse(earlier.isStale());
        earlier.end();
        XCTAssertTrue(recorder.encodeAll("in the test"));
        [commandBuffer commit];
    }
    XCTAssertTrue(earlier.isStale());
    {
        id<MTLCommandBuffer> commandBuffer = [queue commandBuffer];
        const TaskRecordingScope scope(&recorder);
        const lightmorph::metal::RenderPassTask current = lightmorph::metal::beginRenderPass(commandBuffer, clear(), nullptr);
        XCTAssertTrue(earlier.isStale(), @"same index, earlier generation");
        XCTAssertFalse(current.isStale());
        current.end();
        XCTAssertTrue(recorder.encodeAll("in the test"));
        [commandBuffer commit];
        [commandBuffer waitUntilCompleted];
    }
    XCTAssertFalse(lightmorph::metal::RenderPassTask().isStale());
}

// External code that encodes on a command buffer it stored keeps its order around a built-in
// filter it applies: recording is suspended while it runs, so the built-in filter's passes (and the
// poison clears of the textures it releases) are encoded when it makes them, between A and C.
- (void)testExternalFilterKeepsItsOrderAroundABuiltInFilter {
    LIGHTMORPH_REQUIRE_METAL();
    LightmorphColorMatrixFilter *halve = [LightmorphColorMatrixFilter new];
    LightmorphColorMatrix matrix = LightmorphColorMatrixIdentity;
    matrix.m11 = matrix.m22 = matrix.m33 = 0.5;
    halve.colorMatrix = matrix;
    LightmorphBlurFilter *blur = [LightmorphBlurFilter new];
    blur.radius = 1;
    const struct {
        LightmorphBuiltInFilter *filter;
        simd_float4 expected;
    } cases[] = {
        {halve, simd_make_float4(0, 0, 0.5, 1)},
        {blur, simd_make_float4(0, 0, 1, 1)},
    };
    for (const auto &entry : cases) {
        for (const BOOL poisons : {NO, YES}) {
            LightmorphLayer *root = [LightmorphLayer new];
            root.frame = CGRectMake(0, 0, 32, 32);
            LightmorphLayer *layer = [LightmorphLayer new];
            layer.frame = CGRectMake(0, 0, 32, 32);
            layer.content = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(32, 32) color:LightmorphRed];
            LightmorphStoredBufferFilter *filter = [LightmorphStoredBufferFilter new];
            filter.inner = entry.filter;
            layer.filters = @[ filter ];
            [root addSublayer:layer];
            LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
            [harness.renderer _setPoisonsReleasedTextures:poisons];
            LightmorphTestOutput *output = [harness render];
            XCTAssertFalse(filter.sawEncoder, @"no pass is open on the context when the filter is entered");
            LightmorphAssertPixel(output, 16, 16, entry.expected, 0.02f);
        }
    }
}

- (void)testConsecutiveComputePassesShareAnEncoder {
    LIGHTMORPH_REQUIRE_METAL();
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    id<MTLCommandQueue> queue = [device newCommandQueue];
    id<MTLTexture> drawn = [self textureWithDevice:device width:4 height:4];
    id<MTLCommandBuffer> commandBuffer = [queue commandBuffer];
    id<MTLCommandBuffer> otherBuffer = [queue commandBuffer];
    TaskRecorder recorder;
    lightmorph::FrameMetrics metrics;
    std::vector<int> order;
    {
        const TaskRecordingScope scope(&recorder);
        const auto dispatch = [&](id<MTLCommandBuffer> buffer, int index) {
            lightmorph::metal::encodeComputePass(
                buffer, &metrics, {drawn}, [&order, index](id<MTLComputeCommandEncoder>) {
                    order.push_back(index);
                }
            );
        };
        dispatch(commandBuffer, 0);
        dispatch(commandBuffer, 1);
        XCTAssertEqual(recorder.pendingTasks(), 1u);
        XCTAssertEqual(metrics.computeEncoders, 1u);
        XCTAssertEqual(recorder.body(0).computeDraws.size(), 2u);
        XCTAssertEqual(recorder.frame().operations()[0].reads.size(), 2u);
        [self recordClearOf:drawn color:MTLClearColorMake(1, 0, 0, 1) commandBuffer:commandBuffer];
        dispatch(commandBuffer, 2);
        dispatch(otherBuffer, 3);
        XCTAssertEqual(recorder.pendingTasks(), 4u);
        XCTAssertEqual(metrics.computeEncoders, 3u);
        recorder.encode();
        dispatch(otherBuffer, 4);
        XCTAssertEqual(recorder.pendingTasks(), 1u);
        XCTAssertEqual(metrics.computeEncoders, 4u);
        recorder.encode();
    }
    XCTAssertEqual(order, (std::vector<int>{0, 1, 2, 3, 4}));
    [commandBuffer commit];
    [otherBuffer commit];
    [otherBuffer waitUntilCompleted];
}

@end
