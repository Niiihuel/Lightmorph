//
//  Created by ktiays on 2026/9/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once
#include "Metal/Filters/FilterRegistry.h"
#include "Metal/Contents/ContentRegistry.h"
#include "Metal/Contents/AtlasUpdateBatch.h"
#include "Metal/RenderOutput.h"
#include "Metal/Submission/FrameSubmissionQueue.h"
#include "Metal/Geometry.h"
#include "Rendering/CompositeDraw.h"
#include "Rendering/SceneSnapshot.h"
#include "Scene/BackdropLayer.h"
#include "Metal/BackdropBuffer.h"
#include "Rendering/LayerRenderer.h"
#include "Rendering/RasterGeometry.h"
#include "Rendering/RasterCache.h"
#include "Rendering/SDFState.h"
#include "Rendering/SurfaceCache.h"
#include "Rendering/VideoPresenter.h"
#include "Rendering/Shadow/ShadowCache.h"
#include "Metal/Shadow/ShadowMaskTexture.h"
#include "Rendering/ResourceBudget.h"
#include "Rendering/CompositeVariant.h"
#include "Rendering/FrameMetrics.h"
#include "Rendering/AtlasPolicy.h"
#include "Rendering/ContentRegion.h"
#include "Rendering/FilterBindings.h"
#include "Rendering/FrameBuilder.h"
#include "Rendering/FilterNode.h"
#include "Rendering/LayerGeometry.h"
#include "Diagnostics/Diagnostics.h"
#include "Metal/ShaderResources.h"
#include "Metal/TaskRecorder.h"
#import <QuartzCore/QuartzCore.h>
#include <functional>
#include <optional>
#include <unordered_map>
#include <map>
#include <unordered_set>
#include <deque>
#include <cmath>
#include <cstring>

namespace lightmorph::metal {
using LayerRef = std::shared_ptr<lightmorph::Layer>;


using lightmorph::rendering::AtlasKind;
using lightmorph::rendering::AtlasSlot;
using lightmorph::rendering::AtlasSlotRequest;


using lightmorph::rendering::renderStateEntry;

/// The largest 2D texture the device creates: 16384 pixels on Apple3 and later and on Mac GPUs, 8192
/// on earlier families, which include the iOS simulator's device. Atlases and offscreen rasters stay
/// within it.
inline NSUInteger maximumTextureDimension(id<MTLDevice> device) {
    if ([device supportsFamily:MTLGPUFamilyApple3] || [device supportsFamily:MTLGPUFamilyMac2]) {
        return 16384;
    }
    return 8192;
}

// Conditions reported once per layer while it stays in the tree; the frame builder holds what was
// reported (`rendering::FrameBuilder::reportOnceForLayer`).
using enum lightmorph::rendering::LayerDiagnostic;

static bool textureIsSampleable(id<MTLTexture> texture) {
    return texture && !texture.framebufferOnly && (texture.usage & MTLTextureUsageShaderRead);
}

using lightmorph::rendering::RasterRect;

inline MTLPixelFormat pixelFormatForAtlas(AtlasKind kind) {
    switch (kind) {
        case AtlasKind::ColorLow: return MTLPixelFormatBGRA8Unorm;
        case AtlasKind::ColorHigh: return MTLPixelFormatRGBA16Unorm;
        case AtlasKind::ColorFloat16:
            return MTLPixelFormatRGBA16Float;
    }
    return MTLPixelFormatBGRA8Unorm;
}


class LayerRenderer : public lightmorph::LayerRenderer {
public:
    /// A renderer on the default device, or null when there is none.
    static std::unique_ptr<LayerRenderer> create();
    explicit LayerRenderer(id<MTLDevice> device, lightmorph::ThreadingMode mode = lightmorph::ThreadingMode::Synchronous);
    std::shared_ptr<RenderOutput> output() const { return output_; }
    void setOutput(std::shared_ptr<RenderOutput> output);
    /// What shows the videos that nothing covers in the output's window. Their frames are not drawn, unless something
    /// else changes with them. None, the default, draws them all.
    void setVideoPresenter(std::shared_ptr<rendering::VideoPresenter> presenter);
    ~LayerRenderer() override;
    LayerRenderer(const LayerRenderer &) = delete;
    LayerRenderer &operator=(const LayerRenderer &) = delete;
    void configureMetal();
    id<MTLRenderPipelineState> pipelineStateForPixelFormat(MTLPixelFormat pixelFormat, CompositingMode mode = CompositingMode::SourceOver,
        lightmorph::rendering::CompositeVariant variant = lightmorph::rendering::CompositeVariant::General, bool solid = false);
    /// The unblended `Plain` composite for opaque instances (`isOpaqueEntry`): it writes the
    /// source, the same bytes as source-over of an alpha-1 source, and lets hidden-surface removal
    /// discard what it covers.
    id<MTLRenderPipelineState> opaquePipelineForPixelFormat(MTLPixelFormat pixelFormat, bool solid);
    enum class CornerMaskRestore : uint8_t {
        Texture,
        Attachment,
        Copy,
        Multiply,
        Add,
    };

