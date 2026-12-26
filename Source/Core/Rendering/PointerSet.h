//
//  Created by niihuel on 2026/12/26.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace lightmorph::rendering {

/// A set of objects by address, for one that is emptied and filled again in every frame: it keeps its storage,
/// where a `std::unordered_set` allocates each element. It does not keep its objects alive.
class PointerSet {
public:
    /// Whether `object`, which is not null, was not in the set.
    bool insert(const void *object) {
        if ((count_ + 1) * 2 > slots_.size()) {
            std::vector<const void *> smaller(std::max<size_t>(64, slots_.size() * 2), nullptr);
            smaller.swap(slots_);
            for (const void *held : smaller) {
                if (held) {
                    slots_[find(held)] = held;
                }
            }
        }
        const size_t slot = find(object);
        if (slots_[slot]) {
            return false;
        }
        slots_[slot] = object;
        ++count_;
        return true;
    }

    bool contains(const void *object) const { return count_ > 0 && object && slots_[find(object)]; }

    void clear() {
        if (count_ * 16 < slots_.size() && slots_.size() > 64) {
            slots_ = {}; // One crowded frame does not make every later one clear its slots.
        } else if (count_ > 0) {
            std::fill(slots_.begin(), slots_.end(), nullptr);
        }
        count_ = 0;
    }

private:
    /// The slot that holds `object`, or the free one it would take. At most half of the slots are taken.
    size_t find(const void *object) const {
        const size_t mask = slots_.size() - 1;
        const uint64_t hash = uint64_t(reinterpret_cast<uintptr_t>(object)) * 0x9e3779b97f4a7c15ull;
        size_t slot = size_t(hash >> 32) & mask;
        while (slots_[slot] && slots_[slot] != object) {
            slot = (slot + 1) & mask;
        }
        return slot;
    }

    std::vector<const void *> slots_;
    size_t count_ = 0;
};

} // namespace lightmorph::rendering
