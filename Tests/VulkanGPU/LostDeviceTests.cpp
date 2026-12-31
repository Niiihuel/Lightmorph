//
//  Created by niihuel on 2026/12/26.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

// What a GPU that is reset or taken away does to a renderer. The calls that report it are the test's.

#include "Support/VulkanTestSupport.h"
#include "Scene/BlurFilter.h"
#include "Scene/ImageContent.h"
#include "Scene/ShapeLayer.h"
#include "Vulkan/LayerRenderer.h"
#include <algorithm>
#include <chrono>
#include <dlfcn.h>

using namespace lightmorph;
using namespace lightmorphtest;

namespace {

bool lost = false;

template <typename Function>
Function loader(const char *name) {
    return reinterpret_cast<Function>(dlsym(RTLD_NEXT, name));
}

} // namespace

// These take the place of the loader's for the backend, which is linked into the test.
extern "C" {
VKAPI_ATTR VkResult VKAPI_CALL vkQueueSubmit(VkQueue queue, uint32_t count, const VkSubmitInfo *infos, VkFence fence) {
    return lost ? VK_ERROR_DEVICE_LOST : loader<PFN_vkQueueSubmit>("vkQueueSubmit")(queue, count, infos, fence);
}
VKAPI_ATTR VkResult VKAPI_CALL vkGetFenceStatus(VkDevice device, VkFence fence) {
    return lost ? VK_ERROR_DEVICE_LOST : loader<PFN_vkGetFenceStatus>("vkGetFenceStatus")(device, fence);
}
VKAPI_ATTR VkResult VKAPI_CALL vkWaitForFences(VkDevice device, uint32_t count, const VkFence *fences, VkBool32 all, uint64_t timeout) {
    return lost ? VK_ERROR_DEVICE_LOST : loader<PFN_vkWaitForFences>("vkWaitForFences")(device, count, fences, all, timeout);
}
VKAPI_ATTR VkResult VKAPI_CALL vkDeviceWaitIdle(VkDevice device) {
    const VkResult result = loader<PFN_vkDeviceWaitIdle>("vkDeviceWaitIdle")(device);
    return lost ? VK_ERROR_DEVICE_LOST : result;
}
}

namespace {

constexpr uint32_t kSize = 96;

class Photo final : public ImageSource {
public:
    Size pixelSize() const override { return {32, 32}; }
    bool rasterize(size_t width, size_t height, Size, std::vector<uint8_t> &pixels) const override {
        pixels.resize(width * height * 4);
        for (size_t index = 0; index < pixels.size(); ++index) {
            pixels[index] = index % 4 == 3 ? 255 : uint8_t(index * 7);
        }
        return true;
    }
};

/// A renderer and an output on a device of their own.
struct Host {
    std::shared_ptr<vulkan::Device> device = [] {
        vulkan::Device::Options options;
        options.enablesSurfaceExtensions = false;
        return std::shared_ptr<vulkan::Device>(vulkan::Device::create(options));
    }();
    std::shared_ptr<vulkan::OffscreenOutput> output = std::make_shared<vulkan::OffscreenOutput>(*device, kSize, kSize);
    vulkan::LayerRenderer renderer{device};

