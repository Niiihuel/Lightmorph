//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#include "Scene/VideoFrame.h"
#include <algorithm>
#include <cmath>
#include <mutex>
#include <utility>

namespace lightmorph {

std::array<std::array<float, 4>, 3>
videoColorRows(VideoColorStandard standard, bool fullRange, int bits, bool highBits) {
    // How much of red and of blue is in luma.
    const auto [red, blue] = standard == VideoColorStandard::BT601 ? std::pair{0.299, 0.114}
        : standard == VideoColorStandard::BT709                     ? std::pair{0.2126, 0.0722}
                                                                    : std::pair{0.2627, 0.0593};
    const double green = 1 - red - blue;
    const double highest = double((1u << bits) - 1);
    const double step = double(1u << (bits - 8));
    // From what a texture gives, which divides by the highest value of the component, to the stored value.
    const double stored = bits == 8 ? 255 : highBits ? 65535 / double(1u << (16 - bits)) : 65535;
    const double lumaScale = stored / (fullRange ? highest : 219 * step);
    const double lumaOffset = fullRange ? 0 : -16.0 / 219;
    const double colorScale = stored / (fullRange ? highest : 224 * step);
    const double colorOffset = fullRange ? -128 * step / highest : -128.0 / 224;
    const auto row = [&](double fromBlue, double fromRed) {
        return std::array<float, 4>{
            float(lumaScale),
            float(fromBlue * colorScale),
            float(fromRed * colorScale),
            float(lumaOffset + (fromBlue + fromRed) * colorOffset),
        };
    };
    return {
        row(0, 2 * (1 - red)),
        row(-2 * blue * (1 - blue) / green, -2 * red * (1 - red) / green),
        row(2 * (1 - blue), 0),
    };
}

VideoFrameDraw videoFrameDraw(const VideoFrame &frame, uint32_t &width, uint32_t &height) {
    const bool sideways = frame.turns % 2;
    const uint32_t uprightWidth = std::max(1u, sideways ? frame.height : frame.width);
    const uint32_t uprightHeight = std::max(1u, sideways ? frame.width : frame.height);
    width = std::clamp(width, 1u, uprightWidth);
    height = std::clamp(height, 1u, uprightHeight);
    VideoFrameDraw draw{};
    draw.colorRows = frame.colorRows;
    draw.textures = float(std::max<size_t>(frame.planeCount, 1));
    draw.extent = {1, 1};
    draw.colorScale = {1, 1};
    draw.transfer = float(frame.transfer);
    // The curve that brings it down needs somewhere to come from.
    draw.peak = std::clamp(frame.peak, 250.0f, 10000.0f);
    if (frame.planeCount > 0) {
        const auto &luma = frame.planes[0];
        draw.extent = {float(frame.width) / float(luma.width), float(frame.height) / float(luma.height)};
        const auto &color = frame.planes[1];
        if (frame.planeCount > 1 && frame.colorAtLeft && color.width < luma.width) {
            draw.colorOffset = 0.25f / float(color.width);
        }
        if (frame.planeCount > 1) {
            const auto scale = [](uint32_t luma, uint32_t color) {
                return float(luma) / (std::round(float(luma) / float(color)) * float(color));
            };
            draw.colorScale = {scale(luma.width, color.width), scale(luma.height, color.height)};
        }
    }
    // The upright corner and sides, in the frame's own.
    constexpr std::array<std::array<float, 6>, 4> turned{{
        {0, 0, 1, 0, 0, 1}, {0, 1, 0, -1, 1, 0}, {1, 1, -1, 0, 0, -1}, {1, 0, 0, 1, -1, 0}
    }};
    const auto &turn = turned[frame.turns % 4];
    draw.origin = {turn[0] * draw.extent[0], turn[1] * draw.extent[1]};
    draw.across = {turn[2] * draw.extent[0] / float(width), turn[3] * draw.extent[1] / float(width)};
    draw.down = {turn[4] * draw.extent[0] / float(height), turn[5] * draw.extent[1] / float(height)};
    // Each place is read with linear filtering, which covers two texels.
    const auto samples = [](uint32_t from, uint32_t to) {
        return std::clamp(std::ceil(float(from) / float(to) / 2 - 0.01f), 1.0f, 8.0f);
    };
    draw.samples = {samples(uprightWidth, width), samples(uprightHeight, height)};
    return draw;
}

namespace {
struct DecodingDevice {
    std::mutex mutex;
    std::string path;
};

DecodingDevice &decodingDevice() {
    static DecodingDevice device;
    return device;
}
} // namespace

std::string videoDecodingDevice() {
    auto &device = decodingDevice();
    const std::scoped_lock lock(device.mutex);
    return device.path;
}

void setVideoDecodingDevice(std::string path) {
    auto &device = decodingDevice();
    const std::scoped_lock lock(device.mutex);
    device.path = std::move(path);
}

} // namespace lightmorph
