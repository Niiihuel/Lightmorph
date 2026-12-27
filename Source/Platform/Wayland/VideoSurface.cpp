//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#include "Wayland/VideoSurface.h"

#include "Scene/ImageContent.h"
#include "Scene/VideoFrame.h"
#include "Wayland/FramePacer.h"
#include "color-representation-v1-client-protocol.h"
#include "linux-dmabuf-v1-client-protocol.h"
#include "viewporter-client-protocol.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <set>
#include <span>
#include <string_view>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace lightmorph::wayland {

using rendering::PixelBounds;

namespace {

constexpr uint32_t fourcc(char a, char b, char c, char d) {
    return uint32_t(a) | uint32_t(b) << 8 | uint32_t(c) << 16 | uint32_t(d) << 24;
}

/// How a compositor reads the pixels of a buffer.
struct Layout {
    uint32_t format = 0;
    uint64_t modifier = 0;
    int32_t width = 0;
    int32_t height = 0;
    bool operator==(const Layout &) const = default;
};

/// The memory of a buffer, which a decoder writes again and again.
struct Memory {
    Layout layout;
    std::array<std::pair<uint64_t, uint64_t>, 2> planes;
    bool operator==(const Memory &) const = default;
};

/// How a video becomes red, green and blue, in the words of the protocol.
struct Colors {
    uint32_t coefficients = 0;
    uint32_t range = 0;
    uint32_t location = 0;
    bool operator==(const Colors &) const = default;
};

/// Luma and the color differences together, one of them for each four pixels, in a buffer that says how it is laid out.
std::optional<Layout> layoutOf(const VideoFrame &frame) {
    const auto &[luma, color, none] = frame.planes;
    if (frame.planeCount != 2 || luma.buffer < 0 || color.buffer < 0 || luma.modifier != color.modifier ||
        luma.components != 1 || color.components != 2 || luma.bytesPerComponent != color.bytesPerComponent ||
        color.width != (luma.width + 1) / 2 || color.height != (luma.height + 1) / 2 || frame.width > luma.width ||
        frame.height > luma.height || luma.width > INT32_MAX || luma.height > INT32_MAX) {
        return std::nullopt;
    }
    return Layout{luma.bytesPerComponent == 1 ? fourcc('N', 'V', '1', '2') : fourcc('P', '0', '1', '0'), luma.modifier,
        int32_t(luma.width), int32_t(luma.height)};
}

std::optional<Colors> colorsOf(const VideoFrame &frame) {
    if (frame.transfer != VideoTransfer::Standard) {
        return std::nullopt;
    }
    const bool isDeep = frame.planes[0].bytesPerComponent > 1;
    for (const auto &[standard, coefficients] : {
             std::pair{VideoColorStandard::BT709, WP_COLOR_REPRESENTATION_SURFACE_V1_COEFFICIENTS_BT709},
             std::pair{VideoColorStandard::BT601, WP_COLOR_REPRESENTATION_SURFACE_V1_COEFFICIENTS_BT601},
             std::pair{VideoColorStandard::BT2020, WP_COLOR_REPRESENTATION_SURFACE_V1_COEFFICIENTS_BT2020},
         }) {
        for (const bool isFull : {false, true}) {
            if (videoColorRows(standard, isFull, isDeep ? 10 : 8, isDeep) == frame.colorRows) {
                return Colors{uint32_t(coefficients),
                    uint32_t(isFull ? WP_COLOR_REPRESENTATION_SURFACE_V1_RANGE_FULL : WP_COLOR_REPRESENTATION_SURFACE_V1_RANGE_LIMITED),
                    uint32_t(frame.colorAtLeft ? WP_COLOR_REPRESENTATION_SURFACE_V1_CHROMA_LOCATION_TYPE_0
                                               : WP_COLOR_REPRESENTATION_SURFACE_V1_CHROMA_LOCATION_TYPE_1)};
            }
        }
    }
    return std::nullopt;
}

/// `pixels` of a side in the units of the compositor, which places surfaces on whole ones only.
std::optional<int32_t> units(int32_t pixels, int size, int pixelSize) {
    const double value = double(pixels) * size / pixelSize;
    const double whole = std::round(value);
    return std::abs(value - whole) <= 1.0 / 64 ? std::optional(int32_t(whole)) : std::nullopt;
}

} // namespace

