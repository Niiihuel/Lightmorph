//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#pragma once

#include "Rendering/SurfaceRegistry.h"
#include "Scene/VideoFrame.h"
#include "WebGL/FrameEncoder.h"
#include "WebGL/Program.h"
#include "WebGL/SurfaceTable.h"
#include "WebGL/Texture.h"
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace lightmorph::webgl {

/// A frame of a video on the graphics card.
struct VideoPicture {
    /// What its element showed at the first draw.
    rendering::SurfaceRef copy;
    /// The last draw, for as long as it is the size asked for.
    rendering::SurfaceRef drawn;
    uint32_t width = 0;
    uint32_t height = 0;
};

/// Draws the pictures of a page's videos (`VideoFrame::element`). The browser copies one from its decoder to a
/// texture, already in red, green and blue and without passing through the memory of the page, and
/// `Shaders/VideoFrame.glsl` brings it to the size it is seen at.
class VideoFramePass {
public:
    VideoFramePass(FrameEncoder &encoder, SurfaceTable &surfaces);
    ~VideoFramePass();
    VideoFramePass(const VideoFramePass &) = delete;
    VideoFramePass &operator=(const VideoFramePass &) = delete;

    void prepareAsync(ProgramPreparation &preparation);

    /// Whether the browser gives what the element of `frame` shows. One that it does not is rasterized.
    bool takes(VideoPicture &picture, const VideoFrame &frame);

    /// The surface whose first `width` x `height` texels, which become those the frame needs, show `frame`.
    /// Null when it cannot be drawn.
    rendering::SurfaceRef draw(VideoPicture &picture, const VideoFrame &frame, uint32_t &width, uint32_t &height);

    /// Lets go of the textures that no picture has used for some frames.
    void endFrame();
    void purge();
    uint64_t bytes() const;

private:
    struct Slot {
        std::shared_ptr<Texture> texture;
        uint64_t lastFrame = 0;
    };

    std::shared_ptr<Texture> texture(uint32_t width, uint32_t height, bool forElement);
    bool copy(VideoPicture &picture, const VideoFrame &frame);

    FrameEncoder &encoder_;
    SurfaceTable &surfaces_;
    ProgramCache programs_;
    GLuint sampler_ = 0;
    GLuint vertexArray_ = 0;
    /// What elements are copied to and pictures are drawn in: one is free when nothing else holds it.
    std::vector<Slot> textures_;
    /// The elements that were asked for, and whether the browser gave them.
    std::unordered_map<int, bool> elements_;
    uint64_t frame_ = 0;
};

} // namespace lightmorph::webgl
