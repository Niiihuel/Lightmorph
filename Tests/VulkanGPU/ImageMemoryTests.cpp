//
//  Created by niihuel on 2026/12/28.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

// How much memory images hold: what is asked of the device, what is given back, and what happens where there is no
// more. The calls that give memory and tell how much there is are the test's.

#include "Support/VulkanTestSupport.h"
#include "Scene/BlurFilter.h"
#include "Scene/ImageContent.h"
#include "Scene/VibrantColorMatrixFilter.h"
#include "Vulkan/LayerRenderer.h"
#include <chrono>
#include <cmath>
#include <cstring>
#include <dlfcn.h>
#include <limits>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <utility>

using namespace lightmorph;
using namespace lightmorph::vulkan;
using namespace lightmorphtest;

namespace {

constexpr VkDeviceSize kMegabyte = 1024 * 1024;
constexpr VkDeviceSize kNoLimit = std::numeric_limits<VkDeviceSize>::max();

/// What the memory given out may reach, of any kind and of the GPU's own.
VkDeviceSize limit = kNoLimit;
VkDeviceSize ownLimit = kNoLimit;
std::mutex allocationsMutex;
std::unordered_map<VkDeviceMemory, std::pair<VkDeviceSize, bool>> allocations;
unsigned refusals = 0;

VkPhysicalDeviceMemoryProperties memoryProperties;
/// Percentage of the budget that is used; what the driver says when 0.
unsigned usedBudget = 0;

template <typename Function>
Function loader(const char *name) {
    return reinterpret_cast<Function>(dlsym(RTLD_NEXT, name));
}

std::pair<VkDeviceSize, VkDeviceSize> given() {
    VkDeviceSize all = 0;
    VkDeviceSize own = 0;
    for (const auto &[memory, allocation] : allocations) {
        all += allocation.first;
        own += allocation.second ? allocation.first : 0;
    }
    return {all, own};
}

VKAPI_ATTR void VKAPI_CALL readMemory(VkPhysicalDevice physicalDevice, VkPhysicalDeviceMemoryProperties2 *properties) {
    loader<PFN_vkGetPhysicalDeviceMemoryProperties2>("vkGetPhysicalDeviceMemoryProperties2")(physicalDevice, properties);
    auto *budget = static_cast<VkPhysicalDeviceMemoryBudgetPropertiesEXT *>(properties->pNext);
    if (usedBudget && budget && budget->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT) {
        for (uint32_t heap = 0; heap < properties->memoryProperties.memoryHeapCount; ++heap) {
            budget->heapBudget[heap] = 1000 * kMegabyte;
            budget->heapUsage[heap] = usedBudget * 10 * kMegabyte;
        }
    }
}

} // namespace

// These take the place of the loader's for the backend, which is linked into the test.
extern "C" {
VKAPI_ATTR VkResult VKAPI_CALL vkAllocateMemory(
    VkDevice device, const VkMemoryAllocateInfo *info, const VkAllocationCallbacks *callbacks, VkDeviceMemory *memory
) {
    std::lock_guard lock(allocationsMutex);
    const bool own = memoryProperties.memoryTypes[info->memoryTypeIndex].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    const auto [all, ownBytes] = given();
    if ((limit != kNoLimit && all + info->allocationSize > limit) ||
        (own && ownLimit != kNoLimit && ownBytes + info->allocationSize > ownLimit)) {
        ++refusals;
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    const VkResult result = loader<PFN_vkAllocateMemory>("vkAllocateMemory")(device, info, callbacks, memory);
    if (result == VK_SUCCESS) {
        allocations[*memory] = {info->allocationSize, own};
    }
    return result;
}
VKAPI_ATTR void VKAPI_CALL vkFreeMemory(VkDevice device, VkDeviceMemory memory, const VkAllocationCallbacks *callbacks) {
    std::lock_guard lock(allocationsMutex);
    allocations.erase(memory);
    loader<PFN_vkFreeMemory>("vkFreeMemory")(device, memory, callbacks);
}
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance instance, const char *name) {
    if (std::strcmp(name, "vkGetPhysicalDeviceMemoryProperties2") == 0) {
        return reinterpret_cast<PFN_vkVoidFunction>(readMemory);
    }
    return loader<PFN_vkGetInstanceProcAddr>("vkGetInstanceProcAddr")(instance, name);
}
}

