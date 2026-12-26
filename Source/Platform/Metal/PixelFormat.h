//
//  Created by ktiays on 2026/9/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include "Rendering/ContentEncoding.h"
#include "Rendering/TextureDescriptor.h"
#import <Metal/Metal.h>
#include <optional>

namespace lightmorph::metal {

inline MTLPixelFormat pixelFormat(PixelFormat format) {
    switch (format) {
        case PixelFormat::Invalid:
            return MTLPixelFormatInvalid;
        case PixelFormat::BGRA8Unorm:
            return MTLPixelFormatBGRA8Unorm;
        case PixelFormat::R16Unorm:
            return MTLPixelFormatR16Unorm;
        case PixelFormat::R32Float:
            return MTLPixelFormatR32Float;
        case PixelFormat::RGBA16Unorm:
            return MTLPixelFormatRGBA16Unorm;
        case PixelFormat::RGBA16Float:
            return MTLPixelFormatRGBA16Float;
        case PixelFormat::RGBA32Float:
            return MTLPixelFormatRGBA32Float;
        case PixelFormat::RGB10A2Unorm:
            return MTLPixelFormatRGB10A2Unorm;
        case PixelFormat::RG16Float:
            return MTLPixelFormatRG16Float;
    }
    return MTLPixelFormatInvalid;
}

/// The Core format of `format`, or `PixelFormat::Invalid` for a native format Core has no counterpart for.
inline lightmorph::PixelFormat corePixelFormat(MTLPixelFormat format) {
    switch (format) {
        case MTLPixelFormatBGRA8Unorm:
            return lightmorph::PixelFormat::BGRA8Unorm;
        case MTLPixelFormatR16Unorm:
            return lightmorph::PixelFormat::R16Unorm;
        case MTLPixelFormatR32Float:
            return lightmorph::PixelFormat::R32Float;
        case MTLPixelFormatRGBA16Unorm:
            return lightmorph::PixelFormat::RGBA16Unorm;
        case MTLPixelFormatRGBA16Float:
            return lightmorph::PixelFormat::RGBA16Float;
        case MTLPixelFormatRGBA32Float:
            return lightmorph::PixelFormat::RGBA32Float;
        case MTLPixelFormatRGB10A2Unorm:
            return lightmorph::PixelFormat::RGB10A2Unorm;
        case MTLPixelFormatRG16Float:
            return lightmorph::PixelFormat::RG16Float;
        default:
            return lightmorph::PixelFormat::Invalid;
    }
}

inline DestinationPrecision destinationPrecision(MTLPixelFormat format) {
    switch (format) {
        case MTLPixelFormatBGRA8Unorm:
        case MTLPixelFormatBGRA8Unorm_sRGB:
        case MTLPixelFormatRGBA8Unorm:
        case MTLPixelFormatRGBA8Unorm_sRGB:
            return DestinationPrecision::Unorm8;
        case MTLPixelFormatRGB10A2Unorm:
        case MTLPixelFormatBGR10A2Unorm:
            return DestinationPrecision::Unorm10;
        case MTLPixelFormatRGBA16Unorm:
            return DestinationPrecision::Unorm16;
        case MTLPixelFormatRGBA16Float:
            return DestinationPrecision::Float16;
        case MTLPixelFormatRGBA32Float:
            return DestinationPrecision::Float32;
        case MTLPixelFormatBGRA10_XR:
        case MTLPixelFormatBGRA10_XR_sRGB:
        case MTLPixelFormatBGR10_XR:
        case MTLPixelFormatBGR10_XR_sRGB:
            return DestinationPrecision::ExtendedRange;
        default:
            return DestinationPrecision::Unknown;
    }
}

/// The format of the offscreen surfaces of a frame drawn into `destination`
/// (`lightmorph::intermediatePixelFormat`).
inline MTLPixelFormat intermediatePixelFormat(MTLPixelFormat destination) {
    return pixelFormat(lightmorph::intermediatePixelFormat(destinationPrecision(destination)));
}

inline MTLTextureUsage textureUsage(TextureUsage usage) {
    const auto bits = static_cast<uint8_t>(usage);
    MTLTextureUsage result = MTLTextureUsageUnknown;
    if (bits & static_cast<uint8_t>(TextureUsage::ShaderRead)) {
        result |= MTLTextureUsageShaderRead;
    }
    if (bits & static_cast<uint8_t>(TextureUsage::ShaderWrite)) {
        result |= MTLTextureUsageShaderWrite;
    }
    if (bits & static_cast<uint8_t>(TextureUsage::RenderTarget)) {
        result |= MTLTextureUsageRenderTarget;
    }
    return result;
}

} // namespace lightmorph::metal
