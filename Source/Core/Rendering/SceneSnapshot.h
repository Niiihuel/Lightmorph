//
//  Created by ktiays on 2026/9/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once
#include "Diagnostics/Diagnostics.h"
#include "Rendering/BackdropUpdate.h"
#include "Rendering/DamageRegion.h"
#include <unordered_set>
#include <map>
#include "Rendering/SceneComposition.h"
#include "Rendering/LayerGeometry.h"
#include "Rendering/PortalReplay.h"
#include "Scene/Layer.h"
#include "Scene/LayerOutput.h"
#include <unordered_map>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace lightmorph::rendering {

class RenderTree;

/// A change's bit in a set of changes.
constexpr uint8_t changeBit(LayerChange change) {
    return static_cast<uint8_t>(1u << static_cast<unsigned>(change));
}

/// Pixels of the last frame that a frame shows again, whole pixels away.
struct FrameMove {
    /// Where they are now; they were at (-dx, -dy) from there.
    PixelBounds region;
    int32_t dx = 0;
    int32_t dy = 0;
    /// What is left to draw, in the region and out of it, in place of the damage.
    DamageRegion rest;
};

/// A video that nothing covers, whose picture a display can show by itself.
struct DirectVideo {
    NodeID node = noNode;
    /// Where the whole picture is, and the part of it that is seen, in pixels of the frame.
    Rect picture;
    PixelBounds seen;
};

// Frame-local layer identity and source declarations, with reusable composition.
// Append in pre-order around content preparation; publish content availability in post-order.
class SceneSnapshot {
public:
    struct FilterSource {
        std::shared_ptr<Layer> source;
        std::shared_ptr<Layer> consumer;
        std::shared_ptr<Filter> filter;
        NodeID consumerNode = noNode;
    };

    struct RasterCacheState {
        uint64_t revision = 0;
        bool eligible = false;
        /// `eligible` as the frame began: a failure while it draws leaves it, so it can place a raster.
        bool selfContained = false;
        /// Whether what the layer's subtree draws can be kept, apart from what the layer's own filters make of it.
        bool contentsEligible = false;
        /// Deterministic subtree content, independent of whether its references are closed here.
        bool reusable = true;
        /// Non-monotonic hash of this execution instance and its descendants.
        uint64_t routingSignature = 0;
        /// Whether a filter of the layer or a live descendant reads the target's pixel grid
        /// (`Filter::readsTargetPixelGrid`).
        bool readsTargetPixelGrid = false;
    };

    struct LayerGeometryResult {
        ProjectionBounds boundingBox;
        ProjectionBounds contentRect;
        NodeID node;
        bool cropsBackdropOutput;
        /// The box the layer's own surface needs when it is less than the bounding box
        /// (`LayerGeometry::rasterBox`: an image shadow draws outside it).
        std::optional<Rect> rasterBox;
        /// The domain the layer's filter chain reads (`LayerGeometry::filterInputBox`).
        std::optional<Rect> filterInputBox;
    };
    using PrepareContent = std::function<ProjectionBounds(const std::shared_ptr<Layer> &)>;
    /// Content preparation told the node it prepares, for backends that keep per-node results.
    using PrepareNodeContent = std::function<ProjectionBounds(const std::shared_ptr<Layer> &, NodeID)>;
    using FinishLayer = std::function<void(const std::shared_ptr<Layer> &, const LayerGeometryResult &)>;

    struct OutputUse {
        std::shared_ptr<LayerOutput> output;
        NodeID consumer;
        NodeID source;
    };
    std::function<bool(const std::shared_ptr<LayerOutput> &)> needsOutputUpdate;
    const auto &outputUses() const { return outputUses_; }
    void beginFrame();
    /// Starts a frame that may reuse the previous frame's node table (`prepareLayersIncrementally`).
    void beginIncrementalFrame();
    /// Ends the frame's strong references to its layers; the node table keeps weak ones.
    void releaseFrame();
    // Capture routing before preparing content, then finalize geometry after children.
    // Backends supply only content preparation and consume the completed geometry.
    void prepareLayers(const std::shared_ptr<Layer> &root, const PrepareContent &prepareContent, const FinishLayer &finishLayer, double renderScale = 1);

    /// Records a change delivered by the root's rendering observers for the next
    /// `prepareLayersIncrementally`.
    void noteChange(const Layer &changed, LayerChange change);

