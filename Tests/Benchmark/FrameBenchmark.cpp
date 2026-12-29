//
//  Created by niihuel on 2026/12/26.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

// What a frame costs on the CPU, the GPU and the heap, for the scenes a window or a desktop shell draws:
//     VulkanFrameBenchmark [scene] [frames]
// Judge it in a Release build; `VK_DRIVER_FILES` picks the GPU. Other processes move the times but hardly the
// instructions, so compare those between two builds.

#include "Path/Path.h"
#include "Scene/BackdropLayer.h"
#include "Scene/BlurFilter.h"
#include "Scene/DisplacementMapFilter.h"
#include "Scene/GlassBackgroundFilter.h"
#include "Scene/GradientLayer.h"
#include "Scene/ImageContent.h"
#include "Scene/SDFEffect.h"
#include "Scene/SDFElementLayer.h"
#include "Scene/SDFLayer.h"
#include "Scene/ShapeLayer.h"
#include "Scene/VariableBlurFilter.h"
#include "Vulkan/Device.h"
#include "Vulkan/LayerRenderer.h"
#include "Vulkan/RenderOutput.h"
#include "Vulkan/RenderThread.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <new>
#include <set>
#include <string>
#include <thread>
#include <vector>
#if defined(__linux__)
#include <linux/perf_event.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace {
std::atomic<uint64_t> allocations{0};
}

void *operator new(size_t size) {
    allocations.fetch_add(1, std::memory_order_relaxed);
    if (void *memory = std::malloc(size ? size : 1)) {
        return memory;
    }
    throw std::bad_alloc();
}
void operator delete(void *memory) noexcept { std::free(memory); }
void operator delete(void *memory, size_t) noexcept { std::free(memory); }

using namespace lightmorph;

namespace {

double milliseconds() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

/// The instructions this thread has run outside the kernel; 0 where the system does not count them.
uint64_t instructions() {
#if defined(__linux__)
    static const int counter = [] {
        perf_event_attr attributes{};
        attributes.size = sizeof attributes;
        attributes.type = PERF_TYPE_HARDWARE;
        attributes.config = PERF_COUNT_HW_INSTRUCTIONS;
        attributes.exclude_kernel = 1;
        attributes.exclude_hv = 1;
        return static_cast<int>(syscall(SYS_perf_event_open, &attributes, 0, -1, -1, 0));
    }();
    uint64_t value = 0;
    if (counter >= 0 && read(counter, &value, sizeof value) == sizeof value) {
        return value;
    }
#endif
    return 0;
}

/// The process's own memory, without what it shares with others (`Private_*` of smaps_rollup).
double privateMegabytes() {
    std::ifstream file("/proc/self/smaps_rollup");
    std::string word;
    double kilobytes = 0;
    while (file >> word) {
        if (word == "Private_Clean:" || word == "Private_Dirty:") {
            double value = 0;
            file >> value;
            kilobytes += value;
        }
    }
    return kilobytes / 1024;
}

std::shared_ptr<Layer> box(Rect frame, Color color) {
    auto layer = std::make_shared<Layer>();
    layer->setFrame(frame);
    layer->setBackgroundColor(color);
    return layer;
}

struct Window {
    std::shared_ptr<vulkan::OffscreenOutput> output;
    vulkan::LayerRenderer renderer;
    std::shared_ptr<Layer> root;

