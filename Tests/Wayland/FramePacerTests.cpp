//
//  Created by niihuel on 2026/12/26.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

// The pacer against a compositor inside the process, which answers a frame only when it is told to.

#include "Support/TestSupport.h"
#include "Wayland/FramePacer.h"
#include <wayland-server.h>
#include <sys/socket.h>
#include <thread>
#include <vector>

using namespace lightmorphtest;
using lightmorph::wayland::FramePacer;
using namespace std::chrono_literals;

namespace {

// The protocol's headers for the client and for the server do not go in one file.
struct SurfaceRequests {
    void (*destroy)(wl_client *, wl_resource *);
    void (*attach)(wl_client *, wl_resource *, wl_resource *, int32_t, int32_t);
    void (*damage)(wl_client *, wl_resource *, int32_t, int32_t, int32_t, int32_t);
    void (*frame)(wl_client *, wl_resource *, uint32_t);
    void (*setOpaqueRegion)(wl_client *, wl_resource *, wl_resource *);
    void (*setInputRegion)(wl_client *, wl_resource *, wl_resource *);
    void (*commit)(wl_client *, wl_resource *);
};

struct Compositor {
    wl_display *server = wl_display_create();
    wl_display *client = nullptr;
    wl_client *connection = nullptr;
    wl_surface *surface = nullptr;
    std::vector<wl_resource *> frames;

    Compositor() {
        int sockets[2];
        require(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets) == 0, "no sockets");
        connection = wl_client_create(server, sockets[0]);
        client = wl_display_connect_to_fd(sockets[1]);
        wl_global_create(server, &wl_compositor_interface, 1, this, [](wl_client *to, void *data, uint32_t version, uint32_t id) {
            static constexpr void (*kRequests[])(wl_client *, wl_resource *, uint32_t){
                [](wl_client *of, wl_resource *compositor, uint32_t surface) {
                    static constexpr SurfaceRequests kSurface{
                        .frame = [](wl_client *of, wl_resource *surface, uint32_t id) {
                            static_cast<Compositor *>(wl_resource_get_user_data(surface))
                                ->frames.push_back(wl_resource_create(of, &wl_callback_interface, 1, id));
                        },
                        .commit = [](wl_client *, wl_resource *) {},
                    };
                    wl_resource_set_implementation(wl_resource_create(of, &wl_surface_interface, 1, surface),
                        &kSurface, wl_resource_get_user_data(compositor), nullptr);
                },
                nullptr,
            };
            wl_resource_set_implementation(wl_resource_create(to, &wl_compositor_interface, version, id), kRequests, data, nullptr);
        });
        wl_registry *registry = wl_display_get_registry(client);
        static constexpr wl_registry_listener kListener{
            [](void *data, wl_registry *registry, uint32_t name, const char *, uint32_t) {
                auto *compositor = static_cast<wl_compositor *>(wl_registry_bind(registry, name, &wl_compositor_interface, 1));
                static_cast<Compositor *>(data)->surface = wl_compositor_create_surface(compositor);
                wl_compositor_destroy(compositor);
            },
            [](void *, wl_registry *, uint32_t) {},
        };
        wl_registry_add_listener(registry, &kListener, this);
        serve();
        wl_display_dispatch(client);
        serve();
        wl_registry_destroy(registry);
        require(surface != nullptr, "no surface");
    }
    ~Compositor() {
        wl_surface_destroy(surface);
        wl_display_disconnect(client);
        wl_display_destroy_clients(server);
        wl_display_destroy(server);
    }

    /// Takes what the client asked for, and sends it what there is for it.
    void serve() {
        wl_display_flush(client);
        wl_event_loop_dispatch(wl_display_get_event_loop(server), 0);
        wl_display_flush_clients(server);
    }

    void answerFrames() {
        serve();
        for (wl_resource *frame : frames) {
            wl_resource_post_event(frame, 0, 0u);
            wl_resource_destroy(frame);
        }
        frames.clear();
        serve();
    }
};

double milliseconds(FramePacer::Clock::time_point since) {
    return std::chrono::duration<double, std::milli>(FramePacer::Clock::now() - since).count();
}

