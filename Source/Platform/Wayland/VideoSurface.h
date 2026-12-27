//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#pragma once
#include "Rendering/VideoPresenter.h"
#include <cstdint>
#include <memory>

struct wl_display;
struct wl_surface;

namespace lightmorph::wayland {

class FramePacer;

/// Shows a video in a surface of its own, over the one of a window (`vulkan::LayerRenderer::setVideoPresenter`). The
/// compositor takes the picture from the buffer its decoder wrote, and can give it to the display as it is.
///
/// What it changes shows with the window's next commit, so that both are always of the same frame. It goes away before
/// its window and its pacer, and belongs to the thread of the pacer.
class VideoSurface final : public rendering::VideoPresenter {
public:
    /// Null on a compositor that cannot be told the colors of a video, or that takes no buffer of a decoder: its colors
    /// would change each time something comes over it. Also with LIGHTMORPH_DIRECT_VIDEO=0.
    static std::shared_ptr<VideoSurface> create(wl_display *display, wl_surface *window, FramePacer &pacer);
    ~VideoSurface() override;
    VideoSurface(const VideoSurface &) = delete;
    VideoSurface &operator=(const VideoSurface &) = delete;

    /// The window's size in the units of the compositor, and in pixels.
    void setWindowSize(int width, int height, int pixelWidth, int pixelHeight);

    bool show(const std::shared_ptr<const ImageSource> &video, Rect picture, rendering::PixelBounds seen)
        override;
    void hide() override;
    void present() override;

    /// How many pictures the compositor has not given back.
    size_t heldPictures() const;

private:
    struct State;
    explicit VideoSurface(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

} // namespace lightmorph::wayland
