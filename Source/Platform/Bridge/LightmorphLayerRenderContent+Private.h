//
//  Created by ktiays on 2025/11/8.
//  Copyright (c) 2025 ktiays. All rights reserved.
//

#include <simd/simd.h>
#include "Metal/RenderContent.h"
#import "Bridge/LightmorphContentEncodingBridge.h"

#import "include/LightmorphLayerRenderContent.h"
#import "include/LightmorphLayer.h"
#import "Bridge/LightmorphRenderState.h"

NS_ASSUME_NONNULL_BEGIN

/// A render content expressed for a filter pass: frame in target pixels, source rects in source
/// texels, and the source-to-target pixel scale per axis. Both `framePixel*` and `sourcePixel*`
/// shrink by the same factor under clip cropping, so the scale is invariant under cropping and
/// independent of texture allocation sizes.
using LightmorphSubcontentRegion = lightmorph::metal::SubcontentRegion;

@interface LightmorphLayerRenderContent () {
@package
    std::shared_ptr<lightmorph::metal::RenderContent> _cppContent;
}

- (instancetype)_initWithCppContent:(std::shared_ptr<lightmorph::metal::RenderContent>)content;
- (void)_setLayer:(LightmorphLayer *)layer;
- (std::shared_ptr<lightmorph::metal::RenderContent>)_cppRenderContent;
- (LightmorphSubcontentRegion)regionWithRenderScale:(CGFloat)renderScale;

@end

NS_ASSUME_NONNULL_END
