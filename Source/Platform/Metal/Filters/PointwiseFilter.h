//
//  Created by ktiays on 2026/11/9.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include "Diagnostics/Diagnostics.h"
#include "Metal/Filters/FilterPass.h"
#include "Metal/RenderContext.h"
#include "Rendering/PointwiseFilterRender.h"

namespace lightmorph::metal {

/// Executes Core's pointwise filter draw (`rendering::PointwiseFilterDraw`): one full-screen pass of the
/// filter's fragment (`alphaThresholdFragment`, `alphaSmoothThresholdFragment`, `opacityPairFragment`,
/// `vibrantColorMatrixFragment`, `displacementMapFragment`, `luminanceCurveMapFragment`,
/// `chromaticAberrationFragment`) into a pooled surface of the context's drawable
/// size. Null when a resource is missing.
lightmorph::rendering::SurfaceRef drawPointwiseFilterSurface(const lightmorph::rendering::PointwiseFilterDraw &draw, RenderContext &context);

/// Composites a vibrant colour matrix's draw in place into the open pass over `group`'s destination
/// (`vibrantColorMatrixCompositeFragment`); false when it cannot be drawn.
bool compositeVibrantColorMatrix(
    const lightmorph::rendering::PointwiseFilterDraw &draw,
    const DeferredGroup &group,
    RenderContext &context
);

/// The pass of a built-in pointwise filter (the alpha thresholds, the opacity pair, the vibrant colour matrix,
/// the displacement map, the luminance curve map, the chromatic aberration) when it is applied directly: Core's `drawPointwiseFilter` against the pass's context.
class PointwiseFilter : public FilterPass {
public:
    explicit PointwiseFilter(const lightmorph::Filter &filter) : filter_(filter) {}
    std::optional<FilterOutput> apply(const FilterInputs &inputs, RenderContext &context) override;
private:
    const lightmorph::Filter &filter_;
    lightmorph::DiagnosticGate gate_;
};

} // namespace lightmorph::metal