void testAFrameIsDueWhenTheCompositorSaysSo() {
    Compositor compositor;
    FramePacer pacer(compositor.client, compositor.surface);
    CHECK(pacer.isReady());
    for (int frame = 0; frame < 3; ++frame) {
        pacer.beginFrame();
        CHECK(!pacer.isReady());
        compositor.answerFrames();
        CHECK(pacer.isReady());
    }
}

void testAHiddenSurfaceDoesNotHoldTheHost() {
    Compositor compositor;
    FramePacer pacer(compositor.client, compositor.surface);
    pacer.beginFrame();
    const auto start = FramePacer::Clock::now();
    CHECK(!pacer.wait(20ms));
    CHECK(milliseconds(start) >= 19 && milliseconds(start) < 500);
    // An answer that never comes is given up.
    CHECK(pacer.wait(10s));
    CHECK(milliseconds(start) >= 999 && milliseconds(start) < 5000);
}

void testAFrameThatIsNotPresentedIsForgotten() {
    Compositor compositor;
    FramePacer pacer(compositor.client, compositor.surface);
    pacer.beginFrame();
    pacer.reset();
    CHECK(pacer.isReady());
    // The answer to the forgotten one is not taken for the next one's.
    pacer.beginFrame();
    compositor.serve();
    require(compositor.frames.size() == 2, "two frames were asked for");
    wl_resource_post_event(compositor.frames.front(), 0, 0u);
    wl_resource_destroy(compositor.frames.front());
    compositor.frames.erase(compositor.frames.begin());
    compositor.serve();
    CHECK(!pacer.isReady());
    compositor.answerFrames();
    CHECK(pacer.isReady());
}

/// The thread that dispatches the display hears that a frame is due, while another one draws and forgets frames.
void testAnotherThreadHearsThatAFrameIsDue() {
    Compositor compositor;
    std::vector<uint64_t> due;
    std::thread::id heardOn;
    FramePacer pacer(compositor.client, compositor.surface, [&](uint64_t frame) {
        due.push_back(frame);
        heardOn = std::this_thread::get_id();
    });
    for (uint64_t frame = 1; frame < 4; ++frame) {
        std::thread([&] {
            pacer.beginFrame(100);
            pacer.reset();
            pacer.beginFrame(frame);
        }).join();
        compositor.serve();
        CHECK_EQUAL(due.size(), size_t(frame - 1));
        compositor.answerFrames();
        wl_display_dispatch(compositor.client);
        CHECK_EQUAL(due.size(), size_t(frame));
        CHECK_EQUAL(due.back(), frame);
    }
    // One that begins before the last was answered: both are.
    due.clear();
    pacer.beginFrame(4);
    pacer.beginFrame(5);
    compositor.serve();
    compositor.answerFrames();
    while (due.size() < 2 && wl_display_dispatch(compositor.client) >= 0) {
    }
    CHECK(due == (std::vector<uint64_t>{4, 5}));
    CHECK(heardOn == std::this_thread::get_id());
}

void testALostConnectionDoesNotHoldTheHost() {
    Compositor compositor;
    FramePacer pacer(compositor.client, compositor.surface);
    pacer.beginFrame();
    compositor.serve();
    compositor.frames.clear();
    wl_client_destroy(compositor.connection);
    const auto start = FramePacer::Clock::now();
    CHECK(pacer.wait(10s));
    CHECK(milliseconds(start) < 900);
}

} // namespace

int main() {
    return runTests({
        {"AFrameIsDueWhenTheCompositorSaysSo", testAFrameIsDueWhenTheCompositorSaysSo},
        {"AHiddenSurfaceDoesNotHoldTheHost", testAHiddenSurfaceDoesNotHoldTheHost},
        {"AFrameThatIsNotPresentedIsForgotten", testAFrameThatIsNotPresentedIsForgotten},
        {"AnotherThreadHearsThatAFrameIsDue", testAnotherThreadHearsThatAFrameIsDue},
        {"ALostConnectionDoesNotHoldTheHost", testALostConnectionDoesNotHoldTheHost},
    });
}
