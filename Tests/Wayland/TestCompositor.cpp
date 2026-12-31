//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#include "Wayland/TestCompositor.h"

#include "Support/TestSupport.h"
#include "color-representation-v1-server-protocol.h"
#include "linux-dmabuf-v1-server-protocol.h"
#include "viewporter-server-protocol.h"
#include <wayland-client-core.h>
#include <atomic>
#include <mutex>
#include <string_view>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

// The client's side of the core protocol, whose header does not go with the server's.
extern "C" const wl_interface wl_registry_interface, wl_compositor_interface, wl_surface_interface;

namespace lightmorphtest {

namespace {

struct Buffer {
    uint64_t memory = 0;
    std::array<int, 2> size{};
};

/// What a surface was given, and what it takes with its commit.
struct Contents {
    wl_resource *buffer = nullptr;
    TestCompositor::Video video;
    std::vector<wl_resource *> frames;
};

struct Surface {
    TestCompositor::State *compositor = nullptr;
    Contents pending;
    Contents cached;
    Contents current;
    bool isOver = false;
    std::array<int, 2> position{};
};

} // namespace

struct TestCompositor::State {
    Options options;
    wl_display *server = wl_display_create();
    wl_display *client = nullptr;
    wl_surface *window = nullptr;
    std::thread thread;
    std::atomic<bool> stops = false;
    /// Everything below, which the test reads while the thread serves.
    std::mutex mutex;
    Surface *over = nullptr;
    Surface *under = nullptr;
    int windowCommits = 0;
    int requestedBuffers = 0;
    int buffers = 0;
};

namespace {

using State = TestCompositor::State;

template <typename T> T &of(wl_resource *resource) { return *static_cast<T *>(wl_resource_get_user_data(resource)); }
void destroy(wl_client *, wl_resource *resource) { wl_resource_destroy(resource); }

void take(Contents &to, Contents &from) {
    if (to.buffer && to.buffer != from.buffer) {
        wl_buffer_send_release(to.buffer);
    }
    std::vector<wl_resource *> frames = std::move(to.frames);
    frames.insert(frames.end(), from.frames.begin(), from.frames.end());
    to = from;
    to.frames = std::move(frames);
    from.frames.clear();
}

const struct wl_surface_interface kSurface{
    .destroy = destroy,
    .attach = [](wl_client *, wl_resource *surface, wl_resource *buffer, int32_t, int32_t) {
        Contents &pending = of<Surface>(surface).pending;
        pending.buffer = buffer;
        if (buffer) {
            pending.video.memory = of<Buffer>(buffer).memory;
            pending.video.size = of<Buffer>(buffer).size;
        }
    },
    .damage = [](wl_client *, wl_resource *, int32_t, int32_t, int32_t, int32_t) {},
    .frame = [](wl_client *client, wl_resource *surface, uint32_t id) {
        of<Surface>(surface).pending.frames.push_back(wl_resource_create(client, &wl_callback_interface, 1, id));
    },
    .set_opaque_region = [](wl_client *, wl_resource *, wl_resource *) {},
    .set_input_region = [](wl_client *, wl_resource *, wl_resource *) {},
    .commit = [](wl_client *, wl_resource *resource) {
        Surface &surface = of<Surface>(resource);
        State &state = *surface.compositor;
        if (surface.isOver) {
            std::vector<wl_resource *> frames = std::move(surface.cached.frames);
            frames.insert(frames.end(), surface.pending.frames.begin(), surface.pending.frames.end());
            surface.cached = surface.pending;
            surface.cached.frames = std::move(frames);
            surface.pending.frames.clear();
            return;
        }
        ++state.windowCommits;
        take(surface.current, surface.pending);
        if (state.over) {
            state.over->cached.video.place[0] = state.over->position[0];
            state.over->cached.video.place[1] = state.over->position[1];
            take(state.over->current, state.over->cached);
        }
    },
};

const struct wl_region_interface kRegion{
    .destroy = destroy,
    .add = [](wl_client *, wl_resource *, int32_t, int32_t, int32_t, int32_t) {},
};

const struct wl_compositor_interface_requests {
    void (*createSurface)(wl_client *, wl_resource *, uint32_t);
    void (*createRegion)(wl_client *, wl_resource *, uint32_t);
} kCompositor{
    [](wl_client *client, wl_resource *compositor, uint32_t id) {
        State &state = of<State>(compositor);
        auto *surface = new Surface{&state, {}, {}, {}, false, {}};
        if (!state.under) {
            state.under = surface;
        }
        wl_resource_set_implementation(wl_resource_create(client, &wl_surface_interface, 1, id), &kSurface, surface, [](wl_resource *resource) {
            Surface *surface = &of<Surface>(resource);
            State &state = *surface->compositor;
            (surface->isOver ? state.over : state.under) = nullptr;
            delete surface;
        });
    },
    [](wl_client *client, wl_resource *, uint32_t id) {
        wl_resource_set_implementation(wl_resource_create(client, &wl_region_interface, 1, id), &kRegion, nullptr, nullptr);
    },
};

const struct wl_subsurface_interface kSubsurface{
    .destroy = destroy,
    .set_position = [](wl_client *, wl_resource *resource, int32_t x, int32_t y) { of<Surface>(resource).position = {x, y}; },
};

const struct wl_subcompositor_interface kSubcompositor{
    .destroy = destroy,
    .get_subsurface = [](wl_client *client, wl_resource *subcompositor, uint32_t id, wl_resource *surface, wl_resource *) {
        Surface &over = of<Surface>(surface);
        over.isOver = true;
        of<State>(subcompositor).over = &over;
        wl_resource_set_implementation(wl_resource_create(client, &wl_subsurface_interface, 1, id), &kSubsurface, &over, nullptr);
    },
};

const struct wp_viewport_interface kViewport{
    .destroy = destroy,
    .set_source = [](wl_client *, wl_resource *resource, wl_fixed_t x, wl_fixed_t y, wl_fixed_t width, wl_fixed_t height) {
        of<Surface>(resource).pending.video.source = {wl_fixed_to_double(x), wl_fixed_to_double(y), wl_fixed_to_double(width), wl_fixed_to_double(height)};
    },
    .set_destination = [](wl_client *, wl_resource *resource, int32_t width, int32_t height) {
        auto &place = of<Surface>(resource).pending.video.place;
        place[2] = width;
        place[3] = height;
    },
};

const struct wp_viewporter_interface kViewporter{
    .destroy = destroy,
    .get_viewport = [](wl_client *client, wl_resource *, uint32_t id, wl_resource *surface) {
        wl_resource_set_implementation(wl_resource_create(client, &wp_viewport_interface, 1, id), &kViewport, &of<Surface>(surface), nullptr);
    },
};

const struct wp_color_representation_surface_v1_interface kColors{
    .destroy = destroy,
    .set_alpha_mode = [](wl_client *, wl_resource *, uint32_t) {},
    .set_coefficients_and_range = [](wl_client *, wl_resource *resource, uint32_t coefficients, uint32_t range) {
        auto &colors = of<Surface>(resource).pending.video.colors;
        colors[0] = coefficients;
        colors[1] = range;
    },
    .set_chroma_location = [](wl_client *, wl_resource *resource, uint32_t location) { of<Surface>(resource).pending.video.colors[2] = location; },
};

const struct wp_color_representation_manager_v1_interface kColorManager{
    .destroy = destroy,
    .get_surface = [](wl_client *client, wl_resource *, uint32_t id, wl_resource *surface) {
        wl_resource_set_implementation(
            wl_resource_create(client, &wp_color_representation_surface_v1_interface, 1, id), &kColors, &of<Surface>(surface), nullptr);
    },
};

const struct wl_buffer_interface kBuffer{.destroy = destroy};

struct Parameters {
    State *state;
    Buffer buffer;
};

wl_resource *makeBuffer(wl_client *client, Parameters &parameters, uint32_t id, int32_t width, int32_t height) {
    parameters.buffer.size = {width, height};
    ++parameters.state->buffers;
    struct Counted : Buffer {
        State *state;
    };
    auto *made = new Counted{{parameters.buffer}, parameters.state};
    wl_resource *resource = wl_resource_create(client, &wl_buffer_interface, 1, id);
    wl_resource_set_implementation(resource, &kBuffer, static_cast<Buffer *>(made), [](wl_resource *resource) {
        auto *buffer = static_cast<Counted *>(&of<Buffer>(resource));
        for (Surface *surface : {buffer->state->over, buffer->state->under}) {
            for (Contents *contents : {surface ? &surface->pending : nullptr, surface ? &surface->cached : nullptr, surface ? &surface->current : nullptr}) {
                if (contents && contents->buffer == resource) {
                    contents->buffer = nullptr;
                }
            }
        }
        --buffer->state->buffers;
        delete buffer;
    });
    return resource;
}

const struct zwp_linux_buffer_params_v1_interface kParameters{
    .destroy = destroy,
    .add = [](wl_client *, wl_resource *resource, int32_t file, uint32_t plane, uint32_t, uint32_t, uint32_t, uint32_t) {
        struct stat status {};
        fstat(file, &status);
        close(file);
        if (plane == 0) {
            of<Parameters>(resource).buffer.memory = status.st_ino;
        }
    },
    .create = [](wl_client *client, wl_resource *resource, int32_t width, int32_t height, uint32_t, uint32_t) {
        Parameters &parameters = of<Parameters>(resource);
        ++parameters.state->requestedBuffers;
        if (parameters.state->options.takesBuffers) {
            zwp_linux_buffer_params_v1_send_created(resource, makeBuffer(client, parameters, 0, width, height));
        } else {
            zwp_linux_buffer_params_v1_send_failed(resource);
        }
    },
    .create_immed = [](wl_client *client, wl_resource *resource, uint32_t id, int32_t width, int32_t height, uint32_t, uint32_t) {
        Parameters &parameters = of<Parameters>(resource);
        ++parameters.state->requestedBuffers;
        makeBuffer(client, parameters, id, width, height);
    },
};

const struct zwp_linux_dmabuf_feedback_v1_interface kFeedback{.destroy = destroy};

const struct zwp_linux_dmabuf_v1_interface kDmabuf{
    .destroy = destroy,
    .create_params = [](wl_client *client, wl_resource *dmabuf, uint32_t id) {
        wl_resource_set_implementation(wl_resource_create(client, &zwp_linux_buffer_params_v1_interface, 4, id), &kParameters,
            new Parameters{&of<State>(dmabuf), {}}, [](wl_resource *resource) { delete &of<Parameters>(resource); });
    },
    .get_default_feedback = [](wl_client *client, wl_resource *dmabuf, uint32_t id) {
        wl_resource *feedback = wl_resource_create(client, &zwp_linux_dmabuf_feedback_v1_interface, 4, id);
        wl_resource_set_implementation(feedback, &kFeedback, nullptr, nullptr);
        struct Entry {
            uint32_t format;
            uint32_t none;
            uint64_t modifier;
        };
        const Entry table[]{{0x34325258, 0, 0}, {TestCompositor::kFormat, 0, TestCompositor::kModifier}};
        const int file = memfd_create("formats", MFD_CLOEXEC);
        require(write(file, table, sizeof(table)) == ssize_t(sizeof(table)), "no table of formats");
        zwp_linux_dmabuf_feedback_v1_send_format_table(feedback, file, sizeof(table));
        close(file);
        if (dev_t device = of<State>(dmabuf).options.device) {
            wl_array bytes{sizeof(device), sizeof(device), &device};
            zwp_linux_dmabuf_feedback_v1_send_main_device(feedback, &bytes);
        }
        uint16_t indices[]{0, 1};
        wl_array formats{sizeof(indices), sizeof(indices), indices};
        zwp_linux_dmabuf_feedback_v1_send_tranche_formats(feedback, &formats);
        zwp_linux_dmabuf_feedback_v1_send_tranche_done(feedback);
        zwp_linux_dmabuf_feedback_v1_send_done(feedback);
    },
};

template <const wl_interface *Interface, const auto *Requests> void global(State &state, int version) {
    wl_global_create(state.server, Interface, version, &state, [](wl_client *client, void *data, uint32_t version, uint32_t id) {
        wl_resource *resource = wl_resource_create(client, Interface, int(version), id);
        wl_resource_set_implementation(resource, Requests, data, nullptr);
        if constexpr (Interface == &wp_color_representation_manager_v1_interface) {
            wp_color_representation_manager_v1_send_supported_coefficients_and_ranges(resource,
                WP_COLOR_REPRESENTATION_SURFACE_V1_COEFFICIENTS_BT709, WP_COLOR_REPRESENTATION_SURFACE_V1_RANGE_LIMITED);
            wp_color_representation_manager_v1_send_done(resource);
        }
    });
}

} // namespace

TestCompositor::TestCompositor(Options options) : state_(std::make_unique<State>()) {
    State &state = *state_;
    state.options = options;
    int sockets[2];
    require(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets) == 0, "no sockets");
    wl_client_create(state.server, sockets[0]);
    state.client = wl_display_connect_to_fd(sockets[1]);
    global<&wl_compositor_interface, &kCompositor>(state, 1);
    global<&wl_subcompositor_interface, &kSubcompositor>(state, 1);
    global<&wp_viewporter_interface, &kViewporter>(state, 1);
    global<&zwp_linux_dmabuf_v1_interface, &kDmabuf>(state, 4);
    if (options.knowsColors) {
        global<&wp_color_representation_manager_v1_interface, &kColorManager>(state, 1);
    }
    state.thread = std::thread([&state] {
        while (!state.stops) {
            {
                const std::scoped_lock lock(state.mutex);
                wl_event_loop_dispatch(wl_display_get_event_loop(state.server), 0);
                wl_display_flush_clients(state.server);
            }
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
    });

    // The window: the first surface that is made.
    struct Found {
        wl_proxy *compositor = nullptr;
    } found;
    wl_proxy *registry = wl_proxy_marshal_constructor(reinterpret_cast<wl_proxy *>(state.client), 1, &wl_registry_interface, nullptr);
    struct Listener {
        void (*global)(void *, wl_proxy *, uint32_t, const char *, uint32_t);
        void (*remove)(void *, wl_proxy *, uint32_t);
    };
    static const Listener kListener{
        [](void *data, wl_proxy *registry, uint32_t name, const char *interface, uint32_t) {
            if (std::string_view(interface) == "wl_compositor") {
                static_cast<Found *>(data)->compositor = wl_proxy_marshal_constructor_versioned(
                    registry, 0, &wl_compositor_interface, 1, name, wl_compositor_interface.name, 1, nullptr);
            }
        },
        [](void *, wl_proxy *, uint32_t) {},
    };
    wl_proxy_add_listener(registry, reinterpret_cast<void (**)(void)>(const_cast<Listener *>(&kListener)), &found);
    wl_display_roundtrip(state.client);
    require(found.compositor != nullptr, "no compositor");
    state.window = reinterpret_cast<wl_surface *>(wl_proxy_marshal_constructor(found.compositor, 0, &wl_surface_interface, nullptr));
    wl_proxy_destroy(found.compositor);
    wl_proxy_destroy(registry);
    settle();
}

TestCompositor::~TestCompositor() {
    State &state = *state_;
    wl_proxy_destroy(reinterpret_cast<wl_proxy *>(state.window));
    wl_display_disconnect(state.client);
    state.stops = true;
    state.thread.join();
    wl_display_destroy_clients(state.server);
    wl_display_destroy(state.server);
}

wl_display *TestCompositor::client() const { return state_->client; }
wl_surface *TestCompositor::window() const { return state_->window; }
void TestCompositor::settle() { require(wl_display_roundtrip(state_->client) >= 0, "the compositor ended the connection"); }

std::optional<TestCompositor::Video> TestCompositor::video() {
    settle();
    const std::scoped_lock lock(state_->mutex);
    return state_->over && state_->over->current.buffer ? std::optional(state_->over->current.video) : std::nullopt;
}

int TestCompositor::windowCommits() {
    settle();
    const std::scoped_lock lock(state_->mutex);
    return state_->windowCommits;
}

int TestCompositor::requestedBuffers() {
    settle();
    const std::scoped_lock lock(state_->mutex);
    return state_->requestedBuffers;
}

int TestCompositor::buffers() {
    settle();
    const std::scoped_lock lock(state_->mutex);
    return state_->buffers;
}

void TestCompositor::answerFrames(bool over) {
    settle();
    {
        const std::scoped_lock lock(state_->mutex);
        if (Surface *surface = over ? state_->over : state_->under) {
            for (wl_resource *frame : surface->current.frames) {
                wl_callback_send_done(frame, 0);
                wl_resource_destroy(frame);
            }
            surface->current.frames.clear();
        }
    }
    settle();
}

} // namespace lightmorphtest
