//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

// The picture of a video at the size it is seen at (VideoFrame.wgsl): a texel is the mean of what it covers.
// Assembled after Common.glsl.

#ifdef LIGHTMORPH_VERTEX
out vec2 place;

// One triangle covering the target.
void main() {
    vec2 corner = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = lightmorphPosition(vec4(corner * 2.0 - 1.0, 0.0, 1.0));
    place = gl_Position.xy * 0.5 + 0.5;
}
#endif

#ifdef LIGHTMORPH_FRAGMENT
uniform sampler2D source;
in vec2 place;
layout(location = 0) out vec4 fragColor;

void main() {
    vec2 texel = vec2(dFdx(place.x), dFdy(place.y));
    // Each place reads four texels.
    ivec2 count = clamp(ivec2(ceil(texel * vec2(textureSize(source, 0)) * 0.5 - 0.01)), ivec2(1), ivec2(8));
    vec3 sum = vec3(0.0);
    for (int y = 0; y < count.y; ++y) {
        for (int x = 0; x < count.x; ++x) {
            vec2 offset = (vec2(float(x), float(y)) + 0.5) / vec2(count) - 0.5;
            sum += textureLod(source, place + offset * texel, 0.0).rgb;
        }
    }
    fragColor = vec4(sum / float(count.x * count.y), 1.0);
}
#endif
