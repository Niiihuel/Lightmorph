//
//  Created by ktiays on 2026/9/13.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "include/LightmorphAlphaSmoothThresholdFilter.h"
#import "Bridge/Filters/LightmorphBuiltInFilter+Private.h"
#import "Bridge/LightmorphValueBridge.h"
#include "Scene/AlphaSmoothThresholdFilter.h"

@implementation LightmorphAlphaSmoothThresholdFilter

- (instancetype)init {
    return [self _initWithCppFilter:std::make_shared<lightmorph::AlphaSmoothThresholdFilter>()];
}

- (lightmorph::AlphaSmoothThresholdFilter &)_threshold {
    return static_cast<lightmorph::AlphaSmoothThresholdFilter &>([self _model]);
}

- (CGFloat)start {
    return [self _threshold].start();
}

- (void)setStart:(CGFloat)value {
    [self _threshold].setStart(value);
}

- (CGFloat)end {
    return [self _threshold].end();
}

- (void)setEnd:(CGFloat)value {
    [self _threshold].setEnd(value);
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
