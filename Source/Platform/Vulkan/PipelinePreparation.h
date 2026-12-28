//
//  Created by niihuel on 2026/12/28.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#pragma once

#include <vulkan/vulkan.h>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace lightmorph::vulkan {

/// Pipelines by key. Any thread may ask for one: the first makes it, and another that needs the same one meanwhile
/// waits for that one alone.
class PipelineTable {
public:
    explicit PipelineTable(VkDevice device) : device_(device) {}
    ~PipelineTable() { clear(); }
    PipelineTable(const PipelineTable &) = delete;
    PipelineTable &operator=(const PipelineTable &) = delete;

    /// The pipeline of `key`, made by `make` when there is none. One that could not be made is tried again next time.
    template <typename Make>
    VkPipeline find(uint64_t key, Make &&make) {
        std::unique_lock lock(mutex_);
        // It stays where it is while others are added.
        Entry &entry = entries_[key];
        if (!mayMake(lock, entry)) {
            return entry.pipeline;
        }
        entry.isBeingMade = true;
        lock.unlock();
        const VkPipeline pipeline = make();
        lock.lock();
        entry.pipeline = pipeline;
        entry.isBeingMade = false;
        lock.unlock();
        made_.notify_all();
        return pipeline;
    }

    /// Destroys them all, once no other thread asks for any.
    void clear();

private:
    struct Entry {
        VkPipeline pipeline = VK_NULL_HANDLE;
        bool isBeingMade = false;
    };

    /// Waits for another thread to make `entry`. Whether it is still to be made, and by this one.
    bool mayMake(std::unique_lock<std::mutex> &lock, const Entry &entry);

    VkDevice device_;
    std::mutex mutex_;
    std::condition_variable made_;
    std::unordered_map<uint64_t, Entry> entries_;
};

/// While it lives, this thread neither makes a pipeline nor waits for one once `requested` is true: a frame for a
/// window that is going away stops at the next one that it lacks, and what fails after it is not reported.
class PipelineInterruption {
public:
    explicit PipelineInterruption(const std::atomic<bool> &requested);
    ~PipelineInterruption();
    PipelineInterruption(const PipelineInterruption &) = delete;
    PipelineInterruption &operator=(const PipelineInterruption &) = delete;

    /// Whether this thread went without a pipeline: what it recorded lacks something, and must not be shown.
    static bool leftOneOut();

private:
    friend class PipelineTable;

    const std::atomic<bool> &requested_;
    bool leftOneOut_ = false;
};

/// The pipelines to make before a frame asks for them, each by a job of its own.
struct PipelineJobs {
    using Job = std::function<void()>;

    /// `isFirst` for what the first frame of most applications draws with.
    void add(bool isFirst, Job job) { (isFirst ? first : rest).push_back(std::move(job)); }

    std::vector<Job> first;
    std::vector<Job> rest;
};

/// Makes pipelines on threads of its own: `first`, and the rest once `makeRest` says so. No frame waits for one that
/// it does not use: it makes those that it lacks, or waits for the one that is being made (`PipelineTable`).
class PipelinePreparation {
public:
    /// `store` keeps on disk what has been made: after `first`, for an application that is closed soon, and at the end.
    PipelinePreparation(PipelineJobs jobs, std::function<void()> store);
    /// Waits only for the pipelines that are being made, one for each thread, and leaves the others.
    ~PipelinePreparation();
    PipelinePreparation(const PipelinePreparation &) = delete;
    PipelinePreparation &operator=(const PipelinePreparation &) = delete;

    /// Goes on with the rest, once the first frame is drawn. Where pipelines compile one at a time, whatever the
    /// threads, as in Android's emulator, each one of the rest would hold up one that the frame lacks.
    void makeRest();

private:
    void run();

    std::vector<PipelineJobs::Job> jobs_;
    /// Those of `jobs_` that go before the rest, with what stores them.
    size_t firstCount_;
    std::function<void()> store_;
    std::atomic<size_t> next_{0};
    std::atomic<size_t> remaining_;
    std::atomic<bool> makesRest_{false};
    std::atomic<bool> stopping_{false};
    std::vector<std::thread> threads_;
};

} // namespace lightmorph::vulkan
