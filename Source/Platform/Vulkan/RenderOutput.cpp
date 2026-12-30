//
//  Created by ktiays on 2026/11/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Vulkan/RenderOutput.h"
#include "Vulkan/FrameEncoder.h"
#include "Vulkan/PixelFormat.h"
#include "Vulkan/Surface.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <span>
#include <utility>

#if defined(__ANDROID__)
#include <android/native_window.h>
#include <malloc.h>
#include <vulkan/vulkan_android.h>
#endif

namespace lightmorph::vulkan {

namespace {

const uint32_t kPresentRotateVertSpv[] =
    #include "Shaders/PresentRotate.vert.inc"
    ;

const uint32_t kPresentRotateFragSpv[] =
    #include "Shaders/PresentRotate.frag.inc"
    ;

/// How long a frame waits for the window system to give an image back, in nanoseconds: some refreshes of a
/// slow display. A window that is not shown may never get one, and the host has other windows to draw.
constexpr uint64_t kAcquireTimeout = 100'000'000;

struct PresentPushConstants {
    uint32_t transform = 0;
    uint32_t dstWidth = 0;
    uint32_t dstHeight = 0;
};

} // namespace

OffscreenOutput::OffscreenOutput(
    Device &device,
    uint32_t width,
    uint32_t height,
    VkFormat format
)
    : width_(width),
      height_(height),
      format_(format != VK_FORMAT_UNDEFINED ? format : imageFormat(PixelFormat::BGRA8Unorm, device.capabilities())) {
    Image::Descriptor descriptor{};
    descriptor.width = width;
    descriptor.height = height;
    descriptor.format = format_;
    descriptor.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
        VK_IMAGE_USAGE_SAMPLED_BIT |
        VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
        VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (device.capabilities().readsOwnAttachment()) {
        descriptor.usage |= VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT;
    }
    descriptor.mipLevelCount = 1;
    image_ = Image::create(device, descriptor);
}

WindowOutput::WindowOutput(Device &device)
    : device_(device),
      rotateVert_(device.device()),
      rotateFrag_(device.device()) {
    constexpr size_t kAcquireSlots = 4;
    acquireSemaphores_.resize(kAcquireSlots, VK_NULL_HANDLE);
    VkSemaphoreCreateInfo semInfo{};
    semInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    for (VkSemaphore &semaphore : acquireSemaphores_) {
        vkCreateSemaphore(device_.device(), &semInfo, nullptr, &semaphore);
    }
    if (device_.capabilities().supportsPresentationTime) {
        getPastPresentationTiming_ = reinterpret_cast<PFN_vkGetPastPresentationTimingGOOGLE>(
            vkGetDeviceProcAddr(device_.device(), "vkGetPastPresentationTimingGOOGLE")
        );
    }
}

WindowOutput::~WindowOutput() {
    detachWindow();
    VkDevice vkDevice = device_.device();
    for (VkSemaphore semaphore : acquireSemaphores_) {
        if (semaphore != VK_NULL_HANDLE) {
            vkDestroySemaphore(vkDevice, semaphore, nullptr);
        }
    }
    for (auto &[key, entry] : rotatePipelines_) {
        if (entry.pipeline != VK_NULL_HANDLE) {
            vkDestroyPipeline(vkDevice, entry.pipeline, nullptr);
        }
        if (entry.renderPass != VK_NULL_HANDLE) {
            vkDestroyRenderPass(vkDevice, entry.renderPass, nullptr);
        }
    }
    if (rotatePipelineLayout_ != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(vkDevice, rotatePipelineLayout_, nullptr);
    }
    if (rotateSetLayout_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(vkDevice, rotateSetLayout_, nullptr);
    }
}

#if defined(__ANDROID__)
bool WindowOutput::attachWindow(ANativeWindow *window) {
    if (window_ == window && surface_ != VK_NULL_HANDLE) {
        return true;
    }
    detachWindow();
    if (!window) {
        return false;
    }
    ANativeWindow_acquire(window);
    window_ = window;
    requestedWidth_ = ANativeWindow_getWidth(window_);
    requestedHeight_ = ANativeWindow_getHeight(window_);

    VkAndroidSurfaceCreateInfoKHR surfaceInfo{};
    surfaceInfo.sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR;
    surfaceInfo.window = window_;
    if (vkCreateAndroidSurfaceKHR(device_.instance(), &surfaceInfo, nullptr, &surface_) != VK_SUCCESS) {
        gate_.report(DiagnosticLevel::Error, "VulkanSwapchain", "Failed to create Android VkSurfaceKHR");
        ANativeWindow_release(window_);
        window_ = nullptr;
        return false;
    }
    return attachCreatedSurface();
}
#else
bool WindowOutput::attachSurface(VkSurfaceKHR surface, int32_t width, int32_t height) {
    if (surface_ == surface && surface_ != VK_NULL_HANDLE) {
        resize(width, height);
        return true;
    }
    detachWindow();
    if (surface == VK_NULL_HANDLE) {
        return false;
    }
    surface_ = surface;
    requestedWidth_ = width;
    requestedHeight_ = height;
    return attachCreatedSurface();
}
#endif

VkExtent2D WindowOutput::windowSize() const {
#if defined(__ANDROID__)
    if (window_ != nullptr) {
        const int32_t width = ANativeWindow_getWidth(window_);
        const int32_t height = ANativeWindow_getHeight(window_);
        return {static_cast<uint32_t>(std::max(width, 0)), static_cast<uint32_t>(std::max(height, 0))};
    }
#endif
    return {static_cast<uint32_t>(std::max(requestedWidth_, 0)), static_cast<uint32_t>(std::max(requestedHeight_, 0))};
}

bool WindowOutput::attachCreatedSurface() {
    if (std::find(acquireSemaphores_.begin(), acquireSemaphores_.end(), VkSemaphore(VK_NULL_HANDLE)) != acquireSemaphores_.end()) {
        detachWindow();
        return false;
    }
    if (!device_.supportsSurface(surface_)) {
        gate_.report(DiagnosticLevel::Error, "VulkanSwapchain", "Selected queue family does not support presentation");
        detachWindow();
        return false;
    }
    needsSwapchainRecreation_ = true;
    return recreateSwapchain();
}

void WindowOutput::detachWindow() {
    const bool hadSurface = surface_ != VK_NULL_HANDLE;
    dropAcquiredImage();
    device_.waitUntilIdle();
    collectRetiredSwapchains(true);
    destroySwapchainImmediate();
#if defined(__ANDROID__)
    if (surface_ != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(device_.instance(), surface_, nullptr);
    }
    if (window_ != nullptr) {
        ANativeWindow_release(window_);
        window_ = nullptr;
    }
#endif
    surface_ = VK_NULL_HANDLE;
    physicalExtent_ = {0, 0};
    windowExtent_ = {0, 0};
    requestedWidth_ = 0;
    requestedHeight_ = 0;
    needsSwapchainRecreation_ = false;
    status_ = OutputStatus::Ready;
    if (hadSurface) {
        LIGHTMORPH_TRACE("VulkanSwapchain", "Surface detached");
    }
}

void WindowOutput::resize(int32_t width, int32_t height) {
    if (width <= 0 || height <= 0) {
        return;
    }
    if (width != requestedWidth_ || height != requestedHeight_) {
        requestedWidth_ = width;
        requestedHeight_ = height;
        needsSwapchainRecreation_ = true;
    }
}

void WindowOutput::setOpaque(bool opaque) {
    needsSwapchainRecreation_ = needsSwapchainRecreation_ || opaque != opaque_;
    opaque_ = opaque;
}

void WindowOutput::setPacedByHost(bool paced) {
    needsSwapchainRecreation_ = needsSwapchainRecreation_ || paced != pacedByHost_;
    pacedByHost_ = paced;
}

VkPresentModeKHR WindowOutput::presentMode() const {
    uint32_t count = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(device_.physicalDevice(), surface_, &count, nullptr);
    std::vector<VkPresentModeKHR> modes(count);
    vkGetPhysicalDeviceSurfacePresentModesKHR(device_.physicalDevice(), surface_, &count, modes.data());
    const bool replaces = std::ranges::find(modes, VK_PRESENT_MODE_MAILBOX_KHR) != modes.end();
    return pacedByHost_ && replaces ? VK_PRESENT_MODE_MAILBOX_KHR : VK_PRESENT_MODE_FIFO_KHR;
}

bool WindowOutput::refreshSize(bool forceRecreate) {
    if (surface_ == VK_NULL_HANDLE) {
        return false;
    }
    const VkExtent2D size = windowSize();
    const int32_t width = static_cast<int32_t>(size.width);
    const int32_t height = static_cast<int32_t>(size.height);
    if (width <= 0 || height <= 0) {
        return false;
    }
    VkSurfaceCapabilitiesKHR liveCaps{};
    const bool hasCaps = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(
        device_.physicalDevice(),
        surface_,
        &liveCaps
    ) == VK_SUCCESS;
    const auto liveExtent = hasCaps ? surfaceImageExtent(liveCaps, width, height) : std::nullopt;
    const bool unchanged = !forceRecreate &&
        swapchain_ != VK_NULL_HANDLE &&
        !needsSwapchainRecreation_ &&
        width == requestedWidth_ &&
        height == requestedHeight_ &&
        hasCaps &&
        liveCaps.currentTransform == surfaceTransform_ &&
        liveExtent &&
        liveExtent->width == physicalExtent_.width &&
        liveExtent->height == physicalExtent_.height;
    requestedWidth_ = width;
    requestedHeight_ = height;
    if (unchanged) {
        return true;
    }
    return recreateSwapchain();
}

void WindowOutput::destroySwapchainImmediate() {
    VkDevice vkDevice = device_.device();
    swapchainImages_.clear();
    swapchainHandles_.clear();
    for (size_t index = 0; index < presentFences_.size(); ++index) {
        const VkFence fence = presentFences_[index];
        if (fence != VK_NULL_HANDLE) {
            // The fence of an image that was never presented never signals.
            if (presentFenceArmed_[index]) {
                vkWaitForFences(vkDevice, 1, &fence, VK_TRUE, UINT64_MAX);
            }
            vkDestroyFence(vkDevice, fence, nullptr);
        }
    }
    presentFences_.clear();
    presentFenceArmed_.clear();
    for (VkSemaphore semaphore : renderFinishedSemaphores_) {
        if (semaphore != VK_NULL_HANDLE) {
            vkDestroySemaphore(vkDevice, semaphore, nullptr);
        }
    }
    renderFinishedSemaphores_.clear();
    for (VkImageView view : swapchainViews_) {
        if (view != VK_NULL_HANDLE) {
            vkDestroyImageView(vkDevice, view, nullptr);
        }
    }
    swapchainViews_.clear();
    if (swapchain_ != VK_NULL_HANDLE) {
        vkDestroySwapchainKHR(vkDevice, swapchain_, nullptr);
        swapchain_ = VK_NULL_HANDLE;
    }
    firstPresentedIndex_ = -1;
    currentGenerationClearedOld_ = false;
}

void WindowOutput::collectRetiredSwapchains(bool waitAll) {
    VkDevice vkDevice = device_.device();
    auto it = retiredSwapchains_.begin();
    while (it != retiredSwapchains_.end()) {
        bool ready = waitAll;
        if (!it->presentFences.empty()) {
            bool allSignaled = true;
            for (VkFence fence : it->presentFences) {
                if (fence == VK_NULL_HANDLE) {
                    continue;
                }
                if (waitAll) {
                    vkWaitForFences(vkDevice, 1, &fence, VK_TRUE, UINT64_MAX);
                } else if (vkGetFenceStatus(vkDevice, fence) != VK_SUCCESS) {
                    allSignaled = false;
                    break;
                }
            }
            ready = waitAll || allSignaled;
        } else if (currentGenerationClearedOld_) {
            ready = true;
        }
        if (!ready) {
            ++it;
            continue;
        }
        for (VkFence fence : it->presentFences) {
            if (fence != VK_NULL_HANDLE) {
                vkDestroyFence(vkDevice, fence, nullptr);
            }
        }
        for (VkSemaphore semaphore : it->renderFinishedSemaphores) {
            if (semaphore != VK_NULL_HANDLE) {
                vkDestroySemaphore(vkDevice, semaphore, nullptr);
            }
        }
        for (VkImageView view : it->views) {
            if (view != VK_NULL_HANDLE) {
                vkDestroyImageView(vkDevice, view, nullptr);
            }
        }
        if (it->swapchain != VK_NULL_HANDLE) {
            vkDestroySwapchainKHR(vkDevice, it->swapchain, nullptr);
        }
        it = retiredSwapchains_.erase(it);
    }
}

void WindowOutput::retireSwapchain() {
    if (swapchain_ == VK_NULL_HANDLE) {
        return;
    }
    RetiredSwapchain retired;
    retired.swapchain = std::exchange(swapchain_, VK_NULL_HANDLE);
    retired.views = std::move(swapchainViews_);
    retired.renderFinishedSemaphores = std::move(renderFinishedSemaphores_);
    for (size_t i = 0; i < presentFences_.size(); ++i) {
        if (i < presentFenceArmed_.size() && presentFenceArmed_[i]) {
            retired.presentFences.push_back(presentFences_[i]);
        } else if (presentFences_[i] != VK_NULL_HANDLE) {
            vkDestroyFence(device_.device(), presentFences_[i], nullptr);
        }
    }
    presentFences_.clear();
    presentFenceArmed_.clear();
    retiredSwapchains_.push_back(std::move(retired));
}

/// Lets go of an image acquired and not drawn. Its semaphore is signaled: a submission of nothing waits on
/// it, and it can serve again.
void WindowOutput::dropAcquiredImage() {
    if (!std::exchange(hasAcquiredImage_, false)) {
        return;
    }
    const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo info{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    info.waitSemaphoreCount = 1;
    info.pWaitSemaphores = &activeAcquireSemaphore_;
    info.pWaitDstStageMask = &stage;
    device_.noting(vkQueueSubmit(device_.queue(), 1, &info, VK_NULL_HANDLE));
    activeAcquireSemaphore_ = VK_NULL_HANDLE;
}

rendering::PixelBounds WindowOutput::wholeImage() const {
    return {0, 0, int32_t(physicalExtent_.width), int32_t(physicalExtent_.height)};
}

rendering::DamageRegion WindowOutput::staleRegion(const rendering::DamageRegion &changed) {
    if (!hasAcquiredImage_) {
        return changed;
    }
    const auto add = [&](rendering::DamageRegion &region) {
        region.add(changed);
        // A scene may be larger than its window while the window changes size.
        region.intersect(wholeImage());
        region.coalesce(rendering::DamageRegion::kMaxDrawnRects);
    };
    std::for_each(staleRegions_.begin(), staleRegions_.end(), add);
    add(unpresentedRegion_);
    return std::exchange(staleRegions_[acquiredIndex_], {});
}

bool WindowOutput::recreateSwapchain() {
    if (surface_ == VK_NULL_HANDLE) {
        return false;
    }
    const VkExtent2D size = windowSize();
    const int32_t width = requestedWidth_ > 0 ? requestedWidth_ : static_cast<int32_t>(size.width);
    const int32_t height = requestedHeight_ > 0 ? requestedHeight_ : static_cast<int32_t>(size.height);
    if (width <= 0 || height <= 0) {
        return false;
    }

    VkSurfaceCapabilitiesKHR capabilities{};
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device_.physicalDevice(), surface_, &capabilities) != VK_SUCCESS) {
        return false;
    }

