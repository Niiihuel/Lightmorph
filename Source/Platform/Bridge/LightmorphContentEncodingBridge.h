//
//  Created by ktiays on 2026/9/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once
#import "include/LightmorphContentEncoding.h"
#include "Rendering/ContentEncoding.h"

namespace lightmorph::bridge {

static_assert(static_cast<unsigned>(RenderContentKind::Color) == LightmorphRenderContentKindColor);
static_assert(static_cast<unsigned>(RenderContentKind::Field) == LightmorphRenderContentKindField);

inline ContentEncoding cppEncoding(LightmorphContentEncoding value) {
    return {static_cast<RenderContentKind>(value.kind), value.empty};
}

inline LightmorphContentEncoding objcEncoding(ContentEncoding value) {
    return {static_cast<LightmorphRenderContentKind>(value.kind), value.empty};
}

} // namespace lightmorph::bridge
