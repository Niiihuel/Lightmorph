//
//  Created by ktiays on 2026/11/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#version 450
#extension GL_GOOGLE_include_directive : require

#include "Common.glsl"
#include "RoundedClipCoverage.glsl"
#include "Sampling.glsl"
#include "CompositeCommon.glsl"
#include "AnalyticImage.glsl"
#include "CompositeQuad.glsl"

const uint kShadowSolid = 0u;
const uint kShadowPath = 1u;
const uint kShadowRectangle = 2u;
const uint kShadowRounded = 3u;
// Any kind, inverted or with its source cut out, as the draw's data says.
const uint kShadowAny = 4u;
layout(constant_id = 0) const uint kShadow = kShadowAny;

const uint kShadowSourceNone = 0u;
const uint kShadowSourceRectangle = 1u;
const uint kShadowSourceCircular = 2u;

struct ShadowParameters {
    vec4 color;
    vec4 coefficients[2];
    vec4 sourceRect;
    uint kind;
    uint inverted;
    uint punchout;
    uint sourceKind;
    vec4 sourceParameters;
    vec4 meshTransform;
};

layout(set = 1, binding = 0) uniform sampler2D primaryTexture;
layout(set = 1, binding = 1) uniform sampler2D gaussianTexture;
layout(set = 1, binding = 2) uniform sampler2D shadowSourceTexture;
layout(std140, set = 1, binding = 3) uniform ShadowBuffer {
    ShadowParameters shadow;
};

layout(location = 0) out vec4 outColor;

float roundedShadowCoverage(vec2 coordinate) {
    float radius = length(coordinate);
    float t = saturate(min(coordinate.x, coordinate.y) / max(coordinate.x, coordinate.y));
    vec4 a = shadow.coefficients[0];
    vec4 b = shadow.coefficients[1];
    float polynomial = (((a.x * t + a.y) * t + a.z) * t + a.w) * t + b.x;
    float smoothStepWeight = t * t * (3.0 - 2.0 * t);
    float signedOffset = (radius - 1.0 - radius * (t * t) * polynomial) * (b.y + smoothStepWeight * b.z);
    return gaussianShadowFalloff(signedOffset);
}

float shadowSourceCoverage(vec2 uv) {
    if (shadow.sourceKind == kShadowSourceRectangle) {
        vec2 coverage = saturate((1.0 - abs(uv)) / max(fwidth(uv), vec2(1e-4)) + 0.5);
        return coverage.x * coverage.y;
    }
    if (shadow.sourceKind == kShadowSourceCircular) {
        return circleImageCoverage(uv);
    }
    return supercircleImageCoverage(uv, shadow.sourceParameters.xy);
}

float gaussianLookup(vec2 uv) {
    return textureLod(gaussianTexture, uv, 0.0).r;
}

void main() {
    vec2 t = (gl_FragCoord.xy - quad.pixelMap.xy) * quad.pixelMap.zw;
    vec2 uv = mix(quad.atlasRect.xy, quad.atlasRect.zw, t);
    float coverage = 1.0;
    if (quad.clipCount > 0u || any(greaterThanEqual(quad.edgeCoverage, vec4(0.0)))) {
        coverage =
            evaluateCompositeCoverage(kCompositeGeneral, t, quad.localSize, quad.edgeCoverage, quad.clipOffset, quad.clipCount);
    }
    uint kind = (kShadow == kShadowAny) ? shadow.kind : kShadow;
    float mask = 1.0;
    if (kind == kShadowRectangle) {
        mask = gaussianLookup(uv);
    } else if (kind == kShadowRounded) {
        mask = roundedShadowCoverage(uv);
    } else if (kind == kShadowPath) {
        mask = texture(primaryTexture, uv).r;
    }
    if (kShadow == kShadowAny && shadow.inverted != 0u) {
        mask = 1.0 - mask;
    }
    vec4 color = shadow.color * quad.opacity * mask;
    if (kShadow == kShadowAny && shadow.punchout != 0u) {
        vec2 sourceUV = mix(shadow.sourceRect.xy, shadow.sourceRect.zw, t);
        float original =
            (shadow.sourceKind == kShadowSourceNone) ? texture(shadowSourceTexture, sourceUV).r : shadowSourceCoverage(sourceUV);
        color *= 1.0 - original;
    }
    outColor = color * coverage;
}
