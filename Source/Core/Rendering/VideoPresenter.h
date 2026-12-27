//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#pragma once
#include "Rendering/SurfaceCache.h"
#include "Scene/ImageContent.h"
#include <memory>

namespace lightmorph::rendering {

class SceneSnapshot;

/// Shows over what a renderer draws, and without drawing it, the picture of a video that nothing covers
/// (`SceneSnapshot::directVideo`).
class VideoPresenter {
public:
    virtual ~VideoPresenter() = default;
    /// From the window's next frame on, shows the frame of `video` (`ImageSource::videoFrame`), which all of it takes
    /// `picture` and is seen in `seen`, in pixels of the window. Keeps `video` for as long as the display reads it.
    /// Returns false, and changes nothing, when it would not look as if it were drawn.
    virtual bool show(const std::shared_ptr<const ImageSource> &video, Rect picture, PixelBounds seen) = 0;
    /// From the window's next frame on, shows nothing.
    virtual void hide() = 0;
    /// Makes a frame of the window with what `show` changed, and with nothing drawn.
    virtual void present() = 0;
};

/// What a renderer gives its presenter, frame after frame.
class VideoPresentation {
public:
    /// The one there was hides what it shows. The window is to be drawn whole after it.
    void setPresenter(std::shared_ptr<VideoPresenter> presenter);
    /// Shows apart the video that nothing covers in the frame just built. It is drawn below too, so that the picture is
    /// there when something comes over it.
    void update(const SceneSnapshot &scene, double renderScale);
    /// Gives the presenter the video's new picture, when nothing else has changed since `update`, and presents it. The
    /// changes stay for the next frame that is drawn. False when the frame has to be drawn.
    bool presentNextPicture(const SceneSnapshot &scene, double renderScale);

private:
    std::shared_ptr<VideoPresenter> presenter_;
    /// The layer whose video shows, and where.
    std::weak_ptr<Layer> shown_;
    Rect picture_;
    PixelBounds part_;
    Size size_;
};

} // namespace lightmorph::rendering
