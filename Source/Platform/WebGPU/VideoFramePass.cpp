//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#include "WebGPU/VideoFramePass.h"
#include "WebGPU/ShaderSources.h"
#include <algorithm>

#if defined(__EMSCRIPTEN__)
#include <emscripten/em_js.h>

// clang-format off
EM_JS_DEPS(lightmorph_webgpu_video, "$WebGPU");

// Copies what a video shows to a texture of its size. 0 when the browser does not give it.
EM_JS(int, lightmorph_webgpu_copy_video, (WGPUQueue queue, WGPUTexture texture, int index, int width, int height), {
    var element = (globalThis["lightmorphVideos"] || [])[index];
    if (!element) {
        return 0;
    }
    try {
        WebGPU.getJsObject(queue).copyExternalImageToTexture(
            {source: element}, {texture: WebGPU.getJsObject(texture)},
            [Math.min(width, element.videoWidth || element.width), Math.min(height, element.videoHeight || element.height)]);
        return 1;
    } catch (error) {
        return 0;
    }
});
// clang-format on
#else
// Dawn on its own has no page to take a video from.
static int lightmorph_webgpu_copy_video(WGPUQueue, WGPUTexture, int, int, int) {
    return 0;
}
#endif

namespace lightmorph::webgpu {

namespace {

constexpr WGPUTextureFormat kFormat = WGPUTextureFormat_RGBA8Unorm;

template <typename Action>
void withPipelineDescriptor(WGPUDevice device, Action &&action) {
    WGPUShaderSourceWGSL source = WGPU_SHADER_SOURCE_WGSL_INIT;
    source.code = stringView(kVideoFrameShader);
    WGPUShaderModuleDescriptor shaderDescriptor = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
    shaderDescriptor.nextInChain = &source.chain;
    shaderDescriptor.label = stringView("Lightmorph video frame");
    const ShaderModuleHandle shader(wgpuDeviceCreateShaderModule(device, &shaderDescriptor));
    WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
    target.format = kFormat;
    target.writeMask = WGPUColorWriteMask_All;
    WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
    fragment.module = shader.get();
    fragment.entryPoint = stringView("fragmentMain");
    fragment.targetCount = 1;
    fragment.targets = &target;
    WGPURenderPipelineDescriptor descriptor = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    descriptor.label = stringView("Lightmorph video frame");
    descriptor.vertex.module = shader.get();
    descriptor.vertex.entryPoint = stringView("vertexMain");
    descriptor.primitive.topology = WGPUPrimitiveTopology_TriangleList;
    descriptor.multisample.count = 1;
    descriptor.multisample.mask = 0xFFFFFFFF;
    descriptor.fragment = &fragment;
    action(descriptor);
}

} // namespace

VideoFramePass::VideoFramePass(WGPUDevice device, WGPUQueue queue, FrameEncoder &encoder, SurfaceTable &surfaces)
    : device_(device), queue_(queue), encoder_(encoder), surfaces_(surfaces) {
    WGPUSamplerDescriptor descriptor = WGPU_SAMPLER_DESCRIPTOR_INIT;
    descriptor.minFilter = descriptor.magFilter = WGPUFilterMode_Linear;
    sampler_ = SamplerHandle(wgpuDeviceCreateSampler(device_, &descriptor));
}

VideoFramePass::~VideoFramePass() = default;

void VideoFramePass::prepareAsync(PipelinePreparation &preparation) {
    if (!pipeline_) {
        withPipelineDescriptor(device_, [&](const WGPURenderPipelineDescriptor &descriptor) {
            preparation.createRenderPipeline(descriptor, [this](RenderPipelineHandle handle) {
                pipeline_ = std::move(handle);
            });
        });
    }
}

std::shared_ptr<Texture> VideoFramePass::texture(uint32_t width, uint32_t height, bool forElement) {
    // The browser may draw what it copies.
    const WGPUTextureUsage usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_RenderAttachment |
        (forElement ? WGPUTextureUsage_CopyDst : WGPUTextureUsage_None);
    for (Slot &slot : textures_) {
        if (slot.texture.use_count() == 1 && slot.texture->width() == width && slot.texture->height() == height &&
            slot.texture->usage() == usage) {
            slot.lastFrame = frame_;
            return slot.texture;
        }
    }
    Texture::Descriptor descriptor;
    descriptor.width = width;
    descriptor.height = height;
    descriptor.format = kFormat;
    descriptor.usage = usage;
    descriptor.label = "Lightmorph video frame";
    auto created = Texture::create(device_, descriptor);
    if (created) {
        textures_.push_back({created, frame_});
    }
    return created;
}

bool VideoFramePass::copy(VideoPicture &picture, const VideoFrame &frame) {
    const auto surface = texture(frame.width, frame.height, true);
    if (!surface || !lightmorph_webgpu_copy_video(queue_, surface->texture(), frame.element, int(frame.width), int(frame.height))) {
        return false;
    }
    picture.copy = surfaces_.surface(surface);
    return true;
}

bool VideoFramePass::takes(VideoPicture &picture, const VideoFrame &frame) {
    // Only trying tells whether a browser gives one.
    const auto [element, isNew] = elements_.try_emplace(frame.element, false);
    if (isNew) {
        element->second = copy(picture, frame);
    }
    return element->second;
}

rendering::SurfaceRef
VideoFramePass::draw(VideoPicture &picture, const VideoFrame &frame, uint32_t &width, uint32_t &height) {
    videoFrameDraw(frame, width, height);
    if (picture.drawn && picture.width == width && picture.height == height) {
        return picture.drawn;
    }
    if (!pipeline_) {
        withPipelineDescriptor(device_, [&](const WGPURenderPipelineDescriptor &descriptor) {
            pipeline_ = RenderPipelineHandle(wgpuDeviceCreateRenderPipeline(device_, &descriptor));
        });
    }
    if (!pipeline_) {
        return nullptr;
    }
    if (!picture.copy && !copy(picture, frame)) {
        return nullptr;
    }
    const auto target = surfaces_.surface(texture(width, height, false));
    const BindGroupLayoutHandle layout(wgpuRenderPipelineGetBindGroupLayout(pipeline_.get(), 0));
    BindGroupKey key;
    key.words[0] = webgpu::texture(picture.copy)->id();
    // The layout is the pipeline's own: only it uses this cache.
    auto bindGroup = bindGroups_.get(device_, layout.get(), key, [&](WGPUBindGroupEntry(&entries)[10]) -> size_t {
        entries[0] = WGPU_BIND_GROUP_ENTRY_INIT;
        entries[0].binding = 0;
        entries[0].textureView = webgpu::texture(picture.copy)->view();
        entries[1] = WGPU_BIND_GROUP_ENTRY_INIT;
        entries[1].binding = 1;
        entries[1].sampler = sampler_.get();
        return 2;
    });
    if (!target || !bindGroup) {
        return nullptr;
    }
    const size_t operation =
        encoder_.beginDraw({target, rendering::LoadAction::clear, rendering::StoreAction::store, {0, 0, 0, 0}});
    encoder_.addDraw(operation, {picture.copy}, [this, bindGroup](WGPURenderPassEncoder pass, const DrawTarget &) {
        wgpuRenderPassEncoderSetPipeline(pass, pipeline_.get());
        wgpuRenderPassEncoderSetBindGroup(pass, 0, bindGroup->get(), 0, nullptr);
        wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
    });
    encoder_.endDraw(operation);
    picture.drawn = target;
    picture.width = width;
    picture.height = height;
    return target;
}

void VideoFramePass::endFrame() {
    // One that a picture still has is not idle.
    constexpr uint64_t kIdleFrames = 8;
    ++frame_;
    std::erase_if(textures_, [&](Slot &slot) {
        if (slot.texture.use_count() > 1) {
            slot.lastFrame = frame_;
        }
        return frame_ - slot.lastFrame > kIdleFrames;
    });
    bindGroups_.endFrame();
}

void VideoFramePass::purge() {
    textures_.clear();
    bindGroups_.purge();
}

uint64_t VideoFramePass::bytes() const {
    uint64_t result = 0;
    for (const Slot &slot : textures_) {
        result += slot.texture->allocatedBytes();
    }
    return result;
}

} // namespace lightmorph::webgpu