    /// What a backend keeps by node, told how a rebuilt table numbers the nodes that it keeps.
    struct KeptNodes {
        /// Called before any node of the rebuilt table is prepared.
        std::function<void()> begin;
        /// The `count` nodes from `from` in the last table are those from `to` in this one.
        std::function<void(NodeID from, NodeID to, NodeID count)> keep;
        /// `layer`, whose `count` nodes were those from `from` in the last table, is left out of this one
        /// (`omittedLayers`). May be empty.
        std::function<void(const Layer &layer, NodeID from, NodeID count)> omit = {};
    };

    /// The hidden sublayers (`!compositesInParent`) that have no nodes, nor does anything below them: each holds many
    /// layers and nothing outside it reads one, so no pixel depends on them, and a frame does not go through them.
    /// Decided when the table is rebuilt; showing one, or reading a layer in it, rebuilds the table.
    const std::unordered_set<const Layer *> &omittedLayers() const { return omittedLayers_; }

    /// Prepares the frame from the previous node table when no change since that frame altered
    /// which layers are instances or where they sit: hierarchy and attachment changes, a changed
    /// layer without an instance, an instance released since, a different root or scale, and
    /// `LIGHTMORPH_SCENE_FULL_REBUILD=1` rebuild the table as `prepareLayers` does. Otherwise only the
    /// instances of changed layers, and those of layers whose content is another layer's output,
    /// prepare their content again and recompute their flags and local geometry; each recomputed
    /// node recomputes its parent until an ancestor's extent is unchanged and the ancestor had no
    /// change of its own. `finishLayer` is called for the recomputed nodes only: the backend keeps
    /// the previous results of the others. Returns whether the table was reused.
    /// With `kept`, a rebuild copies the rows of each subtree without changes instead of preparing it again.
    bool prepareLayersIncrementally(const std::shared_ptr<Layer> &root, const PrepareNodeContent &prepareContent, const FinishLayer &finishLayer, double renderScale, const KeptNodes *kept = nullptr);

    /// The nodes the last `prepareLayersIncrementally` recomputed; every node it did not keep after a rebuild.
    size_t recomputedNodes() const { return recomputedNodes_; }

    const DamageRegion &damage() const { return damage_; }
    /// Whether the whole frame is damaged.
    bool fullDamage() const { return fullDamage_;
    }

    /// The part of the damage that a copy of the last frame's pixels can draw, when enough layers moved
    /// together by whole pixels (FrameMove.cpp). Asked after `updateComposition`.
    std::optional<FrameMove> frameMove() const;

    /// The video that is seen just as the display would show its picture there: upright, opaque, on whole pixels, and
    /// with nothing over it or reading it (DirectVideo.cpp). Asked after `updateComposition`.
    std::optional<DirectVideo> directVideo() const;
    /// Whether nothing has changed since the last frame but the content of `layer`.
    bool changesOnlyContent(const Layer &layer) const;

    /// Redraw the prepared scene, including captures, when a renderer-owned representation changes.
    void damagePreparedFrame();

    /// Redraw `node` and its filter, output, and portal consumers when its renderer-owned
    /// representation changes (such as an SDF field moving between analytic and retained forms).
    void damagePreparedNode(NodeID node);

    /// Makes the next preparation damage the whole frame, keeping the node table: content the
    /// scene does not track may have changed.
    void invalidateWholeFrame() { wholeFrameInvalidated_ = true; }
    /// The frame's pixel extent: the root's bounds at the last preparation's scale.
    PixelBounds frameExtent() const { return frameExtent_; }
    /// The bounds `node` was last prepared with, in the frame's pixels; empty for a node that
    /// draws nothing.
    PixelBounds frameBounds(NodeID node) const { return node < frameBounds_.size() ? frameBounds_[node] : PixelBounds{}; }
    /// Whether what `node` draws can lie in the bounds of `group`, an ancestor, on or off the frame.
    bool reaches(NodeID node, NodeID group) const;
    /// The frame pixels `rect` of `node`'s own space covers, with a pixel around them.
    PixelBounds frameBounds(NodeID node, const Rect &rect) const;
    /// Where `rect` of `node`'s own space lies in the frame's pixels, on or off the frame; none when it is turned.
    std::optional<Rect> uprightFrameRect(NodeID node, const Rect &rect) const;

    /// `LIGHTMORPH_SCENE_VERIFY=1`: compares the prepared node table, flags and geometry with a full walk
    /// of `root` into a scratch snapshot, calling `prepareContent` for every layer of it. Returns a
    /// description of each difference. Supplying a threshold also compares effective composition
    /// after routing, including visibility, source hiding, failures and execution order.
    std::vector<std::string> verifyAgainstFullWalk(
        const std::shared_ptr<Layer> &root,
        const PrepareNodeContent &prepareContent,
        double renderScale,
        std::optional<double> opacityCullThreshold = {}
    ) const;

