//
//  Created by ktiays on 2026/12/5.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Vulkan/ImageMemoryAllocator.h"
#include <algorithm>
#include <limits>

namespace lightmorph::vulkan {

namespace {

constexpr VkDeviceSize kMinimumImageAlignment = 4096;
constexpr VkDeviceSize kInitialSlabSize = 8u * 1024u * 1024u;
constexpr VkDeviceSize kDefaultSlabSize = 16u * 1024u * 1024u;
constexpr VkDeviceSize kSlabSizeStep = 4u * 1024u * 1024u;
/// Two larger images leave a hole in a slab that nothing else fills: a page of an atlas takes 5.7 MB of the 16.
constexpr VkDeviceSize kMaxSuballocatedSize = 4u * 1024u * 1024u;
constexpr VkDeviceSize kMinWarmEmptyBytesPerType = 16u * 1024u * 1024u;
constexpr VkDeviceSize kMaxWarmEmptyBytesPerType = 96u * 1024u * 1024u;
/// Long enough for a transition that comes back to find its memory still there.
constexpr std::chrono::seconds kEmptySlabLifetime{1};
constexpr VkMemoryPropertyFlags kUnsupportedMemoryFlags =
    VK_MEMORY_PROPERTY_PROTECTED_BIT | VK_MEMORY_PROPERTY_DEVICE_COHERENT_BIT_AMD;

VkDeviceSize warmEmptyReserveBytes(const VkPhysicalDeviceMemoryProperties &properties, uint32_t memoryTypeIndex) {
    if (memoryTypeIndex >= properties.memoryTypeCount) {
        return kMinWarmEmptyBytesPerType;
    }
    const uint32_t heapIndex = properties.memoryTypes[memoryTypeIndex].heapIndex;
    const VkDeviceSize heapSize = heapIndex < properties.memoryHeapCount ? properties.memoryHeaps[heapIndex].size : 0;
    if (heapSize == 0) {
        return kMinWarmEmptyBytesPerType;
    }
    return std::clamp<VkDeviceSize>(heapSize / 32u, kMinWarmEmptyBytesPerType, kMaxWarmEmptyBytesPerType);
}

VkDeviceSize alignUp(VkDeviceSize value, VkDeviceSize alignment) {
    if (alignment <= 1) {
        return value;
    }
    const VkDeviceSize remainder = value % alignment;
    return remainder == 0 ? value : (value + (alignment - remainder));
}

bool memoryTypeEligible(
    const VkPhysicalDeviceMemoryProperties &properties,
    uint32_t typeIndex,
    uint32_t memoryTypeBits,
    VkMemoryPropertyFlags flags
) {
    if ((memoryTypeBits & (1u << typeIndex)) == 0) {
        return false;
    }
    const VkMemoryPropertyFlags typeFlags = properties.memoryTypes[typeIndex].propertyFlags;
    return (typeFlags & flags) == flags && (typeFlags & kUnsupportedMemoryFlags) == 0;
}

} // namespace

ImageMemoryAllocator::~ImageMemoryAllocator() {
    destroy();
}

void ImageMemoryAllocator::initialize(VkDevice device, const VkPhysicalDeviceMemoryProperties &properties) {
    std::lock_guard<std::mutex> lock(mutex_);
    device_ = device;
    properties_ = properties;
}

void ImageMemoryAllocator::destroy() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (device_ != VK_NULL_HANDLE) {
        for (const Slab &slab : slabs_) {
            if (slab.memory != VK_NULL_HANDLE) {
                vkFreeMemory(device_, slab.memory, nullptr);
            }
        }
    }
    slabs_.clear();
    device_ = VK_NULL_HANDLE;
}

void ImageMemoryAllocator::trimEmptySlabs() {
    std::lock_guard<std::mutex> lock(mutex_);
    for (uint32_t typeIndex = 0; typeIndex < properties_.memoryTypeCount; ++typeIndex) {
        releaseEmptySlabs(typeIndex, std::numeric_limits<VkDeviceSize>::max());
    }
}

void ImageMemoryAllocator::releaseIdleSlab(std::chrono::steady_clock::time_point now) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto idle = std::find_if(slabs_.begin(), slabs_.end(), [&](const Slab &slab) {
        return slab.activeAllocations == 0 && slab.inFlightHandles == 0 && now - slab.lastFreed > kEmptySlabLifetime;
    });
    if (idle != slabs_.end()) {
        vkFreeMemory(device_, idle->memory, nullptr);
        slabs_.erase(idle);
    }
}

