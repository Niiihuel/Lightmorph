//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

// Frames of videos on Vulkan: every layout of planes gives the colors it was made of, turned and without what
// the decoder left around them, from the memory of the host and from a DMA buffer.

#include "Support/VideoFrames.h"
#include "Support/VulkanTestSupport.h"
#include "Vulkan/LayerRenderer.h"
#include <cstdio>
#include <cstdlib>
#include <string>

#if defined(__linux__) && !defined(__ANDROID__)
#include <unistd.h>
#endif

using namespace lightmorph;
using namespace lightmorph::vulkan;
using lightmorphtest::quartersVideo;
using lightmorphtest::ReadbackContents;
using lightmorphtest::requireNoValidationIssues;
using lightmorphtest::sharedDevicePtr;
using lightmorphtest::VideoLayout;
using lightmorphtest::VideoSource;

namespace {

struct Fixture {
    std::shared_ptr<Device> device = sharedDevicePtr();
    std::shared_ptr<OffscreenOutput> output;
    vulkan::LayerRenderer renderer{device};
    std::shared_ptr<Layer> root = std::make_shared<Layer>();
    std::shared_ptr<Layer> video = std::make_shared<Layer>();
    uint64_t baseline = device->validationIssueCount();

    explicit Fixture(uint32_t width, uint32_t height)
        : output(std::make_shared<OffscreenOutput>(*device, width, height)) {
        root->setFrame(Rect(0, 0, width, height));
        video->setFrame(Rect(0, 0, width, height));
        root->addSublayer(video);
        renderer.setRenderScale(1);
        renderer.setLayer(root);
        renderer.setOutput(output);
        renderer.frameEncoder().setAuditsDeclarations(true);
        renderer.frameEncoder().setValidatesUsages(true);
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
        requireNoValidationIssues(baseline);
        return std::move(*contents);
    }

