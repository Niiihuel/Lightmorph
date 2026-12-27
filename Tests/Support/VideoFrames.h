//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#pragma once

#include "Scene/ImageContent.h"
#include "Scene/VideoFrame.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <vector>

namespace lightmorphtest {

enum class VideoLayout {
    /// Luma, and both color differences together, of 8 bits.
    NV12,
    /// Three planes of 8 bits.
    I420,
    /// As NV12, with 10 bits in the upper part of 16.
    P010,
    /// As I420, with 10 bits in the lower part of 16.
    I010,
};

/// A frame of a video whose decoder left more than is seen: the rest is green, as they do. What rasterizes it
/// gets magenta instead, so a test tells whether a backend drew the frame.
class VideoSource final : public lightmorph::ImageSource {
public:
    using Picture = std::function<std::array<double, 3>(uint32_t x, uint32_t y)>;

    VideoSource(VideoLayout layout, uint32_t width, uint32_t height, uint8_t turns, const Picture &picture) {
        const bool deep = layout == VideoLayout::P010 || layout == VideoLayout::I010;
        const bool together = layout == VideoLayout::NV12 || layout == VideoLayout::P010;
        const uint32_t bits = deep ? 10 : 8;
        const uint32_t shift = layout == VideoLayout::P010 ? 6 : 0;
        const uint32_t codedWidth = (width + 15) / 16 * 16 + 16;
        const uint32_t codedHeight = (height + 15) / 16 * 16 + 16;
        frame_.width = width;
        frame_.height = height;
        frame_.turns = turns;
        frame_.colorAtLeft = false;
        frame_.planeCount = together ? 2 : 3;
        frame_.colorRows = lightmorph::videoColorRows(lightmorph::VideoColorStandard::BT709, false, bits, shift != 0);
        for (size_t index = 0; index < frame_.planeCount; ++index) {
            auto &plane = frame_.planes[index];
            plane.width = index ? codedWidth / 2 : codedWidth;
            plane.height = index ? codedHeight / 2 : codedHeight;
            plane.components = index && together ? 2 : 1;
            plane.bytesPerComponent = deep ? 2 : 1;
            // Decoders leave room after each row.
            plane.bytesPerRow = plane.width * plane.components * plane.bytesPerComponent + 32;
            memory_[index].assign(plane.bytesPerRow * plane.height, 0);
            plane.pixels = memory_[index].data();
        }
        const auto store = [&](size_t index, uint32_t x, uint32_t y, uint32_t component, double value) {
            const auto &plane = frame_.planes[index];
            uint8_t *place = memory_[index].data() + y * plane.bytesPerRow +
                (x * plane.components + component) * plane.bytesPerComponent;
            const auto stored = static_cast<uint16_t>(static_cast<uint32_t>(std::lround(value * (1u << (bits - 8)))) << shift);
            std::memcpy(place, &stored, plane.bytesPerComponent);
        };
        const auto color = [&](uint32_t x, uint32_t y) {
            return x < width && y < height ? picture(x, y) : std::array<double, 3>{0, 1, 0};
        };
        const auto luma = [](const std::array<double, 3> &rgb) {
            return 0.2126 * rgb[0] + 0.7152 * rgb[1] + 0.0722 * rgb[2];
        };
        for (uint32_t y = 0; y < codedHeight; ++y) {
            for (uint32_t x = 0; x < codedWidth; ++x) {
                const auto rgb = color(x, y);
                store(0, x, y, 0, 16 + 219 * luma(rgb));
                if (x % 2 == 0 && y % 2 == 0) {
                    store(1, x / 2, y / 2, 0, 128 + 224 * (rgb[2] - luma(rgb)) / 1.8556);
                    store(together ? 1 : 2, x / 2, y / 2, together ? 1 : 0, 128 + 224 * (rgb[0] - luma(rgb)) / 1.5748);
                }
            }
        }
    }

    lightmorph::Size pixelSize() const override {
        return frame_.turns % 2 ? lightmorph::Size{double(frame_.height), double(frame_.width)}
                                : lightmorph::Size{double(frame_.width), double(frame_.height)};
    }
    bool rasterize(size_t width, size_t height, lightmorph::Size, std::vector<uint8_t> &pixels) const override {
        pixels.resize(width * height * 4);
        for (size_t index = 0; index < pixels.size(); index += 4) {
            pixels[index] = pixels[index + 2] = pixels[index + 3] = 255;
            pixels[index + 1] = 0;
        }
        return true;
    }
    bool isOpaque() const override { return true; }
    const lightmorph::VideoFrame *videoFrame() const override { return &frame_; }

    lightmorph::VideoFrame &frame() { return frame_; }
    const std::vector<uint8_t> &memory(size_t plane) const { return memory_[plane]; }

private:
    lightmorph::VideoFrame frame_;
    std::array<std::vector<uint8_t>, 3> memory_;
};

/// Red, green, blue and white, from the upper left corner to the lower right one.
inline std::array<double, 3> quarters(uint32_t x, uint32_t y, uint32_t width, uint32_t height) {
    const bool right = x >= width / 2;
    if (y < height / 2) {
        return right ? std::array<double, 3>{0, 1, 0} : std::array<double, 3>{1, 0, 0};
    }
    return right ? std::array<double, 3>{1, 1, 1} : std::array<double, 3>{0, 0, 1};
}

inline std::shared_ptr<VideoSource>
quartersVideo(VideoLayout layout, uint32_t width, uint32_t height, uint8_t turns = 0) {
    return std::make_shared<VideoSource>(layout, width, height, turns, [=](uint32_t x, uint32_t y) {
        return quarters(x, y, width, height);
    });
}

} // namespace lightmorphtest
