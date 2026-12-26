//
//  Created by ktiays on 2025/10/31.
//  Copyright (c) 2025 ktiays. All rights reserved.
//

#import "Bridge/LightmorphLayerRenderContent+Private.h"
#import "Bridge/LightmorphLayer+Private.h"

@implementation LightmorphLayerRenderContent

- (instancetype)init {
    return [self _initWithCppContent:std::make_shared<lightmorph::metal::RenderContent>()];
}

- (instancetype)_initWithCppContent:(std::shared_ptr<lightmorph::metal::RenderContent>)content {
    self = [super init];
    if (self) {
        _cppContent = std::move(content);
    }
    return self;
}

- (id)copyWithZone:(NSZone *)zone {
    LightmorphLayerRenderContent *copy = [[LightmorphLayerRenderContent allocWithZone:zone] init];
    *copy->_cppContent = *_cppContent;
    return copy;
}

- (void)_setLayer:(LightmorphLayer *)layer {
    _cppContent->layer = layer ? [layer _cppLayer] : nullptr;
}

- (std::shared_ptr<lightmorph::metal::RenderContent>)_cppRenderContent {
    return _cppContent;
}

- (LightmorphLayer *)layer {
    const auto layer = _cppContent->layer.lock();
    return layer ? [LightmorphLayer _existingBridgeForCppLayer:layer.get()] : nil;
}

- (id<MTLTexture>)texture {
    return lightmorph::metal::texture(_cppContent->surface);
}

- (CGRect)frame {
    return lightmorph::metal::rect(_cppContent->frame);
}

- (CGFloat)opacity {
    return _cppContent->opacity;
}

- (CGRect)atlasRect {
    return lightmorph::metal::rect(_cppContent->atlasRect);
}

- (CGRect)sampleRect {
    return lightmorph::metal::rect(_cppContent->sampleRect);
}

- (LightmorphContentEncoding)encoding {
    return lightmorph::bridge::objcEncoding(_cppContent->encoding);
}

- (LightmorphSubcontentRegion)regionWithRenderScale:(CGFloat)renderScale {
    return lightmorph::metal::contentRegion(*_cppContent, renderScale);
}

@end
