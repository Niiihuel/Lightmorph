//
//  Created by ktiays on 2026/9/7.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Path/PathTopology.h"
#include "Path/Int128.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>

namespace lightmorph::path {

namespace {

Clipper2Lib::FillRule clipperRule(FillRule rule) {
    return rule == FillRule::NonZero ? Clipper2Lib::FillRule::NonZero : Clipper2Lib::FillRule::EvenOdd;
}

}  // namespace

std::vector<std::vector<Vec2>> flattenForFill(const Data &path, const FlattenPolicy &flat) {
    std::vector<std::vector<Vec2>> polygons;
    for (const Subpath &subpath : subpathsOf(path)) {
        if (subpath.segments.empty()) {
            continue;
        }
        std::vector<Vec2> polygon = { subpath.segments.front().p[0] };
        for (const Cubic &segment : subpath.segments) {
            flatten(segment, flat, polygon);
        }
        if (polygon.size() >= 3) {
            polygons.push_back(std::move(polygon));
        }
    }
    return polygons;
}

namespace {

std::vector<std::vector<Vec2>> fillPolygons(const Data &pixels, const PreparationPolicy &policy) {
    FlattenPolicy flat;
    flat.sagitta = policy.fillSagitta;
    flat.maxTurning = policy.fillMaxTurning;
    return flattenForFill(pixels, flat);
}

/// The outline as a union leaves it, when it is a side over another from its first column to its last and they
/// do not touch in between, as those of a circle, a rounded rectangle or an area under a line; nothing otherwise.
Clipper2Lib::Path64 simpleOutline(const std::vector<Vec2> &polygon, const Quantizer &q) {
    using Clipper2Lib::Point64;
    Clipper2Lib::Path64 path;
    path.reserve(polygon.size());
    for (const Vec2 &p : polygon) {
        const auto point = q.toGrid(p);
        if (path.empty() || path.back() != point) {
            path.push_back(point);
        }
    }
    while (path.size() > 1 && path.front() == path.back()) {
        path.pop_back();
    }
    const size_t n = path.size();
    if (n < 3) {
        return {};
    }
    const auto at = [&](size_t i) -> const Point64 & { return path[i % n]; };
    const auto direction = [&](size_t i) {
        const int64_t dx = at(i + 1).x - at(i).x;
        return (dx > 0) - (dx < 0);
    };
    // The edges where it starts to go forward, and back.
    size_t starts[2] = {};
    int turns = 0;
    int last = 0;
    for (size_t i = n; i-- > 0 && last == 0;) {
        last = direction(i);
    }
    for (size_t i = 0; i < n; ++i) {
        const int next = direction(i);
        if (next != 0 && next != last) {
            starts[next < 0] = i;
            last = next;
            ++turns;
        }
        const int64_t up = at(i + 1).y - at(i).y;
        const int64_t upAfter = at(i + 2).y - at(i + 1).y;
        if (next == 0 && direction(i + 1) == 0 && (up > 0) != (upAfter > 0)) {
            return {};
        }
    }
    if (turns != 2) {
        return {};
    }
    // Both from the first column to the last, without the edges that go up or down there.
    std::vector<Point64> sides[2];
    for (const int side : { 0, 1 }) {
        size_t end = starts[1 - side] + (starts[1 - side] < starts[side] ? n : 0);
        while (direction(end - 1) == 0) {
            --end;
        }
        for (size_t i = starts[side]; i <= end; ++i) {
            sides[side].push_back(at(i));
        }
    }
    std::reverse(sides[1].begin(), sides[1].end());
    // Which one is over the other: the same one at all of their points.
    int over = 0;
    const auto agrees = [&](int sign) {
        over = over ? over : sign;
        return sign != 0 && sign == over;
    };
    const auto compare = [](int64_t l, int64_t r) { return (l > r) - (l < r); };
    for (const int side : { 0, 1 }) {
        const auto &points = sides[side];
        const auto &others = sides[1 - side];
        const int sign = side ? -1 : 1;
        for (const Point64 *ends : { &points.front(), &points.back() }) {
            const auto &other = ends == &points.front() ? others.front() : others.back();
            if (ends->y != other.y && !agrees(sign * compare(other.y, ends->y))) {
                return {};
            }
        }
        size_t next = 0;
        for (const Point64 &point : points) {
            if (point.x == points.front().x || point.x == points.back().x) {
                continue;
            }
            while (others[next].x < point.x) {
                ++next;
            }
            if (others[next].x > point.x) {
                const Point64 &a = others[next - 1];
                const Point64 &b = others[next];
                const Int128 cross =
                    (Int128)(b.x - a.x) * (point.y - a.y) - (Int128)(b.y - a.y) * (point.x - a.x);
                if (!agrees(sign * ((cross < 0) - (cross > 0)))) {
                    return {};
                }
            }
            for (size_t i = next; others[i].x == point.x; ++i) {
                if (!agrees(sign * compare(others[i].y, point.y))) {
                    return {};
                }
            }
        }
    }
    if (over < 0) {
        std::reverse(path.begin(), path.end());
    }
    return path;
}

/// Takes the outlines that no other one can touch out of `polygons`: the simple ones whose boxes are apart from
/// all others. A union would leave each as it is, and it costs far more than this when there are many, as in the
/// marks of a chart.
Clipper2Lib::Paths64 takeSeparateOutlines(std::vector<std::vector<Vec2>> &polygons, const Quantizer &q) {
    // More than what a union moves a boundary by.
    const double gap = 4.0 * q.quantum();
    struct Box {
        Vec2 lo;
        Vec2 hi;
        bool isAlone = true;
    };
    std::vector<Box> boxes;
    boxes.reserve(polygons.size());
    double width = 0.0, height = 0.0;
    for (const auto &polygon : polygons) {
        Box box{ polygon.front(), polygon.front() };
        for (const Vec2 &p : polygon) {
            box.lo = { std::min(box.lo.x, p.x), std::min(box.lo.y, p.y) };
            box.hi = { std::max(box.hi.x, p.x), std::max(box.hi.y, p.y) };
        }
        width += box.hi.x - box.lo.x;
        height += box.hi.y - box.lo.y;
        boxes.push_back(box);
    }
    if (boxes.size() > 1) {
        // Along the axis where they cover each other less.
        Vec2 lo = boxes.front().lo, hi = boxes.front().hi;
        for (const Box &box : boxes) {
            lo = { std::min(lo.x, box.lo.x), std::min(lo.y, box.lo.y) };
            hi = { std::max(hi.x, box.hi.x), std::max(hi.y, box.hi.y) };
        }
        const bool alongX = width * (hi.y - lo.y) <= height * (hi.x - lo.x);
        const auto start = [&](const Box &box) { return alongX ? box.lo.x : box.lo.y; };
        const auto end = [&](const Box &box) { return alongX ? box.hi.x : box.hi.y; };
        std::vector<Box *> order;
        order.reserve(boxes.size());
        for (Box &box : boxes) {
            order.push_back(&box);
        }
        std::sort(order.begin(), order.end(), [&](const Box *l, const Box *r) { return start(*l) < start(*r); });
        std::vector<Box *> open;
        for (Box *box : order) {
            std::erase_if(open, [&](const Box *other) { return end(*other) + gap < start(*box); });
            for (Box *other : open) {
                const bool isApart = alongX ? other->hi.y + gap < box->lo.y || box->hi.y + gap < other->lo.y
                                            : other->hi.x + gap < box->lo.x || box->hi.x + gap < other->lo.x;
                if (!isApart) {
                    box->isAlone = other->isAlone = false;
                }
            }
            open.push_back(box);
        }
    }
    Clipper2Lib::Paths64 outlines;
    size_t kept = 0;
    for (size_t i = 0; i < polygons.size(); ++i) {
        auto outline = boxes[i].isAlone ? simpleOutline(polygons[i], q) : Clipper2Lib::Path64();
        if (!outline.empty()) {
            outlines.push_back(std::move(outline));
        } else {
            if (kept != i) {
                polygons[kept] = std::move(polygons[i]);
            }
            ++kept;
        }
    }
    polygons.resize(kept);
    return outlines;
}

void rescale(Clipper2Lib::Paths64 &paths, double from, double to) {
    const int64_t factor = (int64_t)std::llround(to / from);
    for (auto &path : paths) {
        for (auto &p : path) {
            p.x *= factor;
            p.y *= factor;
        }
    }
}

void extendBounds(const Clipper2Lib::Paths64 &paths, const Quantizer &q, Vec2 &lo, Vec2 &hi, bool &any) {
    for (const auto &path : paths) {
        for (const auto &p : path) {
            const Vec2 v = q.fromGrid(p);
            if (!any) {
                lo = hi = v;
                any = true;
            } else {
                lo.x = std::min(lo.x, v.x);
                lo.y = std::min(lo.y, v.y);
                hi.x = std::max(hi.x, v.x);
                hi.y = std::max(hi.y, v.y);
            }
        }
    }
}

}  // namespace

std::shared_ptr<PathTopology> prepareTopology(const Data &path, double renderScale, const TopologyRequest &request,
                                              const PreparationPolicy &policy) {
    auto topology = std::make_shared<PathTopology>();
    if (!(renderScale > 0.0) || !std::isfinite(renderScale)) {
        topology->diagnostic = "render scale must be positive and finite";
        return topology;
    }
    if (!(policy.fillSagitta > 0.0) || !std::isfinite(policy.fillSagitta) ||
        !(policy.strokeSagitta > 0.0) || !std::isfinite(policy.strokeSagitta) ||
        !(policy.fillMaxTurning > 0.0) || !std::isfinite(policy.fillMaxTurning) || policy.maxRefinements < 0) {
        topology->diagnostic = "geometry preparation policy must have finite positive tolerances";
        return topology;
    }
    if (request.stroke && (!std::isfinite(request.strokeStyle.width) || request.strokeStyle.width < 0.0 ||
                           !std::isfinite(request.strokeStyle.miterLimit) || request.strokeStyle.miterLimit < 1.0)) {
        topology->diagnostic = "stroke style needs a finite nonnegative width and a finite miter limit of at least 1";
        return topology;
    }
    for (const Vec2 &p : path.points) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y)) {
            topology->diagnostic = "path contains a non-finite coordinate";
            return topology;
        }
    }

    Data pixels = path;
    pixels.transform(renderScale, 0.0, 0.0, renderScale, 0.0, 0.0);
    StrokeStyle strokeStyle = request.strokeStyle;
    strokeStyle.width *= renderScale;
    const bool strokes = request.stroke && strokeStyle.width > 0.0;

    Vec2 lo, hi;
    if (!pixels.boundingBox(lo, hi)) {
        topology->ok = true;  // an empty path is a valid empty result
        return topology;
    }
    const double reach = strokes ? strokeStyle.width * std::max(1.0, strokeStyle.miterLimit) : 0.0;
    const double extent = std::max({ std::fabs(lo.x), std::fabs(lo.y), std::fabs(hi.x), std::fabs(hi.y) }) + reach;
    const double tolerance = std::min(policy.fillSagitta, policy.strokeSagitta);
    if (!Quantizer::forTolerance(tolerance, extent, topology->quantizer)) {
        topology->diagnostic = "path coordinates are too large for the tolerance (grid envelope)";
        return topology;
    }
    const Quantizer &q = topology->quantizer;
    double geometryTolerance = 0.0;
    int stages = 0;

    bool haveFill = false, haveStroke = false;
    if (request.fill) {
        auto polygons = fillPolygons(pixels, policy);
        if (!polygons.empty()) {
            auto separate = takeSeparateOutlines(polygons, q);
            BooleanReport report;
            GridPolygons result{ {}, q };
            if (!polygons.empty()) {
                result = booleanWithRepair(BooleanOperation::Union, polygons, {}, clipperRule(request.fillRule), q, policy.maxRefinements, report);
                if (!report.ok) {
                    topology->diagnostic = "fill: " + report.diagnostic;
                    return topology;
                }
            }
            if (result.quantizer.scale != q.scale) {
                rescale(separate, q.scale, result.quantizer.scale);
            }
            result.paths.insert(result.paths.end(), std::make_move_iterator(separate.begin()),
                                std::make_move_iterator(separate.end()));
            // The repair loop may have refined the grid; keep every set on the coarsest grid that
            // satisfies all of them by rescaling later. For simplicity every set records its own
            // quantizer through the shared one: refinements are rare and only the union stage
            // needs a common grid, which it gets by rescaling exactly (integer factors).
            topology->fill = std::move(result.paths);
            if (result.quantizer.scale != q.scale) {
                topology->quantizer = result.quantizer;
            }
            haveFill = !topology->fill.empty();
            geometryTolerance = std::max(geometryTolerance, policy.fillSagitta + 2.0 * topology->quantizer.quantum());
            stages = 1;
        }
    }
    if (strokes) {
        StrokeOptions options;
        options.sagitta = policy.strokeSagitta;
        options.quantizer = topology->quantizer;
        StrokePieces pieces = strokePath(pixels, strokeStyle, options);
        if (!pieces.ok) {
            topology->diagnostic = "stroke: " + pieces.diagnostic;
            return topology;
        }
        if (!pieces.polygons.empty()) {
            BooleanReport report;
            GridPolygons result = booleanWithRepair(BooleanOperation::Union, pieces.polygons, {}, Clipper2Lib::FillRule::NonZero, topology->quantizer, policy.maxRefinements, report);
            if (!report.ok) {
                topology->diagnostic = "stroke: " + report.diagnostic;
                return topology;
            }
            if (result.quantizer.scale != topology->quantizer.scale) {
                // Bring the fill onto the finer grid (exact integer factor).
                rescale(topology->fill, topology->quantizer.scale, result.quantizer.scale);
                topology->quantizer = result.quantizer;
            }
            topology->stroke = std::move(result.paths);
            haveStroke = !topology->stroke.empty();
            geometryTolerance = std::max(geometryTolerance, 2.0 * pieces.errorBound + 2.0 * topology->quantizer.quantum());
            stages = std::max(stages, 1);
        }
    }

    if (request.unionSet) {
        if (haveFill && haveStroke) {
            GridPolygons a{ topology->fill, topology->quantizer };
            GridPolygons b{ topology->stroke, topology->quantizer };
            BooleanReport report;
            GridPolygons result = booleanWithRepair(BooleanOperation::Union, a, b, Clipper2Lib::FillRule::NonZero, policy.maxRefinements, report);
            if (!report.ok) {
                topology->diagnostic = "union: " + report.diagnostic;
                return topology;
            }
            if (result.quantizer.scale != topology->quantizer.scale) {
                for (auto *set : { &topology->fill, &topology->stroke }) {
                    rescale(*set, topology->quantizer.scale, result.quantizer.scale);
                }
                topology->quantizer = result.quantizer;
            }
            topology->unionSet = std::move(result.paths);
            geometryTolerance += 2.0 * topology->quantizer.quantum();
            stages = 2;
        } else if (haveFill) {
            topology->unionSet = topology->fill;
        } else if (haveStroke) {
            topology->unionSet = topology->stroke;
        }
    }
    if (!request.separateSets) {
        if (!request.unionSet) {
            // Nothing requested beyond the sets themselves; keep them.
        }
    }

    bool any = false;
    extendBounds(topology->fill, topology->quantizer, topology->boundsMin, topology->boundsMax, any);
    extendBounds(topology->stroke, topology->quantizer, topology->boundsMin, topology->boundsMax, any);
    extendBounds(topology->unionSet, topology->quantizer, topology->boundsMin, topology->boundsMax, any);
    topology->empty = !any;
    topology->geometryTolerancePixels = geometryTolerance;
    topology->booleanStages = stages;
    topology->ok = true;
    return topology;
}