    Window(const std::shared_ptr<vulkan::Device> &device, uint32_t width, uint32_t height)
        : output(std::make_shared<vulkan::OffscreenOutput>(*device, width, height)),
          renderer(device),
          root(box(Rect(0, 0, width, height), {0.95, 0.95, 0.97, 1})) {
        renderer.setLayer(root);
        renderer.setOutput(output);
        renderer.setRecordsGPUTimestamps(true);
    }
};

/// Rows of a list: each a rounded clip with a shadow, a shape and two plain layers.
void addRows(Layer &root, int count) {
    for (int index = 0; index < count; ++index) {
        const double x = 8 + (index % 12) * 158;
        const double y = 8 + (index / 12) * 42;
        auto row = box(Rect(x, y, 150, 36), {1, 1, 1, 1});
        row->setCornerRadius(8);
        row->setClipToBounds(index % 2 == 0);
        auto icon = std::make_shared<ShapeLayer>();
        icon->setFrame(Rect(8, 8, 20, 20));
        icon->setPath(Path::ellipse(Rect(0, 0, 20, 20)).data());
        icon->setFillColor(Color{0.2, 0.5, 1, 1});
        row->addSublayer(icon);
        row->addSublayer(box(Rect(36, 8, 90, 8), {0.2, 0.2, 0.2, 1}));
        row->addSublayer(box(Rect(36, 22, 60, 6), {0.6, 0.6, 0.6, 1}));
        root.addSublayer(row);
    }
}

std::shared_ptr<BackdropLayer> blurPanel(Rect frame, double radius) {
    auto panel = std::make_shared<BackdropLayer>();
    panel->setFrame(frame);
    panel->setCornerRadius(20);
    panel->setClipToBounds(true);
    auto blur = std::make_shared<BlurFilter>();
    blur->setRadius(radius);
    panel->setFilters({blur});
    return panel;
}

void addGlassDock(Layer &root, Rect frame) {
    auto field = std::make_shared<SDFLayer>();
    field->setFrame(frame);
    field->setEffect(SDFOutputEffect{});
    field->setCompositesInParent(false);
    auto element = std::make_shared<SDFElementLayer>();
    element->setFrame(Rect(0, 0, frame.size.width, frame.size.height));
    element->setCornerRadius(24);
    field->addSublayer(element);
    root.addSublayer(field);
    auto glass = std::make_shared<GlassBackgroundFilter>();
    glass->setShape(field);
    auto backdrop = std::make_shared<BackdropLayer>();
    backdrop->setFrame(frame);
    backdrop->setFilters({glass});
    root.addSublayer(backdrop);
}

double median(std::vector<double> values, double quantile = 0.5) {
    if (values.empty()) {
        return 0;
    }
    std::sort(values.begin(), values.end());
    return values[std::min(values.size() - 1, static_cast<size_t>(quantile * static_cast<double>(values.size())))];
}

void measure(const char *name, const std::shared_ptr<vulkan::Device> &device, int frames,
             const std::function<std::function<void(int)>(Window &)> &build, uint32_t height = 1080) {
    const uint32_t width = height * 16 / 9;
    Window window(device, width, height);
    const auto step = build(window);
    std::vector<double> gpu;
    window.renderer.setCompletedFrameMetricsHandler([&](const FrameMetrics &metrics) { gpu.push_back(metrics.gpuMS); });
    std::vector<double> total, analysis, resources, compose, encode, heap, work;
    const int warmup = 30;
    double first = 0;
    FrameMetrics last;
    for (int frame = 0; frame < frames + warmup; ++frame) {
        step(frame);
        const uint64_t before = allocations.load();
        const uint64_t instructionsBefore = instructions();
        const double start = milliseconds();
        if (!window.renderer.renderIfNeeded()) {
            std::printf("%-10s frame %d was not drawn\n", name, frame);
            std::exit(1);
        }
        const double time = milliseconds() - start;
        const uint64_t instructionsAfter = instructions();
        if (frame == 0) {
            first = time;
        }
        if (frame >= warmup) {
            last = window.renderer.frameMetrics();
            total.push_back(time);
            analysis.push_back(last.analysisMS);
            resources.push_back(last.resourcesMS + last.atlasMS);
            compose.push_back(last.composeMS);
            encode.push_back(last.finalEncodeMS);
            work.push_back(static_cast<double>(instructionsAfter - instructionsBefore) * 1e-6);
            heap.push_back(static_cast<double>(allocations.load() - before));
        }
        device->waitUntilIdle();
    }
    std::printf("%-7s %6.2f M instructions | cpu %6.3f p95 %6.3f | analysis %6.3f resources %6.3f compose %6.3f encode %6.3f | gpu %6.3f | "
                "allocations %6.0f | first frame %6.1f | layers %5llu changed %4llu drawn %4.1f%%\n",
        name, median(work), median(total), median(total, 0.95), median(analysis), median(resources), median(compose), median(encode),
        median(gpu), median(heap), first, static_cast<unsigned long long>(last.analyzedLayers),
        static_cast<unsigned long long>(last.recomputedLayers), 100.0 * static_cast<double>(last.damageDrawnPixels) / (double(width) * height));
    std::fflush(stdout);
}

/// A list whose rows hold gradients, a small one each or one as large as the list behind them, that scrolls by a
/// distance their dither tile does not divide.
std::function<void(int)> scrollGradients(Window &window, double height, bool behind) {
    const double unit = height / 1080, width = height * 16 / 9;
    const auto shade = [](Layer &parent, Rect frame, Color first, Color last) {
        auto gradient = std::make_shared<GradientLayer>();
        gradient->setFrame(frame);
        gradient->setColors({first, last});
        parent.addSublayer(gradient);
        return gradient;
    };
    auto content = std::make_shared<Layer>();
    content->setFrame(Rect(0, 0, width, height * 2));
    if (behind) {
        shade(*content, content->bounds(), {0.98f, 0.9f, 0.85f, 1}, {0.7f, 0.8f, 0.98f, 1});
    }
    for (int index = 0; index < 180; ++index) {
        auto row = box(Rect((16 + index % 6 * 316) * unit, (16 + index / 6 * 72) * unit, 300 * unit, 60 * unit), {1, 1, 1, 1});
        row->setCornerRadius(12 * unit);
        if (!behind) {
            shade(*row, Rect(10 * unit, 10 * unit, 40 * unit, 40 * unit), {0.4f, 0.7f, 1, 1}, {0.1f, 0.3f, 0.9f, 1})->setCornerRadius(10 * unit);
        }
        row->addSublayer(box(Rect(62 * unit, 16 * unit, 180 * unit, 10 * unit), {0.2, 0.2, 0.2, 1}));
        row->addSublayer(box(Rect(62 * unit, 36 * unit, 120 * unit, 8 * unit), {0.6, 0.6, 0.6, 1}));
        content->addSublayer(row);
    }
    window.root->addSublayer(content);
    return [=](int frame) { content->setPosition(Point(width / 2, height - frame % 25 * 10)); };
}

/// A frame of a video: every pixel is another one each time.
class VideoPictureSource : public ImageSource {
public:
    VideoPictureSource(size_t width, size_t height, uint8_t shade) : width_(width), height_(height), shade_(shade) {}
    Size pixelSize() const override { return {static_cast<double>(width_), static_cast<double>(height_)}; }
    bool isOpaque() const override { return true; }
    bool rasterize(size_t width, size_t height, Size, std::vector<uint8_t> &pixels) const override {
        pixels.assign(width * height * 4, shade_);
        for (size_t index = 3; index < pixels.size(); index += 4) {
            pixels[index] = 255;
        }
        return true;
    }

private:
    size_t width_;
    size_t height_;
    uint8_t shade_;
};

/// A photo as an application's are: drawn small, it takes the pixels that show (`ImageSource::drawsHalved`).
class PhotoSource final : public VideoPictureSource {
public:
    using VideoPictureSource::VideoPictureSource;
    bool drawsHalved() const override { return true; }
};

/// The memory of the graphics card, or the part of the system's that it takes, that this process holds now; 0 where the
/// driver does not tell.
double graphicsMegabytes() {
    double kilobytes = 0;
#if defined(__linux__)
    std::set<std::string> clients;
    for (const auto &entry : std::filesystem::directory_iterator("/proc/self/fdinfo")) {
        std::ifstream file(entry.path());
        std::string line, client;
        double held = 0;
        while (std::getline(file, line)) {
            if (line.starts_with("drm-client-id:")) {
                client = line;
            } else if (line.starts_with("drm-total-vram:") || line.starts_with("drm-total-gtt:")) {
                held += std::atof(line.c_str() + line.find(':') + 1);
            }
        }
        // Several descriptors may be of one client.
        if (!client.empty() && clients.insert(client).second) {
            kilobytes += held;
        }
    }
#endif
    return kilobytes / 1024;
}

/// The same as the driver counts it for this process, which NVIDIA's tells too.
double budgetMegabytes(const vulkan::Device &device) {
    VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    VkPhysicalDeviceMemoryProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, &budget, {}};
    vkGetPhysicalDeviceMemoryProperties2(device.physicalDevice(), &properties);
    double bytes = 0;
    for (uint32_t heap = 0; heap < properties.memoryProperties.memoryHeapCount; ++heap) {
        bytes += static_cast<double>(budget.heapUsage[heap]);
    }
    return bytes / (1024 * 1024);
}

