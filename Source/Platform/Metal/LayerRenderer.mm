//
//  Created by ktiays on 2026/9/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Rendering/RenderDependencies.h"
#include <cstdio>
#import <TargetConditionals.h>
#include "Metal/LayerRenderer.h"
#include "Metal/TaskRecorder.h"
#include "Metal/BackdropBuffer.h"
#include "Metal/Contents/EncodedContent.h"
#include "Metal/Filters/BlurMipmap.h"
#include "Metal/Gradient/GradientTextures.h"
#include "Metal/PixelFormat.h"
#include "Rendering/HalfPrecision.h"
#include "Metal/Filters/GlassBackgroundFilter.h"
#include "Metal/Filters/GlassForegroundFilter.h"
#include "Metal/Filters/PointwiseFilter.h"
#include "Metal/Filters/VariableBlurFilter.h"
#include "Rendering/BackdropCapture.h"
#include "Rendering/BackdropUpdate.h"
#include "Rendering/ProjectedClipGeometry.h"
#include "Metal/Filters/FilterPassEncoding.h"
#include "Metal/Filters/ColorMatrixNode.h"
#include "Scene/BackdropLayer.h"
#include "Scene/ColorMatrixFilter.h"
#include "Scene/PortalLayer.h"
#include "Scene/SDFLayer.h"
#include "Scene/GlassBackgroundFilter.h"
#include "Scene/VariableBlurFilter.h"
#include "Scene/VibrantColorMatrixFilter.h"
#include "Rendering/SDFField.h"
#include "Metal/Filters/BlurPassEncoder.h"
#include "Metal/SDF/SDFFieldPass.h"
#include "Metal/Shadow/ShadowGaussianTexture.h"
#include "Metal/Shaders/ShadowTypes.h"
#include "Rendering/Shadow/ShadowDraw.h"
#include "Rendering/Shadow/ShadowGeometry.h"
#include "Rendering/Shadow/ShadowPart.h"
#include "Rendering/LayerGeometry.h"
#include "Rendering/CornerMask/MaskCorners.h"
#include "Rendering/SourceSurface.h"
#include "Rendering/Occlusion.h"
#include "Metal/Geometry.h"
#include "Metal/SDF/SDFFieldPass.h"
#include "Rendering/CompositeBatcher.h"
#include "Metal/Signposts.h"
#include "Metal/AuxiliaryAttachment.h"
#include "Metal/Shaders/ShaderTypes.h"
#include "Metal/Shaders/CornerMaskTypes.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>
#include <typeinfo>
#include <cstdlib>
#include <cstring>
#include <climits>
#include <optional>
#include <sstream>

namespace lightmorph::metal {

// Backdrop result cache helpers (see the section below).
namespace {

/// One line of an opt-in trace switch, formatted as `printf` does (`lightmorph::writeTraceLine`).
template <typename... Arguments>
void traceLine(const char *format, Arguments... arguments) {
    const int length = std::snprintf(nullptr, 0, format, arguments...);
    if (length <= 0) {
        return;
    }
    std::string line(static_cast<size_t>(length) + 1, '\0');
    std::snprintf(line.data(), line.size(), format, arguments...);
    line.resize(static_cast<size_t>(length));
    if (!line.empty() && line.back() == '\n') {
        line.pop_back();
    }
    lightmorph::writeTraceLine(line);
}

/// A capture region in `capture`'s texels (minX, minY, maxX, maxY): Core's `fullCaptureRegion`.
std::optional<simd_float4> captureRegionPx(
    const lightmorph::metal::DeferredGroup &group, const lightmorph::metal::CaptureTarget &capture, double renderScale
) {
    const auto region = lightmorph::rendering::fullCaptureRegion(group, capture, renderScale);
    if (!region) {
        return std::nullopt;
    }
    return simd_make_float4((*region)[0], (*region)[1], (*region)[2], (*region)[3]);
}

NSUInteger bytesPerPixel(MTLPixelFormat format) {
    switch (format) {
        case MTLPixelFormatBGRA8Unorm:
        case MTLPixelFormatRGBA8Unorm:
        case MTLPixelFormatR32Float:
            return 4;
        case MTLPixelFormatR16Unorm:
            return 2;
        case MTLPixelFormatRGBA16Unorm:
        case MTLPixelFormatRGBA16Float:
            return 8;
        case MTLPixelFormatRGBA32Float:
            return 16;
        default:
            return 0;
    }
}

} // namespace

LayerRenderer::LayerRenderer(id<MTLDevice> device, lightmorph::ThreadingMode mode)
    : lightmorph::LayerRenderer(mode), device_(device), maxTextureDimension_(maximumTextureDimension(device)) {
    frameBuilder_.setMaximumTextureDimension(static_cast<double>(maxTextureDimension_));
    frameBuilder_.setRendererIdentity(outputIdentity());
    rasterCacheEnabled_ = true;
    frameBuilder_.setRasterCaching(rasterCacheEnabled_);
    texturePool_ = std::make_shared<TexturePool>(device);
    submissions_ = std::make_shared<FrameSubmissionQueue>();
    recordFrameMetrics_ = getenv("LIGHTMORPH_RENDER_METRICS") != nullptr;
    poisonsReleasedTextures_ = getenv("LIGHTMORPH_POISON_RELEASED") != nullptr;
    const auto envDisabled = [](const char *name) {
        const char *value = getenv(name);
        return value && strcmp(value, "0") == 0;
    };
    frameBuilder_.setSDFCacheEnabled(!envDisabled("LIGHTMORPH_SDF_CACHE"));
    frameBuilder_.setSDFInterframeCacheEnabled(!envDisabled("LIGHTMORPH_SDF_INTERFRAME_CACHE"));
    compositeVariantsEnabled_ = !envDisabled("LIGHTMORPH_COMPOSITE_VARIANTS");
    frameBuilder_.setSolidFillsEnabled(!envDisabled("LIGHTMORPH_SOLID_FILLS"));
    traceGroups_ = getenv("LIGHTMORPH_GROUP_TRACE") != nullptr;
    recordsPasses_ = getenv("LIGHTMORPH_PASS_LOG") != nullptr;
    if (getenv("LIGHTMORPH_PASS_LABELS") != nullptr) {
        setLabelsEncoders(true);
    }
    if (const char *budget = getenv("LIGHTMORPH_POOL_BUDGET_MB")) {
        // Measurement override; 0 keeps the automatic budget.
        texturePoolBudgetOverride_ = static_cast<uint64_t>(std::max(0.0, atof(budget)) * 1e6);
    }
    resourceBudget_.setTotalBytes(lightmorph::rendering::defaultResourceBudgetBytes(NSProcessInfo.processInfo.physicalMemory));
    frameBuilder_.rasterCache().attachBudget(&resourceBudget_, lightmorph::rendering::ResourceCategory::Raster);
    taskRecorder_.setSurfaceTable(surfaces_.get());
    // The builder attributes recorded passes and tracks the frame target for scheduling.
    frameBuilder_.setFrameRecorder(&taskRecorder_.frameRecorder());
    frameBuilder_.sdfSurfaceCache().setReleaseCallback([this](const lightmorph::rendering::SurfaceRef &surface) {
        if (!surface || surface->description().lifetime != lightmorph::rendering::SurfaceLifetime::persistent) {
            return;
        }
        id<MTLTexture> tex = lightmorph::metal::texture(surface);
        if (tex && texturePool_->returnTextureFromPersistentUse(tex)) {
            surfaces_->setLifetime(tex, lightmorph::rendering::SurfaceLifetime::frame);
        }
    });
    taskRecorder_.setAuditsDeclarations(attachmentVerificationRequested());
    configureMetal();
}

void LayerRenderer::updateReportedResourceBytes() {
    using lightmorph::rendering::ResourceCategory;
    uint64_t atlasBytes = 0;
    for (int kind = 0; kind < lightmorph::rendering::kAtlasKindCount; ++kind) {
        const auto &atlas = frameBuilder_.contentAtlases().atlases()[kind];
        atlasBytes += atlas.surface ? texture(atlas.surface).allocatedSize : 0;
        for (const auto &entry : atlas.dedicated) {
            atlasBytes += texture(entry.second.surface).allocatedSize;
        }
    }
    uint64_t imageBytes = 0;
    for (const auto &[content, rasterizer] : contentRasterizers_) {
        if (rasterizer) {
            imageBytes += rasterizer->retainedTextureBytes();
        }
    }
    resourceBudget_.setReportedBytes(ResourceCategory::Atlas, atlasBytes);
    resourceBudget_.setReportedBytes(ResourceCategory::Pool, texturePool_->residentBytes());
    resourceBudget_.setReportedBytes(ResourceCategory::FrameTarget, frameTarget_ ? frameTarget_.allocatedSize : 0);
    resourceBudget_.setReportedBytes(ResourceCategory::Shadow, shadowTextureBytes());
    resourceBudget_.setReportedBytes(ResourceCategory::Backdrop, backdropBufferBytes());
    resourceBudget_.setReportedBytes(ResourceCategory::DecodedImages, imageBytes);
    resourceBudget_.setReportedBytes(ResourceCategory::Retired, retiredInFlightBytes_);
}

LayerRenderer::~LayerRenderer() {
    // Outstanding frames keep their resources alive through their command buffers; a completion
    // callback that fires later finds the queue expired. Waiting here would stall the host.
    frameBuilder_.sdfSurfaceCache().setReleaseCallback({});
    submissions_->setCompletionHandler({});
    frameMetricsHandler_ = nullptr;
}
std::shared_ptr<ContentRasterizer> LayerRenderer::rasterizerForContent(const std::shared_ptr<lightmorph::LayerContent> &content) {
    if (!content) {
        return nullptr;
    }
    auto [entry, inserted] = contentRasterizers_.try_emplace(content);
    if (inserted) {
        entry->second = lightmorph::metal::rasterizerForContent(content);
    }
    return entry->second;
}


std::shared_ptr<RenderContent> LayerRenderer::materializeSolidFill(const std::shared_ptr<RenderContent> &content, RenderContext &context) {
    if (!content || !content->solidColor) {
        return content;
    }
    const auto size = static_cast<NSUInteger>(lightmorph::uniformFillRasterSize);
    id<MTLTexture> texture = context.acquireTemporaryTexture(size, size, context.intermediatePixelFormat(),
        MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget);
    if (!texture) {
        return renderStateEntry(content->layer.lock(), RenderState::Failed, colorEncoding());
    }
    const auto &color = *content->solidColor;
    const auto layer = content->layer.lock();
    const PassAttributionScope attribution(RenderPassReason::content, layer.get());
    MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture = texture;
    pass.colorAttachments[0].loadAction = MTLLoadActionClear;
    pass.colorAttachments[0].storeAction = MTLStoreActionStore;
    pass.colorAttachments[0].clearColor = MTLClearColorMake(color[0], color[1], color[2], color[3]);
    beginRenderPass(context.currentCommandBuffer, pass, context.frameMetrics.get()).end();
    auto result = std::make_shared<RenderContent>(*content);
    result->solidColor.reset();
    result->surface = surfaces_->surface(texture);
    result->pooled = true;
    result->mipmapped = false;
    result->atlasRect = result->sampleRect = {0, 0, 1, 1};
    return result;
}

std::shared_ptr<ContentRasterizer> LayerRenderer::rasterizerForLayer(const LayerRef &layer) {
    if (dynamic_cast<const SDFLayer *>(layer.get())) {
        return nullptr;
    }
    if (layer && std::dynamic_pointer_cast<lightmorph::LayerOutputContent>(layer->content())) {
        return nullptr;
    }
    return layer ? rasterizerForContent(lightmorph::contentForLayer(layer)) : nullptr;
}

void LayerRenderer::setOutput(std::shared_ptr<RenderOutput> output) {
    output_ = std::move(output);
    setNeedsRedraw();
}

void LayerRenderer::setVideoPresenter(std::shared_ptr<rendering::VideoPresenter> presenter) {
    video_.setPresenter(std::move(presenter));
    setNeedsRedraw();
}

void LayerRenderer::invalidateContents(const LayerRef &layer, bool keepsCurrentRasters) {
    std::vector<LayerRef> pending{layer};
    std::unordered_set<const lightmorph::Layer *> visited;
    while (!pending.empty()) {
        auto current = pending.back();
        pending.pop_back();
        if (!current || !visited.insert(current.get()).second) {
            continue;
        }
        if (auto content = rasterizerForLayer(current)) {
            if (!keepsCurrentRasters || !content->rasterIsCurrent()) {
                frameBuilder_.contentAtlases().noteDirty(content);
            }
            // This path bypasses the layer's own change notification, so its cached rasters and
            // its ancestors' are invalidated here; `renderAtlasItems` no longer clears the cache.
            current->invalidateRaster();
        }
        current->forEachRenderedSublayer([&](const std::shared_ptr<lightmorph::Layer> &child) { pending.push_back(child); });
        if (auto portal = std::dynamic_pointer_cast<lightmorph::PortalLayer>(current)) {
            pending.push_back(portal->sourceLayer());
        }
    }
}

// MARK: - Lifecycle

void LayerRenderer::configureMetal() {
    commandQueue_ = [device_ newCommandQueue];

    shaderResources_ = std::make_shared<ShaderResources>(device_);
    auto transparentDescriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Unorm width:1 height:1 mipmapped:NO];
    transparentDescriptor.storageMode = MTLStorageModeShared;
    transparentDescriptor.usage = MTLTextureUsageShaderRead;
    transparentTexture_ = [device_ newTextureWithDescriptor:transparentDescriptor];
    const uint64_t transparentPixel = 0;
    [transparentTexture_ replaceRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0 withBytes:&transparentPixel bytesPerRow:8];

    auto errorDescriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:8 height:8 mipmapped:NO];
    errorDescriptor.storageMode = MTLStorageModeShared;
    errorDescriptor.usage = MTLTextureUsageShaderRead;
    errorTexture_ = [device_ newTextureWithDescriptor:errorDescriptor];
    uint32_t pixels[64];
    for (size_t y = 0; y < 8; ++y) {
        for (size_t x = 0; x < 8; ++x) {
            pixels[y * 8 + x] = ((x / 2 + y / 2) % 2) ? 0xffff00ff : 0xff000000;
        }
    }
    [errorTexture_ replaceRegion:MTLRegionMake2D(0, 0, 8, 8) mipmapLevel:0 withBytes:pixels bytesPerRow:32];


    lightmorph::shader::VertexIn quadVertices[4];
    quadVertices[0].position = simd_make_float2(0.0f, 0.0f);
    quadVertices[1].position = simd_make_float2(0.0f, 1.0f);
    quadVertices[2].position = simd_make_float2(1.0f, 0.0f);
    quadVertices[3].position = simd_make_float2(1.0f, 1.0f);
    for (int i = 0; i < 4; ++i) {
        quadVertices[i].texCoord = quadVertices[i].position;
    }
    quadVertexBuffer_ = [device_ newBufferWithBytes:quadVertices length:sizeof(quadVertices) options:MTLResourceStorageModeShared];
    for (auto format : {MTLPixelFormatBGRA8Unorm, MTLPixelFormatBGRA8Unorm_sRGB,
        MTLPixelFormatRGBA8Unorm, MTLPixelFormatRGBA8Unorm_sRGB, MTLPixelFormatRGBA16Unorm,
        MTLPixelFormatRGBA16Float, MTLPixelFormatRGBA32Float, MTLPixelFormatBGRA10_XR,
        MTLPixelFormatBGRA10_XR_sRGB}) {
        #if TARGET_OS_SIMULATOR
        // Simulator Metal does not support the extended-range BGRA render targets.
        if (format == MTLPixelFormatBGRA10_XR || format == MTLPixelFormatBGRA10_XR_sRGB) {
            continue;
        }
        #endif
        // Every variant of source-over composition is created up front, so no frame compiles one;
        // the other modes are rare and create their specialized variants on first use.
        for (size_t variant = 0; variant < lightmorph::rendering::kCompositeVariantCount; ++variant) {
            for (const bool solid : {false, true}) {
                pipelineStateForPixelFormat(format, CompositingMode::SourceOver, static_cast<lightmorph::rendering::CompositeVariant>(variant), solid);
            }
        }
        pipelineStateForPixelFormat(format, CompositingMode::DestinationOut);
        pipelineStateForPixelFormat(format, CompositingMode::DestinationOut, lightmorph::rendering::CompositeVariant::General, true);
        opaquePipelineForPixelFormat(format, false);
        opaquePipelineForPixelFormat(format, true);
        shaderResources_->fullScreenPipeline(shaderFunction::projectColorFragment, format);
    }

}

/// The fragment entry point of a composite variant (Shaders.metal).
static NSString *compositeFragmentFunction(lightmorph::rendering::CompositeVariant variant, bool solid) {
    using lightmorph::rendering::CompositeVariant;
    switch (variant) {
        case CompositeVariant::Plain:
            return solid ? shaderFunction::solidFillPlainFragment : shaderFunction::compositePlainFragment;
        case CompositeVariant::EdgeAntialiased:
            return solid ? shaderFunction::solidFillEdgeFragment : shaderFunction::compositeEdgeFragment;
        case CompositeVariant::CircularClip:
            return solid ? shaderFunction::solidFillCircularClipFragment : shaderFunction::compositeCircularClipFragment;
        case CompositeVariant::ContinuousClip:
            return solid ? shaderFunction::solidFillContinuousClipFragment : shaderFunction::compositeContinuousClipFragment;
        case CompositeVariant::General:
            break;
    }
    return solid ? shaderFunction::solidFillFragment : shaderFunction::compositeFragment;
}

struct CompositeBlendFactors {
    MTLBlendFactor sourceRGB;
    MTLBlendFactor sourceAlpha;
    MTLBlendFactor destinationRGB;
    MTLBlendFactor destinationAlpha;
};

static CompositeBlendFactors compositeBlendFactors(CompositingMode mode) {
    switch (mode) {
        case CompositingMode::SourceOver:
            break;
        case CompositingMode::DestinationOut:
            return {MTLBlendFactorZero, MTLBlendFactorZero, MTLBlendFactorOneMinusSourceAlpha, MTLBlendFactorOneMinusSourceAlpha};
        case CompositingMode::DestinationIn:
            return {MTLBlendFactorZero, MTLBlendFactorZero, MTLBlendFactorSourceAlpha, MTLBlendFactorSourceAlpha};
        case CompositingMode::Multiply:
            return {MTLBlendFactorDestinationColor, MTLBlendFactorDestinationAlpha, MTLBlendFactorZero, MTLBlendFactorZero};
    }
    return {MTLBlendFactorOne, MTLBlendFactorOne, MTLBlendFactorOneMinusSourceAlpha, MTLBlendFactorOneMinusSourceAlpha};
}

static NSString *compositingModeName(CompositingMode mode) {
    switch (mode) {
        case CompositingMode::SourceOver:
            break;
        case CompositingMode::DestinationOut:
            return @"destinationOut";
        case CompositingMode::DestinationIn:
            return @"destinationIn";
        case CompositingMode::Multiply:
            return @"multiply";
    }
    return @"sourceOver";
}

/// A pipeline through the composite vertex stage, blending premultiplied colour into a target of
/// `pixelFormat` in `mode` (`compositeBlendFactors`).
static MTLRenderPipelineDescriptor *compositePipelineDescriptor(id<MTLFunction> vertexFunction, id<MTLFunction> fragmentFunction,
    MTLPixelFormat pixelFormat, CompositingMode mode, bool blends = true) {
    MTLRenderPipelineDescriptor *pipelineDescriptor = [[MTLRenderPipelineDescriptor alloc] init];
    pipelineDescriptor.vertexFunction = vertexFunction;
    pipelineDescriptor.fragmentFunction = fragmentFunction;
    pipelineDescriptor.colorAttachments[0].pixelFormat = pixelFormat;

    MTLVertexDescriptor *vertexDescriptor = [[MTLVertexDescriptor alloc] init];
    vertexDescriptor.attributes[0].format = MTLVertexFormatFloat2;
    vertexDescriptor.attributes[0].offset = 0;
    vertexDescriptor.attributes[0].bufferIndex = 0;
    vertexDescriptor.attributes[1].format = MTLVertexFormatFloat2;
    vertexDescriptor.attributes[1].offset = sizeof(simd_float2);
    vertexDescriptor.attributes[1].bufferIndex = 0;
    vertexDescriptor.layouts[0].stride = sizeof(lightmorph::shader::VertexIn);
    vertexDescriptor.layouts[0].stepFunction = MTLVertexStepFunctionPerVertex;

    pipelineDescriptor.vertexDescriptor = vertexDescriptor;
    pipelineDescriptor.colorAttachments[0].blendingEnabled = YES;
    pipelineDescriptor.colorAttachments[0].rgbBlendOperation = MTLBlendOperationAdd;
    pipelineDescriptor.colorAttachments[0].alphaBlendOperation = MTLBlendOperationAdd;
    const CompositeBlendFactors factors = compositeBlendFactors(mode);
    pipelineDescriptor.colorAttachments[0].sourceRGBBlendFactor = factors.sourceRGB;
    pipelineDescriptor.colorAttachments[0].sourceAlphaBlendFactor = factors.sourceAlpha;
    pipelineDescriptor.colorAttachments[0].destinationRGBBlendFactor = factors.destinationRGB;
    pipelineDescriptor.colorAttachments[0].destinationAlphaBlendFactor = factors.destinationAlpha;
    pipelineDescriptor.colorAttachments[0].blendingEnabled = blends;
    return pipelineDescriptor;
}

id<MTLRenderPipelineState> LayerRenderer::pipelineStateForPixelFormat(MTLPixelFormat pixelFormat, CompositingMode mode,
    lightmorph::rendering::CompositeVariant variant, bool solid) {
    const size_t slot = static_cast<size_t>(mode) * lightmorph::rendering::kCompositeVariantCount * 2 +
        static_cast<size_t>(variant) * 2 + (solid ? 1 : 0);
    CompositePipelineEntry *formatEntry = nullptr;
    for (auto &entry : compositePipelines_) {
        if (entry.format == pixelFormat) {
            formatEntry = &entry;
            break;
        }
    }
    if (formatEntry && formatEntry->pipelines[slot]) {
        return formatEntry->pipelines[slot];
    }
    if (!formatEntry) {
        compositePipelines_.push_back({pixelFormat, {}, {}});
        formatEntry = &compositePipelines_.back();
    }
    NSString *fragmentName = compositeFragmentFunction(variant, solid);
    const std::string key = "composite/" + std::to_string(pixelFormat) + "/" + std::to_string(static_cast<unsigned>(mode)) + "/" +
        fragmentName.UTF8String;
    if (auto cached = shaderResources_->cachedRenderPipeline(key)) {
        formatEntry->pipelines[slot] = cached;
        return cached;
    }
    MTLRenderPipelineDescriptor *pipelineDescriptor = compositePipelineDescriptor(shaderResources_->function(lightmorph::metal::shaderFunction::compositeVertex),
        shaderResources_->function(fragmentName), pixelFormat, mode);
    pipelineDescriptor.label = mode == CompositingMode::SourceOver
        ? fragmentName
        : [NSString stringWithFormat:@"%@.%@", fragmentName, compositingModeName(mode)];

    id<MTLRenderPipelineState> built = shaderResources_->renderPipeline(key, pipelineDescriptor);
    formatEntry->pipelines[slot] = built;
    return built;
}