namespace {

/// The memory of `megabytes` of images, straight from the allocator.
ImageMemoryAllocation allocate(ImageMemoryAllocator &memory, VkDeviceSize megabytes) {
    VkMemoryRequirements requirements{megabytes * kMegabyte, 64 * 1024, ~0u};
    ImageMemoryAllocation result;
    const VkResult allocated = memory.allocate(requirements, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0, false, result);
    require(allocated == VK_SUCCESS, "no memory for a test of a few megabytes");
    return result;
}

void testLargeImagesLeaveNoHoles() {
    ImageMemoryAllocator memory;
    memory.initialize(sharedDevice().device(), sharedDevice().memoryProperties());
    allocate(memory, 6);
    allocate(memory, 6);
    CHECK_EQUAL(memory.slabBytes(), 12 * kMegabyte);
    // Small ones share.
    allocate(memory, 1);
    const VkDeviceSize shared = memory.slabBytes();
    allocate(memory, 1);
    CHECK_EQUAL(memory.slabBytes(), shared);
}

void testEmptyMemoryMakesRoomForWhatItCannotHold() {
    ImageMemoryAllocator memory;
    memory.initialize(sharedDevice().device(), sharedDevice().memoryProperties());
    memory.free(allocate(memory, 10));
    CHECK_EQUAL(memory.slabBytes(), 10 * kMegabyte);
    const ImageMemoryAllocation larger = allocate(memory, 12);
    CHECK_EQUAL(memory.slabBytes(), 12 * kMegabyte);
    // What fits is reused.
    memory.free(larger);
    const ImageMemoryAllocation alike = allocate(memory, 11);
    CHECK_EQUAL(memory.slabBytes(), 12 * kMegabyte);
    // But neither to hold much less than it has nor given back for that.
    memory.free(alike);
    allocate(memory, 5);
    CHECK_EQUAL(memory.slabBytes(), 17 * kMegabyte);
    allocate(memory, 12);
    CHECK_EQUAL(memory.slabBytes(), 17 * kMegabyte);
}

void testEmptyMemoryIsGivenBackAfterAWhile() {
    ImageMemoryAllocator memory;
    memory.initialize(sharedDevice().device(), sharedDevice().memoryProperties());
    allocate(memory, 5);
    const ImageMemoryAllocation first = allocate(memory, 6);
    const ImageMemoryAllocation second = allocate(memory, 7);
    memory.free(first);
    memory.free(second);
    const auto now = std::chrono::steady_clock::now();
    memory.releaseIdleSlab(now);
    CHECK_EQUAL(memory.slabBytes(), 18 * kMegabyte);
    // One for each frame.
    memory.releaseIdleSlab(now + std::chrono::seconds(2));
    CHECK_EQUAL(memory.slabBytes(), 12 * kMegabyte);
    memory.releaseIdleSlab(now + std::chrono::seconds(2));
    memory.releaseIdleSlab(now + std::chrono::seconds(2));
    CHECK_EQUAL(memory.slabBytes(), 5 * kMegabyte);
}

void testInFlightMemoryIsReusedByNextEpoch() {
    ImageMemoryAllocator memory;
    memory.initialize(sharedDevice().device(), sharedDevice().memoryProperties());
    VkMemoryRequirements requirements{8 * kMegabyte, 64 * 1024, ~0u};
    ImageMemoryAllocation first{};
    require(
        memory.allocate(requirements, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0, false, first, 1, true) == VK_SUCCESS,
        "initial allocation failed"
    );
    CHECK_EQUAL(memory.slabBytes(), 8 * kMegabyte);
    CHECK(!first.aliasedFromInFlight);

    memory.releaseInFlight(first, 1);

    // Same epoch or non-aliasable allocations cannot reclaim the in-flight range yet.
    ImageMemoryAllocation sameEpoch{};
    require(
        memory.allocate(requirements, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0, false, sameEpoch, 1, true) == VK_SUCCESS,
        "same-epoch allocation failed"
    );
    CHECK_EQUAL(memory.slabBytes(), 16 * kMegabyte);
    CHECK(!sameEpoch.aliasedFromInFlight);

    // Non-aliasable allocation at next epoch also leaves the in-flight range untouched.
    ImageMemoryAllocation nonAliasable{};
    require(
        memory.allocate(requirements, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0, false, nonAliasable, 2, false) == VK_SUCCESS,
        "non-aliasable allocation failed"
    );
    CHECK_EQUAL(memory.slabBytes(), 24 * kMegabyte);
    CHECK(!nonAliasable.aliasedFromInFlight);

    // Next epoch aliasable allocation reuses the in-flight slab and requests an aliasing barrier.
    ImageMemoryAllocation reused{};
    require(
        memory.allocate(requirements, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0, false, reused, 2, true) == VK_SUCCESS,
        "next-epoch aliasable allocation failed"
    );
    CHECK_EQUAL(reused.slabId, first.slabId);
    CHECK(reused.aliasedFromInFlight);
    CHECK_EQUAL(memory.slabBytes(), 24 * kMegabyte);

    // Completing the fence clears the in-flight pin; once all allocations free, trim reclaims all slabs.
    memory.completeInFlightRelease(first.slabId);
    memory.free(sameEpoch);
    memory.free(nonAliasable);
    memory.free(reused);
    memory.trimEmptySlabs();
    CHECK_EQUAL(memory.slabBytes(), 0u);
}

void testCompletedPooledImageFreesWithoutWaitingForNewerFrame() {
    Device &device = sharedDevice();
    device.waitUntilIdle();
    const uint64_t baselineIssues = device.validationIssueCount();
    device.imageMemory().trimEmptySlabs();

    Image::Descriptor desc{};
    desc.width = 1024;
    desc.height = 1024;
    desc.format = VK_FORMAT_B8G8R8A8_UNORM;
    desc.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    desc.aliasable = true;

    std::shared_ptr<Image> img = Image::create(device, desc);
    require(img != nullptr, "pooled image creation failed");
    const uint64_t imgBytes = img->allocatedBytes();
    CHECK(imgBytes >= 4 * kMegabyte);

    // Submit epoch 1 using the image, then wait for epoch 1 to finish.
    VkCommandBuffer cmd1 = device.beginCommands();
    require(cmd1 != VK_NULL_HANDLE, "beginCommands failed");
    img->noteUsedInCurrentEpoch();
    require(device.submitCommands(cmd1, {.waitForCompletion = true}) != 0, "submitCommands failed");

    // Begin epoch 2 without touching `img` and drop `img` while epoch 2 is recording.
    VkCommandBuffer cmd2 = device.beginCommands();
    require(cmd2 != VK_NULL_HANDLE, "beginCommands failed for epoch 2");
    img.reset();
    // Because epoch 1 already completed, `img` released synchronously and its empty slab can be trimmed immediately.
    device.imageMemory().trimEmptySlabs();
    CHECK_EQUAL(device.imageMemory().slabBytes(), 0u);
    device.discardCommands(cmd2);
    requireNoValidationIssues(baselineIssues);
}

constexpr uint32_t kSize = 2048;

class Photo final : public ImageSource {
public:
    explicit Photo(uint8_t seed) : seed_(seed) {}
    Size pixelSize() const override { return {600, 600}; }
    bool rasterize(size_t width, size_t height, Size, std::vector<uint8_t> &pixels) const override {
        pixels.resize(width * height * 4);
        for (size_t index = 0; index < pixels.size(); ++index) {
            pixels[index] = index % 4 == 3 ? 255 : uint8_t((index / 4 / 16 + index / width / 64) * 40 + seed_);
        }
        return true;
    }

private:
    uint8_t seed_;
};

/// Pictures and a blur, which grows with each step: at the last one its images do not fit in what the first ones used.
struct Scene {
    std::shared_ptr<Layer> root = std::make_shared<Layer>();
    std::vector<std::shared_ptr<Layer>> photos;
    std::shared_ptr<Layer> blurred = std::make_shared<Layer>();
    std::shared_ptr<Layer> mark = std::make_shared<Layer>();

