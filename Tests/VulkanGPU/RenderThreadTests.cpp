//
//  Created by niihuel on 2026/12/28.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#include "Vulkan/RenderThread.h"
#include "Diagnostics/Diagnostics.h"
#include "Path/Path.h"
#include "Scene/BackdropLayer.h"
#include "Scene/BlurFilter.h"
#include "Scene/ImageContent.h"
#include "Scene/ShapeLayer.h"
#include "Support/VulkanTestSupport.h"
#include "Vulkan/Filters/FilterRegistry.h"
#include "Vulkan/FrozenInput.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <future>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace lightmorph;
using namespace lightmorph::vulkan;
using lightmorphtest::requireNoValidationIssues;
using lightmorphtest::sharedDevicePtr;

namespace {

/// An image that the test can hold back, as a window does with those it has not shown yet.
class ThreadOutput final : public RenderOutput {
public:
    explicit ThreadOutput(uint32_t size = 32) : target_(*sharedDevicePtr(), size, size) {}

    VkExtent2D pixelSize() const override { return target_.pixelSize(); }
    VkFormat format() const override { return target_.format(); }
    OutputStatus status() const override { return isBusy_ ? OutputStatus::Busy : OutputStatus::Ready; }
    void setPresentationTime(const PresentationTime &time) override { presentationTime_ = time.refresh; }
    bool present() override {
        presentationTimes_.push_back(std::exchange(presentationTime_, 0));
        return target_.present();
    }
    /// The one of each frame so far, with the render thread idle.
    const std::vector<uint64_t> &presentationTimes() const { return presentationTimes_; }

    std::shared_ptr<Image> acquireDrawable() override {
        std::unique_lock lock(mutex_);
        ++attempts_;
        changed_.notify_all();
        changed_.wait(lock, [this] { return !holds_; });
        return isBusy_ ? nullptr : target_.acquireDrawable();
    }

    /// Makes the render thread wait in `acquireDrawable`, or lets it go.
    void setHolds(bool holds) {
        std::lock_guard lock(mutex_);
        holds_ = holds;
        changed_.notify_all();
    }
    /// The window has no image to give.
    void setBusy(bool busy) { isBusy_ = busy; }
    void waitForAttempts(int count) {
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [&] { return attempts_ >= count; });
    }

    /// With the render thread idle.
    std::vector<uint8_t> pixels() const {
        auto contents = lightmorphtest::readImageLevel(*sharedDevicePtr(), *target_.image());
        lightmorphtest::require(contents.has_value(), "the output could not be read back");
        return contents->bytes;
    }

private:
    OffscreenOutput target_;
    std::mutex mutex_;
    std::condition_variable changed_;
    int attempts_ = 0;
    uint64_t presentationTime_ = 0;
    std::vector<uint64_t> presentationTimes_;
    bool holds_ = false;
    std::atomic<bool> isBusy_{false};
};

/// A filter that reaches a render thread, and whose factory does not say that it can run there.
class UnfrozenFilter final : public Filter {
public:
    std::shared_ptr<Filter> makeCopy() const override { return std::make_shared<UnfrozenFilter>(*this); }
    void copyParameters(const Filter &) override {}
};

struct Scene {
    std::shared_ptr<Layer> root = std::make_shared<Layer>();
    std::shared_ptr<ShapeLayer> shape = std::make_shared<ShapeLayer>();

    Scene() {
        root->setFrame({0, 0, 32, 32});
        shape->setFrame({0, 0, 32, 32});
        path::Data path;
        path.moveTo({4, 4});
        path.lineTo({24, 4});
        path.lineTo({24, 24});
        path.lineTo({4, 24});
        path.close();
        shape->setPath(path);
        shape->setFillColor({1, 0, 0, 1});
        root->addSublayer(shape);
        auto blur = std::make_shared<BlurFilter>();
        blur->setRadius(1);
        root->setFilters({blur});
    }
};

