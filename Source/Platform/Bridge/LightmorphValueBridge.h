//
//  Created by ktiays on 2026/9/13.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#import <QuartzCore/CATransform3D.h>
#import "include/LightmorphColor.h"
#import "include/LightmorphCornerRadii.h"
#include "Scene/CornerRadii.h"
#import "include/LightmorphColorMatrix.h"
#import "include/LightmorphGlassConfiguration.h"
#import "include/LightmorphKeyFillHighlightConfiguration.h"
#include "Scene/KeyFillHighlightConfiguration.h"
#include "Scene/Color.h"
#include "Scene/ColorMatrix.h"
#include "Scene/GlassConfiguration.h"
#include "Scene/Transform3D.h"
#include <bit>
#include <cstddef>
#include <type_traits>

/// The public C structs mirror the Core value types field for field, so each conversion is a
/// `bit_cast`; the asserts pin the layout of every pair. A pair that stops matching gets a
/// memberwise conversion instead of a changed assert.
#define LIGHTMORPH_ASSERT_SAME_LAYOUT(Objc, Core) \
    static_assert(sizeof(Objc) == sizeof(Core) && alignof(Objc) == alignof(Core), #Objc " and " #Core " differ in layout"); \
    static_assert(std::is_trivially_copyable_v<Objc> && std::is_trivially_copyable_v<Core>, #Objc " and " #Core " must be trivially copyable")
#define LIGHTMORPH_ASSERT_SAME_FIELD(Objc, Core, field) \
    static_assert(offsetof(Objc, field) == offsetof(Core, field) && sizeof(Objc::field) == sizeof(Core::field), #Objc "::" #field " differs from " #Core "::" #field)

LIGHTMORPH_ASSERT_SAME_LAYOUT(LightmorphCornerRadii, lightmorph::CornerRadii);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphCornerRadii, lightmorph::CornerRadii, topLeft);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphCornerRadii, lightmorph::CornerRadii, bottomLeft);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphCornerRadii, lightmorph::CornerRadii, bottomRight);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphCornerRadii, lightmorph::CornerRadii, topRight);

LIGHTMORPH_ASSERT_SAME_LAYOUT(LightmorphColor, lightmorph::Color);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphColor, lightmorph::Color, red);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphColor, lightmorph::Color, green);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphColor, lightmorph::Color, blue);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphColor, lightmorph::Color, alpha);

LIGHTMORPH_ASSERT_SAME_LAYOUT(LightmorphColorMatrix, lightmorph::ColorMatrix);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphColorMatrix, lightmorph::ColorMatrix, m11);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphColorMatrix, lightmorph::ColorMatrix, m12);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphColorMatrix, lightmorph::ColorMatrix, m13);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphColorMatrix, lightmorph::ColorMatrix, m14);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphColorMatrix, lightmorph::ColorMatrix, m15);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphColorMatrix, lightmorph::ColorMatrix, m21);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphColorMatrix, lightmorph::ColorMatrix, m22);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphColorMatrix, lightmorph::ColorMatrix, m23);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphColorMatrix, lightmorph::ColorMatrix, m24);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphColorMatrix, lightmorph::ColorMatrix, m25);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphColorMatrix, lightmorph::ColorMatrix, m31);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphColorMatrix, lightmorph::ColorMatrix, m32);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphColorMatrix, lightmorph::ColorMatrix, m33);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphColorMatrix, lightmorph::ColorMatrix, m34);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphColorMatrix, lightmorph::ColorMatrix, m35);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphColorMatrix, lightmorph::ColorMatrix, m41);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphColorMatrix, lightmorph::ColorMatrix, m42);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphColorMatrix, lightmorph::ColorMatrix, m43);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphColorMatrix, lightmorph::ColorMatrix, m44);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphColorMatrix, lightmorph::ColorMatrix, m45);

LIGHTMORPH_ASSERT_SAME_LAYOUT(LightmorphDistanceRange, lightmorph::DistanceRange);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphDistanceRange, lightmorph::DistanceRange, start);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphDistanceRange, lightmorph::DistanceRange, end);