/// A telephone's window of 1440 x 3120 pixels: a list that scrolls under a bar that blurs it and a dock of glass, a
/// sheet that comes and goes over them, and then nothing. What each of the three needs of the graphics memory.
void measurePhone(const std::shared_ptr<vulkan::Device> &device, int frames) {
    constexpr double width = 1440, height = 3120;
    const double before = graphicsMegabytes();
    Window window(device, static_cast<uint32_t>(width), static_cast<uint32_t>(height));
    auto content = std::make_shared<Layer>();
    content->setFrame(Rect(0, 0, width, height * 2));
    for (int index = 0; index < 60; ++index) {
        auto row = box(Rect(48, 24 + index * 200, width - 96, 176), {1, 1, 1, 1});
        row->setCornerRadius(48);
        auto picture = box(Rect(24, 24, 128, 128), {0, 0, 0, 1});
        picture->setCornerRadius(24);
        picture->setClipToBounds(true);
        picture->setContent(std::make_shared<ImageContent>(
            std::make_shared<PhotoSource>(1024, 1024, static_cast<uint8_t>(index * 4))));
        row->addSublayer(picture);
        row->addSublayer(box(Rect(184, 40, 700, 36), {0.2, 0.2, 0.2, 1}));
        row->addSublayer(box(Rect(184, 104, 420, 28), {0.6, 0.6, 0.6, 1}));
        content->addSublayer(row);
    }
    window.root->addSublayer(content);
    window.root->addSublayer(blurPanel(Rect(0, 0, width, 320), 60));
    addGlassDock(*window.root, Rect(72, height - 300, width - 144, 204));

    std::vector<double> gpu;
    window.renderer.setCompletedFrameMetricsHandler([&](const FrameMetrics &metrics) { gpu.push_back(metrics.gpuMS); });
    const auto report = [&](const char *phase, double most) {
        const FrameMetrics &last = window.renderer.frameMetrics();
        std::printf("phone %-7s %6.1f MB, most %6.1f | pool %6.1f atlas %5.1f pictures %5.1f rasters %5.1f fields %5.1f | gpu %6.3f p95 %6.3f\n",
            phase, graphicsMegabytes() - before, most - before, last.poolResidentBytes * 1e-6, (last.atlasBytes + last.dedicatedSlotBytes) * 1e-6,
            last.imageTextureBytes * 1e-6, last.rasterCacheBytes * 1e-6, last.sdfCacheBytes * 1e-6, median(gpu), median(gpu, 0.95));
        std::fflush(stdout);
        gpu.clear();
    };
    const auto play = [&](const char *phase, const std::function<void(int)> &step) {
        double most = 0;
        for (int frame = 0; frame < frames; ++frame) {
            step(frame);
            window.renderer.renderIfNeeded();
            most = std::max(most, graphicsMegabytes());
            // Two frames on their way, as a window's.
            while (device->inFlightSubmissionCount() > 2) {
                device->pollCompletedSubmissions();
            }
        }
        device->waitUntilIdle();
        report(phase, most);
    };
    play("scroll", [&](int frame) { content->setPosition(Point(width / 2, height - (frame * 24) % 3000)); });
    auto sheet = blurPanel(Rect(0, height, width, 2400), 90);
    sheet->addSublayer(box(Rect(0, 0, width, 2400), {1, 1, 1, 0.5}));
    window.root->addSublayer(sheet);
    play("sheet", [&](int frame) {
        const double open = std::min(1.0, std::abs(((frame % 120) - 60) / 40.0));
        sheet->setPosition(Point(width / 2, height + 1200 - 2200 * open));
    });
    sheet->removeFromSuperlayer();
    play("caret", [&](int frame) { content->setOpacity(1); window.root->setBackgroundColor({0.95, 0.95, frame % 2 ? 0.97f : 0.96f, 1}); });
    window.renderer.trimIdleResources();
    device->waitUntilIdle();
    window.renderer.trimIdleResources();
    report("rest", graphicsMegabytes());
}