    /// The retained geometry of `node` from the last preparation.
    const LayerGeometryResult &geometry(NodeID node) const { return geometry_.at(node); }

    /// Every instance of `layer` in the node table: its own placement and each portal replay.
    std::span<const NodeID> instances(const Layer &layer) const;

    /// One past the last node of `node`'s subtree: nodes are numbered in pre-order, so the
    /// subtree is the range [node, subtreeEnd(node)).
    NodeID subtreeEnd(NodeID node) const;

    /// Field and portal instances in draw order, including instances reached through a replay.
    std::span<const NodeID> fieldAndPortalNodes() const { return fieldAndPortalNodes_; }

    NodeID appendLayer(const std::shared_ptr<Layer> &layer, NodeID parent);

    void setHasContent(NodeID node, bool hasContent) {
        nodes_.at(node).hasContent = hasContent;
    }

    /// A negative threshold preserves all production; zero removes only transparent color.
    void updateComposition(double opacityCullThreshold = -1);
    // Backend preparation supplies nodes that cannot reuse a raster (for example,
    // unsupported fields or standalone textures). Policy and revisions remain common.
    void prepareRasterCaching(bool enabled, std::span<const NodeID> excludedNodes);
    /// The frame reads no raster state.
    void clearRasterCaching() { rasterCacheStates_.clear(); }
    bool hasRasterCacheState(NodeID node) const { return node < rasterCacheStates_.size(); }
    const RasterCacheState &rasterCacheState(NodeID node) const { return rasterCacheStates_[node]; }
    /// The node's raster cannot be cached this frame: its own content failed.
    void markRasterCacheIneligible(NodeID node) {
        if (hasRasterCacheState(node)) {
            rasterCacheStates_[node].eligible = false;
            rasterCacheStates_[node].reusable = false;
            rasterCacheStates_[node].contentsEligible = false;
        }
    }

    /// Execution failures and non-deterministic child content exclude the parent. A child's
    /// external references alone do not: those references may be internal to the parent.
    void inheritRasterCacheEligibility(NodeID parent, NodeID child, bool childEntryFailed) {
        if (hasRasterCacheState(child) && (childEntryFailed || !rasterCacheStates_[child].reusable)) {
            markRasterCacheIneligible(parent);
        }
    }
    /// A pointwise filter can composite directly only when its local result is unobserved.
    bool canCompositeBackdropFilter(NodeID node) const;

    /// A downstream operation needs effect pixels rather than the retained SDF input.
    /// Ordinary SDF effects draw on the destination; filters, published output, projection, an image shadow,
    /// a mask and a blend with what lies behind consume a surface.
    bool retainsSDFEffect(NodeID node) const;

    bool retainsSDFEffectForOpacity(NodeID node) const;

    /// Unretained SDF consumers and their input field use the destination's pixel grid.
    bool drawsSDFEffectInDestination(NodeID node) const;

    /// A direct ordinary layer applies its rounded clip around its complete contents;
    /// synthetic background children belong to their owning layer's render node.
    bool appliesRoundedClipAfterContents(NodeID node) const;

    /// A rounded-clip container whose drawn parts each carry the rounded shape: a background, or
    /// content alone (`SceneNode::drawsOwnRoundedShapes`).
    bool drawsOwnRoundedShapes(NodeID node) const {
        return node < nodes_.size() && nodes_[node].drawsOwnRoundedShapes;
    }

    /// Display routing is instance-local; source production remains independent.
    /// A portal's replay root inherits the source's `compositesInParent` state.
    bool compositesInParent(NodeID node) const {
        return !sourceHidden_[node] && layers_[node]->compositesInParent();
    }

    /// Whether `node` draws visibly with positive opacity (neither it nor an enclosing compositing
    /// ancestor is transparent or excluded from parent drawing). A backdrop group captures at its
    /// first visibly drawn member; hidden or excluded instances remain available to filter sources
    /// and layer outputs.
    bool drawsVisibly(NodeID node) const {
        for (NodeID current = node; current < nodes_.size(); current = nodes_[current].parent) {
            if (!(opacity(current) > 0)) {
                return false;
            }
            if (current != 0 && !compositesInParent(current)) {
                return current < composition_.nodes.size() && composition_.nodes[current].hasConsumers;
            }
        }
        return true;
    }

    bool replayRoot(NodeID node) const { return replayRoots_[node]; }

    size_t instanceCount(const Layer *layer) const { return layer ? instances(*layer).size() : 0; }

    /// The placement a portal gives its replay root (`portalReplayPlacement`); null for other nodes.
    const std::optional<ReplayPlacement> &replayPlacement(NodeID node) const {
        return replayPlacements_[node];
    }

