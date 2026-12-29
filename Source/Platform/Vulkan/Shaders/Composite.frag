//
//  Created by ktiays on 2026/11/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#version 450
#extension GL_GOOGLE_include_directive : require

#include "Common.glsl"
#include "RoundedClipCoverage.glsl"
#include "CompositeQuad.glsl"
#include "CompositeCommon.glsl"

layout(constant_id = 0) const uint kVariant = 4u;
layout(constant_id = 1) const bool kSolid = false;
layout(constant_id = 2) const bool kMipmapped = false;

layout(set = 1, binding = 0) uniform sampler2D sourceTexture;

layout(location = 0) flat in vec4 vAtlasRect;
layout(location = 2) flat in vec4 vPixelMap;
layout(location = 3) flat in vec4 vEdgeCoverage;
layout(location = 4) flat in vec4 vTint;
layout(location = 5) flat in vec2 vLocalSize;
// Not `flat`, though a quad's vertices share it: RADV shades a fragment shader whose inputs are all flat at 2 x 2 (RDNA
// 2 and later, `RADV_DEBUG=novrsflatshading`), and overlapping solid quads then lose texels.
layout(location = 6) in float vOpacity;
layout(location = 7) flat in uint vClipOffset;
layout(location = 8) flat in uint vClipCount;

layout(location = 0) out vec4 outColor;

void main() {
    // Solid quads are many and small, and share a draw.
    const vec4 pixelMap = kSolid ? vPixelMap : quad.pixelMap;
    vec2 t = (gl_FragCoord.xy - pixelMap.xy) * pixelMap.zw;
    vec4 color;
    vec4 drawCol;
    if (kSolid) {
        color = vAtlasRect;
        drawCol = compositeDrawColor(vTint, vOpacity);
    } else {
        vec2 rawUV = mix(quad.atlasRect.xy, quad.atlasRect.zw, t);
        vec2 uv = clamp(rawUV, quad.sampleBounds.xy, quad.sampleBounds.zw);
        if (kMipmapped) {
            vec2 dx = dFdx(rawUV);
            vec2 dy = dFdy(rawUV);
            color = textureGrad(sourceTexture, uv, dx, dy);
        } else {
            color = textureLod(sourceTexture, uv, 0.0);
        }
        drawCol = compositeDrawColor(quad.tint, quad.opacity);
    }
    if (kVariant == kCompositePlain) {
        outColor = color * drawCol;
        return;
    }
    float coverage = kSolid
        ? evaluateCompositeCoverage(kVariant, t, vLocalSize, vEdgeCoverage, vClipOffset, vClipCount)
        : evaluateCompositeCoverage(kVariant, t, quad.localSize, quad.edgeCoverage, quad.clipOffset, quad.clipCount);
    outColor = color * (drawCol * coverage);
}
