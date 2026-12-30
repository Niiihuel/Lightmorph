//
//  Created by ktiays on 2026/9/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include "Scene/Layer.h"
#include <algorithm>
#include <cmath>

namespace lightmorph::rendering {

/// The pixels of a frame `length` points long. A host divides its pixels by the scale, and the product can come back
/// a hair above them (3120 at 2.625): that is no pixel more.
inline double framePixels(double length, double scale) {
    return std::ceil(length * scale - 1e-6);
}

struct RasterRect {
    double pixelMinX;
    double pixelMinY;
    double pixelWidth;
    double pixelHeight;
    bool valid;
    /// Where the unrounded minimum edge lies within the first pixel, in [0, 1): content is drawn
    /// at this offset, so two rasters of equal phase and extent hold the same pixels wherever
    /// they are placed.
    double phaseX = 0;
    double phaseY = 0;
    /// Pixels between the start of the whole pixel rect and this raster's start, for a raster that
    /// holds a window of it (`windowedRasterRect`); zero for the whole rect.
    double cropX = 0;
    double cropY = 0;
    /// The pixels of the rect along an axis where all are the same and the raster holds one of them
    /// (`FrameBuilder::stripOfMask`); zero for a raster that holds them all.
    double spanX = 0;
    double spanY = 0;
};

/// Round target-space edges outward to the pixel grid. The caller supplies standardized edges
/// and the backend's dimension limit. Preserve the arithmetic order: rounding the extent alone
/// changes subpixel alignment and can drop an edge pixel. An edge that arithmetic leaves a hair off a pixel's is that
/// one (`framePixels`): a group that scrolls would take a pixel more, and with it a larger texture.
inline RasterRect rasterRectForEdges(
    double minX,
    double minY,
    double maxX,
    double maxY,
    double renderScale,
    double maxDimension
) {
    RasterRect result;
    constexpr double hair = 1e-6;
    result.pixelMinX = std::floor(minX * renderScale + hair);
    result.pixelMinY = std::floor(minY * renderScale + hair);
    result.pixelWidth = std::ceil(maxX * renderScale - hair) - result.pixelMinX;
    result.pixelHeight = std::ceil(maxY * renderScale - hair) - result.pixelMinY;
    result.valid = result.pixelWidth >= 1 && result.pixelHeight >= 1 &&
        result.pixelWidth <= maxDimension && result.pixelHeight <= maxDimension;
    result.phaseX = std::max(0.0, minX * renderScale - result.pixelMinX);
    result.phaseY = std::max(0.0, minY * renderScale - result.pixelMinY);
    return result;
}

/// The pixel rect of `rect` (any orientation) rounded outward; see `rasterRectForEdges`.
inline RasterRect rasterRectForRect(const Rect &rect, double renderScale, double maxDimension) {
    const double x0 = std::fmin(rect.origin.x, rect.origin.x + rect.size.width);
    const double x1 = std::fmax(rect.origin.x, rect.origin.x + rect.size.width);
    const double y0 = std::fmin(rect.origin.y, rect.origin.y + rect.size.height);
    const double y1 = std::fmax(rect.origin.y, rect.origin.y + rect.size.height);
    return rasterRectForEdges(x0, y0, x1, y1, renderScale, maxDimension);
}

/// What the raster covers in the enclosing space's points.
inline Rect pointRect(const RasterRect &raster, double renderScale) {
    return {raster.pixelMinX / renderScale, raster.pixelMinY / renderScale,
        (raster.spanX > 0 ? raster.spanX : raster.pixelWidth) / renderScale,
        (raster.spanY > 0 ? raster.spanY : raster.pixelHeight) / renderScale};
}

/// Whether an extent can be rastered: finite and positive on both axes.
inline bool sizeIsDrawable(Size size) {
    return size.width > 0 && size.height > 0 && std::isfinite(size.width) && std::isfinite(size.height);
}

/// A vertex's pixel position on the grid of 1/256 of a pixel that a GPU places vertices on. A position between two steps
/// is rounded here, before the division by the target's size, or it would go to either with the size the pool gave it.
inline float subpixelPosition(float position) {
    return std::round(position * 256) / 256;
}

/// A frame's edges in clip space (x and y in [-1, 1], y up), against the target's pixel extent.
struct ClipSpaceRect {
    double left;
    double top;
    double right;
    double bottom;
};

inline ClipSpaceRect clipSpaceRect(const Rect &frame, double renderScale, Size targetPixelSize) {
    const double left = frame.origin.x * renderScale;
    const double right = (frame.origin.x + frame.size.width) * renderScale;
    const double top = frame.origin.y * renderScale;
    const double bottom = (frame.origin.y + frame.size.height) * renderScale;
    return {
        left / targetPixelSize.width * 2.0 - 1.0,
        1.0 - top / targetPixelSize.height * 2.0,
        right / targetPixelSize.width * 2.0 - 1.0,
        1.0 - bottom / targetPixelSize.height * 2.0,
    };
}

} // namespace lightmorph::rendering
