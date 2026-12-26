//
//  Created by ktiays on 2026/9/13.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once
#include "Scene/Filter.h"
#include "Metal/Filters/FilterInputs.h"
#include <optional>

namespace lightmorph::metal {

/// The execution of one `lightmorph::Filter`: its GPU passes and their resources. Parameters stay on the
/// model, which the caller keeps alive while the pass runs.
class FilterPass {
public:
    virtual ~FilterPass() = default;
    virtual std::optional<FilterOutput> apply(const FilterInputs &inputs, RenderContext &context) = 0;
};

CGRect outputBounds(const lightmorph::Filter &filter, CGRect bounds);

} // namespace lightmorph::metal
