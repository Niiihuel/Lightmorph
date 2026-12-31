//
//  Created by niihuel on 2026/12/26.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

// Frames that reach a window: a swapchain over a headless surface.

#include "Support/VulkanTestSupport.h"
#include "Scene/Layer.h"
#include "Vulkan/LayerRenderer.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <optional>
#if !defined(_WIN32)
#include <dlfcn.h>
#endif

using namespace lightmorph;
using lightmorphtest::ReadbackContents;
using lightmorphtest::require;

#if !defined(_WIN32)
static int destroyedSwapchains = 0;

// Takes the place of the loader's for the backend, which is linked into the test.
extern "C" VKAPI_ATTR void VKAPI_CALL vkDestroySwapchainKHR(VkDevice device, VkSwapchainKHR swapchain, const VkAllocationCallbacks *allocator) {
    ++destroyedSwapchains;
    reinterpret_cast<PFN_vkDestroySwapchainKHR>(dlsym(RTLD_NEXT, "vkDestroySwapchainKHR"))(device, swapchain, allocator);
}
#endif

namespace {

constexpr int32_t kWidth = 256;
constexpr int32_t kHeight = 96;
constexpr int kBox = 20;
/// Images to read to come across every one: a headless surface does not hand them out in turns.
constexpr int kAllImages = 24;

/// The device of these tests, or null where the driver has no headless surface.
std::shared_ptr<vulkan::Device> windowDevice() {
    // Never destroyed: at exit the validation layer's own statics may already be gone.
    static auto &device = *new std::shared_ptr<vulkan::Device>([] {
        vulkan::Device::Options options;
        options.surfaceInstanceExtensions = {VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME};
        options.enablesValidation = true;
        const char *required = std::getenv("LIGHTMORPH_REQUIRE_VALIDATION_LAYERS");
        if (required && required[0] == '1') {
            return vulkan::Device::create(options);
        }
        ScopedDiagnosticSink quiet([](const Diagnostic &) {});
        auto created = vulkan::Device::create(options);
        if (!created) {
            options.enablesValidation = false;
            created = vulkan::Device::create(options);
        }
        return created;
    }());
    return device;
}

/// A window of `kWidth` by `kHeight` pixels, and what its images hold.
struct Window {
    std::shared_ptr<vulkan::Device> device = windowDevice();
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    std::shared_ptr<vulkan::WindowOutput> output;
    uint64_t issues = device->validationIssueCount();

    explicit Window(bool opaque = true, bool pacedByHost = false) {
        const auto create = reinterpret_cast<PFN_vkCreateHeadlessSurfaceEXT>(
            vkGetInstanceProcAddr(device->instance(), "vkCreateHeadlessSurfaceEXT")
        );
        VkHeadlessSurfaceCreateInfoEXT info{VK_STRUCTURE_TYPE_HEADLESS_SURFACE_CREATE_INFO_EXT};
        require(create && create(device->instance(), &info, nullptr, &surface) == VK_SUCCESS, "no headless surface");
        output = std::make_shared<vulkan::WindowOutput>(*device);
        output->setOpaque(opaque);
        output->setPacedByHost(pacedByHost);
        require(output->attachSurface(surface, kWidth, kHeight), "the surface was not attached");
    }

    ~Window() {
        output->detachWindow();
        vkDestroySurfaceKHR(device->instance(), surface, nullptr);
    }

    /// Reads the next image as its last frame left it, and presents it again. Null for one that
    /// lacks everything: its content is let go when it is acquired, and it reads as zeros.
    std::optional<ReadbackContents> readNextImage() {
        const auto drawable = output->acquireDrawable();
        require(drawable != nullptr, "no image to read");
        ReadbackContents contents;
        contents.width = drawable->width();
        contents.height = drawable->height();
        contents.bytesPerPixel = vulkan::bytesPerPixel(drawable->format());
        contents.format = drawable->format();
        contents.bytes.resize(size_t(contents.width) * contents.height * contents.bytesPerPixel);
        vulkan::MappedBuffer staging(device->device());
        require(
            staging.create(device->physicalDevice(), contents.bytes.size(), VK_BUFFER_USAGE_TRANSFER_DST_BIT) == VK_SUCCESS,
            "no readback buffer"
        );
        VkCommandBuffer commands = device->beginCommands();
        vulkan::FrameEncoder::transitionImageLevels(commands, *drawable, 0, 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT, true);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {contents.width, contents.height, 1};
        vkCmdCopyImageToBuffer(commands, drawable->image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, staging.handle(), 1, &region);
        vulkan::FrameEncoder::transitionImageLevels(commands, *drawable, 0, 1, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
            VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, true);
        require(device->submitCommands(commands, output->submissionOptions()) != 0, "the readback was not submitted");
        require(output->present(), "the image was not presented again");
        device->waitUntilIdle();
        std::memcpy(contents.bytes.data(), staging.contents(), contents.bytes.size());
        if (std::all_of(contents.bytes.begin(), contents.bytes.end(), [](uint8_t byte) { return byte == 0; })) {
            return std::nullopt;
        }
        return contents;
    }

