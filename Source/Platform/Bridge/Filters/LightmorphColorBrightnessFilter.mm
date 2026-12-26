//
//  Created by ktiays on 2026/9/13.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "include/LightmorphColorBrightnessFilter.h"
#import "Bridge/Filters/LightmorphBuiltInFilter+Private.h"
#include "Scene/ColorBrightnessFilter.h"

@implementation LightmorphColorBrightnessFilter

- (instancetype)init {
    return [self _initWithCppFilter:std::make_shared<lightmorph::ColorBrightnessFilter>()];
}

- (lightmorph::ColorBrightnessFilter &)_brightness {
    return static_cast<lightmorph::ColorBrightnessFilter &>([self _model]);
}

- (CGFloat)amount {
    return [self _brightness].amount();
}

- (void)setAmount:(CGFloat)value {
    [self _brightness].setAmount(value);
}

@end
