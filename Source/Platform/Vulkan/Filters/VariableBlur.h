//
//  Created by ktiays on 2026/11/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include "Rendering/BackdropGroup.h"
#include "Rendering/VariableBlurRender.h"
#include "Vulkan/Filters/BlurPassEncoder.h"
#include "Vulkan/Filters/FilterPipelines.h"
#include "Vulkan/PipelinePreparation.h"
#include <vulkan/vulkan.h>
#include <array>
#include <optional>
#include <string>

namespace lightmorph::vulkan {

/// Source specification for level 0 of a variable-blur or glass mip chain.
struct VariableBlurChainSource {
    rendering::SurfaceRef input;
    InputRegionData region;
    bool mirrored = false;
    std::array<float, 2> clampMin{};
    std::array<float, 2> clampMax{};
};

struct VariableBlurUniforms {
    std::array<float, 4> maskAtlasRect{};
    std::array<float, 4> maskSampleRect{};
    std::array<float, 2> maskFrameMin{};
    std::array<float, 2> maskFrameMax{};
    std::array<float, 4> fillMaskAtlasRect{};
    std::array<float, 4> fillMaskSampleRect{};
    std::array<float, 2> fillMaskFrameMin{};
    std::array<float, 2> fillMaskFrameMax{};
    std::array<float, 4> inputAtlasRect{};
    std::array<float, 4> inputSampleRect{};
    std::array<float, 2> inputFrameMin{};
    std::array<float, 2> inputFrameMax{};
    std::array<float, 2> chainOrigin{};
    std::array<float, 2> chainSize{};
    std::array<float, 2> chainTextureSize{};
    /// Where the blur's raster begins in the target.
    std::array<float, 2> targetOrigin{};
    float maxBlur = 0;
    float fillRadius = 0;
    float darkenOpacity = 0;
    float lightenOpacity = 0;
    float normalOpacity = 0;
    int32_t hasMask = 0;
    int32_t hasFillMask = 0;
    int32_t drawsFill = 0;
    int32_t normalizesEdges = 0;
    int32_t fade = 0;
    float tailLevel = 0;
    int32_t readsInput = 0;
};
static_assert(sizeof(VariableBlurUniforms) == 224, "std430 layout of VariableBlurUniforms");

class VariableBlurPipelines;

/// A variable blur whose chain is encoded, to be drawn into any pass that follows (`RenderContent::blurDraw`).
struct VariableBlurPass {
    VariableBlurPipelines *pipelines = nullptr;
    VariableBlurUniforms uniforms;
    rendering::BackdropChain chain;
    rendering::SurfaceRef input;
    rendering::SurfaceRef mask;
    rendering::SurfaceRef fillMask;

    std::array<rendering::SurfaceRef, 5> reads() const {
        return {chain.sampled, chain.tail ? chain.sampledTail : chain.sampled, mask, fillMask, input};
    }
};

/// Compute mip-chain builders and fragment draw pipeline for variable blur and glass (`Shaders/VariableBlur*`).
class VariableBlurPipelines {
public:
    VariableBlurPipelines(Device &device, FrameEncoder &encoder);
    ~VariableBlurPipelines();

    VariableBlurPipelines(const VariableBlurPipelines &) = delete;
    VariableBlurPipelines &operator=(const VariableBlurPipelines &) = delete;

    static VkFormat chainFormat(VkFormat destinationFormat, const DeviceCapabilities &capabilities);

    void prepare(VkFormat format, PipelineJobs &jobs) {
        ensureInitialized();
        const VkFormat chain = chainFormat(format, device_.capabilities());
        if (chain != VK_FORMAT_UNDEFINED) {
            for (const Kernel kernel : {Kernel::mirrorCopy, Kernel::downsample, Kernel::copy}) {
                jobs.add(kernel != Kernel::copy, [=, this] { kernelPipeline(kernel, chain); });
            }
        }
        jobs.add(false, [=, this] { drawPipeline(format); });
    }

    std::optional<rendering::BackdropChain> buildChain(
        BlurContext &context,
        const VariableBlurChainSource &source,
        const rendering::VariableBlurChain &layout,
        VkFormat destinationFormat,
        std::string &failure
    );

    rendering::SurfaceRef draw(
        BlurContext &context,
        const rendering::VariableBlurDraw &draw,
        size_t width,
        size_t height,
        double renderScale,
        std::string &failure
    );

    /// Encodes the chain of `draw`, which is not transparent, for the blur to be drawn later. Its surfaces are the caller's to release.
    std::optional<VariableBlurPass> prepareDraw(
        BlurContext &context,
        const rendering::VariableBlurDraw &draw,
        double renderScale,
        std::string &failure
    );
    /// What a draw of `pass` binds, for its raster to begin at `targetOrigin` in the target; null when memory is exhausted.
    VkDescriptorSet bindings(
        const VariableBlurPass &pass,
        std::array<float, 2> targetOrigin,
        DescriptorArena &descriptors,
        UploadArena &uploads
    );
    VkPipeline drawPipeline(VkFormat format, RenderPassMode mode = RenderPassMode::standard);
    VkPipelineLayout drawPipelineLayout() const { return drawPipelineLayout_; }

private:
    enum class Kernel : uint32_t {
        copy = 0,
        mirrorCopy = 1,
        downsample = 2,
    };

    bool ensureInitialized();
    VkPipeline kernelPipeline(Kernel kind, VkFormat storageFormat);
    VkPipeline makeKernelPipeline(Kernel kind, VkFormat storageFormat);
    VkPipeline makeDrawPipeline(VkFormat format, RenderPassMode mode);

    Device &device_;
    FrameEncoder &encoder_;
    bool initialized_ = false;
    ShaderModule copy8_;
    ShaderModule copy16F_;
    ShaderModule mirror8_;
    ShaderModule mirror16F_;
    ShaderModule downsample8_;
    ShaderModule downsample16F_;
    ShaderModule drawVert_;
    ShaderModule drawFrag_;
    VkDescriptorSetLayout kernelLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout kernelPipelineLayout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout drawLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout drawPipelineLayout_ = VK_NULL_HANDLE;
    PipelineTable kernels_{device_.device()};
    PipelineTable draws_{device_.device()};
};

} // namespace lightmorph::vulkan