    void requireNoIssues() const {
        require(device->validationIssueCount() == issues, "Vulkan validation reported a warning or error");
    }
};

/// A red box on white, moved to another place each frame, and a layer outside the window.
struct Scene {
    std::shared_ptr<Layer> root = std::make_shared<Layer>();
    std::shared_ptr<Layer> box = std::make_shared<Layer>();
    std::shared_ptr<Layer> outside = std::make_shared<Layer>();

    Scene() {
        root->setFrame(Rect(0, 0, kWidth, kHeight));
        root->setBackgroundColor({1, 1, 1, 1});
        box->setBackgroundColor({1, 0, 0, 1});
        outside->setBackgroundColor({0, 0, 1, 1});
        root->addSublayer(box);
        root->addSublayer(outside);
        show(0);
    }

    static int left(int place) { return 4 + place * 23 % (kWidth - kBox - 8); }

    void show(int place) { box->setFrame(Rect(left(place), 30, kBox, kBox)); }
};

/// A window takes a time for its images, and those given none after it.
void testAnImageCanWaitForItsTime() {
    Window window;
    Scene scene;
    vulkan::LayerRenderer renderer(window.device);
    renderer.setLayer(scene.root);
    renderer.setOutput(window.output);
    for (int place = 0; place < 6; ++place) {
        if (place % 3 != 2) {
            const auto soon = std::chrono::steady_clock::now().time_since_epoch() + std::chrono::milliseconds(4);
            const auto refresh = std::chrono::duration_cast<std::chrono::nanoseconds>(soon).count();
            window.output->setPresentationTime({static_cast<uint64_t>(refresh), 1'000'000, static_cast<uint64_t>(refresh)});
        }
        scene.show(place);
        require(renderer.renderIfNeeded(), "a frame with a time was not presented");
    }
    window.device->waitUntilIdle();
    window.requireNoIssues();
}

/// Images wait for their refresh. After a late one they get one more, and their own again in a pause after many in time.
void testLateImagesGetOneMoreRefresh() {
    constexpr uint64_t interval = 1000;
    vulkan::PresentationPacer pacer;
    uint64_t refresh = 1'000'000;
    /// The next image, `spare` before its deadline; returns how many refreshes it is held for.
    const auto held = [&](uint64_t spare, std::span<const VkPastPresentationTimingGOOGLE> shown = {}) {
        refresh += interval;
        const auto time = pacer.next({refresh, interval, refresh}, refresh - spare, shown);
        require(time.desiredPresentTime % interval == interval / 2, "a time was not halfway between refreshes");
        CHECK_EQUAL(uint64_t(time.presentID & 1), (time.desiredPresentTime + interval / 2 - refresh) / interval);
        return time.presentID & 1;
    };
    const auto pause = [&] { refresh += 10 * interval; };
    /// Until images get their own refresh again, as they must after a while.
    const auto recover = [&] {
        for (int image = 0; image < 200; ++image) {
            CHECK_EQUAL(held(900), 1u);
        }
        pause();
        CHECK_EQUAL(held(900), 0u);
    };
    CHECK_EQUAL(held(900), 0u);
    // The late one itself is shown as soon as it can be.
    CHECK_EQUAL(held(100), 0u);
    CHECK_EQUAL(held(900), 1u);
    // Not yet, after so few.
    pause();
    CHECK_EQUAL(held(900), 1u);
    recover();

    // What the display says: in time, late, lost, and in time only because it got one more refresh.
    const uint64_t desired = 5'500;
    const VkPastPresentationTimingGOOGLE inTime{2, desired, 6'000, 6'000, 300};
    const VkPastPresentationTimingGOOGLE late{2, desired, 7'000, 7'000, 300};
    const VkPastPresentationTimingGOOGLE lost{2, desired, 0, 0, 0};
    const VkPastPresentationTimingGOOGLE usedMore{3, desired, 6'000, 6'000, 300};
    const VkPastPresentationTimingGOOGLE didNotUseMore{3, desired, 6'000, 5'000, 300};
    for (const auto &image : {inTime, didNotUseMore}) {
        CHECK_EQUAL(held(900, {&image, 1}), 0u);
    }
    for (const auto &image : {late, lost, usedMore}) {
        CHECK_EQUAL(held(900, {&image, 1}), 1u);
        recover();
    }
    CHECK_EQUAL(pacer.next({}, 0, {}).desiredPresentTime, 0u);
}

/// The place whose picture `contents` is, whole; -1 when it is none's.
int placeShown(const ReadbackContents &contents, int places) {
    for (int place = 0; place < places; ++place) {
        const int left = Scene::left(place);
        bool same = true;
        for (int y = 0; y < kHeight && same; ++y) {
            for (int x = 0; x < kWidth && same; ++x) {
                const bool inBox = x >= left && x < left + kBox && y >= 30 && y < 30 + kBox;
                const auto pixel = contents.rgba(uint32_t(x), uint32_t(y));
                same = pixel[0] == 255 && pixel[1] == (inBox ? 0 : 255) && pixel[2] == (inBox ? 0 : 255);
            }
        }
        if (same) {
            return place;
        }
    }
    return -1;
}

/// The newest place that the next `images` images show; each has to hold the whole picture of one.
int newestPlaceShown(Window &window, int places, int images) {
    int newest = -1;
    for (int image = 0; image < images; ++image) {
        if (const auto contents = window.readNextImage()) {
            const int place = placeShown(*contents, places);
            require(place >= 0, "an image mixes frames");
            newest = std::max(newest, place);
        }
    }
    return newest;
}

void everyImageHoldsAWholeFrame(bool pacedByHost, bool redrawsDrawable = false) {
    Window window(true, pacedByHost);
    Scene scene;
    vulkan::LayerRenderer renderer(window.device);
    renderer.setRecordsFrameMetrics(true);
    renderer.setLayer(scene.root);
    renderer.setRedrawsDrawable(redrawsDrawable);
    renderer.setOutput(window.output);

    constexpr int kFrames = 60;
    int place = 0;
    uint64_t smallestCopy = UINT64_MAX;
    for (int frame = 0; frame < kFrames; ++frame) {
        if (frame % 5 == 4) {
            // Changes the scene and nothing in the window.
            scene.outside->setFrame(Rect(kWidth + frame, 0, 10, 10));
        } else {
            scene.show(++place);
        }
        require(renderer.renderIfNeeded(), "the frame was not presented");
        smallestCopy = std::min(smallestCopy, renderer.frameMetrics().blitPixels);
        // Reading some images varies how old the next one is.
        newestPlaceShown(window, place + 1, frame % 4);
    }
    CHECK_EQUAL(newestPlaceShown(window, place + 1, kAllImages), place);
    require(smallestCopy < uint64_t(kWidth) * kHeight / 2, "small changes copy the whole window");
    window.requireNoIssues();
}

void testEveryImageHoldsAWholeFrame() { everyImageHoldsAWholeFrame(false); }
void testEveryImageHoldsAWholeFrameWithoutWaiting() { everyImageHoldsAWholeFrame(true); }
void testEveryImageRedrawsWhatItLacks() { everyImageHoldsAWholeFrame(true, true); }

/// A list of colored rows that scrolls beneath a header, whose pixels move from frame to frame.
void testEveryImageHoldsAWholeFrameOfAScrollingList() {
    constexpr int kHeader = 10;
    constexpr int kRow = 7;
    const auto rowColor = [](int row) { return std::array<int, 3>{row * 53 % 256, row * 97 % 256, row * 193 % 256}; };
    Window window;
    auto root = std::make_shared<Layer>();
    root->setFrame(Rect(0, 0, kWidth, kHeight));
    root->setBackgroundColor({1, 1, 1, 1});
    auto list = std::make_shared<Layer>();
    list->setFrame(Rect(0, 0, kWidth, kHeight));
    list->setClipToBounds(true);
    root->addSublayer(list);
    for (int row = 0; row < 100; ++row) {
        auto layer = std::make_shared<Layer>();
        const auto color = rowColor(row);
        layer->setFrame(Rect(0, row * kRow, kWidth, kRow));
        layer->setBackgroundColor({color[0] / 255.0f, color[1] / 255.0f, color[2] / 255.0f, 1});
        list->addSublayer(layer);
    }
    auto header = std::make_shared<Layer>();
    header->setFrame(Rect(0, 0, kWidth, kHeader));
    header->setBackgroundColor({0, 0, 0, 1});
    root->addSublayer(header);

    vulkan::LayerRenderer renderer(window.device);
    renderer.setRecordsFrameMetrics(true);
    renderer.setLayer(root);
    renderer.setOutput(window.output);
    // Every offset shown so far, the newest last.
    std::vector<int> offsets;
    const auto offsetShown = [&](const ReadbackContents &contents) {
        for (size_t index = offsets.size(); index-- > 0;) {
            bool same = true;
            for (int y = 0; y < kHeight && same; ++y) {
                const auto color = y < kHeader ? std::array<int, 3>{} : rowColor((y + offsets[index]) / kRow);
                for (int x = 0; x < kWidth && same; ++x) {
                    const auto pixel = contents.rgba(uint32_t(x), uint32_t(y));
                    same = std::abs(pixel[0] - color[0]) <= 1 && std::abs(pixel[1] - color[1]) <= 1 && std::abs(pixel[2] - color[2]) <= 1;
                }
            }
            if (same) {
                return offsets[index];
            }
        }
        return -1;
    };
    int offset = 200;
    size_t moves = 0;
    for (int frame = 0; frame < 60; ++frame) {
        offset += (frame % 7 < 4 ? 1 : -1) * (1 + frame % 5);
        offsets.push_back(offset);
        list->setBounds(Rect(0, offset, kWidth, kHeight));
        require(renderer.renderIfNeeded(), "the frame was not presented");
        moves += renderer.frameMetrics().movedPixels > 0 ? 1 : 0;
        for (int image = 0; image < frame % 4; ++image) {
            if (const auto contents = window.readNextImage()) {
                require(offsetShown(*contents) >= 0, "an image mixes frames");
            }
        }
    }
    bool showsNewest = false;
    for (int image = 0; image < kAllImages; ++image) {
        if (const auto contents = window.readNextImage()) {
            showsNewest = showsNewest || offsetShown(*contents) == offset;
        }
    }
    require(showsNewest, "no image shows the last frame");
    require(moves > 50, "the list did not move the pixels it kept");
    window.requireNoIssues();
}

void testAnOutputTakenUpAgainIsDrawnWhole() {
    Window first;
    Window second;
    Scene scene;
    vulkan::LayerRenderer renderer(first.device);
    renderer.setLayer(scene.root);
    int place = 0;
    for (int turn = 0; turn < 6; ++turn) {
        Window &window = turn % 2 == 0 ? first : second;
        renderer.setOutput(window.output);
        for (int frame = 0; frame < 5; ++frame) {
            scene.show(++place);
            require(renderer.renderIfNeeded(), "the frame was not presented");
        }
        CHECK_EQUAL(newestPlaceShown(window, place + 1, kAllImages), place);
    }
    first.requireNoIssues();
}

void testAnUnusedImageIsKept() {
    Window window;
    const auto image = window.output->acquireDrawable();
    require(image != nullptr, "no image");
    for (int attempt = 0; attempt < 8; ++attempt) {
        window.output->cancelAcquire();
        require(window.output->acquireDrawable() == image, "the unused image was lost");
    }
    // One left over when the window changes size, and one when it closes.
    window.output->cancelAcquire();
    window.output->resize(kWidth / 2, kHeight);
    const auto resized = window.output->acquireDrawable();
    require(resized && resized->width() == uint32_t(kWidth) / 2, "the window kept its size");
    window.output->cancelAcquire();
    window.output->detachWindow();
    require(window.output->attachSurface(window.surface, kWidth, kHeight), "the surface was not attached again");

    Scene scene;
    vulkan::LayerRenderer renderer(window.device);
    renderer.setLayer(scene.root);
    renderer.setOutput(window.output);
    for (int frame = 0; frame < 10; ++frame) {
        scene.show(frame);
        require(renderer.renderIfNeeded(), "the frame was not presented");
    }
    CHECK_EQUAL(newestPlaceShown(window, 10, kAllImages), 9);
    window.requireNoIssues();
}

/// A window that changed its size shows nothing of the old one, not even what was being drawn.
void testAFrameOfAnotherSizeIsNotPresented() {
    Window window;
    Scene scene;
    vulkan::LayerRenderer renderer(window.device);
    renderer.setLayer(scene.root);
    renderer.setOutput(window.output);
    require(renderer.renderIfNeeded(), "the frame was not presented");
    window.output->announceSize(kWidth / 2, kHeight);
    for (int place = 1; place < 4; ++place) {
        scene.show(place);
        require(!renderer.renderIfNeeded(), "a frame of the old size was presented");
        require(renderer.needsRedraw(), "the frame that was not presented was forgotten");
    }
    window.output->resize(kWidth / 2, kHeight);
    require(renderer.renderIfNeeded(), "the frame of the new size was not presented");
    CHECK_EQUAL(window.output->pixelSize().width, uint32_t(kWidth) / 2);
    window.device->waitUntilIdle();
    window.requireNoIssues();
}

#if !defined(_WIN32)
/// The images of the old size went only with a later frame, and a window that rests draws none.
void testAWindowAtRestLetsGoOfItsOldSize() {
    Window window;
    Scene scene;
    vulkan::LayerRenderer renderer(window.device);
    renderer.setLayer(scene.root);
    renderer.setOutput(window.output);
    require(renderer.renderIfNeeded(), "the frame was not presented");
    const int before = destroyedSwapchains;
    window.output->resize(kWidth / 2, kHeight);
    renderer.setNeedsRedraw();
    require(renderer.renderIfNeeded(), "the frame of the new size was not presented");
    window.device->waitUntilIdle();
    renderer.trimIdleResources();
    CHECK_EQUAL(destroyedSwapchains, before + 1);
    renderer.setNeedsRedraw();
    require(renderer.renderIfNeeded(), "the frame after the rest was not presented");
    window.device->waitUntilIdle();
    window.requireNoIssues();
}
#endif

void testATransparentWindowKeepsItsAlpha() {
    Window window(false);
    Scene scene;
    scene.root->setBackgroundColor({0, 0, 0, 0});
    scene.box->setBackgroundColor({1, 0, 0, 0.5});
    vulkan::LayerRenderer renderer(window.device);
    renderer.setLayer(scene.root);
    renderer.setOutput(window.output);
    for (int frame = 0; frame < 8; ++frame) {
        renderer.setNeedsRedraw();
        require(renderer.renderIfNeeded(), "the frame was not presented");
    }
    int read = 0;
    for (int image = 0; image < kAllImages; ++image) {
        if (const auto contents = window.readNextImage()) {
            const auto outside = contents->rgba(200, 10);
            const auto inside = contents->rgba(uint32_t(Scene::left(0)) + 5, 40);
            CHECK_EQUAL(int(outside[3]), 0);
            require(inside[3] >= 127 && inside[3] <= 128 && inside[0] == inside[3], "the color is not multiplied by its alpha");
            ++read;
        }
    }
    CHECK_GREATER(read, 0);
    window.requireNoIssues();
}

} // namespace

