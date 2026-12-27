//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

// Videos of a page on WebGL. A canvas stands for one: a browser copies both the same way.

#include "Support/VideoFrames.h"
#include "WebGL/LayerRenderer.h"
#include "WebGL/WebGLTestSupport.h"
#include <emscripten/em_js.h>

using namespace lightmorph;
using namespace lightmorph::webgl;
using lightmorphtest::nearRGBA;
using lightmorphtest::QuietDiagnostics;
using lightmorphtest::requireNoDeviceErrors;
using lightmorphtest::sharedDevicePtr;
using lightmorphtest::VideoLayout;
using lightmorphtest::VideoSource;

// clang-format off
// A canvas in quarters of red, green, blue and white, or in lines one pixel wide.
EM_JS(int, addVideo, (int width, int height, int lines), {
    var canvas = new OffscreenCanvas(width, height);
    var context = canvas.getContext("2d");
    var fill = function(color, x, y, w, h) {
        context.fillStyle = color;
        context.fillRect(x, y, w, h);
    };
    if (lines) {
        fill("black", 0, 0, width, height);
        for (var x = 1; x < width; x += 2) {
            fill("white", x, 0, 1, height);
        }
    } else {
        ["red", "lime", "blue", "white"].forEach(function(color, index) {
            fill(color, index % 2 * width / 2, (index >> 1) * height / 2, width / 2, height / 2);
        });
    }
    var videos = globalThis["lightmorphVideos"] || (globalThis["lightmorphVideos"] = []);
    return videos.push(canvas) - 1;
});
// clang-format on

namespace {

// What rasterizes it gets magenta.
std::shared_ptr<VideoSource> video(int element, uint32_t width, uint32_t height) {
    auto source = lightmorphtest::quartersVideo(VideoLayout::NV12, width, height);
    source->frame().planeCount = 0;
    source->frame().element = element;
    return source;
}

struct Fixture {
    std::shared_ptr<Device> device = sharedDevicePtr();
    std::shared_ptr<TextureOutput> output;
    webgl::LayerRenderer renderer{device};
    std::shared_ptr<Layer> root = std::make_shared<Layer>();
    std::shared_ptr<Layer> layer = std::make_shared<Layer>();
    uint64_t baseline = device->errorCount();

    Fixture(uint32_t width, uint32_t height) : output(std::make_shared<TextureOutput>(*device, width, height)) {
        root->setFrame(Rect(0, 0, width, height));
        layer->setFrame(Rect(0, 0, width, height));
        root->addSublayer(layer);
        renderer.setRenderScale(1);
        renderer.setLayer(root);
        renderer.setOutput(output);
    }

    TextureContents show(std::shared_ptr<VideoSource> source) {
        layer->setContent(std::make_shared<lightmorph::ImageContent>(std::move(source)));
        CHECK(renderer.renderIfNeeded());
        auto contents = readTexture(*device, *output->texture());
        lightmorphtest::require(contents.has_value(), "the output could not be read back");
        requireNoDeviceErrors(baseline);
        return std::move(*contents);
    }
};

void testPageVideosAreCopiedUpright() {
    Fixture fixture(64, 32);
    // The second one takes the textures of the first.
    for (int frame = 0; frame < 3; ++frame) {
        const auto contents = fixture.show(video(addVideo(128, 64, false), 128, 64));
        CHECK(nearRGBA(contents, 0, 0, {255, 0, 0, 255}));
        CHECK(nearRGBA(contents, 63, 0, {0, 255, 0, 255}));
        CHECK(nearRGBA(contents, 0, 31, {0, 0, 255, 255}));
        CHECK(nearRGBA(contents, 63, 31, {255, 255, 255, 255}));
    }
}

void testSmallPageVideosAverageWhatTheyCover() {
    Fixture fixture(48, 16);
    const auto contents = fixture.show(video(addVideo(288, 96, true), 288, 96));
    for (uint32_t x = 0; x < 48; ++x) {
        CHECK(nearRGBA(contents, x, 8, {128, 128, 128, 255}, 2));
    }
}

void testVideosTheBrowserKeepsAreRasterized() {
    const QuietDiagnostics quiet;
    Fixture fixture(16, 16);
    const auto contents = fixture.show(video(100000, 16, 16));
    CHECK(nearRGBA(contents, 8, 8, {255, 0, 255, 255}));
}

} // namespace

void lightmorphtest::registerVideoFrameTests(std::vector<NamedSuiteCase> &cases) {
    cases.push_back({"VideoFrame", "PageVideosAreCopiedUpright", testPageVideosAreCopiedUpright});
    cases.push_back({"VideoFrame", "SmallPageVideosAverageWhatTheyCover", testSmallPageVideosAverageWhatTheyCover});
    cases.push_back({"VideoFrame", "VideosTheBrowserKeepsAreRasterized", testVideosTheBrowserKeepsAreRasterized});
}
