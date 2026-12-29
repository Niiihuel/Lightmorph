//
//  Created by ktiays on 2026/11/24.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "WebGL/WebGLTestSupport.h"
#include "Scene/BackdropLayer.h"
#include "Scene/LuminanceColorMapFilter.h"
#include "Scene/ImageContent.h"
#include "WebGL/LayerRenderer.h"
#include "WebGL/RenderOutput.h"
#include <emscripten/emscripten.h>
#include <emscripten/html5.h>
#include <algorithm>
#include <cmath>
#include <exception>
#include <string>

namespace lightmorphtest {

std::shared_ptr<lightmorph::webgl::Device> sharedDevicePtr() {
    static std::shared_ptr<lightmorph::webgl::Device> instance = []() {
        emscripten_set_canvas_element_size("#canvas", 128, 128);
        auto created = lightmorph::webgl::Device::create("#canvas");
        require(created != nullptr, "could not create a WebGL 2 device on #canvas");
        return std::shared_ptr<lightmorph::webgl::Device>(std::move(created));
    }();
    instance->makeCurrent();
    return instance;
}

} // namespace lightmorphtest

namespace {

void beginTest(const char *suite, const char *name) {
    EM_ASM(
        { window['lightmorphBeginTest'](UTF8ToString($0), UTF8ToString($1)); },
        suite,
        name
    );
}

void recordResult(const char *suite, const char *name, bool passed, const char *message) {
    EM_ASM(
        { window['lightmorphRecordTestResult'](UTF8ToString($0), UTF8ToString($1), $2 !== 0, UTF8ToString($3)); },
        suite,
        name,
        passed ? 1 : 0,
        message ? message : ""
    );
}

class SolidColorMap final : public lightmorph::ImageSource {
public:
    lightmorph::Size pixelSize() const override {
        return {256, 1};
    }

