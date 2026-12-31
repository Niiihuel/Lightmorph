//
//  Created by ktiays on 2026/9/27.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Rendering/RectGeometry.h"
#include "Rendering/SDFField.h"
#include "Rendering/SceneSnapshot.h"
#include "Scene/BackdropLayer.h"
#include "Scene/BlurFilter.h"
#include "Scene/ColorMatrixFilter.h"
#include "Scene/DisplacementMapFilter.h"
#include "Scene/GlassBackgroundFilter.h"
#include "Scene/PortalLayer.h"
#include "Scene/SDFElementLayer.h"
#include "Scene/SDFLayer.h"
#include "Scene/VariableBlurFilter.h"
#include "Scene/VibrantColorMatrixFilter.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>

using namespace lightmorph;
using namespace lightmorph::rendering;

#include "Support/TestSupport.h"
using lightmorphtest::require;

namespace {

/// The union of a field's placed element rectangles in its own coordinates: it depends on the
/// element sublayers, as the renderer's field does.
std::optional<Rect> fieldExtent(const SDFLayer &field) {
    const auto sdf = sdfField(field);
    if (!sdf) {
        return std::nullopt;
    }
    std::optional<Rect> extent;
    for (const auto &element : sdf->elements) {
        const Rect &r = element.rect;
        for (const Point corner : {Point{r.origin.x, r.origin.y}, Point{r.origin.x + r.size.width, r.origin.y},
                 Point{r.origin.x + r.size.width, r.origin.y + r.size.height}, Point{r.origin.x, r.origin.y + r.size.height}}) {
            const Point placed = element.placement.apply(corner);
            extent = united(extent, Rect{placed.x, placed.y, 0, 0});
        }
    }
    return extent;
}

/// A layer with content covers its bounds, a field its elements; the backdrop and portal
/// layers have none of their own.
ProjectionBounds prepareContent(const std::shared_ptr<Layer> &layer, NodeID) {
    if (const auto *field = dynamic_cast<const SDFLayer *>(layer.get())) {
        const auto extent = fieldExtent(*field);
        return extent ? ProjectionBounds{ProjectionBoundsKind::Finite, *extent} : ProjectionBounds{};
    }
    if (layer->name() == std::optional<std::string>("content")) {
        return {ProjectionBoundsKind::Finite, layer->bounds()};
    }
    return {};
}

Transform3D scaling(double scale) {
    return Transform3D::scale(scale, scale);
}

Transform3D rotation(double angle) {
    return Transform3D::rotation(angle, 0, 0, 1);
}

std::shared_ptr<Layer> makeLayer(Rect bounds, Point position, bool content = true) {
    auto layer = std::make_shared<Layer>();
    layer->setBounds(bounds);
    layer->setPosition(position);
    if (content) {
        layer->setName("content");
    }
    return layer;
}

/// A snapshot driven the way the renderer drives it: the root's rendering observers deliver every
/// change, each frame begins incrementally, and verification compares it with a full walk. A rebuild keeps
/// the rows of the subtrees without changes, and compares with a snapshot that prepares every node again.
struct Scene {
    std::shared_ptr<Layer> root = makeLayer({0, 0, 200, 200}, {100, 100});
    SceneSnapshot snapshot;
    SceneSnapshot whole;
    /// The layer each node was prepared for, as a backend keeps its results.
    std::vector<const Layer *> prepared;
    size_t kept = 0;
    std::vector<NodeID> finished;
    size_t compared = 0;
    size_t matched = 0;

    Scene() {
        root->addRenderingObserver(this, [this](Layer &changed, LayerChange change) {
            snapshot.noteChange(changed, change);
            whole.noteChange(changed, change);
        });
    }

    ~Scene() {
        root->removeRenderingObserver(this);
    }

    /// Prepares one frame and returns whether the node table was reused.
    bool frame() {
        finished.clear();
        snapshot.beginIncrementalFrame();
        whole.beginIncrementalFrame();
        std::vector<const Layer *> last;
        const SceneSnapshot::KeptNodes keeping{[&] { last = std::exchange(prepared, {}); }, [&](NodeID from, NodeID to, NodeID count) {
            prepared.resize(to);
            prepared.insert(prepared.end(), last.begin() + from, last.begin() + from + count);
            kept += count;
        }};
        const auto prepareNode = [this](const std::shared_ptr<Layer> &layer, NodeID node) {
            prepared.resize(std::max(prepared.size(), node + 1));
            prepared[node] = layer.get();
            return prepareContent(layer, node);
        };
        const bool reused = snapshot.prepareLayersIncrementally(root, prepareNode, [this](const auto &, const auto &geometry) {
            finished.push_back(geometry.node);
        }, 2, &keeping);
        prepared.resize(snapshot.layers().size());
        for (NodeID node = 0; node < prepared.size(); ++node) {
            require(prepared[node] == snapshot.layers()[node].get() || snapshot.failed(node), "a backend's results follow the nodes that a rebuild keeps");
        }
        whole.prepareLayersIncrementally(root, prepareContent, [](const auto &, const auto &) {}, 2);
        const auto differences = snapshot.verifyAgainstFullWalk(root, prepareContent, 2);
        for (const auto &difference : differences) {
            std::cerr << difference << '\n';
        }
        require(differences.empty(), "the incremental preparation matches a full walk");
        snapshot.updateComposition();
        whole.updateComposition();
        requireCompositionMatchesFullWalk();
        requireSameFrame();
        requireOmissionDrawsTheSame();
        snapshot.releaseFrame();
        whole.releaseFrame();
        return reused;
    }

