//
//  Created by ktiays on 2026/11/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include "Vulkan/ImageMemoryAllocator.h"
#include "Vulkan/VideoDecoding.h"
#include <vulkan/vulkan.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace lightmorph::vulkan {

/// How a pass reads the pixels that it has drawn so far.
enum class OwnReads : uint8_t {
    /// It does not: the pass ends, and the next one samples them.
    none,
    /// After a barrier inside the pass.
    barriers,
    /// In the order of the draws, which the driver promises (`VK_EXT_rasterization_order_attachment_access`).
    ordered,
};

/// Native limits and per-format optimal-tiling feature bits queried from `VkPhysicalDevice`.
struct DeviceCapabilities {
    uint32_t maxTextureDimension2D = 0;
    uint32_t minUniformBufferOffsetAlignment = 1;
    uint32_t minStorageBufferOffsetAlignment = 1;
    uint32_t optimalBufferCopyOffsetAlignment = 1;
    uint32_t optimalBufferCopyRowPitchAlignment = 1;
    uint32_t maxStorageBufferRange = 0;
    float maxSamplerAnisotropy = 1.0f;
    float timestampPeriodNS = 0.0f;
    uint32_t timestampValidBits = 0;
    bool supportsTimestamps = false;
    bool supportsDualSourceBlend = false;
    bool supportsIndependentBlend = false;
    bool supportsSamplerAnisotropy = false;
    bool supportsSurfaceMaintenance = false;
    bool supportsPresentationFences = false;
    bool supportsIncrementalPresent = false;
    /// A window can be told when to show an image (`RenderOutput::setPresentationTime`).
    bool supportsPresentationTime = false;
    OwnReads ownReads = OwnReads::none;
    /// A pass that reads its own attachment draws in a second subpass, after an empty one. With a single one the
    /// driver may draw to memory while the reads come from tile memory that nothing filled: static where a pass
    /// that loads draws little of a large image (Qualcomm's driver, Adreno 830).
    bool ownReadsNeedSecondSubpass = false;
    bool supportsLazilyAllocatedMemory = false;
    /// The driver clears an attachment with a draw shaded at 2 x 2, which loses texels while an earlier
    /// pass still shades (RADV on RDNA 3, seen up to Mesa 26.3): a pass that clears waits for it.
    bool clearsWaitForShading = false;
    /// The colour compression loses a 4 x 4 block of a blur drawn into a large group, about once in 30 000
    /// frames (RADV on the Radeon 780M, Mesa 26.3): large pooled textures go without it.
    /// shortcut: only the chip it was measured on, add others when they are seen to lose blocks.
    bool compressionLosesBlocks = false;
    /// The driver swaps the channels of what a buffer brings to a BGRA image in a temporary as large as the whole
    /// image, however small the copy: 12 ms of the CPU for 4096 x 4096 on the Adreno 830, and nothing for RGBA.
    bool copiesBGRAThroughTemporary = false;
    /// The driver leaves a field of a window's images as the heap gave it, and follows it as a pointer when a
    /// descriptor set that reads one is bound: one start in four ended there (Mali-G52, r44p1, Android 14).
    bool leavesWindowImagesUnset = false;
    /// Images can be made over the DMA buffers of other devices and programs, such as a video decoder's.
    bool importsDMABuffers = false;
    /// Images can be made over Android's hardware buffers.
    bool importsHardwareBuffers = false;
    std::unordered_map<uint32_t, VkFormatFeatureFlags> optimalFormatFeatures;

    bool readsOwnAttachment() const {
        return ownReads != OwnReads::none;
    }

    VkFormatFeatureFlags optimalFeatures(VkFormat format) const;
    bool supportsFormat(VkFormat format, VkImageUsageFlags usage, bool blendedAttachment = false) const;
    bool supportsLinearFiltering(VkFormat format) const;
    bool supportsLinearBlit(VkFormat format) const;
};