    bool rasterize(size_t width, size_t height, lightmorph::Size, std::vector<uint8_t> &pixels) const override {
        pixels.assign(width * height * 4, 180);
        for (size_t i = 3; i < pixels.size(); i += 4) {
            pixels[i] = 255;
        }
        return true;
    }
};

struct AsyncLumaProbe {
    std::shared_ptr<lightmorph::webgl::Device> device;
    std::shared_ptr<lightmorph::webgl::TextureOutput> output;
    std::unique_ptr<lightmorph::webgl::LayerRenderer> renderer;
    std::shared_ptr<lightmorph::BackdropLayer> backdrop;
    uint64_t baselineErrors = 0;
    float measuredLuma = -2.0f;
    bool lumaRequired = false;
    bool callbackInvoked = false;
    bool prepareFinished = false;
    bool prepareSucceeded = false;
    int ticks = 0;
};

AsyncLumaProbe gLumaProbe;

bool pollAsyncLuma(double, void *) {
    for (int step = 0; step < 4; ++step) {
        gLumaProbe.device->processEvents();
    }
    ++gLumaProbe.ticks;
    const bool allDone = gLumaProbe.prepareFinished && (!gLumaProbe.lumaRequired || gLumaProbe.callbackInvoked);
    if (!allDone && gLumaProbe.ticks < 240) {
        return true;
    }

    if (!gLumaProbe.prepareFinished) {
        recordResult("AsyncShaderCompile", "PrepareAsyncAllPrograms", false, "timed out waiting for prepareAsync");
    } else if (!gLumaProbe.prepareSucceeded) {
        recordResult("AsyncShaderCompile", "PrepareAsyncAllPrograms", false, "prepareAsync reported a shader link failure");
    } else {
        recordResult("AsyncShaderCompile", "PrepareAsyncAllPrograms", true, "");
    }

    if (!gLumaProbe.lumaRequired) {
        recordResult("AsyncLuma", "BackdropLumaFenceReadback", true, "");
    } else if (!gLumaProbe.callbackInvoked) {
        recordResult("AsyncLuma", "BackdropLumaFenceReadback", false, "timed out waiting for glFenceSync readback");
    } else if (std::fabs(gLumaProbe.measuredLuma - 0.7152f) > 0.03f) {
        const std::string msg = "unexpected Rec.709 luma for pure green: " + std::to_string(gLumaProbe.measuredLuma);
        recordResult("AsyncLuma", "BackdropLumaFenceReadback", false, msg.c_str());
    } else if (!gLumaProbe.device->checkErrors("after async backdrop luma readback") ||
               gLumaProbe.device->errorCount() != gLumaProbe.baselineErrors) {
        recordResult("AsyncLuma", "BackdropLumaFenceReadback", false, "GL error during async luma readback");
    } else {
        recordResult("AsyncLuma", "BackdropLumaFenceReadback", true, "");
    }
    const std::string adapter = gLumaProbe.device->adapterDescription();
    gLumaProbe = {};
    EM_ASM({ window['lightmorphFinishTests'](UTF8ToString($0)); }, adapter.c_str());
    return false;
}

void startAsyncLumaTest() {
    auto device = lightmorphtest::sharedDevicePtr();
    gLumaProbe.device = device;
    gLumaProbe.baselineErrors = device->errorCount();
    gLumaProbe.output = std::make_shared<lightmorph::webgl::TextureOutput>(*device, 64, 64);
    gLumaProbe.renderer = std::make_unique<lightmorph::webgl::LayerRenderer>(device);
    gLumaProbe.renderer->setRenderScale(1);
    gLumaProbe.renderer->prepareAsync(lightmorph::webgl::TextureFormat::RGBA8, [](bool ok) {
        gLumaProbe.prepareFinished = true;
        gLumaProbe.prepareSucceeded = ok;
    });

    gLumaProbe.lumaRequired = device->capabilities().renderableFloat32();
    if (gLumaProbe.lumaRequired) {
        auto root = std::make_shared<lightmorph::Layer>();
        root->setFrame(lightmorph::Rect(0, 0, 64, 64));
        // Pure green background: Rec. 709 luminance is 0.7152.
        root->setBackgroundColor({0.0f, 1.0f, 0.0f, 1.0f});

        gLumaProbe.backdrop = std::make_shared<lightmorph::BackdropLayer>();
        gLumaProbe.backdrop->setFrame(lightmorph::Rect(8, 8, 48, 48));
        gLumaProbe.backdrop->setTracksLuma(true);
        gLumaProbe.backdrop->setLumaChangedHandler([](double luma) {
            gLumaProbe.measuredLuma = static_cast<float>(luma);
            gLumaProbe.callbackInvoked = true;
        });
        auto colorMap = std::make_shared<lightmorph::LuminanceColorMapFilter>();
        colorMap->setColorMap(std::make_shared<SolidColorMap>());
        colorMap->setAmount(1.0);
        gLumaProbe.backdrop->setFilters({colorMap});
        root->addSublayer(gLumaProbe.backdrop);

        gLumaProbe.renderer->setLayer(root);
        gLumaProbe.renderer->setOutput(gLumaProbe.output);
        if (!gLumaProbe.renderer->renderIfNeeded()) {
            recordResult("AsyncLuma", "BackdropLumaFenceReadback", false, "renderIfNeeded returned false");
            EM_ASM({ window['lightmorphFinishTests'](UTF8ToString($0)); }, device->adapterDescription().c_str());
            return;
        }
    }
    emscripten_request_animation_frame_loop(pollAsyncLuma, nullptr);
}

} // namespace

int main() {
    lightmorph::setDiagnosticSink([](const lightmorph::Diagnostic &diagnostic) {
        if (diagnostic.level == lightmorph::DiagnosticLevel::Trace) {
            return;
        }
        const std::string line = std::string(diagnostic.category ? diagnostic.category : "Lightmorph") + ": " + std::string(diagnostic.message);
        EM_ASM({ window['lightmorphLogDiagnostic'](UTF8ToString($0)); }, line.c_str());
    });

    std::vector<lightmorphtest::NamedSuiteCase> cases;
    lightmorphtest::registerDeviceAndStateCacheTests(cases);
    lightmorphtest::registerTextureAndPoolTests(cases);
    lightmorphtest::registerFrameEncoderTests(cases);
    lightmorphtest::registerDeclarationAuditTests(cases);
    lightmorphtest::registerRendererTests(cases);
    lightmorphtest::registerEncodedContentTests(cases);
    lightmorphtest::registerVideoFrameTests(cases);
    lightmorphtest::registerVariableBlurTests(cases);

    for (const lightmorphtest::NamedSuiteCase &test : cases) {
        beginTest(test.suite, test.name);
        try {
            test.run();
            recordResult(test.suite, test.name, true, "");
        } catch (const std::exception &error) {
            recordResult(test.suite, test.name, false, error.what());
        }
    }

    beginTest("AsyncLuma", "BackdropLumaFenceReadback");
    startAsyncLumaTest();
    return 0;
}
