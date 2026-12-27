//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace lightmorph {

/// The standards that say how the colors of a video become red, green and blue.
enum class VideoColorStandard { BT601, BT709, BT2020 };

/// How the values of a video tell light. The two of high dynamic range, SMPTE ST 2084 and Hybrid Log-Gamma, are
/// brought to what a display of standard range shows.
enum class VideoTransfer : uint8_t { Standard, PQ, HLG };

/// One plane of a video's frame, in the memory of the host or in a DMA buffer.
struct VideoPlane {
    uint32_t width = 0;
    uint32_t height = 0;
    /// 1 for luma or one color difference, 2 for both of them together.
    uint8_t components = 1;
    uint8_t bytesPerComponent = 1;
    size_t bytesPerRow = 0;
    const uint8_t *pixels = nullptr;
    /// A DMA buffer the frame owns, in place of `pixels`; -1 without one.
    int buffer = -1;
    uint64_t offset = 0;
    /// How the buffer is laid out (`DRM_FORMAT_MOD_*`).
    uint64_t modifier = 0;
};

/// A frame of a video as its decoder left it: what draws it converts it on the graphics card, at the size it
/// is seen at, and its pixels never pass through the host as red, green and blue. The image source that gives
/// it (`ImageSource::videoFrame`) keeps it alive while something reads it.
struct VideoFrame {
    /// Luma and the color differences, together or apart. None for a `native` picture, except Vulkan's.
    std::array<VideoPlane, 3> planes;
    size_t planeCount = 0;
    /// The part of the planes that is seen, from their first pixel, in pixels of luma.
    uint32_t width = 0;
    uint32_t height = 0;
    /// Quarters of a turn, clockwise, that show it upright.
    uint8_t turns = 0;
    /// The rows that turn (luma, blue difference, red difference, 1), as a texture gives them, into red, green
    /// and blue (`videoColorRows`).
    std::array<std::array<float, 4>, 3> colorRows{{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}}};
    VideoTransfer transfer = VideoTransfer::Standard;
    /// The brightest light of one of high dynamic range, in candelas per square meter.
    float peak = 1000;
    /// Whether the color differences belong to the first of each two pixels rather than between them.
    bool colorAtLeft = true;
    /// A picture of the platform's own: a `CVPixelBufferRef` on Apple's systems and an `AHardwareBuffer *` on
    /// Android. One that stores more than what is seen has a single plane, which only tells the whole size.
    /// On Linux and Windows a `vulkan::DecodedPicture *`, whose planes tell their sizes and nothing else.
    void *native = nullptr;
    /// How Android says that a `native` picture stores its colors (`ADataSpace`); 0 when it does not.
    int32_t dataSpace = 0;
    /// In a browser, the element or the frame that plays it: its place in `globalThis.lightmorphVideos`, or -1.
    int element = -1;
};

/// The rows of a frame's colors, whose values have `bits` bits. `highBits` tells that they are in the upper
/// bits of wider components, and not in the lower ones.
std::array<std::array<float, 4>, 3>
videoColorRows(VideoColorStandard standard, bool fullRange, int bits = 8, bool highBits = false);

/// How a pass draws a frame over the texels of its target: shaders take it as it is.
struct VideoFrameDraw {
    std::array<std::array<float, 4>, 3> colorRows;
    /// Where the target's corner is in the planes, whose sides are 1, and what a texel of it moves.
    std::array<float, 2> origin;
    std::array<float, 2> across;
    std::array<float, 2> down;
    /// The part of the planes that is seen.
    std::array<float, 2> extent;
    /// How far to the right the color differences are.
    float colorOffset;
    /// 1 for a texture that already gives red, green and blue.
    float textures;
    /// How many places of the planes the color of a texel is taken from, across and down it: what a texel
    /// covers of a video larger than its target.
    std::array<float, 2> samples;
    /// From a place in luma to the same one in the color differences: a side with an odd number of pixels has
    /// half a one of them past its end.
    std::array<float, 2> colorScale;
    /// The frame's `transfer` and `peak`.
    float transfer;
    float peak;
};
static_assert(sizeof(VideoFrameDraw) == 112, "seven vectors of four floats");

/// The draw of `frame` for a target of `width` x `height` texels, which become those it needs: never more than
/// the frame has.
VideoFrameDraw videoFrameDraw(const VideoFrame &frame, uint32_t &width, uint32_t &height);

/// The device whose decoder gives buffers that what draws can read, such as "/dev/dri/renderD128"; empty
/// before a graphics device that can read them is made, and without one. Any thread can ask.
std::string videoDecodingDevice();
void setVideoDecodingDevice(std::string path);

} // namespace lightmorph
