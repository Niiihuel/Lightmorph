//
//  Created by ktiays on 2026/11/14.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "include/LightmorphLayerEncodedContent.h"
#import "Bridge/Contents/LightmorphLayerContent+Private.h"
#import "Bridge/Contents/LightmorphLayerContentBridge.h"
#include "Metal/Contents/ContentEncoder.h"
#include "Metal/PixelFormat.h"
#include "Scene/EncodedContent.h"

@interface LightmorphLayerEncodedContent () <LightmorphCppContentBridge>
@end

@implementation LightmorphLayerEncodedContent {
    std::shared_ptr<lightmorph::EncodedContent> _content;
}

+ (void)registerEncoderWithIdentifier:(NSString *)identifier
                               device:(id<MTLDevice>)device
                             textures:(NSArray<id<MTLTexture>> *)textures
                              handler:(LightmorphContentEncoderHandler)handler {
    lightmorph::metal::ContentEncoder encoder;
    for (id<MTLTexture> texture in textures) {
        encoder.textures.push_back(texture);
    }
    LightmorphContentEncoderHandler copied = [handler copy];
    encoder.encode = [copied](const lightmorph::metal::ContentEncoderArguments &arguments) {
        NSData *parameters = [NSData dataWithBytes:arguments.parameters->data() length:arguments.parameters->size()];
        copied(arguments.encoder, arguments.width, arguments.height, arguments.pixelFormat, parameters);
    };
    lightmorph::metal::registerContentEncoder(device, identifier.UTF8String, std::move(encoder));
}

+ (void)unregisterEncoderWithIdentifier:(NSString *)identifier device:(id<MTLDevice>)device {
    lightmorph::metal::unregisterContentEncoder(device, identifier.UTF8String);
}

- (instancetype)initWithEncoder:(NSString *)encoder {
    return [self _initWithCppContent:std::make_shared<lightmorph::EncodedContent>(encoder.UTF8String)];
}

- (instancetype)_initWithCppContent:(std::shared_ptr<lightmorph::LayerContent>)content {
    self = [super init];
    if (self) {
        _content = std::static_pointer_cast<lightmorph::EncodedContent>(std::move(content));
        lightmorph::bridge::registerContentBridge(self, _content.get());
        __weak LightmorphLayerEncodedContent *weakSelf = self;
        _content->addChangeObserver((__bridge const void *)self, [weakSelf](bool layoutOnly) {
            LightmorphLayerEncodedContent *bridge = weakSelf;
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

- (NSString *)encoder {
    return [NSString stringWithUTF8String:_content->encoder().c_str()];
}

- (MTLPixelFormat)pixelFormat {
    return lightmorph::metal::pixelFormat(_content->pixelFormat());
}

- (void)setPixelFormat:(MTLPixelFormat)pixelFormat {
    _content->setPixelFormat(lightmorph::metal::corePixelFormat(pixelFormat));
}

- (BOOL)isOpaque {
    return _content->alpha() == lightmorph::EncodedContentAlpha::Opaque;
}

- (void)setOpaque:(BOOL)opaque {
    _content->setAlpha(opaque ? lightmorph::EncodedContentAlpha::Opaque : lightmorph::EncodedContentAlpha::Premultiplied);
}

- (CGSize)drawableSize {
    const auto &size = _content->pixelSize();
    return size ? CGSizeMake(size->width, size->height) : CGSizeZero;
}

- (void)setDrawableSize:(CGSize)drawableSize {
    if (CGSizeEqualToSize(drawableSize, CGSizeZero)) {
        _content->setPixelSize(std::nullopt);
    } else {
        _content->setPixelSize(lightmorph::Size{drawableSize.width, drawableSize.height});
    }
}

- (CGFloat)scale {
    return _content->scale();
}

- (void)setScale:(CGFloat)scale {
    _content->setScale(scale);
}

- (NSData *)parameters {
    const auto &block = _content->parameters();
    return block ? [NSData dataWithBytes:block->data() length:block->size()] : [NSData data];
}

- (void)setParameters:(NSData *)parameters {
    _content->setParameters(parameters.bytes, parameters.length);
}

- (CGSize)contentSizeForRenderScale:(CGFloat)scale {
    const auto size = _content->contentSize(scale);
    return CGSizeMake(size.width, size.height);
}

/// An encoded content is drawn by its render task, never into a slot.
- (BOOL)renderContentToTexture:(id<MTLTexture>)texture atlasRect:(CGRect)rect inContext:(LightmorphRenderContext *)context {
    return NO;
}

@end
