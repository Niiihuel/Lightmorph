//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#pragma once

#include "Rendering/SurfaceRegistry.h"
#include "Scene/VideoFrame.h"
#include "Vulkan/Contents/ContentRasterizer.h"
#include "Vulkan/DescriptorArena.h"
#include "Vulkan/Device.h"
#include "Vulkan/FrameEncoder.h"
#include "Vulkan/ShaderModule.h"
#include "Vulkan/SurfaceTable.h"
#include <vulkan/vulkan.h>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

namespace lightmorph::vulkan {

/// How the images of a decoder that only the driver understands are read, and what draws with them.
struct VideoConversion;

/// A frame of a video on the graphics card.
struct VideoPicture {
    /// The planes as textures: those the decoder wrote, or copies that the first draw makes of the ones it left in the
    /// memory of the host or in an image that it goes on using.
    std::vector<rendering::SurfaceRef> planes;
    std::shared_ptr<const VideoConversion> conversion;
    /// The last draw, for as long as it is the size asked for.
    rendering::SurfaceRef drawn;
    uint32_t width = 0;
    uint32_t height = 0;
};

/// Turns the frames of videos into red, green and blue (`Shaders/VideoFrame.frag`).
class VideoFramePass {
public:
    VideoFramePass(Device &device, FrameEncoder &encoder);
    ~VideoFramePass();

    VideoFramePass(const VideoFramePass &) = delete;
    VideoFramePass &operator=(const VideoFramePass &) = delete;

    /// `frame` on the graphics card. `keep` keeps alive what the frame owns while the GPU reads it. Nothing when
    /// this device cannot read it.
    std::optional<VideoPicture>
    open(const VideoFrame &frame, std::shared_ptr<const void> keep, SurfaceTable &surfaces);

    /// The surface whose first `width` x `height` texels, which become those the frame needs, show `frame`.
    /// Null when it cannot be drawn.
    rendering::SurfaceRef draw(
        VideoPicture &picture,
        const VideoFrame &frame,
        uint32_t &width,
        uint32_t &height,
        DescriptorArena &descriptors,
        ContentContext &context
    );

    /// Lets go of the textures that no picture has used for some frames.
    void endFrame();
    void purge() { textures_.clear(); }
    uint64_t bytes() const;

private:
    struct Texture {
        std::shared_ptr<Image> image;
        uint64_t lastFrame = 0;
    };

    std::shared_ptr<Image>
    texture(uint32_t width, uint32_t height, VkFormat format, VkImageUsageFlags usage, FrameMetrics *metrics);
    bool copyPlanes(VideoPicture &picture, const VideoFrame &frame, ContentContext &context);
    bool copyDecoded(VideoPicture &picture, const VideoFrame &frame, ContentContext &context);
    bool record(
        const rendering::SurfaceRef &target,
        uint32_t width,
        uint32_t height,
        const VideoPicture &picture,
        const VideoFrameDraw &draw,
        DescriptorArena &descriptors
    );
    std::shared_ptr<VideoConversion> makeConversion(VkSampler sampler);
    VkPipeline pipeline(const VideoConversion &conversion, VkFormat format);

    Device &device_;
    FrameEncoder &encoder_;
    ShaderModule vertex_;
    ShaderModule fragment_;
    /// For planes that any sampler reads, and by the format of the driver's own for the others.
    std::shared_ptr<VideoConversion> planes_;
    std::unordered_map<uint64_t, std::shared_ptr<VideoConversion>> conversions_;
    /// What planes are copied to and pictures are drawn in: one is free when nothing else holds it.
    std::vector<Texture> textures_;
    uint64_t frame_ = 0;
};

} // namespace lightmorph::vulkan
