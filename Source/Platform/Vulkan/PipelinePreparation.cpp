//
//  Created by niihuel on 2026/12/28.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#include "Vulkan/PipelinePreparation.h"
#include "Diagnostics/Diagnostics.h"

#include <algorithm>
#include <chrono>
#include <iterator>

#if defined(__linux__)
#include <sys/resource.h>
#elif defined(_WIN32)
#include <windows.h>
#endif

namespace lightmorph::vulkan {

namespace {

thread_local PipelineInterruption *currentInterruption = nullptr;
/// This thread makes pipelines ahead: one that another is making is not its business.
thread_local bool makesAhead = false;

/// Lets the threads that draw and lay out go before this one, for good.
void yieldToOthers() {
    #if defined(__linux__)
    // Linux applies it to the calling thread alone. It is Android's `THREAD_PRIORITY_BACKGROUND`.
    (void)setpriority(PRIO_PROCESS, 0, 10);
    #elif defined(_WIN32)
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    #endif
}

} // namespace

PipelineInterruption::PipelineInterruption(const std::atomic<bool> &requested) : requested_(requested) {
    currentInterruption = this;
}

PipelineInterruption::~PipelineInterruption() {
    currentInterruption = nullptr;
    setSilencesDiagnosticsOfThread(false);
}

bool PipelineInterruption::leftOneOut() {
    return currentInterruption && currentInterruption->leftOneOut_;
}

bool PipelineTable::mayMake(std::unique_lock<std::mutex> &lock, const Entry &entry) {
    while (entry.pipeline == VK_NULL_HANDLE) {
        if (currentInterruption && currentInterruption->requested_) {
            currentInterruption->leftOneOut_ = true;
            setSilencesDiagnosticsOfThread(true);
            return false;
        }
        if (!entry.isBeingMade) {
            return true;
        }
        if (makesAhead) {
            return false;
        }
        // Nobody tells of an interruption here.
        made_.wait_for(lock, std::chrono::milliseconds(5));
    }
    return false;
}

void PipelineTable::clear() {
    for (const auto &[key, entry] : entries_) {
        if (entry.pipeline != VK_NULL_HANDLE) {
            vkDestroyPipeline(device_, entry.pipeline, nullptr);
        }
    }
    entries_.clear();
}

PipelinePreparation::PipelinePreparation(PipelineJobs jobs, std::function<void()> store)
    : jobs_(std::move(jobs.first)), store_(std::move(store)) {
    jobs_.push_back(store_);
    firstCount_ = jobs_.size();
    std::move(jobs.rest.begin(), jobs.rest.end(), std::back_inserter(jobs_));
    remaining_ = jobs_.size();
    // The threads that lay out and draw the first frame keep theirs.
    const size_t count = std::clamp<size_t>(std::thread::hardware_concurrency() / 2, 1, 4);
    for (size_t index = 0; index < count; ++index) {
        threads_.emplace_back([this] { run(); });
    }
}

PipelinePreparation::~PipelinePreparation() {
    stopping_ = true;
    makeRest();
    for (std::thread &thread : threads_) {
        thread.join();
    }
}

void PipelinePreparation::makeRest() {
    if (!makesRest_.exchange(true)) {
        makesRest_.notify_all();
    }
}

// shortcut: it goes on with the first ones while a window goes away. Android's emulator takes one call to Vulkan at a
// time, and there that has held up the window for 1.4 s; stop meanwhile if a telephone does the same.
void PipelinePreparation::run() {
    makesAhead = true;
    bool yields = false;
    while (!stopping_) {
        const size_t index = next_++;
        if (index >= jobs_.size()) {
            return;
        }
        if (index >= firstCount_ && !std::exchange(yields, true)) {
            makesRest_.wait(false);
            if (stopping_) {
                return;
            }
            yieldToOthers();
        }
        jobs_[index]();
        if (--remaining_ == 0) {
            store_();
        }
    }
}

} // namespace lightmorph::vulkan
