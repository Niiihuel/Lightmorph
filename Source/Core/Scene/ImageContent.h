//
//  Created by ktiays on 2026/9/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once
#include "Scene/LayerContent.h"

namespace lightmorph {
struct VideoFrame;

// Immutable image input. Rasterization writes top-down, premultiplied BGRA8 pixels.
// The image covers contentSize pixels; ImageContent supplies edge replication for padding.
class ImageSource {
public:
    virtual ~ImageSource() = default;
    virtual Size pixelSize() const = 0;
    virtual bool rasterize(size_t width, size_t height, Size contentSize, std::vector<uint8_t> &pixels) const = 0;
    /// Rasterizes the pixels of `region` (whole pixels inside the image) at the image's own size:
    /// region.width x region.height top-down, premultiplied BGRA8 pixels. The default rasterizes
    /// the whole image and copies the region out; a source that can draw part of itself overrides it.
    virtual bool rasterizeRegion(Rect region, std::vector<uint8_t> &pixels) const;
    /// Whether rasterization must run on the thread that created the source. A commit for a render
    /// thread rasterizes such a source on the owning thread when it copies the content, and only the
    /// pixels cross threads: whole, shown or not, kept in memory with the content, and not at all when
    /// the source cannot make them in one raster. Every other source is rasterized on whichever thread
    /// renders, once it is drawn and by regions when it is large, so prefer that.
    virtual bool rasterizesOnOwningThread() const { return false; }
    /// Whether every pixel the source rasterizes can be opaque: true for a decoded image without an
    /// alpha channel, derived from its format, never from a hint. A renderer still checks the
    /// rasterized pixels before drawing them without blending (an image drawn at a fractional size
    /// leaves partly covered edges); false, the default, skips that check.
    virtual bool isOpaque() const { return false; }
    /// The frame of a video the image is, for a backend that can draw it from where its decoder left it; null,
    /// the default, for every other image. It must stay as it is while the source lives, and the source can
    /// still be rasterized: a backend that cannot take the frame does that.
    virtual const VideoFrame *videoFrame() const { return nullptr; }
};

/// Replaces an owning-thread-only image source with a snapshot of its pixels.
bool resolveOwningThreadImageSource(std::shared_ptr<const ImageSource> &source);

class ImageContent : public LayerContent {
public:
    explicit ImageContent(std::shared_ptr<const ImageSource> source) : source_(std::move(source)) {}
    /// The source is immutable and shared with the copy.
    std::shared_ptr<LayerContent> makeCopy() const override { return std::make_shared<ImageContent>(*this); }
    void copyParameters(const LayerContent &source) override { *this = static_cast<const ImageContent &>(source); }
    /// Replaces a source that rasterizes on the owning thread with its pixels.
    bool resolveOwningThreadInputs() override;
    const std::shared_ptr<const ImageSource> &source() const { return source_; }
    bool isImageContent() const override { return true; }
    double scale() const { return scale_; }
    bool setScale(double scale);
    Size contentSize(double scale) override;
    Size rasterSize(double scale) override;
    bool copyPixels(size_t width, size_t height, std::vector<uint8_t> &pixels) const;
    /// True when the image has a whole-pixel size, so any region of whole pixels lies inside it.
    bool rasterizesRegions() const;
    /// The pixels of `region` (whole pixels inside the image), as `ImageSource::rasterizeRegion`.
    bool copyRegionPixels(Rect region, std::vector<uint8_t> &pixels) const;
private:
    std::shared_ptr<const ImageSource> source_;
    double scale_ = 1;
};
} // namespace lightmorph