VkDeviceSize ImageMemoryAllocator::slabBytes() const {
    std::lock_guard<std::mutex> lock(mutex_);
    VkDeviceSize bytes = 0;
    for (const Slab &slab : slabs_) {
        bytes += slab.size;
    }
    return bytes;
}

void ImageMemoryAllocator::releaseEmptySlabs(uint32_t memoryTypeIndex, VkDeviceSize bytes, VkDeviceSize largest) {
    for (VkDeviceSize released = 0; released < bytes;) {
        auto oldest = slabs_.end();
        for (auto it = slabs_.begin(); it != slabs_.end(); ++it) {
            if (it->memoryTypeIndex == memoryTypeIndex && it->activeAllocations == 0 && it->inFlightHandles == 0 &&
                it->size <= largest && (oldest == slabs_.end() || it->lastFreed < oldest->lastFreed)) {
                oldest = it;
            }
        }
        if (oldest == slabs_.end()) {
            return;
        }
        released += oldest->size;
        vkFreeMemory(device_, oldest->memory, nullptr);
        slabs_.erase(oldest);
    }
}

bool ImageMemoryAllocator::trySuballocateFromSlabs(
    const VkMemoryRequirements &requirements,
    VkMemoryPropertyFlags flags,
    VkDeviceSize alignment,
    uint64_t currentEpoch,
    bool aliasable,
    ImageMemoryAllocation &outAllocation
) {
    Slab *bestSlab = nullptr;
    size_t bestRangeIndex = 0;
    VkDeviceSize bestAlignedOffset = 0;
    VkDeviceSize bestWaste = std::numeric_limits<VkDeviceSize>::max();
    bool bestInFlight = true;

    for (Slab &slab : slabs_) {
        if (!memoryTypeEligible(properties_, slab.memoryTypeIndex, requirements.memoryTypeBits, flags)) {
            continue;
        }
        // A small image would hold all of the memory of the large one that left it.
        if (!slab.shared && requirements.size < slab.size / 2) {
            continue;
        }
        for (size_t index = 0; index < slab.freeRanges.size(); ++index) {
            const FreeRange &range = slab.freeRanges[index];
            if (range.inFlight && (!aliasable || currentEpoch == 0 || currentEpoch <= range.availableAfterEpoch)) {
                continue;
            }
            const VkDeviceSize alignedOffset = alignUp(range.offset, alignment);
            if (alignedOffset < range.offset) {
                continue;
            }
            const VkDeviceSize padding = alignedOffset - range.offset;
            if (padding > range.size || (range.size - padding) < requirements.size) {
                continue;
            }
            const VkDeviceSize waste = range.size - requirements.size;
            // Prefer fence-completed ranges (zero aliasing barrier) before in-flight ranges, and
            // tightest fit within each tier.
            if (!bestSlab ||
                (!range.inFlight && bestInFlight) ||
                (range.inFlight == bestInFlight && waste < bestWaste)) {
                bestSlab = &slab;
                bestRangeIndex = index;
                bestAlignedOffset = alignedOffset;
                bestWaste = waste;
                bestInFlight = range.inFlight;
            }
        }
    }

    if (!bestSlab) {
        return false;
    }

    const FreeRange chosen = bestSlab->freeRanges[bestRangeIndex];
    const VkDeviceSize prefixSize = bestAlignedOffset - chosen.offset;
    const VkDeviceSize allocEnd = bestAlignedOffset + requirements.size;
    const VkDeviceSize rangeEnd = chosen.offset + chosen.size;
    const VkDeviceSize suffixSize = rangeEnd - allocEnd;

    if (prefixSize > 0 && suffixSize > 0) {
        bestSlab->freeRanges[bestRangeIndex] = {chosen.offset, prefixSize, chosen.availableAfterEpoch, chosen.inFlight};
        bestSlab->freeRanges.insert(
            bestSlab->freeRanges.begin() + static_cast<ptrdiff_t>(bestRangeIndex + 1),
            FreeRange{allocEnd, suffixSize, chosen.availableAfterEpoch, chosen.inFlight}
        );
    } else if (prefixSize > 0) {
        bestSlab->freeRanges[bestRangeIndex] = {chosen.offset, prefixSize, chosen.availableAfterEpoch, chosen.inFlight};
    } else if (suffixSize > 0) {
        bestSlab->freeRanges[bestRangeIndex] = {allocEnd, suffixSize, chosen.availableAfterEpoch, chosen.inFlight};
    } else {
        bestSlab->freeRanges.erase(bestSlab->freeRanges.begin() + static_cast<ptrdiff_t>(bestRangeIndex));
    }

    ++bestSlab->activeAllocations;
    outAllocation.memory = bestSlab->memory;
    outAllocation.offset = bestAlignedOffset;
    outAllocation.size = requirements.size;
    outAllocation.memoryTypeIndex = bestSlab->memoryTypeIndex;
    outAllocation.slabId = bestSlab->id;
    outAllocation.aliasedFromInFlight = chosen.inFlight;
    return true;
}