std::shared_ptr<Layer> cover(Rect frame, size_t pixels, uint8_t shade) {
    auto layer = box(frame, {0, 0, 0, 1});
    layer->setContent(std::make_shared<ImageContent>(std::make_shared<PhotoSource>(pixels, pixels, shade)));
    return layer;
}

/// Opaque at its end and transparent before `start` of its height.
std::shared_ptr<GradientLayer> fadingMap(Rect frame, double start, Color last) {
    auto map = std::make_shared<GradientLayer>();
    map->setFrame(frame);
    Color first = last;
    first.alpha = 0;
    map->setColors({first, first, last});
    map->setLocations(std::vector<double>{0, start, 1});
    map->setCompositesInParent(false);
    return map;
}

/// A page of a music application on a television: a cover as wide as the window, and so taller than it, that melts
/// into a blur and moves away with the shelves under it.
std::shared_ptr<Layer> televisionPage(double width, double height, uint8_t shade) {
    const double unit = height / 1080;
    auto page = box(Rect(0, 0, width, height * 3), {0.1, 0.1, 0.12, 1});
    auto stage = std::make_shared<Layer>();
    stage->setFrame(Rect(0, 0, width, width));
    stage->setClipToBounds(true);
    stage->addSublayer(cover(Rect(0, 0, width, width), 1536, shade));
    const auto mask = fadingMap(Rect(0, 0, width, width), 0.3, {0, 0, 0, 1});
    stage->addSublayer(mask);
    auto melting = std::make_shared<VariableBlurFilter>();
    melting->setRadius(18 * unit);
    melting->setMask(mask);
    melting->setNormalizesEdges(true);
    stage->setFilters({melting});
    page->addSublayer(stage);
    for (int shelf = 0; shelf < 6; ++shelf) {
        const double y = (700 + shelf * 400) * unit;
        page->addSublayer(box(Rect(96 * unit, y, 360 * unit, 32 * unit), {1, 1, 1, 0.9}));
        for (int index = 0; index < 8; ++index) {
            auto item = cover(Rect((96 + index * 330) * unit, y + 56 * unit, 300 * unit, 300 * unit), 640,
                              static_cast<uint8_t>(shade + shelf * 8 + index));
            item->setCornerRadius(20 * unit);
            item->setClipToBounds(true);
            page->addSublayer(item);
        }
    }
    return page;
}