id<MTLRenderPipelineState> LayerRenderer::opaquePipelineForPixelFormat(MTLPixelFormat pixelFormat, bool solid) {
    CompositePipelineEntry *formatEntry = nullptr;
    for (auto &entry : compositePipelines_) {
        if (entry.format == pixelFormat) {
            formatEntry = &entry;
            break;
        }
    }
    if (!formatEntry) {
        compositePipelines_.push_back({pixelFormat, {}, {}});
        formatEntry = &compositePipelines_.back();
    }
    const size_t slot = solid ? 1 : 0;
    if (formatEntry->opaquePipelines[slot]) {
        return formatEntry->opaquePipelines[slot];
    }
    NSString *fragmentName = compositeFragmentFunction(lightmorph::rendering::CompositeVariant::Plain, solid);
    const std::string key = "composite/" + std::to_string(pixelFormat) + "/opaque/" + fragmentName.UTF8String;
    id<MTLRenderPipelineState> built = shaderResources_->cachedRenderPipeline(key);
    if (!built) {
        MTLRenderPipelineDescriptor *pipelineDescriptor = compositePipelineDescriptor(
            shaderResources_->function(lightmorph::metal::shaderFunction::compositeVertex), shaderResources_->function(fragmentName),
            pixelFormat, CompositingMode::SourceOver, false);
        pipelineDescriptor.label = [fragmentName stringByAppendingString:@".opaque"];
        built = shaderResources_->renderPipeline(key, pipelineDescriptor);
    }
    formatEntry->opaquePipelines[slot] = built;
    return built;
}

// MARK: - Redraw requests

void LayerRenderer::layerDidChange(lightmorph::Layer &changed, lightmorph::LayerChange change) {
    // `changed` may be a portal source outside the root tree, forwarded by the portal, and it may
    // be running its destructor (`Hierarchy`): ownership is only taken when the lock succeeds.
    scene_.noteChange(changed, change);
    frameBuilder_.invalidatePreparedFilters(changed, change);
    if (change == lightmorph::LayerChange::Content && changed.content()) {
        // Another layer that shows the same image keeps its raster.
        if (const auto rasterizer = rasterizerForContent(changed.content());
            !rasterizer || !rasterizer->isImageContent() || !rasterizer->rasterIsCurrent()) {
            frameBuilder_.contentAtlases().noteDirty(rasterizer);
        }
    }
    if (change == lightmorph::LayerChange::Attachment) {
        // A subtree joined a tree, or a portal replaced its source: a content it reaches may hold
        // no raster here, or one made before it changed while it was outside this renderer's tree,
        // where its changes were not observed. One whose raster here was made from its current
        // inputs keeps it. Portal geometry changes are not attachments; the portal already
        // requested the redraw, and the source forwards its own content changes.
        if (const auto owned = changed.weak_from_this().lock()) {
            invalidateContents(owned, true);
        }
    }
}

void LayerRenderer::discardExpiredResources() {
    std::erase_if(filterImplementations_, [](const auto &entry) { return entry.first.expired(); });
    std::erase_if(contentRasterizers_, [](const auto &entry) { return entry.first.expired(); });
}

void LayerRenderer::trimIdleResources() {
    discardExpiredResources();
    texturePool_->purge();
}

void LayerRenderer::rootLayerDidChange() {
    frameBuilder_.contentAtlases().clearDirty();
    frameBuilder_.contentAtlases().clear();
    scene_ = {};
    frameBuilder_.clearTraversal();
    frameBuilder_.rasterCache().clear();
    frameBuilder_.sdfStates().clear();
    frameBuilder_.sdfSurfaceCache().clear();

    texturePool_->purge();
    if (this->renderLayer()) {
        invalidateContents(this->renderLayer());
    }
}

// MARK: - Frame

void LayerRenderer::setRasterCacheEnabled(BOOL enabled) {
    rasterCacheEnabled_ = enabled;
    frameBuilder_.setRasterCaching(rasterCacheEnabled_);
    frameBuilder_.rasterCache().clear();
}

void LayerRenderer::setSDFCacheEnabled(bool enabled) {
    frameBuilder_.setSDFCacheEnabled(enabled);
    frameBuilder_.sdfSurfaceCache().clear();
}

void LayerRenderer::setFrameMetricsHandler(std::function<void(const lightmorph::FrameMetrics &)> handler) {
    frameMetricsHandler_ = std::move(handler);
}

void LayerRenderer::setRecordsFrameMetrics(BOOL enabled) {
    recordFrameMetrics_ = enabled;
}

lightmorph::FrameMetrics LayerRenderer::lastFrameMetrics() {
    return lastMetrics_;
}

void LayerRenderer::verifyAttachmentAccesses(lightmorph::FrameMetrics *metrics) {
    const auto violations = attachmentLog_.violations();
    const auto unread = attachmentLog_.unreadWrites();
    attachmentViolations_ += violations.size();
    for (const auto &violation : violations) {
        attachmentVerifyGate_.report(lightmorph::DiagnosticLevel::Error, "Renderer",
            "attachment verification: encoder " + std::to_string(violation.writeEncoder) + " left its attachment " +
            (violation.store == lightmorph::rendering::AttachmentStore::memoryless ? "memoryless" : "discarded") +
            " and encoder " + std::to_string(violation.readEncoder) + " reads it (" +
            lightmorph::rendering::attachmentReadName(violation.read) + ")");
    }
    if (metrics) {
        metrics->attachmentViolations = violations.size();
        metrics->unreadAttachmentWrites = unread.size();
    }
}

bool LayerRenderer::renderFrame() {
    EncodeFrameInterval interval;
    processCompletedFrames();
    const auto frameOutput = output();
    if (!frameOutput) {
        return false;
    }
    if (!redrawsWholeFrame() && video_.presentNextPicture(scene_, this->renderScale())) {
        return true;
    }
    discardExpiredResources();
    const double frameStart = recordFrameMetrics_ ? CACurrentMediaTime() : 0;
    const CGFloat renderScale = this->renderScale() > 0 ? this->renderScale() : 1.0;
    const CGRect rootBounds = metal::rect(this->renderLayer()->bounds());

    std::shared_ptr<RenderContext> renderContext = std::make_shared<RenderContext>();
    if (recordFrameMetrics_) {
        renderContext->frameMetrics = std::make_shared<lightmorph::FrameMetrics>();
        renderContext->frameMetrics->recordsPasses = recordsPasses_;
    }
    if (!waitsForCompletion_ && !canSubmitFrame()) {
        // The redraw stays pending; the next display tick or frame completion retries.
        reportUnsubmittedFrame(*renderContext, lightmorph::FrameStatus::skipped, frameStart);
        return false;
    }
    texturePool_->setFrameMetrics(renderContext->frameMetrics);
    if (renderContext->frameMetrics) {
        const auto redraws = takeRedrawCounters();
        renderContext->frameMetrics->redrawRequests = redraws.first;
        renderContext->frameMetrics->redrawCallbacks = redraws.second;
    } else {
        takeRedrawCounters();
    }
    renderContext->device = device_;
    renderContext->commandQueue = commandQueue_;
    renderContext->renderScale = renderScale;
    renderContext->texturePool = texturePool_;
    renderContext->surfaces = surfaces_;
    renderContext->fullScreenQuadBuffer = shaderResources_->fullScreenQuadBuffer();
    renderContext->shaderResources = shaderResources_;
    // Root: the target is the root layer's bounds, top-left aligned. Partial last row/column of the
    // surface (from rounding up) stays outside the root clip.
    renderContext->mapping = lightmorph::rendering::ContextMapping::translation({-rootBounds.origin.x, -rootBounds.origin.y});
    renderContext->targetSize = {rootBounds.size.width, rootBounds.size.height};
    renderContext->drawablePixelSize = {
        lightmorph::rendering::pixelCeil((double)rootBounds.size.width * (double)renderScale),
        lightmorph::rendering::pixelCeil((double)rootBounds.size.height * (double)renderScale)
    };
    renderContext->setClipBounds(CGRectMake(0, 0, rootBounds.size.width, rootBounds.size.height));
    renderContext->targetBounds = lightmorph::Rect{0, 0, rootBounds.size.width, rootBounds.size.height};
    renderContext->opacity = 1.0;

    // Requests raised during this frame land in the live set and are served next frame. The
    // swap happens once encoding starts, so a frame without a drawable leaves the set untouched.
    enum class FramePhase { notStarted, encoding, abandoned, committed };
    FramePhase phase = FramePhase::notStarted;
    id<MTLCommandBuffer> committedBuffer = nil;
    uint64_t submission = 0;

    const auto drawFrame = [&](id<MTLTexture> currentDrawable) {
        if (!currentDrawable) {
            frameGate_.report(lightmorph::DiagnosticLevel::Error, "Renderer", "output provided no drawable; frame not drawn");
            return;
        }
        frameGate_.reset();
        {
            // The automatic budget is the renderer's envelope for surfaces it keeps between uses.
            // Surfaces the renderer owns outside the pool count against the same envelope, so the
            // pool's share is what they leave. An explicit override sets the pool's budget alone.
            // Six full-drawable surfaces in the frame's intermediate format.
            const uint64_t pixels = static_cast<uint64_t>(currentDrawable.width) * currentDrawable.height;
            const uint64_t surfaceBytes = bytesPerPixel(intermediatePixelFormat(currentDrawable.pixelFormat));
            const uint64_t envelope = std::clamp<uint64_t>(6 * pixels * (surfaceBytes ? surfaceBytes : 8), 50000000, 400000000);
            const uint64_t owned = ownedSurfaceBytes();
            const uint64_t automatic = envelope > owned ? envelope - owned : 0;
            texturePool_->setByteBudget(texturePoolBudgetOverride_ ? texturePoolBudgetOverride_ : automatic);
            texturePool_->setPoisonsReleasedTextures(poisonsReleasedTextures_);
        }
        updateReportedResourceBytes();
        id<MTLCommandBuffer> commandBuffer = [commandQueue_ commandBuffer];
        if (labelsEncoders()) {
            // Matches `sequence=` in the frame's LIGHTMORPH_PASS records, so a GPU trace groups by frame. A
            // capture reads the label when the buffer first appears, so it is set before encoding.
            commandBuffer.label = [NSString stringWithFormat:@"Lightmorph frame %llu", (unsigned long long)(metricsSequence_ + 1)];
        }
        renderContext->currentCommandBuffer = commandBuffer;
        renderContext->destinationPixelFormat = currentDrawable.pixelFormat;
        // The frame's passes are recorded as tasks and encoded in recorded order before the
        // command buffer is submitted. Textures are
        // acquired and released as each task is recorded, so the pool's state is unchanged.
        std::optional<TaskRecordingScope> taskRecording;
        taskRecording.emplace(&taskRecorder_);
        phase = FramePhase::encoding;
        frameBuilder_.contentAtlases().beginFrameDirty();

        if (traceGroups_) {
            traceLine("LIGHTMORPH_GROUP frame %llu\n", (unsigned long long)(metricsSequence_ + 1));
        }
        // Frame phases are orchestrated by Core (`FrameBuilder::buildFrame`); this backend executes them.
        FrameExecution execution(*this, renderContext, currentDrawable);
        const auto built = frameBuilder_.buildFrame(*renderContext, surfaces_->surface(currentDrawable), execution);
        id<MTLTexture> target = lightmorph::metal::texture(built.target);
        const double start = built.start;
        const double precisionSelected = built.analyzed;
        const double prepared = built.prepared;
        const double atlased = built.atlased;
        const double composited = built.composited;
        if (target != currentDrawable) {
            const PassAttributionScope attribution(RenderPassReason::copy);
            copyFrame(target, currentDrawable, renderContext);
        }
        id<MTLBuffer> digestBuffer = frameDigestRequested() ? copyFramePixels(target, commandBuffer, *renderContext) : nil;
        const bool encodedAll = taskRecorder_.encodeAll("at the frame's end") && !taskRecorder_.failed();
        if (encodedAll) {
            taskRecorder_.finishFrame();
        }
        // Presentation is scheduled on the command buffer directly, after every recorded task.
        taskRecording.reset();
        if (!encodedAll) {
            // A render task left open is a defect (reported by the recorder). The frame is
            // abandoned as a frame whose encoding failed: the command buffer is not committed, nothing
            // is presented, and what the frame stored is restored for the redraw.
            restoreUnsubmittedFrame();
            phase = FramePhase::abandoned;
            return;
        }

        double encoded = recordFrameMetrics_ ? CACurrentMediaTime() : 0;
        PendingSubmission pending = submissions_->beginSubmission(commandBuffer);
        // The output may fail here; the handle then cancels the record it just created.
        frameOutput->schedulePresentation(*renderContext, commandBuffer);
        recordTextureRead(currentDrawable, lightmorph::rendering::AttachmentRead::present);
        if (renderContext->frameMetrics) {
            auto &metrics = *renderContext->frameMetrics;
            metrics.sequence = metricsSequence_ + 1;
            metrics.submitted = true;
            metrics.submission = pending.submission();
            metrics.status = lightmorph::FrameStatus::submitted;
            metrics.analysisMS = (precisionSelected - start) * 1000;
            metrics.resourcesMS = (prepared - precisionSelected) * 1000;
            metrics.atlasMS = (atlased - prepared) * 1000;
            metrics.composeMS = (composited - atlased) * 1000;
            metrics.finalEncodeMS = (encoded - composited) * 1000;
            metrics.encodeMS = (encoded - frameStart) * 1000;
        }
        // Anything that throws before this point leaves no record: the handle cancels it.
        pending.commit();
        video_.update(scene_, renderScale);
        ++metricsSequence_;
        submission = pending.submission();
        interval.setSubmission(submission);
        lastCommittedSubmission_ = submission;
        if (digestBuffer) {
            digestBuffers_.emplace_back(submission, digestBuffer);
        }
        for (auto &measurement : frameLumaMeasurements_) {
            pendingLumaMeasurements_.push_back({submission, std::move(measurement.buffers), std::move(measurement.completion)});
        }
        frameLumaMeasurements_.clear();
        committedBuffer = commandBuffer;
        phase = FramePhase::committed;
    };

    {
        // Post-frame cleanup runs however the frame ends and performs no recovery.
        const FrameCleanup cleanup{this};
        std::unique_ptr<AttachmentAccessScope> attachmentScope;
        if (attachmentVerificationRequested()) {
            attachmentLog_.clear();
            attachmentScope = std::make_unique<AttachmentAccessScope>(&attachmentLog_);
        }
        try {
            frameOutput->render(*renderContext, drawFrame);
        } catch (...) {
            if (phase == FramePhase::encoding) {
                restoreUnsubmittedFrame();
            }
            throw;
        }
        if (attachmentScope) {
            attachmentScope.reset();
            if (phase == FramePhase::committed) {
                verifyAttachmentAccesses(renderContext->frameMetrics.get());
            }
        }
        if (phase != FramePhase::committed) {
            reportUnsubmittedFrame(*renderContext, lightmorph::FrameStatus::notSubmitted, frameStart);
            return false;
        }
        if (renderContext->frameMetrics) {
            auto &metrics = *renderContext->frameMetrics;
            metrics.poolResidentBytes = texturePool_->residentBytes();
            metrics.poolTextures = texturePool_->totalCachedTextures();
            metrics.poolPeakInUseBytes = texturePool_->peakInUseBytes();
            metrics.poolPeakResidentBytes = texturePool_->peakResidentBytes();
            metrics.poolBudgetBytes = texturePool_->byteBudget();
            metrics.atlasBytes = 0;
            for (int kind = 0; kind < lightmorph::rendering::kAtlasKindCount; ++kind) {
                const auto &atlas = frameBuilder_.contentAtlases().atlases()[kind];
                metrics.atlasBytes += atlas.surface ? texture(atlas.surface).allocatedSize : 0;
                metrics.dedicatedSlots += atlas.dedicated.size();
                for (const auto &entry : atlas.dedicated) {
                    metrics.dedicatedSlotBytes += texture(entry.second.surface).allocatedSize;
                }
            }
            metrics.poolBudgetOverrunBytes = texturePool_->budgetOverrunBytes();
            metrics.poolWorkingSetBytes = texturePool_->workingSetBytes();
            metricsSubmissionPendingCleanup_ = submission;
            for (const auto &[output, storage] : frameBuilder_.publishedOutputs()) {
                if (storage.result) {
                    metrics.outputResidentBytes += lightmorph::metal::texture(storage.result->surface).allocatedSize;
                }
            }
            metrics.backdropBufferBytes = backdropBufferBytes();
            metrics.rasterCacheBytes = frameBuilder_.rasterCache().bytes();
            metrics.sdfCacheBytes = frameBuilder_.sdfSurfaceCache().bytes();
            for (const auto &[content, rasterizer] : contentRasterizers_) {
                if (rasterizer) {
                    metrics.imageTextureBytes += rasterizer->retainedTextureBytes();
                }
            }
            metrics.totalMS = (CACurrentMediaTime() - frameStart) * 1000;
            pendingMetrics_.push_back({submission, metrics});
            while (pendingMetrics_.size() > 64) {
                pendingMetrics_.pop_front();
            }
        }
        if (waitsForCompletion_) {
            const double waitStart = recordFrameMetrics_ ? CACurrentMediaTime() : 0;
            [committedBuffer waitUntilCompleted];
            if (!pendingMetrics_.empty() && pendingMetrics_.back().submission == submission) {
                pendingMetrics_.back().metrics.waitMS = (CACurrentMediaTime() - waitStart) * 1000;
            }
        }
    }
    if (waitsForCompletion_) {
        // The completion callback has run once the wait returns; apply its outcome on this thread
        // now that the frame's cleanup has finished.
        processCompletedFrames();
    }
    return true;
}

void LayerRenderer::finishFrame() noexcept {
    try {
        // No frame record may keep a weakly referenced source alive between frames.
        frameBuilder_.contentAtlases().endFrame();
        frameBuilder_.filterBindings().clear();
        frameBuilder_.clearTraversal();
        frameBuilder_.releaseBackdropBuffers();
        scene_.finishBackdropUpdate();
        scene_.releaseFrame();
        texturePool_->setFrameMetrics(nullptr);
        // Pooled textures are reused by later frames while earlier ones may still execute. All
        // work runs on one command queue with tracked resources, so the GPU orders that reuse;
        // no CPU write touches a resource after its frame is committed.
        auto cleanup = texturePool_->endFrame();
        surfaces_->endFrame();
        // Evicted textures may still be read by the frame just committed (or earlier ones);
        // keep them until that submission completes and count them as retired in flight.
        if (!cleanup.evicted.empty()) {
            uint64_t bytes = 0;
            for (const uint64_t size : cleanup.evictedResourceBytes) {
                bytes += size;
            }
            retiredTextures_.push_back({lastCommittedSubmission_, std::move(cleanup.evicted), bytes});
            retiredInFlightBytes_ += bytes;
        }
        // The frame's metrics were recorded before cleanup; the idle and eviction figures belong
        // to the same frame.
        if (metricsSubmissionPendingCleanup_ && !pendingMetrics_.empty() &&
            pendingMetrics_.back().submission == metricsSubmissionPendingCleanup_) {
            auto &metrics = pendingMetrics_.back().metrics;
            metrics.poolIdleBytes = cleanup.idleBytes;
            metrics.poolEvictions = cleanup.evictedTextures;
            metrics.poolEvictedBytes = cleanup.evictedBytes;
            metrics.poolRetiredInFlightBytes = retiredInFlightBytes_;
        }
        const uint64_t metricsSubmission = metricsSubmissionPendingCleanup_;
        metricsSubmissionPendingCleanup_ = 0;
        retiredAtlases_.clear();
        for (auto &measurement : frameLumaMeasurements_) {
            lumaBufferPool_.push_back(std::move(measurement.buffers));
        }
        frameLumaMeasurements_.clear();
        const bool committed = lastCommittedSubmission_ != endedFrameSubmission_;
        endedFrameSubmission_ = lastCommittedSubmission_;
        updateReportedResourceBytes();
        resourceBudget_.endFrame(committed ? lastCommittedSubmission_ : 0);
        if (metricsSubmission && !pendingMetrics_.empty() && pendingMetrics_.back().submission == metricsSubmission) {
            auto &metrics = pendingMetrics_.back().metrics;
            const auto &statistics = resourceBudget_.statistics();
            metrics.resourceBudgetBytes = resourceBudget_.totalBytes();
            metrics.resourceResidentBytes = resourceBudget_.residentBytes();
            metrics.resourceRetiredBytes = resourceBudget_.retiredEntryBytes();
            metrics.resourceAdmissions = statistics.admissions;
            metrics.resourceRejections = statistics.rejections;
            metrics.resourceEvictions = statistics.evictions;
        }
        resourceBudget_.resetStatistics();
    } catch (...) {
        LIGHTMORPH_REPORT_ERROR("Renderer", "frame cleanup failed");
    }
}

void LayerRenderer::reportUnsubmittedFrame(RenderContext &context, lightmorph::FrameStatus status, double frameStart) {
    if (!context.frameMetrics) {
        return;
    }
    auto &metrics = *context.frameMetrics;
    metrics.status = status;
    metrics.submitted = false;
    metrics.totalMS = (CACurrentMediaTime() - frameStart) * 1000;
    if (const auto handler = frameMetricsHandler_) {
        handler(metrics);
    }
}

void LayerRenderer::restoreUnsubmittedFrame() {
    // What the frame drew into the retained frame target is not submitted: the next frame draws whole.
    frameBuilder_.invalidateRetainedFrame();
    try {
        // Contents re-rasterized into the uncommitted buffer are still dirty; results stored from
        // it reference textures that were never rendered.
        frameBuilder_.contentAtlases().restoreFrameDirty();
        frameBuilder_.rasterCache().clear();
        frameBuilder_.sdfSurfaceCache().clear();
        frameBuilder_.discardOutputResults();
        frameBuilder_.discardBackdropBuffers();
        discardUnrenderedResources();
        if (this->renderLayer()) {
            invalidateContents(this->renderLayer());
        }
    } catch (...) {
        LIGHTMORPH_REPORT_ERROR("Renderer", "recovery after a failed frame encoding did not complete");
    }
}

void LayerRenderer::discardUnrenderedResources() {
    // The atlases need nothing here: every content the frame rasterized into them is invalidated
    // with the tree and rasterized again, whole slots, and a slot of a content that left the tree
    // is dropped at the next placement.
    for (auto &[content, rasterizer] : contentRasterizers_) {
        if (rasterizer) {
            rasterizer->discardUnrenderedTextures();
        }
    }
}

void LayerRenderer::releaseTransientResources() {
    frameBuilder_.discardBackdropBuffers();
    frameBuilder_.contentAtlases().clear();
    texturePool_->purge();
    frameTarget_ = nil;
    frameBuilder_.rasterCache().clear();
    // Purge retained SDF surfaces.
    frameBuilder_.sdfSurfaceCache().collect(true);
    frameBuilder_.discardShadowResources(true);
    frameBuilder_.discardGradientResources();
    frameBuilder_.discardColorMapResources();
    lumaBufferPool_.clear();
    for (auto &[content, rasterizer] : contentRasterizers_) {
        if (rasterizer) {
            rasterizer->releaseTransientResources();
        }
    }
    setNeedsRedraw();
}

void LayerRenderer::recoverFromFailedFrame(uint64_t submission) {
    frameBuilder_.discardBackdropBuffers();
    frameTarget_ = nil;
    frameBuilder_.rasterCache().clear();
    frameBuilder_.sdfSurfaceCache().clear();
    frameBuilder_.discardShadowResources(false);
    frameBuilder_.discardGradientResources();
    frameBuilder_.discardColorMapResources();
    frameBuilder_.discardOutputResults();
    discardUnrenderedResources();
    if (this->renderLayer()) {
        invalidateContents(this->renderLayer());
    }
    // The frame's generation was marked rendered at commit; a static scene must be drawn again.
    setNeedsRedraw();
    LIGHTMORPH_REPORT_ERROR("Renderer", "frame ", submission, " failed on the GPU; cached results were invalidated");
}

