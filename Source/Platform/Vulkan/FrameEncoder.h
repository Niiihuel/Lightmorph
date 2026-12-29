//
//  Created by ktiays on 2026/11/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include "Rendering/DamageRegion.h"
#include "Rendering/FrameDescription.h"
#include "Rendering/FrameSchedule.h"
#include "Rendering/GaussianBlurRender.h"
#include "Rendering/SurfaceCache.h"
#include "Vulkan/DescriptorArena.h"
#include "Vulkan/Device.h"
#include "Vulkan/MipmapGenerator.h"
#include "Vulkan/SurfaceTable.h"
#include <vulkan/vulkan.h>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace lightmorph::vulkan {

/// Collects root `Image *` pointers touched by native draw, blit, or compute bodies when auditing is enabled.
struct AuditRecord {
    std::vector<const void *> reads;
    std::vector<const void *> writes;
};

/// Active render-pass attachment description passed to recorded draw callbacks.
enum class RenderPassMode : uint8_t {
    standard = 0,
    programmableBlend = 1,
    cornerMaskAttachment = 2,
};

struct DrawTarget {
    Image *image = nullptr;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkRenderPass renderPass = VK_NULL_HANDLE;
    uint32_t width = 0;
    uint32_t height = 0;
    RenderPassMode passMode = RenderPassMode::standard;
    VkImageView colorInputView = VK_NULL_HANDLE;
    VkImageView auxiliaryInputView = VK_NULL_HANDLE;
    OwnReads ownReads = OwnReads::none;
    /// What the pass opens of the image. A pass of several areas is drawn once in each.
    VkRect2D area{};
};

/// Sets the scissor of a draw that said what it changes (`FrameEncoder::addDraw`), within the pass's area.
void setScissor(VkCommandBuffer cmd, const DrawTarget &target, VkRect2D rect);

/// Goes before a draw that reads what the pass has drawn so far.
void waitForOwnWrites(VkCommandBuffer cmd, const DrawTarget &target);

/// Gathers what a draw covers, in clip space with y pointing down.
class ClipBounds {
public:
    void add(double x, double y);
    /// The pixels of a target of this size that hold what was added, and one more around for the rounding.
    rendering::PixelBounds pixels(uint32_t width, uint32_t height) const;

private:
    double minX_ = 1;
    double minY_ = 1;
    double maxX_ = -1;
    double maxY_ = -1;
};

using RenderDraw = std::function<void(VkCommandBuffer, const DrawTarget &, AuditRecord *)>;
using NativeBlit = std::function<void(VkCommandBuffer, AuditRecord *)>;
using ComputeDispatch = std::function<void(VkCommandBuffer, AuditRecord *)>;

struct DrawPassDescriptor {
    rendering::SurfaceRef output;
    rendering::LoadAction load = rendering::LoadAction::dontCare;
    rendering::StoreAction store = rendering::StoreAction::store;
    rendering::ClearColor clearColor;
    uint32_t width = 0;
    uint32_t height = 0;
    /// A pooled surface can be larger than what was asked of it: a clear leaves what is past that and the margin.
    bool restrictsClearArea = true;
    uint32_t clearAreaWidth = 0;
    uint32_t clearAreaHeight = 0;
    /// A blur reads a pass's output directly, this far past it, and takes what it finds there as transparent.
    uint32_t clearAreaMargin = static_cast<uint32_t>(rendering::kBlurSourceMargin) + 1u;
};

/// Records a frame's operations into Core's `FrameRecorder`, translates `FrameSchedule` resource
/// transitions into `vkCmdPipelineBarrier` calls, and encodes passes into a primary `VkCommandBuffer`.
class FrameEncoder {
public:
    struct ScheduleStatistics {
        size_t passes = 0;
        size_t transitions = 0;
        size_t dependencies = 0;
        size_t resources = 0;
        size_t segments = 0;
        bool presents = false;
    };

