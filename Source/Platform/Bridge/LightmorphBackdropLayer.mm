//
//  Created by ktiays on 2026/9/6.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "include/LightmorphBackdropLayer.h"
#import "Bridge/LightmorphLayer+Private.h"
#include "Scene/BackdropLayer.h"

LightmorphBackdropGroupNamespace const LightmorphBackdropGroupNamespaceOwningContext = @"owningContext";
LightmorphBackdropGroupNamespace const LightmorphBackdropGroupNamespaceHostingNamespacedContext = @"hostingNamespacedContext";
LightmorphBackdropGroupNamespace const LightmorphBackdropGroupNamespaceGlobal = @"global";

@implementation LightmorphBackdropLayer {
    void (^_lumaChangedHandler)(CGFloat luma);
}

// Within the implementation, so that it reads the core layer.
static lightmorph::BackdropLayer *backdrop(LightmorphBackdropLayer *layer) {
    return static_cast<lightmorph::BackdropLayer *>(layer->_coreLayer.get());
}

- (instancetype)init {
    return [self _initWithCppLayer:std::make_shared<lightmorph::BackdropLayer>()];
}

- (NSString *)groupName {
    const auto &name = backdrop(self)->groupName();
    return name ? [[NSString alloc] initWithBytes:name->data() length:name->size() encoding:NSUTF8StringEncoding] : nil;
}

- (void)setGroupName:(NSString *)groupName {
    backdrop(self)->setGroupName(groupName
        ? std::optional<std::string>(std::string(groupName.UTF8String, [groupName lengthOfBytesUsingEncoding:NSUTF8StringEncoding]))
        : std::nullopt);
}

- (LightmorphBackdropGroupNamespace)groupNamespace {
    switch (backdrop(self)->groupNamespace()) {
        case lightmorph::BackdropGroupNamespace::hostingNamespacedContext:
            return LightmorphBackdropGroupNamespaceHostingNamespacedContext;
        case lightmorph::BackdropGroupNamespace::global:
            return LightmorphBackdropGroupNamespaceGlobal;
        case lightmorph::BackdropGroupNamespace::owningContext:
            break;
    }
    return LightmorphBackdropGroupNamespaceOwningContext;
}

- (void)setGroupNamespace:(LightmorphBackdropGroupNamespace)groupNamespace {
    auto value = lightmorph::BackdropGroupNamespace::owningContext;
    if ([groupNamespace isEqualToString:LightmorphBackdropGroupNamespaceHostingNamespacedContext]) {
        value = lightmorph::BackdropGroupNamespace::hostingNamespacedContext;
    } else if ([groupNamespace isEqualToString:LightmorphBackdropGroupNamespaceGlobal]) {
        value = lightmorph::BackdropGroupNamespace::global;
    }
    backdrop(self)->setGroupNamespace(value);
}

- (BOOL)isEnabled {
    return backdrop(self)->enabled();
}

- (void)setEnabled:(BOOL)enabled {
    backdrop(self)->setEnabled(enabled);
}

- (CGRect)backdropRect {
    const auto &rect = backdrop(self)->backdropRect();
    return CGRectMake(rect.origin.x, rect.origin.y, rect.size.width, rect.size.height);
}

- (void)setBackdropRect:(CGRect)backdropRect {
    backdrop(self)->setBackdropRect(
        {backdropRect.origin.x, backdropRect.origin.y, backdropRect.size.width, backdropRect.size.height});
}

- (CGFloat)marginWidth {
    return backdrop(self)->marginWidth();
}

- (void)setMarginWidth:(CGFloat)marginWidth {
    backdrop(self)->setMarginWidth(marginWidth);
}

- (CGFloat)zoom {
    return backdrop(self)->zoom();
}

- (void)setZoom:(CGFloat)zoom {
    backdrop(self)->setZoom(zoom);
}

- (CGFloat)updateRate {
    return backdrop(self)->updateRate();
}

- (void)setUpdateRate:(CGFloat)updateRate {
    backdrop(self)->setUpdateRate(updateRate);
}

- (CGFloat)lumaUpdateRate {
    return backdrop(self)->lumaUpdateRate();
}

- (void)setLumaUpdateRate:(CGFloat)lumaUpdateRate {
    backdrop(self)->setLumaUpdateRate(lumaUpdateRate);
}

- (CGRect)lumaSubrect {
    const auto &rect = backdrop(self)->lumaSubrect();
    return CGRectMake(rect.origin.x, rect.origin.y, rect.size.width, rect.size.height);
}

- (void)setLumaSubrect:(CGRect)lumaSubrect {
    backdrop(self)->setLumaSubrect(
        {lumaSubrect.origin.x, lumaSubrect.origin.y, lumaSubrect.size.width, lumaSubrect.size.height}
    );
}

- (void (^)(CGFloat))lumaChangedHandler {
    return _lumaChangedHandler;
}

- (void)setLumaChangedHandler:(void (^)(CGFloat))lumaChangedHandler {
    _lumaChangedHandler = [lumaChangedHandler copy];
    if (_lumaChangedHandler) {
        void (^copied)(CGFloat) = _lumaChangedHandler;
        backdrop(self)->setLumaChangedHandler([copied](double luma) {
            copied((CGFloat)luma);
        });
    } else {
        backdrop(self)->setLumaChangedHandler(nullptr);
    }
}

#define LIGHTMORPH_BACKDROP_FLAG(getter, setter, core)                                                            \
    -(BOOL)getter {                                                                                        \
        return backdrop(self)->core();                                                                     \
    }                                                                                                      \
    -(void)setter : (BOOL)value {                                                                          \
        backdrop(self)->setter(value);                                                                     \
    }

LIGHTMORPH_BACKDROP_FLAG(tracksLuma, setTracksLuma, tracksLuma)
LIGHTMORPH_BACKDROP_FLAG(captureOnly, setCaptureOnly, captureOnly)
LIGHTMORPH_BACKDROP_FLAG(allowsInPlaceFiltering, setAllowsInPlaceFiltering, allowsInPlaceFiltering)
LIGHTMORPH_BACKDROP_FLAG(reducesCaptureBitDepth, setReducesCaptureBitDepth, reducesCaptureBitDepth)
LIGHTMORPH_BACKDROP_FLAG(ignoresScreenClip, setIgnoresScreenClip, ignoresScreenClip)
LIGHTMORPH_BACKDROP_FLAG(preallocatesScreenArea, setPreallocatesScreenArea, preallocatesScreenArea)
LIGHTMORPH_BACKDROP_FLAG(disableFilterCache, setDisableFilterCache, disableFilterCache)
LIGHTMORPH_BACKDROP_FLAG(inverseMeshed, setInverseMeshed, inverseMeshed)
LIGHTMORPH_BACKDROP_FLAG(sourceSublayerDefinesBounds, setSourceSublayerDefinesBounds, sourceSublayerDefinesBounds)

#undef LIGHTMORPH_BACKDROP_FLAG

- (CGFloat)scale {
    return backdrop(self)->scale();
}

- (void)setScale:(CGFloat)scale {
    backdrop(self)->setScale(scale);
}

@end
