//
//  Created by ktiays on 2026/11/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Support/VulkanTestSupport.h"
#include "Path/Path.h"
#include "Rendering/GradientDraw.h"
#include "Rendering/HalfPrecision.h"
#include "Scene/AlphaSmoothThresholdFilter.h"
#include "Scene/AlphaThresholdFilter.h"
#include "Scene/BackdropLayer.h"
#include "Scene/BlurFilter.h"
#include "Scene/ChromaticAberrationFilter.h"
#include "Scene/ColorBrightnessFilter.h"
#include "Scene/ColorMatrixFilter.h"
#include "Scene/DisplacementMapFilter.h"
#include "Scene/GlassBackgroundFilter.h"
#include "Scene/GlassForegroundFilter.h"
#include "Scene/GradientLayer.h"
#include "Scene/LuminanceColorMapFilter.h"
#include "Scene/ImageContent.h"
#include "Scene/InterpolatedContent.h"
#include "Scene/LayerOutput.h"
#include "Scene/LuminanceCurveMapFilter.h"
#include "Scene/MeshTransform.h"
#include "Scene/OpacityPairFilter.h"
#include "Scene/PortalLayer.h"
#include "Scene/SDFEffect.h"
#include "Scene/SDFElementLayer.h"
#include "Scene/SDFLayer.h"
#include "Scene/ShapeLayer.h"
#include "Scene/VariableBlurFilter.h"
#include "Scene/VibrantColorMatrixFilter.h"
#include "Vulkan/Contents/ContentRegistry.h"
#include "Rendering/Occlusion.h"
#include "Vulkan/Filters/FilterRegistry.h"
#include "Vulkan/LayerRenderer.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

using namespace lightmorph;
using namespace lightmorph::vulkan;
using lightmorphtest::ReadbackContents;
using lightmorphtest::requireNoValidationIssues;
using lightmorphtest::sharedDevicePtr;

namespace {

struct Fixture {
    std::shared_ptr<Device> device = sharedDevicePtr();
    std::shared_ptr<OffscreenOutput> output;
    vulkan::LayerRenderer renderer{device};
    std::shared_ptr<Layer> root;

    explicit Fixture(uint32_t width = 64, uint32_t height = 64)
        : output(std::make_shared<OffscreenOutput>(*device, width, height)),
          root(layer(Rect(0, 0, width, height))) {
        renderer.setRenderScale(1);
        renderer.setLayer(root);
        renderer.setOutput(output);
        renderer.frameEncoder().setAuditsDeclarations(true);
        renderer.frameEncoder().setValidatesUsages(true);
    }

    static std::shared_ptr<Layer> layer(Rect frame, std::optional<Color> background = std::nullopt) {
        auto result = std::make_shared<Layer>();
        result->setFrame(frame);
        if (background) {
            result->setBackgroundColor(*background);
        }
        return result;
    }

    ReadbackContents render() {
        CHECK(renderer.renderIfNeeded());
        const FrameEncoder &encoder = renderer.frameEncoder();
        CHECK_EQUAL(encoder.undeclaredAccessCount(), 0u);
        CHECK_EQUAL(encoder.uncoveredAccessCount(), 0u);
        CHECK_EQUAL(encoder.usageDefectCount(), 0u);
        CHECK_EQUAL(encoder.usageConflictCount(), 0u);
        auto contents = lightmorphtest::readImageLevel(*device, *output->image());
        lightmorphtest::require(contents.has_value(), "the output could not be read back");
        return std::move(*contents);
    }
};

bool nearRGBA(const ReadbackContents &contents, uint32_t x, uint32_t y, std::array<int, 4> rgba, int tolerance = 2) {
    const auto actual = contents.rgba(x, y);
    for (size_t channel = 0; channel < 4; ++channel) {
        if (std::abs(static_cast<int>(actual[channel]) - rgba[channel]) > tolerance) {
            std::fprintf(
                stderr,
                "texel (%u, %u) is %d %d %d %d (RGBA), expected %d %d %d %d\n",
                x,
                y,
                actual[0],
                actual[1],
                actual[2],
                actual[3],
                rgba[0],
                rgba[1],
                rgba[2],
                rgba[3]
            );
            return false;
        }
    }
    return true;
}

void testEmptyRootClearsTheOutput() {
    Fixture fixture;
    const uint64_t baseline = fixture.device->validationIssueCount();
    fixture.root->setBackgroundColor({1, 0, 0, 1});
    fixture.render();
    fixture.root->setBackgroundColor({0, 0, 0, 0});
    const ReadbackContents contents = fixture.render();
    CHECK(nearRGBA(contents, 0, 0, {0, 0, 0, 0}));
    CHECK(nearRGBA(contents, 63, 63, {0, 0, 0, 0}));
    CHECK_EQUAL(fixture.renderer.submittedFrameCount(), 2u);
    requireNoValidationIssues(baseline);
}

void testSolidLayersCompositeInOrder() {
    Fixture fixture;
    const uint64_t baseline = fixture.device->validationIssueCount();
    fixture.root->setBackgroundColor({1, 1, 1, 1});
    fixture.root->addSublayer(Fixture::layer(Rect(8, 8, 24, 24), Color{1, 0, 0, 1}));
    auto blue = Fixture::layer(Rect(16, 16, 24, 24), Color{0, 0, 1, 1});
    blue->setOpacity(0.5);
    fixture.root->addSublayer(blue);
    const ReadbackContents contents = fixture.render();
    CHECK(nearRGBA(contents, 2, 2, {255, 255, 255, 255}));
    CHECK(nearRGBA(contents, 10, 10, {255, 0, 0, 255}));
    CHECK(nearRGBA(contents, 20, 20, {128, 0, 128, 255}));
    CHECK(nearRGBA(contents, 36, 36, {128, 128, 255, 255}));
    requireNoValidationIssues(baseline);
}

void testAFillOfTheTargetIsClearedWith() {
    for (const double side : {64.0, 63.0}) {
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        fixture.root->addSublayer(Fixture::layer(Rect(0, 0, side, 64), Color{0.2, 0.4, 0.6, 1}));
        fixture.root->addSublayer(Fixture::layer(Rect(8, 8, 24, 24), Color{1, 0, 0, 1}));
        const ReadbackContents contents = fixture.render();
        CHECK(nearRGBA(contents, 2, 2, {51, 102, 153, 255}, 0));
        CHECK(nearRGBA(contents, 10, 10, {255, 0, 0, 255}, 0));
        CHECK(nearRGBA(contents, 63, 63, side == 64 ? std::array{51, 102, 153, 255} : std::array{0, 0, 0, 0}, 0));
        CHECK_EQUAL(fixture.renderer.frameMetrics().compositeInstances, side == 64 ? 1u : 2u);
        requireNoValidationIssues(baseline);
    }
}

void testWhatABackdropReadsIsDrawnApart() {
    std::optional<ReadbackContents> usual;
    for (const bool once : {false, true}) {
        Fixture fixture(128, 64);
        const uint64_t baseline = fixture.device->validationIssueCount();
        fixture.renderer.setDrawsTargetInOnePass(once);
        fixture.root->setBackgroundColor({1, 1, 1, 1});
        // An odd corner, and a round one beneath each backdrop: its edge tells where the pixels were laid.
        for (const double x : {3.0, 65.0}) {
            auto round = Fixture::layer(Rect(x, 5, 27, 31), Color{1, 0, 0, 1});
            round->setCornerRadius(9);
            fixture.root->addSublayer(round);
            auto backdrop = std::make_shared<BackdropLayer>();
            backdrop->setFrame(Rect(x + 2, 13, 21, 17));
            auto blur = std::make_shared<BlurFilter>();
            blur->setRadius(3);
            backdrop->setFilters({blur});
            fixture.root->addSublayer(backdrop);
            fixture.root->addSublayer(Fixture::layer(Rect(x + 6, 17, 5, 5), Color{0, 0, 1, 1}));
        }
        const ReadbackContents contents = fixture.render();
        const auto segments = fixture.renderer.frameMetrics().frameTargetSegments;
        CHECK(once ? segments == 1 : segments > 1);
        if (!usual) {
            usual = contents;
        }
        for (uint32_t y = 0; y < 64; ++y) {
            for (uint32_t x = 0; x < 128; ++x) {
                CHECK(contents.rgba(x, y) == usual->rgba(x, y));
            }
        }
        requireNoValidationIssues(baseline);
    }
}

void testRoundedBackgroundIsClipped() {
    Fixture fixture;
    const uint64_t baseline = fixture.device->validationIssueCount();
    fixture.root->setBackgroundColor({1, 1, 1, 1});
    auto rounded = Fixture::layer(Rect(16, 16, 32, 32), Color{0, 1, 0, 1});
    rounded->setCornerRadius(8);
    fixture.root->addSublayer(rounded);
    const ReadbackContents contents = fixture.render();
    CHECK(nearRGBA(contents, 16, 16, {255, 255, 255, 255}));
    CHECK(nearRGBA(contents, 32, 32, {0, 255, 0, 255}));
    CHECK(nearRGBA(contents, 16, 32, {0, 255, 0, 255}));
    requireNoValidationIssues(baseline);
}

void testGroupOpacityDrawsOffscreen() {
    Fixture fixture;
    const uint64_t baseline = fixture.device->validationIssueCount();
    auto group = Fixture::layer(Rect(0, 0, 64, 64));
    group->setOpacity(0.5);
    group->addSublayer(Fixture::layer(Rect(0, 0, 32, 32), Color{1, 0, 0, 1}));
    group->addSublayer(Fixture::layer(Rect(16, 0, 32, 32), Color{1, 0, 0, 1}));
    fixture.root->addSublayer(group);
    const ReadbackContents contents = fixture.render();
    CHECK(nearRGBA(contents, 8, 8, {128, 0, 0, 128}));
    CHECK(nearRGBA(contents, 24, 8, {128, 0, 0, 128}));
    CHECK(nearRGBA(contents, 8, 48, {0, 0, 0, 0}));
    requireNoValidationIssues(baseline);
}

class UnregisteredFilter final : public Filter {
public:
    std::shared_ptr<Filter> makeCopy() const override { return std::make_shared<UnregisteredFilter>(*this); }
};

void testUnregisteredExternalFilterReportsDiagnostic() {
    Fixture fixture;
    const uint64_t baseline = fixture.device->validationIssueCount();
    fixture.root->setBackgroundColor({1, 1, 1, 1});
    auto layer = Fixture::layer(Rect(16, 16, 32, 32), Color{1, 0, 0, 1});
    layer->setFilters({std::make_shared<UnregisteredFilter>()});
    fixture.root->addSublayer(layer);
    unsigned errorCount = 0;
    {
        ScopedDiagnosticSink sink([&](const Diagnostic &diag) {
            if (diag.level == DiagnosticLevel::Error) {
                ++errorCount;
            }
        });
        fixture.render();
    }
    CHECK_GREATER_EQUAL(errorCount, 1u);
    CHECK_EQUAL(fixture.renderer.submittedFrameCount(), 1u);
    requireNoValidationIssues(baseline);
}

class RegisteredClearFilter final : public Filter {
public:
    explicit RegisteredClearFilter(Color fill) : fill_(fill) {}
    const Color &fill() const { return fill_; }
    std::shared_ptr<Filter> makeCopy() const override { return std::make_shared<RegisteredClearFilter>(*this); }

private:
    Color fill_;
};

class RegisteredClearFilterPass final : public FilterPass {
public:
    explicit RegisteredClearFilterPass(const RegisteredClearFilter &model) : model_(model) {}

