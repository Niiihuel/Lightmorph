//
//  Created by ktiays on 2026/11/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include "Vulkan/Contents/ContentRasterizer.h"
#include <memory>

namespace lightmorph::vulkan {

/// Factory matching and creating a `vulkan::ContentRasterizer` for a `lightmorph::LayerContent` model type.
struct ContentRasterizerFactory {
    bool (*matches)(const lightmorph::LayerContent &content) = nullptr;
    std::shared_ptr<ContentRasterizer> (*create)(const std::shared_ptr<lightmorph::LayerContent> &content) = nullptr;
    bool frozenInput = false;
};

template <typename Model>
bool matchesContent(const lightmorph::LayerContent &content) {
    return dynamic_cast<const Model *>(&content) != nullptr;
}

std::shared_ptr<ContentRasterizer> rasterizerForContent(const std::shared_ptr<lightmorph::LayerContent> &content);

void registerContentRasterizerFactory(ContentRasterizerFactory factory);

bool registeredContentRasterizerFactoriesAcceptFrozenInput();

} // namespace lightmorph::vulkan
