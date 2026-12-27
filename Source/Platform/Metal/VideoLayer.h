//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#pragma once
#include "Rendering/VideoPresenter.h"
#import <QuartzCore/QuartzCore.h>
#include <functional>
#include <memory>

namespace lightmorph::metal {

/// Shows a video in a layer of its own, over the `CAMetalLayer` of a window (`LayerRenderer::setVideoPresenter`). Core
/// Animation takes the picture from the surface its decoder wrote.
///
/// What it changes shows with the current transaction. While it shows a video, the window has to present its drawables in
/// theirs (`CAMetalLayer.presentsWithTransaction`), so that the video leaves together with the frame that covers it.
/// Only for the main thread.
class VideoLayer final : public rendering::VideoPresenter {
public:
    /// `colorSpace` tells the one in which the display takes what `window` presents, for the pictures to be read as the
    /// renderer's: null when it does not know.
    VideoLayer(CAMetalLayer *window, std::function<CGColorSpaceRef()> colorSpace);
    ~VideoLayer() override;
    VideoLayer(const VideoLayer &) = delete;
    VideoLayer &operator=(const VideoLayer &) = delete;

    bool isShown() const { return shown_ != nullptr; }

    bool show(const std::shared_ptr<const ImageSource> &video, Rect picture, rendering::PixelBounds seen) override;
    void hide() override;
    /// The transaction does it.
    void present() override {}

private:
    __weak CAMetalLayer *window_;
    std::function<CGColorSpaceRef()> colorSpace_;
    /// The part that is seen, and in it the whole picture.
    CALayer *part_;
    CALayer *picture_;
    std::shared_ptr<const ImageSource> shown_;
    /// The one before, which the display can still be reading.
    std::shared_ptr<const ImageSource> last_;
};

} // namespace lightmorph::metal
