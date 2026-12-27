//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#include "Vulkan/VideoFramePass.h"
#include "Vulkan/Image.h"
#include "Vulkan/PixelFormat.h"
#include "Vulkan/VideoDecoding.h"
#include <algorithm>

#if defined(__ANDROID__)
#include <android/hardware_buffer.h>
#include <vulkan/vulkan_android.h>
#endif

namespace lightmorph::vulkan {

namespace {

const uint32_t kVideoFrameVertSpv[] =
    #include "Shaders/Mipmap.vert.inc"
    ;

const uint32_t kVideoFrameFragSpv[] =
    #include "Shaders/VideoFrame.frag.inc"
    ;

constexpr uint32_t kTextureCount = 3;
constexpr VkImageUsageFlags kCopyUsage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;

void destroyConversion(VkDevice device, VkSamplerYcbcrConversion conversion) {
    const auto destroy = reinterpret_cast<PFN_vkDestroySamplerYcbcrConversion>(
        vkGetDeviceProcAddr(device, "vkDestroySamplerYcbcrConversion")
    );
    if (destroy) {
        destroy(device, conversion, nullptr);
    }
}

} // namespace

struct VideoConversion {
    explicit VideoConversion(VkDevice device) : device(device) {}

    ~VideoConversion() {
        for (const auto &[format, pipeline] : pipelines) {
            vkDestroyPipeline(device, pipeline, nullptr);
        }
        vkDestroyPipelineLayout(device, layout, nullptr);
        vkDestroyDescriptorSetLayout(device, setLayout, nullptr);
        if (conversion != VK_NULL_HANDLE) {
            vkDestroySampler(device, sampler, nullptr);
            destroyConversion(device, conversion);
        }
    }

    VideoConversion(const VideoConversion &) = delete;
    VideoConversion &operator=(const VideoConversion &) = delete;

