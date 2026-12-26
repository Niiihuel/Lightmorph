//
//  Created by ktiays on 2026/10/6.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "include/LightmorphSDFElementLayer.h"
#import "Bridge/LightmorphLayer+Private.h"
#include "Scene/SDFElementLayer.h"

static_assert(static_cast<NSInteger>(lightmorph::SDFElementOperation::Union) == LightmorphSDFElementOperationUnion);
static_assert(static_cast<NSInteger>(lightmorph::SDFElementOperation::Subtraction) == LightmorphSDFElementOperationSubtraction);

@implementation LightmorphSDFElementLayer

- (instancetype)init {
    return [self _initWithCppLayer:std::make_shared<lightmorph::SDFElementLayer>()];
}

- (lightmorph::SDFElementLayer &)_element {
    return *static_cast<lightmorph::SDFElementLayer *>(_coreLayer.get());
}

- (LightmorphSDFElementOperation)operation {
    return static_cast<LightmorphSDFElementOperation>([self _element].operation());
}

- (void)setOperation:(LightmorphSDFElementOperation)operation {
    if (operation != LightmorphSDFElementOperationUnion && operation != LightmorphSDFElementOperationSubtraction) {
        [NSException raise:NSInvalidArgumentException format:@"Unknown SDF element operation: %ld", (long)operation];
        return;
    }
    [self _element].setOperation(static_cast<lightmorph::SDFElementOperation>(operation));
}

- (CGFloat)gradientOvalization {
    return [self _element].gradientOvalization();
}

- (void)setGradientOvalization:(CGFloat)gradientOvalization {
    [self _element].setGradientOvalization(gradientOvalization);
}

- (BOOL)hitTestsAsFill {
    return [self _element].hitTestsAsFill();
}

- (void)setHitTestsAsFill:(BOOL)hitTestsAsFill {
    [self _element].setHitTestsAsFill(hitTestsAsFill);
}

@end
