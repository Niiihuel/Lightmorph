//
//  Created by ktiays on 2026/2/3.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import <Foundation/Foundation.h>
#import "LightmorphGlassConfiguration.h"
#import "LightmorphGlassVisualization.h"
#import "LightmorphKeyFillHighlightConfiguration.h"

#import "LightmorphBuiltInFilter.h"
#import "LightmorphSDFLayer.h"

NS_ASSUME_NONNULL_BEGIN

/// Builds the background material of an SDF-shaped glass panel using refraction,
/// blur, color transfer, fill, bleed, ring shadow and drop shadow. Place content above this material; an
/// independent LightmorphGlassForegroundFilter can then apply foreground refraction and dispersion.
///
/// The signed offset is the optical direction times `innerRefraction.amount` times
/// `1 - sqrt(t * (2 - t))`, where `t = clamp(inwardDistance / innerRefraction.height, 0, 1)`.
/// The profile is clamped to [0, 1]. No shape-dependent band reduction or direction blur is applied. Smooth unions
/// retain their gradient attenuation. The sampled input is multiplied by pixel coverage,
/// preserving premultiplied color. An unmasked ring shadow can contribute black alpha outside the shape.
///
/// On a `LightmorphBackdropLayer` the input is what is already drawn beneath the layer, so the layer
/// becomes a glass panel over its backdrop; content placed after it draws on top. On an ordinary
/// layer the input is the layer's own raster, which is cut to the shape.
NS_SWIFT_NAME(GlassBackgroundFilter)
@interface LightmorphGlassBackgroundFilter : LightmorphBuiltInFilter

- (instancetype)init;

/// The layer whose field defines the panel, with a `LightmorphSDFOutputEffect`. It must be a descendant
/// of the filtered layer (see `-[LightmorphFilter sourceLayers]`), typically a sublayer of the backdrop
/// layer; it is rendered as the shape and not composited. Without a shape the filter fails and nothing is drawn.
@property (nonatomic, strong, nullable) LightmorphSDFLayer *shape;

/// Configuration values are copied. In Objective-C, modify a local copy and assign
/// it back; Swift supports nested writeback (glass.innerRefraction.amount = -12).
/// Assigning a changed configuration invalidates the filter once. Defaults are given
/// by the corresponding LightmorphGlass*Default() functions, not by zero initialization.
/// Invalid finite-only fields preserve their previous values. Blur radius and width
/// factors map non-finite values to zero. Opacity and fill components clamp to [0, 1].
/// The glass widens a backdrop's capture for neither its blur nor its refraction (set the
/// backdrop's `marginWidth` for that): blurred reads beyond the capture come from the blur chain's
/// mirrored outset and displaced reads from the capture's extended edges. Its input margin is the
/// ring shadow's and the key-fill highlight's outsets. Grouping does not add rendering passes.
@property (nonatomic, assign) LightmorphGlassInnerRefraction innerRefraction;
@property (nonatomic, assign) LightmorphGlassOuterRefraction outerRefraction;
@property (nonatomic, assign) LightmorphGlassBlur blur;
/// Disabled by default. Blends an independently blurred, unrefracted backdrop.
@property (nonatomic, assign) LightmorphGlassBlurFill blurFill;
/// Disabled by default. Evaluated before color clamping in the existing Glass pass.
@property (nonatomic, assign) LightmorphGlassRingShadow ringShadow;
/// Disabled by default. Drawn in the glass pass outside the silhouette; the layer's drawn extent
/// grows by its offset and twice its radius.
@property (nonatomic, assign) LightmorphGlassDropShadow dropShadow;
/// Disabled by default. Applies face color transfer and rim lighting to the original backdrop
/// at the contour, in the same glass pass.
@property (nonatomic, assign) LightmorphGlassHighlightResponse keyFillHighlight;
@property (nonatomic, assign) LightmorphGlassFace face;
@property (nonatomic, assign) LightmorphGlassBleed bleed;

/// A debug output in place of the refracted color.
/// Default: `LightmorphGlassVisualizationNone`
@property (nonatomic, assign) LightmorphGlassVisualization visualization;

@end

NS_ASSUME_NONNULL_END
