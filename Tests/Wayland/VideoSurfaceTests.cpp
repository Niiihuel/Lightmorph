//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

// What a compositor is given of a video, against one inside the process.

#include "Scene/ImageContent.h"
#include "Scene/VideoFrame.h"
#include "Support/TestSupport.h"
#include "Wayland/CompositorDrivers.h"
#include "Wayland/FramePacer.h"
#include "Wayland/TestCompositor.h"
#include "Wayland/VideoSurface.h"
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace lightmorph;
using namespace lightmorphtest;
using lightmorph::wayland::FramePacer;
using lightmorph::wayland::VideoSurface;
using rendering::PixelBounds;

namespace {

/// A picture of 1920 x 1080 that a decoder left in a buffer 1088 pixels high.
struct Picture final : ImageSource {
    explicit Picture(int memory) {
        frame.planeCount = 2;
        frame.width = 1920;
        frame.height = 1080;
        frame.planes[0] = {.width = 1920, .height = 1088, .components = 1, .bytesPerRow = 2048, .buffer = memory, .modifier = TestCompositor::kModifier};
        frame.planes[1] = {.width = 960, .height = 544, .components = 2, .bytesPerRow = 2048, .buffer = memory, .offset = 2048 * 1088, .modifier = TestCompositor::kModifier};
        frame.colorRows = videoColorRows(VideoColorStandard::BT709, false);
    }
    Size pixelSize() const override { return {1920, 1080}; }
    bool rasterize(size_t, size_t, Size, std::vector<uint8_t> &) const override { return false; }
    const VideoFrame *videoFrame() const override { return &frame; }
    VideoFrame frame;
};

/// The buffers of a decoder.
struct Memory {
    int file = memfd_create("picture", MFD_CLOEXEC);
    ~Memory() { close(file); }
    uint64_t identity() const {
        struct stat status {};
        fstat(file, &status);
        return status.st_ino;
    }
    std::shared_ptr<Picture> picture() const { return std::make_shared<Picture>(file); }
};

/// A window of 960 x 600 units, at two pixels each.
struct Window {
    TestCompositor compositor;
    FramePacer pacer{compositor.client(), compositor.window()};
    std::shared_ptr<VideoSurface> surface = VideoSurface::create(compositor.client(), compositor.window(), pacer);

