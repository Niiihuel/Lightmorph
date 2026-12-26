//
//  Created by ktiays on 2026/9/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Metal/Contents/ImageContent.h"
#include <cmath>
#include <algorithm>

namespace lightmorph::metal {
CGSize ImageContent::pixelSize() const {
    const auto source = content_.source();
    const auto size = source ? source->pixelSize() : Size{};
    return CGSizeMake(size.width, size.height);
}


static constexpr double kMinificationThreshold = 0.5;

/// Whether every pixel of a premultiplied BGRA8 bitmap has alpha 255.
static bool allPixelsOpaque(const std::vector<uint8_t> &pixels) {
    for (size_t index = 3; index < pixels.size(); index += 4) {
        if (pixels[index] != 255) {
            return false;
        }
    }
    return !pixels.empty();
}

bool ImageContent::makeNativeBitmap(size_t width, size_t height, std::vector<uint8_t> &pixels) {
    if (!content_.copyPixels(width, height, pixels)) {
        return false;
    }
    // Only for a source that can be opaque: what is uploaded is what is checked.
    opaque_ = content_.source()->isOpaque() && allPixelsOpaque(pixels);
    return true;
}

bool ImageContent::rasterize(const StagingTarget &target, const std::optional<lightmorph::Rect> &region, RenderContext &context) {
    const size_t width = target.width;
    const size_t height = target.height;
    if (region) {
        if (width == 0 || height == 0 || region->size.width != width || region->size.height != height) {
            return NO;
        }
        // Only the region is rasterized; the whole image's bitmap is neither made nor kept.
        opaque_ = false;
        std::vector<uint8_t> pixels;
        if (!content_.copyRegionPixels(*region, pixels)) {
            return NO;
        }
        return upload(pixels, target);
    }
    if (!content_.source()) {
        return NO;
    }
    const CGSize contentSize = pixelSize();
    if (width == 0 || height == 0 || contentSize.width <= 0 || contentSize.height <= 0) {
        return NO;
    }
    std::vector<uint8_t> pixels;
    return makeNativeBitmap(width, height, pixels) && upload(pixels, target);
}

bool ImageContent::upload(const std::vector<uint8_t> &pixels, const StagingTarget &target) {
    if (!target.texture || target.texture.pixelFormat != MTLPixelFormatBGRA8Unorm || pixels.size() < (size_t)target.width * target.height * 4) {
        return NO;
    }
    [target.texture replaceRegion:MTLRegionMake2D(target.originX, target.originY, target.width, target.height)
                      mipmapLevel:0
                        withBytes:pixels.data()
                      bytesPerRow:target.width * 4];
    return YES;
}

id<MTLTexture> ImageContent::standaloneTexture(CGSize targetPixelSize, RenderContext &context) {
    if (!content_.source()) {
        return nil;
    }
    for (const auto &cached : mipmappedTextures_) {
        if (cached.first == context.device) {
            return cached.second;
        }
    }
    const CGSize pixelSize = this->pixelSize();
    if (pixelSize.width <= 0 || pixelSize.height <= 0) {
        return nil;
    }
    const double scaleX = targetPixelSize.width / pixelSize.width;
    const double scaleY = targetPixelSize.height / pixelSize.height;
    if (scaleX > kMinificationThreshold && scaleY > kMinificationThreshold) {
        return nil;  // Not minified enough: the atlas path is used.
    }

    const size_t width = (size_t)pixelSize.width;
    const size_t height = (size_t)pixelSize.height;
    std::vector<uint8_t> pixels;
    if (!makeNativeBitmap(width, height, pixels)) {
        return nil;
    }

    id<MTLDevice> device = context.device;
    // Mip levels keep the image's own format and are generated on the GPU from the uploaded level 0.
    MTLTextureDescriptor *descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                          width:width
                                                                                         height:height
                                                                                      mipmapped:YES];
    descriptor.usage = MTLTextureUsageShaderRead;
    descriptor.storageMode = MTLStorageModePrivate;
    countTextureAllocation(context.frameMetrics.get());
    id<MTLTexture> mipTexture = [device newTextureWithDescriptor:descriptor];
    if (!mipTexture) {
        return nil;
    }

    id<MTLTexture> staging = context.acquireStagingTexture(width, height, MTLPixelFormatBGRA8Unorm);
    if (!staging) {
        return nil;
    }
    [staging replaceRegion:MTLRegionMake2D(0, 0, width, height) mipmapLevel:0 withBytes:pixels.data() bytesPerRow:width * 4];

    // Mipmaps are generated on this image's own texture only, never across a packed atlas.
    const auto surface = context.surface(mipTexture);
    std::vector<lightmorph::rendering::BlitStep> steps;
    steps.push_back(lightmorph::rendering::BlitStep::copy(context.surface(staging), 0, 0, (uint32_t)width, (uint32_t)height, surface, 0, 0));
    steps.push_back(lightmorph::rendering::BlitStep::generateMipmaps(surface));
    encodeBlitSteps(context.currentCommandBuffer, context.frameMetrics.get(), std::move(steps));
    countMipmapGeneration(context.frameMetrics.get(), mipTexture);

    mipmappedTextures_.push_back({device, mipTexture});
    return mipTexture;
}

void ImageContent::releaseTransientResources() {
    mipmappedTextures_.clear();
}

void ImageContent::discardUnrenderedTextures() {
    // A mipmapped texture is stored when it is requested and its levels are written by the frame's
    // compute and blit tasks.
    mipmappedTextures_.clear();
}

uint64_t ImageContent::retainedTextureBytes() const {
    uint64_t bytes = 0;
    for (const auto &entry : mipmappedTextures_) {
        bytes += entry.second.allocatedSize;
    }
    return bytes;
}

} // namespace lightmorph::metal
