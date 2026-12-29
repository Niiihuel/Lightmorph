//
//  Created by ktiays on 2026/9/22.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Rendering/TexturePoolStorage.h"
#include "Support/TestSupport.h"
#include <memory>

namespace {
using Resource = std::shared_ptr<uint64_t>;
using Storage = lightmorph::rendering::TexturePoolStorage<Resource>;

Resource allocate(lightmorph::rendering::TexturePoolKey key) {
    return std::make_shared<uint64_t>(key.width * key.height * 8);
}
uint64_t bytes(const Resource &resource) {
    return *resource;
}

void accounting() {
    Storage storage;
    auto metrics = std::make_shared<lightmorph::FrameMetrics>();
    storage.setFrameMetrics(metrics);
    const auto a = storage.acquire({100, 100, 1, 1}, allocate, bytes);
    const auto b = storage.acquire({100, 100, 1, 1}, allocate, bytes);
    // 100 rounds up to the 64-pixel grid: 128 * 128 * 8 bytes each.
    const uint64_t each = 128 * 128 * 8;
    CHECK(storage.residentBytes() == 2 * each);
    CHECK(storage.inUseBytes() == 2 * each);
    CHECK(storage.peakInUseBytes() == 2 * each);
    CHECK(storage.peakResidentBytes() == 2 * each);
    CHECK(metrics->poolAllocations == 2 && metrics->poolAllocatedBytes == 2 * each);
    storage.release({128, 128, 1, 1}, a);
    CHECK(storage.inUseBytes() == each);
    CHECK(storage.peakInUseBytes() == 2 * each);
    const auto c = storage.acquire({64, 64, 1, 1}, allocate, bytes);
    CHECK(metrics->poolHits == 0 && storage.residentBytes() == 2 * each + 64 * 64 * 8);
    CHECK(storage.peakResidentBytes() == storage.residentBytes());
    CHECK(storage.removeForPersistentUse({128, 128, 1, 1}, b));
    CHECK(storage.residentBytes() == each + 64 * 64 * 8);
    CHECK(storage.inUseBytes() == 64 * 64 * 8);
    const auto cleanup = storage.endFrame();
    CHECK(cleanup.evictedTextures == 0 && cleanup.evictedBytes == 0);
    CHECK(cleanup.idleBytes == storage.residentBytes());
    CHECK(storage.inUseBytes() == 0);
    // A new frame restarts the peaks from the current state.
    storage.setFrameMetrics(metrics);
    CHECK(storage.peakInUseBytes() == 0 && storage.peakResidentBytes() == storage.residentBytes());
    const auto d = storage.acquire({100, 100, 1, 1}, allocate, bytes);
    CHECK(d == a && metrics->poolHits == 1);
    CHECK(storage.inUseBytes() == each && storage.peakInUseBytes() == each);
    (void)c;
}

void idleEviction() {
    Storage storage;
    const auto a = storage.acquire({32, 32, 1, 1}, allocate, bytes);
    // Used in frame 0 and never again: released with a four-frame countdown,
    // it survives the collects of frames 0 to 2 and is freed at the end of frame 3.
    for (size_t frame = 0; frame + 1 < Storage::kFreeLifetimeFrames; ++frame) {
        CHECK(storage.endFrame().evictedTextures == 0);
    }
    const auto cleanup = storage.endFrame();
    CHECK(cleanup.evictedTextures == 1 && cleanup.evictedBytes == 64 * 64 * 8);
    CHECK(cleanup.idleBytes == 0 && storage.residentBytes() == 0 && storage.count() == 0);
    (void)a;
}

void boundedIdleReserve() {
    Storage storage;
    const auto small = storage.acquire({64, 64, 1, 1}, allocate, bytes);
    storage.endFrame();
    const auto large = storage.acquire({128, 128, 1, 1}, allocate, bytes);
    const uint64_t reserve = 128 * 128 * 8;
    for (size_t i = 0; i < Storage::kFreeLifetimeFrames; ++i) {
        storage.endFrame(reserve);
    }
    CHECK(storage.count() == 1 && storage.residentBytes() == reserve);
    CHECK(storage.acquire({128, 128, 1, 1}, allocate, bytes) == large);
    for (size_t i = 0; i < 32; ++i) {
        storage.endFrame(reserve);
    }
    CHECK(storage.count() == 0);
    (void)small;
}

void visit() {
    Storage storage;
    storage.acquire({32, 32, 1, 1}, allocate, bytes);
    storage.acquire({32, 32, 1, 1}, allocate, bytes);
    storage.release({64, 32, 1, 1}, storage.acquire({64, 32, 1, 1}, allocate, bytes));
    size_t keys = 0, textures = 0, inUse = 0;
    storage.visitClasses([&](const lightmorph::rendering::TexturePoolClass &, size_t count, size_t used, uint64_t) {
        ++keys;
        textures += count;
        inUse += used;
    });
    CHECK(keys == 1 && textures == 3 && inUse == 2);
    storage.purge();
    CHECK(storage.residentBytes() == 0 && storage.count() == 0);
}

void budgetAndBestFit() {
    Storage storage;
    auto metrics = std::make_shared<lightmorph::FrameMetrics>();
    storage.setFrameMetrics(metrics);
    const uint64_t slot = 128 * 128 * 8;
    storage.setByteBudget(3 * slot);
    // Four checked-out textures exceed the budget: nothing free can be evicted, the frame keeps
    // allocating, and the overrun is reported.
    std::vector<Resource> held;
    for (int i = 0; i < 4; ++i) {
        held.push_back(storage.acquire({100, 100, 1, 1}, allocate, bytes));
    }
    CHECK(storage.residentBytes() == 4 * slot);
    CHECK(storage.budgetOverrunBytes() == slot);
    CHECK(metrics->poolEvictions == 0);
    // At frame end every texture is returned. The frame needed four slots at once, so the pool
    // keeps that working set instead of evicting what the next frame would allocate again.
    auto cleanup = storage.endFrame();
    CHECK(cleanup.evictedTextures == 0);
    CHECK(storage.workingSetBytes() == 4 * slot && storage.trimTargetBytes() == 4 * slot);
    CHECK(cleanup.idleBytes == 4 * slot);
    // Entries no later frame uses age out with the free lifetime, budget or not: the end of
    // frame 0 above was the first collect, frames 1 and 2 keep them, frame 3's end frees them.
    held.clear();
    for (size_t frame = 1; frame + 1 < Storage::kFreeLifetimeFrames; ++frame) {
        cleanup = storage.endFrame();
        CHECK(cleanup.evictedTextures == 0);
    }
    cleanup = storage.endFrame();
    CHECK(cleanup.evictedTextures == 4 && cleanup.evictedBytes == 4 * slot);
    CHECK(cleanup.idleBytes == 0 && storage.residentBytes() == 0);
    storage.setFrameMetrics(metrics);
    const auto big = storage.acquire({300, 300, 1, 1}, allocate, bytes);
    const uint64_t bigBytes = 320 * 320 * 8;
    CHECK(*big == bigBytes && storage.residentBytes() == bigBytes);
    storage.release({320, 320, 1, 1}, big);
    // Best fit: a smaller request reuses the larger free texture only within the waste cap.
    const auto medium = storage.acquire({260, 260, 1, 1}, allocate, bytes);
    CHECK(medium == big);
    storage.release({320, 320, 1, 1}, medium);
    const auto small = storage.acquire({64, 64, 1, 1}, allocate, bytes);
    CHECK(small != big);
    // Mipmapped requests are exact and never substitute.
    const auto mip = storage.acquire({70, 70, 1, 1, true, false}, allocate, bytes);
    CHECK(*mip == 70 * 70 * 8);
    CHECK(mip != big && mip != small);
    const auto mipAgain = storage.acquire({70, 70, 1, 1, true, false}, allocate, bytes);
    CHECK(mipAgain != mip);
    storage.release({70, 70, 1, 1, true, false}, mip);
    const auto mipReuse = storage.acquire({70, 70, 1, 1, true, false}, allocate, bytes);
    CHECK(mipReuse == mip);
    const auto plain = storage.acquire({70, 70, 1, 1}, allocate, bytes);
    CHECK(plain != mip && plain != mipAgain);
    (void)held;
}

/// A size that an animation leaves behind makes room for the next one where dropping it gives its memory back at once;
/// what this frame has used stays, and a frame that finds all it asks for drops nothing.
void outgrownSizesMakeRoom() {
    for (const bool reclaims : {false, true}) {
        Storage storage;
        storage.setRetainsEvictedUntilEndFrame(!reclaims);
        const auto draw = [&](size_t side) {
            const auto first = storage.acquire({side, side, 1, 1}, allocate, bytes);
            const auto second = storage.acquire({side, side, 1, 1}, allocate, bytes);
            storage.release({side, side, 1, 1}, first);
            storage.release({side, side, 1, 1}, second);
            const size_t held = storage.count();
            storage.endFrame();
            return held;
        };
        CHECK(draw(1024) == 2);
        CHECK(draw(1024) == 2);
        CHECK(draw(2048) == (reclaims ? 2 : 4));
        CHECK(draw(2048) == (reclaims ? 2 : 4));
    }
}

/// An entry released earlier in the frame is what a later pass of the same frame reuses: an
/// acquire that must make room evicts older frames' entries, never this frame's, and a later
/// request of that size gets the same entry back.
void midFrameReleaseSurvivesAcquireEviction() {
    Storage storage;
    auto metrics = std::make_shared<lightmorph::FrameMetrics>();
    storage.setFrameMetrics(metrics);
    const uint64_t slot = 128 * 128 * 8;
    storage.setByteBudget(2 * slot);
    // Frame 0 leaves two idle slots of an older size; four more frames age them out of the
    // working-set window (entries inside it are protected from eviction on a miss).
    storage.release({64, 64, 1, 1}, storage.acquire({64, 64, 1, 1}, allocate, bytes));
    storage.release({64, 64, 1, 1}, storage.acquire({64, 64, 1, 1}, allocate, bytes));
    for (int frame = 0; frame < 5; ++frame) {
        storage.endFrame();
    }
    storage.setFrameMetrics(metrics);
    // Frame 1: a slot is used and released, then a different size pushes the pool over the target.
    const auto a = storage.acquire({100, 100, 1, 1}, allocate, bytes);
    storage.release({100, 100, 1, 1}, a);
    const auto b = storage.acquire({200, 200, 1, 1}, allocate, bytes);   // another bucket
    CHECK(b != a);
    CHECK(metrics->poolEvictions >= 1);
    metrics->poolHits = 0;
    const auto again = storage.acquire({100, 100, 1, 1}, allocate, bytes);
    CHECK(again == a && metrics->poolHits == 1);
    storage.release({100, 100, 1, 1}, again);
    storage.release({200, 200, 1, 1}, b);
    // Frame end trims to the capped working set; which of the two goes first is not specified.
    const auto cleanup = storage.endFrame();
    CHECK(storage.residentBytes() <= storage.trimTargetBytes());
    (void)cleanup;
}

void lruEvictionOrder() {
    Storage storage;
    // 32 rounds up to the 64-pixel allocation grid.
    const uint64_t slot = 64 * 64 * 8;
    const auto a = storage.acquire({32, 32, 1, 1}, allocate, bytes);
    storage.endFrame();
    const auto b = storage.acquire({32, 32, 1, 1}, allocate, bytes);
    CHECK(b == a);
    const auto c = storage.acquire({32, 32, 1, 1}, allocate, bytes);
    storage.endFrame();
    // `a` was used in frame 1, `c` in frame 1 as well; touch `a` again so `c` is the oldest.
    const auto d = storage.acquire({32, 32, 1, 1}, allocate, bytes);
    CHECK(d == a || d == c);
    storage.endFrame();
    storage.setByteBudget(slot);
    // The window still remembers a frame that used two slots; after it expires the older entry goes.
    Storage::EndFrameStatistics cleanup;
    for (int frame = 0; frame < 5; ++frame) {
        cleanup = storage.endFrame();
        if (cleanup.evictedTextures) {
            break;
        }
    }
    CHECK(cleanup.evictedTextures == 1 && storage.residentBytes() == slot);
    CHECK(cleanup.evicted.front() != d);
}

void tieredBucketingAndExpandedBestFit() {
    CHECK(lightmorph::rendering::pooledTextureDimension(0) == 0);
    CHECK(lightmorph::rendering::pooledTextureDimension(300) == 320);
    CHECK(lightmorph::rendering::pooledTextureDimension(512) == 512);
    CHECK(lightmorph::rendering::pooledTextureDimension(513) == 640);
    CHECK(lightmorph::rendering::pooledTextureDimension(1025) == 1152);
    CHECK(lightmorph::rendering::pooledTextureDimension(2049) == 2304);

    Storage storage;
    auto metrics = std::make_shared<lightmorph::FrameMetrics>();
    storage.setFrameMetrics(metrics);
    const auto large = storage.acquire({520, 780, 1, 1}, allocate, bytes);
    // 520->640, 780->896.
    CHECK(*large == 640ull * 896ull * 8ull);
    storage.release({640, 896, 1, 1}, large);
    // 450->512, 600->640 -> area 327680; 573440 / 327680 = 1.75 <= 2.25 -> reuses large.
    const auto reused = storage.acquire({450, 600, 1, 1}, allocate, bytes);
    CHECK(reused == large && metrics->poolHits == 1);
}

void mipmappedRequestsThatFillAPart() {
    Storage storage;
    const auto acquire = [&](size_t width, size_t height, bool fillsPart) {
        return storage.acquire({width, height, 1, 1, true}, allocate, bytes, false, false, fillsPart);
    };
    // Exact, as mipmaps made by the hardware want it, and with levels that do not halve as those of a part do.
    const auto uneven = acquire(700, 300, false);
    CHECK(*uneven == 700ull * 300ull * 8ull);
    storage.release({700, 300, 1, 1, true}, uneven);
    // 576->640, 256: the uneven one covers it, but does not serve.
    const auto part = acquire(576, 256, true);
    CHECK(part != uneven && *part == 640ull * 256ull * 8ull);
    storage.release({640, 256, 1, 1, true}, part);
    CHECK(acquire(576, 256, false) != part);
    CHECK(acquire(512, 192, true) == part);
}
} // namespace

int main() {
    return lightmorphtest::runTests(
        {{"accounting", accounting},
         {"idleEviction", idleEviction},
         {"visit", visit},
         {"budgetAndBestFit", budgetAndBestFit},
         {"boundedIdleReserve", boundedIdleReserve},
         {"lruEvictionOrder", lruEvictionOrder},
         {"outgrownSizesMakeRoom", outgrownSizesMakeRoom},
         {"midFrameReleaseSurvivesAcquireEviction", midFrameReleaseSurvivesAcquireEviction},
         {"tieredBucketingAndExpandedBestFit", tieredBucketingAndExpandedBestFit},
         {"mipmappedRequestsThatFillAPart", mipmappedRequestsThatFillAPart}}
    );
}
