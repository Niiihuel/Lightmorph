//
//  Created by ktiays on 2026/9/13.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "include/LightmorphMultiplyColorFilter.h"
#import "Bridge/Filters/LightmorphBuiltInFilter+Private.h"
#import "Bridge/LightmorphValueBridge.h"
#include "Scene/MultiplyColorFilter.h"

@implementation LightmorphMultiplyColorFilter

- (instancetype)init {
    return [self _initWithCppFilter:std::make_shared<lightmorph::MultiplyColorFilter>()];
}

- (lightmorph::MultiplyColorFilter &)_multiply {
    return static_cast<lightmorph::MultiplyColorFilter &>([self _model]);
}

- (LightmorphColor)color {
    return lightmorph::bridge::objcColor([self _multiply].color());
}

- (void)setColor:(LightmorphColor)value {
    [self _multiply].setColor(lightmorph::bridge::cppColor(value));
}

@end
