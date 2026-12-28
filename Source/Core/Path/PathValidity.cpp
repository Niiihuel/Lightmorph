//
//  Created by ktiays on 2026/9/7.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Path/PathValidity.h"
#include "Path/Int128.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <utility>
#include <vector>

namespace lightmorph::polygon {

namespace {

using Clipper2Lib::Path64;
using Clipper2Lib::Paths64;
using Clipper2Lib::Point64;
using i128 = Int128;

/// An edge in doubled coordinates, so that midpoints are integers.
struct Edge {
    int64_t ax;
    int64_t ay;
    int64_t bx;
    int64_t by;
    uint32_t path;
    uint32_t vertex;
};

int sign(i128 value) {
    return (value > 0) - (value < 0);
}

/// Orientation of `c` relative to the directed line `a → b`: positive when `c` is to the left.
i128 orient(int64_t ax, int64_t ay, int64_t bx, int64_t by, int64_t cx, int64_t cy) {
    return (i128)(bx - ax) * (i128)(cy - ay) - (i128)(by - ay) * (i128)(cx - ax);
}

/// `p` lies strictly inside the segment `a–b`; requires `p` collinear with it.
bool strictlyInside(const Edge &e, int64_t px, int64_t py) {
    if ((px == e.ax && py == e.ay) || (px == e.bx && py == e.by)) {
        return false;
    }
    const int64_t minX = std::min(e.ax, e.bx);
    const int64_t maxX = std::max(e.ax, e.bx);
    const int64_t minY = std::min(e.ay, e.by);
    const int64_t maxY = std::max(e.ay, e.by);
    return px >= minX && px <= maxX && py >= minY && py <= maxY;
}

/// Projection of a collinear edge onto its dominant axis.
void axisInterval(const Edge &e, bool useX, int64_t &lo, int64_t &hi) {
    const int64_t a = useX ? e.ax : e.ay;
    const int64_t b = useX ? e.bx : e.by;
    lo = std::min(a, b);
    hi = std::max(a, b);
}

/// Removes repeated consecutive vertices and the closing duplicate; returns false when fewer than
/// three distinct vertices remain.
bool normalisePath(Path64 &path) {
    Path64 out;
    out.reserve(path.size());
    for (const Point64 &p : path) {
        if (out.empty() || !(out.back().x == p.x && out.back().y == p.y)) {
            out.push_back(p);
        }
    }
    while (out.size() > 1 && out.front().x == out.back().x && out.front().y == out.back().y) {
        out.pop_back();
    }
    path.swap(out);
    return path.size() >= 3;
}

std::vector<Edge> buildEdges(const Paths64 &paths) {
    std::vector<Edge> edges;
    for (size_t pi = 0; pi < paths.size(); ++pi) {
        const Path64 &path = paths[pi];
        const size_t n = path.size();
        for (size_t vi = 0; vi < n; ++vi) {
            const Point64 &a = path[vi];
            const Point64 &b = path[(vi + 1) % n];
            edges.push_back({ a.x * 2, a.y * 2, b.x * 2, b.y * 2, (uint32_t)pi, (uint32_t)vi });
        }
    }
    return edges;
}

struct Box {
    int64_t minX = std::numeric_limits<int64_t>::max();
    int64_t minY = std::numeric_limits<int64_t>::max();
    int64_t maxX = std::numeric_limits<int64_t>::min();
    int64_t maxY = std::numeric_limits<int64_t>::min();

    void add(const Box &other) {
        minX = std::min(minX, other.minX);
        minY = std::min(minY, other.minY);
        maxX = std::max(maxX, other.maxX);
        maxY = std::max(maxY, other.maxY);
    }