    const VkPresentModeKHR mode = presentMode();
    void *swapchainNext = nullptr;
    #if defined( VK_EXT_swapchain_maintenance1 )
    // Asked without a mode, the least count is that of the most demanding one: four images for FIFO, which needs three.
    VkSwapchainPresentModesCreateInfoEXT onlyMode{VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_MODES_CREATE_INFO_EXT};
    onlyMode.presentModeCount = 1;
    onlyMode.pPresentModes = &mode;
    if (device_.capabilities().supportsPresentationFences) {
        const auto query = reinterpret_cast<PFN_vkGetPhysicalDeviceSurfaceCapabilities2KHR>(
            vkGetInstanceProcAddr(device_.instance(), "vkGetPhysicalDeviceSurfaceCapabilities2KHR")
        );
        VkSurfacePresentModeEXT asked{VK_STRUCTURE_TYPE_SURFACE_PRESENT_MODE_EXT};
        asked.presentMode = mode;
        VkPhysicalDeviceSurfaceInfo2KHR info{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SURFACE_INFO_2_KHR};
        info.pNext = &asked;
        info.surface = surface_;
        VkSurfaceCapabilities2KHR answer{VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_2_KHR};
        if (query && query(device_.physicalDevice(), &info, &answer) == VK_SUCCESS) {
            capabilities.minImageCount = answer.surfaceCapabilities.minImageCount;
            capabilities.maxImageCount = answer.surfaceCapabilities.maxImageCount;
            swapchainNext = &onlyMode;
        }
    }
    #endif

