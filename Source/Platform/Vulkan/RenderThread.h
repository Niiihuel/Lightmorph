//
//  Created by niihuel on 2026/12/28.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#pragma once

#include "Rendering/SceneCommit.h"
#include "Vulkan/LayerRenderer.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace lightmorph::vulkan {

/// Renders on a thread of its own from the commits the owning thread posts, as `metal::RenderThread`. The owning
/// thread keeps the model, lays it out and builds commits. The render thread alone owns the renderer with all that it
/// holds, its output and, while it lives, the device: only what never changes of them, such as the device's
/// capabilities, may be read elsewhere. Every method runs on the owning thread; the tasks given to `perform` run on
/// the render thread.
class RenderThread {
public:
    /// What the platform needs around the thread's work, all on the render thread. Each may be empty.
    struct Hooks {
        /// Before anything else: the thread's name and priority.
        std::function<void()> begin;
        /// Runs each turn of the thread, by calling what it is given.
        std::function<void(const std::function<void()> &)> turn;
        /// Before each frame that has something to draw, which can still fail.
        std::function<void(LayerRenderer &)> drawing;
        /// After each frame drawn.
        std::function<void(LayerRenderer &)> rendered;
        /// Last of all, with the renderer gone.
        std::function<void()> end;
    };

    /// Starts the thread, which creates a `ThreadingMode::RenderThread` renderer on `device` and
    /// runs `configure` with it before any frame: set the output and the metrics handler there.
    /// Returns once the renderer exists.
    RenderThread(std::shared_ptr<Device> device, std::function<void(LayerRenderer &)> configure, Hooks hooks = {});
    /// Suspends the render thread, and waits for it to finish the frame it is encoding and those the graphics card
    /// draws, and to destroy the renderer.
    ~RenderThread();
    RenderThread(const RenderThread &) = delete;
    RenderThread &operator=(const RenderThread &) = delete;

    /// The model root whose tree the commits carry. A new root commits the whole model.
    void setLayer(std::shared_ptr<Layer> layer);
    const std::shared_ptr<Layer> &layer() const { return layer_; }
    /// Whether the model reported a change since the last commit.
    bool needsCommit() const { return needsCommit_; }
    /// Invoked on the owning thread by the first model change after a commit, so the host
    /// schedules the update that commits it.
    void setCommitRequestHandler(std::function<void()> handler) { commitRequested_ = std::move(handler); }
    /// Builds the commit that brings the render tree up to the model and posts it, merged into
    /// any commit the render thread has not taken yet. Never waits for the render thread. Returns
    /// the version of the commit it built, or zero when the model had not changed; a merged commit
    /// carries the version of the newer one. `presentationTime` is for the frame that shows it
    /// (`RenderOutput::setPresentationTime`).
    uint64_t commitIfNeeded(const PresentationTime &presentationTime = {});
    /// Runs `task` with the renderer on the render thread, before its next frame and after the
    /// tasks posted earlier.
    void perform(std::function<void(LayerRenderer &)> task);
    /// `perform`, and waits until the task is done: for a window that is about to go away.
    void performAndWait(std::function<void(LayerRenderer &)> task);
    /// While suspended the render thread applies commits, runs tasks and completes frames but
    /// encodes none: a host without a window, or that is hidden. It draws a frame when suspension ends. The frame being
    /// drawn is left at the next pipeline that has to be compiled for it, which on a first launch can be many.
    void setSuspended(bool suspended);
    /// Invoked on the render thread after it posted something for `processNotifications`; the
    /// host hops to the owning thread and calls it.
    void setNotificationHandler(std::function<void()> handler);
    /// Delivers what the render thread posted to the model: the preparation states it found and the backdrops'
    /// measured colors.
    void processNotifications();

    /// Blocks until the render thread has taken every posted commit and task, drawn what it
    /// could and completed its frames in flight. Tests only.
    void waitUntilIdle();
    /// The version of the last commit the render thread applied. Any thread.
    uint64_t appliedCommitVersion() const { return state_->appliedVersion.load(); }
    /// Frames the render thread drew. Any thread.
    uint64_t renderedFrames() const { return state_->renderedFrames.load(); }
    /// Commits merged into one the render thread had not taken yet.
    uint64_t mergedCommits() const { return mergedCommits_; }

private:
    struct State {
        std::mutex mutex;
        std::condition_variable condition;
        std::shared_ptr<const rendering::SceneCommit> mailbox;
        /// Of the commit in the mailbox.
        PresentationTime presentationTime;
        std::vector<std::function<void(LayerRenderer &)>> tasks;
        std::vector<rendering::PreparationReport> reports;
        std::vector<std::function<void()>> lumaNotifications;
        std::function<void()> notificationHandler;
        std::shared_ptr<void> outputIdentity;
        bool stopping = false;
        bool finished = false;
        /// The thread has nothing left to do: neither a frame it owes nor one the graphics card is drawing.
        bool idle = false;
        /// Written with the mutex, and read without it by a frame that lacks a pipeline.
        std::atomic<bool> suspended{false};
        /// Suspension began or ended, which the thread has not seen yet. A window that comes back shows nothing.
        bool suspensionChanged = false;
        std::atomic<uint64_t> appliedVersion{0};
        std::atomic<uint64_t> renderedFrames{0};

        bool hasWork() const { return stopping || suspensionChanged || mailbox || !tasks.empty(); }
    };

    static void run(
        std::shared_ptr<State> state,
        std::shared_ptr<Device> device,
        std::function<void(LayerRenderer &)> configure,
        Hooks hooks
    );

    std::shared_ptr<State> state_ = std::make_shared<State>();
    std::thread thread_;
    std::shared_ptr<Layer> layer_;
    rendering::SceneCommitBuilder builder_;
    bool needsCommit_ = false;
    std::function<void()> commitRequested_;
    uint64_t mergedCommits_ = 0;
};

} // namespace lightmorph::vulkan
