//
//  Created by ktiays on 2026/11/9.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Rendering/FrameBuilder.h"
#include "Rendering/BackdropCapture.h"
#include "Rendering/BackdropUpdate.h"
#include "Rendering/LayerGeometry.h"
#include "Scene/BackdropLayer.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace lightmorph::rendering {

namespace {

bool damageDrawingEnabled() {
    static const bool enabled = [] {
        const char *value = std::getenv("LIGHTMORPH_FULL_REDRAW");
        return !(value && value[0] == '1');
    }();
    return enabled;
}

bool pixelBoundsIntersect(PixelBounds a, PixelBounds b) {
    return !isEmptyPixelBounds(intersectedPixelBounds(a, b));
}

} // namespace

std::optional<DamageRegion> FrameBuilder::damageDrawClip(DamageRegion clip, const PixelBounds &extent) const {
    if (scene_.fullDamage()) {
        return std::nullopt;
    }
    clip.intersect(extent);
    if (clip.isEmpty()) {
        return clip;
    }
    if (const auto *update = scene_.backdropUpdate()) {
        for (const auto &record : update->records()) {
            if (!record.state || !record.state->group) {
                continue;
            }
            const auto &group = *record.state->group;
            const auto *buffer = group.buffer.get();
            const bool keepsBuffer = buffer && buffer->target == backdropTarget_ && buffer->output && buffer->persistent &&
                                     (record.state->dueSeed != update->seed() ||
                                         (group.finalizeSeed == update->seed() && group.recaptureRegion.empty()));
            const bool inPlace =
                !group.items.empty() && std::all_of(group.items.begin(), group.items.end(), [&](const auto &item) {
                    return item.inPlace && item.node != noNode && scene_.canCompositeBackdropFilter(item.node);
                });
            if (keepsBuffer || inPlace) {
                continue;
            }
            for (const auto &rect : group.visibleRegion) {
                clip.add(rect);
            }
            for (const auto &item : group.items) {
                clip.add(item.deviceRegion);
                if (item.node != noNode) {
                    clip.add(scene_.frameBounds(item.node));
                }
            }
        }
    }
    // A group that a trilinear filter minifies is read through mip levels, whose texels average pixels that lie far
    // apart and are laid out from where the group's surface starts: it is drawn whole, or not at all.
    const auto &nodes = scene_.nodes();
    for (bool grew = true; grew;) {
        grew = false;
        for (NodeID node = 0; node < nodes.size(); ++node) {
            const bool readsFrame = nodes[node].capturesBackdrop;
            if (!nodes[node].readsMipLevels() || (!readsFrame && scene_.subtreeEnd(node) == node + 1)) {
                continue;
            }
            const PixelBounds bounds = intersectedPixelBounds(scene_.frameBounds(node), extent);
            // shortcut: a turned backdrop makes its mip levels from all that lies beneath, so the frame is drawn whole;
            // when one is common, make them from a region laid out on the frame's own grid.
            const PixelBounds &whole = readsFrame ? extent : bounds;
            if (clip.intersects(bounds) && !clip.covers(whole)) {
                clip.add(whole);
                grew = true;
            }
        }
    }
    clip.intersect(extent);
    clip.coalesce(DamageRegion::kMaxDrawnRects);
    return clip;
}