/// Owns a Vulkan instance, physical device, logical device, graphics/compute queue, command pool,
/// optional Khronos validation messenger, and fence-gated resource retirement.
class Device {
public:
    struct Options {
        bool enablesValidation = false;
        bool enablesSurfaceExtensions = true;
        /// The window system's instance extensions, such as those `SDL_Vulkan_GetInstanceExtensions` returns.
        /// Android's are always requested.
        std::vector<std::string> surfaceInstanceExtensions;
        /// Whether a queue family of a physical device can present to the host's windows. Devices without one
        /// are not chosen; when empty, every graphics and compute queue family qualifies.
        std::function<bool(VkInstance, VkPhysicalDevice, uint32_t queueFamilyIndex)> supportsPresentation;
        /// Of a computer's two GPUs, whether to take the integrated one, which takes less memory and power and starts
        /// sooner, or the discrete one, which is faster. The system's otherwise: the one that draws its desktop, so
        /// that no window is copied from one to the other, or the one its user chose for the application.
        std::optional<bool> prefersLowPower;
        /// Where compiled pipelines stay between launches, for every application that names the same folder.
        /// Some drivers keep them too, but for each application apart. Empty: they are not kept.
        std::filesystem::path pipelineCacheDirectory;
    };

    struct SubmissionOptions {
        VkSemaphore waitSemaphore = VK_NULL_HANDLE;
        VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSemaphore signalSemaphore = VK_NULL_HANDLE;
        /// What they wait for and signal when they are timeline semaphores; 0 for the others.
        uint64_t waitValue = 0;
        uint64_t signalValue = 0;
        bool waitForCompletion = false;
    };

    static std::shared_ptr<Device> create(const Options &options);
    static std::shared_ptr<Device> create() { return create(Options{}); }

    ~Device();

    Device(const Device &) = delete;
    Device &operator=(const Device &) = delete;

    VkInstance instance() const { return instance_; }
    VkPhysicalDevice physicalDevice() const { return physicalDevice_; }
    VkDevice device() const { return device_; }
    VkQueue queue() const { return queue_; }
    uint32_t queueFamilyIndex() const { return queueFamilyIndex_; }
    VkPipelineCache pipelineCache() const { return pipelineCache_; }
    /// Writes the pipelines compiled since the last time to `Options::pipelineCacheDirectory`. Any thread.
    void storePipelineCache();
    const VkPhysicalDeviceMemoryProperties &memoryProperties() const { return memoryProperties_; }
    const DeviceCapabilities &capabilities() const { return capabilities_; }
    ImageMemoryAllocator &imageMemory() { return imageMemory_; }

    VkSampler sampler(VkFilter minFilter, VkFilter magFilter, VkSamplerMipmapMode mipmapMode, bool clampToZeroMip) const;

    bool supportsSurface(VkSurfaceKHR surface) const;

    /// The GPU was reset or taken away: nothing drawn from now on appears. The host makes a new device and
    /// new renderers for it, once for all of its windows.
    bool isLost() const { return lost_; }
    /// Takes note of a loss that a call to this device or its queue returned; returns `result`.
    VkResult noting(VkResult result) {
        if (result == VK_ERROR_DEVICE_LOST && !std::exchange(lost_, true)) {
            reportLoss();
        }
        return result;
    }
    uint64_t validationIssueCount() const { return validationIssueCount_.load(); }
    bool enablesValidation() const { return enablesValidation_; }

    /// Allocates and begins a primary one-time-submit command buffer.
    VkCommandBuffer beginCommands();

    /// Ends and submits `commandBuffer`, retiring staged cleanups once its fence signals.
    uint64_t submitCommands(
        VkCommandBuffer commandBuffer,
        const SubmissionOptions &options,
        VkResult *outResult = nullptr
    );
    uint64_t submitCommands(VkCommandBuffer commandBuffer) {
        return submitCommands(commandBuffer, SubmissionOptions{}, nullptr);
    }

    /// Abandons an unsubmitted command buffer from `beginCommands()`.
    void discardCommands(VkCommandBuffer commandBuffer);

