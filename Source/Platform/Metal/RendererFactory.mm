//
//  Created by ktiays on 2026/9/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Metal/LayerRenderer.h"

namespace lightmorph::metal {

std::unique_ptr<LayerRenderer> LayerRenderer::create() {
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    if (!device) {
        return nullptr;
    }
    return std::make_unique<LayerRenderer>(device);
}

} // namespace lightmorph::metal