    explicit Host(const std::shared_ptr<Layer> &root) {
        renderer.setRenderScale(1);
        renderer.setLayer(root);
        renderer.setOutput(output);
    }
    std::vector<uint8_t> picture() {
        const auto contents = readImageLevel(*device, *output->image());
        require(contents.has_value(), "the output could not be read back");
        return contents->bytes;
    }
};

void testANewDeviceDrawsTheSceneOfTheLostOne() {
    auto root = std::make_shared<Layer>();
    root->setFrame(Rect(0, 0, kSize, kSize));
    root->setBackgroundColor({1, 1, 1, 1});
    auto photo = std::make_shared<Layer>();
    photo->setFrame(Rect(8, 8, 40, 40));
    photo->setContent(std::make_shared<ImageContent>(std::make_shared<Photo>()));
    auto circle = std::make_shared<ShapeLayer>();
    circle->setFrame(Rect(40, 40, 32, 32));
    circle->setPath(Path::ellipse(Rect(0, 0, 32, 32)).data());
    circle->setFillColor({1, 0, 0, 1});
    auto blurred = std::make_shared<Layer>();
    blurred->setFrame(Rect(56, 8, 24, 24));
    blurred->setBackgroundColor({0, 0, 1, 1});
    auto blur = std::make_shared<BlurFilter>();
    blur->setRadius(4);
    blurred->setFilters({blur});
    for (const std::shared_ptr<Layer> &layer : {photo, std::static_pointer_cast<Layer>(circle), blurred}) {
        root->addSublayer(layer);
    }

    unsigned reports = 0;
    const auto start = std::chrono::steady_clock::now();
    {
        Host host(root);
        for (int frame = 0; frame < 3; ++frame) {
            circle->setFrame(Rect(40 + frame, 40, 32, 32));
            require(host.renderer.renderIfNeeded(), "the frame was not drawn");
        }
        ScopedDiagnosticSink sink([&](const Diagnostic &diagnostic) {
            reports += diagnostic.message.find("the device was lost") != std::string::npos;
        });
        lost = true;
        for (int frame = 0; frame < 3; ++frame) {
            circle->setFrame(Rect(44 + frame, 40, 32, 32));
            CHECK(!host.renderer.renderIfNeeded());
            CHECK(host.device->isLost());
            // The host still has a frame to draw, on a device that can.
            CHECK(host.renderer.needsRedraw());
        }
    }
    lost = false;
    CHECK_EQUAL(reports, 1u);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(20));

    Host next(root);
    require(next.renderer.renderIfNeeded(), "the new device did not draw");
    const std::vector<uint8_t> drawn = next.picture();
    root->setBackgroundColor({0, 0, 0, 1});
    require(next.renderer.renderIfNeeded(), "the frame was not drawn");
    CHECK(next.picture() != drawn);
    root->setBackgroundColor({1, 1, 1, 1});
    // A renderer that never saw a loss, over layers whose contents no other has drawn.
    photo->setContent(std::make_shared<ImageContent>(std::make_shared<Photo>()));
    Host reference(root);
    require(reference.renderer.renderIfNeeded(), "the reference was not drawn");
    CHECK(reference.picture() == drawn);
}

// NVIDIA's driver for Wayland loses the windows of the others when one of several instances is destroyed.
void testDevicesShareTheirInstance() {
    vulkan::Device::Options options;
    options.enablesSurfaceExtensions = false;
    const auto first = vulkan::Device::create(options);
    const auto second = vulkan::Device::create(options);
    require(first && second, "no device was made");
    CHECK(first->device() != second->device());
    CHECK(first->instance() == second->instance());
}

// On a computer with both, each preference takes its own GPU, and none takes the system's first; with one, all take it.
void testAPreferenceChoosesTheGPU() {
    vulkan::Device::Options options;
    options.enablesSurfaceExtensions = false;
    const auto usual = vulkan::Device::create(options);
    options.prefersLowPower = false;
    const auto fastest = vulkan::Device::create(options);
    options.prefersLowPower = true;
    const auto thrifty = vulkan::Device::create(options);
    require(usual && fastest && thrifty, "no device was made");
    const auto type = [](VkPhysicalDevice device) {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(device, &properties);
        return properties.deviceType;
    };
    uint32_t count = 0;
    vkEnumeratePhysicalDevices(fastest->instance(), &count, nullptr);
    std::vector<VkPhysicalDevice> devices(count);
    vkEnumeratePhysicalDevices(fastest->instance(), &count, devices.data());
    const auto holds = [&](VkPhysicalDeviceType wanted) {
        return std::any_of(devices.begin(), devices.end(), [&](VkPhysicalDevice device) { return type(device) == wanted; });
    };
    if (holds(VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)) {
        CHECK(type(fastest->physicalDevice()) == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU);
    }
    if (holds(VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU)) {
        CHECK(type(thrifty->physicalDevice()) == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU);
    }
    const auto first = std::find_if(devices.begin(), devices.end(), [&](VkPhysicalDevice device) {
        return type(device) == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU || type(device) == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
    });
    CHECK(first == devices.end() || usual->physicalDevice() == *first);
}

} // namespace

int main() {
    // Keeps the driver loaded, whose own allocations are otherwise taken for leaks.
    sharedDevicePtr();
    return runTests({
        {"ANewDeviceDrawsTheSceneOfTheLostOne", testANewDeviceDrawsTheSceneOfTheLostOne},
        {"DevicesShareTheirInstance", testDevicesShareTheirInstance},
        {"APreferenceChoosesTheGPU", testAPreferenceChoosesTheGPU},
    });
}
