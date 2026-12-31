//
//  Created by ktiays on 2026/11/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Vulkan/Contents/ContentRegistry.h"
#include "Diagnostics/Diagnostics.h"
#include "Scene/EncodedContent.h"
#include "Scene/ImageContent.h"
#include "Scene/LayerOutput.h"
#include "Scene/ShapeContent.h"
#include "Scene/ShapeLayer.h"
#include "Vulkan/Contents/EncodedContent.h"
#include "Vulkan/FrozenInput.h"
#include "Vulkan/PixelFormat.h"
#include "Vulkan/VideoFramePass.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <mutex>
#include <string>
#include <typeinfo>
#include <vector>

namespace lightmorph::vulkan {

namespace {

constexpr double kMinificationThreshold = 0.5;

std::array<float, 4> premultiplied(Color color) {
    return {
        color.red * color.alpha,
        color.green * color.alpha,
        color.blue * color.alpha,
        color.alpha,
    };
}

bool allPixelsOpaque(const std::vector<uint8_t> &pixels) {
    for (size_t index = 3; index < pixels.size(); index += 4) {
        if (pixels[index] != 255) {
            return false;
        }
    }
    return !pixels.empty();
}

class UnsupportedContent final : public ContentRasterizer {
public:
    explicit UnsupportedContent(LayerContent &content)
        : content_(content) {
        LIGHTMORPH_REPORT_ERROR(
            "Vulkan", "content has no Vulkan implementation; content not drawn: ", typeid(content).name()
        );
        content_.setPreparationState(RenderState::Failed);
    }

    LayerContent &model() const override {
        return content_;
    }

    bool providesStandaloneSurface() const override {
        return false;
    }

private:
    LayerContent &content_;
};

/// Shape content (`lightmorph::ShapeContent`, `Metal/Contents/ShapeContent.mm`): solid bounds fills draw
/// directly from their color, while general fills and strokes evaluate through `PathFieldRasterizer`.
class ShapeContent final : public ContentRasterizer {
public:
    explicit ShapeContent(lightmorph::ShapeContent &content)
        : content_(content) {}

    LayerContent &model() const override {
        return content_;
    }

    bool providesStandaloneSurface() const override {
        return false;
    }

    bool overwritesFullAtlasSlot() const override {
        return true;
    }

    Size preparedSize(double scale) override {
        const Size size = content_.contentSize(scale);
        if (size.width <= 0 || size.height <= 0) {
            content_.setPreparationState(RenderState::Empty);
        }
        return size;
    }

    std::optional<Color> prepareSolidFill() override {
        const auto layer = content_.layer();
        if (!layer || !layer->pathData()) {
            return std::nullopt;
        }
        updateGeometry(*layer);
        const auto color = layer->uniformFillColor();
        if (color) {
            content_.setPreparationState(RenderState::Ready);
            gate_.reset();
        }
        return color;
    }

    bool preparePathField(double renderScale, PathFieldInput &input) override {
        const auto layer = content_.layer();
        if (!layer || !layer->pathData()) {
            return false;
        }
        updateGeometry(*layer);
        const std::shared_ptr<const path::PathTopology> topology = layer->topology(renderScale);
        if (!topology || !topology->ok) {
            content_.setPreparationState(RenderState::Failed);
            report(topology ? topology->diagnostic : std::string("path topology is unavailable"));
            return false;
        }
        const Point origin = layer->bounds().origin;
        auto entry = segments_.entryForTopology(
            topology,
            {origin.x * renderScale, origin.y * renderScale},
            false
        );
        if (entry->diagnostic) {
            content_.setPreparationState(RenderState::Failed);
            report(*entry->diagnostic);
            return false;
        }
        input.segments = entry;
        input.fillColor = layer->fills() ? premultiplied(layer->fillColor()) : std::array<float, 4>{0, 0, 0, 0};
        input.strokeColor = layer->stroke() ? premultiplied(layer->strokeColor()) : std::array<float, 4>{0, 0, 0, 0};
        content_.setPreparationState(RenderState::Ready);
        gate_.reset();
        return true;
    }

