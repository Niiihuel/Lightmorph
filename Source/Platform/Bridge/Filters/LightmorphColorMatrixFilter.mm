//
//  Created by ktiays on 2026/9/13.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "include/LightmorphColorMatrixFilter.h"
#import "Bridge/Filters/LightmorphBuiltInFilter+Private.h"
#import "Bridge/LightmorphValueBridge.h"
#include "Scene/ColorMatrixFilter.h"

const LightmorphColorMatrix LightmorphColorMatrixIdentity = {
    1, 0, 0, 0, 0,
    0, 1, 0, 0, 0,
    0, 0, 1, 0, 0,
    0, 0, 0, 1, 0,
};

LightmorphColorMatrix LightmorphColorMatrixSaturation(float amount) {
    return lightmorph::bridge::objcColorMatrix(lightmorph::ColorMatrix::saturation(amount));
}

LightmorphColorMatrix LightmorphColorMatrixContrast(float amount) {
    return lightmorph::bridge::objcColorMatrix(lightmorph::ColorMatrix::contrast(amount));
}

@implementation LightmorphColorMatrixFilter

- (instancetype)init {
    return [self _initWithCppFilter:std::make_shared<lightmorph::ColorMatrixFilter>()];
}

- (lightmorph::ColorMatrixFilter &)_colorMatrixFilter {
    return static_cast<lightmorph::ColorMatrixFilter &>([self _model]);
}

- (LightmorphColorMatrix)colorMatrix {
    return lightmorph::bridge::objcColorMatrix([self _colorMatrixFilter].colorMatrix());
}

- (void)setColorMatrix:(LightmorphColorMatrix)value {
    [self _colorMatrixFilter].setColorMatrix(lightmorph::bridge::cppColorMatrix(value));
}

- (BOOL)premultipliedValues {
    return [self _colorMatrixFilter].premultipliedValues();
}

- (void)setPremultipliedValues:(BOOL)value {
    [self _colorMatrixFilter].setPremultipliedValues(value);
}

@end
