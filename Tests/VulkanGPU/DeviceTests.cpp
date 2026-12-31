//
//  Created by ktiays on 2026/11/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Support/VulkanTestSupport.h"
#include "Vulkan/PixelFormat.h"
#include "Vulkan/SystemDrivers.h"
#include "Vulkan/UploadArena.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#if defined(__linux__)
#include <filesystem>
#include <sys/stat.h>
#endif

using namespace lightmorph;
using namespace lightmorph::vulkan;
using lightmorphtest::requireNoValidationIssues;
using lightmorphtest::sharedDevice;

namespace {

void testDeviceReportsCapabilities() {
    Device &device = sharedDevice();
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(device.physicalDevice(), &properties);
    std::printf(
        "device: %s (validation=%d)\n",
        properties.deviceName,
        device.enablesValidation() ? 1 : 0
    );
    CHECK(device.instance() != VK_NULL_HANDLE);
    CHECK(device.physicalDevice() != VK_NULL_HANDLE);
    CHECK(device.device() != VK_NULL_HANDLE);
    CHECK(device.queue() != VK_NULL_HANDLE);
    const DeviceCapabilities &capabilities = device.capabilities();
    CHECK_GREATER_EQUAL(capabilities.maxTextureDimension2D, 4096u);
    CHECK_GREATER_EQUAL(capabilities.minUniformBufferOffsetAlignment, 1u);
    CHECK_GREATER_EQUAL(capabilities.minStorageBufferOffsetAlignment, 1u);
    CHECK_EQUAL(device.validationIssueCount(), 0u);
}

void testFormatsFollowCapabilities() {
    const DeviceCapabilities &capabilities = sharedDevice().capabilities();
    const VkFormat eightBit = imageFormat(PixelFormat::BGRA8Unorm, capabilities);
    CHECK(eightBit == VK_FORMAT_B8G8R8A8_UNORM || eightBit == VK_FORMAT_R8G8B8A8_UNORM);
    CHECK_EQUAL(imageFormat(PixelFormat::RGBA16Float, capabilities), VK_FORMAT_R16G16B16A16_SFLOAT);
    CHECK_EQUAL(imageFormat(PixelFormat::Invalid, capabilities), VK_FORMAT_UNDEFINED);
    CHECK_EQUAL(corePixelFormat(eightBit), PixelFormat::BGRA8Unorm);
    CHECK_EQUAL(corePixelFormat(VK_FORMAT_R16G16B16A16_SFLOAT), PixelFormat::RGBA16Float);

    // Unsupported formats report VK_FORMAT_UNDEFINED rather than silently substituting.
    DeviceCapabilities empty;
    CHECK_EQUAL(imageFormat(PixelFormat::RGBA16Unorm, empty), VK_FORMAT_UNDEFINED);
    CHECK_EQUAL(imageFormat(PixelFormat::RGBA32Float, empty), VK_FORMAT_UNDEFINED);
}

void testDestinationPrecisionAndTexelBytes() {
    CHECK_EQUAL(destinationPrecision(VK_FORMAT_B8G8R8A8_UNORM), DestinationPrecision::Unorm8);
    CHECK_EQUAL(destinationPrecision(VK_FORMAT_R8G8B8A8_UNORM), DestinationPrecision::Unorm8);
    CHECK_EQUAL(destinationPrecision(VK_FORMAT_R16G16B16A16_UNORM), DestinationPrecision::Unorm16);
    CHECK_EQUAL(destinationPrecision(VK_FORMAT_R16G16B16A16_SFLOAT), DestinationPrecision::Float16);
    CHECK_EQUAL(destinationPrecision(VK_FORMAT_R32G32B32A32_SFLOAT), DestinationPrecision::Float32);

    CHECK_EQUAL(bytesPerPixel(VK_FORMAT_R8_UNORM), 1u);
    CHECK_EQUAL(bytesPerPixel(VK_FORMAT_R16_UNORM), 2u);
    CHECK_EQUAL(bytesPerPixel(VK_FORMAT_B8G8R8A8_UNORM), 4u);
    CHECK_EQUAL(bytesPerPixel(VK_FORMAT_R8G8B8A8_UNORM), 4u);
    CHECK_EQUAL(bytesPerPixel(VK_FORMAT_R16G16B16A16_SFLOAT), 8u);
    CHECK_EQUAL(bytesPerPixel(VK_FORMAT_R32G32B32A32_SFLOAT), 16u);
}

void testSingleChannelUploadAndReadback() {
    Device &device = sharedDevice();
    const uint64_t baseline = device.validationIssueCount();

    Image::Descriptor descriptor;
    descriptor.width = 4;
    descriptor.height = 4;
    descriptor.format = VK_FORMAT_R8_UNORM;
    descriptor.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    auto mask = Image::create(device, descriptor);
    CHECK(mask != nullptr);
    CHECK_GREATER_EQUAL(mask->allocatedBytes(), 16u);

    uint8_t written[16] = {};
    for (uint8_t index = 0; index < 16; ++index) {
        written[index] = static_cast<uint8_t>(index * 15);
    }
    CHECK(lightmorphtest::writeImageLevel(device, *mask, written, sizeof(written)));
    const auto readback = lightmorphtest::readImageLevel(device, *mask);
    CHECK(readback.has_value());
    CHECK_EQUAL(readback->bytes.size(), 16u);
    for (size_t index = 0; index < 16; ++index) {
        CHECK_EQUAL(readback->bytes[index], written[index]);
    }
    requireNoValidationIssues(baseline);
}

void testFenceGatedRetirementWaitsForSubmission() {
    Device &device = sharedDevice();
    const uint64_t baseline = device.validationIssueCount();

    // When idle with no open command buffer, retirement executes immediately.
    bool idleRetired = false;
    device.retire([&] { idleRetired = true; }, 512);
    CHECK(idleRetired);
    CHECK_EQUAL(device.retiredInFlightBytes(), 0u);

    // While a command buffer is recording, retirement waits until that submission's fence signals.
    VkCommandBuffer cmd = device.beginCommands();
    CHECK(cmd != VK_NULL_HANDLE);
    bool retired = false;
    device.retire([&] { retired = true; }, 1024);
    CHECK_FALSE(retired);

    Device::SubmissionOptions options;
    options.waitForCompletion = true;
    const uint64_t serial = device.submitCommands(cmd, options);
    CHECK_GREATER(serial, 0u);
    CHECK(retired);
    CHECK_EQUAL(device.retiredInFlightBytes(), 0u);
    requireNoValidationIssues(baseline);
}

void testReentrantRetirementInsideCleanupCallback() {
    Device &device = sharedDevice();
    const uint64_t baseline = device.validationIssueCount();

    int outerCount = 0;
    int innerCount = 0;
    int trailingCount = 0;

    VkCommandBuffer cmd = device.beginCommands();
    CHECK(cmd != VK_NULL_HANDLE);
    device.retire([&] { ++outerCount; }, 128);
    device.retire([&] {
        device.retire([&] { ++innerCount; }, 64);
    }, 256);
    device.retire([&] { ++trailingCount; }, 128);

    Device::SubmissionOptions options;
    options.waitForCompletion = true;
    const uint64_t serial = device.submitCommands(cmd, options);
    CHECK_GREATER(serial, 0u);
    CHECK_EQUAL(outerCount, 1);
    CHECK_EQUAL(innerCount, 1);
    CHECK_EQUAL(trailingCount, 1);
    CHECK_EQUAL(device.retiredInFlightBytes(), 0u);
    requireNoValidationIssues(baseline);
}

void testWorkSubmittedAheadIsNotWaitedFor() {
    Device &device = sharedDevice();
    const uint64_t baseline = device.validationIssueCount();
    CHECK(device.waitUntilIdle());

    // Only a wait or a poll takes a submission back, however soon the GPU is done with it.
    bool retired = false;
    CHECK(device.submitAhead([&](VkCommandBuffer) { device.retire([&] { retired = true; }, 64); }));
    CHECK_FALSE(retired);
    CHECK_EQUAL(device.inFlightSubmissionCount(), 1u);
    CHECK_EQUAL(device.retiredInFlightBytes(), 64u);

    CHECK(device.waitUntilIdle());
    CHECK(retired);
    CHECK_EQUAL(device.retiredInFlightBytes(), 0u);
    requireNoValidationIssues(baseline);
}

void testALargeUploadGivesItsMemoryBack() {
    Device &device = sharedDevice();
    const uint64_t baseline = device.validationIssueCount();
    constexpr size_t kChunk = 64 * 1024;
    constexpr size_t kPhoto = 1024 * 1024;
    lightmorph::vulkan::UploadArena arena(device, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, kChunk);
    const auto frame = [&](size_t bytes) {
        CHECK(static_cast<bool>(arena.allocate(bytes, 4)));
        arena.endFrame();
        return arena.bufferAllocationsAndReset();
    };
    CHECK_EQUAL(frame(kPhoto), 1u);
    CHECK_EQUAL(frame(kPhoto), 0u); // Uploads that follow one another share a chunk,
    CHECK_EQUAL(frame(256), 1u);    // which small ones do not take.
    uint64_t allocations = 0;
    for (int index = 0; index < 100; ++index) {
        allocations += frame(256);
    }
    CHECK_EQUAL(allocations, 0u);
    CHECK_EQUAL(frame(kPhoto), 1u); // It was freed once idle.
    requireNoValidationIssues(baseline);
}

void testWhatAFrameUsesOutlivesTheWorkSentAheadOfIt() {
    Device &device = sharedDevice();
    device.waitUntilIdle();
    VkCommandBuffer frame = device.beginCommands();
    CHECK(device.submitAhead([](VkCommandBuffer) {}));
    bool freed = false;
    device.retireAtEpoch([&] { freed = true; }, device.currentAllocationEpoch());
    vkQueueWaitIdle(device.queue());
    CHECK(device.submitAhead([](VkCommandBuffer) {}));
    CHECK(!freed);
    CHECK(device.submitCommands(frame) != 0);
    device.waitUntilIdle();
    CHECK(freed);
}

void testNoDriverThatMayBeNeededIsLeftOut() {
    CHECK(!driversOfVendor(0x10DE));
    for (const uint32_t other : {0x1002u, 0x8086u, 0x5143u}) {
        CHECK(driversOfVendor(other) == (DriverFilter{"VK_LOADER_DRIVERS_DISABLE", "*nv-vk*"}));
    }
}

#if defined(__linux__) && !defined(__ANDROID__)
/// Of the X server of whoever runs the tests, if there is one.
void testTheXServerTellsItsDriver() {
    const char *files = std::getenv("VK_DRIVER_FILES");
    const std::string chosen = files ? files : "";
    setenv("VK_DRIVER_FILES", chosen.c_str(), 1);
    CHECK(!systemDrivers());
    unsetenv("VK_DRIVER_FILES");
    if (const auto drivers = systemDrivers()) {
        std::printf("X11: %s\n", drivers->drivers.c_str());
        bool found = false;
        for (const auto &entry : std::filesystem::directory_iterator("/dev/dri")) {
            struct stat file{};
            found = found || (stat(entry.path().c_str(), &file) == 0 && S_ISCHR(file.st_mode) && driversOfDevice(file.st_rdev) == drivers);
        }
        CHECK(found);
    }
    if (files) {
        setenv("VK_DRIVER_FILES", chosen.c_str(), 1);
    }
}
#endif

} // namespace