struct VideoSurface::State {
    /// A buffer of the decoder as the compositor knows it.
    struct Buffer {
        State *state;
        Memory memory;
        wl_buffer *buffer;
        /// The picture it holds, until the compositor has read it.
        std::shared_ptr<const ImageSource> video;
        /// The compositor gave it back while it was still the one that shows.
        bool isReleased = false;
    };

    wl_display *display;
    wl_surface *window;
    FramePacer &pacer;
    wl_compositor *compositor = nullptr;
    wl_subcompositor *subcompositor = nullptr;
    wp_viewporter *viewporter = nullptr;
    zwp_linux_dmabuf_v1 *dmabuf = nullptr;
    wp_color_representation_manager_v1 *colorManager = nullptr;

    /// Sway repeats the pixels of what it enlarges, unless its user asks for another filter (`scale_filter`). No
    /// protocol tells, but it gives this variable to the apps it starts.
    const bool enlargesInBlocks = std::getenv("SWAYSOCK") != nullptr;

    /// What the compositor can show.
    std::vector<std::pair<uint32_t, uint64_t>> table;
    std::set<std::pair<uint32_t, uint64_t>> formats;
    std::set<std::pair<uint32_t, uint32_t>> colorRanges;

    wl_surface *surface = nullptr;
    wl_subsurface *subsurface = nullptr;
    wp_viewport *viewport = nullptr;
    wp_color_representation_surface_v1 *colorSurface = nullptr;

    int width = 0;
    int height = 0;
    int pixelWidth = 0;
    int pixelHeight = 0;

    /// What the surface was last given.
    PixelBounds place;
    /// Left, top, right and bottom, in the pixels of the picture.
    std::array<wl_fixed_t, 4> source{};
    Colors colors;
    Buffer *shown = nullptr;

    std::vector<std::unique_ptr<Buffer>> buffers;
    /// The last layout that the compositor took, and the last one that it did not.
    std::optional<Layout> taken;
    std::optional<Layout> refused;

    State(wl_display *display, wl_surface *window, FramePacer &pacer) : display(display), window(window), pacer(pacer) {}
    ~State();

    bool connect();
    void makeSurface();
    wl_buffer *makeBuffer(const VideoFrame &frame, const Layout &layout);
    Buffer *bufferOf(const VideoFrame &frame, const Layout &layout);
    /// Lets go of the picture that showed until now, when the compositor already has.
    void replaceShown(Buffer *next);
    void dropFreeBuffers();
};

VideoSurface::State::~State() {
    for (const auto &buffer : buffers) {
        wl_buffer_destroy(buffer->buffer);
    }
    if (surface) {
        wp_color_representation_surface_v1_destroy(colorSurface);
        wp_viewport_destroy(viewport);
        wl_subsurface_destroy(subsurface);
        wl_surface_destroy(surface);
    }
    if (colorManager) {
        wp_color_representation_manager_v1_destroy(colorManager);
    }
    if (dmabuf) {
        zwp_linux_dmabuf_v1_destroy(dmabuf);
    }
    if (viewporter) {
        wp_viewporter_destroy(viewporter);
    }
    if (subcompositor) {
        wl_subcompositor_destroy(subcompositor);
    }
    if (compositor) {
        wl_compositor_destroy(compositor);
    }
    wl_display_flush(display);
}