    ReadbackContents show(std::shared_ptr<VideoSource> source) {
        video->setContent(std::make_shared<lightmorph::ImageContent>(std::move(source)));
        return render();
    }
};

bool shows(const ReadbackContents &contents, uint32_t x, uint32_t y, std::array<int, 3> rgb, int tolerance = 3) {
    const auto actual = contents.rgba(x, y);
    for (size_t channel = 0; channel < 3; ++channel) {
        if (std::abs(int(actual[channel]) - rgb[channel]) > tolerance || actual[3] != 255) {
            std::fprintf(
                stderr, "texel (%u, %u) is %d %d %d %d, expected %d %d %d\n",
                x, y, actual[0], actual[1], actual[2], actual[3], rgb[0], rgb[1], rgb[2]
            );
            return false;
        }
    }
    return true;
}

constexpr std::array<int, 3> kRed{255, 0, 0};
constexpr std::array<int, 3> kGreen{0, 255, 0};
constexpr std::array<int, 3> kBlue{0, 0, 255};
constexpr std::array<int, 3> kWhite{255, 255, 255};

void testEveryLayoutGivesItsColors() {
    for (const VideoLayout layout : {VideoLayout::NV12, VideoLayout::I420, VideoLayout::P010, VideoLayout::I010}) {
        Fixture fixture(64, 32);
        const ReadbackContents contents = fixture.show(quartersVideo(layout, 64, 32));
        CHECK(shows(contents, 0, 0, kRed));
        CHECK(shows(contents, 16, 8, kRed));
        CHECK(shows(contents, 63, 0, kGreen));
        CHECK(shows(contents, 0, 31, kBlue));
        // Green is what follows: none of it comes in.
        CHECK(shows(contents, 63, 31, kWhite));
    }
}

void testTurnedFramesStandUpright() {
    const std::array<std::array<std::array<int, 3>, 4>, 4> corners{{
        {kRed, kGreen, kBlue, kWhite},
        {kBlue, kRed, kWhite, kGreen},
        {kWhite, kBlue, kGreen, kRed},
        {kGreen, kWhite, kRed, kBlue},
    }};
    for (uint8_t turns = 0; turns < 4; ++turns) {
        const uint32_t width = turns % 2 ? 32 : 64;
        const uint32_t height = turns % 2 ? 64 : 32;
        Fixture fixture(width, height);
        const ReadbackContents contents = fixture.show(quartersVideo(VideoLayout::NV12, 64, 32, turns));
        CHECK(shows(contents, 0, 0, corners[turns][0]));
        CHECK(shows(contents, width - 1, 0, corners[turns][1]));
        CHECK(shows(contents, 0, height - 1, corners[turns][2]));
        CHECK(shows(contents, width - 1, height - 1, corners[turns][3]));
    }
}

void testSmallVideosAverageWhatTheyCover() {
    // Lines of one pixel: reading some of them would show bars that move with the video.
    Fixture fixture(48, 16);
    const auto contents = fixture.show(std::make_shared<VideoSource>(
        VideoLayout::NV12, 288, 96, 0, [](uint32_t x, uint32_t) {
            const double value = x % 2;
            return std::array<double, 3>{value, value, value};
        }
    ));
    for (uint32_t x = 0; x < 48; ++x) {
        CHECK(shows(contents, x, 8, {128, 128, 128}, 2));
    }
}

void testHighRangeFitsTheDisplay() {
    // Values of BT.2100 whose light is known, over the whole picture.
    const auto gray = [](VideoTransfer transfer, double value) {
        auto source = std::make_shared<VideoSource>(
            VideoLayout::P010, 32, 32, 0, [=](uint32_t, uint32_t) { return std::array<double, 3>{value, value, value}; }
        );
        source->frame().transfer = transfer;
        Fixture fixture(32, 32);
        const auto pixel = fixture.show(source).rgba(16, 16);
        CHECK(std::abs(pixel[0] - pixel[1]) <= 1 && std::abs(pixel[1] - pixel[2]) <= 1);
        return int(pixel[1]);
    };
    // 1000 candelas, the brightest there is, is white, and none is black.
    CHECK(gray(VideoTransfer::PQ, 0.7518) >= 254);
    CHECK(gray(VideoTransfer::HLG, 1) >= 254);
    CHECK(gray(VideoTransfer::PQ, 0) <= 1);
    CHECK(gray(VideoTransfer::HLG, 0) <= 1);
    // Middle gray, of 26 candelas, stays where a display of 203 shows it, and what is brighter has room left.
    CHECK(std::abs(gray(VideoTransfer::PQ, 0.3795) - 100) <= 6);
    CHECK(std::abs(gray(VideoTransfer::HLG, 0.38) - 100) <= 6);
    const int white = gray(VideoTransfer::HLG, 0.75);
    CHECK(white > 200 && white < 245);
}

void testTexturesServeTheNextFrames() {
    Fixture fixture(64, 32);
    fixture.renderer.setRecordsFrameMetrics(true);
    uint64_t made = 0;
    for (int frame = 0; frame < 24; ++frame) {
        const auto contents = fixture.show(quartersVideo(VideoLayout::NV12, 64, 32, frame % 2 ? 2 : 0));
        CHECK(shows(contents, 4, 4, frame % 2 ? kWhite : kRed));
        made += frame > 3 ? fixture.renderer.frameMetrics().textureAllocations : 0;
    }
    CHECK_EQUAL(made, 0u);
    // Something over the video, such as its controls, changes: the frame is not converted again.
    const auto count = [&] {
        return fixture.renderer.frameMetrics().reasons[size_t(RenderPassReason::content)].passes;
    };
    CHECK(count() > 0);
    fixture.video->setOpacity(0.5);
    fixture.render();
    CHECK_EQUAL(count(), 0u);
}

#if defined(__linux__) && !defined(__ANDROID__)
/// Memory of the graphics card that the host can write and that leaves as a DMA buffer.
struct SharedBuffer {
    VkDevice device;
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    void *mapped = nullptr;
    int file = -1;

