//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

// Rectangles of layers in the pixels of a frame.

#pragma once
#include "Rendering/LayerGeometry.h"
#include "Rendering/RectGeometry.h"
#include "Rendering/SurfaceCache.h"
#include <algorithm>
#include <cmath>
#include <optional>

namespace lightmorph::rendering {

/// `rect` in frame pixels, when its sides stay parallel to the frame's.
inline std::optional<Rect> frameRect(const Rect &rect, const ProjectionMatrix &m) {
    if (m[1] != 0 || m[2] != 0 || m[3] != 0 || m[5] != 0 || m[8] != 1 || !(m[0] > 0) || !(m[4] > 0)) {
        return std::nullopt;
    }
    return Rect(m[0] * rect.origin.x + m[6], m[4] * rect.origin.y + m[7], m[0] * rect.size.width, m[4] * rect.size.height);
}

inline PixelBounds pixelsBetween(double left, double top, double right, double bottom, PixelBounds extent) {
    left = std::clamp(left, double(extent.x), double(extent.x + extent.width));
    right = std::clamp(right, left, double(extent.x + extent.width));
    top = std::clamp(top, double(extent.y), double(extent.y + extent.height));
    bottom = std::clamp(bottom, top, double(extent.y + extent.height));
    return {int32_t(left), int32_t(top), int32_t(right - left), int32_t(bottom - top)};
}

/// The pixels `rect` covers whole.
inline PixelBounds innerPixels(const Rect &rect, PixelBounds extent) {
    constexpr double tolerance = 1e-6;
    return pixelsBetween(std::ceil(rect.origin.x - tolerance), std::ceil(rect.origin.y - tolerance),
        std::floor(rect.origin.x + rect.size.width + tolerance), std::floor(rect.origin.y + rect.size.height + tolerance), extent);
}

/// The pixels `rect` reaches, and one more for what antialiasing adds.
inline PixelBounds outerPixels(const Rect &rect, PixelBounds extent) {
    return pixelsBetween(std::floor(rect.origin.x) - 1, std::floor(rect.origin.y) - 1,
        std::ceil(rect.origin.x + rect.size.width) + 1, std::ceil(rect.origin.y + rect.size.height) + 1, extent);
}

} // namespace lightmorph::rendering