bool VideoSurface::State::connect() {
    static constexpr wl_registry_listener kRegistry{
        [](void *data, wl_registry *registry, uint32_t name, const char *interface, uint32_t version) {
            auto &state = *static_cast<State *>(data);
            const auto bind = [&](auto *&object, const wl_interface &type, uint32_t wanted) {
                if (!object && std::string_view(interface) == type.name && version >= wanted) {
                    object = static_cast<std::remove_reference_t<decltype(object)>>(wl_registry_bind(registry, name, &type, wanted));
                }
            };
            bind(state.compositor, wl_compositor_interface, 1);
            bind(state.subcompositor, wl_subcompositor_interface, 1);
            bind(state.viewporter, wp_viewporter_interface, 1);
            bind(state.dmabuf, zwp_linux_dmabuf_v1_interface, 4);
            bind(state.colorManager, wp_color_representation_manager_v1_interface, 1);
        },
        [](void *, wl_registry *, uint32_t) {},
    };
    static constexpr wp_color_representation_manager_v1_listener kColors{
        [](void *, wp_color_representation_manager_v1 *, uint32_t) {},
        [](void *data, wp_color_representation_manager_v1 *, uint32_t coefficients, uint32_t range) {
            static_cast<State *>(data)->colorRanges.emplace(coefficients, range);
        },
        [](void *, wp_color_representation_manager_v1 *) {},
    };
    static constexpr zwp_linux_dmabuf_feedback_v1_listener kFeedback{
        [](void *, zwp_linux_dmabuf_feedback_v1 *) {},
        [](void *data, zwp_linux_dmabuf_feedback_v1 *, int32_t file, uint32_t size) {
            struct Entry {
                uint32_t format;
                uint32_t none;
                uint64_t modifier;
            };
            auto &table = static_cast<State *>(data)->table;
            table.clear();
            void *memory = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, file, 0);
            if (memory != MAP_FAILED) {
                for (const Entry &entry : std::span(static_cast<const Entry *>(memory), size / sizeof(Entry))) {
                    table.emplace_back(entry.format, entry.modifier);
                }
                munmap(memory, size);
            }
            close(file);
        },
        [](void *, zwp_linux_dmabuf_feedback_v1 *, wl_array *) {},
        [](void *, zwp_linux_dmabuf_feedback_v1 *) {},
        [](void *, zwp_linux_dmabuf_feedback_v1 *, wl_array *) {},
        [](void *data, zwp_linux_dmabuf_feedback_v1 *, wl_array *indices) {
            auto &state = *static_cast<State *>(data);
            for (const uint16_t index : std::span(static_cast<const uint16_t *>(indices->data), indices->size / sizeof(uint16_t))) {
                if (index < state.table.size()) {
                    state.formats.insert(state.table[index]);
                }
            }
        },
        [](void *, zwp_linux_dmabuf_feedback_v1 *, uint32_t) {},
    };
    auto *wrapper = static_cast<wl_display *>(wl_proxy_create_wrapper(display));
    if (!wrapper) {
        return false;
    }
    wl_proxy_set_queue(reinterpret_cast<wl_proxy *>(wrapper), pacer.queue());
    wl_registry *registry = wl_display_get_registry(wrapper);
    wl_proxy_wrapper_destroy(wrapper);
    wl_registry_add_listener(registry, &kRegistry, this);
    const bool answered = wl_display_roundtrip_queue(display, pacer.queue()) >= 0;
    wl_registry_destroy(registry);
    if (!answered || !compositor || !subcompositor || !viewporter || !dmabuf || !colorManager) {
        return false;
    }
    wp_color_representation_manager_v1_add_listener(colorManager, &kColors, this);
    auto *feedback = zwp_linux_dmabuf_v1_get_default_feedback(dmabuf);
    zwp_linux_dmabuf_feedback_v1_add_listener(feedback, &kFeedback, this);
    const bool told = wl_display_roundtrip_queue(display, pacer.queue()) >= 0;
    zwp_linux_dmabuf_feedback_v1_destroy(feedback);
    table = {};
    const auto isVideo = [](const auto &format) {
        return format.first == fourcc('N', 'V', '1', '2') || format.first == fourcc('P', '0', '1', '0');
    };
    std::erase_if(formats, [&](const auto &format) { return !isVideo(format); });
    std::erase_if(colorRanges, [](const auto &entry) {
        return entry.first == WP_COLOR_REPRESENTATION_SURFACE_V1_COEFFICIENTS_IDENTITY;
    });
    return told && !formats.empty() && !colorRanges.empty();
}

void VideoSurface::State::makeSurface() {
    surface = wl_compositor_create_surface(compositor);
    subsurface = wl_subcompositor_get_subsurface(subcompositor, surface, window);
    viewport = wp_viewporter_get_viewport(viewporter, surface);
    colorSurface = wp_color_representation_manager_v1_get_surface(colorManager, surface);
    // The pointer and the fingers are over the window.
    wl_region *nowhere = wl_compositor_create_region(compositor);
    wl_surface_set_input_region(surface, nowhere);
    wl_region_destroy(nowhere);
}

