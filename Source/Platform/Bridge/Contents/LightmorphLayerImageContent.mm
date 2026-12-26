//
//  Created by ktiays on 2025/10/29.
//  Copyright (c) 2025 ktiays. All rights reserved.
//

#import "include/LightmorphLayerImageContent.h"
#import "Bridge/Contents/LightmorphAppleImageSource.h"
#import "Bridge/Contents/LightmorphLayerContent+Private.h"
#import "Bridge/Contents/LightmorphLayerContentBridge.h"
#import "Bridge/LightmorphRenderContext+Private.h"
#include "Scene/ImageContent.h"
#include "Metal/Contents/ContentRegistry.h"
#include <algorithm>
#include <cmath>

@interface LightmorphLayerImageContent () <LightmorphCppContentBridge>
@end

@implementation LightmorphLayerImageContent {
    std::shared_ptr<lightmorph::ImageContent> _content;
    /// The rasterizer behind the protocol's direct rendering calls; the renderer executes this
    /// content through its own rasterizer.
    std::shared_ptr<lightmorph::metal::ContentRasterizer> _rasterizer;
}
- (instancetype)init {
    return [self initWithCGImage:nullptr];
}
- (instancetype)initWithCGImage:(CGImageRef)image {
    return [self _initWithCppContent:std::make_shared<lightmorph::ImageContent>(image ? std::make_shared<lightmorph::bridge::AppleImageSource>(image) : nullptr)];
}
- (instancetype)_initWithCppContent:(std::shared_ptr<lightmorph::LayerContent>)content {
    self = [super init];
    if (self) {
        _content = std::dynamic_pointer_cast<lightmorph::ImageContent>(content);
        lightmorph::bridge::registerContentBridge(self, _content.get());
        __weak LightmorphLayerImageContent *weakSelf = self;
        _content->addChangeObserver((__bridge const void *)self, [weakSelf](bool layoutOnly) {
            LightmorphLayerImageContent *bridge = weakSelf;
            if (bridge) {
                [[NSNotificationCenter defaultCenter] postNotificationName:LightmorphLayerContentDidChangeNotification object:bridge
                                                                 userInfo:layoutOnly ? @{LightmorphContentLayoutOnlyKey: @YES} : nil];
            }
        });
    }
    return self;
}
- (void)dealloc {
    lightmorph::bridge::unregisterContentBridge(_content.get(), self);
    _content->removeChangeObserver((__bridge const void *)self);
}
- (std::shared_ptr<lightmorph::LayerContent>)_cppContent {
    return _content;
}
- (CGFloat)scale {
    return _content->scale();
}
- (void)setScale:(CGFloat)scale {
    _content->setScale(scale);
}
- (CGSize)contentSizeForRenderScale:(CGFloat)scale {
    const auto size = _content->contentSize(scale);
    return CGSizeMake(size.width, size.height);
}
- (CGSize)rasterSizeForRenderScale:(CGFloat)scale {
    const auto size = _content->rasterSize(scale);
    return CGSizeMake(size.width, size.height);
}
- (lightmorph::metal::ContentRasterizer &)_contentRasterizer {
    if (!_rasterizer) {
        _rasterizer = lightmorph::metal::rasterizerForContent(_content);
    }
    return *_rasterizer;
}
- (BOOL)renderContentToTexture:(id<MTLTexture>)texture atlasRect:(CGRect)rect inContext:(LightmorphRenderContext *)context {
    return [self _contentRasterizer].render(texture, rect, [context _cppRenderContext]);
}
- (id<MTLTexture>)standaloneTextureForTargetPixelSize:(CGSize)size inContext:(LightmorphRenderContext *)context {
    return [self _contentRasterizer].standaloneTexture(size, [context _cppRenderContext]);
}
- (void)_discardUnrenderedTextures {
    if (_rasterizer) {
        _rasterizer->discardUnrenderedTextures();
    }
}
- (NSString *)description {
    auto source = std::dynamic_pointer_cast<const lightmorph::bridge::AppleImageSource>(_content->source());
    return [NSString stringWithFormat:@"<LightmorphLayerImageContent: %p; %@; scale %.2f>", self, source ? source->image() : nullptr, _content->scale()];
}
@end