    id<MTLRenderPipelineState> cornerMaskPipeline(MTLPixelFormat pixelFormat, CornerMaskRestore restore);
    /// Attachment verification (`LIGHTMORPH_ATTACHMENT_VERIFY=1`): reads of discarded or memoryless
    /// attachments found since the renderer was created; each is also reported as an error.
    uint64_t attachmentViolationCount() const { return attachmentViolations_; }
    /// Compares what each recorded operation's encoders touch with what it declared
    /// (`TaskRecorder::setAuditsDeclarations`); on under `LIGHTMORPH_ATTACHMENT_VERIFY=1`.
    void setAuditsTaskDeclarations(bool audits) { taskRecorder_.setAuditsDeclarations(audits); }
    /// Textures an operation read or wrote without declaring them, since the renderer was made.
    uint64_t undeclaredTaskAccessCount() const { return taskRecorder_.undeclaredAccessCount(); }
    /// The frame description's checks (`TaskRecorder`): invalid blit steps and the groups recorded.
    const TaskRecorder &taskRecorder() const { return taskRecorder_; }
    uint64_t auditedTaskCount() const { return taskRecorder_.auditedOperationCount(); }
    /// Composite variants: an instance whose clips or edge antialiasing are proven to have no
    /// effect runs a fragment function without them, and a clipped entry with a large interior
    /// is split into that interior and the bands around it. Every variant writes the bytes the
    /// general composite would. `LIGHTMORPH_COMPOSITE_VARIANTS=0` disables it at construction.
    void setCompositeVariantsEnabled(bool enabled) {
        compositeVariantsEnabled_ = enabled;
        frameBuilder_.setCompositeVariantsEnabled(enabled);
    }
    /// Solid fills: content that is one color over its bounds (ShapeLayer::uniformFillColor) is
    /// drawn from its color, without an atlas slot. The color is exact where the slot held it at
    /// the atlas's precision, a declared approximation within the display-space gate.
    /// `LIGHTMORPH_SOLID_FILLS=0` disables it at construction.
    void setSolidFillsEnabled(bool enabled) { frameBuilder_.setSolidFillsEnabled(enabled); }
    void setRasterCacheEnabled(BOOL enabled);
    /// Replaces the queue the renderer encodes into (tests read intermediate stages through it).
    void setCommandQueue(id<MTLCommandQueue> queue) { commandQueue_ = queue; }
    void setSDFCacheEnabled(bool enabled);
    /// Disabling gives SDF layers a new version every frame (`LIGHTMORPH_SDF_INTERFRAME_CACHE=0`), so an
    /// eligible field is redrawn into a new retained surface every frame for cache-reuse comparison.
    void setSDFInterframeCacheEnabled(bool enabled) { frameBuilder_.setSDFInterframeCacheEnabled(enabled); }
    void setRecordsFrameMetrics(BOOL enabled);
    /// Pass details: while frame metrics are recorded, each frame also records every encoder
    /// with its reason and layer, and every draw with its pipeline, instances, clips, shaded
    /// pixels and layers (`FrameMetrics::passes`). `LIGHTMORPH_PASS_LOG=1` enables it at construction.
    void setRecordsPasses(bool records) { recordsPasses_ = records; }
    lightmorph::FrameMetrics lastFrameMetrics();
    /// Receives each frame's metrics once they are final, on the thread that renders. Frames
    /// that commit nothing are reported with a submission outcome; committed frames are
    /// reported once GPU execution has been observed. Only invoked while metrics are recorded.
    void setFrameMetricsHandler(std::function<void(const lightmorph::FrameMetrics &)> handler);

    /// GPU execution is asynchronous by default: `renderFrame` returns after commit and at most
    /// `maxFramesInFlight` frames are outstanding. Waiting restores the synchronous contract for
    /// outputs that read the texture back; switching to waiting drains outstanding frames first.
    void setWaitsForCompletion(bool waits);
    bool waitsForCompletion() const { return waitsForCompletion_; }
    /// Clamped to at least one.
    void setMaxFramesInFlight(uint32_t count);
    uint32_t maxFramesInFlight() const { return maxFramesInFlight_; }
    /// True when a frame may be committed without exceeding the in-flight limit.
    bool canSubmitFrame() const;
    /// Applies the outcome of every frame whose GPU execution has finished: final metrics, and
    /// cache invalidation plus a redraw request after a GPU failure. Runs on the thread that
    /// renders and does not depend on the output, a drawable or a pending redraw. Hosts call it
    /// from their completion handler before deciding whether to render.
    void processCompletedFrames();
    /// Invoked from a Metal completion callback, on an arbitrary thread, after a frame's outcome
    /// is recorded. Hosts hop to their rendering thread and call `processCompletedFrames`.
    void setFrameCompletionHandler(std::function<void()> handler);
    /// Blocks until every committed frame has completed, then processes them. Tests and
    /// synchronous hosts only; the destructor never waits.
    void waitForOutstandingFrames();
    /// The queue of committed frames, for hosts and tests that inspect or simulate completion.
    std::shared_ptr<FrameSubmissionQueue> frameSubmissions() const { return submissions_; }
    /// `ThreadingMode::RenderThread`: completed backdrop luma notifications gathered on the render
    /// thread since the last call, for `RenderThread::processNotifications` on the owning thread.
    std::vector<std::function<void()>> takeCompletedLumaNotifications();

    /// Subtrees whose effective opacity is at most this threshold are not rendered when they
    /// produce color composited source-over and nothing outside them reads their results. The
    /// default 0 skips only invisible subtrees and leaves pixels identical; a positive threshold
    /// is an approximation that trades small alpha tails for fewer filter evaluations, and a
    /// negative one disables the cull.
    /// Bytes the transient pool may keep resident when idle; 0 restores the automatic budget
    /// (an envelope of six full-drawable RGBA16 surfaces, clamped to 50-400 MB, less the bytes of
    /// the surfaces the renderer owns outside the pool). An override sets the pool's budget alone.
    void setTexturePoolBudget(uint64_t bytes) { texturePoolBudgetOverride_ = bytes; }
    /// Clears released pool textures to magenta before reuse; see `TexturePool`.
    void setPoisonsReleasedTextures(bool poisons) { poisonsReleasedTextures_ = poisons; }
    /// Creates the shared atlas and dedicated content textures. Tests replace it to make an
    /// allocation fail; a null allocator restores the device's.
    using ContentTextureAllocator = std::function<id<MTLTexture>(MTLTextureDescriptor *)>;
    void setContentTextureAllocator(ContentTextureAllocator allocator) { contentTextureAllocator_ = std::move(allocator); }
    id<MTLDevice> device() const { return device_; }
    uint64_t texturePoolBudget() const { return texturePool_->byteBudget(); }
    uint64_t retiredInFlightBytes() const { return retiredInFlightBytes_; }
    /// The identities of the textures frames refer to (`rendering::SurfaceRegistry`).
    lightmorph::metal::SurfaceTable &surfaceTable() const { return *surfaces_; }
    /// The renderer-owned frame target of the last frame drawn through one, or nil; for tests.
    id<MTLTexture> frameTarget() const { return frameTarget_; }
    /// The textures the backdrop buffers of the scene's group list hold for this renderer between
    /// frames (surface, output and chain each counted once); for tests.
    size_t backdropBufferTextureCount();
    /// The bytes of the persistent textures of the group buffers this renderer keeps.
    uint64_t backdropBufferBytes() const;
    /// Nodes in the scene snapshot of the last rendered frame, whether or not metrics are recorded.
    /// Drops every transient resource between frames (pool, raster cache, decoded image
    /// textures and bitmaps) and requests a redraw. Hosts call it under memory pressure.
    void releaseTransientResources();
    /// Frees the pooled textures of the frames before, and what was kept for contents that are gone since the
    /// last one. The pool trims itself as frames are drawn, so the host calls this once nothing has moved for a
    /// while. What shows stays, and no frame is drawn.
    void trimIdleResources();
    /// The total over every resident resource; tests and measurements read and resize it.
    lightmorph::rendering::ResourceBudget &resourceBudget() { return resourceBudget_; }

