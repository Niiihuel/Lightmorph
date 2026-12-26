//
//  Created by ktiays on 2026/9/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once
#include <cstdint>

namespace lightmorph {

/// Coverage-premultiplied diagnostic output replacing the refracted color.
enum class GlassVisualization : intptr_t {
    None = 0,
    OffsetMagnitude = 1,
    OffsetDirection = 2,
};

} // namespace lightmorph
