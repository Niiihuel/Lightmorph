//
//  Created by ktiays on 2026/10/6.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "include/LightmorphSDFOutputEffect.h"
#import "Bridge/SDF/LightmorphSDFEffect+Private.h"

@implementation LightmorphSDFOutputEffect

- (instancetype)init {
    return [self _initWithCppEffect:lightmorph::SDFOutputEffect{}];
}

- (lightmorph::SDFOutputEffect &)_output {
    return std::get<lightmorph::SDFOutputEffect>(_cppEffect);
}

- (CGFloat)minimum {
    return [self _output].minimum;
}

- (void)setMinimum:(CGFloat)value {
    [self _output].minimum = value;
}

- (CGFloat)maximum {
    return [self _output].maximum;
}

- (void)setMaximum:(CGFloat)value {
    [self _output].maximum = value;
}

@end