    std::optional<rendering::FilterOutput> apply(
        const rendering::FilterInputs &,
        FilterContext &context
    ) override {
        rendering::SurfaceRef out = context.acquireOutput ? context.acquireOutput() : nullptr;
        if (!out) {
            return std::nullopt;
        }
        const Color &fill = model_.fill();
        const size_t op = context.encoder.beginDraw({
            out,
            rendering::LoadAction::clear,
            rendering::StoreAction::store,
            {fill.red, fill.green, fill.blue, fill.alpha},
        });
        context.encoder.endDraw(op);
        return rendering::FilterOutput{out, colorEncoding()};
    }

private:
    const RegisteredClearFilter &model_;
};

class RegisteredContent final : public ImageContent {
public:
    explicit RegisteredContent(Color fill) : ImageContent(nullptr), fill_(fill) {}
    const Color &fill() const { return fill_; }
    Size contentSize(double scale) override { return {16 * scale, 16 * scale}; }
    std::shared_ptr<LayerContent> makeCopy() const override { return std::make_shared<RegisteredContent>(fill_); }

private:
    Color fill_;
};

class RegisteredContentRasterizer final : public ContentRasterizer {
public:
    explicit RegisteredContentRasterizer(RegisteredContent &model) : model_(model) {}
    LayerContent &model() const override { return model_; }
    bool isImageContent() const override { return false; }
    rendering::SurfaceRef standaloneSurface(Size, ContentContext &context) override {
        Image::Descriptor descriptor;
        descriptor.width = 16;
        descriptor.height = 16;
        descriptor.format = imageFormat(PixelFormat::BGRA8Unorm, context.device.capabilities());
        descriptor.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
            VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        auto img = Image::create(context.device, descriptor);
        if (!img) {
            return nullptr;
        }
        rendering::SurfaceRef surface = context.surfaces.surface(img);
        const Color &fill = model_.fill();
        const size_t op = context.encoder.beginDraw({
            surface,
            rendering::LoadAction::clear,
            rendering::StoreAction::store,
            {fill.red, fill.green, fill.blue, fill.alpha},
        });
        context.encoder.endDraw(op);
        return surface;
    }

private:
    RegisteredContent &model_;
};

void testExternalFactoriesExecuteCustomPassAndContent() {
    static const bool registered = [] {
        registerFilterPassFactory({
            matchesFilter<RegisteredClearFilter>,
            +[](const Filter &filter) -> std::unique_ptr<FilterPass> {
                return std::make_unique<RegisteredClearFilterPass>(
                    static_cast<const RegisteredClearFilter &>(filter)
                );
            },
            true,
        });
        registerContentRasterizerFactory({
            matchesContent<RegisteredContent>,
            +[](const std::shared_ptr<LayerContent> &content) -> std::shared_ptr<ContentRasterizer> {
                return std::make_shared<RegisteredContentRasterizer>(
                    static_cast<RegisteredContent &>(*content)
                );
            },
            true,
        });
        return true;
    }();
    (void)registered;

    Fixture fixture;
    const uint64_t baseline = fixture.device->validationIssueCount();
    fixture.root->setBackgroundColor({1, 1, 1, 1});

    auto filtered = Fixture::layer(Rect(4, 4, 24, 24), Color{1, 0, 0, 1});
    filtered->setFilters({std::make_shared<RegisteredClearFilter>(Color{0, 1, 0, 1})});
    fixture.root->addSublayer(filtered);

    auto customContent = Fixture::layer(Rect(36, 36, 16, 16));
    customContent->setContent(std::make_shared<RegisteredContent>(Color{0, 0, 1, 1}));
    fixture.root->addSublayer(customContent);

    const ReadbackContents contents = fixture.render();
    CHECK(nearRGBA(contents, 16, 16, {0, 255, 0, 255}));
    CHECK(nearRGBA(contents, 44, 44, {0, 0, 255, 255}));
    requireNoValidationIssues(baseline);
}

void testPathShadowSamplesCoreMask() {
    Fixture fixture;
    const uint64_t baseline = fixture.device->validationIssueCount();
    auto shadowed = Fixture::layer(Rect(8, 16, 32, 32), Color{0, 0, 1, 1});
    shadowed->setShadowOpacity(1);
    shadowed->setShadowRadius(2);
    shadowed->setShadowOffset({20, 0});
    shadowed->setShadowPath(Path::ellipse(Rect(0, 0, 32, 32)).data());
    fixture.root->addSublayer(shadowed);
    const ReadbackContents contents = fixture.render();
    CHECK(nearRGBA(contents, 20, 32, {0, 0, 255, 255}));
    CHECK(contents.rgba(54, 32)[3] > 200);
    const uint8_t edge = contents.rgba(60, 32)[3];
    CHECK(edge > 30 && edge < 225);
    CHECK(nearRGBA(contents, 60, 4, {0, 0, 0, 0}));
    requireNoValidationIssues(baseline);
}

std::shared_ptr<Layer> shadowedLayer(Rect frame, double cornerRadius) {
    auto layer = Fixture::layer(frame, Color{0, 0, 1, 1});
    layer->setCornerRadius(cornerRadius);
    layer->setShadowOpacity(1);
    layer->setShadowRadius(2);
    layer->setShadowOffset({8, 8});
    layer->setShadowPathIsBounds(true);
    return layer;
}

void testRectangleShadowIsDrawn() {
    Fixture fixture;
    const uint64_t baseline = fixture.device->validationIssueCount();
    fixture.root->addSublayer(shadowedLayer(Rect(8, 8, 32, 32), 0));
    const ReadbackContents contents = fixture.render();
    CHECK(nearRGBA(contents, 20, 20, {0, 0, 255, 255}));
    CHECK(contents.rgba(44, 44)[3] > 200);
    const uint8_t edge = contents.rgba(48, 30)[3];
    CHECK(edge > 30 && edge < 225);
    CHECK(nearRGBA(contents, 60, 60, {0, 0, 0, 0}));
    requireNoValidationIssues(baseline);
}

void testRoundedShadowFollowsCorners() {
    Fixture fixture;
    const uint64_t baseline = fixture.device->validationIssueCount();
    fixture.root->addSublayer(shadowedLayer(Rect(8, 8, 32, 32), 6));
    const ReadbackContents contents = fixture.render();
    CHECK(contents.rgba(44, 30)[3] > 200);
    CHECK(contents.rgba(47, 47)[3] < 60);
    requireNoValidationIssues(baseline);
}

void testPunchoutShadowLeavesTheLayerArea() {
    Fixture fixture;
    const uint64_t baseline = fixture.device->validationIssueCount();
    auto layer = Fixture::layer(Rect(16, 16, 32, 32));
    layer->setCornerRadius(4);
    layer->setShadowOpacity(1);
    layer->setShadowRadius(2);
    layer->setShadowPathIsBounds(true);
    layer->setPunchoutShadow(true);
    layer->setShadowOffset({0, 0});
    fixture.root->addSublayer(layer);
    const ReadbackContents contents = fixture.render();
    CHECK(nearRGBA(contents, 32, 32, {0, 0, 0, 0}));
    const uint8_t halo = contents.rgba(32, 48)[3];
    CHECK(halo > 60 && halo < 160);
    CHECK(contents.rgba(32, 51)[3] > 5);
    requireNoValidationIssues(baseline);
}

void testRotatedLayerIsProjected() {
    Fixture fixture;
    const uint64_t baseline = fixture.device->validationIssueCount();
    auto rotated = Fixture::layer(Rect(16, 16, 32, 32), Color{0, 0, 1, 1});
    rotated->setTransform(Transform3D::rotation(std::numbers::pi / 4, 0, 0, 1));
    fixture.root->addSublayer(rotated);
    const ReadbackContents contents = fixture.render();
    CHECK(nearRGBA(contents, 32, 32, {0, 0, 255, 255}));
    CHECK(nearRGBA(contents, 32, 12, {0, 0, 255, 255}));
    CHECK(nearRGBA(contents, 17, 17, {0, 0, 0, 0}));
    requireNoValidationIssues(baseline);
}

class QuadrantImage final : public ImageSource {
public:
    explicit QuadrantImage(double size) : size_(size) {}
    Size pixelSize() const override { return {size_, size_}; }
    bool rasterize(size_t width, size_t height, Size contentSize, std::vector<uint8_t> &pixels) const override {
        pixels.resize(width * height * 4);
        for (size_t y = 0; y < height; ++y) {
            for (size_t x = 0; x < width; ++x) {
                const bool right = x >= contentSize.width / 2;
                const bool bottom = y >= contentSize.height / 2;
                // Premultiplied BGRA8, matching ImageSource::rasterize's contract.
                const std::array<uint8_t, 4> bgra = !bottom
                    ? (right ? std::array<uint8_t, 4>{0, 255, 0, 255} : std::array<uint8_t, 4>{0, 0, 255, 255})
                    : (right ? std::array<uint8_t, 4>{128, 128, 128, 128} : std::array<uint8_t, 4>{255, 0, 0, 255});
                std::copy(bgra.begin(), bgra.end(), pixels.begin() + (y * width + x) * 4);
            }
        }
        return true;
    }

private:
    double size_;
};

void testImageContentDrawsFromAtlasAndStandaloneMipmaps() {
    Fixture fixture;
    const uint64_t baseline = fixture.device->validationIssueCount();
    auto image = Fixture::layer(Rect(16, 16, 32, 32));
    image->setContent(std::make_shared<ImageContent>(std::make_shared<QuadrantImage>(32)));
    fixture.root->addSublayer(image);
    ReadbackContents contents = fixture.render();
    CHECK(nearRGBA(contents, 22, 22, {255, 0, 0, 255}));
    CHECK(nearRGBA(contents, 42, 22, {0, 255, 0, 255}));
    CHECK(nearRGBA(contents, 22, 42, {0, 0, 255, 255}));
    CHECK(nearRGBA(contents, 42, 42, {128, 128, 128, 128}));
    CHECK(nearRGBA(contents, 8, 8, {0, 0, 0, 0}));

    image->setPosition({40, 40});
    contents = fixture.render();
    CHECK(nearRGBA(contents, 30, 30, {255, 0, 0, 255}));
    CHECK(nearRGBA(contents, 50, 50, {128, 128, 128, 128}));

    // Minified below 0.5x (`kMinificationThreshold`): standalone trilinear mipmapped surface.
    auto minified = Fixture::layer(Rect(0, 0, 16, 16));
    minified->setContent(std::make_shared<ImageContent>(std::make_shared<QuadrantImage>(128)));
    fixture.root->addSublayer(minified);
    contents = fixture.render();
    CHECK(nearRGBA(contents, 3, 3, {255, 0, 0, 255}));
    CHECK(nearRGBA(contents, 12, 3, {0, 255, 0, 255}));
    requireNoValidationIssues(baseline);
}

// Contents that come and go pack the atlas again: what stays is moved with its pixels, and is not drawn
// into it again.
void testContentsKeepTheirPixelsWhenTheAtlasIsPackedAgain() {
    Fixture fixture;
    const uint64_t baseline = fixture.device->validationIssueCount();
    const auto picture = [&](Rect frame, double size) {
        auto layer = Fixture::layer(frame);
        layer->setContent(std::make_shared<ImageContent>(std::make_shared<QuadrantImage>(size)));
        fixture.root->addSublayer(layer);
        return layer;
    };
    std::vector<std::shared_ptr<Layer>> large;
    for (int index = 0; index < 3; ++index) {
        large.push_back(picture(Rect(0, 48, 350, 350), 350));
    }
    picture(Rect(0, 0, 20, 20), 20);
    picture(Rect(24, 0, 36, 36), 36);
    fixture.render();
    for (const auto &layer : large) {
        layer->removeFromSuperlayer();
    }
    const ReadbackContents contents = fixture.render();
    const auto &metrics = fixture.renderer.frameMetrics();
    CHECK_EQUAL(metrics.atlasRebuilds, 1u);
    CHECK_EQUAL(metrics.atlasRasterAttempts, 0u);
    for (const auto &[x, size] : {std::pair{0, 20}, std::pair{24, 36}}) {
        CHECK(nearRGBA(contents, x, 0, {255, 0, 0, 255}));
        CHECK(nearRGBA(contents, x + size - 1, 0, {0, 255, 0, 255}));
        CHECK(nearRGBA(contents, x, size - 1, {0, 0, 255, 255}));
        CHECK(nearRGBA(contents, x + size - 1, size - 1, {128, 128, 128, 128}));
    }
    requireNoValidationIssues(baseline);
}

// An image outside the window takes no texture until it comes in. What the renderer gives back when memory is short
// comes back with the next frame, and holds only what shows.
void testImagesOutsideTheWindowTakeNoTexture() {
    Fixture fixture;
    const uint64_t baseline = fixture.device->validationIssueCount();
    const auto list = Fixture::layer(Rect(0, 0, 64, 800));
    for (int index = 0; index < 10; ++index) {
        auto picture = Fixture::layer(Rect(0, index * 80, 64, 64));
        picture->setContent(std::make_shared<ImageContent>(std::make_shared<QuadrantImage>(400)));
        list->addSublayer(picture);
    }
    fixture.root->addSublayer(list);
    const auto &metrics = fixture.renderer.frameMetrics();
    const auto expectPicture = [&](const ReadbackContents &contents) {
        CHECK(nearRGBA(contents, 8, 8, {255, 0, 0, 255}));
        CHECK(nearRGBA(contents, 56, 8, {0, 255, 0, 255}));
        CHECK(nearRGBA(contents, 8, 56, {0, 0, 255, 255}));
    };
    expectPicture(fixture.render());
    CHECK_EQUAL(metrics.atlasRasterAttempts, 1u);
    CHECK_EQUAL(metrics.dedicatedSlots, 1u);
    list->setPosition(Point(32, 400 - 160));
    expectPicture(fixture.render());
    CHECK_EQUAL(metrics.atlasRasterAttempts, 1u);
    CHECK_EQUAL(metrics.dedicatedSlots, 2u);
    fixture.renderer.releaseTransientResources();
    expectPicture(fixture.render());
    CHECK_EQUAL(metrics.atlasRasterAttempts, 1u);
    CHECK_EQUAL(metrics.dedicatedSlots, 1u);
    requireNoValidationIssues(baseline);
}

// Layers that show one image share its place in the atlas, whenever they begin to.
void testLayersShareTheRasterOfAnImage() {
    Fixture fixture;
    const uint64_t baseline = fixture.device->validationIssueCount();
    const auto image = std::make_shared<ImageContent>(std::make_shared<QuadrantImage>(16));
    const auto show = [&](Rect frame) {
        auto layer = Fixture::layer(frame);
        layer->setContent(image);
        fixture.root->addSublayer(layer);
    };
    show(Rect(0, 0, 16, 16));
    show(Rect(20, 0, 16, 16));
    fixture.render();
    CHECK_EQUAL(fixture.renderer.frameMetrics().atlasRasterAttempts, 1u);
    show(Rect(40, 0, 16, 16));
    const ReadbackContents contents = fixture.render();
    CHECK_EQUAL(fixture.renderer.frameMetrics().atlasRasterAttempts, 0u);
    for (const int x : {0, 20, 40}) {
        CHECK(nearRGBA(contents, x + 2, 2, {255, 0, 0, 255}));
        CHECK(nearRGBA(contents, x + 13, 13, {128, 128, 128, 128}));
    }
    requireNoValidationIssues(baseline);
}

// A transition between two images shows a content of its own type, which is an image too.
void testInterpolatedImageIsDrawn() {
    Fixture fixture;
    const uint64_t baseline = fixture.device->validationIssueCount();
    const auto image = std::make_shared<ImageContent>(std::make_shared<QuadrantImage>(32));
    auto layer = Fixture::layer(Rect(16, 16, 32, 32));
    layer->setContent(lightmorph::interpolateContents(
        image, std::make_shared<ImageContent>(std::make_shared<QuadrantImage>(32)), 0.5
    ));
    CHECK(layer->content() != image);
    fixture.root->addSublayer(layer);
    const ReadbackContents contents = fixture.render();
    CHECK(nearRGBA(contents, 22, 22, {255, 0, 0, 255}));
    CHECK(nearRGBA(contents, 42, 42, {128, 128, 128, 128}));
    requireNoValidationIssues(baseline);
}

std::shared_ptr<ShapeLayer> shape(Rect frame, const Path &path) {
    auto layer = std::make_shared<ShapeLayer>();
    layer->setFrame(frame);
    layer->setPath(path.data());
    return layer;
}

void testFilledPathStrokeAndTranslucentAtlas() {
    {
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        auto circle = shape(Rect(16, 16, 32, 32), Path::ellipse(Rect(0, 0, 32, 32)));
        circle->setFillColor({1, 0, 0, 1});
        fixture.root->addSublayer(circle);
        const ReadbackContents contents = fixture.render();
        CHECK(nearRGBA(contents, 32, 32, {255, 0, 0, 255}));
        CHECK(nearRGBA(contents, 32, 18, {255, 0, 0, 255}));
        CHECK(nearRGBA(contents, 17, 17, {0, 0, 0, 0}));
        const uint8_t alpha = contents.rgba(20, 20)[3];
        CHECK(alpha > 40 && alpha < 160);
        requireNoValidationIssues(baseline);
    }
    {
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        auto square = shape(Rect(16, 16, 32, 32), Path::rectangle(Rect(4, 4, 24, 24)));
        square->setFillColor({1, 0, 0, 1});
        square->setStrokeColor({0, 0, 1, 1});
        path::StrokeStyle style;
        style.width = 4;
        square->setStroke(style);
        fixture.root->addSublayer(square);
        const ReadbackContents contents = fixture.render();
        CHECK(nearRGBA(contents, 32, 32, {255, 0, 0, 255}));
        CHECK(nearRGBA(contents, 20, 32, {0, 0, 255, 255}));
        CHECK(nearRGBA(contents, 23, 32, {255, 0, 0, 255}));
        CHECK(nearRGBA(contents, 17, 32, {0, 0, 0, 0}));
        requireNoValidationIssues(baseline);
    }
    {
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        auto circle = shape(Rect(16, 16, 32, 32), Path::ellipse(Rect(0, 0, 32, 32)));
        circle->setFillColor({0, 1, 0, 0.5f});
        fixture.root->addSublayer(circle);
        const ReadbackContents contents = fixture.render();
        CHECK(nearRGBA(contents, 32, 32, {0, 128, 0, 128}));
        CHECK(nearRGBA(contents, 17, 17, {0, 0, 0, 0}));
        requireNoValidationIssues(baseline);
    }
}

void testCornerMaskClipsSublayers() {
    Fixture fixture;
    const uint64_t baseline = fixture.device->validationIssueCount();
    fixture.root->setBackgroundColor({1, 1, 1, 1});
    auto container = Fixture::layer(Rect(8, 8, 48, 48));
    container->setCornerRadius(12);
    container->setClipToBounds(true);
    container->addSublayer(Fixture::layer(Rect(-8, -8, 64, 64), Color{1, 0, 0, 1}));
    container->addSublayer(Fixture::layer(Rect(24, 24, 16, 16), Color{0, 0, 1, 1}));
    fixture.root->addSublayer(container);
    const ReadbackContents contents = fixture.render();
    CHECK(nearRGBA(contents, 8, 8, {255, 255, 255, 255}));
    CHECK(nearRGBA(contents, 55, 55, {255, 255, 255, 255}));
    CHECK(nearRGBA(contents, 40, 40, {0, 0, 255, 255}));
    CHECK(nearRGBA(contents, 30, 30, {255, 0, 0, 255}));
    CHECK(nearRGBA(contents, 12, 32, {255, 0, 0, 255}));
    CHECK(nearRGBA(contents, 4, 32, {255, 255, 255, 255}));
    CHECK(nearRGBA(contents, 32, 60, {255, 255, 255, 255}));
    // On programmable-blending GPUs, the aliased corner-mask attachment handles the container
    // inside the single unbroken pass, which the copy to the output follows; without programmable blending, Vulkan
    // clips per entry in-pass when only one child crosses the curved corners.
    if (fixture.device->capabilities().readsOwnAttachment() &&
        fixture.device->capabilities().supportsIndependentBlend) {
        CHECK_EQUAL(fixture.renderer.cornerMaskCount(), 1u);
        CHECK_EQUAL(fixture.renderer.frameEncoder().lastSchedule().passes, 2u);
    } else {
        CHECK_EQUAL(fixture.renderer.cornerMaskCount(), 0u);
    }

    // When a second child also crosses the curved corner boundary, the packed corner-mask path runs.
    container->addSublayer(Fixture::layer(Rect(24, 24, 32, 32), Color{0, 1, 0, 1}));
    const ReadbackContents masked = fixture.render();
    CHECK(nearRGBA(masked, 8, 8, {255, 255, 255, 255}));
    CHECK(nearRGBA(masked, 55, 55, {255, 255, 255, 255}));
    CHECK(nearRGBA(masked, 40, 40, {0, 255, 0, 255}));
    CHECK(nearRGBA(masked, 30, 30, {255, 0, 0, 255}));
    CHECK(nearRGBA(masked, 32, 60, {255, 255, 255, 255}));
    CHECK_GREATER(fixture.renderer.cornerMaskCount(), 0u);
    requireNoValidationIssues(baseline);
}

std::shared_ptr<ColorMatrixFilter> swapRedAndBlue() {
    auto filter = std::make_shared<ColorMatrixFilter>();
    ColorMatrix matrix;
    matrix.m11 = 0;
    matrix.m13 = 1;
    matrix.m31 = 1;
    matrix.m33 = 0;
    filter->setColorMatrix(matrix);
    return filter;
}

void testPointwiseFiltersAndColorMatrices() {
    {
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        auto layer = Fixture::layer(Rect(16, 16, 32, 32), Color{1, 0, 0, 1});
        layer->setFilters({swapRedAndBlue()});
        fixture.root->addSublayer(layer);
        const ReadbackContents contents = fixture.render();
        CHECK(nearRGBA(contents, 32, 32, {0, 0, 255, 255}));
        CHECK(nearRGBA(contents, 8, 8, {0, 0, 0, 0}));
        requireNoValidationIssues(baseline);
    }
    {
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        auto layer = Fixture::layer(Rect(16, 16, 32, 32), Color{1, 0, 0, 0.6f});
        auto threshold = std::make_shared<AlphaThresholdFilter>();
        threshold->setAmount(0.5);
        threshold->setColor({0, 1, 0, 1});
        layer->setFilters({threshold});
        fixture.root->addSublayer(layer);
        const ReadbackContents contents = fixture.render();
        CHECK(nearRGBA(contents, 32, 32, {0, 255, 0, 255}));
        requireNoValidationIssues(baseline);
    }
    {
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        auto layer = Fixture::layer(Rect(16, 16, 32, 32), Color{0.4f, 0.4f, 0.4f, 1});
        auto brightness = std::make_shared<ColorBrightnessFilter>();
        brightness->setAmount(0.2);
        layer->setFilters({brightness});
        fixture.root->addSublayer(layer);
        const ReadbackContents contents = fixture.render();
        CHECK(nearRGBA(contents, 32, 32, {153, 153, 153, 255}));
        requireNoValidationIssues(baseline);
    }
    {
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        auto layer = Fixture::layer(Rect(16, 16, 32, 32), Color{1, 0, 0, 0.5f});
        auto pair = std::make_shared<OpacityPairFilter>();
        pair->setAmount(0.5);
        layer->setFilters({pair});
        fixture.root->addSublayer(layer);
        const ReadbackContents contents = fixture.render();
        CHECK(nearRGBA(contents, 32, 32, {85, 0, 0, 85}));
        requireNoValidationIssues(baseline);
    }
    {
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        auto layer = Fixture::layer(Rect(16, 16, 32, 32), Color{1, 0, 0, 0.5f});
        auto smooth = std::make_shared<AlphaSmoothThresholdFilter>();
        smooth->setStart(0.25);
        smooth->setEnd(0.75);
        smooth->setAmount(0.5);
        smooth->setColor({0, 0, 1, 1});
        layer->setFilters({smooth});
        fixture.root->addSublayer(layer);
        const ReadbackContents contents = fixture.render();
        CHECK(nearRGBA(contents, 32, 32, {0, 0, 128, 128}));
        requireNoValidationIssues(baseline);
    }
}

double stepCoverage(double x, double edge, double sigma) {
    return 0.5 * std::erfc(-(x - edge) / (sigma * std::sqrt(2.0)));
}

double intervalCoverage(double x, double lo, double hi, double sigma) {
    return stepCoverage(x, lo, sigma) - stepCoverage(x, hi, sigma);
}

void checkBlurredSquare(double radius, int tolerance) {
    Fixture fixture;
    const uint64_t baseline = fixture.device->validationIssueCount();
    auto layer = Fixture::layer(Rect(16, 16, 32, 32), Color{1, 0, 0, 1});
    auto blur = std::make_shared<BlurFilter>();
    blur->setRadius(radius);
    layer->setFilters({blur});
    fixture.root->addSublayer(layer);
    const ReadbackContents contents = fixture.render();

    int worst = 0;
    for (uint32_t y = 0; y < 64; y += 3) {
        for (uint32_t x = 0; x < 64; x += 3) {
            const double coverage = intervalCoverage(x + 0.5, 16, 48, radius) * intervalCoverage(y + 0.5, 16, 48, radius);
            const int expected = static_cast<int>(std::lround(coverage * 255));
            const auto pixel = contents.rgba(x, y);
            worst = std::max({worst, std::abs(int(pixel[0]) - expected), std::abs(int(pixel[3]) - expected)});
            CHECK(pixel[1] == 0 && pixel[2] == 0);
        }
    }
    if (worst > tolerance) {
        std::fprintf(stderr, "blur radius %g is %d levels from analytic Gaussian (tolerance %d)\n", radius, worst, tolerance);
    }
    CHECK(worst <= tolerance);
    CHECK(std::abs(int(contents.rgba(14, 32)[3]) - int(contents.rgba(49, 32)[3])) <= 1);
    CHECK(std::abs(int(contents.rgba(32, 14)[3]) - int(contents.rgba(32, 49)[3])) <= 1);
    requireNoValidationIssues(baseline);
}

void testGaussianBlurNarrowDownsampledAndNormalized() {
    checkBlurredSquare(2, 4);
    checkBlurredSquare(10, 8);

    Fixture fixture;
    const uint64_t baseline = fixture.device->validationIssueCount();
    fixture.root->setBackgroundColor({1, 1, 1, 1});
    auto layer = Fixture::layer(Rect(16, 16, 32, 32), Color{0, 0, 1, 1});
    layer->addSublayer(Fixture::layer(Rect(0, 0, 16, 32), Color{1, 0, 0, 1}));
    auto blur = std::make_shared<BlurFilter>();
    blur->setRadius(4);
    blur->setNormalizesEdges(true);
    layer->setFilters({blur});
    fixture.root->addSublayer(layer);
    const ReadbackContents contents = fixture.render();
    CHECK(nearRGBA(contents, 17, 17, {255, 0, 0, 255}, 3));
    CHECK(nearRGBA(contents, 46, 46, {0, 0, 255, 255}, 3));
    CHECK(nearRGBA(contents, 8, 8, {255, 255, 255, 255}));
    const auto seam = contents.rgba(32, 32);
    CHECK(seam[0] > 64 && seam[0] < 192 && seam[2] > 64 && seam[2] < 192 && seam[3] == 255);
    requireNoValidationIssues(baseline);
}

std::shared_ptr<Layer> backdropScene(Fixture &fixture) {
    fixture.root->setBackgroundColor({1, 1, 1, 1});
    fixture.root->addSublayer(Fixture::layer(Rect(0, 0, 32, 64), Color{1, 0, 0, 1}));
    return fixture.root;
}

std::shared_ptr<Layer> vibrantTitle(Rect frame, double opacity) {
    auto title = Fixture::layer(frame);
    auto filter = std::make_shared<VibrantColorMatrixFilter>();
    ColorMatrix matrix;
    matrix.m11 = matrix.m22 = matrix.m33 = 0.3125f;
    matrix.m15 = matrix.m25 = matrix.m35 = -0.25f;
    filter->setColorMatrix(matrix);
    filter->setBackdropAware(true);
    title->setFilters({filter});
    title->setOpacity(opacity);
    title->addSublayer(Fixture::layer(Rect(0, 0, frame.size.width, frame.size.height), Color{1, 1, 1, 1}));
    return title;
}

void testBackdropCapturesAndVibrancy() {
    {
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        backdropScene(fixture);
        auto backdrop = std::make_shared<BackdropLayer>();
        backdrop->setFrame(Rect(16, 16, 32, 32));
        backdrop->setFilters({swapRedAndBlue()});
        fixture.root->addSublayer(backdrop);
        const ReadbackContents contents = fixture.render();
        CHECK(nearRGBA(contents, 20, 32, {0, 0, 255, 255}));
        CHECK(nearRGBA(contents, 40, 32, {255, 255, 255, 255}));
        CHECK(nearRGBA(contents, 8, 32, {255, 0, 0, 255}));
        requireNoValidationIssues(baseline);
    }
    {
        const float grey = 252.0f / 255;
        for (const bool nested : {false, true}) {
            Fixture fixture;
            const uint64_t baseline = fixture.device->validationIssueCount();
            fixture.renderer.setRecordsFrameMetrics(true);
            fixture.root->setBackgroundColor({grey, grey, grey, 1});
            auto title = vibrantTitle(Rect(8, 8, 48, 48), 0.2);
            if (nested) {
                auto group = Fixture::layer(Rect(0, 0, 64, 64));
                group->setFilters({swapRedAndBlue()});
                group->addSublayer(title);
                fixture.root->addSublayer(group);
            } else {
                fixture.root->addSublayer(title);
            }
            const ReadbackContents contents = fixture.render();
            CHECK(nearRGBA(contents, 32, 32, {205, 205, 205, 255}));
            CHECK(nearRGBA(contents, 4, 4, {252, 252, 252, 255}));
            if (!nested && fixture.device->capabilities().readsOwnAttachment()) {
                CHECK_GREATER_EQUAL(fixture.renderer.frameMetrics().inPlaceBackdropStages, 1u);
            }
            if (nested) {
                CHECK_EQUAL(fixture.renderer.frameMetrics().backdropCaptures, 0u);
            }
            requireNoValidationIssues(baseline);
        }
    }
}

void testVariableBlurAndImageShadow() {
    {
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        auto layer = Fixture::layer(Rect(8, 8, 48, 48), Color{1, 1, 1, 1});
        for (int x = 0; x < 48; x += 8) {
            layer->addSublayer(Fixture::layer(Rect(x, 0, 4, 48), Color{1, 0, 0, 1}));
        }
        auto blur = std::make_shared<VariableBlurFilter>();
        blur->setRadius(4);
        auto mask = Fixture::layer(Rect(0, 0, 24, 48), Color{0, 0, 0, 1});
        mask->setCompositesInParent(false);
        layer->addSublayer(mask);
        blur->setMask(mask);
        layer->setFilters({blur});
        fixture.root->addSublayer(layer);
        const ReadbackContents contents = fixture.render();
        const auto blurred = contents.rgba(28, 32);
        CHECK(blurred[2] > 80 && blurred[2] < 176 && blurred[0] >= 245 && blurred[3] >= 245);
        CHECK(contents.rgba(10, 32)[3] < contents.rgba(18, 32)[3]);
        CHECK(nearRGBA(contents, 41, 32, {255, 0, 0, 255}));
        CHECK(nearRGBA(contents, 45, 32, {255, 255, 255, 255}));
        requireNoValidationIssues(baseline);
    }
    {
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        auto circle = shape(Rect(12, 8, 32, 32), Path::ellipse(Rect(0, 0, 32, 32)));
        circle->setFillColor({1, 0, 0, 1});
        circle->setShadowOpacity(1);
        circle->setShadowColor(Color{0, 0, 1, 1});
        circle->setShadowRadius(2);
        circle->setShadowOffset({8, 12});
        fixture.root->addSublayer(circle);
        const ReadbackContents contents = fixture.render();
        CHECK(nearRGBA(contents, 28, 24, {255, 0, 0, 255}));
        const auto shadow = contents.rgba(44, 44);
        CHECK(shadow[0] == 0 && shadow[1] == 0 && shadow[3] > 230 && shadow[2] == shadow[3]);
        const auto edge = contents.rgba(36, 52);
        CHECK(edge[0] == 0 && edge[1] == 0 && edge[3] > 20 && edge[3] < 235);
        requireNoValidationIssues(baseline);
    }
}

std::shared_ptr<SDFLayer> glassScene(Fixture &fixture) {
    backdropScene(fixture);
    fixture.root->addSublayer(Fixture::layer(Rect(0, 40, 64, 6), Color{0, 0, 1, 1}));
    auto shapeLayer = std::make_shared<SDFLayer>();
    shapeLayer->setFrame(Rect(0, 0, 64, 64));
    shapeLayer->setEffect(SDFOutputEffect{});
    shapeLayer->setCompositesInParent(false);
    auto element = std::make_shared<SDFElementLayer>();
    element->setFrame(Rect(12, 12, 40, 40));
    element->setCornerRadius(8);
    element->setCornerCurve(CornerCurve::Circular);
    shapeLayer->addSublayer(element);
    fixture.root->addSublayer(shapeLayer);
    return shapeLayer;
}

void testGlassBackgroundAndForeground() {
    {
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        auto glass = std::make_shared<GlassBackgroundFilter>();
        glass->setShape(glassScene(fixture));
        fixture.root->setFilters({glass});
        const ReadbackContents contents = fixture.render();
        CHECK_EQUAL(contents.rgba(32, 32)[3], 255u);
        CHECK(nearRGBA(contents, 2, 2, {0, 0, 0, 0}));
        requireNoValidationIssues(baseline);
    }
    {
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        auto glass = std::make_shared<GlassForegroundFilter>();
        glass->setShape(glassScene(fixture));
        fixture.root->setFilters({glass});
        fixture.render();
        requireNoValidationIssues(baseline);
    }
}

std::shared_ptr<SDFElementLayer> sdfElement(Rect frame, double radius) {
    auto element = std::make_shared<SDFElementLayer>();
    element->setFrame(frame);
    element->setCornerRadius(radius);
    element->setCornerCurve(CornerCurve::Circular);
    return element;
}

void testAllSDFFieldVariants() {
    for (int kind = 0; kind <= 6; ++kind) {
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        fixture.root->setBackgroundColor({0.2, 0.2, 0.2, 1});
        auto field = std::make_shared<SDFLayer>();
        field->setFrame(Rect(0, 0, 64, 64));
        if (kind == 0) {
            field->addSublayer(sdfElement(Rect(12, 12, 40, 40), 8));
        } else {
            field->addSublayer(sdfElement(Rect(4, 4, 32, 32), 8));
            auto second = kind == 2 ? sdfElement(Rect(16, 16, 12, 12), 6) : sdfElement(Rect(26, 26, 32, 32), 6);
            if (kind == 2) {
                second->setOperation(SDFElementOperation::Subtraction);
            }
            field->addSublayer(second);
            field->setSmoothness(8);
        }
        if (kind == 3) {
            field->setEffect(SDFGlassDisplacementEffect{});
        } else if (kind == 4 || kind == 5) {
            SDFKeyFillHighlightEffect effect;
            if (kind == 5) {
                effect.diffuseHeightScale = 1;
                effect.diffuseAmountScale = 1;
                effect.diffuseSpreadScale = 1;
            }
            field->setEffect(effect);
        } else if (kind == 6) {
            field->setGaussianRadius(3);
        }
        fixture.root->addSublayer(field);
        const ReadbackContents contents = fixture.render();
        const auto inside = contents.rgba(20, 20);
        CHECK(inside[0] != 51 || inside[1] != 51 || inside[2] != 51);
        if ((kind == 1 || kind == 2) &&
            fixture.device->capabilities().readsOwnAttachment()) {
            // Single-pass programmable SDF blending executes all elements in one field pass
            // followed by the final composite pass and the copy to the output.
            CHECK_LESS_EQUAL(fixture.renderer.frameEncoder().lastSchedule().passes, 3u);
        }
        requireNoValidationIssues(baseline);
    }
}

// A field blurred this much has a fourth of its target's texels a side, and the edge it draws stays in its pixel.
void testWidelyBlurredFieldKeepsItsEdges() {
    Fixture fixture(512, 512);
    const uint64_t baseline = fixture.device->validationIssueCount();
    fixture.root->setBackgroundColor({0.2, 0.2, 0.2, 1});
    auto field = std::make_shared<SDFLayer>();
    field->setFrame(Rect(0, 0, 512, 512));
    field->setGaussianRadius(48);
    field->addSublayer(sdfElement(Rect(97, 97, 318, 318), 8));
    fixture.root->addSublayer(field);
    const ReadbackContents contents = fixture.render();
    // What shows the field paints its outside with all the blue, and its inside with half of it, which cards round
    // either way.
    const auto half = [](int blue) { return blue == 127 || blue == 128; };
    for (uint32_t along = 248; along < 264; ++along) {
        for (const auto &[outside, inside] : {std::pair{96u, 97u}, std::pair{415u, 414u}}) {
            CHECK_EQUAL(contents.rgba(outside, along)[2], 255);
            CHECK(half(contents.rgba(inside, along)[2]));
            CHECK_EQUAL(contents.rgba(along, outside)[2], 255);
            CHECK(half(contents.rgba(along, inside)[2]));
        }
    }
    requireNoValidationIssues(baseline);
}

// What a layer does to its drawn pixels, it does to an SDF effect's, not to the field the effect reads: the same as
// a plain layer around the field.
void testSDFEffectsAreShadowedBlendedAndMasked() {
    enum class Mask { None, Shape, Inverted, Empty };
    for (const auto [shadowed, masking] : {
             std::pair{false, Mask::None},
             std::pair{true, Mask::None},
             std::pair{false, Mask::Shape},
             std::pair{true, Mask::Shape},
             std::pair{false, Mask::Inverted},
             std::pair{false, Mask::Empty},
         }) {
        for (const auto mode : {CompositingMode::SourceOver, CompositingMode::Multiply}) {
            const auto draw = [&](bool wrapped) {
                Fixture fixture(96, 96);
                fixture.root->setBackgroundColor(Color(0.4, 0.6, 0.8, 1));
                auto field = std::make_shared<SDFLayer>();
                field->setFrame(Rect(0, 0, 70, 80));
                SDFKeyFillHighlightEffect effect;
                effect.keyColor = Color(1, 0, 0, 1);
                field->setEffect(effect);
                field->addSublayer(sdfElement(Rect(6, 8, 40, 36), 8));
                field->addSublayer(sdfElement(Rect(20, 36, 30, 32), 6));
                std::shared_ptr<Layer> owner = field;
                if (wrapped) {
                    owner = Fixture::layer(Rect(0, 0, 70, 80));
                    owner->addSublayer(field);
                }
                owner->setFrame(Rect(12, 8, 70, 80));
                owner->setCompositingMode(mode);
                if (shadowed) {
                    owner->setShadowOpacity(1);
                    owner->setShadowRadius(3);
                    owner->setShadowOffset(Point(4, 5));
                }
                if (masking != Mask::None) {
                    auto mask = Fixture::layer(Rect(14, 4, 30, 70), Color{0, 0, 0, masking == Mask::Empty ? 0.0f : 0.75f});
                    mask->setCornerRadius(12);
                    owner->setMask(mask);
                    owner->setInvertsMask(masking == Mask::Inverted);
                }
                fixture.root->addSublayer(owner);
                return fixture.render();
            };
            const auto actual = draw(false);
            const auto expected = draw(true);
            for (uint32_t y = 0; y < 96; ++y) {
                for (uint32_t x = 0; x < 96; ++x) {
                    const auto rgba = expected.rgba(x, y);
                    CHECK(nearRGBA(actual, x, y, {rgba[0], rgba[1], rgba[2], rgba[3]}));
                }
            }
        }
    }
}

// A pooled texture is as large as an earlier frame left it, and holds what that one drew: neither may show.
void testPicturesDoNotDependOnPooledTextures() {
    const auto draw = [](double height, bool used) {
        Fixture fixture(512, 160);
        if (used) {
            std::vector<std::shared_ptr<Layer>> earlier;
            for (const Size size : {Size{128, 64}, Size{128, 128}, Size{192, 128}, Size{448, 64}}) {
                for (int copy = 0; copy < 6; ++copy) {
                    auto white = Fixture::layer(Rect(0, 0, size.width, size.height), Color{1, 1, 1, 1});
                    white->setFilters({swapRedAndBlue()});
                    fixture.root->addSublayer(white);
                    earlier.push_back(white);
                }
            }
            fixture.render();
            for (const auto &white : earlier) {
                white->removeFromSuperlayer();
            }
        }
        for (int stripe = 0; stripe < 79; ++stripe) {
            fixture.root->addSublayer(
                Fixture::layer(Rect(stripe * 3, 0, 2, 160), Color{stripe % 5 / 4.0f, stripe % 3 / 2.0f, 0.5f, 1})
            );
        }
        auto backdrop = std::make_shared<BackdropLayer>();
        backdrop->setFrame(Rect(20, 20, 75, height));
        auto blur = std::make_shared<BlurFilter>();
        blur->setRadius(3);
        backdrop->setFilters({swapRedAndBlue(), blur});
        fixture.root->addSublayer(backdrop);

        // It draws 237 points of its 240: its whole raster is what the output copies.
        auto source = Fixture::layer(Rect(250, 10, 240, 32));
        for (int stripe = 0; stripe < 79; ++stripe) {
            source->addSublayer(Fixture::layer(Rect(stripe * 3 + 1, 0, 2, 32), Color{1, 1, 1, 1}));
        }
        source->addSublayer(Fixture::layer(Rect(0, 0, 1, 32), Color{1, 0, 0, 1}));
        auto reader = Fixture::layer(Rect(250, 90, 240, 32));
        reader->setContent(std::make_shared<LayerOutputContent>(std::make_shared<LayerOutput>(source)));
        fixture.root->addSublayer(source);
        fixture.root->addSublayer(reader);
        return fixture.render();
    };
    for (double height = 56; height <= 66; ++height) {
        const auto actual = draw(height, true);
        const auto expected = draw(height, false);
        for (uint32_t y = 0; y < 160; ++y) {
            for (uint32_t x = 0; x < 512; ++x) {
                const auto rgba = expected.rgba(x, y);
                CHECK(nearRGBA(actual, x, y, {rgba[0], rgba[1], rgba[2], rgba[3]}));
            }
        }
    }
}

/// Checks that a window shows of `build`, far larger than it, what the middle of a larger window shows with the same
/// place there: what a filter reads beyond the window's edges is drawn as if it had none. Backdrops read what is
/// behind them, which ends at the window: `inset` leaves out the pixels that reach it. A displacement moves an edge by
/// a part of a pixel when its map rounds to another value, which `tolerance` allows.
void checkCutByEachSide(const char *name, const std::function<void(Layer &, Point)> &build, uint32_t inset = 0,
    int tolerance = 1) {
    constexpr uint32_t side = 96, around = 128;
    constexpr double extent = 2400;
    const auto render = [&](uint32_t size, Point origin, FrameMetrics *metrics) {
        Fixture fixture(size, size);
        const uint64_t baseline = fixture.device->validationIssueCount();
        fixture.root->setBackgroundColor({1, 1, 1, 1});
        build(*fixture.root, origin);
        auto contents = fixture.render();
        if (metrics) {
            *metrics = fixture.renderer.frameMetrics();
        }
        requireNoValidationIssues(baseline);
        return contents;
    };
    // The window lies over the start, the middle and the end of the scene on each axis, not on whole steps of it.
    for (const double left : {33.0, -1137.0, 63 - extent}) {
        for (const double top : {33.0, -1201.0, 63 - extent}) {
            FrameMetrics metrics;
            const auto actual = render(side, {left, top}, &metrics);
            const auto expected = render(side + 2 * around, {left + around, top + around}, nullptr);
            for (uint32_t y = inset; y < side - inset; ++y) {
                for (uint32_t x = inset; x < side - inset; ++x) {
                    const auto rgba = expected.rgba(x + around, y + around);
                    if (!nearRGBA(actual, x, y, {rgba[0], rgba[1], rgba[2], rgba[3]}, tolerance)) {
                        std::fprintf(stderr, "%s at %g, %g\n", name, left, top);
                        CHECK(false);
                        return;
                    }
                }
            }
            // Neither the layer nor what its filters read is drawn whole: at most the window and a cached raster's
            // margin.
            CHECK_LESS_EQUAL(metrics.offscreenPixels, metrics.offscreenGroups * 2048 * 2048);
        }
    }
}

/// A gradient that masks a blur is drawn as a strip of one pixel, which blurs as the whole does.
void testMaskDrawnAsAStrip() {
    const auto render = [](bool across, bool strip, double left, double scale, uint64_t &pixels) {
        Fixture fixture(200, 160);
        const uint64_t baseline = fixture.device->validationIssueCount();
        fixture.root->setBackgroundColor({1, 1, 1, 1});
        auto layer = Fixture::layer(Rect(left, -30, 180, 170), Color{0.2f, 0.3f, 0.9f, 1});
        for (int index = 0; index < 9; ++index) {
            layer->addSublayer(Fixture::layer(Rect(index * 20, index * 11, 9, 60), Color{1, index / 9.0f, 0, 1}));
        }
        layer->setTransform(Transform3D::scale(scale, scale));
        // The masks do not cover the layer: nothing of it is blurred, nor filled, past their edges.
        const auto mask = [&](Rect frame) {
            auto result = std::make_shared<GradientLayer>();
            result->setFrame(frame);
            result->setColors({{0, 0, 0, 0}, {0, 0, 0, 0.8f}, {0, 0, 0, 0.1f}});
            // An end that is not quite across from the start keeps the whole mask.
            const double aside = strip ? 0.5 : 0.5 + 1e-5;
            result->setStartPoint(across ? Point{0, 0.5} : Point{0.5, 0});
            result->setEndPoint(across ? Point{1, aside} : Point{aside, 1});
            // A strip has no dither.
            result->setNoiseScale(strip ? 1 : 0);
            result->setCompositesInParent(false);
            layer->addSublayer(result);
            return result;
        };
        auto blur = std::make_shared<VariableBlurFilter>();
        blur->setRadius(6);
        blur->setMask(mask(Rect(10, 20, 150, 120)));
        blur->setFillRadius(9);
        blur->setFillNormalOpacity(0.5);
        blur->setFillMask(mask(Rect(30, 0, 100, 170)));
        layer->setFilters({blur});
        fixture.root->addSublayer(layer);
        auto contents = fixture.render();
        pixels = fixture.renderer.frameMetrics().offscreenPixels;
        requireNoValidationIssues(baseline);
        return contents;
    };
    for (const bool across : {false, true}) {
        // On whole pixels, between them, where an edge covers a part of a pixel, and scaled.
        for (const auto &[left, scale] : {std::pair{12.0, 1.0}, std::pair{12.4, 1.0}, std::pair{12.0, 1.3}}) {
            uint64_t stripPixels = 0, wholePixels = 0;
            const auto strip = render(across, true, left, scale, stripPixels);
            const auto whole = render(across, false, left, scale, wholePixels);
            if (!across && left != 12) {
                CHECK_EQUAL(stripPixels, wholePixels);
                continue;
            }
            CHECK(stripPixels + 20'000 < wholePixels);
            for (uint32_t y = 0; y < 160; ++y) {
                for (uint32_t x = 0; x < 200; ++x) {
                    const auto rgba = whole.rgba(x, y);
                    // That small lean may round a value of the mask to the next one.
                    if (!nearRGBA(strip, x, y, {rgba[0], rgba[1], rgba[2], rgba[3]}, 2)) {
                        std::fprintf(stderr, "across %d, left %g, scale %g\n", across, left, scale);
                        CHECK(false);
                        return;
                    }
                }
            }
        }
    }
}

void testLayerMaskDrawnAsAStripHasNoLines() {
    Fixture fixture(64, 1024);
    fixture.root->setBackgroundColor({0, 0, 0, 1});
    auto card = Fixture::layer(Rect(0, 0, 64, 1024), Color{1, 1, 1, 1});
    card->addSublayer(Fixture::layer(Rect(0, 0, 64, 512), Color{1, 1, 1, 1}));
    auto mask = std::make_shared<GradientLayer>();
    mask->setFrame(Rect(0, 0, 64, 1024));
    mask->setColors({{0, 0, 0, 0.3}, {0, 0, 0, 0.36}});
    mask->setStartPoint({0.5, 0});
    mask->setEndPoint({0.5, 1});
    card->setMask(mask);
    fixture.root->addSublayer(card);
    const ReadbackContents contents = fixture.render();
    CHECK_EQUAL(fixture.renderer.frameMetrics().layerMaskPixels, uint64_t(1024));
    for (uint32_t y = 1; y < 1024; ++y) {
        CHECK(contents.rgba(32, y)[0] >= contents.rgba(32, y - 1)[0]);
    }
}

/// A photo with something else in each pixel, or that changes little from one to the next, and which vouches or not for
/// being opaque.
class TestPhoto final : public ImageSource {
public:
    TestPhoto(size_t side, bool smooth, bool opaque) : side_(side), smooth_(smooth), opaque_(opaque) {}
    Size pixelSize() const override { return {double(side_), double(side_)}; }
    bool isOpaque() const override { return opaque_; }
    bool rasterize(size_t width, size_t height, Size, std::vector<uint8_t> &pixels) const override {
        pixels.resize(width * height * 4);
        uint32_t state = 7;
        for (size_t index = 0; index < pixels.size(); ++index) {
            state = state * 1664525 + 1013904223;
            const double x = double(index / 4 % width) / width, y = double(index / 4 / width) / height;
            const double wave = std::sin(9 * x + index % 4) * std::cos(7 * y - index % 4);
            pixels[index] = index % 4 == 3 ? 255 : smooth_ ? uint8_t(127.5 + 127 * wave) : uint8_t(state >> 24);
        }
        return true;
    }

private:
    size_t side_;
    bool smooth_;
    bool opaque_;
};

// The filter of a photo that is all that its layer shows reads it from its own texture, and no group is drawn: the same
// picture as with one, whether the photo is enlarged or made smaller, whole or cut by the window, with its edges on the
// pixels' or not.
void testAFilterReadsThePhotoThatFillsItsLayer() {
    enum { Blur, Still, Bend };
    for (const int kind : {Blur, Still, Bend}) {
        for (const size_t side : {90u, 700u}) {
            for (const Rect place : {Rect(0, 0, 256, 256), Rect(-31, -57, 400, 400), Rect(20.5, 12.25, 300, 200), Rect(40, 30, 180, 200)}) {
                std::vector<uint8_t> pictures[2];
                uint64_t groups[2]{};
                for (const bool opaque : {false, true}) {
                    Fixture fixture(256, 256);
                    fixture.root->setBackgroundColor({0.2f, 0.4f, 0.1f, 1});
                    auto stage = std::make_shared<Layer>();
                    stage->setFrame(place);
                    stage->setClipToBounds(kind != Bend);
                    const Rect all(0, 0, place.size.width, place.size.height);
                    stage->addSublayer(Fixture::layer(all, Color{1, 0, 1, 1}));
                    auto photo = std::make_shared<Layer>();
                    photo->setFrame(all);
                    photo->setContent(std::make_shared<ImageContent>(std::make_shared<TestPhoto>(side, kind == Bend, opaque)));
                    stage->addSublayer(photo);
                    auto mask = std::make_shared<GradientLayer>();
                    mask->setFrame(all);
                    mask->setColors(kind == Bend ? std::vector<Color>{{0.9f, 0.1f, 1, 1}, {0.1f, 0.8f, 1, 1}}
                                                 : std::vector<Color>{{0, 0, 0, 0}, {0, 0, 0, 1}});
                    mask->setCompositesInParent(false);
                    stage->addSublayer(mask);
                    if (kind == Bend) {
                        auto bend = std::make_shared<DisplacementMapFilter>();
                        bend->setMap(mask);
                        bend->setAmount(13);
                        bend->setOffset({0.5, 0.5});
                        stage->setFilters({bend});
                    } else {
                        auto blur = std::make_shared<VariableBlurFilter>();
                        blur->setRadius(kind == Blur ? 9 : 0);
                        blur->setMask(mask);
                        blur->setNormalizesEdges(true);
                        stage->setFilters({blur});
                    }
                    fixture.root->addSublayer(stage);
                    pictures[opaque] = fixture.render().bytes;
                    groups[opaque] = fixture.renderer.frameMetrics().offscreenGroups;
                }
                // A blur of nothing hands its input on, and a displacement of a photo with more pixels than its group, or
                // with an edge inside one, needs the group.
                const bool skips = kind == Blur || (kind == Bend && side == 90 && place.origin.x == std::floor(place.origin.x));
                CHECK_EQUAL(groups[true] + (skips ? 1 : 0), groups[false]);
                int worst = 0;
                for (size_t index = 0; index < pictures[0].size(); ++index) {
                    worst = std::max(worst, std::abs(int(pictures[0][index]) - int(pictures[1][index])));
                }
                // The group rounds the photo to 8 bits once more.
                CHECK(worst <= (skips ? 3 : 0));
            }
        }
    }
}

// A blur over an opaque photo is drawn where it shows, with no surface of its own, and into one when it would be the same
// again: byte for byte the same picture, clipped or not, under glass, in a group and past the window's edges.
void testABlurDrawnInPlaceMatchesItsSurface() {
    enum { Plain, Clipped, Grouped, UnderBackdrop, Filled, Rounded };
    for (const int kind : {Plain, Clipped, Grouped, UnderBackdrop, Filled, Rounded}) {
        for (const Rect place : {Rect(0, 0, 256, 256), Rect(-31, -57, 400, 400), Rect(20.5, 12.25, 300, 200), Rect(40, 30, 150, 170)}) {
            std::vector<uint8_t> pictures[2];
            for (const bool again : {false, true}) {
                Fixture fixture(256, 256);
                fixture.root->setBackgroundColor({0.2f, 0.4f, 0.1f, 1});
                auto stage = std::make_shared<Layer>();
                stage->setFrame(place);
                stage->setClipToBounds(true);
                const Rect all(0, 0, place.size.width, place.size.height);
                auto photo = std::make_shared<Layer>();
                photo->setFrame(all);
                photo->setContent(std::make_shared<ImageContent>(std::make_shared<TestPhoto>(300, false, true)));
                stage->addSublayer(photo);
                auto mask = std::make_shared<GradientLayer>();
                mask->setFrame(all);
                mask->setColors({{0, 0, 0, 0}, {0, 0, 0, 1}});
                mask->setCompositesInParent(false);
                stage->addSublayer(mask);
                auto blur = std::make_shared<VariableBlurFilter>();
                blur->setRadius(9);
                blur->setMask(mask);
                blur->setNormalizesEdges(true);
                if (kind == Filled) {
                    blur->setFillRadius(20);
                    blur->setFillNormalOpacity(0.5);
                    blur->setFillMask(mask);
                }
                stage->setFilters({blur});
                auto holder = Fixture::layer(Rect(0, 0, 256, 256));
                if (kind == Clipped || kind == Rounded) {
                    holder->setFrame(Rect(17, 9, 201, 180));
                    holder->setClipToBounds(true);
                    holder->setCornerRadius(kind == Rounded ? 30 : 0);
                }
                if (kind == Grouped) {
                    holder->setOpacity(0.6);
                    holder->addSublayer(Fixture::layer(Rect(5, 5, 90, 90), Color{0, 0, 1, 1}));
                }
                holder->addSublayer(stage);
                holder->addSublayer(Fixture::layer(Rect(60, 70, 40, 30), Color{1, 0.5f, 0, 0.7f}));
                fixture.root->addSublayer(holder);
                if (kind == UnderBackdrop) {
                    auto glass = std::make_shared<BackdropLayer>();
                    glass->setFrame(Rect(80, 90, 120, 100));
                    auto soft = std::make_shared<BlurFilter>();
                    soft->setRadius(6);
                    glass->setFilters({soft});
                    fixture.root->addSublayer(glass);
                }
                auto veil = Fixture::layer(Rect(0, 0, 256, 256), Color{again ? 0.0f : 1.0f, 0, 1, 0.1f});
                fixture.root->addSublayer(veil);
                if (again) {
                    fixture.render();
                    veil->setBackgroundColor({1, 0, 1, 0.1f});
                }
                pictures[again] = fixture.render().bytes;
                CHECK_EQUAL(fixture.renderer.frameMetrics().filterNodesInDestination, again || kind == Rounded ? 0u : 1u);
            }
            CHECK(pictures[0] == pictures[1]);
        }
    }
}

// A blur that normalizes its edges leaves no pixel of its layer transparent: it hides what lies under it, but not where it
// fades, keeps its edges or ends inside of what it is over.
void testANormalizedBlurHidesWhatLiesUnderIt() {
    enum { Whole, Fades, KeepsEdges, Inside };
    for (const int kind : {Whole, Fades, KeepsEdges, Inside}) {
        std::vector<uint8_t> pictures[2];
        for (const bool culls : {false, true}) {
            rendering::setOcclusionCullingEnabled(culls);
            Fixture fixture(128, 128);
            fixture.root->setBackgroundColor({1, 1, 1, 1});
            fixture.root->addSublayer(Fixture::layer(Rect(0, 0, 128, 128), Color{0.9f, 0, 0.6f, 1}));
            auto stage = std::make_shared<Layer>();
            stage->setFrame(kind == Inside ? Rect(10.25, 9.5, 90, 90) : Rect(0, 0, 128, 128));
            stage->setClipToBounds(true);
            stage->addSublayer(Fixture::layer(Rect(0, 0, 128, 60), Color{0, 0.4f, 0.9f, 1}));
            stage->addSublayer(Fixture::layer(Rect(30, 40, 40, 88), Color{0.1f, 0.8f, 0, 1}));
            stage->addSublayer(Fixture::layer(Rect(0, 60, 128, 68), Color{0.7f, 0.7f, 0, 1}));
            auto mask = std::make_shared<GradientLayer>();
            mask->setFrame(Rect(0, 0, 128, 128));
            mask->setColors({{0, 0, 0, 0}, {0, 0, 0, 1}});
            mask->setCompositesInParent(false);
            stage->addSublayer(mask);
            auto blur = std::make_shared<VariableBlurFilter>();
            blur->setRadius(8);
            blur->setMask(mask);
            blur->setNormalizesEdges(kind != KeepsEdges);
            blur->setFade(kind == Fades);
            stage->setFilters({blur});
            fixture.root->addSublayer(stage);
            pictures[culls] = fixture.render().bytes;
            if (culls) {
                CHECK_EQUAL(fixture.renderer.frameMetrics().occludedEntries, uint64_t(kind == Whole ? 2 : 1));
            }
        }
        CHECK(pictures[0] == pictures[1]);
    }
    rendering::setOcclusionCullingEnabled(true);
}

void testFilterSourcesAreCutToWhatShows() {
    constexpr double extent = 2400;
    const auto stripes = [](Layer &layer) {
        for (int index = 0; index * 60 < extent; ++index) {
            const Color color{index % 3 / 2.0f, 0.2f, index % 2 * 1.0f, 1};
            layer.addSublayer(Fixture::layer(Rect(index * 60, 0, 23, extent), color));
            layer.addSublayer(Fixture::layer(Rect(0, index * 60 + 7, extent, 9), Color{0, index % 4 / 3.0f, 0.5f, 1}));
        }
    };
    const auto place = [](const std::shared_ptr<Layer> &layer, Point origin) {
        layer->setFrame(Rect(origin.x, origin.y, extent, extent));
        return layer;
    };
    const auto content = [&](Point origin) {
        auto layer = place(std::make_shared<Layer>(), origin);
        stripes(*layer);
        return layer;
    };
    // Every pixel of it is another one, so that a map that is moved or cut is seen.
    const auto map = [&](Point origin) {
        auto layer = std::make_shared<GradientLayer>();
        place(layer, origin);
        layer->setColors({{1, 0, 0, 1}, {0, 1, 0, 0.2f}, {0.7f, 0.3f, 1, 1}});
        layer->setStartPoint({0, 0});
        layer->setEndPoint({1, 1});
        layer->setCompositesInParent(false);
        for (int index = 0; index * 90 < extent; ++index) {
            layer->addSublayer(Fixture::layer(Rect(index * 90, index % 7 * 80, 31, extent), Color{0, 0.8f, 0, 0.5f}));
        }
        return layer;
    };
    const auto bend = [](const std::shared_ptr<Layer> &map, double amount = 20) {
        auto filter = std::make_shared<DisplacementMapFilter>();
        filter->setMap(map);
        filter->setAmount(amount);
        filter->setOffset({0.4, 0.3});
        return filter;
    };
    const auto melt = [](const std::shared_ptr<Layer> &mask) {
        auto filter = std::make_shared<VariableBlurFilter>();
        filter->setRadius(5);
        filter->setMask(mask);
        return filter;
    };
    const auto blur = [](double radius) {
        auto filter = std::make_shared<BlurFilter>();
        filter->setRadius(radius);
        return filter;
    };
    checkCutByEachSide("displacement", [&](Layer &root, Point origin) {
        auto layer = content(origin);
        const auto inside = map({0, 0});
        layer->addSublayer(inside);
        layer->setFilters({bend(inside)});
        root.addSublayer(layer);
    });
    checkCutByEachSide("displacement by a map before its layer", [&](Layer &root, Point origin) {
        const auto before = map(origin);
        root.addSublayer(before);
        auto layer = content(origin);
        layer->setFilters({bend(before)});
        root.addSublayer(layer);
    });
    checkCutByEachSide("displacement by a map after its layer", [&](Layer &root, Point origin) {
        const auto after = map({origin.x + 40, origin.y - 30});
        auto layer = content(origin);
        layer->setFilters({bend(after)});
        root.addSublayer(layer);
        root.addSublayer(after);
    });
    checkCutByEachSide("variable blur", [&](Layer &root, Point origin) {
        auto layer = content(origin);
        const auto mask = map({0, 0});
        layer->addSublayer(mask);
        layer->setFilters({melt(mask)});
        root.addSublayer(layer);
    });
    checkCutByEachSide("variable blur with a fill", [&](Layer &root, Point origin) {
        auto layer = content(origin);
        const auto mask = map({0, 0});
        const auto fillMask = map({-50, 20});
        layer->addSublayer(mask);
        layer->addSublayer(fillMask);
        const auto filter = melt(mask);
        filter->setFillRadius(3);
        filter->setFillNormalOpacity(0.5);
        filter->setFillMask(fillMask);
        layer->setFilters({filter});
        root.addSublayer(layer);
    });
    checkCutByEachSide("blur, displacement and variable blur", [&](Layer &root, Point origin) {
        auto layer = content(origin);
        const auto shared = map({0, 0});
        layer->addSublayer(shared);
        layer->setFilters({blur(3), bend(shared), melt(shared)});
        root.addSublayer(layer);
    });
    checkCutByEachSide("displacement by a map that is displaced and blurred", [&](Layer &root, Point origin) {
        const auto first = map({0, 0});
        const auto second = map({0, 0});
        second->addSublayer(first);
        second->setFilters({bend(first), blur(4)});
        auto layer = content(origin);
        layer->addSublayer(second);
        layer->setFilters({bend(second, 4)});
        root.addSublayer(layer);
    }, 0, 4);
    // What is bent beyond the window or a clip shows through the filter that follows.
    for (const bool shows : {false, true}) {
        checkCutByEachSide("displacement by a map beside its layer, then a blur", [&](Layer &root, Point origin) {
            const auto beside = map({origin.x + 40, origin.y - 30});
            beside->setCompositesInParent(shows);
            root.addSublayer(beside);
            auto layer = content(origin);
            layer->setFilters({bend(beside), blur(3)});
            root.addSublayer(layer);
        });
    }
    checkCutByEachSide("variable blur by an enlarged map beside its layer, then a displacement", [&](Layer &root, Point origin) {
        const auto beside = map(origin);
        beside->setTransform(Transform3D::scale(1.25, 1.25));
        root.addSublayer(beside);
        auto layer = content(origin);
        layer->setFilters({melt(beside), bend(beside)});
        root.addSublayer(layer);
    }, 0, 4);
    const auto clipped = [&](bool clips) {
        Fixture fixture(96, 96);
        const auto box = Fixture::layer(Rect(20, 20, 50, 50));
        box->setClipToBounds(clips);
        fixture.root->addSublayer(box);
        const auto beside = map({-1000, -1000});
        box->addSublayer(beside);
        auto layer = content({-1000, -1000});
        layer->setFilters({bend(beside), blur(3)});
        box->addSublayer(layer);
        return fixture.render();
    };
    const auto cut = clipped(true);
    const auto uncut = clipped(false);
    for (uint32_t y = 20; y < 70; ++y) {
        for (uint32_t x = 20; x < 70; ++x) {
            const auto rgba = uncut.rgba(x, y);
            CHECK(nearRGBA(cut, x, y, {rgba[0], rgba[1], rgba[2], rgba[3]}, 1));
        }
    }
    checkCutByEachSide("two layers with one map that shows too", [&](Layer &root, Point origin) {
        const auto shared = map(origin);
        shared->setCompositesInParent(true);
        root.addSublayer(shared);
        for (const double half : {0.0, 0.5}) {
            auto layer = content(origin);
            layer->setClipToBounds(true);
            layer->setFrame(Rect(origin.x + half * extent, origin.y, extent * 0.4, extent));
            layer->setFilters({bend(shared)});
            root.addSublayer(layer);
        }
    });
    checkCutByEachSide("displacement in an enlarged layer", [&](Layer &root, Point origin) {
        auto layer = content({0, 0});
        layer->setBounds(Rect(0, 0, extent / 1.25, extent / 1.25));
        layer->setPosition({origin.x + extent / 2, origin.y + extent / 2});
        layer->setTransform(Transform3D::scale(1.25, 1.25));
        layer->setClipToBounds(true);
        const auto inside = map({0, 0});
        layer->addSublayer(inside);
        layer->setFilters({bend(inside)});
        root.addSublayer(layer);
    });
    checkCutByEachSide("backdrop with a variable blur", [&](Layer &root, Point origin) {
        root.addSublayer(content(origin));
        auto backdrop = std::make_shared<BackdropLayer>();
        place(backdrop, origin);
        const auto mask = map({0, 0});
        backdrop->addSublayer(mask);
        backdrop->setFilters({melt(mask)});
        root.addSublayer(backdrop);
    }, 32, 3);
    checkCutByEachSide("half-scale backdrop with a displacement", [&](Layer &root, Point origin) {
        root.addSublayer(content(origin));
        auto backdrop = std::make_shared<BackdropLayer>();
        place(backdrop, origin);
        backdrop->setScale(0.5);
        const auto inside = map({0, 0});
        backdrop->addSublayer(inside);
        backdrop->setFilters({bend(inside, 10)});
        root.addSublayer(backdrop);
    }, 32, 2);
}

void testBoundedBackdropAccumulatorsDrawInBounds() {
    {
        Fixture fixture(128, 128);
        const uint64_t baseline = fixture.device->validationIssueCount();
        fixture.root->setBackgroundColor({1, 1, 1, 1});
        auto container = Fixture::layer(Rect(0, 0, 128, 128));
        container->setOpacity(0.9);
        container->addSublayer(Fixture::layer(Rect(0, 0, 128, 32), Color{1, 0, 0, 1}));
        container->addSublayer(Fixture::layer(Rect(0, 32, 128, 96), Color{0, 0, 1, 1}));

        auto edgeBackdrop = std::make_shared<BackdropLayer>();
        edgeBackdrop->setFrame(Rect(0, 0, 128, 32));
        auto mask = Fixture::layer(Rect(0, 0, 128, 32), Color{0, 0, 0, 1});
        mask->setCompositesInParent(false);
        edgeBackdrop->addSublayer(mask);
        auto variableBlur = std::make_shared<VariableBlurFilter>();
        variableBlur->setRadius(4);
        variableBlur->setNormalizesEdges(true);
        variableBlur->setMask(mask);
        edgeBackdrop->setFilters({variableBlur});
        container->addSublayer(edgeBackdrop);
        fixture.root->addSublayer(container);

        const ReadbackContents contents = fixture.render();
        const auto top = contents.rgba(64, 10);
        CHECK(top[0] > 200 && top[2] < 60 && top[3] == 255);
        CHECK(nearRGBA(contents, 64, 96, {26, 26, 255, 255}, 3));
        CHECK_EQUAL(fixture.renderer.frameEncoder().usageDefectCount(), 0u);
        requireNoValidationIssues(baseline);
    }
    {
        const float grey = 252.0f / 255.0f;
        Fixture fixture(128, 128);
        const uint64_t baseline = fixture.device->validationIssueCount();
        fixture.root->setBackgroundColor({1, 1, 1, 1});
        auto group = Fixture::layer(Rect(0, 0, 128, 128));
        group->setFilters({swapRedAndBlue()});
        group->addSublayer(Fixture::layer(Rect(16, 56, 64, 64), Color{grey, grey, grey, 1}));
        group->addSublayer(vibrantTitle(Rect(24, 64, 48, 48), 0.2));
        fixture.root->addSublayer(group);

        const ReadbackContents contents = fixture.render();
        CHECK(nearRGBA(contents, 48, 88, {205, 205, 205, 255}));
        CHECK(nearRGBA(contents, 20, 60, {252, 252, 252, 255}));
        CHECK_EQUAL(fixture.renderer.frameEncoder().usageDefectCount(), 0u);
        requireNoValidationIssues(baseline);
    }
}

void testBackdropInAMaskedCornerUnderProjection() {
    Fixture fixture(128, 128);
    const uint64_t baseline = fixture.device->validationIssueCount();
    fixture.root->setBackgroundColor({1, 1, 1, 1});

    auto rotated = Fixture::layer(Rect(0, 0, 128, 128));
    const double angle = 0.2;
    rotated->setTransform(Transform3D::rotation(angle, 0, 0, 1));

    auto container = Fixture::layer(Rect(28, 20, 64, 48));
    container->setCornerRadius(14);
    container->setCornerCurve(CornerCurve::Continuous);
    container->setClipToBounds(true);
    container->addSublayer(Fixture::layer(Rect(-4, -4, 24, 24), Color{0.9f, 0.2f, 0.2f, 1}));

    auto backdrop = std::make_shared<BackdropLayer>();
    backdrop->setFrame(Rect(-6, -6, 30, 26));
    auto halving = std::make_shared<ColorMatrixFilter>();
    ColorMatrix matrix;
    matrix.m11 = matrix.m22 = matrix.m33 = 0.5f;
    halving->setColorMatrix(matrix);
    backdrop->setFilters({halving});
    container->addSublayer(backdrop);
    rotated->addSublayer(container);
    fixture.root->addSublayer(rotated);

    const ReadbackContents contents = fixture.render();
    CHECK_GREATER_EQUAL(fixture.renderer.cornerMaskCount(), 1u);
    const uint32_t sampleX = static_cast<uint32_t>(
        std::lround(64 + (38 - 64) * std::cos(angle) - (30 - 64) * std::sin(angle))
    );
    const uint32_t sampleY = static_cast<uint32_t>(
        std::lround(64 + (38 - 64) * std::sin(angle) + (30 - 64) * std::cos(angle))
    );
    const auto halved = contents.rgba(sampleX, sampleY);
    CHECK(halved[0] > 90 && halved[0] < 140 && halved[3] == 255);
    CHECK_EQUAL(fixture.renderer.frameEncoder().usageDefectCount(), 0u);
    requireNoValidationIssues(baseline);
}

// What a projected container drew before a backdrop is beneath it, as in an untransformed one.
void testBackdropsReadWhatTheirProjectedContainerDrew() {
    for (const bool glass : {false, true}) {
        Fixture fixture(128, 128);
        const uint64_t baseline = fixture.device->validationIssueCount();
        fixture.root->setBackgroundColor({1, 1, 1, 1});
        auto rotated = Fixture::layer(Rect(0, 0, 128, 128));
        rotated->setTransform(Transform3D::rotation(0.2, 0, 0, 1));
        // The container's raster starts at its first drawn point, away from its origin.
        rotated->addSublayer(Fixture::layer(Rect(40, 40, 48, 48), Color{1, 0, 0, 1}));
        auto backdrop = std::make_shared<BackdropLayer>();
        backdrop->setFrame(Rect(48, 48, 32, 32));
        if (glass) {
            auto field = std::make_shared<SDFLayer>();
            field->setFrame(Rect(48, 48, 32, 32));
            field->setEffect(SDFOutputEffect{});
            field->setCompositesInParent(false);
            field->addSublayer(sdfElement(Rect(0, 0, 32, 32), 8));
            rotated->addSublayer(field);
            auto filter = std::make_shared<GlassBackgroundFilter>();
            filter->setShape(field);
            backdrop->setFilters({filter});
        } else {
            backdrop->setFilters({swapRedAndBlue()});
        }
        rotated->addSublayer(backdrop);
        fixture.root->addSublayer(rotated);
        const ReadbackContents contents = fixture.render();
        CHECK(nearRGBA(contents, 64, 64, glass ? std::array{255, 0, 0, 255} : std::array{0, 0, 255, 255}));
        CHECK(nearRGBA(contents, 44, 64, {255, 0, 0, 255}));
        CHECK(nearRGBA(contents, 8, 8, {255, 255, 255, 255}));
        requireNoValidationIssues(baseline);
    }
}

void testPortalLayerOutputAndRasterCache() {
    Fixture fixture;
    const uint64_t baseline = fixture.device->validationIssueCount();
    fixture.root->setBackgroundColor({1, 1, 1, 1});

    auto cached = Fixture::layer(Rect(4, 4, 24, 24), Color{1, 0, 0, 1});
    cached->setOpacity(0.95);
    fixture.root->addSublayer(cached);

    auto portal = std::make_shared<PortalLayer>();
    portal->setFrame(Rect(36, 4, 24, 24));
    portal->setSourceLayer(cached);
    fixture.root->addSublayer(portal);

    auto outputCopy = Fixture::layer(Rect(4, 36, 24, 24));
    outputCopy->setContent(std::make_shared<LayerOutputContent>(std::make_shared<LayerOutput>(cached)));
    fixture.root->addSublayer(outputCopy);

    ReadbackContents contents = fixture.render();
    CHECK(nearRGBA(contents, 16, 16, {255, 13, 13, 255}, 4));
    // PortalLayer replays the source subtree without inheriting the source layer's own opacity.
    CHECK(nearRGBA(contents, 48, 16, {255, 0, 0, 255}, 4));
    CHECK(nearRGBA(contents, 16, 48, {255, 13, 13, 255}, 4));

    // Move another layer over the portal across multiple frames so `cached` is admitted and reused from
    // Core's persistent raster cache even when positioned outside the root clip.
    auto marker = Fixture::layer(Rect(28, 20, 16, 16), Color{0, 1, 0, 1});
    fixture.root->addSublayer(marker);
    fixture.renderer.setRecordsFrameMetrics(true);
    cached->setFrame(Rect(999, 999, 24, 24));
    portal->setHidesSourceLayer(true);
    for (int frame = 0; frame < 4; ++frame) {
        marker->setPosition(Point(36.0 + frame, 28.0));
        contents = fixture.render();
        CHECK(nearRGBA(contents, 48, 16, {255, 0, 0, 255}, 4));
        CHECK(nearRGBA(contents, 16, 48, {255, 13, 13, 255}, 4));
    }
    CHECK(fixture.renderer.frameMetrics().rasterCacheHits > 0);
    requireNoValidationIssues(baseline);
}

void testFadingGroupKeepsItsRaster() {
    // A sublayer outside the group's clip is never drawn, and the group is whole without it.
    Fixture fixture;
    fixture.root->setBackgroundColor({1, 1, 1, 1});
    auto group = Fixture::layer(Rect(8, 8, 24, 24), Color{1, 0, 0, 1});
    group->setClipToBounds(true);
    group->addSublayer(Fixture::layer(Rect(0, 0, 12, 12), Color{0, 0, 1, 1}));
    group->addSublayer(Fixture::layer(Rect(40, 0, 12, 12), Color{0, 1, 0, 1}));
    fixture.root->addSublayer(group);
    fixture.renderer.setRecordsFrameMetrics(true);
    uint64_t hits = 0;
    for (int frame = 0; frame < 6; ++frame) {
        group->setOpacity(0.5 + 0.05 * frame);
        fixture.render();
        hits += fixture.renderer.frameMetrics().rasterCacheHits;
    }
    CHECK(hits >= 3);
    group->setOpacity(0.5);
    const ReadbackContents faded = fixture.render();
    CHECK(nearRGBA(faded, 12, 12, {128, 128, 255, 255}, 2));
    CHECK(nearRGBA(faded, 28, 28, {255, 128, 128, 255}, 2));
    CHECK(nearRGBA(faded, 52, 12, {255, 255, 255, 255}, 2));

    // One outside the frame is left out as well, and the group is not whole: it shows once the group moves in.
    Fixture edge;
    edge.root->setBackgroundColor({1, 1, 1, 1});
    auto entering = Fixture::layer(Rect(40, 8, 48, 24), Color{1, 0, 0, 1});
    entering->addSublayer(Fixture::layer(Rect(30, 0, 12, 12), Color{0, 0, 1, 1}));
    edge.root->addSublayer(entering);
    for (int frame = 0; frame < 6; ++frame) {
        entering->setOpacity(0.5 + 0.05 * frame);
        edge.render();
    }
    entering->setOpacity(0.5);
    entering->setPosition(Point(32, 20));
    const ReadbackContents entered = edge.render();
    CHECK(nearRGBA(entered, 42, 12, {128, 128, 255, 255}, 2));
    CHECK(nearRGBA(entered, 12, 12, {255, 128, 128, 255}, 2));
}

class InverseLumaMapImage final : public ImageSource {
public:
    Size pixelSize() const override { return {256, 1}; }

    bool rasterize(size_t width, size_t height, Size, std::vector<uint8_t> &pixels) const override {
        pixels.assign(width * height * 4, 0);
        for (size_t y = 0; y < height; ++y) {
            for (size_t x = 0; x < width; ++x) {
                const size_t clamped = std::min<size_t>(x, 255);
                const uint8_t v = static_cast<uint8_t>(std::lround((1.0 - static_cast<double>(clamped) / 255.0) * 80.0));
                uint8_t *p = pixels.data() + (y * width + x) * 4;
                p[0] = v;
                p[1] = v;
                p[2] = v;
                p[3] = 255;
            }
        }
        return true;
    }
};

void testLuminanceCurveMapAndColorMapFilters() {
    {
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        auto layer = Fixture::layer(Rect(16, 16, 32, 32), Color{1, 0, 0, 1});
        auto saturate = std::make_shared<ColorMatrixFilter>();
        saturate->setColorMatrix(ColorMatrix::saturation(0.0f));
        auto curve = std::make_shared<LuminanceCurveMapFilter>(std::array<double, 4>{0.6, 0.6, 0.6, 0.6}, 0.5);
        layer->setFilters({saturate, curve});
        fixture.root->addSublayer(layer);
        const ReadbackContents contents = fixture.render();
        CHECK(nearRGBA(contents, 32, 32, {104, 104, 104, 255}));
        requireNoValidationIssues(baseline);
    }
    {
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        fixture.root->addSublayer(Fixture::layer(Rect(0, 0, 32, 64), Color{0.9f, 0.9f, 0.9f, 1.0f}));
        fixture.root->addSublayer(Fixture::layer(Rect(32, 0, 32, 64), Color{0.1f, 0.1f, 0.1f, 1.0f}));

        auto backdrop = std::make_shared<BackdropLayer>();
        backdrop->setFrame(Rect(8, 16, 48, 32));
        auto filter = std::make_shared<LuminanceColorMapFilter>();
        filter->setColorMap(std::make_shared<InverseLumaMapImage>());
        filter->setAmount(1.0);
        filter->setAddWhite(0.71 * 0.5);
        backdrop->setFilters({filter});
        fixture.root->addSublayer(backdrop);

        const ReadbackContents contents = fixture.render();
        const auto light = contents.rgba(16, 32);
        CHECK(light[0] < 110 && light[1] < 110 && light[2] < 110 && light[3] == 255);
        const auto dark = contents.rgba(48, 32);
        CHECK(dark[0] > 150 && dark[1] > 150 && dark[2] > 150 && dark[3] == 255);
        requireNoValidationIssues(baseline);
    }
}

void testChromaticAberrationMovesChannelsAndExtendsEdges() {
    for (const bool extendsEdges : {false, true}) {
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        auto layer = Fixture::layer(Rect(16, 16, 32, 32), Color{1, 1, 1, 1});
        auto aberration = std::make_shared<ChromaticAberrationFilter>();
        aberration->setRedOffset({-4, 0});
        aberration->setBlueOffset({4, 0});
        aberration->setExtendsEdges(extendsEdges);
        layer->setFilters({aberration});
        fixture.root->addSublayer(layer);
        const ReadbackContents contents = fixture.render();
        CHECK(nearRGBA(contents, 32, 32, {255, 255, 255, 255}));
        if (extendsEdges) {
            CHECK(nearRGBA(contents, 13, 32, {255, 255, 255, 255}));
            CHECK(nearRGBA(contents, 50, 32, {255, 255, 255, 255}));
        } else {
            CHECK(nearRGBA(contents, 13, 32, {85, 0, 0, 85}));
            CHECK(nearRGBA(contents, 50, 32, {0, 0, 85, 85}));
        }
        CHECK(nearRGBA(contents, 8, 32, {0, 0, 0, 0}));
        requireNoValidationIssues(baseline);
    }
}

void testDestinationInAndMultiplyCompositing() {
    {
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        fixture.root->addSublayer(Fixture::layer(Rect(0, 0, 64, 64), Color{1, 0, 0, 1}));
        auto mask = Fixture::layer(Rect(16, 16, 32, 32), Color{0, 0, 0, 0.5f});
        mask->setCompositingMode(CompositingMode::DestinationIn);
        fixture.root->addSublayer(mask);
        const ReadbackContents contents = fixture.render();
        CHECK(nearRGBA(contents, 32, 32, {128, 0, 0, 128}));
        CHECK(nearRGBA(contents, 4, 4, {0, 0, 0, 0}));
        CHECK(nearRGBA(contents, 60, 32, {0, 0, 0, 0}));
        CHECK(nearRGBA(contents, 32, 60, {0, 0, 0, 0}));
        requireNoValidationIssues(baseline);
    }
    {
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        fixture.root->setBackgroundColor({1, 1, 1, 1});
        auto group = Fixture::layer(Rect(8, 8, 48, 48));
        group->setIsolatesCompositing(true);
        group->addSublayer(Fixture::layer(Rect(0, 0, 48, 48), Color{1, 0, 0, 1}));
        auto mask = Fixture::layer(Rect(16, 16, 16, 16), Color{0, 0, 0, 1});
        mask->setCompositingMode(CompositingMode::DestinationIn);
        group->addSublayer(mask);
        fixture.root->addSublayer(group);
        const ReadbackContents contents = fixture.render();
        CHECK(nearRGBA(contents, 32, 32, {255, 0, 0, 255}));
        CHECK(nearRGBA(contents, 12, 12, {255, 255, 255, 255}));
        CHECK(nearRGBA(contents, 50, 50, {255, 255, 255, 255}));
        requireNoValidationIssues(baseline);
    }
    {
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        fixture.root->addSublayer(Fixture::layer(Rect(0, 0, 64, 64), Color{1, 0.5f, 0.25f, 1}));
        auto tint = Fixture::layer(Rect(16, 16, 32, 32), Color{0.5f, 0.5f, 1, 1});
        tint->setCompositingMode(CompositingMode::Multiply);
        fixture.root->addSublayer(tint);
        const ReadbackContents contents = fixture.render();
        CHECK(nearRGBA(contents, 32, 32, {128, 64, 64, 255}));
        CHECK(nearRGBA(contents, 4, 4, {0, 0, 0, 0}));
        requireNoValidationIssues(baseline);
    }
}

void testMaskMultipliesByItsAlphaAndMaskedBackdrop() {
    for (const bool inverts : {false, true}) {
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        fixture.root->setBackgroundColor({1, 1, 1, 1});
        auto layer = Fixture::layer(Rect(8, 8, 48, 48), Color{1, 0, 0, 1});
        layer->addSublayer(Fixture::layer(Rect(24, 0, 24, 48), Color{0, 0, 1, 1}));
        auto mask = Fixture::layer(Rect(8, 8, 32, 32));
        mask->addSublayer(Fixture::layer(Rect(0, 0, 32, 16), Color{0, 1, 0, 1}));
        auto half = Fixture::layer(Rect(0, 16, 32, 16), Color{0, 1, 0, 1});
        half->setOpacity(0.5);
        mask->addSublayer(half);
        layer->setMask(mask);
        layer->setInvertsMask(inverts);
        fixture.root->addSublayer(layer);
        const ReadbackContents contents = fixture.render();
        const std::array<int, 4> red{255, 0, 0, 255};
        const std::array<int, 4> blue{0, 0, 255, 255};
        const std::array<int, 4> white{255, 255, 255, 255};
        CHECK(nearRGBA(contents, 20, 20, inverts ? white : red));
        CHECK(nearRGBA(contents, 44, 20, inverts ? white : blue));
        CHECK(nearRGBA(contents, 20, 40, {255, 128, 128, 255}));
        CHECK(nearRGBA(contents, 44, 40, {128, 128, 255, 255}));
        CHECK(nearRGBA(contents, 12, 12, inverts ? red : white));
        CHECK(nearRGBA(contents, 52, 52, inverts ? blue : white));
        CHECK(nearRGBA(contents, 2, 2, white));
        requireNoValidationIssues(baseline);
    }
    {
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        backdropScene(fixture);
        auto backdrop = std::make_shared<BackdropLayer>();
        backdrop->setFrame(Rect(16, 16, 32, 32));
        backdrop->setFilters({swapRedAndBlue()});
        auto mask = Fixture::layer(Rect(0, 0, 32, 16), Color{0, 0, 0, 1});
        auto half = Fixture::layer(Rect(0, 16, 32, 16), Color{0, 0, 0, 0.5f});
        auto maskRoot = Fixture::layer(Rect(0, 0, 32, 32));
        maskRoot->addSublayer(mask);
        maskRoot->addSublayer(half);
        backdrop->setMask(maskRoot);
        fixture.root->addSublayer(backdrop);
        const ReadbackContents contents = fixture.render();
        CHECK(nearRGBA(contents, 20, 20, {0, 0, 255, 255}));
        CHECK(nearRGBA(contents, 20, 40, {128, 0, 128, 255}));
        CHECK(nearRGBA(contents, 40, 40, {255, 255, 255, 255}));
        CHECK(nearRGBA(contents, 8, 32, {255, 0, 0, 255}));
        requireNoValidationIssues(baseline);
    }
}

void checkMeshScene(bool depth) {
    constexpr double pi = 3.14159265358979;
    Fixture fixture;
    const uint64_t baseline = fixture.device->validationIssueCount();
    auto meshed = Fixture::layer(Rect(8, 8, 48, 48), Color{0.8, 0.8, 0.8, 1});
    meshed->addSublayer(Fixture::layer(Rect(0, 0, 24, 24), Color{1, 0, 0, 1}));
    meshed->addSublayer(Fixture::layer(Rect(24, 0, 24, 24), Color{0, 1, 0, 1}));
    meshed->addSublayer(Fixture::layer(Rect(0, 24, 24, 24), Color{0, 0, 1, 1}));
    meshed->addSublayer(Fixture::layer(Rect(30, 30, 30, 30), Color{1, 1, 0, 1}));
    const int columns = depth ? 4 : 2;
    std::vector<MeshVertex> vertices;
    for (int row = 0; row <= columns; ++row) {
        for (int column = 0; column <= columns; ++column) {
            const double u = static_cast<double>(column) / columns;
            const double v = static_cast<double>(row) / columns;
            double x = u;
            double y = v;
            double z = 0;
            if (depth) {
                z = 0.6 * std::sin(pi * u) * std::sin(pi * v);
            } else {
                x = u + 0.18 * std::sin(pi * v) * (u - 0.5) * 2 * (1 - std::fabs(u - 0.5)) + 0.07 * v * v;
                y = v + 0.12 * std::sin(pi * u) * std::sin(pi * v) + 0.05 * u * (1 - v);
            }
            vertices.push_back({
                {static_cast<float>(u), static_cast<float>(v)},
                {static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)},
            });
        }
    }
    std::vector<MeshFace> faces;
    for (int row = 0; row < columns; ++row) {
        for (int column = 0; column < columns; ++column) {
            const uint32_t a = static_cast<uint32_t>(row * (columns + 1) + column);
            const uint32_t stride = static_cast<uint32_t>(columns + 1);
            faces.push_back({{a, a + 1, a + 1 + stride, a + stride}, {0, 0, 0, 0}});
        }
    }
    meshed->setMeshTransform(MeshTransform::create(
        std::move(vertices),
        faces,
        depth ? MeshDepthNormalization::Width : MeshDepthNormalization::None
    ));
    const double angle = depth ? 0.35 : 0.3;
    if (depth) {
        Transform3D perspective;
        perspective.m34 = -1.0 / 150;
        meshed->setTransform(perspective.rotated(angle, 0, 1, 0));
    } else {
        meshed->setTransform(Transform3D::rotation(angle, 0, 0, 1));
    }
    fixture.root->addSublayer(meshed);
    const ReadbackContents contents = fixture.render();
    CHECK(nearRGBA(contents, 1, 1, {0, 0, 0, 0}, 1));
    CHECK(nearRGBA(contents, 61, 1, {0, 0, 0, 0}, 1));
    CHECK(nearRGBA(contents, 1, 61, {0, 0, 0, 0}, 1));
    CHECK(nearRGBA(contents, 61, 61, {0, 0, 0, 0}, 1));
    if (depth) {
        CHECK(nearRGBA(contents, 17, 13, {255, 0, 0, 255}, 2));
        CHECK(nearRGBA(contents, 45, 17, {0, 255, 0, 255}, 2));
        CHECK(nearRGBA(contents, 21, 37, {0, 0, 255, 255}, 2));
        CHECK(nearRGBA(contents, 41, 33, {204, 204, 204, 255}, 2));
        CHECK(nearRGBA(contents, 45, 49, {255, 255, 0, 255}, 2));
    } else {
        CHECK(nearRGBA(contents, 21, 13, {255, 0, 0, 255}, 2));
        CHECK(nearRGBA(contents, 45, 21, {0, 255, 0, 255}, 2));
        CHECK(nearRGBA(contents, 17, 37, {0, 0, 255, 255}, 2));
        CHECK(nearRGBA(contents, 37, 37, {204, 204, 204, 255}, 2));
        CHECK(nearRGBA(contents, 41, 49, {255, 255, 0, 255}, 2));
    }
    requireNoValidationIssues(baseline);
}

void addBackdropMeshCells(Fixture &fixture) {
    for (int cy = 0; cy < 8; ++cy) {
        for (int cx = 0; cx < 8; ++cx) {
            fixture.root->addSublayer(Fixture::layer(
                Rect(cx * 8, cy * 8, 8, 8),
                Color{(40 + 25 * cx) / 255.0f, (40 + 25 * cy) / 255.0f, ((cx + cy) & 1) ? 1.0f : 0.0f, 1}
            ));
        }
    }
}

std::shared_ptr<const MeshTransform> backdropWarpMesh(float z) {
    constexpr double pi = 3.14159265358979;
    std::vector<MeshVertex> vertices;
    for (int row = 0; row <= 6; ++row) {
        for (int column = 0; column <= 6; ++column) {
            const double u = column / 6.0;
            const double v = row / 6.0;
            const double x = u + 0.18 * std::sin(pi * v) * (u - 0.5) * 2 * (1 - std::fabs(u - 0.5)) + 0.07 * v * v;
            const double y = v + 0.12 * std::sin(pi * u) * std::sin(pi * v) + 0.05 * u * (1 - v);
            vertices.push_back({{static_cast<float>(u), static_cast<float>(v)}, {static_cast<float>(x), static_cast<float>(y), z}});
        }
    }
    std::vector<MeshFace> faces;
    for (int row = 0; row < 6; ++row) {
        for (int column = 0; column < 6; ++column) {
            const uint32_t a = static_cast<uint32_t>(row * 7 + column);
            faces.push_back({{a, a + 1, a + 8, a + 7}, {0, 0, 0, 0}});
        }
    }
    return MeshTransform::create(std::move(vertices), faces, MeshDepthNormalization::None, -1, true);
}

void testMeshTransformAndBackdropMeshReferences() {
    checkMeshScene(false);
    checkMeshScene(true);

    {
        constexpr double pi = 3.14159265358979;
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        addBackdropMeshCells(fixture);
        auto backdrop = std::make_shared<BackdropLayer>();
        backdrop->setFrame(Rect(24, -8, 56, 56));
        backdrop->setGroupName(std::string("Mesh"));
        backdrop->setMeshTransform(backdropWarpMesh(0.5f));
        backdrop->setTransform(Transform3D::rotation(-pi / 2, 0, 0, 1).scaled(1, -1, 1));
        fixture.root->addSublayer(backdrop);
        const ReadbackContents contents = fixture.render();
        CHECK(nearRGBA(contents, 4, 4, {40, 40, 0, 255}, 1));
        CHECK(nearRGBA(contents, 4, 60, {40, 215, 255, 255}, 1));
        int displaced = 0;
        for (uint32_t y = 4; y < 52; y += 4) {
            for (uint32_t x = 28; x < 60; x += 4) {
                const auto rgba = contents.rgba(x, y);
                CHECK_EQUAL(rgba[3], 255u);
                const int cx = static_cast<int>(x / 8);
                const int cy = static_cast<int>(y / 8);
                const int baseR = 40 + 25 * cx;
                const int baseG = 40 + 25 * cy;
                const int baseB = ((cx + cy) & 1) ? 255 : 0;
                if (std::abs(static_cast<int>(rgba[0]) - baseR) > 10 ||
                    std::abs(static_cast<int>(rgba[1]) - baseG) > 10 ||
                    std::abs(static_cast<int>(rgba[2]) - baseB) > 20) {
                    ++displaced;
                }
            }
        }
        CHECK(displaced >= 10);
        requireNoValidationIssues(baseline);
    }

    {
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        addBackdropMeshCells(fixture);
        auto backdrop = std::make_shared<BackdropLayer>();
        backdrop->setFrame(Rect(14, 10, 40, 40));
        backdrop->setGroupName(std::string("Mesh"));
        backdrop->setFilters({swapRedAndBlue()});
        backdrop->setMeshTransform(backdropWarpMesh(0));
        backdrop->setTransform(Transform3D::rotation(0.3, 0, 0, 1));
        fixture.root->addSublayer(backdrop);
        const ReadbackContents contents = fixture.render();
        CHECK(nearRGBA(contents, 4, 4, {40, 40, 0, 255}, 1));
        CHECK(nearRGBA(contents, 60, 4, {215, 40, 255, 255}, 1));
        CHECK(nearRGBA(contents, 4, 60, {40, 215, 255, 255}, 1));
        CHECK(nearRGBA(contents, 60, 60, {215, 215, 0, 255}, 1));
        int swappedInterior = 0;
        for (uint32_t y = 18; y <= 42; y += 4) {
            for (uint32_t x = 22; x <= 46; x += 4) {
                const auto rgba = contents.rgba(x, y);
                CHECK_EQUAL(rgba[3], 255u);
                if ((rgba[0] < 15 || rgba[0] > 240) && rgba[2] >= 35 && rgba[2] <= 220) {
                    ++swappedInterior;
                }
            }
        }
        CHECK(swappedInterior >= 16);
        requireNoValidationIssues(baseline);
    }

    {
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        addBackdropMeshCells(fixture);
        auto container = Fixture::layer(Rect(8, 8, 48, 48));
        container->setMeshTransform(backdropWarpMesh(0));
        container->addSublayer(Fixture::layer(Rect(0, 0, 32, 64), Color{51 / 255.0f, 153 / 255.0f, 230 / 255.0f, 1}));
        auto backdrop = std::make_shared<BackdropLayer>();
        backdrop->setFrame(Rect(8, 8, 48, 48));
        backdrop->setGroupName(std::string("Mesh"));
        backdrop->setFilters({swapRedAndBlue()});
        container->addSublayer(backdrop);
        fixture.root->addSublayer(container);
        const ReadbackContents contents = fixture.render();
        CHECK(nearRGBA(contents, 4, 4, {40, 40, 0, 255}, 1));
        CHECK(nearRGBA(contents, 60, 60, {215, 215, 0, 255}, 1));
        CHECK(nearRGBA(contents, 21, 13, {51, 153, 230, 255}, 2));
        CHECK(nearRGBA(contents, 33, 33, {230, 153, 51, 255}, 2));
        requireNoValidationIssues(baseline);
    }
}

std::array<int, 4> colorMapReadRGBA(const rendering::GradientColorMap &map, double x) {
    const double position = x * rendering::kGradientColorMapWidth - 0.5;
    const double lower = std::floor(position);
    const double fraction = position - lower;
    const auto texel = [&](double index) {
        return static_cast<size_t>(std::clamp(index, 0.0, rendering::kGradientColorMapWidth - 1.0));
    };
    std::array<double, 4> rgba{};
    for (size_t channel = 0; channel < 4; ++channel) {
        const double a = rendering::halfValue(map.texels[4 * texel(lower) + channel]);
        const double b = rendering::halfValue(map.texels[4 * texel(lower + 1) + channel]);
        rgba[channel] = a + (b - a) * fraction;
    }
    const auto level = [](double value) {
        return static_cast<int>(std::lround(std::clamp(value, 0.0, 1.0) * 255));
    };
    return {level(rgba[0]), level(rgba[1]), level(rgba[2]), level(rgba[3])};
}

std::shared_ptr<GradientLayer> makeGradientLayer(GradientType type, Point start, Point end, std::vector<Color> colors) {
    auto layer = std::make_shared<GradientLayer>();
    layer->setFrame(Rect(0, 0, 64, 64));
    layer->setType(type);
    layer->setStartPoint(start);
    layer->setEndPoint(end);
    layer->setColors(std::move(colors));
    return layer;
}

void checkGradient(const std::shared_ptr<GradientLayer> &layer, const std::function<double(double, double)> &coordinate) {
    const auto map = rendering::createGradientColorMap(*layer);
    CHECK(map != nullptr);
    int undithered = 0;
    for (const bool dithered : {false, true}) {
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        layer->setNoiseScale(dithered ? 1.0f : 0.0f);
        layer->removeFromSuperlayer();
        fixture.root->addSublayer(layer);
        const ReadbackContents contents = fixture.render();
        int moved = 0;
        for (uint32_t y = 0; y < 64; y += 3) {
            for (uint32_t x = 0; x < 64; x += 3) {
                const auto expected = colorMapReadRGBA(*map, coordinate((x + 0.5) / 64, (y + 0.5) / 64));
                CHECK(nearRGBA(contents, x, y, expected, 1));
                const auto actual = contents.rgba(x, y);
                for (size_t channel = 0; channel < 4; ++channel) {
                    moved += static_cast<int>(actual[channel]) != expected[channel];
                }
            }
        }
        if (dithered) {
            CHECK(moved > undithered + 100);
        } else {
            undithered = moved;
        }
        requireNoValidationIssues(baseline);
    }
}

void testGradientLayerAxialRadialAndConic() {
    {
        const auto layer = makeGradientLayer(
            GradientType::Axial,
            {0.1, 0.2},
            {0.9, 0.7},
            {{1, 0, 0, 1}, {0, 1, 0, 0.5f}, {0, 0, 1, 1}}
        );
        checkGradient(layer, [](double u, double v) {
            const double dx = 0.8;
            const double dy = 0.5;
            return ((u - 0.1) * dx + (v - 0.2) * dy) / (dx * dx + dy * dy);
        });
    }
    {
        std::vector<Color> colors;
        for (int index = 0; index < 30; ++index) {
            colors.push_back({1, 1, 1, index % 7 == 3 ? 0.0f : static_cast<float>((index * 37) % 29) / 28.0f});
        }
        auto layer = makeGradientLayer(GradientType::Radial, {0.5, 0.5}, {1, 1}, colors);
        std::vector<double> locations;
        for (int index = 0; index < 30; ++index) {
            locations.push_back(index / 29.0);
        }
        layer->setLocations(locations);
        checkGradient(layer, [](double u, double v) {
            const double x = 1 - 2 * u;
            const double y = 1 - 2 * v;
            return std::sqrt(x * x + y * y + 1e-6);
        });
    }
    {
        Fixture fixture;
        const uint64_t baseline = fixture.device->validationIssueCount();
        auto layer = makeGradientLayer(
            GradientType::Conic,
            {0.5, 0.5},
            {1.0, 0.5},
            {{1, 0, 0, 1}, {0, 1, 0, 1}, {0, 0, 1, 1}, {1, 0, 0, 1}}
        );
        fixture.root->addSublayer(layer);
        const ReadbackContents contents = fixture.render();
        CHECK(nearRGBA(contents, 56, 32, {255, 0, 0, 255}, 12));
        CHECK_EQUAL(contents.rgba(32, 8)[3], 255u);
        CHECK_EQUAL(contents.rgba(32, 56)[3], 255u);
        requireNoValidationIssues(baseline);
    }
}

// One pixel of what is behind, as an eyedropper reads it.
void testBackdropMeasuresTheColorOfAPixel() {
    Fixture fixture;
    const uint64_t baseline = fixture.device->validationIssueCount();
    fixture.root->addSublayer(Fixture::layer(Rect(0, 0, 64, 64), Color{0.2f, 0.4f, 0.6f, 1}));
    fixture.root->addSublayer(Fixture::layer(Rect(20, 30, 1, 1), Color{1, 0.6f, 0, 1}));
    auto backdrop = std::make_shared<BackdropLayer>();
    backdrop->setFrame(Rect(18, 28, 8, 8));
    backdrop->setEnabled(false);
    backdrop->setTracksLuma(true);
    backdrop->setLumaUpdateRate(0);
    std::optional<Color> measured;
    backdrop->setColorMeasuredHandler([&](Color color) { measured = color; });
    fixture.root->addSublayer(backdrop);
    const auto measures = [&](Rect subrect, Color expected) {
        measured.reset();
        backdrop->setLumaSubrect(subrect);
        fixture.render();
        CHECK(measured && std::abs(measured->red - expected.red) < 0.003f);
        CHECK(measured && std::abs(measured->green - expected.green) < 0.003f);
        CHECK(measured && std::abs(measured->blue - expected.blue) < 0.003f);
    };
    measures({2, 2, 1, 1}, {1, 0.6f, 0, 1});
    measures({3, 2, 1, 1}, {0.2f, 0.4f, 0.6f, 1});
    requireNoValidationIssues(baseline);
}

// Three pixels of what is behind, each as large as eight.
void testBackdropZoomShowsPixels() {
    Fixture fixture;
    const uint64_t baseline = fixture.device->validationIssueCount();
    fixture.root->addSublayer(Fixture::layer(Rect(0, 0, 64, 64), Color{0, 0, 1, 1}));
    fixture.root->addSublayer(Fixture::layer(Rect(30, 30, 1, 1), Color{1, 0, 0, 1}));
    fixture.root->addSublayer(Fixture::layer(Rect(31, 29, 1, 1), Color{0, 1, 0, 1}));
    auto backdrop = std::make_shared<BackdropLayer>();
    // Its middle is that of the red pixel.
    backdrop->setFrame(Rect(18.5, 18.5, 24, 24));
    backdrop->setZoom(8);
    backdrop->setMagnificationFilter(ContentFilter::Nearest);
    fixture.root->addSublayer(backdrop);
    const ReadbackContents pixels = fixture.render();
    const auto is = [&](size_t x, size_t y, std::array<uint8_t, 3> expected) {
        const auto color = pixels.rgba(x, y);
        CHECK_EQUAL(color[0], expected[0]);
        CHECK_EQUAL(color[1], expected[1]);
        CHECK_EQUAL(color[2], expected[2]);
    };
    for (const size_t edge : {27, 33}) {
        is(edge, 30, {255, 0, 0});
        is(30, edge, {255, 0, 0});
    }
    is(25, 30, {0, 0, 255});
    is(35, 30, {0, 0, 255});
    is(37, 24, {0, 255, 0});
    is(37, 37, {0, 0, 255});
    requireNoValidationIssues(baseline);
}

void testBackdropTracksLuma() {
    Fixture fixture;
    const uint64_t baseline = fixture.device->validationIssueCount();
    fixture.root->addSublayer(Fixture::layer(Rect(0, 0, 32, 64), Color{0, 0, 0, 1}));
    fixture.root->addSublayer(Fixture::layer(Rect(32, 0, 32, 64), Color{1, 1, 1, 1}));

    auto backdrop = std::make_shared<BackdropLayer>();
    backdrop->setFrame(Rect(0, 0, 64, 64));
    backdrop->setTracksLuma(true);
    auto blur = std::make_shared<BlurFilter>();
    blur->setRadius(12);
    backdrop->setFilters({blur});

    double measuredLuma = -1.0;
    int callbackCount = 0;
    backdrop->setLumaChangedHandler([&](double luma) {
        measuredLuma = luma;
        callbackCount += 1;
    });
    fixture.root->addSublayer(backdrop);

    fixture.render();
    CHECK_EQUAL(callbackCount, 1);
    CHECK(std::abs(measuredLuma - 0.5) <= 0.02);

    backdrop->setLumaSubrect(Rect(40, 8, 16, 48));
    fixture.render();
    CHECK_EQUAL(callbackCount, 2);
    CHECK(std::abs(measuredLuma - 1.0) <= 0.02);

    backdrop->setLumaSubrect(Rect(8, 8, 16, 48));
    fixture.render();
    CHECK_EQUAL(callbackCount, 3);
    CHECK(std::abs(measuredLuma - 0.0) <= 0.02);

    backdrop->setEnabled(false);
    backdrop->setLumaSubrect(Rect(40, 8, 16, 48));
    const ReadbackContents pixels = fixture.render();
    CHECK_EQUAL(callbackCount, 4);
    CHECK(std::abs(measuredLuma - 1.0) <= 0.02);
    CHECK_EQUAL(pixels.rgba(31, 32)[0], uint8_t(0));
    CHECK_EQUAL(pixels.rgba(32, 32)[0], uint8_t(255));
    requireNoValidationIssues(baseline);
}

void testDistantChangesDrawOnlyThemselves() {
    Fixture fixture(256, 256);
    fixture.root->setBackgroundColor(Color{1, 1, 1, 1});
    auto between = Fixture::layer(Rect(100, 100, 56, 56), Color{0, 1, 0, 1});
    auto top = Fixture::layer(Rect(8, 8, 16, 16), Color{1, 0, 0, 1});
    auto bottom = Fixture::layer(Rect(232, 232, 16, 16), Color{0, 0, 1, 1});
    for (const auto &layer : {between, top, bottom}) {
        fixture.root->addSublayer(layer);
    }
    fixture.render();
    top->setPosition(Point(20, 16));
    bottom->setPosition(Point(236, 240));
    const auto contents = fixture.render();
    CHECK(fixture.renderer.frameMetrics().damageDrawnPixels < 2 * 32 * 32);
    CHECK(nearRGBA(contents, 26, 16, {255, 0, 0, 255}));
    CHECK(nearRGBA(contents, 9, 16, {255, 255, 255, 255}));
    CHECK(nearRGBA(contents, 229, 240, {0, 0, 255, 255}));
    CHECK(nearRGBA(contents, 246, 240, {255, 255, 255, 255}));
    CHECK(nearRGBA(contents, 128, 128, {0, 255, 0, 255}));
}

void testScrollMovesThePixelsItKeeps() {
    Fixture fixture(128, 256);
    auto list = Fixture::layer(Rect(0, 0, 128, 256), Color{1, 1, 1, 1});
    list->setClipToBounds(true);
    fixture.root->addSublayer(list);
    for (int row = 0; row < 40; ++row) {
        list->addSublayer(Fixture::layer(Rect(8, row * 20 + 4, 64, 12), row % 2 ? Color{1, 0, 0, 1} : Color{0, 0, 1, 1}));
    }
    // Its dither moves along, though 40 pixels are not whole tiles of it.
    auto shade = std::make_shared<GradientLayer>();
    shade->setFrame(Rect(76, 0, 52, 800));
    shade->setColors({Color{1, 1, 0, 1}, Color{0, 1, 1, 1}});
    list->addSublayer(shade);
    auto header = Fixture::layer(Rect(0, 0, 128, 24), Color{0, 1, 0, 1});
    fixture.root->addSublayer(header);
    fixture.render();
    const auto &metrics = fixture.renderer.frameMetrics();

    // The list shows what lies 40 pixels further down, beneath a header that stays.
    list->setBounds(Rect(0, 40, 128, 256));
    auto contents = fixture.render();
    CHECK(metrics.movedPixels > 64 * 128);
    CHECK(metrics.damageDrawnPixels < 128 * 256 / 2);
    CHECK(nearRGBA(contents, 20, 10, {0, 255, 0, 255}));
    CHECK(nearRGBA(contents, 20, 50, {0, 0, 255, 255}));
    CHECK(nearRGBA(contents, 20, 70, {255, 0, 0, 255}));
    CHECK(nearRGBA(contents, 20, 250, {0, 0, 255, 255}));
    CHECK(nearRGBA(contents, 20, 60, {255, 255, 255, 255}));

    // Half a pixel leaves nothing to copy.
    list->setBounds(Rect(0, 40.5, 128, 256));
    contents = fixture.render();
    CHECK_EQUAL(metrics.movedPixels, 0u);
    CHECK(nearRGBA(contents, 20, 50, {0, 0, 255, 255}));
}

void testGlassMarginsStayCleanAcrossScroll() {
    {
        Fixture fixture(128, 128);
        const uint64_t baseline = fixture.device->validationIssueCount();
        fixture.root->setBackgroundColor({242.0f / 255.0f, 245.0f / 255.0f, 250.0f / 255.0f, 1.0f});
        fixture.root->addSublayer(Fixture::layer(Rect(0, 20, 128, 20), Color{220.0f / 255.0f, 40.0f / 255.0f, 60.0f / 255.0f, 1.0f}));

        auto scrollContent = Fixture::layer(Rect(0, 0, 128, 128));
        auto glassGroup = Fixture::layer(Rect(16, 20, 96, 88));

        auto shapeField = std::make_shared<SDFLayer>();
        shapeField->setFrame(Rect(32, 32, 32, 24));
        shapeField->setEffect(SDFOutputEffect{});
        shapeField->setCompositesInParent(false);
        auto elementContainer = Fixture::layer(Rect(0, 0, 32, 24));
        elementContainer->addSublayer(sdfElement(Rect(0, 0, 32, 24), 12));
        shapeField->addSublayer(elementContainer);
        glassGroup->addSublayer(shapeField);

        auto glassBackdrop = std::make_shared<BackdropLayer>();
        glassBackdrop->setFrame(Rect(16, 16, 64, 56));
        auto glass = std::make_shared<GlassBackgroundFilter>();
        glass->setShape(shapeField);
        glassBackdrop->setFilters({glass});
        glassGroup->addSublayer(glassBackdrop);

        auto highlightStage = Fixture::layer(Rect(0, 0, 96, 88));
        auto vibrant = std::make_shared<VibrantColorMatrixFilter>();
        ColorMatrix matrix;
        matrix.m11 = matrix.m22 = matrix.m33 = 0.5f;
        matrix.m15 = matrix.m25 = matrix.m35 = 0.45f;
        vibrant->setColorMatrix(matrix);
        vibrant->setBackdropAware(true);
        highlightStage->setFilters({vibrant});

        auto highlightContour = std::make_shared<SDFLayer>();
        highlightContour->setFrame(Rect(0, 0, 96, 88));
        SDFKeyFillHighlightEffect highlightEffect;
        highlightEffect.keySpread = 4.5;
        highlightEffect.fillSpread = 4.5;
        highlightEffect.diffuseHeightScale = 1.0;
        highlightEffect.diffuseAmountScale = 1.0;
        highlightEffect.diffuseSpreadScale = 1.0;
        highlightContour->setEffect(highlightEffect);
        auto portal = std::make_shared<PortalLayer>();
        portal->setFrame(Rect(32, 32, 32, 24));
        portal->setSourceLayer(elementContainer);
        highlightContour->addSublayer(portal);
        highlightStage->addSublayer(highlightContour);
        glassGroup->addSublayer(highlightStage);

        scrollContent->addSublayer(glassGroup);
        fixture.root->addSublayer(scrollContent);

        double time = 10.0;
        for (int step = 0; step < 5; ++step) {
            scrollContent->setFrame(Rect(0, -2.0 * step, 128, 128));
            fixture.renderer.setUpdateTime(time);
            fixture.render();
            time += 0.5;
        }

        for (const double scrollY : {-96.0, -120.0, 0.0}) {
            scrollContent->setFrame(Rect(0, scrollY, 128, 128));
            fixture.renderer.setUpdateTime(time);
            if (scrollY != 0.0) {
                fixture.render();
            }
            time += 0.5;
        }

        const ReadbackContents returned = fixture.render();
        CHECK(nearRGBA(returned, 24, 30, {220, 40, 60, 255}));
        CHECK(nearRGBA(returned, 64, 30, {220, 40, 60, 255}));
        CHECK(nearRGBA(returned, 24, 64, {242, 245, 250, 255}));
        CHECK(nearRGBA(returned, 42, 64, {242, 245, 250, 255}));
        CHECK(nearRGBA(returned, 86, 64, {242, 245, 250, 255}));
        CHECK(nearRGBA(returned, 64, 92, {242, 245, 250, 255}));
        CHECK_EQUAL(returned.rgba(64, 64)[3], uint8_t(255));
        requireNoValidationIssues(baseline);
    }

    {
        Fixture fixture(512, 512);
        fixture.renderer.setRenderScale(2.0);
        fixture.root->setFrame(Rect(0, 0, 256, 256));
        const uint64_t baseline = fixture.device->validationIssueCount();
        fixture.root->setBackgroundColor({210.0f / 255.0f, 230.0f / 255.0f, 250.0f / 255.0f, 1.0f});

        auto scrollClip = Fixture::layer(Rect(0, 0, 256, 256));
        scrollClip->setClipToBounds(true);
        auto scrollContent = Fixture::layer(Rect(0, 0, 256, 600));

        const Size poisonSizes[] = {{182, 150}, {216, 184}, {46, 38}};
        for (int index = 0; index < 3; ++index) {
            auto poison = Fixture::layer(
                Rect(8, 270 + index * 100, poisonSizes[index].width, poisonSizes[index].height),
                Color{1.0f, 0.0f, 0.8f, 1.0f}
            );
            poison->setOpacity(0.95);
            scrollContent->addSublayer(poison);
        }

        constexpr double margin = 48.0;
        constexpr double cardW = 120.0;
        constexpr double cardH = 88.0;
        auto glassGroup = Fixture::layer(Rect(68, 56, cardW, cardH));

        auto shapeField = std::make_shared<SDFLayer>();
        shapeField->setFrame(Rect(-margin, -margin, cardW + 2 * margin, cardH + 2 * margin));
        shapeField->setEffect(SDFOutputEffect{});
        shapeField->setCompositesInParent(false);
        auto elementContainer = Fixture::layer(Rect(0, 0, cardW + 2 * margin, cardH + 2 * margin));
        auto elem = sdfElement(Rect(margin, margin, cardW, cardH), 20.0);
        elem->setGradientOvalization(0.5);
        elementContainer->addSublayer(elem);
        shapeField->addSublayer(elementContainer);
        glassGroup->addSublayer(shapeField);

        auto glassBackdrop = std::make_shared<BackdropLayer>();
        glassBackdrop->setFrame(Rect(0, 0, cardW, cardH));
        glassBackdrop->setMarginWidth(30.8);
        glassBackdrop->setScale(0.25);
        auto glass = std::make_shared<GlassBackgroundFilter>();
        glass->setShape(shapeField);
        glass->setKeyFillHighlight({0.4, 0.5333333333333333, 1.5707963267948966, 1.850049007113989, 0.0, 0.0, 0.75});
        glass->setInnerRefraction({-44.0, 20.0});
        glass->setOuterRefraction({22.0, 17.6, {-1.0f, 0.0f}, 0.6});
        glass->setBlur({5.0, {-44.0f, -1.0f, 0.0f, 0.0f}, {0.2f, 0.1f, 0.5f, 1.0f}});
        glass->setBlurFill({8.0, 0.0, 0.9, 0.5});
        glass->setFace({{1.03f, 0.4f, 1.2f}, {1.0f, 1.0f, 1.0f, 0.2f}, 1.0, 0.06});
        glass->setBleed({30.8, 30.8, 30.8, 0.125, {1.0f, 0.0f}, {1.0f, 0.9f, 1.2f}, true});
        glass->setRingShadow({4.0, 5.0, 8.0, 0.06, 1.0});
        glass->setDropShadow({0.13, 9.0, 0.0, 8.0, {0.0f, 0.0f, 0.0f, 0.1f}});
        glassBackdrop->setFilters({glass});
        glassGroup->addSublayer(glassBackdrop);

        auto highlightStage = Fixture::layer(Rect(-margin, -margin, cardW + 2 * margin, cardH + 2 * margin));
        auto vibrant = std::make_shared<VibrantColorMatrixFilter>();
        ColorMatrix matrix;
        matrix.m11 = 1.1202f;
        matrix.m22 = 0.9871f;
        matrix.m33 = 1.1574f;
        matrix.m15 = matrix.m25 = matrix.m35 = 0.1471f;
        vibrant->setColorMatrix(matrix);
        vibrant->setClampLimit(1.0);
        highlightStage->setFilters({vibrant});

        auto highlightContour = std::make_shared<SDFLayer>();
        highlightContour->setFrame(Rect(0, 0, cardW + 2 * margin, cardH + 2 * margin));
        SDFKeyFillHighlightEffect highlightEffect;
        highlightEffect.curvature = 0.75;
        highlightEffect.keyHeight = 1.0;
        highlightEffect.keySpread = 1.396;
        highlightEffect.keyAmount = 0.5;
        highlightEffect.fillHeight = 1.0;
        highlightEffect.fillAngle = 3.14159265;
        highlightEffect.fillSpread = 1.396;
        highlightEffect.fillAmount = 0.5;
        highlightEffect.diffuseHeightScale = 8.0;
        highlightEffect.diffuseAmountScale = 0.15;
        highlightEffect.diffuseSpreadScale = 0.65;
        highlightContour->setEffect(highlightEffect);
        auto portal = std::make_shared<PortalLayer>();
        portal->setFrame(Rect(0, 0, cardW + 2 * margin, cardH + 2 * margin));
        portal->setSourceLayer(elementContainer);
        highlightContour->addSublayer(portal);
        highlightStage->addSublayer(highlightContour);
        glassGroup->addSublayer(highlightStage);

        scrollContent->addSublayer(glassGroup);
        scrollClip->addSublayer(scrollContent);
        fixture.root->addSublayer(scrollClip);

        double time = 1.0;
        ReadbackContents returned = fixture.render();

        const double steps[] = {-20.0, -60.0, -120.0, -240.0, -320.0, -240.0, -110.0, -75.0, -40.0, -10.0, 0.0};
        for (const double scrollY : steps) {
            time += 0.5;
            scrollContent->setFrame(Rect(0, scrollY, 256, 600));
            fixture.renderer.setUpdateTime(time);
            returned = fixture.render();
        }

        for (uint32_t px = 80; px <= 400; px += 16) {
            CHECK(nearRGBA(returned, px, 64, {210, 230, 250, 255}, 3));
        }
        for (uint32_t py = 64; py <= 320; py += 16) {
            CHECK(nearRGBA(returned, 90, py, {210, 230, 250, 255}, 3));
        }
        requireNoValidationIssues(baseline);
    }
}

} // namespace

