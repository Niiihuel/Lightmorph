//
//  Created by ktiays on 2026/11/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Vulkan/Device.h"
#include "Diagnostics/Diagnostics.h"
#include "Scene/VideoFrame.h"
#include "Vulkan/Enumeration.h"
#include <algorithm>
#include <cstdlib>
#include <array>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <random>

#if defined(__ANDROID__)
#include <vulkan/vulkan_android.h>
#endif

namespace lightmorph::vulkan {

namespace {

constexpr const char *kCategory = "VulkanDevice";

struct OwnedInstance {
    explicit OwnedInstance(VkInstance made) : instance(made) {}
    ~OwnedInstance() { vkDestroyInstance(instance, nullptr); }
    OwnedInstance(const OwnedInstance &) = delete;
    OwnedInstance &operator=(const OwnedInstance &) = delete;

    const VkInstance instance;
};

/// Devices with the same extensions and drivers have one instance, which goes with the last of them. NVIDIA's driver for Wayland
/// (620.85) crashes in every other window of the process once any instance is destroyed.
struct SharedInstances {
    std::mutex mutex;
    std::map<std::vector<std::string>, std::weak_ptr<const OwnedInstance>> made;
};

SharedInstances &sharedInstances() {
    static SharedInstances shared;
    return shared;
}

constexpr std::array<VkFormat, 12> kQueriedFormats = {
    VK_FORMAT_R8_UNORM,
    VK_FORMAT_R8G8_UNORM,
    VK_FORMAT_R16_UNORM,
    VK_FORMAT_R16G16_UNORM,
    VK_FORMAT_R16G16_SFLOAT,
    VK_FORMAT_R32_SFLOAT,
    VK_FORMAT_B8G8R8A8_UNORM,
    VK_FORMAT_R8G8B8A8_UNORM,
    VK_FORMAT_A2B10G10R10_UNORM_PACK32,
    VK_FORMAT_R16G16B16A16_UNORM,
    VK_FORMAT_R16G16B16A16_SFLOAT,
    VK_FORMAT_R32G32B32A32_SFLOAT,
};

bool hasExtension(const std::vector<VkExtensionProperties> &extensions, const char *name) {
    return std::any_of(extensions.begin(), extensions.end(), [&](const VkExtensionProperties &property) {
        return std::strcmp(property.extensionName, name) == 0;
    });
}

/// FNV-1a, eight bytes at a time.
uint64_t checksum(const std::vector<uint8_t> &data) {
    uint64_t hash = 0xcbf29ce484222325 ^ data.size();
    for (size_t offset = 0; offset < data.size(); offset += sizeof hash) {
        uint64_t word = 0;
        std::memcpy(&word, data.data() + offset, std::min(sizeof word, data.size() - offset));
        hash = (hash ^ word) * 0x100000001b3;
        hash ^= hash >> 32;
    }
    return hash;
}

} // namespace

VkFormatFeatureFlags DeviceCapabilities::optimalFeatures(VkFormat format) const {
    const auto found = optimalFormatFeatures.find(static_cast<uint32_t>(format));
    return found != optimalFormatFeatures.end() ? found->second : 0;
}

bool DeviceCapabilities::supportsFormat(VkFormat format, VkImageUsageFlags usage, bool blendedAttachment) const {
    if (format == VK_FORMAT_UNDEFINED || usage == 0) {
        return false;
    }
    const VkFormatFeatureFlags features = optimalFeatures(format);
    if ((usage & VK_IMAGE_USAGE_SAMPLED_BIT) && !(features & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT)) {
        return false;
    }
    if ((usage & VK_IMAGE_USAGE_STORAGE_BIT) && !(features & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT)) {
        return false;
    }
    if ((usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) && !(features & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT)) {
        return false;
    }
    if (blendedAttachment && !(features & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT)) {
        return false;
    }
    if ((usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) && features != 0) {
        // Vulkan 1.0 implies transfer support on optimal color/sampled images unless VK_KHR_maintenance1
        // advertises explicit transfer flags; check explicit flags only if either transfer bit is set.
        const VkFormatFeatureFlags transferMask = VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
        if ((features & transferMask) != 0 && !(features & VK_FORMAT_FEATURE_TRANSFER_SRC_BIT)) {
            return false;
        }
    }
    if ((usage & VK_IMAGE_USAGE_TRANSFER_DST_BIT) && features != 0) {
        const VkFormatFeatureFlags transferMask = VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
        if ((features & transferMask) != 0 && !(features & VK_FORMAT_FEATURE_TRANSFER_DST_BIT)) {
            return false;
        }
    }
    return features != 0;
}

bool DeviceCapabilities::supportsLinearFiltering(VkFormat format) const {
    return (optimalFeatures(format) & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) != 0;
}

bool DeviceCapabilities::supportsLinearBlit(VkFormat format) const {
    const VkFormatFeatureFlags required =
        VK_FORMAT_FEATURE_BLIT_SRC_BIT |
        VK_FORMAT_FEATURE_BLIT_DST_BIT |
        VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    return (optimalFeatures(format) & required) == required;
}

VKAPI_ATTR VkBool32 VKAPI_CALL Device::receiveValidation(
    VkDebugUtilsMessageSeverityFlagBitsEXT,
    VkDebugUtilsMessageTypeFlagsEXT,
    const VkDebugUtilsMessengerCallbackDataEXT *data,
    void *userData
) {
    auto &owner = *static_cast<Device *>(userData);
    ++owner.validationIssueCount_;
    const char *idName = (data && data->pMessageIdName) ? data->pMessageIdName : "Validation";
    const char *text = (data && data->pMessage) ? data->pMessage : "";
    const std::string formatted = diagnostics::message(idName, ": ", text);
    bool first = false;
    {
        std::lock_guard<std::mutex> lock(owner.validationMutex_);
        first = owner.validationMessages_.insert(formatted).second;
    }
    if (first) {
        LIGHTMORPH_REPORT_ERROR("VulkanValidation", formatted);
    }
    return VK_FALSE;
}

std::shared_ptr<Device> Device::create(const Options &options) {
    std::shared_ptr<Device> instance(new Device());
    if (!instance->initialize(options)) {
        return nullptr;
    }
    return instance;
}

Device::~Device() {
    if (device_ != VK_NULL_HANDLE) {
        waitUntilIdle();
        for (VkCommandBuffer buffer : freeCommandBuffers_) {
            vkFreeCommandBuffers(device_, commandPool_, 1, &buffer);
        }
        freeCommandBuffers_.clear();
        for (VkFence fence : freeFences_) {
            vkDestroyFence(device_, fence, nullptr);
        }
        freeFences_.clear();
        for (const auto &[count, queryPool] : freeTimestampPools_) {
            (void)count;
            if (queryPool != VK_NULL_HANDLE) {
                vkDestroyQueryPool(device_, queryPool, nullptr);
            }
        }
        freeTimestampPools_.clear();
        for (const auto &[key, sampler] : samplers_) {
            if (sampler != VK_NULL_HANDLE) {
                vkDestroySampler(device_, sampler, nullptr);
            }
        }
        samplers_.clear();
        if (pipelineCache_ != VK_NULL_HANDLE) {
            storePipelineCache();
            vkDestroyPipelineCache(device_, pipelineCache_, nullptr);
            pipelineCache_ = VK_NULL_HANDLE;
        }
        if (commandPool_ != VK_NULL_HANDLE) {
            vkDestroyCommandPool(device_, commandPool_, nullptr);
            commandPool_ = VK_NULL_HANDLE;
        }
        imageMemory_.destroy();
        videoDecoding_.reset();
        deviceOwner_.reset();
        device_ = VK_NULL_HANDLE;
    }
    if (messenger_ != VK_NULL_HANDLE && instance_ != VK_NULL_HANDLE) {
        const auto destroyMessenger = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance_, "vkDestroyDebugUtilsMessengerEXT")
        );
        if (destroyMessenger) {
            destroyMessenger(instance_, messenger_, nullptr);
        }
        messenger_ = VK_NULL_HANDLE;
    }
    instanceOwner_.reset();
    instance_ = VK_NULL_HANDLE;
}

