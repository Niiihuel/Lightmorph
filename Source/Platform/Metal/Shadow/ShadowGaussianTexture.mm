//
//  Created by ktiays on 2026/10/7.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Metal/Shadow/ShadowGaussianTexture.h"
#include "Diagnostics/Diagnostics.h"
#include "Rendering/Shadow/ShadowGaussianLevels.h"
#include <cstdint>

namespace lightmorph::metal {

id<MTLTexture> createShadowGaussianTexture(id<MTLDevice> device) {
    using lightmorph::rendering::kShadowGaussianLevelCount;
    using lightmorph::rendering::kShadowGaussianSize;
    MTLTextureDescriptor *descriptor =
        [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR8Unorm
                                                           width:kShadowGaussianSize
                                                          height:kShadowGaussianSize
                                                       mipmapped:YES];
    descriptor.mipmapLevelCount = kShadowGaussianLevelCount;
    descriptor.storageMode = MTLStorageModeShared;
    descriptor.usage = MTLTextureUsageShaderRead;
    id<MTLTexture> texture = [device newTextureWithDescriptor:descriptor];
    if (!texture) {
        LIGHTMORPH_REPORT_ERROR("Unable to allocate the shadow Gaussian lookup texture");
        return nil;
    }
    texture.label = @"Lightmorph Shadow Gaussian Lookup";
    const auto &levels = lightmorph::rendering::shadowGaussianLevels();
    size_t offset = 0;
    for (NSUInteger level = 0, side = kShadowGaussianSize; level < kShadowGaussianLevelCount; ++level, side >>= 1) {
        [texture replaceRegion:MTLRegionMake2D(0, 0, side, side)
                   mipmapLevel:level
                     withBytes:levels.data() + offset
                   bytesPerRow:side];
        offset += side * side;
    }
    return texture;
}

} // namespace lightmorph::metal