    /// What the frame draws again is the same whether a rebuild kept rows or not.
    void requireSameFrame() {
        require(snapshot.fullDamage() == whole.fullDamage() && std::ranges::equal(snapshot.damage().rects(), whole.damage().rects()),
            "the damage matches a table built again");
        const auto move = snapshot.frameMove();
        const auto expected = whole.frameMove();
        require(move.has_value() == expected.has_value() &&
                (!move || (move->region == expected->region && move->dx == expected->dx && move->dy == expected->dy &&
                              std::ranges::equal(move->rest.rects(), expected->rest.rects()))),
            "the pixels that move match a table built again");
        require(snapshot.nodes() == whole.nodes() && std::ranges::equal(snapshot.fieldAndPortalNodes(), whole.fieldAndPortalNodes()),
            "the nodes match a table built again");
        for (NodeID node = 0; node < snapshot.layers().size(); ++node) {
            const Layer &layer = *snapshot.layers()[node];
            require(std::ranges::equal(snapshot.instances(layer), whole.instances(layer)), "a layer's instances match a table built again");
            require(snapshot.frameBounds(node) == whole.frameBounds(node) && snapshot.subtreeEnd(node) == whole.subtreeEnd(node) &&
                    snapshot.geometry(node).node == node && snapshot.geometry(node).rasterBox == whole.geometry(node).rasterBox &&
                    snapshot.geometry(node).filterInputBox == whole.geometry(node).filterInputBox,
                "a node's bounds match a table built again");
        }
    }

    /// Nothing outside the layers left out reads one of them, and every other layer is drawn as with them in the table.
    void requireOmissionDrawsTheSame() {
        const auto prepare = [&](SceneSnapshot &scene, bool omits) {
            setHiddenLayerOmissionEnabled(omits);
            scene.beginFrame();
            scene.prepareLayers(root, [](const auto &layer) { return prepareContent(layer, noNode); }, [](const auto &, const auto &) {}, 2);
            scene.updateComposition(0);
            setHiddenLayerOmissionEnabled(true);
        };
        SceneSnapshot all;
        SceneSnapshot cut;
        prepare(all, false);
        prepare(cut, true);
        require(all.omittedLayers().empty(), "nothing is left out when it is off");
        const auto omittedAbove = [&](const Layer *layer) {
            while (layer && !snapshot.omittedLayers().contains(layer)) {
                layer = layer->superlayer();
            }
            return layer;
        };
        const auto isOmitted = [&](const Layer *layer) { return omittedAbove(layer) != nullptr; };
        for (const Layer *layer : snapshot.omittedLayers()) {
            require(!layer->compositesInParent() && snapshot.instances(*layer).empty(), "only what is hidden is left out");
        }
        for (const auto &layer : snapshot.layers()) {
            require(!isOmitted(layer.get()), "nothing in a layer left out has a node");
            const auto *portal = dynamic_cast<const PortalLayer *>(layer.get());
            require(!portal || !isOmitted(portal->sourceLayer().get()), "no portal shows what is left out");
            for (const auto &filter : layer->filters()) {
                for (const auto &source : filter->sourceLayers()) {
                    require(!isOmitted(source.get()), "no filter reads what is left out");
                }
            }
        }
        for (NodeID node = 0; node < all.layers().size(); ++node) {
            const auto &layer = *all.layers()[node];
            // A cycle through a hidden layer is not one without it, and what only a hidden layer reads is drawn as if
            // nothing did.
            bool readsOut = false;
            if (const Layer *page = omittedAbove(&layer)) {
                const auto *portal = dynamic_cast<const PortalLayer *>(&layer);
                readsOut = portal && portal->sourceLayer() && omittedAbove(portal->sourceLayer().get()) != page;
                for (const auto &filter : layer.filters()) {
                    readsOut |= std::ranges::any_of(filter->sourceLayers(), [&](const auto &source) { return omittedAbove(source.get()) != page; });
                }
            }
            if (all.failed(node) || readsOut) {
                return;
            }
        }
        // A field that holds a backdrop is composited later as soon as anything in the scene reads a layer.
        const auto reads = [](const SceneSnapshot &scene) {
            return !scene.filterSources().empty() || std::ranges::any_of(scene.nodes(), [](const auto &node) { return node.replaysSource; });
        };
        const bool sameReads = reads(all) == reads(cut);
        NodeID other = 0;
        for (NodeID node = 0; node < all.layers().size(); ++node) {
            if (cut.omittedLayers().contains(all.layers()[node].get())) {
                compared += all.subtreeEnd(node) - node;
                node = all.subtreeEnd(node) - 1;
                continue;
            }
            require(other < cut.layers().size() && cut.layers()[other] == all.layers()[node], "every other layer keeps its place");
            const auto &expected = all.composition().nodes[node];
            const auto &actual = cut.composition().nodes[other];
            require((actual.live || !all.drawsVisibly(node)) && (expected.live || !actual.live) && !cut.failed(other), "and shows if it did");
            require(!actual.live || (expected.route == actual.route && expected.projected == actual.projected &&
                        expected.hasConsumers == actual.hasConsumers && expected.containsBackdrop == actual.containsBackdrop &&
                        expected.groupsOpacity == actual.groupsOpacity &&
                        (!sameReads || expected.deferredComposite == actual.deferredComposite)),
                "and is drawn in the same way");
            ++other;
        }
        require(other == cut.layers().size(), "and no other is left out");
    }