    void setOpacityCullThreshold(double threshold) { frameBuilder_.setOpacityCullThreshold(threshold); }
    /// The rasterizer executing `content` in this renderer, created through the content registry on
    /// first use and released once the model expires.
    std::shared_ptr<ContentRasterizer> rasterizerForContent(const std::shared_ptr<lightmorph::LayerContent> &content);
    // A solid fill as a pooled raster of its color, for passes that sample a texture; other
    // entries are returned unchanged.
    std::shared_ptr<RenderContent> materializeSolidFill(const std::shared_ptr<RenderContent> &content, RenderContext &context);
    std::shared_ptr<ContentRasterizer> rasterizerForLayer(const LayerRef &layer);
    std::map<std::weak_ptr<lightmorph::LayerContent>, std::shared_ptr<ContentRasterizer>, std::owner_less<std::weak_ptr<lightmorph::LayerContent>>> contentRasterizers_;
    FilterPass *filterPass(const std::shared_ptr<lightmorph::Filter> &filter);
    std::optional<FilterOutput> applyFilter(const std::shared_ptr<lightmorph::Filter> &filter, const FilterInputs &inputs, RenderContext &context);
    std::map<std::weak_ptr<lightmorph::Filter>, std::unique_ptr<FilterPass>, std::owner_less<std::weak_ptr<lightmorph::Filter>>> filterImplementations_;
    void copyFrame(id<MTLTexture> frame, id<MTLTexture> drawable, std::shared_ptr<RenderContext> context);
    /// Encodes a copy of the frame's pixels into a shared buffer for `framePixelsDigest`; nil
    /// when `frame` cannot be read (a framebuffer-only drawable) or has an unlisted format.
    id<MTLBuffer> copyFramePixels(id<MTLTexture> frame, id<MTLCommandBuffer> commandBuffer, const RenderContext &context);
    static uint64_t framePixelsDigest(id<MTLBuffer> pixels);
    std::shared_ptr<ShaderResources> shaderResources() const { return shaderResources_; }
    std::shared_ptr<lightmorph::metal::RenderContent> chainContentForLayer(LayerRef layer, const lightmorph::rendering::SurfaceRef &surface, lightmorph::ContentEncoding encoding, std::shared_ptr<RenderContext> context);
    /// Sets the texels of `rects` in `texture` to zero with copies from a cleared tile.
    void clearAtlasRects(id<MTLTexture> texture, const std::vector<CGRect> &rects, std::shared_ptr<RenderContext> context);
    id<MTLTexture> newContentTexture(MTLTextureDescriptor *descriptor, RenderContext &context);
    /// Copies the pixels of `kept`, held by `from` for `fromWindow`, to where `to` holds them for
    /// `toWindow` (the two may be one texture). False when a pooled copy could not be acquired.
    bool moveWindowPixels(id<MTLTexture> from, id<MTLTexture> to, const lightmorph::Rect &fromWindow, const lightmorph::Rect &toWindow, const lightmorph::Rect &kept, RenderContext &context);
    id<MTLRenderPipelineState> backdropCopyPipeline(
        lightmorph::rendering::BackdropDownsampleMode mode, bool blends, MTLPixelFormat pixelFormat
    );
    /// Encodes a backdrop capture's copy (`rendering::BackdropCopy`) in `context`; false when nothing
    /// could be encoded.
    bool encodeBackdropCopy(const lightmorph::rendering::BackdropCopy &copy, RenderContext &context);
    /// Encodes a two-pass compute reduction of `region` in `surface` and delivers the raw
    /// alpha-weighted Rec.709 luminance once the command buffer completes.
    void encodeBackdropLumaMeasurement(
        const lightmorph::rendering::SurfaceRef &surface,
        const lightmorph::rendering::PixelBounds &region,
        lightmorph::rendering::BackdropMeasureCompletion completion,
        RenderContext &context
    );
    id<MTLRenderPipelineState> projectionPipelineForFormat(MTLPixelFormat format);
    void encodeProjection(const lightmorph::rendering::SurfaceRef &target, const lightmorph::rendering::ProjectionDraw &draw, RenderContext &context);
    id<MTLRenderPipelineState> meshPipelineForFormat(MTLPixelFormat format);
    void encodeMesh(const lightmorph::rendering::SurfaceRef &target, const lightmorph::rendering::MeshDraw &draw, RenderContext &context);
    /// Draws `contents` into `texture`; its first pass clears the texture unless `loadsTarget`. With
    /// `keptPassReleases` the list leaves its last pass open in `context` for its caller, which
    /// resumes it (for a corner mask's restoration), and appends there the
    /// textures it consumed, which the caller returns once that
    /// pass has ended (a release under `LIGHTMORPH_POISON_RELEASED` overwrites a texture only outside a
    /// pass). Every other list, including those its entries draw through copied contexts, ends its
    /// own pass and returns its own textures.
    /// The native draw of a composite run, prepared from the run alone; `inputs` receives
    /// the textures it reads.
    RenderTaskDraw prepareCompositeRun(
        const lightmorph::rendering::CompositeRun &compositeRun,
        std::span<const lightmorph::rendering::CompositeBatch> batches,
        MTLPixelFormat pixelFormat,
        id<MTLRenderPipelineState> pipelineState,
        const std::shared_ptr<RenderContext> &context,
        bool hasTask,
        TaskInputs &inputs
    );
    void drawContents(const std::vector<std::shared_ptr<lightmorph::metal::RenderContent>> &contents, const lightmorph::rendering::SurfaceRef &target, const CaptureTarget *capture, CGPoint translation, std::shared_ptr<RenderContext> context, bool capturesPreviousContents = false, bool loadsTarget = false, std::vector<std::shared_ptr<lightmorph::metal::RenderContent>> *keptPassReleases = nullptr);
private:
    /// Copies an output's pixels into the output's own texture in `context` (`rendering::OutputCopier`):
    /// the layer's exact pixels, or the result's region.
    lightmorph::rendering::SurfaceRef copyOutputPixels(const lightmorph::rendering::OutputCopy &request, RenderContext &context);
    std::shared_ptr<RenderContent> resolvedOutput(const std::shared_ptr<RenderContent> &reference);
    /// A shadow mesh's buffers, made once per `rendering::ShadowDraw` when it is first encoded.
    struct EncodedShadowMesh {
        id<MTLBuffer> vertices = nil;
        id<MTLBuffer> indices = nil;
    };
    /// The mesh buffers of `draw`, made on its first encoding; null when they cannot be allocated.
    const EncodedShadowMesh *encodedShadowMesh(const lightmorph::rendering::ShadowDraw &draw, lightmorph::FrameMetrics *metrics);
    // The frame is drawn here when its root contains a backdrop and the drawable cannot be
    // sampled, then copied to the drawable. The renderer owns it outside the texture pool, so it
    // has the drawable's exact pixel size and format and is never bucketed, poisoned or handed to
    // another pass. Created when first needed, recreated when the drawable's size or format
    // changes, dropped by `releaseTransientResources` and `recoverFromFailedFrame`.
    id<MTLTexture> frameTarget_ = nil;
    /// Counts the frame targets made: Core redraws a frame's damage only into the target it drew last.
    uint64_t frameTargetGeneration_ = 0;
    id<MTLTexture> frameTargetForDrawable(id<MTLTexture> drawable, RenderContext &context);
    // Bytes of the frame target and retained shadow textures outside the pool; they
    // count against the automatic pool budget's envelope.
    uint64_t ownedSurfaceBytes() const;
    uint64_t shadowTextureBytes() const;
    /// Lets go of what draws the contents and the filters that no longer exist. That of a video holds its decoder.
    void discardExpiredResources();
    void rootLayerDidChange() override;
    void layerDidChange(lightmorph::Layer &layer, lightmorph::LayerChange change) override;
    bool renderFrame() override;
    /// Invalidates the rasters of every content `layer`'s subtree reaches, through portals. With
    /// `keepsCurrentRasters` (a subtree that joined the tree, a portal that replaced its source) a
    /// content keeps a raster this renderer made from its current inputs (`rasterIsCurrent`).
    void invalidateContents(const LayerRef &layer, bool keepsCurrentRasters = false);
    /// Releases per-frame state however the frame ended. Performs no recovery and never throws.
    void finishFrame() noexcept;
    struct FrameCleanup {
        LayerRenderer *renderer;
        ~FrameCleanup() { renderer->finishFrame(); }
    };
    /// Reports a frame that committed nothing through the metrics handler.
    void reportUnsubmittedFrame(RenderContext &context, lightmorph::FrameStatus status, double frameStart);
    /// Restores the state a frame modified before its encoding failed without a commit.
    void restoreUnsubmittedFrame();
    /// Invalidates results a failed command buffer may have produced and requests a redraw.
    void recoverFromFailedFrame(uint64_t submission);
    /// Drops the textures contents keep themselves whose pixels a frame's GPU work was to write,
    /// when that work did not run: an abandoned or failed frame (`discardUnrenderedTextures`).
    void discardUnrenderedResources();
    /// Checks the committed frame's attachment accesses and reports every violation.
    void verifyAttachmentAccesses(lightmorph::FrameMetrics *metrics);