void LayerRenderer::processCompletedFrames() {
    if (processingCompletedFrames_) {
        LIGHTMORPH_REPORT_MISUSE("Renderer", "processCompletedFrames must not be re-entered from a handler");
        return;
    }
    processingCompletedFrames_ = true;
    std::vector<lightmorph::FrameMetrics> finished;
    std::vector<std::pair<lightmorph::rendering::BackdropMeasureCompletion, std::array<float, 4>>> completedLuma;
    for (const auto &record : submissions_->takeCompleted()) {
        while (!retiredTextures_.empty() && retiredTextures_.front().submission <= record.submission) {
            retiredInFlightBytes_ -= retiredTextures_.front().bytes;
            retiredTextures_.pop_front();
        }
        resourceBudget_.completeSubmission(record.submission);
        if (record.status == lightmorph::FrameStatus::error) {
            recoverFromFailedFrame(record.submission);
        }
        uint64_t digest = 0;
        while (!digestBuffers_.empty() && digestBuffers_.front().first <= record.submission) {
            if (digestBuffers_.front().first == record.submission && record.status == lightmorph::FrameStatus::completed) {
                digest = framePixelsDigest(digestBuffers_.front().second);
            }
            digestBuffers_.pop_front();
        }
        while (!pendingLumaMeasurements_.empty() && pendingLumaMeasurements_.front().submission <= record.submission) {
            PendingLumaMeasurement entry = std::move(pendingLumaMeasurements_.front());
            pendingLumaMeasurements_.pop_front();
            if (entry.submission == record.submission && record.status == lightmorph::FrameStatus::completed &&
                entry.buffers.result && entry.completion) {
                std::array<float, 4> sums{};
                if (const void *contents = [entry.buffers.result contents]) {
                    std::memcpy(sums.data(), contents, sizeof(sums));
                }
                completedLuma.emplace_back(std::move(entry.completion), sums);
            }
            lumaBufferPool_.push_back(std::move(entry.buffers));
        }
        auto pending = std::find_if(pendingMetrics_.begin(), pendingMetrics_.end(), [&](const PendingMetrics &entry) {
            return entry.submission == record.submission;
        });
        if (pending == pendingMetrics_.end()) {
            continue;
        }
        lightmorph::FrameMetrics metrics = pending->metrics;
        pendingMetrics_.erase(pending);
        metrics.status = record.status;
        metrics.completed = record.status == lightmorph::FrameStatus::completed;
        metrics.frameDigest = digest;
        metrics.completionLatencyMS = (record.completedAt - record.committedAt) * 1000;
        metrics.gpuTimeAvailable = metrics.completed && record.gpuStart > 0 && record.gpuEnd >= record.gpuStart;
        if (metrics.gpuTimeAvailable) {
            metrics.gpuMS = (record.gpuEnd - record.gpuStart) * 1000;
        }
        lastMetrics_ = metrics;
        LIGHTMORPH_TRACE("Frame", "LIGHTMORPH_FRAME ", lightmorph::description(metrics));
        finished.push_back(std::move(metrics));
    }
    // Internal state is consistent before anything outside observes the frames.
    if (const auto handler = frameMetricsHandler_) {
        for (const auto &metrics : finished) {
            handler(metrics);
        }
    }
    processingCompletedFrames_ = false;
    if (!completedLuma.empty()) {
        if (threadingMode() == lightmorph::ThreadingMode::RenderThread) {
            for (auto &item : completedLuma) {
                completedLumaNotifications_.emplace_back(
                    [completion = std::move(item.first), sums = item.second] {
                        completion(sums);
                    }
                );
            }
        } else {
            for (auto &item : completedLuma) {
                item.first(item.second);
            }
        }
    }
}

bool LayerRenderer::canSubmitFrame() const {
    return waitsForCompletion_ || submissions_->inFlightCount() < maxFramesInFlight_;
}

void LayerRenderer::setWaitsForCompletion(bool waits) {
    if (waits && !waitsForCompletion_) {
        // Synchronous frames start from an empty queue.
        waitForOutstandingFrames();
    }
    waitsForCompletion_ = waits;
}

void LayerRenderer::setMaxFramesInFlight(uint32_t count) {
    maxFramesInFlight_ = std::max<uint32_t>(1, count);
}

void LayerRenderer::setFrameCompletionHandler(std::function<void()> handler) {
    submissions_->setCompletionHandler(std::move(handler));
}

void LayerRenderer::waitForOutstandingFrames() {
    submissions_->waitForOutstandingFrames();
    processCompletedFrames();
}

std::vector<std::function<void()>> LayerRenderer::takeCompletedLumaNotifications() {
    std::vector<std::function<void()>> notifications;
    notifications.swap(completedLumaNotifications_);
    return notifications;
}

uint64_t LayerRenderer::shadowTextureBytes() const {
    uint64_t bytes = 0;
    for (const auto &surface : frameBuilder_.shadowSurfaces()) {
        bytes += lightmorph::metal::texture(surface).allocatedSize;
    }
    return bytes;
}

uint64_t LayerRenderer::ownedSurfaceBytes() const {
    // The gradient layers' colour maps, one 2 KiB texture per layer drawn.
    uint64_t gradientBytes = 0;
    for (const auto &surface : frameBuilder_.gradientSurfaces()) {
        gradientBytes += lightmorph::metal::texture(surface).allocatedSize;
    }
    for (const auto &surface : frameBuilder_.colorMapSurfaces()) {
        gradientBytes += lightmorph::metal::texture(surface).allocatedSize;
    }
    return (frameTarget_ ? frameTarget_.allocatedSize : 0) + shadowTextureBytes() + backdropBufferBytes() + gradientBytes;
}

uint64_t LayerRenderer::backdropBufferBytes() const {
    uint64_t bytes = 0;
    for (const auto &group : scene_.backdropLists().groups()) {
        const auto *buffer = static_cast<const BackdropBuffer *>(group->buffer.get());
        if (!buffer || buffer->target != this || !buffer->persistent) {
            continue;
        }
        bytes += buffer->surface ? texture(buffer->surface).allocatedSize : 0;
        bytes += buffer->output && texture(buffer->output) != texture(buffer->surface) ? texture(buffer->output).allocatedSize : 0;
        bytes += buffer->chain && buffer->chain->texture ? texture(buffer->chain->texture).allocatedSize : 0;
    }
    return bytes;
}

id<MTLTexture> LayerRenderer::frameTargetForDrawable(id<MTLTexture> drawable, RenderContext &context) {
    const NSUInteger width = (NSUInteger)context.drawablePixelSize.width;
    const NSUInteger height = (NSUInteger)context.drawablePixelSize.height;
    if (width == 0 || height == 0) {
        return nil;
    }
    if (!frameTarget_ || frameTarget_.width != width || frameTarget_.height != height ||
        frameTarget_.pixelFormat != drawable.pixelFormat) {
        // A frame still executing keeps the previous target alive through its command buffer.
        auto descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:drawable.pixelFormat
                                                                             width:width
                                                                            height:height
                                                                         mipmapped:NO];
        descriptor.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        descriptor.storageMode = MTLStorageModePrivate;
        countTextureAllocation(context.frameMetrics.get());
        frameTarget_ = [device_ newTextureWithDescriptor:descriptor];
        frameTarget_.label = @"Lightmorph frame target";
        ++frameTargetGeneration_;
    }
    context.countOwnedSurface(frameTarget_, width, height);
    return frameTarget_;
}

/// Copies the valid region of a full-frame texture into the drawable.
void LayerRenderer::copyFrame(id<MTLTexture> frame, id<MTLTexture> drawable, std::shared_ptr<RenderContext> context) {
    const NSUInteger width = (NSUInteger)context->drawablePixelSize.width;
    const NSUInteger height = (NSUInteger)context->drawablePixelSize.height;
    if (!drawable.framebufferOnly) {
        // The copy is the frame's last pass, in the frame's command buffer, which the frame sets
        // before anything is drawn.
        LIGHTMORPH_ASSERT(context->currentCommandBuffer, "the frame copy needs the frame's command buffer");
        if (!context->currentCommandBuffer) {
            LIGHTMORPH_REPORT_ERROR("Renderer", "the frame has no command buffer; the frame copy is not encoded");
            return;
        }
        encodeCopyPass(context->currentCommandBuffer, context->frameMetrics.get(), frame, MTLOriginMake(0, 0, 0), MTLSizeMake(width, height, 1),
            drawable, MTLOriginMake(0, 0, 0));
        countBlitCopy(context->frameMetrics.get(), MTLSizeMake(width, height, 1));
        return;
    }
    // A framebuffer-only drawable rejects blits: draw the frame 1:1 (exact at texel centres).
    auto whole = chainContentForLayer(this->renderLayer(), surfaces_->surface(frame), lightmorph::colorEncoding(), context);
    drawContents({ whole }, surfaces_->surface(drawable), nullptr, CGPointZero, context);
}

id<MTLBuffer> LayerRenderer::copyFramePixels(id<MTLTexture> frame, id<MTLCommandBuffer> commandBuffer, const RenderContext &context) {
    NSUInteger bytesPerPixel = 0;
    switch (frame.pixelFormat) {
        case MTLPixelFormatBGRA8Unorm:
        case MTLPixelFormatBGRA8Unorm_sRGB:
        case MTLPixelFormatRGBA8Unorm:
        case MTLPixelFormatBGR10A2Unorm:
        case MTLPixelFormatRGB10A2Unorm:
            bytesPerPixel = 4;
            break;
        case MTLPixelFormatRGBA16Float:
            bytesPerPixel = 8;
            break;
        default:
            break;
    }
    const NSUInteger width = (NSUInteger)context.drawablePixelSize.width;
    const NSUInteger height = (NSUInteger)context.drawablePixelSize.height;
    if (frame.framebufferOnly || bytesPerPixel == 0 || width == 0 || height == 0) {
        return nil;
    }
    const NSUInteger rowBytes = width * bytesPerPixel;
    id<MTLBuffer> buffer = [device_ newBufferWithLength:rowBytes * height options:MTLResourceStorageModeShared];
    if (!buffer) {
        return nil;
    }
    // Not counted in the frame's encoders: the digest does not change what the frame costs.
    encodeBlitPass(commandBuffer, nullptr, {frame}, [frame, width, height, buffer, rowBytes](id<MTLBlitCommandEncoder> blit) {
        [blit copyFromTexture:frame sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
                   sourceSize:MTLSizeMake(width, height, 1)
                     toBuffer:buffer destinationOffset:0 destinationBytesPerRow:rowBytes destinationBytesPerImage:rowBytes * height];
    });
    return buffer;
}

uint64_t LayerRenderer::framePixelsDigest(id<MTLBuffer> pixels) {
    uint64_t hash = 1469598103934665603ull;
    const auto *bytes = static_cast<const uint8_t *>(pixels.contents);
    for (NSUInteger index = 0; index < pixels.length; ++index) {
        hash ^= bytes[index];
        hash *= 1099511628211ull;
    }
    return hash;
}

// MARK: - Diagnostics

// MARK: - Source layers

/// Accepts the composition's source bindings and reports the refused declarations.

/// `rendering::chainContentForLayer`: every surface but the shared transparent texture is pooled.
std::shared_ptr<lightmorph::metal::RenderContent> LayerRenderer::chainContentForLayer(LayerRef layer, const lightmorph::rendering::SurfaceRef &surface, lightmorph::ContentEncoding encoding, std::shared_ptr<RenderContext> context) {
    return lightmorph::rendering::chainContentForLayer(layer, surface, encoding, *context, lightmorph::metal::texture(surface) != transparentTexture_);
}

FilterPass *LayerRenderer::filterPass(const std::shared_ptr<lightmorph::Filter> &filter) {
    auto [entry, inserted] = filterImplementations_.try_emplace(filter);
    if (inserted) {
        entry->second = filterPassForFilter(*filter);
        if (!entry->second) {
            LIGHTMORPH_REPORT_ERROR("Renderer", "filter has no Metal implementation; layer not drawn");
        }
    }
    return entry->second.get();
}

std::optional<FilterOutput> LayerRenderer::applyFilter(const std::shared_ptr<lightmorph::Filter> &filter, const FilterInputs &inputs, RenderContext &context) {
    const auto pass = filterPass(filter);
    if (!pass) {
        return std::nullopt;
    }
    // The operations the filter records form one filter application of the frame description, with
    // its input, sources, and output. An external filter encodes immediately
    // (`TaskRecordingSuspension`), so its group holds no operation.
    TaskRecorder *recorder = currentTaskRecorder();
    const size_t operationGroup = recorder
        ? recorder->beginGroup(lightmorph::rendering::OperationGroupKind::filterApplication, filter.get())
        : lightmorph::rendering::FrameRecorder::kNoGroup;
    auto output = pass->apply(inputs, context);
    if (operationGroup != lightmorph::rendering::FrameRecorder::kNoGroup) {
        auto &group = recorder->group(operationGroup);
        if (inputs.result) {
            group.inputs.append(inputs.result->surface);
        }
        for (const auto &source : inputs.sources) {
            if (source.second) {
                group.inputs.append(source.second->surface);
            }
        }
        if (output) {
            group.output = output->surface;
        }
        recorder->endGroup(operationGroup);
    }
    return output;
}


/// The SDF effect draws a composite batch runs (`CompositeBatchKey::sdfEffectDraw`), prepared
/// from the Core value the first time it is encoded.
static std::shared_ptr<const SDFEffectDraws> sdfEffectDrawsOf(const lightmorph::rendering::CompositeBatchKey &key) {
    const auto &effect = *key.sdfEffectDraw;
    if (!effect.encoded) {
        effect.encoded = std::make_shared<SDFEffectDraws>(encodeSDFEffectDraws(*effect.draws));
    }
    return std::static_pointer_cast<const SDFEffectDraws>(effect.encoded);
}

/// Fills a composite batch's draw record: the clip kind and edge antialiasing of each instance,
/// the pixels its quads cover within the target, and the layers composited.
template <typename Items>
static void recordCompositeBatch(FrameMetrics &metrics, DrawRecord &draw, const Items &items, CGPoint translation, CGFloat renderScale,
    lightmorph::Size targetPixelSize) {
    draw.instances = static_cast<uint32_t>(items.size());
    const CGRect target = CGRectMake(0, 0, targetPixelSize.width, targetPixelSize.height);
    for (const auto &item : items) {
        const auto &content = item.content;
        // The clips the instance evaluates, not the entry's: omitted clips cost nothing.
        const lightmorph::rendering::RoundedClip *evaluated = nullptr;
        size_t clipCount = 0;
        for (size_t index = 0; index < content->roundedClips.size(); ++index) {
            if (index >= lightmorph::rendering::kMaxOmittableClips || (item.instance.clips & (uint32_t{1} << index))) {
                evaluated = &content->roundedClips[index];
                clipCount += 1;
            }
        }
        if (clipCount == 0) {
            draw.unclippedInstances += 1;
        } else if (clipCount > 1) {
            draw.multipleClipInstances += 1;
        } else if (evaluated->curve == lightmorph::CornerCurve::Circular) {
            draw.circularClipInstances += 1;
        } else {
            draw.continuousClipInstances += 1;
        }
        if (lightmorph::rendering::hasEdgeCoverage(content->edgeCoverage)) {
            draw.edgeAntialiasedInstances += 1;
        }
        const CGRect whole = CGRectOffset(rect(content->frame), translation.x, translation.y);
        const auto &piece = item.instance.piece;
        const CGRect frame = CGRectMake(whole.origin.x + piece[0] * whole.size.width, whole.origin.y + piece[1] * whole.size.height,
            (piece[2] - piece[0]) * whole.size.width, (piece[3] - piece[1]) * whole.size.height);
        const CGRect covered = CGRectIntersection(CGRectMake(frame.origin.x * renderScale, frame.origin.y * renderScale,
            frame.size.width * renderScale, frame.size.height * renderScale), target);
        if (!CGRectIsNull(covered)) {
            draw.shadedPixels += static_cast<uint64_t>(std::ceil(covered.size.width) * std::ceil(covered.size.height));
        }
        const auto layer = content->layer.lock();
        appendDrawLayer(metrics, draw, layer.get());
    }
}

/// A debug group name for a composite batch: its instance count and the layers it draws.
template <typename Items>
static NSString *compositeBatchLabel(const Items &items) {
    std::string label = "composite x" + std::to_string(items.size());
    const lightmorph::Layer *previous = nullptr;
    size_t named = 0;
    for (const auto &content : items) {
        const auto layer = content->layer.lock();
        if (!layer || layer.get() == previous) {
            continue;
        }
        previous = layer.get();
        if (named == 4) {
            label += " ...";
            break;
        }
        label += " " + layer->name().value_or("#" + std::to_string(layer->renderID()));
        named += 1;
    }
    return [NSString stringWithUTF8String:label.c_str()];
}

/// The shader data of the content's clips; with `mask`, only those a composite instance evaluates.
static std::vector<shader::RoundedClipData> roundedClipData(const RenderContent &content, uint32_t mask = UINT32_MAX) {
    std::vector<shader::RoundedClipData> data;
    for (size_t index = 0; index < content.roundedClips.size(); ++index) {
        if (index < lightmorph::rendering::kMaxOmittableClips && !(mask & (uint32_t{1} << index))) {
            continue;
        }
        data.push_back(roundedClipData(content.roundedClips[index], simd_make_double2(1, 1)));
    }
    return data;
}

/// Rounded clips a draw binds when it is encoded: their bytes, or a buffer made when the draw is
/// recorded if they exceed what fragment bytes take.
struct RoundedClipBinding {
    std::vector<shader::RoundedClipData> clips;
    id<MTLBuffer> buffer = nil;
};

static RoundedClipBinding roundedClipBinding(id<MTLDevice> device, std::vector<shader::RoundedClipData> clips, lightmorph::FrameMetrics *metrics) {
    RoundedClipBinding binding;
    if (clips.size() * sizeof(shader::RoundedClipData) > 4096) {
        countBufferAllocation(metrics);
        binding.buffer = [device newBufferWithBytes:clips.data() length:clips.size() * sizeof(clips.front()) options:MTLResourceStorageModeShared];
        return binding;
    }
    binding.clips = std::move(clips);
    return binding;
}

static void bindRoundedClips(id<MTLRenderCommandEncoder> encoder, const RoundedClipBinding &binding, NSUInteger index) {
    if (binding.buffer) {
        [encoder setFragmentBuffer:binding.buffer offset:0 atIndex:index];
    } else if (binding.clips.empty()) {
        shader::RoundedClipData empty = {};
        [encoder setFragmentBytes:&empty length:sizeof(empty) atIndex:index];
    } else {
        [encoder setFragmentBytes:binding.clips.data() length:binding.clips.size() * sizeof(binding.clips.front()) atIndex:index];
    }
}

lightmorph::rendering::SurfaceRef LayerRenderer::copyOutputPixels(const lightmorph::rendering::OutputCopy &request, RenderContext &context) {
    const auto &result = *request.result;
    id<MTLTexture> source = lightmorph::metal::texture(result.surface);
    const auto region = lightmorph::metal::contentRegion(result, context.renderScale);
    // A fraction of the texture times its size can fall a hair short of the texel.
    NSUInteger width = static_cast<NSUInteger>(std::round(region.sourcePixelWidth));
    NSUInteger height = static_cast<NSUInteger>(std::round(region.sourcePixelHeight));
    MTLOrigin sourceOrigin = MTLOriginMake(static_cast<NSUInteger>(std::round(region.atlasRectPx.x)), static_cast<NSUInteger>(std::round(region.atlasRectPx.y)), 0);
    if (const auto &layerPixels = request.layerPixels) {
        sourceOrigin = MTLOriginMake(static_cast<NSUInteger>(layerPixels->origin.x), static_cast<NSUInteger>(layerPixels->origin.y), 0);
        width = static_cast<NSUInteger>(layerPixels->size.width);
        height = static_cast<NSUInteger>(layerPixels->size.height);
    }
    auto descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:source.pixelFormat width:width height:height mipmapped:NO];
    descriptor.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
    descriptor.storageMode = MTLStorageModePrivate;
    id<MTLTexture> texture = lightmorph::metal::texture(request.previous);
    if (!texture || texture.width != width || texture.height != height || texture.pixelFormat != source.pixelFormat) {
        countTextureAllocation(context.frameMetrics.get());
        texture = [device_ newTextureWithDescriptor:descriptor];
    }
    if (!texture) {
        return nullptr;
    }
    const PassAttributionScope attribution(RenderPassReason::outputConsumer, request.layer);
    encodeCopyPass(context.currentCommandBuffer, context.frameMetrics.get(), source, sourceOrigin, MTLSizeMake(width, height, 1), texture,
        MTLOriginMake(0, 0, 0));
    countBlitCopy(context.frameMetrics.get(), MTLSizeMake(width, height, 1));
    return surfaces_->surface(texture);
}

std::shared_ptr<RenderContent> LayerRenderer::resolvedOutput(const std::shared_ptr<RenderContent> &reference) {
    return frameBuilder_.resolvedOutput(reference, outputIdentity(), [&] { return surfaces_->surface(errorTexture_); });
}

// MARK: - Layout pass

void LayerRenderer::verifySceneAgainstFullWalk(LayerRef layer, CGFloat renderScale, lightmorph::FrameMetrics *metrics, lightmorph::rendering::ContentBackend &contents) {
    std::vector<lightmorph::rendering::PreparedContent> expected;
    auto differences = scene_.verifyAgainstFullWalk(
        layer,
        [&](const LayerRef &current, lightmorph::rendering::NodeID node) {
            if (expected.size() <= node) {
                expected.resize(node + 1);
            }
            return frameBuilder_.prepareContent(current, renderScale, contents, expected[node]);
        },
        renderScale,
        frameBuilder_.opacityCullThreshold()
    );
    const auto &prepared = frameBuilder_.preparedContents();
    for (size_t node = 0; node < expected.size() && node < prepared.size(); ++node) {
        const auto &actual = prepared[node];
        const auto &wanted = expected[node];
        if (actual.content != wanted.content || actual.rastered != wanted.rastered || actual.solidFill != wanted.solidFill) {
            differences.push_back(scene_.layers()[node]->name().value_or("node " + std::to_string(node)) + ": prepared content differs");
        }
    }
    if (metrics) {
        metrics->sceneVerifyMismatches = differences.size();
    }
    if (differences.empty()) {
        return;
    }
    lightmorph::rendering::recordSceneVerificationFailures(differences.size());
    for (const auto &difference : differences) {
        traceLine("LIGHTMORPH_SCENE_VERIFY %s\n", difference.c_str());
    }
    std::string message = "scene verification: " + std::to_string(differences.size()) + " differences from a full walk";
    for (size_t index = 0; index < differences.size() && index < 8; ++index) {
        message += "; " + differences[index];
    }
    sceneVerifyGate_.report(lightmorph::DiagnosticLevel::Error, "Renderer", message);
}

// MARK: - Atlases