LIGHTMORPH_ASSERT_SAME_LAYOUT(LightmorphBlurDistances, lightmorph::BlurDistances);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphBlurDistances, lightmorph::BlurDistances, first);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphBlurDistances, lightmorph::BlurDistances, second);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphBlurDistances, lightmorph::BlurDistances, third);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphBlurDistances, lightmorph::BlurDistances, fourth);

LIGHTMORPH_ASSERT_SAME_LAYOUT(LightmorphBlurWidths, lightmorph::BlurWidths);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphBlurWidths, lightmorph::BlurWidths, first);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphBlurWidths, lightmorph::BlurWidths, second);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphBlurWidths, lightmorph::BlurWidths, third);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphBlurWidths, lightmorph::BlurWidths, fourth);

LIGHTMORPH_ASSERT_SAME_LAYOUT(LightmorphColorTransfer, lightmorph::ColorTransfer);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphColorTransfer, lightmorph::ColorTransfer, white);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphColorTransfer, lightmorph::ColorTransfer, black);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphColorTransfer, lightmorph::ColorTransfer, saturation);

LIGHTMORPH_ASSERT_SAME_LAYOUT(LightmorphGlassInnerRefraction, lightmorph::GlassInnerRefraction);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassInnerRefraction, lightmorph::GlassInnerRefraction, amount);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassInnerRefraction, lightmorph::GlassInnerRefraction, height);

LIGHTMORPH_ASSERT_SAME_LAYOUT(LightmorphGlassOuterRefraction, lightmorph::GlassOuterRefraction);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassOuterRefraction, lightmorph::GlassOuterRefraction, amount);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassOuterRefraction, lightmorph::GlassOuterRefraction, height);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassOuterRefraction, lightmorph::GlassOuterRefraction, distances);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassOuterRefraction, lightmorph::GlassOuterRefraction, opacity);

LIGHTMORPH_ASSERT_SAME_LAYOUT(LightmorphGlassRingShadow, lightmorph::GlassRingShadow);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassRingShadow, lightmorph::GlassRingShadow, width);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassRingShadow, lightmorph::GlassRingShadow, blurRadius);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassRingShadow, lightmorph::GlassRingShadow, offset);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassRingShadow, lightmorph::GlassRingShadow, opacity);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassRingShadow, lightmorph::GlassRingShadow, mask);

LIGHTMORPH_ASSERT_SAME_LAYOUT(LightmorphGlassDropShadow, lightmorph::GlassDropShadow);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassDropShadow, lightmorph::GlassDropShadow, opacity);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassDropShadow, lightmorph::GlassDropShadow, radius);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassDropShadow, lightmorph::GlassDropShadow, offsetX);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassDropShadow, lightmorph::GlassDropShadow, offsetY);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassDropShadow, lightmorph::GlassDropShadow, color);

LIGHTMORPH_ASSERT_SAME_LAYOUT(LightmorphGlassBlurFill, lightmorph::GlassBlurFill);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassBlurFill, lightmorph::GlassBlurFill, radius);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassBlurFill, lightmorph::GlassBlurFill, darkenOpacity);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassBlurFill, lightmorph::GlassBlurFill, lightenOpacity);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassBlurFill, lightmorph::GlassBlurFill, normalOpacity);
LIGHTMORPH_ASSERT_SAME_LAYOUT(LightmorphGlassBlur, lightmorph::GlassBlur);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassBlur, lightmorph::GlassBlur, radius);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassBlur, lightmorph::GlassBlur, distances);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassBlur, lightmorph::GlassBlur, widths);

LIGHTMORPH_ASSERT_SAME_LAYOUT(LightmorphGlassFace, lightmorph::GlassFace);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassFace, lightmorph::GlassFace, colorTransfer);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassFace, lightmorph::GlassFace, fillColor);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassFace, lightmorph::GlassFace, opacity);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassFace, lightmorph::GlassFace, maxLuminanceComplement);

LIGHTMORPH_ASSERT_SAME_LAYOUT(LightmorphGlassBleed, lightmorph::GlassBleed);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassBleed, lightmorph::GlassBleed, amount);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassBleed, lightmorph::GlassBleed, height);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassBleed, lightmorph::GlassBleed, blurRadius);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassBleed, lightmorph::GlassBleed, opacity);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassBleed, lightmorph::GlassBleed, distances);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassBleed, lightmorph::GlassBleed, colorTransfer);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassBleed, lightmorph::GlassBleed, darkenBlend);

