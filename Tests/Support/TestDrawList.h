//
//  Created by ktiays on 2026/11/9.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include "Rendering/FrameBuilder.h"
#include <memory>
#include <string>
#include <vector>

namespace lightmorphtest {

/// A raster's execution for frame tests: pooled surfaces from `surfaces` at their requested size, no
/// filter or field drawn, each draw list appended to `calls` ("raster list <n>").
class TestRaster final : public lightmorph::rendering::RasterExecution {
public:
    TestRaster(const lightmorph::RenderContext &context, lightmorph::rendering::SurfaceRegistry &surfaces, std::vector<std::string> &calls)
        : context_(context), surfaces_(surfaces), calls_(calls) {}

    const lightmorph::RenderContext &context() const override { return context_; }
    std::optional<lightmorph::rendering::FilterOutput> applyFilter(const std::shared_ptr<lightmorph::Filter> &, const lightmorph::rendering::FilterInputs &) override {
        calls_.push_back("filter");
        return std::nullopt;
    }
    std::optional<lightmorph::rendering::FilterOutput> drawColorMatrix(
        const lightmorph::rendering::FilterChainNode &,
        const lightmorph::rendering::RenderContent &,
        bool
    ) override {
        return std::nullopt;
    }
    void releaseSurface(const lightmorph::rendering::SurfaceRef &) override {}
    bool isPlaceholderSurface(const lightmorph::rendering::SurfaceRef &) const override { return false; }
    bool supportsProgrammableBlending() const override { return true; }
    lightmorph::rendering::SurfaceRef acquireRasterSurface() override {
        return add((size_t)context_.drawablePixelSize.width, (size_t)context_.drawablePixelSize.height);
    }
    void drawList(const lightmorph::rendering::ContentList &contents, const lightmorph::rendering::SurfaceRef &, const lightmorph::rendering::CaptureTarget *) override {
        calls_.push_back("raster list " + std::to_string(contents.size()));
    }
    lightmorph::rendering::SurfaceRef copyOutput(const lightmorph::rendering::OutputCopy &) override { return nullptr; }
    lightmorph::rendering::SurfaceRef acquireFieldSurface(size_t, size_t) override {
        return nullptr;
    }
    lightmorph::rendering::SurfaceRef allocateRetainedFieldSurface(const lightmorph::rendering::PixelBounds &) override {
        return nullptr;
    }
    bool drawSDFField(const lightmorph::rendering::SDFFieldDraw &, const lightmorph::rendering::SurfaceRef &) override {
        return false;
    }
    lightmorph::DestinationPrecision destinationPrecision() const override {
        return lightmorph::DestinationPrecision::Unknown;
    }
    lightmorph::rendering::SurfaceRef prepareBlurSource(const lightmorph::rendering::RenderContent &, const lightmorph::rendering::PixelBounds &) override {
        return nullptr;
    }
    lightmorph::rendering::BlurCapabilities blurCapabilities() const override {
        return {};
    }
    lightmorph::rendering::SurfaceRef drawBlur(const lightmorph::rendering::BlurDraw &) override {
        return nullptr;
    }
    lightmorph::rendering::SurfaceRef drawVariableBlur(const lightmorph::rendering::VariableBlurDraw &) override {
        return nullptr;
    }
    const lightmorph::rendering::BackdropChain *backdropChainFor(const lightmorph::rendering::SurfaceRef &) const override {
        return nullptr;
    }
    lightmorph::rendering::SurfaceRef drawPointwiseFilter(const lightmorph::rendering::PointwiseFilterDraw &) override {
        return nullptr;
    }
    lightmorph::rendering::SurfaceRef drawGlassBackground(const lightmorph::rendering::GlassBackgroundFilterDraw &) override {
        return nullptr;
    }
    lightmorph::rendering::SurfaceRef drawGlassForeground(const lightmorph::rendering::GlassForegroundFilterDraw &) override {
        return nullptr;
    }
    lightmorph::rendering::SurfaceRef drawSDFEffect(
        const lightmorph::rendering::SDFEffectDraws &,
        const lightmorph::rendering::RenderContent &,
        const std::array<uint32_t, 4> &,
        const lightmorph::RenderContext &
    ) override {
        return nullptr;
    }

private:
    lightmorph::rendering::SurfaceRef add(size_t width, size_t height) {
        lightmorph::rendering::SurfaceDescription description;
        description.requestedWidth = description.allocatedWidth = width;
        description.requestedHeight = description.allocatedHeight = height;
        description.lifetime = lightmorph::rendering::SurfaceLifetime::frame;
        return surfaces_.add(description, std::make_shared<int>(0));
    }

    lightmorph::RenderContext context_;
    lightmorph::rendering::SurfaceRegistry &surfaces_;
    std::vector<std::string> &calls_;
};

/// A draw list's backend for frame tests that only need a group drawn: no composite pipeline, no pass,
/// surfaces from `surfaces`, nothing captured; groups and lists drawn are appended to `calls`
/// ("group list <n>", "capture copy", "in place").
class TestDrawList final : public lightmorph::rendering::DrawListBackend {
public:
    TestDrawList(const lightmorph::RenderContext &context, lightmorph::rendering::SurfaceRegistry &surfaces, std::vector<std::string> &calls)
        : context_(context), surfaces_(surfaces), calls_(calls) {}

