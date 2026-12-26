//
//  Created by ktiays on 2026/9/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once
#import "include/LightmorphLayerContent.h"
#include "Scene/LayerContent.h"

@protocol LightmorphCppContentBridge <LightmorphLayerContent>
- (std::shared_ptr<lightmorph::LayerContent>)_cppContent;
- (instancetype)_initWithCppContent:(std::shared_ptr<lightmorph::LayerContent>)content;
@optional
/// Drops the textures of the rasterizer behind the protocol's direct rendering calls whose pixels
/// a frame that did not run was to write (`ContentRasterizer::discardUnrenderedTextures`).
- (void)_discardUnrenderedTextures;
@end

namespace lightmorph::bridge {
std::shared_ptr<lightmorph::LayerContent> content(id<LightmorphLayerContent> value);
id<LightmorphLayerContent> contentBridge(std::shared_ptr<lightmorph::LayerContent> value);
bool isBuiltInContent(id<LightmorphLayerContent> value);
void registerContentBridge(id<LightmorphLayerContent> bridge, const lightmorph::LayerContent *value);
void unregisterContentBridge(const lightmorph::LayerContent *value, id bridge);
} // namespace lightmorph::bridge