    void requireCompositionMatchesFullWalk() {
        SceneSnapshot full;
        full.beginFrame();
        full.prepareLayers(root, [](const auto &layer) { return prepareContent(layer, noNode); }, [](const auto &, const auto &) {}, 2);
        full.updateComposition();
        // A page that nothing reads any more, or that lost its rows, is decided again in the next rebuild.
        if (full.omittedLayers() != snapshot.omittedLayers()) {
            return;
        }
        ++matched;
        const auto &expected = full.composition().nodes;
        const auto &actual = snapshot.composition().nodes;
        require(expected.size() == actual.size(), "the composition has one entry per node");
        for (size_t node = 0; node < expected.size(); ++node) {
            require(expected[node].route == actual[node].route && expected[node].projected == actual[node].projected &&
                expected[node].deferredProjection == actual[node].deferredProjection &&
                expected[node].deferredComposite == actual[node].deferredComposite &&
                expected[node].hasConsumers == actual[node].hasConsumers,
                ("the composition matches a full walk at node " + std::to_string(node)).c_str());
        }
        require(full.filterSources().size() == snapshot.filterSources().size(), "the filter sources match a full walk");
        for (size_t index = 0; index < full.filterSources().size(); ++index) {
            require(full.filterSources()[index].source == snapshot.filterSources()[index].source &&
                full.filterSources()[index].consumerNode == snapshot.filterSources()[index].consumerNode,
                "each filter source matches a full walk");
        }
    }

    NodeID node(const std::shared_ptr<Layer> &layer, size_t instance = 0) const {
        return snapshot.instances(*layer)[instance];
    }

