//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#include "Rendering/SceneSnapshot.h"
#include "Scene/BackdropLayer.h"
#include "Scene/BlurFilter.h"
#include "Scene/ImageContent.h"
#include "Scene/LayerOutput.h"
#include "Scene/VideoFrame.h"
#include <cstdlib>
#include <functional>
#include <iostream>
#include <memory>
#include <string>

using namespace lightmorph;
using namespace lightmorph::rendering;

#include "Support/TestSupport.h"
using lightmorphtest::require;

namespace {

std::shared_ptr<Filter> blur() {
    auto filter = std::make_shared<BlurFilter>();
    filter->setRadius(4);
    return filter;
}

struct Picture final : ImageSource {
    explicit Picture(bool isVideo) : isVideo(isVideo) {}
    Size pixelSize() const override { return {200, 100}; }
    bool rasterize(size_t, size_t, Size, std::vector<uint8_t> &) const override { return false; }
    bool isOpaque() const override { return true; }
    const VideoFrame *videoFrame() const override { return isVideo ? &frame : nullptr; }
    VideoFrame frame;
    bool isVideo;
};

std::shared_ptr<Layer> makeLayer(Rect frame, bool isVideo = false);

/// A layer that shows what `source` does.
std::shared_ptr<Layer> makeCopy(const std::shared_ptr<Layer> &source, Rect frame) {
    auto layer = makeLayer(frame);
    layer->setContent(std::make_shared<LayerOutputContent>(std::make_shared<LayerOutput>(source)));
    return layer;
}

std::shared_ptr<Layer> makeLayer(Rect frame, bool isVideo) {
    auto layer = std::make_shared<Layer>();
    layer->setBounds({0, 0, frame.size.width, frame.size.height});
    layer->setPosition({frame.origin.x + frame.size.width / 2, frame.origin.y + frame.size.height / 2});
    layer->setContent(std::make_shared<ImageContent>(std::make_shared<Picture>(isVideo)));
    return layer;
}

std::shared_ptr<BackdropLayer> makeGlass(Rect frame) {
    auto glass = std::make_shared<BackdropLayer>();
    glass->setBounds({0, 0, frame.size.width, frame.size.height});
    glass->setPosition({frame.origin.x + frame.size.width / 2, frame.origin.y + frame.size.height / 2});
    glass->setFilters({blur()});
    return glass;
}

/// A video of 100 x 50 points at (20, 30) in a page, which a window of 200 x 200 shows at two pixels a point.
struct Scene {
    std::shared_ptr<Layer> root = makeLayer({0, 0, 200, 200});
    std::shared_ptr<Layer> page = makeLayer({0, 0, 200, 200});
    std::shared_ptr<Layer> video = makeLayer({20, 30, 100, 50}, true);

    Scene() {
        page->addSublayer(video);
        root->addSublayer(page);
    }

