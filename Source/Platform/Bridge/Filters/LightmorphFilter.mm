//
//  Created by ktiays on 2026/9/6.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "Bridge/Filters/LightmorphFilter+Private.h"
#import "Bridge/LightmorphLayer+Private.h"
#import "Bridge/LightmorphLayerRenderContent+Private.h"

NSNotificationName const LightmorphFilterDidChangeNotification = @"LightmorphFilterDidChangeNotification";

@implementation LightmorphFilterInputs {
    LightmorphLayerRenderContent *_resultBridge;
    // Retain the public wrappers associated with C++ bindings; this is not the lookup authority.
    std::unordered_map<const lightmorph::Layer *, std::pair<LightmorphLayer *, LightmorphLayerRenderContent *>> _sourceBridges;
}

- (instancetype)initWithResult:(LightmorphLayerRenderContent *)result {
    self = [super init];
    if (self) {
        _cppInputs.result = result ? [result _cppRenderContent] : nullptr;
        _resultBridge = result;
    }
    return self;
}

- (lightmorph::metal::FilterInputs &)_cppFilterInputs {
    return _cppInputs;
}

- (LightmorphLayerRenderContent *)result {
    if ((_resultBridge ? [_resultBridge _cppRenderContent] : nullptr) != _cppInputs.result) {
        _resultBridge = _cppInputs.result ? [[LightmorphLayerRenderContent alloc] _initWithCppContent:_cppInputs.result] : nil;
    }
    return _resultBridge;
}

- (void)_setSource:(LightmorphLayerRenderContent *)source forLayer:(LightmorphLayer *)layer {
    if (!layer) {
        return;
    }
    auto coreLayer = [layer _cppLayer];
    _cppInputs.setSource(source ? [source _cppRenderContent] : nullptr, coreLayer);
    if (source) {
        _sourceBridges[coreLayer.get()] = {layer, source};
    } else {
        _sourceBridges.erase(coreLayer.get());
    }
}

- (LightmorphLayerRenderContent *)sourceForLayer:(LightmorphLayer *)layer {
    if (!layer) {
        return nil;
    }
    auto coreLayer = [layer _cppLayer];
    auto source = _cppInputs.sourceForLayer(coreLayer);
    if (!source) {
        _sourceBridges.erase(coreLayer.get());
        return nil;
    }
    auto &bridge = _sourceBridges[coreLayer.get()];
    if (!bridge.second || [bridge.second _cppRenderContent] != source) {
        bridge = {layer, [[LightmorphLayerRenderContent alloc] _initWithCppContent:source]};
    }
    return bridge.second;
}

@end

@implementation LightmorphFilterOutput

+ (instancetype)outputWithTexture:(id<MTLTexture>)texture encoding:(LightmorphContentEncoding)encoding {
    LightmorphFilterOutput *output = [[self alloc] init];
    output->_texture = texture;
    output->_encoding = lightmorph::bridge::cppEncoding(encoding);
    return output;
}

- (id<MTLTexture>)texture {
    return _texture;
}

- (LightmorphContentEncoding)encoding {
    return lightmorph::bridge::objcEncoding(_encoding);
}

@end