    std::shared_ptr<RenderOutput> output_;
    lightmorph::rendering::VideoPresentation video_;
    id<MTLDevice> device_{};
    NSUInteger maxTextureDimension_ = 8192;
    std::shared_ptr<lightmorph::metal::TexturePool> texturePool_{};
    /// Core identities of every texture a frame refers to (`rendering::SurfaceRegistry`).
    std::shared_ptr<lightmorph::metal::SurfaceTable> surfaces_ = std::make_shared<lightmorph::metal::SurfaceTable>();
    bool poisonsReleasedTextures_ = false;
    /// Records each frame's passes and encodes them before the command buffer is committed.
    /// It serves every frame, under a new generation each.
    TaskRecorder taskRecorder_;
    /// The composite pipelines of one pixel format, by compositing mode, variant and solid fill.
    struct CompositePipelineEntry {
        /// One slot per compositing mode (`CompositingMode`), composite variant and solid fill.
        static constexpr size_t kCount = 4 * lightmorph::rendering::kCompositeVariantCount * 2;
        MTLPixelFormat format;
        std::array<id<MTLRenderPipelineState>, kCount> pipelines;
        /// The unblended `Plain` pipelines for opaque instances, textured and solid.
        std::array<id<MTLRenderPipelineState>, 2> opaquePipelines;
    };
    /// Looked up per draw without string keys.
    std::vector<CompositePipelineEntry> compositePipelines_;
    bool compositeVariantsEnabled_ = true;

