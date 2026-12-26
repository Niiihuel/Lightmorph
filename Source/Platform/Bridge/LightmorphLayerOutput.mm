//
//  Created by ktiays on 2026/9/18.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "Bridge/LightmorphLayerOutput+Private.h"
#import "Bridge/LightmorphLayer+Private.h"
#import "Bridge/Contents/LightmorphLayerContentBridge.h"
@implementation LightmorphLayerOutput {
    std::shared_ptr<lightmorph::LayerOutput> _coreOutput;
}
- (instancetype)initWithSourceLayer:(LightmorphLayer *)source updateMode:(LightmorphLayerOutputUpdateMode)mode {
    self = [super init];
    if (self) {
        _coreOutput = std::make_shared<lightmorph::LayerOutput>([source _cppLayer], static_cast<lightmorph::LayerOutputUpdateMode>(mode));
    }
    return self;
}
- (instancetype)_initWithCppOutput:(std::shared_ptr<lightmorph::LayerOutput>)output {
    self = [super init];
    if (self) {
        _coreOutput = std::move(output);
    }
    return self;
}
- (std::shared_ptr<lightmorph::LayerOutput>)_cppOutput { return _coreOutput; }
- (LightmorphLayer *)sourceLayer { return [LightmorphLayer _bridgeForCppLayer:_coreOutput->sourceLayer()]; }
- (LightmorphLayerOutputUpdateMode)updateMode { return static_cast<LightmorphLayerOutputUpdateMode>(_coreOutput->updateMode()); }
- (void)requestUpdate { _coreOutput->requestUpdate(); }
@end

@implementation LightmorphLayerOutputContent {
    std::shared_ptr<lightmorph::LayerOutputContent> _coreContent;
    LightmorphLayerOutput *_output;
}
- (instancetype)initWithOutput:(LightmorphLayerOutput *)output {
    self = [super init];
    if (self) {
        _output = output;
        _coreContent = std::make_shared<lightmorph::LayerOutputContent>([output _cppOutput]);
        lightmorph::bridge::registerContentBridge(self, _coreContent.get());
    }
    return self;
}
- (instancetype)_initWithCppContent:(std::shared_ptr<lightmorph::LayerContent>)content {
    self = [super init];
    if (self) {
        _coreContent = std::static_pointer_cast<lightmorph::LayerOutputContent>(std::move(content));
        _output = [[LightmorphLayerOutput alloc] _initWithCppOutput:_coreContent->output()];
        lightmorph::bridge::registerContentBridge(self, _coreContent.get());
    }
    return self;
}
- (void)dealloc {
    lightmorph::bridge::unregisterContentBridge(_coreContent.get(), self);
}
- (LightmorphLayerOutput *)output { return _output; }
- (std::shared_ptr<lightmorph::LayerContent>)_cppContent { return _coreContent; }
- (CGSize)contentSizeForRenderScale:(CGFloat)scale {
    const auto size = _coreContent->contentSize(scale);
    return CGSizeMake(size.width, size.height);
}
- (BOOL)renderContentToTexture:(id<MTLTexture>)texture atlasRect:(CGRect)rect inContext:(LightmorphRenderContext *)context {
    return NO;
}
@end