/// A television's window: covers larger than it, long shelves, glass over them, a page that comes from the side and a
/// sheet that is bent as it rises, larger than what of it shows. What each takes of the graphics memory.
void measureTelevision(const std::shared_ptr<vulkan::Device> &device, int frames, double height) {
    const double width = height * 16 / 9, unit = height / 1080;
    const double before = budgetMegabytes(*device);
    Window window(device, static_cast<uint32_t>(width), static_cast<uint32_t>(height));
    const auto page = televisionPage(width, height, 40);
    window.root->addSublayer(page);
    // The top edge blurs what goes under it, more the higher.
    auto edge = std::make_shared<BackdropLayer>();
    edge->setFrame(Rect(0, 0, width, 220 * unit));
    edge->setScale(0.5);
    const auto edgeMask = fadingMap(Rect(0, 0, width, 220 * unit), 0, {0, 0, 0, 1});
    edgeMask->setStartPoint({0.5, 1});
    edgeMask->setEndPoint({0.5, 0});
    edge->addSublayer(edgeMask);
    auto edgeBlur = std::make_shared<VariableBlurFilter>();
    edgeBlur->setRadius(8 * unit);
    edgeBlur->setMask(edgeMask);
    edge->setFilters({edgeBlur});
    window.root->addSublayer(edge);
    addGlassDock(*window.root, Rect(48 * unit, 48 * unit, 420 * unit, height - 96 * unit));
    addGlassDock(*window.root, Rect(560 * unit, height - 168 * unit, 1200 * unit, 120 * unit));

    std::vector<double> gpu;
    window.renderer.setCompletedFrameMetricsHandler([&](const FrameMetrics &metrics) { gpu.push_back(metrics.gpuMS); });
    const auto report = [&](const char *phase, double most, uint64_t offscreen, uint64_t inUse, uint64_t retired) {
        const FrameMetrics &last = window.renderer.frameMetrics();
        std::printf("tv%4.0f %-6s %6.1f MB, most %6.1f | pool %6.1f in use %6.1f retired %6.1f groups %5.1f Mpx | "
                    "atlas %5.1f rasters %5.1f | gpu %6.3f p95 %6.3f\n",
            height, phase, budgetMegabytes(*device) - before, most - before, last.poolResidentBytes * 1e-6,
            inUse * 1e-6, retired * 1e-6, offscreen * 1e-6, (last.atlasBytes + last.dedicatedSlotBytes) * 1e-6,
            last.rasterCacheBytes * 1e-6, median(gpu), median(gpu, 0.95));
        std::fflush(stdout);
        gpu.clear();
    };
    const auto play = [&](const char *phase, const std::function<void(int)> &step) {
        double most = 0;
        uint64_t offscreen = 0, inUse = 0, retired = 0;
        for (int frame = 0; frame < frames; ++frame) {
            step(frame);
            window.renderer.renderIfNeeded();
            most = std::max(most, budgetMegabytes(*device));
            offscreen = std::max(offscreen, window.renderer.frameMetrics().offscreenPixels);
            inUse = std::max(inUse, window.renderer.frameMetrics().poolPeakInUseBytes);
            retired = std::max(retired, window.renderer.frameMetrics().poolRetiredInFlightBytes);
            while (device->inFlightSubmissionCount() > 2) {
                device->pollCompletedSubmissions();
            }
        }
        device->waitUntilIdle();
        report(phase, most, offscreen, inUse, retired);
    };
    const auto swing = [](int frame, int length) {
        return std::abs(((frame % (2 * length)) - length) / static_cast<double>(length));
    };
    play("scroll", [&](int frame) {
        page->setPosition(Point(width / 2, height * 1.5 - (1 - swing(frame, 60)) * 1800 * unit));
    });
    page->setPosition(Point(width / 2, height * 1.5));
    const auto next = televisionPage(width, height, 120);
    window.root->insertSublayer(next, 1);
    play("push", [&](int frame) { next->setPosition(Point(width * (0.5 + swing(frame, 40)), height * 1.5)); });
    next->removeFromSuperlayer();
    auto sheet = std::make_shared<Layer>();
    sheet->setFrame(Rect(0, 0, width, height * 2));
    sheet->addSublayer(cover(Rect(0, 0, width, height * 2), 1024, 200));
    const auto bend = fadingMap(Rect(0, 0, width, height * 2), 0, {0.8f, 0.2f, 0, 1});
    sheet->addSublayer(bend);
    auto displacement = std::make_shared<DisplacementMapFilter>();
    displacement->setMap(bend);
    displacement->setAmount(24 * unit);
    sheet->setFilters({displacement});
    window.root->addSublayer(sheet);
    play("sheet", [&](int frame) { sheet->setPosition(Point(width / 2, height * (2 - swing(frame, 40)))); });
    sheet->removeFromSuperlayer();
    play("still", [&](int frame) { window.root->setBackgroundColor({0.95, 0.95, frame % 2 ? 0.97f : 0.96f, 1}); });
    window.renderer.trimIdleResources();
    device->waitUntilIdle();
    window.renderer.trimIdleResources();
    report("rest", budgetMegabytes(*device), 0, 0, 0);
}

