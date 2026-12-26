//
//  Created by ktiays on 2026/9/9.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include <CoreGraphics/CoreGraphics.h>
#import "LightmorphColor.h"

/// Signed SDF distances in points for a contribution ramp from zero to one.
/// Reversed endpoints reverse the ramp; equal endpoints form a step.
typedef struct CF_SWIFT_NAME(DistanceRange) LightmorphDistanceRange {
    float start;
    float end;
} LightmorphDistanceRange;

/// Four signed SDF distances in points, paired with blur width factors.
typedef struct CF_SWIFT_NAME(BlurDistances) LightmorphBlurDistances {
    float first;
    float second;
    float third;
    float fourth;
} LightmorphBlurDistances;

/// Local Gaussian width factors, each clamped to [0, 1]. These are not opacity.
typedef struct CF_SWIFT_NAME(BlurWidths) LightmorphBlurWidths {
    float first;
    float second;
    float third;
    float fourth;
} LightmorphBlurWidths;

/// Rec. 709 luminance endpoint mapping with independent chroma saturation.
typedef struct CF_SWIFT_NAME(ColorTransfer) LightmorphColorTransfer {
    float white;
    float black;
    float saturation;
} LightmorphColorTransfer;

/// Signed displacement and interior band width in points. Positive amount samples
/// along the outward optical direction. A nonpositive height or zero amount disables it.
typedef struct CF_SWIFT_NAME(GlassInnerRefraction) LightmorphGlassInnerRefraction {
    CGFloat amount;
    CGFloat height;
} LightmorphGlassInnerRefraction;

/// Secondary refracted ray mixed into the face by its distance mask times its opacity, after
/// the blur fill and before the face color, within the same silhouette.
typedef struct CF_SWIFT_NAME(GlassOuterRefraction) LightmorphGlassOuterRefraction {
    CGFloat amount;
    CGFloat height;
    LightmorphDistanceRange distances;
    CGFloat opacity;
} LightmorphGlassOuterRefraction;

/// Radius in points, multiplied by the width evaluated at the refracted coordinate.
/// The backdrop chain is sampled at a level of detail of 1.6 times the resulting radius in pixels.
/// Knots are sorted by distance and the last knot wins ties. Zero radius or all-zero widths disables blur.
typedef struct CF_SWIFT_NAME(GlassBlur) LightmorphGlassBlur {
    CGFloat radius;
    LightmorphBlurDistances distances;
    LightmorphBlurWidths widths;
} LightmorphGlassBlur;

/// Unrefracted backdrop fill. Radius is in points, read from the blur chain as the face's radius is.
/// Darken, lighten, then normal blending use independent [0, 1] opacities; the fill is
/// blended into the face before the secondary ray and the face color.
typedef struct CF_SWIFT_NAME(GlassBlurFill) LightmorphGlassBlurFill {
    CGFloat radius;
    CGFloat darkenOpacity;
    CGFloat lightenOpacity;
    CGFloat normalOpacity;
} LightmorphGlassBlurFill;

/// Analytic inner contour shadow. Width, Gaussian sigma and vertical offset use points.
/// Positive offset moves the ring toward increasing y. Mask 1 clips to the glass;
/// mask 0 retains the exterior ring. Zero opacity or width disables all ring work.
typedef struct CF_SWIFT_NAME(GlassRingShadow) LightmorphGlassRingShadow {
    CGFloat width;
    CGFloat blurRadius;
    CGFloat offset;
    CGFloat opacity;
    CGFloat mask;
} LightmorphGlassRingShadow;

/// A drop shadow outside the silhouette. Coverage falls from full at two radii inside the
/// offset contour to zero at two radii outside it, passing through half at the contour.
/// Radius and offset use points. Positive offsets move toward increasing x and y. Opacity
/// clamps to [0, 1]. Zero opacity, zero radius, or a clear color disables the shadow.
typedef struct CF_SWIFT_NAME(GlassDropShadow) LightmorphGlassDropShadow {
    CGFloat opacity;
    CGFloat radius;
    CGFloat offsetX;
    CGFloat offsetY;
    LightmorphColor color;
} LightmorphGlassDropShadow;

/// Color transfer, straight RGBA fill, and opacity before silhouette coverage.
typedef struct CF_SWIFT_NAME(GlassFace) LightmorphGlassFace {
    LightmorphColorTransfer colorTransfer;
    LightmorphColor fillColor;
    CGFloat opacity;
    /// Limits the luminance of the glass face. Zero leaves it unchanged.
    CGFloat maxLuminanceComplement;
} LightmorphGlassFace;

/// Optional backdrop color bleed. Amount, height, blur radius, and distances use points.
/// The blur chain is sampled using half of the blur radius. Darken weights the bleed by
/// the fourth power of face luminance. The other mode uses its complement. Zero opacity disables bleed.
typedef struct CF_SWIFT_NAME(GlassBleed) LightmorphGlassBleed {
    CGFloat amount;
    CGFloat height;
    CGFloat blurRadius;
    CGFloat opacity;
    LightmorphDistanceRange distances;
    LightmorphColorTransfer colorTransfer;
    bool darkenBlend;
} LightmorphGlassBleed;

static inline LightmorphGlassInnerRefraction LightmorphGlassInnerRefractionDefault(void) {
    LightmorphGlassInnerRefraction value = {-12, 20};
    return value;
}

static inline LightmorphGlassOuterRefraction LightmorphGlassOuterRefractionDefault(void) {
    LightmorphGlassOuterRefraction value = {0, 0, {-1, 0}, 0};
    return value;
}

static inline LightmorphGlassBlur LightmorphGlassBlurDefault(void) {
    LightmorphGlassBlur value = {0, {-40, -20, -8, -2}, {0, 0, 0, 0}};
    return value;
}

static inline LightmorphGlassRingShadow LightmorphGlassRingShadowDefault(void) {
    LightmorphGlassRingShadow value = {0, 0, 0, 0, 1};
    return value;
}

static inline LightmorphGlassDropShadow LightmorphGlassDropShadowDefault(void) {
    LightmorphGlassDropShadow value = {0, 0, 0, 0, {0, 0, 0, 0}};
    return value;
}

static inline LightmorphGlassFace LightmorphGlassFaceDefault(void) {
    LightmorphGlassFace value = {{1, 0, 1}, {0, 0, 0, 0}, 1, 0};
    return value;
}

static inline LightmorphGlassBleed LightmorphGlassBleedDefault(void) {
    LightmorphGlassBleed value = {0, 0, 0, 0, {1, 0}, {1, 0.9f, 1.2f}, true};
    return value;
}
