//
//  Created by ktiays on 2026/9/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once
#include <stdint.h>
#include <stdbool.h>
#import "LightmorphAPIAttributes.h"

#ifdef __cplusplus
extern "C" {
#endif

/// What a texture region holds.
typedef enum LIGHTMORPH_OPEN_ENUM LIGHTMORPH_SWIFT_NAME(RenderContentKind) LightmorphRenderContentKind : uint8_t {
    /// Premultiplied color.
    LightmorphRenderContentKindColor = 0,
    /// The signed distance field of a `LightmorphSDFLayer`: RGBA16Float texels of (distance in the SDF
    /// layer's points, the unit gradient in its orientation, 1 where an element wrote and 0
    /// elsewhere).
    LightmorphRenderContentKindField = 1,
} LightmorphRenderContentKind;

/// What travels with every texture region: its kind, and whether a field holds no element.
typedef struct {
    LightmorphRenderContentKind kind;
    /// YES when the field contains no element at all (still a typed field). Unused for color.
    bool empty;
} LightmorphContentEncoding LIGHTMORPH_SWIFT_NAME(ContentEncoding);

/// The encoding of a plain color region.
static inline LightmorphContentEncoding LightmorphContentEncodingMakeColor(void) LIGHTMORPH_SWIFT_NAME(ContentEncoding.color()) {
    LightmorphContentEncoding encoding = {LightmorphRenderContentKindColor, false};
    return encoding;
}

/// The encoding of a field region; `empty` when it holds no element.
static inline LightmorphContentEncoding LightmorphContentEncodingMakeField(bool empty) LIGHTMORPH_SWIFT_NAME(ContentEncoding.field(empty:)) {
    LightmorphContentEncoding encoding = {LightmorphRenderContentKindField, empty};
    return encoding;
}

#ifdef __cplusplus
}
#endif