wl_buffer *VideoSurface::State::makeBuffer(const VideoFrame &frame, const Layout &layout) {
    struct Answer {
        wl_buffer *buffer = nullptr;
        bool arrived = false;
    } answer;
    static constexpr zwp_linux_buffer_params_v1_listener kAnswer{
        [](void *data, zwp_linux_buffer_params_v1 *, wl_buffer *buffer) { *static_cast<Answer *>(data) = {buffer, true}; },
        [](void *data, zwp_linux_buffer_params_v1 *) { static_cast<Answer *>(data)->arrived = true; },
    };
    auto *parameters = zwp_linux_dmabuf_v1_create_params(dmabuf);
    for (uint32_t index = 0; index < 2; ++index) {
        const VideoPlane &plane = frame.planes[index];
        zwp_linux_buffer_params_v1_add(parameters, plane.buffer, index, uint32_t(plane.offset), uint32_t(plane.bytesPerRow),
            uint32_t(plane.modifier >> 32), uint32_t(plane.modifier));
    }
    if (taken == layout) {
        answer.buffer = zwp_linux_buffer_params_v1_create_immed(parameters, layout.width, layout.height, layout.format, 0);
    } else {
        // A compositor may end the connection over one that it cannot take and was not asked about.
        zwp_linux_buffer_params_v1_add_listener(parameters, &kAnswer, &answer);
        zwp_linux_buffer_params_v1_create(parameters, layout.width, layout.height, layout.format, 0);
        while (!answer.arrived && wl_display_roundtrip_queue(display, pacer.queue()) >= 0) {
        }
        (answer.buffer ? taken : refused) = layout;
    }
    zwp_linux_buffer_params_v1_destroy(parameters);
    return answer.buffer;
}

VideoSurface::State::Buffer *VideoSurface::State::bufferOf(const VideoFrame &frame, const Layout &layout) {
    Memory memory{layout, {}};
    for (size_t index = 0; index < memory.planes.size(); ++index) {
        struct stat file {};
        if (fstat(frame.planes[index].buffer, &file) != 0) {
            return nullptr;
        }
        memory.planes[index] = {file.st_ino, frame.planes[index].offset};
    }
    // NVIDIA's decoder leaves the colors in a buffer of their own, and compositors on its cards read none of them from a
    // large one: the picture is green.
    if (memory.planes[0].first != memory.planes[1].first) {
        return nullptr;
    }
    const auto found = std::ranges::find(buffers, memory, [](const auto &buffer) { return buffer->memory; });
    if (found != buffers.end()) {
        return found->get();
    }
    // Another video has buffers of its own, and the ones before are of no use. No decoder has so many.
    if (buffers.size() >= 64 || (!buffers.empty() && buffers.back()->memory.layout != layout)) {
        dropFreeBuffers();
    }
    wl_buffer *made = makeBuffer(frame, layout);
    if (!made) {
        return nullptr;
    }
    static constexpr wl_buffer_listener kRelease{[](void *data, wl_buffer *) {
        auto &buffer = *static_cast<Buffer *>(data);
        if (buffer.state->shown == &buffer) {
            buffer.isReleased = true;
        } else {
            buffer.video = nullptr;
            // Nothing stays in the compositor of a video that does not show.
            if (!buffer.state->shown) {
                buffer.state->dropFreeBuffers();
            }
        }
    }};
    buffers.push_back(std::unique_ptr<Buffer>(new Buffer{this, memory, made, nullptr}));
    wl_buffer_add_listener(made, &kRelease, buffers.back().get());
    return buffers.back().get();
}

void VideoSurface::State::replaceShown(Buffer *next) {
    Buffer *last = std::exchange(shown, next);
    if (last && last != next && last->isReleased) {
        last->video = nullptr;
    }
}

void VideoSurface::State::dropFreeBuffers() {
    std::erase_if(buffers, [](const auto &buffer) {
        if (buffer->video) {
            return false;
        }
        wl_buffer_destroy(buffer->buffer);
        return true;
    });
}

VideoSurface::VideoSurface(std::unique_ptr<State> state) : state_(std::move(state)) {}
VideoSurface::~VideoSurface() = default;

std::shared_ptr<VideoSurface> VideoSurface::create(wl_display *display, wl_surface *window, FramePacer &pacer) {
    // To see what the compositor's own picture changes, or to do without it.
    if (const char *setting = std::getenv("LIGHTMORPH_DIRECT_VIDEO"); setting && std::string_view(setting) == "0") {
        return nullptr;
    }
    auto state = std::make_unique<State>(display, window, pacer);
    return state->connect() ? std::shared_ptr<VideoSurface>(new VideoSurface(std::move(state))) : nullptr;
}

