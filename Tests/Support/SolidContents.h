//
//  Created by ktiays on 2026/11/9.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include "Rendering/ContentAtlases.h"
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace lightmorphtest {

/// A content backend for frame tests: a layer named "content" has a content, prepared at its bounds'
/// size and drawn from a red solid fill; no other layer has one. Execution does nothing. With `calls`
/// set, each content source lookup (`preparationState`) appends "content <node>" (node from `nodeOf`)
/// and each atlas update appends "beginAtlasUpdate" and "endAtlasUpdate".
class SolidContents final : public lightmorph::rendering::ContentBackend {
public:
    std::vector<std::string> *calls = nullptr;
    std::function<size_t(const lightmorph::Layer *)> nodeOf;

    lightmorph::rendering::ContentHandle contentForLayer(const std::shared_ptr<lightmorph::Layer> &layer) override {
        if (!layer || layer->name() != std::optional<std::string>("content")) {
            return nullptr;
        }
        auto &handle = handles_[layer.get()];
        if (!handle) {
            handle = std::make_shared<const lightmorph::Layer *>(layer.get());
        }
        return handle;
    }
    lightmorph::Size preparedSize(const lightmorph::rendering::ContentHandle &content, double scale) override {
        const auto &bounds = layer(content)->bounds();
        return {bounds.size.width * scale, bounds.size.height * scale};
    }
    lightmorph::Size preparedRasterSize(const lightmorph::rendering::ContentHandle &content, double scale) override {
        return preparedSize(content, scale);
    }
    std::optional<lightmorph::Color> prepareSolidFill(const lightmorph::rendering::ContentHandle &) override {
        return lightmorph::Color{1, 0, 0, 1};
    }
    bool isImageContent(const lightmorph::rendering::ContentHandle &) override { return false; }
    bool requiresHighPrecisionTexture(const lightmorph::rendering::ContentHandle &) override { return false; }
    bool rendersRegions(const lightmorph::rendering::ContentHandle &) override { return false; }
    lightmorph::RenderState preparationState(const lightmorph::rendering::ContentHandle &content) override {
        if (calls && nodeOf) {
            calls->push_back("content " + std::to_string(nodeOf(layer(content))));
        }
        return lightmorph::RenderState::Ready;
    }
    bool rendersOpaque(const lightmorph::rendering::ContentHandle &) override { return false; }
    lightmorph::rendering::SurfaceRef standaloneSurface(const lightmorph::rendering::ContentHandle &, lightmorph::Size, const lightmorph::RenderContext &) override {
        return nullptr;
    }
    lightmorph::rendering::SurfaceRef acquireContentSurface(size_t, size_t, lightmorph::PixelFormat) override { return nullptr; }
    bool drawEncodedContent(const lightmorph::rendering::ContentHandle &, const lightmorph::rendering::EncodedContentDraw &) override {
        return false;
    }
    lightmorph::rendering::SurfaceRef allocateContentSurface(lightmorph::rendering::AtlasKind, size_t, size_t) override { return nullptr; }
    void clearRects(const lightmorph::rendering::SurfaceRef &, const std::vector<lightmorph::Rect> &) override {}
    void copyContentSurface(const lightmorph::rendering::SurfaceRef &, const lightmorph::rendering::SurfaceRef &) override {}
    bool moveWindowPixels(
        const lightmorph::rendering::SurfaceRef &,
        const lightmorph::rendering::SurfaceRef &,
        const lightmorph::Rect &,
        const lightmorph::Rect &,
        const lightmorph::Rect &
    ) override {
        return false;
    }
    void beginAtlasUpdate() override {
        if (calls) {
            calls->push_back("beginAtlasUpdate");
        }
    }
    void endAtlasUpdate() override {
        if (calls) {
            calls->push_back("endAtlasUpdate");
        }
    }
    void rasterize(
        const lightmorph::rendering::ContentHandle &,
        const lightmorph::rendering::SurfaceRef &,
        const lightmorph::Rect &,
        const std::optional<lightmorph::Rect> &,
        std::function<void(bool)> completion
    ) override {
        completion(false);
    }
    void retireSurface(const lightmorph::rendering::SurfaceRef &) override {}
    void traceAtlasRefresh(
        const lightmorph::rendering::ContentHandle &,
        const lightmorph::rendering::AtlasSlot &,
        const lightmorph::rendering::AtlasSlotRequest &,
        bool,
        bool
    ) override {}

private:
    static const lightmorph::Layer *layer(const lightmorph::rendering::ContentHandle &content) {
        return *static_cast<const lightmorph::Layer *const *>(content.get());
    }
    std::unordered_map<const lightmorph::Layer *, lightmorph::rendering::ContentHandle> handles_;
};

} // namespace lightmorphtest