    /// Flushes all complete recorded operations before external Vulkan callbacks touch the command buffer.
    class RecordingSuspension {
    public:
        RecordingSuspension(FrameEncoder &encoder, const char *occasion)
            : encoder_(encoder),
              succeeded_(encoder.encodeAll(occasion)) {}

        bool succeeded() const { return succeeded_; }
        VkCommandBuffer commandBuffer() { return encoder_.commandBuffer(); }

    private:
        FrameEncoder &encoder_;
        bool succeeded_ = false;
    };

    FrameEncoder(Device &device, SurfaceTable &surfaces, DescriptorArena &descriptors);
    ~FrameEncoder();

    FrameEncoder(const FrameEncoder &) = delete;
    FrameEncoder &operator=(const FrameEncoder &) = delete;

    rendering::FrameRecorder &frameRecorder() { return frame_; }
    const rendering::FrameRecorder &frame() const { return frame_; }
    SurfaceTable &surfaces() { return surfaces_; }
    DescriptorArena &descriptors() { return descriptors_; }
    MipmapGenerator &mipmaps() { return mipmaps_; }
    const void *commandStream() const { return this; }

    /// Returns a cached `VkRenderPass` compatible with graphics pipelines for `format` and `mode`.
    VkRenderPass compatibleRenderPass(VkFormat format, RenderPassMode mode = RenderPassMode::standard);
    /// The subpass of `compatibleRenderPass(_, mode)` that pipelines draw in.
    uint32_t drawingSubpass(RenderPassMode mode) const {
        return mode != RenderPassMode::standard && device_.capabilities().ownReadsNeedSecondSubpass ? 1 : 0;
    }

    // MARK: Recording

    size_t beginDraw(const DrawPassDescriptor &descriptor);
    void markUsesProgrammableBlend(size_t operation);
    void markUsesCornerMaskAttachment(size_t operation);

    /// `drawn` holds every pixel of the output that the draw can change; without it, that is all of them. A draw
    /// that says it sets its scissors with `setScissor`.
    void addDraw(
        size_t operation,
        std::span<const rendering::SurfaceRef> reads,
        RenderDraw draw,
        std::optional<rendering::DamageRegion> drawn = std::nullopt
    );
    void addDraw(
        size_t operation,
        std::initializer_list<rendering::SurfaceRef> reads,
        RenderDraw draw,
        std::optional<rendering::DamageRegion> drawn = std::nullopt
    ) {
        addDraw(
            operation,
            std::span<const rendering::SurfaceRef>(reads.begin(), reads.size()),
            std::move(draw),
            std::move(drawn)
        );
    }

    void addCompositeRun(
        size_t operation,
        const rendering::CompositeRun &run,
        std::span<const rendering::SurfaceRef> reads,
        RenderDraw draw,
        std::optional<rendering::DamageRegion> drawn = std::nullopt
    );

    void endDraw(size_t operation);

    size_t appendBlit(std::vector<rendering::BlitStep> steps);

    size_t appendNativeBlit(
        std::span<const rendering::SurfaceRef> reads,
        std::span<const rendering::SurfaceRef> writes,
        NativeBlit blit
    );
    size_t appendNativeBlit(
        std::initializer_list<rendering::SurfaceRef> reads,
        std::initializer_list<rendering::SurfaceRef> writes,
        NativeBlit blit
    ) {
        return appendNativeBlit(
            std::span<const rendering::SurfaceRef>(reads.begin(), reads.size()),
            std::span<const rendering::SurfaceRef>(writes.begin(), writes.size()),
            std::move(blit)
        );
    }
    size_t appendNativeBlit(
        std::initializer_list<rendering::SurfaceRef> reads,
        const std::vector<rendering::SurfaceRef> &writes,
        NativeBlit blit
    ) {
        return appendNativeBlit(
            std::span<const rendering::SurfaceRef>(reads.begin(), reads.size()),
            std::span<const rendering::SurfaceRef>(writes.data(), writes.size()),
            std::move(blit)
        );
    }

