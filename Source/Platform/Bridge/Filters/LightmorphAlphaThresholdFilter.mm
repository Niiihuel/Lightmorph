//
//  Created by ktiays on 2026/9/13.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "include/LightmorphAlphaThresholdFilter.h"
#import "Bridge/Filters/LightmorphBuiltInFilter+Private.h"
#import "Bridge/LightmorphValueBridge.h"
#include "Scene/AlphaThresholdFilter.h"

@implementation LightmorphAlphaThresholdFilter

- (instancetype)init {
    return [self _initWithCppFilter:std::make_shared<lightmorph::AlphaThresholdFilter>()];
}

- (lightmorph::AlphaThresholdFilter &)_threshold {
    return static_cast<lightmorph::AlphaThresholdFilter &>([self _model]);
}

- (CGFloat)amount {
    return [self _threshold].amount();
}

- (void)setAmount:(CGFloat)value {
    [self _threshold].setAmount(value);
}

- (LightmorphColor)color {
    return lightmorph::bridge::objcColor([self _threshold].color());
}

- (void)setColor:(LightmorphColor)value {
    [self _threshold].setColor(lightmorph::bridge::cppColor(value));
}

@end
