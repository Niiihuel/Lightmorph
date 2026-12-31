//
//  Created by ktiays on 2026/11/8.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Rendering/RenderContent.h"
#include "Support/TestSupport.h"
#include <thread>
#include <vector>

using namespace lightmorph::rendering;

namespace {

SurfaceRef makeSurface(SurfaceRegistry &registry, std::shared_ptr<void> native) {
    SurfaceDescription description;
    description.requestedWidth = 64;
    description.requestedHeight = 64;
    description.allocatedWidth = 64;
    description.allocatedHeight = 64;
    return registry.add(description, std::move(native));
}

// An entry's opaque surface vouches only for the surface it was recorded with.
void opaqueSurfaceFollowsTheSurface() {
    SurfaceRegistry registry;
    RenderContent content;
    content.surface = makeSurface(registry, std::make_shared<int>(1));
    CHECK(!content.samplesOpaqueSurface());
    content.opaqueSurface = content.surface->id();
    CHECK(content.samplesOpaqueSurface());
    RenderContent filtered = content;
    filtered.surface = makeSurface(registry, std::make_shared<int>(2));
    CHECK(!filtered.samplesOpaqueSurface());
}

// A capture reads its own surface's pixel space unless it is a view of another destination; a group
// surface's texel origin is its rect's minimum corner.
void captureIdentityAndTexelOrigin() {
    SurfaceRegistry registry;
    auto native = std::make_shared<int>(3);
    CaptureTarget capture;
    capture.surface = makeSurface(registry, native);
    CHECK(capture.destination() == native.get());
    CHECK(capture.texelOrigin() == (lightmorph::Point{0, 0}));
    int destination = 0;
    capture.destinationObject = &destination;
    capture.groupSurface = true;
    capture.surfaceRect = {12, 34, 100, 200};
    CHECK(capture.destination() == &destination);
    CHECK(capture.texelOrigin() == (lightmorph::Point{12, 34}));
}

// A group's margin in target points takes the larger mapping scale.
void groupTargetMarginTakesTheLargerScale() {
    DeferredGroup group;
    group.margin = 10;
    group.context.mapping.scaleX = 2;
    group.context.mapping.scaleY = 3;
    CHECK(group.targetMargin() == 30);
    CHECK(group.clipRect.kind == ProjectionBoundsKind::Finite);
    CHECK(group.captureLimit.kind == ProjectionBoundsKind::Empty);
}

// The memory of a dropped entry serves the next one, which starts as new; another thread may drop it, and end.
void droppedEntriesLendTheirMemory() {
    auto first = makeRecycled<RenderContent>();
    first->opacity = 0.5;
    first->roundedClips.emplace_back();
    const void *memory = first.get();
    first.reset();
    auto second = makeRecycled<RenderContent>();
    CHECK(second.get() == memory);
    CHECK(second->opacity == 0 && second->roundedClips.empty());
    auto third = makeRecycled<RenderContent>();
    CHECK(third.get() != memory);
    std::thread([entry = std::move(second)]() mutable { entry.reset(); }).join();
    std::vector<std::shared_ptr<RenderContent>> many;
    for (int index = 0; index < 3000; ++index) {
        many.push_back(makeRecycled<RenderContent>());
    }
    many.clear();
}

} // namespace

int main() {
    return lightmorphtest::runTests({
        {"opaqueSurfaceFollowsTheSurface", opaqueSurfaceFollowsTheSurface},
        {"captureIdentityAndTexelOrigin", captureIdentityAndTexelOrigin},
        {"groupTargetMarginTakesTheLargerScale", groupTargetMarginTakesTheLargerScale},
        {"droppedEntriesLendTheirMemory", droppedEntriesLendTheirMemory},
    });
}
