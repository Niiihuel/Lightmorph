//
//  Created by ktiays on 2026/9/7.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Metal/Filters/BlurFilter.h"
#include "Metal/Filters/DirectFilterExecution.h"

namespace lightmorph::metal {

// MARK: - LightmorphFilter

std::optional<FilterOutput> BlurFilter::apply(const FilterInputs &inputs, RenderContext &context) {
    const auto input = inputs.result;
    if (!input) {
        gate_.report(lightmorph::DiagnosticLevel::Error, "BlurFilter", "requires a color input");
        return std::nullopt;
    }
    // A layer's blur is Core's (`drawGaussianBlur`), executed here when the pass is applied directly.
    DirectFilterExecution execution(context);
    auto output = lightmorph::rendering::drawGaussianBlur(filter_, input->layer.lock().get(), *input, execution, gate_);
    if (!output && !execution.failure.empty()) {
        gate_.report(lightmorph::DiagnosticLevel::Error, "BlurFilter", execution.failure);
    }
    return output;
}

} // namespace lightmorph::metal
