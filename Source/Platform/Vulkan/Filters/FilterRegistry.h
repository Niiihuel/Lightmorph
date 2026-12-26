//
//  Created by ktiays on 2026/11/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include "Vulkan/Filters/FilterPass.h"
#include <memory>

namespace lightmorph::vulkan {

/// Factory matching and creating a `vulkan::FilterPass` for a `lightmorph::Filter` model type.
struct FilterPassFactory {
    bool (*matches)(const lightmorph::Filter &filter) = nullptr;
    std::unique_ptr<FilterPass> (*create)(const lightmorph::Filter &filter) = nullptr;
    bool frozenInput = false;
};

template <typename Model>
bool matchesFilter(const lightmorph::Filter &filter) {
    return dynamic_cast<const Model *>(&filter) != nullptr;
}

std::unique_ptr<FilterPass> filterPassForFilter(const lightmorph::Filter &filter);

void registerFilterPassFactory(FilterPassFactory factory);

bool registeredFilterPassFactoriesAcceptFrozenInput();

} // namespace lightmorph::vulkan