    bool touches(const Box &other) const {
        return minX <= other.maxX && other.minX <= maxX && minY <= other.maxY && other.minY <= maxY;
    }
};

Box boxOf(const Edge &e) {
    return { std::min(e.ax, e.bx), std::min(e.ay, e.by), std::max(e.ax, e.bx), std::max(e.ay, e.by) };
}

/// The edges by their boxes, packed once: runs of consecutive edges, which are neighbours along their path, are
/// the leaves, and the leaves are put in vertical strips so that those side by side are near.
class EdgeTree {
public:
    explicit EdgeTree(const std::vector<Edge> &edges) {
        boxes_.reserve(edges.size());
        for (const Edge &e : edges) {
            boxes_.push_back(boxOf(e));
        }
        std::vector<Node> leaves;
        leaves.reserve(edges.size() / kWidth + 1);
        for (uint32_t first = 0; first < boxes_.size(); first += kWidth) {
            Node leaf;
            leaf.first = first;
            leaf.count = std::min<uint32_t>(kWidth, (uint32_t)boxes_.size() - first);
            for (uint32_t i = 0; i < leaf.count; ++i) {
                leaf.box.add(boxes_[first + i]);
            }
            leaves.push_back(leaf);
        }
        const auto byX = [](const Node &l, const Node &r) { return l.box.minX + l.box.maxX < r.box.minX + r.box.maxX; };
        const auto byY = [](const Node &l, const Node &r) { return l.box.minY + l.box.maxY < r.box.minY + r.box.maxY; };
        std::sort(leaves.begin(), leaves.end(), byX);
        const size_t strip = kWidth * std::max<size_t>(1, (size_t)std::sqrt((double)leaves.size() / kWidth));
        for (size_t first = 0; first < leaves.size(); first += strip) {
            std::sort(leaves.begin() + (std::ptrdiff_t)first,
                      leaves.begin() + (std::ptrdiff_t)std::min(leaves.size(), first + strip), byY);
        }
        // Each level after the one below it, and the root at the end.
        nodes_ = std::move(leaves);
        leafCount_ = nodes_.size();
        for (size_t level = 0, end = nodes_.size(); end - level > 1; level = end, end = nodes_.size()) {
            for (size_t first = level; first < end; first += kWidth) {
                Node node;
                node.first = (uint32_t)first;
                node.count = (uint32_t)std::min<size_t>(kWidth, end - first);
                for (uint32_t i = 0; i < node.count; ++i) {
                    node.box.add(nodes_[first + i].box);
                }
                nodes_.push_back(node);
            }
        }
    }

    /// Calls `visit` with the index of every edge whose box touches this one, until it returns false.
    template <typename Visit>
    void search(const Box &box, Visit visit) const {
        if (!nodes_.empty()) {
            search((uint32_t)nodes_.size() - 1, box, visit);
        }
    }

private:
    static constexpr uint32_t kWidth = 8;

    struct Node {
        Box box;
        // Its edges, or the nodes under it.
        uint32_t first = 0;
        uint32_t count = 0;
    };

    template <typename Visit>
    bool search(uint32_t index, const Box &box, Visit &visit) const {
        const Node &node = nodes_[index];
        if (!node.box.touches(box)) {
            return true;
        }
        for (uint32_t i = node.first; i < node.first + node.count; ++i) {
            const bool goesOn = index >= leafCount_ ? search(i, box, visit) : !boxes_[i].touches(box) || visit(i);
            if (!goesOn) {
                return false;
            }
        }
        return true;
    }