    /// The instance's geometry in its parent's space: its layer's, or for a portal's replay root the
    /// layer's with the replay's position, anchor point, transform and opacity
    /// (`replayPlacement`). Every rendering policy that places or fades a node reads these.
    Transform3D geometryTransform(NodeID node) const {
        const auto &replay = replayPlacements_[node];
        return replay ? replayGeometryTransform(*layers_[node], *replay) : layers_[node]->geometryTransform();
    }

    Point position(NodeID node) const {
        const auto &replay = replayPlacements_[node];
        return replay ? replay->position : layers_[node]->position();
    }

    /// `Layer::anchor` of the instance: its anchor point in its bounds.
    Point anchor(NodeID node) const {
        const auto &replay = replayPlacements_[node];
        return replay ? replayAnchor(*layers_[node], *replay) : layers_[node]->anchor();
    }

    /// `Layer::layoutOrigin` of the instance.
    Point layoutOrigin(NodeID node) const {
        const auto &replay = replayPlacements_[node];
        return replay ? replayLayoutOrigin(*layers_[node], *replay) : layers_[node]->layoutOrigin();
    }

    double opacity(NodeID node) const {
        const auto &replay = replayPlacements_[node];
        return replay ? replay->opacity : layers_[node]->opacity();
    }

    /// The mapping of the instance's space into its parent's, as `LayerGeometry::includeSublayer` maps
    /// a sublayer's bounding box: its layout origin without a transform, its projection otherwise.
    ProjectionMatrix sublayerProjection(NodeID node) const;
    /// What a meshed node covers in its superlayer's space (`meshedLayerFrame` over its drawn extent and its
    /// placement); null for a node without a mesh.
    std::optional<ProjectionBounds> meshedFrame(NodeID node) const;
    bool joinsBackdropGroups(NodeID node) const;
    const BackdropUpdate &updateBackdrops(double time, PixelBounds bounds, double renderScale, const void *target);

    /// The state `node` draws with in this update; null for other nodes.
    const std::shared_ptr<BackdropState> &backdropState(NodeID node) const;

    /// The update `updateBackdrops` began, until `finishBackdropUpdate`; null outside a frame.
    const BackdropUpdate *backdropUpdate() const { return backdropUpdate_ ? &*backdropUpdate_ : nullptr; }

    /// The portals whose replays enclose `node`, outermost first, by render identity.
    BackdropSourceKey backdropSourceKey(NodeID node) const;

    /// Finish the backdrop update and collect inactive backdrop states.
    void finishBackdropUpdate();

    BackdropLists &backdropLists() { return backdropLists_; }
    const BackdropLists &backdropLists() const { return backdropLists_; }
    bool failed(NodeID node) const { return failed_[node]; }
    NodeID resolveSource(const std::shared_ptr<Layer> &source, NodeID consumer) const;
    NodeID resolveSourceUncached(const std::shared_ptr<Layer> &source, NodeID consumer) const;
    NodeID nodeID(const std::shared_ptr<Layer> &layer) const;
    /// The execution instance `node` composites into; `noNode` for the root.
    NodeID parentNode(NodeID node) const {
        return node < nodes_.size() ? nodes_[node].parent : noNode;
    }
    const auto &layers() const { return layers_; }
    const auto &filterSources() const { return filterSources_; }
    /// The render tree the snapshot's layers belong to under scene commits, which filter sources
    /// resolve against (`resolvedSourceLayers`); null when frames draw the model.
    void setRenderTree(const RenderTree *tree) { renderTree_ = tree; }
    const RenderTree *renderTree() const { return renderTree_; }
    const SceneComposition &composition() const { return composition_; }
    /// Why the node renders into a pass of its own; see `offscreenReason`.
    RenderPassReason passReason(NodeID node) const { return offscreenReason(nodes_.at(node), composition_.nodes.at(node)); }
    /// The preparation record of every node, in pre-order.
    const std::vector<SceneNode> &nodes() const { return nodes_; }
    bool compositionChanged() const { return compositionChanged_; }
    /// Monotonic count of dependency-graph rebuilds; renderers report the per-frame delta.
    uint64_t dependencyBuilds() const { return dependencyBuilds_; }

private:
/// `updateBackdrops` for a node of a layer drawing a vibrant colour matrix over its coverage.
void updateVibrantBackdrop(NodeID node, double renderScale);

/// The layers drawn inside a node, in the order its geometry includes them.
struct NodeChildren {
    NodeID background = noNode;
    NodeID source = noNode;
    std::vector<NodeID> sublayers;
    /// The layer's mask, prepared after the sublayers (`Layer::mask`).
    NodeID mask = noNode;
};

