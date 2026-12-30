//
//  Created by niihuel on 2026/12/26.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

// A frame that redraws only its damage shows what a whole redraw of the same tree shows. Random scenes change a
// few properties per frame; one renderer keeps its frame, and another redraws everything.
//     VulkanDamageTests [first seed] [scenes] [step between seeds]
// `LIGHTMORPH_DAMAGE_TRACE=1` prints the fewest steps that still fail, for each failing seed.

#include "Path/Path.h"
#include "Rendering/SceneSnapshot.h"
#include "Scene/BackdropLayer.h"
#include "Scene/BlurFilter.h"
#include "Scene/ColorMatrixFilter.h"
#include "Scene/DisplacementMapFilter.h"
#include "Scene/GlassBackgroundFilter.h"
#include "Scene/GradientLayer.h"
#include "Scene/ImageContent.h"
#include "Scene/PortalLayer.h"
#include "Scene/SDFEffect.h"
#include "Scene/SDFElementLayer.h"
#include "Scene/SDFLayer.h"
#include "Scene/ShapeLayer.h"
#include "Scene/VariableBlurFilter.h"
#include "Support/VulkanTestSupport.h"
#include "Vulkan/LayerRenderer.h"
#include "Vulkan/RenderOutput.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <random>
#include <string>
#include <utility>
#include <vector>

using namespace lightmorph;
using lightmorphtest::ReadbackContents;
using lightmorphtest::sharedDevicePtr;

namespace {

constexpr uint32_t kSize = 160;
/// The scenes from this seed on have photos.
constexpr unsigned firstWithPhotos = 100000;
/// And from this one on, photos that melt: opaque ones under a blur that is drawn where they show.
constexpr unsigned firstWithMelting = 2000000;

bool traces = false;
/// Whether the display turns the window.
bool turned = false;
/// Whether the window has several images, and each frame redraws what its own lacks.
bool severalImages = false;
/// Whether some layers are drawn smaller, through mip levels.
bool minified = false;
/// Whether some layers show a photo, drawn from a raster of about the size it shows at.
bool photos = false;
/// Whether half of the layers added are photos that melt, and the frames that drew such a blur in place.
bool melting = false;
size_t inPlace = 0;
/// How far past its window the scene ends: a part of a pixel while the window changes size, or what is left of
/// dividing the window's pixels by an odd scale.
double overflow = 0;
/// Whether gradients draw their dither.
bool dithered = true;

/// A photo whose pixels all differ from the ones beside them.
class Photo final : public ImageSource {
public:
    explicit Photo(Size size) : size_(size) {}
    Size pixelSize() const override { return size_; }
    bool isOpaque() const override { return melting; }
    bool drawsHalved() const override { return true; }
    bool rasterize(size_t width, size_t height, Size, std::vector<uint8_t> &pixels) const override {
        pixels.resize(width * height * 4);
        for (size_t index = 0; index < pixels.size(); ++index) {
            pixels[index] = index % 4 == 3 ? 255 : uint8_t((index / 4 % width * 37 + index / 4 / width * 59) % 256);
        }
        return true;
    }

private:
    Size size_;
};

/// One step of a scene. Each has a seed of its own, so that a failure stays while others are left out.
struct Step {
    enum class Kind { Add, Change, List, Scroll, Field, Mapped, Frame } kind;
    unsigned seed;
};

/// The output of a window that its display turns: the renderer keeps the frame and this one turns it, here by
/// nothing, so that the pixels compare.
class TurnedOutput final : public vulkan::RenderOutput {
public:
    explicit TurnedOutput(std::shared_ptr<vulkan::OffscreenOutput> physical) : physical_(std::move(physical)) {}

    VkExtent2D pixelSize() const override { return physical_->pixelSize(); }
    VkFormat format() const override { return physical_->format(); }
    std::shared_ptr<vulkan::Image> acquireDrawable() override { return physical_->acquireDrawable(); }
    bool present() override { return physical_->present(); }
    bool needsPreRotation() const override { return true; }
    bool encodePreRotation(
        VkCommandBuffer commands, vulkan::DescriptorArena &, vulkan::Image &logical, vulkan::Image &physical
    ) override {
        vulkan::FrameEncoder::transitionImageLevels(commands, *logical.root(), 0, 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT, true);
        vulkan::FrameEncoder::transitionImageLevels(commands, *physical.root(), 0, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, false);
        VkImageCopy region{};
        region.srcSubresource = region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.extent = {physical.width(), physical.height(), 1};
        vkCmdCopyImage(commands, logical.image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, physical.image(),
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        return true;
    }

private:
    std::shared_ptr<vulkan::OffscreenOutput> physical_;
};

/// The output of a window with three images, each of which keeps what it showed three frames ago.
class SeveralImages final : public vulkan::RenderOutput {
public:
    SeveralImages() {
        for (auto &image : images_) {
            image = std::make_shared<vulkan::OffscreenOutput>(*sharedDevicePtr(), kSize, kSize);
        }
        lacks_.fill(rendering::DamageRegion({0, 0, kSize, kSize}));
    }

