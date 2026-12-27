//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#include "WebGL/VideoFramePass.h"
#include "WebGL/ShaderSources.h"
#include "WebGL/StateCache.h"
#include <algorithm>

namespace lightmorph::webgl {

namespace {

constexpr uint32_t kSourceUnit = 0;

ProgramCache::Builder videoBuilder() {
    return []() {
        ProgramDescription description;
        description.label = "video frame";
        description.vertex = shaderSource(false, {}, {kCommonShader, kVideoFrameShader});
        description.fragment = shaderSource(true, {}, {kCommonShader, kVideoFrameShader});
        description.samplers = {{"source", kSourceUnit}};
        return description;
    };
}

} // namespace

VideoFramePass::VideoFramePass(FrameEncoder &encoder, SurfaceTable &surfaces) : encoder_(encoder), surfaces_(surfaces) {
    glGenSamplers(1, &sampler_);
    for (const GLenum side : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) {
        glSamplerParameteri(sampler_, side, GL_CLAMP_TO_EDGE);
    }
    for (const GLenum filter : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) {
        glSamplerParameteri(sampler_, filter, GL_LINEAR);
    }
    glGenVertexArrays(1, &vertexArray_);
}

VideoFramePass::~VideoFramePass() {
    if (StateCache *state = StateCache::current()) {
        state->forgetSampler(sampler_);
        state->forgetVertexArray(vertexArray_);
    }
    glDeleteSamplers(1, &sampler_);
    glDeleteVertexArrays(1, &vertexArray_);
}

void VideoFramePass::prepareAsync(ProgramPreparation &preparation) {
    programs_.prepare(0, videoBuilder(), preparation.pending());
}

std::shared_ptr<Texture> VideoFramePass::texture(uint32_t width, uint32_t height, bool forElement) {
    const uint8_t usage =
        kTextureUsageSampled | (forElement ? kTextureUsageCopyDestination : kTextureUsageRenderAttachment);
    for (Slot &slot : textures_) {
        if (slot.texture.use_count() == 1 && slot.texture->width() == width && slot.texture->height() == height &&
            slot.texture->usage() == usage) {
            slot.lastFrame = frame_;
            return slot.texture;
        }
    }
    auto created = forElement ? Texture::createForElement(width, height)
                              : Texture::create({width, height, TextureFormat::RGBA8, usage, 1});
    if (created) {
        textures_.push_back({created, frame_});
    }
    return created;
}

bool VideoFramePass::copy(VideoPicture &picture, const VideoFrame &frame) {
    const auto surface = texture(frame.width, frame.height, true);
    if (!surface || !surface->uploadElement(frame.element)) {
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
    Program *program = programs_.program(0, videoBuilder());
    if (!program) {
        return nullptr;
    }
    if (!picture.copy && !copy(picture, frame)) {
        return nullptr;
    }
    const auto target = surfaces_.surface(texture(width, height, false));
    if (!target) {
        return nullptr;
    }
    const size_t operation =
        encoder_.beginDraw({target, rendering::LoadAction::clear, rendering::StoreAction::store, {0, 0, 0, 0}});
    encoder_.addDraw(operation, {picture.copy}, [this, program, source = picture.copy](StateCache &state, const DrawTarget &) {
        state.useProgram(program->name());
        state.setBlend(BlendState::disabled());
        webgl::texture(source)->bindForSampling(kSourceUnit);
        state.bindSampler(kSourceUnit, sampler_);
        state.bindVertexArray(vertexArray_);
        glDrawArrays(GL_TRIANGLES, 0, 3);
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
}

void VideoFramePass::purge() {
    textures_.clear();
}

uint64_t VideoFramePass::bytes() const {
    uint64_t result = 0;
    for (const Slot &slot : textures_) {
        result += slot.texture->allocatedBytes();
    }
    return result;
}

} // namespace lightmorph::webgl