struct Fixture {
    uint64_t validationIssues = sharedDevicePtr()->validationIssueCount();
    std::shared_ptr<ThreadOutput> output = std::make_shared<ThreadOutput>();
    Scene scene;
    RenderThread thread;

    explicit Fixture(RenderThread::Hooks hooks = {})
        : thread(sharedDevicePtr(), [this](vulkan::LayerRenderer &renderer) { renderer.setOutput(output); }, std::move(hooks)) {
        thread.setLayer(scene.root);
    }

    void draw() {
        thread.commitIfNeeded();
        thread.waitUntilIdle();
    }
};

std::vector<uint8_t> drawnSynchronously(const std::shared_ptr<Layer> &root) {
    vulkan::LayerRenderer renderer(sharedDevicePtr());
    auto output = std::make_shared<ThreadOutput>();
    renderer.setOutput(output);
    renderer.setLayer(root);
    CHECK(renderer.renderIfNeeded());
    return output->pixels();
}

void testFramesMatchTheSynchronousRenderer() {
    Fixture fixture;
    fixture.draw();
    CHECK_EQUAL(fixture.thread.renderedFrames(), 1u);
    CHECK(fixture.output->pixels() == drawnSynchronously(fixture.scene.root));
    fixture.scene.shape->setFillColor({0, 1, 0, 1});
    CHECK(fixture.thread.needsCommit());
    fixture.draw();
    CHECK_EQUAL(fixture.thread.renderedFrames(), 2u);
    CHECK(fixture.output->pixels() == drawnSynchronously(fixture.scene.root));
    // Nothing changed.
    CHECK_EQUAL(fixture.thread.commitIfNeeded(), 0u);
    fixture.thread.waitUntilIdle();
    CHECK_EQUAL(fixture.thread.renderedFrames(), 2u);
    requireNoValidationIssues(fixture.validationIssues);
}

/// What is posted while the thread waits for the window is in the frame that it then draws.
void testAFrameShowsTheLastCommit() {
    Fixture fixture;
    fixture.output->setHolds(true);
    fixture.thread.commitIfNeeded();
    fixture.output->waitForAttempts(1);
    for (const Color color : {Color{0, 1, 0, 1}, Color{0, 0, 1, 1}, Color{1, 1, 0, 1}}) {
        fixture.scene.shape->setFillColor(color);
        fixture.thread.commitIfNeeded();
    }
    CHECK_EQUAL(fixture.thread.mergedCommits(), 3u);
    fixture.output->setHolds(false);
    fixture.thread.waitUntilIdle();
    CHECK_EQUAL(fixture.thread.renderedFrames(), 1u);
    CHECK_EQUAL(fixture.thread.appliedCommitVersion(), 4u);
    CHECK(fixture.output->pixels() == drawnSynchronously(fixture.scene.root));
}

/// Each frame is for the time of the last commit it shows, and one that no commit asked for has none.
void testAFrameIsShownAtTheTimeOfItsCommit() {
    Fixture fixture;
    fixture.thread.commitIfNeeded({100, 10, 90});
    fixture.thread.waitUntilIdle();
    fixture.output->setHolds(true);
    for (const uint64_t time : {200u, 300u, 400u}) {
        fixture.scene.shape->setOpacity(double(time) / 1000);
        fixture.thread.commitIfNeeded({time, 10, time - 10});
    }
    fixture.output->setHolds(false);
    fixture.thread.waitUntilIdle();
    CHECK_EQUAL(fixture.output->presentationTimes().front(), 100u);
    CHECK_EQUAL(fixture.output->presentationTimes().back(), 400u);
    const size_t frames = fixture.output->presentationTimes().size();
    fixture.thread.perform([](vulkan::LayerRenderer &renderer) { renderer.setNeedsRedraw(); });
    fixture.thread.waitUntilIdle();
    CHECK_EQUAL(fixture.output->presentationTimes().size(), frames + 1);
    CHECK_EQUAL(fixture.output->presentationTimes().back(), 0u);
}

