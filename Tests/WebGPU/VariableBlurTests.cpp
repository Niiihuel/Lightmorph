//
//  Created by niihuel on 2026/12/29.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

// A variable blur whose levels fill a part of larger textures, full of something else, draws byte for byte what one
// with textures of its own size does.

#include "Support/VariableBlurParts.h"
#include "Support/WebGPUTestSupport.h"
#include "WebGPU/Filters/VariableBlur.h"
#include "WebGPU/PixelFormat.h"
#include "WebGPU/TexturePool.h"
#include <cstring>
#include <vector>

using namespace lightmorph;
using namespace lightmorph::webgpu;
using lightmorphtest::sharedDevice;

namespace {

struct Host {
    Device &device = sharedDevice();
    TexturePool pool{device.device(), device.capabilities()};
    SurfaceTable surfaces;
    UploadArena uploads{device.device(), WGPUBufferUsage_Storage};
    FrameEncoder encoder{device, surfaces};
    VariableBlurPipelines blurs{device.device()};
    std::array<size_t, 2> spare{};
    const int tolerance = 0;

    void write(const Texture &texture, uint32_t level, const std::vector<uint8_t> &bytes) {
        const WGPUExtent3D extent = {
            std::max(1u, texture.width() >> level), std::max(1u, texture.height() >> level), 1
        };
        WGPUTexelCopyTextureInfo destination = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
        destination.texture = texture.texture();
        destination.mipLevel = level;
        WGPUTexelCopyBufferLayout layout = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
        layout.bytesPerRow = static_cast<uint32_t>(bytes.size() / extent.height);
        layout.rowsPerImage = extent.height;
        wgpuQueueWriteTexture(device.queue(), &destination, bytes.data(), bytes.size(), &layout, &extent);
    }

    template <typename Texel>
    rendering::SurfaceRef content(PixelFormat format, uint32_t width, uint32_t height, Texel texel) {
        const auto texture = pool.acquireTexture(width, height, {format, TextureUsage::RenderTarget});
        const size_t channel = bytesPerTexel(texture->format()) / 4;
        std::vector<uint8_t> bytes(size_t{texture->width()} * texture->height() * 4 * channel);
        for (size_t index = 0; index < bytes.size(); index += channel) {
            const size_t place = index / channel;
            const uint16_t value = texel(static_cast<uint32_t>(place / 4 % texture->width()), place % 4);
            std::memcpy(&bytes[index], &value, channel);
        }
        write(*texture, 0, bytes);
        return surfaces.checkOut(texture, width, height);
    }

    std::vector<uint8_t> draw(const rendering::VariableBlurDraw &draw, uint32_t width, uint32_t height) {
        BlurContext context{
            encoder,
            uploads,
            device.capabilities(),
            [this](size_t width, size_t height, WGPUTextureFormat format, TextureUsage usage) {
                return surfaces.checkOut(pool.acquireTexture(width, height, format, usage), width, height);
            },
            [this](size_t width, size_t height, WGPUTextureFormat format, TextureUsage usage, bool fillsPart) {
                auto texture = pool.acquireTexture(
                    width + (fillsPart ? spare[0] : 0),
                    height + (fillsPart ? spare[1] : 0),
                    format,
                    usage,
                    {.mipmapped = true, .fillsPart = fillsPart}
                );
                CHECK(texture != nullptr);
                for (uint32_t level = 0; level < texture->mipLevelCount(); ++level) {
                    const size_t texels =
                        size_t{std::max(1u, texture->width() >> level)} * std::max(1u, texture->height() >> level);
                    write(*texture, level, std::vector<uint8_t>(texels * bytesPerTexel(format), 0xff));
                }
                return surfaces.checkOut(texture, width, height);
            },
            [this](const rendering::SurfaceRef &surface) { release(surface); },
            [this](const std::shared_ptr<Texture> &texture) { return surfaces.surface(texture); },
        };
        std::string failure;
        const rendering::SurfaceRef output = blurs.draw(context, draw, width, height, 1, failure);
        lightmorphtest::require(output != nullptr, failure.c_str());
        CHECK(encoder.encodeAll("at the test frame's end"));
        encoder.finishFrame();
        uploads.flush(device.queue());
        const CommandBufferHandle commands = encoder.finishCommands();
        WGPUCommandBuffer buffer = commands.get();
        wgpuQueueSubmit(device.queue(), 1, &buffer);
        encoder.discard();
        uploads.reset();
        auto contents = lightmorphtest::readTexture(device, *texture(output));
        CHECK(contents.has_value());
        release(output);
        return std::move(contents->bytes);
    }

    void release(const rendering::SurfaceRef &surface) { pool.releaseTexture(sharedTexture(surface)); }
    void endFrame() { pool.endFrame(); }
};

void testAPartOfATextureDrawsWhatAWholeOneDoes() {
    const uint64_t errors = sharedDevice().errorCount();
    Host host;
    lightmorphtest::compareVariableBlurParts(host, 0, 60);
    lightmorphtest::requireNoDeviceErrors(errors);
}

} // namespace

int main() {
    return lightmorphtest::runTests({
        {"APartOfATextureDrawsWhatAWholeOneDoes", testAPartOfATextureDrawsWhatAWholeOneDoes},
    });
}