    std::vector<Box> boxes_;
    std::vector<Node> nodes_;
    size_t leafCount_ = 0;
};

/// Step 1: classifies every overlapping pair. Fills `splits` (doubled coordinates) with vertices
/// that lie in an edge's interior. Returns false on a failure, filling the report.
bool classifyPairs(const std::vector<Edge> &edges, const EdgeTree &tree,
                   std::vector<std::vector<Point64>> &splits, ValidityReport &report) {
    for (uint32_t i = 0; i < edges.size(); ++i) {
        const Edge &ei = edges[i];
        bool ok = true;
        tree.search(boxOf(ei), [&](uint32_t j) {
            if (j <= i) {
                return true;
            }
            const Edge &ej = edges[j];
            const i128 o1 = orient(ei.ax, ei.ay, ei.bx, ei.by, ej.ax, ej.ay);
            const i128 o2 = orient(ei.ax, ei.ay, ei.bx, ei.by, ej.bx, ej.by);
            const i128 o3 = orient(ej.ax, ej.ay, ej.bx, ej.by, ei.ax, ei.ay);
            const i128 o4 = orient(ej.ax, ej.ay, ej.bx, ej.by, ei.bx, ei.by);
            auto fail = [&](ValidityFailure failure) {
                report.failure = failure;
                report.pathA = ei.path;
                report.vertexA = ei.vertex;
                report.pathB = ej.path;
                report.vertexB = ej.vertex;
                ok = false;
                return false;
            };
            if (sign(o1) * sign(o2) < 0 && sign(o3) * sign(o4) < 0) {
                return fail(ValidityFailure::ProperCrossing);
            }
            if (o1 == 0 && o2 == 0) {
                // Collinear: the interiors must not overlap. Project onto the dominant axis.
                const bool useX = std::llabs(ei.bx - ei.ax) >= std::llabs(ei.by - ei.ay);
                int64_t loI, hiI, loJ, hiJ;
                axisInterval(ei, useX, loI, hiI);
                axisInterval(ej, useX, loJ, hiJ);
                if (std::max(loI, loJ) < std::min(hiI, hiJ)) {
                    return fail(ValidityFailure::CollinearOverlap);
                }
                return true;
            }
            if (o1 == 0 && strictlyInside(ei, ej.ax, ej.ay)) {
                splits[i].push_back({ ej.ax, ej.ay });
            }
            if (o2 == 0 && strictlyInside(ei, ej.bx, ej.by)) {
                splits[i].push_back({ ej.bx, ej.by });
            }
            if (o3 == 0 && strictlyInside(ej, ei.ax, ei.ay)) {
                splits[j].push_back({ ei.ax, ei.ay });
            }
            if (o4 == 0 && strictlyInside(ej, ei.bx, ei.by)) {
                splits[j].push_back({ ei.bx, ei.by });
            }
            return true;
        });
        if (!ok) {
            return false;
        }
    }
    return true;
}

/// Inserts the split vertices into `paths` (converting from doubled coordinates).
size_t applySplits(Paths64 &paths, const std::vector<Edge> &edges,
                   std::vector<std::vector<Point64>> &splits) {
    size_t inserted = 0;
    // Group split points per (path, vertex) in edge order; edges are listed path by path in order.
    Paths64 out(paths.size());
    size_t edgeIndex = 0;
    for (size_t pi = 0; pi < paths.size(); ++pi) {
        const Path64 &path = paths[pi];
        Path64 &dst = out[pi];
        for (size_t vi = 0; vi < path.size(); ++vi, ++edgeIndex) {
            const Edge &e = edges[edgeIndex];
            dst.push_back(path[vi]);
            std::vector<Point64> &points = splits[edgeIndex];
            if (points.empty()) {
                continue;
            }
            // Order along the edge by the dominant axis, then remove duplicates.
            const bool useX = std::llabs(e.bx - e.ax) >= std::llabs(e.by - e.ay);
            const bool ascending = useX ? (e.bx > e.ax) : (e.by > e.ay);
            std::sort(points.begin(), points.end(), [&](const Point64 &p, const Point64 &q) {
                const int64_t kp = useX ? p.x : p.y;
                const int64_t kq = useX ? q.x : q.y;
                return ascending ? kp < kq : kp > kq;
            });
            for (size_t k = 0; k < points.size(); ++k) {
                if (k > 0 && points[k].x == points[k - 1].x && points[k].y == points[k - 1].y) {
                    continue;
                }
                dst.push_back({ points[k].x / 2, points[k].y / 2 });
                ++inserted;
            }
        }
    }
    paths.swap(out);
    return inserted;
}

/// Step 2: the winding on both sides of edge `i`, evaluated at `m ± ε·n` symbolically.
void sidedWindings(const std::vector<Edge> &edges, const EdgeTree &tree, uint32_t i,
                   int &left, int &right) {
    const Edge &e = edges[i];
    // Midpoint in doubled coordinates is exact.
    const int64_t mx = (e.ax + e.bx) / 2;
    const int64_t my = (e.ay + e.by) / 2;
    // Left normal of a → b is (−dy, dx); its y component decides ties at the ray height.
    const int sigmaLeft = sign((i128)(e.bx - e.ax));
    const int sigmaRight = -sigmaLeft;

    int countLeft = 0;
    int countRight = 0;
    auto crossingFor = [&](const Edge &o, int sigma) -> int {
        auto below = [&](int64_t y) {
            return y < my || (y == my && sigma >= 0);
        };
        if (below(o.ay) == below(o.by)) {
            return 0;
        }
        const bool upward = o.by > o.ay;
        const i128 side = orient(o.ax, o.ay, o.bx, o.by, mx, my);
        // `side` is never zero here: no other edge passes through the midpoint after splitting.
        const bool rightOfM = upward ? (side > 0) : (side < 0);
        if (!rightOfM) {
            return 0;
        }
        return upward ? 1 : -1;
    };

    tree.search({ mx, my, std::numeric_limits<int64_t>::max(), my }, [&](uint32_t j) {
        if (j == i) {
            return true;
        }
        const Edge &o = edges[j];
        countLeft += crossingFor(o, sigmaLeft);
        countRight += crossingFor(o, sigmaRight);
        return true;
    });

    // The edge itself: the ray from the left point crosses it when it goes up, from the right
    // point when it goes down. A horizontal edge is never crossed.
    if (e.by > e.ay) {
        countLeft += 1;
    } else if (e.by < e.ay) {
        countRight -= 1;
    }
    left = countLeft;
    right = countRight;
}

}  // namespace

Paths64 splitAtNearVertices(const Paths64 &paths) {
    // In doubled coordinates, as all edges here.
    const std::vector<Edge> edges = buildEdges(paths);
    const EdgeTree tree(edges);
    std::vector<std::vector<std::pair<double, Point64>>> near(edges.size());
    for (const Edge &from : edges) {
        const Point64 vertex(from.ax / 2, from.ay / 2);
        tree.search({ from.ax - 2, from.ay - 2, from.ax + 2, from.ay + 2 }, [&](uint32_t index) {
            const Edge &e = edges[index];
            const double dx = (double)(e.bx - e.ax) / 2;
            const double dy = (double)(e.by - e.ay) / 2;
            const double vx = (double)(from.ax - e.ax) / 2;
            const double vy = (double)(from.ay - e.ay) / 2;
            const double lengthSquared = dx * dx + dy * dy;
            const double along = vx * dx + vy * dy;
            const double across = vx * dy - vy * dx;
            const bool isEnd = (from.ax == e.ax && from.ay == e.ay) || (from.ax == e.bx && from.ay == e.by);
            if (!isEnd && along > 0.0 && along < lengthSquared && across * across <= lengthSquared) {
                near[index].emplace_back(along, vertex);
            }
            return true;
        });
    }
    Paths64 out;
    out.reserve(paths.size());
    size_t index = 0;
    for (const Path64 &path : paths) {
        Path64 split;
        split.reserve(path.size());
        for (const Point64 &point : path) {
            split.push_back(point);
            auto &points = near[index++];
            std::sort(points.begin(), points.end(), [](const auto &l, const auto &r) { return l.first < r.first; });
            for (const auto &entry : points) {
                split.push_back(entry.second);
            }
        }
        out.push_back(std::move(split));
    }
    return out;
}

bool crossesLessAcross(std::initializer_list<const Paths64 *> sets) {
    Box box;
    double across = 0.0, down = 0.0;
    for (const Paths64 *paths : sets) {
        for (const Path64 &path : *paths) {
            for (size_t i = 0; i < path.size(); ++i) {
                const Point64 &a = path[i];
                const Point64 &b = path[i + 1 < path.size() ? i + 1 : 0];
                box.add({ a.x, a.y, a.x, a.y });
                across += std::abs((double)(b.x - a.x));
                down += std::abs((double)(b.y - a.y));
            }
        }
    }
    // Each side over the length it is spread on is how many edges a line meets.
    return across * ((double)box.maxY - (double)box.minY) < down * ((double)box.maxX - (double)box.minX);
}

Paths64 transposed(const Paths64 &paths) {
    Paths64 out;
    out.reserve(paths.size());
    for (const Path64 &path : paths) {
        Path64 turned;
        turned.reserve(path.size());
        for (size_t i = path.size(); i-- > 0;) {
            turned.push_back({ path[i].y, path[i].x });
        }
        out.push_back(std::move(turned));
    }
    return out;
}

ValidityReport validatePolygons(Paths64 &paths) {
    ValidityReport report;

    // Normalise and range-check.
    Paths64 kept;
    kept.reserve(paths.size());
    for (Path64 &path : paths) {
        if (!normalisePath(path)) {
            ++report.droppedPathCount;
            continue;
        }
        for (const Point64 &p : path) {
            if (std::llabs(p.x) > kValidityCoordinateLimit || std::llabs(p.y) > kValidityCoordinateLimit) {
                report.failure = ValidityFailure::CoordinateRange;
                return report;
            }
        }
        kept.push_back(std::move(path));
    }
    paths.swap(kept);

    // Step 1: pair classification and T-junction splitting.
    std::vector<Edge> edges = buildEdges(paths);
    EdgeTree tree(edges);
    {
        std::vector<std::vector<Point64>> splits(edges.size());
        if (!classifyPairs(edges, tree, splits, report)) {
            return report;
        }
        report.splitCount = applySplits(paths, edges, splits);
    }
    if (report.splitCount > 0) {
        edges = buildEdges(paths);
        tree = EdgeTree(edges);
    }

    // Step 2: two-sided winding at every edge, with rays that go up where those to the right meet more edges.
    if (crossesLessAcross({ &paths })) {
        for (Edge &e : edges) {
            e = { e.by, e.bx, e.ay, e.ax, e.path, e.vertex };
        }
        tree = EdgeTree(edges);
    }
    for (uint32_t i = 0; i < edges.size(); ++i) {
        int left = 0;
        int right = 0;
        sidedWindings(edges, tree, i, left, right);
        if (left < 0 || left > 1 || right < 0 || right > 1) {
            report.failure = ValidityFailure::WindingOutOfRange;
            report.pathA = edges[i].path;
            report.vertexA = edges[i].vertex;
            report.windingLeft = left;
            report.windingRight = right;
            return report;
        }
    }
    return report;
}

}  // namespace lightmorph::polygon
