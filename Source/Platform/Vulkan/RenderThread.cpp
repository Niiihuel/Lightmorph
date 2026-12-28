//
//  Created by niihuel on 2026/12/28.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#include "Vulkan/RenderThread.h"
#include "Diagnostics/Diagnostics.h"
#include "Vulkan/Contents/ContentRegistry.h"
#include "Vulkan/Filters/FilterRegistry.h"
#include "Vulkan/FrozenInput.h"
#include "Vulkan/PipelinePreparation.h"

#include <algorithm>
#include <chrono>
#include <exception>
#include <future>
#include <iterator>
#include <optional>
#include <utility>

namespace lightmorph::vulkan {

namespace {

constexpr const char *kCategory = "RenderThread";

thread_local bool frozenInputRequired = false;
std::atomic<int> liveRenderThreads{0};

/// Runs `work`, whose failure must not end the thread.
template <typename Work>
void guarded(const char *what, Work &&work) {
    try {
        work();
    } catch (const std::exception &error) {
        LIGHTMORPH_REPORT_ERROR(kCategory, what, " failed: ", error.what());
    } catch (...) {
        LIGHTMORPH_REPORT_ERROR(kCategory, what, " failed");
    }
}

/// When to look again with nothing posted, for no one says when a fence signals. Never, once nothing is left.
std::optional<std::chrono::milliseconds> pollInterval(const LayerRenderer &renderer, bool owesFrame) {
    if (owesFrame || renderer.hasPendingWork()) {
        return std::chrono::milliseconds(4);
    }
    if (renderer.device().inFlightSubmissionCount() > 0) {
        // Only the memory of the last frame waits for it.
        return std::chrono::milliseconds(50);
    }
    return std::nullopt;
}

} // namespace

bool requiresFrozenInput() {
    return frozenInputRequired;
}

void checkFactoryRegistration(bool frozenInput, const char *registry) {
    if (frozenInput || liveRenderThreads.load() == 0) {
        return;
    }
    LIGHTMORPH_REPORT_MISUSE(
        kCategory,
        "a ",
        registry,
        " factory without frozen-input support was registered while a render thread exists; "
        "the objects it executes are not drawn there"
    );
    (void)registry;
}

bool registeredFactoriesAcceptFrozenInput() {
    return registeredFilterPassFactoriesAcceptFrozenInput() && registeredContentRasterizerFactoriesAcceptFrozenInput();
}

RenderThread::RenderThread(std::shared_ptr<Device> device, std::function<void(LayerRenderer &)> configure, Hooks hooks) {
    ++liveRenderThreads;
    // Commits for a render thread share no model object with it.
    builder_.setSharesModelObjects(false);
    thread_ = std::thread(run, state_, std::move(device), std::move(configure), std::move(hooks));
    std::unique_lock lock(state_->mutex);
    state_->condition.wait(lock, [this] { return state_->outputIdentity != nullptr; });
}

RenderThread::~RenderThread() {
    if (layer_) {
        layer_->removeRenderingObserver(this);
    }
    {
        std::lock_guard lock(state_->mutex);
        state_->stopping = true;
        state_->suspended = true;
        state_->notificationHandler = nullptr;
    }
    state_->condition.notify_all();
    thread_.join();
    --liveRenderThreads;
}

void RenderThread::setLayer(std::shared_ptr<Layer> layer) {
    if (layer_ == layer) {
        return;
    }
    if (layer_) {
        layer_->removeRenderingObserver(this);
    }
    layer_ = std::move(layer);
    builder_.reset();
    const auto request = [this] {
        if (std::exchange(needsCommit_, true)) {
            return;
        }
        if (const auto handler = commitRequested_) {
            handler();
        }
    };
    if (layer_) {
        layer_->addRenderingObserver(this, [request](Layer &, LayerChange) { request(); });
    }
    request();
}

uint64_t RenderThread::commitIfNeeded(const PresentationTime &presentationTime) {
    if (!needsCommit_) {
        return 0;
    }
    needsCommit_ = false;
    auto commit = builder_.build(layer_);
    const uint64_t version = commit->version;
    // An output belongs to the first renderer that draws it; the model is bound here, on the
    // thread that owns it.
    std::shared_ptr<void> identity;
    {
        std::lock_guard lock(state_->mutex);
        identity = state_->outputIdentity;
    }
    for (const auto &value : builder_.newOutputs()) {
        const auto output = value.lock();
        if (output && !output->bindRenderer(identity)) {
            commit->refusedOutputs.push_back(output->renderID());
        }
    }
    std::shared_ptr<const rendering::SceneCommit> unconsumed;
    {
        std::lock_guard lock(state_->mutex);
        unconsumed = std::move(state_->mailbox);
    }
    std::shared_ptr<const rendering::SceneCommit> posted = std::move(commit);
    if (unconsumed) {
        // Merged outside the lock: while the mailbox is empty the render thread has nothing to take.
        posted = std::make_shared<const rendering::SceneCommit>(rendering::mergedCommit(*unconsumed, *posted));
        ++mergedCommits_;
    }
    {
        std::lock_guard lock(state_->mutex);
        state_->mailbox = std::move(posted);
        state_->presentationTime = presentationTime;
    }
    state_->condition.notify_all();
    return version;
}

void RenderThread::perform(std::function<void(LayerRenderer &)> task) {
    {
        std::lock_guard lock(state_->mutex);
        state_->tasks.push_back(std::move(task));
    }
    state_->condition.notify_all();
}

void RenderThread::performAndWait(std::function<void(LayerRenderer &)> task) {
    std::promise<void> done;
    perform([&](LayerRenderer &renderer) {
        guarded("a task", [&] { task(renderer); });
        done.set_value();
    });
    done.get_future().wait();
}

void RenderThread::setSuspended(bool suspended) {
    {
        std::lock_guard lock(state_->mutex);
        if (state_->suspended.exchange(suspended) == suspended) {
            return;
        }
        state_->suspensionChanged = true;
    }
    state_->condition.notify_all();
}

void RenderThread::setNotificationHandler(std::function<void()> handler) {
    std::lock_guard lock(state_->mutex);
    state_->notificationHandler = std::move(handler);
}

void RenderThread::processNotifications() {
    std::vector<rendering::PreparationReport> reports;
    std::vector<std::function<void()>> lumaNotifications;
    {
        std::lock_guard lock(state_->mutex);
        reports.swap(state_->reports);
        lumaNotifications.swap(state_->lumaNotifications);
    }
    if (!reports.empty()) {
        builder_.applyPreparationReports(reports);
    }
    for (auto &notification : lumaNotifications) {
        notification();
    }
}

void RenderThread::waitUntilIdle() {
    std::unique_lock lock(state_->mutex);
    state_->condition.wait(lock, [this] { return state_->finished || (state_->idle && !state_->hasWork()); });
}

void RenderThread::run(
    std::shared_ptr<State> state,
    std::shared_ptr<Device> device,
    std::function<void(LayerRenderer &)> configure,
    Hooks hooks
) {
    if (hooks.begin) {
        hooks.begin();
    }
    const auto turn = [&hooks](const std::function<void()> &work) {
        if (hooks.turn) {
            hooks.turn(work);
        } else {
            work();
        }
    };
    frozenInputRequired = true;
    std::unique_ptr<LayerRenderer> renderer;
    turn([&] {
        renderer = std::make_unique<LayerRenderer>(std::move(device), ThreadingMode::RenderThread);
        if (configure) {
            guarded("the configuration", [&] { configure(*renderer); });
        }
    });
    {
        std::lock_guard lock(state->mutex);
        state->outputIdentity = renderer->outputIdentity();
    }
    state->condition.notify_all();

    // The last frame was drawn while something still changed, or found every image of the window taken.
    bool owesFrame = false;
    for (bool stopping = false; !stopping;) {
        std::vector<std::function<void(LayerRenderer &)>> tasks;
        bool suspended = false;
        bool resumed = false;
        bool hasCommit = false;
        {
            std::unique_lock lock(state->mutex);
            const auto interval = pollInterval(*renderer, owesFrame);
            state->idle = !interval;
            state->condition.notify_all();
            const auto hasWork = [&] { return state->hasWork(); };
            if (interval) {
                state->condition.wait_for(lock, *interval, hasWork);
            } else {
                state->condition.wait(lock, hasWork);
            }
            state->idle = false;
            tasks.swap(state->tasks);
            hasCommit = state->mailbox != nullptr;
            suspended = state->suspended;
            resumed = std::exchange(state->suspensionChanged, false) && !suspended;
            stopping = state->stopping;
        }
        std::function<void()> notify;
        turn([&] {
            for (const auto &task : tasks) {
                guarded("a task", [&] { task(*renderer); });
            }
            renderer->pollCompletedWork();
            if (resumed) {
                renderer->setNeedsRedraw();
            }
            const bool draws = !stopping && !suspended && (hasCommit || renderer->needsRedraw());
            // The window can keep the thread here for as long as the frames before are not shown. The commit is taken
            // after it, so that the frame shows the last one.
            const bool isBusy = draws && !renderer->waitForOutput();
            std::shared_ptr<const rendering::SceneCommit> commit;
            PresentationTime presentationTime;
            // One that was posted since this turn began gets the next, which draws it.
            if (hasCommit || draws) {
                std::lock_guard lock(state->mutex);
                commit = std::move(state->mailbox);
                presentationTime = state->presentationTime;
            }
            if (commit) {
                if (renderer->output()) {
                    renderer->output()->setPresentationTime(presentationTime);
                }
                guarded("a commit", [&] { renderer->applyCommit(*commit); });
                state->appliedVersion.store(commit->version);
            }
            bool rendered = false;
            if (draws && !isBusy) {
                if (hooks.drawing && renderer->needsRedraw()) {
                    hooks.drawing(*renderer);
                }
                guarded("a frame", [&] {
                    const PipelineInterruption interruption(state->suspended);
                    rendered = renderer->renderIfNeeded();
                });
                if (rendered) {
                    ++state->renderedFrames;
                    if (hooks.rendered) {
                        hooks.rendered(*renderer);
                    }
                }
            }
            // One that failed waits for the next commit or task, instead of failing without end.
            owesFrame = isBusy || (rendered && renderer->needsRedraw());
            auto reports = renderer->takePreparationReports();
            auto lumaNotifications = renderer->takeCompletedLumaNotifications();
            if (reports.empty() && lumaNotifications.empty()) {
                return;
            }
            std::lock_guard lock(state->mutex);
            state->reports.insert(state->reports.end(), reports.begin(), reports.end());
            std::move(lumaNotifications.begin(), lumaNotifications.end(), std::back_inserter(state->lumaNotifications));
            notify = state->notificationHandler;
        });
        if (notify) {
            notify();
        }
    }
    turn([&] { renderer.reset(); });
    if (hooks.end) {
        hooks.end();
    }
    {
        std::lock_guard lock(state->mutex);
        state->finished = true;
    }
    state->condition.notify_all();
}

} // namespace lightmorph::vulkan
