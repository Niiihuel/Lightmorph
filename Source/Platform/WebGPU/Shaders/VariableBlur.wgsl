//
//  Created by ktiays on 2026/11/9.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

// 9-tap separable binomial [1/4, 1/2, 1/4] (x) [1/4, 1/2, 1/4] Gaussian mip pyramid
// and continuous-LOD variable blur composition.

struct InputRegion {
    atlasRect: vec4f,
    sampleRect: vec4f,
    frameMin: vec2f,
    frameMax: vec2f,
}

fn inputLocal(region: InputRegion, position: vec2f) -> vec2f {
    return (position - region.frameMin) / (region.frameMax - region.frameMin);
}

fn inputUV(region: InputRegion, local: vec2f, textureSize: vec2f) -> vec2f {
    return clampUVToSampleRect(mix(region.atlasRect.xy, region.atlasRect.zw, local), region.sampleRect, textureSize);
}

// MARK: - Pyramid generation

@group(0) @binding(0) var chainInput: texture_2d<f32>;
@group(0) @binding(1) var chainLevel: texture_storage_2d<CHAIN_FORMAT, write>;
@group(0) @binding(2) var chainSampler: sampler;

struct CopyUniforms {
    input: InputRegion,
    origin: vec2f,
    clampMin: vec2f,
    clampMax: vec2f,
    width: u32,
    height: u32,
    skipsBaseLevel: i32,
}

struct DownsampleUniforms {
    texel: vec2f,
    width: u32,
    height: u32,
}

@group(0) @binding(3) var<storage, read> copyUniforms: CopyUniforms;
@group(0) @binding(4) var<storage, read> mirrorUniforms: CopyUniforms;
@group(0) @binding(5) var<storage, read> downsampleUniforms: DownsampleUniforms;

// Outside the input lies its mirror for a glass, and nothing for a variable blur.
fn sampleTexel(u: CopyUniforms, isMirrored: bool, index: vec2f, size: vec2f) -> vec4f {
    var pixel = index - u.origin;
    if (isMirrored) {
        pixel = select(pixel, 2.0 * u.clampMin - pixel, pixel < u.clampMin);
        pixel = select(pixel, 2.0 * u.clampMax - pixel, pixel > u.clampMax);
        pixel = clamp(pixel, u.clampMin, u.clampMax);
    }
    let local = inputLocal(u.input, pixel + 0.5);
    if (!isMirrored && (any(local < vec2f(0.0)) || any(local >= vec2f(1.0)))) {
        return vec4f(0.0);
    }
    return textureSampleLevel(chainInput, chainSampler, inputUV(u.input, local, size), 0.0);
}

// Whether the texel at `first` and the next ones are the input's own.
fn holdsBox(u: CopyUniforms, isMirrored: bool, first: vec2f) -> bool {
    if (isMirrored) {
        return all(first >= u.clampMin) && all(first + 1.0 <= u.clampMax);
    }
    return all(first + 0.5 >= u.input.frameMin) && all(first + 1.5 < u.input.frameMax);
}

fn sampleBox2x2(u: CopyUniforms, isMirrored: bool, index: vec2f, size: vec2f, unitTexelStep: bool) -> vec4f {
    let first = index - u.origin;
    if (unitTexelStep && holdsBox(u, isMirrored, first)) {
        let local = inputLocal(u.input, first + 1.0);
        return textureSampleLevel(chainInput, chainSampler, inputUV(u.input, local, size), 0.0);
    }
    return 0.25 * (
        sampleTexel(u, isMirrored, index, size) +
        sampleTexel(u, isMirrored, index + vec2f(1.0, 0.0), size) +
        sampleTexel(u, isMirrored, index + vec2f(0.0, 1.0), size) +
        sampleTexel(u, isMirrored, index + vec2f(1.0, 1.0), size)
    );
}

fn combineBinomial3x3(center: vec4f, cardinalSum: vec4f, diagonalSum: vec4f) -> vec4f {
    return center * 0.25 + cardinalSum * 0.125 + diagonalSum * 0.0625;
}

