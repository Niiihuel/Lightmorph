//
//  Created by niihuel on 2026/12/28.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#include "Vulkan/PipelinePreparation.h"
#include "Path/Path.h"
#include "Scene/BackdropLayer.h"
#include "Scene/BlurFilter.h"
#include "Scene/ShapeLayer.h"
#include "Support/VulkanTestSupport.h"
#include "Vulkan/LayerRenderer.h"
#include "Vulkan/MeshDraw.h"
#include <atomic>
#include <chrono>
#include <latch>
#include <memory>
#include <thread>
#include <vector>

using namespace lightmorph;
using namespace lightmorph::vulkan;
using lightmorphtest::requireNoValidationIssues;
using lightmorphtest::sharedDevicePtr;

namespace {

/// A shape, and a card that blurs it.
std::shared_ptr<Layer> scene() {
    const auto root = std::make_shared<Layer>();
    root->setFrame({0, 0, 64, 64});
    const auto shape = std::make_shared<ShapeLayer>();
    shape->setFrame({0, 0, 64, 64});
    path::Data path;
    path.moveTo({4, 4});
    path.lineTo({60, 20});
    path.lineTo({30, 60});
    path.close();
    shape->setPath(path);
    shape->setFillColor({1, 0, 0, 1});
    root->addSublayer(shape);
    const auto card = std::make_shared<BackdropLayer>();
    card->setFrame({16, 16, 32, 32});
    card->setCornerRadius(8);
    const auto blur = std::make_shared<BlurFilter>();
    blur->setRadius(3);
    card->setFilters({blur});
    root->addSublayer(card);
    return root;
}

struct Drawing {
    vulkan::LayerRenderer renderer{sharedDevicePtr()};
    std::shared_ptr<OffscreenOutput> output = std::make_shared<OffscreenOutput>(*sharedDevicePtr(), 64, 64);

    Drawing() {
        renderer.setOutput(output);
        renderer.setLayer(scene());
    }

    std::vector<uint8_t> pixels() const {
        auto contents = lightmorphtest::readImageLevel(*sharedDevicePtr(), *output->image());
        lightmorphtest::require(contents.has_value(), "the output could not be read back");
        return contents->bytes;
    }
};

std::vector<uint8_t> drawnWithoutPreparation() {
    Drawing drawing;
    CHECK(drawing.renderer.renderIfNeeded());
    return drawing.pixels();
}

void testThreadsShareEachPipeline() {
    Device &device = *sharedDevicePtr();
    const uint64_t issues = device.validationIssueCount();
    SurfaceTable surfaces;
    DescriptorArena descriptors(device);
    FrameEncoder encoder(device, surfaces, descriptors);
    MeshPipelines meshes(device, encoder);
    PipelineJobs jobs;
    meshes.prepare(VK_FORMAT_R8G8B8A8_UNORM, jobs);
    std::vector<VkPipeline> found(4);
    std::latch together(static_cast<ptrdiff_t>(found.size()));
    std::vector<std::thread> threads;
    for (VkPipeline &pipeline : found) {
        threads.emplace_back([&] {
            together.arrive_and_wait();
            pipeline = meshes.pipeline(VK_FORMAT_R8G8B8A8_UNORM);
        });
    }
    for (std::thread &thread : threads) {
        thread.join();
    }
    CHECK(found.front() != VK_NULL_HANDLE);
    CHECK(found == std::vector<VkPipeline>(found.size(), found.front()));
    requireNoValidationIssues(issues);
}

void testAPreparationStoresAfterTheFirstAndAtTheEnd() {
    std::atomic<int> made{0};
    std::vector<int> stored;
    PipelineJobs jobs;
    for (int index = 0; index < 40; ++index) {
        jobs.add(index % 2 == 0, [&] { ++made; });
    }
    std::latch first(1);
    std::latch finished(2);
    {
        std::mutex mutex;
        PipelinePreparation preparation(std::move(jobs), [&] {
            const std::lock_guard lock(mutex);
            stored.push_back(made);
            if (stored.size() == 1) {
                first.count_down();
            }
            finished.count_down();
        });
        first.wait();
        CHECK(made <= 20);
        preparation.makeRest();
        finished.wait();
    }
    CHECK_EQUAL(stored.size(), 2u);
    CHECK_EQUAL(stored.back(), 40);
}

void testAPreparationIsLeftHalfway() {
    std::atomic<int> made{0};
    PipelineJobs jobs;
    for (int index = 0; index < 10000; ++index) {
        jobs.add(true, [&] {
            ++made;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        });
    }
    { PipelinePreparation preparation(std::move(jobs), [] {}); }
    CHECK(made < 1000);
    made = 0;
    PipelineJobs rest;
    rest.add(false, [&] { ++made; });
    { PipelinePreparation preparation(std::move(rest), [] {}); }
    CHECK_EQUAL(made.load(), 0);
}

void testAFrameDrawnMeanwhileIsRight() {
    const uint64_t issues = sharedDevicePtr()->validationIssueCount();
    Drawing drawing;
    CHECK(drawing.renderer.prepare(drawing.output->format()));
    CHECK(drawing.renderer.renderIfNeeded());
    CHECK(drawing.pixels() == drawnWithoutPreparation());
    CHECK(!drawing.renderer.prepare(VK_FORMAT_UNDEFINED));
    requireNoValidationIssues(issues);
}

void testAnInterruptedFrameIsDrawnLater() {
    const uint64_t issues = sharedDevicePtr()->validationIssueCount();
    unsigned reports = 0;
    const ScopedDiagnosticSink sink([&](const Diagnostic &) { ++reports; });
    Drawing drawing;
    std::atomic<bool> requested{true};
    {
        const PipelineInterruption interruption(requested);
        CHECK(!drawing.renderer.renderIfNeeded());
        CHECK(PipelineInterruption::leftOneOut());
    }
    CHECK(drawing.renderer.needsRedraw());
    {
        requested = false;
        const PipelineInterruption interruption(requested);
        CHECK(drawing.renderer.renderIfNeeded());
        CHECK(!PipelineInterruption::leftOneOut());
    }
    CHECK(drawing.pixels() == drawnWithoutPreparation());
    CHECK_EQUAL(reports, 0u);
    requireNoValidationIssues(issues);
}

} // namespace

int main() {
    return lightmorphtest::runTests({
        {"ThreadsShareEachPipeline", testThreadsShareEachPipeline},
        {"APreparationStoresAfterTheFirstAndAtTheEnd", testAPreparationStoresAfterTheFirstAndAtTheEnd},
        {"APreparationIsLeftHalfway", testAPreparationIsLeftHalfway},
        {"AFrameDrawnMeanwhileIsRight", testAFrameDrawnMeanwhileIsRight},
        {"AnInterruptedFrameIsDrawnLater", testAnInterruptedFrameIsDrawnLater},
    });
}