    struct PreviousTable;
    void clearNodeTable();
    void clearNodeRows();
    static NodeID subtreeEnd(const std::vector<NodeChildren> &table, NodeID node);
    /// Moves the rows of the table out, with the changes since it was built.
    PreviousTable takeNodeTable();
    /// Marks the nodes of `previous` that a rebuild prepares again.
    void findKeptSubtrees(PreviousTable &previous) const;
    /// `layer`'s node in the last table when it stood there under the same parent, outside of any replay.
    NodeID previousNode(const Layer &layer, NodeID parent) const;
    /// Appends the rows of `from`'s subtree in the last table under `parent`; returns its node.
    NodeID keepSubtree(NodeID from, NodeID parent);
    /// Notes a change of the source of a portal in a field as the portal's own when the portal has no replay to tell of it.
    void noteFieldSourceChanges();
    /// Whether something changed in what a field takes through the portal at `node`, which has no replay.
    bool fieldSourceChanged(NodeID node, std::vector<NodeID> &followed) const;
    /// Forgets the layers of `previous` that are not in this table.
    void forgetRemovedLayers(const PreviousTable &previous);
    /// The flags of `layer`'s node that the walk derives from the layer alone.
    /// `replay` is the placement of a portal's replay root.
    static SceneNode nodeFlags(const Layer &layer, NodeID parent, const ReplayPlacement *replay = nullptr);
    /// Whether `node`'s layer still has the children the table recorded.
    bool childrenMatch(NodeID node) const;
    /// Folds `node`'s content rect with its children's retained bounding boxes, as the walk does
    /// after the children. Returns the result without storing it.
    LayerGeometryResult localGeometry(NodeID node, ProjectionBounds contentRect, double renderScale) const;
    /// Rebuilds `filterSources_` from the table's layers.
    void collectFilterSources();
    void walkLayers(const std::shared_ptr<Layer> &root, const PrepareNodeContent &prepareContent, const FinishLayer &finishLayer, double renderScale);
    /// Whether a portal finds `source` at this point of the walk: an entered layer of any open
    /// replay scope, or a layer outside the walked tree.
    bool sourceEntered(const Layer &source) const;

    ProjectionBounds prepareLayer(
        const std::shared_ptr<Layer> &layer,
        NodeID parent,
        const PrepareNodeContent &prepareContent,
        const FinishLayer &finishLayer,
        double renderScale,
        const std::optional<ReplayPlacement> &replay = std::nullopt
    );
    /// The placement of the replay `portal` gives `source` (`portalReplayPlacement`) from the table's
    /// nodes up to `portal` and the source's placement: the source in `portal`'s replay scope, then in
    /// each enclosing scope, as `resolveSource` finds it, reached through the model's superlayers from
    /// that scope's root. `portal` and its ancestors must be in the table.
    ReplayPlacement replayPlacementForPortal(NodeID portal, const Layer &source) const;
    /// Recomputes every replay root's placement in pre-order; returns the replay roots whose placement
    /// changed (an ancestor, the source or its ancestors moved).
    std::vector<NodeID> updateReplayPlacements();
    struct CulledSubtrees {
        std::vector<bool> culled;
        std::vector<bool> hidden;
        std::vector<bool> layerHidden;
    };

    void updateSourceHiding();
    void updateConservativeComposition();
    /// What decides how a node's pixels are produced besides its own properties: its route and the flags
    /// that depend on what is around or below it, and the extent of a group whose edges depend on it.
    uint64_t routeSignature(NodeID node) const;
    /// Damages the nodes drawn another way than in the last frame. A group and a direct draw of the same
    /// layers round, clip and cover their edges differently, although no layer of theirs changed.
    void damageRouteChanges();
    void propagateOutputBackdrops();
    CulledSubtrees culledSubtrees(double threshold) const;
    void applyCompositionCulling(const CulledSubtrees &culled);
    /// Whether an entry that reads the destination (a backdrop, a layer output, a compositing mode
    /// other than source-over; not a group that holds one, which reads its own surface) reaches a corner of `node`'s rounded clip that two or more of its
    /// entries reach, under `composition`'s routes.
    bool readerReachesMaskedCorner(NodeID node, const SceneComposition &composition) const;
    /// Routes the rounded-clip containers whose masked corner a destination reader reaches in place
    /// (`SceneNode::masksCornersInPlace`).
    void admitCornerMasks(const std::vector<SourceBinding> &bindings);
    /// Marks the rounded-clip containers whose drawn parts each carry the rounded shape
    /// (`SceneNode::drawsOwnRoundedShapes`).
    void admitOwnRoundedShapes();
    /// Marks the lone backdrops whose mesh is drawn through their capture (`SceneNode::drawsBackdropMesh`,
    /// `drawsMeshThroughBackdrop`); every other node with a valid mesh is `meshed`.
    void admitBackdropMeshes();
    /// Whether `node` is drawn as a group because a sublayer blends inside it (`SceneNode::groupsBlending`).
    bool drawsBlendingGroup(NodeID node) const;
    /// Marks the nodes `drawsBlendingGroup` draws as groups (`SceneNode::groupsBlending`).
    void admitBlendingGroups();
    /// Marks rectilinear transforms whose accumulated scale returns from non-unit to `(1, 1)`
    /// (`SceneNode::restoresUnitScale`).
    void admitUnitScaleRestorations();