    BOOL recordFrameMetrics_{};
    bool recordsPasses_ = false;
    lightmorph::FrameMetrics lastMetrics_{};
    std::function<void(const lightmorph::FrameMetrics &)> frameMetricsHandler_;
    uint64_t metricsSequence_ = 0;
    /// Metrics of committed frames awaiting their GPU outcome, keyed by submission.
    struct PendingMetrics {
        uint64_t submission;
        lightmorph::FrameMetrics metrics;
    };
    std::deque<PendingMetrics> pendingMetrics_;
    /// Submission whose metrics still need the frame-end pool figures.
    uint64_t metricsSubmissionPendingCleanup_ = 0;
    /// 0 sizes the pool budget from the drawable; otherwise the explicit budget in bytes.
    uint64_t texturePoolBudgetOverride_ = 0;
    /// Textures evicted from the pool while a submitted frame may still retain them, by the
    /// submission that last used them; released and uncounted once that submission completes.
    struct RetiredTextures {
        uint64_t submission;
        std::vector<id<MTLTexture>> textures;
        uint64_t bytes;
    };
    std::deque<RetiredTextures> retiredTextures_;
    uint64_t retiredInFlightBytes_ = 0;
    uint64_t lastCommittedSubmission_ = 0;
    uint64_t dependencyBuildsReported_ = 0;
    std::shared_ptr<FrameSubmissionQueue> submissions_;
    bool waitsForCompletion_ = false;
    uint32_t maxFramesInFlight_ = 2;
    bool processingCompletedFrames_ = false;

    /// Atlas textures replaced during this frame; released once the frame's GPU work has completed.
    std::vector<id<MTLTexture>> retiredAtlases_{};
    /// A zeroed tile per atlas pixel format, the source for clearing a reused slot.
    std::unordered_map<MTLPixelFormat, id<MTLTexture>> atlasClearTiles_{};
    ContentTextureAllocator contentTextureAllocator_{};

    id<MTLCommandQueue> commandQueue_{};
    std::shared_ptr<ShaderResources> shaderResources_;
    /// The composite pass's instanced quad (`lightmorph::shader::VertexIn`); the full-screen quad lives in the shader resources.
    id<MTLBuffer> quadVertexBuffer_{};
    id<MTLTexture> errorTexture_{};
    id<MTLTexture> transparentTexture_{};
    /// The gradient dither's noise tile (`createGradientNoiseTexture`), made when a gradient is first drawn.
    id<MTLTexture> gradientNoiseTexture_{};
    id<MTLTexture> gradientNoiseTexture();
    lightmorph::DiagnosticGate frameGate_;
    lightmorph::DiagnosticGate attachmentVerifyGate_;
    /// A blur sequence Core built that the backend could not execute (`OffscreenExecution::drawBlur`).
    lightmorph::DiagnosticGate blurGate_;
    lightmorph::rendering::AttachmentAccessLog attachmentLog_;
    uint64_t attachmentViolations_ = 0;

    void verifySceneAgainstFullWalk(LayerRef layer, CGFloat renderScale, lightmorph::FrameMetrics *metrics, lightmorph::rendering::ContentBackend &contents);
    /// Reports the bytes of the categories whose owners keep their own policy to the budget.
    void updateReportedResourceBytes();

    lightmorph::DiagnosticGate sceneVerifyGate_;
    lightmorph::rendering::SceneSnapshot scene_;
    /// The frame-construction policy moved into Core.
    lightmorph::rendering::FrameBuilder frameBuilder_{scene_};
    /// The backend execution adapter for scene traversal (`rendering::FrameTraversalBackend`): the
    /// builder's Core contexts are executed with the frame root's execution state.
    class TraversalBackend final : public lightmorph::rendering::FrameTraversalBackend {
    public:
        explicit TraversalBackend(LayerRenderer &renderer) : renderer_(renderer) {}
        std::unique_ptr<lightmorph::rendering::RasterExecution> rasterExecution(const lightmorph::RenderContext &context) override;
        lightmorph::rendering::SurfaceRef transparentSurface() override;
        uint64_t allocatedBytes(const lightmorph::rendering::SurfaceRef &surface) const override;
        bool retainSurfaceForCache(const lightmorph::rendering::SurfaceRef &surface) override;
        std::unique_ptr<lightmorph::rendering::ProjectionBackend> projection() override;
        lightmorph::rendering::ShadowBackend &shadows() override;
        lightmorph::rendering::ContentBackend &contents() override;
        lightmorph::rendering::SurfaceRef errorSurface() override;
        lightmorph::rendering::SurfaceRef createGradientColorMapSurface(
            const lightmorph::rendering::GradientColorMap &map,
            lightmorph::FrameMetrics *metrics
        ) override;

    private:
        LayerRenderer &renderer_;
        /// The open attributions, innermost last; a deque constructs each in place.
    };
    TraversalBackend traversalBackend_{*this};
    /// The shadows' surfaces for Core (`rendering::ShadowBackend`): path masks blurred into
    /// textures and the rectangle lookup, registered as surfaces.
    class ShadowExecution final : public lightmorph::rendering::ShadowBackend {
    public:
        explicit ShadowExecution(LayerRenderer &renderer) : renderer_(renderer) {}
        double clock() override;
        lightmorph::rendering::SurfaceRef createMaskSurface(
            const std::vector<uint8_t> &pixels,
            int width,
            int height,
            lightmorph::FrameMetrics *metrics
        ) override;
        lightmorph::rendering::SurfaceRef createShadowLookupSurface(lightmorph::FrameMetrics *metrics) override;
        bool prepareShadowMesh(const lightmorph::rendering::ShadowDraw &draw, DiagnosticGate &diagnostics, lightmorph::FrameMetrics *metrics) override;

