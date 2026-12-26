//
//  Created by ktiays on 2026/9/7.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "include/LightmorphBlurFilter.h"
#import "Bridge/Filters/LightmorphBuiltInFilter+Private.h"
#include "Scene/BlurFilter.h"

@implementation LightmorphBlurFilter

- (instancetype)init {
    return [self _initWithCppFilter:std::make_shared<lightmorph::BlurFilter>()];
}

- (lightmorph::BlurFilter &)_blur {
    return static_cast<lightmorph::BlurFilter &>([self _model]);
}

- (CGFloat)radius {
    return [self _blur].radius();
}

- (void)setRadius:(CGFloat)radius {
    [self _blur].setRadius(radius);
}

- (CGRect)inputBounds {
    const auto bounds = [self _blur].inputBounds();
    return bounds ? CGRectMake(bounds->origin.x, bounds->origin.y, bounds->size.width, bounds->size.height) : CGRectNull;
}

- (void)setInputBounds:(CGRect)inputBounds {
    if (CGRectIsNull(inputBounds)) {
        [self _blur].setInputBounds(std::nullopt);
        return;
    }
    [self _blur].setInputBounds(lightmorph::Rect(inputBounds.origin.x, inputBounds.origin.y, inputBounds.size.width,
        inputBounds.size.height));
}

- (BOOL)hardEdges {
    return [self _blur].hardEdges();
}

- (void)setHardEdges:(BOOL)hardEdges {
    [self _blur].setHardEdges(hardEdges);
}

- (BOOL)normalizesEdges {
    return [self _blur].normalizesEdges();
}

- (void)setNormalizesEdges:(BOOL)normalizesEdges {
    [self _blur].setNormalizesEdges(normalizesEdges);
}

- (LightmorphBlurQuality)quality {
    switch ([self _blur].quality()) {
    case lightmorph::BlurQuality::Low:
        return LightmorphBlurQualityLow;
    case lightmorph::BlurQuality::High:
        return LightmorphBlurQualityHigh;
    case lightmorph::BlurQuality::Default:
        return LightmorphBlurQualityDefault;
    }
    return LightmorphBlurQualityDefault;
}

- (void)setQuality:(LightmorphBlurQuality)quality {
    [self _blur].setQuality(quality == LightmorphBlurQualityLow    ? lightmorph::BlurQuality::Low
                            : quality == LightmorphBlurQualityHigh ? lightmorph::BlurQuality::High
                                                            : lightmorph::BlurQuality::Default);
}

- (LightmorphBlurIntermediateBitDepth)intermediateBitDepth {
    switch ([self _blur].intermediateBitDepth()) {
    case lightmorph::BlurIntermediateBitDepth::Medium:
        return LightmorphBlurIntermediateBitDepthMedium;
    case lightmorph::BlurIntermediateBitDepth::High:
        return LightmorphBlurIntermediateBitDepthHigh;
    case lightmorph::BlurIntermediateBitDepth::Default:
        return LightmorphBlurIntermediateBitDepthDefault;
    }
    return LightmorphBlurIntermediateBitDepthDefault;
}

- (void)setIntermediateBitDepth:(LightmorphBlurIntermediateBitDepth)intermediateBitDepth {
    [self _blur].setIntermediateBitDepth(
        intermediateBitDepth == LightmorphBlurIntermediateBitDepthMedium  ? lightmorph::BlurIntermediateBitDepth::Medium
        : intermediateBitDepth == LightmorphBlurIntermediateBitDepthHigh ? lightmorph::BlurIntermediateBitDepth::High
                                                                   : lightmorph::BlurIntermediateBitDepth::Default);
}

@end
