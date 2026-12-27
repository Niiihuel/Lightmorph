//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#include "Vulkan/VideoDecoding.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <mutex>

namespace lightmorph::vulkan {

namespace {

struct CurrentDevice {
    std::mutex mutex;
    std::weak_ptr<const VideoDecodingDevice> device;
};

CurrentDevice &currentDevice() {
    static CurrentDevice current;
    return current;
}

} // namespace

std::shared_ptr<const VideoDecodingDevice> videoDecodingVulkanDevice() {
    auto &current = currentDevice();
    const std::scoped_lock lock(current.mutex);
    return current.device.lock();
}

void setVideoDecodingVulkanDevice(const std::shared_ptr<const VideoDecodingDevice> &device) {
    auto &current = currentDevice();
    const std::scoped_lock lock(current.mutex);
    current.device = device;
}

#if !defined(__ANDROID__) && defined(VK_KHR_video_decode_h264) && defined(VK_KHR_video_decode_h265)
namespace {

struct Features {
    VkPhysicalDeviceSamplerYcbcrConversionFeatures planes{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SAMPLER_YCBCR_CONVERSION_FEATURES
    };
    VkPhysicalDeviceTimelineSemaphoreFeatures semaphores{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES};
    VkPhysicalDeviceSynchronization2Features barriers{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES};
    #if defined(VK_KHR_video_decode_vp9)
    VkPhysicalDeviceVideoDecodeVP9FeaturesKHR vp9{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VIDEO_DECODE_VP9_FEATURES_KHR};
    #endif
};

} // namespace

std::shared_ptr<VideoDecodingDevice> supportedVideoDecoding(
    VkPhysicalDevice physicalDevice,
    uint32_t drawingFamily,
    const std::vector<VkExtensionProperties> &extensions
) {
    const auto has = [&](const char *name) {
        return std::any_of(extensions.begin(), extensions.end(), [&](const VkExtensionProperties &extension) {
            return std::strcmp(extension.extensionName, name) == 0;
        });
    };
    if (!has(VK_KHR_VIDEO_QUEUE_EXTENSION_NAME) || !has(VK_KHR_VIDEO_DECODE_QUEUE_EXTENSION_NAME)) {
        return nullptr;
    }
    auto result = std::make_shared<VideoDecodingDevice>();
    result->physicalDevice = physicalDevice;
    result->drawingFamily = drawingFamily;
    result->extensions = {VK_KHR_VIDEO_QUEUE_EXTENSION_NAME, VK_KHR_VIDEO_DECODE_QUEUE_EXTENSION_NAME};
    const auto features = std::make_shared<Features>();
    result->features.pNext = &features->planes;
    features->planes.pNext = &features->semaphores;
    features->semaphores.pNext = &features->barriers;
    for (const char *name : {
             VK_KHR_VIDEO_DECODE_H264_EXTENSION_NAME,
             VK_KHR_VIDEO_DECODE_H265_EXTENSION_NAME,
             #if defined(VK_KHR_video_decode_av1)
             VK_KHR_VIDEO_DECODE_AV1_EXTENSION_NAME,
             #endif
             #if defined(VK_KHR_video_decode_vp9)
             VK_KHR_VIDEO_DECODE_VP9_EXTENSION_NAME,
             #endif
         }) {
        if (has(name)) {
            result->extensions.push_back(name);
        }
    }
    #if defined(VK_KHR_video_decode_vp9)
    if (has(VK_KHR_VIDEO_DECODE_VP9_EXTENSION_NAME)) {
        features->barriers.pNext = &features->vp9;
    }
    #endif
    vkGetPhysicalDeviceFeatures2(physicalDevice, &result->features);
    if (!features->planes.samplerYcbcrConversion || !features->semaphores.timelineSemaphore ||
        !features->barriers.synchronization2) {
        return nullptr;
    }
    result->features.features = {};
    result->chain = features;

    uint32_t count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice, &count, families.data());
    // shortcut: a graphics card whose only queues for computing are those that draw leaves videos to the processor,
    // share them under a lock when one is seen
    for (uint32_t family = 0; family < count; ++family) {
        const auto &properties = families[family];
        if (family == drawingFamily || properties.queueCount == 0) {
            continue;
        }
        if (properties.queueFlags & VK_QUEUE_VIDEO_DECODE_BIT_KHR) {
            if (result->decoding.count == 0) {
                result->decoding = {family, properties.queueCount};
            }
        } else if ((properties.queueFlags & VK_QUEUE_COMPUTE_BIT) && result->computing.count == 0) {
            result->computing = {family, 1};
        }
    }
    return result->decoding.count > 0 && result->computing.count > 0 ? result : nullptr;
}
#else
std::shared_ptr<VideoDecodingDevice>
supportedVideoDecoding(VkPhysicalDevice, uint32_t, const std::vector<VkExtensionProperties> &) {
    return nullptr;
}
#endif

} // namespace lightmorph::vulkan
