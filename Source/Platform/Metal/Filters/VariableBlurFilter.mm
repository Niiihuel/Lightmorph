//
//  Created by ktiays on 2026/9/13.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Metal/Filters/VariableBlurFilter.h"
#include "Metal/Filters/FilterPassEncoding.h"
#include "Metal/Filters/DirectFilterExecution.h"
#include "Metal/PixelFormat.h"
#include "Metal/ShaderResources.h"
#include "Metal/Shaders/ShaderTypes.h"
#include <algorithm>
#include <cfloat>
#include <cmath>

namespace lightmorph::metal {

namespace {
/// A transparent result of the context's drawable size, cleared by a pass of its own.
lightmorph::rendering::SurfaceRef transparentSurface(MTLPixelFormat format, RenderContext &context) {
    const auto size = context.drawablePixelSize;
    id<MTLCommandBuffer> commandBuffer = context.currentCommandBuffer;
    if (!(size.width > 0) || !(size.height > 0) || !commandBuffer) {
        return nullptr;
    }
    id<MTLTexture> texture = context.acquireTemporaryTexture(
        (NSUInteger)size.width,
        (NSUInteger)size.height,
        format,
        MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead
    );
    if (!texture) {
        return nullptr;
    }
    MTLRenderPassDescriptor *pass = makeRenderPassDescriptor(context.frameMetrics.get());
    pass.colorAttachments[0].texture = texture;
    pass.colorAttachments[0].loadAction = MTLLoadActionClear;
    pass.colorAttachments[0].storeAction = MTLStoreActionStore;
    pass.colorAttachments[0].clearColor = MTLClearColorMake(0.0, 0.0, 0.0, 0.0);
    RenderPassTask task = beginRenderPass(commandBuffer, pass, context.frameMetrics.get());
    if (!task) {
        context.releaseTemporaryTexture(texture);
        return nullptr;
    }
    task.end();
    return context.surface(texture);
}
} // namespace

lightmorph::rendering::SurfaceRef drawVariableBlurSurface(
    const lightmorph::rendering::VariableBlurDraw &draw,
    RenderContext &context,
    std::string &failure
) {
    const MTLPixelFormat format = lightmorph::metal::pixelFormat(draw.format);
    if (draw.transparent) {
        return transparentSurface(format, context);
    }
    const auto &input = draw.input;
    id<MTLCommandBuffer> commandBuffer = context.currentCommandBuffer;
    id<MTLBuffer> quad = context.fullScreenQuadBuffer;
    ShaderResources *resources = context.shaderResources.get();
    if (!input || !resources || !quad || !commandBuffer) {
        return nullptr;
    }
    id<MTLComputePipelineState> copyPipeline =
        resources->computePipeline(lightmorph::metal::shaderFunction::variableBlurCopyKernel);
    id<MTLComputePipelineState> downsamplePipeline =
        resources->computePipeline(lightmorph::metal::shaderFunction::variableBlurDownsampleKernel);
    id<MTLRenderPipelineState> blurPipeline = resources->fullScreenPipeline(lightmorph::metal::shaderFunction::variableBlurFragment, format);
    if (!copyPipeline || !downsamplePipeline || !blurPipeline) {
        failure = "variable blur pipelines are unavailable";
        return nullptr;
    }
    const auto drawableSize = context.drawablePixelSize;
    const NSUInteger width = (NSUInteger)drawableSize.width, height = (NSUInteger)drawableSize.height;
    const double renderScale = context.renderScale;
    const SubcontentRegion inputRegion = lightmorph::metal::contentRegion(*input, renderScale);
    const auto &chainLayout = draw.chain;
    const int levels = chainLayout.count();
    const NSUInteger chainWidth = chainLayout.width(), chainHeight = chainLayout.height();
    // The chain fills a part of `chain`; its levels past the last shared one, in `tail`, have their own size.
    const int shared = chainLayout.lastSharedLevel();
    const bool hasTail = shared < levels - 1;
    const MTLTextureUsage chainUsage =
        MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite | MTLTextureUsagePixelFormatView;
    id<MTLTexture> chain = context.acquireTemporaryTexture(
        chainWidth,
        chainHeight,
        format,
        chainUsage,
        {.mipmapped = true, .fillsPart = chainLayout.fillsPart}
    );
    id<MTLTexture> tail = hasTail ? context.acquireTemporaryTexture(
        chainWidth >> shared, chainHeight >> shared, format, chainUsage, {.mipmapped = true}
    ) : nil;
    const auto releaseChain = [&] {
        for (id<MTLTexture> texture : {chain, tail}) {
            if (texture) {
                context.releaseTemporaryTexture(texture);
            }
        }
    };
    if (!chain || (int)chain.mipmapLevelCount <= shared ||
        (hasTail && (!tail || (int)tail.mipmapLevelCount < levels - shared))) {
        releaseChain();
        return nullptr;
    }
    const auto levelsOf = [](id<MTLTexture> texture, NSUInteger first, NSUInteger count) {
        return [texture newTextureViewWithPixelFormat:texture.pixelFormat
                                          textureType:MTLTextureType2D
                                               levels:NSMakeRange(first, count)
                                               slices:NSMakeRange(0, 1)];
    };
    std::vector<id<MTLTexture>> views;
    for (int level = 0; level <= shared; ++level) {
        views.push_back(levelsOf(chain, level, 1));
    }
    std::vector<id<MTLTexture>> tailViews;
    for (int level = shared; hasTail && level < levels; ++level) {
        tailViews.push_back(levelsOf(tail, level - shared, 1));
    }
    id<MTLTexture> sampled = levelsOf(chain, 0, shared + 1);
    id<MTLTexture> sampledTail = hasTail ? levelsOf(tail, 0, levels - shared) : sampled;
    const uint32_t chainTextureWidth = (uint32_t)chain.width, chainTextureHeight = (uint32_t)chain.height;

    const simd_float2 chainOrigin = simd_make_float2((float)-chainLayout.originX, (float)-chainLayout.originY);
    lightmorph::shader::VariableBlurCopyUniforms copy = {};
    copy.input = inputRegion.inputRegion();
    copy.origin = chainOrigin;
    copy.width = lightmorph::rendering::variableBlurExtent((uint32_t)chainWidth, chainTextureWidth);
    copy.height = lightmorph::rendering::variableBlurExtent((uint32_t)chainHeight, chainTextureHeight);
    id<MTLTexture> inputTexture = lightmorph::metal::texture(input->surface);
    id<MTLSamplerState> inputSampler = resources->sampler(input->mipmapped);
    id<MTLSamplerState> levelSampler = resources->sampler(false);
    encodeComputePass(
        commandBuffer,
        context.frameMetrics.get(),
        {inputTexture},
        {chain, tail},
        [copyPipeline,
         downsamplePipeline,
         inputTexture,
         inputSampler,
         levelSampler,
         views,
         tailViews,
         copy,
         reductions = lightmorph::rendering::variableBlurReductions(
             chainLayout, chainTextureWidth, chainTextureHeight
         )](id<MTLComputeCommandEncoder> encoder) {
            const MTLSize group = MTLSizeMake(16, 16, 1);
            [encoder setComputePipelineState:copyPipeline];
            [encoder setTexture:inputTexture atIndex:0];
            [encoder setTexture:views[0] atIndex:1];
            [encoder setSamplerState:inputSampler atIndex:0];
            [encoder setBytes:&copy length:sizeof(copy) atIndex:0];
            [encoder dispatchThreadgroups:MTLSizeMake((copy.width + 15) / 16, (copy.height + 15) / 16, 1)
                    threadsPerThreadgroup:group];
            [encoder setComputePipelineState:downsamplePipeline];
            [encoder setSamplerState:levelSampler atIndex:0];
            for (const auto &step : reductions) {
                lightmorph::shader::VariableBlurDownsampleUniforms downsample = {};
                downsample.width = step.width;
                downsample.height = step.height;
                downsample.texel = simd_make_float2(step.texel[0], step.texel[1]);
                [encoder setTexture:(step.readsTail ? tailViews : views)[step.readLevel] atIndex:0];
                [encoder setTexture:(step.writesTail ? tailViews : views)[step.writeLevel] atIndex:1];
                [encoder setBytes:&downsample length:sizeof(downsample) atIndex:0];
                [encoder
                     dispatchThreadgroups:MTLSizeMake(
                                              (step.writtenWidth + 15) / 16, (step.writtenHeight + 15) / 16, 1
                                          )
                    threadsPerThreadgroup:group];
            }
        }
    );

    lightmorph::shader::VariableBlurUniforms uniforms = {};
    uniforms.inputFrameMin = inputRegion.frameMinPx;
    uniforms.inputFrameMax = inputRegion.frameMaxPx;
    uniforms.chainOrigin = chainOrigin;
    uniforms.chainSize = simd_make_float2((float)chainWidth, (float)chainHeight);
    uniforms.chainTextureSize = simd_make_float2((float)chainTextureWidth, (float)chainTextureHeight);
    uniforms.tailLevel = hasTail ? (float)shared : FLT_MAX;
    uniforms.drawableSize = simd_make_float2((float)width, (float)height);
    uniforms.maxBlur = draw.maxBlur;
    uniforms.fillRadius = draw.fillRadius;
    uniforms.darkenOpacity = draw.darkenOpacity;
    uniforms.lightenOpacity = draw.lightenOpacity;
    uniforms.normalOpacity = draw.normalOpacity;
    uniforms.drawsFill = draw.drawsFill;
    uniforms.normalizesEdges = draw.normalizesEdges;
    uniforms.fade = draw.fade;
    id<MTLTexture> maskTexture = inputTexture;   // placeholder binding when unused
    if (draw.hasMask) {
        uniforms.hasMask = 1;
        if (draw.mask) {
            const SubcontentRegion maskRegion = lightmorph::metal::contentRegion(*draw.mask, renderScale);
            uniforms.maskAtlasRect = maskRegion.atlasRect;
            uniforms.maskSampleRect = maskRegion.sampleRect;
            uniforms.maskFrameMin = maskRegion.frameMinPx;
            uniforms.maskFrameMax = maskRegion.frameMaxPx;
            maskTexture = lightmorph::metal::texture(draw.mask->surface);
        }
        // A bound mask that produced nothing this frame covers nothing: no blur anywhere (its frame
        // stays empty).
    }
    id<MTLTexture> fillMaskTexture = inputTexture; // placeholder binding when unused
    if (draw.hasFillMask) {
        uniforms.hasFillMask = 1;
        if (draw.fillMask) {
            const SubcontentRegion maskRegion = lightmorph::metal::contentRegion(*draw.fillMask, renderScale);
            uniforms.fillMaskAtlasRect = maskRegion.atlasRect;
            uniforms.fillMaskSampleRect = maskRegion.sampleRect;
            uniforms.fillMaskFrameMin = maskRegion.frameMinPx;
            uniforms.fillMaskFrameMax = maskRegion.frameMaxPx;
            fillMaskTexture = lightmorph::metal::texture(draw.fillMask->surface);
        }
    }
    id<MTLTexture> output = context.acquireTemporaryTexture(
        width, height, format, MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead
    );
    if (!output) {
        releaseChain();
        return nullptr;
    }
    encodeFullScreenPass(
        {.pipeline = blurPipeline,
         .target = output,
         .textures = {sampled, maskTexture, fillMaskTexture, sampledTail},
         .sampler = resources->sampler(true),
         .uniforms = &uniforms,
         .uniformsLength = sizeof(uniforms)},
        quad,
        commandBuffer,
        context.frameMetrics.get()
    );
    releaseChain();
    return context.surface(output);
}

std::optional<FilterOutput> VariableBlurFilter::apply(const FilterInputs &inputs, RenderContext &context) {
    // A layer's variable blur is Core's (`drawVariableBlur`), executed here when the pass is applied directly.
    DirectFilterExecution execution(context);
    auto output = lightmorph::rendering::drawVariableBlur(filter_, inputs, execution, gate_);
    if (!output && !execution.failure.empty()) {
        gate_.report(lightmorph::DiagnosticLevel::Error, "VariableBlurFilter", execution.failure);
    }
    return output;
}

} // namespace lightmorph::metal