    uint32_t formatCount = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(device_.physicalDevice(), surface_, &formatCount, nullptr);
    if (formatCount == 0) {
        return false;
    }
    std::vector<VkSurfaceFormatKHR> formats(formatCount);
    vkGetPhysicalDeviceSurfaceFormatsKHR(device_.physicalDevice(), surface_, &formatCount, formats.data());

    const auto chosenFormat = surfaceColorFormat(formats);
    const auto chosenExtent = surfaceImageExtent(capabilities, width, height);
    const auto chosenCount = surfaceImageCount(capabilities);
    if (!chosenFormat || !chosenExtent || !chosenCount) {
        gate_.report(DiagnosticLevel::Error, "VulkanSwapchain", "Surface capabilities or formats did not satisfy contract");
        return false;
    }

    VkImageUsageFlags imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if ((capabilities.supportedUsageFlags & VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT) != 0 &&
        device_.capabilities().readsOwnAttachment()) {
        imageUsage |= VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT;
    }
    if ((capabilities.supportedUsageFlags & VK_IMAGE_USAGE_SAMPLED_BIT) != 0) {
        imageUsage |= VK_IMAGE_USAGE_SAMPLED_BIT;
    }
    if ((capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0) {
        imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    }
    if ((capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) != 0) {
        imageUsage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    }

    VkSwapchainKHR oldSwapchain = swapchain_;

    VkSwapchainCreateInfoKHR createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    createInfo.pNext = swapchainNext;
    createInfo.surface = surface_;
    createInfo.minImageCount = *chosenCount;
    createInfo.imageFormat = chosenFormat->format;
    createInfo.imageColorSpace = chosenFormat->colorSpace;
    createInfo.imageExtent = *chosenExtent;
    createInfo.imageArrayLayers = 1;
    createInfo.imageUsage = imageUsage;
    createInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    createInfo.preTransform = capabilities.currentTransform;
    createInfo.compositeAlpha = surfaceCompositeAlpha(capabilities.supportedCompositeAlpha, opaque_);
    createInfo.presentMode = mode;
    // The images keep what they show: a frame copies only what changed since (`staleRegion`).
    createInfo.clipped = VK_FALSE;
    createInfo.oldSwapchain = oldSwapchain;

    dropAcquiredImage();
    VkSwapchainKHR newSwapchain = VK_NULL_HANDLE;
    #if defined(__ANDROID__)
    // shortcut: it leaves off what an application had turned on for itself, which cannot be asked, and does nothing
    // before Android 12. Draw through an image of the engine's own if an older one is seen to end there.
    const bool zeroesHeap = device_.capabilities().leavesWindowImagesUnset;
    if (zeroesHeap) {
        mallopt(M_BIONIC_ZERO_INIT, 1);
    }
    #endif
    const VkResult created = device_.noting(vkCreateSwapchainKHR(device_.device(), &createInfo, nullptr, &newSwapchain));
    #if defined(__ANDROID__)
    if (zeroesHeap) {
        mallopt(M_BIONIC_ZERO_INIT, 0);
    }
    #endif
    // The old one is retired even when the new one cannot be made.
    retireSwapchain();
    if (created != VK_SUCCESS) {
        status_ = created == VK_ERROR_SURFACE_LOST_KHR ? OutputStatus::SurfaceLost : status_;
        gate_.report(DiagnosticLevel::Error, "VulkanSwapchain", "vkCreateSwapchainKHR failed");
        return false;
    }

    swapchain_ = newSwapchain;
    surfaceFormat_ = *chosenFormat;
    surfaceTransform_ = capabilities.currentTransform;
    physicalExtent_ = *chosenExtent;
    windowExtent_ = surfaceWindowExtent(physicalExtent_, surfaceTransform_);
    firstPresentedIndex_ = -1;
    currentGenerationClearedOld_ = false;

    uint32_t imageCount = 0;
    vkGetSwapchainImagesKHR(device_.device(), swapchain_, &imageCount, nullptr);
    swapchainHandles_.resize(imageCount);
    vkGetSwapchainImagesKHR(device_.device(), swapchain_, &imageCount, swapchainHandles_.data());

    swapchainViews_.assign(imageCount, VK_NULL_HANDLE);
    swapchainImages_.clear();
    swapchainImages_.reserve(imageCount);
    renderFinishedSemaphores_.assign(imageCount, VK_NULL_HANDLE);
    presentFences_.clear();
    presentFenceArmed_.clear();

    const bool usePresentFences = device_.capabilities().supportsPresentationFences;
    if (!loggedFenceMode_) {
        loggedFenceMode_ = true;
        if (usePresentFences) {
            LIGHTMORPH_TRACE("VulkanSwapchain", "Presentation fences enabled");
        } else {
            LIGHTMORPH_TRACE("VulkanSwapchain", "Presentation fences unavailable; retiring swapchains after successor reacquisition");
        }
    }
    if (usePresentFences) {
        presentFences_.assign(imageCount, VK_NULL_HANDLE);
        presentFenceArmed_.assign(imageCount, false);
    }

    VkSemaphoreCreateInfo semInfo{};
    semInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;

    for (uint32_t i = 0; i < imageCount; ++i) {
        VkImageViewCreateInfo viewInfo{};
        viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        viewInfo.image = swapchainHandles_[i];
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = surfaceFormat_.format;
        viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        viewInfo.subresourceRange.baseMipLevel = 0;
        viewInfo.subresourceRange.levelCount = 1;
        viewInfo.subresourceRange.baseArrayLayer = 0;
        viewInfo.subresourceRange.layerCount = 1;
        if (vkCreateImageView(device_.device(), &viewInfo, nullptr, &swapchainViews_[i]) != VK_SUCCESS) {
            destroySwapchainImmediate();
            return false;
        }
        if (vkCreateSemaphore(device_.device(), &semInfo, nullptr, &renderFinishedSemaphores_[i]) != VK_SUCCESS ||
            (usePresentFences && vkCreateFence(device_.device(), &fenceInfo, nullptr, &presentFences_[i]) != VK_SUCCESS)) {
            destroySwapchainImmediate();
            return false;
        }

        Image::Descriptor desc{};
        desc.width = physicalExtent_.width;
        desc.height = physicalExtent_.height;
        desc.format = surfaceFormat_.format;
        desc.usage = imageUsage;
        desc.mipLevelCount = 1;
        swapchainImages_.push_back(Image::wrapExternal(
            device_,
            swapchainHandles_[i],
            swapchainViews_[i],
            desc,
            VK_IMAGE_LAYOUT_UNDEFINED
        ));
    }

    staleRegions_.assign(imageCount, rendering::DamageRegion(wholeImage()));
    unpresentedRegion_ = rendering::DamageRegion(wholeImage());
    needsSwapchainRecreation_ = false;
    status_ = OutputStatus::Ready;
    return true;
}

/// The acquired image, for a frame to draw. It holds what it was last presented with unless it lacks all of
/// the frame.
std::shared_ptr<Image> WindowOutput::acquiredDrawable() {
    const std::shared_ptr<Image> &drawable = swapchainImages_[acquiredIndex_];
    drawable->setMipState(
        0,
        {
            staleRegions_[acquiredIndex_].covers(wholeImage()) ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
            0
        }
    );
    return drawable;
}

std::shared_ptr<Image> WindowOutput::acquireDrawable() {
    if (surface_ == VK_NULL_HANDLE) {
        return nullptr;
    }

    if (swapchain_ == VK_NULL_HANDLE || needsSwapchainRecreation_) {
        if (!recreateSwapchain()) {
            return nullptr;
        }
    }

    collectRetiredSwapchains(false);
    if (hasAcquiredImage_) {
        return acquiredDrawable();
    }

    for (int attempt = 0; attempt < 2; ++attempt) {
        VkSemaphore acquireSem = acquireSemaphores_[acquireSlot_];
        uint32_t index = 0;
        const VkResult result = device_.noting(vkAcquireNextImageKHR(
            device_.device(),
            swapchain_,
            kAcquireTimeout,
            acquireSem,
            VK_NULL_HANDLE,
            &index
        ));
        status_ = result == VK_TIMEOUT || result == VK_NOT_READY ? OutputStatus::Busy
            : result == VK_ERROR_SURFACE_LOST_KHR ? OutputStatus::SurfaceLost
                                                  : OutputStatus::Ready;
        if (result == VK_ERROR_OUT_OF_DATE_KHR) {
            needsSwapchainRecreation_ = true;
            if (!recreateSwapchain()) {
                return nullptr;
            }
            continue;
        }
        if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
            return nullptr;
        }
        if (result == VK_SUBOPTIMAL_KHR) {
            needsSwapchainRecreation_ = true;
        }

        acquireSlot_ = (acquireSlot_ + 1) % acquireSemaphores_.size();
        acquiredIndex_ = index;
        activeAcquireSemaphore_ = acquireSem;
        hasAcquiredImage_ = true;

        if (index < presentFences_.size() && presentFenceArmed_[index]) {
            vkWaitForFences(device_.device(), 1, &presentFences_[index], VK_TRUE, UINT64_MAX);
            vkResetFences(device_.device(), 1, &presentFences_[index]);
            presentFenceArmed_[index] = false;
        }
        if (firstPresentedIndex_ == static_cast<int32_t>(index)) {
            currentGenerationClearedOld_ = true;
            collectRetiredSwapchains(false);
        }

        return acquiredDrawable();
    }
    return nullptr;
}

