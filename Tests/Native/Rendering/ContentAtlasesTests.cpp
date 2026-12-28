//
//  Created by ktiays on 2026/11/9.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Rendering/ContentAtlases.h"
#include "Rendering/SurfaceRegistry.h"
#include "Support/TestSupport.h"
#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace lightmorph::rendering;
using lightmorph::Rect;
using lightmorph::Size;

namespace {

/// A content's facts as the test sets them.
struct Facts {
    Size rasterSize;
    bool rendersRegions = false;
};

/// Records what the atlases ask the backend to execute; every rasterization succeeds unless
/// `rasterizes` is false, and allocations fail beyond `allocationLimit` texels per side.
class RecordingContents final : public ContentBackend {
public:
    std::map<const void *, Facts> facts;
    std::vector<std::string> calls;
    bool rasterizes = true;
    bool overwritesFullSlot = false;
    size_t allocationLimit = 1 << 20;
    SurfaceRegistry registry;

    ContentHandle make(Size rasterSize, bool rendersRegions = false) {
        auto content = std::make_shared<int>(0);
        facts[content.get()] = {rasterSize, rendersRegions};
        return content;
    }

    ContentHandle contentForLayer(const std::shared_ptr<lightmorph::Layer> &) override { return nullptr; }
    Size preparedSize(const ContentHandle &content, double) override { return facts.at(content.get()).rasterSize; }
    Size preparedRasterSize(const ContentHandle &content, double) override { return facts.at(content.get()).rasterSize; }
    std::optional<lightmorph::Color> prepareSolidFill(const ContentHandle &) override { return std::nullopt; }
    bool isImageContent(const ContentHandle &) override { return false; }
    bool requiresHighPrecisionTexture(const ContentHandle &) override { return false; }
    bool rendersRegions(const ContentHandle &content) override { return facts.at(content.get()).rendersRegions; }
    lightmorph::RenderState preparationState(const ContentHandle &) override { return lightmorph::RenderState::Ready; }
    bool rendersOpaque(const ContentHandle &) override { return false; }
    SurfaceRef standaloneSurface(const ContentHandle &, Size, const lightmorph::RenderContext &) override { return nullptr; }
    SurfaceRef acquireContentSurface(size_t, size_t, lightmorph::PixelFormat) override { return nullptr; }
    bool drawEncodedContent(const ContentHandle &, const lightmorph::rendering::EncodedContentDraw &) override { return false; }
    SurfaceRef allocateContentSurface(AtlasKind, size_t width, size_t height) override {
        calls.push_back("allocate " + std::to_string(width) + "x" + std::to_string(height));
        if (width > allocationLimit || height > allocationLimit) {
            return nullptr;
        }
        SurfaceDescription description;
        description.requestedWidth = description.allocatedWidth = width;
        description.requestedHeight = description.allocatedHeight = height;
        description.lifetime = SurfaceLifetime::persistent;
        return registry.add(description, std::make_shared<int>(0));
    }
    void clearRects(const SurfaceRef &, const std::vector<Rect> &rects) override {
        calls.push_back("clear " + std::to_string(rects.size()));
    }
    bool overwritesFullAtlasSlot(const ContentHandle &) const override { return overwritesFullSlot; }
    void copyContents(std::vector<BlitStep> copies) override {
        for (const BlitStep &copy : copies) {
            CHECK(isValidBlitStep(copy));
            calls.push_back("copy");
        }
    }
    bool moveWindowPixels(const SurfaceRef &, const SurfaceRef &, const Rect &, const Rect &, const Rect &) override {
        calls.push_back("move");
        return true;
    }
    void beginAtlasUpdate() override {}
    void endAtlasUpdate() override {
        // The batch's completions run when it is encoded.
        for (auto &completion : pending_) {
            completion(rasterizes);
        }
        pending_.clear();
    }
    void rasterize(const ContentHandle &, const SurfaceRef &, const Rect &targetRect, const std::optional<Rect> &region, std::function<void(bool)> completion) override {
        calls.push_back("rasterize " + std::to_string((int)targetRect.size.width) + "x" + std::to_string((int)targetRect.size.height) +
            (region ? " region" : ""));
        pending_.push_back(std::move(completion));
    }
    void retireSurface(const SurfaceRef &) override { calls.push_back("retire"); }
    void traceAtlasRefresh(const ContentHandle &, const AtlasSlot &, const AtlasSlotRequest &, bool, bool) override {}

