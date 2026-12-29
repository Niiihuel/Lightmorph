//
//  Created by niihuel on 2026/12/28.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

// How much memory images hold: what is asked of the device, and what is given back.

#include "Support/VulkanTestSupport.h"
#include <chrono>

using namespace lightmorph;
using namespace lightmorph::vulkan;
using namespace lightmorphtest;

namespace {

constexpr VkDeviceSize kMegabyte = 1024 * 1024;

/// The memory of `megabytes` of images, straight from the allocator.
ImageMemoryAllocation allocate(ImageMemoryAllocator &memory, VkDeviceSize megabytes) {
    VkMemoryRequirements requirements{megabytes * kMegabyte, 64 * 1024, ~0u};
    ImageMemoryAllocation result;
    const VkResult allocated = memory.allocate(requirements, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0, false, result);
    require(allocated == VK_SUCCESS, "no memory for a test of a few megabytes");
    return result;
}

void testLargeImagesLeaveNoHoles() {
    ImageMemoryAllocator memory;
    memory.initialize(sharedDevice().device(), sharedDevice().memoryProperties());
    allocate(memory, 6);
    allocate(memory, 6);
    CHECK_EQUAL(memory.slabBytes(), 12 * kMegabyte);
    // Small ones share.
    allocate(memory, 1);
    const VkDeviceSize shared = memory.slabBytes();
    allocate(memory, 1);
    CHECK_EQUAL(memory.slabBytes(), shared);
}

void testEmptyMemoryMakesRoomForWhatItCannotHold() {
    ImageMemoryAllocator memory;
    memory.initialize(sharedDevice().device(), sharedDevice().memoryProperties());
    memory.free(allocate(memory, 10));
    CHECK_EQUAL(memory.slabBytes(), 10 * kMegabyte);
    const ImageMemoryAllocation larger = allocate(memory, 12);
    CHECK_EQUAL(memory.slabBytes(), 12 * kMegabyte);
    // What fits is reused.
    memory.free(larger);
    allocate(memory, 11);
    CHECK_EQUAL(memory.slabBytes(), 12 * kMegabyte);
}

void testEmptyMemoryIsGivenBackAfterAWhile() {
    ImageMemoryAllocator memory;
    memory.initialize(sharedDevice().device(), sharedDevice().memoryProperties());
    allocate(memory, 5);
    const ImageMemoryAllocation first = allocate(memory, 6);
    const ImageMemoryAllocation second = allocate(memory, 7);
    memory.free(first);
    memory.free(second);
    const auto now = std::chrono::steady_clock::now();
    memory.releaseIdleSlab(now);
    CHECK_EQUAL(memory.slabBytes(), 18 * kMegabyte);
    // One for each frame.
    memory.releaseIdleSlab(now + std::chrono::seconds(2));
    CHECK_EQUAL(memory.slabBytes(), 12 * kMegabyte);
    memory.releaseIdleSlab(now + std::chrono::seconds(2));
    memory.releaseIdleSlab(now + std::chrono::seconds(2));
    CHECK_EQUAL(memory.slabBytes(), 5 * kMegabyte);
}

} // namespace

int main() {
    return runTests({
        {"LargeImagesLeaveNoHoles", testLargeImagesLeaveNoHoles},
        {"EmptyMemoryMakesRoomForWhatItCannotHold", testEmptyMemoryMakesRoomForWhatItCannotHold},
        {"EmptyMemoryIsGivenBackAfterAWhile", testEmptyMemoryIsGivenBackAfterAWhile},
    });
}
