//
//  Created by ktiays on 2026/1/30.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "include/LightmorphSDFLayer.h"
#import "Bridge/LightmorphLayer+Private.h"
#import "Bridge/SDF/LightmorphSDFEffect+Private.h"
#include "Scene/SDFLayer.h"

@implementation LightmorphSDFLayer

- (instancetype)init {
    return [self _initWithCppLayer:std::make_shared<lightmorph::SDFLayer>()];
}

- (lightmorph::SDFLayer &)_field {
    return *static_cast<lightmorph::SDFLayer *>(_coreLayer.get());
}

- (CGFloat)smoothness {
    return [self _field].smoothness();
}

- (void)setSmoothness:(CGFloat)smoothness {
    [self _field].setSmoothness(smoothness);
}

- (CGFloat)gaussianRadius {
    return [self _field].gaussianRadius();
}

- (void)setGaussianRadius:(CGFloat)gaussianRadius {
    [self _field].setGaussianRadius(gaussianRadius);
}

- (CGFloat)effectOffset {
    return [self _field].effectOffset();
}

- (void)setEffectOffset:(CGFloat)effectOffset {
    [self _field].setEffectOffset(effectOffset);
}

- (LightmorphSDFEffect *)effect {
    return [LightmorphSDFEffect _effectWithCppEffect:[self _field].effect()];
}

- (void)setEffect:(LightmorphSDFEffect *)effect {
    [self _field].setEffect(effect ? [effect _cppEffect] : lightmorph::SDFEffect{lightmorph::SDFVisualizationEffect{}});
}

@end