LIGHTMORPH_ASSERT_SAME_LAYOUT(LightmorphGlassHighlightResponse, lightmorph::GlassHighlightResponse);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassHighlightResponse, lightmorph::GlassHighlightResponse, amount);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassHighlightResponse, lightmorph::GlassHighlightResponse, height);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassHighlightResponse, lightmorph::GlassHighlightResponse, angle);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassHighlightResponse, lightmorph::GlassHighlightResponse, spread);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassHighlightResponse, lightmorph::GlassHighlightResponse, offset);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassHighlightResponse, lightmorph::GlassHighlightResponse, colorBias);
LIGHTMORPH_ASSERT_SAME_FIELD(LightmorphGlassHighlightResponse, lightmorph::GlassHighlightResponse, curvature);

#if CGFLOAT_IS_DOUBLE
LIGHTMORPH_ASSERT_SAME_LAYOUT(CATransform3D, lightmorph::Transform3D);
LIGHTMORPH_ASSERT_SAME_FIELD(CATransform3D, lightmorph::Transform3D, m11);
LIGHTMORPH_ASSERT_SAME_FIELD(CATransform3D, lightmorph::Transform3D, m12);
LIGHTMORPH_ASSERT_SAME_FIELD(CATransform3D, lightmorph::Transform3D, m13);
LIGHTMORPH_ASSERT_SAME_FIELD(CATransform3D, lightmorph::Transform3D, m14);
LIGHTMORPH_ASSERT_SAME_FIELD(CATransform3D, lightmorph::Transform3D, m21);
LIGHTMORPH_ASSERT_SAME_FIELD(CATransform3D, lightmorph::Transform3D, m22);
LIGHTMORPH_ASSERT_SAME_FIELD(CATransform3D, lightmorph::Transform3D, m23);
LIGHTMORPH_ASSERT_SAME_FIELD(CATransform3D, lightmorph::Transform3D, m24);
LIGHTMORPH_ASSERT_SAME_FIELD(CATransform3D, lightmorph::Transform3D, m31);
LIGHTMORPH_ASSERT_SAME_FIELD(CATransform3D, lightmorph::Transform3D, m32);
LIGHTMORPH_ASSERT_SAME_FIELD(CATransform3D, lightmorph::Transform3D, m33);
LIGHTMORPH_ASSERT_SAME_FIELD(CATransform3D, lightmorph::Transform3D, m34);
LIGHTMORPH_ASSERT_SAME_FIELD(CATransform3D, lightmorph::Transform3D, m41);
LIGHTMORPH_ASSERT_SAME_FIELD(CATransform3D, lightmorph::Transform3D, m42);
LIGHTMORPH_ASSERT_SAME_FIELD(CATransform3D, lightmorph::Transform3D, m43);
LIGHTMORPH_ASSERT_SAME_FIELD(CATransform3D, lightmorph::Transform3D, m44);
#endif

#undef LIGHTMORPH_ASSERT_SAME_LAYOUT
#undef LIGHTMORPH_ASSERT_SAME_FIELD