bool Device::initialize(const Options &options) {
    enablesValidation_ = options.enablesValidation;

    VkApplicationInfo application{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    application.pApplicationName = "Lightmorph";
    application.pEngineName = "Lightmorph";
    application.apiVersion = VK_API_VERSION_1_0;
    const auto enumerateVersion = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(
        vkGetInstanceProcAddr(VK_NULL_HANDLE, "vkEnumerateInstanceVersion")
    );
    if (enumerateVersion) {
        uint32_t version = VK_API_VERSION_1_0;
        if (enumerateVersion(&version) == VK_SUCCESS) {
            #if defined(__ANDROID__)
            const uint32_t newest = VK_API_VERSION_1_1;
            #else
            // What decoders of videos ask for.
            const uint32_t newest = VK_API_VERSION_1_3;
            #endif
            application.apiVersion = std::min(version, newest);
        }
    }

    std::vector<VkExtensionProperties> availableInstanceExtensions;
    if (enumerate(availableInstanceExtensions, [](uint32_t *count, VkExtensionProperties *values) {
            return vkEnumerateInstanceExtensionProperties(nullptr, count, values);
        }) != VK_SUCCESS) {
        LIGHTMORPH_REPORT_ERROR(kCategory, "vkEnumerateInstanceExtensionProperties failed");
        return false;
    }

    std::vector<const char *> instanceExtensions;
    if (options.enablesSurfaceExtensions) {
        if (hasExtension(availableInstanceExtensions, VK_KHR_SURFACE_EXTENSION_NAME)) {
            instanceExtensions.push_back(VK_KHR_SURFACE_EXTENSION_NAME);
        }
        #if defined( VK_KHR_android_surface )
        if (hasExtension(availableInstanceExtensions, VK_KHR_ANDROID_SURFACE_EXTENSION_NAME)) {
            instanceExtensions.push_back(VK_KHR_ANDROID_SURFACE_EXTENSION_NAME);
        }
        #endif
        for (const std::string &name : options.surfaceInstanceExtensions) {
            const bool requested = std::any_of(instanceExtensions.begin(), instanceExtensions.end(), [&](const char *other) {
                return name == other;
            });
            if (!requested && hasExtension(availableInstanceExtensions, name.c_str())) {
                instanceExtensions.push_back(name.c_str());
            }
        }
        #if defined( VK_EXT_surface_maintenance1 )
        const std::array<const char *, 3> maintenanceExtensions = {
            VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME,
            VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME,
            VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME,
        };
        const bool hasSurfaceMaintenance = std::all_of(
            maintenanceExtensions.begin(),
            maintenanceExtensions.end(),
            [&](const char *name) { return hasExtension(availableInstanceExtensions, name); }
        );
        if (hasSurfaceMaintenance) {
            capabilities_.supportsSurfaceMaintenance = true;
            for (const char *name : maintenanceExtensions) {
                const bool requested = std::any_of(
                    options.surfaceInstanceExtensions.begin(),
                    options.surfaceInstanceExtensions.end(),
                    [&](const std::string &other) { return other == name; }
                );
                if (!requested) {
                    instanceExtensions.push_back(name);
                }
            }
            if (hasExtension(availableInstanceExtensions, VK_KHR_EXTERNAL_FENCE_CAPABILITIES_EXTENSION_NAME)) {
                instanceExtensions.push_back(VK_KHR_EXTERNAL_FENCE_CAPABILITIES_EXTENSION_NAME);
            }
        }
        #endif
    }

    const char *validationLayer = "VK_LAYER_KHRONOS_validation";
    VkDebugUtilsMessengerCreateInfoEXT messengerInfo{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    const VkValidationFeatureEnableEXT syncValidation = VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
    VkValidationFeaturesEXT validationFeatures{VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT};
    if (enablesValidation_) {
        std::vector<VkLayerProperties> layers;
        if (enumerate(layers, [](uint32_t *count, VkLayerProperties *values) {
                return vkEnumerateInstanceLayerProperties(count, values);
            }) != VK_SUCCESS) {
            LIGHTMORPH_REPORT_ERROR(kCategory, "vkEnumerateInstanceLayerProperties failed");
            return false;
        }
        const bool layerPresent = std::any_of(layers.begin(), layers.end(), [&](const VkLayerProperties &layer) {
            return std::strcmp(layer.layerName, validationLayer) == 0;
        });
        if (!layerPresent) {
            LIGHTMORPH_REPORT_ERROR(kCategory, "Requested VK_LAYER_KHRONOS_validation is unavailable");
            return false;
        }
        bool hasDebugUtils = hasExtension(availableInstanceExtensions, VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        bool hasValidationFeatures = hasExtension(availableInstanceExtensions, VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME);
        std::vector<VkExtensionProperties> layerExtensions;
        if (enumerate(layerExtensions, [&](uint32_t *count, VkExtensionProperties *values) {
                return vkEnumerateInstanceExtensionProperties(validationLayer, count, values);
            }) == VK_SUCCESS) {
            hasDebugUtils = hasDebugUtils || hasExtension(layerExtensions, VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
            hasValidationFeatures = hasValidationFeatures || hasExtension(layerExtensions, VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME);
        }
        if (!hasDebugUtils || !hasValidationFeatures) {
            LIGHTMORPH_REPORT_ERROR(kCategory, "Requested validation requires debug utils and synchronization validation features");
            return false;
        }
        instanceExtensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        instanceExtensions.push_back(VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME);

        messengerInfo.messageSeverity =
            VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
            VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        messengerInfo.messageType =
            VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
            VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
            VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
        messengerInfo.pfnUserCallback = &Device::receiveValidation;
        messengerInfo.pUserData = this;

        validationFeatures.pNext = &messengerInfo;
        validationFeatures.enabledValidationFeatureCount = 1;
        validationFeatures.pEnabledValidationFeatures = &syncValidation;
    }

    VkInstanceCreateInfo instanceInfo{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    instanceInfo.pApplicationInfo = &application;
    instanceInfo.enabledExtensionCount = static_cast<uint32_t>(instanceExtensions.size());
    instanceInfo.ppEnabledExtensionNames = instanceExtensions.data();
    if (enablesValidation_) {
        instanceInfo.enabledLayerCount = 1;
        instanceInfo.ppEnabledLayerNames = &validationLayer;
        instanceInfo.pNext = &validationFeatures;
    }
    {
        SharedInstances &shared = sharedInstances();
        const std::scoped_lock lock(shared.mutex);
        std::vector<std::string> key(instanceExtensions.begin(), instanceExtensions.end());
        for (const char *variable : {"VK_LOADER_DRIVERS_SELECT", "VK_LOADER_DRIVERS_DISABLE"}) {
            const char *drivers = std::getenv(variable);
            key.emplace_back(drivers ? drivers : "");
        }
        auto &made = shared.made[std::move(key)];
        // With validation each has its own, which reports to its device until the end.
        if (const auto other = enablesValidation_ ? nullptr : made.lock()) {
            instance_ = other->instance;
            instanceOwner_ = other;
        } else {
            if (vkCreateInstance(&instanceInfo, nullptr, &instance_) != VK_SUCCESS) {
                LIGHTMORPH_REPORT_ERROR(kCategory, "vkCreateInstance failed");
                return false;
            }
            const auto owner = std::make_shared<const OwnedInstance>(instance_);
            instanceOwner_ = owner;
            if (!enablesValidation_) {
                made = owner;
            }
        }
    }

    if (enablesValidation_) {
        const auto createMessenger = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance_, "vkCreateDebugUtilsMessengerEXT")
        );
        if (!createMessenger || createMessenger(instance_, &messengerInfo, nullptr, &messenger_) != VK_SUCCESS) {
            LIGHTMORPH_REPORT_ERROR(kCategory, "vkCreateDebugUtilsMessengerEXT failed");
            return false;
        }
        LIGHTMORPH_TRACE("VulkanValidation", "Khronos validation enabled (including synchronization)");
    }

    std::vector<VkPhysicalDevice> physicalDevices;
    if (enumerate(physicalDevices, [&](uint32_t *count, VkPhysicalDevice *values) {
            return vkEnumeratePhysicalDevices(instance_, count, values);
        }) != VK_SUCCESS || physicalDevices.empty()) {
        LIGHTMORPH_REPORT_ERROR(kCategory, "no Vulkan physical device is available");
        return false;
    }

    // Prefer discrete or integrated GPUs over software devices when multiple exist. Between those two the first one:
    // the loader of Windows and Mesa's layer on Linux list them in the system's order (`DRI_PRIME`, then the compositor's).
    int bestScore = -1;
    uint32_t chosenTimestampValidBits = 0;
    for (VkPhysicalDevice candidate : physicalDevices) {
        std::vector<VkQueueFamilyProperties> families;
        uint32_t familyCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &familyCount, nullptr);
        if (familyCount == 0) {
            continue;
        }
        families.resize(familyCount);
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &familyCount, families.data());

        std::optional<uint32_t> chosenFamily;
        const VkQueueFlags requiredFlags = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
        for (uint32_t index = 0; index < familyCount; ++index) {
            if ((families[index].queueFlags & requiredFlags) == requiredFlags && families[index].queueCount > 0 &&
                (!options.supportsPresentation || options.supportsPresentation(instance_, candidate, index))) {
                chosenFamily = index;
                break;
            }
        }
        if (!chosenFamily) {
            continue;
        }
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(candidate, &properties);
        int score = 1;
        const bool isIntegrated = properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
        if (isIntegrated || properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
            score = options.prefersLowPower == isIntegrated ? 4 : 3;
        } else if (properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU) {
            score = 2;
        }
        if (score > bestScore) {
            bestScore = score;
            physicalDevice_ = candidate;
            queueFamilyIndex_ = *chosenFamily;
            chosenTimestampValidBits = families[*chosenFamily].timestampValidBits;
        }
    }
    if (physicalDevice_ == VK_NULL_HANDLE) {
        LIGHTMORPH_REPORT_ERROR(kCategory, "no graphics+compute Vulkan queue family is available");
        return false;
    }

    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(physicalDevice_, &properties);
    vkGetPhysicalDeviceMemoryProperties(physicalDevice_, &memoryProperties_);
    for (uint32_t index = 0; index < memoryProperties_.memoryTypeCount; ++index) {
        if ((memoryProperties_.memoryTypes[index].propertyFlags & VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT) != 0) {
            capabilities_.supportsLazilyAllocatedMemory = true;
            break;
        }
    }

    capabilities_.maxTextureDimension2D = properties.limits.maxImageDimension2D;
    capabilities_.minUniformBufferOffsetAlignment =
        std::max<uint32_t>(1u, static_cast<uint32_t>(properties.limits.minUniformBufferOffsetAlignment));
    capabilities_.minStorageBufferOffsetAlignment =
        std::max<uint32_t>(1u, static_cast<uint32_t>(properties.limits.minStorageBufferOffsetAlignment));
    capabilities_.optimalBufferCopyOffsetAlignment =
        std::max<uint32_t>(4u, static_cast<uint32_t>(properties.limits.optimalBufferCopyOffsetAlignment));
    capabilities_.optimalBufferCopyRowPitchAlignment =
        std::max<uint32_t>(4u, static_cast<uint32_t>(properties.limits.optimalBufferCopyRowPitchAlignment));
    capabilities_.maxStorageBufferRange = properties.limits.maxStorageBufferRange;
    capabilities_.maxSamplerAnisotropy = std::max(1.0f, properties.limits.maxSamplerAnisotropy);
    capabilities_.timestampPeriodNS = properties.limits.timestampPeriod;
    capabilities_.timestampValidBits = chosenTimestampValidBits;
    capabilities_.supportsTimestamps =
        properties.limits.timestampPeriod > 0.0f && chosenTimestampValidBits > 0;

    for (VkFormat format : kQueriedFormats) {
        VkFormatProperties formatProperties{};
        vkGetPhysicalDeviceFormatProperties(physicalDevice_, format, &formatProperties);
        capabilities_.optimalFormatFeatures[static_cast<uint32_t>(format)] = formatProperties.optimalTilingFeatures;
    }

    VkPhysicalDeviceFeatures supportedFeatures{};
    vkGetPhysicalDeviceFeatures(physicalDevice_, &supportedFeatures);
    VkPhysicalDeviceFeatures enabledFeatures{};
    if (supportedFeatures.dualSrcBlend) {
        enabledFeatures.dualSrcBlend = VK_TRUE;
        capabilities_.supportsDualSourceBlend = true;
    }
    if (supportedFeatures.independentBlend) {
        enabledFeatures.independentBlend = VK_TRUE;
        capabilities_.supportsIndependentBlend = true;
    }
    if (supportedFeatures.samplerAnisotropy) {
        enabledFeatures.samplerAnisotropy = VK_TRUE;
        capabilities_.supportsSamplerAnisotropy = true;
    }

    std::vector<VkExtensionProperties> deviceExtensions;
    if (enumerate(deviceExtensions, [&](uint32_t *count, VkExtensionProperties *values) {
            return vkEnumerateDeviceExtensionProperties(physicalDevice_, nullptr, count, values);
        }) != VK_SUCCESS) {
        LIGHTMORPH_REPORT_ERROR(kCategory, "vkEnumerateDeviceExtensionProperties failed");
        return false;
    }

    std::vector<const char *> enabledDeviceExtensions;
    if (options.enablesSurfaceExtensions && hasExtension(deviceExtensions, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) {
        enabledDeviceExtensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
        if (hasExtension(deviceExtensions, VK_KHR_INCREMENTAL_PRESENT_EXTENSION_NAME)) {
            enabledDeviceExtensions.push_back(VK_KHR_INCREMENTAL_PRESENT_EXTENSION_NAME);
            capabilities_.supportsIncrementalPresent = true;
        }
        if (hasExtension(deviceExtensions, VK_GOOGLE_DISPLAY_TIMING_EXTENSION_NAME)) {
            enabledDeviceExtensions.push_back(VK_GOOGLE_DISPLAY_TIMING_EXTENSION_NAME);
            capabilities_.supportsPresentationTime = true;
        }
    }

    auto getFeatures2 = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2KHR>(
        vkGetInstanceProcAddr(instance_, "vkGetPhysicalDeviceFeatures2KHR")
    );
    if (!getFeatures2) {
        getFeatures2 = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2KHR>(
            vkGetInstanceProcAddr(instance_, "vkGetPhysicalDeviceFeatures2")
        );
    }

    void *devicePNext = nullptr;
    #if defined( VK_EXT_swapchain_maintenance1 )
    VkPhysicalDeviceSwapchainMaintenance1FeaturesEXT swapchainMaintenanceFeatures{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_EXT
    };
    if (getFeatures2 && capabilities_.supportsSurfaceMaintenance &&
        hasExtension(deviceExtensions, VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2KHR features2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2_KHR};
        features2.pNext = &swapchainMaintenanceFeatures;
        getFeatures2(physicalDevice_, &features2);
        if (swapchainMaintenanceFeatures.swapchainMaintenance1 == VK_TRUE) {
            capabilities_.supportsPresentationFences = true;
            enabledDeviceExtensions.push_back(VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME);
            swapchainMaintenanceFeatures.pNext = devicePNext;
            devicePNext = &swapchainMaintenanceFeatures;
        }
    }
    #endif

    #if defined( VK_KHR_driver_properties )
    if (hasExtension(deviceExtensions, VK_KHR_DRIVER_PROPERTIES_EXTENSION_NAME)) {
        auto getProperties2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2KHR>(
            vkGetInstanceProcAddr(instance_, "vkGetPhysicalDeviceProperties2KHR")
        );
        if (!getProperties2) {
            getProperties2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2KHR>(
                vkGetInstanceProcAddr(instance_, "vkGetPhysicalDeviceProperties2")
            );
        }
        if (getProperties2) {
            VkPhysicalDeviceDriverPropertiesKHR driver{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES_KHR};
            VkPhysicalDeviceProperties2KHR properties2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2_KHR};
            properties2.pNext = &driver;
            getProperties2(physicalDevice_, &properties2);
            capabilities_.clearsWaitForShading = driver.driverID == VK_DRIVER_ID_MESA_RADV_KHR;
        }
    }
    #endif

    #if defined( VK_EXT_image_compression_control )
    VkPhysicalDeviceImageCompressionControlFeaturesEXT compressionFeatures{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_COMPRESSION_CONTROL_FEATURES_EXT
    };
    if (getFeatures2 && std::string_view(properties.deviceName).find("RADV PHOENIX") != std::string_view::npos &&
        hasExtension(deviceExtensions, VK_EXT_IMAGE_COMPRESSION_CONTROL_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2KHR features2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2_KHR};
        features2.pNext = &compressionFeatures;
        getFeatures2(physicalDevice_, &features2);
        if (compressionFeatures.imageCompressionControl == VK_TRUE) {
            capabilities_.compressionLosesBlocks = true;
            enabledDeviceExtensions.push_back(VK_EXT_IMAGE_COMPRESSION_CONTROL_EXTENSION_NAME);
            compressionFeatures.pNext = devicePNext;
            devicePNext = &compressionFeatures;
        }
    }
    #endif

    #if defined( VK_EXT_rasterization_order_attachment_access )
    VkPhysicalDeviceRasterizationOrderAttachmentAccessFeaturesEXT rasterOrderFeatures{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_FEATURES_EXT
    };
    if (getFeatures2 &&
        hasExtension(deviceExtensions, VK_EXT_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2KHR features2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2_KHR};
        features2.pNext = &rasterOrderFeatures;
        getFeatures2(physicalDevice_, &features2);
        if (rasterOrderFeatures.rasterizationOrderColorAttachmentAccess == VK_TRUE) {
            rasterOrderFeatures.rasterizationOrderDepthAttachmentAccess = VK_FALSE;
            rasterOrderFeatures.rasterizationOrderStencilAttachmentAccess = VK_FALSE;
            capabilities_.ownReads = OwnReads::ordered;
            enabledDeviceExtensions.push_back(VK_EXT_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_EXTENSION_NAME);
            rasterOrderFeatures.pNext = devicePNext;
            devicePNext = &rasterOrderFeatures;
        }
    }
    #endif

    // What the driver offers is above. What it is trusted with is here.
    constexpr uint32_t kQualcomm = 0x5143;
    constexpr uint32_t kArm = 0x13B5;
    capabilities_.copiesBGRAThroughTemporary = properties.vendorID == kQualcomm;
    if (properties.vendorID == kQualcomm && capabilities_.ownReads == OwnReads::ordered) {
        // Its draws read what was there before the pass drew (Adreno 830): masked corners showed what they cover.
        capabilities_.ownReads = OwnReads::barriers;
    }
    capabilities_.ownReadsNeedSecondSubpass = properties.vendorID == kQualcomm;
    // Any version of the driver may do it, and what avoids it costs nothing.
    capabilities_.leavesWindowImagesUnset = properties.vendorID == kArm;
    if (const char *value = std::getenv("LIGHTMORPH_OWN_READS")) {
        const std::string_view name(value);
        if (name == "none") {
            capabilities_.ownReads = OwnReads::none;
        } else if (name == "barriers") {
            capabilities_.ownReads = OwnReads::barriers;
            capabilities_.ownReadsNeedSecondSubpass = false;
        } else if (name == "subpass") {
            capabilities_.ownReads = OwnReads::barriers;
            capabilities_.ownReadsNeedSecondSubpass = true;
        }
    }

    #if defined(__linux__) && !defined(__ANDROID__)
    // With the version 1.1 come the extensions these are made over.
    const std::array<const char *, 4> bufferExtensions = {
        VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME,
        VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME,
        VK_EXT_IMAGE_DRM_FORMAT_MODIFIER_EXTENSION_NAME,
        VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME,
    };
    if (application.apiVersion >= VK_API_VERSION_1_1 && properties.apiVersion >= VK_API_VERSION_1_1 &&
        hasExtension(deviceExtensions, VK_KHR_IMAGE_FORMAT_LIST_EXTENSION_NAME) &&
        std::all_of(bufferExtensions.begin(), bufferExtensions.end(), [&](const char *name) {
            return hasExtension(deviceExtensions, name);
        })) {
        capabilities_.importsDMABuffers = true;
        enabledDeviceExtensions.push_back(VK_KHR_IMAGE_FORMAT_LIST_EXTENSION_NAME);
        enabledDeviceExtensions.insert(enabledDeviceExtensions.end(), bufferExtensions.begin(), bufferExtensions.end());
    }
    #endif

    #if defined(__ANDROID__)
    VkPhysicalDeviceSamplerYcbcrConversionFeatures conversionFeatures{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SAMPLER_YCBCR_CONVERSION_FEATURES
    };
    if (getFeatures2 && application.apiVersion >= VK_API_VERSION_1_1 && properties.apiVersion >= VK_API_VERSION_1_1 &&
        hasExtension(deviceExtensions, VK_ANDROID_EXTERNAL_MEMORY_ANDROID_HARDWARE_BUFFER_EXTENSION_NAME) &&
        hasExtension(deviceExtensions, VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2KHR features2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2_KHR};
        features2.pNext = &conversionFeatures;
        getFeatures2(physicalDevice_, &features2);
        if (conversionFeatures.samplerYcbcrConversion == VK_TRUE) {
            capabilities_.importsHardwareBuffers = true;
            enabledDeviceExtensions.push_back(VK_ANDROID_EXTERNAL_MEMORY_ANDROID_HARDWARE_BUFFER_EXTENSION_NAME);
            enabledDeviceExtensions.push_back(VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME);
            conversionFeatures.pNext = devicePNext;
            devicePNext = &conversionFeatures;
        }
    }
    #endif

    #if defined(__ANDROID__)
    const bool exportsFences = hasExtension(deviceExtensions, VK_KHR_EXTERNAL_FENCE_FD_EXTENSION_NAME) &&
                               properties.apiVersion >= VK_API_VERSION_1_1 && application.apiVersion >= VK_API_VERSION_1_1;
    if (exportsFences) {
        enabledDeviceExtensions.push_back(VK_KHR_EXTERNAL_FENCE_FD_EXTENSION_NAME);
    }
    #endif

    #if defined( VK_EXT_memory_budget )
    if (application.apiVersion >= VK_API_VERSION_1_1 && properties.apiVersion >= VK_API_VERSION_1_1 &&
        hasExtension(deviceExtensions, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME)) {
        enabledDeviceExtensions.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
        getMemoryProperties2_ = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties2>(
            vkGetInstanceProcAddr(instance_, "vkGetPhysicalDeviceMemoryProperties2")
        );
    }
    #endif

    std::shared_ptr<VideoDecodingDevice> decoding;
    if (application.apiVersion >= VK_API_VERSION_1_3 && properties.apiVersion >= VK_API_VERSION_1_3) {
        decoding = supportedVideoDecoding(physicalDevice_, queueFamilyIndex_, deviceExtensions);
    }
    VkBaseOutStructure *lastDecodingFeatures = nullptr;
    if (decoding) {
        #if defined(_WIN32)
        // Wine shares with others the memory of FFmpeg's pictures, which asks for it with nobody to share it with, and
        // crashes without this. FFmpeg is not told of it, and shares nothing.
        if (hasExtension(deviceExtensions, "VK_KHR_external_memory_win32")) {
            enabledDeviceExtensions.push_back("VK_KHR_external_memory_win32");
        }
        #endif
        enabledDeviceExtensions.insert(
            enabledDeviceExtensions.end(), decoding->extensions.begin(), decoding->extensions.end()
        );
        lastDecodingFeatures = static_cast<VkBaseOutStructure *>(decoding->features.pNext);
        while (lastDecodingFeatures->pNext) {
            lastDecodingFeatures = lastDecodingFeatures->pNext;
        }
        lastDecodingFeatures->pNext = static_cast<VkBaseOutStructure *>(devicePNext);
        devicePNext = decoding->features.pNext;
        decoding->features.features = enabledFeatures;
    }

    std::vector<VideoDecodingDevice::Queues> queues{{queueFamilyIndex_, 1}};
    if (decoding) {
        queues.push_back(decoding->computing);
        queues.push_back(decoding->decoding);
    }
    uint32_t mostQueues = 1;
    for (const auto &family : queues) {
        mostQueues = std::max(mostQueues, family.count);
    }
    const std::vector<float> priorities(mostQueues, 1.0f);
    std::vector<VkDeviceQueueCreateInfo> queueInfos;
    for (const auto &family : queues) {
        VkDeviceQueueCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        info.queueFamilyIndex = family.family;
        info.queueCount = family.count;
        info.pQueuePriorities = priorities.data();
        queueInfos.push_back(info);
    }

    VkDeviceCreateInfo deviceInfo{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    deviceInfo.queueCreateInfoCount = static_cast<uint32_t>(queueInfos.size());
    deviceInfo.pQueueCreateInfos = queueInfos.data();
    deviceInfo.enabledExtensionCount = static_cast<uint32_t>(enabledDeviceExtensions.size());
    deviceInfo.ppEnabledExtensionNames = enabledDeviceExtensions.data();
    deviceInfo.pEnabledFeatures = &enabledFeatures;
    deviceInfo.pNext = devicePNext;

    if (vkCreateDevice(physicalDevice_, &deviceInfo, nullptr, &device_) != VK_SUCCESS) {
        LIGHTMORPH_REPORT_ERROR(kCategory, "vkCreateDevice failed");
        return false;
    }
    deviceOwner_ = std::shared_ptr<const void>(
        device_, [device = device_, instance = instanceOwner_](const void *) mutable {
            vkDestroyDevice(device, nullptr);
            instance.reset();
        }
    );
    if (decoding) {
        lastDecodingFeatures->pNext = nullptr;
        decoding->instance = instance_;
        decoding->device = device_;
        decoding->owner = deviceOwner_;
        videoDecoding_ = std::move(decoding);
    }
    setVideoDecodingVulkanDevice(videoDecoding_);
    vkGetDeviceQueue(device_, queueFamilyIndex_, 0, &queue_);
    #if defined(__ANDROID__)
    if (exportsFences) {
        getFenceFd_ = reinterpret_cast<PFN_vkGetFenceFdKHR>(vkGetDeviceProcAddr(device_, "vkGetFenceFdKHR"));
    }
    #endif
    imageMemory_.initialize(device_, memoryProperties_);
    #if defined(__linux__) && !defined(__ANDROID__)
    if (capabilities_.importsDMABuffers && hasExtension(deviceExtensions, VK_EXT_PHYSICAL_DEVICE_DRM_EXTENSION_NAME)) {
        VkPhysicalDeviceDrmPropertiesEXT node{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRM_PROPERTIES_EXT};
        VkPhysicalDeviceProperties2 properties2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        properties2.pNext = &node;
        vkGetPhysicalDeviceProperties2(physicalDevice_, &properties2);
        if (node.hasRender) {
            setVideoDecodingDevice("/dev/dri/renderD" + std::to_string(node.renderMinor));
        }
    }
    #endif

    VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT | VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    poolInfo.queueFamilyIndex = queueFamilyIndex_;
    if (vkCreateCommandPool(device_, &poolInfo, nullptr, &commandPool_) != VK_SUCCESS) {
        LIGHTMORPH_REPORT_ERROR(kCategory, "vkCreateCommandPool failed");
        return false;
    }

    loadPipelineCache(options.pipelineCacheDirectory);

    return createSamplers();
}

void Device::loadPipelineCache(const std::filesystem::path &directory) {
    std::vector<uint8_t> data;
    if (!directory.empty()) {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(physicalDevice_, &properties);
        // The identifier changes with the driver, whose pipelines another one cannot read.
        std::string name = "pipelines-";
        for (const uint8_t byte : properties.pipelineCacheUUID) {
            constexpr char digits[] = "0123456789abcdef";
            name += digits[byte >> 4];
            name += digits[byte & 15];
        }
        pipelineCachePath_ = directory / name;
        std::ifstream file(pipelineCachePath_, std::ios::binary);
        uint64_t expected = 0;
        if (file.read(reinterpret_cast<char *>(&expected), sizeof expected)) {
            data.assign(std::istreambuf_iterator<char>(file), {});
            // Drivers trust what they are given: a damaged file must not reach them.
            if (checksum(data) != expected) {
                data.clear();
            }
        }
    }
    VkPipelineCacheCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    info.initialDataSize = data.size();
    info.pInitialData = data.data();
    if (vkCreatePipelineCache(device_, &info, nullptr, &pipelineCache_) == VK_SUCCESS) {
        storedPipelineBytes_ = data.size();
        return;
    }
    info.initialDataSize = 0;
    info.pInitialData = nullptr;
    (void)vkCreatePipelineCache(device_, &info, nullptr, &pipelineCache_);
}

void Device::storePipelineCache() {
    const std::lock_guard lock(pipelineStoreMutex_);
    size_t size = 0;
    if (pipelineCachePath_.empty() || pipelineCache_ == VK_NULL_HANDLE ||
        vkGetPipelineCacheData(device_, pipelineCache_, &size, nullptr) != VK_SUCCESS ||
        size <= storedPipelineBytes_) {
        return;
    }
    std::vector<uint8_t> data(size);
    // Pipelines that other threads add meanwhile make it incomplete, and what it gives is good all the same.
    const VkResult result = vkGetPipelineCacheData(device_, pipelineCache_, &size, data.data());
    if (result != VK_SUCCESS && result != VK_INCOMPLETE) {
        return;
    }
    data.resize(size);
    // Another application may be reading or writing the same file: each writes its own and puts it in place
    // at once. Losing one of them only means compiling again.
    // shortcut: the files of earlier drivers, of about 3 MB each, stay; remove old ones if that adds up.
    std::error_code error;
    std::filesystem::create_directories(pipelineCachePath_.parent_path(), error);
    auto temporary = pipelineCachePath_;
    temporary += '.' + std::to_string(std::random_device{}());
    std::ofstream file(temporary, std::ios::binary);
    const uint64_t sum = checksum(data);
    file.write(reinterpret_cast<const char *>(&sum), sizeof sum);
    file.write(reinterpret_cast<const char *>(data.data()), static_cast<std::streamsize>(data.size()));
    file.close();
    if (file) {
        std::filesystem::rename(temporary, pipelineCachePath_, error);
    }
    if (!file || error) {
        std::filesystem::remove(temporary, error);
        return;
    }
    storedPipelineBytes_ = size;
}

bool Device::createSamplers() {
    for (VkFilter minFilter : {VK_FILTER_NEAREST, VK_FILTER_LINEAR}) {
        for (VkFilter magFilter : {VK_FILTER_NEAREST, VK_FILTER_LINEAR}) {
            for (VkSamplerMipmapMode mipmapMode : {VK_SAMPLER_MIPMAP_MODE_NEAREST, VK_SAMPLER_MIPMAP_MODE_LINEAR}) {
                for (bool clampToZeroMip : {false, true}) {
                    VkSamplerCreateInfo info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
                    info.magFilter = magFilter;
                    info.minFilter = minFilter;
                    info.mipmapMode = mipmapMode;
                    info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
                    info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
                    info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
                    info.minLod = 0.0f;
                    info.maxLod = clampToZeroMip ? 0.25f : VK_LOD_CLAMP_NONE;
                    VkSampler created = VK_NULL_HANDLE;
                    if (vkCreateSampler(device_, &info, nullptr, &created) != VK_SUCCESS) {
                        LIGHTMORPH_REPORT_ERROR(kCategory, "vkCreateSampler failed");
                        return false;
                    }
                    samplers_.emplace(SamplerKey{minFilter, magFilter, mipmapMode, clampToZeroMip}, created);
                }
            }
        }
    }
    return true;
}

VkSampler Device::sampler(
    VkFilter minFilter,
    VkFilter magFilter,
    VkSamplerMipmapMode mipmapMode,
    bool clampToZeroMip
) const {
    const auto found = samplers_.find(SamplerKey{minFilter, magFilter, mipmapMode, clampToZeroMip});
    return found != samplers_.end() ? found->second : VK_NULL_HANDLE;
}

bool Device::supportsSurface(VkSurfaceKHR surface) const {
    if (physicalDevice_ == VK_NULL_HANDLE || surface == VK_NULL_HANDLE) {
        return false;
    }
    VkBool32 supported = VK_FALSE;
    if (vkGetPhysicalDeviceSurfaceSupportKHR(physicalDevice_, queueFamilyIndex_, surface, &supported) != VK_SUCCESS) {
        return false;
    }
    return supported == VK_TRUE;
}

VkCommandBuffer Device::beginCommands() {
    pollCompletedSubmissions();

    VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
    if (!freeCommandBuffers_.empty()) {
        commandBuffer = freeCommandBuffers_.back();
        freeCommandBuffers_.pop_back();
        if (vkResetCommandBuffer(commandBuffer, 0) != VK_SUCCESS) {
            vkFreeCommandBuffers(device_, commandPool_, 1, &commandBuffer);
            commandBuffer = VK_NULL_HANDLE;
        }
    }
    if (commandBuffer == VK_NULL_HANDLE) {
        VkCommandBufferAllocateInfo allocateInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocateInfo.commandPool = commandPool_;
        allocateInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocateInfo.commandBufferCount = 1;
        if (vkAllocateCommandBuffers(device_, &allocateInfo, &commandBuffer) != VK_SUCCESS) {
            LIGHTMORPH_REPORT_ERROR(kCategory, "vkAllocateCommandBuffers failed");
            return VK_NULL_HANDLE;
        }
    }

    VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vkBeginCommandBuffer(commandBuffer, &beginInfo) != VK_SUCCESS) {
        freeCommandBuffers_.push_back(commandBuffer);
        LIGHTMORPH_REPORT_ERROR(kCategory, "vkBeginCommandBuffer failed");
        return VK_NULL_HANDLE;
    }
    activeCommandBuffer_ = commandBuffer;
    return commandBuffer;
}

uint64_t Device::submitCommands(
    VkCommandBuffer commandBuffer,
    const SubmissionOptions &options,
    VkResult *outResult
) {
    if (commandBuffer == VK_NULL_HANDLE) {
        if (outResult) {
            *outResult = VK_ERROR_INITIALIZATION_FAILED;
        }
        return 0;
    }
    if (activeCommandBuffer_ == commandBuffer) {
        activeCommandBuffer_ = VK_NULL_HANDLE;
    }
    const VkResult endResult = vkEndCommandBuffer(commandBuffer);
    if (endResult != VK_SUCCESS) {
        freeCommandBuffers_.push_back(commandBuffer);
        if (!inFlight_.empty()) {
            for (StagedCleanup &item : activeCleanups_) {
                retiredInFlightBytes_ += item.bytes;
                inFlight_.back().retiredBytes += item.bytes;
                inFlight_.back().cleanups.push_back(std::move(item));
            }
            activeCleanups_.clear();
        } else {
            runCleanups(activeCleanups_);
        }
        if (outResult) {
            *outResult = endResult;
        }
        LIGHTMORPH_REPORT_ERROR(kCategory, "vkEndCommandBuffer failed: ", int(endResult));
        return 0;
    }

    VkFence fence = VK_NULL_HANDLE;
    if (!freeFences_.empty()) {
        fence = freeFences_.back();
        freeFences_.pop_back();
        vkResetFences(device_, 1, &fence);
    } else {
        VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (vkCreateFence(device_, &fenceInfo, nullptr, &fence) != VK_SUCCESS) {
            freeCommandBuffers_.push_back(commandBuffer);
            if (outResult) {
                *outResult = VK_ERROR_OUT_OF_HOST_MEMORY;
            }
            LIGHTMORPH_REPORT_ERROR(kCategory, "vkCreateFence failed");
            return 0;
        }
    }

    VkSubmitInfo submitInfo{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &commandBuffer;
    if (options.waitSemaphore != VK_NULL_HANDLE) {
        submitInfo.waitSemaphoreCount = 1;
        submitInfo.pWaitSemaphores = &options.waitSemaphore;
        submitInfo.pWaitDstStageMask = &options.waitStage;
    }
    if (options.signalSemaphore != VK_NULL_HANDLE) {
        submitInfo.signalSemaphoreCount = 1;
        submitInfo.pSignalSemaphores = &options.signalSemaphore;
    }
    VkTimelineSemaphoreSubmitInfo values{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
    if (options.waitValue > 0 || options.signalValue > 0) {
        values.waitSemaphoreValueCount = submitInfo.waitSemaphoreCount;
        values.pWaitSemaphoreValues = &options.waitValue;
        values.signalSemaphoreValueCount = submitInfo.signalSemaphoreCount;
        values.pSignalSemaphoreValues = &options.signalValue;
        submitInfo.pNext = &values;
    }

    const VkResult submitResult = noting(vkQueueSubmit(queue_, 1, &submitInfo, fence));
    if (outResult) {
        *outResult = submitResult;
    }
    if (submitResult != VK_SUCCESS) {
        freeFences_.push_back(fence);
        freeCommandBuffers_.push_back(commandBuffer);
        if (!inFlight_.empty()) {
            for (StagedCleanup &item : activeCleanups_) {
                retiredInFlightBytes_ += item.bytes;
                inFlight_.back().retiredBytes += item.bytes;
                inFlight_.back().cleanups.push_back(std::move(item));
            }
            activeCleanups_.clear();
        } else {
            runCleanups(activeCleanups_);
        }
        LIGHTMORPH_REPORT_ERROR(kCategory, "vkQueueSubmit failed: ", int(submitResult));
        return 0;
    }

    const uint64_t serial = ++nextSubmissionSerial_;
    const uint64_t submissionEpoch = submittingApart_ ? (frameEpoch_ + 1) : ++frameEpoch_;
    InFlightSubmission submission;
    submission.serial = serial;
    submission.epoch = submissionEpoch;
    submission.commandBuffer = commandBuffer;
    submission.fence = fence;
    for (StagedCleanup &item : activeCleanups_) {
        submission.retiredBytes += item.bytes;
        retiredInFlightBytes_ += item.bytes;
        submission.cleanups.push_back(std::move(item));
    }
    activeCleanups_.clear();
    inFlight_.push_back(std::move(submission));

    if (options.waitForCompletion) {
        vkWaitForFences(device_, 1, &fence, VK_TRUE, UINT64_MAX);
        pollCompletedSubmissions();
    }
    return serial;
}

void Device::discardCommands(VkCommandBuffer commandBuffer) {
    if (commandBuffer == VK_NULL_HANDLE) {
        return;
    }
    if (activeCommandBuffer_ == commandBuffer) {
        activeCommandBuffer_ = VK_NULL_HANDLE;
    }
    vkEndCommandBuffer(commandBuffer);
    freeCommandBuffers_.push_back(commandBuffer);
    if (!inFlight_.empty()) {
        for (StagedCleanup &item : activeCleanups_) {
            retiredInFlightBytes_ += item.bytes;
            inFlight_.back().retiredBytes += item.bytes;
            inFlight_.back().cleanups.push_back(std::move(item));
        }
        activeCleanups_.clear();
    } else {
        runCleanups(activeCleanups_);
    }
}

bool Device::submitApart(const std::function<void(VkCommandBuffer)> &record, const SubmissionOptions &options) {
    // Save active recording state so static uploads do not clobber an active frame buffer.
    VkCommandBuffer savedActive = activeCommandBuffer_;
    std::vector<StagedCleanup> savedCleanups = std::move(activeCleanups_);
    const bool previousSubmittingApart = submittingApart_;
    activeCommandBuffer_ = VK_NULL_HANDLE;
    activeCleanups_.clear();
    submittingApart_ = true;

    VkCommandBuffer cmd = beginCommands();
    if (cmd == VK_NULL_HANDLE) {
        submittingApart_ = previousSubmittingApart;
        activeCommandBuffer_ = savedActive;
        activeCleanups_ = std::move(savedCleanups);
        return false;
    }
    record(cmd);
    VkResult result = VK_SUCCESS;
    const uint64_t serial = submitCommands(cmd, options, &result);

    submittingApart_ = previousSubmittingApart;
    activeCommandBuffer_ = savedActive;
    for (StagedCleanup &item : savedCleanups) {
        activeCleanups_.push_back(std::move(item));
    }
    return serial != 0 && result == VK_SUCCESS;
}

void Device::retire(std::function<void()> cleanup, uint64_t bytes) {
    if (!cleanup) {
        return;
    }
    if (device_ == VK_NULL_HANDLE) {
        cleanup();
        return;
    }
    if (activeCommandBuffer_ != VK_NULL_HANDLE) {
        activeCleanups_.push_back({std::move(cleanup), bytes});
        return;
    }
    pollCompletedSubmissions();
    if (!inFlight_.empty()) {
        inFlight_.back().retiredBytes += bytes;
        retiredInFlightBytes_ += bytes;
        inFlight_.back().cleanups.push_back({std::move(cleanup), bytes});
        return;
    }
    cleanup();
}

void Device::retireAtEpoch(std::function<void()> cleanup, uint64_t epoch, uint64_t bytes) {
    if (!cleanup) {
        return;
    }
    if (device_ == VK_NULL_HANDLE) {
        cleanup();
        return;
    }
    if (activeCommandBuffer_ == VK_NULL_HANDLE) {
        pollCompletedSubmissions();
    }
    if (epoch <= completedEpoch()) {
        cleanup();
        return;
    }
    // The frame being recorded uses it, and what `submitApart` sent of the same epoch ends before.
    if (activeCommandBuffer_ != VK_NULL_HANDLE && epoch > frameEpoch_) {
        retire(std::move(cleanup), bytes);
        return;
    }
    // Attach to the last in-flight submission belonging to `epoch` (in case a `submitApart`
    // and the outer frame share the same epoch), or the first submission after `epoch`.
    for (auto it = inFlight_.rbegin(); it != inFlight_.rend(); ++it) {
        if (it->epoch == epoch) {
            it->retiredBytes += bytes;
            retiredInFlightBytes_ += bytes;
            it->cleanups.push_back({std::move(cleanup), bytes});
            return;
        }
    }
    for (InFlightSubmission &submission : inFlight_) {
        if (submission.epoch > epoch) {
            submission.retiredBytes += bytes;
            retiredInFlightBytes_ += bytes;
            submission.cleanups.push_back({std::move(cleanup), bytes});
            return;
        }
    }
    retire(std::move(cleanup), bytes);
}

int Device::completionFence() {
    int file = -1;
    #if defined(__ANDROID__)
    VkExportFenceCreateInfo exported{VK_STRUCTURE_TYPE_EXPORT_FENCE_CREATE_INFO};
    exported.handleTypes = VK_EXTERNAL_FENCE_HANDLE_TYPE_SYNC_FD_BIT;
    VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, &exported};
    VkFence fence = VK_NULL_HANDLE;
    if (!getFenceFd_ || vkCreateFence(device_, &fenceInfo, nullptr, &fence) != VK_SUCCESS) {
        return -1;
    }
    if (noting(vkQueueSubmit(queue_, 0, nullptr, fence)) == VK_SUCCESS) {
        VkFenceGetFdInfoKHR info{VK_STRUCTURE_TYPE_FENCE_GET_FD_INFO_KHR};
        info.fence = fence;
        info.handleType = VK_EXTERNAL_FENCE_HANDLE_TYPE_SYNC_FD_BIT;
        // It takes the signal out of the fence, which nothing uses from here on.
        if (noting(getFenceFd_(device_, &info, &file)) != VK_SUCCESS) {
            file = -1;
            vkWaitForFences(device_, 1, &fence, VK_TRUE, UINT64_MAX);
        }
    }
    retire([device = device_, fence] { vkDestroyFence(device, fence, nullptr); });
    #endif
    return file;
}

void Device::pollCompletedSubmissions() {
    if (pollingSubmissions_ || inFlight_.empty()) {
        return;
    }
    struct PollingGuard {
        bool &flag;
        ~PollingGuard() {
            flag = false;
        }
    };
    pollingSubmissions_ = true;
    PollingGuard guard{pollingSubmissions_};

    while (!inFlight_.empty()) {
        std::vector<InFlightSubmission> completed;
        size_t completedCount = 0;
        while (completedCount < inFlight_.size()) {
            InFlightSubmission &submission = inFlight_[completedCount];
            const VkResult status = noting(vkGetFenceStatus(device_, submission.fence));
            // What a lost device was given counts as completed: it uses nothing anymore.
            if (status != VK_SUCCESS && status != VK_ERROR_DEVICE_LOST) {
                break;
            }
            if (retiredInFlightBytes_ >= submission.retiredBytes) {
                retiredInFlightBytes_ -= submission.retiredBytes;
            } else {
                retiredInFlightBytes_ = 0;
            }
            freeCommandBuffers_.push_back(submission.commandBuffer);
            freeFences_.push_back(submission.fence);
            completed.push_back(std::move(submission));
            ++completedCount;
        }
        if (completedCount == 0) {
            break;
        }
        inFlight_.erase(inFlight_.begin(), inFlight_.begin() + static_cast<ptrdiff_t>(completedCount));
        for (InFlightSubmission &submission : completed) {
            runCleanups(submission.cleanups);
        }
    }
}

void Device::reportLoss() const {
    LIGHTMORPH_REPORT_ERROR(kCategory, "the device was lost; the host has to make a new one");
}

bool Device::waitUntilIdle() {
    if (device_ == VK_NULL_HANDLE) {
        return true;
    }
    // Only its own: a decoder of videos can be giving work to the others.
    const VkResult result = noting(vkQueueWaitIdle(queue_));
    while (!inFlight_.empty() || !activeCleanups_.empty()) {
        std::vector<InFlightSubmission> completed = std::move(inFlight_);
        inFlight_.clear();
        retiredInFlightBytes_ = 0;
        for (InFlightSubmission &submission : completed) {
            freeCommandBuffers_.push_back(submission.commandBuffer);
            freeFences_.push_back(submission.fence);
        }
        for (InFlightSubmission &submission : completed) {
            runCleanups(submission.cleanups);
        }
        runCleanups(activeCleanups_);
    }
    return result == VK_SUCCESS;
}

uint64_t Device::deviceLocalHeapBytes() const {
    uint64_t largest = 0;
    for (uint32_t index = 0; index < memoryProperties_.memoryHeapCount; ++index) {
        const VkMemoryHeap &candidate = memoryProperties_.memoryHeaps[index];
        if ((candidate.flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) && candidate.size > largest) {
            largest = candidate.size;
        }
    }
    return largest;
}

uint64_t Device::deviceMemoryBudgetBytes() {
    #if defined( VK_EXT_memory_budget )
    if (getMemoryProperties2_) {
        isShortOfMemory();
        if (lastHeapBudgetBytes_ > 0) {
            return lastHeapBudgetBytes_;
        }
    }
    #endif
    return deviceLocalHeapBytes();
}

bool Device::isShortOfMemory() {
    #if defined( VK_EXT_memory_budget )
    // The other processes change it too. Reading it takes less than a microsecond, and a tenth of a second is a few frames.
    const auto now = std::chrono::steady_clock::now();
    if (!getMemoryProperties2_ || now - budgetRead_ < std::chrono::milliseconds(100)) {
        return shortOfMemory_;
    }
    budgetRead_ = now;
    VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    VkPhysicalDeviceMemoryProperties2 memory{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, &budget};
    getMemoryProperties2_(physicalDevice_, &memory);
    // The images are in the largest heap of the GPU's own.
    std::optional<uint32_t> heap;
    for (uint32_t index = 0; index < memoryProperties_.memoryHeapCount; ++index) {
        const VkMemoryHeap &candidate = memoryProperties_.memoryHeaps[index];
        if ((candidate.flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) &&
            (!heap || candidate.size > memoryProperties_.memoryHeaps[*heap].size)) {
            heap = index;
        }
    }
    if (heap) {
        lastHeapBudgetBytes_ = budget.heapBudget[*heap];
    }
    // It starts at nine tenths and ends at eight, so that what is given back does not come back at once.
    shortOfMemory_ = heap && budget.heapUsage[*heap] / (shortOfMemory_ ? 8 : 9) >= budget.heapBudget[*heap] / 10;
    #endif
    return shortOfMemory_;
}

void Device::releaseUnusedMemory() {
    // What the frame being recorded has let go is still used by its commands, and stays.
    const VkCommandBuffer savedActive = activeCommandBuffer_;
    activeCommandBuffer_ = VK_NULL_HANDLE;
    std::vector<StagedCleanup> savedCleanups = std::exchange(activeCleanups_, {});
    waitUntilIdle();
    for (const auto &[holder, release] : memoryHolders_) {
        release();
    }
    imageMemory_.trimEmptySlabs();
    activeCommandBuffer_ = savedActive;
    activeCleanups_ = std::move(savedCleanups);
}

void Device::addMemoryHolder(const void *holder, std::function<void()> release) {
    memoryHolders_.emplace_back(holder, std::move(release));
}

void Device::removeMemoryHolder(const void *holder) {
    std::erase_if(memoryHolders_, [&](const auto &entry) { return entry.first == holder; });
}

void Device::runCleanups(std::vector<StagedCleanup> &cleanups) {
    std::vector<StagedCleanup> local = std::move(cleanups);
    cleanups.clear();
    for (StagedCleanup &entry : local) {
        if (entry.action) {
            auto action = std::move(entry.action);
            action();
        }
    }
}

VkQueryPool Device::acquireTimestampQueryPool(uint32_t queryCount) {
    if (device_ == VK_NULL_HANDLE || queryCount == 0 || !capabilities_.supportsTimestamps) {
        return VK_NULL_HANDLE;
    }
    for (size_t index = 0; index < freeTimestampPools_.size(); ++index) {
        if (freeTimestampPools_[index].first == queryCount) {
            VkQueryPool pool = freeTimestampPools_[index].second;
            freeTimestampPools_.erase(freeTimestampPools_.begin() + static_cast<ptrdiff_t>(index));
            return pool;
        }
    }
    VkQueryPoolCreateInfo info{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    info.queryCount = queryCount;
    VkQueryPool created = VK_NULL_HANDLE;
    if (vkCreateQueryPool(device_, &info, nullptr, &created) != VK_SUCCESS) {
        return VK_NULL_HANDLE;
    }
    return created;
}

void Device::recycleTimestampQueryPool(VkQueryPool pool, uint32_t queryCount) {
    if (pool == VK_NULL_HANDLE) {
        return;
    }
    if (device_ == VK_NULL_HANDLE) {
        return;
    }
    freeTimestampPools_.emplace_back(queryCount, pool);
}

} // namespace lightmorph::vulkan