fn writeFirstLevel(u: CopyUniforms, isMirrored: bool, gid: vec2u) {
    if (gid.x >= u.width || gid.y >= u.height) {
        return;
    }
    let size = vec2f(textureDimensions(chainInput));
    if (u.skipsBaseLevel == 0) {
        textureStore(chainLevel, gid, sampleTexel(u, isMirrored, vec2f(gid), size));
        return;
    }
    let frameExtent = u.input.frameMax - u.input.frameMin;
    let texelExtent = (u.input.atlasRect.zw - u.input.atlasRect.xy) * size;
    let texelOrigin = u.input.atlasRect.xy * size - u.input.frameMin - u.origin;
    let unitTexelStep = all(abs(texelExtent - frameExtent) < vec2f(1e-3)) &&
        all(abs(texelOrigin - round(texelOrigin)) < vec2f(1e-3));
    let base = 2.0 * vec2f(gid);
    let center = sampleBox2x2(u, isMirrored, base, size, unitTexelStep);
    let cardinalSum = sampleBox2x2(u, isMirrored, base + vec2f(-2.0, 0.0), size, unitTexelStep) +
        sampleBox2x2(u, isMirrored, base + vec2f(2.0, 0.0), size, unitTexelStep) +
        sampleBox2x2(u, isMirrored, base + vec2f(0.0, -2.0), size, unitTexelStep) +
        sampleBox2x2(u, isMirrored, base + vec2f(0.0, 2.0), size, unitTexelStep);
    let diagonalSum = sampleBox2x2(u, isMirrored, base + vec2f(-2.0, -2.0), size, unitTexelStep) +
        sampleBox2x2(u, isMirrored, base + vec2f(-2.0, 2.0), size, unitTexelStep) +
        sampleBox2x2(u, isMirrored, base + vec2f(2.0, -2.0), size, unitTexelStep) +
        sampleBox2x2(u, isMirrored, base + vec2f(2.0, 2.0), size, unitTexelStep);
    textureStore(chainLevel, gid, combineBinomial3x3(center, cardinalSum, diagonalSum));
}

@compute @workgroup_size(16, 16)
fn variableBlurCopyKernel(@builtin(global_invocation_id) gid: vec3u) {
    writeFirstLevel(copyUniforms, false, gid.xy);
}

@compute @workgroup_size(16, 16)
fn variableBlurMirrorCopyKernel(@builtin(global_invocation_id) gid: vec3u) {
    writeFirstLevel(mirrorUniforms, true, gid.xy);
}

// `kVariableBlurEdge`.
const kEdge = 2u;

@compute @workgroup_size(16, 16)
fn variableBlurDownsampleKernel(@builtin(global_invocation_id) gid: vec3u) {
    let u = downsampleUniforms;
    let size = vec2u(u.width, u.height);
    // Where the texture is larger, the edge goes on for the texels that the level below reads past it.
    if (any(gid.xy >= min(size + kEdge, textureDimensions(chainLevel)))) {
        return;
    }
    let centerUV = (vec2f(min(gid.xy, size - 1u)) + 0.5) * u.texel;
    let stepX = vec2f(u.texel.x, 0.0);
    let stepY = vec2f(0.0, u.texel.y);
    let center = textureSampleLevel(chainInput, chainSampler, centerUV, 0.0);
    let cardinalSum = textureSampleLevel(chainInput, chainSampler, centerUV - stepX, 0.0) +
        textureSampleLevel(chainInput, chainSampler, centerUV + stepX, 0.0) +
        textureSampleLevel(chainInput, chainSampler, centerUV - stepY, 0.0) +
        textureSampleLevel(chainInput, chainSampler, centerUV + stepY, 0.0);
    let diagonalSum = textureSampleLevel(chainInput, chainSampler, centerUV - stepX - stepY, 0.0) +
        textureSampleLevel(chainInput, chainSampler, centerUV - stepX + stepY, 0.0) +
        textureSampleLevel(chainInput, chainSampler, centerUV + stepX - stepY, 0.0) +
        textureSampleLevel(chainInput, chainSampler, centerUV + stepX + stepY, 0.0);
    textureStore(chainLevel, gid.xy, combineBinomial3x3(center, cardinalSum, diagonalSum));
}

// MARK: - Composition pass

struct VariableBlurUniforms {
    maskAtlasRect: vec4f,
    maskSampleRect: vec4f,
    maskFrameMin: vec2f,
    maskFrameMax: vec2f,
    fillMaskAtlasRect: vec4f,
    fillMaskSampleRect: vec4f,
    fillMaskFrameMin: vec2f,
    fillMaskFrameMax: vec2f,
    inputAtlasRect: vec4f,
    inputSampleRect: vec4f,
    inputFrameMin: vec2f,
    inputFrameMax: vec2f,
    chainOrigin: vec2f,
    chainSize: vec2f,
    chainTextureSize: vec2f,
    drawableSize: vec2f,
    maxBlur: f32,
    fillRadius: f32,
    darkenOpacity: f32,
    lightenOpacity: f32,
    normalOpacity: f32,
    hasMask: i32,
    hasFillMask: i32,
    drawsFill: i32,
    normalizesEdges: i32,
    fade: i32,
    tailLevel: f32,
    readsInput: i32,
}

