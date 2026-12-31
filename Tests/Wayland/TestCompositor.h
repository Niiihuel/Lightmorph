//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <sys/types.h>

struct wl_display;
struct wl_surface;

namespace lightmorphtest {

/// A compositor inside the process, on a thread of its own, that keeps what a client would see on the display: a window
/// and the surface over it, which changes with the window.
class TestCompositor {
public:
    static constexpr uint32_t kFormat = 0x3231564e; // NV12
    static constexpr uint64_t kModifier = 0x200000000000123;

    struct Options {
        bool knowsColors = true;
        bool takesBuffers = true;
        /// The GPU it says it draws with; 0 for none.
        dev_t device = 0;
    };
    struct Video {
        uint64_t memory = 0;
        std::array<int, 2> size{};
        std::array<int, 4> place{};
        std::array<double, 4> source{};
        std::array<uint32_t, 3> colors{};
    };

    explicit TestCompositor(Options options);
    TestCompositor() : TestCompositor(Options()) {}
    ~TestCompositor();

    wl_display *client() const;
    wl_surface *window() const;

    /// Waits until the compositor has read all that the client sent, and the client what it answered.
    void settle();
    /// What is over the window since its last commit.
    std::optional<Video> video();
    int windowCommits();
    /// How many buffers the client asked for, and how many there are.
    int requestedBuffers();
    int buffers();
    /// Says that the next frame is due, only to the surface over the window or only to the window.
    void answerFrames(bool over);

    struct State;

private:
    std::unique_ptr<State> state_;
};

} // namespace lightmorphtest
