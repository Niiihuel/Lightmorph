//
//  Created by ktiays on 2026/2/3.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "include/LightmorphGlassBackgroundFilter.h"
#import "Bridge/Filters/LightmorphBuiltInFilter+Private.h"
#import "Bridge/LightmorphLayer+Private.h"
#import "Bridge/LightmorphValueBridge.h"
#include "Scene/GlassBackgroundFilter.h"

@implementation LightmorphGlassBackgroundFilter {
    LightmorphSDFLayer *_shapeBridge;
}

- (instancetype)init {
    return [self _initWithCppFilter:std::make_shared<lightmorph::GlassBackgroundFilter>()];
}

- (lightmorph::GlassBackgroundFilter &)_glass {
    return static_cast<lightmorph::GlassBackgroundFilter &>([self _model]);
}

- (LightmorphSDFLayer *)shape {
    const auto shape = [self _glass].shape();
    if (!shape) {
        _shapeBridge = nil;
    } else if ([_shapeBridge _cppLayer] != shape) {
        _shapeBridge = (LightmorphSDFLayer *)[LightmorphLayer _bridgeForCppLayer:shape];
    }
    return _shapeBridge;
}

- (void)setShape:(LightmorphSDFLayer *)value {
    if ([self _glass].setShape(value ? std::dynamic_pointer_cast<lightmorph::SDFLayer>([value _cppLayer]) : nullptr)) {
        _shapeBridge = value;
    }
}

- (LightmorphGlassHighlightResponse)keyFillHighlight {
    return lightmorph::bridge::objcConfiguration([self _glass].keyFillHighlight());
}

- (void)setKeyFillHighlight:(LightmorphGlassHighlightResponse)value {
    [self _glass].setKeyFillHighlight(lightmorph::bridge::cppConfiguration(value));
}

- (LightmorphGlassInnerRefraction)innerRefraction {
    return lightmorph::bridge::objcConfiguration([self _glass].innerRefraction());
}

- (void)setInnerRefraction:(LightmorphGlassInnerRefraction)value {
    [self _glass].setInnerRefraction(lightmorph::bridge::cppConfiguration(value));
}

- (LightmorphGlassOuterRefraction)outerRefraction {
    return lightmorph::bridge::objcConfiguration([self _glass].outerRefraction());
}

- (void)setOuterRefraction:(LightmorphGlassOuterRefraction)value {
    [self _glass].setOuterRefraction(lightmorph::bridge::cppConfiguration(value));
}

- (LightmorphGlassBlur)blur {
    return lightmorph::bridge::objcConfiguration([self _glass].blur());
}

- (void)setBlur:(LightmorphGlassBlur)value {
    [self _glass].setBlur(lightmorph::bridge::cppConfiguration(value));
}

- (LightmorphGlassBlurFill)blurFill {
    return lightmorph::bridge::objcConfiguration([self _glass].blurFill());
}

- (void)setBlurFill:(LightmorphGlassBlurFill)value {
    [self _glass].setBlurFill(lightmorph::bridge::cppConfiguration(value));
}

- (LightmorphGlassRingShadow)ringShadow {
    return lightmorph::bridge::objcConfiguration([self _glass].ringShadow());
}

- (void)setRingShadow:(LightmorphGlassRingShadow)value {
    [self _glass].setRingShadow(lightmorph::bridge::cppConfiguration(value));
}

- (LightmorphGlassDropShadow)dropShadow {
    return lightmorph::bridge::objcConfiguration([self _glass].dropShadow());
}

- (void)setDropShadow:(LightmorphGlassDropShadow)value {
    [self _glass].setDropShadow(lightmorph::bridge::cppConfiguration(value));
}

- (LightmorphGlassFace)face {
    return lightmorph::bridge::objcConfiguration([self _glass].face());
}

- (void)setFace:(LightmorphGlassFace)value {
    [self _glass].setFace(lightmorph::bridge::cppConfiguration(value));
}

- (LightmorphGlassBleed)bleed {
    return lightmorph::bridge::objcConfiguration([self _glass].bleed());
}

- (void)setBleed:(LightmorphGlassBleed)value {
    [self _glass].setBleed(lightmorph::bridge::cppConfiguration(value));
}

- (LightmorphGlassVisualization)visualization {
    return static_cast<LightmorphGlassVisualization>([self _glass].visualization());
}

- (void)setVisualization:(LightmorphGlassVisualization)value {
    [self _glass].setVisualization(static_cast<lightmorph::GlassVisualization>(value));
}

@end