/// A window that opens: a rounded clip with a title bar and rows in it.
std::shared_ptr<Layer> addPanel(Layer &root) {
    auto panel = box(Rect(460, 240, 1000, 600), {1, 1, 1, 1});
    panel->setCornerRadius(16);
    panel->setClipToBounds(true);
    panel->addSublayer(box(Rect(0, 0, 1000, 40), {0.9, 0.9, 0.92, 1}));
    auto content = std::make_shared<Layer>();
    content->setFrame(Rect(0, 48, 1000, 552));
    addRows(*content, 72);
    panel->addSublayer(content);
    root.addSublayer(panel);
    return panel;
}

/// What a frame of "scroll" takes from the thread that owns the layers, when another one draws it.
void measureRenderThread(const std::shared_ptr<vulkan::Device> &device, int frames) {
    const auto output = std::make_shared<vulkan::OffscreenOutput>(*device, 1920, 1080);
    vulkan::RenderThread thread(device, [&](vulkan::LayerRenderer &renderer) { renderer.setOutput(output); });
    const auto root = box(Rect(0, 0, 1920, 1080), {0.95, 0.95, 0.97, 1});
    const auto content = std::make_shared<Layer>();
    content->setFrame(root->bounds());
    addRows(*content, 240);
    root->addSublayer(content);
    thread.setLayer(root);
    std::vector<double> commits;
    for (int frame = 0; frame < frames; ++frame) {
        content->setPosition(Point(960, 540 - frame % 100));
        const double start = milliseconds();
        thread.commitIfNeeded();
        commits.push_back(milliseconds() - start);
        while (thread.renderedFrames() <= static_cast<uint64_t>(frame)) {
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
    }
    std::printf("thread  owner %6.3f p95 %6.3f | first %6.3f | drawn %llu of %d\n", median(commits), median(commits, 0.95),
                commits.front(), static_cast<unsigned long long>(thread.renderedFrames()), frames);
}

/// Windows that open and close: what each leaves behind.
void measureReopening(const std::shared_ptr<vulkan::Device> &device, int count) {
    double settled = 0;
    for (int index = 1; index <= 20 + count; ++index) {
        {
            Window window(device, 1200, 800);
            addRows(*window.root, 100);
            window.renderer.renderIfNeeded();
            device->waitUntilIdle();
        }
        if (index == 20) {
            settled = privateMegabytes();
        }
    }
    std::printf("reopen  %+6.2f MB private after %d more windows opened and closed\n", privateMegabytes() - settled, count);
}

/// A shell's surfaces: a bar and a dock on each of several screens, all in one process.
void measureWindows(const std::shared_ptr<vulkan::Device> &device) {
    std::vector<std::unique_ptr<Window>> windows;
    double previous = privateMegabytes();
    for (int index = 0; index < 8; ++index) {
        const double start = milliseconds();
        auto window = std::make_unique<Window>(device, 1920, index % 2 == 0 ? 32 : 96);
        addRows(*window->root, 12);
        window->renderer.renderIfNeeded();
        device->waitUntilIdle();
        const double time = milliseconds() - start;
        windows.push_back(std::move(window));
        const double memory = privateMegabytes();
        std::printf("window %d   first frame %7.2f ms, %+6.2f MB private\n", index + 1, time, memory - previous);
        previous = memory;
    }
}

} // namespace