Device::SubmissionOptions WindowOutput::submissionOptions() const {
    Device::SubmissionOptions options{};
    if (hasAcquiredImage_) {
        options.waitSemaphore = activeAcquireSemaphore_;
        options.waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
        options.signalSemaphore = renderFinishedSemaphores_[acquiredIndex_];
    }
    return options;
}

void WindowOutput::cancelAcquire() {
    // What a frame that was not submitted meant to draw into it is not there.
    if (hasAcquiredImage_) {
        staleRegions_[acquiredIndex_] = rendering::DamageRegion(wholeImage());
    }
}

bool WindowOutput::present() {
    if (!hasAcquiredImage_ || swapchain_ == VK_NULL_HANDLE) {
        return false;
    }
    if (const uint64_t announced = announcedSize_; announced && announced != packedSize(requestedWidth_, requestedHeight_)) {
        // The image is drawn and goes away with its swapchain, once the graphics card is done with it.
        vkQueueWaitIdle(device_.queue());
        hasAcquiredImage_ = false;
        activeAcquireSemaphore_ = VK_NULL_HANDLE;
        needsSwapchainRecreation_ = true;
        return false;
    }

    VkSemaphore waitSemaphore = renderFinishedSemaphores_[acquiredIndex_];
    VkPresentInfoKHR presentInfo{};
    presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores = &waitSemaphore;
    presentInfo.swapchainCount = 1;
    presentInfo.pSwapchains = &swapchain_;
    presentInfo.pImageIndices = &acquiredIndex_;

    VkSwapchainPresentFenceInfoEXT fenceInfo{};
    VkFence presentFence = VK_NULL_HANDLE;
    if (acquiredIndex_ < presentFences_.size() && presentFences_[acquiredIndex_] != VK_NULL_HANDLE) {
        presentFence = presentFences_[acquiredIndex_];
        fenceInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_EXT;
        fenceInfo.swapchainCount = 1;
        fenceInfo.pFences = &presentFence;
        presentInfo.pNext = &fenceInfo;
        presentFenceArmed_[acquiredIndex_] = true;
    }

    // The window system composes again only what changed. No rectangles would mean everything.
    std::vector<VkRectLayerKHR> rectangles;
    for (const rendering::PixelBounds &rect : unpresentedRegion_.rects()) {
        rectangles.push_back({{rect.x, rect.y}, {static_cast<uint32_t>(rect.width), static_cast<uint32_t>(rect.height)}, 0});
    }
    if (rectangles.empty()) {
        rectangles.push_back({{0, 0}, {1, 1}, 0});
    }
    const VkPresentRegionKHR region{static_cast<uint32_t>(rectangles.size()), rectangles.data()};
    VkPresentRegionsKHR regions{VK_STRUCTURE_TYPE_PRESENT_REGIONS_KHR, presentInfo.pNext, 1, &region};
    if (device_.capabilities().supportsIncrementalPresent && !needsPreRotation()) {
        presentInfo.pNext = &regions;
    }

    const PresentationTime refresh = std::exchange(presentationTime_, {});
    VkPresentTimeGOOGLE time{};
    if (getPastPresentationTiming_ && refresh.interval != 0) {
        std::array<VkPastPresentationTimingGOOGLE, 16> shown;
        uint32_t count = static_cast<uint32_t>(shown.size());
        if (getPastPresentationTiming_(device_.device(), swapchain_, &count, shown.data()) < 0) {
            count = 0;
        }
        const auto now = std::chrono::steady_clock::now().time_since_epoch();
        time = pacer_.next(
            refresh,
            static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count()),
            std::span(shown).first(count)
        );
    }
    const VkPresentTimesInfoGOOGLE times{VK_STRUCTURE_TYPE_PRESENT_TIMES_INFO_GOOGLE, presentInfo.pNext, 1, &time};
    if (time.desiredPresentTime != 0) {
        presentInfo.pNext = &times;
    }

    const VkResult result = device_.noting(vkQueuePresentKHR(device_.queue(), &presentInfo));
    hasAcquiredImage_ = false;
    activeAcquireSemaphore_ = VK_NULL_HANDLE;

    if (firstPresentedIndex_ < 0 && (result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR)) {
        firstPresentedIndex_ = static_cast<int32_t>(acquiredIndex_);
    }

    if (result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR) {
        unpresentedRegion_.clear();
    }
    if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) {
        needsSwapchainRecreation_ = true;
    } else if (result == VK_ERROR_SURFACE_LOST_KHR) {
        status_ = OutputStatus::SurfaceLost;
    } else if (result != VK_SUCCESS && presentFence != VK_NULL_HANDLE) {
        // After the two errors above the presentation counts as queued, and signals its fence.
        presentFenceArmed_[acquiredIndex_] = false;
    }
    return result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR;
}