namespace {

double halfUlp(double v) {
    const float f = (float)std::fabs(v);
    if (!std::isfinite(f)) {
        return INFINITY;
    }
    return (double)(std::nextafter(f, INFINITY) - f) * 0.5;
}

void appendSet(const Clipper2Lib::Paths64 &paths, const Quantizer &q, Vec2 origin, uint32_t set, PathSegmentBuffer &out, bool &any) {
    for (const auto &path : paths) {
        const size_t n = path.size();
        if (n < 3) {
            continue;
        }
        for (size_t i = 0; i < n; ++i) {
            const Vec2 a = q.fromGrid(path[i]) - origin;
            const Vec2 b = q.fromGrid(path[(i + 1) % n]) - origin;
            PathSegment s;
            s.a = {(float)a.x, (float)a.y};
            s.b = {(float)b.x, (float)b.y};
            s.set = set;
            s.padding = 0;
            out.segments.push_back(s);
            const double errorA = std::max(std::hypot(halfUlp(a.x), halfUlp(a.y)),
                                           std::hypot(a.x - s.a.x, a.y - s.a.y));
            const double errorB = std::max(std::hypot(halfUlp(b.x), halfUlp(b.y)),
                                           std::hypot(b.x - s.b.x, b.y - s.b.y));
            out.storageErrorPixels = std::max({ out.storageErrorPixels, errorA, errorB });
            for (const Vec2 &v : { a, b }) {
                if (!any) {
                    out.boundsMin = out.boundsMax = v;
                    any = true;
                } else {
                    out.boundsMin.x = std::min(out.boundsMin.x, v.x);
                    out.boundsMin.y = std::min(out.boundsMin.y, v.y);
                    out.boundsMax.x = std::max(out.boundsMax.x, v.x);
                    out.boundsMax.y = std::max(out.boundsMax.y, v.y);
                }
            }
        }
    }
}

}  // namespace

PathSegmentBuffer materializeSegments(const PathTopology &topology, Vec2 originPixels, bool sdg) {
    PathSegmentBuffer buffer;
    bool any = false;
    if (sdg) {
        appendSet(topology.unionSet, topology.quantizer, originPixels, static_cast<uint32_t>(FieldSet::Union), buffer, any);
    } else {
        appendSet(topology.fill, topology.quantizer, originPixels, static_cast<uint32_t>(FieldSet::Fill), buffer, any);
        appendSet(topology.stroke, topology.quantizer, originPixels, static_cast<uint32_t>(FieldSet::Stroke), buffer, any);
    }
    return buffer;
}

}  // namespace lightmorph::path
