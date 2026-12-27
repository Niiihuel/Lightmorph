//
//  Created by ktiays on 2026/9/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once
#include "Metal/Contents/ContentRasterizer.h"
#include "Scene/ImageContent.h"

namespace lightmorph::metal {
class ImageContent : public ContentRasterizer {
public:
    explicit ImageContent(lightmorph::ImageContent &content) : content_(content) {}
    lightmorph::LayerContent &model() const override { return content_; }
    bool rendersRegions() const override { return content_.rasterizesRegions(); }
    RasterStaging rasterStaging() const override { return RasterStaging::upload; }
    bool rasterize(const StagingTarget &target, const std::optional<lightmorph::Rect> &region, RenderContext &context) override;
    id<MTLTexture> standaloneTexture(CGSize targetPixelSize, RenderContext &context) override;
    bool takesVideoFrame(id<MTLDevice> device) override;
    rendering::SurfaceRef drawVideoFrame(uint32_t &width, uint32_t &height, RenderContext &context) override;
    void releaseTransientResources() override;
    void discardUnrenderedTextures() override;
    uint64_t retainedTextureBytes() const override;
    bool rendersOpaque() const override { return opaque_; }
    std::optional<RasterInputs> rasterInputs() const override { return RasterInputs{content_.revision()}; }
private:
    CGSize pixelSize() const;
    /// Makes the image's bitmap and notes whether every pixel of it has alpha 255. The source keeps
    /// the image and the texture gets it: a third copy here would only hold memory.
    bool makeNativeBitmap(size_t width, size_t height, std::vector<uint8_t> &pixels);
    /// Writes the target's BGRA8 pixels into its region of the CPU-writable staging texture.
    static bool upload(const std::vector<uint8_t> &pixels, const StagingTarget &target);
    lightmorph::ImageContent &content_;
    std::vector<std::pair<id<MTLDevice>, id<MTLTexture>>> mipmappedTextures_;
    /// The memory of the source's video frame as a texture, and the content's revision it is of.
    id<MTLTexture> videoTexture_ = nil;
    std::optional<uint64_t> videoRevision_;
    /// Whether the last whole-image rasterization had alpha 255 in every pixel; a region
    /// rasterization clears it.
    bool opaque_ = false;
};
} // namespace lightmorph::metal
