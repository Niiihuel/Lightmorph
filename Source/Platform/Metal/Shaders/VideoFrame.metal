//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#include <metal_stdlib>

#include "ShaderTypes.h"

using namespace metal;
using namespace lightmorph::shader;

// The picture of a video, upright and at the size it is seen at: a texel is the mean of what it covers.
fragment float4 videoFrameFragment(
    FullScreenVertexOut in [[stage_in]],
    texture2d<float, access::sample> picture [[texture(0)]],
    sampler linearSampler [[sampler(0)]],
    constant VideoFrameUniforms &u [[buffer(0)]]
) {
    const float2 corner = floor(in.position.xy);
    float3 sum = 0.0;
    for (float row = 0.5; row < u.samples.y; row += 1.0) {
        for (float column = 0.5; column < u.samples.x; column += 1.0) {
            const float2 texel = corner + float2(column, row) / u.samples;
            sum += picture.sample(linearSampler, u.origin + u.across * texel.x + u.down * texel.y, level(0.0)).rgb;
        }
    }
    return float4(sum / (u.samples.x * u.samples.y), 1.0);
}
