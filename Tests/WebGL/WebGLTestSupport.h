//
//  Created by ktiays on 2026/11/24.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include "Diagnostics/Diagnostics.h"
#include "Support/TestSupport.h"
#include "WebGL/Device.h"
#include "WebGL/Readback.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>

namespace lightmorphtest {

struct NamedSuiteCase {
    const char *suite = nullptr;
    const char *name = nullptr;
    void (*run)() = nullptr;
};

std::shared_ptr<lightmorph::webgl::Device> sharedDevicePtr();

inline lightmorph::webgl::Device &sharedDevice() {
    return *sharedDevicePtr();
}

inline void requireNoDeviceErrors(uint64_t baseline = 0) {
    lightmorph::webgl::Device &device = sharedDevice();
    device.makeCurrent();
    CHECK(device.checkErrors("at the end of a test case"));
    CHECK_EQUAL(device.errorCount(), baseline);
}

inline bool nearRGBA(
    const lightmorph::webgl::TextureContents &contents,
    uint32_t x,
    uint32_t y,
    std::array<int, 4> expected,
    int tolerance = 2
) {
    if (x >= contents.width || y >= contents.height || contents.bytesPerTexel < 4) {
        return false;
    }
    const uint8_t *texel = contents.texel(x, y);
    for (size_t channel = 0; channel < 4; ++channel) {
        if (std::abs(static_cast<int>(texel[channel]) - expected[channel]) > tolerance) {
            std::fprintf(
                stderr,
                "texel (%u, %u) is %d %d %d %d (RGBA), expected %d %d %d %d (tol %d)\n",
                x,
                y,
                texel[0],
                texel[1],
                texel[2],
                texel[3],
                expected[0],
                expected[1],
                expected[2],
                expected[3],
                tolerance
            );
            return false;
        }
    }
    return true;
}

class QuietDiagnostics {
public:
    QuietDiagnostics() : sink_([](const lightmorph::Diagnostic &) {}) {}

private:
    lightmorph::ScopedDiagnosticSink sink_;
};

void registerDeviceAndStateCacheTests(std::vector<NamedSuiteCase> &cases);
void registerTextureAndPoolTests(std::vector<NamedSuiteCase> &cases);
void registerFrameEncoderTests(std::vector<NamedSuiteCase> &cases);
void registerDeclarationAuditTests(std::vector<NamedSuiteCase> &cases);
void registerRendererTests(std::vector<NamedSuiteCase> &cases);
void registerEncodedContentTests(std::vector<NamedSuiteCase> &cases);
void registerVideoFrameTests(std::vector<NamedSuiteCase> &cases);
void registerVariableBlurTests(std::vector<NamedSuiteCase> &cases);

} // namespace lightmorphtest
