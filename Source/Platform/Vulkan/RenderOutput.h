//
//  Created by ktiays on 2026/11/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include "Diagnostics/Diagnostics.h"
#include "Rendering/DamageRegion.h"
#include "Vulkan/DescriptorArena.h"
#include "Vulkan/Device.h"
#include "Vulkan/Image.h"
#include "Vulkan/PresentationPacer.h"
#include "Vulkan/ShaderModule.h"
#include <vulkan/vulkan.h>
#include <atomic>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

#if defined(__ANDROID__)
struct ANativeWindow;
#endif

namespace lightmorph::vulkan {

enum class OutputStatus {
    Ready,
    /// The window system holds every image, as it may while it does not show the window. Try again later.
    Busy,
    /// The window's surface is gone: the host attaches a new one.
    SurfaceLost,
};

/// Abstract destination for `LayerRenderer` frames: either an offscreen `Image` or a window swapchain.
class RenderOutput {
public:
    virtual ~RenderOutput() = default;

    /// Logical pixel dimensions seen by Core's `FrameBuilder` (`windowExtent`).
    virtual VkExtent2D pixelSize() const = 0;
    virtual VkFormat format() const = 0;

    /// Acquires the physical target image for the next frame; null leaves redraws pending (`status`).
    virtual std::shared_ptr<Image> acquireDrawable() = 0;
    /// Why `acquireDrawable` returned null, or what `present` found.
    virtual OutputStatus status() const { return OutputStatus::Ready; }
    /// Takes note that a frame changed `changed`, and returns the region to draw into the acquired image so
    /// that it holds the whole frame. A renderer's first frame in an output changes everything.
    virtual rendering::DamageRegion staleRegion(const rendering::DamageRegion &changed) { return changed; }
    /// What the acquired image lacks of the last frame, where it keeps what it showed; null where it does not.
    virtual const rendering::DamageRegion *acquiredLacks() const { return nullptr; }

    virtual bool presentsToSwapchain() const { return false; }
    virtual bool needsPreRotation() const { return false; }
    virtual bool needsSwapchainRecreation() const { return false; }
    virtual VkSurfaceTransformFlagBitsKHR surfaceTransform() const {
        return VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    }

    /// Rotates `logicalSource` into `physicalSwapchain` and transitions `physicalSwapchain` to `PRESENT_SRC_KHR`.
    virtual bool encodePreRotation(
        VkCommandBuffer commandBuffer,
        DescriptorArena &descriptors,
        Image &logicalSource,
        Image &physicalSwapchain
    ) {
        (void)commandBuffer;
        (void)descriptors;
        (void)logicalSource;
        (void)physicalSwapchain;
        return false;
    }

    virtual Device::SubmissionOptions submissionOptions() const { return {}; }
    /// The acquired image was not drawn: the output keeps it for the next frame.
    virtual void cancelAcquire() {}
    /// The refresh of the display that the next `present` is for, where the window can be told so.
    virtual void setPresentationTime(const PresentationTime &time) { (void)time; }
    virtual bool present() = 0;
    /// Nothing has moved for a while, and no frame may come to let go of what the last ones left.
    virtual void trimIdleResources() {}
};

/// Fixed-size offscreen `Image` output for GPU tests and captures.
class OffscreenOutput final : public RenderOutput {
public:
    OffscreenOutput(
        Device &device,
        uint32_t width,
        uint32_t height,
        VkFormat format = VK_FORMAT_UNDEFINED
    );

    VkExtent2D pixelSize() const override { return {width_, height_}; }
    VkFormat format() const override { return format_; }
    std::shared_ptr<Image> acquireDrawable() override { return image_; }
    bool present() override { return image_ != nullptr; }

    const std::shared_ptr<Image> &image() const { return image_; }

private:
    uint32_t width_ = 0;
    uint32_t height_ = 0;
    VkFormat format_ = VK_FORMAT_UNDEFINED;
    std::shared_ptr<Image> image_;
};

/// Window swapchain output (an Android `ANativeWindow`, or elsewhere the caller's `VkSurfaceKHR`) with display
/// pre-rotation and presentation-fence or successor-reacquisition swapchain retirement.
class WindowOutput final : public RenderOutput {
public:
    explicit WindowOutput(Device &device);
    ~WindowOutput() override;

    WindowOutput(const WindowOutput &) = delete;
    WindowOutput &operator=(const WindowOutput &) = delete;

#if defined(__ANDROID__)
    bool attachWindow(ANativeWindow *window);
#else
    /// Presents to `surface`, of `width` by `height` pixels. The caller keeps the surface and destroys it
    /// after `detachWindow`. A surface has no size of its own to read back on every window system, so the
    /// caller reports each change with `resize`.
    bool attachSurface(VkSurfaceKHR surface, int32_t width, int32_t height);
#endif
    void detachWindow();
    void resize(int32_t width, int32_t height);
    /// Says from any thread that the window has another size, which `resize` brings later. Until then no frame is
    /// presented, for a window system that scales the image to the window would stretch it.
    void announceSize(int32_t width, int32_t height) { announcedSize_ = packedSize(width, height); }
    bool refreshSize(bool forceRecreate = false);
    bool hasWindow() const { return surface_ != VK_NULL_HANDLE; }
    /// Whether the window hides what lies behind it, as it does by default. The frames of one that does not
    /// reach the window system with their alpha, their colors multiplied by it, where the surface allows it.
    void setOpaque(bool opaque);
    /// Whether the host draws only when the window system asks for a frame, as with `wayland::FramePacer`.
    /// Presenting then does not wait, where the surface allows it. By default it waits for the display, which
    /// paces the host, and on Wayland without end while the window is not visible.
    void setPacedByHost(bool paced);

