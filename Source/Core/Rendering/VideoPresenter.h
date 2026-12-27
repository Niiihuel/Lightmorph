//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#pragma once
#include "Rendering/SurfaceCache.h"
#include "Scene/ImageContent.h"
#include <memory>

namespace lightmorph::rendering {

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

} // namespace lightmorph::rendering