    Scene() {
        root->setFrame(Rect(0, 0, kSize, kSize));
        root->setBackgroundColor({1, 1, 1, 1});
        for (int index = 0; index < 3; ++index) {
            photos.push_back(std::make_shared<Layer>());
            photos.back()->setContent(std::make_shared<ImageContent>(std::make_shared<Photo>(uint8_t(index * 50))));
            root->addSublayer(photos.back());
        }
        blurred->setBackgroundColor({0, 0, 1, 1});
        const auto blur = std::make_shared<BlurFilter>();
        blur->setRadius(6);
        blurred->setFilters({blur});
        root->addSublayer(blurred);
        mark->setBackgroundColor({1, 0, 0, 1});
        root->addSublayer(mark);
        show(0);
    }
    void show(int step) {
        for (int index = 0; index < 3; ++index) {
            // Out of the window at some steps.
            photos[index]->setFrame(Rect(80 + index * 400, 80 + (step == index ? 4000 : step * 60), 600, 600));
        }
        blurred->setFrame(Rect(100, 600, 300 + step * 530, 300 + step * 330));
        mark->setFrame(Rect(0, 0, 20, 20));
    }
};

/// Takes the limits away while it lives, and those that the test sets are gone once it ends.
struct Unlimited {
    VkDeviceSize all = std::exchange(limit, kNoLimit);
    VkDeviceSize own = std::exchange(ownLimit, kNoLimit);
    ~Unlimited() {
        limit = all;
        ownLimit = own;
    }
};

struct Host {
    std::shared_ptr<Device> device;
    std::shared_ptr<OffscreenOutput> output;
    vulkan::LayerRenderer renderer;