/// Clears a newly allocated content texture, so every texel is defined even if a content fails to
/// write its slot.
static void clearContentTexture(id<MTLTexture> texture, RenderContext &context) {
    MTLRenderPassDescriptor *clearPass = makeRenderPassDescriptor(context.frameMetrics.get());
    clearPass.colorAttachments[0].texture = texture;
    clearPass.colorAttachments[0].loadAction = MTLLoadActionClear;
    clearPass.colorAttachments[0].storeAction = MTLStoreActionStore;
    clearPass.colorAttachments[0].clearColor = MTLClearColorMake(0.0, 0.0, 0.0, 0.0);
    const PassAttributionScope attribution(RenderPassReason::clear);
    beginRenderPass(context.currentCommandBuffer, clearPass, context.frameMetrics.get()).end();
}

/// A private, renderable content texture of `width` x `height` pixels in `format`.
static MTLTextureDescriptor *contentTextureDescriptor(MTLPixelFormat format, NSUInteger width, NSUInteger height) {
    MTLTextureDescriptor *descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                                                                                          width:width
                                                                                         height:height
                                                                                      mipmapped:NO];
    descriptor.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
    descriptor.storageMode = MTLStorageModePrivate;
    return descriptor;
}

id<MTLTexture> LayerRenderer::newContentTexture(MTLTextureDescriptor *descriptor, RenderContext &context) {
    countTextureAllocation(context.frameMetrics.get());
    if (contentTextureAllocator_) {
        return contentTextureAllocator_(descriptor);
    }
    return [device_ newTextureWithDescriptor:descriptor];
}

bool LayerRenderer::moveWindowPixels(id<MTLTexture> from, id<MTLTexture> to, const lightmorph::Rect &fromWindow, const lightmorph::Rect &toWindow, const lightmorph::Rect &kept, RenderContext &context) {
    const MTLSize size = MTLSizeMake(static_cast<NSUInteger>(kept.size.width), static_cast<NSUInteger>(kept.size.height), 1);
    const MTLOrigin source = MTLOriginMake(static_cast<NSUInteger>(kept.origin.x - fromWindow.origin.x), static_cast<NSUInteger>(kept.origin.y - fromWindow.origin.y), 0);
    const MTLOrigin destination = MTLOriginMake(static_cast<NSUInteger>(kept.origin.x - toWindow.origin.x), static_cast<NSUInteger>(kept.origin.y - toWindow.origin.y), 0);
    id<MTLCommandBuffer> commandBuffer = context.currentCommandBuffer;
    if (from != to) {
        encodeCopyPass(commandBuffer, context.frameMetrics.get(), from, source, size, to, destination);
        countBlitCopy(context.frameMetrics.get(), size);
        return true;
    }
    // Within one texture the kept rows overlap their new place, so they pass through a pooled copy.
    id<MTLTexture> staging = context.acquireTemporaryTexture(size.width, size.height, to.pixelFormat, MTLTextureUsageShaderRead);
    if (!staging) {
        return false;
    }
    const auto stagingSurface = context.surface(staging);
    std::vector<lightmorph::rendering::BlitStep> steps;
    steps.push_back(lightmorph::rendering::BlitStep::copy(context.surface(from), (uint32_t)source.x, (uint32_t)source.y,
        (uint32_t)size.width, (uint32_t)size.height, stagingSurface, 0, 0));
    steps.push_back(lightmorph::rendering::BlitStep::copy(stagingSurface, 0, 0, (uint32_t)size.width, (uint32_t)size.height,
        context.surface(to), (uint32_t)destination.x, (uint32_t)destination.y));
    encodeBlitSteps(commandBuffer, context.frameMetrics.get(), std::move(steps));
    countBlitCopy(context.frameMetrics.get(), size);
    countBlitCopy(context.frameMetrics.get(), size);
    context.releaseTemporaryTexture(staging);
    return true;
}

void LayerRenderer::clearAtlasRects(id<MTLTexture> texture, const std::vector<CGRect> &rects, std::shared_ptr<RenderContext> context) {
    if (rects.empty()) {
        return;
    }
    constexpr NSUInteger kTile = 256;
    id<MTLTexture> tile = atlasClearTiles_[texture.pixelFormat];
    if (!tile) {
        // Zeroed from the CPU when it is created, so it never depends on a frame being submitted.
        MTLTextureDescriptor *descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:texture.pixelFormat
                                                                                              width:kTile
                                                                                             height:kTile
                                                                                          mipmapped:NO];
        descriptor.usage = MTLTextureUsageShaderRead;
        #if TARGET_OS_IPHONE
        descriptor.storageMode = MTLStorageModeShared;
        #elif TARGET_OS_OSX
        descriptor.storageMode = device_.hasUnifiedMemory ? MTLStorageModeShared : MTLStorageModeManaged;
        #endif
        const NSUInteger bytesPerRow = kTile * bytesPerPixel(texture.pixelFormat);
        if (bytesPerRow == 0) {
            return;
        }
        countTextureAllocation(context->frameMetrics.get());
        tile = [device_ newTextureWithDescriptor:descriptor];
        if (!tile) {
            return;
        }
        const std::vector<uint8_t> zeros(bytesPerRow * kTile, 0);
        [tile replaceRegion:MTLRegionMake2D(0, 0, kTile, kTile) mipmapLevel:0 withBytes:zeros.data() bytesPerRow:bytesPerRow];
        atlasClearTiles_[texture.pixelFormat] = tile;
    }
    const auto tileSurface = context->surface(tile);
    const auto destinationSurface = context->surface(texture);
    std::vector<lightmorph::rendering::BlitStep> steps;
    for (const CGRect &slotRect : rects) {
        const NSUInteger minX = static_cast<NSUInteger>(slotRect.origin.x);
        const NSUInteger minY = static_cast<NSUInteger>(slotRect.origin.y);
        const NSUInteger maxX = std::min<NSUInteger>(texture.width, minX + static_cast<NSUInteger>(slotRect.size.width));
        const NSUInteger maxY = std::min<NSUInteger>(texture.height, minY + static_cast<NSUInteger>(slotRect.size.height));
        for (NSUInteger y = minY; y < maxY; y += kTile) {
            for (NSUInteger x = minX; x < maxX; x += kTile) {
                const NSUInteger width = std::min(kTile, maxX - x);
                const NSUInteger height = std::min(kTile, maxY - y);
                steps.push_back(lightmorph::rendering::BlitStep::copy(tileSurface, 0, 0, (uint32_t)width, (uint32_t)height,
                    destinationSurface, (uint32_t)x, (uint32_t)y));
                countBlitCopy(context->frameMetrics.get(), MTLSizeMake(width, height, 1));
            }
        }
    }
    encodeBlitSteps(context->currentCommandBuffer, context->frameMetrics.get(), std::move(steps));
}

// MARK: - Render content list

// MARK: - Backdrop buffers

/// Selects the backdrop copy or downsample pipeline (`backdropCopy`, `backdropDownsample4`, or
/// `backdropDownsample8`) in the half or float family, replacing texels for the first source and
/// blending premultiplied source-over for subsequent sources.
id<MTLRenderPipelineState> LayerRenderer::backdropCopyPipeline(
    lightmorph::rendering::BackdropDownsampleMode mode, bool blends, MTLPixelFormat pixelFormat
) {
    using lightmorph::rendering::BackdropDownsampleMode;
    const bool half = shaderResources_->usesHalfPrecisionShaders();
    NSString *fragment = mode == BackdropDownsampleMode::None
        ? (half ? shaderFunction::backdropCopyHalfFragment : shaderFunction::backdropCopyFragment)
        : mode == BackdropDownsampleMode::FourTaps
            ? (half ? shaderFunction::backdropDownsample4HalfFragment : shaderFunction::backdropDownsample4Fragment)
            : (half ? shaderFunction::backdropDownsample8HalfFragment : shaderFunction::backdropDownsample8Fragment);
    const std::string key = std::string(fragment.UTF8String) + ":" + std::to_string(pixelFormat) + (blends ? ":over" : ":copy");
    if (id<MTLRenderPipelineState> cached = shaderResources_->cachedRenderPipeline(key)) {
        return cached;
    }
    MTLRenderPipelineDescriptor *descriptor = [[MTLRenderPipelineDescriptor alloc] init];
    descriptor.vertexFunction = shaderResources_->function(shaderFunction::backdropCopyVertex);
    descriptor.fragmentFunction = shaderResources_->function(fragment);
    descriptor.colorAttachments[0].pixelFormat = pixelFormat;
    descriptor.colorAttachments[0].blendingEnabled = blends;
    descriptor.colorAttachments[0].rgbBlendOperation = MTLBlendOperationAdd;
    descriptor.colorAttachments[0].alphaBlendOperation = MTLBlendOperationAdd;
    descriptor.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorOne;
    descriptor.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
    descriptor.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    descriptor.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    return shaderResources_->renderPipeline(key, descriptor);
}

bool LayerRenderer::encodeBackdropCopy(const lightmorph::rendering::BackdropCopy &copy, RenderContext &context) {
    using namespace lightmorph::rendering;
    id<MTLTexture> sourceTexture = texture(copy.source);
    id<MTLTexture> surface = texture(copy.surface);
    id<MTLSamplerState> sampler = shaderResources_->sampler(copy.filter, copy.filter, false);
    const bool half = shaderResources_->usesHalfPrecisionShaders();
    if (copy.form == BackdropCopyForm::Compute) {
        const bool single = copy.records.size() == 1;
        const bool downsamples = copy.mode != BackdropDownsampleMode::None;
        NSString *kernel = half ? shaderFunction::backdropCaptureComputeTileHalfKernel
                                : shaderFunction::backdropCaptureComputeTileKernel;
        const std::string key = std::string(kernel.UTF8String) + (single ? ":s" : "") + (downsamples ? ":d" : "");
        id<MTLComputePipelineState> pipeline =
            shaderResources_->computePipeline(kernel, key, {{0, single}, {1, downsamples}}, 1024);
        if (!pipeline) {
            return false;
        }
        const auto &dispatch = copy.dispatch;
        shader::BackdropComputeHeader header = {
            dispatch.x0, dispatch.y0, (uint32_t)copy.records.size(), copy.clears ? 1u : 0u
        };
        auto records = std::make_shared<std::vector<shader::BackdropQuadParams>>();
        records->reserve(std::max<size_t>(copy.records.size(), 1));
        for (const auto &quad : copy.records) {
            shader::BackdropQuadParams record = {};
            record.src = simd_make_float2(quad.src[0], quad.src[1]);
            record.delta = simd_make_float2(quad.delta[0], quad.delta[1]);
            record.clamp = simd_make_float4(quad.clamp[0], quad.clamp[1], quad.clamp[2], quad.clamp[3]);
            for (size_t index = 0; index < 4; ++index) {
                record.region[index] = quad.region[index];
            }
            records->push_back(record);
        }
        if (records->empty()) {
            // The kernel reads no record; a zeroed one keeps its buffer bound.
            records->push_back({});
        }
        shader::BackdropDownsampleParams taps = {};
        for (size_t index = 0; index < 4; ++index) {
            taps.offsets[index] = simd_make_float2(copy.taps.offsets[index][0], copy.taps.offsets[index][1]);
        }
        taps.weights = simd_make_float4(copy.taps.weights[0], copy.taps.weights[1], copy.taps.weights[2], copy.taps.weights[3]);
        taps.mode = (uint32_t)copy.mode;
        const size_t bytes = sizeof(shader::BackdropQuadParams) * records->size();
        id<MTLBuffer> recordBuffer = nil;
        if (bytes > 4096) {
            countBufferAllocation(context.frameMetrics.get());
            recordBuffer = [device_ newBufferWithBytes:records->data()
                                                length:bytes
                                               options:MTLResourceStorageModeShared];
        }
        const MTLSize threads = MTLSizeMake(dispatch.x1 - dispatch.x0, dispatch.y1 - dispatch.y0, 1);
        recordTextureRead(sourceTexture, AttachmentRead::sample);
        encodeComputePass(
            context.currentCommandBuffer,
            context.frameMetrics.get(),
            {sourceTexture},
            {surface},
            [pipeline, sourceTexture, surface, sampler, header, records, recordBuffer, bytes, taps, threads](
                id<MTLComputeCommandEncoder> encoder
            ) {
                [encoder setComputePipelineState:pipeline];
                [encoder setTexture:sourceTexture atIndex:0];
                [encoder setTexture:surface atIndex:1];
                [encoder setSamplerState:sampler atIndex:0];
                [encoder setBytes:&header length:sizeof(header) atIndex:0];
                if (recordBuffer) {
                    [encoder setBuffer:recordBuffer offset:0 atIndex:1];
                } else {
                    [encoder setBytes:records->data() length:bytes atIndex:1];
                }
                [encoder setBytes:&taps length:sizeof(taps) atIndex:2];
                [encoder setImageblockWidth:32 height:32];
                [encoder dispatchThreads:threads threadsPerThreadgroup:MTLSizeMake(32, 32, 1)];
            }
        );
        return true;
    }
    id<MTLRenderPipelineState> pipeline = backdropCopyPipeline(copy.mode, false, surface.pixelFormat);
    if (!pipeline) {
        return false;
    }
    auto vertices = std::make_shared<std::vector<shader::BackdropCopyVertex>>();
    vertices->reserve(copy.vertices.size());
    for (const auto &vertex : copy.vertices) {
        vertices->push_back({simd_make_float2(vertex.position[0], vertex.position[1]),
            simd_make_float2(vertex.texcoord[0], vertex.texcoord[1])});
    }
    shader::BackdropCopyUniforms uniforms = {};
    uniforms.targetSize = simd_make_float2(copy.targetSize[0], copy.targetSize[1]);
    uniforms.sourceSize = simd_make_float2(copy.sourceSize[0], copy.sourceSize[1]);
    for (int index = 0; index < 4; ++index) {
        uniforms.offsets[index] = simd_make_float4(copy.offsets[index][0], copy.offsets[index][1], 0, 0);
        uniforms.weights[index] = copy.weights[index];
    }
    MTLRenderPassDescriptor *pass = makeRenderPassDescriptor(context.frameMetrics.get());
    pass.colorAttachments[0].texture = surface;
    pass.colorAttachments[0].loadAction = copy.updateBounds ? MTLLoadActionLoad : MTLLoadActionClear;
    pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0);
    pass.colorAttachments[0].storeAction = MTLStoreActionStore;
    RenderPassTask task = beginRenderPass(context.currentCommandBuffer, pass, context.frameMetrics.get());
    if (!task) {
        return false;
    }
    if (!vertices->empty()) {
        const NSUInteger vertexCount = vertices->size();
        id<MTLBuffer> vertexBuffer = nil;
        const size_t bytes = sizeof(shader::BackdropCopyVertex) * vertexCount;
        if (bytes > 4096) {
            countBufferAllocation(context.frameMetrics.get());
            vertexBuffer = [device_ newBufferWithBytes:vertices->data() length:bytes options:MTLResourceStorageModeShared];
        }
        recordTextureRead(sourceTexture, AttachmentRead::sample);
        task.drawReading(
            &sourceTexture,
            1,
            [pipeline,
             sampler,
             sourceTexture,
             vertices,
             vertexBuffer,
             vertexCount,
             uniforms,
             clip = copy.updateBounds](id<MTLRenderCommandEncoder> encoder, const TaskPlacement &placement) {
                if (clip) {
                    [encoder setScissorRect:MTLScissorRect{
                                                placement.originX + static_cast<NSUInteger>(clip->x),
                                                placement.originY + static_cast<NSUInteger>(clip->y),
                                                static_cast<NSUInteger>(clip->width),
                                                static_cast<NSUInteger>(clip->height)
                                            }];
                }
                [encoder setRenderPipelineState:pipeline];
                if (vertexBuffer) {
                    [encoder setVertexBuffer:vertexBuffer offset:0 atIndex:0];
                } else {
                    [encoder setVertexBytes:vertices->data()
                                     length:sizeof(shader::BackdropCopyVertex) * vertexCount
                                    atIndex:0];
                }
                [encoder setVertexBytes:&uniforms length:sizeof(uniforms) atIndex:1];
                [encoder setFragmentTexture:sourceTexture atIndex:0];
                [encoder setFragmentSamplerState:sampler atIndex:0];
                [encoder setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:0];
                [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:vertexCount];
            }
        );
        recordDraw(context.frameMetrics.get(), pipeline, 1, copy.pixels);
    }
    task.end();
    return true;
}

