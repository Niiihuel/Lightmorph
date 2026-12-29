//
//  Created by ktiays on 2026/12/29.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

// What all pixels of one quad share. A Mali has push constants in registers, while it reads flat inputs for each pixel, 128
// bits a cycle: for an image that takes longer than to sample it.
layout(push_constant) uniform CompositeQuad {
    vec4 atlasRect;
    // Where the texture is sampled: half a texel inside of the entry's part of it.
    vec4 sampleBounds;
    vec4 pixelMap;
    vec4 edgeCoverage;
    vec4 tint;
    vec2 localSize;
    uint clipOffset;
    uint clipCount;
    float opacity;
} quad;
