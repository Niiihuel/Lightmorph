//
//  Created by niihuel on 2026/12/26.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

// Draws a Wayland surface when its compositor asks for a frame. Only this header needs wayland-client.

#pragma once
#include <wayland-client.h>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <poll.h>

namespace lightmorph::wayland {

/// Paces the frames of a surface with its frame callbacks, so that presenting them never waits
/// (`vulkan::WindowOutput::setPacedByHost`). A compositor sends none to a surface that is not visible, and
/// a driver that waits for one by itself waits without end.
///
/// For each frame: `isReady` or `wait`, then `beginFrame`, then the renderer, and `reset` when it presented
/// nothing. The pacer goes away before its surface and its display.
class FramePacer {
public:
    using Clock = std::chrono::steady_clock;

    /// After so long without an answer a frame is due anyway: what a surface was given while it was
    /// unmapped is never answered.
    static constexpr std::chrono::milliseconds kSilence{1000};

    FramePacer(wl_display *display, wl_surface *surface) :
        display_(display),
        queue_(wl_display_create_queue(display)),
        surface_(static_cast<wl_surface *>(wl_proxy_create_wrapper(surface))) {
        wl_proxy_set_queue(reinterpret_cast<wl_proxy *>(surface_), queue_);
    }
    ~FramePacer() {
        reset();
        wl_proxy_wrapper_destroy(surface_);
        wl_event_queue_destroy(queue_);
    }
    FramePacer(const FramePacer &) = delete;
    FramePacer &operator=(const FramePacer &) = delete;

    /// Where its answers arrive: they are taken while it waits.
    wl_event_queue *queue() const { return queue_; }

    /// Whether a frame is due, without waiting.
    bool isReady() { return wait(std::chrono::milliseconds::zero()); }

    /// Waits up to `timeout` until a frame is due; returns whether it is.
    bool wait(std::chrono::milliseconds timeout) {
        const Clock::time_point end = std::min(Clock::now() + timeout, begun_ + kSilence);
        while (pending_) {
            const auto left = std::chrono::ceil<std::chrono::milliseconds>(end - Clock::now()).count();
            // Without a connection, which is for the host to see, nothing will answer.
            if (!readEvents(static_cast<int>(std::max<decltype(left)>(left, 0))) ||
                Clock::now() >= begun_ + kSilence) {
                reset();
            } else if (Clock::now() >= end) {
                break;
            }
        }
        return !pending_;
    }

    /// Asks to be told when the frame after the next presentation is due.
    void beginFrame() {
        reset();
        begun_ = Clock::now();
        ask(pending_, surface_);
    }

    /// The frame that began is also due when it is for `surface`, one of `queue` that is over the pacer's: a
    /// compositor sends nothing to the one of them that is not seen. Before `surface` is committed.
    void follow(wl_surface *surface) {
        if (pending_ && !pendingOver_) {
            ask(pendingOver_, surface);
        }
    }

    /// Forgets the last frame: one that was not presented, or a surface that is mapped again.
    void reset() {
        for (wl_callback **pending : {&pending_, &pendingOver_}) {
            if (*pending) {
                wl_callback_destroy(*pending);
                *pending = nullptr;
            }
        }
    }

private:
    void ask(wl_callback *&pending, wl_surface *surface) {
        static constexpr wl_callback_listener kListener{[](void *data, wl_callback *, uint32_t) {
            static_cast<FramePacer *>(data)->reset();
        }};
        pending = wl_surface_frame(surface);
        wl_callback_add_listener(pending, &kListener, this);
    }

    /// Dispatches what has arrived for the pacer, after waiting for it up to `timeout` milliseconds.
    bool readEvents(int timeout) {
        if (wl_display_prepare_read_queue(display_, queue_) != 0) {
            return wl_display_dispatch_queue_pending(display_, queue_) >= 0;
        }
        wl_display_flush(display_);
        pollfd connection{wl_display_get_fd(display_), POLLIN, 0};
        const int count = poll(&connection, 1, timeout);
        if (count <= 0) {
            wl_display_cancel_read(display_);
            return count == 0 || errno == EINTR;
        }
        return wl_display_read_events(display_) == 0 && wl_display_dispatch_queue_pending(display_, queue_) >= 0;
    }

    wl_display *display_;
    wl_event_queue *queue_;
    /// The host's surface, whose callbacks go to the pacer's queue.
    wl_surface *surface_;
    wl_callback *pending_ = nullptr;
    wl_callback *pendingOver_ = nullptr;
    Clock::time_point begun_;
};

} // namespace lightmorph::wayland
