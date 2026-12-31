//
//  Created by niihuel on 2026/12/31.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#include "Wayland/CompositorDrivers.h"
#include "linux-dmabuf-v1-client-protocol.h"
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <optional>
#include <string_view>
#include <sys/sysmacros.h>
#include <unistd.h>
#include <wayland-client.h>

namespace lightmorph::wayland {

namespace {

struct Answer {
    zwp_linux_dmabuf_v1 *dmabuf = nullptr;
    std::optional<dev_t> device;
};

std::optional<dev_t> compositorDevice(wl_display *display) {
    static constexpr wl_registry_listener kRegistry{
        [](void *data, wl_registry *registry, uint32_t name, const char *interface, uint32_t version) {
            auto &dmabuf = static_cast<Answer *>(data)->dmabuf;
            if (!dmabuf && std::string_view(interface) == zwp_linux_dmabuf_v1_interface.name && version >= 4) {
                dmabuf = static_cast<zwp_linux_dmabuf_v1 *>(wl_registry_bind(registry, name, &zwp_linux_dmabuf_v1_interface, 4));
            }
        },
        [](void *, wl_registry *, uint32_t) {},
    };
    static constexpr zwp_linux_dmabuf_feedback_v1_listener kFeedback{
        [](void *, zwp_linux_dmabuf_feedback_v1 *) {},
        [](void *, zwp_linux_dmabuf_feedback_v1 *, int32_t file, uint32_t) { close(file); },
        [](void *data, zwp_linux_dmabuf_feedback_v1 *, wl_array *device) {
            if (device->size == sizeof(dev_t)) {
                std::memcpy(&static_cast<Answer *>(data)->device.emplace(), device->data, sizeof(dev_t));
            }
        },
        [](void *, zwp_linux_dmabuf_feedback_v1 *) {},
        [](void *, zwp_linux_dmabuf_feedback_v1 *, wl_array *) {},
        [](void *, zwp_linux_dmabuf_feedback_v1 *, wl_array *) {},
        [](void *, zwp_linux_dmabuf_feedback_v1 *, uint32_t) {},
    };
    auto *wrapper = static_cast<wl_display *>(wl_proxy_create_wrapper(display));
    if (!wrapper) {
        return std::nullopt;
    }
    // A queue of its own: the display's other events wait for who takes them.
    wl_event_queue *queue = wl_display_create_queue(display);
    wl_proxy_set_queue(reinterpret_cast<wl_proxy *>(wrapper), queue);
    wl_registry *registry = wl_display_get_registry(wrapper);
    wl_proxy_wrapper_destroy(wrapper);
    Answer answer;
    wl_registry_add_listener(registry, &kRegistry, &answer);
    wl_display_roundtrip_queue(display, queue);
    if (answer.dmabuf) {
        auto *feedback = zwp_linux_dmabuf_v1_get_default_feedback(answer.dmabuf);
        zwp_linux_dmabuf_feedback_v1_add_listener(feedback, &kFeedback, &answer);
        wl_display_roundtrip_queue(display, queue);
        zwp_linux_dmabuf_feedback_v1_destroy(feedback);
        zwp_linux_dmabuf_v1_destroy(answer.dmabuf);
    }
    wl_registry_destroy(registry);
    wl_event_queue_destroy(queue);
    return answer.device;
}

} // namespace

std::string vulkanDrivers(dev_t device) {
    const std::string number = std::to_string(major(device)) + ":" + std::to_string(minor(device));
    std::error_code error;
    const auto module = std::filesystem::read_symlink("/sys/dev/char/" + number + "/device/driver", error).filename();
    // By the names of their manifests. Other GPUs come alone, so there is no driver to leave out.
    if (module == "amdgpu") {
        return "*radeon*,*amd*";
    }
    if (module == "i915" || module == "xe") {
        return "*intel*";
    }
    if (module == "nvidia") {
        return "*nvidia*";
    }
    return {};
}

std::string compositorDrivers(wl_display *display) {
    for (const char *choice : {"DRI_PRIME", "MESA_VK_DEVICE_SELECT", "__NV_PRIME_RENDER_OFFLOAD", "VK_DRIVER_FILES", "VK_ICD_FILENAMES",
             "VK_ADD_DRIVER_FILES", "VK_LOADER_DRIVERS_SELECT", "VK_LOADER_DRIVERS_DISABLE"}) {
        if (std::getenv(choice)) {
            return {};
        }
    }
    const auto device = compositorDevice(display);
    return device ? vulkanDrivers(*device) : std::string();
}

} // namespace lightmorph::wayland
