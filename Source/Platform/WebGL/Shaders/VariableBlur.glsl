//
//  Created by ktiays on 2026/11/24.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

// 9-tap separable binomial [1/4, 1/2, 1/4] (x) [1/4, 1/2, 1/4] Gaussian mip pyramid
// and continuous-LOD variable blur composition.
// Assembled after Common.glsl and Sampling.glsl.

struct InputRegion {
    vec4 atlasRect;
    vec4 sampleRect;
    vec2 frameMin;
    vec2 frameMax;
};

#ifdef LIGHTMORPH_VERTEX
void main() {
    gl_Position = lightmorphPosition(vec4(stripCorner(gl_VertexID) * 2.0 - 1.0, 0.0, 1.0));
}
#endif

#ifdef LIGHTMORPH_FRAGMENT

layout(location = 0) out vec4 fragColor;

vec2 inputLocal(InputRegion region, vec2 position) {
    return (position - region.frameMin) / (region.frameMax - region.frameMin);
}

vec2 inputUV(InputRegion region, vec2 local, vec2 texSize) {
    return clampUVToSampleRect(mix(region.atlasRect.xy, region.atlasRect.zw, local), region.sampleRect, texSize);
}

vec4 combineBinomial3x3(vec4 center, vec4 cardinalSum, vec4 diagonalSum) {
    return center * 0.25 + cardinalSum * 0.125 + diagonalSum * 0.0625;
}

#if defined(LIGHTMORPH_VB_COPY) || defined(LIGHTMORPH_VB_MIRROR_COPY)

uniform sampler2D chainInput;

layout(std140) uniform CopyUniforms {
    InputRegion inputRegion;
    vec2 origin;
    vec2 clampMin;
    vec2 clampMax;
    uint width;
    uint height;
    int skipsBaseLevel;
} copyUniforms;

#if defined(LIGHTMORPH_VB_MIRROR_COPY)

vec4 sampleTexel(vec2 index, vec2 size) {
    vec2 pixel = index - copyUniforms.origin;
    pixel = mix(pixel, 2.0 * copyUniforms.clampMin - pixel, lessThan(pixel, copyUniforms.clampMin));
    pixel = mix(pixel, 2.0 * copyUniforms.clampMax - pixel, greaterThan(pixel, copyUniforms.clampMax));
    pixel = clamp(pixel, copyUniforms.clampMin, copyUniforms.clampMax);
    vec2 local = inputLocal(copyUniforms.inputRegion, pixel + 0.5);
    return textureLod(chainInput, inputUV(copyUniforms.inputRegion, local, size), 0.0);
}

// Whether the texel at `first` and the next ones are the input's own.
bool holdsBox(vec2 first) {
    return all(greaterThanEqual(first, copyUniforms.clampMin)) && all(lessThanEqual(first + 1.0, copyUniforms.clampMax));
}

#else

vec4 sampleTexel(vec2 index, vec2 size) {
    vec2 local = inputLocal(copyUniforms.inputRegion, index + 0.5 - copyUniforms.origin);
    if (any(lessThan(local, vec2(0.0))) || any(greaterThanEqual(local, vec2(1.0)))) {
        return vec4(0.0);
    }
    return textureLod(chainInput, inputUV(copyUniforms.inputRegion, local, size), 0.0);
}

// Whether the texel at `first` and the next ones are the input's own.
bool holdsBox(vec2 first) {
    return all(greaterThanEqual(first + 0.5, copyUniforms.inputRegion.frameMin)) &&
        all(lessThan(first + 1.5, copyUniforms.inputRegion.frameMax));
}

#endif

vec4 sampleBox2x2(vec2 index, vec2 size, bool unitTexelStep) {
    vec2 first = index - copyUniforms.origin;
    if (unitTexelStep && holdsBox(first)) {
        vec2 local = inputLocal(copyUniforms.inputRegion, first + 1.0);
        return textureLod(chainInput, inputUV(copyUniforms.inputRegion, local, size), 0.0);
    }
    return 0.25 * (
        sampleTexel(index, size) +
        sampleTexel(index + vec2(1.0, 0.0), size) +
        sampleTexel(index + vec2(0.0, 1.0), size) +
        sampleTexel(index + vec2(1.0, 1.0), size)
    );
}

