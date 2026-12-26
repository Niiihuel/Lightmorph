//
//  Created by ktiays on 2026/11/9.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include "Metal/Filters/FilterInputs.h"
#include "Metal/RenderContent.h"
#include "Metal/RenderContext.h"
#include "Rendering/FrameBuilder.h"
#include <string>

namespace lightmorph::metal {

/// The execution a built-in filter that runs in Core (`drawGaussianBlur`, `drawVariableBlur`, the glass) needs when its
/// pass is applied directly (`LightmorphBuiltInFilter`'s `applyWithInputs:context:`), outside the renderer's
/// filter chain: Core's function runs against the pass's context with the helpers the renderer's execution
/// uses. A failure the helpers describe is left in `failure`.
class DirectFilterExecution final : public lightmorph::rendering::FilterChainBackend {
public:
    explicit DirectFilterExecution(RenderContext &context) : context_(context) {}
    const lightmorph::RenderContext &context() const override { return context_; }
    std::optional<FilterOutput> applyFilter(const std::shared_ptr<lightmorph::Filter> &, const FilterInputs &) override {
        return std::nullopt;
    }
    std::optional<FilterOutput> drawColorMatrix(const lightmorph::rendering::FilterChainNode &, const RenderContent &, bool) override {
        return std::nullopt;
    }
    void releaseSurface(const lightmorph::rendering::SurfaceRef &surface) override { context_.releaseSurface(surface); }
    bool isPlaceholderSurface(const lightmorph::rendering::SurfaceRef &) const override { return false; }
    bool supportsProgrammableBlending() const override { return false; }
    lightmorph::DestinationPrecision destinationPrecision() const override;
    lightmorph::rendering::BlurCapabilities blurCapabilities() const override;
    lightmorph::rendering::SurfaceRef prepareBlurSource(const RenderContent &input, const lightmorph::rendering::PixelBounds &bounds) override;
    lightmorph::rendering::SurfaceRef drawBlur(const lightmorph::rendering::BlurDraw &blur) override;
    lightmorph::rendering::SurfaceRef drawVariableBlur(const lightmorph::rendering::VariableBlurDraw &draw) override;
    lightmorph::rendering::SurfaceRef drawPointwiseFilter(const lightmorph::rendering::PointwiseFilterDraw &draw) override;
    lightmorph::rendering::SurfaceRef colorMapSurface(const std::shared_ptr<const lightmorph::ImageSource> &source) override;
    const lightmorph::rendering::BackdropChain *backdropChainFor(const lightmorph::rendering::SurfaceRef &surface) const override;
    lightmorph::rendering::SurfaceRef drawGlassBackground(const lightmorph::rendering::GlassBackgroundFilterDraw &draw) override;
    lightmorph::rendering::SurfaceRef drawGlassForeground(const lightmorph::rendering::GlassForegroundFilterDraw &draw) override;

    std::string failure;

private:
    RenderContext &context_;
};

} // namespace lightmorph::metal