    BackdropLists backdropLists_;
    /// The states this update's backdrop nodes draw with, by node.
    std::vector<std::shared_ptr<BackdropState>> backdropStates_;
    uint32_t backdropSeed_ = 0;
    std::optional<BackdropUpdate> backdropUpdate_;
    DiagnosticGate portalGate_;
    DiagnosticGate dependencyGate_;
    bool recursivePortal_ = false;
    std::vector<OutputUse> outputUses_;
    bool hasReferences_ = false;
    std::vector<bool> replayRoots_;
    std::vector<std::optional<ReplayPlacement>> replayPlacements_;
    std::vector<bool> sourceHidden_;
    std::vector<bool> failed_;
    std::vector<NodeID> scopes_;
    std::vector<const Layer *> activeLayers_;
    /// The scopes the walk is in, the scene's (`noNode`) first; none outside a walk.
    std::vector<NodeID> openScopes_;
    /// Portals whose source the walk had not entered, by node: they replay nothing and hide nothing.
    std::vector<bool> unresolvedPortalSources_;
    std::vector<SceneNode> nodes_;
    std::vector<std::shared_ptr<Layer>> layers_;
    std::vector<FilterSource> filterSources_;
    const RenderTree *renderTree_ = nullptr;
    SceneComposition composition_;
    /// Retains the original dependency/failure semantics before visibility affects routing.
    SceneComposition conservativeComposition_;
    std::vector<bool> previousCulled_;
    std::vector<bool> previousHiddenCulled_;
    std::vector<bool> previousLayerHiddenCulled_;
    std::vector<bool> previousSourceHidden_;
    std::vector<bool> previousLive_;
    std::vector<RasterCacheState> rasterCacheStates_;
    std::vector<SceneNode> previousNodes_;
    std::vector<SourceBinding> previousBindings_;
    /// The failure flags the last dependency build saw on entry and left behind; a frame with
    /// the same nodes, bindings and entry flags reuses the build (and its resulting flags).
    std::vector<bool> previousFailedAtEntry_;
    std::vector<bool> previousFailedAfter_;
    bool dependenciesValid_ = false;
    struct ResolvedSourceKey {
        const Layer *source;
        NodeID consumer;
        bool operator==(const ResolvedSourceKey &) const = default;
    };
    struct ResolvedSourceKeyHash {
        size_t operator()(const ResolvedSourceKey &key) const noexcept {
            return std::hash<const void *>()(key.source) ^ (std::hash<NodeID>()(key.consumer) << 1);
        }
    };
    /// Source resolutions of this frame; resolution walks the scope chain over every node.
    mutable std::unordered_map<ResolvedSourceKey, NodeID, ResolvedSourceKeyHash> resolvedSources_;
    bool compositionChanged_ = false;
    /// The first node whose visibility, routing or dependencies may have changed this frame.
    NodeID firstCompositionChange_ = 0;
    uint64_t dependencyBuilds_ = 0;
    /// How each node was drawn in the last frame, as `routeSignature` packs it.
    std::vector<uint64_t> previousRoutes_;
    /// What decided how each node clipped its sublayers to round corners in the last frame.
    std::vector<uint16_t> previousRoundedClips_;
    /// For a node whose corners are clipped after its contents, whether it holds only plain layers, and which
    /// corners none, one or more of them reach (`FrameBuilder::clipEntriesToRoundedBounds`); zero for any other.
    uint16_t roundedClipSignature(NodeID node) const;
    /// The nodes this preparation computed again, when it kept the table.
    std::vector<NodeID> recomputedNodeList_;
    /// What the composition reads of each node's layer besides its flags, packed (`compositionInputs`).
    std::vector<uint16_t> compositionInputs_;
    /// This preparation changed nothing `updateConservativeComposition` reads, or nothing the culling
    /// after it reads either: `nodes_` and the composition are the last frame's.
    bool keepsConservativeComposition_ = false;
    bool keepsCulling_ = false;
    /// `nodes_` holds the flags the last `updateComposition` left.
    bool compositionCurrent_ = false;
    /// Corner masks were weighed against where the layers lie (`admitCornerMasks`).
    bool compositionReadsGeometry_ = false;
    bool compositionReadsMeshes_ = false;
    double previousCullThreshold_ = 0;
    /// The last frame's node of each node, when this frame rebuilt the table (`noNode`: it is new).
    std::vector<NodeID> rematchedNodes_;