int main() {
    return lightmorphtest::runTests({
        {"EmptyRootClearsTheOutput", testEmptyRootClearsTheOutput},
        {"SolidLayersCompositeInOrder", testSolidLayersCompositeInOrder},
        {"AFillOfTheTargetIsClearedWith", testAFillOfTheTargetIsClearedWith},
        {"WhatABackdropReadsIsDrawnApart", testWhatABackdropReadsIsDrawnApart},
        {"RoundedBackgroundIsClipped", testRoundedBackgroundIsClipped},
        {"GroupOpacityDrawsOffscreen", testGroupOpacityDrawsOffscreen},
        {"UnregisteredExternalFilterReportsDiagnostic", testUnregisteredExternalFilterReportsDiagnostic},
        {"ExternalFactoriesExecuteCustomPassAndContent", testExternalFactoriesExecuteCustomPassAndContent},
        {"PathShadowSamplesCoreMask", testPathShadowSamplesCoreMask},
        {"RectangleShadowIsDrawn", testRectangleShadowIsDrawn},
        {"RoundedShadowFollowsCorners", testRoundedShadowFollowsCorners},
        {"PunchoutShadowLeavesTheLayerArea", testPunchoutShadowLeavesTheLayerArea},
        {"RotatedLayerIsProjected", testRotatedLayerIsProjected},
        {"ImageContentDrawsFromAtlasAndStandaloneMipmaps", testImageContentDrawsFromAtlasAndStandaloneMipmaps},
        {"ContentsKeepTheirPixelsWhenTheAtlasIsPackedAgain", testContentsKeepTheirPixelsWhenTheAtlasIsPackedAgain},
        {"ImagesOutsideTheWindowTakeNoTexture", testImagesOutsideTheWindowTakeNoTexture},
        {"LayersShareTheRasterOfAnImage", testLayersShareTheRasterOfAnImage},
        {"InterpolatedImageIsDrawn", testInterpolatedImageIsDrawn},
        {"FilledPathStrokeAndTranslucentAtlas", testFilledPathStrokeAndTranslucentAtlas},
        {"CornerMaskClipsSublayers", testCornerMaskClipsSublayers},
        {"BackdropInAMaskedCornerUnderProjection", testBackdropInAMaskedCornerUnderProjection},
        {"BackdropsReadWhatTheirProjectedContainerDrew", testBackdropsReadWhatTheirProjectedContainerDrew},
        {"PointwiseFiltersAndColorMatrices", testPointwiseFiltersAndColorMatrices},
        {"LuminanceCurveMapAndColorMapFilters", testLuminanceCurveMapAndColorMapFilters},
        {"ChromaticAberrationMovesChannelsAndExtendsEdges", testChromaticAberrationMovesChannelsAndExtendsEdges},
        {"DestinationInAndMultiplyCompositing", testDestinationInAndMultiplyCompositing},
        {"MaskMultipliesByItsAlphaAndMaskedBackdrop", testMaskMultipliesByItsAlphaAndMaskedBackdrop},
        {"GaussianBlurNarrowDownsampledAndNormalized", testGaussianBlurNarrowDownsampledAndNormalized},
        {"BackdropCapturesAndVibrancy", testBackdropCapturesAndVibrancy},
        {"BoundedBackdropAccumulatorsDrawInBounds", testBoundedBackdropAccumulatorsDrawInBounds},
        {"VariableBlurAndImageShadow", testVariableBlurAndImageShadow},
        {"GlassBackgroundAndForeground", testGlassBackgroundAndForeground},
        {"AllSDFFieldVariants", testAllSDFFieldVariants},
        {"WidelyBlurredFieldKeepsItsEdges", testWidelyBlurredFieldKeepsItsEdges},
        {"SDFEffectsAreShadowedBlendedAndMasked", testSDFEffectsAreShadowedBlendedAndMasked},
        {"PicturesDoNotDependOnPooledTextures", testPicturesDoNotDependOnPooledTextures},
        {"MaskDrawnAsAStrip", testMaskDrawnAsAStrip},
        {"LayerMaskDrawnAsAStripHasNoLines", testLayerMaskDrawnAsAStripHasNoLines},
        {"AFilterReadsThePhotoThatFillsItsLayer", testAFilterReadsThePhotoThatFillsItsLayer},
        {"ABlurDrawnInPlaceMatchesItsSurface", testABlurDrawnInPlaceMatchesItsSurface},
        {"ANormalizedBlurHidesWhatLiesUnderIt", testANormalizedBlurHidesWhatLiesUnderIt},
        {"FilterSourcesAreCutToWhatShows", testFilterSourcesAreCutToWhatShows},
        {"PortalLayerOutputAndRasterCache", testPortalLayerOutputAndRasterCache},
        {"FadingGroupKeepsItsRaster", testFadingGroupKeepsItsRaster},
        {"MeshTransformAndBackdropMeshReferences", testMeshTransformAndBackdropMeshReferences},
        {"GradientLayerAxialRadialAndConic", testGradientLayerAxialRadialAndConic},
        {"BackdropTracksLuma", testBackdropTracksLuma},
        {"BackdropZoomShowsPixels", testBackdropZoomShowsPixels},
        {"BackdropMeasuresTheColorOfAPixel", testBackdropMeasuresTheColorOfAPixel},
        {"DistantChangesDrawOnlyThemselves", testDistantChangesDrawOnlyThemselves},
        {"ScrollMovesThePixelsItKeeps", testScrollMovesThePixelsItKeeps},
        {"GlassMarginsStayCleanAcrossScroll", testGlassMarginsStayCleanAcrossScroll},
    });
}
