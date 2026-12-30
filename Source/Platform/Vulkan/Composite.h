//
//  Created by ktiays on 2026/11/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include "Rendering/CompositeDraw.h"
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
#include <memory>
#include <span>
#include <vector>

namespace lightmorph::vulkan {

/// Instance-stepped vertex attributes read by `Shaders/Composite.vert`.
struct CompositeInstanceData {
    std::array<float, 4> atlasRect;
    std::array<float, 4> sampleRect;
    std::array<float, 4> positionRect;
    std::array<float, 4> pieceRect;
    std::array<float, 4> pixelMap;
    std::array<float, 4> edgeCoverage;
    std::array<float, 4> tint;
    std::array<float, 2> localSize;
    float opacity;
    uint32_t clipOffset;
    uint32_t clipCount;
};
static_assert(sizeof(CompositeInstanceData) == 132, "CompositeInstanceData vertex layout");

/// Push constants of a quad drawn by itself (`Shaders/CompositeQuad.glsl`).
struct CompositeQuadData {
    std::array<float, 4> atlasRect;
    std::array<float, 4> sampleBounds;
    std::array<float, 4> pixelMap;
    std::array<float, 4> edgeCoverage;
    std::array<float, 4> tint;
    std::array<float, 2> localSize;
    uint32_t clipOffset;
    uint32_t clipCount;
    float opacity;
};
static_assert(sizeof(CompositeQuadData) == 100, "push constant layout of CompositeQuad, 128 bytes at most");

/// Storage-buffer layout of one analytic rounded clip (`Shaders/RoundedClipCoverage.glsl`).
struct RoundedClipData {
    std::array<float, 4> bounds;
    std::array<float, 4> radii;
    std::array<float, 4> blendX;
    std::array<float, 4> blendY;
    std::array<std::array<float, 4>, 4> maskRegions;
    uint32_t continuous;
    uint32_t maskRegionCount;
    std::array<float, 2> scale;
};
static_assert(sizeof(RoundedClipData) == 144, "std430 layout of RoundedClip");

/// The shadow pipeline that reads from the draw's data what it draws: inverted, or with the source cut out.
constexpr uint32_t kAnyShadow = 4;

/// Uniform-buffer layout of shadow draw uniforms (`Shaders/ShadowComposite.frag`).
struct ShadowParameters {
    std::array<float, 4> color;
    std::array<float, 8> coefficients;
    std::array<float, 4> sourceRect;
    uint32_t kind;
    uint32_t inverted;
    uint32_t punchout;
    uint32_t sourceKind;
    std::array<float, 4> sourceParameters;
    std::array<float, 4> meshTransform;
};
static_assert(sizeof(ShadowParameters) == 112, "std430 layout of ShadowParameters");

RoundedClipData roundedClipData(
    const rendering::RoundedClip &clip,
    double divisorX = 1.0,
    double divisorY = 1.0
);

/// Owns all Vulkan graphics pipelines, descriptor layouts, samplers, and placeholder image for
/// composite batches, layer/mesh shadows, inline color matrices, and inline SDF effects.
class CompositePipelines {
public:
    CompositePipelines(Device &device, FrameEncoder &encoder);
    ~CompositePipelines();

    CompositePipelines(const CompositePipelines &) = delete;
    CompositePipelines &operator=(const CompositePipelines &) = delete;

    /// Adds what draws into `format` to `jobs`. Whether it can be drawn into.
    bool prepare(VkFormat format, PipelineJobs &jobs);

    VkPipeline pipeline(
        VkFormat format,
        CompositingMode mode,
        rendering::CompositeVariant variant,
        bool solid,
        bool opaque,
        bool mipmapped = false,
        RenderPassMode passMode = RenderPassMode::standard
    );
    /// `kind` is a `ShadowDrawKind` for a plain shadow, or `kAnyShadow`.
    VkPipeline shadowPipeline(
        VkFormat format,
        CompositingMode mode,
        uint32_t kind,
        bool mesh,
        RenderPassMode passMode = RenderPassMode::standard
    );
    VkPipeline colorMatrixPipeline(
        VkFormat format,
        CompositingMode mode,
        bool mipmapped = false,
        RenderPassMode passMode = RenderPassMode::standard
    );
    VkPipeline gradientPipeline(
        VkFormat format,
        CompositingMode mode,
        RenderPassMode passMode = RenderPassMode::standard
    );
    VkPipeline maskedPipeline(
        VkFormat format,
        CompositingMode mode,
        bool mipmapped = false,
        RenderPassMode passMode = RenderPassMode::standard
    );
    VkPipeline sdfEffectPipeline(
        VkFormat format,
        CompositingMode mode,
        uint32_t kind,
        RenderPassMode passMode = RenderPassMode::standard
    );

    VkDescriptorSetLayout clipLayout() const { return clipLayout_; }
    VkDescriptorSetLayout sourceLayout() const { return sourceLayout_; }
    VkDescriptorSetLayout shadowLayout() const { return shadowSourceLayout_; }
    VkDescriptorSetLayout colorMatrixLayout() const { return colorMatrixSourceLayout_; }
    VkDescriptorSetLayout gradientLayout() const { return gradientSourceLayout_; }
    VkDescriptorSetLayout maskLayout() const { return maskSourceLayout_; }
    VkDescriptorSetLayout sdfEffectLayout(uint32_t kind) const { return sdfEffectSourceLayouts_[kind]; }

