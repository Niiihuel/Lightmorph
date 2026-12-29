//
//  Created by ktiays on 2026/11/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Vulkan/Image.h"
#include "Vulkan/PixelFormat.h"
#include "Diagnostics/Diagnostics.h"
#include "Scene/VideoFrame.h"
#include <algorithm>
#include <bit>
#if defined(__ANDROID__)
#include <android/hardware_buffer.h>
#elif defined(__linux__)
#include <fcntl.h>
#include <unistd.h>
#endif

namespace lightmorph::vulkan {

namespace {

constexpr const char *kCategory = "VulkanImage";

VkImageView createView(
    VkDevice device,
    VkImage image,
    VkFormat format,
    uint32_t baseLevel,
    uint32_t levelCount,
    const void *next = nullptr
) {
    VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    viewInfo.pNext = next;
    viewInfo.image = image;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = format;
    viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    viewInfo.subresourceRange.baseMipLevel = baseLevel;
    viewInfo.subresourceRange.levelCount = levelCount;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount = 1;
    VkImageView view = VK_NULL_HANDLE;
    if (vkCreateImageView(device, &viewInfo, nullptr, &view) != VK_SUCCESS) {
        return VK_NULL_HANDLE;
    }
    return view;
}

} // namespace

Image::Image(Device &device, const Descriptor &descriptor)
    : device_(&device),
      descriptor_(descriptor),
      root_(this) {}

std::shared_ptr<Image> Image::create(Device &device, const Descriptor &descriptor) {
    if (descriptor.width == 0 || descriptor.height == 0 || descriptor.mipLevelCount == 0 ||
        descriptor.format == VK_FORMAT_UNDEFINED || descriptor.usage == 0 ||
        descriptor.width > device.capabilities().maxTextureDimension2D ||
        descriptor.height > device.capabilities().maxTextureDimension2D ||
        !device.capabilities().supportsFormat(descriptor.format, descriptor.usage)) {
        return nullptr;
    }

    VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    if (descriptor.aliasable && !descriptor.lazilyAllocated) {
        imageInfo.flags = VK_IMAGE_CREATE_ALIAS_BIT;
    }
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.format = descriptor.format;
    imageInfo.extent = {descriptor.width, descriptor.height, 1};
    imageInfo.mipLevels = descriptor.mipLevelCount;
    imageInfo.arrayLayers = 1;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = descriptor.usage;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    #if defined( VK_EXT_image_compression_control )
    VkImageCompressionControlEXT compression{VK_STRUCTURE_TYPE_IMAGE_COMPRESSION_CONTROL_EXT};
    compression.flags = VK_IMAGE_COMPRESSION_DISABLED_EXT;
    if (descriptor.uncompressed) {
        imageInfo.pNext = &compression;
    }
    #endif

    VkImage vkImage = VK_NULL_HANDLE;
    if (vkCreateImage(device.device(), &imageInfo, nullptr, &vkImage) != VK_SUCCESS) {
        LIGHTMORPH_REPORT_ERROR(kCategory, "vkCreateImage failed");
        return nullptr;
    }

    VkMemoryRequirements requirements{};
    vkGetImageMemoryRequirements(device.device(), vkImage, &requirements);

    ImageMemoryAllocation memoryAllocation{};
    const VkMemoryPropertyFlags preferredFlags = descriptor.lazilyAllocated
        ? VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT
        : 0;
    const uint64_t currentEpoch = descriptor.aliasable ? device.currentAllocationEpoch() : 0;
    const auto allocate = [&](VkMemoryPropertyFlags requiredFlags) {
        return device.imageMemory().allocate(
            requirements,
            requiredFlags,
            preferredFlags,
            descriptor.lazilyAllocated,
            memoryAllocation,
            currentEpoch,
            descriptor.aliasable
        );
    };
    VkResult allocated = allocate(VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (allocated == VK_ERROR_OUT_OF_DEVICE_MEMORY) {
        device.releaseUnusedMemory();
        allocated = allocate(VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    }
    if (allocated == VK_ERROR_OUT_OF_DEVICE_MEMORY) {
        // A card with memory of its own reaches the system's too, slowly.
        // shortcut: the image stays there until it is freed, move it back if a card is seen to live close to its limit
        allocated = allocate(0);
    }
    if (allocated != VK_SUCCESS) {
        device.noteFailedAllocation();
        vkDestroyImage(device.device(), vkImage, nullptr);
        LIGHTMORPH_REPORT_ERROR(kCategory, "image memory allocation failed for VkImage");
        return nullptr;
    }

    if (vkBindImageMemory(device.device(), vkImage, memoryAllocation.memory, memoryAllocation.offset) != VK_SUCCESS) {
        device.imageMemory().free(memoryAllocation);
        vkDestroyImage(device.device(), vkImage, nullptr);
        LIGHTMORPH_REPORT_ERROR(kCategory, "vkBindImageMemory failed");
        return nullptr;
    }

    constexpr VkImageUsageFlags kViewCompatibleUsage =
        VK_IMAGE_USAGE_SAMPLED_BIT |
        VK_IMAGE_USAGE_STORAGE_BIT |
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
        VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
        VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT |
        VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT;

    VkImageView fullView = VK_NULL_HANDLE;
    std::vector<VkImageView> mipViews;
    if ((descriptor.usage & kViewCompatibleUsage) != 0) {
        fullView = createView(device.device(), vkImage, descriptor.format, 0, descriptor.mipLevelCount);
        if (fullView == VK_NULL_HANDLE) {
            device.imageMemory().free(memoryAllocation);
            vkDestroyImage(device.device(), vkImage, nullptr);
            LIGHTMORPH_REPORT_ERROR(kCategory, "vkCreateImageView failed");
            return nullptr;
        }

        if (descriptor.mipLevelCount > 1) {
            mipViews.reserve(descriptor.mipLevelCount);
            for (uint32_t level = 0; level < descriptor.mipLevelCount; ++level) {
                VkImageView levelView = createView(device.device(), vkImage, descriptor.format, level, 1);
                if (levelView == VK_NULL_HANDLE) {
                    for (VkImageView created : mipViews) {
                        vkDestroyImageView(device.device(), created, nullptr);
                    }
                    vkDestroyImageView(device.device(), fullView, nullptr);
                    device.imageMemory().free(memoryAllocation);
                    vkDestroyImage(device.device(), vkImage, nullptr);
                    LIGHTMORPH_REPORT_ERROR(kCategory, "vkCreateImageView failed for mip level");
                    return nullptr;
                }
                mipViews.push_back(levelView);
            }
        } else {
            mipViews.push_back(fullView);
        }
    }

    std::shared_ptr<Image> result(new Image(device, descriptor));
    result->image_ = vkImage;
    result->memoryAllocation_ = memoryAllocation;
    result->view_ = fullView;
    result->mipViews_ = std::move(mipViews);
    // When this range was reclaimed from an earlier in-flight submission on the same queue, force an
    // aliasing barrier from prior graphics/compute/transfer writes before the image's first access.
    const MipState initialState = memoryAllocation.aliasedFromInFlight
        ? MipState{
              VK_IMAGE_LAYOUT_UNDEFINED,
              VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                  VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                  VK_PIPELINE_STAGE_TRANSFER_BIT,
              VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                  VK_ACCESS_SHADER_WRITE_BIT |
                  VK_ACCESS_TRANSFER_WRITE_BIT,
              VK_QUEUE_FAMILY_IGNORED,
          }
        : MipState{};
    result->mipStates_.assign(descriptor.mipLevelCount, initialState);
    result->allocatedBytes_ = requirements.size;
    result->ownsImage_ = true;
    result->ownsView_ = fullView != VK_NULL_HANDLE;
    return result;
}

std::shared_ptr<Image> Image::wrapExternal(
    Device &device,
    VkImage image,
    VkImageView view,
    const Descriptor &descriptor,
    VkImageLayout initialLayout
) {
    if (image == VK_NULL_HANDLE || view == VK_NULL_HANDLE || descriptor.width == 0 || descriptor.height == 0) {
        return nullptr;
    }
    std::shared_ptr<Image> result(new Image(device, descriptor));
    result->image_ = image;
    result->view_ = view;
    result->mipViews_.push_back(view);
    MipState state;
    state.layout = initialLayout;
    result->mipStates_.assign(std::max<uint32_t>(1u, descriptor.mipLevelCount), state);
    return result;
}

#if defined(__linux__) && !defined(__ANDROID__)
std::shared_ptr<Image>
Image::importBuffer(Device &device, const VideoPlane &plane, std::shared_ptr<const void> keep) {
    Descriptor descriptor;
    descriptor.width = plane.width;
    descriptor.height = plane.height;
    descriptor.format = videoPlaneFormat(plane);
    descriptor.usage = VK_IMAGE_USAGE_SAMPLED_BIT;
    if (!device.capabilities().importsDMABuffers || plane.buffer < 0 || descriptor.format == VK_FORMAT_UNDEFINED) {
        return nullptr;
    }

    // What the driver can make of the layout, before asking it for the image.
    VkPhysicalDeviceImageDrmFormatModifierInfoEXT modifierInfo{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_DRM_FORMAT_MODIFIER_INFO_EXT
    };
    modifierInfo.drmFormatModifier = plane.modifier;
    modifierInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkPhysicalDeviceExternalImageFormatInfo externalInfo{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO
    };
    externalInfo.pNext = &modifierInfo;
    externalInfo.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
    VkPhysicalDeviceImageFormatInfo2 formatInfo{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2};
    formatInfo.pNext = &externalInfo;
    formatInfo.format = descriptor.format;
    formatInfo.type = VK_IMAGE_TYPE_2D;
    formatInfo.tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;
    formatInfo.usage = descriptor.usage;
    VkExternalImageFormatProperties externalProperties{VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES};
    VkImageFormatProperties2 formatProperties{VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2};
    formatProperties.pNext = &externalProperties;
    if (vkGetPhysicalDeviceImageFormatProperties2(device.physicalDevice(), &formatInfo, &formatProperties) !=
            VK_SUCCESS ||
        !(externalProperties.externalMemoryProperties.externalMemoryFeatures &
          VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT) ||
        formatProperties.imageFormatProperties.maxExtent.width < plane.width ||
        formatProperties.imageFormatProperties.maxExtent.height < plane.height) {
        return nullptr;
    }

    VkSubresourceLayout layout{};
    layout.offset = plane.offset;
    layout.rowPitch = plane.bytesPerRow;
    VkImageDrmFormatModifierExplicitCreateInfoEXT layoutInfo{
        VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_EXPLICIT_CREATE_INFO_EXT
    };
    layoutInfo.drmFormatModifier = plane.modifier;
    layoutInfo.drmFormatModifierPlaneCount = 1;
    layoutInfo.pPlaneLayouts = &layout;
    VkExternalMemoryImageCreateInfo external{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
    external.pNext = &layoutInfo;
    external.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
    VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    imageInfo.pNext = &external;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.format = descriptor.format;
    imageInfo.extent = {plane.width, plane.height, 1};
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = 1;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;
    imageInfo.usage = descriptor.usage;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    // Its destructor puts back whatever of it was made.
    std::shared_ptr<Image> result(new Image(device, descriptor));
    if (vkCreateImage(device.device(), &imageInfo, nullptr, &result->image_) != VK_SUCCESS) {
        return nullptr;
    }
    result->ownsImage_ = true;

    const auto fileProperties = reinterpret_cast<PFN_vkGetMemoryFdPropertiesKHR>(
        vkGetDeviceProcAddr(device.device(), "vkGetMemoryFdPropertiesKHR")
    );
    VkMemoryFdPropertiesKHR file{VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR};
    VkMemoryRequirements requirements{};
    vkGetImageMemoryRequirements(device.device(), result->image_, &requirements);
    if (!fileProperties ||
        fileProperties(device.device(), VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT, plane.buffer, &file) !=
            VK_SUCCESS) {
        return nullptr;
    }
    const uint32_t types = requirements.memoryTypeBits & file.memoryTypeBits;
    if (types == 0) {
        return nullptr;
    }
    // The whole buffer: NVIDIA's driver tells the size of the plane without what comes before it, and memory of
    // that size leaves its end out, which the GPU then faults on.
    const off_t bufferSize = lseek(plane.buffer, 0, SEEK_END);
    if (bufferSize <= 0 || static_cast<VkDeviceSize>(bufferSize) < requirements.size ||
        static_cast<VkDeviceSize>(bufferSize) <= plane.offset) {
        return nullptr;
    }
    // Vulkan takes the file it is given, and the frame needs its own.
    const int copy = fcntl(plane.buffer, F_DUPFD_CLOEXEC, 0);
    if (copy < 0) {
        return nullptr;
    }
    VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
    dedicated.image = result->image_;
    VkImportMemoryFdInfoKHR importInfo{VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR};
    importInfo.pNext = &dedicated;
    importInfo.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
    importInfo.fd = copy;
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocation.pNext = &importInfo;
    allocation.allocationSize = static_cast<VkDeviceSize>(bufferSize);
    allocation.memoryTypeIndex = static_cast<uint32_t>(std::countr_zero(types));
    if (vkAllocateMemory(device.device(), &allocation, nullptr, &result->importedMemory_) != VK_SUCCESS) {
        close(copy);
        return nullptr;
    }
    if (vkBindImageMemory(device.device(), result->image_, result->importedMemory_, 0) != VK_SUCCESS) {
        return nullptr;
    }
    result->view_ = createView(device.device(), result->image_, descriptor.format, 0, 1);
    if (result->view_ == VK_NULL_HANDLE) {
        return nullptr;
    }
    result->ownsView_ = true;
    result->mipViews_.push_back(result->view_);
    MipState state;
    state.layout = VK_IMAGE_LAYOUT_GENERAL;
    state.owner = VK_QUEUE_FAMILY_FOREIGN_EXT;
    result->mipStates_.push_back(state);
    result->imported_ = std::move(keep);
    return result;
}
#else
std::shared_ptr<Image> Image::importBuffer(Device &, const VideoPlane &, std::shared_ptr<const void>) {
    return nullptr;
}
#endif

#if defined(__ANDROID__)
std::shared_ptr<Image> Image::importHardwareBuffer(
    Device &device,
    AHardwareBuffer *buffer,
    const VkAndroidHardwareBufferPropertiesANDROID &properties,
    uint64_t externalFormat,
    VkSamplerYcbcrConversion conversion,
    std::shared_ptr<const void> keep
) {
    AHardwareBuffer_Desc size{};
    AHardwareBuffer_describe(buffer, &size);
    if (properties.memoryTypeBits == 0 || size.layers != 1) {
        return nullptr;
    }
    Descriptor descriptor;
    descriptor.width = size.width;
    descriptor.height = size.height;
    descriptor.format = VK_FORMAT_UNDEFINED;
    descriptor.usage = VK_IMAGE_USAGE_SAMPLED_BIT;

    VkExternalFormatANDROID format{VK_STRUCTURE_TYPE_EXTERNAL_FORMAT_ANDROID};
    format.externalFormat = externalFormat;
    VkExternalMemoryImageCreateInfo external{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
    external.pNext = &format;
    external.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID;
    VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    imageInfo.pNext = &external;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.format = VK_FORMAT_UNDEFINED;
    imageInfo.extent = {size.width, size.height, 1};
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = 1;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = descriptor.usage;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    // Its destructor puts back whatever of it was made.
    std::shared_ptr<Image> result(new Image(device, descriptor));
    if (vkCreateImage(device.device(), &imageInfo, nullptr, &result->image_) != VK_SUCCESS) {
        return nullptr;
    }
    result->ownsImage_ = true;
    VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
    dedicated.image = result->image_;
    VkImportAndroidHardwareBufferInfoANDROID importInfo{VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID};
    importInfo.pNext = &dedicated;
    importInfo.buffer = buffer;
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocation.pNext = &importInfo;
    allocation.allocationSize = properties.allocationSize;
    allocation.memoryTypeIndex = static_cast<uint32_t>(std::countr_zero(properties.memoryTypeBits));
    if (vkAllocateMemory(device.device(), &allocation, nullptr, &result->importedMemory_) != VK_SUCCESS ||
        vkBindImageMemory(device.device(), result->image_, result->importedMemory_, 0) != VK_SUCCESS) {
        return nullptr;
    }
    VkSamplerYcbcrConversionInfo use{VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_INFO};
    use.conversion = conversion;
    result->view_ = createView(device.device(), result->image_, VK_FORMAT_UNDEFINED, 0, 1, &use);
    if (result->view_ == VK_NULL_HANDLE) {
        return nullptr;
    }
    result->ownsView_ = true;
    result->mipViews_.push_back(result->view_);
    MipState state;
    state.layout = VK_IMAGE_LAYOUT_GENERAL;
    state.owner = VK_QUEUE_FAMILY_FOREIGN_EXT;
    result->mipStates_.push_back(state);
    result->imported_ = std::move(keep);
    return result;
}
#endif

std::shared_ptr<Image> Image::leadingLevels(const std::shared_ptr<Image> &source, uint32_t mipLevelCount) {
    if (!source || mipLevelCount == 0 || mipLevelCount > source->mipLevelCount()) {
        return nullptr;
    }
    if (mipLevelCount == source->mipLevelCount()) {
        return source;
    }
    Image *root = source->root_;
    if (root->leadingLevelViews_.size() <= mipLevelCount) {
        root->leadingLevelViews_.resize(mipLevelCount + 1, VK_NULL_HANDLE);
    }
    VkImageView subsetView = root->leadingLevelViews_[mipLevelCount];
    if (subsetView == VK_NULL_HANDLE) {
        subsetView = createView(root->device_->device(), root->image_, root->descriptor_.format, 0, mipLevelCount);
        if (subsetView == VK_NULL_HANDLE) {
            LIGHTMORPH_REPORT_ERROR(kCategory, "vkCreateImageView failed for leadingLevels");
            return nullptr;
        }
        root->leadingLevelViews_[mipLevelCount] = subsetView;
    }
    Descriptor subset = source->descriptor_;
    subset.mipLevelCount = mipLevelCount;
    std::shared_ptr<Image> result(new Image(*source->device_, subset));
    result->image_ = source->image_;
    result->view_ = subsetView;
    result->ownsView_ = false;
    result->parent_ = source;
    result->root_ = root;
    result->allocatedBytes_ = source->allocatedBytes_;
    return result;
}

Image::~Image() {
    if (!device_ || (!ownsImage_ && !ownsView_ && framebuffers_.empty() && leadingLevelViews_.empty())) {
        return;
    }
    VkDevice vkDevice = device_->device();
    VkImageView fullView = ownsView_ ? view_ : VK_NULL_HANDLE;
    const bool ownsImage = ownsImage_;
    std::vector<VkImageView> mipViews = ownsImage ? std::move(mipViews_) : std::vector<VkImageView>{};
    std::vector<VkImageView> leadingViews = std::move(leadingLevelViews_);
    std::vector<VkFramebuffer> framebuffers;
    std::vector<std::shared_ptr<Image>> auxiliaryRefs;
    framebuffers.reserve(framebuffers_.size());
    for (CachedFramebuffer &entry : framebuffers_) {
        if (entry.handle != VK_NULL_HANDLE) {
            framebuffers.push_back(entry.handle);
        }
        if (entry.auxiliary) {
            auxiliaryRefs.push_back(std::move(entry.auxiliary));
        }
    }
    framebuffers_.clear();
    VkImage vkImage = ownsImage ? image_ : VK_NULL_HANDLE;
    ImageMemoryAllocation memoryAllocation = ownsImage ? memoryAllocation_ : ImageMemoryAllocation{};
    ImageMemoryAllocator *allocator = ownsImage ? &device_->imageMemory() : nullptr;
    std::shared_ptr<Image> parent = std::move(parent_);
    const VkDeviceMemory importedMemory = importedMemory_;
    // If this root image's last GPU access epoch has already completed on the queue (e.g. an idle
    // pool texture or stale raster evicted several frames after its last use), destroy immediately
    // without pinning its slab behind the current frame's fence.
    const bool trackExactEpoch = ownsImage && root_ == this && !imported_;
    const uint64_t lastUsed = trackExactEpoch ? lastUsedEpoch_ : 0;
    uint32_t inFlightSlabId = 0;
    uint64_t bytes = ownsImage ? allocatedBytes_ : 0;
    const bool alreadyCompleted = trackExactEpoch && lastUsed <= device_->completedEpoch();
    if (!alreadyCompleted && descriptor_.aliasable && allocator && memoryAllocation.valid() &&
        memoryAllocation.slabId != 0) {
        const uint64_t retiredEpoch = trackExactEpoch && lastUsed > 0
            ? std::min(lastUsed, device_->currentRetirementEpoch())
            : device_->currentRetirementEpoch();
        if (retiredEpoch > 0) {
            allocator->releaseInFlight(memoryAllocation, retiredEpoch);
            inFlightSlabId = memoryAllocation.slabId;
            memoryAllocation = {};
            bytes = 0;
        }
    }

    auto cleanup = [vkDevice,
                    fullView,
                    mipViews = std::move(mipViews),
                    leadingViews = std::move(leadingViews),
                    framebuffers = std::move(framebuffers),
                    auxiliaryRefs = std::move(auxiliaryRefs),
                    vkImage,
                    memoryAllocation,
                    inFlightSlabId,
                    allocator,
                    importedMemory,
                    imported = std::move(imported_),
                    parent = std::move(parent)]() mutable {
        for (VkFramebuffer fb : framebuffers) {
            vkDestroyFramebuffer(vkDevice, fb, nullptr);
        }
        auxiliaryRefs.clear();
        for (VkImageView leadingView : leadingViews) {
            if (leadingView != VK_NULL_HANDLE && leadingView != fullView) {
                vkDestroyImageView(vkDevice, leadingView, nullptr);
            }
        }
        for (VkImageView levelView : mipViews) {
            if (levelView != VK_NULL_HANDLE && levelView != fullView) {
                vkDestroyImageView(vkDevice, levelView, nullptr);
            }
        }
        if (fullView != VK_NULL_HANDLE) {
            vkDestroyImageView(vkDevice, fullView, nullptr);
        }
        if (vkImage != VK_NULL_HANDLE) {
            vkDestroyImage(vkDevice, vkImage, nullptr);
        }
        if (allocator && inFlightSlabId != 0) {
            allocator->completeInFlightRelease(inFlightSlabId);
        }
        if (allocator && memoryAllocation.valid()) {
            allocator->free(memoryAllocation);
        }
        if (importedMemory != VK_NULL_HANDLE) {
            vkFreeMemory(vkDevice, importedMemory, nullptr);
        }
        imported.reset();
        parent.reset();
    };

    if (trackExactEpoch) {
        device_->retireAtEpoch(std::move(cleanup), lastUsed, bytes);
    } else {
        device_->retire(std::move(cleanup), bytes);
    }
}

void Image::noteUsedInCurrentEpoch() const {
    if (root_ && root_->device_) {
        const uint64_t epoch = root_->device_->currentAllocationEpoch();
        if (epoch > root_->lastUsedEpoch_) {
            root_->lastUsedEpoch_ = epoch;
        }
    }
}

VkImageView Image::mipView(uint32_t level) const {
    noteUsedInCurrentEpoch();
    if (level < root_->mipViews_.size()) {
        return root_->mipViews_[level];
    }
    return view_;
}

VkFramebuffer Image::framebuffer(
    VkRenderPass compatibleRenderPass,
    uint32_t level,
    const std::shared_ptr<Image> &auxiliary
) {
    if (!device_ || compatibleRenderPass == VK_NULL_HANDLE) {
        return VK_NULL_HANDLE;
    }
    noteUsedInCurrentEpoch();
    if (auxiliary) {
        auxiliary->noteUsedInCurrentEpoch();
    }
    Image *root = root_;
    const VkImageView auxView = auxiliary ? auxiliary->mipView(0) : VK_NULL_HANDLE;
    for (const CachedFramebuffer &entry : root->framebuffers_) {
        if (entry.renderPass == compatibleRenderPass && entry.level == level && entry.auxiliaryView == auxView) {
            return entry.handle;
        }
    }
    const VkImageView primaryView = root->mipView(level);
    if (primaryView == VK_NULL_HANDLE) {
        return VK_NULL_HANDLE;
    }
    if (auxiliary && auxView == VK_NULL_HANDLE) {
        return VK_NULL_HANDLE;
    }
    const VkImageView attachments[2] = {primaryView, auxView};
    VkFramebufferCreateInfo fbInfo{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fbInfo.renderPass = compatibleRenderPass;
    fbInfo.attachmentCount = auxView != VK_NULL_HANDLE ? 2u : 1u;
    fbInfo.pAttachments = attachments;
    fbInfo.width = std::max(1u, root->descriptor_.width >> level);
    fbInfo.height = std::max(1u, root->descriptor_.height >> level);
    fbInfo.layers = 1;
    VkFramebuffer created = VK_NULL_HANDLE;
    if (vkCreateFramebuffer(device_->device(), &fbInfo, nullptr, &created) != VK_SUCCESS) {
        return VK_NULL_HANDLE;
    }
    root->framebuffers_.push_back({compatibleRenderPass, level, auxView, created, auxiliary});
    return created;
}

Image::MipState Image::mipState(uint32_t level) const {
    if (level < root_->mipStates_.size()) {
        return root_->mipStates_[level];
    }
    return {};
}

void Image::setMipState(uint32_t level, MipState state) {
    noteUsedInCurrentEpoch();
    if (level < root_->mipStates_.size()) {
        root_->mipStates_[level] = state;
    }
}

void Image::setAllMipStates(MipState state) {
    noteUsedInCurrentEpoch();
    for (MipState &entry : root_->mipStates_) {
        entry = state;
    }
}

} // namespace lightmorph::vulkan
