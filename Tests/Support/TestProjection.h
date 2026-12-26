//
//  Created by ktiays on 2026/11/9.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include "Rendering/FrameBuilder.h"
#include "Support/TestDrawList.h"
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace lightmorphtest {

/// A projection backend for frame tests: surfaces come from `surfaces` at their requested size, and
/// each call appends to `calls` ("surface <w>x<h>", "mip <w>x<h>", "mip chain", "release",
/// "projection", "mesh", "list <n>", "group", "solid"); the last projection draw goes to `lastDraw` when given,
/// the last mesh draw to `lastMeshDraw`, with the attribution each was recorded under.
/// With `recorder`, the attribution a projection draw is recorded under goes to `projectionReason`.
class TestProjection final : public lightmorph::rendering::ProjectionBackend {
public:
    TestProjection(
        lightmorph::rendering::SurfaceRegistry &surfaces,
        std::vector<std::string> &calls,
        std::optional<lightmorph::rendering::ProjectionDraw> *lastDraw = nullptr,
        const lightmorph::rendering::FrameRecorder *recorder = nullptr,
        lightmorph::RenderPassReason *projectionReason = nullptr,
        std::optional<lightmorph::rendering::MeshDraw> *lastMeshDraw = nullptr,
        lightmorph::RenderPassReason *meshReason = nullptr
    ) : surfaces_(surfaces), calls_(calls), lastDraw_(lastDraw), recorder_(recorder), projectionReason_(projectionReason),
        lastMeshDraw_(lastMeshDraw), meshReason_(meshReason) {}

    bool drawable = true;

    lightmorph::rendering::SurfaceRef acquireSurface(size_t width, size_t height, const lightmorph::RenderContext &) override {
        calls_.push_back("surface " + std::to_string(width) + "x" + std::to_string(height));
        return add(width, height, 1);
    }
    lightmorph::rendering::SurfaceRef acquireMipmappedSurface(size_t width, size_t height, const lightmorph::rendering::SurfaceRef &, const lightmorph::RenderContext &) override {
        calls_.push_back("mip " + std::to_string(width) + "x" + std::to_string(height));
        return add(width, height, 4);
    }
    void encodeMipmapChain(std::vector<lightmorph::rendering::BlitStep>, size_t, size_t, const lightmorph::rendering::SurfaceRef &, const lightmorph::RenderContext &) override {
        calls_.push_back("mip chain");
    }
    void releaseSurface(const lightmorph::rendering::SurfaceRef &, const lightmorph::RenderContext &) override { calls_.push_back("release"); }
    bool canDrawProjection(const lightmorph::RenderContext &) override { return drawable; }
    void drawProjection(const lightmorph::rendering::SurfaceRef &, const lightmorph::rendering::ProjectionDraw &draw, const lightmorph::RenderContext &) override {
        if (recorder_ && projectionReason_) {
            *projectionReason_ = recorder_->attribution().reason;
        }
        calls_.push_back("projection");
        if (lastDraw_) {
            *lastDraw_ = draw;
        }
    }
    bool canDrawMesh(const lightmorph::RenderContext &) override { return drawable; }
    void drawMesh(const lightmorph::rendering::SurfaceRef &, const lightmorph::rendering::MeshDraw &draw, const lightmorph::RenderContext &) override {
        if (recorder_ && meshReason_) {
            *meshReason_ = recorder_->attribution().reason;
        }
        calls_.push_back("mesh");
        if (lastMeshDraw_) {
            *lastMeshDraw_ = draw;
        }
    }
    void drawList(const lightmorph::rendering::ContentList &contents, const lightmorph::rendering::SurfaceRef &, const lightmorph::rendering::CaptureTarget *, const lightmorph::RenderContext &) override {
        calls_.push_back("list " + std::to_string(contents.size()));
    }
    std::unique_ptr<lightmorph::rendering::DrawListBackend> groupLists(const lightmorph::RenderContext &context) override {
        calls_.push_back("group");
        return std::make_unique<TestDrawList>(context, surfaces_, calls_);
    }
    std::shared_ptr<lightmorph::rendering::RenderContent> materializeSolidFill(
        const std::shared_ptr<lightmorph::rendering::RenderContent> &content,
        const lightmorph::RenderContext &
    ) override {
        if (!content || !content->solidColor) {
            return content;
        }
        calls_.push_back("solid");
        auto result = std::make_shared<lightmorph::rendering::RenderContent>(*content);
        result->solidColor.reset();
        result->surface = add(512, 512, 1);
        result->atlasRect = result->sampleRect = {0, 0, 1, 1};
        return result;
    }
    lightmorph::rendering::SurfaceRef errorSurface() override { return nullptr; }
    lightmorph::FrameMetrics *frameMetrics() override { return nullptr; }
    void traceCaptureMap(
        const lightmorph::rendering::DeferredGroup &,
        const lightmorph::rendering::CaptureTarget &,
        size_t,
        const lightmorph::Rect &,
        const std::shared_ptr<lightmorph::rendering::RenderContent> &,
        double
    ) override {}

private:
    lightmorph::rendering::SurfaceRef add(size_t width, size_t height, uint32_t levels) {
        lightmorph::rendering::SurfaceDescription description;
        description.requestedWidth = description.allocatedWidth = width;
        description.requestedHeight = description.allocatedHeight = height;
        description.mipmapLevelCount = levels;
        description.lifetime = lightmorph::rendering::SurfaceLifetime::frame;
        return surfaces_.add(description, std::make_shared<int>(0));
    }

    lightmorph::rendering::SurfaceRegistry &surfaces_;
    std::vector<std::string> &calls_;
    std::optional<lightmorph::rendering::ProjectionDraw> *lastDraw_;
    const lightmorph::rendering::FrameRecorder *recorder_;
    lightmorph::RenderPassReason *projectionReason_;
    std::optional<lightmorph::rendering::MeshDraw> *lastMeshDraw_;
    lightmorph::RenderPassReason *meshReason_;
};

} // namespace lightmorphtest