    void releaseTransientResources() override {
        segments_.clear();
    }

private:
    void updateGeometry(const ShapeLayer &layer) {
        if (geometryRevision_ != layer.geometryRevision()) {
            segments_.clear();
            gate_.reset();
            geometryRevision_ = layer.geometryRevision();
        }
    }

    void report(const std::string &diagnostic) {
        gate_.report(
            DiagnosticLevel::Error,
            "ShapeContent",
            diagnostics::message(static_cast<const void *>(content_.layer().get()), ": ", diagnostic)
        );
    }

    lightmorph::ShapeContent &content_;
    path::PathSegmentCache<> segments_;
    uint64_t geometryRevision_ = 0;
    DiagnosticGate gate_;
};

/// Image content (`lightmorph::ImageContent`, `Metal/Contents/ImageContent.mm`): host premultiplied BGRA8
/// rasters into atlas slots, and standalone mipmapped 8-bit textures for trilinear minification at or
/// below half native resolution.
class ImageContent final : public ContentRasterizer {
public:
    explicit ImageContent(lightmorph::ImageContent &content)
        : content_(content) {}

    LayerContent &model() const override {
        return content_;
    }

    bool rendersRegions() const override {
        return content_.rasterizesRegions();
    }

    bool rendersOpaque() const override {
        return opaque_;
    }

    bool rasterIsCurrent() const override {
        return rasterizedRevision_ == content_.revision();
    }

    bool overwritesFullAtlasSlot() const override {
        return true;
    }

    bool rasterizePixels(
        size_t width,
        size_t height,
        const std::optional<Rect> &region,
        std::vector<uint8_t> &pixels
    ) override {
        refreshRevision();
        opaque_ = false;
        rasterizedRevision_.reset();
        if (width == 0 || height == 0 || !content_.source()) {
            return false;
        }
        if (region) {
            if (region->size.width != width || region->size.height != height) {
                return false;
            }
            if (!content_.copyRegionPixels(*region, pixels) || pixels.size() < width * height * 4) {
                return false;
            }
            rasterizedRevision_ = content_.revision();
            return true;
        }
        const Size sourceSize = content_.source()->pixelSize();
        if (sourceSize.width <= 0 || sourceSize.height <= 0) {
            return false;
        }
        if (!makeNativeBitmap(width, height, pixels)) {
            return false;
        }
        rasterizedRevision_ = content_.revision();
        return true;
    }