DamageRegion FrameBuilder::damageSurfaceClip(const DamageRegion &copyClip, const PixelBounds &extent, double renderScale) const {
    DamageRegion surfaceClip = copyClip;
    if (const auto *update = scene_.backdropUpdate()) {
        for (const auto &record : update->records()) {
            if (!record.state || !record.state->group) {
                continue;
            }
            const auto &group = *record.state->group;
            const auto *buffer = group.buffer.get();
            const bool keepsBuffer = buffer && buffer->target == backdropTarget_ && buffer->output && buffer->persistent &&
                                     (record.state->dueSeed != update->seed() ||
                                         (group.finalizeSeed == update->seed() && group.recaptureRegion.empty()));
            const bool inPlace =
                !group.items.empty() && std::all_of(group.items.begin(), group.items.end(), [&](const auto &item) {
                    return item.inPlace && item.node != noNode && scene_.canCompositeBackdropFilter(item.node);
                });
            if (keepsBuffer) {
                continue;
            }
            if (inPlace) {
                for (const auto &item : group.items) {
                    if (copyClip.intersects(item.deviceRegion)) {
                        surfaceClip.add(item.deviceRegion.grownByAPixel());
                    }
                }
                continue;
            }
            // A recapturing backdrop may read pixels outside its visible region for its margin,
            // displacement reach and downsample footprint. Grow the damage surface so those reads see
            // the same underlying pixels as a full-frame draw; only `copyClip` is copied back.
            double marginPoints = group.maximumDisplacement;
            for (const auto &item : group.items) {
                if (item.node == noNode || item.node >= scene_.layers().size()) {
                    continue;
                }
                const auto &layer = *scene_.layers()[item.node];
                double itemMargin = chainInputMargin(layer);
                if (const auto *backdrop = dynamic_cast<const BackdropLayer *>(&layer)) {
                    itemMargin = std::max(itemMargin, backdrop->marginWidth());
                }
                marginPoints = std::max(marginPoints, itemMargin);
            }
            const int32_t pad = static_cast<int32_t>(std::ceil(marginPoints * renderScale)) +
                backdropSamplingOutset(group.scale()) + 2;
            const auto grow = [pad](PixelBounds rect) {
                if (isEmptyPixelBounds(rect)) {
                    return rect;
                }
                return PixelBounds{rect.x - pad, rect.y - pad, rect.width + 2 * pad, rect.height + 2 * pad};
            };
            for (const auto &rect : group.visibleRegion) {
                surfaceClip.add(grow(rect));
            }
            for (const auto &item : group.items) {
                surfaceClip.add(grow(item.deviceRegion));
                // A turned group's capture starts where the surface's edge cuts all of the group, and its blurs count
                // their pixels from there: only the frame's edge may cut it.
                for (NodeID above = item.node; above != noNode; above = scene_.parentNode(above)) {
                    if (scene_.composition().nodes[above].projected) {
                        surfaceClip.add(grow(scene_.frameBounds(above)));
                    }
                }
            }
        }
    }
    surfaceClip.intersect(extent);
    surfaceClip.coalesce(DamageRegion::kMaxDrawnRects);
    return surfaceClip;
}

int32_t FrameBuilder::surfaceStep(NodeID node, const DamageRegion &region) const {
    const NodeID end = scene_.subtreeEnd(node);
    for (; node < end; ++node) {
        if (scene_.nodes()[node].hasGradient && region.intersects(scene_.frameBounds(node))) {
            return kGradientNoiseWidth;
        }
    }
    return 2;
}

void FrameBuilder::cullNodesOutside(const DamageRegion &clip) {
    const auto &nodes = scene_.nodes();
    const auto &composition = scene_.composition().nodes;
    const size_t count = nodes.size();
    culledNodes_.assign(count, false);
    // Whether a node's whole subtree is drawn: a node read by another (a filter source, an output, a
    // portal's source, a mask) or below a drawn node whose result spreads or moves what its subtree draws
    // (filters, an image shadow, a mesh, a portal replay, mip levels). Elsewhere a node outside the clip draws
    // only pixels the frame keeps.
    std::vector<bool> drawsWhole(count, false);
    if (const auto *update = scene_.backdropUpdate(); !drawClip_ && update) {
        for (const auto &record : update->records()) {
            if (!record.state || !record.state->group || record.state->group->items.size() < 2 ||
                !clip.intersects(record.state->deviceRect)) {
                continue;
            }
            const auto &buffer = record.state->group->buffer;
            if (buffer && buffer->capturingNode < count && buffer->capturingLayerID == scene_.layers()[buffer->capturingNode]->renderID()) {
                drawsWhole[buffer->capturingNode] = true;
            }
        }
    }
    // How a rounded container clips its sublayers depends on which of them reach its corners
    // (`clipEntriesToRoundedBounds`): in a partial redraw one that does is drawn wherever it lies, or the
    // container's edge would change with the region drawn.
    struct RoundedContainer {
        NodeID end;
        std::array<PixelBounds, 4> corners;
    };
    std::vector<RoundedContainer> roundedContainers;
    const auto reachesRoundedCorner = [&](NodeID node) {
        const PixelBounds bounds = scene_.frameBounds(node);
        return std::any_of(roundedContainers.begin(), roundedContainers.end(), [&](const RoundedContainer &container) {
            return std::any_of(container.corners.begin(), container.corners.end(), [&](const PixelBounds &corner) {
                return pixelBoundsIntersect(bounds, corner);
            });
        });
    };
    for (NodeID node = 0; node < count; ++node) {
        const NodeID parent = nodes[node].parent;
        // The containers `node` lies in: a subtree's nodes follow its root.
        while (!roundedContainers.empty() && roundedContainers.back().end <= node) {
            roundedContainers.pop_back();
        }
        const bool readByAnother = (node < composition.size() && composition[node].hasConsumers) || nodes[node].isMask;
        if (drawsWhole[node] || readByAnother || (parent != noNode && parent < count && drawsWhole[parent])) {
            drawsWhole[node] = true;
            continue;
        }
        if (!clip.intersects(scene_.frameBounds(node)) && !(drawClip_ && reachesRoundedCorner(node))) {
            culledNodes_[node] = node != 0;
            continue;
        }
        const auto &sceneNode = nodes[node];
        if (const auto rounded = drawClip_ ? roundedClipOfLayer(*scene_.layers()[node], {}) : std::nullopt) {
            RoundedContainer container{scene_.subtreeEnd(node), {}};
            for (size_t corner = 0; corner < 4; ++corner) {
                if (const Rect square = roundedClipCornerSquare(*rounded, corner); square.size.width > 0) {
                    container.corners[corner] = scene_.frameBounds(node, square);
                }
            }
            roundedContainers.push_back(container);
        }
        drawsWhole[node] = sceneNode.hasFilters || sceneNode.hasImageShadow || sceneNode.meshed || sceneNode.replaysSource ||
                           sceneNode.readsMipLevels() ||
                           (node < composition.size() && (composition[node].meshed || (!drawClip_ && composition[node].rastersOffscreen())));
    }
    // A source may be reached through an ancestor whose own frame bounds are empty.
    for (NodeID node = count; node-- > 0;) {
        const NodeID parent = nodes[node].parent;
        if (!culledNodes_[node] && parent != noNode) {
            culledNodes_[parent] = false;
        }
    }
    outsideClip_ = culledNodes_;
}