    // The node table kept between frames. `walkNodes_`, `walkFailed_` and `walkHasReferences_`
    // are the walk's results before `updateComposition` adjusts them.
    std::vector<NodeChildren> children_;
    std::vector<LayerGeometryResult> geometry_;
    std::vector<SceneNode> walkNodes_;
    std::vector<bool> walkFailed_;
    bool walkHasReferences_ = false;
    std::vector<std::weak_ptr<Layer>> retainedLayers_;
    /// The nodes of a layer in the table that has the number `table`; an entry of another table holds none.
    struct Instances {
        NodeID first = noNode;
        uint64_t table = 0;
        /// All of them, when they are several.
        std::vector<NodeID> several;
    };
    using InstanceMap = std::unordered_map<const Layer *, Instances>;
    InstanceMap instances_;
    /// Each node's entry in `instances_`.
    std::vector<InstanceMap::value_type *> instanceEntries_;
    uint64_t table_ = 0;
    /// The last table while another is built from it.
    struct PreviousTable {
        /// Null for a layer that is gone, and for one whose row was kept.
        std::vector<std::shared_ptr<Layer>> layers;
        std::vector<std::weak_ptr<Layer>> retained;
        std::vector<SceneNode> nodes;
        std::vector<uint16_t> compositionInputs;
        std::vector<NodeChildren> children;
        std::vector<LayerGeometryResult> geometry;
        std::vector<std::optional<ReplayPlacement>> replayPlacements;
        std::vector<NodeID> scopes;
        std::vector<NodeID> fieldsAndPortals;
        std::vector<InstanceMap::value_type *> instanceEntries;
        uint64_t table = 0;
        /// Each node's change bits since that table.
        std::vector<uint8_t> changes;
        std::vector<PixelBounds> frameBounds;
        std::vector<ProjectionMatrix> frameTransforms;
        std::vector<double> sublayerSpreads;
        std::vector<NodeID> meshedAncestors;
        /// The nodes whose layer has several.
        std::vector<bool> replayed;
        /// The nodes to prepare again; the others are the roots of subtrees whose rows can be kept.
        std::vector<bool> walks;
        const KeptNodes *kept = nullptr;
        /// Each node's node in the new table, kept or prepared again under the same parent.
        std::vector<NodeID> next;
        /// Each new node's node here, likewise, and whether its row was kept.
        std::vector<NodeID> last;
        std::vector<bool> keeps;

        const Layer *parentLayer(NodeID node) const {
            const NodeID parent = nodes[node].parent;
            return parent == noNode ? nullptr : layers[parent].get();
        }
    };
    PreviousTable *previousTable_ = nullptr;

    std::unordered_set<const Layer *> omittedLayers_;
    /// Hidden layers with as many sublayers as the omitted ones, that something outside them reads.
    std::unordered_set<const Layer *> readHiddenLayers_;
    /// Something reads a layer that is not in the tree, and may enter it anywhere.
    bool readsOutsideTree_ = false;
    /// Decides `omittedLayers_` from the tree, and marks the parents of the layers that enter or leave it as changed.
    void updateOmittedLayers(const Layer &root);
    /// Tells who keeps results by node that an omitted layer leaves the table, if it was in the last one.
    void omitLayer(const Layer &layer);
    /// The omitted layer that `layer` is or is in, or null.
    const Layer *omittedLayerAbove(const Layer &layer) const;
    /// Whether a field reads other layers than its own.
    bool fieldsReadSources_ = false;
    /// Whether `layer` reads one in an omitted layer, or an omitted one below what it reads when a field reads it.
    bool readsOmittedLayer(const Layer &layer, bool inField);
    /// Calls `visit` with each layer that `layer` reads: its filters', its output's and its portal's sources.
    template <typename Visit> void forEachSource(const Layer &layer, const Visit &visit) const;
    /// Nodes whose content is another layer's output: its size follows the source, whose changes
    /// are not delivered as changes of the consumer.
    std::vector<NodeID> outputContentNodes_;
    std::vector<NodeID> fieldAndPortalNodes_;
    /// The output content nodes prepared again only because their content is another layer's output
    /// (`outputContentNodes_`), not because they changed: damaged only when their source's subtree is.
    std::vector<bool> outputOnlyChanges_;
    std::unordered_map<const Layer *, uint8_t> pendingChanges_;
    bool rebuildPending_ = true;
    bool tableRetained_ = false;
    const Layer *retainedRoot_ = nullptr;
    double retainedScale_ = 0;
    size_t recomputedNodes_ = 0;
    std::vector<PixelBounds> frameBounds_;
    std::vector<ProjectionMatrix> frameTransforms_;
    /// The frame pixels a change below a node spreads by: its ancestors' and its own filter and
    /// shadow reach. A node's own reach is already in its drawn extent; its sublayers add it.
    std::vector<double> sublayerSpreads_;
    /// The meshed node a node is drawn in, itself included; none outside a mesh.
    std::vector<NodeID> meshedAncestors_;

