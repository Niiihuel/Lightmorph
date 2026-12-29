//
//  Created by niihuel on 2026/12/29.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#pragma once

#include "Rendering/RenderContent.h"
#include "Rendering/VariableBlurRender.h"
#include "Support/TestSupport.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <random>
#include <vector>

namespace lightmorphtest {

/// Draws random variable blurs with levels in surfaces of their own size and in a part of larger ones, and wants the
/// same texels; and with the input itself as the first level, which mixes it with the second in the shader and not in
/// the sampler. A GPU filters with weights of 8 bits, which absorb the rounding of coordinates divided by
/// another size; a rasterizer in software, whose weights are finer, gets a `tolerance`.
/// `Host` is a backend: `content` makes a surface of texels, `draw` returns the drawing's bytes, `release` returns a
/// surface and `endFrame` ends the pool's frame. `spare` is how much larger the surfaces of the levels are, and `draw`
/// fills them with bytes of ones: white in 8 bits, and in half floats a value that nothing gets rid of.
template <typename Host>
void compareVariableBlurParts(Host &host, unsigned firstSeed, unsigned draws, bool halfFloats = true) {
    using namespace lightmorph;
    constexpr uint32_t kWidth = 460;
    constexpr uint32_t kHeight = 330;
    size_t tails = 0;
    size_t unlike = 0;
    size_t fromInput = 0;
    for (unsigned seed = firstSeed; seed < firstSeed + draws; ++seed) {
        std::mt19937 random(seed);
        const auto integer = [&](int low, int high) { return low + static_cast<int>(random() % (high - low + 1)); };
        const bool halves = halfFloats && seed % 3 == 2;
        const PixelFormat format = halves ? PixelFormat::RGBA16Float : PixelFormat::BGRA8Unorm;
        const auto content = [&](uint32_t width, uint32_t height, auto texel) {
            auto result = std::make_shared<rendering::RenderContent>();
            result->surface = host.content(format, width, height, [&](uint32_t x, size_t channel) {
                const int value = texel(x, channel);
                // Halves of [1, 2) and, for the empty ones, zero.
                return static_cast<uint16_t>(!halves ? value : value ? 0x3c00 + value * 4 : 0);
            });
            const auto &described = result->surface->description();
            result->atlasRect = result->sampleRect = Rect(
                0, 0, double(width) / described.allocatedWidth, double(height) / described.allocatedHeight
            );
            return result;
        };
        const uint32_t width = static_cast<uint32_t>(integer(4, kWidth));
        const uint32_t height = static_cast<uint32_t>(integer(4, kHeight));
        const int x = integer(-20, kWidth - 4);
        const int y = integer(-20, kHeight - 4);
        rendering::VariableBlurDraw draw;
        draw.input = content(width, height, [&](uint32_t, size_t channel) {
            return channel == 3 ? 255 : integer(0, 3) ? integer(0, 255) : 0;
        });
        draw.input->frame = Rect(x, y, width, height);
        // From no blur to all of it, across the picture.
        draw.hasMask = true;
        draw.mask = content(kWidth, 8, [&](uint32_t x, size_t) {
            return static_cast<int>(std::min(x * 256 / kWidth, 255u));
        });
        draw.mask->frame = Rect(0, 0, kWidth, kHeight);
        const double radius = std::array{0.2, 0.6, 1.0, 3.7, 9.0, 18.0, 31.0, 36.0, 60.0}[seed % 9];
        rendering::VariableBlurChainRequest request;
        request.frameMinX = rendering::minX(draw.input->frame);
        request.frameMinY = rendering::minY(draw.input->frame);
        request.frameMaxX = rendering::maxX(draw.input->frame);
        request.frameMaxY = rendering::maxY(draw.input->frame);
        request.side = std::max(width, height);
        request.anchorX = integer(0, 300);
        request.anchorY = integer(0, 300);
        // A backdrop's buffer may be a half or a quarter of the window, and its small blurs have odd sides.
        request.alignmentShift = -integer(0, 2);
        request.largest = radius;
        draw.chain = *rendering::variableBlurChain(request);
        draw.format = format;
        draw.maxBlur = static_cast<float>(rendering::kVariableBlurSigmaScale * radius);
        draw.drawsFill = seed % 5 == 4;
        draw.fillRadius = draw.maxBlur * 0.7f;
        draw.lightenOpacity = 0.4f;
        draw.normalizesEdges = seed % 2;

        host.spare = {};
        const std::vector<uint8_t> own = host.draw(draw, kWidth, kHeight);
        for (size_t &spare : host.spare) {
            spare = size_t(integer(0, 4)) * 64;
        }
        draw.chain.fillsPart = draw.chain.canFillPart();
        tails += draw.chain.lastSharedLevel() < draw.chain.count() - 1 ? 1 : 0;
        const std::vector<uint8_t> part = host.draw(draw, kWidth, kHeight);
        CHECK_EQUAL(own.size(), part.size());
        size_t different = 0;
        int largest = 0;
        const size_t bytes = halves ? 2 : 1;
        const auto value = [&](const std::vector<uint8_t> &texels, size_t index) {
            const int bits = texels[index] + (halves ? texels[index + 1] * 256 : 0);
            // The steps of a half float under 2^-7 are too small to tell a rounding.
            return halves && host.tolerance ? std::max(bits, 0x2000) : bits;
        };
        for (size_t index = 0; index < own.size(); index += bytes) {
            const int difference = std::abs(value(own, index) - value(part, index));
            different += difference ? 1 : 0;
            largest = std::max(largest, difference);
        }
        if (largest > host.tolerance) {
            ++unlike;
            std::fprintf(
                stderr,
                "seed %u, radius %g, a chain of %u x %u: %zu values differ, by %d at most\n",
                seed, radius, draw.chain.width(), draw.chain.height(), different, largest
            );
        }
        if (draw.chain.canSkipBaseLevel()) {
            draw.chain.skipsBaseLevel = true;
            draw.chain.fillsPart = draw.chain.canFillPart();
            const std::vector<uint8_t> direct = host.draw(draw, kWidth, kHeight);
            CHECK_EQUAL(own.size(), direct.size());
            int farthest = 0;
            for (size_t index = 0; index < own.size(); index += bytes) {
                farthest = std::max(farthest, std::abs(value(own, index) - value(direct, index)));
            }
            // Halves have a thousand steps in each octave, and an edge divided by its small alpha shows the last ones.
            if (farthest > host.tolerance + (halves ? 40 : 1)) {
                ++unlike;
                std::fprintf(stderr, "seed %u, radius %g: reading the input differs by %d\n", seed, radius, farthest);
            }
            ++fromInput;
        }
        host.release(draw.input->surface);
        host.release(draw.mask->surface);
        host.endFrame();
    }
    CHECK_EQUAL(unlike, 0u);
    CHECK(draws < 27 || (tails > 2 && fromInput > draws / 2));
}

} // namespace lightmorphtest