    size_t addComputeDispatch(
        std::span<const rendering::SurfaceRef> reads,
        std::span<const rendering::SurfaceRef> writes,
        ComputeDispatch dispatch
    );
    size_t addComputeDispatch(
        std::initializer_list<rendering::SurfaceRef> reads,
        std::initializer_list<rendering::SurfaceRef> writes,
        ComputeDispatch dispatch
    ) {
        return addComputeDispatch(
            std::span<const rendering::SurfaceRef>(reads.begin(), reads.size()),
            std::span<const rendering::SurfaceRef>(writes.begin(), writes.size()),
            std::move(dispatch)
        );
    }

    size_t appendAccessRecord(std::function<void()> callback);

    // MARK: Encoding & Barriers

    VkCommandBuffer commandBuffer();
    bool hasCommandBuffer() const { return commandBuffer_ != VK_NULL_HANDLE; }
    VkCommandBuffer takeCommandBuffer();

    void encode();
    bool encodeAll(const char *occasion);
    void finishFrame(bool transitionToPresentLayout);
    void discard();
    void releaseAuxiliaryAttachments() { auxiliaryAttachments_.clear(); }

    static void transitionImageLevels(
        VkCommandBuffer commandBuffer,
        Image &image,
        uint32_t baseLevel,
        uint32_t levelCount,
        VkImageLayout newLayout,
        VkPipelineStageFlags dstStage,
        VkAccessFlags dstAccess,
        bool preservesContents
    );

    // MARK: Metrics & Audits

    void addBlitPixels(uint64_t pixels) { blitPixels_ += pixels; }
    uint64_t blitPixelsAndReset() {
        const uint64_t total = blitPixels_;
        blitPixels_ = 0;
        return total;
    }

    void setValidatesUsages(bool validates) { validatesUsages_ = validates; }
    bool validatesUsages() const { return validatesUsages_; }

    void setAuditsDeclarations(bool audits) { auditsDeclarations_ = audits; }
    bool auditsDeclarations() const { return auditsDeclarations_; }

    uint64_t usageDefectCount() const { return usageDefects_; }
    uint64_t usageConflictCount() const { return usageConflicts_; }
    uint64_t invalidBlitStepCount() const { return invalidBlitSteps_; }
    uint64_t invalidDrawStepCount() const { return invalidDrawSteps_; }
    uint64_t compositeRunCount() const { return compositeRuns_; }
    uint64_t filterApplicationCount() const { return filterApplications_; }
    uint64_t filterApplicationOutputCount() const { return filterApplicationOutputs_; }
    uint64_t contentRasterizationCount() const { return contentRasterizations_; }
    uint64_t auditedOperationCount() const { return auditedOperations_; }
    uint64_t undeclaredAccessCount() const { return undeclaredAccesses_; }
    uint64_t auditedAccessCount() const { return auditedAccesses_; }
    uint64_t uncoveredAccessCount() const { return uncoveredAccesses_; }
    uint64_t failedOperationCount() const { return failedOperations_; }
    uint64_t encodedPassCount() const { return encodedPasses_; }
    const ScheduleStatistics &lastSchedule() const { return lastSchedule_; }

private:
    struct OperationBody {
        std::vector<RenderDraw> draws;
        /// The pixels that `draws` can change, or none when one of them does not say.
        std::optional<rendering::DamageRegion> drawn = rendering::DamageRegion{};
        std::vector<ComputeDispatch> dispatches;
        NativeBlit blit;
        std::function<void()> accessRecord;
        bool restrictsClearArea = false;
        uint32_t clearAreaWidth = 0;
        uint32_t clearAreaHeight = 0;
        uint32_t clearAreaMargin = 1;
        RenderPassMode passMode = RenderPassMode::standard;
    };