    SharedBuffer(Device &owner, size_t size) : device(owner.device()) {
        VkExternalMemoryBufferCreateInfo external{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO};
        external.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.pNext = &external;
        info.size = size;
        info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        if (vkCreateBuffer(device, &info, nullptr, &buffer) != VK_SUCCESS) {
            return;
        }
        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(device, buffer, &requirements);
        VkPhysicalDeviceMemoryProperties properties{};
        vkGetPhysicalDeviceMemoryProperties(owner.physicalDevice(), &properties);
        constexpr VkMemoryPropertyFlags wanted =
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        for (uint32_t type = 0; type < properties.memoryTypeCount && memory == VK_NULL_HANDLE; ++type) {
            if (!(requirements.memoryTypeBits & (1u << type)) ||
                (properties.memoryTypes[type].propertyFlags & wanted) != wanted) {
                continue;
            }
            VkExportMemoryAllocateInfo exported{VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO};
            exported.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
            VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            allocation.pNext = &exported;
            allocation.allocationSize = requirements.size;
            allocation.memoryTypeIndex = type;
            vkAllocateMemory(device, &allocation, nullptr, &memory);
        }
        const auto getFile =
            reinterpret_cast<PFN_vkGetMemoryFdKHR>(vkGetDeviceProcAddr(device, "vkGetMemoryFdKHR"));
        VkMemoryGetFdInfoKHR request{VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR};
        request.memory = memory;
        request.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
        if (memory == VK_NULL_HANDLE || !getFile || vkBindBufferMemory(device, buffer, memory, 0) != VK_SUCCESS ||
            vkMapMemory(device, memory, 0, VK_WHOLE_SIZE, 0, &mapped) != VK_SUCCESS ||
            getFile(device, &request, &file) != VK_SUCCESS) {
            file = -1;
        }
    }
    ~SharedBuffer() {
        if (file >= 0) {
            close(file);
        }
        vkDestroyBuffer(device, buffer, nullptr);
        vkFreeMemory(device, memory, nullptr);
    }
};

/// A frame whose planes are in one DMA buffer, in rows.
std::shared_ptr<VideoSource> sharedVideo(SharedBuffer &buffer, std::shared_ptr<VideoSource> source) {
    size_t offset = 0;
    for (size_t index = 0; index < source->frame().planeCount; ++index) {
        auto &plane = source->frame().planes[index];
        const size_t pitch = (plane.bytesPerRow + 255) / 256 * 256;
        for (uint32_t row = 0; row < plane.height; ++row) {
            std::memcpy(
                static_cast<uint8_t *>(buffer.mapped) + offset + row * pitch,
                plane.pixels + row * plane.bytesPerRow, plane.width * plane.components * plane.bytesPerComponent
            );
        }
        plane.pixels = nullptr;
        plane.buffer = buffer.file;
        plane.offset = offset;
        plane.bytesPerRow = pitch;
        plane.modifier = 0;
        offset += (pitch * plane.height + 4095) / 4096 * 4096;
    }
    return source;
}

void testDecoderBuffersAreReadInPlace() {
    Fixture fixture(64, 32);
    if (!fixture.device->capabilities().importsDMABuffers) {
        std::printf("this device does not import DMA buffers\n");
        return;
    }
    SharedBuffer buffer(*fixture.device, 1 << 20);
    if (buffer.file < 0) {
        std::printf("this device does not export its memory as a DMA buffer\n");
        return;
    }
    for (int frame = 0; frame < 3; ++frame) {
        const auto contents = fixture.show(
            sharedVideo(buffer, quartersVideo(frame == 1 ? VideoLayout::P010 : VideoLayout::NV12, 64, 32))
        );
        if (contents.rgba(16, 8)[2] == 255) {
            std::printf("this device does not read rows from a DMA buffer: the frame was rasterized\n");
            return;
        }
        CHECK(shows(contents, 0, 0, kRed));
        CHECK(shows(contents, 63, 0, kGreen));
        CHECK(shows(contents, 0, 31, kBlue));
        CHECK(shows(contents, 63, 31, kWhite));
    }
    // One let go of after the last frame, as with its page, leaves its decoder's memory when the renderer rests.
    auto source = sharedVideo(buffer, quartersVideo(VideoLayout::NV12, 64, 32));
    const std::weak_ptr<VideoSource> kept = source;
    fixture.show(std::move(source));
    auto content = fixture.video->content();
    fixture.video->setContent(nullptr);
    fixture.render();
    content.reset();
    fixture.renderer.trimIdleResources();
    CHECK(kept.expired());
    std::printf("read from a DMA buffer\n");
}

void testRefusedBuffersAreRasterized() {
    Fixture fixture(64, 32);
    auto source = quartersVideo(VideoLayout::NV12, 64, 32);
    for (auto &plane : source->frame().planes) {
        plane.pixels = nullptr;
        // Not a DMA buffer, and a layout nobody has.
        plane.buffer = 0;
        plane.modifier = 0x00ffffffffffffffull;
    }
    CHECK(shows(fixture.show(source), 16, 8, {255, 0, 255}));
}
#endif

} // namespace

int main() {
    return lightmorphtest::runTests({
        {"EveryLayoutGivesItsColors", testEveryLayoutGivesItsColors},
        {"TurnedFramesStandUpright", testTurnedFramesStandUpright},
        {"SmallVideosAverageWhatTheyCover", testSmallVideosAverageWhatTheyCover},
        {"HighRangeFitsTheDisplay", testHighRangeFitsTheDisplay},
        {"TexturesServeTheNextFrames", testTexturesServeTheNextFrames},
        #if defined(__linux__) && !defined(__ANDROID__)
        {"DecoderBuffersAreReadInPlace", testDecoderBuffersAreReadInPlace},
        {"RefusedBuffersAreRasterized", testRefusedBuffersAreRasterized},
        #endif
    });
}