VkResult ImageMemoryAllocator::allocateFromMemoryTypes(
    const VkMemoryRequirements &requirements,
    VkMemoryPropertyFlags flags,
    VkDeviceSize alignment,
    bool dedicated,
    uint64_t currentEpoch,
    bool aliasable,
    ImageMemoryAllocation &outAllocation
) {
    if (!dedicated && trySuballocateFromSlabs(requirements, flags, alignment, currentEpoch, aliasable, outAllocation)) {
        return VK_SUCCESS;
    }

    VkResult lastResult = VK_ERROR_FEATURE_NOT_PRESENT;
    for (uint32_t typeIndex = 0; typeIndex < properties_.memoryTypeCount; ++typeIndex) {
        if (!memoryTypeEligible(properties_, typeIndex, requirements.memoryTypeBits, flags)) {
            continue;
        }
        const uint32_t heapIndex = properties_.memoryTypes[typeIndex].heapIndex;
        const VkDeviceSize heapSize = properties_.memoryHeaps[heapIndex].size;
        lastResult = VK_ERROR_OUT_OF_DEVICE_MEMORY;
        if (requirements.size > heapSize) {
            continue;
        }

        if (!dedicated) {
            VkDeviceSize slabSize = requirements.size;
            if (requirements.size <= kMaxSuballocatedSize) {
                // As much again as is shared already. The image of a window has a slab to itself and does not count.
                VkDeviceSize shared = 0;
                for (const Slab &slab : slabs_) {
                    shared += slab.memoryTypeIndex == typeIndex && slab.shared ? slab.size : 0;
                }
                const VkDeviceSize baseSlabSize = std::clamp(shared, kInitialSlabSize, kDefaultSlabSize);
                slabSize = std::max(baseSlabSize, alignUp(requirements.size, kSlabSizeStep));
                slabSize = std::min(slabSize, kDefaultSlabSize);
                if (heapSize > 0) {
                    const VkDeviceSize heapCap = std::max(requirements.size, heapSize / 8u);
                    slabSize = std::min(slabSize, heapCap);
                }
                if (slabSize < requirements.size) {
                    slabSize = requirements.size;
                }
            }

            // None of the empty slabs holds this image, so they make room for the one that does. A much larger one
            // stays: what left it is likely to come back in the next frame, and new memory is slow to get.
            releaseEmptySlabs(typeIndex, slabSize, slabSize * 2);
            VkMemoryAllocateInfo slabInfo{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            slabInfo.allocationSize = slabSize;
            slabInfo.memoryTypeIndex = typeIndex;
            VkDeviceMemory slabMemory = VK_NULL_HANDLE;
            lastResult = vkAllocateMemory(device_, &slabInfo, nullptr, &slabMemory);
            if (lastResult == VK_SUCCESS) {
                Slab slab;
                slab.id = nextSlabId_++;
                slab.memoryTypeIndex = typeIndex;
                slab.memory = slabMemory;
                slab.size = slabSize;
                slab.shared = requirements.size <= kMaxSuballocatedSize;
                slab.activeAllocations = 1;
                if (slabSize > requirements.size) {
                    slab.freeRanges.push_back({requirements.size, slabSize - requirements.size, 0, false});
                }
                slabs_.push_back(std::move(slab));
                outAllocation.memory = slabMemory;
                outAllocation.offset = 0;
                outAllocation.size = requirements.size;
                outAllocation.memoryTypeIndex = typeIndex;
                outAllocation.slabId = slabs_.back().id;
                return VK_SUCCESS;
            }
            if (lastResult != VK_ERROR_OUT_OF_DEVICE_MEMORY) {
                return lastResult;
            }
            if (slabSize == requirements.size) {
                continue;
            }
        }

        // Dedicated allocation for oversized, lazily-allocated, or slab-OOM fallback requests.
        VkMemoryAllocateInfo allocInfo{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocInfo.allocationSize = requirements.size;
        allocInfo.memoryTypeIndex = typeIndex;
        VkDeviceMemory dedicatedMemory = VK_NULL_HANDLE;
        lastResult = vkAllocateMemory(device_, &allocInfo, nullptr, &dedicatedMemory);
        if (lastResult == VK_SUCCESS) {
            outAllocation.memory = dedicatedMemory;
            outAllocation.offset = 0;
            outAllocation.size = requirements.size;
            outAllocation.memoryTypeIndex = typeIndex;
            outAllocation.slabId = 0;
            return VK_SUCCESS;
        }
        if (lastResult != VK_ERROR_OUT_OF_DEVICE_MEMORY) {
            return lastResult;
        }
    }
    return lastResult;
}

VkResult ImageMemoryAllocator::allocate(
    const VkMemoryRequirements &requirements,
    VkMemoryPropertyFlags requiredFlags,
    VkMemoryPropertyFlags preferredFlags,
    bool dedicatedPreferred,
    ImageMemoryAllocation &outAllocation,
    uint64_t currentEpoch,
    bool aliasable
) {
    outAllocation = {};
    if (device_ == VK_NULL_HANDLE || requirements.size == 0) {
        return VK_ERROR_INITIALIZATION_FAILED;
    }

    const VkDeviceSize alignment = std::max(requirements.alignment, kMinimumImageAlignment);
    std::lock_guard<std::mutex> lock(mutex_);

    const VkMemoryPropertyFlags combinedPreferred = requiredFlags | preferredFlags;
    if (combinedPreferred != requiredFlags) {
        const VkResult preferredResult = allocateFromMemoryTypes(
            requirements,
            combinedPreferred,
            alignment,
            dedicatedPreferred,
            currentEpoch,
            aliasable,
            outAllocation
        );
        if (preferredResult == VK_SUCCESS) {
            return VK_SUCCESS;
        }
    }

    return allocateFromMemoryTypes(
        requirements,
        requiredFlags,
        alignment,
        false,
        currentEpoch,
        aliasable,
        outAllocation
    );
}

void ImageMemoryAllocator::free(const ImageMemoryAllocation &allocation) {
    if (!allocation.valid()) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (device_ == VK_NULL_HANDLE) {
        return;
    }
    if (allocation.slabId == 0) {
        vkFreeMemory(device_, allocation.memory, nullptr);
        return;
    }

    auto slabIt = std::find_if(slabs_.begin(), slabs_.end(), [&](const Slab &slab) {
        return slab.id == allocation.slabId;
    });
    if (slabIt == slabs_.end()) {
        return;
    }

    Slab &slab = *slabIt;
    auto insertPos = std::lower_bound(
        slab.freeRanges.begin(),
        slab.freeRanges.end(),
        allocation.offset,
        [](const FreeRange &range, VkDeviceSize offset) { return range.offset < offset; }
    );
    auto inserted = slab.freeRanges.insert(insertPos, FreeRange{allocation.offset, allocation.size, 0, false});

    // Coalesce with the next range if contiguous and compatible.
    if (inserted + 1 != slab.freeRanges.end()) {
        auto next = inserted + 1;
        if (inserted->offset + inserted->size == next->offset && inserted->inFlight == next->inFlight) {
            inserted->size += next->size;
            inserted->availableAfterEpoch = std::max(inserted->availableAfterEpoch, next->availableAfterEpoch);
            slab.freeRanges.erase(next);
        }
    }
    // Coalesce with the previous range if contiguous and compatible.
    if (inserted != slab.freeRanges.begin()) {
        auto prev = inserted - 1;
        if (prev->offset + prev->size == inserted->offset && prev->inFlight == inserted->inFlight) {
            prev->size += inserted->size;
            prev->availableAfterEpoch = std::max(prev->availableAfterEpoch, inserted->availableAfterEpoch);
            slab.freeRanges.erase(inserted);
        }
    }

    if (slab.activeAllocations > 0) {
        --slab.activeAllocations;
    }
    if (slab.activeAllocations == 0 && slab.inFlightHandles == 0) {
        slab.lastFreed = std::chrono::steady_clock::now();
        const uint32_t memoryType = slab.memoryTypeIndex;
        VkDeviceSize emptyBytes = 0;
        for (const Slab &other : slabs_) {
            if (other.memoryTypeIndex == memoryType && other.activeAllocations == 0 && other.inFlightHandles == 0) {
                emptyBytes += other.size;
            }
        }
        // Retain a bounded LRU reserve of empty slabs per memory type scaled to heap size to avoid
        // kernel allocation stalls across transitions while staying lean on low-RAM TVs/mobiles.
        const VkDeviceSize maxWarm = warmEmptyReserveBytes(properties_, memoryType);
        if (emptyBytes > maxWarm) {
            releaseEmptySlabs(memoryType, emptyBytes - maxWarm);
        }
    }
}

void ImageMemoryAllocator::releaseInFlight(const ImageMemoryAllocation &allocation, uint64_t availableAfterEpoch) {
    if (!allocation.valid() || allocation.slabId == 0) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (device_ == VK_NULL_HANDLE) {
        return;
    }
    auto slabIt = std::find_if(slabs_.begin(), slabs_.end(), [&](const Slab &slab) {
        return slab.id == allocation.slabId;
    });
    if (slabIt == slabs_.end()) {
        return;
    }

    Slab &slab = *slabIt;
    auto insertPos = std::lower_bound(
        slab.freeRanges.begin(),
        slab.freeRanges.end(),
        allocation.offset,
        [](const FreeRange &range, VkDeviceSize offset) { return range.offset < offset; }
    );
    auto inserted = slab.freeRanges.insert(
        insertPos,
        FreeRange{allocation.offset, allocation.size, availableAfterEpoch, true}
    );
    // Coalesce contiguous free ranges, preserving the strictest in-flight barrier requirement.
    if (inserted + 1 != slab.freeRanges.end()) {
        auto next = inserted + 1;
        if (inserted->offset + inserted->size == next->offset) {
            inserted->size += next->size;
            inserted->availableAfterEpoch = std::max(inserted->availableAfterEpoch, next->availableAfterEpoch);
            inserted->inFlight = inserted->inFlight || next->inFlight;
            slab.freeRanges.erase(next);
        }
    }
    if (inserted != slab.freeRanges.begin()) {
        auto prev = inserted - 1;
        if (prev->offset + prev->size == inserted->offset) {
            prev->size += inserted->size;
            prev->availableAfterEpoch = std::max(prev->availableAfterEpoch, inserted->availableAfterEpoch);
            prev->inFlight = prev->inFlight || inserted->inFlight;
            slab.freeRanges.erase(inserted);
        }
    }

    if (slab.activeAllocations > 0) {
        --slab.activeAllocations;
    }
    ++slab.inFlightHandles;
    if (slab.activeAllocations == 0) {
        slab.lastFreed = std::chrono::steady_clock::now();
    }
}

void ImageMemoryAllocator::completeInFlightRelease(uint32_t slabId) {
    if (slabId == 0) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (device_ == VK_NULL_HANDLE) {
        return;
    }
    auto slabIt = std::find_if(slabs_.begin(), slabs_.end(), [&](const Slab &slab) {
        return slab.id == slabId;
    });
    if (slabIt == slabs_.end()) {
        return;
    }

    Slab &slab = *slabIt;
    if (slab.inFlightHandles > 0) {
        --slab.inFlightHandles;
    }
    if (slab.inFlightHandles == 0) {
        for (FreeRange &range : slab.freeRanges) {
            range.inFlight = false;
            range.availableAfterEpoch = 0;
        }
        // Coalesce any adjacent ranges that are now both completed.
        for (size_t index = 0; index + 1 < slab.freeRanges.size();) {
            if (slab.freeRanges[index].offset + slab.freeRanges[index].size == slab.freeRanges[index + 1].offset) {
                slab.freeRanges[index].size += slab.freeRanges[index + 1].size;
                slab.freeRanges.erase(slab.freeRanges.begin() + static_cast<ptrdiff_t>(index + 1));
            } else {
                ++index;
            }
        }
        if (slab.activeAllocations == 0) {
            slab.lastFreed = std::chrono::steady_clock::now();
            const uint32_t memoryType = slab.memoryTypeIndex;
            VkDeviceSize emptyBytes = 0;
            for (const Slab &other : slabs_) {
                if (other.memoryTypeIndex == memoryType && other.activeAllocations == 0 && other.inFlightHandles == 0) {
                    emptyBytes += other.size;
                }
            }
            const VkDeviceSize maxWarm = warmEmptyReserveBytes(properties_, memoryType);
            if (emptyBytes > maxWarm) {
                releaseEmptySlabs(memoryType, emptyBytes - maxWarm);
            }
        }
    }
}

} // namespace lightmorph::vulkan
