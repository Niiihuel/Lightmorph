//
//  Created by ktiays on 2026/11/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include "Vulkan/Device.h"
#include <vulkan/vulkan.h>
#if defined(__ANDROID__)
#include <vulkan/vulkan_android.h>
#endif
#include <cstdint>
#include <memory>
#include <vector>

namespace lightmorph {
struct VideoPlane;
} // namespace lightmorph

namespace lightmorph::vulkan {

/// Owns or views a 2D `VkImage`, tracking per-mip layouts and retiring native handles via `Device`.
class Image {
public:
    struct Descriptor {
        uint32_t width = 0;
        uint32_t height = 0;
        VkFormat format = VK_FORMAT_UNDEFINED;
        VkImageUsageFlags usage = 0;
        uint32_t mipLevelCount = 1;
        bool lazilyAllocated = false;
        /// Needs `DeviceCapabilities::compressionLosesBlocks`, which enables the extension.
        bool uncompressed = false;
        /// Pooled transient images opt into `VK_IMAGE_CREATE_ALIAS_BIT` so their slabs can be
        /// reclaimed across consecutive submissions on the same queue without disabling hardware
        /// compression (DCC/AFBC/UBWC) on persistent targets, atlases, or swapchain images.
        bool aliasable = false;
    };

    struct MipState {
        VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
        VkPipelineStageFlags stage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
        VkAccessFlags access = 0;
        /// The queues outside of Vulkan that have what it holds, until the first barrier takes it from them.
        uint32_t owner = VK_QUEUE_FAMILY_IGNORED;
    };

    static std::shared_ptr<Image> create(Device &device, const Descriptor &descriptor);

    /// Wraps an unowned swapchain `VkImage` and `VkImageView`.
    static std::shared_ptr<Image> wrapExternal(
        Device &device,
        VkImage image,
        VkImageView view,
        const Descriptor &descriptor,
        VkImageLayout initialLayout = VK_IMAGE_LAYOUT_UNDEFINED
    );

    /// Makes an image over a plane of a DMA buffer, which `keep` holds open while the GPU reads it. Null when
    /// this device cannot read it: the buffer of another, or a layout it does not know.
    static std::shared_ptr<Image>
    importBuffer(Device &device, const VideoPlane &plane, std::shared_ptr<const void> keep);

    #if defined(__ANDROID__)
    /// Makes an image over a hardware buffer, whose format only `conversion` can read, and which `keep` holds while
    /// the GPU does. `properties` is what the device says of the buffer.
    static std::shared_ptr<Image> importHardwareBuffer(
        Device &device,
        AHardwareBuffer *buffer,
        const VkAndroidHardwareBufferPropertiesANDROID &properties,
        uint64_t externalFormat,
        VkSamplerYcbcrConversion conversion,
        std::shared_ptr<const void> keep
    );
    #endif

    /// Creates a subset `VkImageView` over `[0, mipLevelCount)` sharing `source->root()`'s identity.
    static std::shared_ptr<Image> leadingLevels(const std::shared_ptr<Image> &source, uint32_t mipLevelCount);

    ~Image();

    Image(const Image &) = delete;
    Image &operator=(const Image &) = delete;

    VkImage image() const {
        noteUsedInCurrentEpoch();
        return image_;
    }
    VkImageView view() const {
        noteUsedInCurrentEpoch();
        return view_;
    }
    VkImageView mipView(uint32_t level) const;
    VkFramebuffer framebuffer(
        VkRenderPass compatibleRenderPass,
        uint32_t level = 0,
        const std::shared_ptr<Image> &auxiliary = nullptr
    );
    void noteUsedInCurrentEpoch() const;

    Image *root() { return root_; }
    const Image *root() const { return root_; }

    /// The queues that draw with it.
    uint32_t queueFamily() const { return device_->queueFamilyIndex(); }

    uint32_t width() const { return descriptor_.width; }
    uint32_t height() const { return descriptor_.height; }
    VkFormat format() const { return descriptor_.format; }
    VkImageUsageFlags usage() const { return descriptor_.usage; }
    uint32_t mipLevelCount() const { return descriptor_.mipLevelCount; }
    uint32_t totalMipLevelCount() const { return root_->descriptor_.mipLevelCount; }
    uint64_t allocatedBytes() const { return allocatedBytes_; }

    MipState mipState(uint32_t level) const;
    void setMipState(uint32_t level, MipState state);
    void setAllMipStates(MipState state);

private:
    explicit Image(Device &device, const Descriptor &descriptor);

    struct CachedFramebuffer {
        VkRenderPass renderPass = VK_NULL_HANDLE;
        uint32_t level = 0;
        VkImageView auxiliaryView = VK_NULL_HANDLE;
        VkFramebuffer handle = VK_NULL_HANDLE;
        std::shared_ptr<Image> auxiliary;
    };

    Device *device_ = nullptr;
    Descriptor descriptor_{};
    VkImage image_ = VK_NULL_HANDLE;
    ImageMemoryAllocation memoryAllocation_{};
    VkImageView view_ = VK_NULL_HANDLE;
    std::vector<VkImageView> mipViews_;
    std::vector<VkImageView> leadingLevelViews_;
    std::vector<CachedFramebuffer> framebuffers_;
    std::vector<MipState> mipStates_;
    uint64_t allocatedBytes_ = 0;
    bool ownsImage_ = false;
    bool ownsView_ = false;
    std::shared_ptr<Image> parent_;
    /// What an imported image is made of.
    VkDeviceMemory importedMemory_ = VK_NULL_HANDLE;
    std::shared_ptr<const void> imported_;
    Image *root_ = nullptr;
    /// Highest allocation epoch in which this root image was accessed by GPU commands (0 if never).
    mutable uint64_t lastUsedEpoch_ = 0;
};

} // namespace lightmorph::vulkan