FrameBuildResult FrameBuilder::buildFrame(const RenderContext &root, const SurfaceRef &drawable, FrameBuildBackend &backend) {
    FrameBuildResult result;
    FrameMetrics *metrics = root.frameMetrics.get();

    scene_.beginIncrementalFrame();
    struct BuildFrameGuard {
        FrameBuilder &builder;
        explicit BuildFrameGuard(FrameBuilder &owner) : builder(owner) {
            builder.buildingFrame_ = true;
        }
        ~BuildFrameGuard() {
            builder.buildingFrame_ = false;
            builder.flushPendingPreparedFilterInvalidations();
        }
    } buildGuard(*this);
    beginOutputFrame();
    scene_.needsOutputUpdate = [this](const auto &output) {
        return needsOutputUpdate(output);
    };
    beginTraversal();
    filterBindings_.clear();
    frameSourceSurfaces_.clear();
    contentAtlases_.beginFrame();
    cornerMasksReadFrameTarget_ = false;
    drawClip_.reset();
    culledNodes_.clear();
    outsideClip_.clear();
    result.start = backend.clock();
    // A request to redraw everything damages the whole frame and recaptures every backdrop.
    if (backend.takeWholeFrameRedraw()) {
        scene_.invalidateWholeFrame();
    }
    prepareFrameGeometry(backend.rootLayer(), backend.renderTree(), root.renderScale, backend);
    buildSceneComposition();
    prepareSDFStates(root.drawablePixelSize, root.renderScale, backend);
    // The renderer draws one target.
    backdropTarget_ = backend.targetIdentity();
    scene_.updateBackdrops(
        backend.currentTime(),
        {0, 0, (int32_t)root.drawablePixelSize.width, (int32_t)root.drawablePixelSize.height},
        root.renderScale,
        backdropTarget_
    );
    backend.verifyScene();
    pruneLayerDiagnostics();
    backend.sceneDidUpdate();
    if (metrics) {
        metrics->analyzedLayers = scene_.layers().size();
        metrics->recomputedLayers = scene_.recomputedNodes();
        const auto &damage = scene_.damage();
        const auto damageBounds = damage.boundingBox();
        metrics->damageRects = damage.rects().size();
        metrics->damagePixels = damage.rectArea();
        metrics->damageBoundsPixels = uint64_t(damageBounds.width) * uint64_t(damageBounds.height);
        metrics->fullDamage = scene_.fullDamage();
        metrics->sceneCompositionBuilds = scene_.compositionChanged() ? 1 : 0;
        metrics->dependencyBuilds = scene_.dependencyBuilds() - dependencyBuildsReported_;
    }
    dependencyBuildsReported_ = scene_.dependencyBuilds();
    result.analyzed = backend.clock();

    // Damage redraw requires a retained target holding the complete previous frame.
    const PixelBounds extent{0, 0, (int32_t)root.drawablePixelSize.width, (int32_t)root.drawablePixelSize.height};
    const DamageRegion *lacking = damageDrawingEnabled() ? backend.drawableLacks() : nullptr;
    SurfaceRef retainedTarget = lacking                                                    ? drawable
                                : damageDrawingEnabled() && backend.retainsFrameTarget() ? backend.frameTarget()
                                                                                         : nullptr;
    std::optional<DamageRegion> damaged = retainedTarget ? damageDrawClip(scene_.damage(), extent) : std::nullopt;
    const bool holdsLastFrame = retainedFrameValid_ && retainedFrameGeneration_ == backend.frameTargetGeneration() &&
                                retainedFrameExtent_ == extent;
    // What the drawable's other images lack from now on.
    DamageRegion changed(extent);
    if (lacking && damaged && holdsLastFrame) {
        changed = *damaged;
        for (const PixelBounds &rect : lacking->rects()) {
            damaged->add(rect);
        }
        damaged = damageDrawClip(*damaged, extent);
    }
    std::optional<FrameMove> move = damaged && !lacking ? scene_.frameMove() : std::nullopt;
    if (move) {
        // Moving pixels costs two copies of them, so it has to spare drawing most of the damage. While a window
        // changes size, the scene may reach past what holds it.
        const auto rest = damageDrawClip(move->rest, extent);
        const auto &held = retainedTarget->description();
        if (rest && !rest->isEmpty() && rest->rectArea() * 2 <= damaged->rectArea() && size_t(extent.width) <= held.allocatedWidth &&
            size_t(extent.height) <= held.allocatedHeight) {
            damaged = rest;
        } else {
            move.reset();
        }
    }
    // While frame after frame changes whole, as when a page scrolls under glass, each goes straight into the drawable:
    // keeping it to redraw a part of it later would cost a copy of all of it.
    // Where nothing is kept, a part costs its drawing and its copy, together about what twice as much costs to draw.
    const uint64_t frameArea = uint64_t(extent.width) * uint64_t(extent.height);
    const bool whole = !damaged || damaged->rectArea() * 4 >= frameArea * (lacking ? 2 : 3);
    const bool wasWhole = std::exchange(lastFrameWhole_, whole);
    if (whole && (lacking || (wasWhole && backend.isSampleable(drawable)))) {
        retainedTarget = nullptr;
    }
    if (retainedTarget && holdsLastFrame && damaged && !damaged->covers(extent)) {
        drawClip_ = damaged;
    } else {
        move.reset();
    }
    retainedFrameValid_ = false;
    if (drawClip_ && drawClip_->isEmpty()) {
        // Nothing changed: the retained target is presented as it is.
        if (metrics) {
            metrics->culledLayers = scene_.nodes().size();
        }
        retainedFrameValid_ = true;
        retainedFrameGeneration_ = backend.frameTargetGeneration();
        retainedFrameExtent_ = extent;
        result.prepared = result.atlased = result.composited = result.analyzed;
        result.redrewDamage = true;
        result.target = retainedTarget;
        if (recorder_) {
            recorder_->setFrameTarget(retainedTarget);
            recorder_->setPresentedSurface(drawable);
        }
        return result;
    }
    SurfaceRef damageSurface;
    // The moved pixels on their way: a copy cannot overlap its source.
    SurfaceRef moveSurface;
    std::array<int32_t, 2> moveOrigin{};
    DamageRegion surfaceClip;
    // One surface holds the whole region, and what no rectangle of it covers stays clear.
    PixelBounds surfaceBox{};
    if (drawClip_) {
        surfaceClip = damageSurfaceClip(*drawClip_, extent, root.renderScale);
        surfaceBox = surfaceClip.boundingBox();
        // The quads of `fwidth` and a gradient's dither then fall on the pixels of a full-frame draw at (0, 0).
        const int32_t step = surfaceStep(0, surfaceClip);
        surfaceBox.width += surfaceBox.x % step;
        surfaceBox.height += surfaceBox.y % step;
        surfaceBox.x -= surfaceBox.x % step;
        surfaceBox.y -= surfaceBox.y % step;
        const uint64_t extentArea = uint64_t(std::max(0, extent.width)) * uint64_t(std::max(0, extent.height));
        if (surfaceClip.rectArea() * 4 < extentArea * 3) {
            damageSurface = backend.acquireFrameSurface(static_cast<size_t>(surfaceBox.width), static_cast<size_t>(surfaceBox.height));
        }
        if (damageSurface && move) {
            moveSurface = backend.acquireMoveSurface(move->region, moveOrigin);
            if (!moveSurface) {
                backend.releaseFrameSurface(std::exchange(damageSurface, nullptr));
            }
        }
        if (!damageSurface) {
            drawClip_.reset();
        }
    }
    // Before anything is prepared for a node, so that a frame costs what it draws.
    if (drawClip_) {
        cullNodesOutside(surfaceClip);
    } else if (extent == scene_.frameExtent()) {
        cullNodesOutside(DamageRegion(extent));
    }

    prepareContentResources(root, backend.contents());
    // Composition contexts depend on geometry and the raster cache only; they come before the
    // atlases, which take only what the frame draws, and of a content rendered by region what its draws read.
    const bool isFloat = drawable && drawable->description().format == PixelFormat::RGBA16Float;
    prepareRasterCache(static_cast<uint64_t>(root.drawablePixelSize.width * root.drawablePixelSize.height) * (isFloat ? 8 : 4));
    backend.beginComposition();
    prepareCompositionContexts(root, backend.traversal());
    admitContents(backend.contents());
    announceContents(backend.contents());
    result.prepared = backend.clock();
    updateAtlases(root, backend.contents());
    result.atlased = backend.clock();

    if (metrics) {
        metrics->damageDrawnPixels = drawClip_ ? drawClip_->rectArea() : uint64_t(extent.width) * uint64_t(extent.height);
        metrics->movedPixels = moveSurface ? uint64_t(move->region.width) * uint64_t(move->region.height) : 0;
        metrics->culledLayers = (uint64_t)std::count(culledNodes_.begin(), culledNodes_.end(), true);
    }

    // Sources before consumers (`executionOrder`): each node's entries, a reused raster published
    // again, and the entries filter sources read.
    for (const auto node : scene_.composition().executionOrder) {
        if (node < culledNodes_.size() && culledNodes_[node]) {
            results_[node].clear();
            continue;
        }
        if (context(node) && !reusesRaster(node)) {
            results_[node] = renderContentsForLayer(node, backend.traversal());
        }
        if (const auto &cached = cachedRasters_[node] ? cachedRasters_[node] : cachedProjectionBases_[node]) {
            RenderContext local = *context(node);
            if (scene_.composition().nodes[node].projected) {
                local.mapping = {};
                local.clipRect.reset();
                local.targetBounds.reset();
            }
            if (const auto childContext = offscreenContextForLayer(node, local)) {
                // The copy runs in the node's raster context, made only when a copy is needed.
                std::unique_ptr<RasterExecution> execution;
                publishLayerOutput(node, cached, *childContext, [&](const OutputCopy &copy) {
                    if (!execution) {
                        execution = backend.traversal().rasterExecution(*childContext);
                    }
                    return execution->copyOutput(copy);
                });
            }
        }
        if (scene_.composition().nodes[node].hasConsumers && !results_[node].empty()) {
            sourceResults_.try_emplace(node, results_[node].front());
        }
    }
    ContentList contents = std::move(results_[0]);
    result.composited = backend.clock();

    if (retainedTarget) {
        // The frame is drawn into the retained target, which the backend copies into the drawable. A frame
        // that redraws its damage draws into a frame-sized surface of the pool, cleared, exactly as a whole
        // frame is drawn (its backdrops capture it at the frame's origin), and copies the drawn region into
        // the retained target; what lies outside the region is not read. Entries outside the region that
        // hold no surface of their own are left out (a backdrop group among them draws nothing).
        SurfaceRef target = retainedTarget;
        result.redrewDamage = drawClip_.has_value();
        if (drawClip_) {
            target = damageSurface;
            const double scale = root.renderScale;
            std::erase_if(contents, [&](const std::shared_ptr<RenderContent> &entry) {
                // A group drawn later makes its shadow then, and draws it past its frame.
                if (!entry || entry->pooled || entry->maskDraw || entry->referencedOutput || entry->transparentSourceClip ||
                    (entry->deferredGroup && scene_.nodes()[entry->deferredGroup->context.instance].hasImageShadow)) {
                    return false;
                }
                const Rect frame = standardized(entry->frame);
                const PixelBounds pixels{(int32_t)std::floor(frame.origin.x * scale) - 1, (int32_t)std::floor(frame.origin.y * scale) - 1,
                    (int32_t)std::ceil(frame.size.width * scale) + 3, (int32_t)std::ceil(frame.size.height * scale) + 3};
                return !surfaceClip.intersects(pixels);
            });
        }
        if (metrics) {
            metrics->frameTarget = reinterpret_cast<uintptr_t>(target ? target->backendObject() : nullptr);
        }
        if (recorder_) {
            recorder_->setFrameTarget(target);
            recorder_->setPresentedSurface(drawable);
        }
        CaptureTarget capture = {target, Size{root.drawablePixelSize.width, root.drawablePixelSize.height}, Point{}};
        capture.isFrameTarget = true;
        if (damageSurface) {
            capture.groupSurface = true;
            capture.surfaceRect = {
                surfaceBox.x,
                surfaceBox.y,
                surfaceBox.x + surfaceBox.width,
                surfaceBox.y + surfaceBox.height,
            };
        }
        backend.drawRootList(contents, target, backend.isSampleable(target) ? &capture : nullptr);
        releaseFrameSDFSurfaces(backend);
        if (moveSurface) {
            const PixelBounds &region = move->region;
            backend.copyFrameRegion(retainedTarget, {region.x - move->dx, region.y - move->dy}, moveSurface,
                {moveOrigin[0], moveOrigin[1], region.width, region.height});
            backend.copyFrameRegion(moveSurface, moveOrigin, retainedTarget, region);
            if (moveSurface != drawable) {
                backend.releaseFrameSurface(moveSurface);
            }
        }
        if (damageSurface) {
            // While a window changes size, the scene can end past the target: a copy that does not fit is left out
            // whole (`isValidBlitStep`).
            const auto &held = retainedTarget->description();
            const PixelBounds inside{0, 0, int32_t(held.allocatedWidth), int32_t(held.allocatedHeight)};
            for (const PixelBounds &damage : drawClip_->rects()) {
                const PixelBounds rect = intersectedPixelBounds(damage, inside);
                if (!isEmptyPixelBounds(rect)) {
                    backend.copyFrameRegion(damageSurface, {rect.x - surfaceBox.x, rect.y - surfaceBox.y}, retainedTarget, rect);
                }
            }
            backend.releaseFrameSurface(damageSurface);
        }
        retainedFrameValid_ = true;
        retainedFrameGeneration_ = backend.frameTargetGeneration();
        retainedFrameExtent_ = extent;
        result.target = retainedTarget;
        result.changed = drawClip_ && !lacking ? *drawClip_ : changed;
        if (moveSurface) {
            if (moveSurface == drawable) {
                result.shown = move->region;
                result.redrawn = result.changed;
            }
            result.changed.add(move->region);
        }
        return result;
    }

    // Backdrops sample the frame's target directly. When the drawable cannot be sampled the frame is
    // drawn into one full-frame target and copied once at the end.
    SurfaceRef target = drawable;
    const bool containsBackdrop = scene_.composition().nodes[0].containsBackdrop;
    if ((containsBackdrop || cornerMasksReadFrameTarget_) && !backend.isSampleable(drawable)) {
        if (SurfaceRef frameTarget = backend.frameTarget()) {
            target = frameTarget;
            if (metrics && !containsBackdrop) {
                metrics->cornerMaskFrameTargets += 1;
            }
        }
    }
    if (metrics) {
        metrics->frameTarget = reinterpret_cast<uintptr_t>(target ? target->backendObject() : nullptr);
    }
    // Record the frame target and presented surface for scheduling.
    if (recorder_) {
        recorder_->setFrameTarget(target);
        recorder_->setPresentedSurface(drawable);
    }
    CaptureTarget capture = {target, Size{root.drawablePixelSize.width, root.drawablePixelSize.height}, Point{}};
    capture.isFrameTarget = true;
    // Always drawn, so the target is cleared even when nothing remains.
    backend.drawRootList(contents, target, backend.isSampleable(target) ? &capture : nullptr);
    releaseFrameSDFSurfaces(backend);
    result.target = target;
    result.changed = changed;
    if (lacking) {
        retainedFrameValid_ = true;
        retainedFrameGeneration_ = backend.frameTargetGeneration();
        retainedFrameExtent_ = extent;
    }
    return result;
}

} // namespace lightmorph::rendering