    private:
        LayerRenderer &renderer_;
    };
    ShadowExecution shadowExecution_{*this};
    /// Projection execution for Core (`rendering::ProjectionBackend`) on `base`'s
    /// execution state: the frame root's during the traversal, the drawing list's for a deferred
    /// projection group.
    class ProjectionExecution final : public lightmorph::rendering::ProjectionBackend {
    public:
        ProjectionExecution(LayerRenderer &renderer, std::shared_ptr<RenderContext> base)
            : renderer_(renderer), base_(std::move(base)) {}
        lightmorph::rendering::SurfaceRef acquireSurface(size_t width, size_t height, const lightmorph::RenderContext &context) override;
        lightmorph::rendering::SurfaceRef acquireMipmappedSurface(size_t width, size_t height, const lightmorph::rendering::SurfaceRef &source, const lightmorph::RenderContext &context) override;
        void encodeMipmapChain(std::vector<lightmorph::rendering::BlitStep> steps, size_t copyWidth, size_t copyHeight, const lightmorph::rendering::SurfaceRef &mip, const lightmorph::RenderContext &context) override;
        void releaseSurface(const lightmorph::rendering::SurfaceRef &surface, const lightmorph::RenderContext &context) override;
        bool canDrawProjection(const lightmorph::RenderContext &context) override;
        void drawProjection(const lightmorph::rendering::SurfaceRef &target, const lightmorph::rendering::ProjectionDraw &draw, const lightmorph::RenderContext &context) override;
        bool canDrawMesh(const lightmorph::RenderContext &context) override;
        void drawMesh(const lightmorph::rendering::SurfaceRef &target, const lightmorph::rendering::MeshDraw &draw, const lightmorph::RenderContext &context) override;
        void drawList(const lightmorph::rendering::ContentList &contents, const lightmorph::rendering::SurfaceRef &target, const CaptureTarget *capture, const lightmorph::RenderContext &context) override;
        std::unique_ptr<lightmorph::rendering::DrawListBackend> groupLists(const lightmorph::RenderContext &context) override;
        std::shared_ptr<RenderContent> materializeSolidFill(const std::shared_ptr<RenderContent> &content, const lightmorph::RenderContext &context) override;
        lightmorph::rendering::SurfaceRef errorSurface() override;
        lightmorph::FrameMetrics *frameMetrics() override;
        void traceCaptureMap(
            const DeferredGroup &group,
            const CaptureTarget &capture,
            size_t firstPass,
            const lightmorph::Rect &bounds,
            const std::shared_ptr<RenderContent> &output,
            double renderScale
        ) override;

    private:
        /// `layout` on the base's execution state, with the draw-time state starting empty.
        std::shared_ptr<RenderContext> execution(const lightmorph::RenderContext &layout) const;

        LayerRenderer &renderer_;
        std::shared_ptr<RenderContext> base_;
    };
    /// Content facts and execution for Core's content storage (`rendering::ContentBackend`):
    /// content rasterizers through the registry, content surfaces, clears, copies, and the
    /// frame's batched rasterization, in the frame's root execution context.
    class ContentExecution final : public lightmorph::rendering::ContentBackend {
    public:
        explicit ContentExecution(LayerRenderer &renderer) : renderer_(renderer) {}
        /// The frame's root execution context while a frame is built; null otherwise.
        void setFrameContext(std::shared_ptr<RenderContext> context) { context_ = std::move(context); }
        lightmorph::rendering::ContentHandle contentForLayer(const LayerRef &layer) override { return renderer_.rasterizerForLayer(layer); }
        lightmorph::rendering::ContentHandle handleForContent(const std::shared_ptr<lightmorph::LayerContent> &content) override {
            return renderer_.rasterizerForContent(content);
        }
        lightmorph::Size preparedSize(const lightmorph::rendering::ContentHandle &content, double scale) override;
        lightmorph::Size preparedRasterSize(const lightmorph::rendering::ContentHandle &content, double scale) override;
        std::optional<lightmorph::Color> prepareSolidFill(const lightmorph::rendering::ContentHandle &content) override;
        bool isImageContent(const lightmorph::rendering::ContentHandle &content) override;
        bool requiresHighPrecisionTexture(const lightmorph::rendering::ContentHandle &content) override;
        bool rendersRegions(const lightmorph::rendering::ContentHandle &content) override;
        lightmorph::RenderState preparationState(const lightmorph::rendering::ContentHandle &content) override;
        bool rendersOpaque(const lightmorph::rendering::ContentHandle &content) override;
        bool takesVideoFrame(const lightmorph::rendering::ContentHandle &content) override;
        lightmorph::rendering::SurfaceRef drawVideoFrame(const lightmorph::rendering::ContentHandle &content, uint32_t &width, uint32_t &height) override;
        lightmorph::rendering::SurfaceRef standaloneSurface(const lightmorph::rendering::ContentHandle &content, lightmorph::Size targetPixelSize, const lightmorph::RenderContext &context) override;
        lightmorph::rendering::SurfaceRef acquireContentSurface(size_t width, size_t height, lightmorph::PixelFormat format) override;
        bool drawEncodedContent(const lightmorph::rendering::ContentHandle &content, const lightmorph::rendering::EncodedContentDraw &draw) override;
        lightmorph::rendering::SurfaceRef allocateContentSurface(AtlasKind kind, size_t width, size_t height) override;
        void clearRects(const lightmorph::rendering::SurfaceRef &surface, const std::vector<lightmorph::Rect> &rects) override;
        bool overwritesFullAtlasSlot(const lightmorph::rendering::ContentHandle &content) const override;
        void copyContents(std::vector<lightmorph::rendering::BlitStep> copies) override;
        bool moveWindowPixels(
            const lightmorph::rendering::SurfaceRef &from,
            const lightmorph::rendering::SurfaceRef &to,
            const lightmorph::Rect &fromWindow,
            const lightmorph::Rect &toWindow,
            const lightmorph::Rect &kept
        ) override;
        void beginAtlasUpdate() override;
        void endAtlasUpdate() override;
        void rasterize(
            const lightmorph::rendering::ContentHandle &content,
            const lightmorph::rendering::SurfaceRef &target,
            const lightmorph::Rect &targetRect,
            const std::optional<lightmorph::Rect> &region,
            std::function<void(bool)> completion
        ) override;
        void retireSurface(const lightmorph::rendering::SurfaceRef &surface) override;
        void traceAtlasRefresh(
            const lightmorph::rendering::ContentHandle &content,
            const lightmorph::rendering::AtlasSlot &slot,
            const lightmorph::rendering::AtlasSlotRequest &request,
            bool invalidated,
            bool scaleChanged
        ) override;