    VkExtent2D pixelSize() const override { return images_[0]->pixelSize(); }
    VkFormat format() const override { return images_[0]->format(); }
    std::shared_ptr<vulkan::Image> acquireDrawable() override { return images_[next_]->image(); }
    rendering::DamageRegion staleRegion(const rendering::DamageRegion &changed) override {
        for (auto &lacks : lacks_) {
            lacks.add(changed);
        }
        return std::exchange(lacks_[next_], {});
    }
    const rendering::DamageRegion *acquiredLacks() const override { return &lacks_[next_]; }
    bool present() override {
        shown_ = std::exchange(next_, (next_ + 1) % images_.size());
        return true;
    }
    const std::shared_ptr<vulkan::Image> &shown() const { return images_[shown_]->image(); }

private:
    std::array<std::shared_ptr<vulkan::OffscreenOutput>, 3> images_;
    std::array<rendering::DamageRegion, 3> lacks_;
    size_t next_ = 0;
    size_t shown_ = 0;
};

struct Renderer {
    std::shared_ptr<vulkan::OffscreenOutput> output;
    std::shared_ptr<SeveralImages> images;
    vulkan::LayerRenderer renderer{sharedDevicePtr()};

    explicit Renderer(const std::shared_ptr<Layer> &root, bool turned = false, bool severalImages = false)
        : output(std::make_shared<vulkan::OffscreenOutput>(*sharedDevicePtr(), kSize, kSize)) {
        renderer.setLayer(root);
        if (turned) {
            renderer.setOutput(std::make_shared<TurnedOutput>(output));
        } else if (severalImages) {
            images = std::make_shared<SeveralImages>();
            renderer.setOutput(images);
            renderer.setRedrawsDrawable(true);
            renderer.setDrawsTargetInOnePass(true);
        } else {
            renderer.setOutput(output);
        }
    }

    ReadbackContents render(double time) {
        renderer.setUpdateTime(time);
        renderer.renderIfNeeded();
        auto contents = lightmorphtest::readImageLevel(*sharedDevicePtr(), images ? *images->shown() : *output->image());
        lightmorphtest::require(contents.has_value(), "the output could not be read back");
        return std::move(*contents);
    }
};

class Scene {
public:
    Scene() {
        root = std::make_shared<Layer>();
        const double size = kSize + overflow;
        root->setFrame(Rect(0, 0, size, size));
        root->setBackgroundColor({1, 1, 1, 1});
    }

    void apply(const Step &step) {
        random_.seed(step.seed);
        if (step.kind == Step::Kind::Add && melting && integer(0, 1)) {
            addMelting();
        } else if (step.kind == Step::Kind::Add) {
            add();
        } else if (step.kind == Step::Kind::List) {
            addList();
        } else if (step.kind == Step::Kind::Scroll) {
            scroll();
        } else if (step.kind == Step::Kind::Field) {
            addField();
        } else if (step.kind == Step::Kind::Mapped) {
            addMapped();
        } else if (!layers_.empty()) {
            change();
        }
    }

    std::shared_ptr<Layer> root;

private:
    void change() {
        const auto &layer = layers_[static_cast<size_t>(integer(0, static_cast<int>(layers_.size()) - 1))];
        const int kind = integer(0, 11);
        if (traces) {
            std::printf("  layer %llu change %d\n", static_cast<unsigned long long>(layer->renderID()), kind);
        }
        switch (kind) {
            case 0:
            case 1:
            case 2: {
                const Point position = layer->position();
                layer->setPosition(Point(position.x + integer(-20, 20), position.y + integer(-20, 20)));
                break;
            }
            case 3:
                layer->setOpacity(integer(0, 4) * 0.25);
                break;
            case 4:
                layer->setBackgroundColor(color());
                break;
            case 5:
                layer->setCornerRadius(integer(0, 16));
                break;
            case 6:
                layer->setClipToBounds(!layer->clipToBounds());
                break;
            case 7:
                layer->setShadowOpacity(layer->shadowOpacity() > 0 ? 0 : 0.5f);
                layer->setShadowRadius(integer(0, 6));
                break;
            case 8:
                layer->setTransform(transform());
                break;
            case 9:
                layer->setBounds(Rect(0, 0, integer(8, 80), integer(8, 80)));
                break;
            case 10:
                add();
                break;
            default:
                if (layer->superlayer()) {
                    layer->removeFromSuperlayer();
                } else {
                    root->addSublayer(layer);
                }
                break;
        }
    }

