//
//  Created by ktiays on 2026/9/18.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once
#import "include/LightmorphLayerOutput.h"
#import "include/LightmorphLayerOutputContent.h"
#include "Scene/LayerOutput.h"
@interface LightmorphLayerOutput ()
- (instancetype)_initWithCppOutput:(std::shared_ptr<lightmorph::LayerOutput>)output;
- (std::shared_ptr<lightmorph::LayerOutput>)_cppOutput;
@end
@interface LightmorphLayerOutputContent ()
- (instancetype)_initWithCppContent:(std::shared_ptr<lightmorph::LayerContent>)content;
- (std::shared_ptr<lightmorph::LayerContent>)_cppContent;
@end