/// Layers that come, go, move and show pictures while the frames before are drawn, as a list that scrolls.
void testManyCommitsEndInTheSameFrame() {
    class Picture final : public ImageSource {
    public:
        explicit Picture(uint8_t shade) : shade_(shade) {}
        Size pixelSize() const override { return {8, 8}; }
        bool rasterize(size_t width, size_t height, Size, std::vector<uint8_t> &pixels) const override {
            pixels.assign(width * height * 4, 255);
            for (size_t index = 0; index < pixels.size(); index += 4) {
                pixels[index] = shade_;
            }
            return true;
        }

    private:
        uint8_t shade_;
    };
    Fixture fixture;
    std::minstd_rand random(1);
    const auto pick = [&](size_t count) { return static_cast<size_t>(random() % count); };
    std::vector<std::shared_ptr<Layer>> layers;
    for (int step = 0; step < 400; ++step) {
        if (layers.size() < 4 || (layers.size() < 24 && pick(3) == 0)) {
            auto layer = std::make_shared<Layer>();
            layer->setFrame({double(pick(28)), double(pick(28)), 8, 8});
            layer->setContent(std::make_shared<ImageContent>(std::make_shared<Picture>(uint8_t(pick(256)))));
            (layers.empty() || pick(2) ? fixture.scene.root : layers[pick(layers.size())])->addSublayer(layer);
            layers.push_back(std::move(layer));
        } else if (const size_t index = pick(layers.size()); pick(4) == 0) {
            layers[index]->removeFromSuperlayer();
            layers.erase(layers.begin() + static_cast<ptrdiff_t>(index));
        } else {
            layers[index]->setPosition({double(pick(32)), double(pick(32))});
            layers[index]->setOpacity(0.25 * double(1 + pick(4)));
        }
        fixture.thread.commitIfNeeded();
        fixture.thread.processNotifications();
        if (pick(4) == 0) {
            std::this_thread::sleep_for(std::chrono::microseconds(500));
        }
    }
    fixture.thread.waitUntilIdle();
    CHECK_GREATER(fixture.thread.renderedFrames(), 1u);
    CHECK(fixture.output->pixels() == drawnSynchronously(fixture.scene.root));
    requireNoValidationIssues(fixture.validationIssues);
}

/// One that comes while the thread runs a task, in a turn that draws nothing.
void testACommitDuringATaskIsDrawn() {
    Fixture fixture;
    fixture.draw();
    std::promise<void> started;
    std::promise<void> posted;
    fixture.thread.perform([&](vulkan::LayerRenderer &) {
        started.set_value();
        posted.get_future().wait();
    });
    started.get_future().wait();
    fixture.scene.shape->setFillColor({0, 0, 1, 1});
    fixture.thread.commitIfNeeded();
    posted.set_value();
    fixture.thread.waitUntilIdle();
    CHECK_EQUAL(fixture.thread.renderedFrames(), 2u);
    CHECK(fixture.output->pixels() == drawnSynchronously(fixture.scene.root));
}

void testABusyWindowIsTriedAgain() {
    Fixture fixture;
    fixture.output->setBusy(true);
    fixture.thread.commitIfNeeded();
    fixture.output->waitForAttempts(3);
    CHECK_EQUAL(fixture.thread.renderedFrames(), 0u);
    fixture.output->setBusy(false);
    fixture.thread.waitUntilIdle();
    CHECK_EQUAL(fixture.thread.renderedFrames(), 1u);
}

void testSuspendedThreadAppliesCommitsWithoutDrawing() {
    Fixture fixture;
    fixture.thread.setSuspended(true);
    fixture.draw();
    CHECK_EQUAL(fixture.thread.appliedCommitVersion(), 1u);
    CHECK_EQUAL(fixture.thread.renderedFrames(), 0u);
    fixture.thread.setSuspended(false);
    fixture.thread.waitUntilIdle();
    CHECK_EQUAL(fixture.thread.renderedFrames(), 1u);
    // A window that comes back shows nothing until it is drawn again.
    fixture.thread.setSuspended(true);
    fixture.thread.setSuspended(false);
    fixture.thread.waitUntilIdle();
    CHECK_EQUAL(fixture.thread.renderedFrames(), 2u);
}

