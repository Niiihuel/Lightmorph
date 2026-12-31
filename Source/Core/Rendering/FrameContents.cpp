//
//  Created by ktiays on 2026/11/9.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

// Frame content decisions: per-layer content preparation, standalone surfaces, atlas admission,
// drawn content regions, and layer content source selection.

#include "Rendering/ContentRegion.h"
#include "Rendering/FrameBuilder.h"
#include "Rendering/RasterGeometry.h"
#include "Rendering/RectGeometry.h"
#include "Scene/EncodedContent.h"
#include "Scene/ImageContent.h"

namespace lightmorph::rendering {

ProjectionBounds FrameBuilder::prepareContent(
    const std::shared_ptr<Layer> &layer,
    double renderScale,
    ContentBackend &backend,
    PreparedContent &prepared
) const {
    const PreparedContent last = std::exchange(prepared, {});
    prepared.edgeMask = layer->allowsEdgeAntialiasing() ? layer->edgeAntialiasingMask() : 0;
    prepared.minification = layer->minificationFilter();
    prepared.magnification = layer->magnificationFilter();
    Rect rect = nullRect();
    // An SDF layer's field domain or an output reference's bounds: no rasterizer draws them.
    if (const auto bounds = intrinsicContentBounds(*layer, renderScale)) {
        return *bounds;
    }
    // An encoded content's size follows its layer's bounds unless it has its own
    // (`EncodedContent::drawnPixelSize`); it is drawn by its render task, never into an atlas.
    if (const auto encoded = std::dynamic_pointer_cast<const EncodedContent>(layer->content())) {
        const auto content = backend.contentForLayer(layer);
        prepared.encoded = true;
        const auto pixels = encoded->drawnPixelSize(layer->bounds().size, renderScale);
        if (content && pixels[0] > 0 && pixels[1] > 0) {
            const Size size = encoded->pixelSize()
                ? Size{pixels[0] * renderScale / encoded->scale(), pixels[1] * renderScale / encoded->scale()}
                : Size{static_cast<double>(pixels[0]), static_cast<double>(pixels[1])};
            rect = layer->contentBounds(size, renderScale);
            prepared.content = content;
        }
        return projectionBoundsForRect(rect);
    }
    const auto content = backend.contentForLayer(layer);
    const Size preparedSize = content ? backend.preparedSize(content, renderScale) : Size{0, 0};
    if (content && sizeIsDrawable(preparedSize)) {
        // The content bounds read the prepared size again, as the backend's `contentBounds` did.
        const auto contentForBounds = backend.contentForLayer(layer);
        const Size boundsSize = contentForBounds ? backend.preparedSize(contentForBounds, renderScale) : Size{0, 0};
        rect = layer->contentBounds(boundsSize, renderScale);
        prepared.content = content;
        if (backend.takesVideoFrame(content)) {
            prepared.encoded = prepared.video = true;
            return projectionBoundsForRect(rect);
        }
        if (solidFillsEnabled_) {
            if (const auto color = backend.prepareSolidFill(content)) {
                // Drawn from its color: no atlas slot and no raster.
                prepared.solidFill = std::array<double, 4>{color->red * color->alpha, color->green * color->alpha,
                    color->blue * color->alpha, color->alpha};
                return projectionBoundsForRect(rect);
            }
        }
        prepared.rastered = true;
        prepared.announced = content == last.content ? last.announced : 0;
    }
    return projectionBoundsForRect(rect);
}

void FrameBuilder::contentsPrepared(bool reused, size_t count) {
    if (!reused) {
        // A rebuilt table renumbers the nodes: nothing past its end survives.
        preparedContents_.resize(count);
    }
    hasEncodedContent_ = false;
    for (const auto &prepared : preparedContents_) {
        hasEncodedContent_ |= prepared.encoded;
        if (prepared.rastered) {
            contentAtlases_.frameContents().push_back(prepared.halved ? prepared.halved : prepared.content);
        }
    }
    for (const auto &[layer, contents] : omittedContents_) {
        for (const auto &content : contents) {
            if (auto held = content.lock()) {
                contentAtlases_.frameContents().push_back(std::move(held));
            }
        }
    }
}

void FrameBuilder::prepareStandaloneResources(size_t node, RenderContext &context, ContentBackend &backend) {
    const size_t instance = context.instance;
    if (!scene_.composition().nodes[instance].live || (!culledNodes_.empty() && culledNodes_[instance])) {
        return;
    }
    const auto &layer = scene_.layers()[node];
    const Rect contentRect = layerBounds(instance).contentRect;
    if (scene_.composition().nodes[instance].projected) {
        context.mapping = {};
        context.clipRect.reset();
        context.targetBounds.reset();
    }
    std::shared_ptr<RenderContext> offscreen;
    if (scene_.composition().nodes[instance].rastersOffscreen()) {
        offscreen = offscreenContextForLayer(instance, context);
        if (!offscreen) {
            return;
        }
    } else {
        context.opacity *= scene_.opacity(instance);
        context.clipToLayer(*layer);
    }
    const RenderContext &local = offscreen ? *offscreen : context;
    const ContentHandle content = layerContent(instance, backend);
    // An image allocates a mipmapped standalone surface only when sampled trilinearly; other contents
    // supply standalone surfaces as needed. Encoded content acquires its surface via its render task.
    const bool mipmapsImage = layer->minificationFilter() == ContentFilter::Trilinear;
    if (const auto encoded = std::dynamic_pointer_cast<const EncodedContent>(layer->content())) {
        if (!isNullRect(contentRect) && content != nullptr) {
            prepareEncodedContent(layer, encoded, content, context.renderScale, backend);
        }
    } else if (instance < preparedContents_.size() && preparedContents_[instance].video) {
        if (!isNullRect(contentRect) && content != nullptr) {
            prepareVideoFrame(layer, content, contentRect.size, context.renderScale, backend);
        }
    } else if (!isNullRect(contentRect) && !solidFill(instance) &&
        content != nullptr && (!backend.isImageContent(content) || mipmapsImage)) {
        Size targetSize{contentRect.size.width * context.renderScale, contentRect.size.height * context.renderScale};
        if (!scene_.composition().nodes[instance].mapped &&
            !(scene_.geometryTransform(instance) == Transform3D{}) && backend.isImageContent(content)) {
            targetSize = {1, 1};
        }
        if (const SurfaceRef surface = backend.standaloneSurface(content, targetSize, local)) {
            contentAtlases_.standaloneSurfaces()[layer] = surface;
        }
    }
    for (size_t childNode : scene_.composition().nodes[instance].children) {
        if (scene_.failed(childNode) || (!culledNodes_.empty() && culledNodes_[childNode])) {
            continue;
        }
        RenderContext childContext = local;
        childContext.instance = childNode;
        childContext.mapping = sublayerMapping(local.mapping, childNode);
        prepareStandaloneResources(childNode, childContext, backend);
    }
    if (const NodeID mask = scene_.composition().nodes[instance].mask;
        mask != noNode && !scene_.failed(mask) && scene_.composition().nodes[instance].rastersOffscreen()) {
        prepareStandaloneResources(mask, *maskContextForLayer(instance, local), backend);
    }
}

void FrameBuilder::prepareEncodedContent(
    const std::shared_ptr<Layer> &layer,
    const std::shared_ptr<const EncodedContent> &content,
    const ContentHandle &handle,
    double renderScale,
    ContentBackend &backend
) {
    auto &standalone = contentAtlases_.standaloneSurfaces();
    // A portal's replay of the layer draws the surface the layer's own instance made.
    if (standalone.contains(layer)) {
        return;
    }
    const auto pixels = content->drawnPixelSize(layer->bounds().size, renderScale);
    if (pixels[0] == 0 || pixels[1] == 0) {
        return;
    }
    if (pixels[0] > maximumTextureDimension_ || pixels[1] > maximumTextureDimension_) {
        encodedContentGate_.report(DiagnosticLevel::Error, "EncodedContent", diagnostics::message(
            "an encoded content of ", pixels[0], "x", pixels[1], " px exceeds the texture limit; content not drawn"
        ));
        return;
    }
    const AttributionScope attribution(recorder_, RenderPassReason::content, layer.get());
    EncodedContentDraw draw;
    draw.content = content;
    draw.width = pixels[0];
    draw.height = pixels[1];
    draw.format = content->pixelFormat();
    draw.parameters = content->parameters();
    draw.parametersRevision = content->parametersRevision();
    draw.target = backend.acquireContentSurface(draw.width, draw.height, draw.format);
    if (!draw.target) {
        encodedContentGate_.report(DiagnosticLevel::Error, "EncodedContent", "an encoded content's surface could not be allocated; content not drawn");
        return;
    }
    // The task is the frame's first write of the surface and precedes every operation that reads it:
    // standalone surfaces are prepared before the atlas update and the traversal record anything.
    if (!backend.drawEncodedContent(handle, draw)) {
        return;
    }
    standalone[layer] = draw.target;
    EncodedContentSurface surface{draw.target, draw.width, draw.height, nullptr};
    if (const auto matrix = encodedContentColorMatrix(*content)) {
        surface.colorMatrixDraw = std::make_shared<const ColorMatrixDraw>(colorMatrixFunction(*matrix, false, ColorMatrixMode::Premultiplied));
    }
    encodedContents_[layer.get()] = std::move(surface);
}

void FrameBuilder::prepareVideoFrame(
    const std::shared_ptr<Layer> &layer,
    const ContentHandle &content,
    Size size,
    double renderScale,
    ContentBackend &backend
) {
    auto &standalone = contentAtlases_.standaloneSurfaces();
    if (standalone.contains(layer)) {
        return;
    }
    const auto pixels = [&](double points) {
        return static_cast<uint32_t>(std::clamp(std::ceil(points * renderScale - 1e-6), 1.0, double(maximumTextureDimension_)));
    };
    uint32_t width = pixels(size.width);
    uint32_t height = pixels(size.height);
    const AttributionScope attribution(recorder_, RenderPassReason::content, layer.get());
    if (const SurfaceRef surface = backend.drawVideoFrame(content, width, height)) {
        standalone[layer] = surface;
        encodedContents_[layer.get()] = {surface, width, height, nullptr, true};
    }
}

bool FrameBuilder::drawsStandaloneSurface(ContentBackend &backend) const {
    if (!backend.providesStandaloneSurfaces()) {
        return false;
    }
    for (size_t node = 0; node < scene_.layers().size(); ++node) {
        if (!scene_.composition().nodes[node].live || (!culledNodes_.empty() && culledNodes_[node]) || solidFill(node)) {
            continue;
        }
        const ContentHandle content = layerContent(node, backend);
        if (content && (backend.isImageContent(content) ? scene_.layers()[node]->minificationFilter() == ContentFilter::Trilinear
                                                        : backend.providesStandaloneSurface(content))) {
            return true;
        }
    }
    return false;
}

void FrameBuilder::prepareContentResources(const RenderContext &root, ContentBackend &backend) {
    encodedContents_.clear();
    if (!scene_.layers().empty() && (hasEncodedContent_ || drawsStandaloneSurface(backend))) {
        RenderContext context = root;
        prepareStandaloneResources(0, context, backend);
    }
    auto &standalone = contentAtlases_.standaloneSurfaces();
    // A native image's mip chain can serve all uses, including larger ones encountered first.
    std::unordered_map<ContentHandle, SurfaceRef> imageSurfaces;
    for (const auto &entry : standalone) {
        const ContentHandle content = backend.contentForLayer(entry.first);
        if (content && backend.isImageContent(content)) {
            imageSurfaces[content] = entry.second;
        }
    }
    for (size_t node = 0; node < scene_.layers().size(); ++node) {
        const auto &layer = scene_.layers()[node];
        if (layer->minificationFilter() != ContentFilter::Trilinear || !scene_.composition().nodes[node].live ||
            isNullRect(layerBounds(node).contentRect) || solidFill(node)) {
            continue;
        }
        if (const auto image = imageSurfaces.find(layerContent(node, backend)); image != imageSurfaces.end()) {
            standalone[layer] = image->second;
        }
    }
}

void FrameBuilder::halveContent(size_t node, Size shown, ContentBackend &backend) {
    if (node >= preparedContents_.size() || !preparedContents_[node].rastered ||
        preparedContents_[node].minification != ContentFilter::Linear) {
        return;
    }
    auto &prepared = preparedContents_[node];
    const auto image = std::dynamic_pointer_cast<ImageContent>(scene_.layers()[node]->content());
    // What was drawn last does not count: a frame draws again only what changed, and the rest is of the same raster.
    const unsigned times = image ? image->halvingsForShown(shown) : 0;
    if (image) {
        announceContent(node, *image, times, backend);
    }
    auto content = times > 0 ? image->halved(times) : nullptr;
    if (content == prepared.halvedContent) {
        return;
    }
    prepared.halved = content ? backend.handleForContent(content) : nullptr;
    prepared.halvedContent = prepared.halved ? std::move(content) : nullptr;
    contentAtlases_.frameContents().push_back(prepared.halved ? prepared.halved : prepared.content);
}

void FrameBuilder::admitContents(ContentBackend &backend) {
    auto &regions = contentAtlases_.contentRegions();
    const auto &standalone = contentAtlases_.standaloneSurfaces();
    for (size_t node = 0; node < contexts_.size(); ++node) {
        const std::shared_ptr<RenderContext> &context = contexts_[node];
        if (!scene_.composition().nodes[node].live || !context || reusesRaster(node) || reusesProjectionBase(node) || scene_.failed(node)) {
            continue;
        }
        const auto &layer = scene_.layers()[node];
        const Rect contentRect = layerBounds(context->instance).contentRect;
        if (isNullRect(contentRect) || isUnsupported(layer)) {
            continue;
        }
        // An encoded content is drawn only from its task's surface.
        if (!layerContent(node, backend) || solidFill(node) ||
            (node < preparedContents_.size() && preparedContents_[node].encoded) || standalone.contains(layer)) {
            continue;
        }
        // Only these are drawn from less than their whole raster at its full size.
        if (const ContentHandle content = layerContent(node, backend); !backend.isImageContent(content) && !backend.rendersRegions(content)) {
            contentAtlases_.atlasContents().insert(content.get());
            continue;
        }
        // The context `ownContentForLayer` draws with: a projected layer is drawn untransformed and
        // unclipped, an offscreen one in its raster, a direct one clipped to itself.
        const auto &composition = scene_.composition().nodes[node];
        RenderContext draw = *context;
        if (composition.projected) {
            draw.mapping = {};
            draw.clipRect.reset();
            draw.targetBounds.reset();
        }
        if (composition.rastersOffscreen()) {
            const auto offscreen = offscreenContextForLayer(node, draw);
            if (!offscreen) {
                contentAtlases_.atlasContents().insert(layerContent(node, backend).get());
                continue;
            }
            draw = *offscreen;
        } else {
            draw.clipToLayer(*layer);
        }
        const Rect frame = draw.mapping.apply(contentRect);
        halveContent(node, {std::abs(frame.size.width) * draw.renderScale, std::abs(frame.size.height) * draw.renderScale}, backend);
        const ContentHandle content = layerContent(node, backend);
        contentAtlases_.atlasContents().insert(content.get());
        const Size rasterSize = backend.preparedRasterSize(content, context->renderScale);
        const auto region = contentRegionForDraw(frame, {rasterSize.width, rasterSize.height}, draw.visibleBounds());
        if (!region) {
            continue;
        }
        const auto found = regions.find(content);
        regions[content] = united(found == regions.end() ? std::nullopt : std::optional<Rect>(found->second), *region);
    }
}

void FrameBuilder::announceContents(ContentBackend &backend) {
    const PixelBounds extent = scene_.frameExtent();
    const Rect window(extent.x, extent.y, extent.width, extent.height);
    const Rect around(window.origin.x - window.size.width, window.origin.y - window.size.height, 3 * window.size.width, 3 * window.size.height);
    const auto touch = [](const Rect &a, const Rect &b) {
        return a.origin.x < b.origin.x + b.size.width && b.origin.x < a.origin.x + a.size.width && a.origin.y < b.origin.y + b.size.height &&
               b.origin.y < a.origin.y + a.size.height;
    };
    // Whether a layer that is outside the window itself, such as a card of a list, clips all of `shown`.
    const auto isClippedOnItsWay = [&](NodeID node, const Rect &shown) {
        for (NodeID above = scene_.parentNode(node); above != noNode; above = scene_.parentNode(above)) {
            const auto &layer = *scene_.layers()[above];
            const auto clip = layer.clipToBounds() ? scene_.uprightFrameRect(above, layer.bounds()) : std::nullopt;
            if (clip && !touch(*clip, window) && !touch(*clip, shown)) {
                return true;
            }
        }
        return false;
    };
    for (size_t node = 0; node < preparedContents_.size(); ++node) {
        auto &prepared = preparedContents_[node];
        if (!prepared.rastered || !scene_.layers()[node]->content()->isImageContent()) {
            continue;
        }
        const auto image = std::dynamic_pointer_cast<ImageContent>(scene_.layers()[node]->content());
        const auto shown = image ? scene_.uprightFrameRect(node, layerBounds(node).contentRect) : std::nullopt;
        // What touches the window shows, or is hidden there for who knows how long.
        if (!shown || isNullRect(*shown) || touch(*shown, window) || !touch(*shown, around) || isClippedOnItsWay(node, *shown)) {
            continue;
        }
        announceContent(node, *image, prepared.minification == ContentFilter::Linear ? image->halvingsForShown(shown->size) : 0, backend);
    }
}

void FrameBuilder::announceContent(size_t node, ImageContent &image, unsigned times, ContentBackend &backend) {
    auto &prepared = preparedContents_[node];
    if (contentAtlases_.holds(times > 0 ? backend.handleForContent(image.halved(times)) : prepared.content)) {
        prepared.announced = 0;
    } else if (image.source() && prepared.announced != times + 1) {
        prepared.announced = times + 1;
        image.source()->willRasterizeHalved(times);
    }
}

void FrameBuilder::updateAtlases(const RenderContext &root, ContentBackend &backend) {
    // Two windows of them, so that scrolling back a little rasterizes nothing again, and one of a 4K screen: 32 MB.
    constexpr double most = 8 * 1024 * 1024;
    const double windows = 2 * root.drawablePixelSize.width * root.drawablePixelSize.height;
    HiddenContents hidden;
    hidden.texels = keepsHiddenContents_ ? std::max<uint64_t>(uint64_t(std::clamp(windows, 0.0, most)), 2048 * 2048) : 0;
    hidden.collectShown = [this, &backend](PointerSet &shown) {
        const DamageRegion window(scene_.frameExtent());
        for (size_t node = 0; node < scene_.layers().size(); ++node) {
            if (!scene_.composition().nodes[node].live || !window.intersects(scene_.frameBounds(node))) {
                continue;
            }
            if (const ContentHandle content = layerContent(node, backend)) {
                shown.insert(content.get());
            }
        }
    };
    contentAtlases_.update(root.renderScale, maximumTextureDimension_, root.frameMetrics.get(), backend, hidden);
}

LayerContentSource FrameBuilder::contentSource(size_t node, ContentBackend &backend) {
    LayerContentSource source;
    const auto &layer = scene_.layers()[node];
    const ContentHandle content = layerContent(node, backend);
    if (!content) {
        return source;
    }
    source.exists = true;
    if (backend.preparationState(content) == RenderState::Failed) {
        source.failed = true;
        return source;
    }
    const auto *solidColor = solidFill(node);
    if (solidColor) {
        source.solidColor = *solidColor;
    }
    const auto &standalone = contentAtlases_.standaloneSurfaces();
    const auto found = standalone.find(layer);
    const SurfaceRef standaloneSurface = found != standalone.end() ? found->second : nullptr;
    source.surface = standaloneSurface;
    if (standaloneSurface || solidColor) {
        return source;
    }
    const ContentAtlasState &atlas = contentAtlases_.atlas(atlasKindForContent(backend.requiresHighPrecisionTexture(content)));
    const AtlasSlot *slot = nullptr;
    const auto it = atlas.indices.find(content);
    if (atlas.surface && it != atlas.indices.end() && atlas.slots[it->second].valid) {
        slot = &atlas.slots[it->second];
        source.surface = atlas.surface;
    } else if (const auto own = atlas.dedicated.find(content); own != atlas.dedicated.end() && own->second.slot.valid) {
        slot = &own->second.slot;
        source.surface = own->second.surface;
        source.window = own->second.window;
    }
    if (!slot) {
        source.failed = true;
        return source;
    }
    source.atlasSlot = true;
    source.slotRect = slot->rect;
    source.slotContentSize = {slot->contentSize.width, slot->contentSize.height};
    source.encoding = slot->encoding;
    source.rendersOpaque = backend.rendersOpaque(content);
    return source;
}

} // namespace lightmorph::rendering
