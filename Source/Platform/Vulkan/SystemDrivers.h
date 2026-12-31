//
//  Created by niihuel on 2026/12/31.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <sys/types.h>

namespace lightmorph::vulkan {

/// A variable of the environment that keeps the Vulkan loader from loading some drivers, and its value: globs over the
/// names of their manifests. Making an instance, or asking for its extensions, loads every driver otherwise, and
/// NVIDIA's wakes its GPU for it: 2.6 seconds, on a laptop that draws with another.
struct DriverFilter {
    const char *variable;
    std::string drivers;

    bool operator==(const DriverFilter &) const = default;
};

/// Leaves only the drivers of the GPU the system draws with, asking the X server or Windows. On Wayland the compositor
/// tells: `wayland::compositorDrivers`. None when the system does not say, or the environment chooses a GPU or a driver.
std::optional<DriverFilter> systemDrivers();

/// Whether the environment chooses a GPU or a driver, which no filter may hide.
bool environmentChoosesDrivers();

#if defined(__linux__)
/// For the GPU of a device file.
std::optional<DriverFilter> driversOfDevice(dev_t device);
#endif

/// For the GPU of a PCI vendor on Windows, where not every driver has a documented name: it leaves out only NVIDIA's.
std::optional<DriverFilter> driversOfVendor(uint32_t vendor);

} // namespace lightmorph::vulkan
