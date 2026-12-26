//
//  Created by ktiays on 2026/11/8.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#import <Metal/Metal.h>
#include "Metal/Shaders/ShaderTypes.h"
#include "Rendering/BlurPassSequence.h"
#include "Rendering/FrameBuilder.h"
#include "Rendering/GaussianBlurRender.h"
#include <optional>
#include <string>

NS_ASSUME_NONNULL_BEGIN

namespace lightmorph::metal {

class RenderContext;
class ShaderResources;

lightmorph::rendering::BlurCapabilities blurCapabilities(ShaderResources &resources);

struct BlurSurfaceTexture {
    id<MTLTexture> _Nullable texture = nil;
    lightmorph::rendering::PixelBounds bounds;
};

struct BlurSourceInput {
    id<MTLTexture> texture = nil;
    shader::InputRegion region;
    bool mipmapped = false;
    simd_int2 anchor = simd_make_int2(0, 0);
    MTLPixelFormat pixelFormat = MTLPixelFormatInvalid;
};

std::optional<BlurSurfaceTexture> prepareBlurSource(
    const BlurSourceInput &input,
    const lightmorph::rendering::PixelBounds &bounds,
    RenderContext &context
);

bool encodeBlurPassSequence(
    const lightmorph::rendering::BlurPassSequence &sequence,
    const BlurSurfaceTexture &source,
    const BlurSurfaceTexture &destination,
    MTLPixelFormat levelPixelFormat,
    RenderContext &context,
    std::string *_Nullable failure = nullptr,
    std::array<float, 4> color = {1, 1, 1, 1}
);

lightmorph::rendering::SurfaceRef prepareBlurSourceSurface(
    const lightmorph::rendering::RenderContent &input,
    const lightmorph::rendering::PixelBounds &bounds,
    RenderContext &context
);

lightmorph::rendering::SurfaceRef drawBlurSurface(
    const lightmorph::rendering::BlurDraw &blur,
    RenderContext &context,
    std::string &failure
);

} // namespace lightmorph::metal

NS_ASSUME_NONNULL_END
