//
//  Created by ktiays on 2026/9/9.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include <stdbool.h>
#import "LightmorphAPIAttributes.h"

/// Straight (unpremultiplied) RGBA components in the input RGB working space.
/// Components are floats; conversion to GPU vectors is an implementation detail.
typedef struct LIGHTMORPH_SWIFT_NAME(RGBAColor) LightmorphColor {
    float red;
    float green;
    float blue;
    float alpha;
} LightmorphColor;

static inline LightmorphColor LightmorphColorMake(float red, float green, float blue, float alpha) {
    LightmorphColor color = {red, green, blue, alpha};
    return color;
}

static inline bool LightmorphColorEqualToColor(LightmorphColor a, LightmorphColor b) {
    return a.red == b.red && a.green == b.green && a.blue == b.blue && a.alpha == b.alpha;
}