    Host(const std::shared_ptr<Device> &shared, const std::shared_ptr<Layer> &root)
        : device(shared), output(std::make_shared<OffscreenOutput>(*device, kSize, kSize)), renderer(device) {
        renderer.setRenderScale(1);
        renderer.setLayer(root);
        renderer.setOutput(output);
    }
    std::vector<uint8_t> picture() {
        // The memory that the test reads with is not what it is about.
        const Unlimited unlimited;
        const auto contents = readImageLevel(*device, *output->image());
        require(contents.has_value(), "the output could not be read back");
        return contents->bytes;
    }
};

/// The steps as they look with all the memory they need.
std::vector<std::vector<uint8_t>> expectedPictures() {
    std::vector<std::vector<uint8_t>> pictures;
    Scene scene;
    Host host(sharedDevicePtr(), scene.root);
    for (int step = 0; step < 4; ++step) {
        scene.show(step);
        require(host.renderer.renderIfNeeded(), "the frame was not drawn");
        pictures.push_back(host.picture());
    }
    return pictures;
}

void testFramesAreWholeWhenTheGPURunsOutOfMemory() {
    const Unlimited restored;
    const auto expected = expectedPictures();
    const uint64_t issues = sharedDevice().validationIssueCount();
    const uint64_t failures = sharedDevice().failedAllocations();
    Scene scene;
    Host host(sharedDevicePtr(), scene.root);
    require(host.renderer.renderIfNeeded(), "the frame was not drawn");
    CHECK(host.picture() == expected[0]);
    host.renderer.trimIdleResources();
    refusals = 0;
    ownLimit = given().second;
    for (int step = 1; step < 4; ++step) {
        scene.show(step);
        CHECK(host.renderer.renderIfNeeded());
        CHECK(host.picture() == expected[step]);
    }
    ownLimit = kNoLimit;
    CHECK(refusals > 0);
    CHECK_EQUAL(sharedDevice().failedAllocations(), failures);
    requireNoValidationIssues(issues);
}

void testAFrameWithoutMemoryIsDrawnOnceThereIs() {
    const Unlimited restored;
    const auto expected = expectedPictures();
    Scene scene;
    Host host(sharedDevicePtr(), scene.root);
    require(host.renderer.renderIfNeeded(), "the frame was not drawn");
    ScopedDiagnosticSink silence([](const Diagnostic &) {});
    limit = 0;
    const uint64_t failures = sharedDevice().failedAllocations();
    scene.show(3);
    host.renderer.trimIdleResources();
    // It ends, whether it could show something or not.
    for (int attempt = 0; attempt < 3 && host.renderer.needsRedraw(); ++attempt) {
        host.renderer.renderIfNeeded();
    }
    CHECK(sharedDevice().failedAllocations() > failures);
    limit = kNoLimit;
    scene.show(2);
    for (int attempt = 0; attempt < 3 && host.renderer.needsRedraw(); ++attempt) {
        CHECK(host.renderer.renderIfNeeded());
    }
    CHECK(!host.renderer.needsRedraw());
    CHECK(host.picture() == expected[2]);
}

void testAFrameThatLackedAnImageIsDrawnAgain() {
    const Unlimited restored;
    const auto expected = expectedPictures();
    Scene scene;
    Host host(sharedDevicePtr(), scene.root);
    for (int step = 0; step < 3; ++step) {
        scene.show(step);
        require(host.renderer.renderIfNeeded(), "the frame was not drawn");
    }
    // What the renderer keeps and a little more is enough for the next frame, but only once it lets all of it go.
    limit = given().first + 4 * kMegabyte;
    refusals = 0;
    scene.show(3);
    for (int attempt = 0; attempt < 3 && host.renderer.needsRedraw(); ++attempt) {
        CHECK(host.renderer.renderIfNeeded());
    }
    limit = kNoLimit;
    CHECK(refusals > 0);
    CHECK(host.picture() == expected[3]);
}

/// A picture of 1536 pixels a side, halved some times beforehand, or that the renderer may halve.
class LargePhoto final : public ImageSource {
public:
    explicit LargePhoto(bool drawsHalved, unsigned halved = 0) : drawsHalved_(drawsHalved), halved_(halved) {}
    Size pixelSize() const override { return {double(1536 >> halved_), double(1536 >> halved_)}; }
    bool drawsHalved() const override { return drawsHalved_; }
    bool rasterize(size_t width, size_t height, Size size, std::vector<uint8_t> &pixels) const override {
        if (halved_ > 0) {
            return LargePhoto(false).rasterizeHalved(halved_, pixels) && pixels.size() == width * height * 4;
        }
        pixels.resize(width * height * 4);
        for (size_t index = 0; index < pixels.size(); ++index) {
            const size_t x = index / 4 % width;
            const size_t y = index / 4 / width;
            pixels[index] = index % 4 == 3 ? 255 : uint8_t((x * x / 97 + y * (index % 4 + 3)) % 251);
        }
        return true;
    }

