//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#include "Scene/VideoFrame.h"
#include "Support/TestSupport.h"
#include "Support/VideoFrames.h"
#include <array>
#include <cmath>

using namespace lightmorph;
using lightmorphtest::require;

namespace {

/// The color of three stored values, which a texture divides by the highest of their components.
bool gives(
    const std::array<std::array<float, 4>, 3> &rows,
    std::array<double, 3> stored,
    double highest,
    std::array<double, 3> color,
    double tolerance = 0.004
) {
    for (size_t channel = 0; channel < 3; ++channel) {
        const auto &row = rows[channel];
        const double value = (row[0] * stored[0] + row[1] * stored[1] + row[2] * stored[2]) / highest + row[3];
        if (std::abs(value - color[channel]) > tolerance) {
            return false;
        }
    }
    return true;
}

void testColorsOfEachStandard() {
    // The code values that Recommendations BT.601, BT.709 and BT.2020 give for each color.
    const auto sd = videoColorRows(VideoColorStandard::BT601, false);
    require(gives(sd, {235, 128, 128}, 255, {1, 1, 1}), "white");
    require(gives(sd, {16, 128, 128}, 255, {0, 0, 0}), "black");
    require(gives(sd, {81, 90, 240}, 255, {1, 0, 0}, 0.01), "red of BT.601");
    const auto hd = videoColorRows(VideoColorStandard::BT709, false);
    require(gives(hd, {63, 102, 240}, 255, {1, 0, 0}, 0.01), "red of BT.709");
    require(gives(hd, {173, 42, 26}, 255, {0, 1, 0}, 0.01), "green of BT.709");
    require(gives(hd, {32, 240, 118}, 255, {0, 0, 1}, 0.01), "blue of BT.709");
    const auto uhd = videoColorRows(VideoColorStandard::BT2020, false, 10);
    require(gives(uhd, {940, 512, 512}, 65535, {1, 1, 1}), "white of ten bits");
    require(gives(uhd, {294, 387, 960}, 65535, {1, 0, 0}), "red of BT.2020");
    const auto shifted = videoColorRows(VideoColorStandard::BT2020, false, 10, true);
    require(gives(shifted, {940 * 64, 512 * 64, 512 * 64}, 65535, {1, 1, 1}), "white in the upper bits");
    require(gives(shifted, {64 * 64, 512 * 64, 512 * 64}, 65535, {0, 0, 0}), "black in the upper bits");
    const auto full = videoColorRows(VideoColorStandard::BT709, true);
    require(gives(full, {255, 128, 128}, 255, {1, 1, 1}), "white of the full range");
    require(gives(full, {0, 128, 128}, 255, {0, 0, 0}), "black of the full range");
}

std::array<float, 2> place(const VideoFrameDraw &draw, float x, float y) {
    return {
        draw.origin[0] + draw.across[0] * x + draw.down[0] * y, draw.origin[1] + draw.across[1] * x + draw.down[1] * y
    };
}

void testDrawsWhatIsSeenOfTheFrame() {
    auto source = lightmorphtest::quartersVideo(lightmorphtest::VideoLayout::NV12, 160, 80);
    const VideoFrame &frame = source->frame();
    const float right = 160.f / float(frame.planes[0].width);
    const float bottom = 80.f / float(frame.planes[0].height);
    const auto near = [](std::array<float, 2> a, float x, float y) {
        return std::abs(a[0] - x) < 1e-5f && std::abs(a[1] - y) < 1e-5f;
    };

    uint32_t width = 1000;
    uint32_t height = 40;
    auto draw = videoFrameDraw(frame, width, height);
    require(width == 160 && height == 40, "never more texels than the frame has");
    require(near(place(draw, 0, 0), 0, 0) && near(place(draw, 160, 40), right, bottom), "from corner to corner");
    require(draw.samples[0] == 1 && draw.samples[1] == 1, "linear filtering covers half the size");

    width = 40;
    height = 10;
    draw = videoFrameDraw(frame, width, height);
    require(draw.samples[0] == 2 && draw.samples[1] == 4, "every pixel under a texel counts");

    // A quarter clockwise takes the lower left corner to the upper left one.
    source->frame().turns = 1;
    width = height = 1000;
    draw = videoFrameDraw(frame, width, height);
    require(width == 80 && height == 160, "the sides change places");
    require(near(place(draw, 0, 0), 0, bottom) && near(place(draw, 80, 0), 0, 0), "a quarter");
    require(near(place(draw, 80, 160), right, 0), "a quarter, to the other corner");
    source->frame().turns = 2;
    width = height = 1000;
    draw = videoFrameDraw(frame, width, height);
    require(near(place(draw, 0, 0), right, bottom) && near(place(draw, 160, 80), 0, 0), "half a turn");
    source->frame().turns = 3;
    width = height = 1000;
    draw = videoFrameDraw(frame, width, height);
    require(near(place(draw, 0, 0), right, 0) && near(place(draw, 80, 160), 0, bottom), "three quarters");
}

} // namespace

int main() {
    return lightmorphtest::runTests({
        {"ColorsOfEachStandard", testColorsOfEachStandard},
        {"DrawsWhatIsSeenOfTheFrame", testDrawsWhatIsSeenOfTheFrame},
    });
}