    /// A layer that clips rows, below and above other layers, for `scroll`.
    void addList() {
        list_ = std::make_shared<Layer>();
        list_->setFrame(Rect(integer(0, 20), integer(0, 20), integer(80, 150), integer(80, 150)));
        list_->setClipToBounds(true);
        if (integer(0, 2)) {
            list_->setBackgroundColor(color());
        }
        if (integer(0, 3) == 0) {
            list_->setCornerRadius(integer(2, 16));
        }
        rowsMove_ = integer(0, 1);
        rows_ = rowsMove_ ? std::make_shared<Layer>() : list_;
        if (rowsMove_) {
            rows_->setFrame(Rect(0, 0, 150, 400));
            list_->addSublayer(rows_);
        }
        backing_ = integer(0, 1) ? std::make_shared<Layer>() : nullptr;
        if (backing_) {
            backing_->setBackgroundColor(color());
            backing_->setFrame(Rect(0, 0, integer(60, 150), integer(100, 300)));
            rows_->addSublayer(backing_);
        }
        for (int row = 0; row < 12; ++row) {
            addRow(row * 30);
        }
        root->addSublayer(list_);
        if (traces) {
            std::printf("  list %llu, %s\n", static_cast<unsigned long long>(list_->renderID()), rowsMove_ ? "whose content moves" : "whose bounds move");
        }
    }

    /// A field of several elements, some of them taken through a portal from a layer above or below it; at times masked.
    void addField() {
        const Rect place(integer(0, 60), integer(0, 60), integer(50, 90), integer(50, 90));
        const auto addElement = [&](Layer &parent) {
            auto element = std::make_shared<SDFElementLayer>();
            element->setFrame(Rect(integer(0, 40), integer(0, 40), integer(12, 40), integer(12, 40)));
            element->setCornerRadius(integer(0, 8));
            parent.addSublayer(element);
            layers_.push_back(element);
        };
        auto field = std::make_shared<SDFLayer>();
        field->setFrame(place);
        field->setSmoothness(integer(0, 10));
        const bool isGlass = integer(0, 1);
        if (isGlass) {
            field->setEffect(SDFOutputEffect{});
            field->setCompositesInParent(false);
        } else {
            field->setEffect(SDFKeyFillHighlightEffect{});
        }
        addElement(*field);
        auto shapes = std::make_shared<Layer>();
        shapes->setFrame(Rect(integer(0, 60), integer(0, 60), 60, 60));
        for (int count = integer(1, 2); count > 0; --count) {
            addElement(*shapes);
        }
        auto portal = std::make_shared<PortalLayer>();
        portal->setSourceLayer(shapes);
        portal->setFrame(Rect(integer(0, 30), integer(0, 30), 60, 60));
        field->addSublayer(portal);
        const bool shapesFirst = integer(0, 2) == 0;
        if (shapesFirst) {
            root->addSublayer(shapes);
        }
        root->addSublayer(field);
        if (isGlass) {
            auto glass = std::make_shared<GlassBackgroundFilter>();
            glass->setShape(field);
            auto backdrop = std::make_shared<BackdropLayer>();
            backdrop->setFrame(place);
            backdrop->setFilters({glass});
            root->addSublayer(backdrop);
        }
        if (!shapesFirst) {
            root->addSublayer(shapes);
        }
        layers_.insert(layers_.end(), {field, portal, shapes});
        if (integer(0, 2) == 0) {
            auto mask = std::make_shared<Layer>();
            mask->setFrame(Rect(integer(0, 30), integer(0, 30), integer(20, 60), integer(20, 60)));
            mask->setBackgroundColor(Color(0, 0, 0, 0.8f));
            mask->setCornerRadius(integer(0, 12));
            field->setMask(mask);
            field->setInvertsMask(integer(0, 2) == 0);
            layers_.push_back(mask);
        }
        trace(5, *field);
        trace(2, *portal);
        trace(9, *shapes);
    }

