//
//  Created by niihuel on 2026/12/28.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#pragma once

namespace lightmorph::vulkan {

/// Whether execution objects created on the calling thread may read only frozen state: true on
/// a render thread (`RenderThread`), where the registries skip factories that do not declare
/// `frozenInput`.
bool requiresFrozenInput();

/// Reports registering a factory without frozen-input support while a render thread exists as
/// misuse: the objects it executes are not drawn there.
void checkFactoryRegistration(bool frozenInput, const char *registry);

/// Whether every factory registered with the filter and content registries declares frozen-input
/// support: hosts draw on a `RenderThread` only then.
bool registeredFactoriesAcceptFrozenInput();

} // namespace lightmorph::vulkan