void LayerRenderer::encodeBackdropLumaMeasurement(
    const lightmorph::rendering::SurfaceRef &surface,
    const lightmorph::rendering::PixelBounds &region,
    lightmorph::rendering::BackdropMeasureCompletion completion,
    RenderContext &context
) {
    id<MTLTexture> surfaceTexture = texture(surface);
    if (!surfaceTexture || region.width <= 0 || region.height <= 0 || !completion || !context.currentCommandBuffer) {
        return;
    }
    const uint32_t originX = static_cast<uint32_t>(std::max<int32_t>(region.x, 0));
    const uint32_t originY = static_cast<uint32_t>(std::max<int32_t>(region.y, 0));
    const uint32_t boundsX = std::min<uint32_t>(
        static_cast<uint32_t>(std::max<int32_t>(region.x + region.width, 0)),
        static_cast<uint32_t>(surfaceTexture.width)
    );
    const uint32_t boundsY = std::min<uint32_t>(
        static_cast<uint32_t>(std::max<int32_t>(region.y + region.height, 0)),
        static_cast<uint32_t>(surfaceTexture.height)
    );
    if (boundsX <= originX || boundsY <= originY) {
        return;
    }
    id<MTLComputePipelineState> averagePipeline =
        shaderResources_->computePipeline(shaderFunction::backdropAverageLumaKernel);
    id<MTLComputePipelineState> sumPipeline =
        shaderResources_->computePipeline(shaderFunction::backdropSumLumaKernel);
    if (!averagePipeline || !sumPipeline) {
        return;
    }
    const uint32_t extentX = boundsX - originX;
    const uint32_t extentY = boundsY - originY;
    const uint32_t threadsX = (extentX + 7u) / 8u;
    const uint32_t groupsX = (threadsX + 15u) / 16u;
    const uint32_t groupsY = (extentY + 15u) / 16u;
    const uint32_t groups = groupsX * groupsY;
    constexpr uint32_t kSumThreads = 256u;
    const uint32_t iterations = (groups + kSumThreads - 1u) / kSumThreads;
    LumaBufferPair buffers;
    if (!lumaBufferPool_.empty()) {
        buffers = std::move(lumaBufferPool_.back());
        lumaBufferPool_.pop_back();
    }
    const NSUInteger partialBytes = std::max<NSUInteger>(static_cast<NSUInteger>(groups) * 16, 256);
    if (!buffers.partial || buffers.partial.length < partialBytes) {
        countBufferAllocation(context.frameMetrics.get());
        buffers.partial = [device_ newBufferWithLength:partialBytes options:MTLResourceStorageModePrivate];
    }
    if (!buffers.result) {
        countBufferAllocation(context.frameMetrics.get());
        buffers.result = [device_ newBufferWithLength:16 options:MTLResourceStorageModeShared];
    }
    if (!buffers.partial || !buffers.result) {
        return;
    }
    shader::BackdropLumaUniforms uniforms = {
        originX,
        originY,
        boundsX,
        boundsY,
        iterations,
        groups,
    };
    id<MTLBuffer> partialBuffer = buffers.partial;
    id<MTLBuffer> resultBuffer = buffers.result;
    context.endRenderEncoding();
    recordTextureRead(surfaceTexture, lightmorph::rendering::AttachmentRead::sample);
    encodeComputePass(
        context.currentCommandBuffer,
        context.frameMetrics.get(),
        {surfaceTexture},
        {},
        [averagePipeline, sumPipeline, surfaceTexture, partialBuffer, resultBuffer, uniforms, groupsX, groupsY](
            id<MTLComputeCommandEncoder> encoder
        ) {
            [encoder setComputePipelineState:averagePipeline];
            [encoder setTexture:surfaceTexture atIndex:0];
            [encoder setBytes:&uniforms length:sizeof(uniforms) atIndex:0];
            [encoder setBuffer:partialBuffer offset:0 atIndex:1];
            [encoder dispatchThreadgroups:MTLSizeMake(groupsX, groupsY, 1)
                    threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
            [encoder setComputePipelineState:sumPipeline];
            [encoder setBytes:&uniforms length:sizeof(uniforms) atIndex:0];
            [encoder setBuffer:partialBuffer offset:0 atIndex:1];
            [encoder setBuffer:resultBuffer offset:0 atIndex:2];
            [encoder dispatchThreadgroups:MTLSizeMake(1, 1, 1)
                    threadsPerThreadgroup:MTLSizeMake(256, 1, 1)];
        }
    );
    frameLumaMeasurements_.push_back({std::move(buffers), std::move(completion)});
}

size_t LayerRenderer::backdropBufferTextureCount() {
    size_t count = 0;
    for (const auto &group : scene_.backdropLists().groups()) {
        const auto *buffer = static_cast<const BackdropBuffer *>(group->buffer.get());
        if (!buffer || buffer->target != this) {
            continue;
        }
        count += buffer->surface ? 1 : 0;
        count += buffer->output && texture(buffer->output) != texture(buffer->surface) ? 1 : 0;
        count += buffer->chain && buffer->chain->texture ? 1 : 0;
    }
    return count;
}

// MARK: - Offscreen

// MARK: - Plane projection

id<MTLRenderPipelineState> LayerRenderer::projectionPipelineForFormat(MTLPixelFormat format) {
    return shaderResources_->fullScreenPipeline(lightmorph::metal::shaderFunction::projectColorFragment, format);
}

/// Encodes a projection draw (`rendering::ProjectionDraw`) into `target`: a pass of its own that
/// clears it, the full-screen quad through the projection fragment with the source's rounded clips.
void LayerRenderer::encodeProjection(const lightmorph::rendering::SurfaceRef &target, const lightmorph::rendering::ProjectionDraw &draw, RenderContext &context) {
    const auto &source = *draw.source;
    id<MTLRenderPipelineState> pipeline = projectionPipelineForFormat(context.intermediatePixelFormat());
    const auto float4 = [](const std::array<float, 4> &values) { return simd_make_float4(values[0], values[1], values[2], values[3]); };
    lightmorph::shader::ProjectionUniforms uniforms = {};
    uniforms.inverseX = float4(draw.inverse[0]);
    uniforms.inverseY = float4(draw.inverse[1]);
    uniforms.inverseW = float4(draw.inverse[2]);
    uniforms.roundedClipCount = static_cast<uint32_t>(source.roundedClips.size());
    uniforms.sourceFrame = float4(draw.sourceFrame);
    uniforms.atlasRect = float4(draw.atlasRect);
    uniforms.sampleRect = float4(draw.sampleRect);
    uniforms.clipRect = float4(draw.clipRect);
    uniforms.drawableSize = simd_make_float2(draw.drawableSize[0], draw.drawableSize[1]);
    MTLRenderPassDescriptor *pass = makeRenderPassDescriptor(context.frameMetrics.get());
    pass.colorAttachments[0].texture = lightmorph::metal::texture(target);
    pass.colorAttachments[0].loadAction = MTLLoadActionClear;
    pass.colorAttachments[0].storeAction = MTLStoreActionStore;
    RenderPassTask task = beginRenderPass(context.currentCommandBuffer, pass, context.frameMetrics.get());
    if (task && context.frameMetrics) {
        context.frameMetrics->projectionPasses += 1;
        context.frameMetrics->projectionPixels += draw.pixels;
    }
    {
        struct Bindings {
            id<MTLRenderPipelineState> pipeline;
            id<MTLBuffer> quad;
            lightmorph::shader::ProjectionUniforms uniforms;
            RoundedClipBinding clips;
            id<MTLTexture> source;
            id<MTLSamplerState> sampler;
        };
        auto bindings = std::make_shared<Bindings>();
        bindings->pipeline = pipeline;
        bindings->quad = shaderResources_->fullScreenQuadBuffer();
        bindings->uniforms = uniforms;
        bindings->clips = roundedClipBinding(device_, roundedClipData(source), context.frameMetrics.get());
        bindings->source = lightmorph::metal::texture(source.surface);
        bindings->sampler = shaderResources_->sampler(draw.minificationFilter, draw.magnificationFilter, source.mipmapped);
        task.draw({lightmorph::metal::texture(source.surface)}, [bindings](id<MTLRenderCommandEncoder> encoder, const TaskPlacement &) {
            const Bindings &bound = *bindings;
            [encoder setRenderPipelineState:bound.pipeline];
            [encoder setVertexBuffer:bound.quad offset:0 atIndex:0];
            [encoder setFragmentBytes:&bound.uniforms length:sizeof(bound.uniforms) atIndex:0];
            bindRoundedClips(encoder, bound.clips, 1);
            [encoder setFragmentTexture:bound.source atIndex:0];
            if (bound.sampler) {
                [encoder setFragmentSamplerState:bound.sampler atIndex:0];
            }
            [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
        });
    }
    recordDraw(context.frameMetrics.get(), pipeline, 1, draw.pixels);
    task.end();
}

// MARK: - Mesh

id<MTLRenderPipelineState> LayerRenderer::meshPipelineForFormat(MTLPixelFormat format) {
    const std::string key = std::string(lightmorph::metal::shaderFunction::meshDrawFragment.UTF8String) + "/" + std::to_string(format);
    if (id<MTLRenderPipelineState> cached = shaderResources_->cachedRenderPipeline(key)) {
        return cached;
    }
    id<MTLFunction> vertex = shaderResources_->function(lightmorph::metal::shaderFunction::meshDrawVertex);
    id<MTLFunction> fragment = shaderResources_->function(lightmorph::metal::shaderFunction::meshDrawFragment);
    if (!vertex || !fragment) {
        return nil;
    }
    MTLRenderPipelineDescriptor *descriptor = [[MTLRenderPipelineDescriptor alloc] init];
    descriptor.vertexFunction = vertex;
    descriptor.fragmentFunction = fragment;
    descriptor.label = lightmorph::metal::shaderFunction::meshDrawFragment;
    auto *attachment = descriptor.colorAttachments[0];
    attachment.pixelFormat = format;
    attachment.blendingEnabled = YES;
    attachment.rgbBlendOperation = MTLBlendOperationAdd;
    attachment.alphaBlendOperation = MTLBlendOperationAdd;
    attachment.sourceRGBBlendFactor = MTLBlendFactorOne;
    attachment.sourceAlphaBlendFactor = MTLBlendFactorOne;
    attachment.destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    attachment.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    declareAuxiliaryAttachment(descriptor, device_);
    return shaderResources_->renderPipeline(key, descriptor);
}

/// Encodes a mesh draw (`rendering::MeshDraw`) into `target`: a pass of its own that clears it, the
/// triangles within the draw's scissor.
void LayerRenderer::encodeMesh(const lightmorph::rendering::SurfaceRef &target, const lightmorph::rendering::MeshDraw &draw, RenderContext &context) {
    const auto &source = *draw.source;
    id<MTLRenderPipelineState> pipeline = meshPipelineForFormat(context.intermediatePixelFormat());
    const auto &triangles = draw.geometry.vertices;
    if (!pipeline || triangles.empty()) {
        return;
    }
    std::vector<lightmorph::shader::MeshVertex> vertices(triangles.size());
    for (size_t index = 0; index < triangles.size(); ++index) {
        const auto &position = triangles[index].position;
        const auto &texcoord = triangles[index].texcoord;
        vertices[index].position = simd_make_float4(position[0], position[1], position[2], position[3]);
        vertices[index].texcoord = simd_make_float2(texcoord[0], texcoord[1]);
    }
    countBufferAllocation(context.frameMetrics.get());
    id<MTLBuffer> vertexBuffer = [device_ newBufferWithBytes:vertices.data()
                                                      length:vertices.size() * sizeof(lightmorph::shader::MeshVertex)
                                                     options:MTLResourceStorageModeShared];
    if (!vertexBuffer) {
        LIGHTMORPH_REPORT_ERROR("Renderer", "a mesh's vertex buffer could not be allocated");
        return;
    }
    lightmorph::shader::MeshUniforms uniforms = {};
    const auto &matrix = draw.geometry.matrix;
    for (size_t column = 0; column < 4; ++column) {
        uniforms.matrix[column] = simd_make_float4(matrix[4 * column], matrix[4 * column + 1], matrix[4 * column + 2], matrix[4 * column + 3]);
    }
    uniforms.textureClamp = simd_make_float4(draw.textureClamp[0], draw.textureClamp[1], draw.textureClamp[2], draw.textureClamp[3]);
    for (size_t index = 0; index < draw.clipPlaneCount; ++index) {
        const auto &plane = draw.clipPlanes[index];
        uniforms.clipPlanes[index] = simd_make_float4(plane[0], plane[1], plane[2], 0);
    }
    uniforms.clipPlaneCount = draw.clipPlaneCount;
    MTLRenderPassDescriptor *pass = makeRenderPassDescriptor(context.frameMetrics.get());
    pass.colorAttachments[0].texture = lightmorph::metal::texture(target);
    pass.colorAttachments[0].loadAction = MTLLoadActionClear;
    pass.colorAttachments[0].storeAction = MTLStoreActionStore;
    RenderPassTask task = beginRenderPass(context.currentCommandBuffer, pass, context.frameMetrics.get());
    {
        struct Bindings {
            id<MTLRenderPipelineState> pipeline;
            id<MTLBuffer> vertices;
            NSUInteger vertexCount;
            lightmorph::shader::MeshUniforms uniforms;
            id<MTLTexture> source;
            id<MTLSamplerState> sampler;
            MTLScissorRect scissor;
            MTLViewport viewport;
        };
        auto bindings = std::make_shared<Bindings>();
        bindings->pipeline = pipeline;
        bindings->vertices = vertexBuffer;
        bindings->vertexCount = vertices.size();
        bindings->uniforms = uniforms;
        bindings->source = lightmorph::metal::texture(source.surface);
        bindings->sampler = shaderResources_->sampler(draw.minificationFilter, draw.magnificationFilter, false);
        bindings->scissor = {(NSUInteger)draw.scissor[0], (NSUInteger)draw.scissor[1],
            (NSUInteger)(draw.scissor[2] - draw.scissor[0]), (NSUInteger)(draw.scissor[3] - draw.scissor[1])};
        // The clip space covers the draw's pixels, not the pool's padding.
        bindings->viewport = {0, 0, draw.drawableSize[0], draw.drawableSize[1], 0, 1};
        task.draw({bindings->source}, [bindings](id<MTLRenderCommandEncoder> encoder, const TaskPlacement &) {
            const Bindings &bound = *bindings;
            [encoder setRenderPipelineState:bound.pipeline];
            [encoder setViewport:bound.viewport];
            [encoder setScissorRect:bound.scissor];
            [encoder setVertexBuffer:bound.vertices offset:0 atIndex:0];
            [encoder setVertexBytes:&bound.uniforms length:sizeof(bound.uniforms) atIndex:1];
            [encoder setFragmentBytes:&bound.uniforms length:sizeof(bound.uniforms) atIndex:0];
            [encoder setFragmentTexture:bound.source atIndex:0];
            if (bound.sampler) {
                [encoder setFragmentSamplerState:bound.sampler atIndex:0];
            }
            [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:bound.vertexCount];
        });
    }
    recordDraw(context.frameMetrics.get(), pipeline, 1, draw.pixels);
    task.end();
}

// MARK: - Draw

/// Draws `contents` into `texture` in runs separated by barriers. `capture` (nullable) is where a
/// barrier's group captures from; `translation` shifts every drawn frame (a raster texture that
/// keeps a margin around the list's space).
// A cover writes an opaque color to every pixel whose center its frame contains; a barrier is
// observed or executed in place, so neither it nor anything before it is hidden across it.

id<MTLRenderPipelineState> LayerRenderer::cornerMaskPipeline(MTLPixelFormat pixelFormat, CornerMaskRestore restore) {
    NSString *fragment = restore == CornerMaskRestore::Texture      ? shaderFunction::cornerMaskTextureFragment
                         : restore == CornerMaskRestore::Attachment ? shaderFunction::cornerMaskAttachmentFragment
                         : restore == CornerMaskRestore::Copy       ? shaderFunction::cornerMaskCopyFragment
                         : restore == CornerMaskRestore::Multiply   ? shaderFunction::cornerMaskMultiplyFragment
                                                                    : shaderFunction::cornerMaskAddFragment;
    const std::string key = std::string(fragment.UTF8String) + "/" + std::to_string(pixelFormat);
    if (id<MTLRenderPipelineState> cached = shaderResources_->cachedRenderPipeline(key)) {
        return cached;
    }
    MTLRenderPipelineDescriptor *descriptor = [[MTLRenderPipelineDescriptor alloc] init];
    descriptor.vertexFunction = shaderResources_->function(shaderFunction::cornerMaskVertex);
    descriptor.fragmentFunction = shaderResources_->function(fragment);
    auto *attachment = descriptor.colorAttachments[0];
    attachment.pixelFormat = pixelFormat;
    if (restore == CornerMaskRestore::Attachment || restore == CornerMaskRestore::Copy) {
        // The saved copy is the pass's auxiliary attachment: the copy writes only it, the
        // restoration only the destination.
        const MTLPixelFormat auxiliary = auxiliaryAttachmentFormat(device_);
        if (auxiliary == MTLPixelFormatInvalid) {
            return nil;
        }
        descriptor.colorAttachments[1].pixelFormat = auxiliary;
        const bool copies = restore == CornerMaskRestore::Copy;
        descriptor.colorAttachments[1].writeMask = copies ? MTLColorWriteMaskAll : MTLColorWriteMaskNone;
        attachment.writeMask = copies ? MTLColorWriteMaskNone : MTLColorWriteMaskAll;
    } else if (restore != CornerMaskRestore::Texture) {
        attachment.blendingEnabled = YES;
        attachment.rgbBlendOperation = MTLBlendOperationAdd;
        attachment.alphaBlendOperation = MTLBlendOperationAdd;
        const bool multiplies = restore == CornerMaskRestore::Multiply;
        attachment.sourceRGBBlendFactor = multiplies ? MTLBlendFactorZero : MTLBlendFactorOne;
        attachment.sourceAlphaBlendFactor = multiplies ? MTLBlendFactorZero : MTLBlendFactorOne;
        attachment.destinationRGBBlendFactor = multiplies ? MTLBlendFactorSourceAlpha : MTLBlendFactorOne;
        attachment.destinationAlphaBlendFactor = multiplies ? MTLBlendFactorSourceAlpha : MTLBlendFactorOne;
    }
    return shaderResources_->renderPipeline(key, descriptor);
}

namespace {

/// The shader uniforms of a shadow draw (`shader::LayerShadowUniforms`).
lightmorph::shader::LayerShadowUniforms shadowUniforms(const lightmorph::rendering::ShadowDraw &draw) {
    lightmorph::shader::LayerShadowUniforms uniforms{};
    uniforms.color = simd_make_float4(draw.color[0], draw.color[1], draw.color[2], draw.color[3]);
    std::memcpy(uniforms.coefficients, draw.coefficients.data(), sizeof(uniforms.coefficients));
    uniforms.sourceRect = simd_make_float4(draw.sourceRect[0], draw.sourceRect[1], draw.sourceRect[2], draw.sourceRect[3]);
    uniforms.kind = static_cast<uint32_t>(draw.kind);
    uniforms.inverted = draw.inverted;
    uniforms.punchout = draw.punchout;
    uniforms.sourceKind = static_cast<uint32_t>(draw.sourceKind);
    std::memcpy(&uniforms.sourceParameters, draw.sourceParameters.data(), sizeof(uniforms.sourceParameters));
    return uniforms;
}

} // namespace

const LayerRenderer::EncodedShadowMesh *LayerRenderer::encodedShadowMesh(
    const lightmorph::rendering::ShadowDraw &draw,
    lightmorph::FrameMetrics *metrics
) {
    if (draw.encodedMesh) {
        return static_cast<const EncodedShadowMesh *>(draw.encodedMesh.get());
    }
    auto mesh = std::make_shared<EncodedShadowMesh>();
    mesh->vertices = [device_ newBufferWithBytes:draw.vertices.data()
        length:draw.vertices.size() * sizeof(lightmorph::rendering::ShadowVertex) options:MTLResourceStorageModeShared];
    mesh->indices = [device_ newBufferWithBytes:draw.indices.data()
        length:draw.indices.size() * sizeof(uint16_t) options:MTLResourceStorageModeShared];
    if (!mesh->vertices || !mesh->indices) {
        frameBuilder_.shadowDiagnostics().report(DiagnosticLevel::Error, "PathShadow", "shadow mesh allocation failed");
        return nullptr;
    }
    countBufferAllocation(metrics);
    countBufferAllocation(metrics);
    draw.encodedMesh = mesh;
    return mesh.get();
}

/// Prepares the native draw of a composite run (`rendering::CompositeRun`) from the run
/// alone: each batch's pipeline, texture and sampler from its key, the instance data packed from its
/// entries in the run's placement, and the clip data; `inputs` receives the textures the draw reads.
/// Called when the run is recorded, so frame metrics and draw records follow the recording order.
RenderTaskDraw LayerRenderer::prepareCompositeRun(
    const lightmorph::rendering::CompositeRun &compositeRun,
    std::span<const lightmorph::rendering::CompositeBatch> batches,
    MTLPixelFormat pixelFormat,
    id<MTLRenderPipelineState> pipelineState,
    const std::shared_ptr<RenderContext> &context,
    bool hasTask,
    TaskInputs &inputs
) {
    const NSUInteger targetWidth = compositeRun.scissorWidth;
    const NSUInteger targetHeight = compositeRun.scissorHeight;
    const CGPoint translation = CGPointMake(compositeRun.translation.x, compositeRun.translation.y);
    const CGFloat renderScale = compositeRun.renderScale;
    const lightmorph::Size targetPixelSize = compositeRun.targetPixelSize;
    const simd_double2 surfaceOrigin = simd_make_double2(compositeRun.surfaceOriginX, compositeRun.surfaceOriginY);
    // The frame in clip space (left, top, right, bottom) against the target's pixel extent.
    const auto positionRect = [&](CGRect frame) {
        const auto clip = lightmorph::rendering::clipSpaceRect(rect(frame), renderScale, targetPixelSize);
        return simd_make_float4((float)clip.left, (float)clip.top, (float)clip.right, (float)clip.bottom);
    };

    // The run's draw, encoded with the pass: one instance buffer in batch order, each batch one
    // instanced draw from its first instance.
    struct BatchDraw {
        id<MTLRenderPipelineState> pipeline;
        id<MTLTexture> texture;
        bool bindsTexture;
        id<MTLSamplerState> sampler;
        simd_float2 sdfInputSize;
        std::shared_ptr<const SDFEffectDraws> sdfEffect;
        std::shared_ptr<const lightmorph::rendering::ShadowDraw> shadow;
        /// The shadow draw's uniforms, its punchout input and its mesh's buffers.
        lightmorph::shader::LayerShadowUniforms shadowUniforms;
        id<MTLTexture> shadowSource;
        id<MTLBuffer> meshVertices;
        id<MTLBuffer> meshIndices;
        size_t sdfOperation = 0;
        /// The batch's color-matrix draw, bound as fragment buffer 1.
        std::optional<lightmorph::shader::ColorMatrixDrawUniforms> colorMatrix;
        /// The batch's gradient fill, bound as fragment buffer 1, and the noise tile it dithers with.
        std::optional<lightmorph::shader::GradientDrawUniforms> gradient;
        id<MTLTexture> gradientNoise;
        /// The batch's mask, bound as fragment buffer 1 and texture 1.
        std::optional<lightmorph::shader::LayerMaskUniforms> mask;
        id<MTLTexture> maskTexture;
        NSString *label;
        NSUInteger instanceCount;
        NSUInteger firstInstance;
        MTLScissorRect meshScissor;
        simd_float4 meshTransform;
    };
    struct RunDraw {
        MTLScissorRect scissor;
        id<MTLRenderPipelineState> pipeline;
        id<MTLBuffer> quad;
        std::vector<lightmorph::shader::InstanceData> instances;
        id<MTLBuffer> instanceBuffer;
        RoundedClipBinding clips;
        std::vector<BatchDraw> batches;
    };
    auto run = std::make_shared<RunDraw>();
    // Pointwise filters set a local scissor. Ordinary quads supply their own
    // clipped geometry and restore this draw list's raster support when sharing a pass.
    run->scissor = MTLScissorRect{0, 0, targetWidth, targetHeight};
    run->pipeline = pipelineState;
    run->quad = quadVertexBuffer_;

    std::vector<lightmorph::shader::InstanceData> &instances = run->instances;
    std::vector<lightmorph::shader::RoundedClipData> clips;
    bool declaresTransparent = false;
    for (const auto &batch : batches) {
        for (const auto &item : batch.items) {
            const auto &content = item.content;
            const CGRect atlasRect = rect(content->atlasRect);
            const CGRect sampleRect = rect(content->sampleRect);
            const CGRect frame = CGRectOffset(rect(content->frame), translation.x, translation.y);
            lightmorph::shader::InstanceData instanceData = {};
            if (content->solidColor) {
                const auto &color = *content->solidColor;
                instanceData.atlasRect = simd_make_float4((float)color[0], (float)color[1], (float)color[2], (float)color[3]);
            } else if (content->shadowDraw) {
                // Shadow meshes retain signed and constant analytic UV spans.
                // CGRect min/max would reverse the decreasing Gaussian quadrants.
                instanceData.atlasRect = simd_make_float4(atlasRect.origin.x, atlasRect.origin.y,
                    atlasRect.origin.x + atlasRect.size.width, atlasRect.origin.y + atlasRect.size.height);
                instanceData.sampleRect = simd_make_float4(0, 0, 1, 1);
            } else {
                instanceData.atlasRect = simd_make_float4((float)CGRectGetMinX(atlasRect), (float)CGRectGetMinY(atlasRect),
                    (float)CGRectGetMaxX(atlasRect), (float)CGRectGetMaxY(atlasRect));
                instanceData.sampleRect = simd_make_float4((float)CGRectGetMinX(sampleRect), (float)CGRectGetMinY(sampleRect),
                    (float)CGRectGetMaxX(sampleRect), (float)CGRectGetMaxY(sampleRect));
            }
            instanceData.positionRect = positionRect(frame);
            const auto &piece = item.instance.piece;
            instanceData.pieceRect = simd_make_float4((float)piece[0], (float)piece[1], (float)piece[2], (float)piece[3]);
            // The whole quad in target pixels, as the rasterizer places it.
            const double pixelMinX = CGRectGetMinX(frame) * renderScale;
            const double pixelMinY = CGRectGetMinY(frame) * renderScale;
            const double pixelWidth = frame.size.width * renderScale;
            const double pixelHeight = frame.size.height * renderScale;
            // On a group surface the fragment's position is the destination's less the surface's
            // origin, an integer; so is the quad's corner, shifted after rounding to float, which
            // keeps their difference exactly the destination's.
            instanceData.pixelMap = simd_make_float4((float)pixelMinX - (float)surfaceOrigin.x, (float)pixelMinY - (float)surfaceOrigin.y,
                pixelWidth != 0 ? (float)(1.0 / pixelWidth) : 0.0f, pixelHeight != 0 ? (float)(1.0 / pixelHeight) : 0.0f);
            instanceData.edgeCoverage = edgeCoverage(*content);
            instanceData.localSize = simd_make_float2(content->frame.size.width, content->frame.size.height);
            instanceData.opacity = (float)content->opacity;
            instanceData.tint = simd_make_float4(content->tint[0], content->tint[1], content->tint[2], 1);
            const auto data = roundedClipData(*content, item.instance.clips);
            instanceData.clipOffset = static_cast<uint32_t>(clips.size());
            instanceData.clipCount = static_cast<uint32_t>(data.size());
            clips.insert(clips.end(), data.begin(), data.end());
            instances.push_back(instanceData);
            if (context->frameMetrics) {
                context->frameMetrics->compositeOmittedClips += content->roundedClips.size() - data.size();
            }
        }
    }
    if (context->frameMetrics) {
        context->frameMetrics->compositeSplitEntries += compositeRun.splitEntries;
        context->frameMetrics->solidFillEntries += compositeRun.solidEntries;
    }
    if (!instances.empty()) {
        const size_t instanceBytes = sizeof(lightmorph::shader::InstanceData) * instances.size();
        if (instanceBytes > 4096) {
            countBufferAllocation(context->frameMetrics.get());
            run->instanceBuffer = [device_ newBufferWithBytes:instances.data()
                                                       length:instanceBytes
                                                      options:MTLResourceStorageModeShared];
        }
        run->clips = roundedClipBinding(device_, std::move(clips), context->frameMetrics.get());
        NSUInteger firstInstance = 0;
        run->batches.reserve(batches.size());
        for (const auto &batch : batches) {
            BatchDraw draw{};
            id<MTLRenderPipelineState> batchPipeline = nil;
            batchPipeline = batch.key.opaque
                ? opaquePipelineForPixelFormat(pixelFormat, batch.key.solid)
                : pipelineStateForPixelFormat(pixelFormat, batch.key.compositingMode, batch.key.variant,
                      batch.key.solid);
            // A solid fill samples nothing; the bound texture only satisfies the argument table.
            draw.texture =
                batch.key.solid || !batch.key.texture ? transparentTexture_ : lightmorph::metal::texture(batch.items.front().content->surface);
            draw.bindsTexture = true;
            draw.sampler = shaderResources_->sampler(batch.key.minificationFilter, batch.key.magnificationFilter, batch.key.mipmapped);
            draw.pipeline = batchPipeline;
            if (batch.key.shadowDraw) {
                draw.shadow = batch.key.shadowDraw;
                const auto &shadow = *draw.shadow;
                const bool mesh = shadow.drawsMesh();
                draw.shadowUniforms = shadowUniforms(shadow);
                draw.shadowSource = lightmorph::metal::texture(shadow.source);
                if (mesh) {
                    const auto *encoded = encodedShadowMesh(shadow, context->frameMetrics.get());
                    draw.meshVertices = encoded ? encoded->vertices : nil;
                    draw.meshIndices = encoded ? encoded->indices : nil;
                }
                const auto fragment = mesh ? shaderFunction::layerShadowMeshCompositeFragment
                                           : shaderFunction::layerShadowCompositeFragment;
                if (mesh) {
                    const auto &entry = *batch.items.front().content;
                    const auto &frame = entry.frame;
                    const auto &atlas = entry.atlasRect;
                    const auto &original = draw.shadow->meshFrame;
                    const double sx = frame.size.width / atlas.size.width / original.size.width;
                    const double sy = frame.size.height / atlas.size.height / original.size.height;
                    const double tx = frame.origin.x - atlas.origin.x * original.size.width * sx - original.origin.x * sx + translation.x;
                    const double ty = frame.origin.y - atlas.origin.y * original.size.height * sy - original.origin.y * sy + translation.y;
                    draw.meshTransform = simd_make_float4(2 * sx * renderScale / targetPixelSize.width,
                        -2 * sy * renderScale / targetPixelSize.height,
                        2 * tx * renderScale / targetPixelSize.width - 1,
                        1 - 2 * ty * renderScale / targetPixelSize.height);
                    const double left = std::max(0.0, std::floor((frame.origin.x + translation.x) * renderScale - surfaceOrigin.x));
                    const double top = std::max(0.0, std::floor((frame.origin.y + translation.y) * renderScale - surfaceOrigin.y));
                    const double right = std::min<double>(targetWidth, std::ceil((frame.origin.x + frame.size.width + translation.x) * renderScale - surfaceOrigin.x));
                    const double bottom = std::min<double>(targetHeight, std::ceil((frame.origin.y + frame.size.height + translation.y) * renderScale - surfaceOrigin.y));
                    draw.meshScissor = {(NSUInteger)left, (NSUInteger)top, (NSUInteger)std::max(0.0, right-left), (NSUInteger)std::max(0.0, bottom-top)};
                }
                const std::string key = std::string(fragment.UTF8String) + ":" +
                    std::to_string(pixelFormat) + ":" + std::to_string((int)batch.key.compositingMode);
                draw.pipeline = shaderResources_->cachedRenderPipeline(key);
                if (!draw.pipeline) {
                    auto descriptor = compositePipelineDescriptor(
                        shaderResources_->function(mesh ? shaderFunction::layerShadowMeshVertex : shaderFunction::compositeVertex),
                        shaderResources_->function(fragment), pixelFormat, batch.key.compositingMode);
                    draw.pipeline = shaderResources_->renderPipeline(key, descriptor);
                }
                batchPipeline = draw.pipeline;
                if (draw.shadowSource) {
                    inputs.append(draw.shadowSource);
                }
            }
            if (const auto &matrix = batch.key.colorMatrixDraw) {
                NSString *fragment = shaderResources_->usesHalfPrecisionShaders()
                    ? shaderFunction::compositeColorMatrixHalfFragment
                    : shaderFunction::compositeColorMatrixFragment;
                const std::string key = std::string(fragment.UTF8String) + ":" +
                    std::to_string(pixelFormat) + ":" + std::to_string((int)batch.key.compositingMode);
                draw.pipeline = shaderResources_->cachedRenderPipeline(key);
                if (!draw.pipeline) {
                    auto descriptor = compositePipelineDescriptor(shaderResources_->function(shaderFunction::compositeVertex),
                        shaderResources_->function(fragment), pixelFormat, batch.key.compositingMode);
                    draw.pipeline = shaderResources_->renderPipeline(key, descriptor);
                }
                batchPipeline = draw.pipeline;
                lightmorph::shader::ColorMatrixDrawUniforms uniforms = {};
                for (size_t column = 0; column < 5; ++column) {
                    const auto &values = matrix->columns[column];
                    uniforms.columns[column] = simd_make_float4(values[0], values[1], values[2], values[3]);
                }
                uniforms.operation = static_cast<uint32_t>(matrix->operation);
                draw.colorMatrix = uniforms;
            }
            if (const auto &gradient = batch.key.gradientDraw) {
                // A gradient layer's fill: the colour map is the
                // entry's surface, sampled through the fill's coordinate function.
                NSString *fragment = shaderFunction::compositeGradientFragment;
                const std::string key = std::string(fragment.UTF8String) + ":" +
                    std::to_string(pixelFormat) + ":" + std::to_string((int)batch.key.compositingMode);
                draw.pipeline = shaderResources_->cachedRenderPipeline(key);
                if (!draw.pipeline) {
                    auto descriptor = compositePipelineDescriptor(shaderResources_->function(shaderFunction::compositeVertex),
                        shaderResources_->function(fragment), pixelFormat, batch.key.compositingMode);
                    draw.pipeline = shaderResources_->renderPipeline(key, descriptor);
                }
                batchPipeline = draw.pipeline;
                lightmorph::shader::GradientDrawUniforms uniforms = {};
                const auto &coordinates = gradient->coordinates;
                uniforms.coordinates = simd_make_float4(coordinates[0], coordinates[1], coordinates[2], coordinates[3]);
                uniforms.function = static_cast<uint32_t>(gradient->function);
                // Dither noise scale: amplitude times destination precision step.
                const float step = lightmorph::rendering::gradientNoiseStep(lightmorph::metal::corePixelFormat(pixelFormat));
                uniforms.noiseScale = gradient->noiseAmplitude * step;
                draw.gradient = uniforms;
                draw.gradientNoise = gradientNoiseTexture();
                if (draw.gradientNoise) {
                    inputs.append(draw.gradientNoise);
                } else {
                    // Without its noise tile the fill is drawn without the dither.
                    draw.gradient->noiseScale = 0;
                }
            }
            if (const auto &mask = batch.key.maskDraw) {
                // A masked layer's entry: the general composite times the mask (`LayerMaskDraw`).
                NSString *fragment = shaderFunction::compositeMaskedFragment;
                const std::string key = std::string(fragment.UTF8String) + ":" +
                    std::to_string(pixelFormat) + ":" + std::to_string((int)batch.key.compositingMode);
                draw.pipeline = shaderResources_->cachedRenderPipeline(key);
                if (!draw.pipeline) {
                    auto descriptor = compositePipelineDescriptor(shaderResources_->function(shaderFunction::compositeVertex),
                        shaderResources_->function(fragment), pixelFormat, batch.key.compositingMode);
                    draw.pipeline = shaderResources_->renderPipeline(key, descriptor);
                }
                batchPipeline = draw.pipeline;
                lightmorph::shader::LayerMaskUniforms uniforms = {};
                const auto &transform = mask->transform;
                uniforms.transform = simd_make_float4((float)transform[0], (float)transform[1], (float)transform[2], (float)transform[3]);
                const auto &rect = mask->sampleRect;
                uniforms.sampleRect = simd_make_float4((float)rect.origin.x, (float)rect.origin.y,
                    (float)(rect.origin.x + rect.size.width), (float)(rect.origin.y + rect.size.height));
                uniforms.inverts = mask->inverts ? 1 : 0;
                draw.mask = uniforms;
                draw.maskTexture = lightmorph::metal::texture(mask->surface);
                if (draw.maskTexture) {
                    inputs.append(draw.maskTexture);
                }
            }
            // The transparent texture solid draws bind is declared once per run.
            if (draw.texture != transparentTexture_) {
                inputs.append(draw.texture);
            } else if (!declaresTransparent) {
                inputs.append(draw.texture);
                declaresTransparent = true;
            }
            if (labelsEncoders()) {
                draw.label = compositeBatchLabel(batch.items);
            }
            draw.instanceCount = (NSUInteger)batch.items.size();
            draw.firstInstance = firstInstance;
            if (batch.key.sdfEffectDraw) {
                const auto &effect = *batch.items.front()->sdfEffect;
                draw.sdfEffect = sdfEffectDrawsOf(batch.key);
                draw.sdfInputSize =
                    simd_make_float2(effect.inputPixelSize.width, effect.inputPixelSize.height);
                draw.sampler =
                    shaderResources_->sampler(ContentFilter::Nearest, ContentFilter::Nearest, false);
                for (const auto &operation : draw.sdfEffect->draws) {
                    NSString *fragment = [operation.fragment stringByAppendingString:@"Composite"];
                    const std::string key = std::string(fragment.UTF8String) + ":" +
                                            std::to_string(pixelFormat) + ":" +
                                            std::to_string((int)batch.key.compositingMode);
                    draw.pipeline = shaderResources_->cachedRenderPipeline(key);
                    if (!draw.pipeline) {
                        auto descriptor = compositePipelineDescriptor(
                            shaderResources_->function(shaderFunction::compositeVertex),
                            shaderResources_->function(fragment),
                            pixelFormat,
                            batch.key.compositingMode
                        );
                        draw.pipeline = shaderResources_->renderPipeline(key, descriptor);
                    }
                    draw.sdfOperation = &operation - draw.sdfEffect->draws.data();
                    if (draw.pipeline) {
                        run->batches.push_back(draw);
                        if (auto *record = beginDrawRecord(context->frameMetrics.get(), draw.pipeline)) {
                            recordCompositeBatch(
                                *context->frameMetrics,
                                *record,
                                batch.items,
                                translation,
                                renderScale,
                                targetPixelSize
                            );
                        }
                    }
                }
                if (context->frameMetrics) {
                    context->frameMetrics->sdfEffectDraws += draw.sdfEffect->draws.size();
                }
            } else {
                run->batches.push_back(std::move(draw));
            }
            if (hasTask && context->frameMetrics) {
                auto &metrics = *context->frameMetrics;
                const size_t operations =
                    batch.key.sdfEffectDraw ? draw.sdfEffect->draws.size() : 1;
                metrics.compositeDrawCalls += operations;
                metrics.compositeInstances += operations * batch.items.size();
                // The pixels the batch's pieces cover in the target.
                double pixels = 0;
                for (const auto &item : batch.items) {
                    const auto &piece = item.instance.piece;
                    pixels += std::fabs(item->frame.size.width * (piece[2] - piece[0]) * renderScale) *
                        std::fabs(item->frame.size.height * (piece[3] - piece[1]) * renderScale);
                }
                (batch.key.opaque ? metrics.opaqueInstances : metrics.blendedInstances) +=
                    operations * batch.items.size();
                (batch.key.opaque ? metrics.opaqueShadedPixels : metrics.blendedShadedPixels) +=
                    static_cast<uint64_t>(std::llround(pixels)) * operations;
            }
            if (auto *draw = batch.key.sdfEffectDraw
                                 ? nullptr
                                 : beginDrawRecord(context->frameMetrics.get(), batchPipeline)) {
                recordCompositeBatch(*context->frameMetrics, *draw, batch.items, translation, renderScale, targetPixelSize);
            }
            firstInstance += batch.items.size();
        }
    }
    return [run](id<MTLRenderCommandEncoder> encoder, const TaskPlacement &) {
        const RunDraw &bound = *run;
        [encoder setScissorRect:bound.scissor];
        [encoder setRenderPipelineState:bound.pipeline];
        [encoder setVertexBuffer:bound.quad offset:0 atIndex:0];
        if (bound.instances.empty()) {
            return;
        }
        if (bound.instanceBuffer) {
            [encoder setVertexBuffer:bound.instanceBuffer offset:0 atIndex:1];
        } else {
            [encoder setVertexBytes:bound.instances.data() length:sizeof(lightmorph::shader::InstanceData) * bound.instances.size() atIndex:1];
        }
        bindRoundedClips(encoder, bound.clips, 0);
        for (const BatchDraw &draw : bound.batches) {
            [encoder setRenderPipelineState:draw.pipeline];
            if (draw.bindsTexture) {
                [encoder setFragmentTexture:draw.texture atIndex:0];
            }
            if (draw.sampler) {
                [encoder setFragmentSamplerState:draw.sampler atIndex:0];
            }
            if (draw.colorMatrix) {
                [encoder setFragmentBytes:&*draw.colorMatrix length:sizeof(*draw.colorMatrix) atIndex:1];
            }
            if (draw.gradient) {
                [encoder setFragmentBytes:&*draw.gradient length:sizeof(*draw.gradient) atIndex:1];
                [encoder setFragmentTexture:draw.gradientNoise ?: draw.texture atIndex:1];
            }
            if (draw.mask) {
                [encoder setFragmentBytes:&*draw.mask length:sizeof(*draw.mask) atIndex:1];
                [encoder setFragmentTexture:draw.maskTexture ?: draw.texture atIndex:1];
            }
            if (draw.shadow) {
                [encoder setFragmentBytes:&draw.shadowUniforms length:sizeof(draw.shadowUniforms) atIndex:1];
                [encoder setFragmentTexture:draw.shadowSource ?: draw.texture atIndex:1];
            } else if (draw.sdfEffect) {
                [encoder setFragmentBytes:&draw.sdfInputSize length:sizeof(draw.sdfInputSize) atIndex:2];
                const auto &uniforms = draw.sdfEffect->draws[draw.sdfOperation].uniforms;
                [encoder setFragmentBytes:uniforms.data() length:uniforms.size() atIndex:1];
            }
            if (draw.label) {
                [encoder pushDebugGroup:draw.label];
            }
            if (draw.shadow && draw.shadow->drawsMesh()) {
                if (!draw.meshVertices || !draw.meshIndices) {
                    // The mesh's buffers could not be allocated (reported once): nothing is drawn.
                    if (draw.label) {
                        [encoder popDebugGroup];
                    }
                    continue;
                }
                [encoder setVertexBuffer:draw.meshVertices offset:0 atIndex:0];
                [encoder setVertexBytes:&draw.meshTransform length:sizeof(draw.meshTransform) atIndex:2];
                const NSUInteger left = std::max(bound.scissor.x, draw.meshScissor.x);
                const NSUInteger top = std::max(bound.scissor.y, draw.meshScissor.y);
                const NSUInteger right = std::min(bound.scissor.x + bound.scissor.width,
                    draw.meshScissor.x + draw.meshScissor.width);
                const NSUInteger bottom = std::min(bound.scissor.y + bound.scissor.height,
                    draw.meshScissor.y + draw.meshScissor.height);
                [encoder setScissorRect:MTLScissorRect{left, top, right > left ? right-left : 0,
                    bottom > top ? bottom-top : 0}];
                [encoder drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:draw.shadow->indices.size()
                    indexType:MTLIndexTypeUInt16 indexBuffer:draw.meshIndices indexBufferOffset:0
                    instanceCount:draw.instanceCount baseVertex:0 baseInstance:draw.firstInstance];
                [encoder setVertexBuffer:bound.quad offset:0 atIndex:0];
                [encoder setScissorRect:bound.scissor];
            } else {
                [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip
                            vertexStart:0
                            vertexCount:4
                          instanceCount:draw.instanceCount
                           baseInstance:draw.firstInstance];
            }
            if (draw.label) {
                [encoder popDebugGroup];
            }
        }
    };
}

void LayerRenderer::drawContents(
    const std::vector<std::shared_ptr<lightmorph::metal::RenderContent>> &contents,
    const lightmorph::rendering::SurfaceRef &target,
    const CaptureTarget *capture,
    CGPoint translation,
    std::shared_ptr<RenderContext> context,
    bool capturesPreviousContents,
    bool loadsTarget,
    std::vector<std::shared_ptr<lightmorph::metal::RenderContent>> *keptPassReleases
) {
    // The list's policy is Core's (`FrameBuilder::drawList`); this backend executes it.
    DrawListExecution execution(*this, lightmorph::metal::texture(target), std::move(context));
    lightmorph::rendering::DrawListRequest request;
    request.contents = &contents;
    request.target = target;
    request.capture = capture;
    request.translation = lightmorph::Point{translation.x, translation.y};
    request.capturesPreviousContents = capturesPreviousContents;
    request.loadsTarget = loadsTarget;
    request.keptPassReleases = keptPassReleases;
    frameBuilder_.drawList(request, execution);
}

// MARK: - Frame execution

// Backend execution of the frame phases built by Core (`rendering::FrameBuildBackend`).

double LayerRenderer::FrameExecution::clock() {
    return renderer_.recordFrameMetrics_ ? CACurrentMediaTime() : 0;
}

double LayerRenderer::FrameExecution::currentTime() {
    return CACurrentMediaTime();
}

bool LayerRenderer::FrameExecution::isSampleable(const lightmorph::rendering::SurfaceRef &surface) {
    return textureIsSampleable(lightmorph::metal::texture(surface));
}

lightmorph::rendering::SurfaceRef LayerRenderer::FrameExecution::frameTarget() {
    const PassAttributionScope attribution(RenderPassReason::final, renderer_.renderLayer().get());
    id<MTLTexture> frameTexture = renderer_.frameTargetForDrawable(drawable_, *context_);
    return frameTexture ? renderer_.surfaces_->surface(frameTexture) : nullptr;
}

// A pooled target covering the damage draw's placed region, in the frame target's format.
lightmorph::rendering::SurfaceRef LayerRenderer::FrameExecution::acquireFrameSurface(size_t width, size_t height) {
    id<MTLTexture> frame = renderer_.frameTarget_;
    if (!frame || width == 0 || height == 0) {
        return nullptr;
    }
    id<MTLTexture> damage = context_->acquireTemporaryTexture(
        static_cast<NSUInteger>(width),
        static_cast<NSUInteger>(height),
        frame.pixelFormat,
        MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead
    );
    return damage ? renderer_.surfaces_->surface(damage) : nullptr;
}

void LayerRenderer::FrameExecution::releaseFrameSurface(const lightmorph::rendering::SurfaceRef &surface) {
    if (surface) {
        context_->releaseTemporaryTexture(lightmorph::metal::texture(surface));
    }
}

void LayerRenderer::FrameExecution::copyFrameRegion(
    const lightmorph::rendering::SurfaceRef &from,
    std::array<int32_t, 2> sourceOrigin,
    const lightmorph::rendering::SurfaceRef &to,
    lightmorph::rendering::PixelBounds region
) {
    const PassAttributionScope attribution(RenderPassReason::copy, renderer_.renderLayer().get());
    const MTLOrigin srcOrigin = MTLOriginMake(static_cast<NSUInteger>(sourceOrigin[0]), static_cast<NSUInteger>(sourceOrigin[1]), 0);
    const MTLOrigin dstOrigin = MTLOriginMake(static_cast<NSUInteger>(region.x), static_cast<NSUInteger>(region.y), 0);
    const MTLSize size = MTLSizeMake(static_cast<NSUInteger>(region.width), static_cast<NSUInteger>(region.height), 1);
    encodeCopyPass(context_->currentCommandBuffer, context_->frameMetrics.get(), lightmorph::metal::texture(from), srcOrigin, size,
        lightmorph::metal::texture(to), dstOrigin);
    countBlitCopy(context_->frameMetrics.get(), size);
}

void LayerRenderer::FrameExecution::drawRootList(
    const lightmorph::rendering::ContentList &contents,
    const lightmorph::rendering::SurfaceRef &target,
    const CaptureTarget *capture
) {
    const PassAttributionScope attribution(RenderPassReason::final, renderer_.renderLayer().get());
    std::shared_ptr<RenderContext> drawContext = context_;
    if (capture && capture->groupSurface && capture->surface && target &&
        capture->surface->backendObject() == target->backendObject()) {
        drawContext = std::make_shared<RenderContext>(*context_);
        drawContext->currentRenderTask = {};
        drawContext->groupSurface = target;
        drawContext->groupSurfaceOrigin = {capture->surfaceRect.minX, capture->surfaceRect.minY};
        drawContext->groupSurfaceDestinationSize = {
            static_cast<int32_t>(capture->pixelSize.width),
            static_cast<int32_t>(capture->pixelSize.height),
        };
    }
    renderer_.drawContents(contents, target, capture, CGPointZero, drawContext);
}

LayerRenderer::FrameExecution::FrameExecution(LayerRenderer &renderer, std::shared_ptr<RenderContext> context, id<MTLTexture> drawable)
    : renderer_(renderer), context_(std::move(context)), drawable_(drawable) {
    renderer_.contentExecution_.setFrameContext(context_);
}

LayerRenderer::FrameExecution::~FrameExecution() {
    renderer_.contentExecution_.setFrameContext(nullptr);
}

double LayerRenderer::FrameExecution::takeUpdateTime() {
    return renderer_.takeUpdateTime(CACurrentMediaTime());
}

void LayerRenderer::FrameExecution::verifyScene() {
    if (lightmorph::rendering::sceneVerificationEnabled()) {
        renderer_.verifySceneAgainstFullWalk(renderer_.renderLayer(), context_->renderScale, context_->frameMetrics.get(), renderer_.contentExecution_);
    }
}

void LayerRenderer::FrameExecution::sceneDidUpdate() {
}

// MARK: - Content execution

// The contents' facts and execution Core's content storage reads (`rendering::ContentBackend`, step
// 4.5), in the order Core calls them.

lightmorph::Size LayerRenderer::ContentExecution::preparedSize(const lightmorph::rendering::ContentHandle &content, double scale) {
    const CGSize size = rasterizer(content).preparedSize(scale);
    return {size.width, size.height};
}

lightmorph::Size LayerRenderer::ContentExecution::preparedRasterSize(const lightmorph::rendering::ContentHandle &content, double scale) {
    const CGSize size = rasterizer(content).preparedRasterSize(scale);
    return {size.width, size.height};
}

std::optional<lightmorph::Color> LayerRenderer::ContentExecution::prepareSolidFill(const lightmorph::rendering::ContentHandle &content) {
    return rasterizer(content).prepareSolidFill();
}

bool LayerRenderer::ContentExecution::isImageContent(const lightmorph::rendering::ContentHandle &content) {
    return rasterizer(content).isImageContent();
}

bool LayerRenderer::ContentExecution::requiresHighPrecisionTexture(const lightmorph::rendering::ContentHandle &content) {
    return rasterizer(content).requiresHighPrecisionTexture();
}

bool LayerRenderer::ContentExecution::rendersRegions(const lightmorph::rendering::ContentHandle &content) {
    return rasterizer(content).rendersRegions();
}

lightmorph::RenderState LayerRenderer::ContentExecution::preparationState(const lightmorph::rendering::ContentHandle &content) {
    return rasterizer(content).preparationState();
}

bool LayerRenderer::ContentExecution::rendersOpaque(const lightmorph::rendering::ContentHandle &content) {
    return rasterizer(content).rendersOpaque();
}

bool LayerRenderer::ContentExecution::takesVideoFrame(const lightmorph::rendering::ContentHandle &content) {
    return rasterizer(content).takesVideoFrame(renderer_.device_);
}

lightmorph::rendering::SurfaceRef LayerRenderer::ContentExecution::drawVideoFrame(
    const lightmorph::rendering::ContentHandle &content,
    uint32_t &width,
    uint32_t &height
) {
    if (!context_) {
        return nullptr;
    }
    const PassAttributionScope attribution(RenderPassReason::content);
    return rasterizer(content).drawVideoFrame(width, height, *context_);
}

lightmorph::rendering::SurfaceRef LayerRenderer::ContentExecution::standaloneSurface(
    const lightmorph::rendering::ContentHandle &content,
    lightmorph::Size targetPixelSize,
    const lightmorph::RenderContext &context
) {
    const PassAttributionScope attribution(RenderPassReason::content);
    RenderContext execution = context_->withLayout(context);
    id<MTLTexture> texture = rasterizer(content).standaloneTexture(CGSizeMake(targetPixelSize.width, targetPixelSize.height), execution);
    return texture ? renderer_.surfaces_->surface(texture) : nullptr;
}

lightmorph::rendering::SurfaceRef LayerRenderer::ContentExecution::acquireContentSurface(size_t width, size_t height, lightmorph::PixelFormat format) {
    const MTLPixelFormat native = pixelFormat(format);
    if (native == MTLPixelFormatInvalid || !context_) {
        return nullptr;
    }
    const PassAttributionScope attribution(RenderPassReason::content);
    return context_->acquireSurface(width, height, native, MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, {});
}

bool LayerRenderer::ContentExecution::drawEncodedContent(
    const lightmorph::rendering::ContentHandle &content,
    const lightmorph::rendering::EncodedContentDraw &draw
) {
    auto *encoded = dynamic_cast<EncodedContent *>(&rasterizer(content));
    if (!encoded || !context_) {
        return false;
    }
    const PassAttributionScope attribution(RenderPassReason::content);
    return encoded->encode(draw, *context_);
}

lightmorph::rendering::SurfaceRef LayerRenderer::ContentExecution::allocateContentSurface(AtlasKind kind, size_t width, size_t height) {
    id<MTLTexture> texture = renderer_.newContentTexture(
        contentTextureDescriptor(pixelFormatForAtlas(kind), (NSUInteger)width, (NSUInteger)height), *context_
    );
    if (!texture) {
        return nullptr;
    }
    auto surface = renderer_.surfaces_->surface(texture);
    clearContentTexture(texture, *context_);
    return surface;
}

void LayerRenderer::ContentExecution::clearRects(const lightmorph::rendering::SurfaceRef &surface, const std::vector<lightmorph::Rect> &rects) {
    std::vector<CGRect> cgRects;
    cgRects.reserve(rects.size());
    for (const auto &value : rects) {
        cgRects.push_back(lightmorph::metal::rect(value));
    }
    renderer_.clearAtlasRects(texture(surface), cgRects, context_);
}

bool LayerRenderer::ContentExecution::overwritesFullAtlasSlot(const lightmorph::rendering::ContentHandle &content) const {
    return content && rasterizer(content).rasterStaging() != RasterStaging::none;
}

void LayerRenderer::ContentExecution::copyContents(std::vector<lightmorph::rendering::BlitStep> copies) {
    for (const auto &copy : copies) {
        countBlitCopy(context_->frameMetrics.get(), MTLSizeMake(copy.width, copy.height, 1));
    }
    encodeBlitSteps(context_->currentCommandBuffer, context_->frameMetrics.get(), std::move(copies));
}

bool LayerRenderer::ContentExecution::moveWindowPixels(
    const lightmorph::rendering::SurfaceRef &from,
    const lightmorph::rendering::SurfaceRef &to,
    const lightmorph::Rect &fromWindow,
    const lightmorph::Rect &toWindow,
    const lightmorph::Rect &kept
) {
    return renderer_.moveWindowPixels(texture(from), texture(to), fromWindow, toWindow, kept, *context_);
}

void LayerRenderer::ContentExecution::beginAtlasUpdate() {
    attribution_.emplace(RenderPassReason::atlasUpdate);
    batch_.emplace(static_cast<int>(renderer_.maxTextureDimension_));
}

void LayerRenderer::ContentExecution::endAtlasUpdate() {
    batch_->encode(*context_);
    batch_.reset();
    attribution_.reset();
}

void LayerRenderer::ContentExecution::rasterize(
    const lightmorph::rendering::ContentHandle &content,
    const lightmorph::rendering::SurfaceRef &target,
    const lightmorph::Rect &targetRect,
    const std::optional<lightmorph::Rect> &region,
    std::function<void(bool)> completion
) {
    ContentRasterizer *drawn = &rasterizer(content);
    batch_->add(*drawn, texture(target), lightmorph::metal::rect(targetRect), region, *context_,
        [drawn, completion = std::move(completion)](bool rasterized) {
            completion(rasterized);
            drawn->didRasterize();
        });
}

void LayerRenderer::ContentExecution::retireSurface(const lightmorph::rendering::SurfaceRef &surface) {
    renderer_.retiredAtlases_.push_back(texture(surface));
}

void LayerRenderer::ContentExecution::traceAtlasRefresh(
    const lightmorph::rendering::ContentHandle &content,
    const lightmorph::rendering::AtlasSlot &slot,
    const lightmorph::rendering::AtlasSlotRequest &request,
    bool invalidated,
    bool scaleChanged
) {
    // LIGHTMORPH_ATLAS_TRACE=1: which slots are re-rasterized and why, on stderr.
    static const bool traceAtlas = getenv("LIGHTMORPH_ATLAS_TRACE") != nullptr;
    if (traceAtlas) {
        auto &drawn = rasterizer(content);
        const auto &model = drawn.model();
        traceLine("LIGHTMORPH_ATLAS refresh %s %s %dx%d -> %.0fx%.0f invalidated=%d scale=%d\n",
            typeid(model).name(), drawn.isImageContent() ? "image" : "raster",
            slot.width, slot.height, request.contentSize.width, request.contentSize.height,
            invalidated ? 1 : 0, scaleChanged ? 1 : 0);
    }
}

// MARK: - Draw list execution

// Backend execution support for a Core draw list (`rendering::DrawListBackend`): passes,
// composite runs, and surfaces.

bool LayerRenderer::DrawListExecution::canDrawComposites() {
    pipeline_ = target_ ? renderer_.pipelineStateForPixelFormat(target_.pixelFormat) : nil;
    return pipeline_ != nil;
}

void LayerRenderer::DrawListExecution::drawCompositeRun(
    lightmorph::rendering::CompositeBatcher &batcher,
    lightmorph::rendering::CompositeRun &run,
    lightmorph::rendering::LoadAction load
) {
    RenderContext &context = *context_;
    RenderPassTask task = context.currentRenderTask;
    if (!task) {
        MTLRenderPassDescriptor *renderPassDescriptor = makeRenderPassDescriptor(context.frameMetrics.get());
        renderPassDescriptor.colorAttachments[0].texture = target_;
        renderPassDescriptor.colorAttachments[0].loadAction =
            load == lightmorph::rendering::LoadAction::load ? MTLLoadActionLoad : MTLLoadActionClear;
        renderPassDescriptor.colorAttachments[0].clearColor = MTLClearColorMake(0.0, 0.0, 0.0, 0.0);
        renderPassDescriptor.colorAttachments[0].storeAction = MTLStoreActionStore;
        task = beginRenderPass(context.currentCommandBuffer, renderPassDescriptor, context.frameMetrics.get());
        if (task && context.frameMetrics) {
            context.frameMetrics->compositePasses += 1;
        }
        context.placeOnGroupSurface(task, target_);
        context.currentRenderTask = task;
    }
    // The run's draw: the batches as a Core composite run, prepared into the backend's draw.
    std::vector<lightmorph::rendering::CompositeBatch> &batchStorage = task.compositeBatchStorage();
    batcher.takeRun(run, batchStorage);
    TaskInputs inputs;
    RenderTaskDraw runDraw = renderer_.prepareCompositeRun(
        run, lightmorph::rendering::compositeRunBatches(batchStorage, run), target_.pixelFormat,
        pipeline_, context_, (bool)task, inputs
    );
    task.drawComposite(std::move(run), inputs, std::move(runDraw));
}

void LayerRenderer::DrawListExecution::releaseSurface(const lightmorph::rendering::SurfaceRef &surface) {
    context_->releaseTemporaryTexture(lightmorph::metal::texture(surface));
}

uint64_t LayerRenderer::DrawListExecution::allocatedBytes(const lightmorph::rendering::SurfaceRef &surface) const {
    return lightmorph::metal::texture(surface).allocatedSize;
}

lightmorph::rendering::SurfaceRef LayerRenderer::DrawListExecution::acquireDrawableSurface(size_t width, size_t height) {
    id<MTLTexture> texture = context_->acquireTemporaryTexture(
        (NSUInteger)width, (NSUInteger)height, context_->intermediatePixelFormat(), MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget
    );
    return texture ? renderer_.surfaces_->surface(texture) : nullptr;
}

lightmorph::rendering::SurfaceRef LayerRenderer::DrawListExecution::acquireTargetSurface(size_t width, size_t height) {
    if (!target_) {
        return nullptr;
    }
    id<MTLTexture> texture = context_->acquireTemporaryTexture(
        (NSUInteger)width, (NSUInteger)height, target_.pixelFormat, MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget
    );
    return texture ? renderer_.surfaces_->surface(texture) : nullptr;
}

void LayerRenderer::DrawListExecution::drawNestedList(
    const lightmorph::rendering::DrawListRequest &request,
    const std::optional<lightmorph::rendering::GroupSurfaceLayout> &layout
) {
    auto nested = std::make_shared<RenderContext>(*context_);
    nested->currentRenderTask = {};
    if (layout) {
        nested->groupSurface = layout->surface;
        nested->groupSurfaceOrigin = layout->origin;
        nested->groupSurfaceDestinationSize = layout->destinationSize;
    }
    renderer_.drawContents(
        *request.contents, request.target, request.capture, CGPointMake(request.translation.x, request.translation.y), nested,
        request.capturesPreviousContents, request.loadsTarget, request.keptPassReleases
    );
}

bool LayerRenderer::DrawListExecution::copySurfaceRegion(const lightmorph::rendering::BlitStep &step) {
    if (step.kind != lightmorph::rendering::BlitStepKind::copy || !lightmorph::rendering::isValidBlitStep(step)) {
        return false;
    }
    id<MTLTexture> source = lightmorph::metal::texture(step.source);
    id<MTLTexture> destination = lightmorph::metal::texture(step.destination);
    if (!source || !destination || source.pixelFormat != destination.pixelFormat) {
        return false;
    }
    context_->endRenderEncoding();
    encodeBlitSteps(context_->currentCommandBuffer, context_->frameMetrics.get(), {step});
    countBlitCopy(context_->frameMetrics.get(), MTLSizeMake(step.width, step.height, 1));
    return true;
}

lightmorph::rendering::SurfaceRef LayerRenderer::DrawListExecution::errorSurface() {
    return renderer_.surfaces_->surface(renderer_.errorTexture_);
}

// MARK: Groups and backdrops

std::unique_ptr<lightmorph::rendering::RasterExecution> LayerRenderer::DrawListExecution::groupExecution(
    const lightmorph::RenderContext &layout,
    const lightmorph::rendering::BackdropChain *chain,
    const lightmorph::rendering::SurfaceRef &chainSource
) {
    auto context = std::make_shared<RenderContext>(context_->drawing(layout));
    context->backdropChain = chain;
    context->backdropChainSource = chainSource;
    return std::make_unique<OffscreenExecution>(renderer_, std::move(context));
}

void LayerRenderer::DrawListExecution::drawGroupList(
    const lightmorph::rendering::DrawListRequest &request,
    const lightmorph::RenderContext &layout,
    const lightmorph::rendering::BackdropChain *chain,
    const lightmorph::rendering::SurfaceRef &chainSource
) {
    auto context = std::make_shared<RenderContext>(context_->drawing(layout));
    context->backdropChain = chain;
    context->backdropChainSource = chainSource;
    renderer_.drawContents(
        *request.contents, request.target, request.capture, CGPointMake(request.translation.x, request.translation.y), context,
        request.capturesPreviousContents, request.loadsTarget, request.keptPassReleases
    );
}

bool LayerRenderer::DrawListExecution::compositeVibrantColorMatrix(
    const lightmorph::rendering::PointwiseFilterDraw &draw,
    const DeferredGroup &group,
    const lightmorph::RenderContext &layout
) {
    RenderContext groupContext = context_->drawing(layout);
    groupContext.currentRenderTask = context_->currentRenderTask;
    if (!lightmorph::metal::compositeVibrantColorMatrix(draw, group, groupContext)) {
        return false;
    }
    context_->currentRenderTask = groupContext.currentRenderTask;
    return true;
}

std::unique_ptr<lightmorph::rendering::ProjectionBackend> LayerRenderer::DrawListExecution::projection() {
    return std::make_unique<ProjectionExecution>(renderer_, context_);
}

bool LayerRenderer::DrawListExecution::supportsImageBlocks() {
    return renderer_.shaderResources_->supportsImageBlocks();
}

lightmorph::rendering::SurfaceRef LayerRenderer::DrawListExecution::acquireCaptureSurface(
    size_t width,
    size_t height,
    lightmorph::rendering::BackdropCopyForm form
) {
    const MTLTextureUsage usage = form == lightmorph::rendering::BackdropCopyForm::Compute
                                      ? MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite
                                      : MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    id<MTLTexture> surface = context_->acquireTemporaryTexture(width, height, context_->intermediatePixelFormat(), usage);
    return surface ? context_->surface(surface) : nullptr;
}

bool LayerRenderer::DrawListExecution::encodeBackdropCopy(const lightmorph::rendering::BackdropCopy &copy) {
    return renderer_.encodeBackdropCopy(copy, *context_);
}

void LayerRenderer::DrawListExecution::encodeBackdropLumaMeasurement(
    const lightmorph::rendering::SurfaceRef &surface,
    const lightmorph::rendering::PixelBounds &region,
    lightmorph::rendering::BackdropMeasureCompletion completion
) {
    renderer_.encodeBackdropLumaMeasurement(surface, region, std::move(completion), *context_);
}

std::optional<lightmorph::rendering::BackdropChain> LayerRenderer::DrawListExecution::prepareGlassChain(
    const lightmorph::rendering::SurfaceRef &output,
    const lightmorph::rendering::PixelBounds &rect,
    const lightmorph::rendering::VariableBlurChain &chain
) {
    id<MTLTexture> outputTexture = lightmorph::metal::texture(output);
    // Over the buffer rect, whose origin is the output's texel (0, 0).
    SubcontentRegion region = {};
    const float rectWidth = (float)rect.width;
    const float rectHeight = (float)rect.height;
    region.frameMinPx = simd_make_float2(0, 0);
    region.frameMaxPx = simd_make_float2(rectWidth, rectHeight);
    region.atlasRectPx = region.sampleRectPx = simd_make_float4(0, 0, rectWidth, rectHeight);
    const simd_float2 textureSize = simd_make_float2(outputTexture.width, outputTexture.height);
    region.atlasRect = region.sampleRect = simd_make_float4(region.atlasRectPx.xy / textureSize, region.atlasRectPx.zw / textureSize);
    region.sourcePixelWidth = region.framePixelWidth = rectWidth;
    region.sourcePixelHeight = region.framePixelHeight = rectHeight;
    region.scaleX = region.scaleY = 1;
    return prepareBlurMipmap(region, outputTexture, false, chain, *context_);
}

void LayerRenderer::DrawListExecution::retainForPersistentUse(const lightmorph::rendering::SurfaceRef &surface) {
    id<MTLTexture> texture = lightmorph::metal::texture(surface);
    if (renderer_.texturePool_->removeTextureForPersistentUse(texture)) {
        renderer_.surfaces_->setLifetime(texture, lightmorph::rendering::SurfaceLifetime::persistent);
    }
}

void LayerRenderer::DrawListExecution::returnFromPersistentUse(const lightmorph::rendering::SurfaceRef &surface) {
    id<MTLTexture> texture = lightmorph::metal::texture(surface);
    renderer_.texturePool_->returnTextureFromPersistentUse(texture);
    renderer_.surfaces_->setLifetime(texture, lightmorph::rendering::SurfaceLifetime::frame);
}

// MARK: Corner masks

namespace {

/// The shader vertices of a Core corner mask draw (`shader::CornerMaskVertex`, three float pairs).
std::vector<lightmorph::shader::CornerMaskVertex> cornerMaskVertices(const lightmorph::rendering::CornerMaskDraw &draw) {
    std::vector<lightmorph::shader::CornerMaskVertex> vertices;
    vertices.reserve(draw.vertices.size());
    for (const auto &vertex : draw.vertices) {
        vertices.push_back({simd_make_float2(vertex.position[0], vertex.position[1]),
            simd_make_float2(vertex.coordinate[0], vertex.coordinate[1]),
            simd_make_float2(vertex.savedCoordinate[0], vertex.savedCoordinate[1])});
    }
    return vertices;
}

lightmorph::shader::CornerMaskParameters cornerMaskParameters(const lightmorph::rendering::CornerMaskDraw &draw) {
    return {
        simd_make_float2(draw.blend[0], draw.blend[1]),
        draw.continuous ? 1u : 0u,
        draw.clampsCoordinates ? 1u : 0u
    };
}

} // namespace

bool LayerRenderer::DrawListExecution::supportsProgrammableBlending() const {
#if TARGET_OS_SIMULATOR
    // No programmable blending: finish's non-programmable branch.
    return false;
#else
    return true;
#endif
}

bool LayerRenderer::DrawListExecution::supportsCornerMaskAttachment() {
    return auxiliaryAttachmentFormat(renderer_.device_) != MTLPixelFormatInvalid;
}

bool LayerRenderer::DrawListExecution::hasAliasedCornerMaskPipelines() {
    id<MTLRenderPipelineState> copyPipeline = renderer_.cornerMaskPipeline(target_.pixelFormat, CornerMaskRestore::Copy);
    id<MTLRenderPipelineState> restorePipeline = renderer_.cornerMaskPipeline(target_.pixelFormat, CornerMaskRestore::Attachment);
    return copyPipeline && restorePipeline;
}

bool LayerRenderer::DrawListExecution::hasPackedCornerMaskPipelines(lightmorph::rendering::CornerMaskRestore restore) {
    const bool programmable = restore == lightmorph::rendering::CornerMaskRestore::texture;
    id<MTLRenderPipelineState> pipeline =
        renderer_.cornerMaskPipeline(target_.pixelFormat, programmable ? CornerMaskRestore::Texture : CornerMaskRestore::Multiply);
    id<MTLRenderPipelineState> addPipeline = programmable ? nil : renderer_.cornerMaskPipeline(target_.pixelFormat, CornerMaskRestore::Add);
    id<MTLRenderPipelineState> savePipeline =
        renderer_.shaderResources_->fullScreenPipeline(shaderFunction::cornerMaskSaveFragment, target_.pixelFormat);
    return pipeline && (programmable || addPipeline) && savePipeline;
}

lightmorph::rendering::OpenPassIdentity LayerRenderer::DrawListExecution::openPass() const {
    return context_->currentRenderTask.identity();
}

bool LayerRenderer::DrawListExecution::openLoadingPass() {
    if (context_->currentRenderTask) {
        return true;
    }
    MTLRenderPassDescriptor *pass = makeRenderPassDescriptor(context_->frameMetrics.get());
    pass.colorAttachments[0].texture = target_;
    pass.colorAttachments[0].loadAction = MTLLoadActionLoad;
    pass.colorAttachments[0].storeAction = MTLStoreActionStore;
    RenderPassTask task = beginRenderPass(context_->currentCommandBuffer, pass, context_->frameMetrics.get());
    if (!task) {
        return false;
    }
    if (context_->frameMetrics) {
        context_->frameMetrics->compositePasses += 1;
    }
    context_->placeOnGroupSurface(task, target_);
    context_->currentRenderTask = task;
    return true;
}

lightmorph::rendering::SurfaceRef LayerRenderer::DrawListExecution::saveCornerRegions(
    size_t width,
    size_t height,
    const std::vector<lightmorph::rendering::CornerMaskSave> &corners,
    uint64_t savedPixels
) {
    id<MTLTexture> texture = target_;
    id<MTLRenderPipelineState> savePipeline =
        renderer_.shaderResources_->fullScreenPipeline(shaderFunction::cornerMaskSaveFragment, texture.pixelFormat);
    context_->endRenderEncoding();
    id<MTLTexture> saved = context_->acquireTemporaryTexture(width, height, texture.pixelFormat,
        MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead);
    MTLRenderPassDescriptor *savePass = makeRenderPassDescriptor(context_->frameMetrics.get());
    savePass.colorAttachments[0].texture = saved;
    savePass.colorAttachments[0].loadAction = MTLLoadActionClear;
    savePass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0);
    savePass.colorAttachments[0].storeAction = MTLStoreActionStore;
    RenderPassTask saveTask = saved ? beginRenderPass(context_->currentCommandBuffer, savePass, context_->frameMetrics.get()) : RenderPassTask{};
    if (!saveTask) {
        context_->releaseTemporaryTexture(saved);
        return nullptr;
    }
    struct SavedRegion {
        MTLScissorRect atlas;
        simd_int2 offset;
    };
    std::vector<SavedRegion> saves;
    saves.reserve(corners.size());
    for (const auto &corner : corners) {
        saves.push_back({{(NSUInteger)corner.atlas[0], (NSUInteger)corner.atlas[1], (NSUInteger)corner.atlas[2], (NSUInteger)corner.atlas[3]},
            simd_make_int2(corner.offset[0], corner.offset[1])});
    }
    saveTask.draw({texture}, [savePipeline, quad = renderer_.shaderResources_->fullScreenQuadBuffer(), texture, saves](
                                 id<MTLRenderCommandEncoder> saveEncoder, const TaskPlacement &) {
        [saveEncoder setRenderPipelineState:savePipeline];
        [saveEncoder setVertexBuffer:quad offset:0 atIndex:0];
        [saveEncoder setFragmentTexture:texture atIndex:0];
        for (const auto &save : saves) {
            [saveEncoder setScissorRect:save.atlas];
            const shader::CornerMaskUniforms uniforms = {save.offset};
            [saveEncoder setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:0];
            [saveEncoder drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
        }
    });
    saveTask.end();
    recordDraw(context_->frameMetrics.get(), savePipeline, static_cast<uint32_t>(saves.size()), savedPixels);
    recordTextureRead(texture, lightmorph::rendering::AttachmentRead::sample);
    return context_->surface(saved);
}

bool LayerRenderer::DrawListExecution::encodeCornerMaskIndices(const lightmorph::rendering::CornerMaskIndices &indices) {
    if (indices.encoded) {
        return true;
    }
    id<MTLBuffer> buffer = [renderer_.device_ newBufferWithBytes:indices.indices.data()
        length:indices.indices.size() * sizeof(uint16_t) options:MTLResourceStorageModeShared];
    if (!buffer) {
        return false;
    }
    countBufferAllocation(context_->frameMetrics.get());
    indices.encoded = std::shared_ptr<void>((__bridge_retained void *)buffer, [](void *object) {
        CFRelease(object);
    });
    return true;
}

void LayerRenderer::DrawListExecution::drawCornerMaskCopy(const lightmorph::rendering::CornerMaskDraw &draw) {
    id<MTLRenderPipelineState> pipeline = renderer_.cornerMaskPipeline(target_.pixelFormat, CornerMaskRestore::Copy);
    id<MTLBuffer> indexBuffer = (__bridge id<MTLBuffer>)draw.indices->encoded.get();
    const simd_float4 projection = simd_make_float4(draw.projection[0], draw.projection[1], draw.projection[2], draw.projection[3]);
    const shader::CornerMaskParameters parameters = cornerMaskParameters(draw);
    const NSUInteger indexCount = draw.indices->indices.size();
    context_->currentRenderTask.draw([pipeline, vertices = cornerMaskVertices(draw), indexBuffer, indexCount, projection, parameters](
                                         id<MTLRenderCommandEncoder> encoder, const TaskPlacement &) {
        [encoder setRenderPipelineState:pipeline];
        [encoder setVertexBytes:vertices.data() length:vertices.size() * sizeof(shader::CornerMaskVertex) atIndex:0];
        [encoder setVertexBytes:&projection length:sizeof(projection) atIndex:1];
        [encoder setFragmentBytes:&parameters length:sizeof(parameters) atIndex:0];
        [encoder drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:indexCount indexType:MTLIndexTypeUInt16
                           indexBuffer:indexBuffer indexBufferOffset:0];
    });
    recordDraw(context_->frameMetrics.get(), pipeline, draw.quadCount, draw.pixels);
}

void LayerRenderer::DrawListExecution::drawCornerMaskRestore(
    const lightmorph::rendering::CornerMaskDraw &draw,
    const lightmorph::rendering::SurfaceRef &savedSurface
) {
    id<MTLBuffer> indexBuffer = (__bridge id<MTLBuffer>)draw.indices->encoded.get();
    const simd_float4 projection = simd_make_float4(draw.projection[0], draw.projection[1], draw.projection[2], draw.projection[3]);
    const shader::CornerMaskParameters parameters = cornerMaskParameters(draw);
    const NSUInteger indexCount = draw.indices->indices.size();
    if (draw.restore == lightmorph::rendering::CornerMaskRestore::attachment) {
        id<MTLRenderPipelineState> pipeline = renderer_.cornerMaskPipeline(target_.pixelFormat, CornerMaskRestore::Attachment);
        context_->currentRenderTask.draw([pipeline, vertices = cornerMaskVertices(draw), indexBuffer, indexCount, projection, parameters](
                                             id<MTLRenderCommandEncoder> encoder, const TaskPlacement &) {
            [encoder setRenderPipelineState:pipeline];
            [encoder setVertexBytes:vertices.data() length:vertices.size() * sizeof(shader::CornerMaskVertex) atIndex:0];
            [encoder setVertexBytes:&projection length:sizeof(projection) atIndex:1];
            [encoder setFragmentBytes:&parameters length:sizeof(parameters) atIndex:0];
            [encoder drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:indexCount indexType:MTLIndexTypeUInt16
                               indexBuffer:indexBuffer indexBufferOffset:0];
        });
        recordDraw(context_->frameMetrics.get(), pipeline, draw.quadCount, draw.pixels);
        return;
    }
    const bool programmable = draw.restore == lightmorph::rendering::CornerMaskRestore::texture;
    id<MTLRenderPipelineState> pipeline =
        renderer_.cornerMaskPipeline(target_.pixelFormat, programmable ? CornerMaskRestore::Texture : CornerMaskRestore::Multiply);
    id<MTLRenderPipelineState> addPipeline = programmable ? nil : renderer_.cornerMaskPipeline(target_.pixelFormat, CornerMaskRestore::Add);
    id<MTLTexture> saved = lightmorph::metal::texture(savedSurface);
    const MTLScissorRect clip{draw.scissor[0], draw.scissor[1], draw.scissor[2], draw.scissor[3]};
    const MTLScissorRect whole{draw.restoredScissor[0], draw.restoredScissor[1], draw.restoredScissor[2], draw.restoredScissor[3]};
    context_->currentRenderTask.draw({saved}, [pipeline, addPipeline, saved, vertices = cornerMaskVertices(draw), indexBuffer, indexCount,
                                                  projection, parameters, clip, whole](id<MTLRenderCommandEncoder> encoder, const TaskPlacement &) {
        [encoder setScissorRect:clip];
        [encoder setVertexBytes:vertices.data() length:vertices.size() * sizeof(shader::CornerMaskVertex) atIndex:0];
        [encoder setVertexBytes:&projection length:sizeof(projection) atIndex:1];
        [encoder setFragmentBytes:&parameters length:sizeof(parameters) atIndex:0];
        [encoder setFragmentTexture:saved atIndex:0];
        for (id<MTLRenderPipelineState> state : {pipeline, addPipeline}) {
            if (!state) {
                continue;
            }
            [encoder setRenderPipelineState:state];
            [encoder drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:indexCount indexType:MTLIndexTypeUInt16
                               indexBuffer:indexBuffer indexBufferOffset:0];
        }
        [encoder setScissorRect:whole];
    });
    recordDraw(context_->frameMetrics.get(), pipeline, draw.quadCount, draw.pixels);
}

void LayerRenderer::DrawListExecution::traceAccumulatedCapture(
    const DeferredGroup &group,
    const CaptureTarget &capture,
    size_t firstPass,
    size_t index,
    const lightmorph::rendering::SurfaceRef &accumulated,
    const lightmorph::rendering::PixelEdges &held
) {
    const auto &metrics = context_->frameMetrics;
    const LayerRef groupLayer = group.layer.lock();
    id<MTLTexture> accumulatedTexture = lightmorph::metal::texture(accumulated);
    const bool singleReader = group.capturesBackdrop && !group.projection && group.children.empty();
    const auto region = captureRegionPx(group, capture, context_->renderScale);
    const auto needed = region.value_or(simd_make_float4(0, 0, 0, 0));
    traceLine(
        "LIGHTMORPH_CAPTURE sequence=%llu firstPass=%zu endPass=%zu layer=%llu instance=%zu "
        "width=%.0f height=%.0f allocatedWidth=%lu allocatedHeight=%lu "
        "minX=%.0f minY=%.0f maxX=%.0f maxY=%.0f singleReader=%d "
        "projected=%d prefixIndex=%zu children=%zu boundedWidth=%.0f boundedHeight=%.0f\n",
        (unsigned long long)(renderer_.metricsSequence_ + 1),
        firstPass,
        metrics->passes.size(),
        (unsigned long long)(groupLayer ? groupLayer->renderID() : 0),
        (size_t)group.context.instance,
        capture.pixelSize.width,
        capture.pixelSize.height,
        (unsigned long)accumulatedTexture.width,
        (unsigned long)accumulatedTexture.height,
        (double)needed.x,
        (double)needed.y,
        (double)needed.z,
        (double)needed.w,
        singleReader,
        bool(group.projection),
        index,
        group.children.size(),
        (double)(held.maxX - held.minX),
        (double)(held.maxY - held.minY)
    );
}

void LayerRenderer::DrawListExecution::traceGroup(
    const DeferredGroup &group,
    bool accumulates,
    uint64_t encodersBefore,
    uint64_t filtersBefore,
    bool directComposition
) {
    const LayerRef groupLayer = group.layer.lock();
    const auto &metrics = context_->frameMetrics;
    const auto pixels = rect(lightmorph::rendering::rasterRectInPixels(group.rasterRect, context_->renderScale));
    traceLine("LIGHTMORPH_GROUP %s '%s' %.0fx%.0f encoders=+%llu filters=+%llu targetSegments=%llu children=%zu filterCount=%zu %s%s\n",
        accumulates ? "nested" : "list", groupLayer->name().value_or("").c_str(), pixels.size.width, pixels.size.height,
        (unsigned long long)(metrics ? metrics->renderEncoders - encodersBefore : 0),
        (unsigned long long)(metrics ? metrics->filterApplications - filtersBefore : 0),
        (unsigned long long)(metrics ? metrics->frameTargetSegments : 0),
        group.children.size(), group.chain.nodes.size(),
        directComposition ? "in-place " : "", accumulates ? "accumulated" : "");
}

// MARK: - Traversal backend

// Backend traversal execution (`rendering::FrameTraversalBackend`).
// Each builds its execution context from the builder's Core context only when it draws.

std::unique_ptr<lightmorph::rendering::RasterExecution> LayerRenderer::TraversalBackend::rasterExecution(const lightmorph::RenderContext &context) {
    return std::make_unique<OffscreenExecution>(renderer_, renderer_.executionContext(context));
}

lightmorph::rendering::SurfaceRef LayerRenderer::TraversalBackend::transparentSurface() {
    return renderer_.transparentTexture_ ? renderer_.surfaces_->surface(renderer_.transparentTexture_) : nullptr;
}

uint64_t LayerRenderer::TraversalBackend::allocatedBytes(const lightmorph::rendering::SurfaceRef &surface) const {
    return lightmorph::metal::texture(surface).allocatedSize;
}

bool LayerRenderer::TraversalBackend::retainSurfaceForCache(const lightmorph::rendering::SurfaceRef &surface) {
    id<MTLTexture> texture = lightmorph::metal::texture(surface);
    if (!renderer_.texturePool_->removeTextureForPersistentUse(texture)) {
        return false;
    }
    renderer_.surfaces_->setLifetime(texture, lightmorph::rendering::SurfaceLifetime::persistent);
    recordTextureRead(texture, lightmorph::rendering::AttachmentRead::retain);
    return true;
}

std::unique_ptr<lightmorph::rendering::ProjectionBackend> LayerRenderer::TraversalBackend::projection() {
    return std::make_unique<ProjectionExecution>(renderer_, std::make_shared<RenderContext>(renderer_.traversalRoot_));
}

// MARK: - Projection execution

std::shared_ptr<RenderContext> LayerRenderer::ProjectionExecution::execution(const lightmorph::RenderContext &layout) const {
    return std::make_shared<RenderContext>(base_->drawing(layout));
}

lightmorph::rendering::SurfaceRef LayerRenderer::ProjectionExecution::acquireSurface(size_t width, size_t height, const lightmorph::RenderContext &layout) {
    const auto context = execution(layout);
    id<MTLTexture> texture = context->acquireTemporaryTexture(
        width, height, context->intermediatePixelFormat(), MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget
    );
    return texture ? renderer_.surfaces_->surface(texture) : nullptr;
}

lightmorph::rendering::SurfaceRef LayerRenderer::ProjectionExecution::acquireMipmappedSurface(
    size_t width,
    size_t height,
    const lightmorph::rendering::SurfaceRef &source,
    const lightmorph::RenderContext &layout
) {
    const auto context = execution(layout);
    id<MTLTexture> mip = context->acquireMipmappedTexture(width, height, lightmorph::metal::texture(source).pixelFormat, MTLTextureUsageShaderRead);
    return mip ? context->surface(mip) : nullptr;
}

void LayerRenderer::ProjectionExecution::encodeMipmapChain(
    std::vector<lightmorph::rendering::BlitStep> steps,
    size_t copyWidth,
    size_t copyHeight,
    const lightmorph::rendering::SurfaceRef &mip,
    const lightmorph::RenderContext &layout
) {
    const auto context = execution(layout);
    encodeBlitSteps(context->currentCommandBuffer, context->frameMetrics.get(), std::move(steps));
    countBlitCopy(context->frameMetrics.get(), MTLSizeMake(copyWidth, copyHeight, 1));
    countMipmapGeneration(context->frameMetrics.get(), lightmorph::metal::texture(mip));
}

void LayerRenderer::ProjectionExecution::releaseSurface(const lightmorph::rendering::SurfaceRef &surface, const lightmorph::RenderContext &layout) {
    execution(layout)->releaseTemporaryTexture(lightmorph::metal::texture(surface));
}

bool LayerRenderer::ProjectionExecution::canDrawProjection(const lightmorph::RenderContext &layout) {
    return renderer_.projectionPipelineForFormat(execution(layout)->intermediatePixelFormat()) != nil;
}

void LayerRenderer::ProjectionExecution::drawProjection(
    const lightmorph::rendering::SurfaceRef &target,
    const lightmorph::rendering::ProjectionDraw &draw,
    const lightmorph::RenderContext &layout
) {
    renderer_.encodeProjection(target, draw, *execution(layout));
}

void LayerRenderer::ProjectionExecution::drawList(
    const lightmorph::rendering::ContentList &contents,
    const lightmorph::rendering::SurfaceRef &target,
    const CaptureTarget *capture,
    const lightmorph::RenderContext &layout
) {
    renderer_.drawContents(contents, target, capture, CGPointZero, execution(layout), true);
}

bool LayerRenderer::ProjectionExecution::canDrawMesh(const lightmorph::RenderContext &layout) {
    return renderer_.meshPipelineForFormat(execution(layout)->intermediatePixelFormat()) != nil;
}

void LayerRenderer::ProjectionExecution::drawMesh(
    const lightmorph::rendering::SurfaceRef &target,
    const lightmorph::rendering::MeshDraw &draw,
    const lightmorph::RenderContext &layout
) {
    renderer_.encodeMesh(target, draw, *execution(layout));
}

std::unique_ptr<lightmorph::rendering::DrawListBackend> LayerRenderer::ProjectionExecution::groupLists(const lightmorph::RenderContext &layout) {
    return std::make_unique<DrawListExecution>(renderer_, nil, execution(layout));
}

std::shared_ptr<RenderContent> LayerRenderer::ProjectionExecution::materializeSolidFill(
    const std::shared_ptr<RenderContent> &content,
    const lightmorph::RenderContext &layout
) {
    return renderer_.materializeSolidFill(content, *execution(layout));
}

lightmorph::rendering::SurfaceRef LayerRenderer::ProjectionExecution::errorSurface() {
    return renderer_.surfaces_->surface(renderer_.errorTexture_);
}

lightmorph::FrameMetrics *LayerRenderer::ProjectionExecution::frameMetrics() {
    return base_->frameMetrics.get();
}

void LayerRenderer::ProjectionExecution::traceCaptureMap(
    const DeferredGroup &group,
    const CaptureTarget &capture,
    size_t firstPass,
    const lightmorph::Rect &bounds,
    const std::shared_ptr<RenderContent> &output,
    double renderScale
) {
    const auto layer = group.layer.lock();
    const auto metrics = base_->frameMetrics;
    traceLine(
        "LIGHTMORPH_CAPTURE_MAP sequence=%llu firstPass=%zu endPass=%zu layer=%llu instance=%zu "
        "sourceWidth=%.0f sourceHeight=%.0f boundX=%.3f boundY=%.3f boundWidth=%.3f boundHeight=%.3f "
        "outputWidth=%.0f outputHeight=%.0f renderScale=%.3f\n",
        (unsigned long long)(renderer_.metricsSequence_ + 1),
        firstPass,
        metrics ? metrics->passes.size() : 0,
        (unsigned long long)(layer ? layer->renderID() : 0),
        (size_t)group.context.instance,
        capture.pixelSize.width,
        capture.pixelSize.height,
        bounds.origin.x,
        bounds.origin.y,
        bounds.size.width,
        bounds.size.height,
        output ? output->frame.size.width * renderScale : 0,
        output ? output->frame.size.height * renderScale : 0,
        renderScale
    );
}

lightmorph::rendering::ShadowBackend &LayerRenderer::TraversalBackend::shadows() {
    return renderer_.shadowExecution_;
}

double LayerRenderer::ShadowExecution::clock() {
    return CACurrentMediaTime();
}

lightmorph::rendering::SurfaceRef LayerRenderer::ShadowExecution::createMaskSurface(
    const std::vector<uint8_t> &pixels,
    int width,
    int height,
    lightmorph::FrameMetrics *metrics
) {
    id<MTLTexture> texture = createMaskTexture(renderer_.device_, pixels, width, height);
    if (!texture) {
        return nullptr;
    }
    countTextureAllocation(metrics);
    return renderer_.surfaces_->surface(texture);
}

bool LayerRenderer::ShadowExecution::prepareShadowMesh(
    const lightmorph::rendering::ShadowDraw &draw,
    DiagnosticGate &,
    lightmorph::FrameMetrics *metrics
) {
    // `encodedShadowMesh` reports a failed allocation through the builder's shadow gate, the gate Core passes.
    return renderer_.encodedShadowMesh(draw, metrics) != nullptr;
}

lightmorph::rendering::SurfaceRef LayerRenderer::ShadowExecution::createShadowLookupSurface(lightmorph::FrameMetrics *metrics) {
    id<MTLTexture> texture = createShadowGaussianTexture(renderer_.device_);
    if (!texture) {
        return nullptr;
    }
    countTextureAllocation(metrics);
    return renderer_.surfaces_->surface(texture);
}

lightmorph::rendering::SurfaceRef LayerRenderer::TraversalBackend::createGradientColorMapSurface(
    const lightmorph::rendering::GradientColorMap &map,
    lightmorph::FrameMetrics *metrics
) {
    id<MTLTexture> texture = createGradientColorMapTexture(renderer_.device_, map);
    if (!texture) {
        return nullptr;
    }
    countTextureAllocation(metrics);
    return renderer_.surfaces_->surface(texture);
}

id<MTLTexture> LayerRenderer::gradientNoiseTexture() {
    if (!gradientNoiseTexture_) {
        gradientNoiseTexture_ = createGradientNoiseTexture(device_);
    }
    return gradientNoiseTexture_;
}

lightmorph::rendering::ContentBackend &LayerRenderer::TraversalBackend::contents() {
    return renderer_.contentExecution_;
}

lightmorph::rendering::SurfaceRef LayerRenderer::TraversalBackend::errorSurface() {
    return renderer_.surfaces_->surface(renderer_.errorTexture_);
}

// MARK: - Offscreen execution

// One raster's draw list, filter chain, and output copy in one Metal context
// (`rendering::RasterExecution`); policy belongs to the frame builder.

std::optional<FilterOutput> LayerRenderer::OffscreenExecution::applyFilter(const std::shared_ptr<lightmorph::Filter> &filter, const FilterInputs &inputs) {
    return renderer_.applyFilter(filter, inputs, *context_);
}

std::optional<FilterOutput> LayerRenderer::OffscreenExecution::drawColorMatrix(
    const lightmorph::rendering::FilterChainNode &node,
    const RenderContent &input,
    bool inPlace
) {
    return emitColorMatrixNode(node, input, *context_, inPlace);
}

void LayerRenderer::OffscreenExecution::releaseSurface(const lightmorph::rendering::SurfaceRef &surface) {
    context_->releaseTemporaryTexture(lightmorph::metal::texture(surface));
}

bool LayerRenderer::OffscreenExecution::isPlaceholderSurface(const lightmorph::rendering::SurfaceRef &surface) const {
    return lightmorph::metal::texture(surface) == renderer_.transparentTexture_;
}

bool LayerRenderer::OffscreenExecution::supportsProgrammableBlending() const {
#if TARGET_OS_SIMULATOR
    // Simulator GPUs lack programmable blending; use an intermediate surface instead.
    return false;
#else
    return true;
#endif
}

lightmorph::rendering::SurfaceRef LayerRenderer::OffscreenExecution::acquireRasterSurface() {
    id<MTLTexture> texture = context_->acquireTemporaryTexture(
        (size_t)context_->drawablePixelSize.width,
        (size_t)context_->drawablePixelSize.height,
        context_->intermediatePixelFormat(),
        MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead
    );
    return texture ? renderer_.surfaces_->surface(texture) : nullptr;
}

void LayerRenderer::OffscreenExecution::drawList(
    const lightmorph::rendering::ContentList &contents,
    const lightmorph::rendering::SurfaceRef &target,
    const CaptureTarget *capture
) {
    renderer_.drawContents(contents, target, capture, CGPointZero, context_);
}

lightmorph::rendering::SurfaceRef LayerRenderer::OffscreenExecution::copyOutput(const lightmorph::rendering::OutputCopy &copy) {
    return renderer_.copyOutputPixels(copy, *context_);
}

// MARK: SDF

lightmorph::rendering::SurfaceRef LayerRenderer::OffscreenExecution::acquireFieldSurface(size_t width, size_t height) {
    id<MTLTexture> texture = context_->acquireTemporaryTexture(
        (NSUInteger)width, (NSUInteger)height, MTLPixelFormatRGBA16Float, MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead
    );
    return texture ? renderer_.surfaces_->surface(texture) : nullptr;
}

lightmorph::rendering::SurfaceRef LayerRenderer::OffscreenExecution::allocateRetainedFieldSurface(const lightmorph::rendering::PixelBounds &allocation) {
    if (allocation.width <= 0 || allocation.height <= 0) {
        return nullptr;
    }
    const size_t width = static_cast<size_t>(allocation.width);
    const size_t height = static_cast<size_t>(allocation.height);
    id<MTLTexture> acquired = renderer_.texturePool_->acquireTexture(
        width,
        height,
        MTLPixelFormatRGBA16Float,
        MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead,
        {.exactSize = true, .exactDimensions = true}
    );
    if (!acquired) {
        return nullptr;
    }
    acquired.label = @"sdf-node-retain-surface";
    const lightmorph::rendering::SurfaceRef surface = renderer_.surfaces_->checkOut(acquired, width, height);
    if (!surface || !renderer_.texturePool_->removeTextureForPersistentUse(acquired)) {
        renderer_.texturePool_->releaseTexture(acquired);
        renderer_.surfaces_->checkIn(acquired);
        return nullptr;
    }
    renderer_.surfaces_->setLifetime(acquired, lightmorph::rendering::SurfaceLifetime::persistent);
    return surface;
}

bool LayerRenderer::OffscreenExecution::drawSDFField(const lightmorph::rendering::SDFFieldDraw &draw, const lightmorph::rendering::SurfaceRef &target) {
    return lightmorph::metal::drawSDFField(draw, texture(target), *context_);
}

lightmorph::DestinationPrecision LayerRenderer::OffscreenExecution::destinationPrecision() const {
    return lightmorph::metal::destinationPrecision(context_->destinationPixelFormat);
}

lightmorph::rendering::SurfaceRef LayerRenderer::OffscreenExecution::prepareBlurSource(
    const RenderContent &input,
    const lightmorph::rendering::PixelBounds &bounds
) {
    return lightmorph::metal::prepareBlurSourceSurface(input, bounds, *context_);
}

lightmorph::rendering::BlurCapabilities LayerRenderer::OffscreenExecution::blurCapabilities() const {
    ShaderResources *resources = context_->shaderResources.get();
    return resources ? lightmorph::metal::blurCapabilities(*resources) : lightmorph::rendering::BlurCapabilities{};
}

lightmorph::rendering::SurfaceRef LayerRenderer::OffscreenExecution::drawBlur(const lightmorph::rendering::BlurDraw &blur) {
    std::string failure;
    lightmorph::rendering::SurfaceRef output = lightmorph::metal::drawBlurSurface(blur, *context_, failure);
    if (!output && !failure.empty()) {
        renderer_.blurGate_.report(lightmorph::DiagnosticLevel::Error, "LayerRenderer", failure);
    } else if (output) {
        renderer_.blurGate_.reset();
    }
    return output;
}

lightmorph::rendering::SurfaceRef LayerRenderer::OffscreenExecution::drawVariableBlur(const lightmorph::rendering::VariableBlurDraw &draw) {
    std::string failure;
    lightmorph::rendering::SurfaceRef output = lightmorph::metal::drawVariableBlurSurface(draw, *context_, failure);
    if (!output && !failure.empty()) {
        renderer_.blurGate_.report(lightmorph::DiagnosticLevel::Error, "LayerRenderer", failure);
    }
    return output;
}

lightmorph::rendering::SurfaceRef LayerRenderer::OffscreenExecution::drawPointwiseFilter(const lightmorph::rendering::PointwiseFilterDraw &draw) {
    return lightmorph::metal::drawPointwiseFilterSurface(draw, *context_);
}

lightmorph::rendering::SurfaceRef LayerRenderer::OffscreenExecution::colorMapSurface(const std::shared_ptr<const lightmorph::ImageSource> &source) {
    return renderer_.frameBuilder_.colorMapSurface(
        source,
        [&](uint32_t width, uint32_t height, std::span<const uint8_t> pixels) -> lightmorph::rendering::SurfaceRef {
            id<MTLTexture> texture = createColorMapTexture(renderer_.device_, width, height, pixels);
            if (!texture) {
                return nullptr;
            }
            countTextureAllocation(context_->frameMetrics.get());
            return renderer_.surfaces_->surface(texture);
        }
    );
}

lightmorph::rendering::SurfaceRef LayerRenderer::OffscreenExecution::drawGlassBackground(
    const lightmorph::rendering::GlassBackgroundFilterDraw &draw
) {
    std::string failure;
    lightmorph::rendering::SurfaceRef output = lightmorph::metal::drawGlassBackgroundSurface(draw, *context_, failure);
    if (!output && !failure.empty()) {
        renderer_.blurGate_.report(lightmorph::DiagnosticLevel::Error, "LayerRenderer", failure);
    }
    return output;
}

lightmorph::rendering::SurfaceRef LayerRenderer::OffscreenExecution::drawGlassForeground(
    const lightmorph::rendering::GlassForegroundFilterDraw &draw
) {
    std::string failure;
    return lightmorph::metal::drawGlassForegroundSurface(draw, *context_, failure);
}

lightmorph::rendering::SurfaceRef LayerRenderer::OffscreenExecution::drawSDFEffect(
    const lightmorph::rendering::SDFEffectDraws &draws,
    const RenderContent &field,
    const std::array<uint32_t, 4> &scissor,
    const lightmorph::RenderContext &effectContext
) {
    RenderContext context = context_->withLayout(effectContext);
    id<MTLTexture> output =
        lightmorph::metal::drawSDFEffect(draws, field, MTLScissorRect{scissor[0], scissor[1], scissor[2], scissor[3]}, context);
    return output ? renderer_.surfaces_->surface(output) : nullptr;
}

} // namespace lightmorph::metal