    VkDevice device;
    VkSamplerYcbcrConversion conversion = VK_NULL_HANDLE;
    /// Its own when it has a conversion.
    VkSampler sampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    mutable std::unordered_map<uint32_t, VkPipeline> pipelines;
};

VideoFramePass::VideoFramePass(Device &device, FrameEncoder &encoder)
    : device_(device),
      encoder_(encoder),
      vertex_(device.device()),
      fragment_(device.device()) {}

VideoFramePass::~VideoFramePass() = default;

std::shared_ptr<Image> VideoFramePass::texture(
    uint32_t width, uint32_t height, VkFormat format, VkImageUsageFlags usage, FrameMetrics *metrics
) {
    auto found = std::find_if(textures_.begin(), textures_.end(), [&](const Texture &texture) {
        const Image &image = *texture.image;
        return texture.image.use_count() == 1 && image.width() == width && image.height() == height &&
            image.format() == format && image.usage() == usage;
    });
    if (found == textures_.end()) {
        Image::Descriptor descriptor;
        descriptor.width = width;
        descriptor.height = height;
        descriptor.format = format;
        descriptor.usage = usage;
        auto created = Image::create(device_, descriptor);
        if (!created) {
            return nullptr;
        }
        if (metrics) {
            ++metrics->textureAllocations;
        }
        textures_.push_back({std::move(created)});
        found = std::prev(textures_.end());
    }
    found->lastFrame = frame_;
    return found->image;
}

void VideoFramePass::endFrame() {
    constexpr uint64_t idleFrames = 8;
    ++frame_;
    std::erase_if(textures_, [&](Texture &texture) {
        if (texture.image.use_count() > 1) {
            texture.lastFrame = frame_;
        }
        return frame_ - texture.lastFrame > idleFrames;
    });
}

uint64_t VideoFramePass::bytes() const {
    uint64_t total = 0;
    for (const Texture &texture : textures_) {
        total += texture.image->allocatedBytes();
    }
    return total;
}

bool VideoFramePass::copyPlanes(VideoPicture &picture, const VideoFrame &frame, ContentContext &context) {
    std::vector<StagingUploads::StagedCopy> copies;
    std::vector<rendering::SurfaceRef> planes;
    for (size_t index = 0; index < frame.planeCount; ++index) {
        const VideoPlane &plane = frame.planes[index];
        const auto surface = context.surfaces.surface(
            texture(plane.width, plane.height, videoPlaneFormat(plane), kCopyUsage, context.frameMetrics)
        );
        auto staged = context.staging.stage(
            plane.pixels,
            plane.width,
            plane.height,
            uint32_t(plane.components) * plane.bytesPerComponent,
            surface,
            0,
            0,
            0,
            plane.bytesPerRow
        );
        if (!staged) {
            return false;
        }
        copies.push_back(std::move(*staged));
        planes.push_back(surface);
    }
    if (!StagingUploads::recordCopies(encoder_, std::move(copies))) {
        return false;
    }
    picture.planes = std::move(planes);
    return true;
}

bool VideoFramePass::copyDecoded(VideoPicture &picture, const VideoFrame &frame, ContentContext &context) {
    std::vector<std::shared_ptr<Image>> textures;
    std::vector<rendering::SurfaceRef> planes;
    for (size_t index = 0; index < frame.planeCount; ++index) {
        const VideoPlane &plane = frame.planes[index];
        textures.push_back(
            texture(plane.width, plane.height, videoPlaneFormat(plane), kCopyUsage, context.frameMetrics)
        );
        if (!textures.back()) {
            return false;
        }
        planes.push_back(context.surfaces.surface(textures.back()));
    }
    bool copied = false;
    static_cast<const DecodedPicture *>(frame.native)->access([&](DecodedPicture::State &state) {
        Device::SubmissionOptions options;
        options.waitSemaphore = options.signalSemaphore = state.semaphore;
        options.waitStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        options.waitValue = state.value;
        options.signalValue = state.value + 1;
        copied = device_.submitAhead(
            [&](VkCommandBuffer cmd) {
                VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
                barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
                barrier.oldLayout = state.layout;
                barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
                barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                barrier.image = state.image;
                barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
                vkCmdPipelineBarrier(
                    cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                    &barrier
                );
                for (size_t index = 0; index < textures.size(); ++index) {
                    Image &target = *textures[index];
                    FrameEncoder::transitionImageLevels(
                        cmd, target, 0, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT,
                        VK_ACCESS_TRANSFER_WRITE_BIT, false
                    );
                    VkImageCopy region{};
                    region.srcSubresource = {VkImageAspectFlags(VK_IMAGE_ASPECT_PLANE_0_BIT) << index, 0, 0, 1};
                    region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                    region.extent = {target.width(), target.height(), 1};
                    vkCmdCopyImage(
                        cmd, state.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, target.image(),
                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region
                    );
                    FrameEncoder::transitionImageLevels(
                        cmd, target, 0, 1, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT, true
                    );
                }
            },
            options
        );
        if (copied) {
            state.layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            state.value = options.signalValue;
        }
    });
    if (copied) {
        picture.planes = std::move(planes);
    }
    return copied;
}

rendering::SurfaceRef VideoFramePass::draw(
    VideoPicture &picture,
    const VideoFrame &frame,
    uint32_t &width,
    uint32_t &height,
    DescriptorArena &descriptors,
    ContentContext &context
) {
    const VideoFrameDraw draw = videoFrameDraw(frame, width, height);
    if (picture.drawn && picture.width == width && picture.height == height) {
        return picture.drawn;
    }
    if (picture.planes.empty() &&
        !(frame.native ? copyDecoded(picture, frame, context) : copyPlanes(picture, frame, context))) {
        return nullptr;
    }
    const DeviceCapabilities &capabilities = device_.capabilities();
    const bool deep = frame.planeCount > 0 && frame.planes[0].bytesPerComponent > 1;
    VkFormat format = deep ? imageFormat(PixelFormat::RGB10A2Unorm, capabilities) : VK_FORMAT_UNDEFINED;
    if (format == VK_FORMAT_UNDEFINED) {
        format = imageFormat(PixelFormat::BGRA8Unorm, capabilities);
    }
    const VkImageUsageFlags usage =
        imageUsageFlags(TextureUsage::ShaderRead | TextureUsage::RenderTarget, format, capabilities);
    const auto target = usage
        ? context.surfaces.surface(texture(width, height, format, usage, context.frameMetrics))
        : nullptr;
    if (!target || !record(target, width, height, picture, draw, descriptors)) {
        return nullptr;
    }
    picture.drawn = target;
    picture.width = width;
    picture.height = height;
    return target;
}

std::optional<VideoPicture>
VideoFramePass::open(const VideoFrame &frame, std::shared_ptr<const void> keep, SurfaceTable &surfaces) {
    VideoPicture result;
    if (frame.native) {
        #if defined(__ANDROID__)
        auto *buffer = static_cast<AHardwareBuffer *>(frame.native);
        VkAndroidHardwareBufferFormatPropertiesANDROID format{
            VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_FORMAT_PROPERTIES_ANDROID
        };
        VkAndroidHardwareBufferPropertiesANDROID properties{
            VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID
        };
        properties.pNext = &format;
        const auto describe = reinterpret_cast<PFN_vkGetAndroidHardwareBufferPropertiesANDROID>(
            vkGetDeviceProcAddr(device_.device(), "vkGetAndroidHardwareBufferPropertiesANDROID")
        );
        if (!device_.capabilities().importsHardwareBuffers || !describe ||
            describe(device_.device(), buffer, &properties) != VK_SUCCESS || format.externalFormat == 0 ||
            !(format.formatFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT)) {
            return std::nullopt;
        }
        // The same format can come with other colors from another video.
        const uint64_t key = format.externalFormat * 1099511628211u ^
            (uint64_t(format.suggestedYcbcrModel) << 4 | uint64_t(format.suggestedYcbcrRange) << 2 |
             uint64_t(format.suggestedXChromaOffset) << 1 | uint64_t(format.suggestedYChromaOffset));
        auto &conversion = conversions_[key];
        if (!conversion) {
            const VkFilter filter =
                format.formatFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_YCBCR_CONVERSION_LINEAR_FILTER_BIT
                    ? VK_FILTER_LINEAR
                    : VK_FILTER_NEAREST;
            VkExternalFormatANDROID external{VK_STRUCTURE_TYPE_EXTERNAL_FORMAT_ANDROID};
            external.externalFormat = format.externalFormat;
            VkSamplerYcbcrConversionCreateInfo info{VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_CREATE_INFO};
            info.pNext = &external;
            info.ycbcrModel = format.suggestedYcbcrModel;
            info.ycbcrRange = format.suggestedYcbcrRange;
            info.components = format.samplerYcbcrConversionComponents;
            info.xChromaOffset = format.suggestedXChromaOffset;
            info.yChromaOffset = format.suggestedYChromaOffset;
            info.chromaFilter = filter;
            // The library of Android 8 has no 1.1.
            const auto create = reinterpret_cast<PFN_vkCreateSamplerYcbcrConversion>(
                vkGetDeviceProcAddr(device_.device(), "vkCreateSamplerYcbcrConversion")
            );
            VkSamplerYcbcrConversion made = VK_NULL_HANDLE;
            if (!create || create(device_.device(), &info, nullptr, &made) != VK_SUCCESS) {
                return std::nullopt;
            }
            VkSamplerYcbcrConversionInfo use{VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_INFO};
            use.conversion = made;
            VkSamplerCreateInfo samplerInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
            samplerInfo.pNext = &use;
            samplerInfo.minFilter = samplerInfo.magFilter = filter;
            samplerInfo.addressModeU = samplerInfo.addressModeV = samplerInfo.addressModeW =
                VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            VkSampler sampler = VK_NULL_HANDLE;
            if (vkCreateSampler(device_.device(), &samplerInfo, nullptr, &sampler) != VK_SUCCESS) {
                destroyConversion(device_.device(), made);
                return std::nullopt;
            }
            conversion = makeConversion(sampler);
            if (!conversion) {
                vkDestroySampler(device_.device(), sampler, nullptr);
                destroyConversion(device_.device(), made);
                return std::nullopt;
            }
            conversion->conversion = made;
        }
        const auto image = Image::importHardwareBuffer(
            device_, buffer, properties, format.externalFormat, conversion->conversion, std::move(keep)
        );
        if (!image) {
            return std::nullopt;
        }
        result.conversion = conversion;
        result.planes.push_back(surfaces.surface(image));
        return result;
        #else
        // Another device's stays where it is.
        if (static_cast<const DecodedPicture *>(frame.native)->device() != device_.device()) {
            return std::nullopt;
        }
        #endif
    }
    if (frame.planeCount < 2 || frame.planeCount > kTextureCount) {
        return std::nullopt;
    }
    if (!planes_) {
        planes_ = makeConversion(VK_NULL_HANDLE);
    }
    if (!planes_) {
        return std::nullopt;
    }
    for (size_t index = 0; index < frame.planeCount; ++index) {
        const VideoPlane &plane = frame.planes[index];
        if (plane.pixels || frame.native) {
            const VkFormat format = videoPlaneFormat(plane);
            if (!device_.capabilities().supportsFormat(format, kCopyUsage) ||
                !device_.capabilities().supportsLinearFiltering(format)) {
                return std::nullopt;
            }
            continue;
        }
        const auto image = Image::importBuffer(device_, plane, keep);
        if (!image) {
            return std::nullopt;
        }
        result.planes.push_back(surfaces.surface(image));
    }
    result.conversion = planes_;
    return result;
}

std::shared_ptr<VideoConversion> VideoFramePass::makeConversion(VkSampler sampler) {
    if (vertex_.handle() == VK_NULL_HANDLE &&
        (vertex_.create(kVideoFrameVertSpv) != VK_SUCCESS || fragment_.create(kVideoFrameFragSpv) != VK_SUCCESS)) {
        return nullptr;
    }
    auto result = std::make_shared<VideoConversion>(device_.device());
    std::array<VkDescriptorSetLayoutBinding, kTextureCount> bindings{};
    const std::array<VkSampler, kTextureCount> samplers{sampler, sampler, sampler};
    for (uint32_t index = 0; index < kTextureCount; ++index) {
        bindings[index].binding = index;
        bindings[index].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        bindings[index].descriptorCount = 1;
        bindings[index].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        bindings[index].pImmutableSamplers = sampler != VK_NULL_HANDLE ? &samplers[index] : nullptr;
    }
    VkDescriptorSetLayoutCreateInfo setInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    setInfo.bindingCount = kTextureCount;
    setInfo.pBindings = bindings.data();
    if (vkCreateDescriptorSetLayout(device_.device(), &setInfo, nullptr, &result->setLayout) != VK_SUCCESS) {
        return nullptr;
    }
    VkPushConstantRange range{};
    range.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    range.size = sizeof(VideoFrameDraw);
    VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &result->setLayout;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &range;
    if (vkCreatePipelineLayout(device_.device(), &layoutInfo, nullptr, &result->layout) != VK_SUCCESS) {
        return nullptr;
    }
    result->sampler = sampler != VK_NULL_HANDLE
        ? sampler
        : device_.sampler(VK_FILTER_LINEAR, VK_FILTER_LINEAR, VK_SAMPLER_MIPMAP_MODE_NEAREST, true);
    return result;
}

VkPipeline VideoFramePass::pipeline(const VideoConversion &conversion, VkFormat format) {
    const auto found = conversion.pipelines.find(static_cast<uint32_t>(format));
    if (found != conversion.pipelines.end()) {
        return found->second;
    }
    const VkRenderPass renderPass = encoder_.compatibleRenderPass(format);
    if (renderPass == VK_NULL_HANDLE) {
        return VK_NULL_HANDLE;
    }
    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertex_.handle();
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragment_.handle();
    stages[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo vertexInput{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rasterization{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rasterization.polygonMode = VK_POLYGON_MODE_FILL;
    rasterization.cullMode = VK_CULL_MODE_NONE;
    rasterization.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState attachment{};
    attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
        VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount = 1;
    blend.pAttachments = &attachment;
    const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamicStates;
    VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    info.stageCount = 2;
    info.pStages = stages;
    info.pVertexInputState = &vertexInput;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &rasterization;
    info.pMultisampleState = &multisample;
    info.pColorBlendState = &blend;
    info.pDynamicState = &dynamic;
    info.layout = conversion.layout;
    info.renderPass = renderPass;
    VkPipeline created = VK_NULL_HANDLE;
    if (vkCreateGraphicsPipelines(device_.device(), device_.pipelineCache(), 1, &info, nullptr, &created) !=
        VK_SUCCESS) {
        return VK_NULL_HANDLE;
    }
    conversion.pipelines.emplace(static_cast<uint32_t>(format), created);
    return created;
}

bool VideoFramePass::record(
    const rendering::SurfaceRef &target,
    uint32_t width,
    uint32_t height,
    const VideoPicture &picture,
    const VideoFrameDraw &draw,
    DescriptorArena &descriptors
) {
    const Image *output = image(target);
    if (!output || picture.planes.empty() || !picture.conversion) {
        return false;
    }
    const VideoConversion &conversion = *picture.conversion;
    const VkPipeline pass = pipeline(conversion, output->format());
    std::array<VkImageView, kTextureCount> views{};
    for (uint32_t index = 0; index < kTextureCount; ++index) {
        // A frame of fewer planes reads none of the others.
        const Image *plane = image(picture.planes[index < picture.planes.size() ? index : 0]);
        if (!plane) {
            return false;
        }
        views[index] = plane->view();
    }
    const VkDescriptorSet set = pass != VK_NULL_HANDLE
        ? descriptors.allocate(conversion.setLayout, {
              DescriptorBinding::combinedImageSampler(0, views[0], conversion.sampler),
              DescriptorBinding::combinedImageSampler(1, views[1], conversion.sampler),
              DescriptorBinding::combinedImageSampler(2, views[2], conversion.sampler),
          })
        : VK_NULL_HANDLE;
    if (set == VK_NULL_HANDLE) {
        return false;
    }
    const size_t operation = encoder_.beginDraw(
        {target, rendering::LoadAction::dontCare, rendering::StoreAction::store, {0, 0, 0, 0}, width, height}
    );
    encoder_.addDraw(
        operation,
        std::span<const rendering::SurfaceRef>(picture.planes),
        [pass, set, draw, width, height, picture](VkCommandBuffer cmd, const DrawTarget &, AuditRecord *audit) {
            if (audit) {
                for (const auto &plane : picture.planes) {
                    audit->reads.push_back(image(plane)->root());
                }
            }
            const VkPipelineLayout layout = picture.conversion->layout;
            const VkViewport viewport{0.0f, 0.0f, float(width), float(height), 0.0f, 1.0f};
            const VkRect2D scissor{{0, 0}, {width, height}};
            vkCmdSetViewport(cmd, 0, 1, &viewport);
            vkCmdSetScissor(cmd, 0, 1, &scissor);
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pass);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, 0, nullptr);
            vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof draw, &draw);
            vkCmdDraw(cmd, 3, 1, 0, 0);
        }
    );
    encoder_.endDraw(operation);
    return true;
}

} // namespace lightmorph::vulkan
