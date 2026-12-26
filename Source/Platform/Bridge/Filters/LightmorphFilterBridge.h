//
//  Created by ktiays on 2026/9/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once
#import "include/LightmorphFilter.h"
#include "Scene/Filter.h"

namespace lightmorph::bridge {
/// The Core model of an Objective-C filter: a built-in filter's own model, otherwise a new
/// forwarding model over the external object.
std::shared_ptr<lightmorph::Filter> filter(id<LightmorphFilter> value);
/// The Objective-C object of a Core filter: the external object it forwards to, the live wrapper
/// of a built-in model, or a new wrapper; nil for a model with no Objective-C class.
id<LightmorphFilter> filterBridge(std::shared_ptr<lightmorph::Filter> value);
/// YES for the exact classes of the filters the engine ships; a subclass is an external filter.
bool isBuiltInFilter(id<LightmorphFilter> value);
void registerFilterBridge(id<LightmorphFilter> bridge, const lightmorph::Filter *value);
void unregisterFilterBridge(const lightmorph::Filter *value, id bridge);
} // namespace lightmorph::bridge
