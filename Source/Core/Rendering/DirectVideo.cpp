//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

// A video that nothing covers need not be drawn: the display can take its picture from where the decoder left it.
// `directVideo` finds it, and leaves out all that would show it otherwise than drawing does.

#include "Rendering/BackdropCapture.h"
#include "Rendering/FrameRects.h"
#include "Rendering/RenderContentGeometry.h"
#include "Rendering/SceneSnapshot.h"
#include "Rendering/VideoPresenter.h"
#include "Scene/ImageContent.h"

namespace lightmorph::rendering {

namespace {

const VideoFrame *videoOf(const Layer &layer) {
    const auto content = std::dynamic_pointer_cast<const ImageContent>(layer.content());
    return content && content->source() ? content->source()->videoFrame() : nullptr;
}

/// `rect`, when its sides lie between pixels: one that crosses a pixel is drawn with a coverage that no display gives.
std::optional<PixelBounds> wholePixels(const std::optional<Rect> &rect) {
    constexpr double tolerance = 1.0 / 64;
    const auto isWhole = [](double value) { return std::abs(value - std::round(value)) <= tolerance && std::abs(value) < 1e6; };
    if (!rect || !isWhole(rect->origin.x) || !isWhole(rect->origin.y) || !isWhole(rect->size.width) || !isWhole(rect->size.height)) {
        return std::nullopt;
    }
    return PixelBounds{int32_t(std::lround(rect->origin.x)), int32_t(std::lround(rect->origin.y)), int32_t(std::lround(rect->size.width)),
        int32_t(std::lround(rect->size.height))};
}

} // namespace

std::optional<DirectVideo> SceneSnapshot::directVideo() const {
    const size_t count = nodes_.size();
    // What shows the output of another layer is a node like any other here, and the layer it shows has consumers.
    if (recursivePortal_ || composition_.nodes.size() != count || layers_.size() != count) {
        return std::nullopt;
    }
    const auto isPlain = [&](NodeID node) {
        const SceneNode &flags = nodes_[node];
        const CompositionNode &entry = composition_.nodes[node];
        return !flags.hasIndirectBackdropInput() && !flags.drawsVibrantCoverage && !flags.blendsSubtree && !flags.groupsBlending &&
               !flags.drawsBackdropMesh && !flags.translucent && !entry.projected && !entry.meshed && !entry.hasConsumers;
    };
    const auto draws = [&](NodeID node) {
        const SceneNode &flags = nodes_[node];
        return flags.hasContent || flags.hasGradient || flags.hasShadow || flags.hasRasterizer || flags.hasIndirectBackdropInput();
    };
    // What only others read, as the shapes of a glass, shows nothing of its own: they do, in their bounds.
    const auto isShown = [&](NodeID node) {
        for (; node != noNode; node = nodes_[node].parent) {
            if (!(opacity(node) > 0) || (node != 0 && !compositesInParent(node))) {
                return false;
            }
        }
        return true;
    };

    // Of several videos, only one that is drawn last can be alone.
    NodeID video = noNode;
    for (NodeID node = count; node-- > 0 && video == noNode;) {
        if (nodes_[node].hasContent && composition_.nodes[node].live && !failed_[node] && videoOf(*layers_[node])) {
            video = node;
        }
    }
    if (video == noNode || !isShown(video) || nodes_[video].hasShadow || nodes_[video].hasGradient) {
        return std::nullopt;
    }
    const auto &content = geometry(video).contentRect;
    const auto picture = content.kind == ProjectionBoundsKind::Finite ? frameRect(content.rect, frameTransforms_[video]) : std::nullopt;
    if (!picture) {
        return std::nullopt;
    }
    // The sides that are cut off can be anywhere.
    std::optional<Rect> part = intersection(*picture, {double(frameExtent_.x), double(frameExtent_.y), double(frameExtent_.width), double(frameExtent_.height)});
    for (NodeID node = video; node != noNode; node = nodes_[node].parent) {
        if (!isPlain(node)) {
            return std::nullopt;
        }
        if (nodes_[node].clipsToBounds) {
            const auto clip = frameRect(layers_[node]->bounds(), frameTransforms_[node]);
            part = clip && part ? intersection(*part, *clip) : std::nullopt;
        }
    }
    const auto seen = wholePixels(part);
    if (!seen || isEmptyPixelBounds(*seen)) {
        return std::nullopt;
    }
    const DirectVideo result{video, *picture, *seen};
    for (NodeID node = video; node != noNode; node = nodes_[node].parent) {
        const auto rounded = nodes_[node].clipsToBounds && layers_[node]->hasRoundedCorners() ? roundedClipOfLayer(*layers_[node], {}) : std::nullopt;
        for (size_t corner = 0; rounded && corner < 4; ++corner) {
            const auto square = frameRect(roundedClipCornerSquare(*rounded, corner), frameTransforms_[node]);
            if (!square || (square->size.width > 0 && !isEmptyPixelBounds(intersectedPixelBounds(outerPixels(*square, frameExtent_), result.seen)))) {
                return std::nullopt;
            }
        }
    }
    for (NodeID node = video + 1; node < count; ++node) {
        if (!composition_.nodes[node].live || !draws(node) || !isShown(node)) {
            continue;
        }
        // The frame's bounds have a pixel more around them, for the edges that are not on whole ones.
        const auto &box = geometry(node).boundingBox;
        const auto exact = isPlain(node) && !nodes_[node].hasShadow && box.kind == ProjectionBoundsKind::Finite
                               ? wholePixels(frameRect(box.rect, frameTransforms_[node]))
                               : std::nullopt;
        PixelBounds above = exact.value_or(frameBounds_[node]);
        if (nodes_[node].capturesBackdrop && !isEmptyPixelBounds(above)) {
            // It also shows what its capture reads around it, which it takes from what is drawn.
            const auto &state = backdropState(node);
            if (!state) {
                return std::nullopt;
            }
            const int32_t reach = backdropSamplingOutset(std::clamp(state->group->scale(), 0.01f, 1.0f));
            const PixelBounds read = state->rootBounds;
            above = unitedPixelBounds(above, {read.x - reach, read.y - reach, read.width + 2 * reach, read.height + 2 * reach});
        }
        if (!isEmptyPixelBounds(intersectedPixelBounds(above, result.seen))) {
            return std::nullopt;
        }
    }
    return result;
}

void VideoPresentation::setPresenter(std::shared_ptr<VideoPresenter> presenter) {
    if (presenter_) {
        presenter_->hide();
    }
    presenter_ = std::move(presenter);
    shown_.reset();
}

void VideoPresentation::update(const SceneSnapshot &scene, double renderScale) {
    if (!presenter_) {
        return;
    }
    shown_.reset();
    if (const auto direct = scene.directVideo()) {
        const auto &layer = scene.layers()[direct->node];
        const auto content = std::static_pointer_cast<ImageContent>(layer->content());
        if (presenter_->show(content->source(), direct->picture, direct->seen)) {
            shown_ = layer;
            picture_ = direct->picture;
            part_ = direct->seen;
            size_ = content->contentSize(renderScale);
        }
    }
    if (shown_.expired()) {
        presenter_->hide();
    }
}

bool VideoPresentation::presentNextPicture(const SceneSnapshot &scene, double renderScale) {
    const auto layer = shown_.lock();
    if (!layer || !scene.changesOnlyContent(*layer) || !videoOf(*layer)) {
        return false;
    }
    const auto content = std::static_pointer_cast<ImageContent>(layer->content());
    if (content->contentSize(renderScale) != size_ || !presenter_->show(content->source(), picture_, part_)) {
        return false;
    }
    presenter_->present();
    return true;
}

} // namespace lightmorph::rendering
