//
//  Created by ktiays on 2026/9/13.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "include/LightmorphColorAddFilter.h"
#import "Bridge/Filters/LightmorphBuiltInFilter+Private.h"
#import "Bridge/LightmorphValueBridge.h"
#include "Scene/ColorAddFilter.h"

@implementation LightmorphColorAddFilter

- (instancetype)init {
    return [self _initWithCppFilter:std::make_shared<lightmorph::ColorAddFilter>()];
}

- (lightmorph::ColorAddFilter &)_colorAdd {
    return static_cast<lightmorph::ColorAddFilter &>([self _model]);
}

- (LightmorphColor)color {
    return lightmorph::bridge::objcColor([self _colorAdd].color());
}

- (void)setColor:(LightmorphColor)value {
    [self _colorAdd].setColor(lightmorph::bridge::cppColor(value));
}

@end
