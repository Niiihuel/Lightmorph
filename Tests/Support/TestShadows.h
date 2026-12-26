//
//  Created by ktiays on 2026/11/9.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include "Rendering/Shadow/ShadowDraw.h"
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace lightmorphtest {

/// A shadow backend for frame tests: path masks and the rectangle lookup become surfaces of `surfaces`
/// whose descriptions carry the mask's size; each creation appends "mask" or "shadow lookup" to
/// `calls`. `failsMasks` and `failsLookup` make the creations fail.
class TestShadows final : public lightmorph::rendering::ShadowBackend {
public:
    lightmorph::rendering::SurfaceRegistry surfaces;
    std::vector<std::string> calls;
    bool failsMasks = false;
    bool failsLookup = false;
    bool failsMeshes = false;
    double time = 0;

    double clock() override { return time; }

    lightmorph::rendering::SurfaceRef createMaskSurface(
        const std::vector<uint8_t> &,
        int width,
        int height,
        lightmorph::FrameMetrics *
    ) override {
        calls.push_back("mask");
        if (failsMasks) {
            return nullptr;
        }
        lightmorph::rendering::SurfaceDescription description;
        description.requestedWidth = description.allocatedWidth = width;
        description.requestedHeight = description.allocatedHeight = height;
        return surfaces.add(description, std::make_shared<int>(0));
    }

    lightmorph::rendering::SurfaceRef createShadowLookupSurface(lightmorph::FrameMetrics *) override {
        calls.push_back("shadow lookup");
        if (failsLookup) {
            return nullptr;
        }
        lightmorph::rendering::SurfaceDescription description;
        description.requestedWidth = description.allocatedWidth = 64;
        description.requestedHeight = description.allocatedHeight = 1;
        return surfaces.add(description, std::make_shared<int>(0));
    }

    bool prepareShadowMesh(const lightmorph::rendering::ShadowDraw &, lightmorph::DiagnosticGate &, lightmorph::FrameMetrics *) override {
        calls.push_back("shadow mesh");
        return !failsMeshes;
    }
};

} // namespace lightmorphtest
