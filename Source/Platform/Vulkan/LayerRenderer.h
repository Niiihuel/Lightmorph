//
//  Created by ktiays on 2026/11/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include "Rendering/FrameBuilder.h"
#include "Rendering/FrameMetrics.h"
#include "Rendering/LayerRenderer.h"
#include "Rendering/SceneSnapshot.h"
#include "Rendering/VideoPresenter.h"
#include "Vulkan/BackdropCopy.h"
#include "Vulkan/BackdropLuma.h"
#include "Vulkan/Composite.h"
#include "Vulkan/Contents/ContentRasterizer.h"
#include "Vulkan/CornerMask.h"
#include "Vulkan/DescriptorArena.h"
#include "Vulkan/Device.h"
#include "Vulkan/Filters/BlurPassEncoder.h"
#include "Vulkan/Filters/FilterPass.h"
#include "Vulkan/Filters/Glass.h"
#include "Vulkan/Filters/VariableBlur.h"
#include "Vulkan/FrameEncoder.h"
#include "Vulkan/MeshDraw.h"
#include "Vulkan/PathField.h"
#include "Vulkan/Projection.h"
#include "Vulkan/RenderOutput.h"
#include "Vulkan/SDF/SDFFieldPass.h"
#include "Vulkan/StagingUploads.h"
#include "Vulkan/SurfaceTable.h"
#include "Vulkan/TexturePool.h"
#include "Vulkan/UploadArena.h"
#include "Vulkan/VideoFramePass.h"
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace lightmorph::vulkan {

class FrameExecution;
class TraversalExecution;
class DrawListExecution;
class OffscreenExecution;
class ProjectionExecution;
class ContentExecution;
class ShadowExecution;

/// Executes frames built by `rendering::FrameBuilder` against Vulkan.
class LayerRenderer final : public lightmorph::LayerRenderer {
public:
    explicit LayerRenderer(std::shared_ptr<Device> device, ThreadingMode mode = ThreadingMode::Synchronous);
    ~LayerRenderer() override;

    LayerRenderer(const LayerRenderer &) = delete;
    LayerRenderer &operator=(const LayerRenderer &) = delete;

    bool isValid() const { return device_ != nullptr; }
    Device &device() const { return *device_; }
    const std::shared_ptr<Device> &sharedDevice() const { return device_; }

    const std::shared_ptr<RenderOutput> &output() const { return output_; }
    void setOutput(std::shared_ptr<RenderOutput> output);
    /// What shows the videos that nothing covers in the output's window. Their frames are not drawn, unless something
    /// else changes with them. None, the default, draws them all.
    void setVideoPresenter(std::shared_ptr<rendering::VideoPresenter> presenter);
    /// How many frames were only a video's, and were not drawn.
    uint64_t videoOnlyFrames() const { return videoOnlyFrames_; }
    Size pixelSize() const;

    /// Waits, for a tenth of a second at most, until the output has an image for the next frame, which that frame then
    /// takes at once. False when it has none yet (`OutputStatus::Busy`).
    bool waitForOutput();

    /// Starts to make the pipelines that draw into `format`, on threads of its own, and returns at once. A frame drawn
    /// meanwhile makes or waits for those that it uses, and no other. Whether `format` can be drawn into.
    bool prepare(VkFormat format);

    /// Releases pooled and transient resources between frames.
    void releaseTransientResources();
    /// Frees the pooled textures of the frames before, and what was kept for contents that are gone since the
    /// last one. The pool trims itself as frames are drawn, so the host calls this once nothing has moved for a
    /// while. What shows stays, and no frame is drawn.
    void trimIdleResources();

    /// Synchronously reads back the most recently rendered logical output into `outRGBA` as RGBA8.
    bool readbackOutputRGBA8(std::vector<uint8_t> &outRGBA, uint32_t &outWidth, uint32_t &outHeight);

    uint64_t validationIssueCount() const { return device_ ? device_->validationIssueCount() : 0; }
    uint64_t submittedFrameCount() const { return submittedFrames_; }
    uint64_t cornerMaskCount() const { return cornerMaskRestores_; }
    bool hasPendingWork() const { return backdropLuma_.hasPendingMeasurements(); }
    void pollCompletedWork() {
        if (device_) {
            device_->pollCompletedSubmissions();
        }
    }

    /// `ThreadingMode::RenderThread`: the backdrops' measurements that the graphics card has finished since the last
    /// call, to run on the owning thread. Other renderers run them themselves.
    std::vector<std::function<void()>> takeCompletedLumaNotifications() {
        return std::exchange(*completedLumaNotifications_, {});
    }

    const FrameEncoder &frameEncoder() const { return encoder_; }
    FrameEncoder &frameEncoder() { return encoder_; }

    const FrameMetrics &frameMetrics() const { return lastFrameMetrics_; }
    void setRecordsFrameMetrics(bool records) { recordsFrameMetrics_ = records; }
    bool recordsFrameMetrics() const { return recordsFrameMetrics_; }
    /// Whether frames redraw their damage in the output's images, without a target that keeps the last one. By
    /// default on graphics chips that draw in tiles, whose memory is slow to copy.
    void setRedrawsDrawable(bool redraws) { redrawsDrawable_ = redraws; }
    /// Whether what a backdrop reads of a frame drawn whole is drawn apart, for the frame to be one pass. By default on
    /// the same chips.
    void setDrawsTargetInOnePass(bool once) { drawsTargetInOnePass_ = once; }
    void setRecordsGPUTimestamps(bool records) { recordsGPUTimestamps_ = records; }
    bool recordsGPUTimestamps() const { return recordsGPUTimestamps_; }
    void setCompletedFrameMetricsHandler(std::function<void(const FrameMetrics &)> handler) {
        completedFrameMetricsHandler_ = std::move(handler);
    }
    double lastAcquireMS() const { return lastAcquireMS_; }
    double lastSubmitMS() const { return lastSubmitMS_; }
    double lastPresentMS() const { return lastPresentMS_; }

    #if defined(LIGHTMORPH_DEBUG)
    void setCapturesFrames(bool captures) { capturesFrames_ = captures; }
    bool capturesFrames() const { return capturesFrames_; }
    const std::vector<uint8_t> &capturedFrameRGBA8() const { return capturedFrameRGBA8_; }
    uint32_t capturedFrameWidth() const { return capturedFrameWidth_; }
    uint32_t capturedFrameHeight() const { return capturedFrameHeight_; }
    #endif

private:
    friend class FrameExecution;
    friend class TraversalExecution;
    friend class DrawListExecution;
    friend class OffscreenExecution;
    friend class ProjectionExecution;
    friend class ContentExecution;
    friend class ShadowExecution;

    /// Lets go of what draws the contents and the filters that no longer exist. That of a video holds its decoder.
    void discardExpiredResources();
    void rootLayerDidChange() override;
    void layerDidChange(Layer &layer, LayerChange change) override;
    bool renderFrame() override;
    bool drawFrame();
    void finishFrame();
    void restoreUnsubmittedFrame();

    std::shared_ptr<ContentRasterizer> rasterizerForContent(const std::shared_ptr<LayerContent> &content);
    std::shared_ptr<ContentRasterizer> rasterizerForLayer(const std::shared_ptr<Layer> &layer);
    void drawContents(const rendering::DrawListRequest &request, const RenderContext &layout);

    rendering::SurfaceRef acquireSurface(size_t width, size_t height);
    rendering::SurfaceRef acquireSurface(size_t width, size_t height, VkFormat format, TextureUsage usage);
    void releaseSurface(const rendering::SurfaceRef &surface);
    rendering::SurfaceRef errorSurface();
    rendering::SurfaceRef transparentSurface();
    rendering::SurfaceRef zeroTile(VkFormat format);
    VkFormat intermediateFormat() const { return intermediateFormat(destinationFormat_); }
    VkFormat intermediateFormat(VkFormat destination) const;

    std::optional<rendering::FilterOutput> applyFilter(
        const std::shared_ptr<Filter> &filter,
        const rendering::FilterInputs &inputs,
        const RenderContext &layout
    );
    FilterContext filterContext(const RenderContext &layout);
    BlurContext blurContext();
    ContentContext contentContext();
    void populateFrameMetrics(FrameMetrics &metrics, double frameStartSeconds);
    uint64_t ownedSurfaceBytes();
    void countRasterizerTextures();
    void reportEffectFailure(const char *effect, const std::string &failure);

    std::shared_ptr<Device> device_;
    std::shared_ptr<RenderOutput> output_;
    rendering::VideoPresentation video_;
    uint64_t videoOnlyFrames_ = 0;
    TexturePool pool_;
    SurfaceTable surfaces_;
    DescriptorArena descriptors_;
    FrameEncoder encoder_;
    /// The last frame was drawn without images that there was no memory for.
    bool lacksImages_ = false;

    CompositePipelines composites_;
    ProjectionPipelines projections_;
    MeshPipelines meshes_;
    CornerMaskPipelines cornerMasks_;
    FilterPipelines filters_;
    BlurPipelines blurs_;
    BackdropCopyPipelines backdropCopies_;
    VideoFramePass videoFrames_;
    BackdropLumaPipelines backdropLuma_;
    VariableBlurPipelines variableBlurs_;
    GlassPipelines glass_;
    SDFFieldPipelines sdfFields_;
    std::vector<PendingBackdropLumaMeasurement> frameLumaMeasurements_;
    /// Shared with the submissions, whose completions fill it.
    std::shared_ptr<std::vector<std::function<void()>>> completedLumaNotifications_ =
        std::make_shared<std::vector<std::function<void()>>>();

    std::map<std::weak_ptr<Filter>, std::unique_ptr<FilterPass>, std::owner_less<std::weak_ptr<Filter>>> filterPasses_;
    UploadArena uploads_;
    StagingUploads staging_;
    UploadArena scratch_;
    PathFieldRasterizer pathFields_;
    std::unique_ptr<PipelinePreparation> preparation_;

    std::map<uint32_t, rendering::SurfaceRef> zeroTiles_;
    rendering::SceneSnapshot scene_;
    rendering::FrameBuilder frameBuilder_{scene_};
    std::unique_ptr<TraversalExecution> traversal_;
    std::unique_ptr<ContentExecution> contents_;
    std::unique_ptr<ShadowExecution> shadows_;
    std::map<
        std::weak_ptr<LayerContent>,
        std::shared_ptr<ContentRasterizer>,
        std::owner_less<std::weak_ptr<LayerContent>>
    > rasterizers_;
    /// What their textures take, and whether this frame may have made one since it was counted.
    uint64_t rasterizerTextureBytes_ = 0;
    bool madeRasterizerTexture_ = false;

    RenderContext traversalRoot_;
    FrameMetrics *activeMetrics_ = nullptr;
    rendering::SurfaceRef drawable_;
    VkFormat destinationFormat_ = VK_FORMAT_UNDEFINED;

    std::shared_ptr<Image> logicalTargetImage_;
    rendering::SurfaceRef logicalTargetSurface_;
    std::shared_ptr<Image> lastLogicalOutputImage_;

    std::shared_ptr<Image> frameTargetImage_;
    rendering::SurfaceRef frameTarget_;
    // Counts the frame targets made, none of which holds a frame yet.
    uint64_t frameTargetGeneration_ = 0;
    std::shared_ptr<Image> errorImage_;
    rendering::SurfaceRef errorSurface_;
    std::map<uint32_t, std::pair<std::shared_ptr<Image>, rendering::SurfaceRef>> transparentSurfaces_;
    std::vector<rendering::SurfaceRef> retiredPersistentSurfaces_;

    std::set<std::string> effectFailures_;
    DiagnosticGate frameGate_;
    uint64_t frameSequence_ = 0;
    uint64_t submittedFrames_ = 0;
    uint64_t cornerMaskRestores_ = 0;
    bool recordsFrameMetrics_ = true;
    bool redrawsDrawable_ = false;
    bool drawsTargetInOnePass_ = false;
    bool recordsGPUTimestamps_ = false;
    std::function<void(const FrameMetrics &)> completedFrameMetricsHandler_;
    double lastAcquireMS_ = 0.0;
    /// What `waitForOutput` has waited for the next frame.
    double awaitedOutputMS_ = 0.0;
    double lastSubmitMS_ = 0.0;
    double lastPresentMS_ = 0.0;
    FrameMetrics lastFrameMetrics_{};

    #if defined(LIGHTMORPH_DEBUG)
    bool capturesFrames_ = false;
    std::vector<uint8_t> capturedFrameRGBA8_;
    uint32_t capturedFrameWidth_ = 0;
    uint32_t capturedFrameHeight_ = 0;
    #endif
};

} // namespace lightmorph::vulkan