    /// An opaque photo that blurs towards one of its sides, and may end past the window.
    void addMelting() {
        auto stage = std::make_shared<Layer>();
        stage->setFrame(Rect(integer(-80, 80), integer(-80, 80), integer(30, 260), integer(30, 260)));
        stage->setClipToBounds(true);
        const Rect all(0, 0, stage->bounds().size.width, stage->bounds().size.height);
        auto photo = std::make_shared<Layer>();
        photo->setFrame(all);
        photo->setContent(std::make_shared<ImageContent>(std::make_shared<Photo>(Size{integer(20, 300) * 1.0, integer(20, 300) * 1.0})));
        stage->addSublayer(photo);
        auto map = std::make_shared<GradientLayer>();
        map->setFrame(all);
        map->setColors({{0, 0, 0, 0}, {0, 0, 0, 1}});
        map->setEndPoint({integer(0, 1) * 1.0, 1});
        map->setNoiseScale(0);
        map->setCompositesInParent(false);
        stage->addSublayer(map);
        auto melt = std::make_shared<VariableBlurFilter>();
        melt->setRadius(integer(1, 9));
        melt->setMask(map);
        melt->setNormalizesEdges(true);
        stage->setFilters({melt});
        (rows_ && integer(0, 1) ? rows_ : root)->addSublayer(stage);
        layers_.insert(layers_.end(), {stage, map});
        trace(10, *stage);
    }

    /// A layer or a backdrop bent or blurred by a map, often larger than the window, that lies in it, before it or
    /// after it. The map may be bent by another, or belong to a second layer as well.
    void addMapped() {
        const auto large = [&] {
            return Rect(integer(-300, 60), integer(-300, 60), integer(40, 500), integer(40, 500));
        };
        const auto addMap = [&](Layer &parent) {
            auto map = std::make_shared<GradientLayer>();
            map->setFrame(large());
            if (integer(0, 2) == 0) {
                // More than the raster cache holds with room for others, and so cut to what shows.
                map->setBounds(Rect(0, 0, 2200, 2200));
            }
            map->setColors({color(), color(), color()});
            map->setEndPoint({integer(0, 1) * 1.0, 1});
            // Some are drawn as a strip, where only blurs read them.
            const bool strip = static_cast<int>(map->bounds().size.width) % 4 == 0;
            if (strip) {
                map->setStartPoint({map->endPoint().x, 0});
            }
            map->setNoiseScale(dithered ? 1.0f : 0.0f);
            map->setCompositesInParent(integer(0, 3) == 0);
            auto spot = std::make_shared<Layer>();
            spot->setFrame(frame());
            spot->setBackgroundColor(color());
            if (!strip) {
                map->addSublayer(spot);
            }
            parent.addSublayer(map);
            layers_.insert(layers_.end(), {map, spot});
            trace(7, *map);
            return map;
        };
        const auto filterBy = [&](const std::shared_ptr<Layer> &map) -> std::shared_ptr<Filter> {
            if (integer(0, 1)) {
                auto bend = std::make_shared<DisplacementMapFilter>();
                bend->setMap(map);
                bend->setAmount(integer(-20, 20));
                return bend;
            }
            auto melt = std::make_shared<VariableBlurFilter>();
            melt->setRadius(integer(1, 5));
            melt->setMask(map);
            melt->setNormalizesEdges(integer(0, 1));
            return melt;
        };
        const int place = integer(0, 2);
        std::shared_ptr<Layer> map = place == 1 ? addMap(*root) : nullptr;
        if (map && integer(0, 2) == 0) {
            const auto bent = addMap(*root);
            bent->setFilters({filterBy(map)});
            map = bent;
        }
        std::vector<std::shared_ptr<Layer>> readers;
        for (int count = place == 1 && integer(0, 2) == 0 ? 2 : 1; count > 0; --count) {
            auto reader = integer(0, 3) ? std::make_shared<Layer>() : std::make_shared<BackdropLayer>();
            reader->setFrame(large());
            if (!reader->capturesBackdrop()) {
                reader->setBackgroundColor(color());
                auto spot = std::make_shared<Layer>();
                spot->setFrame(frame());
                spot->setBackgroundColor(color());
                reader->addSublayer(spot);
                layers_.push_back(spot);
            }
            reader->setClipToBounds(integer(0, 1));
            root->addSublayer(reader);
            readers.push_back(reader);
            layers_.push_back(reader);
            trace(8, *reader);
        }
        if (!map) {
            map = addMap(place == 0 ? *readers.front() : *root);
        }
        for (const auto &reader : readers) {
            std::vector<std::shared_ptr<Filter>> filters{filterBy(map)};
            if (integer(0, 2) == 0) {
                auto blur = std::make_shared<BlurFilter>();
                blur->setRadius(integer(1, 4));
                filters.insert(filters.begin() + integer(0, 1), blur);
            }
            reader->setFilters(filters);
        }
    }