int main(int argc, char **argv) {
    const std::string only = argc > 1 ? argv[1] : "";
    const int frames = argc > 2 ? std::atoi(argv[2]) : 300;
    vulkan::Device::Options options;
    options.enablesSurfaceExtensions = false;
    const auto device = vulkan::Device::create(options);
    if (!device) {
        std::fprintf(stderr, "no Vulkan device\n");
        return 1;
    }
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(device->physicalDevice(), &properties);
    std::printf("%s, times in ms, medians of %d frames\n", properties.deviceName, frames);
    const auto runs = [&](const char *name) { return only.empty() || only == name; };

    // A small layer moves over a tree of about 1,200 that does not.
    if (runs("list")) {
        measure("list", device, frames, [](Window &window) {
            addRows(*window.root, 240);
            auto moving = box(Rect(0, 0, 40, 40), {1, 0, 0, 0.8});
            window.root->addSublayer(moving);
            return [moving](int frame) { moving->setPosition(Point(100 + frame % 200, 500)); };
        });
    }
    // The same tree, and a caret that blinks.
    if (runs("blink")) {
        measure("blink", device, frames, [](Window &window) {
            addRows(*window.root, 240);
            auto caret = box(Rect(700, 500, 2, 20), {0, 0, 1, 1});
            window.root->addSublayer(caret);
            return [caret](int frame) { caret->setOpacity(frame % 2 ? 1 : 0.5); };
        });
    }
    // The whole list moves, as when it scrolls.
    if (runs("scroll")) {
        measure("scroll", device, frames, [](Window &window) {
            auto content = std::make_shared<Layer>();
            content->setFrame(Rect(0, 0, 1920, 1080));
            addRows(*content, 240);
            window.root->addSublayer(content);
            return [content](int frame) { content->setPosition(Point(960, 540 - frame % 100)); };
        });
    }
    if (runs("thread")) {
        measureRenderThread(device, frames);
    }
    // The same faster, by an even number of pixels: its round corners keep their pixels too.
    if (runs("glide")) {
        measure("glide", device, frames, [](Window &window) {
            auto content = std::make_shared<Layer>();
            content->setFrame(Rect(0, 0, 1920, 1080));
            addRows(*content, 240);
            window.root->addSublayer(content);
            return [content](int frame) { content->setPosition(Point(960, 540 - frame % 25 * 4)); };
        });
    }
    for (const uint32_t height : {1080u, 2160u}) {
        if (runs("tiles")) {
            measure("tiles", device, frames, [&](Window &window) { return scrollGradients(window, height, false); }, height);
        }
        if (runs("page")) {
            measure("page", device, frames, [&](Window &window) { return scrollGradients(window, height, true); }, height);
        }
    }
    // The clock of a bar and an icon of the dock change at once, at both ends of the screen.
    if (runs("ends")) {
        measure("ends", device, frames, [](Window &window) {
            addRows(*window.root, 240);
            auto clock = box(Rect(20, 4, 60, 16), {0, 0, 0, 1});
            auto icon = box(Rect(1800, 1020, 48, 48), {0, 0.5, 1, 1});
            window.root->addSublayer(clock);
            window.root->addSublayer(icon);
            return [clock, icon](int frame) {
                clock->setPosition(Point(50 + frame % 2, 12));
                icon->setPosition(Point(1824, 1044 - frame % 12));
            };
        });
    }
    // A blurred panel with something moving beneath it.
    if (runs("blur")) {
        measure("blur", device, frames, [](Window &window) {
            addRows(*window.root, 240);
            auto moving = box(Rect(0, 0, 80, 80), {1, 0, 0, 1});
            window.root->addSublayer(moving);
            window.root->addSublayer(blurPanel(Rect(560, 300, 800, 480), 30));
            return [moving](int frame) { moving->setPosition(Point(600 + frame % 600, 500)); };
        });
    }
    // A glass dock with something moving beneath it.
    if (runs("glass")) {
        measure("glass", device, frames, [](Window &window) {
            addRows(*window.root, 240);
            auto moving = box(Rect(0, 0, 60, 60), {1, 0, 0, 1});
            window.root->addSublayer(moving);
            addGlassDock(*window.root, Rect(560, 960, 800, 90));
            return [moving](int frame) { moving->setPosition(Point(600 + frame % 600, 1000)); };
        });
    }
    // A window fades in and out as one.
    if (runs("fade")) {
        measure("fade", device, frames, [](Window &window) {
            addRows(*window.root, 240);
            auto panel = addPanel(*window.root);
            return [panel](int frame) { panel->setOpacity(0.2 + 0.01 * (frame % 60)); };
        });
    }
    // A window grows as it opens.
    if (runs("zoom")) {
        measure("zoom", device, frames, [](Window &window) {
            addRows(*window.root, 240);
            auto panel = addPanel(*window.root);
            return [panel](int frame) {
                const double scale = 0.6 + 0.005 * (frame % 60);
                panel->setTransform(Transform3D::scale(scale, scale));
            };
        });
    }
    // Rows go and others come, all new layers.
    if (runs("churn")) {
        measure("churn", device, frames, [](Window &window) {
            addRows(*window.root, 228);
            auto fresh = std::make_shared<std::shared_ptr<Layer>>();
            return [&window, fresh](int) {
                if (*fresh) {
                    (*fresh)->removeFromSuperlayer();
                }
                *fresh = std::make_shared<Layer>();
                (*fresh)->setFrame(Rect(0, 19 * 42, 1920, 60));
                addRows(**fresh, 12);
                window.root->addSublayer(*fresh);
            };
        });
    }
    // The picture of a layer is another one each frame.
    if (runs("video")) {
        measure("video", device, frames, [](Window &window) {
            addRows(*window.root, 240);
            auto video = box(Rect(320, 180, 1280, 720), {0, 0, 0, 1});
            window.root->addSublayer(video);
            return [video](int frame) {
                video->setContent(std::make_shared<ImageContent>(
                    std::make_shared<VideoPictureSource>(1280, 720, static_cast<uint8_t>(frame))));
            };
        });
    }
    // The border of the window is dragged.
    if (runs("resize")) {
        measure("resize", device, frames, [&device](Window &window) {
            addRows(*window.root, 240);
            return [&window, &device](int frame) {
                const auto width = static_cast<uint32_t>(1920 - frame % 200), height = static_cast<uint32_t>(1080 - frame % 200);
                window.output = std::make_shared<vulkan::OffscreenOutput>(*device, width, height);
                window.renderer.setOutput(window.output);
                window.root->setFrame(Rect(0, 0, width, height));
            };
        });
    }
    // A telephone's window, and the memory that it takes.
    if (runs("phone")) {
        measurePhone(device, frames);
    }
    // A television's, at both of its sizes.
    if (runs("television")) {
        measureTelevision(device, frames, 1080);
        measureTelevision(device, frames, 2160);
    }
    if (runs("windows")) {
        measureWindows(device);
    }
    if (runs("reopen")) {
        measureReopening(device, frames);
    }
    return 0;
}
