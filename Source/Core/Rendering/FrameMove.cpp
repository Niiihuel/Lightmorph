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

/// Adds what of `rect` lies outside `hole`.
void addOutside(DamageRegion &region, PixelBounds rect, PixelBounds hole) {
    hole = intersectedPixelBounds(rect, hole);
    if (isEmptyPixelBounds(hole)) {
        region.add(rect);
        return;
    }
    const int32_t below = hole.y + hole.height;
    const int32_t beside = hole.x + hole.width;
    region.add({rect.x, rect.y, rect.width, hole.y - rect.y});
    region.add({rect.x, below, rect.width, rect.y + rect.height - below});
    region.add({rect.x, hole.y, hole.x - rect.x, hole.height});
    region.add({beside, hole.y, rect.x + rect.width - beside, hole.height});
}

/// Whether the layer fills its bounds with one opaque color.
bool isOpaqueFill(const Layer &layer) {
    const auto *shape = dynamic_cast<const ShapeLayer *>(&layer);
    const auto color = shape ? shape->uniformFillColor() : std::nullopt;
    return color && color->alpha >= 1 && layer.opacity() >= 1;
}

} // namespace

SceneSnapshot::LayerShape SceneSnapshot::layerShape(const Layer &layer) {
    return {layer.localRevision(), layer.bounds(), layer.cornerRadii(), layer.cornerCurve(), layer.allowsGroupBlending()};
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
        if (bits & ~placement) {
            motion.changed = true;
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

    // An opaque background hides what lies beneath it, in this frame and in the last one.
    PixelBounds covered{};
    NodeID cover = 0;
    const auto considerBackground = [&](NodeID owner, bool moves) {
        const NodeID background = children_[owner].background;
        if (background == noNode || motions[background].changed || motions[background].unit ||
            motions[background].contents != (moves ? by : Shift{0, 0, true}) || !composition_.nodes[background].live ||
            !isOpaqueFill(*layers_[background])) {
            return;
        }
        auto rect = frameRect(layers_[background]->bounds(), frameTransforms_[background]);
        if (!rect) {
            return;
        }
        if (layers_[owner]->hasRoundedCorners()) {
            const auto radii = layers_[owner]->cornerRadii().values();
            const double radius = *std::max_element(radii.begin(), radii.end()) * kContinuousCornerExpansionUpperBound * frameTransforms_[owner][4];
            rect = Rect(rect->origin.x, rect->origin.y + radius, rect->size.width, std::max(rect->size.height - 2 * radius, 0.0));
        }
        PixelBounds pixels = innerPixels(*rect, frameExtent_);
        if (!moves) {
            pixels = intersectedPixelBounds(pixels, moved(pixels, by));
        }
        pixels = intersectedPixelBounds(pixels, move.region);
        if (int64_t(pixels.width) * pixels.height > int64_t(covered.width) * covered.height) {
            covered = pixels;
            cover = background;
        }
    };
    for (NodeID node = scope == noNode ? 0 : scope; node != noNode; node = nodes_[node].parent) {
        considerBackground(node, false);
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
            considerBackground(node, true);
        }
    }

    const PixelBounds region = move.region;
    DamageRegion &rest = move.rest;
    const auto inRegion = [&](PixelBounds rect) { return intersectedPixelBounds(rect, region); };
    const auto addStill = [&](NodeID node) {
        for (const PixelBounds rect : {inRegion(frameBounds_[node]), inRegion(moved(frameBounds_[node], by))}) {
            if (node <= cover) {
                addOutside(rest, rect, covered);
            } else {
                rest.add(rect);
            }
        }
    };
    const NodeID scopeEnd = scope == noNode ? 0 : subtreeEnd(scope);
    const auto clipOf = [&](NodeID node) { return scope != noNode && node > scope && node < scopeEnd ? outer : frameExtent_; };
    const auto addPrevious = [&](PixelBounds rect) {
        addOutside(rest, rect, region);
        rest.add(inRegion(moved(rect, by)));
    };
    for (NodeID node = 0; node < count; ++node) {
        const Motion &motion = motions[node];
        if (motion.insideUnit || !(motion.unit || draws(node)) || (!motion.changed && !composition_.nodes[node].live)) {
            continue;
        }
        if (inGroup(node)) {
            continue;
        }
        if (motion.unit ? motion.still && motion.steady : !motion.changed && motion.contents.isStill() && motion.steady) {
            addStill(node);
            continue;
        }
        rest.add(intersectedPixelBounds(frameBounds_[node], clipOf(node)));
        if (const NodeID old = previousNode(node); old != noNode) {
            addPrevious(intersectedPixelBounds(previous.bounds[old], clipOf(node)));
        }
    }
    for (const RemovedNode &removed : previous.removed) {
        addPrevious(intersectedPixelBounds(removed.bounds, removed.ancestor == scope ? outer : clipOf(removed.ancestor)));
    }
    addOutside(rest, intersectedPixelBounds(unitedPixelBounds(movedFrom, movedTo), outer), region);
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
