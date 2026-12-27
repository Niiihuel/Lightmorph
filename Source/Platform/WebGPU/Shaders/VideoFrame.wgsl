//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

@group(0) @binding(0) var source: texture_2d<f32>;
@group(0) @binding(1) var linearSampler: sampler;

struct VertexOut {
    @builtin(position) position: vec4f,
    @location(0) place: vec2f,
}

// One triangle covering the target.
@vertex
fn vertexMain(@builtin(vertex_index) index: u32) -> VertexOut {
    let place = vec2f(f32((index << 1u) & 2u), f32(index & 2u));
    return VertexOut(vec4f(place.x * 2.0 - 1.0, 1.0 - place.y * 2.0, 0.0, 1.0), place);
}

// The picture of a video at the size it is seen at: a texel is the mean of what it covers.
@fragment
fn fragmentMain(in: VertexOut) -> @location(0) vec4f {
    let texel = vec2f(dpdx(in.place.x), dpdy(in.place.y));
    // Each place reads four texels.
    let count = clamp(vec2i(ceil(texel * vec2f(textureDimensions(source)) * 0.5 - 0.01)), vec2i(1), vec2i(8));
    var sum = vec3f(0.0);
    for (var y = 0; y < count.y; y++) {
        for (var x = 0; x < count.x; x++) {
            let offset = (vec2f(f32(x), f32(y)) + 0.5) / vec2f(count) - 0.5;
            sum += textureSampleLevel(source, linearSampler, in.place + offset * texel, 0.0).rgb;
        }
    }
    return vec4f(sum / f32(count.x * count.y), 1.0);
}
