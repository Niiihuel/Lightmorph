//
//  Created by ktiays on 2026/11/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include "Rendering/GlassDraw.h"
#include "Vulkan/Filters/BlurPassEncoder.h"
#include "Vulkan/Filters/VariableBlur.h"
#include "Vulkan/PipelinePreparation.h"
#include <vulkan/vulkan.h>
#include <array>
#include <cstdint>
#include <span>
#include <string>

namespace lightmorph::vulkan {

/// Glass background and foreground full-screen pipelines (`Shaders/Glass.*`).
class GlassPipelines {
public:
    GlassPipelines(Device &device, FrameEncoder &encoder);
    ~GlassPipelines();

    GlassPipelines(const GlassPipelines &) = delete;
    GlassPipelines &operator=(const GlassPipelines &) = delete;

    void prepare(VkFormat format, PipelineJobs &jobs) {
        ensureInitialized();
        for (const Kind kind : {Kind::background, Kind::backgroundSDF, Kind::foreground, Kind::foregroundSDF}) {
            jobs.add(kind == Kind::background || kind == Kind::backgroundSDF, [=, this] { pipeline(kind, format); });
        }
    }

    rendering::SurfaceRef drawBackground(
        BlurContext &context,
        VariableBlurPipelines &chains,
        const rendering::GlassBackgroundFilterDraw &draw,
        size_t width,
        size_t height,
        VkFormat format,
        std::string &failure
    );

    rendering::SurfaceRef drawForeground(
        BlurContext &context,
        const rendering::GlassForegroundFilterDraw &draw,
        size_t width,
        size_t height,
        VkFormat format,
        std::string &failure
    );

private:
    enum class Kind : uint32_t {
        background = 0,
        backgroundSDF = 1,
        foreground = 2,
        foregroundSDF = 3,
    };

    bool ensureInitialized();
    VkPipeline pipeline(Kind kind, VkFormat format);
    VkPipeline makePipeline(Kind kind, VkFormat format);

    rendering::SurfaceRef record(
        BlurContext &context,
        VkPipeline pipeline,
        const rendering::SurfaceRef &source,
        const rendering::SurfaceRef &shape,
        std::span<const BufferAllocation> buffers,
        size_t width,
        size_t height,
        VkFormat format
    );

    Device &device_;
    FrameEncoder &encoder_;
    bool initialized_ = false;
    ShaderModule vertex_;
    std::array<ShaderModule, 4> fragments_;
    VkDescriptorSetLayout layout_ = VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
    PipelineTable pipelines_{device_.device()};
};

} // namespace lightmorph::vulkan
