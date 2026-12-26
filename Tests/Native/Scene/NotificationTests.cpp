//
//  Created by ktiays on 2026/9/22.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Rendering/LayerRenderer.h"
#include "Scene/ChangeObservers.h"
#include "Scene/Layer.h"
#include "Scene/LayerContent.h"
#include "Scene/PortalLayer.h"
#include "Support/TestSupport.h"
#include <cstdlib>
#include <memory>
#include <vector>

namespace {
class CountingRenderer : public lightmorph::LayerRenderer {
public:
    unsigned frames = 0;
    std::function<void()> duringFrame;
    std::vector<std::pair<lightmorph::Layer *, lightmorph::LayerChange>> received;
protected:
    void rootLayerDidChange() override {}
    void layerDidChange(lightmorph::Layer &layer, lightmorph::LayerChange change) override { received.push_back({&layer, change}); }
    bool renderFrame() override {
        ++frames;
        if (duringFrame) {
            duringFrame();
        }
        return true;
    }
};

void coalescedCallbacks() {
    CountingRenderer renderer;
    unsigned callbacks = 0;
    renderer.setRedrawHandler([&] { ++callbacks; });
    auto root = std::make_shared<lightmorph::Layer>();
    renderer.setLayer(root);
    // Binding the root already notified the host; a frame clears that notification.
    renderer.renderIfNeeded();
    callbacks = 0;
    renderer.frames = 0;
    renderer.takeRedrawCounters();
    for (int i = 0; i < 100; ++i) {
        renderer.setNeedsRedraw();
    }
    CHECK(callbacks == 1);
    const auto counters = renderer.takeRedrawCounters();
    CHECK(counters.first == 100 && counters.second == 1);
    CHECK(renderer.needsRedraw());
    // A request raised while the frame runs notifies once more and keeps the redraw pending.
    renderer.duringFrame = [&] { renderer.setNeedsRedraw(); renderer.setNeedsRedraw(); };
    renderer.renderIfNeeded();
    CHECK(renderer.frames == 1);
    CHECK(callbacks == 2);
    CHECK(renderer.needsRedraw());
    renderer.duringFrame = nullptr;
    renderer.renderIfNeeded();
    CHECK(!renderer.needsRedraw());
    CHECK(callbacks == 2);
    root->setOpacity(0.5);
    CHECK(callbacks == 3);
}

void observerMutationDuringDelivery() {
    lightmorph::ChangeObservers<int> observers;
    int a = 0, b = 0, c = 0, added = 0;
    int ownerA, ownerB, ownerC, ownerAdded;
    bool didAdd = false;
    observers.set(&ownerA, [&](int value) {
        a += value;
        // Removing another observer while delivering skips it in this pass.
        observers.remove(&ownerB);
        // Adding one while delivering defers it to the next pass.
        if (!didAdd) {
            didAdd = true;
            observers.set(&ownerAdded, [&](int v) { added += v; });
        }
    });
    observers.set(&ownerB, [&](int value) { b += value; });
    observers.set(&ownerC, [&](int value) {
        c += value;
        observers.remove(&ownerC);
    });
    observers.notify(1);
    CHECK(a == 1 && b == 0 && c == 1 && added == 0);
    observers.notify(1);
    CHECK(a == 2 && b == 0 && c == 1 && added == 1);
    observers.remove(&ownerA);
    observers.remove(&ownerAdded);
    CHECK(observers.empty());
    observers.notify(5);
    CHECK(a == 2 && added == 1);
}

void portalSourceReachesRootOnce() {
    CountingRenderer renderer;
    unsigned callbacks = 0;
    renderer.setRedrawHandler([&] { ++callbacks; });
    auto root = std::make_shared<lightmorph::Layer>();
    auto portal = std::make_shared<lightmorph::PortalLayer>();
    root->addSublayer(portal);
    renderer.setLayer(root);
    auto source = std::make_shared<lightmorph::Layer>();
    auto content = std::make_shared<lightmorph::LayerContent>();
    source->setContent(content);
    portal->setSourceLayer(source);
    renderer.renderIfNeeded();
    renderer.received.clear();
    callbacks = 0;
    renderer.takeRedrawCounters();
    const auto rootRevision = root->rasterRevision();
    content->didChange();
    unsigned contentDeliveries = 0, layoutDeliveries = 0;
    for (const auto &[layer, change] : renderer.received) {
        contentDeliveries += layer == source.get() && change == lightmorph::LayerChange::Content;
        layoutDeliveries += layer == portal.get();
    }
    CHECK(contentDeliveries == 1);
    CHECK(layoutDeliveries == 0);
    CHECK(root->rasterRevision() > rootRevision);
    CHECK(renderer.takeRedrawCounters().first == 1);
    CHECK(callbacks == 1);
    // The bridge-style change observer on the root hears the layout change once.
    unsigned hostChanges = 0;
    root->addChangeObserver(&hostChanges, [&](lightmorph::LayerChange) { ++hostChanges; });
    content->didChange();
    CHECK(hostChanges == 1);
    root->removeChangeObserver(&hostChanges);
}

void deepTreeWalksWithoutOverflow() {
    std::vector<std::shared_ptr<lightmorph::Layer>> layers;
    layers.push_back(std::make_shared<lightmorph::Layer>());
    for (int depth = 0; depth < 40; ++depth) {
        auto child = std::make_shared<lightmorph::Layer>();
        layers.back()->addSublayer(child);
        layers.push_back(child);
    }
    unsigned deliveries = 0;
    layers.front()->addRenderingObserver(&deliveries, [&](lightmorph::Layer &, lightmorph::LayerChange) { ++deliveries; });
    layers.back()->setOpacity(0.5);
    CHECK(deliveries == 1);
    layers.front()->removeRenderingObserver(&deliveries);
}
} // namespace

// A request for a frame wakes the renderer and tells it of no change, through a portal too.
void updatesChangeNothing() {
    CountingRenderer renderer;
    auto root = std::make_shared<lightmorph::Layer>();
    auto source = std::make_shared<lightmorph::Layer>();
    auto portal = std::make_shared<lightmorph::PortalLayer>();
    root->addSublayer(portal);
    portal->setSourceLayer(source);
    renderer.setLayer(root);
    renderer.renderIfNeeded();
    renderer.received.clear();
    unsigned observed = 0;
    root->addChangeObserver(&observed, [&](lightmorph::LayerChange) { ++observed; });
    for (const auto &layer : {root, source}) {
        const auto raster = root->rasterRevision();
        const auto counts = layer->changeCounts();
        layer->requestUpdate();
        CHECK(renderer.needsRedraw());
        CHECK(renderer.received.empty() && observed == 0);
        CHECK(root->rasterRevision() == raster && layer->changeCounts() == counts);
        renderer.renderIfNeeded();
        CHECK(!renderer.needsRedraw());
    }
    root->removeChangeObserver(&observed);
}

int main() {
    // The deliveries counted here are those of a renderer drawing the model; under scene commits
    // they reach the render tree when a frame applies the commit (SceneCommitTests).
    lightmorphtest::removeFromEnvironment("LIGHTMORPH_SCENE_COMMIT");
    return lightmorphtest::runTests({{"coalescedCallbacks", coalescedCallbacks},
        {"observerMutationDuringDelivery", observerMutationDuringDelivery},
        {"portalSourceReachesRootOnce", portalSourceReachesRootOnce},
        {"updatesChangeNothing", updatesChangeNothing},
        {"deepTreeWalksWithoutOverflow", deepTreeWalksWithoutOverflow}});
}