    VkPipelineLayout pipelineLayout() const { return layout_; }
    VkPipelineLayout shadowPipelineLayout() const { return shadowPipelineLayout_; }
    VkPipelineLayout colorMatrixPipelineLayout() const { return colorMatrixPipelineLayout_; }
    VkPipelineLayout gradientPipelineLayout() const { return gradientPipelineLayout_; }
    VkPipelineLayout maskPipelineLayout() const { return maskPipelineLayout_; }
    VkPipelineLayout sdfEffectPipelineLayout(uint32_t kind) const { return sdfEffectPipelineLayouts_[kind]; }

    VkSampler gaussianSampler(VkFormat sourceFormat = VK_FORMAT_R8_UNORM);
    VkSampler repeatingSampler(VkFormat sourceFormat = VK_FORMAT_R16G16B16A16_SFLOAT);
    VkSampler sampler(
        ContentFilter minification,
        ContentFilter magnification,
        bool mipmapped,
        VkFormat sourceFormat = VK_FORMAT_R8G8B8A8_UNORM
    ) const;

    VkImageView transparentView();
    VkImageView gradientNoiseView();
    VkSampler nearestSampler() const;

private:
    bool ensureInitialized();
    VkPipeline makePipeline(
        VkFormat format,
        CompositingMode mode,
        rendering::CompositeVariant variant,
        bool solid,
        bool opaque,
        bool usesMipmap,
        RenderPassMode passMode
    );
    VkPipeline makeShadowPipeline(VkFormat format, CompositingMode mode, uint32_t kind, bool mesh, RenderPassMode passMode);
    VkPipeline makeSDFEffectPipeline(VkFormat format, CompositingMode mode, uint32_t kind, RenderPassMode passMode);
    VkPipeline createExtendedPipeline(
        VkFormat format,
        CompositingMode mode,
        VkShaderModule fragmentModule,
        VkPipelineLayout pipelineLayout,
        const VkSpecializationInfo *fragmentSpecialization = nullptr,
        RenderPassMode passMode = RenderPassMode::standard
    );

    Device &device_;
    FrameEncoder &encoder_;
    bool initialized_ = false;

    ShaderModule compositeVert_;
    ShaderModule compositeFrag_;
    ShaderModule shadowMeshVert_;
    ShaderModule shadowFrag_;
    ShaderModule shadowMeshFrag_;
    ShaderModule colorMatrixFrag_;
    ShaderModule gradientFrag_;
    ShaderModule maskFrag_;
    std::array<ShaderModule, 4> sdfEffectFrags_;

    VkDescriptorSetLayout clipLayout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout sourceLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    /// `prepare` fills the map from several threads.
    PipelineTable pipelines_{device_.device()};

    VkDescriptorSetLayout shadowSourceLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout shadowPipelineLayout_ = VK_NULL_HANDLE;
    PipelineTable shadowPipelines_{device_.device()};
    VkSampler gaussianSampler_ = VK_NULL_HANDLE;
    VkSampler repeatingSampler_ = VK_NULL_HANDLE;

    VkDescriptorSetLayout colorMatrixSourceLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout colorMatrixPipelineLayout_ = VK_NULL_HANDLE;
    PipelineTable colorMatrixPipelines_{device_.device()};

    VkDescriptorSetLayout gradientSourceLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout gradientPipelineLayout_ = VK_NULL_HANDLE;
    PipelineTable gradientPipelines_{device_.device()};

    VkDescriptorSetLayout maskSourceLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout maskPipelineLayout_ = VK_NULL_HANDLE;
    PipelineTable maskPipelines_{device_.device()};

    std::array<VkDescriptorSetLayout, 4> sdfEffectSourceLayouts_{};
    std::array<VkPipelineLayout, 4> sdfEffectPipelineLayouts_{};
    PipelineTable sdfEffectPipelines_{device_.device()};

    std::shared_ptr<Image> transparent_;
    std::shared_ptr<Image> gradientNoise_;
};

struct PreparedCompositeRun {
    RenderDraw draw;
    std::vector<rendering::SurfaceRef> reads;
    /// What each instance covers.
    std::vector<ClipBounds> covered;
    uint32_t unsupportedBatches = 0;
};

/// The blend state of a pipeline that draws in a pass of `passMode`: `primary` for the target, and nothing written to the rest.
void fillColorBlendState(
    VkPipelineColorBlendStateCreateInfo &colorBlend,
    VkPipelineColorBlendAttachmentState (&attachments)[2],
    const VkPipelineColorBlendAttachmentState &primary,
    RenderPassMode passMode,
    OwnReads ownReads
);

PreparedCompositeRun prepareCompositeRun(
    const rendering::CompositeRun &run,
    std::span<const rendering::CompositeBatch> batches,
    VkFormat format,
    CompositePipelines &pipelines,
    DescriptorArena &descriptors,
    UploadArena &uploads,
    uint32_t storageOffsetAlignment
);

} // namespace lightmorph::vulkan