int main() {
    if (!windowDevice()) {
        std::puts("no Vulkan device");
        return 1;
    }
    if (!vkGetInstanceProcAddr(windowDevice()->instance(), "vkCreateHeadlessSurfaceEXT")) {
        std::puts("skipped: no VK_EXT_headless_surface");
        return 0;
    }
    return lightmorphtest::runTests({
        {"EveryImageHoldsAWholeFrame", testEveryImageHoldsAWholeFrame},
        {"EveryImageHoldsAWholeFrameOfAScrollingList", testEveryImageHoldsAWholeFrameOfAScrollingList},
        {"EveryImageHoldsAWholeFrameWithoutWaiting", testEveryImageHoldsAWholeFrameWithoutWaiting},
        {"EveryImageRedrawsWhatItLacks", testEveryImageRedrawsWhatItLacks},
        {"AnOutputTakenUpAgainIsDrawnWhole", testAnOutputTakenUpAgainIsDrawnWhole},
        {"LateImagesGetOneMoreRefresh", testLateImagesGetOneMoreRefresh},
        {"AnImageCanWaitForItsTime", testAnImageCanWaitForItsTime},
        {"AnUnusedImageIsKept", testAnUnusedImageIsKept},
        {"AFrameOfAnotherSizeIsNotPresented", testAFrameOfAnotherSizeIsNotPresented},
#if !defined(_WIN32)
        {"AWindowAtRestLetsGoOfItsOldSize", testAWindowAtRestLetsGoOfItsOldSize},
#endif
        {"ATransparentWindowKeepsItsAlpha", testATransparentWindowKeepsItsAlpha},
    });
}
