//
//  Created by niihuel on 2026/12/31.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#pragma once

#include <cstddef>
#include <memory>
#include <new>
#include <utility>
#include <vector>

namespace lightmorph::rendering {

/// The memory of objects of one size that a thread let go of, for the next ones: a frame makes a context and an
/// entry for each layer that it draws, and drops them all at its end.
template <size_t Size>
class RecycledBlocks {
public:
    static void *take() {
        if (isGone || blocks().free.empty()) {
            return ::operator new(Size);
        }
        auto &free = blocks().free;
        void *block = free.back();
        free.pop_back();
        return block;
    }

    static void give(void *block) noexcept {
        // More than a frame of a large window draws would only be held for nothing.
        constexpr size_t most = 1024;
        if (!isGone) {
            auto &free = blocks().free;
            if (free.capacity() == 0) {
                try {
                    free.reserve(most);
                } catch (const std::bad_alloc &) {
                }
            }
            if (free.size() < free.capacity()) {
                free.push_back(block);
                return;
            }
        }
        ::operator delete(block);
    }

private:
    struct Blocks {
        std::vector<void *> free;
        ~Blocks() {
            isGone = true;
            for (void *block : free) {
                ::operator delete(block);
            }
        }
    };
    static Blocks &blocks() {
        static thread_local Blocks blocks;
        return blocks;
    }
    /// The thread is ending: what it still lets go of is freed.
    static inline thread_local bool isGone = false;
};

template <class T>
struct RecyclingAllocator {
    using value_type = T;
    static_assert(alignof(T) <= __STDCPP_DEFAULT_NEW_ALIGNMENT__);

    RecyclingAllocator() = default;
    template <class U>
    RecyclingAllocator(const RecyclingAllocator<U> &) noexcept {}

    T *allocate(size_t count) {
        return static_cast<T *>(count == 1 ? RecycledBlocks<sizeof(T)>::take() : ::operator new(count * sizeof(T)));
    }
    void deallocate(T *memory, size_t count) noexcept {
        if (count == 1) {
            RecycledBlocks<sizeof(T)>::give(memory);
        } else {
            ::operator delete(memory);
        }
    }
    template <class U>
    bool operator==(const RecyclingAllocator<U> &) const noexcept {
        return true;
    }
};

/// `std::make_shared` in memory that the thread used before. Any thread may drop it.
template <class T, class... Arguments>
std::shared_ptr<T> makeRecycled(Arguments &&...arguments) {
    return std::allocate_shared<T>(RecyclingAllocator<T>(), std::forward<Arguments>(arguments)...);
}

} // namespace lightmorph::rendering