    size_t count(const std::string &prefix) const {
        size_t result = 0;
        for (const auto &call : calls) {
            result += call.rfind(prefix, 0) == 0 ? 1 : 0;
        }
        return result;
    }

private:
    std::vector<std::function<void(bool)>> pending_;
};

/// One frame's update with `contents` drawn and admitted.
void update(ContentAtlases &atlases, RecordingContents &backend, const std::vector<ContentHandle> &contents) {
    backend.calls.clear();
    atlases.beginFrameDirty();
    atlases.beginFrame();
    for (const auto &content : contents) {
        atlases.frameContents().push_back(content);
        atlases.atlasContents().insert(content.get());
    }
    atlases.update(1, 8192, nullptr, backend);
}

const AtlasSlot *sharedSlot(const ContentAtlases &atlases, const ContentHandle &content) {
    const auto &atlas = atlases.atlas(AtlasKind::ColorLow);
    const auto found = atlas.indices.find(content);
    return found == atlas.indices.end() ? nullptr : &atlas.slots[found->second];
}

// A small content takes a shared slot in a new atlas and is rasterized once; the next frame keeps
// it; an invalidation rasterizes it again in place.
void sharedSlotIsKeptUntilInvalidated() {
    ContentAtlases atlases;
    RecordingContents backend;
    const auto content = backend.make({40, 30});
    update(atlases, backend, {content});
    CHECK(backend.count("allocate") == 1);
    CHECK(backend.count("rasterize") == 1);
    const auto *slot = sharedSlot(atlases, content);
    CHECK(slot && slot->valid && slot->contentSize.width == 40);
    update(atlases, backend, {content});
    CHECK(backend.calls.empty());
    atlases.noteDirty(content);
    update(atlases, backend, {content});
    CHECK(backend.count("allocate") == 0 && backend.count("rasterize") == 1);
    CHECK(sharedSlot(atlases, content)->valid);
}

// A content no longer drawn keeps its slot; a failed rasterization leaves the slot invalid and the
// content pending for the next frame.
void undrawnContentKeepsItsSlot() {
    ContentAtlases atlases;
    RecordingContents backend;
    const auto drawn = backend.make({40, 30});
    const auto other = backend.make({20, 20});
    update(atlases, backend, {drawn, other});
    backend.calls.clear();
    atlases.beginFrameDirty();
    atlases.beginFrame();
    atlases.frameContents() = {drawn, other};
    atlases.atlasContents().insert(drawn.get());
    atlases.update(1, 8192, nullptr, backend);
    CHECK(backend.calls.empty());
    CHECK(sharedSlot(atlases, other) && sharedSlot(atlases, other)->valid);
    backend.rasterizes = false;
    atlases.noteDirty(drawn);
    update(atlases, backend, {drawn});
    CHECK(!sharedSlot(atlases, drawn)->valid);
    backend.rasterizes = true;
    update(atlases, backend, {drawn});
    CHECK(backend.count("rasterize") == 1 && sharedSlot(atlases, drawn)->valid);
}

// Contents that the window hides keep their slots up to a limit, counted when another content takes one. Past it,
// those drawn longest ago leave until half is left; one that shows never does, though the frame leaves it out.
void hiddenContentsLeaveOldestFirst() {
    ContentAtlases atlases;
    RecordingContents backend;
    const std::vector<ContentHandle> pictures{
        backend.make({500, 500}), backend.make({500, 500}), backend.make({500, 500}), backend.make({500, 500})};
    const auto small = backend.make({40, 30});
    HiddenContents hidden;
    hidden.texels = 2 * 500 * 500 + 40 * 30;
    hidden.collectShown = [&](PointerSet &shown) { shown.insert(pictures[0].get()); };
    const auto draw = [&](const ContentHandle &drawn) {
        backend.calls.clear();
        atlases.beginFrameDirty();
        atlases.beginFrame();
        atlases.frameContents() = pictures;
        atlases.frameContents().push_back(small);
        atlases.atlasContents().insert(drawn.get());
        atlases.update(1, 8192, nullptr, backend, hidden);
    };
    const auto &atlas = atlases.atlas(AtlasKind::ColorLow);
    const auto holds = [&](size_t index) { return atlas.dedicated.contains(pictures[index]); };
    draw(small);
    for (const auto &picture : pictures) {
        draw(picture);
    }
    CHECK(holds(0) && holds(1) && holds(2) && holds(3));
    draw(pictures[3]);
    // The first one shows, and the two others fit.
    CHECK(holds(0) && holds(1) && holds(2) && holds(3) && backend.calls.empty());
    hidden.texels = 500 * 500;
    draw(pictures[3]);
    CHECK(holds(1) && holds(2));
    const auto added = backend.make({450, 450});
    atlases.beginFrameDirty();
    atlases.beginFrame();
    atlases.frameContents() = pictures;
    atlases.frameContents().push_back(added);
    atlases.atlasContents().insert(added.get());
    atlases.update(1, 8192, nullptr, backend, hidden);
    draw(pictures[3]);
    CHECK(holds(0) && !holds(1) && !holds(2) && holds(3));
    // Drawn again, it takes a slot again.
    draw(pictures[1]);
    CHECK(holds(1) && atlas.dedicated.at(pictures[1]).slot.valid && backend.count("rasterize") == 1);
}

// Contents that outgrow the atlas move it to a larger one: the old one is copied and retired, and
// only the new content is rasterized.
void atlasGrowsKeepingItsSlots() {
    ContentAtlases atlases;
    RecordingContents backend;
    const auto first = backend.make({300, 300});
    update(atlases, backend, {first});
    const size_t firstSize = atlases.atlas(AtlasKind::ColorLow).surface->description().allocatedWidth;
    const auto second = backend.make({350, 350});
    update(atlases, backend, {first, second});
    const auto &atlas = atlases.atlas(AtlasKind::ColorLow);
    CHECK(atlas.surface->description().allocatedWidth > firstSize);
    CHECK(backend.count("copy") == 1 && backend.count("retire") == 1);
    CHECK(backend.count("rasterize") == 1);
    CHECK(sharedSlot(atlases, first)->valid && sharedSlot(atlases, second)->valid);
}

// Contents that no longer fill an atlas are packed again into a smaller one: the slots that stay move
// there with their pixels, and only what is new or invalidated is rasterized. When that frame is not
// submitted nothing was moved, so every slot is rasterized again.
void packingAgainMovesTheSlots() {
    ContentAtlases atlases;
    RecordingContents backend;
    const auto first = backend.make({100, 60});
    const auto second = backend.make({50, 50});
    const auto large = backend.make({350, 350});
    update(atlases, backend, {large, first, second});
    const auto &atlas = atlases.atlas(AtlasKind::ColorLow);
    const size_t size = atlas.surface->description().allocatedWidth;
    const Rect before = sharedSlot(atlases, first)->rect;
    const auto added = backend.make({20, 20});
    atlases.noteDirty(second);
    update(atlases, backend, {first, second, added});
    CHECK(atlas.surface->description().allocatedWidth < size);
    CHECK(!(sharedSlot(atlases, first)->rect == before));
    CHECK(backend.count("copy") == 2);
    CHECK(backend.count("rasterize") == 2 && backend.count("rasterize 100x60") == 0);
    for (const auto &content : {first, second, added}) {
        CHECK(sharedSlot(atlases, content)->valid);
    }
    atlases.restoreFrameDirty();
    update(atlases, backend, {first, second, added});
    CHECK(backend.count("rasterize") == 3 && backend.count("copy") == 0);
}

// A content too large for the shared atlas takes a dedicated surface of its slot size; one that
// renders by region takes a window over what its draws read, and a moved window keeps the pixels
// both hold and rasterizes only the bands it adds.
void largeContentsTakeDedicatedSurfaces() {
    ContentAtlases atlases;
    RecordingContents backend;
    const auto whole = backend.make({5000, 100});
    // One that a few of would fill the atlas is rendered whole, even if it renders by region.
    const auto photograph = backend.make({1920, 1280}, true);
    update(atlases, backend, {photograph});
    CHECK(backend.count("rasterize 1920x1280") == 1 && backend.count("allocate") == 1);
    CHECK(!sharedSlot(atlases, photograph));
    update(atlases, backend, {whole});
    const auto &atlas = atlases.atlas(AtlasKind::ColorLow);
    CHECK(atlas.dedicated.count(whole) == 1 && atlas.dedicated.at(whole).slot.valid);
    CHECK(backend.count("rasterize") == 1);

    const auto regional = backend.make({20000, 200}, true);
    backend.calls.clear();
    atlases.beginFrameDirty();
    atlases.beginFrame();
    atlases.frameContents() = {regional};
    atlases.atlasContents().insert(regional.get());
    atlases.contentRegions()[regional] = Rect{100, 0, 500, 200};
    atlases.update(1, 8192, nullptr, backend);
    const auto &window = atlas.dedicated.at(regional).window;
    CHECK(window.size.width < 20000 && window.origin.x <= 100 && window.origin.x + window.size.width >= 600);
    CHECK(backend.count("rasterize") == 1);
    CHECK(std::find_if(backend.calls.begin(), backend.calls.end(), [](const std::string &call) {
        return call.find("region") != std::string::npos;
    }) != backend.calls.end());
    // The whole content, not drawn this frame and not admitted, drops its surface.
    CHECK(backend.count("retire") == 1);

    // The draws move beyond the window: it moves, keeping the overlap.
    backend.calls.clear();
    atlases.beginFrameDirty();
    atlases.beginFrame();
    atlases.frameContents() = {regional};
    atlases.atlasContents().insert(regional.get());
    atlases.contentRegions()[regional] = Rect{window.origin.x + window.size.width - 100, 0, 500, 200};
    atlases.update(1, 8192, nullptr, backend);
    CHECK(backend.count("move") == 1);
    CHECK(backend.count("rasterize") >= 1);
    CHECK(atlas.dedicated.at(regional).slot.valid);
}

// A dedicated surface that cannot be allocated leaves its content undrawn and retried.
void failedDedicatedAllocationRetries() {
    ContentAtlases atlases;
    RecordingContents backend;
    backend.allocationLimit = 4096;
    const auto huge = backend.make({6000, 100});
    update(atlases, backend, {huge});
    CHECK(atlases.atlas(AtlasKind::ColorLow).dedicated.count(huge) == 0);
    CHECK(backend.count("rasterize") == 0);
    backend.allocationLimit = 1 << 20;
    update(atlases, backend, {huge});
    CHECK(atlases.atlas(AtlasKind::ColorLow).dedicated.count(huge) == 1);
}

// Reusing free space in the same atlas skips zero clears when rasterization overwrites the whole slot.
void fullOverwriteSkipsReusedSlotClears() {
    ContentAtlases atlases;
    RecordingContents backend;
    backend.overwritesFullSlot = true;
    const auto first = backend.make({100, 100});
    const auto second = backend.make({100, 100});
    const auto third = backend.make({100, 100});
    const auto fourth = backend.make({100, 100});
    update(atlases, backend, {first, second});
    CHECK(backend.count("allocate") == 1);
    update(atlases, backend, {first, third});
    CHECK(backend.count("allocate") == 0);
    CHECK(backend.count("clear") == 0);
    CHECK(backend.count("rasterize") == 1);

    backend.overwritesFullSlot = false;
    update(atlases, backend, {first, fourth});
    CHECK(backend.count("allocate") == 0);
    CHECK(backend.count("clear") == 1);
    CHECK(backend.count("rasterize") == 1);
}

} // namespace

int main() {
    return lightmorphtest::runTests({
        {"sharedSlotIsKeptUntilInvalidated", sharedSlotIsKeptUntilInvalidated},
        {"undrawnContentKeepsItsSlot", undrawnContentKeepsItsSlot},
        {"hiddenContentsLeaveOldestFirst", hiddenContentsLeaveOldestFirst},
        {"atlasGrowsKeepingItsSlots", atlasGrowsKeepingItsSlots},
        {"packingAgainMovesTheSlots", packingAgainMovesTheSlots},
        {"largeContentsTakeDedicatedSurfaces", largeContentsTakeDedicatedSurfaces},
        {"failedDedicatedAllocationRetries", failedDedicatedAllocationRetries},
        {"fullOverwriteSkipsReusedSlotClears", fullOverwriteSkipsReusedSlotClears},
    });
}
