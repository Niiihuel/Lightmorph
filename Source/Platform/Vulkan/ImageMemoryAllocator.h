//
//  Created by ktiays on 2026/12/5.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include <vulkan/vulkan.h>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace lightmorph::vulkan {

/// Suballocated or dedicated device-memory range bound to an optimal-tiling `VkImage`.
struct ImageMemoryAllocation {
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkDeviceSize offset = 0;
    VkDeviceSize size = 0;
    uint32_t memoryTypeIndex = 0;
    uint32_t slabId = 0;

    bool valid() const { return memory != VK_NULL_HANDLE; }
};

/// Pools `VkDeviceMemory` slabs for optimal-tiling `VkImage` allocations to avoid per-image
/// `vkAllocateMemory`/`vkFreeMemory` kernel round-trips during animated texture resizing.
/// All suballocated ranges come exclusively from optimal-tiling images, avoiding
/// `bufferImageGranularity` conflicts with linear resources.
class ImageMemoryAllocator {
public:
    ImageMemoryAllocator() = default;
    ~ImageMemoryAllocator();

    ImageMemoryAllocator(const ImageMemoryAllocator &) = delete;
    ImageMemoryAllocator &operator=(const ImageMemoryAllocator &) = delete;

    void initialize(VkDevice device, const VkPhysicalDeviceMemoryProperties &properties);
    void destroy();
    void trimEmptySlabs();
    /// Once a frame: gives back one slab that has been empty for a while, so that no frame pays for many.
    void releaseIdleSlab(std::chrono::steady_clock::time_point now);
    /// Device memory of all slabs, used or not.
    VkDeviceSize slabBytes() const;

    VkResult allocate(
        const VkMemoryRequirements &requirements,
        VkMemoryPropertyFlags requiredFlags,
        VkMemoryPropertyFlags preferredFlags,
        bool dedicatedPreferred,
        ImageMemoryAllocation &outAllocation
    );

    void free(const ImageMemoryAllocation &allocation);

private:
    struct FreeRange {
        VkDeviceSize offset = 0;
        VkDeviceSize size = 0;
    };

    struct Slab {
        uint32_t id = 0;
        uint32_t memoryTypeIndex = 0;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkDeviceSize size = 0;
        bool shared = false;
        size_t activeAllocations = 0;
        std::chrono::steady_clock::time_point lastFreed;
        std::vector<FreeRange> freeRanges;
    };

    /// Releases empty slabs of up to `largest` bytes, the longest unused first, until `bytes` are free or none is left.
    void releaseEmptySlabs(uint32_t memoryTypeIndex, VkDeviceSize bytes, VkDeviceSize largest = VK_WHOLE_SIZE);

    bool trySuballocateFromSlabs(
        const VkMemoryRequirements &requirements,
        VkMemoryPropertyFlags flags,
        VkDeviceSize alignment,
        ImageMemoryAllocation &outAllocation
    );

    VkResult allocateFromMemoryTypes(
        const VkMemoryRequirements &requirements,
        VkMemoryPropertyFlags flags,
        VkDeviceSize alignment,
        bool dedicated,
        ImageMemoryAllocation &outAllocation
    );

    VkDevice device_ = VK_NULL_HANDLE;
    VkPhysicalDeviceMemoryProperties properties_{};
    mutable std::mutex mutex_;
    std::vector<Slab> slabs_;
    uint32_t nextSlabId_ = 1;
};

} // namespace lightmorph::vulkan