    void addRow(int y) {
        auto row = std::make_shared<Layer>();
        row->setFrame(Rect(4, y, integer(40, 140), 26));
        if (integer(0, 1)) {
            row->setBackgroundColor(color());
        }
        auto dot = std::make_shared<ShapeLayer>();
        dot->setPath(Path::ellipse(Rect(0, 0, 20, 20)).data());
        dot->setFillColor(color());
        dot->setFrame(Rect(integer(0, 100), 3, 20, 20));
        row->addSublayer(dot);
        rows_->addSublayer(row);
        layers_.push_back(row);
        layers_.push_back(dot);
    }

    void scroll() {
        if (!list_) {
            return;
        }
        const double dx = integer(0, 3) ? 0 : integer(-10, 10);
        const double dy = integer(-24, 24) + (integer(0, 5) ? 0 : 0.5);
        if (traces) {
            std::printf("  scroll by %g %g\n", dx, dy);
        }
        if (rowsMove_) {
            rows_->setPosition(Point(rows_->position().x + dx, rows_->position().y + dy));
        } else {
            const Rect bounds = list_->bounds();
            list_->setBounds(Rect(bounds.origin.x - dx, bounds.origin.y - dy, bounds.size.width, bounds.size.height));
        }
        if (backing_ && integer(0, 1)) {
            backing_->setFrame(Rect(0, integer(0, 40), integer(60, 150), integer(100, 300)));
        }
        // Rows come and go as they do in a list that keeps only those it shows.
        if (integer(0, 2) == 0) {
            const auto rows = rows_->sublayers();
            const auto row = rows.empty() ? nullptr : rows[static_cast<size_t>(integer(0, static_cast<int>(rows.size()) - 1))];
            if (row && row != backing_) {
                row->removeFromSuperlayer();
                if (integer(0, 1)) {
                    // One that left shows another row.
                    row->setPosition(Point(row->position().x, integer(0, 12) * 30 + 13));
                    rows_->addSublayer(row);
                }
            }
            addRow(integer(0, 12) * 30);
        }
    }

    int integer(int low, int high) { return std::uniform_int_distribution<int>(low, high)(random_); }

    float channel(int low) { return static_cast<float>(integer(low, 4)) * 0.25f; }

    Color color() {
        const float red = channel(0);
        const float green = channel(0);
        const float blue = channel(0);
        return {red, green, blue, channel(1)};
    }

    Transform3D transform() {
        const int kind = integer(0, 3);
        const double size = (kind & 2) ? integer(2, 8) * 0.25 : 1;
        const auto turned = (kind & 1) ? Transform3D::rotation(integer(1, 8) * 0.2, 0, 0, 1) : Transform3D{};
        return turned.scaled(size, size);
    }

    Rect frame() { return Rect(integer(-10, 130), integer(-10, 130), integer(8, 90), integer(8, 90)); }

