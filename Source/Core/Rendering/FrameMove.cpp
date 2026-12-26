//
//  Created by niihuel on 2026/12/26.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

// Content that moved by whole pixels, as a list that scrolls does, is on the last frame already. `frameMove` finds
// the largest group of layers that moved together and the region whose pixels can be copied from there, and keeps
// apart what a copy would get wrong: a layer that is not known to have moved with the group is drawn again.

#include "Rendering/ContinuousCorner.h"
#include "Rendering/RenderContentGeometry.h"
#include "Rendering/SceneSnapshot.h"
#include "Scene/ShapeLayer.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace ipr::rendering {

namespace {

/// How far something moved between two frames, when it only moved, and by whole pixels.
struct Shift {
    int32_t dx = 0;
    int32_t dy = 0;
    bool whole = false;

    bool operator==(const Shift &) const = default;
    bool isStill() const { return whole && dx == 0 && dy == 0; }
};

Shift shift(double dx, double dy) {
    // Room for the rounding of the positions, far below what a pixel's color shows.
    constexpr double tolerance = 1e-6;
    const double x = std::round(dx);
    const double y = std::round(dy);
    if (!(std::abs(dx - x) <= tolerance && std::abs(dy - y) <= tolerance && std::abs(x) < 1e6 && std::abs(y) < 1e6)) {
        return {};
    }
    return {static_cast<int32_t>(x), static_cast<int32_t>(y), true};
}

Shift shiftBetween(const ProjectionMatrix &from, const ProjectionMatrix &to) {
    for (const size_t index : {0, 1, 2, 3, 4, 5, 8}) {
        if (from[index] != to[index]) {
            return {};
        }
    }
    return shift(to[6] - from[6], to[7] - from[7]);
}

/// `rect` in frame pixels, when its sides stay parallel to the frame's.
std::optional<Rect> frameRect(const Rect &rect, const ProjectionMatrix &m) {
    if (m[1] != 0 || m[2] != 0 || m[3] != 0 || m[5] != 0 || m[8] != 1 || !(m[0] > 0) || !(m[4] > 0)) {
        return std::nullopt;
    }
    return Rect(m[0] * rect.origin.x + m[6], m[4] * rect.origin.y + m[7], m[0] * rect.size.width, m[4] * rect.size.height);
}

PixelBounds pixelsBetween(double left, double top, double right, double bottom, PixelBounds extent) {
    left = std::clamp(left, double(extent.x), double(extent.x + extent.width));
    right = std::clamp(right, left, double(extent.x + extent.width));
    top = std::clamp(top, double(extent.y), double(extent.y + extent.height));
    bottom = std::clamp(bottom, top, double(extent.y + extent.height));
    return {int32_t(left), int32_t(top), int32_t(right - left), int32_t(bottom - top)};
}

/// The pixels `rect` covers whole.
PixelBounds innerPixels(const Rect &rect, PixelBounds extent) {
    constexpr double tolerance = 1e-6;
    return pixelsBetween(std::ceil(rect.origin.x - tolerance), std::ceil(rect.origin.y - tolerance),
        std::floor(rect.origin.x + rect.size.width + tolerance), std::floor(rect.origin.y + rect.size.height + tolerance), extent);
}

/// The pixels `rect` reaches, and one more for what antialiasing adds.
PixelBounds outerPixels(const Rect &rect, PixelBounds extent) {
    return pixelsBetween(std::floor(rect.origin.x) - 1, std::floor(rect.origin.y) - 1,
        std::ceil(rect.origin.x + rect.size.width) + 1, std::ceil(rect.origin.y + rect.size.height) + 1, extent);
}

PixelBounds moved(PixelBounds rect, Shift by) {
    return {rect.x + by.dx, rect.y + by.dy, rect.width, rect.height};
}

/// Calls `body` with the parts of `rect` that lie outside `hole`.
template <class Body>
void forEachOutside(PixelBounds rect, PixelBounds hole, const Body &body) {
    hole = intersectedPixelBounds(rect, hole);
    if (isEmptyPixelBounds(hole)) {
        hole = {rect.x, rect.y, rect.width, 0};
    }
    const int32_t below = hole.y + hole.height;
    const int32_t beside = hole.x + hole.width;
    for (const PixelBounds part : {
             PixelBounds{rect.x, rect.y, rect.width, hole.y - rect.y},
             PixelBounds{rect.x, below, rect.width, rect.y + rect.height - below},
             PixelBounds{rect.x, hole.y, hole.x - rect.x, hole.height},
             PixelBounds{beside, hole.y, rect.x + rect.width - beside, hole.height},
         }) {
        if (!isEmptyPixelBounds(part)) {
            body(part);
        }
    }
}

} // namespace

