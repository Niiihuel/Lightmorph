//
//  Created by ktiays on 2026/9/7.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Path/PathCache.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string_view>
#include <tuple>
#include <unordered_map>

namespace lightmorph::path {
namespace {

auto requestKey(const TopologyRequest &r) {
    return std::make_tuple(r.fill, r.fillRule, r.stroke, r.strokeStyle.width, r.strokeStyle.join,
                          r.strokeStyle.cap, r.strokeStyle.miterLimit, r.unionSet, r.separateSets);
}

auto policyKey(const PreparationPolicy &p) {
    return std::make_tuple(p.fillSagitta, p.fillMaxTurning, p.strokeSagitta, p.maxRefinements);
}

template <typename T>
std::string_view bytes(const std::vector<T> &values) {
    return {reinterpret_cast<const char *>(values.data()), values.size() * sizeof(T)};
}

/// The topologies some layer holds, by the geometry they come from: the rows of a list repeat their icons, and
/// each has a path of its own.
class SharedTopologies {
public:
    std::shared_ptr<const PathTopology> get(
        const Data &path, double scale, const TopologyRequest &request, const PreparationPolicy &policy
    ) {
        const size_t key = std::hash<std::string_view>{}(bytes(path.points)) ^ std::hash<double>{}(scale);
        {
            std::lock_guard<std::mutex> guard(mutex_);
            const auto [begin, end] = entries_.equal_range(key);
            for (auto it = begin; it != end; ++it) {
                const Entry &entry = it->second;
                // Bit for bit, so a path with a NaN coordinate equals itself.
                if (entry.scale == scale && entry.path.verbs == path.verbs && bytes(entry.path.points) == bytes(path.points) &&
                    requestKey(entry.request) == requestKey(request) && policyKey(entry.policy) == policyKey(policy)) {
                    if (auto topology = entry.topology.lock()) {
                        return topology;
                    }
                }
            }
        }
        std::shared_ptr<const PathTopology> topology = prepareTopology(path, scale, request, policy);
        std::lock_guard<std::mutex> guard(mutex_);
        if (entries_.size() >= sweepSize_) {
            std::erase_if(entries_, [](const auto &entry) { return entry.second.topology.expired(); });
            sweepSize_ = std::max(kFirstSweep, entries_.size() * 2);
        }
        entries_.emplace(key, Entry{path, scale, request, policy, topology});
        return topology;
    }

private:
    struct Entry {
        Data path;
        double scale;
        TopologyRequest request;
        PreparationPolicy policy;
        std::weak_ptr<const PathTopology> topology;
    };
    static constexpr size_t kFirstSweep = 64;
    std::mutex mutex_;
    std::unordered_multimap<size_t, Entry> entries_;
    size_t sweepSize_ = kFirstSweep;
};

SharedTopologies &sharedTopologies() {
    static SharedTopologies shared;
    return shared;
}

} // namespace

std::shared_ptr<const PathTopology> PathTopologyCache::get(
    const Data &path,
    uint64_t snapshot,
    uint64_t revision,
    double scale,
    const TopologyRequest &request,
    const PreparationPolicy &policy
) {
    if (!std::isfinite(scale) || !std::isfinite(request.strokeStyle.width) ||
        !std::isfinite(request.strokeStyle.miterLimit) || !std::isfinite(policy.fillSagitta) ||
        !std::isfinite(policy.strokeSagitta) || !std::isfinite(policy.fillMaxTurning)) {
        auto failure = std::make_shared<PathTopology>();
        failure->diagnostic = "path preparation key contains a non-finite value";
        return failure;
    }
    std::lock_guard<std::mutex> guard(mutex_);
    for (auto it = entries_.begin(); it != entries_.end(); ++it) {
        if (it->snapshot == snapshot && it->revision == revision && it->scale == scale &&
            requestKey(it->request) == requestKey(request) && policyKey(it->policy) == policyKey(policy)) {
            auto topology = it->topology;
            entries_.splice(entries_.begin(), entries_, it);
            return topology;
        }
    }
    auto topology = sharedTopologies().get(path, scale, request, policy);
    ++preparationCount_;
    entries_.push_front({ snapshot, revision, scale, request, policy, topology });
    if (entries_.size() > 2) {
        entries_.pop_back();
    }
    return topology;
}

void PathTopologyCache::clear() {
    std::lock_guard<std::mutex> guard(mutex_);
    entries_.clear();
}

size_t PathTopologyCache::preparationCount() const {
    std::lock_guard<std::mutex> guard(mutex_);
    return preparationCount_;
}

size_t PathTopologyCache::entryCount() const {
    std::lock_guard<std::mutex> guard(mutex_);
    return entries_.size();
}

} // namespace lightmorph::path