    void add() {
        std::shared_ptr<Layer> layer;
        const int kind = integer(0, 9);
        switch (kind) {
            case 0: {
                auto shape = std::make_shared<ShapeLayer>();
                shape->setPath(Path::ellipse(Rect(0, 0, integer(8, 60), integer(8, 60))).data());
                shape->setFillColor(color());
                layer = shape;
                break;
            }
            case 1: {
                auto backdrop = std::make_shared<BackdropLayer>();
                auto blur = std::make_shared<BlurFilter>();
                blur->setRadius(integer(1, 8));
                backdrop->setFilters({blur});
                layer = backdrop;
                break;
            }
            case 2: {
                auto portal = std::make_shared<PortalLayer>();
                if (!layers_.empty()) {
                    portal->setSourceLayer(layers_[static_cast<size_t>(integer(0, static_cast<int>(layers_.size()) - 1))]);
                }
                root->addSublayer(portal);
                portal->setFrame(frame());
                layers_.push_back(portal);
                if (traces && portal->sourceLayer()) {
                    std::printf("  portal of %llu\n", static_cast<unsigned long long>(portal->sourceLayer()->renderID()));
                }
                trace(kind, *portal);
                return;
            }
            case 3: {
                layer = std::make_shared<Layer>();
                auto matrix = std::make_shared<ColorMatrixFilter>();
                ColorMatrix values;
                values.m11 = 0;
                values.m13 = 1;
                values.m31 = 1;
                values.m33 = 0;
                matrix->setColorMatrix(values);
                layer->setFilters({matrix});
                break;
            }
            case 4: {
                layer = std::make_shared<Layer>();
                auto blur = std::make_shared<BlurFilter>();
                blur->setRadius(integer(1, 6));
                layer->setFilters({blur});
                break;
            }
            case 5: {
                const Rect place = frame();
                auto field = std::make_shared<SDFLayer>();
                field->setFrame(place);
                field->setEffect(SDFOutputEffect{});
                field->setCompositesInParent(false);
                auto element = std::make_shared<SDFElementLayer>();
                element->setFrame(Rect(0, 0, place.size.width, place.size.height));
                element->setCornerRadius(6);
                field->addSublayer(element);
                root->addSublayer(field);
                auto glass = std::make_shared<GlassBackgroundFilter>();
                glass->setShape(field);
                auto backdrop = std::make_shared<BackdropLayer>();
                backdrop->setFrame(place);
                backdrop->setFilters({glass});
                root->addSublayer(backdrop);
                layers_.push_back(field);
                layers_.push_back(backdrop);
                trace(kind, *field);
                trace(kind, *backdrop);
                return;
            }
            default:
                layer = std::make_shared<Layer>();
                if (photos) {
                    const Size size(integer(30, 400), integer(30, 400));
                    layer->setContent(std::make_shared<ImageContent>(std::make_shared<Photo>(size)));
                }
                break;
        }
        layer->setFrame(frame());
        if (kind != 1) {
            layer->setBackgroundColor(color());
        }
        if (integer(0, 3) == 0) {
            layer->setOpacity(0.5);
        }
        if (integer(0, 3) == 0) {
            layer->setCornerRadius(integer(2, 16));
            layer->setClipToBounds(true);
        }
        // A plain layer holds others, so that groups, clips and filters have something in them.
        Layer *parent = root.get();
        if (!layers_.empty() && integer(0, 1)) {
            Layer *candidate = layers_[static_cast<size_t>(integer(0, static_cast<int>(layers_.size()) - 1))].get();
            if (!dynamic_cast<SDFLayer *>(candidate) && !dynamic_cast<PortalLayer *>(candidate) &&
                !dynamic_cast<BackdropLayer *>(candidate)) {
                parent = candidate;
            }
        }
        if (minified && integer(0, 1)) {
            layer->setMinificationFilter(ContentFilter::Trilinear);
            layer->setTransform(Transform3D::rotation(integer(0, 8) * 0.2, 0, 0, 1).scaled(integer(2, 7) * 0.125, integer(2, 7) * 0.125));
        }
        parent->addSublayer(layer);
        layers_.push_back(layer);
        trace(kind, *layer);
    }

    static void trace(int kind, const Layer &layer) {
        if (traces) {
            const Rect bounds = layer.bounds();
            std::printf("  add %llu of kind %d in %llu: center %g %g, size %g %g, opacity %g, radius %g, clips %d\n",
                static_cast<unsigned long long>(layer.renderID()), kind,
                static_cast<unsigned long long>(layer.superlayer()->renderID()), layer.position().x, layer.position().y,
                bounds.size.width, bounds.size.height, layer.opacity(), layer.cornerRadius(), layer.clipToBounds());
        }
    }