bool WindowOutput::ensureRotateResources() {
    if (initializedRotate_) {
        return rotatePipelineLayout_ != VK_NULL_HANDLE;
    }
    initializedRotate_ = true;
    if (rotateVert_.create(std::span<const uint32_t>(kPresentRotateVertSpv)) != VK_SUCCESS ||
        rotateFrag_.create(std::span<const uint32_t>(kPresentRotateFragSpv)) != VK_SUCCESS) {
        return false;
    }

    VkDescriptorSetLayoutBinding binding{};
    binding.binding = 0;
    binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binding.descriptorCount = 1;
    binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo setInfo{};
    setInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    setInfo.bindingCount = 1;
    setInfo.pBindings = &binding;
    if (vkCreateDescriptorSetLayout(device_.device(), &setInfo, nullptr, &rotateSetLayout_) != VK_SUCCESS) {
        return false;
    }

    VkPushConstantRange pushRange{};
    pushRange.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    pushRange.offset = 0;
    pushRange.size = sizeof(PresentPushConstants);

    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &rotateSetLayout_;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &pushRange;
    if (vkCreatePipelineLayout(device_.device(), &layoutInfo, nullptr, &rotatePipelineLayout_) != VK_SUCCESS) {
        return false;
    }
    return true;
}

