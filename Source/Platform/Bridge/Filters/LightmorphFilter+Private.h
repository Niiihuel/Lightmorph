//
//  Created by ktiays on 2026/9/6.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "include/LightmorphFilter.h"
#include "Metal/Filters/FilterInputs.h"
#import "Bridge/LightmorphContentEncodingBridge.h"

NS_ASSUME_NONNULL_BEGIN

@interface LightmorphFilterInputs () {
@package
    lightmorph::metal::FilterInputs _cppInputs;
}

- (lightmorph::metal::FilterInputs &)_cppFilterInputs;
- (instancetype)initWithResult:(LightmorphLayerRenderContent *)result;
- (void)_setSource:(LightmorphLayerRenderContent *)source forLayer:(LightmorphLayer *)layer;

@end

// An external filter's result keeps the texture it returned; the renderer registers it as a
// surface when the filter pass hands it back (`AppleFilterPass`).
@interface LightmorphFilterOutput () {
@package
    id<MTLTexture> _texture;
    lightmorph::ContentEncoding _encoding;
}
@end

NS_ASSUME_NONNULL_END