/// As a host does when the system takes its window away: nothing may use it once the call returns.
void testTheWindowCanGoAwayWhileItIsDrawn() {
    Fixture fixture;
    fixture.output->setHolds(true);
    fixture.thread.commitIfNeeded();
    fixture.output->waitForAttempts(1);
    std::thread window([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        fixture.output->setHolds(false);
    });
    fixture.thread.setSuspended(true);
    fixture.thread.performAndWait([](vulkan::LayerRenderer &renderer) { renderer.setOutput(nullptr); });
    CHECK_EQUAL(fixture.output.use_count(), 1);
    window.join();
}

/// The same with no pipeline made yet, as on a first launch: the frame does not go on to make them all.
void testAFrameIsLeftForTheWindowToGoAway() {
    Fixture fixture;
    fixture.output->setHolds(true);
    fixture.thread.commitIfNeeded();
    fixture.output->waitForAttempts(1);
    fixture.thread.setSuspended(true);
    fixture.output->setHolds(false);
    fixture.thread.waitUntilIdle();
    CHECK_EQUAL(fixture.thread.renderedFrames(), 0u);
    fixture.thread.setSuspended(false);
    fixture.thread.waitUntilIdle();
    CHECK_EQUAL(fixture.thread.renderedFrames(), 1u);
    CHECK(fixture.output->pixels() == drawnSynchronously(fixture.scene.root));
}

void testTasksKeepTheirOrderAndTheirFailures() {
    std::vector<std::string> errors;
    const ScopedDiagnosticSink sink([&](const Diagnostic &diagnostic) { errors.emplace_back(diagnostic.message); });
    Fixture fixture;
    std::vector<int> order;
    const auto owner = std::this_thread::get_id();
    fixture.thread.perform([&](vulkan::LayerRenderer &) { order.push_back(1); });
    fixture.thread.perform([](vulkan::LayerRenderer &) { throw std::runtime_error("no"); });
    fixture.thread.performAndWait([&](vulkan::LayerRenderer &) {
        CHECK(std::this_thread::get_id() != owner);
        order.push_back(2);
    });
    CHECK(order == (std::vector<int>{1, 2}));
    CHECK_EQUAL(errors.size(), 1u);
    fixture.draw();
    CHECK_EQUAL(fixture.thread.renderedFrames(), 1u);
}

void testHooksSurroundTheThread() {
    std::vector<std::string> calls;
    int depth = 0;
    {
        RenderThread::Hooks hooks;
        hooks.begin = [&] { calls.push_back("begin"); };
        hooks.turn = [&](const std::function<void()> &work) {
            ++depth;
            work();
            --depth;
        };
        hooks.drawing = [&](vulkan::LayerRenderer &renderer) {
            calls.push_back(depth == 1 && renderer.submittedFrameCount() == 0 ? "drawing" : "misplaced");
        };
        hooks.rendered = [&](vulkan::LayerRenderer &renderer) {
            calls.push_back(depth == 1 && renderer.submittedFrameCount() == 1 ? "rendered" : "misplaced");
        };
        hooks.end = [&] { calls.push_back("end"); };
        Fixture fixture(std::move(hooks));
        fixture.draw();
    }
    CHECK(calls == (std::vector<std::string>{"begin", "drawing", "rendered", "end"}));
}

