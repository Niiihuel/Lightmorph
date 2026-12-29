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
    /// True when this range was reclaimed from an earlier in-flight submission on the same queue,
    /// requiring an aliasing barrier (`VK_IMAGE_LAYOUT_UNDEFINED` from prior writes) before first use.
    bool aliasedFromInFlight = false;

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
        ImageMemoryAllocation &outAllocation,
        uint64_t currentEpoch = 0,
        bool aliasable = false
    );

    void free(const ImageMemoryAllocation &allocation);

    /// Returns a slab-backed range immediately for reuse by submissions with `epoch > availableAfterEpoch`
    /// on the same queue while keeping the slab alive until `completeInFlightRelease` fires after the
    /// retired image's fence signals and `vkDestroyImage` completes.
    void releaseInFlight(const ImageMemoryAllocation &allocation, uint64_t availableAfterEpoch);

    /// Signals that a retired `VkImage` bound to `slabId` has been destroyed after its GPU fence completed.
    void completeInFlightRelease(uint32_t slabId);

private:
    struct FreeRange {
        VkDeviceSize offset = 0;
        VkDeviceSize size = 0;
        /// Reclaimable only when `inFlight == false` or `currentEpoch > availableAfterEpoch`.
        uint64_t availableAfterEpoch = 0;
        bool inFlight = false;
    };

    struct Slab {
        uint32_t id = 0;
        uint32_t memoryTypeIndex = 0;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkDeviceSize size = 0;
        bool shared = false;
        size_t activeAllocations = 0;
        /// Number of retired `VkImage` handles still awaiting GPU fence completion before `vkDestroyImage`.
        /// The slab's `VkDeviceMemory` is never freed while this count is non-zero.
        size_t inFlightHandles = 0;
        std::chrono::steady_clock::time_point lastFreed;
        std::vector<FreeRange> freeRanges;
    };

    /// Releases empty slabs of up to `largest` bytes, the longest unused first, until `bytes` are free or none is left.
    void releaseEmptySlabs(uint32_t memoryTypeIndex, VkDeviceSize bytes, VkDeviceSize largest = VK_WHOLE_SIZE);

    bool trySuballocateFromSlabs(
        const VkMemoryRequirements &requirements,
        VkMemoryPropertyFlags flags,
        VkDeviceSize alignment,
        uint64_t currentEpoch,
        bool aliasable,
        ImageMemoryAllocation &outAllocation
    );

    VkResult allocateFromMemoryTypes(
        const VkMemoryRequirements &requirements,
        VkMemoryPropertyFlags flags,
        VkDeviceSize alignment,
        bool dedicated,
        uint64_t currentEpoch,
        bool aliasable,
        ImageMemoryAllocation &outAllocation
    );

    VkDevice device_ = VK_NULL_HANDLE;
    VkPhysicalDeviceMemoryProperties properties_{};
    mutable std::mutex mutex_;
    std::vector<Slab> slabs_;
    uint32_t nextSlabId_ = 1;
};

} // namespace lightmorph::vulkan