    rendering::SurfaceRef standaloneSurface(Size targetPixelSize, ContentContext &context) override {
        refreshRevision();
        if (!content_.source()) {
            return nullptr;
        }
        if (mipmappedSurface_) {
            return mipmappedSurface_;
        }
        const Size sourceSize = content_.source()->pixelSize();
        if (sourceSize.width <= 0 || sourceSize.height <= 0) {
            return nullptr;
        }
        const double scaleX = targetPixelSize.width / sourceSize.width;
        const double scaleY = targetPixelSize.height / sourceSize.height;
        if (scaleX > kMinificationThreshold && scaleY > kMinificationThreshold) {
            return nullptr;
        }

        const size_t width = static_cast<size_t>(sourceSize.width);
        const size_t height = static_cast<size_t>(sourceSize.height);
        std::vector<uint8_t> pixels;
        if (width == 0 || height == 0 || !makeNativeBitmap(width, height, pixels)) {
            content_.setPreparationState(RenderState::Failed);
            return nullptr;
        }

        const DeviceCapabilities &capabilities = context.device.capabilities();
        const VkFormat format = cpuBGRAImageFormat(capabilities);
        const VkImageUsageFlags usage = imageUsageFlags(
            TextureUsage::ShaderRead | TextureUsage::RenderTarget,
            format,
            capabilities
        );
        if (format == VK_FORMAT_UNDEFINED || usage == 0) {
            content_.setPreparationState(RenderState::Failed);
            return nullptr;
        }

        Image::Descriptor descriptor;
        descriptor.width = static_cast<uint32_t>(width);
        descriptor.height = static_cast<uint32_t>(height);
        descriptor.format = format;
        descriptor.usage = usage;
        descriptor.mipLevelCount = mipLevelCountForSize(descriptor.width, descriptor.height);
        auto mipImage = Image::create(context.device, descriptor);
        if (!mipImage) {
            content_.setPreparationState(RenderState::Failed);
            return nullptr;
        }
        if (context.frameMetrics) {
            ++context.frameMetrics->textureAllocations;
        }

        rendering::SurfaceRef surface = context.surfaces.surface(mipImage);
        if (!surface) {
            content_.setPreparationState(RenderState::Failed);
            return nullptr;
        }

        if (format == VK_FORMAT_R8G8B8A8_UNORM) {
            swapBGRA8AndRGBA8(pixels);
        }

        auto staged = context.staging.stage(
            pixels.data(),
            descriptor.width,
            descriptor.height,
            4,
            surface,
            0,
            0,
            0
        );
        if (!staged) {
            content_.setPreparationState(RenderState::Failed);
            return nullptr;
        }

        const rendering::AttributionScope attribution(
            &context.encoder.frameRecorder(),
            RenderPassReason::content,
            nullptr
        );
        StagingUploads::recordCopies(context.encoder, {std::move(*staged)});
        if (descriptor.mipLevelCount > 1) {
            context.encoder.appendBlit({rendering::BlitStep::generateMipmaps(surface)});
        }

        content_.setPreparationState(RenderState::Ready);
        mipmappedImage_ = std::move(mipImage);
        mipmappedSurface_ = std::move(surface);
        return mipmappedSurface_;
    }

    bool takesVideoFrame(VideoFramePass &videos, ContentContext &context) override {
        const VideoFrame *frame = content_.source() ? content_.source()->videoFrame() : nullptr;
        if (!frame) {
            return false;
        }
        refreshRevision();
        if (!picture_ && !refusedPicture_) {
            picture_ = videos.open(*frame, content_.source(), context.surfaces);
            refusedPicture_ = !picture_;
        }
        return picture_.has_value();
    }

    rendering::SurfaceRef drawVideoFrame(
        VideoFramePass &videos,
        uint32_t &width,
        uint32_t &height,
        DescriptorArena &descriptors,
        ContentContext &context
    ) override {
        if (!takesVideoFrame(videos, context)) {
            return nullptr;
        }
        const auto surface = videos.draw(
            *picture_, *content_.source()->videoFrame(), width, height, descriptors, context
        );
        content_.setPreparationState(surface ? RenderState::Ready : RenderState::Failed);
        return surface;
    }

    void releaseTransientResources() override {
        mipmappedSurface_.reset();
        mipmappedImage_.reset();
        picture_.reset();
    }

    void discardUnrenderedTextures() override {
        mipmappedSurface_.reset();
        mipmappedImage_.reset();
        picture_.reset();
    }

    uint64_t retainedTextureBytes() const override {
        return mipmappedImage_ ? mipmappedImage_->allocatedBytes() : 0;
    }

private:
    void refreshRevision() {
        if (revision_ != content_.revision()) {
            mipmappedSurface_.reset();
            mipmappedImage_.reset();
            picture_.reset();
            refusedPicture_ = false;
            revision_ = content_.revision();
        }
    }

    /// The source keeps the image and the texture gets it: a third copy here would only hold memory.
    bool makeNativeBitmap(size_t width, size_t height, std::vector<uint8_t> &pixels) {
        opaque_ = false;
        if (!content_.copyPixels(width, height, pixels) || pixels.size() < width * height * 4) {
            return false;
        }
        opaque_ = content_.source()->isOpaque() && allPixelsOpaque(pixels);
        return true;
    }

