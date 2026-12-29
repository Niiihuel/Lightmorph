//
//  Created by ktiays on 2026/11/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include "Rendering/FrameBuilder.h"
#include "Vulkan/DescriptorArena.h"
#include "Vulkan/Device.h"
#include "Vulkan/FrameEncoder.h"
#include "Vulkan/Image.h"
#include "Vulkan/PipelinePreparation.h"
#include "Vulkan/ShaderModule.h"
#include "Vulkan/UploadArena.h"
#include <vulkan/vulkan.h>
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>

namespace lightmorph::vulkan {

/// Execution context shared by Gaussian blurs, variable blurs, glass, and SDF passes.
struct BlurContext {
    FrameEncoder &encoder;
    DescriptorArena &descriptors;
    UploadArena &uploads;
    Device &device;
    std::function<rendering::SurfaceRef(size_t width, size_t height, VkFormat format, TextureUsage usage)> acquire;
    std::function<rendering::SurfaceRef(size_t width, size_t height, VkFormat format, TextureUsage usage, bool fillsPart)> acquireMipmapped;
    std::function<void(const rendering::SurfaceRef &surface)> release;
    std::function<rendering::SurfaceRef(const std::shared_ptr<Image> &image)> surface;
};

/// Render-form Gaussian blur pipelines (`Shaders/BlurPass.*`, `Shaders/BlurSource.*`).
class BlurPipelines {
public:
    BlurPipelines(Device &device, FrameEncoder &encoder);
    ~BlurPipelines();

    BlurPipelines(const BlurPipelines &) = delete;
    BlurPipelines &operator=(const BlurPipelines &) = delete;

    VkPipeline pipeline(uint32_t fragmentIndex, VkFormat format, bool sourceOver = false);
    VkPipeline sourcePipeline(VkFormat format);
    void prepare(VkFormat format, PipelineJobs &jobs) {
        ensureInitialized();
        jobs.add(false, [=, this] { sourcePipeline(format); });
        // One reduction and one enlargement of a backdrop, and its copy.
        const auto isFirst = [](uint32_t fragment) { return fragment == 0 || fragment == 1 || fragment == 5; };
        for (uint32_t fragment = 0; fragment <= 16; ++fragment) {
            jobs.add(isFirst(fragment), [=, this] { pipeline(fragment, format, false); });
        }
        for (uint32_t fragment : {0u, 13u, 14u, 15u, 16u}) {
            jobs.add(false, [=, this] { pipeline(fragment, format, true); });
        }
        if (device_.capabilities().supportsFormat(
                VK_FORMAT_R8_UNORM,
                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT
            )) {
            jobs.add(false, [this] { sourcePipeline(VK_FORMAT_R8_UNORM); });
            for (uint32_t fragment = 0; fragment <= 12; ++fragment) {
                jobs.add(false, [=, this] { pipeline(fragment, VK_FORMAT_R8_UNORM, false); });
            }
        }
    }

    VkDescriptorSetLayout passLayout() const { return passLayout_; }
    VkDescriptorSetLayout sourceLayout() const { return sourceLayout_; }
    VkPipelineLayout passPipelineLayout() const { return passPipelineLayout_; }
    VkPipelineLayout sourcePipelineLayout() const { return sourcePipelineLayout_; }
    Device &device() const { return device_; }

private:
    bool ensureInitialized();
    VkPipeline makePipeline(uint32_t fragmentIndex, VkFormat format, bool sourceOver);
    VkPipeline makeSourcePipeline(VkFormat format);

    Device &device_;
    FrameEncoder &encoder_;
    bool initialized_ = false;
    ShaderModule passVert_;
    ShaderModule passFrag_;
    ShaderModule sourceVert_;
    ShaderModule sourceFrag_;
    VkDescriptorSetLayout passLayout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout sourceLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout passPipelineLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout sourcePipelineLayout_ = VK_NULL_HANDLE;
    PipelineTable pipelines_{device_.device()};
};

rendering::SurfaceRef prepareBlurSource(
    BlurPipelines &pipelines,
    BlurContext &context,
    const rendering::RenderContent &input,
    const rendering::PixelBounds &bounds,
    double renderScale,
    std::array<int32_t, 2> anchor,
    VkFormat format
);

rendering::SurfaceRef drawBlur(
    BlurPipelines &pipelines,
    BlurContext &context,
    const rendering::BlurDraw &blur,
    std::string &failure
);

struct BatchedBlurStageItem {
    const rendering::BlurPass *pass = nullptr;
    std::array<uint32_t, 2> readOrigin{};
    std::array<uint32_t, 4> writeViewport{};
};

bool encodeBlurBatchStage(
    BlurPipelines &pipelines,
    BlurContext &context,
    const rendering::SurfaceRef &readSurface,
    const rendering::SurfaceRef &writeSurface,
    std::span<const BatchedBlurStageItem> items,
    std::string &failure
);

} // namespace lightmorph::vulkan
