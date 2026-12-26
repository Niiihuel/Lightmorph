//
//  Created by ktiays on 2026/9/19.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include "Metal/Filters/FilterPass.h"
#include "Scene/GlassForegroundFilter.h"
#include "Diagnostics/Diagnostics.h"
#include "Rendering/GlassDraw.h"
#include <string>

namespace lightmorph::metal {

/// Executes Core's glass foreground (`rendering::GlassForegroundFilterDraw`): one draw of `glassForeground` or
/// `glassForegroundSDF` in the device's precision family, into a pooled surface of the context's drawable
/// size. Null when a resource is missing.
lightmorph::rendering::SurfaceRef drawGlassForegroundSurface(
    const lightmorph::rendering::GlassForegroundFilterDraw &draw,
    RenderContext &context,
    std::string &failure
);

/// The glass foreground's pass when it is applied directly: Core's `drawGlassForeground` against the pass's
/// context.
class GlassForegroundFilter : public FilterPass {
public:
    explicit GlassForegroundFilter(const lightmorph::GlassForegroundFilter &filter) : filter_(filter) {}
    std::optional<FilterOutput> apply(const FilterInputs &inputs, RenderContext &context) override;
private:
    const lightmorph::GlassForegroundFilter &filter_;
    lightmorph::DiagnosticGate gate_;
};

} // namespace lightmorph::metal