    const lightmorph::RenderContext &context() const override { return context_; }
    bool canDrawComposites() override { return false; }
    bool hasOpenPass() const override { return false; }
    void drawCompositeRun(lightmorph::rendering::CompositeBatcher &, lightmorph::rendering::CompositeRun &, lightmorph::rendering::LoadAction) override {}
    void endPass() override {}
    void releaseSurface(const lightmorph::rendering::SurfaceRef &) override {}
    uint64_t allocatedBytes(const lightmorph::rendering::SurfaceRef &) const override { return 0; }
    lightmorph::rendering::SurfaceRef acquireDrawableSurface(size_t width, size_t height) override { return add(width, height); }
    void drawNestedList(const lightmorph::rendering::DrawListRequest &, const std::optional<lightmorph::rendering::GroupSurfaceLayout> &) override {}
    lightmorph::rendering::SurfaceRef errorSurface() override { return nullptr; }
    bool isTargetSampleable() override { return true; }
    bool supportsProgrammableBlending() const override { return true; }
    bool supportsCornerMaskAttachment() override { return false; }
    bool hasAliasedCornerMaskPipelines() override { return false; }
    bool hasPackedCornerMaskPipelines(lightmorph::rendering::CornerMaskRestore) override { return false; }
    lightmorph::rendering::OpenPassIdentity openPass() const override { return {}; }
    bool openLoadingPass() override { return false; }
    lightmorph::rendering::SurfaceRef saveCornerRegions(size_t, size_t, const std::vector<lightmorph::rendering::CornerMaskSave> &, uint64_t) override {
        return nullptr;
    }
    bool encodeCornerMaskIndices(const lightmorph::rendering::CornerMaskIndices &) override { return false; }
    void drawCornerMaskCopy(const lightmorph::rendering::CornerMaskDraw &) override {}
    void drawCornerMaskRestore(const lightmorph::rendering::CornerMaskDraw &, const lightmorph::rendering::SurfaceRef &) override {}
    std::unique_ptr<lightmorph::rendering::RasterExecution> groupExecution(
        const lightmorph::RenderContext &layout,
        const lightmorph::rendering::BackdropChain *,
        const lightmorph::rendering::SurfaceRef &
    ) override {
        return std::make_unique<TestRaster>(layout, surfaces_, calls_);
    }
    void drawGroupList(
        const lightmorph::rendering::DrawListRequest &request,
        const lightmorph::RenderContext &,
        const lightmorph::rendering::BackdropChain *,
        const lightmorph::rendering::SurfaceRef &
    ) override {
        calls_.push_back("group list " + std::to_string(request.contents ? request.contents->size() : 0));
    }
    bool compositeVibrantColorMatrix(
        const lightmorph::rendering::PointwiseFilterDraw &,
        const lightmorph::rendering::DeferredGroup &,
        const lightmorph::RenderContext &
    ) override {
        calls_.push_back("in place");
        return true;
    }
    std::unique_ptr<lightmorph::rendering::ProjectionBackend> projection() override { return nullptr; }
    bool supportsImageBlocks() override { return false; }
    lightmorph::rendering::SurfaceRef acquireCaptureSurface(size_t width, size_t height, lightmorph::rendering::BackdropCopyForm) override {
        return add(width, height);
    }
    bool encodeBackdropCopy(const lightmorph::rendering::BackdropCopy &) override {
        calls_.push_back("capture copy");
        return true;
    }
    std::optional<lightmorph::rendering::BackdropChain> prepareGlassChain(
        const lightmorph::rendering::SurfaceRef &,
        const lightmorph::rendering::PixelBounds &,
        const lightmorph::rendering::VariableBlurChain &
    ) override {
        return std::nullopt;
    }
    void retainForPersistentUse(const lightmorph::rendering::SurfaceRef &) override {}
    void returnFromPersistentUse(const lightmorph::rendering::SurfaceRef &) override {}
    void traceAccumulatedCapture(
        const lightmorph::rendering::DeferredGroup &,
        const lightmorph::rendering::CaptureTarget &,
        size_t,
        size_t,
        const lightmorph::rendering::SurfaceRef &,
        const lightmorph::rendering::PixelEdges &
    ) override {}
    bool tracesGroups() const override { return false; }
    void traceGroup(const lightmorph::rendering::DeferredGroup &, bool, uint64_t, uint64_t, bool) override {}

private:
    lightmorph::rendering::SurfaceRef add(size_t width, size_t height) {
        lightmorph::rendering::SurfaceDescription description;
        description.requestedWidth = description.allocatedWidth = width;
        description.requestedHeight = description.allocatedHeight = height;
        description.lifetime = lightmorph::rendering::SurfaceLifetime::frame;
        return surfaces_.add(description, std::make_shared<int>(0));
    }

    lightmorph::RenderContext context_;
    lightmorph::rendering::SurfaceRegistry &surfaces_;
    std::vector<std::string> &calls_;
};

} // namespace lightmorphtest