    struct BackdropDamage {
        NodeID node;
        PixelBounds bounds;
    };

    std::vector<BackdropDamage> backdropDamage_;

    /// Earliest paint that can change with an instance, including masks, shared sources and replay.
    std::vector<NodeID> firstAffectedDraws_;

    void updateBackdropDrawOrder();

    bool sharedBackdropInputUnchanged(const BackdropRecord &record, const void *target) const;

    ProjectionMatrix backdropTransform(NodeID node, double renderScale) const;

    /// What tells a layer that only moved from one that draws something else: both report a layout change.
    struct LayerShape {
        uint64_t localRevision = 0;
        Rect bounds;
        CornerRadii radii;
        CornerCurve curve = CornerCurve::Circular;
        bool allowsGroupBlending = false;
        /// The color of a layer that fills its bounds with one (`ShapeLayer::uniformFillColor`).
        std::optional<Color> fill;
    };
    struct RemovedNode {
        PixelBounds bounds;
        /// The closest layer above it that is still in the tree.
        NodeID ancestor = 0;
    };
    /// Where the last frame drew its nodes, for `frameMove`; none when nothing that holds others moved.
    struct PreviousFrame {
        std::vector<PixelBounds> bounds;
        std::vector<ProjectionMatrix> transforms;
        /// The last frame's node of each node (`noNode`: it is new); empty when the table was kept.
        std::vector<NodeID> matches;
        /// Each node's change bits, `redrawn` among them for a node to draw again whatever they say.
        std::vector<uint8_t> changes;
        std::vector<RemovedNode> removed;
    };
    static constexpr uint8_t redrawn = 0x80;
    std::optional<PreviousFrame> previousFrame_;
    /// By node of the last frame until `releaseFrame`.
    std::vector<LayerShape> shapes_;
    /// The last frame's node of each node whose row a rebuild kept (`noNode`: it did not); empty if it kept none.
    std::vector<NodeID> keptShapes_;
    bool shapesComplete_ = false;
    static LayerShape layerShape(const Layer &layer);
    void keepLayerShapes();

    DamageRegion damage_;
    bool fullDamage_ = true;
    bool wholeFrameInvalidated_ = false;
    PixelBounds frameExtent_;
    /// Recomputes every node's frame bounds from the node table and its geometry.
    /// With `stale`, only of the nodes it marks and of what follows from them; every other node keeps its own.
    void updateFrameBounds(const Layer &root, double renderScale, const std::vector<bool> *stale = nullptr);
    /// One node's, after its ancestors'.
    void updateFrameBounds(NodeID node, Point rootOrigin, double renderScale);
    /// The damage of a frame whose node table was rebuilt: the whole frame.
    void damageWholeFrame(const Layer &root, double renderScale);
    /// The damage of a frame prepared from the retained table: `changes` holds each node's change
    /// bits, `previousBounds` the frame bounds before this preparation.
    void damageChangedNodes(const std::vector<uint8_t> &changes, const std::vector<PixelBounds> &previousBounds);
};

/// `LIGHTMORPH_SCENE_FULL_REBUILD=1` rebuilds the node table every frame.
bool sceneFullRebuildRequested();

/// Whether frames leave out the hidden layers that nothing reads (`SceneSnapshot::omittedLayers`). On unless
/// `LIGHTMORPH_OMIT_HIDDEN=0`; tests compare both.
bool hiddenLayerOmissionEnabled();
void setHiddenLayerOmissionEnabled(bool enabled);

/// `LIGHTMORPH_SCENE_VERIFY=1` compares every incremental preparation with a full walk.
bool sceneVerificationEnabled();

void setSceneVerificationEnabled(bool enabled);

/// Differences scene verification found in this process; tests require it to stay zero.
uint64_t sceneVerificationFailures();

void recordSceneVerificationFailures(uint64_t count);

} // namespace lightmorph::rendering
