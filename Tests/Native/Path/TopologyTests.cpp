//
//  Created by niihuel on 2026/12/28.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

//
//  Prepared fills against the union of all of their outlines: those that skip it have to be what it gives.
//

#include "Support/TestSupport.h"

#include <chrono>
#include <cmath>
#include <numbers>
#include <random>
#include <vector>

#include "Path/PathTopology.h"
#include "Path/PathValidity.h"

using namespace lightmorph::path;
using namespace lightmorphtest;

namespace {
// A union may leave a crossing one step of the grid away from where another does.
bool areTheSame(const Clipper2Lib::Paths64 &a, const Clipper2Lib::Paths64 &b) {
    double around = 0;
    for (const auto &path : a) {
        around += Clipper2Lib::Length(path, true);
    }
    const auto apart = Clipper2Lib::Xor(a, b, Clipper2Lib::FillRule::NonZero);
    return std::abs(Clipper2Lib::Area(apart)) <= around && (a.empty() == b.empty());
}

void addEllipse(Data &path, Vec2 center, double rx, double ry, bool isReversed = false, int turns = 1) {
    const double k = 0.5522847498 * (isReversed ? -1 : 1);
    const double d = isReversed ? -1 : 1;
    path.moveTo({ center.x + rx, center.y });
    for (int turn = 0; turn < turns; ++turn) {
        path.cubicTo({ center.x + rx, center.y + k * ry }, { center.x + 0.5522847498 * rx, center.y + d * ry }, { center.x, center.y + d * ry });
        path.cubicTo({ center.x - 0.5522847498 * rx, center.y + d * ry }, { center.x - rx, center.y + k * ry }, { center.x - rx, center.y });
        path.cubicTo({ center.x - rx, center.y - k * ry }, { center.x - 0.5522847498 * rx, center.y - d * ry }, { center.x, center.y - d * ry });
        path.cubicTo({ center.x + 0.5522847498 * rx, center.y - d * ry }, { center.x + rx, center.y - k * ry }, { center.x + rx, center.y });
    }
    path.close();
}

void addPolygon(Data &path, const std::vector<Vec2> &points) {
    path.moveTo(points.front());
    for (size_t i = 1; i < points.size(); ++i) {
        path.lineTo(points[i]);
    }
    path.close();
}

void addBox(Data &path, double x, double y, double width, double height) {
    addPolygon(path, { { x, y }, { x + width, y }, { x + width, y + height }, { x, y + height } });
}

void checkAsUnion(const char *name, const Data &path) {
    const PreparationPolicy policy;
    for (const FillRule rule : { FillRule::NonZero, FillRule::EvenOdd }) {
        TopologyRequest request;
        request.fillRule = rule;
        const auto topology = prepareTopology(path, 2.0, request, policy);
        CHECK(topology->ok, "%s: %s", name, topology->diagnostic.c_str());
        auto copy = topology->unionSet;
        CHECK(lightmorph::polygon::validatePolygons(copy).valid(), "%s is not a valid set", name);

        Data pixels = path;
        pixels.transform(2.0, 0.0, 0.0, 2.0, 0.0, 0.0);
        FlattenPolicy flat;
        flat.sagitta = policy.fillSagitta;
        flat.maxTurning = policy.fillMaxTurning;
        BooleanReport report;
        const auto whole = booleanWithRepair(
            BooleanOperation::Union, flattenForFill(pixels, flat), {},
            rule == FillRule::NonZero ? Clipper2Lib::FillRule::NonZero : Clipper2Lib::FillRule::EvenOdd,
            topology->quantizer, policy.maxRefinements, report
        );
        CHECK(report.ok, "%s has no union", name);
        CHECK(areTheSame(topology->unionSet, whole.paths), "%s is not its union", name);
    }
}

void testFillsAreTheirUnion() {
    Data path;
    addEllipse(path, { 50, 50 }, 20, 10);
    checkAsUnion("one ellipse", path);
    addEllipse(path, { 100, 50 }, 20, 10, true);
    checkAsUnion("two that go around opposite ways", path);
    addEllipse(path, { 110, 55 }, 20, 10);
    checkAsUnion("two that overlap and one apart", path);

    path = {};
    addEllipse(path, { 50, 50 }, 20, 10, false, 2);
    checkAsUnion("one that goes around twice", path);

    path = {};
    addBox(path, 0, 0, 100, 100);
    addEllipse(path, { 50, 50 }, 20, 20, true);
    addEllipse(path, { 200, 50 }, 20, 20);
    checkAsUnion("a hole", path);

    path = {};
    addBox(path, 0, 0, 10, 40);
    addBox(path, 10, 0, 10, 60);
    addBox(path, 20.0001, 0, 10, 60);
    addBox(path, 40, 0, 10, 60);
    checkAsUnion("boxes side by side", path);

    path = {};
    addPolygon(path, { { 0, 0 }, { 10, 0 }, { 20, 0 }, { 20, 20 }, { 0, 20 } });
    addPolygon(path, { { 40, 0 }, { 60, 0 }, { 50, 0 }, { 50, 20 } });
    addPolygon(path, { { 80, 0 }, { 100, 20 }, { 100, 0 }, { 80, 20 } });
    addPolygon(path, { { 120, 0 }, { 130, 10 }, { 140, 0 }, { 130, 30 } });
    addPolygon(path, { { 160, 0 }, { 180, 0 }, { 170, 0 } });
    checkAsUnion("a point in a side, a spike, a bow, an arrow and a line", path);

    path = {};
    addPolygon(path, { { 0, 10 }, { 0, 0 }, { 0, 5 }, { 20, 5 } });
    addPolygon(path, { { 30, 0 }, { 30, 10 }, { 50, 0 }, { 50, 10 } });
    addPolygon(path, { { 60, 0 }, { 70, 0 }, { 70, 10 }, { 80, 10 }, { 80, 20 }, { 60, 20 } });
    addPolygon(path, { { 90, 0 }, { 100, 5 }, { 110, 0 }, { 110, 20 }, { 100, 5 }, { 90, 20 } });
    addPolygon(path, { { 120, 0 }, { 130, 0 }, { 140, 0 }, { 140, 10 }, { 130, 0 }, { 120, 10 } });
    checkAsUnion("sides that go back, cross, make steps and touch", path);

    path = {};
    path.moveTo({ 0, 200 });
    for (int i = 0; i <= 300; ++i) {
        path.lineTo({ i * 1.0, 100 + 80 * std::sin(i * 0.3) });
    }
    path.lineTo({ 300, 200 });
    path.close();
    checkAsUnion("an area", path);

    std::mt19937_64 rng(7);
    const auto random = [&](double most) { return most * (double)(rng() % 100000) / 100000; };
    for (int trial = 0; trial < 60; ++trial) {
        path = {};
        const int count = 1 + (int)(rng() % 40);
        for (int i = 0; i < count; ++i) {
            const Vec2 place{ random(400), random(trial % 2 ? 60 : 400) };
            if (rng() % 2) {
                addEllipse(path, place, 1 + random(15), 1 + random(15), rng() % 2);
            } else {
                std::vector<Vec2> points;
                const int corners = 3 + (int)(rng() % 6);
                for (int corner = 0; corner < corners; ++corner) {
                    const double angle = 2 * std::numbers::pi * corner / corners;
                    const double radius = 3 + random(12);
                    points.push_back({ place.x + radius * std::cos(angle), place.y + radius * std::sin(angle) });
                }
                addPolygon(path, points);
            }
        }
        checkAsUnion("random outlines", path);
    }
}

void printTime(const char *name, const Data &path) {
    const auto start = std::chrono::steady_clock::now();
    const auto topology = prepareTopology(path, 2.0, {}, {});
    const double time = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    CHECK(topology->ok, "%s", name);
    std::printf("%s: %.2f ms\n", name, time);
}

void testTimes() {
    Data apart, together;
    for (int i = 0; i < 1000; ++i) {
        addEllipse(apart, { 10.0 * (i % 50), 10.0 * (i / 50) }, 4, 4);
        addEllipse(together, { 0.36 * i, 100 + 80 * std::sin(i * 0.1) }, 4, 4);
    }
    printTime("1000 circles apart", apart);
    printTime("1000 circles over each other", together);
}
} // namespace

int main() {
    return lightmorphtest::runTests({
        {"testFillsAreTheirUnion", testFillsAreTheirUnion},
        {"testTimes", testTimes},
    });
}
