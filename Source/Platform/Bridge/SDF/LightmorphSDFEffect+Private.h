//
//  Created by ktiays on 2026/10/6.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#import "include/LightmorphSDFEffect.h"
#include "Scene/SDFEffect.h"

NS_ASSUME_NONNULL_BEGIN

@interface LightmorphSDFEffect () {
@package
    /// The effect's parameters; the alternative is the one of the concrete class.
    lightmorph::SDFEffect _cppEffect;
}

/// A new object of the class matching `effect`'s alternative, holding its parameters.
+ (LightmorphSDFEffect *)_effectWithCppEffect:(const lightmorph::SDFEffect &)effect;
- (instancetype)_initWithCppEffect:(lightmorph::SDFEffect)effect NS_DESIGNATED_INITIALIZER;
- (const lightmorph::SDFEffect &)_cppEffect;

@end

NS_ASSUME_NONNULL_END