    void willRasterizeHalved(unsigned times) const override { announced.push_back(times); }

    mutable std::vector<unsigned> announced;

private:
    bool drawsHalved_;
    unsigned halved_;
};

void testAPhotoTakesTheMemoryOfWhatShows() {
    const auto draw = [](const std::shared_ptr<ImageSource> &source, std::vector<double> sizes, uint64_t *pixels = nullptr) {
        const auto root = std::make_shared<Layer>();
        root->setFrame(Rect(0, 0, kSize, kSize));
        const auto photo = std::make_shared<Layer>();
        photo->setContent(std::make_shared<ImageContent>(source));
        photo->setContentGravity(ContentGravity::Resize);
        root->addSublayer(photo);
        Host host(sharedDevicePtr(), root);
        for (const double size : sizes) {
            photo->setFrame(Rect(13, 29, size, size));
            require(host.renderer.renderIfNeeded(), "the frame was not drawn");
            if (pixels) {
                *pixels = host.renderer.frameMetrics().atlasRasterPixels;
            }
        }
        return host.picture();
    };
    // 384 pixels are enough for the 200 that show.
    uint64_t pixels = 0;
    draw(std::make_shared<LargePhoto>(false), {200}, &pixels);
    CHECK_EQUAL(pixels, uint64_t(1536 * 1536));
    const auto small = draw(std::make_shared<LargePhoto>(true), {200}, &pixels);
    CHECK_EQUAL(pixels, uint64_t(384 * 384));
    CHECK(small == draw(std::make_shared<LargePhoto>(false, 2), {200}));
    // It is sharp again when it grows, whatever it was drawn from.
    const auto large = draw(std::make_shared<LargePhoto>(false), {1536});
    CHECK(draw(std::make_shared<LargePhoto>(true), {200, 500, 1536}) == large);
    CHECK(draw(std::make_shared<LargePhoto>(true), {1536, 500, 200}) == small);
    // One that shrinks past its half and goes back is not rasterized again.
    draw(std::make_shared<LargePhoto>(true), {800, 700}, &pixels);
    CHECK_EQUAL(pixels, uint64_t(768 * 768));
    draw(std::make_shared<LargePhoto>(true), {800, 700, 800}, &pixels);
    CHECK_EQUAL(pixels, uint64_t(0));
}

void testAPhotoIsAnnouncedBeforeItShows() {
    const auto root = std::make_shared<Layer>();
    root->setFrame(Rect(0, 0, kSize, kSize));
    const auto list = std::make_shared<Layer>();
    list->setFrame(root->bounds());
    root->addSublayer(list);
    const auto source = std::make_shared<LargePhoto>(true);
    const auto photo = std::make_shared<Layer>();
    photo->setContent(std::make_shared<ImageContent>(source));
    photo->setContentGravity(ContentGravity::Resize);
    photo->setBounds(Rect(0, 0, 400, 400));
    photo->setTransform(Transform3D::scale(0.5, 0.5));
    list->addSublayer(photo);
    Host host(sharedDevicePtr(), root);
    const auto mark = std::make_shared<Layer>();
    root->addSublayer(mark);
    mark->setBackgroundColor(Color(1, 0, 0, 1));
    double step = 0;
    const auto draw = [&](double y) {
        photo->setPosition({kSize / 2.0, y});
        mark->setFrame(Rect(++step, 0, 20, 20));
        require(host.renderer.renderIfNeeded(), "the frame was not drawn");
        return source->announced;
    };
    using Announced = std::vector<unsigned>;
    CHECK(draw(kSize * 3) == Announced{});
    // Clipped by a card that is outside too, it would not show with it.
    const auto card = std::make_shared<Layer>();
    card->setFrame(Rect(0, kSize * 1.2, kSize, 20));
    card->setClipToBounds(true);
    root->addSublayer(card);
    card->addSublayer(photo);
    CHECK(draw(kSize / 2.0) == Announced{});
    list->addSublayer(photo);
    // Once, at the size it is drawn at, hidden or not.
    photo->setCompositesInParent(false);
    CHECK(draw(kSize * 1.8) == Announced{2});
    photo->setCompositesInParent(true);
    CHECK(draw(kSize * 1.5) == Announced{2});
    draw(kSize / 2.0);
    CHECK_EQUAL(host.renderer.frameMetrics().atlasRasterPixels, uint64_t(384 * 384));
    // What the atlas still holds needs no pixels.
    CHECK(draw(kSize * 1.5) == Announced{2});
    // One that shows at once is announced before it is rasterized.
    photo->setTransform(Transform3D::scale(1, 1));
    CHECK((draw(kSize / 2.0) == Announced{2, 1}));
    CHECK((draw(kSize / 2.0) == Announced{2, 1}));
}

/// Bars of white, blurred, over black. Another filter that does nothing leaves the group on the target's grid.
std::shared_ptr<Layer> blurredBars(const std::shared_ptr<Layer> &root, bool onTargetGrid) {
    root->setFrame(Rect(0, 0, kSize, kSize));
    root->setBackgroundColor(Color(0, 0, 0, 1));
    const auto group = std::make_shared<Layer>();
    group->setFrame(Rect(40, 40, 120, 60));
    for (int index = 0; index < 6; ++index) {
        const auto bar = std::make_shared<Layer>();
        bar->setBackgroundColor(Color(1, 1, 1, 1));
        bar->setFrame(Rect(index * 20, index * 5, 7, 40));
        group->addSublayer(bar);
    }
    const auto blur = std::make_shared<BlurFilter>();
    blur->setRadius(3);
    std::vector<std::shared_ptr<Filter>> filters{blur};
    if (onTargetGrid) {
        const auto nothing = std::make_shared<BlurFilter>();
        nothing->setRadius(0);
        filters.push_back(nothing);
    }
    group->setFilters(filters);
    root->addSublayer(group);
    return group;
}

void testABlurredGroupThatMovesIsBlurredOnce() {
    const auto root = std::make_shared<Layer>();
    const auto other = std::make_shared<Layer>();
    const auto group = blurredBars(root, false);
    const auto drawnAgain = blurredBars(other, true);
    Host host(sharedDevicePtr(), root);
    Host reference(sharedDevicePtr(), other);
    const auto pictureAt = [](Host &shown, const std::shared_ptr<Layer> &layer, double y) {
        layer->setTransform(Transform3D::translation(0, y, 0));
        shown.renderer.renderIfNeeded();
        return shown.picture();
    };
    // Between two whole pixels, what the group shows lies between what it shows at each: drawn on the target's grid
    // there, its bars would lie on whole pixels again.
    uint64_t reused = 0;
    double most = 0;
    for (int frame = 1; frame <= 12; ++frame) {
        const double y = frame * 1.25, whole = std::floor(y);
        const auto shown = pictureAt(host, group, y);
        reused += host.renderer.frameMetrics().rasterCacheHits;
        const auto above = pictureAt(reference, drawnAgain, whole), below = pictureAt(reference, drawnAgain, whole + 1);
        double here = 0;
        for (size_t index = 0; index < shown.size(); ++index) {
            here = std::max(here, std::abs(shown[index] - std::lerp(double(above[index]), double(below[index]), y - whole)));
        }
        most = std::max(most, here);
    }
    CHECK_EQUAL(reused, uint64_t(10));
    CHECK(most <= 2);
}

void testAGroupWithAHiddenLayerIsKeptWhilePartOfTheFrameIsDrawn() {
    const auto root = std::make_shared<Layer>();
    const auto group = blurredBars(root, true);
    const auto hidden = std::make_shared<Layer>();
    hidden->setBackgroundColor(Color(1, 0, 0, 1));
    hidden->setFrame(Rect(10, 10, 20, 20));
    hidden->setOpacity(0);
    group->addSublayer(hidden);
    const auto mark = std::make_shared<Layer>();
    mark->setBackgroundColor(Color(1, 0, 0, 1));
    root->addSublayer(mark);
    Host host(sharedDevicePtr(), root);
    uint64_t reused = 0;
    for (int frame = 0; frame < 8; ++frame) {
        mark->setFrame(Rect(50 + frame, 50, 20, 20));
        require(host.renderer.renderIfNeeded(), "the frame was not drawn");
        reused += host.renderer.frameMetrics().rasterCacheHits;
    }
    CHECK_EQUAL(reused, uint64_t(6));
}

void testTheCoverageOfGlassIsDrawnOnce() {
    const auto root = std::make_shared<Layer>();
    root->setFrame(Rect(0, 0, kSize, kSize));
    const auto beneath = std::make_shared<Layer>();
    beneath->setBackgroundColor(Color(0.2, 0.5, 0.8, 1));
    root->addSublayer(beneath);
    const auto lit = std::make_shared<Layer>();
    lit->setFrame(Rect(20, 20, 100, 60));
    const auto edge = std::make_shared<Layer>(), other = std::make_shared<Layer>();
    edge->setBackgroundColor(Color(1, 1, 1, 0.5));
    edge->setFrame(Rect(0, 0, 100, 4));
    other->setBackgroundColor(Color(1, 1, 1, 0.8));
    other->setFrame(Rect(0, 0, 4, 60));
    lit->addSublayer(edge);
    lit->addSublayer(other);
    const auto vibrancy = std::make_shared<VibrantColorMatrixFilter>();
    lit->setFilters({vibrancy});
    root->addSublayer(lit);
    Host host(sharedDevicePtr(), root);
    uint64_t reused = 0;
    for (int frame = 0; frame < 8; ++frame) {
        beneath->setFrame(Rect(frame * 9, 10, 60, 90));
        if (frame == 5) {
            other->setFrame(Rect(50, 0, 4, 60));
        }
        require(host.renderer.renderIfNeeded(), "the frame was not drawn");
        const uint64_t hits = host.renderer.frameMetrics().rasterCacheHits;
        CHECK(frame != 5 || hits == 0);
        reused += hits;
        Host fresh(sharedDevicePtr(), root);
        fresh.renderer.renderIfNeeded();
        CHECK(host.picture() == fresh.picture());
    }
    CHECK_EQUAL(reused, uint64_t(4));
}

void testAPageThatShowsAgainIsNotRasterizedAgain() {
    const auto root = std::make_shared<Layer>();
    root->setFrame(Rect(0, 0, kSize, kSize));
    const auto page = std::make_shared<Layer>();
    page->setFrame(root->bounds());
    root->addSublayer(page);
    for (int index = 0; index < 20; ++index) {
        const auto photo = std::make_shared<Layer>();
        photo->setContent(std::make_shared<ImageContent>(std::make_shared<LargePhoto>(false, 3)));
        photo->setContentGravity(ContentGravity::Resize);
        photo->setFrame(Rect(index * 10, index * 10, 60, 60));
        page->addSublayer(photo);
    }
    const auto mark = std::make_shared<Layer>();
    mark->setBackgroundColor(Color(1, 0, 0, 1));
    mark->setFrame(Rect(0, 0, 20, 20));
    root->addSublayer(mark);
    Host host(sharedDevicePtr(), root);
    const auto draw = [&] {
        require(host.renderer.renderIfNeeded(), "the frame was not drawn");
        return host.renderer.frameMetrics().atlasRasterPixels;
    };
    CHECK(draw() > 0);
    const auto shown = host.picture();
    page->setCompositesInParent(false);
    draw();
    CHECK(host.picture() != shown);
    for (int frame = 1; frame < 4; ++frame) {
        mark->setFrame(Rect(frame, 0, 20, 20));
        draw();
    }
    mark->setFrame(Rect(0, 0, 20, 20));
    page->setCompositesInParent(true);
    CHECK_EQUAL(draw(), uint64_t(0));
    CHECK(host.picture() == shown);
}

void testTheBudgetDecidesWhatIsKept() {
    Device &device = sharedDevice();
    const auto isShort = [&](unsigned percentage) {
        usedBudget = percentage;
        std::this_thread::sleep_for(std::chrono::milliseconds(110));
        return device.isShortOfMemory();
    };
    if (!isShort(95)) {
        usedBudget = 0;
        std::printf("the driver does not tell its budget\n");
        return;
    }
    CHECK(isShort(85));
    CHECK(!isShort(75));
    CHECK(!isShort(85));

    const auto expected = expectedPictures();
    Scene scene;
    Host host(sharedDevicePtr(), scene.root);
    const auto draw = [&] {
        for (int step = 0; step < 4; ++step) {
            scene.show(step);
            CHECK(host.renderer.renderIfNeeded());
            CHECK(host.picture() == expected[step]);
        }
        // Nothing large is drawn again. What that leaves empty stays for a second.
        for (int frame = 1; frame < 9; ++frame) {
            scene.mark->setFrame(Rect(frame, 0, 20, 20));
            CHECK(host.renderer.renderIfNeeded());
            device.waitUntilIdle();
        }
        return device.imageMemory().slabBytes();
    };
    const VkDeviceSize plenty = draw();
    CHECK(isShort(95));
    CHECK(draw() < plenty / 2);
    CHECK(!isShort(50));
    usedBudget = 0;
}

} // namespace