namespace lightmorph::bridge {

inline lightmorph::Transform3D cppTransform3D(CATransform3D value) {
    #if CGFLOAT_IS_DOUBLE
    return std::bit_cast<lightmorph::Transform3D>(value);
    #else
    return {
        value.m11, value.m12, value.m13, value.m14,
        value.m21, value.m22, value.m23, value.m24,
        value.m31, value.m32, value.m33, value.m34,
        value.m41, value.m42, value.m43, value.m44
    };
    #endif
}

inline CATransform3D objcTransform3D(const lightmorph::Transform3D &value) {
    #if CGFLOAT_IS_DOUBLE
    return std::bit_cast<CATransform3D>(value);
    #else
    return {
        static_cast<CGFloat>(value.m11), static_cast<CGFloat>(value.m12),
        static_cast<CGFloat>(value.m13), static_cast<CGFloat>(value.m14),
        static_cast<CGFloat>(value.m21), static_cast<CGFloat>(value.m22),
        static_cast<CGFloat>(value.m23), static_cast<CGFloat>(value.m24),
        static_cast<CGFloat>(value.m31), static_cast<CGFloat>(value.m32),
        static_cast<CGFloat>(value.m33), static_cast<CGFloat>(value.m34),
        static_cast<CGFloat>(value.m41), static_cast<CGFloat>(value.m42),
        static_cast<CGFloat>(value.m43), static_cast<CGFloat>(value.m44)
    };
    #endif
}

inline lightmorph::CornerRadii cppCornerRadii(LightmorphCornerRadii value) { return std::bit_cast<lightmorph::CornerRadii>(value); }
inline LightmorphCornerRadii objcCornerRadii(lightmorph::CornerRadii value) { return std::bit_cast<LightmorphCornerRadii>(value); }

inline lightmorph::Color cppColor(LightmorphColor value) { return std::bit_cast<lightmorph::Color>(value); }
inline LightmorphColor objcColor(lightmorph::Color value) { return std::bit_cast<LightmorphColor>(value); }

inline lightmorph::ColorMatrix cppColorMatrix(LightmorphColorMatrix value) { return std::bit_cast<lightmorph::ColorMatrix>(value); }
inline LightmorphColorMatrix objcColorMatrix(lightmorph::ColorMatrix value) { return std::bit_cast<LightmorphColorMatrix>(value); }

inline lightmorph::GlassInnerRefraction cppConfiguration(LightmorphGlassInnerRefraction value) { return std::bit_cast<lightmorph::GlassInnerRefraction>(value); }
inline LightmorphGlassInnerRefraction objcConfiguration(lightmorph::GlassInnerRefraction value) { return std::bit_cast<LightmorphGlassInnerRefraction>(value); }
inline lightmorph::GlassOuterRefraction cppConfiguration(LightmorphGlassOuterRefraction value) { return std::bit_cast<lightmorph::GlassOuterRefraction>(value); }
inline LightmorphGlassOuterRefraction objcConfiguration(lightmorph::GlassOuterRefraction value) { return std::bit_cast<LightmorphGlassOuterRefraction>(value); }
inline lightmorph::GlassRingShadow cppConfiguration(LightmorphGlassRingShadow value) { return std::bit_cast<lightmorph::GlassRingShadow>(value); }
inline LightmorphGlassRingShadow objcConfiguration(lightmorph::GlassRingShadow value) { return std::bit_cast<LightmorphGlassRingShadow>(value); }
inline lightmorph::GlassDropShadow cppConfiguration(LightmorphGlassDropShadow value) { return std::bit_cast<lightmorph::GlassDropShadow>(value); }
inline LightmorphGlassDropShadow objcConfiguration(lightmorph::GlassDropShadow value) { return std::bit_cast<LightmorphGlassDropShadow>(value); }
inline lightmorph::GlassBlurFill cppConfiguration(LightmorphGlassBlurFill value) { return std::bit_cast<lightmorph::GlassBlurFill>(value); }
inline LightmorphGlassBlurFill objcConfiguration(lightmorph::GlassBlurFill value) { return std::bit_cast<LightmorphGlassBlurFill>(value); }
inline lightmorph::GlassBlur cppConfiguration(LightmorphGlassBlur value) { return std::bit_cast<lightmorph::GlassBlur>(value); }
inline LightmorphGlassBlur objcConfiguration(lightmorph::GlassBlur value) { return std::bit_cast<LightmorphGlassBlur>(value); }
inline lightmorph::GlassFace cppConfiguration(LightmorphGlassFace value) { return std::bit_cast<lightmorph::GlassFace>(value); }
inline LightmorphGlassFace objcConfiguration(lightmorph::GlassFace value) { return std::bit_cast<LightmorphGlassFace>(value); }
inline lightmorph::GlassBleed cppConfiguration(LightmorphGlassBleed value) { return std::bit_cast<lightmorph::GlassBleed>(value); }
inline LightmorphGlassBleed objcConfiguration(lightmorph::GlassBleed value) { return std::bit_cast<LightmorphGlassBleed>(value); }

inline lightmorph::GlassHighlightResponse cppConfiguration(LightmorphGlassHighlightResponse value) { return std::bit_cast<lightmorph::GlassHighlightResponse>(value); }
inline LightmorphGlassHighlightResponse objcConfiguration(lightmorph::GlassHighlightResponse value) { return std::bit_cast<LightmorphGlassHighlightResponse>(value); }

} // namespace lightmorph::bridge