void VideoSurface::setWindowSize(int width, int height, int pixelWidth, int pixelHeight) {
    state_->width = width;
    state_->height = height;
    state_->pixelWidth = pixelWidth;
    state_->pixelHeight = pixelHeight;
}

bool VideoSurface::show(const std::shared_ptr<const ImageSource> &video, Rect picture, PixelBounds seen) {
    State &state = *state_;
    const VideoFrame *frame = video ? video->videoFrame() : nullptr;
    if (!frame || frame->turns != 0 || state.pixelWidth <= 0 || state.pixelHeight <= 0) {
        return false;
    }
    const auto layout = layoutOf(*frame);
    const auto colors = colorsOf(*frame);
    // A compositor takes the color of a pixel from four of the picture, which are not all of those it covers when it is
    // seen at less than half its size.
    if (!layout || !colors || layout == state.refused || !state.formats.contains({layout->format, layout->modifier}) ||
        !state.colorRanges.contains({colors->coefficients, colors->range}) ||
        frame->width > 2 * picture.size.width + 1 || frame->height > 2 * picture.size.height + 1) {
        return false;
    }
    if (state.enlargesInBlocks && (picture.size.width > frame->width || picture.size.height > frame->height)) {
        return false;
    }
    const auto x = units(seen.x, state.width, state.pixelWidth);
    const auto y = units(seen.y, state.height, state.pixelHeight);
    const auto right = units(seen.x + seen.width, state.width, state.pixelWidth);
    const auto bottom = units(seen.y + seen.height, state.height, state.pixelHeight);
    if (!x || !y || !right || !bottom || *right <= *x || *bottom <= *y) {
        return false;
    }
    State::Buffer *buffer = state.bufferOf(*frame, *layout);
    if (!buffer) {
        return false;
    }

    if (!state.surface) {
        state.makeSurface();
    }
    const PixelBounds place{*x, *y, *right - *x, *bottom - *y};
    if (place != state.place) {
        wl_subsurface_set_position(state.subsurface, place.x, place.y);
        wp_viewport_set_destination(state.viewport, place.width, place.height);
        wl_region *whole = wl_compositor_create_region(state.compositor);
        wl_region_add(whole, 0, 0, place.width, place.height);
        wl_surface_set_opaque_region(state.surface, whole);
        wl_region_destroy(whole);
        state.place = place;
    }
    const double across = frame->width / picture.size.width;
    const double down = frame->height / picture.size.height;
    // Each side is rounded by itself, for a compositor ends the connection over a part that leaves the buffer.
    const auto side = [](double value, uint32_t size) { return wl_fixed_from_double(std::clamp<double>(value, 0, size)); };
    const std::array source{side((seen.x - picture.origin.x) * across, frame->width), side((seen.y - picture.origin.y) * down, frame->height),
        side((seen.x + seen.width - picture.origin.x) * across, frame->width),
        side((seen.y + seen.height - picture.origin.y) * down, frame->height)};
    if (source != state.source) {
        wp_viewport_set_source(state.viewport, source[0], source[1], source[2] - source[0], source[3] - source[1]);
        state.source = source;
    }
    if (*colors != state.colors) {
        wp_color_representation_surface_v1_set_coefficients_and_range(state.colorSurface, colors->coefficients, colors->range);
        wp_color_representation_surface_v1_set_chroma_location(state.colorSurface, colors->location);
        state.colors = *colors;
    }
    if (state.shown != buffer || buffer->video != video) {
        wl_surface_attach(state.surface, buffer->buffer, 0, 0);
        wl_surface_damage(state.surface, 0, 0, INT32_MAX, INT32_MAX);
        buffer->video = video;
        buffer->isReleased = false;
        state.replaceShown(buffer);
    }
    state.pacer.follow(state.surface);
    wl_surface_commit(state.surface);
    return true;
}

void VideoSurface::hide() {
    State &state = *state_;
    if (state.shown) {
        state.replaceShown(nullptr);
        wl_surface_attach(state.surface, nullptr, 0, 0);
        wl_surface_commit(state.surface);
        state.dropFreeBuffers();
    }
}

void VideoSurface::present() {
    wl_surface_commit(state_->window);
    wl_display_flush(state_->display);
}

size_t VideoSurface::heldPictures() const {
    return size_t(std::ranges::count_if(state_->buffers, [](const auto &buffer) { return buffer->video != nullptr; }));
}

} // namespace lightmorph::wayland
