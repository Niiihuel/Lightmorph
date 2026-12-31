//
//  Created by niihuel on 2026/12/31.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#pragma once
#include "Vulkan/SystemDrivers.h"

struct wl_display;

namespace lightmorph::wayland {

/// `vulkan::systemDrivers`, where the compositor says which GPU it draws with. None when it does not.
std::optional<vulkan::DriverFilter> compositorDrivers(wl_display *display);

} // namespace lightmorph::wayland
