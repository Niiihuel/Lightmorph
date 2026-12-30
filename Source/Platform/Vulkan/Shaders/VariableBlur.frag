//
//  Created by ktiays on 2026/11/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#version 450
#extension GL_GOOGLE_include_directive : require

#include "Common.glsl"
#include "Sampling.glsl"

layout(set = 0, binding = 0) uniform sampler2D chain;
layout(set = 0, binding = 1) uniform sampler2D mask;
layout(set = 0, binding = 2) uniform sampler2D fillMask;

layout(set = 0, binding = 4) uniform sampler2D chainTail;
layout(set = 0, binding = 5) uniform sampler2D blurInput;

layout(std430, set = 0, binding = 3) readonly buffer VariableBlurUniformBuffer {
    vec4 maskAtlasRect;
    vec4 maskSampleRect;
    vec2 maskFrameMin;
    vec2 maskFrameMax;
    vec4 fillMaskAtlasRect;
    vec4 fillMaskSampleRect;
    vec2 fillMaskFrameMin;
    vec2 fillMaskFrameMax;
    vec4 inputAtlasRect;
    vec4 inputSampleRect;
    vec2 inputFrameMin;
    vec2 inputFrameMax;
    vec2 chainOrigin;
    vec2 chainSize;
    vec2 chainTextureSize;
    // Where the blur's raster begins in the target.
    vec2 targetOrigin;
    float maxBlur;
    float fillRadius;
    float darkenOpacity;
    float lightenOpacity;
    float normalOpacity;
    int hasMask;
    int hasFillMask;
    int drawsFill;
    int normalizesEdges;
    int fade;
    float tailLevel;
    int readsInput;
} u;

layout(location = 0) out vec4 outColor;

float evaluateMaskCoverage(
    sampler2D coverageTex,
    vec2 pixel,
    vec4 atlasRect,
    vec4 sampleRect,
    vec2 frameMin,
    vec2 frameMax,
    bool enabled
) {
    if (!enabled) {
        return 1.0;
    }
    if (any(lessThanEqual(frameMax, frameMin))) {
        return 0.0;
    }
    vec2 local = (pixel - frameMin) / (frameMax - frameMin);
    if (any(lessThan(local, vec2(0.0))) || any(greaterThanEqual(local, vec2(1.0)))) {
        return 0.0;
    }
    vec2 size = vec2(textureSize(coverageTex, 0));
    vec2 uv = mix(atlasRect.xy, atlasRect.zw, local);
    return saturate(textureLod(coverageTex, clampUVToSampleRect(uv, sampleRect, size), 0.0).a);
}

float blurSigmaToLod(float sigma) {
    if (sigma <= 0.0) {
        return 0.0;
    }
    return 0.5 * log2(1.0 + (12.0 / 11.0) * sigma * sigma);
}

// The chain fills a part of its image; from `tailLevel` on it is in one of its own size.
vec4 sampleChain(vec2 position, float lod) {
    if (lod >= u.tailLevel) {
        return textureLod(chainTail, position / u.chainSize, lod - u.tailLevel);
    }
    return textureLod(chain, position / u.chainTextureSize, lod);
}

// `lod` counts from the full resolution, which is the input itself where the chain starts with half of it.
vec4 sampleBlur(vec2 pixel, float lod) {
    vec2 position = pixel + u.chainOrigin;
    if (u.readsInput == 0) {
        return sampleChain(position, lod);
    }
    vec4 reduced = sampleChain(0.5 * position, max(lod - 1.0, 0.0));
    if (lod >= 1.0) {
        return reduced;
    }
    vec2 local = (pixel - u.inputFrameMin) / (u.inputFrameMax - u.inputFrameMin);
    vec2 uv = clampUVToSampleRect(
        mix(u.inputAtlasRect.xy, u.inputAtlasRect.zw, local), u.inputSampleRect, vec2(textureSize(blurInput, 0))
    );
    return mix(textureLod(blurInput, uv, 0.0), reduced, lod);
}

void main() {
    vec2 pixel = gl_FragCoord.xy - u.targetOrigin;
    if (any(lessThan(pixel, u.inputFrameMin)) || any(greaterThanEqual(pixel, u.inputFrameMax))) {
        outColor = vec4(0.0);
        return;
    }
    float amount = evaluateMaskCoverage(
        mask,
        pixel,
        u.maskAtlasRect,
        u.maskSampleRect,
        u.maskFrameMin,
        u.maskFrameMax,
        u.hasMask != 0
    );
    float sigma = u.maxBlur * amount;
    float lod = blurSigmaToLod(sigma);
    vec4 blur = sampleBlur(pixel, lod);
    if (u.normalizesEdges != 0) {
        blur = vec4(blur.rgb / max(0.001, blur.a), 1.0);
    }
    if (u.drawsFill != 0) {
        float fillLod = blurSigmaToLod(u.fillRadius);
        vec4 fillSample = sampleBlur(pixel, fillLod);
        vec3 fillColor = fillSample.rgb / max(fillSample.a, 1e-6);
        vec3 baseColor = blur.rgb / max(blur.a, 1e-6);
        float fillWeight = evaluateMaskCoverage(
            fillMask,
            pixel,
            u.fillMaskAtlasRect,
            u.fillMaskSampleRect,
            u.fillMaskFrameMin,
            u.fillMaskFrameMax,
            u.hasFillMask != 0
        );
        float darken = fillWeight * u.darkenOpacity;
        float lighten = fillWeight * u.lightenOpacity;
        vec3 blended = darken * min(baseColor, fillColor) +
            lighten * max(baseColor, fillColor) +
            (1.0 - darken - lighten) * baseColor;
        blended = mix(blended, fillColor, fillWeight * u.normalOpacity);
        blur = vec4(blended * blur.a, blur.a);
    }
    if (u.fade != 0) {
        blur *= smoothstep(0.0, 0.25, sigma);
    }
    outColor = blur;
}
