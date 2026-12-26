//
//  Created by ktiays on 2026/11/15.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "include/LightmorphLuminanceColorMapFilter.h"
#import "Bridge/Contents/LightmorphAppleImageSource.h"
#import "Bridge/Filters/LightmorphBuiltInFilter+Private.h"
#import "Bridge/LightmorphValueBridge.h"
#include "Scene/LuminanceColorMapFilter.h"

@implementation LightmorphLuminanceColorMapFilter

- (instancetype)init {
    return [self _initWithCppFilter:std::make_shared<lightmorph::LuminanceColorMapFilter>()];
}

- (lightmorph::LuminanceColorMapFilter &)_luminanceColorMap {
    return static_cast<lightmorph::LuminanceColorMapFilter &>([self _model]);
}

- (CGImageRef _Nullable)colorMap {
    const auto source = std::dynamic_pointer_cast<const lightmorph::bridge::AppleImageSource>([self _luminanceColorMap].colorMap());
    return source ? source->image() : nullptr;
}

- (void)setColorMap:(CGImageRef _Nullable)colorMap {
    [self _luminanceColorMap].setColorMap(colorMap ? std::make_shared<lightmorph::bridge::AppleImageSource>(colorMap) : nullptr);
}

- (CGFloat)amount {
    return [self _luminanceColorMap].amount();
}

- (void)setAmount:(CGFloat)value {
    [self _luminanceColorMap].setAmount(value);
}

- (CGFloat)overlayOpacity {
    return [self _luminanceColorMap].overlayOpacity();
}

- (void)setOverlayOpacity:(CGFloat)value {
    [self _luminanceColorMap].setOverlayOpacity(value);
}

- (CGFloat)addWhite {
    return [self _luminanceColorMap].addWhite();
}

- (void)setAddWhite:(CGFloat)value {
    [self _luminanceColorMap].setAddWhite(value);
}

- (LightmorphColor)addColor {
    return lightmorph::bridge::objcColor([self _luminanceColorMap].addColor().value_or(lightmorph::Color{}));
}

- (void)setAddColor:(LightmorphColor)value {
    [self _luminanceColorMap].setAddColor(lightmorph::bridge::cppColor(value));
}

- (BOOL)usesAddColor {
    return [self _luminanceColorMap].addColor().has_value();
}

- (void)setUsesAddColor:(BOOL)usesAddColor {
    if (!usesAddColor) {
        [self _luminanceColorMap].setAddColor(std::nullopt);
    } else if (![self _luminanceColorMap].addColor().has_value()) {
        [self _luminanceColorMap].setAddColor(lightmorph::Color{});
    }
}

@end