    /// Executes `record` synchronously on the queue and waits for its fence.
    bool submitImmediate(const std::function<void(VkCommandBuffer)> &record) {
        SubmissionOptions options;
        options.waitForCompletion = true;
        return submitApart(record, options);
    }

    /// Submits `record` ahead of the frame being recorded and does not wait: the barriers it ends with cover
    /// what is submitted later. What it hands to `retire` lives until the GPU is done with it.
    bool submitAhead(const std::function<void(VkCommandBuffer)> &record) { return submitApart(record, {}); }
    bool submitAhead(const std::function<void(VkCommandBuffer)> &record, const SubmissionOptions &options) {
        return submitApart(record, options);
    }

    /// Defers `cleanup` until the active or most recent GPU submission completes.
    void retire(std::function<void()> cleanup, uint64_t bytes = 0);

    /// Defers `cleanup` until every submission with `submission.epoch <= epoch` has completed.
    /// Runs `cleanup` immediately when `epoch <= completedEpoch()`.
    void retireAtEpoch(std::function<void()> cleanup, uint64_t epoch, uint64_t bytes = 0);

    /// Reclaims completed submissions and runs their deferred cleanups.
    void pollCompletedSubmissions();

    /// A sync file that signals once all that was submitted until now is done, which its caller closes; -1 where the
    /// driver gives none. Only on Android, whose compositor waits for them.
    int completionFence();

    /// Waits for all in-flight submissions and the renderer's queue, then runs all deferred cleanups.
    bool waitUntilIdle();

    /// Whether the process is close to all the memory of the GPU that the system lets it use, by what the driver says:
    /// time to keep nothing that is only there for speed. Never where the driver does not say.
    bool isShortOfMemory();
    /// Size of the largest device-local memory heap on this GPU (0 if unavailable).
    uint64_t deviceLocalHeapBytes() const;
    /// Current device-local memory budget reported by `VK_EXT_memory_budget`, falling back to `deviceLocalHeapBytes()`.
    uint64_t deviceMemoryBudgetBytes();
    /// Makes room for what did not fit, in the middle of a frame too: waits for the frames on their way, and
    /// frees what they and the holders kept.
    void releaseUnusedMemory();
    /// How many images and buffers there was no memory for, even after that.
    uint64_t failedAllocations() const { return failedAllocations_; }
    void noteFailedAllocation() { ++failedAllocations_; }
    /// `release` drops the images that `holder` keeps and the frame being recorded has not used.
    void addMemoryHolder(const void *holder, std::function<void()> release);
    void removeMemoryHolder(const void *holder);

    uint64_t retiredInFlightBytes() const { return retiredInFlightBytes_; }
    size_t inFlightSubmissionCount() const { return inFlight_.size(); }
    /// Monotonic epoch of the next outer-frame submission (`> frameEpoch_` when idle or recording).
    uint64_t currentAllocationEpoch() const { return frameEpoch_ + 1; }
    /// Highest frame epoch whose submissions have all completed on the GPU.
    uint64_t completedEpoch() const {
        if (inFlight_.empty()) {
            return frameEpoch_;
        }
        return inFlight_.front().epoch > 0 ? (inFlight_.front().epoch - 1) : 0;
    }
    /// Epoch after which an image retired right now is guaranteed no longer used by the GPU.
    /// Returns 0 when nothing is recording or in flight.
    uint64_t currentRetirementEpoch() const {
        if (activeCommandBuffer_ != VK_NULL_HANDLE) {
            return frameEpoch_ + 1;
        }
        return inFlight_.empty() ? 0 : frameEpoch_;
    }

    VkQueryPool acquireTimestampQueryPool(uint32_t queryCount);
    void recycleTimestampQueryPool(VkQueryPool pool, uint32_t queryCount);

private:
    void reportLoss() const;

    struct StagedCleanup {
        std::function<void()> action;
        uint64_t bytes = 0;
    };