    struct RenderPassKey {
        VkFormat format = VK_FORMAT_UNDEFINED;
        VkAttachmentLoadOp loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        VkAttachmentStoreOp storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        RenderPassMode mode = RenderPassMode::standard;

        bool operator==(const RenderPassKey &) const = default;
    };

    struct RenderPassKeyHash {
        size_t operator()(const RenderPassKey &key) const noexcept {
            size_t hash = static_cast<size_t>(key.format);
            hash = hash * 31 + static_cast<size_t>(key.loadOp);
            hash = hash * 31 + static_cast<size_t>(key.storeOp);
            hash = hash * 31 + static_cast<size_t>(key.mode);
            return hash;
        }
    };

    VkRenderPass renderPass(
        VkFormat format,
        VkAttachmentLoadOp loadOp,
        VkAttachmentStoreOp storeOp,
        RenderPassMode mode = RenderPassMode::standard
    );
    std::shared_ptr<Image> auxiliaryAttachment(uint32_t width, uint32_t height, VkFormat format);
    size_t append(rendering::FrameOperationKind kind);
    void validateTransitions(const rendering::ScheduledPass &pass);
    void applyTransitions(VkCommandBuffer cmd, const rendering::ScheduledPass &pass, RenderPassMode passMode);
    void collectTransition(
        const rendering::ResourceTransition &transition,
        RenderPassMode passMode,
        std::vector<VkImageMemoryBarrier> &barriers,
        VkPipelineStageFlags &srcStageMask,
        VkPipelineStageFlags &dstStageMask
    );
    void applyTransition(VkCommandBuffer cmd, const rendering::ResourceTransition &transition);
    void encodePass(const rendering::ScheduledPass &pass);
    void encodeDraw(const rendering::ScheduledPass &pass, RenderPassMode passMode, AuditRecord *audit);
    void encodeBlit(size_t index, AuditRecord *audit);
    bool outputPreservesContents(const rendering::ScheduledPass &pass, const rendering::SurfaceRef &output) const;
    void auditDeclarations(const rendering::ScheduledPass &pass, const AuditRecord &audit);
    void auditTransitions(const rendering::ScheduledPass &pass, const AuditRecord &audit);
    void auditDrawSteps(size_t index, const OperationBody &body);

    Device &device_;
    SurfaceTable &surfaces_;
    DescriptorArena &descriptors_;
    MipmapGenerator mipmaps_;
    rendering::FrameRecorder frame_;
    std::vector<OperationBody> bodies_;
    /// Pipelines that compile on several threads ask for their passes.
    std::mutex renderPassMutex_;
    std::unordered_map<RenderPassKey, VkRenderPass, RenderPassKeyHash> renderPasses_;
    std::vector<std::shared_ptr<Image>> auxiliaryAttachments_;
    VkCommandBuffer commandBuffer_ = VK_NULL_HANDLE;

    #if defined(LIGHTMORPH_DEBUG)
    bool validatesUsages_ = true;
    #else
    bool validatesUsages_ = false;
    #endif
    bool auditsDeclarations_ = false;

    uint64_t blitPixels_ = 0;
    uint64_t usageDefects_ = 0;
    uint64_t usageConflicts_ = 0;
    uint64_t invalidBlitSteps_ = 0;
    uint64_t invalidDrawSteps_ = 0;
    uint64_t compositeRuns_ = 0;
    uint64_t filterApplications_ = 0;
    uint64_t filterApplicationOutputs_ = 0;
    uint64_t contentRasterizations_ = 0;
    uint64_t auditedOperations_ = 0;
    uint64_t undeclaredAccesses_ = 0;
    uint64_t auditedAccesses_ = 0;
    uint64_t uncoveredAccesses_ = 0;
    uint64_t failedOperations_ = 0;
    uint64_t encodedPasses_ = 0;
    ScheduleStatistics lastSchedule_{};
};

VkImageUsageFlags requiredImageUsage(rendering::ResourceUsage usage);

} // namespace lightmorph::vulkan