    private:
        static ContentRasterizer &rasterizer(const lightmorph::rendering::ContentHandle &content) {
            return *static_cast<ContentRasterizer *>(content.get());
        }
        LayerRenderer &renderer_;
        std::shared_ptr<RenderContext> context_;
        std::optional<AtlasUpdateBatch> batch_;
        std::optional<PassAttributionScope> attribution_;
    };
    ContentExecution contentExecution_{*this};
    /// Backend execution of the phases of one frame Core builds (`rendering::FrameBuilder::buildFrame`)
    /// and the facts those phases read.
    class FrameExecution final : public lightmorph::rendering::FrameBuildBackend {
    public:
        FrameExecution(LayerRenderer &renderer, std::shared_ptr<RenderContext> context, id<MTLTexture> drawable);
        ~FrameExecution() override;
        double clock() override;
        double currentTime() override;
        bool takeWholeFrameRedraw() override { return renderer_.takeWholeFrameRedraw(); }
        const void *targetIdentity() override { return &renderer_; }
        bool isSampleable(const lightmorph::rendering::SurfaceRef &surface) override;
        lightmorph::rendering::SurfaceRef frameTarget() override;
        lightmorph::rendering::FrameTraversalBackend &traversal() override { return renderer_.traversalBackend_; }
        void beginComposition() override { renderer_.traversalRoot_ = *context_; }
        void drawRootList(const lightmorph::rendering::ContentList &contents, const lightmorph::rendering::SurfaceRef &target, const CaptureTarget *capture) override;
        bool retainsFrameTarget() override { return true; }
        uint64_t frameTargetGeneration() override { return renderer_.frameTargetGeneration_; }
        lightmorph::rendering::SurfaceRef acquireFrameSurface(size_t width, size_t height) override;
        void releaseFrameSurface(const lightmorph::rendering::SurfaceRef &surface) override;
        void copyFrameRegion(
            const lightmorph::rendering::SurfaceRef &from,
            std::array<int32_t, 2> sourceOrigin,
            const lightmorph::rendering::SurfaceRef &to,
            lightmorph::rendering::PixelBounds region
        ) override;
        LayerRef rootLayer() override { return renderer_.renderLayer(); }
        const lightmorph::rendering::RenderTree *renderTree() override { return renderer_.renderTree(); }
        lightmorph::rendering::ContentBackend &contents() override { return renderer_.contentExecution_; }
        double takeUpdateTime() override;
        void verifyScene() override;
        void sceneDidUpdate() override;

    private:
        LayerRenderer &renderer_;
        std::shared_ptr<RenderContext> context_;
        id<MTLTexture> drawable_;
    };
    /// Executes a Core draw list (`rendering::FrameBuilder::drawList`) into one target in
    /// one execution context.
    class DrawListExecution final : public lightmorph::rendering::DrawListBackend {
    public:
        DrawListExecution(LayerRenderer &renderer, id<MTLTexture> target, std::shared_ptr<RenderContext> context)
            : renderer_(renderer), target_(target), context_(std::move(context)) {}
        const lightmorph::RenderContext &context() const override { return *context_; }
        bool canDrawComposites() override;
        bool hasOpenPass() const override { return (bool)context_->currentRenderTask; }
        void drawCompositeRun(lightmorph::rendering::CompositeBatcher &batcher, lightmorph::rendering::CompositeRun &run, lightmorph::rendering::LoadAction load) override;
        void endPass() override { context_->endRenderEncoding(); }
        void releaseSurface(const lightmorph::rendering::SurfaceRef &surface) override;
        uint64_t allocatedBytes(const lightmorph::rendering::SurfaceRef &surface) const override;
        lightmorph::rendering::SurfaceRef acquireDrawableSurface(size_t width, size_t height) override;
        lightmorph::rendering::SurfaceRef acquireTargetSurface(size_t width, size_t height) override;
        void drawNestedList(const lightmorph::rendering::DrawListRequest &request, const std::optional<lightmorph::rendering::GroupSurfaceLayout> &layout) override;
        bool copySurfaceRegion(const lightmorph::rendering::BlitStep &step) override;
        lightmorph::rendering::SurfaceRef errorSurface() override;
        std::unique_ptr<lightmorph::rendering::RasterExecution> groupExecution(
            const lightmorph::RenderContext &layout,
            const lightmorph::rendering::BackdropChain *chain,
            const lightmorph::rendering::SurfaceRef &chainSource
        ) override;
        void drawGroupList(
            const lightmorph::rendering::DrawListRequest &request,
            const lightmorph::RenderContext &layout,
            const lightmorph::rendering::BackdropChain *chain,
            const lightmorph::rendering::SurfaceRef &chainSource
        ) override;
        bool compositeVibrantColorMatrix(
            const lightmorph::rendering::PointwiseFilterDraw &draw,
            const DeferredGroup &group,
            const lightmorph::RenderContext &layout
        ) override;
        std::unique_ptr<lightmorph::rendering::ProjectionBackend> projection() override;
        bool supportsImageBlocks() override;
        lightmorph::rendering::SurfaceRef acquireCaptureSurface(size_t width, size_t height, lightmorph::rendering::BackdropCopyForm form) override;
        bool encodeBackdropCopy(const lightmorph::rendering::BackdropCopy &copy) override;
        void encodeBackdropLumaMeasurement(
            const lightmorph::rendering::SurfaceRef &surface,
            const lightmorph::rendering::PixelBounds &region,
            lightmorph::rendering::BackdropMeasureCompletion completion
        ) override;
        std::optional<lightmorph::rendering::BackdropChain> prepareGlassChain(
            const lightmorph::rendering::SurfaceRef &output,
            const lightmorph::rendering::PixelBounds &rect,
            const lightmorph::rendering::VariableBlurChain &chain
        ) override;
        void retainForPersistentUse(const lightmorph::rendering::SurfaceRef &surface) override;
        void returnFromPersistentUse(const lightmorph::rendering::SurfaceRef &surface) override;
        bool isTargetSampleable() override { return textureIsSampleable(target_); }
        bool supportsProgrammableBlending() const override;
        bool supportsCornerMaskAttachment() override;
        bool hasAliasedCornerMaskPipelines() override;
        bool hasPackedCornerMaskPipelines(lightmorph::rendering::CornerMaskRestore restore) override;
        lightmorph::rendering::OpenPassIdentity openPass() const override;
        bool openLoadingPass() override;
        lightmorph::rendering::SurfaceRef saveCornerRegions(
            size_t width,
            size_t height,
            const std::vector<lightmorph::rendering::CornerMaskSave> &saves,
            uint64_t savedPixels
        ) override;
        bool encodeCornerMaskIndices(const lightmorph::rendering::CornerMaskIndices &indices) override;
        void drawCornerMaskCopy(const lightmorph::rendering::CornerMaskDraw &draw) override;
        void drawCornerMaskRestore(const lightmorph::rendering::CornerMaskDraw &draw, const lightmorph::rendering::SurfaceRef &saved) override;
        void traceAccumulatedCapture(
            const DeferredGroup &group,
            const CaptureTarget &capture,
            size_t firstPass,
            size_t index,
            const lightmorph::rendering::SurfaceRef &accumulated,
            const lightmorph::rendering::PixelEdges &held
        ) override;
        bool tracesGroups() const override { return renderer_.traceGroups_; }
        void traceGroup(
            const DeferredGroup &group,
            bool accumulates,
            uint64_t encodersBefore,
            uint64_t filtersBefore,
            bool directComposition
        ) override;