    std::optional<DirectVideo> direct() const {
        SceneSnapshot snapshot;
        snapshot.beginFrame();
        snapshot.prepareLayers(
            root,
            [](const auto &layer) { return ProjectionBounds{ProjectionBoundsKind::Finite, layer->bounds()}; },
            [](const auto &, const auto &) {},
            2
        );
        snapshot.updateComposition(0);
        snapshot.updateBackdrops(0, {0, 0, 400, 400}, 2, nullptr);
        const auto direct = snapshot.directVideo();
        snapshot.finishBackdropUpdate();
        return direct;
    }
};

void aVideoAloneIsDirect() {
    const auto direct = Scene().direct();
    require(direct && direct->picture == Rect{40, 60, 200, 100} && direct->seen == PixelBounds{40, 60, 200, 100}, "a video with nothing over it is direct");

    Scene without;
    without.video->setContent(std::make_shared<ImageContent>(std::make_shared<Picture>(false)));
    require(!without.direct(), "an image is not a video");
}

void whatIsBesideLeavesItDirect() {
    Scene scene;
    scene.page->addSublayer(makeLayer({120, 30, 40, 50}));
    require(scene.direct().has_value(), "a layer that ends where the video begins does not cover it");
    auto clear = makeLayer({0, 0, 200, 200});
    clear->setOpacity(0);
    scene.root->addSublayer(clear);
    require(scene.direct().has_value(), "a layer that is clear covers nothing");
    // As a group of glass, or a segmented control, has elsewhere in most windows.
    const auto other = makeLayer({0, 120, 40, 40});
    scene.page->addSublayer(other);
    scene.page->addSublayer(makeCopy(other, {100, 120, 40, 40}));
    require(scene.direct().has_value(), "a layer that shows another one leaves the video alone");
    // The shapes of a glass, which only its filters read.
    const auto field = makeLayer({100, 60, 40, 40});
    field->setCompositesInParent(false);
    scene.page->addSublayer(field);
    require(scene.direct().has_value(), "a layer that is not drawn by itself covers nothing");
    // A bar beside it, whose blur takes the edge of its own capture for what is past it.
    scene.page->addSublayer(makeGlass({140, 30, 40, 40}));
    require(scene.direct().has_value(), "glass that does not read the video leaves it alone");
}

void aClipShowsAPartOfIt() {
    Scene scene;
    scene.page->setClipToBounds(true);
    scene.video->setPosition({70, 5});
    const auto direct = scene.direct();
    require(direct && direct->picture == Rect{40, -40, 200, 100} && direct->seen == PixelBounds{40, 0, 200, 60}, "a page that scrolled shows the rest");
    // A picture that fills a view of another shape, whose sides past it are not on whole pixels.
    scene.page->setBounds({30, 0, 80, 200});
    scene.page->setPosition({70, 100});
    scene.video->setBounds({0, 0, 100.3, 50});
    const auto filling = scene.direct();
    require(filling && filling->seen == PixelBounds{60, 0, 160, 60}, "only the sides that are seen are on whole pixels");
}

void theNextPictureChangesOnlyTheContent() {
    Scene scene;
    SceneSnapshot snapshot;
    scene.root->addRenderingObserver(&snapshot, [&](Layer &changed, LayerChange change) { snapshot.noteChange(changed, change); });
    snapshot.beginIncrementalFrame();
    snapshot.prepareLayersIncrementally(
        scene.root,
        [](const auto &layer, NodeID) { return ProjectionBounds{ProjectionBoundsKind::Finite, layer->bounds()}; },
        [](const auto &, const auto &) {},
        2
    );
    snapshot.updateComposition(0);
    snapshot.releaseFrame();
    require(snapshot.changesOnlyContent(*scene.video), "nothing has changed");
    scene.video->setContent(std::make_shared<ImageContent>(std::make_shared<Picture>(true)));
    scene.page->requestUpdate();
    require(snapshot.changesOnlyContent(*scene.video), "a picture of the same size changes nothing else");
    require(!snapshot.changesOnlyContent(*scene.page), "the content is not of another layer");
    scene.page->setOpacity(0.9);
    require(!snapshot.changesOnlyContent(*scene.video), "another layer has changed");
    scene.root->removeRenderingObserver(&snapshot);
}

void whatChangesItIsDrawn() {
    const std::pair<const char *, std::function<void(Scene &)>> cases[] = {
        {"a layer over it", [](Scene &s) { s.page->addSublayer(makeLayer({100, 60, 40, 40})); }},
        {"a layer over its page", [](Scene &s) { s.root->addSublayer(makeLayer({0, 0, 30, 40})); }},
        {"a layer in it", [](Scene &s) { s.video->addSublayer(makeLayer({10, 10, 10, 10})); }},
        {"an opacity", [](Scene &s) { s.video->setOpacity(0.5); }},
        {"the opacity of its page", [](Scene &s) { s.page->setOpacity(0.5); }},
        {"a turn", [](Scene &s) { s.video->setTransform(Transform3D::rotation(0.1, 0, 0, 1)); }},
        {"round corners", [](Scene &s) { s.video->setClipToBounds(true); s.video->setCornerRadius(8); }},
        {"half a pixel", [](Scene &s) { s.video->setPosition({70.25, 55}); }},
        {"a filter", [](Scene &s) { s.video->setFilters({blur()}); }},
        {"a layer that shows it", [](Scene &s) { s.page->addSublayer(makeCopy(s.video, {0, 120, 100, 50})); }},
        {"a layer that shows its page", [](Scene &s) { s.root->addSublayer(makeCopy(s.page, {0, 120, 50, 50})); }},
        {"a copy of another over it", [](Scene &s) {
             const auto other = makeLayer({0, 120, 40, 40});
             s.page->addSublayer(other);
             s.page->addSublayer(makeCopy(other, {40, 40, 40, 40}));
         }},
        {"glass over it", [](Scene &s) { s.page->addSublayer(makeGlass({100, 60, 40, 40})); }},
        {"glass that reads it from beside it", [](Scene &s) {
             const auto glass = makeGlass({140, 30, 40, 40});
             glass->setMarginWidth(21);
             s.page->addSublayer(glass);
         }},
    };
    for (const auto &[name, change] : cases) {
        Scene scene;
        change(scene);
        require(!scene.direct(), (std::string("drawn: ") + name).c_str());
    }
}

} // namespace

int main() {
    try {
        aVideoAloneIsDirect();
        whatIsBesideLeavesItDirect();
        aClipShowsAPartOfIt();
        theNextPictureChangesOnlyTheContent();
        whatChangesItIsDrawn();
        std::cout << "Direct video tests passed\n";
        return EXIT_SUCCESS;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