/// The graphics card's answer comes with no commit and no frame to wake the thread, and reaches the model on its own.
void testMeasuredBackdropsReachTheOwningThread() {
    Fixture fixture;
    fixture.scene.root->setFilters({});
    fixture.scene.root->setBackgroundColor({1, 1, 1, 1});
    auto backdrop = std::make_shared<BackdropLayer>();
    backdrop->setFrame({0, 0, 32, 32});
    backdrop->setTracksLuma(true);
    backdrop->setLumaUpdateRate(0);
    auto blur = std::make_shared<BlurFilter>();
    blur->setRadius(12);
    backdrop->setFilters({blur});
    std::atomic<bool> isPosted{false};
    std::thread::id measuredOn;
    backdrop->setLumaChangedHandler([&](double) { measuredOn = std::this_thread::get_id(); });
    fixture.thread.setNotificationHandler([&] { isPosted = true; });
    fixture.scene.root->addSublayer(backdrop);
    fixture.draw();
    CHECK(isPosted);
    CHECK(measuredOn == std::thread::id());
    fixture.thread.processNotifications();
    CHECK(measuredOn == std::this_thread::get_id());
}

/// As an application that is closed and opened: the thread goes away first, then its output and its device.
void testDevicesComeAndGoWithTheirThread() {
    for (int round = 0; round < 4; ++round) {
        const auto device = Device::create({});
        CHECK(device != nullptr);
        const auto output = std::make_shared<OffscreenOutput>(*device, 32, 32);
        Scene scene;
        RenderThread thread(device, [&](vulkan::LayerRenderer &renderer) { renderer.setOutput(output); });
        thread.setLayer(scene.root);
        thread.commitIfNeeded();
        if (round % 2 == 0) {
            thread.waitUntilIdle();
            CHECK_EQUAL(thread.renderedFrames(), 1u);
        }
    }
}

void testFactoriesWithoutFrozenInputAreNotUsed() {
    CHECK(registeredFactoriesAcceptFrozenInput());
    static std::atomic<int> created{0};
    registerFilterPassFactory({
        [](const Filter &filter) { return dynamic_cast<const UnfrozenFilter *>(&filter) != nullptr; },
        [](const Filter &) -> std::unique_ptr<FilterPass> {
            ++created;
            return nullptr;
        },
    });
    CHECK_FALSE(registeredFactoriesAcceptFrozenInput());
    const ScopedDiagnosticSink quiet([](const Diagnostic &) {});
    Fixture fixture;
    fixture.scene.shape->setFilters({std::make_shared<UnfrozenFilter>()});
    fixture.draw();
    CHECK_EQUAL(created.load(), 0);
    drawnSynchronously(fixture.scene.root);
    CHECK_GREATER(created.load(), 0);
}

} // namespace

int main() {
    return lightmorphtest::runTests({
        {"FramesMatchTheSynchronousRenderer", testFramesMatchTheSynchronousRenderer},
        {"AFrameShowsTheLastCommit", testAFrameShowsTheLastCommit},
        {"AFrameIsShownAtTheTimeOfItsCommit", testAFrameIsShownAtTheTimeOfItsCommit},
        {"ManyCommitsEndInTheSameFrame", testManyCommitsEndInTheSameFrame},
        {"ACommitDuringATaskIsDrawn", testACommitDuringATaskIsDrawn},
        {"ABusyWindowIsTriedAgain", testABusyWindowIsTriedAgain},
        {"SuspendedThreadAppliesCommitsWithoutDrawing", testSuspendedThreadAppliesCommitsWithoutDrawing},
        {"TheWindowCanGoAwayWhileItIsDrawn", testTheWindowCanGoAwayWhileItIsDrawn},
        {"AFrameIsLeftForTheWindowToGoAway", testAFrameIsLeftForTheWindowToGoAway},
        {"TasksKeepTheirOrderAndTheirFailures", testTasksKeepTheirOrderAndTheirFailures},
        {"HooksSurroundTheThread", testHooksSurroundTheThread},
        {"MeasuredBackdropsReachTheOwningThread", testMeasuredBackdropsReachTheOwningThread},
        {"DevicesComeAndGoWithTheirThread", testDevicesComeAndGoWithTheirThread},
        {"FactoriesWithoutFrozenInputAreNotUsed", testFactoriesWithoutFrozenInputAreNotUsed},
    });
}
