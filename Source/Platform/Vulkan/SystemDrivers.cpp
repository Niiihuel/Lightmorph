//
//  Created by niihuel on 2026/12/31.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#include "Vulkan/SystemDrivers.h"
#include <cstdlib>
#if defined(__linux__)
#include <filesystem>
#include <sys/sysmacros.h>
#endif
#if defined(LIGHTMORPH_XCB)
#include <dlfcn.h>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>
#include <xcb/dri3.h>
#elif defined(_WIN32)
#include <dxgi1_6.h>
#endif

namespace lightmorph::vulkan {

namespace {

#if defined(LIGHTMORPH_XCB)
/// The GPU that the X server, or Xwayland, gives those who draw. The libraries are looked for as it runs: a system
/// without X has none.
std::optional<dev_t> displayDevice() {
    void *xcb = dlopen("libxcb.so.1", RTLD_NOW | RTLD_LOCAL);
    void *dri3 = dlopen("libxcb-dri3.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!xcb || !dri3) {
        return std::nullopt;
    }
    const auto connect = reinterpret_cast<decltype(&xcb_connect)>(dlsym(xcb, "xcb_connect"));
    const auto disconnect = reinterpret_cast<decltype(&xcb_disconnect)>(dlsym(xcb, "xcb_disconnect"));
    const auto hasError = reinterpret_cast<decltype(&xcb_connection_has_error)>(dlsym(xcb, "xcb_connection_has_error"));
    const auto setup = reinterpret_cast<decltype(&xcb_get_setup)>(dlsym(xcb, "xcb_get_setup"));
    const auto roots = reinterpret_cast<decltype(&xcb_setup_roots_iterator)>(dlsym(xcb, "xcb_setup_roots_iterator"));
    const auto open = reinterpret_cast<decltype(&xcb_dri3_open)>(dlsym(dri3, "xcb_dri3_open"));
    const auto openReply = reinterpret_cast<decltype(&xcb_dri3_open_reply)>(dlsym(dri3, "xcb_dri3_open_reply"));
    const auto openReplyFiles = reinterpret_cast<decltype(&xcb_dri3_open_reply_fds)>(dlsym(dri3, "xcb_dri3_open_reply_fds"));
    if (!connect || !disconnect || !hasError || !setup || !roots || !open || !openReply || !openReplyFiles) {
        return std::nullopt;
    }
    // Never null: one that failed says so, and has to be let go of as well.
    const std::unique_ptr<xcb_connection_t, decltype(disconnect)> connection(connect(nullptr, nullptr), disconnect);
    if (hasError(connection.get())) {
        return std::nullopt;
    }
    const xcb_screen_iterator_t screen = roots(setup(connection.get()));
    if (screen.rem == 0) {
        return std::nullopt;
    }
    // A server without the extension, or far away, gives none.
    const std::unique_ptr<xcb_dri3_open_reply_t, decltype(&std::free)> reply(
        openReply(connection.get(), open(connection.get(), screen.data->root, 0), nullptr), &std::free
    );
    std::optional<dev_t> device;
    for (int index = 0; reply && index < reply->nfd; ++index) {
        const int file = openReplyFiles(connection.get(), reply.get())[index];
        struct stat status {};
        if (fstat(file, &status) == 0) {
            device = status.st_rdev;
        }
        close(file);
    }
    return device;
}
#elif defined(_WIN32)
/// The vendor of the adapter that Windows puts first: the desktop's, or the one its user chose for the application. The
/// loader lists the GPUs in the same order.
std::optional<uint32_t> firstVendor() {
    IDXGIFactory6 *factory = nullptr;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
        return std::nullopt;
    }
    std::optional<uint32_t> vendor;
    IDXGIAdapter1 *adapter = nullptr;
    if (SUCCEEDED(factory->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_UNSPECIFIED, IID_PPV_ARGS(&adapter)))) {
        DXGI_ADAPTER_DESC1 description{};
        if (SUCCEEDED(adapter->GetDesc1(&description)) && !(description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
            vendor = description.VendorId;
        }
        adapter->Release();
    }
    factory->Release();
    return vendor;
}
#endif

} // namespace

bool environmentChoosesDrivers() {
    for (const char *choice : {"DRI_PRIME", "MESA_VK_DEVICE_SELECT", "__NV_PRIME_RENDER_OFFLOAD", "VK_DRIVER_FILES", "VK_ICD_FILENAMES",
             "VK_ADD_DRIVER_FILES", "VK_LOADER_DRIVERS_SELECT", "VK_LOADER_DRIVERS_DISABLE"}) {
        if (std::getenv(choice)) {
            return true;
        }
    }
    return false;
}

#if defined(__linux__)
std::optional<DriverFilter> driversOfDevice(dev_t device) {
    const std::string number = std::to_string(major(device)) + ":" + std::to_string(minor(device));
    std::error_code error;
    const auto module = std::filesystem::read_symlink("/sys/dev/char/" + number + "/device/driver", error).filename();
    const auto only = [](const char *drivers) { return DriverFilter{"VK_LOADER_DRIVERS_SELECT", drivers}; };
    if (module == "amdgpu") {
        return only("*radeon*,*amd*");
    }
    if (module == "i915" || module == "xe") {
        return only("*intel*");
    }
    if (module == "nvidia") {
        return only("*nvidia*");
    }
    // Other GPUs come alone, so there is no driver to leave out.
    return std::nullopt;
}
#endif

std::optional<DriverFilter> driversOfVendor(uint32_t vendor) {
    constexpr uint32_t kNVIDIA = 0x10DE;
    if (vendor == kNVIDIA) {
        return std::nullopt;
    }
    return DriverFilter{"VK_LOADER_DRIVERS_DISABLE", "*nv-vk*"};
}

std::optional<DriverFilter> systemDrivers() {
    if (environmentChoosesDrivers()) {
        return std::nullopt;
    }
#if defined(LIGHTMORPH_XCB)
    const auto device = displayDevice();
    return device ? driversOfDevice(*device) : std::nullopt;
#elif defined(_WIN32)
    const auto vendor = firstVendor();
    return vendor ? driversOfVendor(*vendor) : std::nullopt;
#else
    return std::nullopt;
#endif
}

} // namespace lightmorph::vulkan
