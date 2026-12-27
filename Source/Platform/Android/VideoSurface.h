//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#pragma once
#include "Rendering/VideoPresenter.h"
#include <functional>
#include <memory>

struct ANativeWindow;

namespace lightmorph::android {

/// Shows a video in a layer of its own, over the one of a window (`vulkan::LayerRenderer::setVideoPresenter`). The
/// system takes the picture from the buffer its decoder wrote, and can give it to the display as it is.
///
/// Nothing makes a layer and a window change in the same frame. So the layer comes once its video has been in place,
/// with nothing over it, for some frames; and when it goes, it waits for the same work of the graphics card as the
/// frame that is seen instead. It goes away before its window, and belongs to the thread that draws.
class VideoSurface final : public rendering::VideoPresenter {
public:
    /// `frameFence` gives a sync file that signals once all that was submitted is drawn, or -1. Null before Android 10,
    /// and where there is no such file.
    static std::shared_ptr<VideoSurface> create(ANativeWindow *window, std::function<int()> frameFence);
    ~VideoSurface() override;
    VideoSurface(const VideoSurface &) = delete;
    VideoSurface &operator=(const VideoSurface &) = delete;

    /// The window's size in pixels.
    void setWindowSize(int width, int height);

    bool show(const std::shared_ptr<const ImageSource> &video, Rect picture, rendering::PixelBounds seen)
        override;
    void hide() override;
    void present() override {}

private:
    struct State;
    explicit VideoSurface(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

} // namespace lightmorph::android