    VkExtent2D pixelSize() const override { return windowExtent_; }
    VkFormat format() const override { return surfaceFormat_.format; }
    std::shared_ptr<Image> acquireDrawable() override;
    OutputStatus status() const override { return status_; }
    rendering::DamageRegion staleRegion(const rendering::DamageRegion &changed) override;
    const rendering::DamageRegion *acquiredLacks() const override {
        return hasAcquiredImage_ ? &staleRegions_[acquiredIndex_] : nullptr;
    }
    bool presentsToSwapchain() const override { return true; }
    bool needsPreRotation() const override {
        return surfaceTransform_ != VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    }
    bool needsSwapchainRecreation() const override { return needsSwapchainRecreation_; }
    VkSurfaceTransformFlagBitsKHR surfaceTransform() const override { return surfaceTransform_; }
    bool encodePreRotation(
        VkCommandBuffer commandBuffer,
        DescriptorArena &descriptors,
        Image &logicalSource,
        Image &physicalSwapchain
    ) override;
    Device::SubmissionOptions submissionOptions() const override;
    void cancelAcquire() override;
    void setPresentationTime(const PresentationTime &time) override { presentationTime_ = time; }
    bool present() override;
    void trimIdleResources() override { collectRetiredSwapchains(false); }

private:
    struct RetiredSwapchain {
        VkSwapchainKHR swapchain = VK_NULL_HANDLE;
        std::vector<VkImageView> views;
        std::vector<VkSemaphore> renderFinishedSemaphores;
        std::vector<VkFence> presentFences;
    };

    struct RotatePipeline {
        VkRenderPass renderPass = VK_NULL_HANDLE;
        VkPipeline pipeline = VK_NULL_HANDLE;
    };

    static constexpr uint64_t packedSize(int32_t width, int32_t height) {
        return uint64_t(uint32_t(width)) << 32 | uint32_t(height);
    }
    VkExtent2D windowSize() const;
    VkPresentModeKHR presentMode() const;
    bool attachCreatedSurface();
    bool recreateSwapchain();
    void retireSwapchain();
    void dropAcquiredImage();
    std::shared_ptr<Image> acquiredDrawable();
    rendering::PixelBounds wholeImage() const;
    void destroySwapchainImmediate();
    void collectRetiredSwapchains(bool waitAll);
    bool ensureRotateResources();
    const RotatePipeline *rotatePipelineForFormat(VkFormat format);

    Device &device_;
#if defined(__ANDROID__)
    ANativeWindow *window_ = nullptr;
#endif
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    VkSurfaceFormatKHR surfaceFormat_{VK_FORMAT_UNDEFINED, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
    VkSurfaceTransformFlagBitsKHR surfaceTransform_ = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    VkExtent2D physicalExtent_{0, 0};
    VkExtent2D windowExtent_{0, 0};
    int32_t requestedWidth_ = 0;
    int32_t requestedHeight_ = 0;
    /// Zero for none.
    std::atomic<uint64_t> announcedSize_{0};
    bool needsSwapchainRecreation_ = false;
    bool opaque_ = true;
    bool pacedByHost_ = false;

    std::vector<VkImage> swapchainHandles_;
    std::vector<VkImageView> swapchainViews_;
    std::vector<std::shared_ptr<Image>> swapchainImages_;
    /// What each image lacks of the frames drawn since it was, and what the window system has not been shown.
    std::vector<rendering::DamageRegion> staleRegions_;
    rendering::DamageRegion unpresentedRegion_;
    OutputStatus status_ = OutputStatus::Ready;
    std::vector<VkSemaphore> renderFinishedSemaphores_;
    std::vector<VkFence> presentFences_;
    std::vector<bool> presentFenceArmed_;
    std::vector<VkSemaphore> acquireSemaphores_;
    size_t acquireSlot_ = 0;
    uint32_t acquiredIndex_ = 0;
    VkSemaphore activeAcquireSemaphore_ = VK_NULL_HANDLE;
    bool hasAcquiredImage_ = false;
    /// Of the next `present`.
    PresentationTime presentationTime_;
    PresentationPacer pacer_;
    PFN_vkGetPastPresentationTimingGOOGLE getPastPresentationTiming_ = nullptr;
    int32_t firstPresentedIndex_ = -1;
    bool currentGenerationClearedOld_ = false;
    std::vector<RetiredSwapchain> retiredSwapchains_;

    ShaderModule rotateVert_;
    ShaderModule rotateFrag_;
    VkDescriptorSetLayout rotateSetLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout rotatePipelineLayout_ = VK_NULL_HANDLE;
    std::unordered_map<uint32_t, RotatePipeline> rotatePipelines_;
    bool initializedRotate_ = false;
    bool loggedFenceMode_ = false;
    DiagnosticGate gate_;
};

} // namespace lightmorph::vulkan
