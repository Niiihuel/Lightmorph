//
//  Created by ktiays on 2026/9/13.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#import <Foundation/Foundation.h>

#import "LightmorphFilter.h"

NS_ASSUME_NONNULL_BEGIN

/// The base of the filters the engine ships (`LightmorphBlurFilter`, `LightmorphVariableBlurFilter`,
/// `LightmorphColorMatrixFilter`, `LightmorphColorAddFilter`, `LightmorphColorBrightnessFilter`, `LightmorphMultiplyColorFilter`,
/// `LightmorphLuminanceCurveMapFilter`, `LightmorphLuminanceColorMapFilter`, `LightmorphVibrantColorMatrixFilter`, `LightmorphAlphaThresholdFilter`,
/// `LightmorphAlphaSmoothThresholdFilter`, `LightmorphOpacityPairFilter`, `LightmorphDisplacementMapFilter`,
/// `LightmorphChromaticAberrationFilter`,
/// `LightmorphGlassBackgroundFilter`, `LightmorphGlassForegroundFilter`).
///
/// A built-in filter's parameters live in the engine's model, which the renderer executes
/// directly; the `LightmorphFilter` methods mirror that model for direct callers. The base cannot be
/// instantiated. A subclass of a concrete built-in filter is treated as an external filter: the
/// renderer calls its `LightmorphFilter` methods (overridden or inherited) instead of reading the model,
/// so an override of `applyWithInputs:context:` takes effect.
NS_SWIFT_NAME(BuiltInFilter)
@interface LightmorphBuiltInFilter : NSObject <LightmorphFilter>

/// Unavailable: the concrete classes provide the initializers.
- (instancetype)init NS_UNAVAILABLE;

/// The layers the filter reads (`-[LightmorphFilter sourceLayers]`).
- (NSArray<LightmorphLayer *> *)sourceLayers;
- (CGFloat)inputMargin;
- (CGRect)outputBoundsForInputBounds:(CGRect)inputBounds;
/// Runs the filter directly into a new texture; the renderer runs its own filter node for the same
/// model. A color filter draws its matrix over the input; one with no effect returns the input.
- (nullable LightmorphFilterOutput *)applyWithInputs:(LightmorphFilterInputs *)inputs context:(LightmorphRenderContext *)context;

@end

NS_ASSUME_NONNULL_END