void main() {
    uvec2 gid = uvec2(gl_FragCoord.xy);
    if (gid.x >= copyUniforms.width || gid.y >= copyUniforms.height) {
        fragColor = vec4(0.0);
        return;
    }
    vec2 size = vec2(textureSize(chainInput, 0));
    if (copyUniforms.skipsBaseLevel == 0) {
        fragColor = sampleTexel(vec2(gid), size);
        return;
    }
    vec2 frameExtent = copyUniforms.inputRegion.frameMax - copyUniforms.inputRegion.frameMin;
    vec2 texelExtent = (copyUniforms.inputRegion.atlasRect.zw - copyUniforms.inputRegion.atlasRect.xy) * size;
    vec2 texelOrigin = copyUniforms.inputRegion.atlasRect.xy * size - copyUniforms.inputRegion.frameMin - copyUniforms.origin;
    bool unitTexelStep = all(lessThan(abs(texelExtent - frameExtent), vec2(1e-3))) &&
        all(lessThan(abs(texelOrigin - round(texelOrigin)), vec2(1e-3)));
    vec2 base = 2.0 * vec2(gid);
    vec4 center = sampleBox2x2(base, size, unitTexelStep);
    vec4 cardinalSum = sampleBox2x2(base + vec2(-2.0, 0.0), size, unitTexelStep) +
        sampleBox2x2(base + vec2(2.0, 0.0), size, unitTexelStep) +
        sampleBox2x2(base + vec2(0.0, -2.0), size, unitTexelStep) +
        sampleBox2x2(base + vec2(0.0, 2.0), size, unitTexelStep);
    vec4 diagonalSum = sampleBox2x2(base + vec2(-2.0, -2.0), size, unitTexelStep) +
        sampleBox2x2(base + vec2(-2.0, 2.0), size, unitTexelStep) +
        sampleBox2x2(base + vec2(2.0, -2.0), size, unitTexelStep) +
        sampleBox2x2(base + vec2(2.0, 2.0), size, unitTexelStep);
    fragColor = combineBinomial3x3(center, cardinalSum, diagonalSum);
}

#elif defined(LIGHTMORPH_VB_DOWNSAMPLE)

uniform sampler2D chainInput;

layout(std140) uniform DownsampleUniforms {
    vec2 texel;
    uint width;
    uint height;
} downsampleUniforms;

void main() {
    // Where the texture is larger, the edge goes on for the texels that the level below reads past it.
    uvec2 gid = min(uvec2(gl_FragCoord.xy), uvec2(downsampleUniforms.width, downsampleUniforms.height) - 1u);
    vec2 centerUV = (vec2(gid) + 0.5) * downsampleUniforms.texel;
    vec2 stepX = vec2(downsampleUniforms.texel.x, 0.0);
    vec2 stepY = vec2(0.0, downsampleUniforms.texel.y);
    vec4 center = textureLod(chainInput, centerUV, 0.0);
    vec4 cardinalSum = textureLod(chainInput, centerUV - stepX, 0.0) +
        textureLod(chainInput, centerUV + stepX, 0.0) +
        textureLod(chainInput, centerUV - stepY, 0.0) +
        textureLod(chainInput, centerUV + stepY, 0.0);
    vec4 diagonalSum = textureLod(chainInput, centerUV - stepX - stepY, 0.0) +
        textureLod(chainInput, centerUV - stepX + stepY, 0.0) +
        textureLod(chainInput, centerUV + stepX - stepY, 0.0) +
        textureLod(chainInput, centerUV + stepX + stepY, 0.0);
    fragColor = combineBinomial3x3(center, cardinalSum, diagonalSum);
}

#else

uniform sampler2D chain;
uniform sampler2D chainTail;
uniform sampler2D mask;
uniform sampler2D fillMask;
uniform sampler2D blurInput;

layout(std140) uniform VariableBlurUniforms {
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
    vec2 drawableSize;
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

// The chain fills a part of its texture; from `tailLevel` on it is in one of its own size.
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
    InputRegion region = InputRegion(u.inputAtlasRect, u.inputSampleRect, u.inputFrameMin, u.inputFrameMax);
    vec2 uv = inputUV(region, inputLocal(region, pixel), vec2(textureSize(blurInput, 0)));
    return mix(textureLod(blurInput, uv, 0.0), reduced, lod);
}

void main() {
    vec2 pixel = gl_FragCoord.xy;
    if (any(lessThan(pixel, u.inputFrameMin)) || any(greaterThanEqual(pixel, u.inputFrameMax))) {
        fragColor = vec4(0.0);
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
    fragColor = blur;
}

#endif

#endif
