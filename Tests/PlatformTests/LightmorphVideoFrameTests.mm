//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

// Frames of videos on Metal, read from the pixel buffers their decoder wrote.

#import "PlatformTests/LightmorphTestSupport.h"
#include <CoreVideo/CoreVideo.h>
#include "Metal/LayerRenderer.h"
#include "Scene/ImageContent.h"
#include "Support/VideoFrames.h"
#include <array>
#include <cmath>
#include <functional>

namespace {

using lightmorphtest::quarters;
using Picture = std::function<std::array<double, 3>(uint32_t x, uint32_t y)>;

/// A frame in a pixel buffer. What rasterizes it gets magenta.
class PixelBufferSource final : public lightmorph::ImageSource {
public:
    PixelBufferSource(uint32_t width, uint32_t height, uint8_t turns, const Picture &picture, bool sharesMemory = true) {
        NSDictionary *attributes = sharesMemory ? @{
            (__bridge NSString *)kCVPixelBufferIOSurfacePropertiesKey : @{},
            (__bridge NSString *)kCVPixelBufferMetalCompatibilityKey : @YES
        } : @{};
        CVPixelBufferCreate(nullptr, width, height, kCVPixelFormatType_32BGRA, (__bridge CFDictionaryRef)attributes, &buffer_);
        CVPixelBufferLockBaseAddress(buffer_, 0);
        auto *pixels = static_cast<uint8_t *>(CVPixelBufferGetBaseAddress(buffer_));
        for (uint32_t y = 0; y < height; ++y) {
            for (uint32_t x = 0; x < width; ++x) {
                const auto color = picture(x, y);
                uint8_t *pixel = pixels + y * CVPixelBufferGetBytesPerRow(buffer_) + x * 4;
                for (size_t channel = 0; channel < 3; ++channel) {
                    pixel[channel] = static_cast<uint8_t>(std::lround(color[2 - channel] * 255));
                }
                pixel[3] = 255;
            }
        }
        CVPixelBufferUnlockBaseAddress(buffer_, 0);
        frame_.width = width;
        frame_.height = height;
        frame_.turns = turns;
        frame_.native = buffer_;
    }
    ~PixelBufferSource() override { CVPixelBufferRelease(buffer_); }

    lightmorph::Size pixelSize() const override {
        return frame_.turns % 2 ? lightmorph::Size{double(frame_.height), double(frame_.width)}
                                : lightmorph::Size{double(frame_.width), double(frame_.height)};
    }
    bool rasterize(size_t width, size_t height, lightmorph::Size, std::vector<uint8_t> &pixels) const override {
        pixels.assign(width * height * 4, 255);
        for (size_t index = 1; index < pixels.size(); index += 4) {
            pixels[index] = 0;
        }
        return true;
    }
    const lightmorph::VideoFrame *videoFrame() const override { return &frame_; }

private:
    CVPixelBufferRef buffer_ = nullptr;
    lightmorph::VideoFrame frame_;
};

class ReadableOutput : public lightmorph::metal::RenderOutput {
public:
    id<MTLTexture> texture = nil;
    void render(lightmorph::metal::RenderContext &context, const std::function<void(id<MTLTexture>)> &draw) override {
        auto descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                             width:(NSUInteger)context.drawablePixelSize.width
                                                                            height:(NSUInteger)context.drawablePixelSize.height
                                                                         mipmapped:NO];
        descriptor.storageMode = MTLStorageModeShared;
        descriptor.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        texture = [context.device newTextureWithDescriptor:descriptor];
        draw(texture);
    }
};

struct Fixture {
    lightmorph::metal::LayerRenderer renderer{MTLCreateSystemDefaultDevice()};
    std::shared_ptr<ReadableOutput> output = std::make_shared<ReadableOutput>();
    std::shared_ptr<lightmorph::Layer> root = std::make_shared<lightmorph::Layer>();
    std::shared_ptr<lightmorph::Layer> video = std::make_shared<lightmorph::Layer>();

    Fixture(uint32_t width, uint32_t height) {
        root->setFrame({0, 0, double(width), double(height)});
        video->setFrame({0, 0, double(width), double(height)});
        root->addSublayer(video);
        renderer.setWaitsForCompletion(true);
        renderer.setLayer(root);
        renderer.setOutput(output);
    }

