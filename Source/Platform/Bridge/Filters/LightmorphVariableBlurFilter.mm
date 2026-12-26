//
//  Created by ktiays on 2026/9/13.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "include/LightmorphVariableBlurFilter.h"
#import "Bridge/Filters/LightmorphBuiltInFilter+Private.h"
#import "Bridge/LightmorphLayer+Private.h"
#include "Scene/VariableBlurFilter.h"

@implementation LightmorphVariableBlurFilter {
    LightmorphLayer *_maskBridge;
    LightmorphLayer *_fillMaskBridge;
}

- (instancetype)init {
    return [self _initWithCppFilter:std::make_shared<lightmorph::VariableBlurFilter>()];
}

- (lightmorph::VariableBlurFilter &)_blur {
    return static_cast<lightmorph::VariableBlurFilter &>([self _model]);
}

- (CGFloat)radius {
    return [self _blur].radius();
}

- (void)setRadius:(CGFloat)value {
    [self _blur].setRadius(value);
}

- (LightmorphLayer *)mask {
    const auto mask = [self _blur].mask();
    if (!mask) {
        _maskBridge = nil;
    } else if ([_maskBridge _cppLayer] != mask) {
        _maskBridge = [LightmorphLayer _bridgeForCppLayer:mask];
    }
    return _maskBridge;
}

- (void)setMask:(LightmorphLayer *)value {
    if ([self _blur].setMask(value ? [value _cppLayer] : nullptr)) {
        _maskBridge = value;
    }
}

- (BOOL)normalizesEdges {
    return [self _blur].normalizesEdges();
}

- (void)setNormalizesEdges:(BOOL)value {
    [self _blur].setNormalizesEdges(value);
}

- (BOOL)fade {
    return [self _blur].fade();
}

- (void)setFade:(BOOL)value {
    [self _blur].setFade(value);
}

- (CGFloat)fillRadius {
    return [self _blur].fillRadius();
}

- (void)setFillRadius:(CGFloat)value {
    [self _blur].setFillRadius(value);
}

- (CGFloat)fillLightenOpacity {
    return [self _blur].fillLightenOpacity();
}

- (void)setFillLightenOpacity:(CGFloat)value {
    [self _blur].setFillLightenOpacity(value);
}

- (CGFloat)fillDarkenOpacity {
    return [self _blur].fillDarkenOpacity();
}

- (void)setFillDarkenOpacity:(CGFloat)value {
    [self _blur].setFillDarkenOpacity(value);
}

- (CGFloat)fillNormalOpacity {
    return [self _blur].fillNormalOpacity();
}

- (void)setFillNormalOpacity:(CGFloat)value {
    [self _blur].setFillNormalOpacity(value);
}

- (LightmorphLayer *)fillMask {
    const auto mask = [self _blur].fillMask();
    if (!mask) {
        _fillMaskBridge = nil;
    } else if ([_fillMaskBridge _cppLayer] != mask) {
        _fillMaskBridge = [LightmorphLayer _bridgeForCppLayer:mask];
    }
    return _fillMaskBridge;
}

- (void)setFillMask:(LightmorphLayer *)value {
    if ([self _blur].setFillMask(value ? [value _cppLayer] : nullptr)) {
        _fillMaskBridge = value;
    }
}

@end
