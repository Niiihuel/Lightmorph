//
//  Created by ktiays on 2026/10/6.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "Bridge/SDF/LightmorphSDFEffect+Private.h"
#import "include/LightmorphSDFVisualizationEffect.h"
#import "include/LightmorphSDFOutputEffect.h"
#import "include/LightmorphSDFGlassDisplacementEffect.h"
#import "include/LightmorphSDFKeyFillHighlightEffect.h"

@implementation LightmorphSDFEffect

+ (LightmorphSDFEffect *)_effectWithCppEffect:(const lightmorph::SDFEffect &)effect {
    Class type = std::visit(
        [](const auto &value) -> Class {
            using Value = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<Value, lightmorph::SDFOutputEffect>) {
                return LightmorphSDFOutputEffect.class;
            } else if constexpr (std::is_same_v<Value, lightmorph::SDFGlassDisplacementEffect>) {
                return LightmorphSDFGlassDisplacementEffect.class;
            } else if constexpr (std::is_same_v<Value, lightmorph::SDFKeyFillHighlightEffect>) {
                return LightmorphSDFKeyFillHighlightEffect.class;
            } else {
                return LightmorphSDFVisualizationEffect.class;
            }
        },
        effect
    );
    return [(LightmorphSDFEffect *)[type alloc] _initWithCppEffect:effect];
}

- (instancetype)_initWithCppEffect:(lightmorph::SDFEffect)effect {
    self = [super init];
    if (self) {
        _cppEffect = std::move(effect);
    }
    return self;
}

- (const lightmorph::SDFEffect &)_cppEffect {
    return _cppEffect;
}

- (id)copyWithZone:(NSZone *)zone {
    return [(LightmorphSDFEffect *)[[self class] allocWithZone:zone] _initWithCppEffect:_cppEffect];
}

- (BOOL)isEqual:(id)object {
    if (self == object) {
        return YES;
    }
    if (![object isKindOfClass:LightmorphSDFEffect.class] || [object class] != [self class]) {
        return NO;
    }
    return _cppEffect == ((LightmorphSDFEffect *)object)->_cppEffect;
}

- (NSUInteger)hash {
    return [self class].hash ^ _cppEffect.index();
}

@end