    explicit Window(TestCompositor::Options options = {}) : compositor(options) {
        if (surface) {
            surface->setWindowSize(960, 600, 1920, 1200);
        }
    }
    bool show(const std::shared_ptr<const ImageSource> &video) { return surface->show(video, {0, 60, 1920, 1080}, {0, 60, 1920, 1080}); }
    /// Takes what the compositor gave back.
    void settle() {
        compositor.settle();
        wl_display_dispatch_queue_pending(compositor.client(), pacer.queue());
    }
};

void testAVideoShowsWithTheWindow() {
    Window window;
    require(window.surface != nullptr, "the compositor can show videos");
    const Memory memory;
    CHECK(window.show(memory.picture()));
    CHECK(!window.compositor.video());
    window.surface->present();
    const auto video = window.compositor.video();
    require(video.has_value(), "it shows with the window's commit");
    CHECK(video->memory == memory.identity());
    CHECK((video->size == std::array{1920, 1088}));
    CHECK((video->place == std::array{0, 30, 960, 540}));
    CHECK((video->source == std::array{0.0, 0.0, 1920.0, 1080.0}));
    // BT.709, limited, with the colors beside the first of each two pixels.
    CHECK((video->colors == std::array<uint32_t, 3>{2, 2, 1}));
    CHECK_EQUAL(window.compositor.windowCommits(), 1);

    window.surface->hide();
    CHECK(window.compositor.video().has_value());
    window.surface->present();
    CHECK(!window.compositor.video());
}

void testAPartOfAVideoIsSeen() {
    Window window;
    const Memory memory;
    CHECK(window.surface->show(memory.picture(), {-480.5, -270, 2880, 1620}, {0, 0, 1920, 1200}));
    window.surface->present();
    const auto video = window.compositor.video();
    require(video.has_value(), "it shows");
    CHECK((video->place == std::array{0, 0, 960, 600}));
    CHECK_NEAR(video->source[0], 480.5 / 1.5, 1.0 / 128);
    CHECK_NEAR(video->source[1], 180, 1.0 / 128);
    CHECK_NEAR(video->source[2], 1280, 1.0 / 128);
    CHECK_NEAR(video->source[3], 800, 1.0 / 128);

    // Whatever the side it is cut at, the part never leaves the picture.
    for (int step = 1; step < 200; ++step) {
        const double width = 1920 + step * 1.37;
        CHECK(window.surface->show(memory.picture(), {1920 - width, 60, width, 1080}, {0, 60, 1920, 1080}));
        window.surface->present();
        const auto cut = window.compositor.video();
        require(cut.has_value(), "it shows");
        CHECK(cut->source[0] + cut->source[2] <= 1920);
    }
}

void testAPictureIsKeptUntilItIsGivenBack() {
    Window window;
    const Memory memories[3];
    std::weak_ptr<Picture> pictures[6];
    for (int index = 0; index < 6; ++index) {
        const auto picture = memories[index % 3].picture();
        pictures[index] = picture;
        CHECK(window.show(picture));
        window.surface->present();
        window.settle();
    }
    CHECK(pictures[4].expired());
    CHECK(!pictures[5].expired());
    CHECK_EQUAL(window.surface->heldPictures(), 1u);
    // The same memory is the same buffer.
    CHECK_EQUAL(window.compositor.requestedBuffers(), 3);

    window.surface->hide();
    CHECK(!pictures[5].expired());
    window.surface->present();
    window.settle();
    CHECK(pictures[5].expired());
    CHECK_EQUAL(window.compositor.buffers(), 0);

    // And it comes back.
    CHECK(window.show(memories[0].picture()));
    window.surface->present();
    CHECK(window.compositor.video().has_value());
}

void testWhatWouldLookOtherwiseIsLeft() {
    Window window;
    const Memory memory;
    const Memory other;
    const auto refuses = [&](auto change) {
        const auto picture = memory.picture();
        change(picture->frame);
        return !window.show(picture);
    };
    CHECK(refuses([](VideoFrame &frame) { frame.transfer = VideoTransfer::PQ; }));
    CHECK(refuses([](VideoFrame &frame) { frame.turns = 1; }));
    CHECK(refuses([](VideoFrame &frame) { frame.colorRows[0][0] += 0.01f; }));
    CHECK(refuses([](VideoFrame &frame) { frame.colorRows = videoColorRows(VideoColorStandard::BT2020, false); }));
    CHECK(refuses([](VideoFrame &frame) { frame.planes[0].modifier = frame.planes[1].modifier = 7; }));
    CHECK(refuses([](VideoFrame &frame) { frame.planes[1].height = 1088; }));
    CHECK(refuses([&](VideoFrame &frame) { frame.planes[1].buffer = other.file; }));
    const auto picture = memory.picture();
    // Half a unit of the compositor, and less than half the video's size.
    CHECK(!window.surface->show(picture, {0, 61, 1920, 1080}, {0, 61, 1920, 1080}));
    CHECK(!window.surface->show(picture, {0, 0, 800, 450}, {0, 0, 800, 450}));
    CHECK_EQUAL(window.compositor.requestedBuffers(), 0);
    CHECK(window.show(picture));
}

void testSwayEnlargesNoVideo() {
    setenv("SWAYSOCK", "/run/sway.sock", 1);
    Window window;
    unsetenv("SWAYSOCK");
    const Memory memory;
    CHECK(!window.surface->show(memory.picture(), {0, 0, 1922, 1080}, {0, 0, 1920, 1080}));
    CHECK(window.show(memory.picture()));
}

void testACompositorThatCannotIsAskedOnce() {
    CHECK(Window({.knowsColors = false}).surface == nullptr);
    Window window({.takesBuffers = false});
    const Memory memories[2];
    CHECK(!window.show(memories[0].picture()));
    CHECK(!window.show(memories[1].picture()));
    CHECK_EQUAL(window.compositor.requestedBuffers(), 1);
    window.surface->hide();
    window.surface->present();
    CHECK(!window.compositor.video());
}

void testAFrameIsDueForEitherSurface() {
    Window window;
    const Memory memory;
    for (const bool over : {true, false}) {
        window.pacer.beginFrame();
        CHECK(window.show(memory.picture()));
        window.surface->present();
        window.compositor.settle();
        CHECK(!window.pacer.isReady());
        window.compositor.answerFrames(over);
        CHECK(window.pacer.isReady());
    }
}

// The driver to load is the one of the GPU that the compositor names, unless the environment chooses another.
void testTheCompositorTellsItsDriver() {
    for (const char *path : {"/dev/dri/renderD128", "/dev/dri/renderD129"}) {
        struct stat file{};
        if (stat(path, &file) != 0) {
            continue;
        }
        const TestCompositor compositor({.device = file.st_rdev});
        CHECK_EQUAL(wayland::compositorDrivers(compositor.client()), wayland::vulkanDrivers(file.st_rdev));
        setenv("DRI_PRIME", "1", 1);
        CHECK_EQUAL(wayland::compositorDrivers(compositor.client()), "");
        unsetenv("DRI_PRIME");
    }
    const TestCompositor silent;
    CHECK_EQUAL(wayland::compositorDrivers(silent.client()), "");
    struct stat none{};
    CHECK_EQUAL(stat("/dev/null", &none), 0);
    CHECK_EQUAL(wayland::vulkanDrivers(none.st_rdev), "");
}

} // namespace

int main() {
    // Whoever runs the tests may have chosen a GPU for them.
    for (const char *choice : {"DRI_PRIME", "MESA_VK_DEVICE_SELECT", "VK_DRIVER_FILES", "VK_ICD_FILENAMES", "VK_LOADER_DRIVERS_SELECT"}) {
        unsetenv(choice);
    }
    unsetenv("SWAYSOCK");
    return runTests({
        {"AVideoShowsWithTheWindow", testAVideoShowsWithTheWindow},
        {"APartOfAVideoIsSeen", testAPartOfAVideoIsSeen},
        {"APictureIsKeptUntilItIsGivenBack", testAPictureIsKeptUntilItIsGivenBack},
        {"WhatWouldLookOtherwiseIsLeft", testWhatWouldLookOtherwiseIsLeft},
        {"SwayEnlargesNoVideo", testSwayEnlargesNoVideo},
        {"ACompositorThatCannotIsAskedOnce", testACompositorThatCannotIsAskedOnce},
        {"AFrameIsDueForEitherSurface", testAFrameIsDueForEitherSurface},
        {"TheCompositorTellsItsDriver", testTheCompositorTellsItsDriver},
    });
}