    bool finishedNode(NodeID node) const {
        return std::find(finished.begin(), finished.end(), node) != finished.end();
    }
};

void unchangedFramesRecomputeNothing() {
    Scene scene;
    auto child = makeLayer({0, 0, 20, 20}, {10, 10});
    scene.root->addSublayer(child);
    require(!scene.frame(), "the first frame builds the table");
    require(scene.frame(), "a frame without changes reuses it");
    require(scene.snapshot.recomputedNodes() == 0 && scene.finished.empty(), "and recomputes no node");
}

void hierarchyChangesRebuild() {
    Scene scene;
    auto child = makeLayer({0, 0, 20, 20}, {10, 10});
    scene.root->addSublayer(child);
    scene.frame();
    scene.root->addSublayer(makeLayer({0, 0, 5, 5}, {50, 50}));
    require(!scene.frame(), "an added sublayer rebuilds the table");
    child->removeFromSuperlayer();
    require(!scene.frame(), "a removed sublayer rebuilds it");
    require(scene.frame(), "and the next unchanged frame reuses it");
}

void rebuildsKeepTheRowsOfWhatDidNotChange() {
    Scene scene;
    std::vector<std::shared_ptr<Layer>> groups;
    for (int index = 0; index < 4; ++index) {
        groups.push_back(makeLayer({0, 0, 40, 40}, {20.0 + 45 * index, 50}));
        for (int child = 0; child < 3; ++child) {
            groups.back()->addSublayer(makeLayer({0, 0, 10, 10}, {5.0 + 10 * child, 5}));
        }
        scene.root->addSublayer(groups.back());
    }
    scene.frame();
    // Taking the first group out moves the rows of the others, which are not prepared again.
    groups[0]->removeFromSuperlayer();
    require(!scene.frame() && scene.snapshot.recomputedNodes() == 1 && scene.kept == 12, "a removal prepares the parent only");
    scene.root->insertSublayer(groups[0], 1);
    require(!scene.frame() && scene.snapshot.recomputedNodes() == 5, "an insertion prepares the parent and what it adds");
    // A change below a layer that is out of the tree is told to nobody: the layer's return prepares all of it.
    const auto child = groups[2]->sublayers()[1];
    groups[2]->removeFromSuperlayer();
    child->setBounds({0, 0, 90, 90});
    scene.root->addSublayer(groups[2]);
    scene.frame();
    require(scene.snapshot.geometry(scene.node(groups[2])).boundingBox.rect.size.width > 80, "a layer that comes back is measured again");
}

/// Trees that grow, shrink, mix and change at random, with everything that a row depends on.
void randomRebuildsMatchTablesBuiltAgain(unsigned seeds) {
    size_t kept = 0;
    size_t rebuilds = 0;
    size_t omitted = 0;
    size_t matched = 0;
    for (unsigned seed = 0; seed < seeds; ++seed) {
        std::mt19937 random(seed);
        const auto below = [&](int count) { return static_cast<int>(random() % static_cast<unsigned>(count)); };
        Scene scene;
        std::vector<std::shared_ptr<Layer>> layers{scene.root};
        std::vector<std::shared_ptr<Layer>> apart;
        const auto blur = [](double radius) {
            auto filter = std::make_shared<BlurFilter>();
            filter->setRadius(radius);
            return filter;
        };
        const auto any = [&] { return layers[static_cast<size_t>(below(static_cast<int>(layers.size())))]; };
        const auto inTree = [&](const std::shared_ptr<Layer> &layer) { return layer == scene.root || layer->isDescendantOfLayer(scene.root.get()); };
        const auto make = [&]() -> std::shared_ptr<Layer> {
            const Rect bounds{0, 0, 5.0 + below(60), 5.0 + below(60)};
            const Point position{static_cast<double>(below(200)), static_cast<double>(below(200))};
            std::shared_ptr<Layer> layer;
            switch (below(12)) {
                case 0: {
                    auto portal = std::make_shared<PortalLayer>();
                    portal->setSourceLayer(any());
                    portal->setHidesSourceLayer(below(3) == 0);
                    layer = portal;
                    break;
                }
                case 1:
                    layer = std::make_shared<BackdropLayer>();
                    layer->setFilters({blur(2.0 + below(4))});
                    break;
                case 2: {
                    layer = std::make_shared<SDFLayer>();
                    auto element = std::make_shared<SDFElementLayer>();
                    element->setBounds({0, 0, 20, 20});
                    element->setPosition({static_cast<double>(below(40)), 10});
                    layer->addSublayer(element);
                    layers.push_back(element);
                    break;
                }
                default:
                    return makeLayer(bounds, position, below(3) != 0);
            }
            layer->setBounds(bounds);
            layer->setPosition(position);
            return layer;
        };
        const auto change = [&] {
            const auto layer = any();
            switch (below(20)) {
                case 0:
                case 1:
                case 2:
                case 3: {
                    auto added = make();
                    for (int count = below(4); count > 0; --count) {
                        auto child = make();
                        added->addSublayer(child);
                        layers.push_back(child);
                    }
                    layer->insertSublayer(added, static_cast<size_t>(below(static_cast<int>(layer->sublayers().size()) + 1)));
                    layers.push_back(added);
                    break;
                }
                case 4:
                case 5:
                    if (layer != scene.root) {
                        layer->removeFromSuperlayer();
                        apart.push_back(layer);
                    }
                    break;
                case 6:
                    if (!apart.empty()) {
                        const auto back = apart.back();
                        apart.pop_back();
                        if (!back->superlayer() && !back->maskedLayer() && layer != back && !layer->isDescendantOfLayer(back.get())) {
                            layer->addSublayer(back);
                        }
                    }
                    break;
                case 7:
                    if (layer->sublayers().size() > 1) {
                        const auto moved = layer->sublayers()[0];
                        layer->addSublayer(moved);
                    }
                    break;
                case 8:
                    if (const auto target = any(); layer != scene.root && target != layer && !target->isDescendantOfLayer(layer.get()) && !layer->maskedLayer()) {
                        target->addSublayer(layer);
                    }
                    break;
                case 9:
                    layer->setMask(layer->mask() ? nullptr : makeLayer({0, 0, 30, 30}, {15, 15}));
                    break;
                case 10:
                    layer->setClipToBounds(!layer->clipToBounds());
                    layer->setCornerRadius(below(2) * 6);
                    break;
                case 11:
                    layer->setTransform(below(2) ? scaling(0.5 + below(3) * 0.5) : rotation(below(3) * 0.3));
                    break;
                case 12:
                    layer->setOpacity(below(3) * 0.5);
                    break;
                case 13:
                    layer->setFilters(below(2) ? std::vector<std::shared_ptr<Filter>>{blur(3)} : std::vector<std::shared_ptr<Filter>>{});
                    break;
                case 14:
                    layer->setBackgroundColor({0.5, 0.5, 0.5, below(2) ? 1.0f : 0.0f});
                    break;
                case 15:
                case 16:
                    if (layer != scene.root) {
                        layer->setCompositesInParent(!layer->compositesInParent());
                    }
                    break;
                case 17: {
                    auto page = make();
                    for (int count = 14 + below(6); count > 0; --count) {
                        auto child = make();
                        (count % 3 == 0 && !page->sublayers().empty() ? page->sublayers().front() : page)->addSublayer(child);
                        layers.push_back(child);
                    }
                    page->setCompositesInParent(below(3) == 0);
                    layer->addSublayer(page);
                    layers.push_back(page);
                    break;
                }
                case 18:
                    if (const auto portal = std::dynamic_pointer_cast<PortalLayer>(layer)) {
                        portal->setSourceLayer(any());
                    } else {
                        auto filter = std::make_shared<DisplacementMapFilter>();
                        filter->setAmount(4);
                        filter->setMap(any());
                        layer->setFilters({filter});
                    }
                    break;
                default:
                    layer->setPosition({static_cast<double>(below(200)), static_cast<double>(below(200))});
            }
        };
        for (int count = 0; count < 25; ++count) {
            change();
        }
        scene.frame();
        for (int frame = 0; frame < 25; ++frame) {
            for (int count = 1 + below(3); count > 0; --count) {
                change();
            }
            std::erase_if(layers, [&](const auto &layer) { return !inTree(layer) && below(4) == 0; });
            if (apart.size() > 3) {
                apart.erase(apart.begin());
            }
            try {
                rebuilds += scene.frame() ? 0 : 1;
            } catch (const std::exception &error) {
                throw std::runtime_error("seed " + std::to_string(seed) + " frame " + std::to_string(frame) + ": " + error.what());
            }
        }
        kept += scene.kept;
        omitted += scene.compared;
        matched += scene.matched;
        // A filter may hold a layer that holds it.
        for (const auto &layer : layers) {
            layer->setFilters({});
        }
    }
    require(rebuilds > 100 && kept > 1000 && omitted > 500 && matched > 10 * seeds, "the random trees rebuild, keep rows and leave out hidden layers");
    std::cout << rebuilds << " rebuilds kept " << kept << " rows and left out " << omitted << " in " << matched << " tables\n";
}

void portalInstancesFollowTheirModel() {
    Scene scene;
    auto source = makeLayer({0, 0, 30, 30}, {20, 20});
    auto portal = std::make_shared<PortalLayer>();
    portal->setBounds({0, 0, 60, 60});
    portal->setPosition({120, 120});
    portal->setSourceLayer(source);
    scene.root->addSublayer(source);
    scene.root->addSublayer(portal);
    scene.frame();
    require(scene.snapshot.instances(*source).size() == 2, "the source has its own instance and the portal's replay");
    source->setBounds({0, 0, 90, 90});
    require(scene.frame(), "a size change reuses the table");
    require(scene.finishedNode(scene.node(source, 0)) && scene.finishedNode(scene.node(source, 1)),
        "both instances of the model are recomputed");
    require(scene.finishedNode(scene.node(portal)), "the portal's extent includes its replay");
}

void matchedReplayFollowsItsSourcesAncestors() {
    Scene scene;
    auto group = makeLayer({0, 0, 100, 100}, {50, 50}, false);
    auto source = makeLayer({0, 0, 30, 30}, {20, 20});
    group->addSublayer(source);
    auto host = makeLayer({0, 0, 100, 100}, {150, 150}, false);
    auto portal = std::make_shared<PortalLayer>();
    portal->setBounds({0, 0, 30, 30});
    portal->setPosition({15, 15});
    portal->setSourceLayer(source);
    portal->setMatchesPosition(true);
    portal->setMatchesTransform(true);
    host->addSublayer(portal);
    scene.root->addSublayer(group);
    scene.root->addSublayer(host);
    scene.frame();
    const NodeID replay = scene.node(source, 1);
    require(
        scene.snapshot.replayPlacement(replay)->position == Point{-80, -80}, "the replay sits on its source"
    );
    // Neither the portal nor the source changes: the source's superlayer moves.
    group->setPosition({70, 60});
    require(scene.frame(), "a moved source ancestor reuses the table");
    require(
        scene.snapshot.replayPlacement(replay)->position == Point{-60, -70},
        "and the replay follows the source"
    );
    require(
        scene.finishedNode(replay) && scene.finishedNode(scene.node(portal)),
        "the replay and its portal are recomputed"
    );
    // The portal's ancestor moves: the replay stays on the source.
    host->setPosition({160, 150});
    require(scene.frame(), "a moved portal ancestor reuses the table");
    require(
        scene.snapshot.replayPlacement(replay)->position == Point{-70, -70},
        "and the replay stays on its source"
    );
    portal->setMatchesPosition(false);
    scene.frame();
    require(
        scene.snapshot.replayPlacement(replay)->position == Point{15, 15},
        "clearing the flag centres the replay on the portal"
    );
}

void movingChildUpdatesAncestors() {
    Scene scene;
    auto container = makeLayer({0, 0, 40, 40}, {20, 20}, false);
    auto child = makeLayer({0, 0, 10, 10}, {5, 5});
    auto sibling = makeLayer({0, 0, 10, 10}, {150, 150});
    container->addSublayer(child);
    scene.root->addSublayer(container);
    scene.root->addSublayer(sibling);
    scene.frame();
    const auto before = scene.snapshot.geometry(scene.node(container)).boundingBox;
    child->setPosition({300, 5});
    require(scene.frame(), "a moved child reuses the table");
    require(!(scene.snapshot.geometry(scene.node(container)).boundingBox.rect == before.rect),
        "the container's extent follows the child although the child's size is unchanged");
    require(!scene.finishedNode(scene.node(sibling)), "an unaffected sibling is not recomputed");
}

void contentOffsetShiftsSublayers() {
    Scene scene;
    auto scroller = makeLayer({0, 0, 100, 100}, {50, 50}, false);
    auto row = makeLayer({0, 0, 100, 20}, {50, 10});
    scroller->addSublayer(row);
    scene.root->addSublayer(scroller);
    scene.frame();
    scroller->setBounds({0, 40, 100, 100});
    require(scene.frame(), "a content offset reuses the table");
    require(scene.finishedNode(scene.node(scroller)), "the scrolled container is recomputed");
}

void backdropContainerTransformRoundTrip() {
    Scene scene;
    auto container = makeLayer({0, 0, 100, 100}, {50, 50}, false);
    auto content = makeLayer({0, 0, 100, 100}, {50, 50});
    auto backdrop = std::make_shared<BackdropLayer>();
    backdrop->setBounds({0, 0, 40, 40});
    backdrop->setPosition({50, 50});
    backdrop->setFilters({std::make_shared<ColorMatrixFilter>()});
    container->addSublayer(content);
    container->addSublayer(backdrop);
    scene.root->addSublayer(container);
    scene.frame();
    container->setTransform(scaling(1.5));
    require(scene.frame(), "a transform reuses the table");
    const auto &scaled = scene.snapshot.composition().nodes[scene.node(container)];
    require(scaled.mapped && !scaled.projected, "the scaled container draws its per-pixel backdrop under its mapping");
    backdrop->setFilters({std::make_shared<VariableBlurFilter>()});
    require(scene.frame(), "a filter change reuses the table");
    require(scene.snapshot.composition().nodes[scene.node(container)].projected,
        "a filter that cannot carry the scale keeps its scaled container projected");
    backdrop->setFilters({std::make_shared<ColorMatrixFilter>()});
    const Transform3D rotation{0.8, 0.6, 0, 0, -0.6, 0.8, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    container->setTransform(rotation);
    require(scene.frame(), "a rotation reuses the table");
    require(scene.snapshot.composition().nodes[scene.node(container)].projected, "the rotated container is projected");
    container->setTransform(Transform3D{});
    require(scene.frame(), "and so does the return to identity");
    const auto &identity = scene.snapshot.composition().nodes[scene.node(container)];
    require(!identity.projected && !identity.mapped, "the container is direct again");
}

void portalsKeepTurnedVibrantLayersDeferred() {
    Scene scene;
    auto glyph = makeLayer({0, 0, 20, 20}, {50, 50});
    glyph->setFilters({std::make_shared<VibrantColorMatrixFilter>()});
    glyph->setTransform(rotation(1.5));
    scene.root->addSublayer(glyph);
    scene.frame();
    require(scene.snapshot.composition().nodes[scene.node(glyph)].deferredProjection,
        "a turned vibrant layer waits for the pixels beneath it");
    auto source = makeLayer({0, 0, 30, 30}, {150, 150});
    auto portal = std::make_shared<PortalLayer>();
    portal->setBounds({0, 0, 30, 30});
    portal->setSourceLayer(source);
    scene.root->addSublayer(source);
    scene.root->addSublayer(portal);
    scene.frame();
    require(scene.snapshot.composition().nodes[scene.node(glyph)].deferredProjection,
        "and so it does in a scene with a portal");
}

void colorOnlyChangeKeepsExtents() {
    Scene scene;
    auto container = makeLayer({0, 0, 60, 60}, {30, 30}, false);
    auto tile = makeLayer({0, 0, 20, 20}, {10, 10});
    container->addSublayer(tile);
    scene.root->addSublayer(container);
    scene.frame();
    const uint64_t rootRevision = scene.root->rasterRevision();
    tile->setNeedsContentUpdate();
    require(scene.frame(), "a content change reuses the table");
    require(scene.root->rasterRevision() > rootRevision, "the content version reaches the root");
    require(scene.finishedNode(scene.node(tile)) && scene.finishedNode(scene.node(container)),
        "the changed layer and its parent are recomputed");
    require(!scene.finishedNode(0), "the extent stops at the first ancestor whose extent is unchanged");
}

void opacityChangesTheRoute() {
    Scene scene;
    auto group = makeLayer({0, 0, 60, 60}, {30, 30}, false);
    group->addSublayer(makeLayer({0, 0, 40, 40}, {20, 20}));
    group->addSublayer(makeLayer({0, 0, 40, 40}, {30, 30}));
    scene.root->addSublayer(group);
    scene.frame();
    const auto direct = scene.snapshot.composition().nodes[scene.node(group)].route;
    group->setOpacity(0.5);
    require(scene.frame(), "an opacity change reuses the table");
    require(scene.snapshot.composition().nodes[scene.node(group)].route != direct,
        "overlapping translucent children move the group offscreen");
}

/// A layer that draws one entry is no group: turning translucent leaves the composition as it was, and a layer that
/// comes to draw two while translucent becomes one.
void aSingleEntryFadesInTheSameComposition() {
    Scene scene;
    auto caret = makeLayer({0, 0, 40, 40}, {30, 30});
    scene.root->addSublayer(caret);
    scene.root->addSublayer(makeLayer({0, 0, 20, 20}, {80, 80}));
    scene.frame();
    for (const double opacity : {0.5, 1.0, 0.25}) {
        caret->setOpacity(opacity);
        require(scene.frame(), "an opacity change reuses the table");
        require(!scene.snapshot.compositionChanged(), "and the composition");
        require(scene.snapshot.nodes()[scene.node(caret)].translucent == (opacity < 1), "whose flag follows the opacity");
    }
    caret->addSublayer(makeLayer({0, 0, 20, 20}, {10, 10}));
    scene.frame();
    require(scene.snapshot.composition().nodes[scene.node(caret)].groupsOpacity, "a second entry makes it a group");
}

void filterSourceSwitch() {
    Scene scene;
    auto first = makeLayer({0, 0, 20, 20}, {10, 10});
    auto second = makeLayer({0, 0, 20, 20}, {40, 10});
    auto consumer = makeLayer({0, 0, 60, 60}, {100, 100});
    auto filter = std::make_shared<DisplacementMapFilter>();
    filter->setAmount(4);
    filter->setMap(first);
    consumer->setFilters({filter});
    scene.root->addSublayer(first);
    scene.root->addSublayer(second);
    scene.root->addSublayer(consumer);
    scene.frame();
    require(scene.snapshot.composition().nodes[scene.node(first)].hasConsumers, "the first map feeds the consumer");
    filter->setMap(second);
    require(scene.frame(), "a filter source change reuses the table");
    require(scene.snapshot.composition().nodes[scene.node(second)].hasConsumers &&
        !scene.snapshot.composition().nodes[scene.node(first)].hasConsumers,
        "the bindings follow the new source and release the old one");
}

void ancestorTransform() {
    Scene scene;
    auto outer = makeLayer({0, 0, 80, 80}, {40, 40}, false);
    auto inner = makeLayer({0, 0, 40, 40}, {20, 20}, false);
    inner->addSublayer(makeLayer({0, 0, 10, 10}, {5, 5}));
    outer->addSublayer(inner);
    scene.root->addSublayer(outer);
    scene.frame();
    outer->setTransform(rotation(0.3));
    require(scene.frame(), "an ancestor transform reuses the table");
}

void filterSupportGrowsTheAncestor() {
    Scene scene;
    auto container = makeLayer({0, 0, 100, 100}, {50, 50}, false);
    auto blurred = makeLayer({0, 0, 20, 20}, {50, 50});
    auto blur = std::make_shared<BlurFilter>();
    blur->setRadius(2);
    blurred->setFilters({blur});
    container->addSublayer(blurred);
    scene.root->addSublayer(container);
    scene.frame();
    const auto before = scene.snapshot.geometry(scene.node(blurred)).boundingBox.rect;
    blur->setRadius(40);
    require(scene.frame(), "a filter parameter change reuses the table");
    const auto after = scene.snapshot.geometry(scene.node(blurred)).boundingBox.rect;
    require(after.size.width > before.size.width, "the blurred layer's extent grows with the filter's support");
    require(scene.finishedNode(scene.node(container)), "and its ancestor is recomputed");
}

void hiddenConsumer() {
    Scene scene;
    auto map = makeLayer({0, 0, 20, 20}, {10, 10});
    auto consumer = makeLayer({0, 0, 60, 60}, {100, 100});
    auto filter = std::make_shared<DisplacementMapFilter>();
    filter->setAmount(4);
    filter->setMap(map);
    consumer->setFilters({filter});
    consumer->setCompositesInParent(false);
    scene.root->addSublayer(map);
    scene.root->addSublayer(consumer);
    scene.frame();
    map->setBounds({0, 0, 30, 30});
    require(scene.frame(), "a hidden consumer's source change reuses the table");
    consumer->setCompositesInParent(true);
    require(scene.frame(), "and so does showing the consumer");
}

/// A page with `count` rows in it.
std::shared_ptr<Layer> makePage(int count) {
    auto page = makeLayer({0, 0, 200, 200}, {100, 100}, false);
    for (int index = 0; index < count; ++index) {
        page->addSublayer(makeLayer({0, 0, 100, 5}, {50, 5.0 * index}));
    }
    return page;
}

void hiddenPagesAreLeftOut() {
    Scene scene;
    auto page = makePage(20);
    auto small = makePage(3);
    auto player = makeLayer({0, 0, 200, 200}, {100, 100});
    for (const auto &layer : {page, small, player}) {
        scene.root->addSublayer(layer);
    }
    scene.frame();
    require(scene.prepared.size() == 27, "what shows has nodes");
    page->setCompositesInParent(false);
    small->setCompositesInParent(false);
    require(!scene.frame() && scene.prepared.size() == 6, "hiding a page leaves it out, and a few layers stay");
    const auto row = page->sublayers()[4];
    row->setPosition({70, 70});
    page->addSublayer(makeLayer({0, 0, 5, 5}, {5, 5}));
    require(scene.frame() && scene.snapshot.damage().rects().empty(), "what changes in it costs nothing");
    small->setCompositesInParent(true);
    require(scene.frame(), "a few layers show without building the table again");
    page->setCompositesInParent(true);
    require(!scene.frame() && scene.prepared.size() == 28, "showing it brings all of it back");
    require(scene.snapshot.frameBounds(scene.node(row)).x == 39, "where it is now");
    page->setCompositesInParent(false);
    scene.frame();
    row->removeFromSuperlayer();
    scene.root->addSublayer(row);
    require(!scene.frame() && scene.snapshot.instances(*row).size() == 1, "a row that leaves it shows");
    page->removeFromSuperlayer();
    page.reset();
    small->setOpacity(0.5);
    require(!scene.frame() && scene.snapshot.omittedLayers().empty(), "one that is gone is forgotten");
}

void hiddenPagesThatAreReadStay() {
    Scene scene;
    auto page = makePage(20);
    page->setCompositesInParent(false);
    auto consumer = makeLayer({0, 0, 60, 60}, {100, 100});
    scene.root->addSublayer(page);
    scene.root->addSublayer(consumer);
    scene.frame();
    require(scene.prepared.size() == 2, "a page hidden from the start is left out");
    auto filter = std::make_shared<DisplacementMapFilter>();
    filter->setAmount(4);
    filter->setMap(page->sublayers()[3]);
    consumer->setFilters({filter});
    require(!scene.frame() && scene.prepared.size() == 23, "it comes back for a filter that reads one of its rows");
    page->sublayers()[3]->setPosition({60, 60});
    page->setOpacity(0.5);
    require(scene.frame(), "and its changes do not build the table again");
    consumer->setFilters({});
    page->addSublayer(makeLayer({0, 0, 5, 5}, {5, 5}));
    require(!scene.frame() && scene.prepared.size() == 2, "until nothing reads it");

    auto portal = std::make_shared<PortalLayer>();
    portal->setBounds({0, 0, 50, 50});
    portal->setSourceLayer(page->sublayers()[2]);
    auto inside = std::make_shared<PortalLayer>();
    inside->setSourceLayer(page->sublayers()[1]);
    page->addSublayer(inside);
    require(scene.frame(), "a portal in it that shows another of its rows does not bring it back");
    scene.root->addSublayer(portal);
    require(!scene.frame() && scene.snapshot.instances(*page->sublayers()[2]).size() == 2, "and one outside does");

    auto row = makeLayer({0, 0, 20, 20}, {10, 10});
    portal->setSourceLayer(row);
    page->addSublayer(makeLayer({0, 0, 5, 5}, {5, 5}));
    scene.frame();
    page->addSublayer(row);
    require(!scene.frame() && scene.snapshot.instances(*row).size() == 2, "so does a row that enters it when it was read already");
}

void releasedLayersRebuild() {
    Scene scene;
    auto child = makeLayer({0, 0, 20, 20}, {10, 10});
    scene.root->addSublayer(child);
    scene.frame();
    std::weak_ptr<Layer> released = child;
    child->removeFromSuperlayer();
    child.reset();
    require(released.expired(), "the snapshot keeps no strong reference between frames");
    require(!scene.frame(), "a released layer rebuilds the table");
}

void glassRegionFollowsItsShapeField() {
    Scene scene;
    auto panel = std::make_shared<BackdropLayer>();
    panel->setBounds({0, 0, 128, 128});
    panel->setPosition({64, 64});
    auto shape = std::make_shared<SDFLayer>();
    shape->setBounds({0, 0, 128, 128});
    shape->setPosition({64, 64});
    shape->setEffect(SDFOutputEffect{});
    auto element = std::make_shared<SDFElementLayer>();
    element->setFrame({24, 24, 80, 80});
    element->setCornerRadius(40);
    shape->addSublayer(element);
    panel->addSublayer(shape);
    auto glass = std::make_shared<GlassBackgroundFilter>();
    glass->setShape(shape);
    panel->setFilters({glass});
    scene.root->addSublayer(panel);
    scene.frame();
    const auto before = scene.snapshot.geometry(scene.node(panel)).boundingBox.rect;
    element->setFrame({44, 44, 40, 40});
    element->setCornerRadius(20);
    require(scene.frame(), "an element geometry change reuses the table");
    const auto after = scene.snapshot.geometry(scene.node(panel)).boundingBox.rect;
    require(after.size.width < before.size.width, "the panel's output region shrinks with its shape's field");
}

void glassBesideItsShapeIsBoundedByIt() {
    Scene scene;
    auto group = makeLayer({0, 0, 200, 200}, {100, 100}, false);
    group->setTransform(Transform3D::scale(0.5, 0.5, 1));
    auto shape = std::make_shared<SDFLayer>();
    shape->setBounds({0, 0, 200, 200});
    shape->setPosition({100, 100});
    shape->setEffect(SDFOutputEffect{});
    shape->setGaussianRadius(20);
    shape->setCompositesInParent(false);
    auto element = std::make_shared<SDFElementLayer>();
    element->setFrame({80, 80, 40, 40});
    shape->addSublayer(element);
    // What the field covers around its elements.
    shape->addSublayer(makeLayer({0, 0, 200, 200}, {100, 100}));
    auto panel = std::make_shared<BackdropLayer>();
    panel->setBounds({0, 0, 40, 40});
    panel->setPosition({100, 100});
    panel->setMarginWidth(70);
    auto glass = std::make_shared<GlassBackgroundFilter>();
    glass->setShape(shape);
    glass->setDropShadow({.opacity = 0, .radius = 0});
    panel->setFilters({glass});
    group->addSublayer(shape);
    group->addSublayer(panel);
    scene.root->addSublayer(group);
    scene.frame();
    const auto region = [&](const auto &layer) { return scene.snapshot.geometry(scene.node(layer)).boundingBox.rect; };
    require(region(panel).size.width < 110, "the margin a glass reads around its shape is not drawn");
    require(region(group).size.width == region(panel).size.width, "a field read by its sibling does not extend their superlayer");
    element->setFrame({60, 60, 80, 80});
    require(scene.frame(), "an element geometry change reuses the table");
    require(region(panel).size.width > 110 && region(group).size.width == region(panel).size.width,
        "the glass and its superlayer follow the shape");
    shape->setCompositesInParent(true);
    scene.frame();
    require(region(group).size.width > region(panel).size.width, "a field that draws extends its superlayer");
}

void subtreeEndsFollowPreOrder() {
    Scene scene;
    auto container = makeLayer({0, 0, 40, 40}, {20, 20}, false);
    auto nested = makeLayer({0, 0, 20, 20}, {10, 10}, false);
    nested->addSublayer(makeLayer({0, 0, 5, 5}, {2, 2}));
    container->addSublayer(nested);
    container->addSublayer(makeLayer({0, 0, 5, 5}, {30, 30}));
    auto sibling = makeLayer({0, 0, 5, 5}, {150, 150});
    scene.root->addSublayer(container);
    scene.root->addSublayer(sibling);
    scene.frame();
    require(scene.snapshot.subtreeEnd(0) == 6, "the root's subtree is the whole table");
    require(scene.snapshot.subtreeEnd(scene.node(container)) == scene.node(sibling), "a subtree ends where its next sibling starts");
    require(scene.snapshot.subtreeEnd(scene.node(sibling)) == scene.node(sibling) + 1, "a leaf's subtree is itself");
}

void unreportedChangeFailsVerification() {
    auto root = makeLayer({0, 0, 200, 200}, {100, 100});
    auto child = makeLayer({0, 0, 20, 20}, {10, 10});
    root->addSublayer(child);
    SceneSnapshot snapshot;
    const auto prepare = [&] {
        snapshot.beginIncrementalFrame();
        snapshot.prepareLayersIncrementally(root, prepareContent, [](const auto &, const auto &) {}, 2);
    };
    prepare();
    snapshot.releaseFrame();
    child->setBounds({0, 0, 80, 80});
    prepare();
    require(!snapshot.verifyAgainstFullWalk(root, prepareContent, 2).empty(),
        "a change the snapshot was not told about is reported as a difference");
    snapshot.releaseFrame();
}

} // namespace

int main(int argc, char **argv) {
    try {
        unchangedFramesRecomputeNothing();
        hierarchyChangesRebuild();
        rebuildsKeepTheRowsOfWhatDidNotChange();
        randomRebuildsMatchTablesBuiltAgain(argc > 1 ? static_cast<unsigned>(std::atoi(argv[1])) : 60);
        portalInstancesFollowTheirModel();
        matchedReplayFollowsItsSourcesAncestors();
        movingChildUpdatesAncestors();
        contentOffsetShiftsSublayers();
        backdropContainerTransformRoundTrip();
        portalsKeepTurnedVibrantLayersDeferred();
        colorOnlyChangeKeepsExtents();
        opacityChangesTheRoute();
        aSingleEntryFadesInTheSameComposition();
        filterSourceSwitch();
        ancestorTransform();
        filterSupportGrowsTheAncestor();
        hiddenConsumer();
        hiddenPagesAreLeftOut();
        hiddenPagesThatAreReadStay();
        releasedLayersRebuild();
        glassRegionFollowsItsShapeField();
        glassBesideItsShapeIsBoundedByIt();
        subtreeEndsFollowPreOrder();
        unreportedChangeFailsVerification();
        std::cout << "Scene incremental tests passed\n";
        return EXIT_SUCCESS;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
