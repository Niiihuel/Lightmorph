//
//  Created by niihuel on 2026/12/29.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

// A variable blur whose levels fill a part of larger images, full of something else, draws byte for byte what one with
// images of its own size does.
//     VulkanVariableBlurTests [first seed] [draws]

#include "Support/VariableBlurParts.h"
#include "Support/VulkanTestSupport.h"
#include "Vulkan/Filters/VariableBlur.h"
#include "Vulkan/TexturePool.h"
#include <cstdlib>
#include <vector>

using namespace lightmorph;
using namespace lightmorph::vulkan;
using lightmorphtest::sharedDevice;

namespace {

struct Host {
    Device &device = sharedDevice();
    TexturePool pool{device};
    SurfaceTable surfaces;
    DescriptorArena descriptors{device};
    UploadArena uploads{device, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT};
    FrameEncoder encoder{device, surfaces, descriptors};
    VariableBlurPipelines blurs{device, encoder};
    std::array<size_t, 2> spare{};
    const int tolerance = [this] {
        VkPhysicalDeviceProperties properties;
        vkGetPhysicalDeviceProperties(device.physicalDevice(), &properties);
        return properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU ? 8 : 0;
    }();

    static void write(Image &image, uint32_t level, const std::vector<uint8_t> &bytes) {
        CHECK(lightmorphtest::writeImageLevel(sharedDevice(), image, bytes.data(), bytes.size(), level));
    }

    template <typename Texel>
    rendering::SurfaceRef content(PixelFormat format, uint32_t width, uint32_t height, Texel texel) {
        const auto image = pool.acquireTexture(width, height, {format, TextureUsage::RenderTarget});
        const size_t channel = bytesPerPixel(image->format()) / 4;
        std::vector<uint8_t> bytes(size_t{image->width()} * image->height() * 4 * channel);
        for (size_t index = 0; index < bytes.size(); index += channel) {
            const size_t place = index / channel;
            const uint16_t value = texel(static_cast<uint32_t>(place / 4 % image->width()), place % 4);
            std::memcpy(&bytes[index], &value, channel);
        }
        write(*image, 0, bytes);
        return surfaces.checkOut(image, width, height);
    }

    std::vector<uint8_t> draw(const rendering::VariableBlurDraw &draw, uint32_t width, uint32_t height) {
        BlurContext context{
            encoder,
            descriptors,
            uploads,
            device,
            [this](size_t width, size_t height, VkFormat format, TextureUsage usage) {
                return surfaces.checkOut(pool.acquireTexture(width, height, format, usage), width, height);
            },
            [this](size_t width, size_t height, VkFormat format, TextureUsage usage, bool fillsPart) {
                auto image = pool.acquireTexture(
                    width + (fillsPart ? spare[0] : 0),
                    height + (fillsPart ? spare[1] : 0),
                    format,
                    usage,
                    {.mipmapped = true, .fillsPart = fillsPart}
                );
                CHECK(image != nullptr);
                for (uint32_t level = 0; level < image->mipLevelCount(); ++level) {
                    const size_t texels =
                        size_t{std::max(1u, image->width() >> level)} * std::max(1u, image->height() >> level);
                    write(*image, level, std::vector<uint8_t>(texels * bytesPerPixel(format), 0xff));
                }
                return surfaces.checkOut(image, width, height);
            },
            [this](const rendering::SurfaceRef &surface) { release(surface); },
            [this](const std::shared_ptr<Image> &image) { return surfaces.surface(image); },
        };
        std::string failure;
        const rendering::SurfaceRef output = blurs.draw(context, draw, width, height, 1, failure);
        lightmorphtest::require(output != nullptr, failure.c_str());
        CHECK(encoder.encodeAll("at the test frame's end"));
        encoder.finishFrame(false);
        Device::SubmissionOptions options;
        options.waitForCompletion = true;
        CHECK_GREATER(device.submitCommands(encoder.takeCommandBuffer(), options), 0u);
        descriptors.endFrame();
        uploads.endFrame();
        encoder.discard();
        auto contents = lightmorphtest::readImageLevel(device, *image(output));
        CHECK(contents.has_value());
        release(output);
        return std::move(contents->bytes);
    }

    void release(const rendering::SurfaceRef &surface) { pool.releaseTexture(sharedImage(surface)); }
    void endFrame() { pool.endFrame(); }
};

unsigned firstSeed = 0;
unsigned draws = 60;

void testAPartOfAnImageDrawsWhatAWholeOneDoes() {
    const uint64_t baseline = sharedDevice().validationIssueCount();
    Host host;
    lightmorphtest::compareVariableBlurParts(host, firstSeed, draws);
    lightmorphtest::requireNoValidationIssues(baseline);
}

} // namespace

int main(int argc, char **argv) {
    firstSeed = argc > 1 ? static_cast<unsigned>(std::strtoul(argv[1], nullptr, 10)) : firstSeed;
    draws = argc > 2 ? static_cast<unsigned>(std::strtoul(argv[2], nullptr, 10)) : draws;
    return lightmorphtest::runTests({
        {"APartOfAnImageDrawsWhatAWholeOneDoes", testAPartOfAnImageDrawsWhatAWholeOneDoes},
    });
}