    private:
        LayerRenderer &renderer_;
        id<MTLTexture> target_;
        std::shared_ptr<RenderContext> context_;
        id<MTLRenderPipelineState> pipeline_ = nil;
    };
    /// Execution of one raster, filter chain, or output copy in one Metal context
    /// (`rendering::RasterExecution`).
    class OffscreenExecution final : public lightmorph::rendering::RasterExecution {
    public:
        OffscreenExecution(LayerRenderer &renderer, std::shared_ptr<RenderContext> context)
            : renderer_(renderer), context_(std::move(context)) {}
        const lightmorph::RenderContext &context() const override { return *context_; }
        std::optional<FilterOutput> applyFilter(const std::shared_ptr<lightmorph::Filter> &filter, const FilterInputs &inputs) override;
        std::optional<FilterOutput> drawColorMatrix(const lightmorph::rendering::FilterChainNode &node, const RenderContent &input, bool inPlace) override;
        void releaseSurface(const lightmorph::rendering::SurfaceRef &surface) override;
        bool isPlaceholderSurface(const lightmorph::rendering::SurfaceRef &surface) const override;
        bool supportsProgrammableBlending() const override;
        lightmorph::rendering::SurfaceRef acquireRasterSurface() override;
        void drawList(const lightmorph::rendering::ContentList &contents, const lightmorph::rendering::SurfaceRef &target, const CaptureTarget *capture) override;
        lightmorph::rendering::SurfaceRef copyOutput(const lightmorph::rendering::OutputCopy &copy) override;
        lightmorph::rendering::SurfaceRef acquireFieldSurface(size_t width, size_t height) override;
        lightmorph::rendering::SurfaceRef allocateRetainedFieldSurface(const lightmorph::rendering::PixelBounds &allocation) override;
        bool drawSDFField(const lightmorph::rendering::SDFFieldDraw &draw, const lightmorph::rendering::SurfaceRef &target) override;
        lightmorph::DestinationPrecision destinationPrecision() const override;
        lightmorph::rendering::BlurCapabilities blurCapabilities() const override;
        lightmorph::rendering::SurfaceRef prepareBlurSource(const RenderContent &input, const lightmorph::rendering::PixelBounds &bounds) override;
        lightmorph::rendering::SurfaceRef drawBlur(const lightmorph::rendering::BlurDraw &blur) override;
        lightmorph::rendering::SurfaceRef drawVariableBlur(const lightmorph::rendering::VariableBlurDraw &draw) override;
        lightmorph::rendering::SurfaceRef drawPointwiseFilter(const lightmorph::rendering::PointwiseFilterDraw &draw) override;
        lightmorph::rendering::SurfaceRef colorMapSurface(const std::shared_ptr<const lightmorph::ImageSource> &source) override;
        const lightmorph::rendering::BackdropChain *backdropChainFor(const lightmorph::rendering::SurfaceRef &surface) const override {
            return context_->backdropChainFor(surface);
        }
        lightmorph::rendering::SurfaceRef drawGlassBackground(const lightmorph::rendering::GlassBackgroundFilterDraw &draw) override;
        lightmorph::rendering::SurfaceRef drawGlassForeground(const lightmorph::rendering::GlassForegroundFilterDraw &draw) override;
        lightmorph::rendering::SurfaceRef drawSDFEffect(
            const lightmorph::rendering::SDFEffectDraws &draws,
            const RenderContent &field,
            const std::array<uint32_t, 4> &scissor,
            const lightmorph::RenderContext &effectContext
        ) override;

    private:
        LayerRenderer &renderer_;
        std::shared_ptr<RenderContext> context_;
    };
    /// The execution state the frame's node contexts carry: the root context's when the builder
    /// derived them (`FrameBuilder::prepareCompositionContexts`).
    RenderContext traversalRoot_;
    /// `layout` executed with the frame root's execution state.
    std::shared_ptr<RenderContext> executionContext(const lightmorph::RenderContext &layout) const {
        return std::make_shared<RenderContext>(traversalRoot_.withLayout(layout));
    }
    /// The last committed submission seen when a frame ended: the resource budget retires what the
    /// frames committed since then released.
    uint64_t endedFrameSubmission_ = 0;
    /// One total over every resident resource; the raster and backdrop caches admit through it.
    /// Declared before them: their eviction callbacks refer to themselves, not to the budget.
    lightmorph::rendering::ResourceBudget resourceBudget_;
    BOOL rasterCacheEnabled_{};

    bool traceGroups_ = false;
    /// `LIGHTMORPH_FRAME_DIGEST=1`: the copied pixels of each submitted frame, by submission.
    std::deque<std::pair<uint64_t, id<MTLBuffer>>> digestBuffers_;
    struct LumaBufferPair {
        id<MTLBuffer> partial = nil;
        id<MTLBuffer> result = nil;
    };
    struct FrameLumaMeasurement {
        LumaBufferPair buffers;
        lightmorph::rendering::BackdropMeasureCompletion completion;
    };
    struct PendingLumaMeasurement {
        uint64_t submission = 0;
        LumaBufferPair buffers;
        lightmorph::rendering::BackdropMeasureCompletion completion;
    };
    std::vector<LumaBufferPair> lumaBufferPool_;
    std::vector<FrameLumaMeasurement> frameLumaMeasurements_;
    std::deque<PendingLumaMeasurement> pendingLumaMeasurements_;
    std::vector<std::function<void()>> completedLumaNotifications_;
};
} // namespace lightmorph::metal