SceneSnapshot::LayerShape SceneSnapshot::layerShape(const Layer &layer) {
    const auto *shape = dynamic_cast<const ShapeLayer *>(&layer);
    return {layer.localRevision(), layer.bounds(), layer.cornerRadii(), layer.cornerCurve(), layer.allowsGroupBlending(),
        shape ? shape->uniformFillColor() : std::nullopt};
}

void SceneSnapshot::keepLayerShapes() {
    if (layers_.empty()) {
        return;
    }
    if (std::exchange(shapesComplete_, true) && shapes_.size() == layers_.size()) {
        for (const NodeID node : recomputedNodeList_) {
            shapes_[node] = layerShape(*layers_[node]);
        }
        return;
    }
    shapes_.resize(layers_.size());
    for (NodeID node = 0; node < layers_.size(); ++node) {
        shapes_[node] = layerShape(*layers_[node]);
    }
}

std::optional<FrameMove> SceneSnapshot::frameMove() const {
    const size_t count = nodes_.size();
    const uint64_t frameArea = uint64_t(std::max(frameExtent_.width, 0)) * uint64_t(std::max(frameExtent_.height, 0));
    // A small change is drawn sooner than it is looked into.
    if (!previousFrame_ || fullDamage_ || recursivePortal_ || composition_.nodes.size() != count ||
        previousFrame_->changes.size() != count || damage_.rectArea() * 16 < frameArea) {
        return std::nullopt;
    }
    const PreviousFrame &previous = *previousFrame_;
    const auto previousNode = [&](NodeID node) {
        const NodeID match = previous.matches.empty() ? node : previous.matches[node];
        return match < previous.bounds.size() && match < shapes_.size() ? match : noNode;
    };
    // A node whose result is not that of its sublayers at the same pixels is looked at as a whole.
    const auto isUnit = [&](NodeID node) {
        const SceneNode &flags = nodes_[node];
        const CompositionNode &entry = composition_.nodes[node];
        return flags.hasIndirectBackdropInput() || flags.drawsVibrantCoverage || flags.blendsSubtree || flags.groupsBlending ||
               flags.drawsBackdropMesh || entry.projected || entry.meshed || entry.hasConsumers ||
               flags.transformClass == TransformClass::Projected;
    };
    const auto draws = [&](NodeID node) {
        const SceneNode &flags = nodes_[node];
        return flags.hasContent || flags.hasGradient || flags.hasShadow || flags.hasRasterizer;
    };

    struct Motion {
        /// What the node draws, or how it draws its sublayers, may have changed.
        bool changed = false;
        /// All that changed is where a fill of one color ends.
        bool resizedFill = false;
        bool unit = false;
        bool insideUnit = false;
        /// Nothing in the subtree changed or moved.
        bool still = true;
        /// Every layer above that clips the node stayed where it was.
        bool steady = true;
        Shift contents;
        /// Of the bounds, which a new origin leaves in place while the sublayers move.
        Shift clip;
        /// The closest layer above that clips the node and did not move with the group.
        NodeID scope = noNode;
    };
    std::vector<Motion> motions(count);
    std::map<std::pair<int32_t, int32_t>, uint64_t> areas;
    const auto area = [&](NodeID node) {
        return uint64_t(std::max(frameBounds_[node].width, 0)) * uint64_t(std::max(frameBounds_[node].height, 0));
    };
    constexpr uint8_t content = changeBit(LayerChange::Content);
    constexpr uint8_t placement = changeBit(LayerChange::Layout) | changeBit(LayerChange::Hierarchy) | changeBit(LayerChange::Attachment);
    for (NodeID node = 0; node < count; ++node) {
        Motion &motion = motions[node];
        const NodeID parent = nodes_[node].parent;
        const NodeID old = previousNode(node);
        motion.unit = isUnit(node);
        if (parent != noNode) {
            const Motion &above = motions[parent];
            motion.insideUnit = above.unit || above.insideUnit;
            motion.steady = above.steady && (!nodes_[parent].clipsToBounds || above.clip.isStill());
            motion.changed = above.changed;
        }
        if (old == noNode) {
            motion.changed = true;
        }
        if (motion.changed) {
            motion.still = false;
            continue;
        }
        const uint8_t bits = previous.changes[node];
        motion.contents = shiftBetween(previous.transforms[old], frameTransforms_[node]);
        motion.clip = motion.contents;
        if (bits & ~(placement | content)) {
            motion.changed = true;
        } else if (bits & content) {
            motion.changed = true;
            const LayerShape now = layerShape(*layers_[node]);
            const LayerShape &before = shapes_[old];
            motion.resizedFill = !motion.unit && now.fill && now.fill == before.fill && children_[node].sublayers.empty() &&
                                 !nodes_[node].hasShadow && !now.radii.hasRoundedCorners() && !before.radii.hasRoundedCorners();
        } else if (bits & changeBit(LayerChange::Layout)) {
            const LayerShape now = layerShape(*layers_[node]);
            const LayerShape &before = shapes_[old];
            if (motion.unit || draws(node)) {
                motion.changed = now.localRevision != before.localRevision;
            } else if (now.allowsGroupBlending != before.allowsGroupBlending) {
                motion.changed = true;
            } else if (nodes_[node].clipsToBounds && now.localRevision != before.localRevision) {
                const auto from = frameRect(before.bounds, previous.transforms[old]);
                const auto to = frameRect(now.bounds, frameTransforms_[node]);
                motion.changed = !from || !to || now.bounds.size != before.bounds.size || now.radii != before.radii || now.curve != before.curve;
                if (!motion.changed) {
                    motion.clip = shift(to->origin.x - from->origin.x, to->origin.y - from->origin.y);
                }
            }
        }
        motion.still = !motion.changed && bits == 0 && motion.contents.isStill() && previous.bounds[old] == frameBounds_[node];
        if (!motion.changed && !motion.unit && !motion.insideUnit && draws(node) && composition_.nodes[node].live &&
            motion.contents.whole && !motion.contents.isStill()) {
            areas[{motion.contents.dx, motion.contents.dy}] += area(node);
        }
    }
    if (areas.empty()) {
        return std::nullopt;
    }
    const auto larger = [](const auto &a, const auto &b) { return a.second < b.second; };
    const auto offset = std::max_element(areas.begin(), areas.end(), larger)->first;
    const Shift by{offset.first, offset.second, true};

    const auto belongs = [&](const Motion &motion) { return !motion.changed && motion.contents == by; };
    std::map<NodeID, uint64_t> scopes;
    for (NodeID node = 0; node < count; ++node) {
        Motion &motion = motions[node];
        if (const NodeID parent = nodes_[node].parent; parent != noNode) {
            motion.scope = nodes_[parent].clipsToBounds && motions[parent].clip != by ? parent : motions[parent].scope;
        }
        if (belongs(motion) && !motion.unit && !motion.insideUnit && draws(node) && composition_.nodes[node].live) {
            scopes[motion.scope] += area(node);
        }
    }
    const NodeID scope = std::max_element(scopes.begin(), scopes.end(), larger)->first;
    for (NodeID node = count; node-- > 0;) {
        if (const NodeID parent = nodes_[node].parent; !motions[node].still && parent != noNode) {
            motions[parent].still = false;
        }
        // Whoever reads a source draws it at a place of its own.
        if (composition_.nodes[node].hasConsumers && !motions[node].still) {
            return std::nullopt;
        }
    }

    // What clips the group stayed where it was, and shows whole pixels of it.
    PixelBounds inner = frameExtent_;
    PixelBounds outer = frameExtent_;
    const auto forEachCorner = [&](NodeID node, const auto &body) {
        const auto rounded = layers_[node]->hasRoundedCorners() ? roundedClipOfLayer(*layers_[node], {}) : std::nullopt;
        for (size_t corner = 0; rounded && corner < 4; ++corner) {
            const auto square = frameRect(roundedClipCornerSquare(*rounded, corner), frameTransforms_[node]);
            if (square && square->size.width > 0) {
                body(outerPixels(*square, frameExtent_));
            }
        }
    };
    std::vector<PixelBounds> corners;
    for (NodeID node = scope; node != noNode; node = nodes_[node].parent) {
        if (!nodes_[node].clipsToBounds) {
            continue;
        }
        const auto rect = frameRect(layers_[node]->bounds(), frameTransforms_[node]);
        if (!rect || !motions[node].clip.isStill()) {
            return std::nullopt;
        }
        inner = intersectedPixelBounds(inner, innerPixels(*rect, frameExtent_));
        outer = intersectedPixelBounds(outer, outerPixels(*rect, frameExtent_));
        forEachCorner(node, [&](PixelBounds corner) { corners.push_back(corner); });
    }
    PixelBounds movedFrom{};
    PixelBounds movedTo{};
    const auto inGroup = [&](NodeID node) { return belongs(motions[node]) && !motions[node].unit && motions[node].scope == scope; };
    for (NodeID node = 0; node < count; ++node) {
        if (inGroup(node) && !motions[node].insideUnit && draws(node) && composition_.nodes[node].live) {
            movedFrom = unitedPixelBounds(movedFrom, previous.bounds[previousNode(node)]);
            movedTo = unitedPixelBounds(movedTo, frameBounds_[node]);
        }
    }
    FrameMove move;
    move.dx = by.dx;
    move.dy = by.dy;
    move.region = intersectedPixelBounds(intersectedPixelBounds(inner, moved(inner, by)), movedTo);
    if (isEmptyPixelBounds(move.region)) {
        return std::nullopt;
    }

    // The pixels a fill of one color covers whole, round corners left out: in the last frame and in this one.
    const auto filledPixels = [&](NodeID node) -> std::pair<PixelBounds, PixelBounds> {
        const auto filled = [&](const LayerShape &shape, const ProjectionMatrix &transform) {
            const auto radii = shape.radii.values();
            const double radius = *std::max_element(radii.begin(), radii.end()) * kContinuousCornerExpansionUpperBound;
            const Rect &bounds = shape.bounds;
            const auto rect = frameRect(
                Rect(bounds.origin.x, bounds.origin.y + radius, bounds.size.width, std::max(bounds.size.height - 2 * radius, 0.0)), transform);
            return rect ? innerPixels(*rect, frameExtent_) : PixelBounds{};
        };
        const NodeID old = previousNode(node);
        return {filled(shapes_[old], previous.transforms[old]), filled(layerShape(*layers_[node]), frameTransforms_[node])};
    };
    // An opaque background hides what lies beneath it, in this frame and in the last one.
    PixelBounds covered{};
    NodeID cover = 0;
    const auto considerBackground = [&](NodeID owner) {
        const NodeID background = children_[owner].background;
        if (background == noNode || motions[background].unit || !composition_.nodes[background].live || nodes_[background].translucent ||
            (motions[background].changed && !motions[background].resizedFill)) {
            return;
        }
        const auto fill = shapes_[previousNode(background)].fill;
        if (!fill || fill->alpha < 1) {
            return;
        }
        const auto [before, now] = filledPixels(background);
        const PixelBounds pixels = intersectedPixelBounds(intersectedPixelBounds(now, moved(before, by)), move.region);
        if (int64_t(pixels.width) * pixels.height > int64_t(covered.width) * covered.height) {
            covered = pixels;
            cover = background;
        }
    };
    for (NodeID node = scope == noNode ? 0 : scope; node != noNode; node = nodes_[node].parent) {
        considerBackground(node);
        if (nodes_[node].translucent) {
            // What it holds covers nothing below it.
            covered = {};
        }
    }
    const auto isOpaque = [&](NodeID node) {
        while (node != noNode && !nodes_[node].translucent) {
            node = nodes_[node].parent;
        }
        return node == noNode;
    };
    for (NodeID node = 1; node < count; ++node) {
        const NodeID parent = nodes_[node].parent;
        const bool leads = !motions[node].insideUnit && inGroup(node) && motions[node].clip == by && !belongs(motions[parent]);
        if (leads && isOpaque(node)) {
            considerBackground(node);
        }
    }

    const PixelBounds region = move.region;
    DamageRegion &rest = move.rest;
    const auto inRegion = [&](PixelBounds rect) { return intersectedPixelBounds(rect, region); };
    const auto draw = [&](PixelBounds rect) { rest.add(rect); };
    // What `node` changes of the moved pixels: `rect` but for `same`, unless the cover hides it.
    const auto drawInRegion = [&](NodeID node, PixelBounds rect, PixelBounds same = {}) {
        forEachOutside(inRegion(rect), same, [&](PixelBounds part) { forEachOutside(part, node <= cover ? covered : PixelBounds{}, draw); });
    };
    const auto drawAround = [&](PixelBounds rect, PixelBounds same = {}) {
        forEachOutside(rect, region, [&](PixelBounds part) { forEachOutside(part, same, draw); });
    };
    const NodeID scopeEnd = scope == noNode ? 0 : subtreeEnd(scope);
    const auto clipOf = [&](NodeID node) { return scope != noNode && node >= scope && node < scopeEnd ? outer : frameExtent_; };
    for (NodeID node = 0; node < count; ++node) {
        const Motion &motion = motions[node];
        if (motion.insideUnit || !(motion.unit || draws(node)) || (!motion.changed && !composition_.nodes[node].live)) {
            continue;
        }
        if (inGroup(node)) {
            continue;
        }
        if (motion.unit ? motion.still && motion.steady : !motion.changed && motion.contents.isStill() && motion.steady) {
            drawInRegion(node, frameBounds_[node]);
            drawInRegion(node, moved(frameBounds_[node], by));
            continue;
        }
        PixelBounds sameMoved{};
        PixelBounds same{};
        // Within the clips that hold the group, a pixel that shows the fill showed it where it comes from.
        const bool sharesClips = motion.scope == noNode || motion.scope == scope ||
                                 (scope != noNode && motion.scope < scope && scope < subtreeEnd(motion.scope));
        if (motion.resizedFill && motion.steady && sharesClips) {
            const auto [before, now] = filledPixels(node);
            sameMoved = intersectedPixelBounds(now, moved(before, by));
            same = intersectedPixelBounds(now, before);
        }
        // A clip leaves the shadow of its own layer whole.
        const PixelBounds clip = node == scope ? frameExtent_ : clipOf(node);
        const PixelBounds now = intersectedPixelBounds(frameBounds_[node], clip);
        drawInRegion(node, now, sameMoved);
        drawAround(now, same);
        if (const NodeID old = previousNode(node); old != noNode) {
            const PixelBounds before = intersectedPixelBounds(previous.bounds[old], clip);
            drawInRegion(node, moved(before, by), sameMoved);
            drawAround(before, same);
        }
    }
    for (const RemovedNode &removed : previous.removed) {
        const PixelBounds before = intersectedPixelBounds(removed.bounds, clipOf(removed.ancestor));
        rest.add(inRegion(moved(before, by)));
        drawAround(before);
    }
    drawAround(intersectedPixelBounds(unitedPixelBounds(movedFrom, movedTo), outer));
    for (const PixelBounds &corner : corners) {
        // How a round corner clips depends on which layers reach it (`FrameBuilder::cullNodesOutside`).
        rest.add(corner);
        rest.add(inRegion(moved(corner, by)));
    }
    if ((by.dx | by.dy) & 1) {
        // A round corner's coverage takes derivatives over blocks of two by two pixels, which an odd distance
        // cuts elsewhere. The corners of a list's rows line up, and are drawn by the strips they lie in.
        std::map<std::pair<int32_t, int32_t>, PixelBounds> columns;
        std::map<std::pair<int32_t, int32_t>, PixelBounds> lines;
        for (NodeID node = 0; node < count; ++node) {
            if (nodes_[node].clipsRoundedBounds && inGroup(node) && !motions[node].insideUnit && composition_.nodes[node].live) {
                forEachCorner(node, [&](PixelBounds corner) {
                    if (const PixelBounds seen = inRegion(corner); !isEmptyPixelBounds(seen)) {
                        PixelBounds &column = columns[{corner.x, corner.width}];
                        column = unitedPixelBounds(column, seen);
                        PixelBounds &line = lines[{corner.y, corner.height}];
                        line = unitedPixelBounds(line, seen);
                    }
                });
            }
        }
        for (const auto &[place, strip] : columns.size() <= lines.size() ? columns : lines) {
            rest.add(strip);
        }
    }
    rest.intersect(frameExtent_);
    return move;
}

} // namespace ipr::rendering