int main() {
    vkGetPhysicalDeviceMemoryProperties(sharedDevice().physicalDevice(), &memoryProperties);
    return runTests({
        {"FramesAreWholeWhenTheGPURunsOutOfMemory", testFramesAreWholeWhenTheGPURunsOutOfMemory},
        {"AFrameWithoutMemoryIsDrawnOnceThereIs", testAFrameWithoutMemoryIsDrawnOnceThereIs},
        {"AFrameThatLackedAnImageIsDrawnAgain", testAFrameThatLackedAnImageIsDrawnAgain},
        {"APhotoTakesTheMemoryOfWhatShows", testAPhotoTakesTheMemoryOfWhatShows},
        {"APhotoIsAnnouncedBeforeItShows", testAPhotoIsAnnouncedBeforeItShows},
        {"APageThatShowsAgainIsNotRasterizedAgain", testAPageThatShowsAgainIsNotRasterizedAgain},
        {"TheCoverageOfGlassIsDrawnOnce", testTheCoverageOfGlassIsDrawnOnce},
        {"ABlurredGroupThatMovesIsBlurredOnce", testABlurredGroupThatMovesIsBlurredOnce},
        {"AGroupWithAHiddenLayerIsKeptWhilePartOfTheFrameIsDrawn", testAGroupWithAHiddenLayerIsKeptWhilePartOfTheFrameIsDrawn},
        {"TheBudgetDecidesWhatIsKept", testTheBudgetDecidesWhatIsKept},
        {"LargeImagesLeaveNoHoles", testLargeImagesLeaveNoHoles},
        {"EmptyMemoryMakesRoomForWhatItCannotHold", testEmptyMemoryMakesRoomForWhatItCannotHold},
        {"EmptyMemoryIsGivenBackAfterAWhile", testEmptyMemoryIsGivenBackAfterAWhile},
        {"InFlightMemoryIsReusedByNextEpoch", testInFlightMemoryIsReusedByNextEpoch},
        {"CompletedPooledImageFreesWithoutWaitingForNewerFrame", testCompletedPooledImageFreesWithoutWaitingForNewerFrame},
    });
}