    void show(std::shared_ptr<PixelBufferSource> source) {
        video->setContent(std::make_shared<lightmorph::ImageContent>(std::move(source)));
        renderer.renderIfNeeded();
    }

    /// Whether the pixel at (x, y) has `color`, and is opaque.
    bool shows(NSUInteger x, NSUInteger y, std::array<double, 3> color, int tolerance = 2) const {
        uint8_t bgra[4] = {};
        [output->texture getBytes:bgra bytesPerRow:output->texture.width * 4 fromRegion:MTLRegionMake2D(x, y, 1, 1) mipmapLevel:0];
        for (size_t channel = 0; channel < 3; ++channel) {
            if (std::abs(bgra[2 - channel] - std::lround(color[channel] * 255)) > tolerance) {
                NSLog(@"(%lu, %lu) is %d %d %d %d", x, y, bgra[2], bgra[1], bgra[0], bgra[3]);
                return false;
            }
        }
        return bgra[3] == 255;
    }
};

Picture quartersOf(uint32_t width, uint32_t height) {
    return [=](uint32_t x, uint32_t y) { return quarters(x, y, width, height); };
}

constexpr std::array<double, 3> kRed{1, 0, 0};
constexpr std::array<double, 3> kGreen{0, 1, 0};
constexpr std::array<double, 3> kBlue{0, 0, 1};
constexpr std::array<double, 3> kWhite{1, 1, 1};

} // namespace

@interface LightmorphVideoFrameTests : XCTestCase
@end

@implementation LightmorphVideoFrameTests

- (void)testFramesAreReadWhereTheyAre {
    LIGHTMORPH_REQUIRE_METAL();
    Fixture fixture(64, 32);
    // At their size, twice it and half of it, one after the other.
    for (const uint32_t width : {64, 32, 128, 64}) {
        fixture.show(std::make_shared<PixelBufferSource>(width, width / 2, 0, quartersOf(width, width / 2)));
        XCTAssertTrue(fixture.shows(0, 0, kRed));
        XCTAssertTrue(fixture.shows(63, 0, kGreen));
        XCTAssertTrue(fixture.shows(0, 31, kBlue));
        XCTAssertTrue(fixture.shows(63, 31, kWhite));
    }
}

- (void)testTurnedFramesStandUpright {
    LIGHTMORPH_REQUIRE_METAL();
    const std::array<std::array<std::array<double, 3>, 4>, 4> corners{{
        {kRed, kGreen, kBlue, kWhite},
        {kBlue, kRed, kWhite, kGreen},
        {kWhite, kBlue, kGreen, kRed},
        {kGreen, kWhite, kRed, kBlue},
    }};
    for (uint8_t turns = 0; turns < 4; ++turns) {
        const uint32_t width = turns % 2 ? 32 : 64;
        const uint32_t height = turns % 2 ? 64 : 32;
        Fixture fixture(width, height);
        fixture.show(std::make_shared<PixelBufferSource>(64, 32, turns, quartersOf(64, 32)));
        XCTAssertTrue(fixture.shows(0, 0, corners[turns][0]));
        XCTAssertTrue(fixture.shows(width - 1, 0, corners[turns][1]));
        XCTAssertTrue(fixture.shows(0, height - 1, corners[turns][2]));
        XCTAssertTrue(fixture.shows(width - 1, height - 1, corners[turns][3]));
    }
}

- (void)testSmallFramesAverageWhatTheyCover {
    LIGHTMORPH_REQUIRE_METAL();
    Fixture fixture(48, 16);
    fixture.show(std::make_shared<PixelBufferSource>(288, 96, 0, [](uint32_t x, uint32_t) {
        const double value = x % 2;
        return std::array<double, 3>{value, value, value};
    }));
    for (NSUInteger x = 0; x < 48; ++x) {
        XCTAssertTrue(fixture.shows(x, 8, {0.5, 0.5, 0.5}));
    }
}

- (void)testMemoryThatIsNotSharedIsRasterized {
    LIGHTMORPH_REQUIRE_METAL();
    Fixture fixture(16, 16);
    fixture.show(std::make_shared<PixelBufferSource>(16, 16, 0, quartersOf(16, 16), false));
    XCTAssertTrue(fixture.shows(4, 4, {1, 0, 1}));
}

@end
