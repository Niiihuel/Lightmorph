//
//  Created by niihuel on 2026/12/31.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#pragma once
#include <string>
#include <sys/types.h>

struct wl_display;

namespace lightmorph::wayland {

/// The Vulkan drivers of the GPU the compositor draws with, as `VK_LOADER_DRIVERS_SELECT` takes them. Making an instance
/// loads every driver otherwise, and NVIDIA's wakes its GPU for it: 2.6 seconds, on a laptop that draws with another.
/// Empty when the compositor does not tell, its GPU is of no known driver, or the environment chooses one.
std::string compositorDrivers(wl_display *display);

/// The same for the GPU of a device file.
std::string vulkanDrivers(dev_t device);

} // namespace lightmorph::wayland