const WindowOutput::RotatePipeline *WindowOutput::rotatePipelineForFormat(VkFormat format) {
    const uint32_t key = static_cast<uint32_t>(format);
    const auto found = rotatePipelines_.find(key);
    if (found != rotatePipelines_.end()) {
        return &found->second;
    }
    if (!ensureRotateResources()) {
        return nullptr;
    }

    VkAttachmentDescription attachment{};
    attachment.format = format;
    attachment.samples = VK_SAMPLE_COUNT_1_BIT;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    attachment.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    attachment.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkAttachmentReference colorRef{};
    colorRef.attachment = 0;
    colorRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &colorRef;

    VkRenderPassCreateInfo rpInfo{};
    rpInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rpInfo.attachmentCount = 1;
    rpInfo.pAttachments = &attachment;
    rpInfo.subpassCount = 1;
    rpInfo.pSubpasses = &subpass;

    RotatePipeline entry{};
    if (vkCreateRenderPass(device_.device(), &rpInfo, nullptr, &entry.renderPass) != VK_SUCCESS) {
        return nullptr;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = rotateVert_.handle();
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = rotateFrag_.handle();
    stages[1].pName = "main";

    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo viewportState{};
    viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportState.viewportCount = 1;
    viewportState.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rasterization{};
    rasterization.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterization.polygonMode = VK_POLYGON_MODE_FILL;
    rasterization.cullMode = VK_CULL_MODE_NONE;
    rasterization.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rasterization.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo multisample{};
    multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineColorBlendAttachmentState blendAttachment{};
    blendAttachment.colorWriteMask =
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

    VkPipelineColorBlendStateCreateInfo colorBlend{};
    colorBlend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    colorBlend.attachmentCount = 1;
    colorBlend.pAttachments = &blendAttachment;

    const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamicState{};
    dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamicState.dynamicStateCount = 2;
    dynamicState.pDynamicStates = dynamicStates;

    VkGraphicsPipelineCreateInfo pipelineInfo{};
    pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipelineInfo.stageCount = 2;
    pipelineInfo.pStages = stages;
    pipelineInfo.pVertexInputState = &vertexInput;
    pipelineInfo.pInputAssemblyState = &inputAssembly;
    pipelineInfo.pViewportState = &viewportState;
    pipelineInfo.pRasterizationState = &rasterization;
    pipelineInfo.pMultisampleState = &multisample;
    pipelineInfo.pColorBlendState = &colorBlend;
    pipelineInfo.pDynamicState = &dynamicState;
    pipelineInfo.layout = rotatePipelineLayout_;
    pipelineInfo.renderPass = entry.renderPass;
    pipelineInfo.subpass = 0;

    if (vkCreateGraphicsPipelines(device_.device(), device_.pipelineCache(), 1, &pipelineInfo, nullptr, &entry.pipeline) !=
        VK_SUCCESS) {
        vkDestroyRenderPass(device_.device(), entry.renderPass, nullptr);
        return nullptr;
    }

    auto [inserted, _] = rotatePipelines_.emplace(key, entry);
    return &inserted->second;
}

bool WindowOutput::encodePreRotation(
    VkCommandBuffer cmd,
    DescriptorArena &descriptors,
    Image &logicalSource,
    Image &physicalSwapchain
) {
    const RotatePipeline *pipeline = rotatePipelineForFormat(physicalSwapchain.format());
    if (!pipeline) {
        return false;
    }

    FrameEncoder::transitionImageLevels(
        cmd,
        *logicalSource.root(),
        0,
        1,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        VK_ACCESS_SHADER_READ_BIT,
        true
    );
    FrameEncoder::transitionImageLevels(
        cmd,
        *physicalSwapchain.root(),
        0,
        1,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
        false
    );

    VkFramebuffer framebuffer = physicalSwapchain.framebuffer(pipeline->renderPass, 0);
    if (framebuffer == VK_NULL_HANDLE) {
        return false;
    }

    const VkSampler nearestSampler = device_.sampler(
        VK_FILTER_NEAREST,
        VK_FILTER_NEAREST,
        VK_SAMPLER_MIPMAP_MODE_NEAREST,
        true
    );
    VkDescriptorSet set = descriptors.allocate(
        rotateSetLayout_,
        {DescriptorBinding::combinedImageSampler(0, logicalSource.mipView(0), nearestSampler)}
    );
    if (set == VK_NULL_HANDLE) {
        return false;
    }

    VkRenderPassBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    beginInfo.renderPass = pipeline->renderPass;
    beginInfo.framebuffer = framebuffer;
    beginInfo.renderArea.extent = {physicalSwapchain.width(), physicalSwapchain.height()};

    vkCmdBeginRenderPass(cmd, &beginInfo, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline->pipeline);
    vkCmdBindDescriptorSets(
        cmd,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        rotatePipelineLayout_,
        0,
        1,
        &set,
        0,
        nullptr
    );

    PresentPushConstants pc{};
    pc.transform = static_cast<uint32_t>(surfaceTransform_);
    pc.dstWidth = physicalSwapchain.width();
    pc.dstHeight = physicalSwapchain.height();
    vkCmdPushConstants(
        cmd,
        rotatePipelineLayout_,
        VK_SHADER_STAGE_FRAGMENT_BIT,
        0,
        sizeof(PresentPushConstants),
        &pc
    );

    VkViewport viewport{
        0.0f,
        0.0f,
        static_cast<float>(physicalSwapchain.width()),
        static_cast<float>(physicalSwapchain.height()),
        0.0f,
        1.0f
    };
    VkRect2D scissor{{0, 0}, {physicalSwapchain.width(), physicalSwapchain.height()}};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRenderPass(cmd);

    physicalSwapchain.root()->setMipState(
        0,
        {
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT
        }
    );
    FrameEncoder::transitionImageLevels(
        cmd,
        *physicalSwapchain.root(),
        0,
        1,
        VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
        VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
        0,
        true
    );
    return true;
}

} // namespace lightmorph::vulkan
