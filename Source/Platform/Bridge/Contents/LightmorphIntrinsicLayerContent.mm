//
//  Created by ktiays on 2026/9/13.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "Bridge/Contents/LightmorphIntrinsicLayerContent.h"
#import "Bridge/LightmorphRenderContext+Private.h"
#include "Metal/Contents/ContentRegistry.h"

@implementation LightmorphIntrinsicLayerContent {
    std::shared_ptr<lightmorph::LayerContent> _content;
    /// The rasterizer behind the protocol's rendering callbacks; the renderer executes the content
    /// through its own rasterizer.
    std::shared_ptr<lightmorph::metal::ContentRasterizer> _rasterizer;
}

- (instancetype)_initWithCppContent:(std::shared_ptr<lightmorph::LayerContent>)content {
    self = [super init];
    if (self) {
        _content = std::move(content);
        lightmorph::bridge::registerContentBridge(self, _content.get());
    }
    return self;
}

- (void)dealloc {
    lightmorph::bridge::unregisterContentBridge(_content.get(), self);
}

- (std::shared_ptr<lightmorph::LayerContent>)_cppContent {
    return _content;
}

- (lightmorph::metal::ContentRasterizer &)_contentRasterizer {
    if (!_rasterizer) {
        _rasterizer = lightmorph::metal::rasterizerForContent(_content);
    }
    return *_rasterizer;
}

- (LightmorphRenderState)lightmorph_preparationState {
    return static_cast<LightmorphRenderState>(_content->preparationState());
}

- (CGSize)contentSizeForRenderScale:(CGFloat)renderScale {
    const auto size = _content->contentSize(renderScale);
    return CGSizeMake(size.width, size.height);
}

- (BOOL)renderContentToTexture:(id<MTLTexture>)texture atlasRect:(CGRect)atlasRect inContext:(LightmorphRenderContext *)context {
    return [self _contentRasterizer].render(texture, atlasRect, [context _cppRenderContext]);
}

@end
