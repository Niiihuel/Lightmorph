//
//  Created by ktiays on 2026/11/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Vulkan/PathField.h"
#include "Vulkan/Image.h"
#include <algorithm>
#include <cstring>
#include <numeric>
#include <type_traits>

namespace lightmorph::vulkan {

static_assert(std::is_trivially_copyable_v<path::PathSegment>);
static_assert(sizeof(path::PathSegment) == 24, "std430 layout of PathSegment");
static_assert(offsetof(path::PathSegment, b) == 8 && offsetof(path::PathSegment, set) == 16);
static_assert(static_cast<uint32_t>(path::FieldSet::Fill) == 1 && static_cast<uint32_t>(path::FieldSet::Stroke) == 2);

namespace {

constexpr uint32_t kTileSize = 16;

const uint32_t kPathFieldCompSpv[] =
    #include "Shaders/PathField.comp.inc"
    ;

int outputFormatIndex(VkFormat format) {
    switch (format) {
        case VK_FORMAT_B8G8R8A8_UNORM:
            return 0;
        case VK_FORMAT_R16G16B16A16_UNORM:
            return 1;
        case VK_FORMAT_R16G16B16A16_SFLOAT:
            return 2;
        case VK_FORMAT_R8G8B8A8_UNORM:
            return 3;
        default:
            return -1;
    }
}

} // namespace

PathFieldRasterizer::PathFieldRasterizer(Device &device)
    : device_(device),
      shader_(device.device()) {}

PathFieldRasterizer::~PathFieldRasterizer() {
    VkDevice vkDevice = device_.device();
    for (VkPipeline &handle : pipelines_) {
        if (handle != VK_NULL_HANDLE) {
            vkDestroyPipeline(vkDevice, handle, nullptr);
            handle = VK_NULL_HANDLE;
        }
    }
    if (pipelineLayout_ != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(vkDevice, pipelineLayout_, nullptr);
    }
    if (layout_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(vkDevice, layout_, nullptr);
    }
}

bool PathFieldRasterizer::supportsFormat(VkFormat format) {
    return outputFormatIndex(format) >= 0;
}

bool PathFieldRasterizer::ensureInitialized() {
    if (initialized_) {
        return pipelineLayout_ != VK_NULL_HANDLE && shader_.handle() != VK_NULL_HANDLE;
    }
    initialized_ = true;

    if (shader_.create(kPathFieldCompSpv) != VK_SUCCESS) {
        return false;
    }

    VkDescriptorSetLayoutBinding bindings[3]{};
    for (uint32_t index = 0; index < 3; ++index) {
        bindings[index].binding = index;
        bindings[index].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[index].descriptorCount = 1;
        bindings[index].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }

    VkDescriptorSetLayoutCreateInfo setInfo{};
    setInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    setInfo.bindingCount = 3;
    setInfo.pBindings = bindings;
    if (vkCreateDescriptorSetLayout(device_.device(), &setInfo, nullptr, &layout_) != VK_SUCCESS) {
        return false;
    }

    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &layout_;
    return vkCreatePipelineLayout(device_.device(), &layoutInfo, nullptr, &pipelineLayout_) == VK_SUCCESS;
}

VkPipeline PathFieldRasterizer::pipeline(VkFormat format) {
    const int output = outputFormatIndex(format);
    if (output < 0 || !ensureInitialized()) {
        return VK_NULL_HANDLE;
    }
    VkPipeline &slot = pipelines_[static_cast<size_t>(output)];
    if (slot != VK_NULL_HANDLE) {
        return slot;
    }

    const uint32_t formatConstant = static_cast<uint32_t>(output);
    VkSpecializationMapEntry mapEntry{};
    mapEntry.constantID = 0;
    mapEntry.offset = 0;
    mapEntry.size = sizeof(uint32_t);

    VkSpecializationInfo specInfo{};
    specInfo.mapEntryCount = 1;
    specInfo.pMapEntries = &mapEntry;
    specInfo.dataSize = sizeof(uint32_t);
    specInfo.pData = &formatConstant;

    VkComputePipelineCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    createInfo.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    createInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    createInfo.stage.module = shader_.handle();
    createInfo.stage.pName = "main";
    createInfo.stage.pSpecializationInfo = &specInfo;
    createInfo.layout = pipelineLayout_;

    if (vkCreateComputePipelines(device_.device(), device_.pipelineCache(), 1, &createInfo, nullptr, &slot) != VK_SUCCESS) {
        slot = VK_NULL_HANDLE;
    }
    return slot;
}

std::optional<StagingUploads::StagedCopy> PathFieldRasterizer::record(
    FrameEncoder &encoder,
    DescriptorArena &descriptors,
    UploadArena &uploads,
    UploadArena &scratch,
    uint32_t storageOffsetAlignment,
    std::span<const path::PathSegment> segments,
    PathFieldParameters parameters,
    const rendering::SurfaceRef &target,
    uint32_t x,
    uint32_t y
) {
    Image *destination = image(target);
    VkPipeline computePipeline = destination ? pipeline(destination->format()) : VK_NULL_HANDLE;
    if (computePipeline == VK_NULL_HANDLE || parameters.width == 0 || parameters.height == 0) {
        return std::nullopt;
    }

    const int outputIndex = outputFormatIndex(destination->format());
    const uint32_t texelBytes = (outputIndex == 0 || outputIndex == 3) ? 4u : 8u;
    const uint32_t rowAlignment = std::lcm(
        texelBytes,
        std::max<uint32_t>(256u, device_.capabilities().optimalBufferCopyRowPitchAlignment)
    );
    const uint32_t rowBytes = (parameters.width * texelBytes + rowAlignment - 1) / rowAlignment * rowAlignment;
    parameters.rowTexels = rowBytes / texelBytes;
    parameters.segmentCount = static_cast<uint32_t>(segments.size());

    const BufferAllocation parameterData = uploads.allocate(&parameters, sizeof(PathFieldParameters), storageOffsetAlignment);
    const size_t segmentBytes = std::max<size_t>(segments.size(), 1) * sizeof(path::PathSegment);
    const BufferAllocation segmentData = uploads.allocate(segmentBytes, storageOffsetAlignment);
    const size_t scratchAlignment = std::max<size_t>(
        storageOffsetAlignment,
        std::max<size_t>(texelBytes, device_.capabilities().optimalBufferCopyOffsetAlignment)
    );
    const BufferAllocation rows = scratch.allocate(
        static_cast<size_t>(rowBytes) * parameters.height,
        scratchAlignment
    );
    if (!parameterData || !segmentData || !rows) {
        return std::nullopt;
    }
    std::memset(segmentData.mapped, 0, segmentBytes);
    if (!segments.empty()) {
        std::memcpy(segmentData.mapped, segments.data(), segments.size() * sizeof(path::PathSegment));
    }

    const VkDescriptorSet set = descriptors.allocate(layout_, {
        DescriptorBinding::storageBuffer(0, parameterData),
        DescriptorBinding::storageBuffer(1, segmentData),
        DescriptorBinding::storageBuffer(2, rows),
    });
    if (set == VK_NULL_HANDLE) {
        return std::nullopt;
    }

    const uint32_t groupsX = (parameters.width + kTileSize - 1) / kTileSize;
    const uint32_t groupsY = (parameters.height + kTileSize - 1) / kTileSize;
    VkPipelineLayout pipeLayout = pipelineLayout_;
    encoder.addComputeDispatch({}, {}, [computePipeline, pipeLayout, set, groupsX, groupsY](VkCommandBuffer cmd, AuditRecord *) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computePipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeLayout, 0, 1, &set, 0, nullptr);
        vkCmdDispatch(cmd, groupsX, groupsY, 1);
    });

    StagingUploads::StagedCopy copy;
    copy.buffer = rows;
    copy.destination = target;
    copy.destinationX = x;
    copy.destinationY = y;
    copy.width = parameters.width;
    copy.height = parameters.height;
    copy.rowTexels = parameters.rowTexels;
    copy.computed = true;
    return copy;
}

} // namespace lightmorph::vulkan
