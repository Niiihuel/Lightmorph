//
//  Created by ktiays on 2026/10/4.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Vulkan/Surface.h"
#include "Support/TestSupport.h"
#include <array>
#include <limits>

namespace {

VkSurfaceCapabilitiesKHR capabilities() {
    VkSurfaceCapabilitiesKHR value{};
    value.minImageCount = 2;
    value.maxImageCount = 4;
    value.minImageExtent = {1, 1};
    value.maxImageExtent = {4096, 4096};
    value.currentExtent = {640, 480};
    value.currentTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    value.supportedTransforms = 255;
    return value;
}

void currentWindowOverridesStaleExtent() {
    auto value = capabilities();
    const auto extent = lightmorph::vulkan::surfaceImageExtent(value, 1080, 1920);
    CHECK(extent.has_value());
    CHECK_EQUAL(extent->width, 1080u);
    CHECK_EQUAL(extent->height, 1920u);
}

void rotationsPreserveLogicalExtent() {
    const std::array transforms{
        VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
        VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR,
        VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR,
        VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR,
        VK_SURFACE_TRANSFORM_HORIZONTAL_MIRROR_BIT_KHR,
        VK_SURFACE_TRANSFORM_HORIZONTAL_MIRROR_ROTATE_90_BIT_KHR,
        VK_SURFACE_TRANSFORM_HORIZONTAL_MIRROR_ROTATE_180_BIT_KHR,
        VK_SURFACE_TRANSFORM_HORIZONTAL_MIRROR_ROTATE_270_BIT_KHR,
    };
    const std::array widths{1080u, 1920u, 1080u, 1920u, 1080u, 1920u, 1080u, 1920u};
    const std::array heights{1920u, 1080u, 1920u, 1080u, 1920u, 1080u, 1920u, 1080u};
    for (size_t index = 0; index < transforms.size(); ++index) {
        auto value = capabilities();
        value.currentTransform = transforms[index];
        const auto extent = lightmorph::vulkan::surfaceImageExtent(value, 1080, 1920);
        CHECK(extent.has_value());
        CHECK_EQUAL(extent->width, widths[index]);
        CHECK_EQUAL(extent->height, heights[index]);
        const auto window = lightmorph::vulkan::surfaceWindowExtent(*extent, transforms[index]);
        CHECK_EQUAL(window.width, 1080u);
        CHECK_EQUAL(window.height, 1920u);
    }
}

void limitsApplyInImageCoordinates() {
    auto value = capabilities();
    value.currentTransform = VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR;
    value.minImageExtent = {500, 300};
    value.maxImageExtent = {1600, 900};
    auto extent = lightmorph::vulkan::surfaceImageExtent(value, 1080, 1920);
    CHECK(extent.has_value());
    CHECK_EQUAL(extent->width, 1600u);
    CHECK_EQUAL(extent->height, 900u);
    const auto window = lightmorph::vulkan::surfaceWindowExtent(*extent, value.currentTransform);
    CHECK_EQUAL(window.width, 900u);
    CHECK_EQUAL(window.height, 1600u);
    extent = lightmorph::vulkan::surfaceImageExtent(value, 100, 200);
    CHECK(extent.has_value());
    CHECK_EQUAL(extent->width, 500u);
    CHECK_EQUAL(extent->height, 300u);
}

void unavailableSurfacesAreRejected() {
    auto value = capabilities();
    CHECK_FALSE(lightmorph::vulkan::surfaceImageExtent(value, 0, 100));
    CHECK_FALSE(lightmorph::vulkan::surfaceImageExtent(value, 100, -1));
    value.maxImageExtent = {0, 0};
    CHECK_FALSE(lightmorph::vulkan::surfaceImageExtent(value, 100, 100));
    value = capabilities();
    value.minImageExtent.width = value.maxImageExtent.width + 1;
    CHECK_FALSE(lightmorph::vulkan::surfaceImageExtent(value, 100, 100));
    value = capabilities();
    value.supportedTransforms = VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR;
    CHECK_FALSE(lightmorph::vulkan::surfaceImageExtent(value, 100, 100));
    value = capabilities();
    for (uint32_t transform : {0u, 3u, uint32_t(VK_SURFACE_TRANSFORM_INHERIT_BIT_KHR)}) {
        value.currentTransform = VkSurfaceTransformFlagBitsKHR(transform);
        CHECK_FALSE(lightmorph::vulkan::surfaceImageExtent(value, 100, 100));
    }
}

void imageCountsRespectLimits() {
    auto value = capabilities();
    CHECK_EQUAL(*lightmorph::vulkan::surfaceImageCount(value), 3u);
    // Each image more is a whole window of memory.
    value.minImageCount = 3;
    CHECK_EQUAL(*lightmorph::vulkan::surfaceImageCount(value), 3u);
    value.minImageCount = 4;
    CHECK_EQUAL(*lightmorph::vulkan::surfaceImageCount(value), 4u);
    value.minImageCount = 2;
    value.maxImageCount = 2;
    CHECK_EQUAL(*lightmorph::vulkan::surfaceImageCount(value), 2u);
    value.maxImageCount = 0;
    CHECK_EQUAL(*lightmorph::vulkan::surfaceImageCount(value), 3u);
    value.minImageCount = std::numeric_limits<uint32_t>::max();
    CHECK_EQUAL(*lightmorph::vulkan::surfaceImageCount(value), std::numeric_limits<uint32_t>::max());
    value.maxImageCount = 1;
    CHECK_FALSE(lightmorph::vulkan::surfaceImageCount(value));
    value.minImageCount = 0;
    CHECK_FALSE(lightmorph::vulkan::surfaceImageCount(value));
}

void formatsKeepColorStorageContract() {
    const std::array formats{
        VkSurfaceFormatKHR{VK_FORMAT_R8G8B8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
        VkSurfaceFormatKHR{VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_DISPLAY_P3_NONLINEAR_EXT},
        VkSurfaceFormatKHR{VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
        VkSurfaceFormatKHR{VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
    };
    auto selected = lightmorph::vulkan::surfaceColorFormat(formats);
    CHECK(selected.has_value());
    CHECK_EQUAL(selected->format, VK_FORMAT_B8G8R8A8_UNORM);
    CHECK_FALSE(lightmorph::vulkan::surfaceColorFormat({formats.data(), 2}));
    CHECK_FALSE(lightmorph::vulkan::surfaceColorFormat({}));
    selected = lightmorph::vulkan::surfaceColorFormat({formats.data() + 3, 1});
    CHECK(selected.has_value());
    CHECK_EQUAL(selected->format, VK_FORMAT_R8G8B8A8_UNORM);
}

void alphaIsReadAsTheFrameMeansIt() {
    constexpr VkCompositeAlphaFlagsKHR opaque = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    constexpr VkCompositeAlphaFlagsKHR multiplied = VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR;
    constexpr VkCompositeAlphaFlagsKHR inherited = VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    CHECK_EQUAL(lightmorph::vulkan::surfaceCompositeAlpha(opaque | multiplied, true), VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR);
    CHECK_EQUAL(lightmorph::vulkan::surfaceCompositeAlpha(opaque | multiplied, false), VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR);
    CHECK_EQUAL(lightmorph::vulkan::surfaceCompositeAlpha(opaque | inherited, false), VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR);
    CHECK_EQUAL(lightmorph::vulkan::surfaceCompositeAlpha(opaque, false), VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR);
    CHECK_EQUAL(lightmorph::vulkan::surfaceCompositeAlpha(multiplied, true), VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR);
}

} // namespace

int main() {
    return lightmorphtest::runTests({
        {"Native window overrides stale surface extent", currentWindowOverridesStaleExtent},
        {"All explicit rotations and mirrors preserve logical size", rotationsPreserveLogicalExtent},
        {"Clamping uses attachment coordinates", limitsApplyInImageCoordinates},
        {"Unavailable or unsupported surface rejects creation", unavailableSurfacesAreRejected},
        {"Image counts stay within bounds without overflow", imageCountsRespectLimits},
        {"Format selection preserves color interpretation", formatsKeepColorStorageContract},
        {"Alpha is read as the frame means it", alphaIsReadAsTheFrameMeansIt},
    });
}
