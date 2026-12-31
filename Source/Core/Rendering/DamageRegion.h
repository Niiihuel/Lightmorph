//
//  Created by ktiays on 2026/11/8.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include "Rendering/SurfaceCache.h"
#include <algorithm>
#include <cstdint>
#include <span>
#include <vector>

namespace lightmorph::rendering {

/// Pixels an update must redraw in frame pixel space, stored as a list of integer rectangles.
/// Invalid rectangles are unioned into the region and collapsed to their bounding box once the
/// count exceeds `kMaxRects`.
///
/// Rectangles contained in one already held are dropped and a new rectangle replaces the ones it
/// contains; others may overlap, so `rectArea` can count a pixel more than once.
class DamageRegion {
public:
    /// The most rectangles the region holds before it collapses to their bounding rectangle.
    static constexpr size_t kMaxRects = 64;
    /// The most rectangles worth drawing, copying or presenting one by one (`coalesce`).
    static constexpr size_t kMaxDrawnRects = 16;

    DamageRegion() = default;
    explicit DamageRegion(PixelBounds rect) { add(rect); }

    void add(PixelBounds rect);
    void add(const DamageRegion &other);
    /// Keeps only what lies inside `bounds`.
    void intersect(PixelBounds bounds);
    void clear();
    /// Unites the rectangles that cover at most `worth` pixels more together than apart, and then the closest ones
    /// until at most `count` are left.
    void coalesce(size_t count, int64_t worth = 0);

    bool isEmpty() const { return rects_.empty(); }
    /// Whether the region collapsed to one bounding rectangle.
    bool collapsed() const { return collapsed_; }
    std::span<const PixelBounds> rects() const { return rects_; }
    /// The bounding rectangle of the region; empty when the region is.
    PixelBounds boundingBox() const;
    /// The summed area of the rectangles.
    uint64_t rectArea() const;
    /// Whether one rectangle of the region contains `rect`.
    bool covers(PixelBounds rect) const;
    /// Whether some rectangle of the region intersects `rect`.
    bool intersects(PixelBounds rect) const;

private:
    std::vector<PixelBounds> rects_;
    bool collapsed_ = false;
};

/// Whether `rect` covers no pixel.
inline bool isEmptyPixelBounds(PixelBounds rect) {
    return rect.width <= 0 || rect.height <= 0;
}

/// The smallest rectangle containing both; either may be empty.
PixelBounds unitedPixelBounds(PixelBounds a, PixelBounds b);

/// The intersection of the two; empty when they do not overlap.
inline PixelBounds intersectedPixelBounds(PixelBounds a, PixelBounds b) {
    const int64_t minX = std::max<int64_t>(a.x, b.x);
    const int64_t minY = std::max<int64_t>(a.y, b.y);
    const int64_t maxX = std::min<int64_t>(int64_t(a.x) + a.width, int64_t(b.x) + b.width);
    const int64_t maxY = std::min<int64_t>(int64_t(a.y) + a.height, int64_t(b.y) + b.height);
    if (maxX <= minX || maxY <= minY) {
        return {};
    }
    return {int32_t(minX), int32_t(minY), int32_t(maxX - minX), int32_t(maxY - minY)};
}

/// Whether `outer` contains `inner`; an empty `inner` is contained in anything.
bool containsPixelBounds(PixelBounds outer, PixelBounds inner);

/// Calls `body` with the parts of `rect` that lie outside `hole`.
template <class Body>
void forEachOutside(PixelBounds rect, PixelBounds hole, const Body &body) {
    hole = intersectedPixelBounds(rect, hole);
    if (isEmptyPixelBounds(hole)) {
        hole = {rect.x, rect.y, rect.width, 0};
    }
    const int32_t below = hole.y + hole.height;
    const int32_t beside = hole.x + hole.width;
    for (const PixelBounds part : {
             PixelBounds{rect.x, rect.y, rect.width, hole.y - rect.y},
             PixelBounds{rect.x, below, rect.width, rect.y + rect.height - below},
             PixelBounds{rect.x, hole.y, hole.x - rect.x, hole.height},
             PixelBounds{beside, hole.y, rect.x + rect.width - beside, hole.height},
         }) {
        if (!isEmptyPixelBounds(part)) {
            body(part);
        }
    }
}

} // namespace lightmorph::rendering
