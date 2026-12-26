//
//  Created by ktiays on 2026/9/13.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "include/LightmorphVibrantColorMatrixFilter.h"
#import "Bridge/Filters/LightmorphBuiltInFilter+Private.h"
#import "Bridge/LightmorphValueBridge.h"
#include "Scene/VibrantColorMatrixFilter.h"

@implementation LightmorphVibrantColorMatrixFilter

- (instancetype)init {
    return [self _initWithCppFilter:std::make_shared<lightmorph::VibrantColorMatrixFilter>()];
}

- (lightmorph::VibrantColorMatrixFilter &)_vibrant {
    return static_cast<lightmorph::VibrantColorMatrixFilter &>([self _model]);
}

- (LightmorphColorMatrix)colorMatrix {
    return lightmorph::bridge::objcColorMatrix([self _vibrant].colorMatrix());
}

- (void)setColorMatrix:(LightmorphColorMatrix)value {
    [self _vibrant].setColorMatrix(lightmorph::bridge::cppColorMatrix(value));
}

- (CGFloat)clampLimit {
    return [self _vibrant].clampLimit();
}

- (void)setClampLimit:(CGFloat)value {
    [self _vibrant].setClampLimit(value);
}

- (BOOL)preservesHue {
    return [self _vibrant].preservesHue();
}

- (void)setPreservesHue:(BOOL)value {
    [self _vibrant].setPreservesHue(value);
}

- (BOOL)backdropAware {
    return [self _vibrant].backdropAware();
}

- (void)setBackdropAware:(BOOL)value {
    [self _vibrant].setBackdropAware(value);
}

@end