int main() {
    return lightmorphtest::runTests({
        {"DeviceReportsCapabilities", testDeviceReportsCapabilities},
        {"NoDriverThatMayBeNeededIsLeftOut", testNoDriverThatMayBeNeededIsLeftOut},
#if defined(__linux__) && !defined(__ANDROID__)
        {"TheXServerTellsItsDriver", testTheXServerTellsItsDriver},
#endif
        {"FormatsFollowCapabilities", testFormatsFollowCapabilities},
        {"DestinationPrecisionAndTexelBytes", testDestinationPrecisionAndTexelBytes},
        {"SingleChannelUploadAndReadback", testSingleChannelUploadAndReadback},
        {"FenceGatedRetirementWaitsForSubmission", testFenceGatedRetirementWaitsForSubmission},
        {"ReentrantRetirementInsideCleanupCallback", testReentrantRetirementInsideCleanupCallback},
        {"WorkSubmittedAheadIsNotWaitedFor", testWorkSubmittedAheadIsNotWaitedFor},
        {"ALargeUploadGivesItsMemoryBack", testALargeUploadGivesItsMemoryBack},
        {"WhatAFrameUsesOutlivesTheWorkSentAheadOfIt", testWhatAFrameUsesOutlivesTheWorkSentAheadOfIt},
    });
}