@group(0) @binding(6) var chain: texture_2d<f32>;
@group(0) @binding(7) var mask: texture_2d<f32>;
@group(0) @binding(8) var fillMask: texture_2d<f32>;
@group(0) @binding(9) var drawSampler: sampler;
@group(0) @binding(10) var<storage, read> u: VariableBlurUniforms;
@group(0) @binding(11) var chainTail: texture_2d<f32>;
@group(0) @binding(12) var blurInput: texture_2d<f32>;

@vertex
fn variableBlurVertex(@builtin(vertex_index) index: u32) -> @builtin(position) vec4f {
    let corner = vec2f(f32(index & 1u), f32((index >> 1u) & 1u));
    return vec4f(corner * 2.0 - 1.0, 0.0, 1.0);
}

fn evaluateMaskCoverage(
    coverage: texture_2d<f32>,
    pixel: vec2f,
    atlasRect: vec4f,
    sampleRect: vec4f,
    frameMin: vec2f,
    frameMax: vec2f,
    enabled: bool
) -> f32 {
    if (!enabled) {
        return 1.0;
    }
    if (any(frameMax <= frameMin)) {
        return 0.0;
    }
    let local = (pixel - frameMin) / (frameMax - frameMin);
    if (any(local < vec2f(0.0)) || any(local >= vec2f(1.0))) {
        return 0.0;
    }
    let size = vec2f(textureDimensions(coverage));
    let uv = mix(atlasRect.xy, atlasRect.zw, local);
    return saturate(textureSampleLevel(coverage, drawSampler, clampUVToSampleRect(uv, sampleRect, size), 0.0).a);
}

fn blurSigmaToLod(sigma: f32) -> f32 {
    if (sigma <= 0.0) {
        return 0.0;
    }
    return 0.5 * log2(1.0 + (12.0 / 11.0) * sigma * sigma);
}

// The chain fills a part of its texture; from `tailLevel` on it is in one of its own size.
fn sampleChain(position: vec2f, lod: f32) -> vec4f {
    if (lod >= u.tailLevel) {
        return textureSampleLevel(chainTail, drawSampler, position / u.chainSize, lod - u.tailLevel);
    }
    return textureSampleLevel(chain, drawSampler, position / u.chainTextureSize, lod);
}

// `lod` counts from the full resolution, which is the input itself where the chain starts with half of it.
fn sampleBlur(pixel: vec2f, lod: f32) -> vec4f {
    let position = pixel + u.chainOrigin;
    if (u.readsInput == 0) {
        return sampleChain(position, lod);
    }
    let reduced = sampleChain(0.5 * position, max(lod - 1.0, 0.0));
    if (lod >= 1.0) {
        return reduced;
    }
    let region = InputRegion(u.inputAtlasRect, u.inputSampleRect, u.inputFrameMin, u.inputFrameMax);
    let uv = inputUV(region, inputLocal(region, pixel), vec2f(textureDimensions(blurInput)));
    return mix(textureSampleLevel(blurInput, drawSampler, uv, 0.0), reduced, lod);
}

@fragment
fn variableBlurFragment(@builtin(position) position: vec4f) -> @location(0) vec4f {
    let pixel = position.xy;
    if (any(pixel < u.inputFrameMin) || any(pixel >= u.inputFrameMax)) {
        return vec4f(0.0);
    }
    let amount = evaluateMaskCoverage(
        mask,
        pixel,
        u.maskAtlasRect,
        u.maskSampleRect,
        u.maskFrameMin,
        u.maskFrameMax,
        u.hasMask != 0
    );
    let sigma = u.maxBlur * amount;
    let lod = blurSigmaToLod(sigma);
    var blur = sampleBlur(pixel, lod);
    if (u.normalizesEdges != 0) {
        blur = vec4f(blur.rgb / max(0.001, blur.a), 1.0);
    }
    if (u.drawsFill != 0) {
        let fillLod = blurSigmaToLod(u.fillRadius);
        let fillSample = sampleBlur(pixel, fillLod);
        let fillColor = fillSample.rgb / max(fillSample.a, 1e-6);
        let baseColor = blur.rgb / max(blur.a, 1e-6);
        let fillWeight = evaluateMaskCoverage(
            fillMask,
            pixel,
            u.fillMaskAtlasRect,
            u.fillMaskSampleRect,
            u.fillMaskFrameMin,
            u.fillMaskFrameMax,
            u.hasFillMask != 0
        );
        let darken = fillWeight * u.darkenOpacity;
        let lighten = fillWeight * u.lightenOpacity;
        var blended = darken * min(baseColor, fillColor) +
            lighten * max(baseColor, fillColor) +
            (1.0 - darken - lighten) * baseColor;
        blended = mix(blended, fillColor, fillWeight * u.normalOpacity);
        blur = vec4f(blended * blur.a, blur.a);
    }
    if (u.fade != 0) {
        blur *= smoothstep(0.0, 0.25, sigma);
    }
    return blur;
}