    struct InFlightSubmission {
        uint64_t serial = 0;
        uint64_t epoch = 0;
        VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        uint64_t retiredBytes = 0;
        std::vector<StagedCleanup> cleanups;
    };

    struct SamplerKey {
        VkFilter minFilter;
        VkFilter magFilter;
        VkSamplerMipmapMode mipmapMode;
        bool clampToZeroMip;

        bool operator==(const SamplerKey &) const = default;
    };

    struct SamplerKeyHash {
        size_t operator()(const SamplerKey &key) const noexcept {
            size_t hash = static_cast<size_t>(key.minFilter);
            hash = hash * 31 + static_cast<size_t>(key.magFilter);
            hash = hash * 31 + static_cast<size_t>(key.mipmapMode);
            hash = hash * 31 + static_cast<size_t>(key.clampToZeroMip);
            return hash;
        }
    };

    Device() = default;
    bool initialize(const Options &options);
    bool createSamplers();
    bool submitApart(const std::function<void(VkCommandBuffer)> &record, const SubmissionOptions &options);
    void loadPipelineCache(const std::filesystem::path &directory);
    void runCleanups(std::vector<StagedCleanup> &cleanups);

    static VKAPI_ATTR VkBool32 VKAPI_CALL receiveValidation(
        VkDebugUtilsMessageSeverityFlagBitsEXT severity,
        VkDebugUtilsMessageTypeFlagsEXT types,
        const VkDebugUtilsMessengerCallbackDataEXT *data,
        void *userData
    );

    bool enablesValidation_ = false;
    VkInstance instance_ = VK_NULL_HANDLE;
    /// What destroys the instance, and the device before it, once a decoder of videos does not use them either.
    std::shared_ptr<const void> instanceOwner_;
    std::shared_ptr<const void> deviceOwner_;
    std::shared_ptr<const VideoDecodingDevice> videoDecoding_;
    VkDebugUtilsMessengerEXT messenger_ = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue queue_ = VK_NULL_HANDLE;
    bool lost_ = false;
    uint32_t queueFamilyIndex_ = 0;
    VkCommandPool commandPool_ = VK_NULL_HANDLE;
    VkPipelineCache pipelineCache_ = VK_NULL_HANDLE;
    std::filesystem::path pipelineCachePath_;
    std::mutex pipelineStoreMutex_;
    size_t storedPipelineBytes_ = 0;
    VkPhysicalDeviceMemoryProperties memoryProperties_{};
    DeviceCapabilities capabilities_{};
    ImageMemoryAllocator imageMemory_;

    std::atomic<uint64_t> validationIssueCount_{0};
    std::mutex validationMutex_;
    std::unordered_set<std::string> validationMessages_;

    std::unordered_map<SamplerKey, VkSampler, SamplerKeyHash> samplers_;

    uint64_t nextSubmissionSerial_ = 0;
    uint64_t frameEpoch_ = 0;
    bool submittingApart_ = false;
    VkCommandBuffer activeCommandBuffer_ = VK_NULL_HANDLE;
    std::vector<StagedCleanup> activeCleanups_;
    std::vector<InFlightSubmission> inFlight_;
    std::vector<VkCommandBuffer> freeCommandBuffers_;
    std::vector<VkFence> freeFences_;
    PFN_vkGetFenceFdKHR getFenceFd_ = nullptr;
    std::vector<std::pair<uint32_t, VkQueryPool>> freeTimestampPools_;
    uint64_t retiredInFlightBytes_ = 0;
    std::vector<std::pair<const void *, std::function<void()>>> memoryHolders_;
    PFN_vkGetPhysicalDeviceMemoryProperties2 getMemoryProperties2_ = nullptr;
    std::chrono::steady_clock::time_point budgetRead_;
    uint64_t lastHeapBudgetBytes_ = 0;
    bool shortOfMemory_ = false;
    std::atomic<uint64_t> failedAllocations_{0};
    bool pollingSubmissions_ = false;
};

} // namespace lightmorph::vulkan