    lightmorph::ImageContent &content_;
    uint64_t revision_ = std::numeric_limits<uint64_t>::max();
    bool opaque_ = false;
    std::optional<uint64_t> rasterizedRevision_;
    std::optional<VideoPicture> picture_;
    /// This device could not read the frame.
    bool refusedPicture_ = false;
    std::shared_ptr<Image> mipmappedImage_;
    rendering::SurfaceRef mipmappedSurface_;
};

template <typename Model>
bool matchesExactContent(const lightmorph::LayerContent &content) {
    return typeid(content) == typeid(Model);
}

template <typename Model, typename Rasterizer>
std::shared_ptr<ContentRasterizer> createBuiltInRasterizer(const std::shared_ptr<lightmorph::LayerContent> &content) {
    return std::make_shared<Rasterizer>(static_cast<Model &>(*content));
}

/// Built-in rows match exact Core types (`typeid`) so external C++ subclasses of built-in models
/// fall through to registered factories.
const ContentRasterizerFactory kBuiltInFactories[] = {
    {
        matchesContent<lightmorph::LayerOutputContent>,
        [](const std::shared_ptr<lightmorph::LayerContent> &) -> std::shared_ptr<ContentRasterizer> {
            return nullptr;
        },
        true,
    },
    {
        matchesExactContent<lightmorph::ImageContent>,
        createBuiltInRasterizer<lightmorph::ImageContent, ImageContent>,
        true,
    },
    {
        matchesExactContent<lightmorph::ShapeContent>,
        createBuiltInRasterizer<lightmorph::ShapeContent, ShapeContent>,
        true,
    },
    {
        matchesExactContent<lightmorph::EncodedContent>,
        createBuiltInRasterizer<lightmorph::EncodedContent, EncodedContent>,
        true,
    },
};

struct RegisteredFactories {
    std::mutex mutex;
    std::vector<ContentRasterizerFactory> factories;
};

RegisteredFactories &registeredFactories() {
    static RegisteredFactories registered;
    return registered;
}

} // namespace

std::shared_ptr<ContentRasterizer> rasterizerForContent(const std::shared_ptr<lightmorph::LayerContent> &content) {
    if (!content) {
        return nullptr;
    }
    for (const ContentRasterizerFactory &factory : kBuiltInFactories) {
        if (factory.matches(*content)) {
            return factory.create(content);
        }
    }
    std::vector<ContentRasterizerFactory> factories;
    {
        RegisteredFactories &registered = registeredFactories();
        std::lock_guard<std::mutex> lock(registered.mutex);
        factories = registered.factories;
    }
    const bool frozenOnly = requiresFrozenInput();
    for (const ContentRasterizerFactory &factory : factories) {
        if (factory.matches(*content) && (factory.frozenInput || !frozenOnly)) {
            return factory.create(content);
        }
    }
    // Core's own images, such as the one a transition interpolates between two.
    if (matchesContent<lightmorph::ImageContent>(*content)) {
        return createBuiltInRasterizer<lightmorph::ImageContent, ImageContent>(content);
    }
    return std::make_shared<UnsupportedContent>(*content);
}

void registerContentRasterizerFactory(ContentRasterizerFactory factory) {
    if (!factory.matches || !factory.create) {
        return;
    }
    checkFactoryRegistration(factory.frozenInput, "content rasterizer");
    RegisteredFactories &registered = registeredFactories();
    std::lock_guard<std::mutex> lock(registered.mutex);
    registered.factories.push_back(factory);
}

bool registeredContentRasterizerFactoriesAcceptFrozenInput() {
    RegisteredFactories &registered = registeredFactories();
    std::lock_guard<std::mutex> lock(registered.mutex);
    return std::all_of(
        registered.factories.begin(),
        registered.factories.end(),
        [](const ContentRasterizerFactory &factory) {
            return factory.frozenInput;
        }
    );
}

} // namespace lightmorph::vulkan
