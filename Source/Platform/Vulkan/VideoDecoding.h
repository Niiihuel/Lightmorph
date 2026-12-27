//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#pragma once

#include <vulkan/vulkan.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace lightmorph::vulkan {

/// What a library that decodes videos on the graphics card, such as FFmpeg, has to know of the renderer's device to
/// decode with it: its pictures are drawn from where it leaves them, without passing through the host.
struct VideoDecodingDevice {
    struct Queues {
        uint32_t family = 0;
        uint32_t count = 0;
    };

    /// Of the version 1.3 at least, like the device.
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    /// Those that were enabled for it.
    std::vector<const char *> extensions;
    VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    /// The renderer draws in it: its images have to be readable there, and only the renderer submits to its queues.
    uint32_t drawingFamily = 0;
    /// Queues that the renderer does not use.
    Queues computing;
    Queues decoding;
    /// What `features` leads to.
    std::shared_ptr<const void> chain;
    /// The device and its instance, which stay while this does.
    std::shared_ptr<const void> owner;
};

/// The one of the last renderer that was made, if its graphics card decodes videos and it is still there. Any thread
/// can ask.
std::shared_ptr<const VideoDecodingDevice> videoDecodingVulkanDevice();
void setVideoDecodingVulkanDevice(const std::shared_ptr<const VideoDecodingDevice> &device);

/// What a device of `physicalDevice` that draws with `drawingFamily` needs to decode videos: `Device` enables it and
/// tells the rest. Null when it cannot.
std::shared_ptr<VideoDecodingDevice> supportedVideoDecoding(
    VkPhysicalDevice physicalDevice,
    uint32_t drawingFamily,
    const std::vector<VkExtensionProperties> &extensions
);

/// A picture that a `VideoDecodingDevice` decoded: a single image with every plane, which `VideoFrame::native` points
/// to on Linux and Windows. The frame's planes tell their sizes.
class DecodedPicture {
public:
    struct State {
        VkImage image = VK_NULL_HANDLE;
        VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
        /// A timeline semaphore. The image is free once it reaches `value`, and who uses it next waits for that.
        VkSemaphore semaphore = VK_NULL_HANDLE;
        uint64_t value = 0;
    };

    virtual ~DecodedPicture() = default;
    virtual VkDevice device() const = 0;
    /// Calls `use` with how the picture is while nobody else touches it, its decoder included. It stays as `use`
    /// leaves it, which submits what signals the new value.
    virtual void access(const std::function<void(State &)> &use) const = 0;
};

} // namespace lightmorph::vulkan