    std::mt19937 random_;
    std::vector<std::shared_ptr<Layer>> layers_;
    std::shared_ptr<Layer> list_;
    std::shared_ptr<Layer> rows_;
    std::shared_ptr<Layer> backing_;
    bool rowsMove_ = false;
};

struct Difference {
    uint32_t x = 0;
    uint32_t y = 0;
    int largest = 0;
    size_t texels = 0;
};

Difference difference(const ReadbackContents &a, const ReadbackContents &b) {
    Difference result;
    for (uint32_t y = 0; y < a.height; ++y) {
        for (uint32_t x = 0; x < a.width; ++x) {
            const auto first = a.rgba(x, y);
            const auto second = b.rgba(x, y);
            int largest = 0;
            for (size_t channel = 0; channel < 4; ++channel) {
                largest = std::max(largest, std::abs(int(first[channel]) - int(second[channel])));
            }
            result.texels += largest > 0 ? 1 : 0;
            if (largest > result.largest) {
                result = {x, y, largest, result.texels};
            }
        }
    }
    return result;
}

std::vector<Step> stepsForSeed(unsigned seed) {
    std::mt19937 random(seed);
    std::vector<Step> steps(4 + random() % 9, Step{Step::Kind::Add, 0});
    // Every other scene holds a list that scrolls, among fewer layers.
    const bool scrolls = seed % 2;
    if (scrolls) {
        steps.resize(1 + random() % 5, Step{Step::Kind::Add, 0});
        steps.insert(steps.begin() + static_cast<ptrdiff_t>(random() % steps.size()), {Step::Kind::List, 0});
    }
    // And one in eight a field whose elements come from elsewhere, and little more, so that its elements change.
    if (seed % 8 == 6) {
        steps.assign(1 + random() % 3, Step{Step::Kind::Add, 0});
        steps.insert(steps.begin() + static_cast<ptrdiff_t>(random() % (steps.size() + 1)), {Step::Kind::Field, 0});
    }
    // And another a layer that filters read, with some of its own.
    if (seed % 8 == 4) {
        steps.assign(random() % 3, Step{Step::Kind::Add, 0});
        steps.insert(steps.begin() + static_cast<ptrdiff_t>(random() % (steps.size() + 1)), {Step::Kind::Mapped, 0});
    }
    for (int frame = 0; frame < 9; ++frame) {
        steps.push_back({Step::Kind::Frame, 0});
        if (scrolls) {
            steps.push_back({Step::Kind::Scroll, 0});
        }
        if (!scrolls || frame % 3 == 0) {
            steps.push_back({Step::Kind::Change, 0});
        }
        if (!scrolls && frame % 2) {
            steps.push_back({Step::Kind::Change, 0});
        }
    }
    steps.push_back({Step::Kind::Frame, 0});
    for (Step &step : steps) {
        step.seed = static_cast<unsigned>(random());
    }
    return steps;
}

/// The first frame that shows something else than a whole redraw; nothing when all agree.
std::optional<std::string> firstDifference(const std::vector<Step> &steps, size_t &partial, size_t &moving) {
    // Rounding may differ where a blur or a glass resolves its fragments at another origin, and where a rounded
    // container clips each sublayer or, once one more reaches its corners, all of them together: the edge is then
    // rounded to 8 bits in one blend or in two (226.5 comes out as 225 or 227), and only what changed is drawn again.
    constexpr int tolerance = 2;
    Scene scene;
    Renderer kept(scene.root, turned, severalImages);
    Renderer whole(scene.root);
    int frame = 0;
    for (const Step &step : steps) {
        if (step.kind != Step::Kind::Frame) {
            scene.apply(step);
            continue;
        }
        const double time = 1 + frame * 0.1;
        const auto actual = kept.render(time);
        const auto drawn = kept.renderer.frameMetrics().damageDrawnPixels;
        const auto shifted = kept.renderer.frameMetrics().movedPixels;
        inPlace += melting && kept.renderer.frameMetrics().filterNodesInDestination ? 1 : 0;
        partial += drawn < uint64_t{kSize} * kSize ? 1 : 0;
        moving += shifted ? 1 : 0;
        whole.renderer.setNeedsRedraw();
        const auto expected = whole.render(time);
        const Difference found = difference(actual, expected);
        if (traces) {
            std::printf("  frame %d, %llu pixels drawn and %llu moved\n", frame, static_cast<unsigned long long>(drawn),
                static_cast<unsigned long long>(shifted));
        }
        if (found.largest > tolerance && traces) {
            for (uint32_t y = 0; y < kSize; ++y) {
                uint32_t begin = kSize, end = 0;
                for (uint32_t x = 0; x < kSize; ++x) {
                    if (actual.rgba(x, y) != expected.rgba(x, y)) {
                        begin = std::min(begin, x);
                        end = x;
                    }
                }
                if (begin < kSize) {
                    std::printf("  row %u differs in %u...%u\n", y, begin, end);
                }
            }
        }
        if (found.largest > tolerance) {
            const auto a = actual.rgba(found.x, found.y);
            const auto b = expected.rgba(found.x, found.y);
            const auto c = Renderer(scene.root).render(time).rgba(found.x, found.y);
            char text[240];
            std::snprintf(text, sizeof text,
                "frame %d: %zu texels differ; (%u, %u) is %d %d %d %d, a whole redraw gives %d %d %d %d and a new renderer "
                "%d %d %d %d",
                frame, found.texels, found.x, found.y, a[0], a[1], a[2], a[3], b[0], b[1], b[2], b[3], c[0], c[1], c[2], c[3]);
            return text;
        }
        ++frame;
    }
    return std::nullopt;
}

/// Leaves out every step the difference does not need.
std::vector<Step> reduced(std::vector<Step> steps) {
    size_t ignored = 0;
    for (bool changed = true; changed;) {
        changed = false;
        for (size_t index = steps.size(); index-- > 0;) {
            auto fewer = steps;
            fewer.erase(fewer.begin() + static_cast<ptrdiff_t>(index));
            if (firstDifference(fewer, ignored, ignored)) {
                steps = std::move(fewer);
                changed = true;
            }
        }
    }
    return steps;
}

} // namespace

int main(int argc, char **argv) {
    const unsigned first = argc > 1 ? static_cast<unsigned>(std::strtoul(argv[1], nullptr, 10)) : 0;
    const unsigned scenes = argc > 2 ? static_cast<unsigned>(std::strtoul(argv[2], nullptr, 10)) : 100;
    const unsigned step = argc > 3 ? static_cast<unsigned>(std::strtoul(argv[3], nullptr, 10)) : 1;
    // Random scenes ask for what is not built, on purpose; that is not what this test is about.
    lightmorph::ScopedDiagnosticSink quiet([](const lightmorph::Diagnostic &) {});
    unsigned failures = 0;
    size_t partial = 0;
    size_t moving = 0;
    size_t undithered = 0;
    const uint64_t issues = sharedDevicePtr()->validationIssueCount();
    std::vector<unsigned> seeds;
    for (unsigned scene = 0; scene < scenes; ++scene) {
        seeds.push_back(first + scene * step);
    }
    if (argc == 1) {
        // Seeds that failed once.
        seeds.insert(seeds.end(), {704, 1028, 1050, 1122, 1452, 2260, 3738, 5236, 11092, 40108, 40538, 60226, 70228});
        for (unsigned scene = 0; scene < 30; ++scene) {
            seeds.push_back(firstWithPhotos + scene);
            seeds.push_back(firstWithMelting + scene);
        }
    }
    for (const unsigned seed : seeds) {
        const auto steps = stepsForSeed(seed);
        turned = seed % 3 == 0;
        overflow = seed % 10 == 3 ? 0.25 : seed % 10 == 9 ? 1e-9 : 0;
        // shortcut: drawn in one pass, a blur at the edge reads the row past the window; until it is resized, a frame or two.
        severalImages = seed % 3 == 1 && overflow < 0.25;
        minified = seed % 4 == 2;
        photos = seed >= firstWithPhotos;
        melting = seed >= firstWithMelting;
        dithered = true;
        const size_t movedBefore = moving;
        auto found = firstDifference(steps, partial, moving);
        if (found && moving > movedBefore) {
            // Moved pixels keep the dither they were drawn with, which a whole redraw lays elsewhere: only such a
            // scene is compared again, without the dither in either picture and with the same tolerance.
            dithered = false;
            ++undithered;
            found = firstDifference(steps, partial, moving);
        }
        if (!found) {
            continue;
        }
        ++failures;
        std::fprintf(stderr, "seed %u %s\n", seed, found->c_str());
        if (std::getenv("LIGHTMORPH_DAMAGE_TRACE")) {
            const auto fewer = reduced(steps);
            traces = true;
            size_t ignored = 0;
            std::printf("%s\n", firstDifference(fewer, ignored, ignored)->c_str());
            traces = false;
        }
    }
    failures += static_cast<unsigned>(rendering::sceneVerificationFailures());
    std::printf("%zu scenes, %zu partial frames, %zu that moved pixels, %zu scenes compared without dither, "
                "%zu frames with a blur drawn in place, %u failures\n",
        seeds.size(), partial, moving, undithered, inPlace, failures);
    if (sharedDevicePtr()->validationIssueCount() != issues) {
        std::fprintf(stderr, "Vulkan validation reported a warning or error\n");
        return 1;
    }
    return failures || partial == 0 || (scenes > 1 && moving == 0) ? 1 : 0;
}
