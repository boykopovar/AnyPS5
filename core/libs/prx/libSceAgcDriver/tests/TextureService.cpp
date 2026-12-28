#include "AllocationCounter.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BindlessResolvers.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BindlessTable.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Sampler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DccMetadata.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureFormat.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureService.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libSceAgcDriver/Execution/include/PushChannel.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "Optimization/ResourceMaterializer.hpp"
#include "RdnaDecoder/RdnaDescriptorFormat.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "BindlessImageAbi.hpp"
#include "BindlessLookup_spv.h"
#include "SoftwareLookupDevice.hpp"
#include "execution/FixtureDeviceSelection.hpp"
#include <SDL_loadso.h>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <algorithm>
#include <array>
#include <bit>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::BindlessMemory;
using AgcDriver::Graphics::BindlessPrepared;
using AgcDriver::Graphics::BindlessProducerQuery;
using AgcDriver::Graphics::BindlessResolution;
using AgcDriver::Graphics::BindlessResolver;
using AgcDriver::Graphics::BindlessTable;
using AgcDriver::Graphics::BindlessTableRegistration;
using AgcDriver::Graphics::BindlessUse;
using AgcDriver::Graphics::Buffer;
using AgcDriver::Graphics::Check;
using AgcDriver::Graphics::Context;
using AgcDriver::Graphics::DescriptorHeap;
using AgcDriver::Graphics::DeviceImageKeys;
using AgcDriver::Graphics::DeviceImageValue;
using AgcDriver::Graphics::Recorder;
using AgcDriver::Graphics::Require;
using AgcDriver::Graphics::TextureService;
namespace Abi = ShaderRecompiler::BindlessImageAbi;
namespace Table = ShaderRecompiler::DeviceImageTableAbi;

constexpr int Skipped = 77;
constexpr std::uint32_t Side = 64u;
constexpr std::uint32_t DistinctImages = 256u;
constexpr std::uint32_t Remapped = 128u;
constexpr std::uint64_t InterfaceId = 0x0123456789abcdefull;
constexpr std::uint32_t RefusedMode = 0x1ffu;
constexpr std::uint32_t PermanentMode = 0x1feu;
constexpr VkBufferUsageFlags AddressUsage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;

struct Push {
    std::uint64_t header;
    std::uint64_t descriptors;
    std::uint64_t indices;
    std::uint64_t results;
    std::uint64_t slots;
    std::uint32_t interfaceLow;
    std::uint32_t interfaceHigh;
    std::uint32_t mode;
    std::uint32_t iterations;
    std::uint32_t listMask;
    std::uint32_t pc;
    std::uint32_t samplerClass;
    std::array<std::uint32_t, 4> samplerWords;
};

class Device {
public:
    explicit Device(PFN_vkGetInstanceProcAddr software = nullptr) : instanceProc(software) {
        if (software != nullptr) {
            open();
            return;
        }
#ifdef _WIN32
        library = SDL_LoadObject("vulkan-1.dll");
#elif defined(__APPLE__)
        library = SDL_LoadObject("libvulkan.1.dylib");
#else
        library = SDL_LoadObject("libvulkan.so.1");
#endif
        if (library == nullptr) throw AgcDriver::VulkanUnavailable("cannot load Vulkan");
        instanceProc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_LoadFunction(library, "vkGetInstanceProcAddr"));
        open();
    }

    ~Device() { release(); }
    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;
    const Context& GetContext() const { return context; }
    bool Timeline() const { return timeline; }

private:
    void open() {
        try {
            Require(instanceProc != nullptr, "missing Vulkan instance resolver");
            VkApplicationInfo application{VK_STRUCTURE_TYPE_APPLICATION_INFO};
            application.apiVersion = VK_API_VERSION_1_2;
            VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
            info.pApplicationInfo = &application;
#ifdef __APPLE__
            const char* portability = VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME;
            info.flags = VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
            info.enabledExtensionCount = 1;
            info.ppEnabledExtensionNames = &portability;
#endif
            const auto instanceResult = function<PFN_vkCreateInstance>("vkCreateInstance")(&info, nullptr, &instance);
#ifdef __APPLE__
            const bool unavailable = instanceResult == VK_ERROR_INCOMPATIBLE_DRIVER || instanceResult == VK_ERROR_EXTENSION_NOT_PRESENT;
#else
            const bool unavailable = instanceResult == VK_ERROR_INCOMPATIBLE_DRIVER;
#endif
            if (unavailable) throw AgcDriver::VulkanUnavailable("vkCreateInstance: Vulkan result " + std::to_string(instanceResult));
            Check(instanceResult, "vkCreateInstance");
            std::uint32_t count = 0;
            const auto enumerate = function<PFN_vkEnumeratePhysicalDevices>("vkEnumeratePhysicalDevices");
            Check(enumerate(instance, &count, nullptr), "vkEnumeratePhysicalDevices");
            if (count == 0) throw AgcDriver::VulkanUnavailable("no Vulkan device");
            std::vector<VkPhysicalDevice> devices(count);
            Check(enumerate(instance, &count, devices.data()), "vkEnumeratePhysicalDevices");
            const auto physicalProperties = function<PFN_vkGetPhysicalDeviceProperties>("vkGetPhysicalDeviceProperties");
            const auto physicalProperties2 = function<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2");
            const auto physicalFeatures2 = function<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2");
            const auto extensions = function<PFN_vkEnumerateDeviceExtensionProperties>("vkEnumerateDeviceExtensionProperties");
            const auto queues = function<PFN_vkGetPhysicalDeviceQueueFamilyProperties>("vkGetPhysicalDeviceQueueFamilyProperties");
            const auto selection = RequestedFixtureDeviceRequest();
            int selectedRank = -1;
            std::uint32_t selectedDeviceIndex = 0;
            std::vector<VkExtensionProperties> available;
            VkPhysicalDeviceRobustness2FeaturesEXT supportedRobustness{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT};
            VkPhysicalDeviceVulkan12Features supported12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
            VkPhysicalDeviceFeatures2 supported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
            std::uint32_t family = 0;
            for (std::size_t deviceIndex = 0; deviceIndex < devices.size(); ++deviceIndex) {
                const auto physical = devices[deviceIndex];
                VkPhysicalDeviceProperties candidate{};
                physicalProperties(physical, &candidate);
                if (candidate.apiVersion < VK_API_VERSION_1_2) continue;
                if (!FixtureDeviceMatchesRequest(candidate, deviceIndex, selection)) continue;
                const int rank = FixtureDeviceRank(candidate.deviceType, selection);
                if (rank <= selectedRank) continue;
                std::uint32_t extCount = 0;
                if (extensions(physical, nullptr, &extCount, nullptr) != VK_SUCCESS) continue;
                std::vector<VkExtensionProperties> candidateExtensions(extCount);
                if (extensions(physical, nullptr, &extCount, candidateExtensions.data()) != VK_SUCCESS) continue;
                const auto candidateHas = [&](const char* name) { return std::any_of(candidateExtensions.begin(), candidateExtensions.end(), [&](const VkExtensionProperties& item) { return std::strcmp(item.extensionName, name) == 0; }); };
                if (!candidateHas(VK_EXT_ROBUSTNESS_2_EXTENSION_NAME)) continue;
                if (!candidateHas(VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME)) continue;
                VkPhysicalDeviceRobustness2FeaturesEXT robustness{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT};
                VkPhysicalDeviceVulkan12Features features12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &robustness};
                VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &features12};
                physicalFeatures2(physical, &features);
                const AgcDriver::Graphics::BindlessFeatureSupport support{features12.bufferDeviceAddress == VK_TRUE, robustness.nullDescriptor == VK_TRUE, features12.runtimeDescriptorArray == VK_TRUE, features12.descriptorBindingPartiallyBound == VK_TRUE, features12.shaderSampledImageArrayNonUniformIndexing == VK_TRUE, features12.shaderStorageImageArrayNonUniformIndexing == VK_TRUE, features12.descriptorBindingSampledImageUpdateAfterBind == VK_TRUE, features12.descriptorBindingStorageImageUpdateAfterBind == VK_TRUE, features12.descriptorBindingUpdateUnusedWhilePending == VK_TRUE, features.features.shaderSampledImageArrayDynamicIndexing == VK_TRUE, candidate.limits.maxBoundDescriptorSets};
                if (AgcDriver::Graphics::BindlessUnsupported(support).has_value() || features.features.shaderInt64 != VK_TRUE) continue;
                VkPhysicalDeviceSubgroupProperties subgroup{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES};
                VkPhysicalDeviceDescriptorIndexingPropertiesEXT indexingLimits{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_PROPERTIES_EXT, &subgroup};
                VkPhysicalDeviceProperties2 props2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &indexingLimits};
                physicalProperties2(physical, &props2);
                if ((subgroup.supportedOperations & VK_SUBGROUP_FEATURE_BALLOT_BIT) == 0u) continue;
                Context probeContext{};
                probeContext.limits = candidate.limits;
                probeContext.descriptorIndexingLimits = indexingLimits;
                probeContext.imageTableCapacity = AgcDriver::Graphics::ImageTableCapacity(probeContext);
                probeContext.samplerTableCapacity = AgcDriver::Graphics::SamplerTableCapacity(probeContext);
                if (DescriptorHeap::Unfit(DescriptorHeap::DeviceCapacities(probeContext)).has_value()) continue;
                std::uint32_t queueCount = 0;
                queues(physical, &queueCount, nullptr);
                std::vector<VkQueueFamilyProperties> families(queueCount);
                queues(physical, &queueCount, families.data());
                std::uint32_t candidateFamily = 0;
                while (candidateFamily < queueCount && (families[candidateFamily].queueFlags & VK_QUEUE_COMPUTE_BIT) == 0) ++candidateFamily;
                if (candidateFamily >= queueCount) continue;
                context.physical = physical;
                properties = candidate;
                available = std::move(candidateExtensions);
                supportedRobustness = robustness;
                supported12 = features12;
                supported = features;
                family = candidateFamily;
                selectedDeviceIndex = static_cast<std::uint32_t>(deviceIndex);
                selectedRank = rank;
            }
            if (context.physical == VK_NULL_HANDLE) throw AgcDriver::VulkanUnavailable("no Vulkan 1.2 device supports the bindless heap requirements and subgroup ballot");
            const auto hasExtension = [&](const char* name) { return std::any_of(available.begin(), available.end(), [&](const VkExtensionProperties& item) { return std::strcmp(item.extensionName, name) == 0; }); };
            VkPhysicalDeviceRobustness2FeaturesEXT enabledRobustness{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT};
            enabledRobustness.nullDescriptor = VK_TRUE;
            VkPhysicalDeviceVulkan12Features enabled12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &enabledRobustness};
            enabled12.bufferDeviceAddress = VK_TRUE;
            enabled12.runtimeDescriptorArray = VK_TRUE;
            enabled12.descriptorBindingPartiallyBound = VK_TRUE;
            enabled12.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
            enabled12.shaderStorageImageArrayNonUniformIndexing = VK_TRUE;
            enabled12.descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
            enabled12.descriptorBindingStorageImageUpdateAfterBind = VK_TRUE;
            enabled12.descriptorBindingUpdateUnusedWhilePending = VK_TRUE;
            enabled12.timelineSemaphore = supported12.timelineSemaphore == VK_TRUE && hasExtension(VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME);
            enabled12.storageBuffer8BitAccess = supported12.storageBuffer8BitAccess;
            enabled12.uniformAndStorageBuffer8BitAccess = supported12.uniformAndStorageBuffer8BitAccess;
            enabled12.shaderInt8 = supported12.shaderInt8;
            VkPhysicalDeviceFeatures enabled{};
            enabled.shaderInt64 = VK_TRUE;
            enabled.shaderInt16 = supported.features.shaderInt16;
            enabled.textureCompressionBC = supported.features.textureCompressionBC;
            context.textureCompressionBC = supported.features.textureCompressionBC == VK_TRUE;
            enabled.shaderSampledImageArrayDynamicIndexing = VK_TRUE;
            const float priority = 1;
            VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
            queue.queueFamilyIndex = family;
            queue.queueCount = 1;
            queue.pQueuePriorities = &priority;
            std::vector<const char*> extensionNames{VK_EXT_ROBUSTNESS_2_EXTENSION_NAME};
            extensionNames.push_back(VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME);
            if (enabled12.timelineSemaphore == VK_TRUE) extensionNames.push_back(VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME);
            const bool hostImports = std::getenv("APS5_NO_HOST_IMPORT") == nullptr && hasExtension(VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME);
            if (hostImports) {
                extensionNames.push_back(VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME);
                VkPhysicalDeviceExternalMemoryHostPropertiesEXT hostProperties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_MEMORY_HOST_PROPERTIES_EXT};
                VkPhysicalDeviceProperties2 hostQuery{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &hostProperties};
                function<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2")(context.physical, &hostQuery);
                context.hostImportAlignment = hostProperties.minImportedHostPointerAlignment;
            }
            context.hostPointerImport = hostImports;
            VkDeviceCreateInfo device{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &enabled12};
            device.queueCreateInfoCount = 1;
            device.pQueueCreateInfos = &queue;
            device.enabledExtensionCount = static_cast<std::uint32_t>(extensionNames.size());
            device.ppEnabledExtensionNames = extensionNames.data();
            device.pEnabledFeatures = &enabled;
            Check(function<PFN_vkCreateDevice>("vkCreateDevice")(context.physical, &device, nullptr, &context.device), "vkCreateDevice");
            context.deviceProc = function<PFN_vkGetDeviceProcAddr>("vkGetDeviceProcAddr");
            function<PFN_vkGetPhysicalDeviceMemoryProperties>("vkGetPhysicalDeviceMemoryProperties")(context.physical, &context.memory);
            context.limits = properties.limits;
            context.bufferDeviceAddress = true;
            context.nullDescriptors = true;
            context.descriptorIndexing = true;
            context.runtimeDescriptorArray = true;
            context.partiallyBound = true;
            context.descriptorIndexingLimits = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_PROPERTIES};
            VkPhysicalDeviceSubgroupProperties subgroup{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES};
            context.descriptorIndexingLimits.pNext = &subgroup;
            VkPhysicalDeviceProperties2 queried{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &context.descriptorIndexingLimits};
            function<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2")(context.physical, &queried);
            context.descriptorIndexingLimits.pNext = nullptr;
            subgroup.pNext = nullptr;
            context.subgroup = subgroup;
            context.formatProperties = function<PFN_vkGetPhysicalDeviceFormatProperties>("vkGetPhysicalDeviceFormatProperties");
            context.imageFormatProperties = function<PFN_vkGetPhysicalDeviceImageFormatProperties>("vkGetPhysicalDeviceImageFormatProperties");
            context.Function<PFN_vkGetDeviceQueue>("vkGetDeviceQueue")(context.device, family, 0, &context.queue);
            context.queueFamily = family;
            VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
            pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
            pool.queueFamilyIndex = family;
            Check(context.Function<PFN_vkCreateCommandPool>("vkCreateCommandPool")(context.device, &pool, nullptr, &context.pool), "vkCreateCommandPool");
            timeline = enabled12.timelineSemaphore == VK_TRUE;
            std::cout << "Vulkan device [" << selectedDeviceIndex << "]: " << properties.deviceName << (hostImports ? " (host memory imports)" : " (no host memory imports)") << '\n';
        } catch (...) {
            release();
            throw;
        }
    }

    template<typename TFunction>
    TFunction function(const char* name) const {
        const auto result = reinterpret_cast<TFunction>(instanceProc(instance, name));
        Require(result != nullptr, name);
        return result;
    }

    void release() noexcept {
        if (context.pool != VK_NULL_HANDLE) context.Function<PFN_vkDestroyCommandPool>("vkDestroyCommandPool")(context.device, context.pool, nullptr);
        context.bufferPool.reset();
        if (context.device != VK_NULL_HANDLE) function<PFN_vkDestroyDevice>("vkDestroyDevice")(context.device, nullptr);
        if (instance != VK_NULL_HANDLE) function<PFN_vkDestroyInstance>("vkDestroyInstance")(instance, nullptr);
        if (library != nullptr) SDL_UnloadObject(library);
    }

    void* library = nullptr;
    PFN_vkGetInstanceProcAddr instanceProc = nullptr;
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties properties{};
    Context context{};
    bool timeline = false;
};

class Images {
public:
    Images(const Context& context, std::uint32_t count) : context(context) {
        try {
            for (std::uint32_t index = 0; index < count; ++index) create();
            upload();
        } catch (...) {
            release();
            throw;
        }
    }
    ~Images() { release(); }
    Images(const Images&) = delete;
    Images& operator=(const Images&) = delete;
    VkImageView View(std::uint32_t index) const { return views.at(index); }
    static std::uint32_t Texel(std::uint32_t image, std::uint32_t x, std::uint32_t y) { return image * 0x10000u + y * Side + x + 1u; }

private:
    void create() {
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = VK_FORMAT_R32_UINT;
        info.extent = {Side, Side, 1};
        info.mipLevels = 1;
        info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        VkImage image = VK_NULL_HANDLE;
        Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &info, nullptr, &image), "vkCreateImage");
        images.push_back(image);
        VkMemoryRequirements requirements{};
        context.Function<PFN_vkGetImageMemoryRequirements>("vkGetImageMemoryRequirements")(context.device, image, &requirements);
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize = requirements.size;
        allocation.memoryTypeIndex = context.MemoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        VkDeviceMemory memory = VK_NULL_HANDLE;
        Check(context.Function<PFN_vkAllocateMemory>("vkAllocateMemory")(context.device, &allocation, nullptr, &memory), "vkAllocateMemory");
        memories.push_back(memory);
        Check(context.Function<PFN_vkBindImageMemory>("vkBindImageMemory")(context.device, image, memory, 0), "vkBindImageMemory");
        VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        viewInfo.image = image;
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = VK_FORMAT_R32_UINT;
        viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkImageView view = VK_NULL_HANDLE;
        Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &viewInfo, nullptr, &view), "vkCreateImageView");
        views.push_back(view);
    }

    void upload() {
        const std::size_t imageBytes = static_cast<std::size_t>(Side) * Side * sizeof(std::uint32_t);
        Buffer staging(context, imageBytes * images.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        auto* texels = reinterpret_cast<std::uint32_t*>(staging.Bytes().data());
        for (std::uint32_t image = 0; image < images.size(); ++image) {
            for (std::uint32_t y = 0; y < Side; ++y) {
                for (std::uint32_t x = 0; x < Side; ++x) texels[(static_cast<std::size_t>(image) * Side + y) * Side + x] = Texel(image, x, y);
            }
        }
        VkCommandBufferAllocateInfo allocation{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocation.commandPool = context.pool;
        allocation.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocation.commandBufferCount = 1;
        VkCommandBuffer commands = VK_NULL_HANDLE;
        Check(context.Function<PFN_vkAllocateCommandBuffers>("vkAllocateCommandBuffers")(context.device, &allocation, &commands), "vkAllocateCommandBuffers");
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        Check(context.Function<PFN_vkBeginCommandBuffer>("vkBeginCommandBuffer")(commands, &begin), "vkBeginCommandBuffer");
        const auto barrier = context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier");
        for (std::uint32_t image = 0; image < images.size(); ++image) {
            VkImageMemoryBarrier toTransfer{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            toTransfer.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            toTransfer.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            toTransfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            toTransfer.srcQueueFamilyIndex = toTransfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toTransfer.image = images[image];
            toTransfer.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            barrier(commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toTransfer);
            VkBufferImageCopy region{};
            region.bufferOffset = imageBytes * image;
            region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.imageExtent = {Side, Side, 1};
            context.Function<PFN_vkCmdCopyBufferToImage>("vkCmdCopyBufferToImage")(commands, staging.Handle(), images[image], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
            auto toRead = toTransfer;
            toRead.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            toRead.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            toRead.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            toRead.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            barrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toRead);
        }
        Check(context.Function<PFN_vkEndCommandBuffer>("vkEndCommandBuffer")(commands), "vkEndCommandBuffer");
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &commands;
        Check(context.Function<PFN_vkQueueSubmit>("vkQueueSubmit")(context.queue, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit images");
        Check(context.Function<PFN_vkQueueWaitIdle>("vkQueueWaitIdle")(context.queue), "vkQueueWaitIdle images");
        context.Function<PFN_vkFreeCommandBuffers>("vkFreeCommandBuffers")(context.device, context.pool, 1, &commands);
    }

    void release() noexcept {
        for (const auto view : views) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, view, nullptr);
        for (const auto image : images) context.Function<PFN_vkDestroyImage>("vkDestroyImage")(context.device, image, nullptr);
        for (const auto memory : memories) context.Function<PFN_vkFreeMemory>("vkFreeMemory")(context.device, memory, nullptr);
        views.clear();
        images.clear();
        memories.clear();
    }

    Context context;
    std::vector<VkImage> images;
    std::vector<VkDeviceMemory> memories;
    std::vector<VkImageView> views;
};

class LookupPipeline {
public:
    LookupPipeline(const Context& context, DescriptorHeap& heap, VkImageView direct) : context(context) {
        try {
            const VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
            VkDescriptorSetLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
            layoutInfo.bindingCount = 1;
            layoutInfo.pBindings = &binding;
            Check(context.Function<PFN_vkCreateDescriptorSetLayout>("vkCreateDescriptorSetLayout")(context.device, &layoutInfo, nullptr, &directLayout), "vkCreateDescriptorSetLayout direct");
            const VkDescriptorSetLayoutCreateInfo emptyInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
            Check(context.Function<PFN_vkCreateDescriptorSetLayout>("vkCreateDescriptorSetLayout")(context.device, &emptyInfo, nullptr, &emptyLayout), "vkCreateDescriptorSetLayout empty");
            std::array<VkDescriptorSetLayout, ShaderRecompiler::BindlessImageAbi::HeapDescriptorSet + 1u> layouts{};
            layouts.fill(emptyLayout);
            layouts.front() = directLayout;
            layouts.back() = heap.Layout(VK_SHADER_STAGE_COMPUTE_BIT);
            const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Push)};
            VkPipelineLayoutCreateInfo pipelineLayoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
            pipelineLayoutInfo.setLayoutCount = static_cast<std::uint32_t>(layouts.size());
            pipelineLayoutInfo.pSetLayouts = layouts.data();
            pipelineLayoutInfo.pushConstantRangeCount = 1;
            pipelineLayoutInfo.pPushConstantRanges = &range;
            Check(context.Function<PFN_vkCreatePipelineLayout>("vkCreatePipelineLayout")(context.device, &pipelineLayoutInfo, nullptr, &pipelineLayout), "vkCreatePipelineLayout");
            VkShaderModuleCreateInfo moduleInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            moduleInfo.codeSize = sizeof(BINDLESS_LOOKUP_SPV);
            moduleInfo.pCode = BINDLESS_LOOKUP_SPV;
            Check(context.Function<PFN_vkCreateShaderModule>("vkCreateShaderModule")(context.device, &moduleInfo, nullptr, &module), "vkCreateShaderModule");
            VkComputePipelineCreateInfo pipelineInfo{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
            pipelineInfo.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main", nullptr};
            pipelineInfo.layout = pipelineLayout;
            Check(context.Function<PFN_vkCreateComputePipelines>("vkCreateComputePipelines")(context.device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &pipeline), "vkCreateComputePipelines");
            const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1};
            VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
            poolInfo.maxSets = 1;
            poolInfo.poolSizeCount = 1;
            poolInfo.pPoolSizes = &size;
            Check(context.Function<PFN_vkCreateDescriptorPool>("vkCreateDescriptorPool")(context.device, &poolInfo, nullptr, &pool), "vkCreateDescriptorPool direct");
            VkDescriptorSetAllocateInfo allocation{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            allocation.descriptorPool = pool;
            allocation.descriptorSetCount = 1;
            allocation.pSetLayouts = &directLayout;
            Check(context.Function<PFN_vkAllocateDescriptorSets>("vkAllocateDescriptorSets")(context.device, &allocation, &directSet), "vkAllocateDescriptorSets direct");
            const VkDescriptorImageInfo image{VK_NULL_HANDLE, direct, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write.dstSet = directSet;
            write.descriptorCount = 1;
            write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            write.pImageInfo = &image;
            context.Function<PFN_vkUpdateDescriptorSets>("vkUpdateDescriptorSets")(context.device, 1, &write, 0, nullptr);
        } catch (...) {
            release();
            throw;
        }
    }
    ~LookupPipeline() { release(); }
    LookupPipeline(const LookupPipeline&) = delete;
    LookupPipeline& operator=(const LookupPipeline&) = delete;

    void Record(VkCommandBuffer commands, DescriptorHeap& heap, const Push& push, std::uint32_t groups) const {
        context.BindComputePipeline(commands, pipeline);
        context.Function<PFN_vkCmdBindDescriptorSets>("vkCmdBindDescriptorSets")(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout, 0, 1, &directSet, 0, nullptr);
        heap.Bind(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT);
        context.Function<PFN_vkCmdPushConstants>("vkCmdPushConstants")(commands, pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
        context.Function<PFN_vkCmdDispatch>("vkCmdDispatch")(commands, groups, 1, 1);
    }

private:
    void release() noexcept {
        if (pool != VK_NULL_HANDLE) context.Function<PFN_vkDestroyDescriptorPool>("vkDestroyDescriptorPool")(context.device, pool, nullptr);
        if (pipeline != VK_NULL_HANDLE) context.Function<PFN_vkDestroyPipeline>("vkDestroyPipeline")(context.device, pipeline, nullptr);
        if (module != VK_NULL_HANDLE) context.Function<PFN_vkDestroyShaderModule>("vkDestroyShaderModule")(context.device, module, nullptr);
        if (pipelineLayout != VK_NULL_HANDLE) context.Function<PFN_vkDestroyPipelineLayout>("vkDestroyPipelineLayout")(context.device, pipelineLayout, nullptr);
        if (emptyLayout != VK_NULL_HANDLE) context.Function<PFN_vkDestroyDescriptorSetLayout>("vkDestroyDescriptorSetLayout")(context.device, emptyLayout, nullptr);
        if (directLayout != VK_NULL_HANDLE) context.Function<PFN_vkDestroyDescriptorSetLayout>("vkDestroyDescriptorSetLayout")(context.device, directLayout, nullptr);
        pool = VK_NULL_HANDLE;
        pipeline = VK_NULL_HANDLE;
        module = VK_NULL_HANDLE;
        pipelineLayout = VK_NULL_HANDLE;
        emptyLayout = VK_NULL_HANDLE;
        directLayout = VK_NULL_HANDLE;
    }

    Context context;
    VkDescriptorSetLayout directLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout emptyLayout = VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
    VkShaderModule module = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDescriptorSet directSet = VK_NULL_HANDLE;
};

class HostMemory final : public BindlessMemory {
public:
    bool Read(std::uint64_t address, std::span<std::uint32_t> words) override {
        std::unique_lock lock(mutex);
        if (std::exchange(stallNext, false)) {
            stalled = true;
            readState.notify_all();
            readState.wait(lock, [&] { return !stalled; });
        }
        if (failReads != 0u) {
            --failReads;
            throw std::runtime_error("injected texture table read failure");
        }
        reads += words.size();
        if (!mappedLocked(address, words.size() * 4u)) return false;
        std::memcpy(words.data(), reinterpret_cast<const void*>(address), words.size() * 4u);
        return true;
    }
    std::uint64_t Collect(std::uint64_t address, std::size_t bytes) override {
        const bool covers = watchedSurface != 0u && address <= watchedSurface && watchedSurface - address < bytes;
        const bool merged = bytes > TextureService::PageBytes;
        if (covers && onCollect && merged != hookOnRetry) std::exchange(onCollect, nullptr)();
        if (covers && (uncollectable || (merged && hookOnRetry))) return 0u;
        std::lock_guard lock(mutex);
        if (delayedSurface != 0u && address <= delayedSurface && delayedSurface - address < bytes) {
            if (bytes > TextureService::PageBytes) {
                rejectedServedCollection = true;
                return 0u;
            }
            stamps[delayedSurface / TextureService::PageBytes] = ++generation;
            delayedSurface = 0u;
        }
        return generation;
    }
    std::uint64_t CollectNow(std::uint64_t address, std::size_t bytes) override {
        if (refuseCollect) return 0u;
        std::vector<std::uint64_t> found;
        {
            std::lock_guard lock(mutex);
            for (auto page = address / TextureService::PageBytes; page <= (address + bytes - 1u) / TextureService::PageBytes; ++page) {
                if (uncollected.erase(page) != 0u) found.push_back(page * TextureService::PageBytes);
            }
        }
        for (const auto page : found) {
            Touch(page, TextureService::PageBytes);
            AgcDriver::PushChannel::Notify(page, page + TextureService::PageBytes, AgcDriver::PushNotice::Cpu);
        }
        return Collect(address, bytes);
    }

    std::uint64_t watchedSurface = 0u;
    std::function<void()> onCollect;
    bool hookOnRetry = false;
    bool uncollectable = false;
    std::uint64_t delayedSurface = 0u;
    bool rejectedServedCollection = false;
    bool CollectForPresent(std::uint64_t address, std::size_t bytes) override {
        if (rejectedPresentSpan != 0u && bytes > rejectedPresentSpan) {
            ++rejectedPresentCollections;
            return false;
        }
        if (rejectedPresentSpan != 0u) ++retriedPresentCollections;
        if (failedPresentSurface != 0u && address <= failedPresentSurface && failedPresentSurface - address < bytes) return false;
        return Collect(address, bytes) != 0u;
    }
    std::uint64_t failedPresentSurface = 0u;
    std::size_t rejectedPresentSpan = 0u;
    std::size_t rejectedPresentCollections = 0u;
    std::size_t retriedPresentCollections = 0u;

    bool Unchanged(std::uint64_t address, std::size_t bytes, std::uint64_t since) override {
        std::lock_guard lock(mutex);
        if (since == 0) return false;
        for (auto page = address / TextureService::PageBytes; page <= (address + bytes - 1u) / TextureService::PageBytes; ++page) {
            const auto found = stamps.find(page);
            if (found != stamps.end() && found->second > since) return false;
        }
        return true;
    }
    std::uint64_t MappingSerial() override {
        std::lock_guard lock(mutex);
        return mapping;
    }
    bool Mapped(std::uint64_t address, std::size_t bytes) override {
        std::lock_guard lock(mutex);
        return mappedLocked(address, bytes);
    }
    bool Arm(std::uint64_t address, std::size_t bytes) override {
        std::lock_guard lock(mutex);
        if (!armable || ArmingHeld(address, bytes) || !mappedLocked(address, bytes)) return false;
        for (auto page = address / TextureService::PageBytes; page <= (address + bytes - 1u) / TextureService::PageBytes; ++page) {
            if (page == writeBeforeArm / TextureService::PageBytes && !armed.contains(page)) {
                uncollected.insert(page);
                writeBeforeArm = 0u;
            }
            armed.insert(page);
        }
        ++arms;
        return true;
    }
    bool Armed(std::uint64_t address, std::size_t bytes) override {
        std::lock_guard lock(mutex);
        for (auto page = address / TextureService::PageBytes; page <= (address + bytes - 1u) / TextureService::PageBytes; ++page) {
            if (!armed.contains(page)) return false;
        }
        return true;
    }
    bool TitleWrite(std::uint64_t address, std::span<const std::uint32_t> words) {
        bool fired = false;
        {
            std::lock_guard lock(mutex);
            for (auto page = address / TextureService::PageBytes; page <= (address + words.size() * 4u - 1u) / TextureService::PageBytes; ++page) fired = armed.erase(page) != 0u || fired;
        }
        if (fired) AgcDriver::PushChannel::Notify(address & ~(TextureService::PageBytes - 1u), (address + words.size() * 4u + TextureService::PageBytes - 1u) & ~(TextureService::PageBytes - 1u), AgcDriver::PushNotice::Store);
        Write(address, words);
        return fired;
    }
    void WriteUncollected(std::uint64_t address) {
        {
            std::lock_guard lock(mutex);
            armed.erase(address / TextureService::PageBytes);
            uncollected.insert(address / TextureService::PageBytes);
        }
        AgcDriver::PushChannel::Notify(address, address + TextureService::PageBytes, AgcDriver::PushNotice::Store);
    }
    bool ArmingHeld(std::uint64_t address, std::size_t bytes) override {
        return heldArming != 0u && bytes != 0u && address <= heldArming && heldArming - address < bytes;
    }
    std::uint64_t ArmingReleases() override {
        if (heldArming != releasedArming) ++armingReleases;
        releasedArming = heldArming;
        return armingReleases;
    }
    std::uint64_t heldArming = 0u;
    std::uint64_t releasedArming = 0u;
    std::uint64_t armingReleases = 0u;
    std::uint64_t Arms() {
        std::lock_guard lock(mutex);
        return arms;
    }
    bool armable = true;
    std::uint64_t writeBeforeArm = 0;
    bool refuseCollect = false;
    void Write(std::uint64_t address, std::span<const std::uint32_t> words) {
        std::memcpy(reinterpret_cast<void*>(address), words.data(), words.size() * 4u);
        Touch(address, words.size() * 4u);
    }
    void Touch(std::uint64_t address, std::size_t bytes) {
        std::lock_guard lock(mutex);
        ++generation;
        for (auto page = address / TextureService::PageBytes; page <= (address + bytes - 1u) / TextureService::PageBytes; ++page) stamps[page] = generation;
    }
    void Unmap(std::uint64_t address, std::size_t bytes) {
        std::lock_guard lock(mutex);
        holes.emplace_back(address, address + bytes);
        ++mapping;
    }
    void Remap() {
        std::lock_guard lock(mutex);
        holes.clear();
        ++mapping;
    }
    void StallNextRead() {
        std::lock_guard lock(mutex);
        stallNext = true;
    }
    bool WaitForStalledRead() {
        std::unique_lock lock(mutex);
        return readState.wait_for(lock, std::chrono::seconds(10), [&] { return stalled; });
    }
    void ResumeRead() {
        std::lock_guard lock(mutex);
        stalled = false;
        stallNext = false;
        readState.notify_all();
    }
    void FailNextRead() {
        FailReads(1u);
    }
    void FailReads(std::uint32_t count) {
        std::lock_guard lock(mutex);
        failReads = count;
    }
    std::uint64_t Reads() {
        std::lock_guard lock(mutex);
        return reads;
    }

private:
    bool mappedLocked(std::uint64_t address, std::size_t bytes) const {
        return std::none_of(holes.begin(), holes.end(), [&](const auto& hole) { return address < hole.second && hole.first < address + bytes; });
    }

    std::set<std::uint64_t> armed;
    std::set<std::uint64_t> uncollected;
    std::uint64_t arms = 0;
    std::mutex mutex;
    std::map<std::uint64_t, std::uint64_t> stamps;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> holes;
    std::uint64_t generation = 1;
    std::uint64_t mapping = 1;
    std::uint64_t reads = 0;
    std::uint32_t failReads = 0;
    bool stallNext = false;
    bool stalled = false;
    std::condition_variable readState;
};

class TestResolver final : public BindlessResolver {
public:
    TestResolver(const Images& images, HostMemory& memory, std::uint64_t surfaces) : images(images), memory(memory), surfaces(surfaces) {
        for (std::uint32_t image = 0; image < DistinctImages; ++image) owners.push_back(std::make_shared<std::uint32_t>(image));
    }
    BindlessPrepared Prepare(const DeviceImageKeys::Key& key) override {
        const auto count = ++prepares;
        if (std::exchange(settleOnPrepare, false)) {
            producer.reset();
            producers.clear();
            ++producerSerial;
        }
        const auto image = key[0] & 0xffffu;
        Require(image < DistinctImages, "the test T# names no test image");
        if (key[2] == RefusedMode) throw std::runtime_error("AGC graphics: the test resolver refuses this T#");
        if (key[2] == PermanentMode) throw AgcDriver::Graphics::BindlessKeyRefusal("AGC graphics: the test resolver refuses this T# for any mapping");
        BindlessPrepared prepared;
        prepared.address = Surface(image);
        prepared.bytes = TextureService::PageBytes;
        if (!memory.Mapped(prepared.address, static_cast<std::size_t>(prepared.bytes))) throw std::runtime_error("AGC graphics: the test surface is not mapped");
        prepared.generation = memory.Collect(prepared.address, static_cast<std::size_t>(prepared.bytes));
        if (const auto input = inputs.find(image); input != inputs.end()) {
            prepared.inputAddress = input->second;
            prepared.inputBytes = TextureService::PageBytes;
        }
        prepared.state = std::make_shared<std::uint32_t>(image);
        if (count == unmapAfter.load()) memory.Unmap(unmapAddress, unmapBytes);
        return prepared;
    }
    BindlessResolution Commit(const BindlessPrepared& prepared) override {
        ++commits;
        if (producer && *producer == prepared.address && refuseWhilePending) throw std::runtime_error("test surface has unresolved producer results");
        auto image = *std::static_pointer_cast<std::uint32_t>(prepared.state);
        if (failCommits != 0u && image == failImage) {
            --failCommits;
            Check(VK_ERROR_OUT_OF_DEVICE_MEMORY, "injected heap allocation");
        }
        if (auto hook = std::exchange(onCommit, nullptr); hook != nullptr) hook();
        if (std::exchange(remapDuringCommit, false)) {
            memory.Remap();
            throw std::runtime_error("AGC graphics: the test surface moved while it was committed");
        }
        if (reused.contains(image)) image = (image + Remapped) % DistinctImages;
        if (throwing.contains(image)) throw std::logic_error("the test resolver fails this commit");
        BindlessResolution resolution;
        resolution.value = DeviceImageValue{0u, prepared.key[2] & 0xffu, 0u, 0u};
        resolution.owner = owners[image];
        resolution.view = images.View(image);
        resolution.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        resolution.address = prepared.address;
        resolution.bytes = prepared.bytes;
        resolution.generation = prepared.generation;
        resolution.dcc = dcc.contains(image);
        resolution.perUse = resolution.dcc || converted.contains(image);
        resolution.converted = converted.contains(image);
        resolution.inputAddress = prepared.inputAddress;
        resolution.inputBytes = prepared.inputBytes;
        if (follows.contains(image)) resolution.follows = owners[image].get();
#ifdef APS5_AGC_ALLOCATION_COUNT
        if (failAllocation >= 0) SetAllocationFailureCountdown_nid_no_patch(std::exchange(failAllocation, -1));
#endif
        return resolution;
    }
    bool Current(const BindlessResolution&) override { return true; }
    void ScanProducers(std::span<BindlessProducerQuery> queries) override {
        if (std::exchange(settleOnScan, false)) {
            producer.reset();
            ++producerSerial;
        }
        scannedEntries += queries.size();
        for (auto& query : queries) {
            if (query.resolution->owner == nullptr) {
                const auto state = std::static_pointer_cast<std::uint32_t>(query.resolution->state);
                ++(state != nullptr && Surface(*state) == query.begin ? ownerlessPrepared : ownerlessUnprepared);
            }
            query.pending = (producer && query.begin <= *producer && *producer < query.end) ||
                std::ranges::any_of(producers, [&](std::uint64_t address) { return query.begin <= address && address < query.end; });
        }
    }
    std::optional<std::uint64_t> ProducerSerial() override { return producerSerial; }
    bool RefreshGeneration(BindlessPrepared& prepared) override {
        ++refreshes;
        if (prepared.settled.has_value()) return true;
        if (prepared.state == nullptr) return false;
        prepared.generation = memory.Collect(prepared.address, static_cast<std::size_t>(prepared.bytes));
        return true;
    }
    std::uint64_t Surface(std::uint32_t image) const { return surfaces + static_cast<std::uint64_t>(image) * TextureService::PageBytes; }

    void UnmapAfterPrepares(std::uint64_t count, std::uint64_t address, std::size_t bytes) {
        unmapAddress = address;
        unmapBytes = bytes;
        unmapAfter.store(prepares.load() + count);
    }

    std::uint32_t failCommits = 0;
    std::uint32_t failImage = 0;
    bool remapDuringCommit = false;
    std::function<void()> onCommit;
#ifdef APS5_AGC_ALLOCATION_COUNT
    int failAllocation = -1;
#endif
    std::atomic<std::uint64_t> prepares{0};
    std::atomic<std::uint64_t> commits{0};
    std::atomic<std::uint64_t> refreshes{0};
    std::set<std::uint32_t> reused;
    std::set<std::uint32_t> throwing;
    std::set<std::uint32_t> dcc;
    std::set<std::uint32_t> follows;
    std::set<std::uint32_t> converted;
    std::map<std::uint32_t, std::uint64_t> inputs;
    const void* Owner(std::uint32_t image) const { return owners[image].get(); }
    std::optional<std::uint64_t> producer;
    std::set<std::uint64_t> producers;
    std::uint64_t producerSerial = 0;
    std::uint64_t scannedEntries = 0;
    std::uint64_t ownerlessPrepared = 0;
    std::uint64_t ownerlessUnprepared = 0;
    bool refuseWhilePending = false;
    bool settleOnPrepare = false;
    bool settleOnScan = false;

private:
    const Images& images;
    HostMemory& memory;
    std::uint64_t surfaces;
    std::atomic<std::uint64_t> unmapAfter{0};
    std::uint64_t unmapAddress = 0;
    std::size_t unmapBytes = 0;
    std::vector<std::shared_ptr<std::uint32_t>> owners;
};

std::array<std::uint32_t, Table::DescriptorWords> Descriptor(std::uint32_t image, std::uint32_t mode, std::uint32_t salt) {
    return {image, 0x107u, mode, salt * 0x9e3779b9u + 1u, salt, 0x00012300u | ((salt * 0x2f1u) & Abi::FeedbackMask5), 0x4400u | (salt & 0xffu), 0u};
}

struct Record {
    std::uint32_t image = 0;
    std::uint32_t mode = 0;
    std::uint32_t salt = 0;
    bool present = true;
};

struct Fixture {
    static constexpr std::uint32_t Records = 4096u;
    static constexpr std::uint32_t Groups = Records / 64u;

    Fixture(const Device& device, std::uint32_t buckets = DeviceImageKeys::InitialBuckets, std::uint32_t maxBuckets = DeviceImageKeys::MaxBuckets, std::uint32_t ringCapacity = BindlessTable::DefaultRingCapacity, std::uint32_t imageSlots = 16384u) : context(device.GetContext()) {
        const auto capacities = DescriptorHeap::DeviceCapacities(context);
        table = std::make_unique<BindlessTable>(context, DescriptorHeap::Capacities{std::min(capacities.samplers, 64u), std::min(capacities.sampledImages, imageSlots), std::min(capacities.storageImages, 64u)}, buckets, maxBuckets, ringCapacity);
        images = std::make_unique<Images>(context, DistinctImages);
        pipeline = std::make_unique<LookupPipeline>(context, table->Heap(), images->View(0));
        descriptors = std::make_shared<Buffer>(context, static_cast<std::size_t>(Records) * 32u, AddressUsage);
        slotList = std::make_shared<Buffer>(context, static_cast<std::size_t>(Records) * 4u, AddressUsage);
        indices = std::make_shared<Buffer>(context, static_cast<std::size_t>(Records) * 4u, AddressUsage);
        results = std::make_shared<Buffer>(context, static_cast<std::size_t>(Records) * 4u, AddressUsage);
        std::memset(slotList->Bytes().data(), 0, slotList->Bytes().size());
        auto* order = reinterpret_cast<std::uint32_t*>(indices->Bytes().data());
        for (std::uint32_t index = 0; index < Records; ++index) order[index] = index;
        surfaceMemory.assign(static_cast<std::size_t>(DistinctImages + 1u) * TextureService::PageBytes, std::byte{0});
        surfaces = (reinterpret_cast<std::uint64_t>(surfaceMemory.data()) + TextureService::PageBytes - 1u) & ~(TextureService::PageBytes - 1u);
        memory = std::make_shared<HostMemory>();
        resolver = std::make_shared<TestResolver>(*images, *memory, surfaces);
        records.resize(Records);
        for (std::uint32_t record = 0; record < Records; ++record) {
            records[record] = {record % DistinctImages, (record * 7u) & 0xffu, record, true};
            write(record, false);
        }
    }

    std::uint64_t Base() const { return reinterpret_cast<std::uint64_t>(descriptors->Bytes().data()); }
    std::uint64_t Address(std::uint32_t record) const { return Base() + static_cast<std::uint64_t>(record) * 32u; }
    BindlessTableRegistration Registration(std::uint32_t first = 0, std::uint32_t count = Records) const { return {Address(first), count, 32u, {BindlessUse{InterfaceId, 0u, {}}}}; }
    Table::Key Key(std::uint32_t record) const {
        const auto words = Descriptor(records[record].image, records[record].mode, records[record].salt);
        return Abi::MakeKey(words, InterfaceId, 0u);
    }

    void write(std::uint32_t record, bool tracked) {
        const auto words = Descriptor(records[record].image, records[record].mode, records[record].salt);
        if (tracked) memory->Write(Address(record), words);
        else std::memcpy(reinterpret_cast<void*>(Address(record)), words.data(), sizeof(words));
    }

    void Dispatch(Recorder& recorder, std::uint32_t pc) {
        const Push push{table->HeaderAddress(), descriptors->DeviceAddress(), indices->DeviceAddress(), results->DeviceAddress(), slotList->DeviceAddress(), static_cast<std::uint32_t>(InterfaceId), static_cast<std::uint32_t>(InterfaceId >> 32u), 2u, 1u, mask, pc, samplerClass, samplerWords};
        pipeline->Record(recorder.Commands(), table->Heap(), push, Groups);
        recorder.OweHostRead();
    }

    std::uint32_t Check(std::string_view what, const std::function<bool(std::uint32_t)>& served) const {
        const auto* words = reinterpret_cast<const std::uint32_t*>(results->Bytes().data());
        std::uint32_t mismatches = 0;
        for (std::uint32_t id = 0; id < Records; ++id) {
            const auto record = (id * 7u) & mask;
            const auto& item = records[record];
            const auto image = resolver->reused.contains(item.image) ? (item.image + Remapped) % DistinctImages : item.image;
            const auto want = !served(record) || !item.present || item.mode == RefusedMode || item.mode == PermanentMode ? 0u : Images::Texel(image, record & 63u, (record >> 6u) & 63u) + (item.mode & 0xffu);
            if (words[id] == want) continue;
            if (mismatches < 4u) std::cerr << what << ": record " << record << " read " << words[id] << ", expected " << want << '\n';
            ++mismatches;
        }
        return mismatches;
    }

    Context context;
    std::unique_ptr<BindlessTable> table;
    std::unique_ptr<Images> images;
    std::unique_ptr<LookupPipeline> pipeline;
    std::shared_ptr<Buffer> descriptors;
    std::shared_ptr<Buffer> slotList;
    std::shared_ptr<Buffer> indices;
    std::shared_ptr<Buffer> results;
    std::vector<std::byte> surfaceMemory;
    std::uint64_t surfaces = 0;
    std::shared_ptr<HostMemory> memory;
    std::shared_ptr<TestResolver> resolver;
    std::vector<Record> records;
    std::uint32_t mask = Records - 1u;
    std::uint32_t samplerClass = 0;
    std::array<std::uint32_t, 4> samplerWords{};
};

std::uint32_t DistinctPages(std::uint64_t first, std::uint64_t last) {
    return static_cast<std::uint32_t>(last / TextureService::PageBytes - first / TextureService::PageBytes + 1u);
}

void Advance(Recorder& recorder) {
    static_cast<void>(recorder.Commands());
    recorder.Submit();
}

void Present(TextureService& service, Recorder& recorder) {
    const auto serial = service.PresentSerial(recorder);
    if (serial != 0) recorder.Sync();
    service.AfterPresentWait(recorder, 0u);
}

void serviceTests(const Device& device) {
    Fixture fixture(device);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    constexpr std::uint32_t Refused = 3000u;
    for (std::uint32_t record = Refused; record < Refused + 8u; ++record) {
        fixture.records[record].mode = record < Refused + 4u ? RefusedMode : PermanentMode;
        fixture.write(record, false);
    }
    fixture.records[17].present = false;
    std::memset(reinterpret_cast<void*>(fixture.Address(17)), 0, 32u);
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, TextureService::Options{});
    fixture.memory->FailNextRead();
    const auto id = service.Register(fixture.Registration());
    Require(service.Register(fixture.Registration()) == id, "registering the same table twice made two tables");
    Require(service.WaitPrimed(id, 60000u), "the service worker did not prime the table off the GPU lock");
    const auto primed = service.Totals();
    Require(primed.primed == 1u && primed.workerPrepared == 1u && primed.workerCommitted == Fixture::Records && primed.created == Fixture::Records && primed.refused == 8u && primed.refusals[static_cast<std::size_t>(AgcDriver::Graphics::BindlessRefusalKind::Other)] == 8u, "the worker primer did not create every table entry off the GPU lock: created " + std::to_string(primed.created) + ", worker committed " + std::to_string(primed.workerCommitted) + ", refused " + std::to_string(primed.refused));
    Require(primed.imageSlots == DistinctImages, "the heap slots were not shared per image view: " + std::to_string(primed.imageSlots));
    Require(primed.tables == 1u && primed.tableHostBytes >= Fixture::Records * Table::DescriptorWords * sizeof(std::uint32_t) && primed.entryHostBytes >= primed.entries * sizeof(DeviceImageKeys::Key), "the host bytes of the primed table and its entries are not counted: " + std::to_string(primed.tableHostBytes));
    Require(primed.rejections != 0u && primed.rejectionHostBytes != 0u, "the host bytes of the refusal reasons are not counted");
    const std::array<std::uint32_t, Table::DescriptorWords> nullWords{};
    const auto nullValue = service.Find(Abi::MakeKey(nullWords, InterfaceId, 0u));
    Require(nullValue.has_value() && nullValue->slot == 0u && nullValue->fault == 0u && nullValue->mode == 0u, "a null T# record is not a null-slot entry");
    const auto refusedValue = service.Find(fixture.Key(Refused));
    Require(refusedValue.has_value() && refusedValue->fault != 0u && refusedValue->slot == 0u && service.Rejection(refusedValue->fault).value_or("").find("refuses this T#") != std::string::npos, "a refused T# is not a cached fault entry naming its reason");
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> served{id};
    const auto all = [](std::uint32_t) { return true; };
    service.Serve(served, recorder);
    fixture.Dispatch(recorder, 0x100u);
    recorder.Submit();
    recorder.Sync();
    Require(fixture.Check("primed table", all) == 0u, "the primed table read wrong texels");
    fixture.memory->rejectedPresentSpan = TextureService::PageBytes;
    service.Revalidate(recorder);
    Require(fixture.memory->rejectedPresentCollections != 0u && fixture.memory->retriedPresentCollections > 1u,
            "a failed merged present collection did not retry its individual texture ranges");
    fixture.memory->rejectedPresentSpan = 0u;
    Present(service, recorder);
    Require(service.PresentSerial(recorder) == 0u, "an idle present created another bindless miss ring");
    Require(service.Totals().misses == 0u, "a fully primed table missed");
    std::cout << "primer: " << primed.primedRecords << " records, " << primed.created << " entries, " << primed.imageSlots << " image slots, primed by the worker without the GPU lock; dispatch exact, 0 misses\n";

    const auto beforeWrite = service.Totals();
    for (std::uint32_t record = 1000u; record < 1010u; ++record) {
        fixture.records[record] = {200u + (record - 1000u), 0x30u + (record - 1000u), 50000u + record, true};
        fixture.write(record, true);
    }
    service.Serve(served, recorder);
    fixture.Dispatch(recorder, 0x200u);
    recorder.Submit();
    recorder.Sync();
    const auto afterWrite = service.Totals();
    const auto pages = DistinctPages(fixture.Address(1000u), fixture.Address(1009u) + 31u);
    Require(afterWrite.recordsChanged - beforeWrite.recordsChanged == 10u && afterWrite.pagesChanged - beforeWrite.pagesChanged == pages && afterWrite.created - beforeWrite.created == 10u, "a CPU write of 10 records was not re-decoded from its pages alone: " + std::to_string(afterWrite.recordsChanged - beforeWrite.recordsChanged) + " records, " + std::to_string(afterWrite.pagesChanged - beforeWrite.pagesChanged) + " pages (expected " + std::to_string(pages) + "), " + std::to_string(afterWrite.created - beforeWrite.created) + " created");
    Require(afterWrite.recordsRead - beforeWrite.recordsRead <= static_cast<std::uint64_t>(pages) * (TextureService::PageBytes / 32u + 1u), "the page re-decode read records outside the written pages");
    Require(fixture.Check("CPU-written table", all) == 0u, "a CPU write between dispatches was not seen by the next dispatch");
    Present(service, recorder);
    Require(service.Totals().misses == 0u, "a CPU-written table missed");
    std::cout << "CPU write between dispatches: 10 records re-decoded from " << pages << " page(s), next dispatch exact, 0 misses\n";

    constexpr std::uint32_t GpuRecord = 2000u;
    const auto gpuWords = Descriptor(77u, 9u, 70000u);
    service.Serve(served, recorder);
    const auto commands = recorder.Commands();
    AgcDriver::Graphics::RecordMemoryBarrier(fixture.context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    fixture.context.Function<PFN_vkCmdUpdateBuffer>("vkCmdUpdateBuffer")(commands, fixture.descriptors->Handle(), static_cast<VkDeviceSize>(GpuRecord) * 32u, sizeof(gpuWords), gpuWords.data());
    AgcDriver::Graphics::RecordMemoryBarrier(fixture.context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    fixture.Dispatch(recorder, 0x300u);
    const auto beforeMiss = service.Totals();
    Present(service, recorder);
    const auto line = service.TakeFrameLine(0u);
    fixture.records[GpuRecord] = {77u, 9u, 70000u, true};
    Require(fixture.Check("GPU-written record before the drain", [&](std::uint32_t record) { return record != GpuRecord; }) == 0u, "the dispatch that wrote its own table read something other than a miss for the new T#");
    const auto afterMiss = service.Totals();
    Require(afterMiss.misses - beforeMiss.misses == 1u && afterMiss.created - beforeMiss.created == 1u && service.Find(Abi::MakeKey(gpuWords, InterfaceId, 0u)).has_value(), "the miss ring did not bring the GPU-written T# into the table at the present");
    Require(line.find("misses 1 ") != std::string::npos, "the frame line does not report the miss: " + line);
    service.Serve(served, recorder);
    fixture.Dispatch(recorder, 0x301u);
    recorder.Submit();
    recorder.Sync();
    Require(fixture.Check("GPU-written record after the drain", all) == 0u, "the GPU-written T# was not served after its miss was drained");
    Present(service, recorder);
    Require(service.Totals().misses == afterMiss.misses, "the drained GPU-written T# missed again");
    std::cout << "GPU write (miss path): 1 miss drained at the present, next dispatch exact\n" << line << '\n';

    const auto beforeReuse = service.Totals();
    fixture.memory->Touch(fixture.resolver->Surface(5u), TextureService::PageBytes);
    fixture.resolver->reused.insert(5u);
    service.Revalidate(recorder);
    const auto afterReuse = service.Totals();
    const auto usingFive = static_cast<std::uint64_t>(std::count_if(fixture.records.begin(), fixture.records.end(), [](const Record& item) { return item.present && item.image == 5u && item.mode != RefusedMode && item.mode != PermanentMode; }));
    Require(afterReuse.stale - beforeReuse.stale == usingFive, "rewriting a surface did not re-resolve exactly its " + std::to_string(usingFive) + " entries: " + std::to_string(afterReuse.stale - beforeReuse.stale));
    service.Serve(served, recorder);
    fixture.Dispatch(recorder, 0x400u);
    recorder.Submit();
    recorder.Sync();
    Require(fixture.Check("reused surface", all) == 0u, "entries over reused surface memory were not re-resolved");
    std::cout << "surface reuse: " << usingFive << " entries re-resolved to the new image\n";

    const auto usingImage = [&](std::uint32_t image) {
        return static_cast<std::uint64_t>(std::count_if(fixture.records.begin(), fixture.records.end(), [&](const Record& item) { return item.present && item.image == image && item.mode != RefusedMode && item.mode != PermanentMode; }));
    };
    {
        constexpr std::uint32_t Delayed = 20u;
        constexpr std::uint32_t Failed = 21u;
        constexpr std::uint32_t Neighbor = 22u;
        const auto before = service.Totals();
        const auto neighbor = service.Find(fixture.Key(Neighbor));
        fixture.memory->rejectedPresentSpan = TextureService::PageBytes;
        fixture.memory->delayedSurface = fixture.resolver->Surface(Delayed);
        fixture.memory->failedPresentSurface = fixture.resolver->Surface(Failed);
        fixture.resolver->reused.insert(Delayed);
        fixture.resolver->reused.insert(Failed);
        service.Revalidate(recorder);
        fixture.memory->rejectedPresentSpan = 0u;
        fixture.memory->failedPresentSurface = 0u;
        const auto after = service.Totals();
        Require(fixture.memory->delayedSurface == 0u, "the write that only an individual present collection sees was not collected");
        Require(after.stale - before.stale == usingImage(Delayed) + usingImage(Failed), "a failed merged present collection did not re-resolve exactly the entries of the surface written during the retry and of the surface whose retry failed: " + std::to_string(after.stale - before.stale));
        Require(neighbor.has_value() && service.Find(fixture.Key(Neighbor)) == neighbor, "an unchanged surface collected by the retry was re-resolved");
        service.Serve(served, recorder);
        fixture.Dispatch(recorder, 0x410u);
        recorder.Submit();
        recorder.Sync();
        Require(fixture.Check("individual present collections", all) == 0u, "the dispatch after the individual present collections did not sample the re-resolved textures");
        std::cout << "present collection retry: the surface written during the retry and the surface whose retry failed re-resolved, the neighbor kept\n";
    }
    {
        const auto before = service.Totals();
        fixture.memory->Touch(fixture.resolver->Surface(7u), TextureService::PageBytes);
        fixture.resolver->reused.insert(7u);
        gpu.unlock();
        const auto preparesBefore = fixture.resolver->prepares.load();
        service.PrepareRevalidation();
        const auto preparedOff = fixture.resolver->prepares.load() - preparesBefore;
        gpu.lock();
        service.Revalidate(recorder);
        const auto after = service.Totals();
        const auto expected = usingImage(7u);
        Require(after.stale - before.stale == expected, "early revalidation changed the stale count: " + std::to_string(after.stale - before.stale) + ", expected " + std::to_string(expected));
        Require(preparedOff == expected && fixture.resolver->prepares.load() - preparesBefore == expected, "the stale entries were not prepared off the GPU lock exactly once: " + std::to_string(preparedOff) + " off, " + std::to_string(fixture.resolver->prepares.load() - preparesBefore) + " in total");
        Require(after.earlyUsed - before.earlyUsed == expected && after.earlyDropped == before.earlyDropped, "the early preparations were not all used");
        service.Serve(served, recorder);
        fixture.Dispatch(recorder, 0x401u);
        recorder.Submit();
        recorder.Sync();
        Require(fixture.Check("early revalidation", all) == 0u, "entries committed from an early preparation read wrong texels");
        std::cout << "early revalidation: " << expected << " stale entries prepared off the GPU lock, committed exactly\n";
    }
    {
        const auto before = service.Totals();
        fixture.memory->Touch(fixture.resolver->Surface(8u), TextureService::PageBytes);
        fixture.resolver->reused.insert(8u);
        gpu.unlock();
        service.PrepareRevalidation();
        gpu.lock();
        fixture.memory->Remap();
        const auto preparesBefore = fixture.resolver->prepares.load();
        service.Revalidate(recorder);
        const auto after = service.Totals();
        const auto expected = usingImage(8u);
        Require(after.stale - before.stale == expected && after.earlyUsed == before.earlyUsed, "early preparations were used across a mapping change");
        Require(fixture.resolver->prepares.load() - preparesBefore == expected && after.earlyDropped - before.earlyDropped == expected, "the stale entries were not prepared again under the lock after a mapping change");
        service.Serve(served, recorder);
        fixture.Dispatch(recorder, 0x402u);
        recorder.Submit();
        recorder.Sync();
        Require(fixture.Check("early revalidation after a mapping change", all) == 0u, "entries prepared again after a mapping change read wrong texels");
        std::cout << "early revalidation: dropped across a mapping change, " << expected << " entries prepared again under the lock\n";
    }

    const auto beforeUnmap = service.Totals();
    fixture.memory->Unmap(fixture.resolver->Surface(6u), TextureService::PageBytes);
    service.Revalidate(recorder);
    const auto afterUnmap = service.Totals();
    const auto usingSix = static_cast<std::uint64_t>(std::count_if(fixture.records.begin(), fixture.records.end(), [](const Record& item) { return item.present && item.image == 6u && item.mode != RefusedMode && item.mode != PermanentMode; }));
    Require(afterUnmap.unmapped - beforeUnmap.unmapped == usingSix && afterUnmap.retired - beforeUnmap.retired >= usingSix && !service.Find(fixture.Key(6u)).has_value(), "unmapping a surface did not retire its " + std::to_string(usingSix) + " entries");
    Require(fixture.table->Heap().PendingReleases() != 0u, "the unmapped entries' slot was not released through the retire serial");
    Require(!service.Find(fixture.Key(Refused)).has_value(), "a refusal that may depend on the mapping was not retried after the mapping changed");
    Require(afterUnmap.keptRefusals - beforeUnmap.keptRefusals == 4u && service.Find(fixture.Key(Refused + 4u)).value_or(DeviceImageValue{}).fault != 0u, "a refusal fixed by its T# was retired by a mapping change: kept " + std::to_string(afterUnmap.keptRefusals - beforeUnmap.keptRefusals));
    service.Serve(served, recorder);
    fixture.Dispatch(recorder, 0x500u);
    recorder.Submit();
    recorder.Sync();
    Require(fixture.Check("unmapped surface", [](std::uint32_t record) { return record % DistinctImages != 6u; }) == 0u, "entries over an unmapped surface still served their old image");
    Present(service, recorder);
    const auto refused = service.Find(fixture.Key(6u));
    Require(refused.has_value() && refused->fault != 0u && service.Totals().misses == afterMiss.misses, "a T# over an unmapped surface did not become a cached refusal");
    fixture.memory->Remap();
    service.Serve(served, recorder);
    fixture.Dispatch(recorder, 0x501u);
    recorder.Submit();
    recorder.Sync();
    Require(fixture.Check("remapped surface", all) == 0u, "entries over a remapped surface were not resolved again");
    std::cout << "unmap/remap: " << usingSix << " entries retired on unmap, refused while unmapped, served again after the remap\n";
    recorder.Sync();
    recorder.FlushDeferredReleases();
}

void lazyTests(const Device& device) {
    Fixture fixture(device);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.lazy = true;
    options.worker = false;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration())};
    service.Serve(served, recorder);
    Require(service.Totals().created == 0u && fixture.memory->Reads() == 0u, "the lazy mode read or primed the table");
    fixture.Dispatch(recorder, 0x600u);
    Present(service, recorder);
    Require(fixture.Check("lazy first touch", [](std::uint32_t) { return false; }) == 0u, "a lazy first touch read anything but misses");
    const auto first = service.Totals();
    Require(first.created == first.misses && first.misses == std::min<std::uint64_t>(Fixture::Records, fixture.table->RingCapacity()), "the lazy mode did not create every distinct key its ring caught: " + std::to_string(first.created) + " created, " + std::to_string(first.misses) + " misses");
    std::uint32_t frames = 1;
    while (service.Totals().created < Fixture::Records && frames < 16u) {
        service.Serve(served, recorder);
        fixture.Dispatch(recorder, 0x600u + frames);
        Present(service, recorder);
        ++frames;
    }
    const auto misses = service.Totals().misses;
    service.Serve(served, recorder);
    fixture.Dispatch(recorder, 0x700u);
    Present(service, recorder);
    Require(service.Totals().created == Fixture::Records && service.Totals().misses == misses && fixture.Check("lazy after convergence", [](std::uint32_t) { return true; }) == 0u, "the lazy mode did not converge to an exact frame");
    std::cout << "lazy first touch: " << misses << " misses over " << frames << " frames (ring capacity " << fixture.table->RingCapacity() << "), then exact with 0 misses\n";
}

void stormTests(const Device& device) {
    {
        Fixture fixture(device, DeviceImageKeys::InitialBuckets, DeviceImageKeys::MaxBuckets, 64u);
        fixture.mask = 15u;
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        TextureService::Options options;
        options.lazy = true;
        options.worker = false;
        TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration())};
        const auto before = fixture.table->Totals();
        service.Serve(served, recorder);
        fixture.Dispatch(recorder, 0x800u);
        AgcDriver::Graphics::RecordMemoryBarrier(fixture.context, recorder.Commands(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        fixture.Dispatch(recorder, 0x801u);
        Present(service, recorder);
        const auto ring = fixture.table->Totals();
        Require(ring.misses - before.misses == 16u && ring.dropped == before.dropped, "few keys: " + std::to_string(Fixture::Records * 2u) + " invocations missing 16 keys appended " + std::to_string(ring.misses - before.misses) + " ring records (" + std::to_string(ring.dropped - before.dropped) + " dropped), expected each key once");
        Require(service.Totals().created == 16u && service.Totals().misses == 16u, "few keys: the present did not create the 16 missed keys");
        Require(fixture.Check("few keys first touch", [](std::uint32_t) { return false; }) == 0u, "few keys: a first touch read anything but misses");
        service.Serve(served, recorder);
        fixture.Dispatch(recorder, 0x802u);
        Present(service, recorder);
        Require(fixture.Check("few keys after the fill", [](std::uint32_t) { return true; }) == 0u && fixture.table->Totals().misses == ring.misses, "few keys: the frame after the fill was not exact");
        std::cout << "lazy few keys: " << Fixture::Records * 2u << " invocations missing 16 keys -> 16 ring records, exact on the next frame\n";
    }
    constexpr std::uint32_t Ring = 256u;
    Fixture fixture(device, DeviceImageKeys::InitialBuckets, DeviceImageKeys::MaxBuckets, Ring);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.lazy = true;
    options.worker = false;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration())};
    std::uint64_t remaining = Fixture::Records;
    std::uint32_t frames = 0;
    while (remaining != 0u) {
        Require(frames < 2u * Fixture::Records / Ring, "the miss storm did not converge: " + std::to_string(remaining) + " keys left after " + std::to_string(frames) + " frames");
        const auto before = fixture.table->Totals();
        const auto createdBefore = service.Totals().created;
        service.Serve(served, recorder);
        fixture.Dispatch(recorder, 0x900u + frames * 2u);
        AgcDriver::Graphics::RecordMemoryBarrier(fixture.context, recorder.Commands(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        fixture.Dispatch(recorder, 0x901u + frames * 2u);
        Present(service, recorder);
        const auto after = fixture.table->Totals();
        const auto created = service.Totals().created - createdBefore;
        const auto caught = std::min<std::uint64_t>(remaining, Ring);
        Require(after.misses - before.misses == remaining, "storm frame " + std::to_string(frames) + ": " + std::to_string(after.misses - before.misses) + " ring records for " + std::to_string(remaining) + " missing keys read by two dispatches, expected each key once");
        Require(after.dropped - before.dropped == remaining - caught && created == caught, "storm frame " + std::to_string(frames) + ": " + std::to_string(created) + " created and " + std::to_string(after.dropped - before.dropped) + " dropped, expected " + std::to_string(caught) + " and " + std::to_string(remaining - caught));
        remaining -= created;
        ++frames;
    }
    Require(frames == Fixture::Records / Ring, "the storm took " + std::to_string(frames) + " frames, expected " + std::to_string(Fixture::Records / Ring));
    const auto misses = fixture.table->Totals().misses;
    service.Serve(served, recorder);
    fixture.Dispatch(recorder, 0xa00u);
    Present(service, recorder);
    Require(service.Totals().created == Fixture::Records && fixture.table->Totals().misses == misses && fixture.Check("storm after the fill", [](std::uint32_t) { return true; }) == 0u, "the frame after the miss storm was filled was not exact");
    std::cout << "lazy miss storm: " << Fixture::Records << " keys through a " << Ring << "-record ring, each reported once per frame, created over " << frames << " frames, then exact\n";
}

void fullTests(const Device& device) {
    Fixture fixture(device, 64u, 128u);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> first{service.Register(fixture.Registration(0u, 60u))};
    service.Serve(first, recorder);
    Advance(recorder);
    const std::array<std::uint64_t, 1> second{service.Register(fixture.Registration(100u, 30u))};
    service.Serve(second, recorder);
    const auto afterSecond = service.Totals();
    Require(afterSecond.fullEvictions != 0u && afterSecond.evicted != 0u, "a full key table did not evict idle entries");
    for (std::uint32_t record = 100u; record < 130u; ++record) Require(service.Find(fixture.Key(record)).has_value(), "the table being served lost an entry to eviction");
    std::uint32_t evictedFirst = 0;
    for (std::uint32_t record = 0; record < 60u; ++record) evictedFirst += service.Find(fixture.Key(record)).has_value() ? 0u : 1u;
    Require(evictedFirst == afterSecond.evicted, "eviction did not take the idle table's entries");
    Advance(recorder);
    service.Serve(first, recorder);
    for (std::uint32_t record = 0; record < 60u; ++record) Require(service.Find(fixture.Key(record)).has_value(), "an evicted table was not completed again when served");
    Advance(recorder);
    const std::array<std::uint64_t, 1> oversized{service.Register(fixture.Registration(200u, 70u))};
    service.Serve(oversized, recorder);
    const auto afterOversized = service.Totals();
    Require(afterOversized.onDemandTables == 1u && afterOversized.entries <= 64u, "a table larger than the key table was not served on demand");
    recorder.Sync();
    std::cout << "full key table: " << afterSecond.evicted << " idle entries evicted for the served table, the evicted table completed again on its next use, an oversized table served on demand\n";
}

void crowdedTests(const Device& device) {
    Fixture fixture(device, 64u, 64u);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    constexpr std::uint32_t Window = 10u;
    std::uint32_t salt = 400000u;
    for (std::uint32_t record = 0; record <= Table::ProbeSteps; ++record) {
        bool steered = false;
        for (std::uint32_t attempt = 0; attempt < 65536u && !steered; ++attempt) {
            fixture.records[record].salt = salt++;
            steered = (Table::Hash(fixture.Key(record)) & 63u) == Window;
        }
        Require(steered, "the crowded key table fixture could not fill its probe window");
        fixture.write(record, true);
    }
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> crowded{service.Register(fixture.Registration(0u, Table::ProbeSteps + 1u))};
    service.Serve(crowded, recorder);
    const auto counts = service.Totals();
    Require(counts.onDemandTables == 1u && counts.entries <= Table::ProbeSteps, "a served key whose probe window is full did not turn its table to on-demand lookup");
    recorder.Sync();
    std::cout << "crowded key table: a served key whose probe window is full in a table at a quarter load left to on-demand lookup\n";
}

void servingTests(const Device& device) {
    Fixture fixture(device, 64u, 128u);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> first{service.Register(fixture.Registration(0u, 60u))};
    const std::array<std::uint64_t, 1> second{service.Register(fixture.Registration(100u, 30u))};
    struct Pass {
        std::shared_ptr<Buffer> results;
        std::set<std::uint32_t> present;
        std::uint32_t begin = 0;
        std::uint32_t end = 0;
    };
    std::vector<Pass> passes;
    const auto serveAndDispatch = [&](std::span<const std::uint64_t> served, std::uint32_t begin, std::uint32_t end) {
        service.Serve(served, recorder);
        Pass pass{std::make_shared<Buffer>(fixture.context, static_cast<std::size_t>(Fixture::Records) * 4u, AddressUsage), {}, begin, end};
        for (std::uint32_t record = 0; record < Fixture::Records; ++record) {
            if (service.Find(fixture.Key(record)).has_value()) pass.present.insert(record);
        }
        for (auto record = begin; record < end; ++record) Require(pass.present.contains(record), "record " + std::to_string(record) + " of the table being served is missing from the key table");
        fixture.results = pass.results;
        recorder.Keep(pass.results);
        fixture.Dispatch(recorder, 0xb00u + static_cast<std::uint32_t>(passes.size()));
        passes.push_back(std::move(pass));
    };
    serveAndDispatch(first, 0u, 60u);
    serveAndDispatch(second, 100u, 130u);
    serveAndDispatch(first, 0u, 60u);
    const auto totals = service.Totals();
    Require(totals.servingEvictions != 0u && totals.evicted != 0u, "a key table filled within one batch did not evict entries the tables being served do not read");
    recorder.Sync();
    for (std::size_t index = 0; index < passes.size(); ++index) {
        fixture.results = passes[index].results;
        const auto& present = passes[index].present;
        Require(fixture.Check("serving pass " + std::to_string(index), [&](std::uint32_t record) { return present.contains(record); }) == 0u, "dispatch " + std::to_string(index) + " of one batch did not read the key table as it was published for it");
    }
    std::cout << "key table full within one batch: " << totals.evicted << " entries of tables not being served evicted, each of 3 dispatches in the batch read its own tables\n";
}

void rewrittenServedTablesTests(const Device& device) {
    Fixture fixture(device, 64u, 64u);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    constexpr std::uint32_t Window = 10u;
    std::uint32_t salt = 100000u;
    const auto steer = [&](std::uint32_t record, std::uint32_t home) {
        for (std::uint32_t attempt = 0; attempt < 65536u; ++attempt) {
            fixture.records[record].salt = salt++;
            if ((Table::Hash(fixture.Key(record)) & 63u) != home) continue;
            fixture.write(record, true);
            return;
        }
        Require(false, "the rewritten table fixture could not fill its probe window");
    };
    for (std::uint32_t record = 0; record <= Table::ProbeSteps; ++record) steer(record, Window);
    constexpr auto Other = Table::ProbeSteps + 1u;
    steer(Other, 40u);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto original = service.Register(fixture.Registration(0u, Table::ProbeSteps));
    const auto late = service.Register(fixture.Registration(Table::ProbeSteps, 1u));
    const std::array first{original};
    service.Serve(first, recorder);
    recorder.Sync();
    for (std::uint32_t record = 0; record < Table::ProbeSteps; ++record) {
        fixture.records[record] = fixture.records[Other];
        fixture.write(record, true);
    }
    const std::array second{late, original};
    service.Serve(second, recorder);
    recorder.Sync();
    Require(service.Find(fixture.Key(Table::ProbeSteps)).has_value() && service.Find(fixture.Key(Other)).has_value(),
        "serving the two tables did not admit their current keys");
}

void fittingMissTests(const Device& device) {
    Fixture fixture(device, 64u, 64u);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    constexpr std::uint32_t Window = 10u;
    constexpr auto Blocked = Table::ProbeSteps;
    constexpr auto Fitting = Table::ProbeSteps + 1u;
    std::uint32_t salt = 200000u;
    const auto steer = [&](std::uint32_t record, std::uint32_t home) {
        for (std::uint32_t attempt = 0; attempt < 65536u; ++attempt) {
            fixture.records[record].salt = salt++;
            if ((Table::Hash(fixture.Key(record)) & 63u) != home) continue;
            fixture.write(record, true);
            return;
        }
        Require(false, "the fitting miss fixture could not fill its probe window");
    };
    for (std::uint32_t record = 0; record <= Blocked; ++record) steer(record, Window);
    steer(Fitting, 40u);
    auto* order = reinterpret_cast<std::uint32_t*>(fixture.indices->Bytes().data());
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> ready{service.Register(fixture.Registration(0u, Table::ProbeSteps))};
    const auto missOnly = [&](std::uint32_t record, std::uint32_t pc) {
        service.Serve(ready, recorder);
        std::fill_n(order, Fixture::Records, record);
        const auto before = service.Totals().misses;
        fixture.Dispatch(recorder, pc);
        recorder.Sync();
        service.Serve(ready, recorder);
        Require(service.Totals().misses > before, "the dispatch did not report its missing key");
    };
    service.Serve(ready, recorder);
    Require(service.Totals().entries == Table::ProbeSteps, "the served table did not fill its probe window");
    missOnly(Blocked, 0x820u);
    Require(!service.Find(fixture.Key(Blocked)).has_value(), "a key whose probe window holds only served keys was admitted");
    missOnly(Fitting, 0x821u);
    Require(service.Find(fixture.Key(Fitting)).has_value(), "a miss that fits was not admitted while a blocked miss was deferred");
    Require(!service.Find(fixture.Key(Blocked)).has_value(), "the blocked miss displaced a key of the served table");
    for (std::uint32_t record = 0; record < Table::ProbeSteps; ++record) Require(service.Find(fixture.Key(record)).has_value(), "a deferred miss displaced a key used by the served table");
    const std::array<std::uint64_t, 1> other{service.Register(fixture.Registration(Fitting, 1u))};
    Advance(recorder);
    recorder.Sync();
    service.Serve(other, recorder);
    Require(service.Find(fixture.Key(Blocked)).has_value(), "the deferred miss was dropped instead of being admitted once its probe window had an unserved key");
    recorder.Sync();
    std::cout << "fitting miss: admitted beside a deferred miss whose probe window held only served keys, the deferred miss admitted once the window was no longer served\n";
}

void mixedMissBatchTests(const Device& device) {
    Fixture fixture(device, 64u, 64u);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    constexpr std::uint32_t Window = 10u;
    constexpr auto Blocked = Table::ProbeSteps;
    constexpr auto Fitting = Table::ProbeSteps + 1u;
    std::uint32_t salt = 300000u;
    const auto steer = [&](std::uint32_t record, std::uint32_t home) {
        for (std::uint32_t attempt = 0; attempt < 65536u; ++attempt) {
            fixture.records[record].salt = salt++;
            if ((Table::Hash(fixture.Key(record)) & 63u) != home) continue;
            fixture.write(record, true);
            return;
        }
        Require(false, "the mixed miss batch fixture could not fill its probe window");
    };
    for (std::uint32_t record = 0; record <= Blocked; ++record) steer(record, Window);
    steer(Fitting, 40u);
    auto* order = reinterpret_cast<std::uint32_t*>(fixture.indices->Bytes().data());
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> ready{service.Register(fixture.Registration(0u, Table::ProbeSteps))};
    service.Serve(ready, recorder);
    Require(service.Totals().entries == Table::ProbeSteps, "the served table did not fill its probe window");
    std::fill_n(order, Fixture::Records, Blocked);
    service.Serve(ready, recorder);
    fixture.Dispatch(recorder, 0x830u);
    recorder.Sync();
    std::fill_n(order, Fixture::Records, Fitting);
    fixture.table->Publish(recorder);
    fixture.Dispatch(recorder, 0x831u);
    recorder.Sync();
    const auto before = service.Totals();
    const auto prepares = fixture.resolver->prepares.load();
    service.Serve(ready, recorder);
    const auto after = service.Totals();
    Require(fixture.resolver->prepares.load() - prepares == 2u, "the blocked and the fitting miss were not staged together");
    Require(service.Find(fixture.Key(Fitting)).has_value(), "a fitting miss after a blocked miss in the same batch was not admitted");
    Require(!service.Find(fixture.Key(Blocked)).has_value(), "a key whose probe window holds only served keys was admitted");
    Require(after.missesResolved - before.missesResolved == 1u && after.queued == 1u, "the blocked miss was not kept pending in its batch");
    for (std::uint32_t record = 0; record < Table::ProbeSteps; ++record) Require(service.Find(fixture.Key(record)).has_value(), "a miss displaced a key used by the served table");
    const std::array<std::uint64_t, 1> other{service.Register(fixture.Registration(Fitting, 1u))};
    Advance(recorder);
    recorder.Sync();
    service.Serve(other, recorder);
    Require(service.Find(fixture.Key(Blocked)).has_value(), "the blocked miss of a mixed batch was dropped instead of being admitted once its probe window had an unserved key");
    recorder.Sync();
    std::cout << "mixed miss batch: the fitting miss admitted behind a blocked miss in the same batch, the blocked miss kept and admitted later\n";
}

void pendingMissTests(const Device& device) {
    Fixture fixture(device, 128u, 128u);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    constexpr std::uint32_t Ready = 64u;
    const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration(0u, Ready))};
    service.Serve(served, recorder);
    Require(service.Totals().entries == Ready, "the table was not full before the unrelated misses");
    const auto before = service.Totals();
    fixture.Dispatch(recorder, 0x810u);
    recorder.Sync();
    service.Serve(served, recorder);
    const auto after = service.Totals();
    Require(after.misses > before.misses, "the dispatch did not produce an unrelated miss");
    Require(after.fullEvictions > before.fullEvictions, "the unrelated misses did not reach a full key table");
    for (std::uint32_t record = 0u; record < Ready; ++record) {
        Require(service.Find(fixture.Key(record)).has_value(), "a pending miss displaced a key used by the served table");
    }
    const auto alreadyPrepared = fixture.resolver->prepares.load();
    fixture.table->ForgetReportedMisses();
    service.Serve(served, recorder);
    fixture.Dispatch(recorder, 0x811u);
    recorder.Sync();
    Require(fixture.Check("ready table with unrelated misses", [](std::uint32_t record) { return record < Ready; }) == 0u,
            "a ready table failed to sample while an unrelated miss was deferred");
    service.Serve(served, recorder);
    Require(service.Totals().misses > after.misses, "the seen-table clear did not report pending misses again");
    Require(fixture.resolver->prepares.load() == alreadyPrepared, "the service prepared a duplicate of a pending miss");
    recorder.Sync();
}

void retryTests(const Device& device) {
    Fixture fixture(device, 64u, 64u);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    constexpr std::uint32_t Window = 10u;
    std::uint32_t salt = 100000u;
    const auto steer = [&](std::uint32_t record, const std::function<bool(std::uint32_t)>& wanted) {
        do {
            fixture.records[record].salt = salt++;
        } while (!wanted(ShaderRecompiler::DeviceImageTableAbi::Hash(fixture.Key(record)) & 63u));
        fixture.write(record, false);
    };
    for (std::uint32_t record = 0; record < 16u; ++record) steer(record, [](std::uint32_t home) { return home >= 40u && home < 48u; });
    for (std::uint32_t record = 16u; record <= 32u; ++record) steer(record, [](std::uint32_t home) { return home == Window; });
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> outside{service.Register(fixture.Registration(0u, 16u))};
    const std::array<std::uint64_t, 1> window{service.Register(fixture.Registration(16u, 16u))};
    const std::array<std::uint64_t, 1> late{service.Register(fixture.Registration(32u, 1u))};
    service.Serve(outside, recorder);
    Advance(recorder);
    service.Serve(window, recorder);
    Advance(recorder);
    const auto before = service.Totals();
    service.Serve(late, recorder);
    const auto evicted = service.Totals().evicted - before.evicted;
    Require(service.Find(fixture.Key(32u)).has_value(), "a key whose probe window was still full after the first eviction pass was not inserted");
    Require(evicted > 16u, "the window was opened without retiring one of its own keys: " + std::to_string(evicted) + " entries evicted");
    recorder.Sync();
    std::cout << "full key table retried: " << evicted << " idle entries retired over several passes until a key of the full window was retired\n";
}

void tableSamplerProducerTests(const Device& device) {
    Fixture fixture(device);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> served{service.Register({fixture.Address(0u), 2u, 32u, {BindlessUse{InterfaceId, Abi::TableSamplerClass, {}}}})};
    service.Serve(served, recorder);
    const std::array<std::uint32_t, 4> runtimeSampler{0x11u, 0x22u, 0x33u, 0x44u};
    const auto runtimeKey = [&](std::uint32_t record) {
        const auto words = Descriptor(fixture.records[record].image, fixture.records[record].mode, fixture.records[record].salt);
        return Abi::MakeKey(words, InterfaceId, Abi::TableSamplerClass, runtimeSampler);
    };
    fixture.samplerClass = Abi::TableSamplerClass;
    fixture.samplerWords = runtimeSampler;
    fixture.mask = 1u;
    const auto all = [](std::uint32_t) { return true; };
    fixture.table->ForgetReportedMisses();
    fixture.Dispatch(recorder, 0xc10u);
    recorder.Sync();
    service.Serve(served, recorder);
    const auto first = service.Find(runtimeKey(0u));
    const auto control = service.Find(runtimeKey(1u));
    Require(first && first->fault == 0u && control && control->fault == 0u, "the sampler words read from the table were not installed from their misses");
    fixture.Dispatch(recorder, 0xc11u);
    recorder.Sync();
    Require(fixture.Check("table sampler lookup", all) == 0u, "the GPU lookup with sampler words from the table did not read the texels");

    fixture.resolver->producer = fixture.resolver->Surface(fixture.records[0].image);
    fixture.resolver->refuseWhilePending = false;
    service.Serve(served, recorder);
    const auto blocked = service.Find(runtimeKey(0u));
    Require(blocked && blocked->fault != 0u, "a pending producer left a resident key with sampler words from the table visible");
    Require(service.Find(runtimeKey(1u)) == control, "an unrelated key with sampler words from the table changed when the producer was examined");
    fixture.Dispatch(recorder, 0xc12u);
    recorder.Sync();
    Require(fixture.Check("table sampler producer lookup", [](std::uint32_t record) { return record == 1u; }) == 0u, "the GPU lookup after the producer refusal did not read zero for the blocked key and the texel for the control");

    fixture.resolver->producer.reset();
    fixture.resolver->reused.insert(fixture.records[0].image);
    service.Serve(served, recorder);
    const auto recovered = service.Find(runtimeKey(0u));
    Require(recovered && recovered->fault == 0u && fixture.table->Heap().Live(DescriptorHeap::Array::SampledImages, recovered->slot), "the next serve did not retry the key refused for its producer");
    fixture.Dispatch(recorder, 0xc13u);
    recorder.Sync();
    Require(fixture.Check("table sampler recovered lookup", all) == 0u, "the GPU lookup after the producer cleared did not read the replaced texel");
    fixture.mask = Fixture::Records - 1u;
    fixture.samplerClass = 0u;
    fixture.samplerWords = {};
    recorder.Sync();
    std::cout << "table sampler producer: a resident key with sampler words from the table refused while its producer was pending and retried on the next serve\n";
}

void pendingProducerTests(const Device& device) {
    Fixture fixture(device);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    fixture.resolver->dcc = {0u, Remapped};
    const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration(0u, 2u))};
    service.Serve(served, recorder);
    const auto key = fixture.Key(0u);
    const auto control = fixture.Key(1u);
    const auto initial = service.Find(key);
    const auto initialControl = service.Find(control);
    Require(initial && initial->fault == 0u && initialControl && initialControl->fault == 0u, "both producer test entries must initially resolve");

    fixture.resolver->producer = fixture.resolver->Surface(0u);
    fixture.resolver->refuseWhilePending = false;
    service.Serve(served, recorder);
    const auto blocked = service.Find(key);
    Require(blocked && blocked->fault != 0u, "a pending producer with unchanged guest generation left the stale heap entry visible");
    Require(service.Find(control) == initialControl, "an unrelated heap entry changed when the producer was examined");
    fixture.mask = 1u;
    fixture.Dispatch(recorder, 0xc00u);
    recorder.Sync();
    Require(fixture.Check("pending producer lookup", [](std::uint32_t record) { return record == 1u; }) == 0u, "the GPU lookup after a pending-producer refusal did not read zero for the blocked key and the texel for the control");
    fixture.mask = Fixture::Records - 1u;

    const auto commits = fixture.resolver->commits.load();
    service.Revalidate(recorder);
    Require(fixture.resolver->commits.load() == commits, "a present retried a heap entry while its producer still blocked access");
    fixture.resolver->producer.reset();
    fixture.resolver->reused.insert(0u);
    service.Revalidate(recorder);
    const auto recovered = service.Find(key);
    Require(recovered && recovered->fault == 0u && recovered->slot != initial->slot, "present did not refresh the refused key after the producer cleared");
    Require(service.Find(control) == initialControl, "an unrelated heap entry was refreshed with the producer");

    fixture.resolver->producer = fixture.resolver->Surface(0u);
    ++fixture.resolver->producerSerial;
    service.Serve(served, recorder);
    const auto announced = service.Find(key);
    Require(announced && announced->fault != 0u, "a pending producer that came with a producer serial change left the stale heap entry visible");
    Require(service.Find(control) == initialControl, "an unrelated heap entry changed when the producer with a new serial was examined");
    fixture.resolver->producer.reset();
    ++fixture.resolver->producerSerial;
    service.Revalidate(recorder);
    const auto announcedRecovered = service.Find(key);
    Require(announcedRecovered && announcedRecovered->fault == 0u && announcedRecovered->slot != 0u, "present did not refresh the key refused for a producer that came with a serial change");

    fixture.resolver->producer = fixture.resolver->Surface(0u);
    fixture.resolver->refuseWhilePending = true;
    service.Serve({}, recorder);
    Require(service.Find(key).value().fault != 0u, "an unenumerated per-use refresh did not refuse the producer's image");
    fixture.resolver->producer.reset();
    service.Revalidate(recorder);
    const auto perUseRecovered = service.Find(key);
    Require(perUseRecovered && perUseRecovered->fault == 0u && perUseRecovered->slot != 0u,
            "an unenumerated per-use refresh lost the producer retry footprint");

    const auto laterKey = fixture.Key(2u);
    fixture.resolver->producer = fixture.resolver->Surface(2u);
    fixture.resolver->refuseWhilePending = true;
    const std::array later{service.Register(fixture.Registration(2u, 1u))};
    service.Serve(later, recorder);
    Require(service.Find(laterKey).value().fault != 0u, "an initially blocked producer admitted a sampleable image");
    fixture.resolver->producer.reset();
    service.Revalidate(recorder);
    const auto laterValue = service.Find(laterKey).value();
    Require(laterValue.fault == 0u && fixture.table->Heap().Live(DescriptorHeap::Array::SampledImages, laterValue.slot), "an initially blocked producer lost its retry range");

    const auto racedKey = fixture.Key(3u);
    fixture.resolver->producer = fixture.resolver->Surface(3u);
    fixture.resolver->refuseWhilePending = true;
    fixture.resolver->settleOnScan = true;
    const std::array raced{service.Register(fixture.Registration(3u, 1u))};
    service.Serve(raced, recorder);
    Require(!fixture.resolver->settleOnScan && service.Find(racedKey).has_value(), "the first refusal of a blocked producer did not scan the producers");
    service.Revalidate(recorder);
    const auto racedValue = service.Find(racedKey).value();
    Require(racedValue.fault == 0u && fixture.table->Heap().Live(DescriptorHeap::Array::SampledImages, racedValue.slot), "a producer change during the first refusal's scan lost the retry range");
    Require(fixture.resolver->ownerlessPrepared != 0u && fixture.resolver->ownerlessUnprepared == 0u, "a producer scan of a refused entry's retry range lost the prepared descriptor its source compatibility check reads");
    recorder.Sync();
}

void producerDuringCollectionTests(const Device& device) {
    for (const bool present : {false, true}) {
        for (const bool retry : {false, true}) {
            Fixture fixture(device);
            Recorder recorder(fixture.context, device.Timeline());
            recorder.Activate();
            TextureService::Options options;
            options.worker = false;
            TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
            std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
            auto& memory = *fixture.memory;
            auto& resolver = *fixture.resolver;
            const auto surface = resolver.Surface(0u);
            const auto key = fixture.Key(0u);
            const auto neighborKey = fixture.Key(1u);
            const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration(0u, 2u))};
            const auto examine = [&] {
                if (present) service.Revalidate(recorder);
                else service.Serve(served, recorder);
                Require(!memory.onCollect, "the examined textures were not collected in the expected pass");
            };
            const auto find = [&] {
                const auto value = service.Find(key);
                Require(value.has_value(), "the examined entry left the key table");
                return *value;
            };
            service.Serve(served, recorder);
            const auto initial = find();
            const auto neighbor = service.Find(neighborKey);
            Require(initial.fault == 0u && initial.slot != 0u && neighbor.has_value(), "both entries must initially resolve");

            memory.watchedSurface = surface;
            memory.hookOnRetry = retry;
            memory.onCollect = [&] { resolver.producer = surface; };
            examine();
            Require(find().fault != 0u, "a producer that appeared while the textures were collected left the stale entry visible");

            resolver.producer.reset();
            examine();
            const auto cleared = find();
            Require(cleared.fault == 0u && cleared.slot != 0u, "the refusal for a producer that appeared during collection was permanent");

            resolver.producer = surface;
            resolver.reused.insert(0u);
            memory.onCollect = [&] {
                resolver.producer.reset();
                memory.Touch(surface, TextureService::PageBytes);
            };
            examine();
            const auto settled = find();
            Require(settled.fault == 0u && settled.slot != 0u && settled.slot != cleared.slot, "an entry kept its old image although its producer finished while the textures were collected");

            memory.uncollectable = true;
            resolver.reused.erase(0u);
            examine();
            const auto uncollected = find();
            Require(uncollected.fault == 0u && uncollected.slot != 0u && uncollected.slot != settled.slot, "a texture that could not be collected was taken as unchanged");
            resolver.producer = surface;
            examine();
            Require(find().fault != 0u, "a pending producer was missed for a texture that could not be collected");
            resolver.producer.reset();
            examine();
            Require(find().fault == 0u && find().slot != 0u, "a texture that could not be collected stayed refused after its producer cleared");
            Require(service.Find(neighborKey) == neighbor, "a texture without a producer that could be collected was resolved again");
            recorder.Sync();
        }
    }
    std::cout << "producers during collection: refused when they appear, resolved again when they finish, in the merged and the individual pass of a serve and a present\n";
}

void producerSettlesDuringServeTests(const Device& device) {
    Fixture fixture(device);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration(0u, 2u))};
    service.Serve(served, recorder);
    const auto first = fixture.Key(0u);
    const auto second = fixture.Key(1u);
    const auto initialSecond = service.Find(second);
    Require(service.Find(first).value().fault == 0u && initialSecond && initialSecond->fault == 0u, "both producer entries must initially resolve");
    fixture.resolver->producers = {fixture.resolver->Surface(0u), fixture.resolver->Surface(1u)};
    fixture.resolver->settleOnPrepare = true;
    service.Serve(served, recorder);
    Require(!fixture.resolver->settleOnPrepare && service.Find(first).value().fault != 0u, "the first key was not refused while its producer was pending at the scan");
    const auto settled = service.Find(second);
    Require(settled && settled->fault == 0u && fixture.table->Heap().Live(DescriptorHeap::Array::SampledImages, settled->slot), "a key whose producer settled during the serve was refused from the earlier scan");
    recorder.Sync();
    std::cout << "producer settled during a serve: a later key was rechecked instead of refused from the earlier scan\n";
}

void serveSubmitTests(const Device& device) {
    Fixture fixture(device, 64u, 64u);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> older{service.Register(fixture.Registration(0u, 10u))};
    service.Serve(older, recorder);
    Advance(recorder);
    const std::array<std::uint64_t, 1> idle{service.Register(fixture.Registration(100u, 10u))};
    service.Serve(idle, recorder);
    Advance(recorder);
    const auto grown = service.Register(fixture.Registration(200u, 16u));
    std::uint64_t submitted = 0;
    fixture.resolver->onCommit = [&] {
        static_cast<void>(recorder.Commands());
        recorder.Submit();
        submitted = recorder.OpenSerial();
    };
    const auto before = recorder.OpenSerial();
    const std::array<std::uint64_t, 2> both{older[0], grown};
    service.Serve(both, recorder);
    const auto counts = service.Totals();
    Require(submitted == before + 1u, "the resolver did not submit inside the serve");
    Require(counts.fullEvictions != 0u && counts.evicted != 0u, "the served tables did not overflow the key table");
    for (std::uint32_t record = 0; record < 10u; ++record) Require(service.Find(fixture.Key(record)).has_value(), "a submit inside a serve let eviction take a table served earlier in the same call");
    for (std::uint32_t record = 200u; record < 216u; ++record) Require(service.Find(fixture.Key(record)).has_value(), "the table being served lost an entry to eviction");
    std::uint32_t evictedIdle = 0;
    for (std::uint32_t record = 100u; record < 110u; ++record) evictedIdle += service.Find(fixture.Key(record)).has_value() ? 0u : 1u;
    Require(evictedIdle == counts.evicted, "eviction inside the serve took entries other than the idle table's");
    recorder.Sync();
    std::cout << "submit inside a serve: " << counts.evicted << " idle entries evicted, both tables of the serve kept\n";
}

void sampleRecords(Fixture& fixture, std::uint32_t first, std::uint32_t count) {
    auto* order = reinterpret_cast<std::uint32_t*>(fixture.indices->Bytes().data());
    for (std::uint32_t index = 0; index < Fixture::Records; ++index) order[index] = first + index % count;
}

std::uint32_t missingRecords(const Fixture& fixture, const TextureService& service, std::uint32_t first, std::uint32_t count) {
    std::uint32_t missing = 0;
    for (auto record = first; record < first + count; ++record) missing += service.Find(fixture.Key(record)).has_value() ? 0u : 1u;
    return missing;
}

std::uint32_t wrongTexels(const Fixture& fixture, const std::set<std::uint32_t>& present, std::uint32_t first, std::uint32_t count) {
    const auto* words = reinterpret_cast<const std::uint32_t*>(fixture.results->Bytes().data());
    std::uint32_t wrong = 0;
    for (std::uint32_t id = 0; id < Fixture::Records; ++id) {
        const auto record = first + ((id * 7u) & fixture.mask) % count;
        const auto& item = fixture.records[record];
        const auto want = present.contains(record) ? Images::Texel(item.image, record & 63u, (record >> 6u) & 63u) + (item.mode & 0xffu) : 0u;
        wrong += words[id] == want ? 0u : 1u;
    }
    return wrong;
}

void oversizedTableTests(const Device& device, bool submitInside) {
    Fixture fixture(device, 64u, 64u);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    constexpr std::uint32_t Oversized = 40u;
    constexpr std::uint32_t Limit = 32u;
    constexpr std::uint32_t Sampled = 12u;
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration(0u, Oversized))};
    const auto submitOnCommit = [&] {
        if (!submitInside) return;
        fixture.resolver->onCommit = [&] {
            static_cast<void>(recorder.Commands());
            recorder.Submit();
        };
    };
    const auto serveAndSample = [&](std::uint32_t first, std::uint32_t count) {
        submitOnCommit();
        service.Serve(served, recorder);
        fixture.resolver->onCommit = nullptr;
        Require(service.Totals().entries <= Limit, "a served table took the key table over its load limit");
        std::set<std::uint32_t> present;
        for (std::uint32_t record = 0; record < Oversized; ++record) {
            if (service.Find(fixture.Key(record)).has_value()) present.insert(record);
        }
        sampleRecords(fixture, first, count);
        fixture.Dispatch(recorder, 0x900u);
        recorder.Sync();
        Require(wrongTexels(fixture, present, first, count) == 0u, "a draw on a table larger than the key table read a texture that is not its record's");
    };
    serveAndSample(0u, Oversized);
    const auto first = service.Totals();
    Require(first.onDemandTables == 1u && first.entries != 0u, "a table larger than the key table was not served on demand");
    Require(first.created <= Limit + 1u, "one serve of an oversized table created and evicted the same table's entries in turn");
    for (std::uint32_t start = 0; start + Sampled <= Oversized; start += Sampled) {
        for (std::uint32_t pass = 0; pass < 3u; ++pass) serveAndSample(start, Sampled);
        Require(missingRecords(fixture, service, start, Sampled) == 0u, "the sampled records of an oversized table were not installed after they were missed");
        const auto created = service.Totals().created;
        serveAndSample(start, Sampled);
        Require(service.Totals().created == created, "an oversized table kept creating entries for records that were already installed");
    }
    for (std::uint32_t pass = 0; pass < 8u; ++pass) {
        const auto before = service.Totals();
        serveAndSample(0u, Oversized);
        const auto after = service.Totals();
        Require(after.created - before.created <= Oversized && after.onDemandTables == 1u, "sampling more records than fit did not stay bounded per serve");
    }
    std::cout << "oversized table" << (submitInside ? " with a submit inside the serve" : "") << ": " << Oversized << " records in a key table for " << Limit << ", served on demand, sampled records installed and kept\n";
}

void oversizedDrawTests(const Device& device, bool submitInside) {
    constexpr std::array<std::uint32_t, 3> Firsts{0u, 100u, 200u};
    constexpr std::array<std::uint32_t, 3> Sizes{12u, 8u, 28u};
    std::array<std::uint32_t, 3> sequence{0u, 1u, 2u};
    do {
        Fixture fixture(device, 64u, 64u);
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        TextureService::Options options;
        options.worker = false;
        TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        std::vector<std::uint64_t> served;
        for (const auto index : sequence) served.push_back(service.Register(fixture.Registration(Firsts[index], Sizes[index])));
        for (std::uint32_t pass = 0; pass < 3u; ++pass) {
            if (submitInside) {
                fixture.resolver->onCommit = [&] {
                    static_cast<void>(recorder.Commands());
                    recorder.Submit();
                };
            }
            service.Serve(served, recorder);
            fixture.resolver->onCommit = nullptr;
            const auto counts = service.Totals();
            Require(counts.entries <= 32u && counts.onDemandTables == 1u, "the tables of one draw that do not fit together did not leave only the largest to on-demand lookup");
            for (std::size_t index = 0; index < 2u; ++index) Require(missingRecords(fixture, service, Firsts[index], Sizes[index]) == 0u, "a table that fits lost keys to a larger table of the same draw");
            sampleRecords(fixture, Firsts[2] + pass, 6u);
            fixture.Dispatch(recorder, 0x910u);
            recorder.Sync();
        }
        service.Serve(served, recorder);
        Require(missingRecords(fixture, service, Firsts[2] + 2u, 6u) == 0u, "the sampled records of the largest table were not installed after they were missed");
        recorder.Sync();
    } while (std::next_permutation(sequence.begin(), sequence.end()));
    std::cout << "oversized draw" << (submitInside ? " with a submit inside the serve" : "") << ": three tables in every order, the two smaller ones kept whole, the largest served on demand\n";
}

void sampledKeysTests(const Device& device) {
    Fixture fixture(device, 64u, 64u);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    constexpr std::uint32_t First = 32u;
    constexpr std::uint32_t Sampled = 8u;
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto large = service.Register(fixture.Registration(0u, 40u));
    const auto earlier = service.Register(fixture.Registration(100u, 14u));
    const auto later = service.Register(fixture.Registration(200u, 14u));
    const std::array<std::uint64_t, 1> alone{large};
    service.Serve(alone, recorder);
    Require(missingRecords(fixture, service, First, Sampled) == Sampled, "the records to sample were already installed");
    for (std::uint32_t pass = 0; pass < 3u; ++pass) {
        service.Serve(alone, recorder);
        sampleRecords(fixture, First, Sampled);
        fixture.Dispatch(recorder, 0x930u);
        recorder.Sync();
    }
    service.Serve(alone, recorder);
    Require(missingRecords(fixture, service, First, Sampled) == 0u, "the sampled records of the large table were not installed");
    const auto batch = recorder.OpenSerial();
    const std::array<std::uint64_t, 2> first{large, earlier};
    const std::array<std::uint64_t, 2> second{later, large};
    service.Serve(first, recorder);
    service.Serve(second, recorder);
    Require(recorder.OpenSerial() == batch && missingRecords(fixture, service, 200u, 14u) == 0u, "the later table was not served whole in the same batch");
    Require(missingRecords(fixture, service, 100u, 14u) != 0u, "the later table did not need room");
    Require(missingRecords(fixture, service, First, Sampled) == 0u, "keys a shader had missed were evicted while keys no served table reads were left");
    recorder.Sync();
    std::cout << "table served on demand: its missed keys kept while other tables of the batch took the room of keys no draw missed\n";
}

void rewrittenInBatchTests(const Device& device) {
    Fixture fixture(device, 64u, 64u);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    constexpr std::uint32_t Rewritten = 20u;
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration(0u, Rewritten))};
    const auto batch = recorder.OpenSerial();
    for (std::uint32_t pass = 0; pass < 6u; ++pass) {
        for (std::uint32_t record = 0; record < Rewritten; ++record) {
            fixture.records[record].salt = 500000u + pass * Rewritten + record;
            fixture.write(record, true);
        }
        service.Serve(served, recorder);
        Require(missingRecords(fixture, service, 0u, Rewritten) == 0u, "a table rewritten within one batch was not served whole");
    }
    const auto counts = service.Totals();
    Require(recorder.OpenSerial() == batch, "the rewritten table's serves did not share one batch");
    Require(counts.onDemandTables == 0u && counts.evicted != 0u, "a table that fits was not primed whole after the keys of its former records were retired");
    recorder.Sync();
    std::cout << "table rewritten within one batch: " << counts.evicted << " keys of former records retired, the table kept whole\n";
}

void oversizedWorkerTests(const Device& device) {
    Fixture fixture(device, 64u, 64u);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, TextureService::Options{});
    const std::array<std::uint64_t, 1> large{service.Register(fixture.Registration(0u, 40u))};
    Require(service.WaitPrimed(large[0], 5000u), "the worker kept priming a table that does not fit the key table");
    const std::array<std::uint64_t, 1> small{service.Register(fixture.Registration(100u, 10u))};
    Require(service.WaitPrimed(small[0], 5000u), "a table that does not fit kept the worker from the next table");
    const auto primed = service.Totals();
    Require(primed.entries <= 32u && primed.onDemandTables == 0u && primed.queued == 0u, "the worker left keys queued for a full key table");
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    service.Serve(small, recorder);
    Require(missingRecords(fixture, service, 100u, 10u) == 0u, "a table the worker could not prime was not completed when it was served");
    service.Serve(large, recorder);
    Require(service.Totals().onDemandTables == 1u, "a table larger than the key table was not served on demand after the worker gave up priming it");
    recorder.Sync();
    gpu.unlock();
    service.StopAndJoinWorker();
    gpu.lock();
    std::cout << "worker with a full key table: priming given up without a retry loop, the small table completed when served\n";
}

void fullPresentTests(const Device& device) {
    Fixture fixture(device, 64u, 64u);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration(0u, 32u))};
    service.Serve(served, recorder);
    sampleRecords(fixture, 1000u, 50u);
    fixture.Dispatch(recorder, 0x920u);
    recorder.Sync();
    service.Serve(served, recorder);
    service.AfterPresentWait(recorder, 0u);
    service.AfterPresentWait(recorder, 0u);
    Require(service.Totals().queued == 50u, "misses that do not fit were dropped at presentation");
    Require(fixture.table->Heap().PendingReleases() == 0u, "a miss that does not fit took a heap slot until the batch completes");
    service.Serve(served, recorder);
    Require(missingRecords(fixture, service, 0u, 32u) == 0u, "presentation with a full key table took keys from the served table");
    recorder.Sync();
    std::cout << "presentation with a full key table: 50 misses kept waiting, the served table kept whole\n";
}

void fullHeapMissTests(const Device& device) {
    Fixture fixture(device, 64u, 64u, BindlessTable::DefaultRingCapacity, 4u);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.lazy = true;
    options.worker = false;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration())};
    const auto sample = [&](std::uint32_t first, std::uint32_t count) {
        service.Serve(served, recorder);
        std::set<std::uint32_t> present;
        for (auto record = first; record < first + count; ++record) {
            if (service.Find(fixture.Key(record)).has_value()) present.insert(record);
        }
        sampleRecords(fixture, first, count);
        fixture.Dispatch(recorder, 0x950u);
        recorder.Sync();
        Require(wrongTexels(fixture, present, first, count) == 0u, "a draw under a full heap read a texture that is not its record's");
    };
    sample(0u, 3u);
    service.AfterPresentWait(recorder, 0u);
    Require(missingRecords(fixture, service, 0u, 3u) == 0u, "the first misses did not fill the heap");
    sample(10u, 4u);
    const auto before = service.Totals();
    service.AfterPresentWait(recorder, 0u);
    const auto after = service.Totals();
    Require(after.created - before.created == 3u && after.evicted - before.evicted == 3u && after.queued == 1u, "a missed key took the slot of one installed for the same batch instead of waiting");
    Require(missingRecords(fixture, service, 10u, 4u) == 1u, "the misses that fit a full heap were not all installed");
    recorder.Sync();
    std::cout << "misses in a full heap: 3 idle images retired for 3 of 4 misses, the fourth kept waiting\n";
}

void fullTableAndHeapTests(const Device& device) {
    Fixture fixture(device, 64u, 64u, BindlessTable::DefaultRingCapacity, 9u);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    constexpr std::uint32_t Oversized = 40u;
    constexpr std::uint32_t Sampled = 6u;
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> large{service.Register(fixture.Registration(0u, Oversized))};
    const auto rewrite = [&](std::uint32_t pass) {
        for (std::uint32_t record = 0; record < Oversized; ++record) {
            fixture.records[record] = {(pass * 8u + record % 8u) % DistinctImages, record, 700000u + pass * Oversized + record, true};
            fixture.write(record, true);
        }
    };
    for (std::uint32_t pass = 0; pass < 4u; ++pass) {
        rewrite(pass);
        for (std::uint32_t draw = 0; draw < 6u; ++draw) {
            service.Serve(large, recorder);
            std::set<std::uint32_t> present;
            for (std::uint32_t record = 0; record < Oversized; ++record) {
                if (service.Find(fixture.Key(record)).has_value()) present.insert(record);
            }
            sampleRecords(fixture, draw % 2u, Sampled);
            fixture.Dispatch(recorder, 0x960u);
            if (draw % 2u == 1u) {
                recorder.Sync();
                Require(wrongTexels(fixture, present, draw % 2u, Sampled) == 0u, "a table over both limits read a texture that is not its record's");
                service.AfterPresentWait(recorder, 0u);
            }
        }
        service.Serve(large, recorder);
        Require(missingRecords(fixture, service, 1u, Sampled) == 0u, "the sampled records of a table over both limits were not installed after they were missed");
    }
    const auto counts = service.Totals();
    Require(counts.onDemandTables == 1u && counts.entries <= 32u && counts.imageSlots <= 8u, "a table over both limits did not stay within them");
    recorder.Sync();
    std::cout << "full key table and full heap: 40 records rewritten 4 times over 32 keys and 8 images, served on demand\n";
}

void fullKeyTableTests(const Device& device) {
    fullTests(device);
    crowdedTests(device);
    servingTests(device);
    rewrittenServedTablesTests(device);
    pendingMissTests(device);
    fittingMissTests(device);
    mixedMissBatchTests(device);
    serveSubmitTests(device);
    for (const bool submitInside : {false, true}) {
        oversizedTableTests(device, submitInside);
        oversizedDrawTests(device, submitInside);
    }
    sampledKeysTests(device);
    rewrittenInBatchTests(device);
    oversizedWorkerTests(device);
    fullPresentTests(device);
    fullHeapMissTests(device);
    fullTableAndHeapTests(device);
}

void perUseTests(const Device& device) {
    Fixture fixture(device);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    fixture.resolver->dcc = {5u, 70u, 80u};
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> first{service.Register(fixture.Registration(0u, 64u))};
    const std::array<std::uint64_t, 1> second{service.Register(fixture.Registration(64u, 64u))};
    service.Serve(first, recorder);
    service.Serve(second, recorder);
    const auto served = [&](std::span<const std::uint64_t> tables, bool resolvedOnlyRefreshes = true) {
        const auto before = service.Totals();
        const auto commits = fixture.resolver->commits.load();
        service.Serve(tables, recorder);
        const auto after = service.Totals();
        Require(after.refreshed - before.refreshed == after.dccRefreshed - before.dccRefreshed, "a per-use refresh of a DCC entry was not counted as one");
        Require(!resolvedOnlyRefreshes || fixture.resolver->commits.load() - commits == after.refreshed - before.refreshed, "a per-use refresh did not resolve its entry again");
        return after.dccRefreshed - before.dccRefreshed;
    };
    Require(served(first) == 1u, "serving the first table did not refresh exactly its DCC entry");
    Require(served(second) == 2u, "serving the second table did not refresh exactly its two DCC entries");
    const std::array<std::uint64_t, 2> both{first[0], second[0]};
    Require(served(both) == 3u, "serving both tables did not refresh each DCC entry once");
    fixture.records[5].image = 6u;
    fixture.write(5u, true);
    Require(served(first, false) == 0u, "a rewritten record kept its old DCC entry in the table's refresh list");
    Advance(recorder);
    Present(service, recorder);
    recorder.Sync();
    std::cout << "per-use refresh: DCC entries re-resolved for the tables being served only (1, 2, 3 of 3), none after the record moved off its DCC surface\n";
}

void perUseGainTests(const Device& device) {
    Fixture fixture(device);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration(0u, 16u))};
    service.Serve(served, recorder);
    const auto image = fixture.records[5].image;
    Require(service.Find(fixture.Key(5u)).has_value(), "the table was not primed");
    fixture.resolver->dcc = {image};
    fixture.memory->Touch(fixture.resolver->Surface(image), TextureService::PageBytes);
    const auto beforeReprove = service.Totals();
    service.Serve(served, recorder);
    const auto afterReprove = service.Totals();
    Require(afterReprove.servedStale - beforeReprove.servedStale >= 1u, "the changed surface was not re-proved");
    const auto beforeServe = service.Totals();
    service.Serve(served, recorder);
    const auto afterServe = service.Totals();
    recorder.Sync();
    Require(afterServe.dccRefreshed - beforeServe.dccRefreshed >= 1u, "an entry that became per-use when it was re-proved with the same view was not refreshed per use");
    std::cout << "per-use gain: an entry re-proved as per-use with the same view is refreshed at the next serve\n";
}

void descriptorReuseTests(const Device& device) {
    Fixture fixture(device);
    BindlessTable table(fixture.context, DescriptorHeap::Capacities{2u, 2u, 2u}, 64u, 64u);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    TextureService service(table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());

    const std::array<std::uint64_t, 1> first{service.Register(fixture.Registration(0u, 1u))};
    const std::array<std::uint64_t, 1> second{service.Register(fixture.Registration(1u, 1u))};
    service.Serve(first, recorder);
    const auto old = service.Find(fixture.Key(0u));
    Require(old.has_value() && old->slot != 0u, "the first image did not claim the usable heap slot");

    fixture.memory->Unmap(fixture.resolver->Surface(0u), TextureService::PageBytes);
    service.Revalidate(recorder);
    Require(table.Heap().PendingReleases() == 1u, "the first image slot was not pending release");
    Advance(recorder);
    recorder.Sync();
    Require(table.Heap().PendingReleases() == 1u, "publishing collected the retired slot before retry");

    service.Serve(second, recorder);
    const auto current = service.Find(fixture.Key(1u));
    Require(current.has_value() && Abi::SlotIndex(current->slot) == Abi::SlotIndex(old->slot) &&
            Abi::SlotGeneration(current->slot) != Abi::SlotGeneration(old->slot),
            "admission did not reuse the completed descriptor slot with a new generation");
    recorder.Sync();
}

void budgetTests(const Device& device) {
    Fixture fixture(device);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    options.budgetBytes = 16u * TextureService::PageBytes;
    options.idleSubmits = 1u;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    const std::array<std::uint64_t, 1> older{service.Register(fixture.Registration(0u, 28u))};
    service.Serve(older, recorder);
    Advance(recorder);
    const std::array<std::uint64_t, 1> newer{service.Register(fixture.Registration(28u, 12u))};
    service.Serve(newer, recorder);
    Require(service.Totals().pinnedBytes == 40u * TextureService::PageBytes, "pinned bytes do not count one surface per image");
    service.Revalidate(recorder);
    Require(service.Totals().evicted == 0u, "entries used by the open batch were evicted");
    Advance(recorder);
    Advance(recorder);
    service.Revalidate(recorder);
    const auto counts = service.Totals();
    Require(counts.evicted == 28u && counts.pinnedBytes == 12u * TextureService::PageBytes, "budget eviction did not drop the oldest idle entries down to three quarters of the budget: " + std::to_string(counts.evicted) + " evicted, " + std::to_string(counts.pinnedBytes) + " bytes pinned");
    for (std::uint32_t record = 0; record < 40u; ++record) Require(service.Find(fixture.Key(record)).has_value() == (record >= 28u), "budget eviction did not keep the 12 most recently served entries");
    const auto pending = fixture.table->Heap().PendingReleases();
    recorder.Sync();
    service.Publish(recorder);
    recorder.Sync();
    Require(pending != 0u && fixture.table->Heap().PendingReleases() == 0u, "evicted slots were not freed after their retire serial");
    std::cout << "budget eviction: " << counts.evicted << " idle entries evicted to " << counts.pinnedBytes / TextureService::PageBytes << " pinned surfaces\n";
}

void liveBudgetTests(const Device& device) {
    Fixture fixture(device);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    std::uint64_t live = 64u * TextureService::PageBytes;
    TextureService::Options options;
    options.worker = false;
    options.budgetBytes = 8u * TextureService::PageBytes;
    options.budgetSource = [&live] { return live; };
    options.idleSubmits = 1u;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    const std::array<std::uint64_t, 1> older{service.Register(fixture.Registration(0u, 28u))};
    service.Serve(older, recorder);
    Advance(recorder);
    const std::array<std::uint64_t, 1> newer{service.Register(fixture.Registration(28u, 12u))};
    service.Serve(newer, recorder);
    Advance(recorder);
    Advance(recorder);
    service.Revalidate(recorder);
    auto counts = service.Totals();
    Require(counts.evicted == 0u && counts.budgetBytes == 64u * TextureService::PageBytes, "idle entries under the live budget were evicted by the fixed fallback budget: " + std::to_string(counts.evicted) + " evicted, budget " + std::to_string(counts.budgetBytes));
    live = 16u * TextureService::PageBytes;
    service.Revalidate(recorder);
    counts = service.Totals();
    Require(counts.evicted == 28u && counts.pinnedBytes == 12u * TextureService::PageBytes && counts.budgetBytes == live, "a smaller live budget did not evict the oldest idle entries down to three quarters of it: " + std::to_string(counts.evicted) + " evicted, " + std::to_string(counts.pinnedBytes) + " bytes pinned");
    for (std::uint32_t record = 0; record < 40u; ++record) Require(service.Find(fixture.Key(record)).has_value() == (record >= 28u), "a smaller live budget did not keep the 12 most recently served entries");
    live = 0u;
    service.Revalidate(recorder);
    Require(service.Totals().budgetBytes == 16u * TextureService::PageBytes, "a live budget source with no reading did not keep the last budget");
    recorder.Sync();
    service.Publish(recorder);
    recorder.Sync();
    std::cout << "live budget: nothing evicted under 64 surfaces, " << counts.evicted << " idle entries evicted when it fell to 16\n";
}

void deviceRoomTests(const Device& device) {
    Fixture fixture(device);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    const std::uint64_t page = TextureService::PageBytes;
    TextureService::DeviceRoom room{8ull << 30u, 20ull << 30u};
    TextureService::Options options;
    options.worker = false;
    options.budgetBytes = 32u * page;
    options.budgetSource = [page] { return 32u * page; };
    options.deviceRoomSource = [&room] { return room; };
    options.idleSubmits = 1u;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    const std::array<std::uint64_t, 1> older{service.Register(fixture.Registration(0u, 28u))};
    service.Serve(older, recorder);
    Advance(recorder);
    const std::array<std::uint64_t, 1> newer{service.Register(fixture.Registration(28u, 12u))};
    service.Serve(newer, recorder);
    Advance(recorder);
    Advance(recorder);
    const auto check = [&](std::uint64_t free, std::uint64_t evicted, std::uint64_t pinned, const char* what) {
        room.free = free;
        service.Revalidate(recorder);
        const auto counts = service.Totals();
        Require(counts.evicted == evicted && counts.pinnedBytes == pinned * page, std::string(what) + ": " + std::to_string(counts.evicted) + " evicted, " + std::to_string(counts.pinnedBytes / page) + " surfaces pinned");
    };
    check(8ull << 30u, 0u, 40u, "idle entries over the fallback budget were dropped while the device had 8 GiB free");
    check(1ull << 30u, 16u, 24u, "1 GiB free did not drop the oldest idle entries down to three quarters of the fallback budget");
    check(1ull << 30u, 16u, 24u, "a second check with 1 GiB free dropped entries under the fallback budget");
    check(3ull << 30u, 16u, 24u, "3 GiB free dropped entries under the fallback budget after free memory fell under 2 GiB");
    check(4ull << 30u, 16u, 24u, "idle entries were dropped after more than 3.5 GiB was free again");
    check(3ull << 30u, 16u, 24u, "idle entries were dropped with 3 GiB free before free memory fell under 2 GiB again");
    for (std::uint32_t record = 28u; record < 40u; ++record) Require(service.Find(fixture.Key(record)).has_value(), "low device memory dropped a more recently served entry before the older ones");
    recorder.Sync();
    service.Publish(recorder);
    recorder.Sync();
    std::cout << "device room: nothing dropped with 8 GiB free, 16 idle entries dropped to the fallback budget at 1 GiB free and none at the next checks\n";
}

void deviceRoomFloorTests(const Device& device) {
    Fixture fixture(device);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    const std::uint64_t page = TextureService::PageBytes;
    const std::uint64_t fallback = 64u * page;
    TextureService::DeviceRoom room{1ull << 30u, 20ull << 30u};
    TextureService::Options options;
    options.worker = false;
    options.budgetBytes = fallback;
    options.budgetSource = [fallback] { return fallback; };
    options.deviceRoomSource = [&room] { return room; };
    options.idleSubmits = 1u;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    const std::array<std::uint64_t, 1> older{service.Register(fixture.Registration(0u, 28u))};
    service.Serve(older, recorder);
    Advance(recorder);
    const std::array<std::uint64_t, 1> newer{service.Register(fixture.Registration(28u, 12u))};
    service.Serve(newer, recorder);
    Advance(recorder);
    Advance(recorder);
    const auto check = [&](std::uint64_t freeMib, std::uint64_t budgetMib, bool atFallback, const char* what) {
        room.free = freeMib << 20u;
        room.budget = budgetMib << 20u;
        service.Revalidate(recorder);
        const auto counts = service.Totals();
        Require(counts.evicted == 0u && counts.pinnedBytes == 40u * page && (counts.budgetBytes == fallback) == atFallback, std::string(what) + ": " + std::to_string(counts.evicted) + " evicted, " + std::to_string(counts.pinnedBytes / page) + " surfaces pinned, budget " + std::to_string(counts.budgetBytes / page) + " surfaces");
    };
    for (int round = 0; round < 3; ++round) check(1024u, 20480u, true, "low device memory dropped idle entries of a table under the fallback budget");
    check(4096u, 20480u, false, "4 GiB free of 20 GiB did not leave the low memory state");
    check(600u, 2048u, false, "600 MiB free of a 2 GiB budget counted as low");
    check(400u, 2048u, true, "400 MiB free of a 2 GiB budget did not count as low");
    check(900u, 2048u, true, "900 MiB free of a 2 GiB budget left the low memory state before half the budget was free");
    check(1100u, 2048u, false, "1100 MiB free of a 2 GiB budget did not leave the low memory state");
    recorder.Sync();
    service.Publish(recorder);
    recorder.Sync();
    std::cout << "device room floor: a table under the fallback budget kept at 1 GiB free; on a 2 GiB budget memory is low under 512 MiB free and again plenty over 1 GiB\n";
}

void allocationEvictionTests(const Device& device) {
    Fixture fixture(device);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    options.idleSubmits = 1u;
    options.budgetBytes = 16u * TextureService::PageBytes;
    options.deviceRoomSource = [] { return TextureService::DeviceRoom{8ull << 30u, 20ull << 30u}; };
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> older{service.Register(fixture.Registration(0u, 28u))};
    service.Serve(older, recorder);
    Advance(recorder);
    Advance(recorder);
    fixture.resolver->failImage = fixture.records[28].image;
    fixture.resolver->failCommits = 1u;
    const std::array<std::uint64_t, 1> newer{service.Register(fixture.Registration(28u, 12u))};
    service.Serve(newer, recorder);
    const auto failed = service.Totals();
    Require(fixture.resolver->failCommits == 0u, "the fixture did not fail the allocation");
    Require(failed.evicted != 0u && failed.pinnedBytes < 40u * TextureService::PageBytes, "a failed texture allocation did not drop idle entries: " + std::to_string(failed.evicted) + " evicted, " + std::to_string(failed.pinnedBytes / TextureService::PageBytes) + " surfaces pinned");
    service.Serve(newer, recorder);
    for (std::uint32_t record = 28u; record < 40u; ++record) {
        const auto found = service.Find(fixture.Key(record));
        Require(found && found->fault == 0u, "the served table was not complete after the failed allocation was tried again");
    }
    std::uint32_t keptOlder = 0;
    for (std::uint32_t record = 0; record < 28u; ++record) keptOlder += service.Find(fixture.Key(record)).has_value() ? 1u : 0u;
    Require(keptOlder + failed.evicted == 28u, "the failed allocation dropped entries other than the idle table's");
    recorder.Sync();
    std::cout << "allocation failure: " << failed.evicted << " idle entries dropped, the served table complete on its next serve\n";
}

void allocationRepeatTests(const Device& device) {
    Fixture fixture(device);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    const std::uint64_t page = TextureService::PageBytes;
    TextureService::Options options;
    options.worker = false;
    options.idleSubmits = 1u;
    options.budgetBytes = 16u * page;
    options.deviceRoomSource = [] { return TextureService::DeviceRoom{8ull << 30u, 20ull << 30u}; };
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> older{service.Register(fixture.Registration(0u, 28u))};
    service.Serve(older, recorder);
    Advance(recorder);
    Advance(recorder);
    fixture.resolver->failImage = fixture.records[28].image;
    fixture.resolver->failCommits = 2u;
    const std::array<std::uint64_t, 1> newer{service.Register(fixture.Registration(28u, 1u))};
    service.Serve(newer, recorder);
    const auto failed = service.Totals();
    Require(fixture.resolver->failCommits == 0u, "the fixture did not fail the allocation twice");
    Require(failed.evicted == 12u && failed.pinnedBytes == 16u * page, "a texture that failed twice in one serve did not drop the oldest idle entries once, down to the floor of 16 surfaces: " + std::to_string(failed.evicted) + " evicted, " + std::to_string(failed.pinnedBytes / page) + " surfaces pinned");
    Advance(recorder);
    fixture.resolver->failImage = fixture.records[29].image;
    fixture.resolver->failCommits = 1u;
    const std::array<std::uint64_t, 1> later{service.Register(fixture.Registration(29u, 1u))};
    service.Serve(later, recorder);
    Require(fixture.resolver->failCommits == 0u, "the fixture did not fail the allocation at the floor");
    const auto floor = service.Totals();
    Require(floor.evicted == failed.evicted, "a failed allocation at the floor dropped more entries while the GPU hold still kept the dropped textures: " + std::to_string(floor.evicted - failed.evicted) + " more evicted");
    service.Serve(newer, recorder);
    service.Serve(later, recorder);
    for (std::uint32_t record = 28u; record < 30u; ++record) {
        const auto found = service.Find(fixture.Key(record));
        Require(found && found->fault == 0u, "a texture was missing after its failed allocation was tried again");
    }
    recorder.Sync();
    std::cout << "allocation failure, repeat: two failures in one serve dropped " << failed.evicted << " idle entries once, down to the floor of 16 surfaces, and a failure at the floor, while the GPU hold still kept the dropped textures, dropped none\n";
}

void allocationReachableTests(const Device& device) {
    Fixture fixture(device);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    const std::uint64_t page = TextureService::PageBytes;
    TextureService::Options options;
    options.worker = false;
    options.idleSubmits = 1u;
    options.budgetBytes = 16u * page;
    options.deviceRoomSource = [] { return TextureService::DeviceRoom{8ull << 30u, 20ull << 30u}; };
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> older{service.Register(fixture.Registration(0u, 12u))};
    service.Serve(older, recorder);
    Advance(recorder);
    const auto drawn = service.Register(fixture.Registration(12u, 16u));
    const std::array<std::uint64_t, 1> drawnOnly{drawn};
    service.Serve(drawnOnly, recorder);
    std::vector<Table::Key> derived;
    for (std::uint32_t record = 12u; record < 28u; ++record) {
        fixture.records[record].image = record + 28u;
        fixture.write(record, false);
        derived.push_back(fixture.Key(record));
    }
    sampleRecords(fixture, 12u, 16u);
    fixture.Dispatch(recorder, 0xa00u);
    Advance(recorder);
    recorder.Sync();
    service.Serve(drawnOnly, recorder);
    const auto reached = [&] { return static_cast<std::uint32_t>(std::ranges::count_if(derived, [&](const Table::Key& key) { return service.Find(key).has_value(); })); };
    Require(reached() == 16u && service.Totals().pinnedBytes == 44u * page, "the GPU misses of the served table did not make its 16 rewritten records resident: " + std::to_string(reached()) + " resident, " + std::to_string(service.Totals().pinnedBytes / page) + " surfaces pinned");
    Advance(recorder);
    Advance(recorder);
    fixture.resolver->failImage = fixture.records[60].image;
    fixture.resolver->failCommits = 1u;
    const auto fresh = service.Register(fixture.Registration(60u, 1u));
    const std::array<std::uint64_t, 2> withFresh{drawn, fresh};
    service.Serve(withFresh, recorder);
    Require(fixture.resolver->failCommits == 0u, "the fixture did not fail the allocation");
    const auto failed = service.Totals();
    Require(failed.evicted == 12u && reached() == 16u, "a failed allocation dropped textures the served table still reaches through misses after the unserved table's idle entries went: " + std::to_string(failed.evicted) + " evicted, " + std::to_string(reached()) + " of 16 reached through misses kept");
    Advance(recorder);
    fixture.resolver->failImage = fixture.records[61].image;
    fixture.resolver->failCommits = 1u;
    const auto later = service.Register(fixture.Registration(61u, 1u));
    const std::array<std::uint64_t, 3> withLater{drawn, fresh, later};
    service.Serve(withLater, recorder);
    Require(fixture.resolver->failCommits == 0u, "the fixture did not fail the second allocation");
    const auto last = service.Totals();
    Require(last.evicted == failed.evicted + 1u && reached() == 15u, "a failed allocation with only textures reached through misses left idle did not drop exactly one of them: " + std::to_string(last.evicted - failed.evicted) + " evicted, " + std::to_string(reached()) + " of 16 kept");
    service.Serve(withLater, recorder);
    for (const auto record : {60u, 61u}) {
        const auto found = service.Find(fixture.Key(record));
        Require(found && found->fault == 0u, "a texture was missing after its failed allocation was tried again");
    }
    recorder.Sync();
    std::cout << "allocation failure, reachable: " << failed.evicted << " idle entries of an unserved table dropped and the 16 textures the served table reaches through misses kept; with only those left, a failure dropped " << (last.evicted - failed.evicted) << "\n";
}

void allocationIdleTests(const Device& device) {
    Fixture fixture(device);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    options.idleSubmits = 4u;
    options.budgetBytes = 16u * TextureService::PageBytes;
    options.deviceRoomSource = [] { return TextureService::DeviceRoom{8ull << 30u, 20ull << 30u}; };
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    for (int submit = 0; submit < 4; ++submit) Advance(recorder);
    const std::array<std::uint64_t, 1> older{service.Register(fixture.Registration(0u, 28u))};
    service.Serve(older, recorder);
    Advance(recorder);
    Advance(recorder);
    fixture.resolver->failImage = fixture.records[28].image;
    fixture.resolver->failCommits = 1u;
    const std::array<std::uint64_t, 1> newer{service.Register(fixture.Registration(28u, 12u))};
    service.Serve(newer, recorder);
    Require(fixture.resolver->failCommits == 0u, "the fixture did not fail the allocation");
    Require(service.Totals().evicted == 0u, "a failed texture allocation dropped entries used within the idle interval: " + std::to_string(service.Totals().evicted) + " evicted");
    for (int submit = 0; submit < 4; ++submit) Advance(recorder);
    recorder.Sync();
    fixture.resolver->failImage = fixture.records[40].image;
    fixture.resolver->failCommits = 1u;
    const std::array<std::uint64_t, 1> later{service.Register(fixture.Registration(40u, 1u))};
    service.Serve(later, recorder);
    Require(fixture.resolver->failCommits == 0u, "the fixture did not fail the second allocation");
    const auto evicted = service.Totals().evicted;
    Require(evicted != 0u, "a failed texture allocation dropped no entry idle for longer than the idle interval");
    service.Serve(newer, recorder);
    service.Serve(later, recorder);
    for (std::uint32_t record = 28u; record < 41u; ++record) {
        const auto found = service.Find(fixture.Key(record));
        Require(found && found->fault == 0u, "a served table was not complete after its failed allocation was tried again");
    }
    recorder.Sync();
    std::cout << "allocation failure, idle interval: nothing dropped 2 submits after the last use, " << evicted << " idle entries dropped after 6\n";
}

void allocationFloorTests(const Device& device) {
    Fixture fixture(device);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    const std::uint64_t page = TextureService::PageBytes;
    const std::uint64_t floor = 79u * page / 2u;
    TextureService::Options options;
    options.worker = false;
    options.idleSubmits = 1u;
    options.budgetBytes = floor;
    options.budgetSource = [floor] { return floor; };
    options.deviceRoomSource = [] { return TextureService::DeviceRoom{8ull << 30u, 20ull << 30u}; };
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 2> held{service.Register(fixture.Registration(0u, 28u)), service.Register(fixture.Registration(28u, 12u))};
    service.Serve(held, recorder);
    Advance(recorder);
    Advance(recorder);
    fixture.resolver->failImage = fixture.records[40].image;
    fixture.resolver->failCommits = 1u;
    const std::array<std::uint64_t, 1> newer{service.Register(fixture.Registration(40u, 1u))};
    service.Serve(newer, recorder);
    Require(fixture.resolver->failCommits == 0u, "the fixture did not fail the allocation");
    const auto counts = service.Totals();
    Require(counts.evicted == 0u && counts.pinnedBytes >= 40u * page, "a failed texture allocation dropped a texture that took the table under half the sampled texture budget: " + std::to_string(counts.evicted) + " evicted, " + std::to_string(counts.pinnedBytes / page) + " surfaces pinned");
    service.Serve(newer, recorder);
    const auto found = service.Find(fixture.Key(40u));
    Require(found && found->fault == 0u, "the texture was missing after the failed allocation was tried again");
    recorder.Sync();
    std::cout << "allocation failure, floor: 40 surfaces held over a floor of 39.5, no whole texture dropped under it\n";
}

void allocationServeTests(const Device& device) {
    Fixture fixture(device);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    options.idleSubmits = 1u;
    options.budgetBytes = 16u * TextureService::PageBytes;
    options.deviceRoomSource = [] { return TextureService::DeviceRoom{8ull << 30u, 20ull << 30u}; };
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto older = service.Register(fixture.Registration(0u, 28u));
    const std::array<std::uint64_t, 1> first{older};
    service.Serve(first, recorder);
    Advance(recorder);
    Advance(recorder);
    fixture.resolver->onCommit = [&recorder] {
        Advance(recorder);
        Advance(recorder);
    };
    fixture.resolver->failImage = fixture.records[29].image;
    fixture.resolver->failCommits = 1u;
    const std::array<std::uint64_t, 2> both{older, service.Register(fixture.Registration(28u, 2u))};
    service.Serve(both, recorder);
    Require(fixture.resolver->onCommit == nullptr, "the fixture did not submit during the serve");
    Require(fixture.resolver->failCommits == 0u, "the fixture did not fail the allocation");
    const auto evicted = service.Totals().evicted;
    Require(evicted == 0u, "a texture allocation that failed after two submits in its serve dropped entries of a table served in the same call: " + std::to_string(evicted) + " evicted");
    for (std::uint32_t record = 0u; record < 30u; ++record) {
        const auto found = service.Find(fixture.Key(record));
        Require(found && found->fault == 0u, "a table served with a failed allocation was not complete after the serve");
    }
    recorder.Sync();
    std::cout << "allocation failure, serve: two submits inside the serve, no entry of its tables dropped\n";
}

void allocationGrowthTests(const Device& device) {
    Fixture fixture(device);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    const std::uint64_t page = TextureService::PageBytes;
    const std::uint64_t floor = 79u * page / 2u;
    TextureService::Options options;
    options.worker = false;
    options.idleSubmits = 1u;
    options.budgetBytes = floor;
    options.budgetSource = [floor] { return floor; };
    options.deviceRoomSource = [] { return TextureService::DeviceRoom{8ull << 30u, 20ull << 30u}; };
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 2> held{service.Register(fixture.Registration(0u, 28u)), service.Register(fixture.Registration(28u, 12u))};
    service.Serve(held, recorder);
    Advance(recorder);
    Advance(recorder);
    fixture.resolver->failImage = fixture.records[40].image;
    fixture.resolver->failCommits = 2u;
    const std::array<std::uint64_t, 1> newer{service.Register(fixture.Registration(40u, 2u))};
    service.Serve(newer, recorder);
    if (fixture.resolver->failCommits != 0u) service.Serve(newer, recorder);
    Require(fixture.resolver->failCommits == 0u, "the fixture did not fail the allocation twice");
    const auto counts = service.Totals();
    Require(counts.evicted == 1u && counts.pinnedBytes >= floor, "a failed texture allocation that found nothing to drop over the floor kept the next failure from dropping the entry that another texture's commit had taken over the floor: " + std::to_string(counts.evicted) + " evicted, " + std::to_string(counts.pinnedBytes / page) + " surfaces pinned");
    service.Serve(newer, recorder);
    for (std::uint32_t record = 40u; record < 42u; ++record) {
        const auto found = service.Find(fixture.Key(record));
        Require(found && found->fault == 0u, "a texture was missing after its failed allocation was tried again");
    }
    recorder.Sync();
    std::cout << "allocation failure, growth: a scan that found nothing over the floor, then the next failure dropped " << counts.evicted << " entry once a commit took the table over the floor\n";
}

void allocationRetryTests(const Device& device) {
    Fixture fixture(device);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    options.idleSubmits = 1u;
    options.budgetBytes = 16u * TextureService::PageBytes;
    options.deviceRoomSource = [] { return TextureService::DeviceRoom{8ull << 30u, 20ull << 30u}; };
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> older{service.Register(fixture.Registration(0u, 28u))};
    service.Serve(older, recorder);
    Advance(recorder);
    Advance(recorder);
    fixture.resolver->failImage = fixture.records[28].image;
    fixture.resolver->failCommits = 1u;
    const std::array<std::uint64_t, 1> newer{service.Register(fixture.Registration(28u, 1u))};
    const auto before = fixture.resolver->prepares.load();
    service.Serve(newer, recorder);
    const auto prepares = fixture.resolver->prepares.load() - before;
    Require(fixture.resolver->failCommits == 0u && service.Totals().evicted != 0u, "the fixture did not fail the allocation and drop idle entries");
    const auto found = service.Find(fixture.Key(28u));
    Require(found && found->fault == 0u && found == fixture.table->Find(fixture.Key(28u)), "the texture was missing from the service or the shader's table after its queued retry");
    Require(prepares == 1u, "the served table prepared again a texture whose failed allocation already waited for its retry, after the drop: " + std::to_string(prepares) + " preparations for 1 texture");
    recorder.Sync();
    std::cout << "allocation failure, queued retry: the texture was prepared once and installed by its retry after the drop\n";
}

void workerRetirementTests(const Device& device) {
    Fixture fixture(device);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.budgetBytes = 2u * TextureService::PageBytes;
    options.idleSubmits = 1u;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration(0u, 4u))};
    Require(service.WaitPrimed(served[0], 60000u), "the service worker did not prime the table");
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    service.Serve(served, recorder);
    Advance(recorder);
    Advance(recorder);
    recorder.Sync();
    Recorder::FailNextOpensForTest(1u);
    bool failed = false;
    try {
        service.Revalidate(recorder);
    } catch (const std::bad_alloc&) {
        failed = true;
    }
    Recorder::FailNextOpensForTest(0u);
    Require(failed, "the fixture did not fail the budget eviction's retirement");
    std::vector<std::uint32_t> present;
    for (std::uint32_t record = 0; record < 4u; ++record) {
        if (service.Find(fixture.Key(record)).has_value()) present.push_back(record);
    }
    Require(present.size() == 3u, "the failed retirement did not stop after taking one entry: " + std::to_string(4u - present.size()) + " taken");
    const auto retired = service.Totals().retired;
    const auto again = service.Register(fixture.Registration(present.front(), 1u));
    gpu.unlock();
    const bool primed = service.WaitPrimed(again, 60000u);
    gpu.lock();
    Require(primed, "the service worker did not commit the new table");
    const auto finished = service.Totals().retired;
    Require(finished > retired, "the service worker committed a table while a retirement was still pending: " + std::to_string(finished - retired) + " entries retired");
    service.Serve(served, recorder);
    for (std::uint32_t record = 0; record < 4u; ++record) {
        const auto found = service.Find(fixture.Key(record));
        Require(found.has_value() && found == fixture.table->Find(fixture.Key(record)), "a key of the served table was missing after the worker finished a failed retirement and the table was served");
    }
    recorder.Sync();
    std::cout << "worker retirement: the service worker finished a failed retirement (" << finished - retired << " entries) before it committed a table\n";
}

void allocationCutoffTests(const Device& device) {
    Fixture fixture(device);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    options.idleSubmits = 1u;
    options.budgetBytes = 16u * TextureService::PageBytes;
    options.deviceRoomSource = [] { return TextureService::DeviceRoom{8ull << 30u, 20ull << 30u}; };
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> older{service.Register(fixture.Registration(0u, 28u))};
    service.Serve(older, recorder);
    Advance(recorder);
    fixture.resolver->onCommit = [&recorder] {
        Advance(recorder);
        Advance(recorder);
    };
    fixture.resolver->failImage = fixture.records[41].image;
    fixture.resolver->failCommits = 64u;
    const std::array<std::uint64_t, 1> newer{service.Register(fixture.Registration(40u, 2u))};
    service.Serve(newer, recorder);
    Require(fixture.resolver->onCommit == nullptr && fixture.resolver->failCommits < 64u, "the fixture did not submit and fail inside the serve");
    Require(service.Totals().evicted == 0u, "a failed allocation dropped entries used in the submit before the serve: " + std::to_string(service.Totals().evicted) + " evicted");
    const auto failures = fixture.resolver->failCommits;
    service.Publish(recorder);
    Require(fixture.resolver->failCommits < failures, "the fixture did not fail the allocation again after the serve");
    const auto evicted = service.Totals().evicted;
    Require(evicted != 0u, "a failed allocation after the serve dropped nothing: the scan that found nothing inside the serve, with the serve's idle cutoff, kept it from scanning with the later cutoff");
    fixture.resolver->failCommits = 0u;
    Advance(recorder);
    recorder.Sync();
    service.Serve(newer, recorder);
    for (std::uint32_t record = 40u; record < 42u; ++record) {
        const auto found = service.Find(fixture.Key(record));
        Require(found && found->fault == 0u, "a texture was missing after its failed allocation was tried again");
    }
    recorder.Sync();
    std::cout << "allocation failure, idle cutoff: nothing dropped inside the serve, " << evicted << " idle entries dropped by a failure after it\n";
}

void failedRetirementTests(const Device& device) {
    Fixture fixture(device);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    options.budgetBytes = 2u * TextureService::PageBytes;
    options.idleSubmits = 1u;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    auto* order = reinterpret_cast<std::uint32_t*>(fixture.indices->Bytes().data());
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration(0u, 4u))};
    service.Serve(served, recorder);
    Advance(recorder);
    Advance(recorder);
    recorder.Sync();
    Recorder::FailNextOpensForTest(1u);
    bool failed = false;
    try {
        service.Revalidate(recorder);
    } catch (const std::bad_alloc&) {
        failed = true;
    }
    Recorder::FailNextOpensForTest(0u);
    Require(failed, "the fixture did not fail the budget eviction's retirement");
    std::vector<std::uint32_t> taken;
    for (std::uint32_t record = 0; record < 4u; ++record) {
        if (!service.Find(fixture.Key(record)).has_value()) taken.push_back(record);
    }
    Require(taken.size() == 1u, "the failed retirement did not stop after taking one entry: " + std::to_string(taken.size()) + " taken");
    const auto key = fixture.Key(taken.front());
    fixture.table->ForgetReportedMisses();
    std::fill_n(order, Fixture::Records, taken.front());
    fixture.table->Publish(recorder);
    fixture.Dispatch(recorder, 0x850u);
    recorder.Sync();
    service.Serve(served, recorder);
    const auto installed = service.Find(key);
    Require(installed.has_value() && installed == fixture.table->Find(key), "a key installed again from its miss after a failed retirement was retired by the same serve");
    for (std::uint32_t record = 0; record < 4u; ++record) {
        const auto found = service.Find(fixture.Key(record));
        Require(found.has_value() && found == fixture.table->Find(fixture.Key(record)), "a key of the served table that a failed retirement had left out of the shader's table was missing after the serve");
    }
    recorder.Sync();
    std::cout << "failed retirement: the key installed again from its miss and the keys the retirement had not reached yet were all served after the next serve\n";
}

void fixedBudgetAllocationTests(const Device& device) {
    Fixture fixture(device);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    options.idleSubmits = 1u;
    options.budgetBytes = 16u * TextureService::PageBytes;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> older{service.Register(fixture.Registration(0u, 28u))};
    service.Serve(older, recorder);
    Advance(recorder);
    Advance(recorder);
    fixture.resolver->failImage = fixture.records[28].image;
    fixture.resolver->failCommits = 1u;
    const std::array<std::uint64_t, 1> newer{service.Register(fixture.Registration(28u, 12u))};
    service.Serve(newer, recorder);
    Require(fixture.resolver->failCommits == 0u, "the fixture did not fail the allocation");
    Require(service.Totals().evicted == 0u, "a failed texture allocation dropped idle entries under a fixed budget: " + std::to_string(service.Totals().evicted) + " evicted");
    service.Serve(newer, recorder);
    for (std::uint32_t record = 0; record < 40u; ++record) {
        const auto found = service.Find(fixture.Key(record));
        Require(found && found->fault == 0u, "an entry was missing after the failed allocation under a fixed budget was tried again");
    }
    recorder.Sync();
    std::cout << "allocation failure, fixed budget: 28 idle surfaces over a fixed budget of 16, no idle entry dropped, the served table complete on its next serve\n";
}

void sharedBudgetTests(const Device& device) {
    Fixture fixture(device);
    fixture.records[7].image = 0u;
    fixture.write(7u, false);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    std::uint64_t live = 8u * TextureService::PageBytes;
    TextureService::Options options;
    options.worker = false;
    options.budgetSource = [&live] { return live; };
    options.idleSubmits = 2u;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> older{service.Register(fixture.Registration(0u, 2u))};
    const std::array<std::uint64_t, 1> recent{service.Register(fixture.Registration(2u, 6u))};
    const auto draw = [&](std::span<const std::uint64_t> served, std::uint32_t mask) {
        fixture.mask = mask;
        service.Serve(served, recorder);
        fixture.Dispatch(recorder, 0xb10u);
        Present(service, recorder);
    };
    draw(older, 1u);
    for (unsigned i = 0; i < 3u; ++i) Advance(recorder);
    draw(recent, 7u);
    const auto before = service.Totals();
    Require(before.entries == 8u && before.pinnedBytes == 7u * TextureService::PageBytes, "the two keys did not share an image");
    live = 6u * TextureService::PageBytes;
    service.Revalidate(recorder);
    const auto trimmed = service.Totals();
    Require(trimmed.pinnedBytes == live, "budget pressure did not drop the separate idle image");
    draw(recent, 0u);
    const auto sampled = service.Totals();
    const auto errors = fixture.Check("shared image after budget pressure", [](std::uint32_t) { return true; });
    std::cout << "shared budget: " << trimmed.evicted << " keys evicted, " << trimmed.pinnedBytes / TextureService::PageBytes << " images pinned, " << sampled.misses - trimmed.misses << " repeat misses, " << errors << " wrong pixels\n";
    Require(errors == 0u && trimmed.evicted == 1u && sampled.misses == trimmed.misses, "budget pressure retired a key whose image was still pinned");
    for (unsigned i = 0; i < 3u; ++i) Advance(recorder);
    live = TextureService::PageBytes;
    service.Revalidate(recorder);
    const auto empty = service.Totals();
    Require(empty.pinnedBytes == 0u && empty.entries == 0u && empty.evicted == 8u, "an idle shared image could not be reclaimed with its last key");
    recorder.Sync();
    service.Publish(recorder);
}

void keepRecentTests(const Device& device) {
    using AgcDriver::Graphics::RuntimeSwitch;
    namespace RuntimeSwitches = AgcDriver::Graphics::RuntimeSwitches;
    for (const bool keep : {false, true}) {
        RuntimeSwitches::Assign(RuntimeSwitch::BindlessKeepRecent, keep);
        Fixture fixture(device);
        fixture.mask = 15u;
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        TextureService::Options options;
        options.lazy = true;
        options.worker = false;
        options.budgetBytes = 8u * TextureService::PageBytes;
        options.idleSubmits = 1u;
        options.keepPresents = 2u;
        TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration())};
        const auto drawn = [&](std::uint32_t pc) {
            service.Serve(served, recorder);
            fixture.Dispatch(recorder, pc);
            Present(service, recorder);
        };
        const auto idle = [&] {
            Advance(recorder);
            Advance(recorder);
            Present(service, recorder);
        };
        drawn(0xb00u);
        Require(service.Totals().created == 16u && service.Totals().pinnedBytes == 16u * TextureService::PageBytes, "the first frame did not create the 16 keys it missed");
        idle();
        if (keep) {
            const auto kept = service.Totals();
            Require(kept.evicted == 0u && kept.keptRecent == 16u && kept.pinnedBytes == 16u * TextureService::PageBytes, "APS5_BINDLESS_KEEP_RECENT evicted entries created at the previous present: " + std::to_string(kept.evicted) + " evicted, " + std::to_string(kept.keptRecent) + " kept");
            idle();
        }
        const auto evicted = service.Totals();
        Require(evicted.evicted == 10u && evicted.pinnedBytes == 6u * TextureService::PageBytes, std::string(keep ? "entries as old as APS5_BINDLESS_KEEP_PRESENTS" : "idle entries") + " were not evicted down to three quarters of the budget: " + std::to_string(evicted.evicted) + " evicted, " + std::to_string(evicted.pinnedBytes) + " bytes pinned");
        drawn(0xb01u);
        const auto missed = service.Totals();
        Require(missed.misses - evicted.misses == 10u && missed.created == 26u, "the evicted keys were not missed and created again on the next frame: " + std::to_string(missed.misses - evicted.misses) + " misses, " + std::to_string(missed.created) + " created");
        drawn(0xb02u);
        Require(service.Totals().misses == missed.misses && fixture.Check("keep recent after the evicted keys were created again", [](std::uint32_t) { return true; }) == 0u, "the frame after the evicted keys were created again was not exact");
        recorder.Sync();
        service.Publish(recorder);
    }
    RuntimeSwitches::Assign(RuntimeSwitch::BindlessKeepRecent, false);
    std::cout << "keep recent: 10 of 16 entries evicted over the budget at the first idle present without the switch and at the second with it, then missed once and exact again\n";
}

struct ArmedBlocks {
    ArmedBlocks() {
#ifdef _WIN32
        GuestArena::GuestArenaSetArmGate_nid_no_patch(+[] { return true; });
#endif
    }
    ~ArmedBlocks() {
#ifdef _WIN32
        GuestArena::GuestArenaSetArmGate_nid_no_patch(nullptr);
#endif
    }
    ArmedBlocks(const ArmedBlocks&) = delete;
    ArmedBlocks& operator=(const ArmedBlocks&) = delete;
};

void lazyLiveBudgetTests(const Device& device) {
    Fixture fixture(device);
    fixture.mask = 15u;
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.lazy = true;
    options.worker = false;
    options.budgetBytes = 8u * TextureService::PageBytes;
    options.idleSubmits = 1u;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration())};
    const auto drawn = [&](std::uint32_t pc) {
        service.Serve(served, recorder);
        fixture.Dispatch(recorder, pc);
        Present(service, recorder);
    };
    drawn(0xc00u);
    Require(service.Totals().created == 16u && service.Totals().pinnedBytes == 16u * TextureService::PageBytes, "the first lazy frame did not create the 16 keys it missed");
    Advance(recorder);
    Advance(recorder);
    drawn(0xc01u);
    const auto sampled = service.Totals();
    Require(sampled.evicted == 0u && sampled.misses == 16u && sampled.pinnedBytes == 16u * TextureService::PageBytes && fixture.Check("lazy hits before present", [](std::uint32_t) { return true; }) == 0u, "budget eviction retired keys a lazy table sampled right before present: " + std::to_string(sampled.evicted) + " evicted, " + std::to_string(sampled.misses) + " misses");
    drawn(0xc02u);
    Require(service.Totals().misses == sampled.misses && fixture.Check("lazy hits after present", [](std::uint32_t) { return true; }) == 0u, "the draw after a lazy table's present missed keys it had sampled");
    Advance(recorder);
    Advance(recorder);
    Present(service, recorder);
    const auto idle = service.Totals();
    Require(idle.evicted == 10u && idle.pinnedBytes == 6u * TextureService::PageBytes, "keys of a lazy table that stopped sampling were not evicted down to three quarters of the budget: " + std::to_string(idle.evicted) + " evicted, " + std::to_string(idle.pinnedBytes) + " bytes pinned");
    recorder.Sync();
    service.Publish(recorder);
    std::cout << "lazy live budget: keys of a lazy table served before present kept over the budget, 10 of 16 evicted once it went idle\n";
}

struct GuestBlock {
    static constexpr std::uint32_t Surfaces = 8u;
    static constexpr std::uint32_t SurfaceSide = 128u;
    static constexpr std::size_t SurfaceBytes = std::size_t{SurfaceSide} * SurfaceSide * 4u;
    static constexpr std::size_t Bytes = SurfaceBytes * Surfaces;

    explicit GuestBlock(bool arena = false) : arena(arena) {
#ifdef _WIN32
        if (arena) {
            memory = GuestArena::GuestArenaAllocate_nid_postfix(Bytes, 65536u);
            if (memory != nullptr) GuestArena::GuestArenaCommit_nid_postfix(memory, Bytes, PAGE_READWRITE, Bytes);
        } else {
            memory = VirtualAlloc(nullptr, Bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        }
#else
        constexpr std::uintptr_t Limit = std::uintptr_t{1} << 40u;
        for (std::uintptr_t hint = 0x60000000u; memory == nullptr && hint < Limit; hint += std::uintptr_t{1} << 21u) {
            void* mapped = mmap(reinterpret_cast<void*>(hint), Bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            if (mapped == MAP_FAILED) break;
            const auto address = reinterpret_cast<std::uintptr_t>(mapped);
            if (address < Limit && address % 65536u == 0u) memory = mapped;
            else munmap(mapped, Bytes);
        }
#endif
        Require(memory != nullptr, "cannot allocate the guest surfaces");
        auto* texels = static_cast<std::uint32_t*>(memory);
        for (std::size_t texel = 0; texel < Bytes / 4u; ++texel) texels[texel] = static_cast<std::uint32_t>(texel * 2654435761u);
        GuestAllocations::Mutation().Add(memory, Bytes, true, true, true);
    }
    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(memory);
#ifdef _WIN32
        if (arena) {
            GuestArena::GuestArenaReset_nid_postfix(memory, Bytes);
            GuestArena::GuestArenaRelease_nid_postfix(memory, Bytes);
        } else {
            VirtualFree(memory, 0, MEM_RELEASE);
        }
#else
        munmap(memory, Bytes);
#endif
    }
    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;
    std::uint64_t Surface(std::uint32_t surface) const { return reinterpret_cast<std::uint64_t>(memory) + surface * SurfaceBytes; }

    bool arena = false;
    void* memory = nullptr;
};

std::array<std::uint32_t, 8> GuestDescriptor(std::uint64_t address, std::uint32_t side, std::uint32_t format = 20u) {
    constexpr std::uint32_t TileR64KBX = 0x1bu;
    constexpr std::uint32_t Type2D = 9u;
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (format << 20u) | (((side - 1u) & 3u) << 30u),
        ((side - 1u) >> 2u) | ((side - 1u) << 14u),
        0xfacu | (TileR64KBX << 20u) | (Type2D << 28u),
        0u,
        0u,
        0u,
        0u,
    };
}

void gpuConvertedSamplingTests(const Device& device, bool arena) {
    auto context = device.GetContext();
    AgcDriver::Graphics::TextureDetiler detiler(context);
    context.detiler = &detiler;
    GuestBlock block(arena);
    struct ClearTextures {
        VkDevice device;
        ~ClearTextures() { AgcDriver::Graphics::ClearCachedTextures(device); }
    } clearTextures{context.device};
    struct Case {
        const char* name;
        std::uint32_t storageFormat;
        std::uint32_t storageSide;
        std::uint32_t sampledFormat;
        std::uint32_t sampledSide;
        std::size_t sampledBytes;
    };
    constexpr std::uint32_t Format32x4Uint = 75u;
    constexpr std::uint32_t FormatBc3 = 173u;
    constexpr std::uint32_t Format32Uint = 20u;
    constexpr std::uint32_t Format8888 = 56u;
    const std::array<Case, 2> cases{{
        {"block-compressed BC3 of another extent over an R32G32B32A32 storage image", Format32x4Uint, 32u, FormatBc3, 64u, 64u * 64u},
        {"8888 UNORM of another extent over an R32 storage image", Format32Uint, 128u, Format8888, 64u, 64u * 64u * 4u},
    }};
    std::uint32_t surface = 2u;
    for (const auto& item : cases) {
        const auto address = block.Surface(surface++);
        Recorder recorder(context, device.Timeline());
        recorder.Activate();
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        const auto storageDescriptor = GuestDescriptor(address, item.storageSide, item.storageFormat);
        const auto storage = AgcDriver::Graphics::StorageTexture::Create(context, detiler, AgcDriver::Graphics::DecodeTextureResource(storageDescriptor), 0);
        Require(storage != nullptr, std::string(item.name) + ": no storage image");
        const bool oneTexel = AgcDriver::Graphics::BytesPerElement(item.storageFormat) == 4u;
        const std::array<std::uint32_t, 4> pattern = oneTexel ? std::array<std::uint32_t, 4>{0x11223344u, 0x11223344u, 0x11223344u, 0x11223344u} : std::array<std::uint32_t, 4>{0x11223344u, 0x55667788u, 0x99aabbccu, 0xddeeff00u};
        const char* refusal = nullptr;
        Require(storage->FillClear(pattern, AgcDriver::Graphics::StorageTexture::WholeImage, refusal), std::string(item.name) + ": " + (refusal != nullptr ? refusal : "the storage image could not be filled"));
        Require(storage->AnyLayerPending(), std::string(item.name) + ": the filled storage image has no pending results");
        const std::vector<std::byte> before(reinterpret_cast<const std::byte*>(address), reinterpret_cast<const std::byte*>(address) + item.sampledBytes);
        const auto sampledDescriptor = GuestDescriptor(address, item.sampledSide, item.sampledFormat);
        const bool watchedMemory = AgcDriver::GuestMemory::Watched(address, item.sampledBytes);
        const auto composableImages = AgcDriver::Graphics::StorageTexture::PendingImagesOver(context, address, item.sampledBytes);
        if (!watchedMemory) {
            Require(!composableImages.has_value(), std::string(item.name) + ": pending results over unwatched memory are left pending by a sampled read");
            const auto sampled = AgcDriver::Graphics::CachedSampledTexture(context, sampledDescriptor);
            recorder.Sync();
            Require(sampled != nullptr && !storage->AnyLayerPending(), std::string(item.name) + ": a sampled read over unwatched memory left the results pending");
            Require(std::memcmp(before.data(), reinterpret_cast<const void*>(address), before.size()) != 0, std::string(item.name) + ": a sampled read over unwatched memory did not store the results back");
            std::memcpy(reinterpret_cast<void*>(address), before.data(), before.size());
            AgcDriver::GuestMemory::BumpCollectEpoch();
            const auto restored = AgcDriver::Graphics::CachedSampledTexture(context, sampledDescriptor);
            static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(address, item.sampledBytes, nullptr, "unwatched sampling test"));
            recorder.Sync();
            Require(restored != nullptr && (restored->ViewsStorageImage() || restored != sampled), std::string(item.name) + ": the title restored the bytes of unwatched memory and the old texture was sampled");
            Require(std::memcmp(before.data(), reinterpret_cast<const void*>(address), before.size()) == 0, std::string(item.name) + ": the bytes the title restored to unwatched memory were lost");
            std::cout << "GPU-converted sampling: " << item.name << " over unwatched memory stores the results back\n";
            continue;
        }
        const bool composable = composableImages.has_value() && !composableImages->empty();
        Require(composable, std::string(item.name) + ": the pending storage image cannot be composed over " + (watchedMemory ? "watched" : "unwatched") + " memory");
        const auto converted = AgcDriver::Graphics::CachedSampledTexture(context, sampledDescriptor);
        const bool viewed = converted != nullptr && converted->ViewsStorageImage();
        const bool relaxed = viewed;
        if (!viewed) std::cout << "GPU-converted sampling: " << item.name << " over " << (watchedMemory ? "watched" : "unwatched") << (context.hostImportAlignment != 0u ? ", host-imported" : "") << " memory was built from the composed bytes without a store-back or a wait\n";
        Require(converted != nullptr && converted->View() != VK_NULL_HANDLE, std::string(item.name) + ": the sampled lookup returned no texture");
        if (viewed) std::cout << "GPU-converted sampling: " << item.name << " is served as a view of the pending storage image\n";
        Require(relaxed || storage->AnyLayerPending(), std::string(item.name) + ": the sampled lookup stored the pending results back to guest memory");
        Require(relaxed || std::memcmp(before.data(), reinterpret_cast<const void*>(address), before.size()) == 0, std::string(item.name) + ": the sampled lookup wrote guest memory");
        Require(!composable || AgcDriver::Graphics::CachedSampledTexture(context, sampledDescriptor) == converted, std::string(item.name) + ": a second lookup with the images unwritten did not reuse the converted texture");
        if (relaxed && !storage->AnyLayerPending()) Require(storage->FillClear(pattern, AgcDriver::Graphics::StorageTexture::WholeImage, refusal), std::string(item.name) + ": the storage image could not be filled for the composer");
        if (composable) {
        const auto images = AgcDriver::Graphics::StorageTexture::PendingImagesOver(context, address, item.sampledBytes);
        Require(images.has_value() && images->size() == 1u && images->front() == storage, std::string(item.name) + ": the pending storage image was not found over the sampled surface");
        const auto composed = AgcDriver::Graphics::StorageTexture::ComposeGuestBytes(context, recorder, address, item.sampledBytes, *images);
        recorder.Sync();
        composed->Invalidate();
        const std::vector<std::byte> convertedBytes(composed->Bytes().begin(), composed->Bytes().end());
        Require(AgcDriver::Graphics::StorageTexture::FlushPending(address, item.sampledBytes, nullptr, "converted sampling test reference"), std::string(item.name) + ": the reference store-back found nothing pending");
        recorder.Sync();
        const auto* stored = reinterpret_cast<const std::uint8_t*>(address);
        std::size_t firstDiff = item.sampledBytes;
        std::size_t diffs = 0;
        for (std::size_t at = 0; at < item.sampledBytes; ++at) {
            if (static_cast<std::uint8_t>(convertedBytes[at]) == stored[at]) continue;
            if (firstDiff == item.sampledBytes) firstDiff = at;
            ++diffs;
        }
        Require(diffs == 0u, std::string(item.name) + ": the guest bytes composed on the GPU differ from the bytes the store-back wrote: " + std::to_string(diffs) + " bytes, first at " + std::to_string(firstDiff) + (firstDiff < item.sampledBytes ? " (composed " + std::to_string(static_cast<unsigned>(static_cast<std::uint8_t>(convertedBytes[firstDiff]))) + ", stored " + std::to_string(stored[firstDiff]) + ", before " + std::to_string(static_cast<unsigned>(static_cast<std::uint8_t>(before[firstDiff]))) + ")" : std::string()));
        {
            Require(storage->FillClear(pattern, AgcDriver::Graphics::StorageTexture::WholeImage, refusal), std::string(item.name) + ": the storage image could not be filled before the title write");
            recorder.Sync();
            std::memset(reinterpret_cast<void*>(address + 4096u), 0xee, 64u);
            AgcDriver::GuestMemory::BumpCollectEpoch();
            const auto pendingNow = AgcDriver::Graphics::StorageTexture::PendingImagesOver(context, address, item.sampledBytes);
            Require(pendingNow.has_value() && !pendingNow->empty(), std::string(item.name) + ": no pending image after the refill");
            const auto mixed = AgcDriver::Graphics::StorageTexture::ComposeGuestBytes(context, recorder, address, item.sampledBytes, *pendingNow);
            recorder.Sync();
            mixed->Invalidate();
            const std::vector<std::byte> mixedBytes(mixed->Bytes().begin(), mixed->Bytes().end());
            Require(AgcDriver::Graphics::StorageTexture::FlushPending(address, item.sampledBytes, nullptr, "composer title write reference"), std::string(item.name) + ": the title-write reference store-back found nothing pending");
            recorder.Sync();
            const auto* storedNow = reinterpret_cast<const std::uint8_t*>(address);
            std::size_t mixedDiffs = 0;
            std::size_t mixedFirst = item.sampledBytes;
            for (std::size_t at = 0; at < item.sampledBytes; ++at) {
                if (static_cast<std::uint8_t>(mixedBytes[at]) == storedNow[at]) continue;
                if (mixedFirst == item.sampledBytes) mixedFirst = at;
                ++mixedDiffs;
            }
            Require(mixedDiffs == 0u, std::string(item.name) + ": with a title write into a pending block, the composed guest bytes differ from the store-back's: " + std::to_string(mixedDiffs) + " bytes, first at " + std::to_string(mixedFirst) + (mixedFirst < item.sampledBytes ? " (composed " + std::to_string(static_cast<unsigned>(static_cast<std::uint8_t>(mixedBytes[mixedFirst]))) + ", stored " + std::to_string(storedNow[mixedFirst]) + ")" : std::string()));
            std::cout << "GPU-converted sampling: " << item.name << ": a title write into a pending block of " << (AgcDriver::GuestMemory::Watched(address, item.sampledBytes) ? "watched" : "unwatched") << (context.hostImportAlignment != 0u ? ", host-imported" : "") << " memory composes to the store-back's bytes\n";
        }
        }
        AgcDriver::Graphics::ClearCachedTextures(context.device);
        const auto reference = AgcDriver::Graphics::CachedSampledTexture(context, sampledDescriptor);
        recorder.Sync();
        const std::array<std::uint32_t, 4> second = oneTexel ? std::array<std::uint32_t, 4>{0x01020304u, 0x01020304u, 0x01020304u, 0x01020304u} : std::array<std::uint32_t, 4>{0x01020304u, 0x05060708u, 0x090a0b0cu, 0x0d0e0f10u};
        Require(storage->FillClear(second, AgcDriver::Graphics::StorageTexture::WholeImage, refusal), std::string(item.name) + ": the storage image could not be filled again");
        const auto rewritten = AgcDriver::Graphics::CachedSampledTexture(context, sampledDescriptor);
        Require(relaxed || (rewritten != reference && storage->AnyLayerPending()), std::string(item.name) + ": a lookup after a new GPU write reused the old texture or stored the results back");
        if (relaxed && !storage->AnyLayerPending()) Require(storage->FillClear(second, AgcDriver::Graphics::StorageTexture::WholeImage, refusal), std::string(item.name) + ": the storage image could not be filled for the creation cases");
        if (item.sampledFormat == Format8888) {
            const std::uint32_t creationSide = item.storageSide;
            const std::size_t creationBytes = std::size_t{creationSide} * creationSide * 4u;
            const auto creationResource = AgcDriver::Graphics::DecodeTextureResource(GuestDescriptor(address, creationSide, Format8888));
            const std::vector<std::byte> guestBefore(reinterpret_cast<const std::byte*>(address), reinterpret_cast<const std::byte*>(address) + creationBytes);
            const auto composedBefore = AgcDriver::Graphics::StorageTexture::ComposedCreations();
            const bool watchedSurface = AgcDriver::GuestMemory::Watched(address, creationBytes);
            static_cast<void>(AgcDriver::Graphics::StorageTexture::TakeOrderedSkipCounts());
            bool flushed = false;
            auto handOver = AgcDriver::Graphics::StorageTexture::PrepareCreation(context, creationResource, creationBytes, nullptr, flushed);
            const auto created = AgcDriver::Graphics::StorageTexture::Create(context, detiler, creationResource, 0);
            created->AdoptHandOver(std::move(handOver));
            Require(!flushed, std::string(item.name) + ": storage image creation stored the pending results back");
            Require(AgcDriver::Graphics::StorageTexture::ComposedCreations() == composedBefore + 1u, std::string(item.name) + ": the storage image was not created from the bytes composed on the GPU");
            Require(storage->AnyLayerPending(), std::string(item.name) + ": storage image creation took the pending results off the image that wrote them");
            Require(std::memcmp(guestBefore.data(), reinterpret_cast<const void*>(address), guestBefore.size()) == 0, std::string(item.name) + ": storage image creation wrote guest memory");
            std::cout << "GPU-converted sampling: storage image creation over " << (watchedSurface ? "watched" : "unwatched") << (context.hostImportAlignment != 0u ? ", host-imported" : "") << " memory was uploaded from the bytes composed on the GPU\n";
            const auto readImage = [&](const AgcDriver::Graphics::StorageTexture& image) {
                AgcDriver::Graphics::Buffer readback(context, creationBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
                const auto commands = recorder.Commands();
                AgcDriver::Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
                VkBufferImageCopy copy{};
                copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                copy.imageExtent = {creationSide, creationSide, 1};
                context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(commands, image.Image(), VK_IMAGE_LAYOUT_GENERAL, readback.Handle(), 1, &copy);
                AgcDriver::Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
                recorder.Sync();
                readback.Invalidate();
                return std::vector<std::byte>(readback.Bytes().begin(), readback.Bytes().end());
            };
            const auto composedTexels = readImage(*created);
            Require(AgcDriver::Graphics::StorageTexture::FlushPending(address, creationBytes, nullptr, "composed creation test reference"), std::string(item.name) + ": the reference store-back found nothing pending");
            recorder.Sync();
            const auto referenceImage = AgcDriver::Graphics::StorageTexture::Create(context, detiler, creationResource, 0);
            Require(composedTexels == readImage(*referenceImage), std::string(item.name) + ": the storage image created from the composed bytes differs from one uploaded after the store-back");
        }
        if (item.sampledFormat == Format8888 && (context.hostImportAlignment == 0u || AgcDriver::Graphics::HostImportFor(context, address, item.sampledBytes) == nullptr)) {
            std::cout << "GPU-converted sampling: GPU-ordered storage creation skipped, the device cannot import the guest surface\n";
        } else if (item.sampledFormat == Format8888) {
            const std::array<std::uint32_t, 4> third{0x0a0b0c0du, 0x0a0b0c0du, 0x0a0b0c0du, 0x0a0b0c0du};
            Require(storage->FillClear(third, AgcDriver::Graphics::StorageTexture::WholeImage, refusal), std::string(item.name) + ": the storage image could not be filled a third time");
            static_cast<void>(AgcDriver::Graphics::StorageTexture::TakeOrderedSkipCounts());
            const auto narrow = AgcDriver::Graphics::DecodeTextureResource(sampledDescriptor);
            bool flushed = false;
            auto handOver = AgcDriver::Graphics::StorageTexture::PrepareCreation(context, narrow, item.sampledBytes, nullptr, flushed);
            const auto skips = AgcDriver::Graphics::StorageTexture::TakeOrderedSkipCounts();
            Require(flushed && skips.flushes >= 1u, std::string(item.name) + ": a storage image over part of a pending unit did not record the store-back in GPU order");
            const auto created = AgcDriver::Graphics::StorageTexture::Create(context, detiler, narrow, 0);
            created->AdoptHandOver(std::move(handOver));
            recorder.Sync();
            const auto* words = reinterpret_cast<const std::uint32_t*>(address);
            Require(std::all_of(words, words + item.sampledBytes / 4u, [&](std::uint32_t word) { return word == third[0]; }), std::string(item.name) + ": the store-back recorded in GPU order did not land in guest memory");
            std::cout << "GPU-converted sampling: storage image creation over part of a pending unit recorded " << skips.flushes << " store-back(s) in GPU order without a CPU wait\n";
        }
        recorder.Sync();
        gpu.unlock();
        AgcDriver::Graphics::ClearCachedTextures(context.device);
    }
    std::cout << "GPU-converted sampling: block-compressed (BC3) and incompatible-format surfaces over pending storage images are built on the GPU without a store-back or served as views of them, compose the same guest bytes as a store-back, are reused while unwritten and rebuilt after a GPU write\n";
}

void composedRefreshTests(const Device& device) {
    using AgcDriver::Graphics::StorageTexture;
    auto context = device.GetContext();
    AgcDriver::Graphics::TextureDetiler detiler(context);
    context.detiler = &detiler;
    GuestBlock block(true);
    struct ClearTextures {
        VkDevice device;
        ~ClearTextures() { AgcDriver::Graphics::ClearCachedTextures(device); }
    } clearTextures{context.device};
    constexpr std::uint32_t Format32Uint = 20u;
    constexpr std::uint32_t Side = 64u;
    constexpr std::size_t Bytes = std::size_t{Side} * Side * 4u;
    const auto address = block.Surface(3u);
    Recorder recorder(context, device.Timeline());
    recorder.Activate();
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    auto linearDescriptor = GuestDescriptor(address, Side, Format32Uint);
    linearDescriptor[3] &= ~(0x1fu << 20u);
    const auto linearResource = AgcDriver::Graphics::DecodeTextureResource(linearDescriptor);
    Require(linearResource.tileMode == AgcDriver::Graphics::TextureTileMode::kLinear, "composed refresh: the test T# is not linear");
    auto image = StorageTexture::Create(context, detiler, linearResource, 0);
    Require(image != nullptr, "composed refresh: no storage image");
    Require(!image->BlockUnits(), "composed refresh: the linear image tracks block units");
    recorder.Sync();
    const std::array<std::uint32_t, 4> results{0x3c3c3c3cu, 0x3c3c3c3cu, 0x3c3c3c3cu, 0x3c3c3c3cu};
    const char* refusal = nullptr;
    Require(image->FillClear(results, StorageTexture::WholeImage, refusal), refusal != nullptr ? refusal : "composed refresh: the image could not be filled");
    recorder.Sync();
    const std::array<std::uint32_t, 4> title{0x7e7e7e7eu, 0x7e7e7e7eu, 0x7e7e7e7eu, 0x7e7e7e7eu};
    std::memcpy(reinterpret_cast<void*>(address + 256u), title.data(), sizeof(title));
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const std::vector<std::byte> before(reinterpret_cast<const std::byte*>(address), reinterpret_cast<const std::byte*>(address) + Bytes);
    const auto composedBefore = StorageTexture::ComposedRefreshes();
    static_cast<void>(image->Refresh());
    const bool composed = StorageTexture::ComposedRefreshes() == composedBefore + 1u;
    const bool watched = AgcDriver::GuestMemory::Watched(address, Bytes);
    Require(composed == watched, std::string("composed refresh: a refresh over the image's own pending results and a title write ") + (watched ? "did not merge them on the GPU (watched memory)" : "left them pending on the GPU (unwatched memory)"));
    Require(image->AnyLayerPending() == watched, watched ? "composed refresh: the merged results are no longer pending" : "composed refresh: the results over unwatched memory are still pending");
    if (watched) {
        Require(std::memcmp(before.data(), reinterpret_cast<const void*>(address), Bytes) == 0, "composed refresh: the refresh wrote guest memory");
        Require(StorageTexture::FlushPending(address, Bytes, nullptr, "composed refresh test"), "composed refresh: the merged results were not pending at the store-back");
    }
    recorder.Sync();
    const auto twinAddress = block.Surface(5u);
    auto twinDescriptor = GuestDescriptor(twinAddress, Side, Format32Uint);
    twinDescriptor[3] &= ~(0x1fu << 20u);
    auto twin = StorageTexture::Create(context, detiler, AgcDriver::Graphics::DecodeTextureResource(twinDescriptor), 0);
    Require(twin != nullptr, "composed refresh: no twin storage image");
    recorder.Sync();
    Require(twin->FillClear(results, StorageTexture::WholeImage, refusal), refusal != nullptr ? refusal : "composed refresh: the twin could not be filled");
    recorder.Sync();
    std::memcpy(reinterpret_cast<void*>(twinAddress + 256u), title.data(), sizeof(title));
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const std::vector<std::byte> twinBefore(reinterpret_cast<const std::byte*>(twinAddress), reinterpret_cast<const std::byte*>(twinAddress) + Bytes);
    Require(StorageTexture::FlushPending(twinAddress, Bytes, nullptr, "composed refresh twin reference"), "composed refresh: the twin's results were not pending");
    recorder.Sync();
    const auto* merged = reinterpret_cast<const std::uint8_t*>(address);
    const auto* direct = reinterpret_cast<const std::uint8_t*>(twinAddress);
    std::size_t differing = 0;
    for (std::size_t at = 0; at < Bytes; ++at) {
        const bool mergedStored = merged[at] != std::to_integer<std::uint8_t>(before[at]);
        const bool directStored = direct[at] != std::to_integer<std::uint8_t>(twinBefore[at]);
        if (mergedStored != directStored || (mergedStored && merged[at] != direct[at])) ++differing;
    }
    Require(differing == 0u, "composed refresh: the merged refresh and a direct store-back leave different bytes: " + std::to_string(differing));
    std::cout << "composed refresh: own pending results and a title write over " << (watched ? "watched" : "unwatched") << (context.hostImportAlignment != 0u ? ", host-imported" : "") << (watched ? " memory were merged on the GPU without a store-back or a wait\n" : " memory were stored back\n");
    gpu.unlock();
}

void orderedRefreshTests(const Device& device) {
    using AgcDriver::Graphics::StorageTexture;
    auto context = device.GetContext();
    AgcDriver::Graphics::TextureDetiler detiler(context);
    context.detiler = &detiler;
    GuestBlock block(true);
    struct ClearTextures {
        VkDevice device;
        ~ClearTextures() { AgcDriver::Graphics::ClearCachedTextures(device); }
    } clearTextures{context.device};
    constexpr std::uint32_t Format32Uint = 20u;
    constexpr std::uint32_t Format8888 = 56u;
    constexpr std::uint32_t Side = 128u;
    constexpr std::uint32_t Layers = 4u;
    constexpr std::size_t LayerBytes = std::size_t{Side} * Side * 4u;
    const auto base = block.Surface(4u);
    if (context.hostImportAlignment == 0u || AgcDriver::Graphics::HostImportFor(context, base, LayerBytes * Layers) == nullptr) {
        std::cout << "ordered refresh: skipped, the device cannot import the guest surface\n";
        return;
    }
    auto arrayDescriptor = GuestDescriptor(base, Side, Format8888);
    arrayDescriptor[3] = (arrayDescriptor[3] & 0x0fffffffu) | (13u << 28u);
    arrayDescriptor[4] = Layers - 1u;
    const auto arrayResource = AgcDriver::Graphics::DecodeTextureResource(arrayDescriptor);
    Require(arrayResource.dimension == AgcDriver::Graphics::TextureDimension::k2DArray, "the ordered refresh test T# does not decode as a 2D array");
    Recorder recorder(context, device.Timeline());
    recorder.Activate();
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const char* refusal = nullptr;
    const auto fill = [&](StorageTexture& image, std::uint32_t value) {
        const std::array<std::uint32_t, 4> pattern{value, value, value, value};
        Require(image.FillClear(pattern, StorageTexture::WholeImage, refusal), refusal != nullptr ? refusal : "a storage image could not be filled");
    };
    const auto writer = [&](std::uint64_t address, std::uint32_t side, std::uint32_t value) {
        auto image = StorageTexture::Create(context, detiler, AgcDriver::Graphics::DecodeTextureResource(GuestDescriptor(address, side, Format32Uint)), 0);
        Require(image != nullptr, "no writer storage image");
        fill(*image, value);
        return image;
    };
    const auto layerHolds = [&](const StorageTexture& image, std::uint32_t layer, std::uint32_t value) {
        AgcDriver::Graphics::Buffer readback(context, LayerBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        const auto commands = recorder.Commands();
        AgcDriver::Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, layer, 1};
        copy.imageExtent = {Side, Side, 1};
        context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(commands, image.Image(), VK_IMAGE_LAYOUT_GENERAL, readback.Handle(), 1, &copy);
        AgcDriver::Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        recorder.Sync();
        readback.Invalidate();
        const auto* texels = reinterpret_cast<const std::uint32_t*>(readback.Bytes().data());
        return std::all_of(texels, texels + LayerBytes / 4u, [&](std::uint32_t texel) { return texel == value; });
    };
    {
        auto wide = StorageTexture::Create(context, detiler, arrayResource, 0);
        Require(wide != nullptr, "no array storage image");
        fill(*wide, 0x01010101u);
        Require(StorageTexture::FlushPending(base, LayerBytes * Layers, nullptr, "ordered refresh test baseline"), "the array image's fill was not stored");
        recorder.Sync();
        auto scopedWriter = writer(base + LayerBytes, Side, 0x5a5a5a5au);
        static_cast<void>(StorageTexture::TakeOrderedSkipCounts());
        static_cast<void>(wide->RefreshLayers(1u, 1u));
        const auto skips = StorageTexture::TakeOrderedSkipCounts();
        Require(skips.refreshes >= 1u, "a scoped refresh over another image's pending results did not take the GPU-ordered path");
        recorder.Sync();
        Require(layerHolds(*wide, 1u, 0x5a5a5a5au), "a scoped refresh in GPU order did not take the writer's results into its layer");
        Require(layerHolds(*wide, 0u, 0x01010101u) && layerHolds(*wide, 2u, 0x01010101u), "a scoped refresh in GPU order changed layers outside its scope");
        std::cout << "ordered refresh: a scoped refresh recorded " << skips.refreshes << " store-back(s) in GPU order and re-uploaded only its layer\n";
    }
    AgcDriver::Graphics::ClearCachedTextures(context.device);
    StorageTexture::FlushPending(base, LayerBytes * Layers, nullptr, "ordered refresh test reset");
    recorder.Sync();
    {
        auto wide = StorageTexture::Create(context, detiler, arrayResource, 0);
        recorder.Sync();
        auto aliasDescriptor = arrayDescriptor;
        aliasDescriptor[1] = (aliasDescriptor[1] & ~(0x1ffu << 20u)) | (Format32Uint << 20u);
        auto alias = AgcDriver::Graphics::CachedStorageSurface(context, AgcDriver::Graphics::DecodeTextureResource(aliasDescriptor));
        Require(alias != nullptr, "no cached alias storage image");
        fill(*alias, 0x11111111u);
        auto later = writer(base + 3u * LayerBytes, Side, 0x22222222u);
        const bool aliased = wide->IsPendingAlias(*alias);
        static_cast<void>(StorageTexture::TakeOrderedSkipCounts());
        static_cast<void>(wide->Refresh());
        const auto skips = StorageTexture::TakeOrderedSkipCounts();
        recorder.Sync();
        Require(layerHolds(*wide, 3u, 0x22222222u), "a refresh with a pending alias did not take the newer writer's results over the alias's");
        Require(layerHolds(*wide, 0u, 0x11111111u), "a refresh with a pending alias lost the alias's results");
        std::cout << "ordered refresh: a refresh " << (aliased ? "with" : "without") << " a pending alias recorded " << skips.refreshes << " refresh(es) in GPU order and kept the newer writer's results\n";
        Require(aliased && skips.refreshes >= 1u, "the aliased refresh case did not run: alias " + std::to_string(aliased) + ", ordered refreshes " + std::to_string(skips.refreshes));
    }
    gpu.unlock();
}

void neighbourNoticeTests(const Device& device) {
    using ShaderRecompiler::ResourceMaterializer;
    auto context = device.GetContext();
    AgcDriver::Graphics::TextureDetiler detiler(context);
    context.detiler = &detiler;
    GuestBlock block(true);
    ShaderRecompiler::ImageResource image{};
    image.resourceClass = ShaderRecompiler::ImageResourceClass::Sampled;
    image.dimension = ShaderRecompiler::RdnaImageDimension::Dim2D;
    image.read = true;
    const auto modes = ResourceMaterializer::RuntimeImageModes(image);
    const std::uint64_t Interface = ResourceMaterializer::RegisterBindlessInterface(image, modes);
    constexpr std::uint32_t Format8888 = 56u;
    constexpr std::uint32_t Side = 32u;
    const auto first = block.Surface(2u);
    const auto second = first + 32768u;
    const auto linear = [&](std::uint64_t address) {
        auto descriptor = GuestDescriptor(address, Side, Format8888);
        descriptor[3] &= ~(0x1fu << 20u);
        return descriptor;
    };
    const auto firstDescriptor = linear(first);
    const auto secondDescriptor = linear(second);
    std::vector<std::uint32_t> words(firstDescriptor.begin(), firstDescriptor.end());
    words.insert(words.end(), secondDescriptor.begin(), secondDescriptor.end());
    struct ClearTextures {
        VkDevice device;
        ~ClearTextures() { AgcDriver::Graphics::ClearCachedTextures(device); }
    } clearTextures{context.device};
    const auto capacities = DescriptorHeap::DeviceCapacities(context);
    BindlessTable table(context, DescriptorHeap::Capacities{std::min(capacities.samplers, 64u), std::min(capacities.sampledImages, 1024u), std::min(capacities.storageImages, 64u)});
    Recorder recorder(context, device.Timeline());
    recorder.Activate();
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    TextureService::Options options;
    options.worker = false;
    options.lateBinding = true;
    TextureService service(table, std::make_shared<AgcDriver::Graphics::DriverBindlessResolver>(context), std::make_shared<AgcDriver::Graphics::GuestBindlessMemory>(), options);
    auto serving = context;
    serving.textureService = &service;
    const std::array<BindlessTableRegistration, 1> tables{BindlessTableRegistration{reinterpret_cast<std::uint64_t>(words.data()), 2u, 32u, {BindlessUse{Interface, 0u, {}}}}};
    AgcDriver::Graphics::PrimeBindlessTables(serving, tables);
    AgcDriver::Graphics::ServeBindlessTables(serving, recorder, tables);
    for (const auto& descriptor : {firstDescriptor, secondDescriptor}) {
        const auto value = service.Find(Abi::MakeKey(std::span<const std::uint32_t, 8>(descriptor), Interface, 0u));
        Require(value.has_value() && value->fault == 0u && value->slot != 0u, "neighbour notices: a linear T# did not resolve");
    }
    const auto primed = service.Totals();
    if (primed.oldEntries != 0u) {
        recorder.Sync();
        std::cout << "neighbour notices: skipped, the entries' pages cannot be trapped here\n";
        return;
    }
    AgcDriver::Graphics::ServeBindlessTables(serving, recorder, tables);
    const auto quiet = service.Totals();
    Require(quiet.reproved == primed.reproved, "neighbour notices: a quiet serve re-proved an entry");
    std::memset(reinterpret_cast<void*>(first + 64u), 0x5a, 16u);
    AgcDriver::Graphics::ServeBindlessTables(serving, recorder, tables);
    const auto written = service.Totals();
    Require(written.reproved - quiet.reproved == 1u, "neighbour notices: a title write into one of two surfaces in one 64 KiB block re-proved " + std::to_string(written.reproved - quiet.reproved) + " entries");
    Require((written.noticesBeside - quiet.noticesBeside) + (written.noticesFiltered - quiet.noticesFiltered) >= 1u, "neighbour notices: the unwritten neighbour was neither skipped by page nor found unchanged");
    AgcDriver::Graphics::ServeBindlessTables(serving, recorder, tables);
    Require(service.Totals().reproved == written.reproved && service.Totals().oldEntries == 0u, "neighbour notices: a quiet serve after the write re-proved an entry or found one unarmed");
    std::memset(reinterpret_cast<void*>(second + 64u), 0x5a, 16u);
    AgcDriver::Graphics::ServeBindlessTables(serving, recorder, tables);
    Require(service.Totals().reproved - written.reproved == 1u, "neighbour notices: a title write into the neighbour that was armed again did not re-prove it once");
    AgcDriver::GuestMemory::Unwatch(first + 16384u, TextureService::PageBytes);
    Require(AgcDriver::GuestMemory::CollectWritesUncached(first, 65536u) == 0u && AgcDriver::GuestMemory::CollectWritesUncached(first, TextureService::PageBytes) != 0u, "neighbour notices: a page outside the write watch did not leave its 64 KiB block uncollectable and the surface collectable");
    AgcDriver::Graphics::ServeBindlessTables(serving, recorder, tables);
    AgcDriver::Graphics::ServeBindlessTables(serving, recorder, tables);
    const auto partial = service.Totals();
    Require(partial.oldEntries == 0u, "neighbour notices: an entry beside a page outside the write watch is no longer late bound");
    std::memset(reinterpret_cast<void*>(first + 64u), 0xa5, 16u);
    AgcDriver::Graphics::ServeBindlessTables(serving, recorder, tables);
    Require(service.Totals().reproved - partial.reproved == 1u, "neighbour notices: a title write into a surface whose 64 KiB block has a page outside the write watch re-proved " + std::to_string(service.Totals().reproved - partial.reproved) + " entries");
    AgcDriver::GuestMemory::Unwatch(second, TextureService::PageBytes);
    AgcDriver::Graphics::ServeBindlessTables(serving, recorder, tables);
    for (const int value : {0x3c, 0xc3}) {
        const auto unwatched = service.Totals().reproved;
        std::memset(reinterpret_cast<void*>(second + 64u), value, 16u);
        AgcDriver::Graphics::ServeBindlessTables(serving, recorder, tables);
        Require(service.Totals().reproved > unwatched, "neighbour notices: a title write into a surface that left the write watch did not re-prove it");
    }
    recorder.Sync();
    std::cout << "neighbour notices: a title write into one of two surfaces in one 64 KiB block re-proves only that surface's entry, also with a page of the block outside the write watch\n";
}

void driverLateBindingTests(const Device& device) {
    using ShaderRecompiler::ResourceMaterializer;
    auto context = device.GetContext();
    AgcDriver::Graphics::TextureDetiler detiler(context);
    context.detiler = &detiler;
    GuestBlock block(true);
    ShaderRecompiler::ImageResource image{};
    image.resourceClass = ShaderRecompiler::ImageResourceClass::Sampled;
    image.dimension = ShaderRecompiler::RdnaImageDimension::Dim2D;
    image.read = true;
    const auto modes = ResourceMaterializer::RuntimeImageModes(image);
    const std::uint64_t Interface = ResourceMaterializer::RegisterBindlessInterface(image, modes);
    constexpr std::uint32_t Format8888 = 56u;
    const auto keys = block.Surface(GuestBlock::Surfaces - 1u);
    const auto keyBytes = AgcDriver::Graphics::DccKeyBytes(GuestBlock::SurfaceBytes);
    std::memset(reinterpret_cast<void*>(keys), 0xff, keyBytes);
    auto descriptor = GuestDescriptor(block.Surface(0u), GuestBlock::SurfaceSide, Format8888);
    const auto meta = keys >> 8u;
    descriptor[6] |= (1u << 21u) | static_cast<std::uint32_t>((meta & 0xffu) << 24u);
    descriptor[7] = static_cast<std::uint32_t>(meta >> 8u);
    std::vector<std::uint32_t> words(descriptor.begin(), descriptor.end());
    struct ClearTextures {
        VkDevice device;
        ~ClearTextures() { AgcDriver::Graphics::ClearCachedTextures(device); }
    } clearTextures{context.device};
    const auto capacities = DescriptorHeap::DeviceCapacities(context);
    BindlessTable table(context, DescriptorHeap::Capacities{std::min(capacities.samplers, 64u), std::min(capacities.sampledImages, 1024u), std::min(capacities.storageImages, 64u)});
    Recorder recorder(context, device.Timeline());
    recorder.Activate();
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    TextureService::Options options;
    options.worker = false;
    options.lateBinding = true;
    TextureService service(table, std::make_shared<AgcDriver::Graphics::DriverBindlessResolver>(context), std::make_shared<AgcDriver::Graphics::GuestBindlessMemory>(), options);
    auto serving = context;
    serving.textureService = &service;
    const std::array<BindlessTableRegistration, 1> tables{BindlessTableRegistration{reinterpret_cast<std::uint64_t>(words.data()), 1u, 32u, {BindlessUse{Interface, 0u, {}}}}};
    AgcDriver::Graphics::PrimeBindlessTables(serving, tables);
    AgcDriver::Graphics::ServeBindlessTables(serving, recorder, tables);
    const auto key = Abi::MakeKey(std::span<const std::uint32_t, 8>(descriptor), Interface, 0u);
    const auto value = service.Find(key);
    Require(value.has_value() && value->fault == 0u && value->slot != 0u, "a DCC T# over guest memory did not resolve: " + (value.has_value() ? service.Rejection(value->fault).value_or("no rejection") : std::string("no entry")));
    const auto primed = service.Totals();
    if (primed.convertedEntries == 0u) {
        AgcDriver::Graphics::GuestBindlessMemory pages;
        Require(primed.oldPerUse == 1u, "a DCC entry was neither converted nor counted as per-use: old " + std::to_string(primed.oldEntries) + " (per-use " + std::to_string(primed.oldPerUse) + ", shared " + std::to_string(primed.oldShared) + ", other " + std::to_string(primed.oldOther) + "), arms " + std::to_string(primed.armed) + ", surface armed " + std::to_string(pages.Armed(block.Surface(0u), GuestBlock::SurfaceBytes)) + ", keys armed " + std::to_string(pages.Armed(keys, keyBytes)));
        AgcDriver::Graphics::ServeBindlessTables(serving, recorder, tables);
        Require(service.Totals().refreshed > primed.refreshed, "a DCC entry whose pages are not trapped was not refreshed by the next serve");
        recorder.Sync();
        std::cout << "driver late binding: the DCC entry's pages are not trapped and every serve refreshes it\n";
        return;
    }
    Require(primed.convertedEntries == 1u && primed.oldPerUse == 0u, "a DCC entry was not classified as converted");
    AgcDriver::Graphics::ServeBindlessTables(serving, recorder, tables);
    const auto quiet = service.Totals();
    Require(quiet.refreshed == primed.refreshed && quiet.reproved == primed.reproved, "a quiet serve re-ran a converted DCC entry");
    reinterpret_cast<volatile std::uint8_t*>(keys)[5] = 0xffu;
    AgcDriver::Graphics::ServeBindlessTables(serving, recorder, tables);
    const auto rewritten = service.Totals();
    Require(rewritten.reproved - quiet.reproved == 1u, "a title write to a DCC entry's keys did not re-run its conversion once: " + std::to_string(rewritten.reproved - quiet.reproved));
    const auto after = service.Find(key);
    Require(after.has_value() && after->fault == 0u && after->slot != 0u, "the re-run DCC entry lost its slot");
    AgcDriver::Graphics::ServeBindlessTables(serving, recorder, tables);
    Require(service.Totals().reproved == rewritten.reproved, "a serve after the re-run conversion ran it again");
    recorder.Sync();
    std::cout << "driver late binding: a real DCC entry is converted, not re-run by a quiet serve, re-run once by a title write to its keys\n";

    constexpr std::uint32_t Format32Float = 22u;
    ShaderRecompiler::ImageResource compared = image;
    compared.depthCompare = true;
    const auto comparedModes = ResourceMaterializer::RuntimeImageModes(compared);
    const std::uint64_t ComparedInterface = ResourceMaterializer::RegisterBindlessInterface(compared, comparedModes);
    const auto depthDescriptor = GuestDescriptor(block.Surface(1u), GuestBlock::SurfaceSide, Format32Float);
    if (context.hostImportAlignment == 0u || AgcDriver::Graphics::HostImportFor(context, block.Surface(1u), GuestBlock::SurfaceBytes) == nullptr) {
        std::cout << "driver late binding: depth copy skipped, the device cannot import the guest surface its storage image must be viewed through\n";
        return;
    }
#ifdef _WIN32
    AgcDriver::Graphics::GuestBindlessMemory pages;
    Require(pages.ArmingHeld(block.Surface(1u), GuestBlock::SurfaceBytes), "a new import the driver makes no read of is not held from arming");
    const auto recorded = [] { return AgcDriver::Graphics::HostImportSettles().recorded; };
    const auto writable = [&] {
        MEMORY_BASIC_INFORMATION info{};
        return VirtualQuery(reinterpret_cast<const void*>(block.Surface(1u)), &info, sizeof(info)) == sizeof(info) && info.Protect == PAGE_READWRITE;
    };
    const auto unread = recorded();
    AgcDriver::Graphics::RecordHeldImportUses(context, recorder);
    Require(recorded() == unread + 1u && writable(), "the first draw or dispatch after an import did not record its first GPU use once");
    AgcDriver::Graphics::RecordHeldImportUses(context, recorder);
    Require(recorded() == unread + 1u && pages.ArmingHeld(block.Surface(1u), GuestBlock::SurfaceBytes), "a serve before the batch was submitted recorded the first use again or released the import");
    {
        Recorder other(context, device.Timeline());
        AgcDriver::Graphics::RecordHeldImportUses(context, other);
        Require(recorded() == unread + 1u && pages.ArmingHeld(block.Surface(1u), GuestBlock::SurfaceBytes), "a second live recorder recorded the first use again or released the import");
    }
    Recorder::FailNextSubmitsForTest(1u);
    bool refused = false;
    try {
        recorder.Submit();
    } catch (const std::runtime_error&) {
        refused = true;
    }
    Recorder::FailNextSubmitsForTest(0u);
    Require(refused, "the batch holding the first use was not discarded");
    AgcDriver::Graphics::RecordHeldImportUses(context, recorder);
    Require(recorded() == unread + 2u && pages.ArmingHeld(block.Surface(1u), GuestBlock::SurfaceBytes), "a first use lost with its batch was not recorded again or released the import");
#endif
    const auto storage = AgcDriver::Graphics::StorageTexture::Create(context, detiler, AgcDriver::Graphics::DecodeTextureResource(depthDescriptor), 0);
    Require(storage != nullptr, "no storage image over the depth-compared surface");
    const std::array<std::uint32_t, 4> half{std::bit_cast<std::uint32_t>(0.5f), std::bit_cast<std::uint32_t>(0.5f), std::bit_cast<std::uint32_t>(0.5f), std::bit_cast<std::uint32_t>(0.5f)};
    const char* refusal = nullptr;
    Require(storage->FillClear(half, AgcDriver::Graphics::StorageTexture::WholeImage, refusal), refusal != nullptr ? refusal : "the storage image could not be filled");
    std::vector<std::uint32_t> depthWords(depthDescriptor.begin(), depthDescriptor.end());
    const std::array<BindlessTableRegistration, 1> depthTables{BindlessTableRegistration{reinterpret_cast<std::uint64_t>(depthWords.data()), 1u, 32u, {BindlessUse{ComparedInterface, 0u, {}}}}};
    AgcDriver::Graphics::PrimeBindlessTables(serving, depthTables);
    AgcDriver::Graphics::ServeBindlessTables(serving, recorder, depthTables);
    const auto depthKey = Abi::MakeKey(std::span<const std::uint32_t, 8>(depthDescriptor), ComparedInterface, 0u);
    const auto depthValue = service.Find(depthKey);
    Require(depthValue.has_value() && depthValue->fault == 0u, "a depth-compared T# over a pending storage image did not resolve: " + (depthValue.has_value() ? service.Rejection(depthValue->fault).value_or("no rejection") : std::string("no entry")));
    const auto depthTexture = std::static_pointer_cast<AgcDriver::Graphics::Texture>(service.Owner(depthKey));
    Require(depthTexture != nullptr && depthTexture->IsDepthCopy(), "a depth-compared entry over a pending storage image is not a depth copy");
#ifdef _WIN32
    AgcDriver::Graphics::ServeBindlessTables(serving, recorder, depthTables);
    Require(service.Totals().convertedEntries == 0u && !pages.Armed(block.Surface(1u), GuestBlock::SurfaceBytes) && writable(), "an entry was bound late or its block was write-protected before the first GPU use of its import finished");
#endif
    recorder.Sync();
    AgcDriver::Graphics::ServeBindlessTables(serving, recorder, depthTables);
    const auto copied = service.Totals();
    Require(copied.convertedEntries == 2u, "the depth-copy entry was not classified as converted: " + std::to_string(copied.convertedEntries));
#ifdef _WIN32
    Require(!writable(), "the depth-copy entry was bound late over a block that is not write-protected");
#endif
    AgcDriver::Graphics::ServeBindlessTables(serving, recorder, depthTables);
    const auto copyQuiet = service.Totals();
    Require(copyQuiet.reproved == copied.reproved && copyQuiet.refreshed == copied.refreshed, "a quiet serve re-ran a converted depth copy: reproved " + std::to_string(copyQuiet.reproved - copied.reproved) + ", refreshed " + std::to_string(copyQuiet.refreshed - copied.refreshed));
    const std::array<std::uint32_t, 4> quarter{std::bit_cast<std::uint32_t>(0.25f), std::bit_cast<std::uint32_t>(0.25f), std::bit_cast<std::uint32_t>(0.25f), std::bit_cast<std::uint32_t>(0.25f)};
    Require(storage->FillClear(quarter, AgcDriver::Graphics::StorageTexture::WholeImage, refusal), refusal != nullptr ? refusal : "the storage image could not be filled again");
    AgcDriver::Graphics::ServeBindlessTables(serving, recorder, depthTables);
    const auto copyWritten = service.Totals();
    Require(copyWritten.reproved - copyQuiet.reproved == 1u, "a GPU write into a depth copy's source image did not re-run the copy once: " + std::to_string(copyWritten.reproved - copyQuiet.reproved));
    AgcDriver::Graphics::ServeBindlessTables(serving, recorder, depthTables);
    Require(service.Totals().reproved == copyWritten.reproved, "a serve after the re-run depth copy ran it again");
    recorder.Sync();
    std::cout << "driver late binding: a real depth copy is converted, not re-run by a quiet serve, re-run once by a GPU write into its source image\n";
}

void driverComposedProducerTests(const Device& device, bool lateBinding, bool viewed) {
    using ShaderRecompiler::ResourceMaterializer;
    auto context = device.GetContext();
    AgcDriver::Graphics::TextureDetiler detiler(context);
    context.detiler = &detiler;
    GuestBlock block(true);
    ShaderRecompiler::ImageResource image{};
    image.resourceClass = ShaderRecompiler::ImageResourceClass::Sampled;
    image.dimension = ShaderRecompiler::RdnaImageDimension::Dim2D;
    image.read = true;
    const auto modes = ResourceMaterializer::RuntimeImageModes(image);
    const std::uint64_t Interface = ResourceMaterializer::RegisterBindlessInterface(image, modes);
    const std::uint32_t storageFormat = viewed ? 20u : 75u;
    const std::uint32_t storageSide = viewed ? 128u : 32u;
    const auto descriptor = GuestDescriptor(block.Surface(0u), 64u, viewed ? 56u : 173u);
    std::vector<std::uint32_t> words(descriptor.begin(), descriptor.end());
    struct ClearTextures {
        VkDevice device;
        ~ClearTextures() { AgcDriver::Graphics::ClearCachedTextures(device); }
    } clearTextures{context.device};
    const auto capacities = DescriptorHeap::DeviceCapacities(context);
    BindlessTable table(context, DescriptorHeap::Capacities{std::min(capacities.samplers, 64u), std::min(capacities.sampledImages, 1024u), std::min(capacities.storageImages, 64u)});
    Recorder recorder(context, device.Timeline());
    recorder.Activate();
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    TextureService::Options options;
    options.worker = false;
    options.lateBinding = lateBinding;
    TextureService service(table, std::make_shared<AgcDriver::Graphics::DriverBindlessResolver>(context), std::make_shared<AgcDriver::Graphics::GuestBindlessMemory>(), options);
    auto serving = context;
    serving.textureService = &service;
    const std::array<BindlessTableRegistration, 1> tables{BindlessTableRegistration{reinterpret_cast<std::uint64_t>(words.data()), 1u, 32u, {BindlessUse{Interface, 0u, {}}}}};
    const auto key = Abi::MakeKey(std::span<const std::uint32_t, 8>(descriptor), Interface, 0u);
    const auto storage = AgcDriver::Graphics::StorageTexture::Create(context, detiler, AgcDriver::Graphics::DecodeTextureResource(GuestDescriptor(block.Surface(0u), storageSide, storageFormat)), 0);
    Require(storage != nullptr, "no storage image for the composed producer");
    const auto fill = [&](std::uint32_t value) {
        const std::array<std::uint32_t, 4> pattern{value, value, value, value};
        const char* refusal = nullptr;
        Require(storage->FillClear(pattern, AgcDriver::Graphics::StorageTexture::WholeImage, refusal), refusal != nullptr ? refusal : "the composed producer could not be filled");
    };
    const std::string mode = std::string(lateBinding ? "late binding" : "the check of every serve") + (viewed ? ", an 8888 surface" : ", a block-compressed surface");
    const auto owner = [&](const char* step) {
        AgcDriver::Graphics::ServeBindlessTables(serving, recorder, tables);
        const auto value = service.Find(key);
        Require(value.has_value() && value->fault == 0u && value->slot != 0u, mode + ": an entry whose texture can take in the pending results on the GPU was withheld " + step + ": " + (value.has_value() ? service.Rejection(value->fault).value_or("no rejection") : std::string("no entry")));
        return service.Owner(key);
    };
    fill(0x11223344u);
    AgcDriver::Graphics::PrimeBindlessTables(serving, tables);
    const auto rebuilt = [&] {
        const auto counted = service.Totals();
        return counted.servedStale + counted.reproved;
    };
    const auto first = owner("when it was created");
    const bool composed = storage->AnyLayerPending();
    const bool sourced = std::static_pointer_cast<AgcDriver::Graphics::Texture>(first)->StorageSource() != nullptr;
    const bool watched = AgcDriver::GuestMemory::Watched(block.Surface(0u), std::size_t{64u} * 1024u);
    Require(viewed || !sourced, mode + ": the block-compressed entry is served from a view");
    Require(sourced || composed == watched, mode + (watched ? ": the results over watched memory were stored back" : ": the results over unwatched memory were left pending"));
    if (!watched) {
        recorder.Sync();
        const auto settled = owner("by the serve that settles the stored results");
        Require(owner("by a quiet serve after the store") == settled, mode + ": a quiet serve over unwatched memory replaced the texture of an entry whose results were stored");
        fill(0x55667788u);
        AgcDriver::Graphics::ServeBindlessTables(serving, recorder, tables);
        const auto unsettled = service.Find(key);
        Require(unsettled.has_value() && (unsettled->fault != 0u || (!sourced && service.Owner(key) != settled)), mode + ": a GPU write over unwatched memory left the entry on the texture built before it");
        storage->Flush();
        recorder.Sync();
        const auto stored = owner("after the second write was stored");
        Require(sourced || stored != settled, mode + ": the entry over unwatched memory kept the texture built before the second write");
        std::cout << "composed producer, " << mode << ": over unwatched memory the results were stored back and the entry was " << (unsettled->fault != 0u ? "withheld until the store\n" : "rebuilt\n");
        return;
    }
    static_cast<void>(owner("by the serve that settles it"));
    auto before = rebuilt();
    Require(owner("by a quiet serve") == first, mode + ": a quiet serve replaced the texture of an entry that already holds the pending results");
    const auto quietFirst = rebuilt() - before;
    fill(0x55667788u);
    before = rebuilt();
    const auto second = owner("after a second write");
    Require(rebuilt() != before, mode + ": a second GPU write did not rebuild the entry");
    Require(sourced || second != first, mode + ": a second GPU write left the entry on the texture built from the first");
    static_cast<void>(owner("by the serve that settles the second write"));
    before = rebuilt();
    Require(owner("by a quiet serve after the second write") == second, mode + ": a quiet serve replaced the texture of an entry that already holds the second write");
    const auto quietSecond = rebuilt() - before;
    const auto kept = storage->AnyLayerPending();
    storage->Flush();
    Require(!storage->AnyLayerPending(), mode + ": the results are still pending after the store");
    static_cast<void>(owner("after the results were stored"));
    static_cast<void>(owner("by the serve that settles the stored results"));
    before = rebuilt();
    static_cast<void>(owner("by a quiet serve after the store"));
    const auto quietStored = rebuilt() - before;
    Require(quietFirst <= quietStored && quietSecond <= quietStored, mode + ": pending results that the entry already holds make a quiet serve rebuild it (" + std::to_string(quietFirst) + " and " + std::to_string(quietSecond) + " rebuilds, " + std::to_string(quietStored) + " with nothing pending)");
    recorder.Sync();
    std::cout << "composed producer, " << mode << ": the entry was served through two GPU writes" << (sourced ? ", as a view" : ", as a composed snapshot") << ", " << quietStored << " rebuilds in a quiet serve" << (composed && kept ? " with the results never stored back\n" : "\n");
}

struct DepthProducerRun {
    std::vector<bool> served;
    std::uint64_t lateEntries = 0;
};

DepthProducerRun driverDepthProducerRun(const Device& device, bool lateBinding) {
    using ShaderRecompiler::ResourceMaterializer;
    auto context = device.GetContext();
    AgcDriver::Graphics::TextureDetiler detiler(context);
    context.detiler = &detiler;
    GuestBlock block(true);
    ShaderRecompiler::ImageResource image{};
    image.resourceClass = ShaderRecompiler::ImageResourceClass::Sampled;
    image.dimension = ShaderRecompiler::RdnaImageDimension::Dim2D;
    image.read = true;
    const auto modes = ResourceMaterializer::RuntimeImageModes(image);
    const std::uint64_t Interface = ResourceMaterializer::RegisterBindlessInterface(image, modes);
    constexpr std::uint32_t Format32Float = 22u;
    const auto descriptor = GuestDescriptor(block.Surface(0u), GuestBlock::SurfaceSide, Format32Float);
    std::vector<std::uint32_t> words(descriptor.begin(), descriptor.end());
    struct Clear {
        VkDevice device;
        ~Clear() {
            AgcDriver::Graphics::ClearCachedTextures(device);
            AgcDriver::Graphics::ClearDepthSurfaces(device);
        }
    } clear{context.device};
    const auto capacities = DescriptorHeap::DeviceCapacities(context);
    BindlessTable table(context, DescriptorHeap::Capacities{std::min(capacities.samplers, 64u), std::min(capacities.sampledImages, 1024u), std::min(capacities.storageImages, 64u)});
    Recorder recorder(context, device.Timeline());
    recorder.Activate();
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    TextureService::Options options;
    options.worker = false;
    options.lateBinding = lateBinding;
    TextureService service(table, std::make_shared<AgcDriver::Graphics::DriverBindlessResolver>(context), std::make_shared<AgcDriver::Graphics::GuestBindlessMemory>(), options);
    auto serving = context;
    serving.textureService = &service;
    const std::array<BindlessTableRegistration, 1> tables{BindlessTableRegistration{reinterpret_cast<std::uint64_t>(words.data()), 1u, 32u, {BindlessUse{Interface, 0u, {}}}}};
    const auto key = Abi::MakeKey(std::span<const std::uint32_t, 8>(descriptor), Interface, 0u);
    DepthProducerRun run;
    const auto serve = [&] {
        AgcDriver::Graphics::ServeBindlessTables(serving, recorder, tables);
        const auto value = service.Find(key);
        run.served.push_back(value.has_value() && value->fault == 0u && value->slot != 0u);
    };
    AgcDriver::Graphics::PrimeBindlessTables(serving, tables);
    serve();
    const auto totals = service.Totals();
    run.lateEntries = totals.snapshotEntries + totals.followEntries + totals.convertedEntries;
    AgcDriver::Graphics::DepthTarget target{block.Surface(0u), 0u, {GuestBlock::SurfaceSide, GuestBlock::SurfaceSide}, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    target.htileAddress = block.Surface(2u);
    const auto htileBytes = static_cast<std::size_t>(AgcDriver::Graphics::HtileMetadataBytes(target.extent));
    std::memset(reinterpret_cast<void*>(target.htileAddress), 0xff, htileBytes);
    static_cast<void>(AgcDriver::Graphics::DepthSurfaceView(context, target));
    serve();
    AgcDriver::Graphics::NoteHtileDepthClear(target.htileAddress, htileBytes);
    serve();
    static_cast<void>(AgcDriver::Graphics::DepthSurfaceView(context, target));
    serve();
    serve();
    recorder.Sync();
    return run;
}

void driverLateBindingDepthTests(const Device& device) {
    const auto checked = driverDepthProducerRun(device, false);
    const auto late = driverDepthProducerRun(device, true);
    const auto text = [](const std::vector<bool>& served) {
        std::string result;
        for (const bool one : served) result += one ? '1' : '0';
        return result;
    };
    Require(checked.served.front() && !checked.served[2], "the depth producer fixture did not serve first and withhold under a pending clear: " + text(checked.served));
    Require(checked.served == late.served, "late binding served an entry over a depth surface differently from the check of every serve: " + text(late.served) + ", expected " + text(checked.served));
    std::cout << "driver late binding: an entry over a depth surface is served as with the check of every serve (" << text(late.served) << ", " << late.lateEntries << " bound late)\n";
}

void driverTests(const Device& device) {
    using ShaderRecompiler::ResourceMaterializer;
    auto context = device.GetContext();
    AgcDriver::Graphics::TextureDetiler detiler(context);
    context.detiler = &detiler;
    GuestBlock block;
    {
        AgcDriver::Graphics::GuestBindlessMemory memory;
        const auto address = reinterpret_cast<std::uintptr_t>(block.memory);
        std::array<std::uint32_t, 1> words{};
        bool deferred = false;
        {
            std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
            std::thread background([&] {
                try {
                    static_cast<void>(memory.Read(address, words));
                } catch (const std::runtime_error& error) {
                    deferred = std::string_view(error.what()) == "bindless descriptor read deferred while the GPU lock is busy";
                }
            });
            background.join();
            Require(deferred, "a background descriptor read did not defer under the GPU lock");
        }
        Require(memory.Read(address, words), "a deferred descriptor read did not recover when the GPU lock was released");
    }
    ShaderRecompiler::ImageResource image{};
    image.resourceClass = ShaderRecompiler::ImageResourceClass::Sampled;
    image.dimension = ShaderRecompiler::RdnaImageDimension::Dim2D;
    image.read = true;
    const auto modes = ResourceMaterializer::RuntimeImageModes(image);
    const std::uint64_t Interface = ResourceMaterializer::RegisterBindlessInterface(image, modes);
    Require(Interface == ResourceMaterializer::BindlessInterfaceId(image, modes) && ResourceMaterializer::FindBindlessInterface(Interface) != nullptr, "the registered interface id differs from the one the emitter embeds");
    {
        auto noViewClamp = context;
        noViewClamp.imageViewMinLod = false;
        noViewClamp.shaderImageMinLod = true;
        auto descriptor = GuestDescriptor(block.Surface(0u), GuestBlock::SurfaceSide);
        descriptor[1] |= 128u << 8u;
        descriptor[3] |= 1u << 16u;
        descriptor[5] |= 1u << 4u;
        const auto key = Abi::MakeKey(descriptor, Interface, Abi::NoSamplerClass);
        AgcDriver::Graphics::DriverBindlessResolver resolver(noViewClamp);
        bool refused = false;
        try {
            static_cast<void>(resolver.Prepare(key));
        } catch (const AgcDriver::Graphics::BindlessKeyRefusal& error) {
            refused = std::string_view(error.what()).find("minimum LOD clamp") != std::string_view::npos;
        }
        Require(refused, "the bindless resolver accepted a clamp that requires VK_EXT_image_view_min_lod");
    }
    constexpr std::uint32_t Records = 20u;
    constexpr std::uint32_t Unmapped = 19u;
    std::vector<std::uint32_t> words(static_cast<std::size_t>(Records) * 8u, 0u);
    for (std::uint32_t record = 0; record < Records; ++record) {
        if (record == 4u || record == 11u) continue;
        const auto address = record == Unmapped ? 0x7ff000000000ull : block.Surface(record % GuestBlock::Surfaces);
        const auto descriptor = GuestDescriptor(address, GuestBlock::SurfaceSide);
        std::copy(descriptor.begin(), descriptor.end(), words.begin() + static_cast<std::ptrdiff_t>(record) * 8);
    }
    struct ClearTextures {
        VkDevice device;
        ~ClearTextures() { AgcDriver::Graphics::ClearCachedTextures(device); }
    } clearTextures{context.device};
    const auto capacities = DescriptorHeap::DeviceCapacities(context);
    BindlessTable table(context, DescriptorHeap::Capacities{std::min(capacities.samplers, 64u), std::min(capacities.sampledImages, 1024u), std::min(capacities.storageImages, 64u)});
    Recorder recorder(context, device.Timeline());
    recorder.Activate();
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    {
        TextureService::Options options;
        options.worker = false;
        TextureService service(table, std::make_shared<AgcDriver::Graphics::DriverBindlessResolver>(context), std::make_shared<AgcDriver::Graphics::GuestBindlessMemory>(), options);
        auto serving = context;
        serving.textureService = &service;
        const std::array<BindlessTableRegistration, 1> tables{BindlessTableRegistration{reinterpret_cast<std::uint64_t>(words.data()), Records, 32u, {BindlessUse{Interface, 0u, {}}}}};
        AgcDriver::Graphics::PrimeBindlessTables(serving, tables);
        AgcDriver::Graphics::ServeBindlessTables(serving, recorder, tables);
        Require(service.Totals().registered == 1u && service.Totals().primed == 1u, "the draw-path helpers did not register and prime the table once");
        std::set<const void*> textures;
        std::uint32_t compared = 0;
        for (std::uint32_t record = 0; record < Records; ++record) {
            const auto descriptor = std::span<const std::uint32_t, 8>(words.data() + static_cast<std::size_t>(record) * 8u, 8u);
            const auto key = Abi::MakeKey(descriptor, Interface, 0u);
            const auto value = service.Find(key);
            if (record == 4u || record == 11u) {
                Require(value.has_value() && value->slot == 0u && value->fault == 0u && service.Owner(key) == nullptr, "a null record is not a null-slot entry");
                continue;
            }
            Require(value.has_value(), "record " + std::to_string(record) + " was not primed");
            if (record == Unmapped) {
                Require(value->fault != 0u && service.Rejection(value->fault).value_or("").find("not mapped") != std::string::npos, "an unmapped surface was not a refusal naming the unmapped surface");
                continue;
            }
            ShaderRecompiler::DescriptorValue guest;
            guest.dwordCount = 8u;
            std::copy(descriptor.begin(), descriptor.end(), guest.dwords.begin());
            const auto oldMode = ResourceMaterializer::RuntimeImageMode(image, guest, modes);
            const auto oldTexture = AgcDriver::Graphics::CachedSampledTexture(context, descriptor);
            Require(value->fault == 0u && value->mode == oldMode, "record " + std::to_string(record) + " got mode " + std::to_string(value->mode) + ", the old resolver's mode is " + std::to_string(oldMode));
            Require(service.Owner(key).get() == oldTexture.get(), "record " + std::to_string(record) + " holds another texture than the old resolver's cached texture");
            Require(table.Heap().Live(DescriptorHeap::Array::SampledImages, value->slot), "record " + std::to_string(record) + " names a dead heap slot");
            textures.insert(oldTexture.get());
            ++compared;
        }
        const auto counts = service.Totals();
        Require(textures.size() == GuestBlock::Surfaces && counts.imageSlots == GuestBlock::Surfaces && counts.created == GuestBlock::Surfaces + 2u && counts.refused == 1u, "the primer did not share one cached texture and one heap slot per surface: " + std::to_string(textures.size()) + " textures, " + std::to_string(counts.imageSlots) + " slots, " + std::to_string(counts.created) + " entries, " + std::to_string(counts.refused) + " refused");
        recorder.Sync();
        std::cout << "driver resolver: " << compared << " primed entries match the old resolver (same cached texture, same runtime mode), " << counts.imageSlots << " heap slots, unmapped T# refused, null records are null-slot entries\n";
    }
    {
        constexpr std::uint32_t Format32Float = 22u;
        const auto floatDescriptor = GuestDescriptor(block.Surface(0u), GuestBlock::SurfaceSide, Format32Float);
        std::vector<std::uint32_t> samplerRecords(floatDescriptor.begin(), floatDescriptor.end());
        const std::array<std::uint32_t, 4> baseSampler{0x92u, 0u, 0u, 0u};
        const std::array<std::uint32_t, 4> filteredSampler{0x92u, 0u, (1u << 20u) | (1u << 22u), 0u};
        const std::array<std::uint32_t, 4> biasedSampler{0x92u, 0u, 256u, 0u};
        const std::array<std::uint32_t, 4> unnormalizedSampler{0x92u | (1u << 15u), 0u, 0u, 0u};
        const std::array<std::uint32_t, 4> reductionSampler{0x92u | (1u << 29u), 0u, 0u, 0u};
        BindlessTable samplerTable(context, DescriptorHeap::Capacities{std::min(capacities.samplers, 64u), std::min(capacities.sampledImages, 1024u), std::min(capacities.storageImages, 64u)});
        TextureService::Options options;
        options.worker = false;
        TextureService samplerService(samplerTable, std::make_shared<AgcDriver::Graphics::DriverBindlessResolver>(context), std::make_shared<AgcDriver::Graphics::GuestBindlessMemory>(), options);
        auto serving = context;
        serving.textureService = &samplerService;
        const std::array<BindlessTableRegistration, 1> validTables{BindlessTableRegistration{
            reinterpret_cast<std::uint64_t>(samplerRecords.data()),
            1u,
            32u,
            {
                BindlessUse{Interface, Abi::TableSamplerClass, baseSampler},
                BindlessUse{Interface, Abi::TableSamplerClass, filteredSampler},
                BindlessUse{Interface, Abi::TableSamplerClass, biasedSampler},
            },
        }};
        AgcDriver::Graphics::PrimeBindlessTables(serving, validTables);
        AgcDriver::Graphics::ServeBindlessTables(serving, recorder, validTables);
        std::set<std::uint32_t> samplerSlots;
        for (const auto& sampler : {baseSampler, filteredSampler, biasedSampler}) {
            const auto key = Abi::MakeKey(std::span<const std::uint32_t, 8>(floatDescriptor), Interface, Abi::TableSamplerClass, sampler);
            const auto value = samplerService.Find(key);
            Require(value.has_value() && value->fault == 0u && value->slot != 0u && value->samplerSlot != 0u, "a table S# entry failed to resolve into image and sampler slots");
            samplerSlots.insert(value->samplerSlot);
        }
        const auto samplerTotals = samplerService.Totals();
        Require(samplerTotals.imageSlots == 1u && samplerTotals.samplerSlots == 3u && samplerSlots.size() == 3u, "table S# filter and LOD-bias distinctions did not share 1 image slot across 3 sampler slots");
        const std::array<BindlessTableRegistration, 1> refusedTables{BindlessTableRegistration{
            reinterpret_cast<std::uint64_t>(samplerRecords.data()),
            1u,
            32u,
            {
                BindlessUse{Interface, Abi::TableSamplerClass, unnormalizedSampler},
                BindlessUse{Interface, Abi::TableSamplerClass, reductionSampler},
            },
        }};
        AgcDriver::Graphics::PrimeBindlessTables(serving, refusedTables);
        AgcDriver::Graphics::ServeBindlessTables(serving, recorder, refusedTables);
        const auto unnormValue = samplerService.Find(Abi::MakeKey(std::span<const std::uint32_t, 8>(floatDescriptor), Interface, Abi::TableSamplerClass, unnormalizedSampler));
        const auto reductionValue = samplerService.Find(Abi::MakeKey(std::span<const std::uint32_t, 8>(floatDescriptor), Interface, Abi::TableSamplerClass, reductionSampler));
        Require(unnormValue.has_value() && unnormValue->fault != 0u && samplerService.Rejection(unnormValue->fault).value_or("").find("unnormalized coordinates") != std::string::npos, "an unnormalized table S# was not refused with its reason");
        Require(reductionValue.has_value() && reductionValue->fault != 0u && samplerService.Rejection(reductionValue->fault).value_or("").find("min or max reduction") != std::string::npos, "a min/max reduction table S# was not refused with its reason");
        const auto refusalTotals = samplerService.Totals();
        Require(refusalTotals.refusals[static_cast<std::size_t>(AgcDriver::Graphics::BindlessRefusalKind::Sampler)] == 2u, "table S# refusals were not counted as sampler refusals");
        recorder.Sync();
        std::cout << "driver table S#: " << samplerTotals.imageSlots << " image slot, " << samplerTotals.samplerSlots << " sampler slots (filter + LOD bias), 2 sampler refusals\n";
    }
    {
        constexpr std::uint32_t Format8888Unorm = 56u;
        const auto descriptor = GuestDescriptor(block.Surface(3u), GuestBlock::SurfaceSide, Format8888Unorm);
        const std::array<std::uint32_t, 4> normal{0x92u, 0u, 0u, 0u};
        auto forceDegamma = normal;
        forceDegamma[0] |= 1u << 20u;
        AgcDriver::Graphics::DriverBindlessResolver resolver(context);
        const auto resolve = [&](const auto& sampler) {
            return resolver.Commit(resolver.Prepare(Abi::MakeKey(descriptor, Interface, Abi::DirectSamplerClass, sampler)));
        };
        const auto linear = resolve(normal);
        constexpr std::uint32_t Format8888Srgb = 130u;
        const auto srgbDescriptor = GuestDescriptor(block.Surface(3u), GuestBlock::SurfaceSide, Format8888Srgb);
        auto disableDegamma = normal;
        disableDegamma[0] |= 1u << 31u;
        const auto disabledKey = Abi::MakeKey(srgbDescriptor, Interface, Abi::DirectSamplerClass, disableDegamma);
        bool refused = false;
        try {
            static_cast<void>(resolver.Commit(resolver.Prepare(disabledKey)));
        } catch (const std::exception& error) {
            refused = std::string_view(error.what()).find("disables degamma with an sRGB texture") != std::string_view::npos;
        }
        Require(refused, "the sRGB heap entry accepted a sampler that disables degamma");
        const auto srgb = resolve(forceDegamma);
        const auto texture = std::static_pointer_cast<AgcDriver::Graphics::Texture>(srgb.owner);
        Require(texture != nullptr && texture->HasSrgbView(), "the test image has no sRGB view");
        Require(linear.view != srgb.view && srgb.view == texture->SrgbView(false, false),
            "the force-degamma sampler did not resolve to the texture's sRGB view");
    }
    {
        constexpr std::uint32_t Format32UInt = 20u;
        constexpr std::uint32_t Format32Float = 22u;
        constexpr std::uint32_t Format11_11_10UInt = 34u;
        constexpr std::uint32_t Format32_32_32_32UInt = 75u;
        constexpr std::uint32_t Format32_32_32_32Float = 77u;
        constexpr std::uint32_t WideSide = 64u;
        const auto floatDescriptor = GuestDescriptor(block.Surface(0u), GuestBlock::SurfaceSide, Format32Float);
        const auto uintDescriptor = GuestDescriptor(block.Surface(1u), GuestBlock::SurfaceSide, Format32UInt);
        const auto float4Descriptor = GuestDescriptor(block.Surface(2u), WideSide, Format32_32_32_32Float);
        const auto uint4Descriptor = GuestDescriptor(block.Surface(3u), WideSide, Format32_32_32_32UInt);
        const auto packedDescriptor = GuestDescriptor(block.Surface(4u), GuestBlock::SurfaceSide, Format11_11_10UInt);
        auto constantAlphaDescriptor = float4Descriptor;
        constantAlphaDescriptor[3] = (constantAlphaDescriptor[3] & ~(7u << 9u)) | (1u << 9u);
        std::vector<std::uint32_t> borderRecords;
        for (const auto& descriptor : {floatDescriptor, uintDescriptor, float4Descriptor, uint4Descriptor, packedDescriptor, constantAlphaDescriptor}) borderRecords.insert(borderRecords.end(), descriptor.begin(), descriptor.end());
        const std::array<std::uint32_t, 4> plainSampler{0x92u, 0u, 1u << 24u, 0u};
        const std::array<std::uint32_t, 4> blackSampler{0x1b6u, 0u, 1u << 24u, 0u};
        const std::array<std::uint32_t, 4> whiteSampler{0x1b6u, 0u, 1u << 24u, 2u << 30u};
        const std::array<std::uint32_t, 4> halfBorderSampler{0x1b4u, 0u, 1u << 24u, 0u};
        const std::array<std::uint32_t, 4> opaqueBlackHalfBorderSampler{0x1b4u, 0u, 1u << 24u, 1u << 30u};
        const std::array<std::uint32_t, 4> colorTableHalfBorderSampler{0x1b4u, 0u, 1u << 24u, 3u << 30u};
        AgcDriver::Graphics::SamplerCache samplerCache;
        auto cached = context;
        cached.samplerCache = &samplerCache;
        BindlessTable borderTable(cached, DescriptorHeap::Capacities{std::min(capacities.samplers, 64u), std::min(capacities.sampledImages, 1024u), std::min(capacities.storageImages, 64u)});
        TextureService::Options options;
        options.worker = false;
        TextureService borderService(borderTable, std::make_shared<AgcDriver::Graphics::DriverBindlessResolver>(cached), std::make_shared<AgcDriver::Graphics::GuestBindlessMemory>(), options);
        auto serving = cached;
        serving.textureService = &borderService;
        const std::array<BindlessTableRegistration, 1> borderTables{BindlessTableRegistration{
            reinterpret_cast<std::uint64_t>(borderRecords.data()),
            6u,
            32u,
            {
                BindlessUse{Interface, Abi::TableSamplerClass, plainSampler},
                BindlessUse{Interface, Abi::TableSamplerClass, blackSampler},
                BindlessUse{Interface, Abi::TableSamplerClass, whiteSampler},
                BindlessUse{Interface, Abi::TableSamplerClass, halfBorderSampler},
                BindlessUse{Interface, Abi::TableSamplerClass, opaqueBlackHalfBorderSampler},
                BindlessUse{Interface, Abi::TableSamplerClass, colorTableHalfBorderSampler},
            },
        }};
        AgcDriver::Graphics::PrimeBindlessTables(serving, borderTables);
        AgcDriver::Graphics::ServeBindlessTables(serving, recorder, borderTables);
        const auto find = [&](const std::array<std::uint32_t, 8>& descriptor, const std::array<std::uint32_t, 4>& sampler) {
            return borderService.Find(Abi::MakeKey(std::span<const std::uint32_t, 8>(descriptor), Interface, Abi::TableSamplerClass, sampler));
        };
        const auto samplerSlot = [&](const std::array<std::uint32_t, 8>& descriptor, const std::array<std::uint32_t, 4>& sampler, const std::string& what) {
            const auto value = find(descriptor, sampler);
            Require(value.has_value(), what + " was not primed");
            Require(value->fault == 0u && value->slot != 0u && value->samplerSlot != 0u, what + " did not resolve into image and sampler slots: " + borderService.Rejection(value->fault).value_or("no rejection"));
            return value->samplerSlot;
        };
        const auto rejection = [&](const std::array<std::uint32_t, 8>& descriptor, const std::array<std::uint32_t, 4>& sampler, const std::string& what) {
            const auto value = find(descriptor, sampler);
            Require(value.has_value() && value->fault != 0u, what + " was not refused");
            return borderService.Rejection(value->fault).value_or("");
        };
        const auto plainSlot = samplerSlot(floatDescriptor, plainSampler, "a clamp-to-edge table S# with a 32_FLOAT T#");
        Require(samplerSlot(uintDescriptor, plainSampler, "a clamp-to-edge table S# with a 32_UINT T#") == plainSlot, "a table S# without a border took separate sampler slots for float and integer T#s");
        const auto floatBlack = samplerSlot(floatDescriptor, blackSampler, "a transparent-black table S# with a 32_FLOAT T#");
        const auto uintBlack = samplerSlot(uintDescriptor, blackSampler, "a transparent-black table S# with a 32_UINT T#");
        Require(floatBlack != uintBlack && floatBlack != plainSlot && uintBlack != plainSlot, "a transparent-black table S# did not take one sampler slot for float and another for integer T#s");
        Require(samplerSlot(float4Descriptor, blackSampler, "a transparent-black table S# with a 32_32_32_32_FLOAT T#") == floatBlack && samplerSlot(uint4Descriptor, blackSampler, "a transparent-black table S# with a 32_32_32_32_UINT T#") == uintBlack, "a transparent-black table S# took another sampler slot for a T# of the same numeric class");
        Require(samplerSlot(packedDescriptor, blackSampler, "a transparent-black table S# with an 11_11_10_UINT T#") == uintBlack, "a transparent-black table S# with an 11_11_10_UINT T# did not take the integer border sampler of its R32_UINT view");
        const auto floatWhite = samplerSlot(float4Descriptor, whiteSampler, "an opaque-white table S# with a 32_32_32_32_FLOAT T#");
        const auto uintWhite = samplerSlot(uint4Descriptor, whiteSampler, "an opaque-white table S# with a 32_32_32_32_UINT T#");
        Require(floatWhite != uintWhite && floatWhite != floatBlack && floatWhite != uintBlack && uintWhite != floatBlack && uintWhite != uintBlack, "an opaque-white table S# did not take one sampler slot for float and another for integer T#s");
        constexpr std::string_view whiteReason = "a sampler table entry with an opaque white border needs texture-format-aware border conversion, which is not implemented";
        for (const auto& [descriptor, name] : {std::pair{floatDescriptor, "32_FLOAT"}, std::pair{uintDescriptor, "32_UINT"}, std::pair{packedDescriptor, "11_11_10_UINT"}, std::pair{constantAlphaDescriptor, "32_32_32_32_FLOAT with a constant DST_SEL_W"}}) {
            const auto what = std::string("an opaque-white table S# with a ") + name + " T#";
            Require(rejection(descriptor, whiteSampler, what).find(whiteReason) != std::string::npos, what + " was not refused with its reason");
        }
        const auto halfBorder = rejection(floatDescriptor, halfBorderSampler, "a half-border table S#");
        char keyed[96];
        std::snprintf(keyed, sizeof(keyed), ", sampler class 0x%08x, S# %08x %08x %08x %08x): rejected by the driver", Abi::TableSamplerClass, halfBorderSampler[0], halfBorderSampler[1], halfBorderSampler[2], halfBorderSampler[3]);
        Require(halfBorder.find("a sampler table entry using half-border or mirrored-border addressing needs guest border coordinate handling, which is not implemented") != std::string::npos, "a half-border table S# was not refused with its reason: " + halfBorder);
        Require(halfBorder.find(keyed) != std::string::npos, "a refused table S#'s detail does not name its sampler class and S# words (" + std::string(keyed) + "): " + halfBorder);
        const auto opaqueBlack = rejection(floatDescriptor, opaqueBlackHalfBorderSampler, "an opaque-black half-border table S#");
        Require(opaqueBlack.find("a sampler table entry with an opaque black border needs dynamic texture BC-swizzle pairing, which is not implemented") != std::string::npos, "an opaque-black half-border table S# was not refused with its first reason: " + opaqueBlack);
        const auto colorTable = rejection(floatDescriptor, colorTableHalfBorderSampler, "a border-color-table half-border table S#");
        Require(colorTable.find("a sampler that reads border color table entry 0 through the bindless heap is not implemented") != std::string::npos, "a border-color-table half-border table S# was not refused with its first reason: " + colorTable);
        const auto borderTotals = borderService.Totals();
        const auto samplerRefusals = borderTotals.refusals[static_cast<std::size_t>(AgcDriver::Graphics::BindlessRefusalKind::Sampler)];
        const auto tableRefusals = borderTotals.refusals[static_cast<std::size_t>(AgcDriver::Graphics::BindlessRefusalKind::BorderTable)];
        Require(samplerRefusals == 16u && tableRefusals == 6u, "table S# border refusals were not counted as 16 sampler and 6 border-table refusals: " + std::to_string(samplerRefusals) + " and " + std::to_string(tableRefusals));
        recorder.Sync();
        std::cout << "driver table S# borders: clamp-to-edge shares 1 sampler slot across numeric classes, transparent black and opaque white take a float and an integer slot each, " << samplerRefusals << " sampler and " << tableRefusals << " border-table refusals\n";
    }
    recorder.Sync();
    recorder.FlushDeferredReleases();
}

void oneDimensionalArrayTests(const Device& device) {
    using ShaderRecompiler::ResourceMaterializer;
    auto context = device.GetContext();
    context.limits.maxImageArrayLayers = std::min(context.limits.maxImageArrayLayers, GuestBlock::Surfaces);
    AgcDriver::Graphics::TextureDetiler detiler(context);
    context.detiler = &detiler;
    GuestBlock block;
    ShaderRecompiler::ImageResource image{};
    image.resourceClass = ShaderRecompiler::ImageResourceClass::Sampled;
    image.dimension = ShaderRecompiler::RdnaImageDimension::Dim1D;
    image.read = true;
    image.mipCount = 307u;
    const auto modes = ResourceMaterializer::RuntimeImageModes(image);
    const std::uint64_t Interface = ResourceMaterializer::RegisterBindlessInterface(image, modes);
    std::vector<std::uint32_t> words(8u, 0u);
    auto descriptor = GuestDescriptor(block.Surface(0), 64u);
    descriptor[2] = (64u - 1u) >> 2u;
    descriptor[3] = (descriptor[3] & ~(0x1fu << 20u) & 0x0fffffffu) | (12u << 28u);
    descriptor[4] = GuestBlock::Surfaces * 2u - 1u;
    std::copy(descriptor.begin(), descriptor.end(), words.begin());
    const auto decoded = AgcDriver::Graphics::DecodeTextureResource(descriptor);
    Require(decoded.dimension == AgcDriver::Graphics::TextureDimension::k1DArray, "the test T# does not decode as a 1D array");
    const auto completeBytes = 2u * AgcDriver::Graphics::DescribeSurface(decoded).layerBytes;
    Require(completeBytes != 0u && completeBytes <= GuestBlock::Bytes, "the fixture cannot hold two complete layers");
    GuestAllocations::Mutation().Remove(block.memory);
    GuestAllocations::Mutation().Add(block.memory, completeBytes, true, true, true);
    struct ClearTextures {
        VkDevice device;
        ~ClearTextures() { AgcDriver::Graphics::ClearCachedTextures(device); }
    } clearTextures{context.device};
    const auto capacities = DescriptorHeap::DeviceCapacities(context);
    BindlessTable table(context, DescriptorHeap::Capacities{std::min(capacities.samplers, 64u), std::min(capacities.sampledImages, 64u), std::min(capacities.storageImages, 64u)});
    Recorder recorder(context, device.Timeline());
    recorder.Activate();
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    TextureService::Options options;
    options.worker = false;
    auto resolver = std::make_shared<AgcDriver::Graphics::DriverBindlessResolver>(context);
    TextureService service(table, resolver, std::make_shared<AgcDriver::Graphics::GuestBindlessMemory>(), options);
    auto serving = context;
    serving.textureService = &service;
    const std::array<BindlessTableRegistration, 1> tables{BindlessTableRegistration{reinterpret_cast<std::uint64_t>(words.data()), 1u, 32u, {BindlessUse{Interface, 0u, {}}}}};
    AgcDriver::Graphics::PrimeBindlessTables(serving, tables);
    AgcDriver::Graphics::ServeBindlessTables(serving, recorder, tables);
    const auto key = Abi::MakeKey(std::span<const std::uint32_t, 8>(words.data(), 8u), Interface, 0u);
    const auto value = service.Find(key);
    Require(value.has_value(), "the 1D-array record was not primed");
    Require(value->fault == 0u, "a 1D read of a 1D-array T# was refused: " + service.Rejection(value->fault).value_or(""));
    Require(value->slot != 0u && service.Owner(key) != nullptr, "a 1D read of a 1D-array T# did not get a texture slot");
    const auto texture = std::static_pointer_cast<AgcDriver::Graphics::Texture>(service.Owner(key));
    const auto installed = service.ImageSlotView(value->slot);
    Require(texture != nullptr && installed == texture->FirstLayerView() && installed != texture->View(), "the texture service did not install the first-layer view of the oversized 1D-array descriptor in its slot");
    recorder.Submit();
    recorder.Sync();
    std::cout << "1D array: a 1D read of a 1D-array T# is served from its first layer\n";
}

void ps4TableTests(const Device& device) {
    using ShaderRecompiler::ResourceMaterializer;
    struct GuestMode {
        bool previous = ShaderRecompiler::GcnGuestShaders();
        GuestMode() { ShaderRecompiler::SetGcnGuestShaders(true); }
        ~GuestMode() { ShaderRecompiler::SetGcnGuestShaders(previous); }
    } guestMode;
    auto context = device.GetContext();
    AgcDriver::Graphics::TextureDetiler detiler(context);
    context.detiler = &detiler;
    GuestBlock block;
    ShaderRecompiler::ImageResource image{};
    image.resourceClass = ShaderRecompiler::ImageResourceClass::Sampled;
    image.dimension = ShaderRecompiler::RdnaImageDimension::Dim2DArray;
    image.cube = true;
    image.read = true;
    const auto modes = ResourceMaterializer::RuntimeImageModes(image);
    const std::uint64_t Interface = ResourceMaterializer::RegisterBindlessInterface(image, modes);
    constexpr std::uint32_t Side = 64u;
    const auto address = block.Surface(0u);
    Require(address >> 46u == 0u, "the guest surface lies above the addresses a PS4 T# holds");
    const auto record = [&](std::uint32_t type, std::uint32_t lastLayer) {
        return std::array<std::uint32_t, 8>{
            static_cast<std::uint32_t>(address >> 8u),
            static_cast<std::uint32_t>((address >> 40u) & 0x3fu) | (10u << 20u),
            (Side - 1u) | ((Side - 1u) << 14u),
            0xf2eu | (13u << 20u) | (type << 28u),
            (Side - 1u) << 13u,
            lastLayer << 13u,
            0x123u,
            0u};
    };
    const std::array<std::array<std::uint32_t, 8>, 2> words{record(11u, 0u), record(13u, 2u)};
    struct ClearTextures {
        VkDevice device;
        ~ClearTextures() { AgcDriver::Graphics::ClearCachedTextures(device); }
    } clearTextures{context.device};
    const auto capacities = DescriptorHeap::DeviceCapacities(context);
    BindlessTable table(context, DescriptorHeap::Capacities{std::min(capacities.samplers, 64u), std::min(capacities.sampledImages, 64u), std::min(capacities.storageImages, 64u)});
    Recorder recorder(context, device.Timeline());
    recorder.Activate();
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    TextureService::Options options;
    options.worker = false;
    TextureService service(table, std::make_shared<AgcDriver::Graphics::DriverBindlessResolver>(context), std::make_shared<AgcDriver::Graphics::GuestBindlessMemory>(), options);
    auto serving = context;
    serving.textureService = &service;
    const std::array<BindlessTableRegistration, 1> tables{BindlessTableRegistration{reinterpret_cast<std::uint64_t>(words.data()), static_cast<std::uint32_t>(words.size()), 32u, {BindlessUse{Interface, 0u, {}}}}};
    AgcDriver::Graphics::PrimeBindlessTables(serving, tables);
    AgcDriver::Graphics::ServeBindlessTables(serving, recorder, tables);
    const std::array<std::uint32_t, 4> sampler{};
    for (const auto& guest : words) {
        const std::string name = guest == words.front() ? "cube" : "2D array";
        const auto key = Abi::MakeKey(guest, Interface, 0u, sampler, true);
        const auto value = service.Find(key);
        Require(value.has_value(), "the PS4 " + name + " record was not primed");
        Require(value->fault == 0u, "a PS4 " + name + " T# was refused: " + service.Rejection(value->fault).value_or(""));
        const auto expected = AgcDriver::Graphics::CachedSampledTexture(context, ShaderRecompiler::GcnImageWords(guest));
        Require(value->slot != 0u && service.Owner(key).get() == expected.get(), "the PS4 " + name + " T# holds another texture than its translated T#");
    }
    recorder.Submit();
    recorder.Sync();
    std::cout << "PS4 tables: cube and 2D array T#s in the PS4 layout are served as their translated T#s\n";
}

void r128Tests(const Device& device) {
    using ShaderRecompiler::ResourceMaterializer;
    auto context = device.GetContext();
    AgcDriver::Graphics::TextureDetiler detiler(context);
    context.detiler = &detiler;
    GuestBlock block;
    ShaderRecompiler::ImageResource image{};
    image.resourceClass = ShaderRecompiler::ImageResourceClass::Sampled;
    image.dimension = ShaderRecompiler::RdnaImageDimension::Dim2D;
    image.read = true;
    auto wide = image;
    image.r128 = true;
    const auto modes = ResourceMaterializer::RuntimeImageModes(image);
    const auto wideModes = ResourceMaterializer::RuntimeImageModes(wide);
    const std::uint64_t Interface = ResourceMaterializer::RegisterBindlessInterface(image, modes);
    const std::uint64_t WideInterface = ResourceMaterializer::RegisterBindlessInterface(wide, wideModes);
    Require(Interface != WideInterface, "a 128-bit image interface shares its id with the 256-bit one");
    {
        std::map<std::uint64_t, std::string> seen{{WideInterface, "the 256-bit image"}};
        const auto checkDistinct = [&](auto mutate, const char* label) {
            auto variant = wide;
            mutate(variant);
            const auto sameModesId = ResourceMaterializer::RegisterBindlessInterface(variant, wideModes);
            Require(seen.emplace(sameModesId, label).second, std::string("bindless interface id collided across ") + label + " with shared modes");
            const auto rebuiltModes = ResourceMaterializer::RuntimeImageModes(variant);
            if (!rebuiltModes.empty()) {
                const auto rebuiltId = ResourceMaterializer::RegisterBindlessInterface(variant, rebuiltModes);
                const auto [owner, inserted] = seen.emplace(rebuiltId, label);
                Require(inserted || owner->second == label, std::string("bindless interface id with rebuilt modes for ") + label + " collided with " + owner->second);
            }
        };
        checkDistinct([](ShaderRecompiler::ImageResource& v) { v.gathered = true; }, "gathered");
        checkDistinct([](ShaderRecompiler::ImageResource& v) { v.layerRowsCompatible = false; }, "layerRowsCompatible");
        checkDistinct([](ShaderRecompiler::ImageResource& v) { v.maxArrayLayers = 6u; }, "maxArrayLayers");
        checkDistinct([](ShaderRecompiler::ImageResource& v) { v.optionalDescriptor = true; }, "optionalDescriptor");
        checkDistinct([](ShaderRecompiler::ImageResource& v) { v.overwrite.proved = true; v.overwrite.fullGroups = 3u; }, "overwrite");
    }
    constexpr std::uint32_t StreamedSide = 512u;
    constexpr std::uint32_t StreamedBase = 2u;
    constexpr std::uint32_t StreamedLast = 9u;
    auto streamed = GuestDescriptor(block.Surface(0u), StreamedSide);
    streamed[3] |= (StreamedBase << 12u) | (StreamedLast << 16u);
    auto chain = GuestDescriptor(block.Surface(4u), GuestBlock::SurfaceSide);
    chain[3] |= 7u << 16u;
    const auto residentBytes = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(AgcDriver::Graphics::R128TextureWords(streamed))).guestBytes;
    auto fullWords = streamed;
    fullWords[3] &= ~(0xfu << 12u);
    const auto fullBytes = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(AgcDriver::Graphics::R128TextureWords(fullWords))).guestBytes;
    Require(residentBytes <= GuestBlock::SurfaceBytes * 4u && fullBytes > GuestBlock::Bytes, "the streamed T#'s resident levels must fit the guest block and its whole chain must not");
    std::vector<std::uint32_t> words(16u, 0u);
    std::copy(streamed.begin(), streamed.end(), words.begin());
    std::copy(chain.begin(), chain.end(), words.begin() + 8);
    struct ClearTextures {
        VkDevice device;
        ~ClearTextures() { AgcDriver::Graphics::ClearCachedTextures(device); }
    } clearTextures{context.device};
    const auto capacities = DescriptorHeap::DeviceCapacities(context);
    BindlessTable table(context, DescriptorHeap::Capacities{std::min(capacities.samplers, 64u), std::min(capacities.sampledImages, 1024u), std::min(capacities.storageImages, 64u)});
    Recorder recorder(context, device.Timeline());
    recorder.Activate();
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    {
        TextureService::Options options;
        options.worker = false;
        TextureService service(table, std::make_shared<AgcDriver::Graphics::DriverBindlessResolver>(context), std::make_shared<AgcDriver::Graphics::GuestBindlessMemory>(), options);
        auto serving = context;
        serving.textureService = &service;
        const std::array<BindlessTableRegistration, 1> tables{BindlessTableRegistration{reinterpret_cast<std::uint64_t>(words.data()), 2u, 32u, {BindlessUse{Interface, 0u, {}}, BindlessUse{WideInterface, 0u, {}}}}};
        AgcDriver::Graphics::PrimeBindlessTables(serving, tables);
        AgcDriver::Graphics::ServeBindlessTables(serving, recorder, tables);
        const auto levels = [&](const std::array<std::uint32_t, 8>& descriptor, std::uint64_t id, const char* name) {
            const auto key = Abi::MakeKey(std::span<const std::uint32_t, 8>(descriptor.data(), 8u), id, 0u);
            const auto value = service.Find(key);
            Require(value.has_value() && value->fault == 0u, std::string(name) + " was refused: " + (value.has_value() ? service.Rejection(value->fault).value_or("") : std::string("no entry")));
            const auto texture = std::static_pointer_cast<AgcDriver::Graphics::Texture>(service.Owner(key));
            Require(texture != nullptr && table.Heap().Live(DescriptorHeap::Array::SampledImages, value->slot), std::string(name) + " has no live texture");
            return std::make_pair(texture, texture->SampledViewRange(false).levels);
        };
        const auto [streamedTexture, streamedLevels] = levels(streamed, Interface, "a 128-bit T# of levels 2..9 of a 512x512 chain whose levels 0 and 1 are not resident");
        Require(streamedLevels == StreamedLast - StreamedBase + 1u && streamedTexture.get() == AgcDriver::Graphics::CachedSampledTexture(context, AgcDriver::Graphics::R128TextureWords(streamed)).get(), "the streamed 128-bit T# did not read as the 128x128 chain of its 8 resident levels: " + std::to_string(streamedLevels) + " levels");
        const auto [chainTexture, chainLevels] = levels(chain, Interface, "a 128-bit T# of levels 0..7");
        const auto [wideTexture, wideLevels] = levels(chain, WideInterface, "a 256-bit T# of levels 0..7 with MAX_MIP 0");
        Require(chainLevels == 8u && wideLevels == 1u && chainTexture != wideTexture, "a 128-bit T# must take its 8 levels from LAST_LEVEL while the same 256-bit T# keeps MAX_MIP's one level: " + std::to_string(chainLevels) + " and " + std::to_string(wideLevels) + " levels");
        recorder.Sync();
        std::cout << "128-bit T#s: a streamed T# past MAX_MIP reads its " << streamedLevels << " resident levels, a full one its " << chainLevels << " levels from LAST_LEVEL\n";
    }
    recorder.Sync();
    recorder.FlushDeferredReleases();
}

int flagTests(bool on) {
    const auto device = [] {
        try {
            return std::make_unique<AgcDriver::VulkanDevice>();
        } catch (const AgcDriver::VulkanUnavailable& error) {
            if (std::getenv("ANYPS5_REQUIRE_VULKAN") != nullptr) throw;
            std::cout << "skipped, no usable Vulkan device: " << error.what() << '\n';
            return std::unique_ptr<AgcDriver::VulkanDevice>{};
        }
    }();
    if (device == nullptr) return Skipped;
    if (on && !device->BindlessImagesEnabled() && !device->BindlessUnsupportedReason().empty()) {
        if (std::getenv("ANYPS5_REQUIRE_VULKAN") != nullptr) throw std::runtime_error("the device lacks " + device->BindlessUnsupportedReason() + " for the bindless heap");
        std::cout << "skipped, the device lacks " << device->BindlessUnsupportedReason() << " for the bindless heap\n";
        return Skipped;
    }
    Require(device->TextureServiceRunning() == on && device->BindlessImagesEnabled() == on, on ? "APS5_BINDLESS_IMAGES=1 did not start the texture service" : "the texture service runs without APS5_BINDLESS_IMAGES=1");
    device->BindlessPresentWait();
    if (!on) {
        Require(!AgcDriver::PushChannel::Live(), "with the heap off, something subscribed to the push channel");
    }
    std::cout << "bindless flag " << (on ? "on" : "off") << ": texture service " << (on ? "running" : "absent") << (on ? "" : ", nothing subscribed to the push channel") << '\n';
    return 0;
}

void rejectionCapTests(const Device& device) {
    Fixture fixture(device);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    constexpr std::uint32_t RefusedCount = static_cast<std::uint32_t>(TextureService::MaxRejectionDetails) + 16u;
    for (std::uint32_t record = 0; record < RefusedCount; ++record) {
        fixture.records[record].mode = PermanentMode;
        fixture.write(record, false);
    }
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, TextureService::Options{});
    const auto id = service.Register(fixture.Registration(0u, RefusedCount));
    Require(service.WaitPrimed(id, 60000u), "the rejection cap table was not primed");
    const auto totals = service.Totals();
    Require(totals.refused == RefusedCount, "expected " + std::to_string(RefusedCount) + " refused keys, got " + std::to_string(totals.refused));
    Require(totals.rejections == TextureService::MaxRejectionDetails + 1u, "expected " + std::to_string(TextureService::MaxRejectionDetails + 1u) + " retained rejection strings, got " + std::to_string(totals.rejections));
    const auto first = service.Find(fixture.Key(0u));
    Require(first.has_value() && first->fault == 1u && service.Rejection(first->fault).value_or("").find("refuses this T#") != std::string::npos, "the first refused key did not retain its detail string");
    const auto overflow = service.Find(fixture.Key(RefusedCount - 1u));
    Require(overflow.has_value() && overflow->fault == TextureService::MaxRejectionDetails + 1u, "an overflow refused key did not point at the suppressed-details slot");
    Require(service.Rejection(overflow->fault).value_or("").find("suppressed") != std::string::npos, "the overflow rejection entry did not report suppressed details");
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> served{id};
    service.Serve(served, recorder);
    recorder.Sync();
    std::cout << "rejection cap: " << totals.refused << " refused keys stored in " << totals.rejections << " rejection strings\n";
}

void stateConsistencyTests(const Device& device) {
#ifdef APS5_AGC_ALLOCATION_COUNT
    {
        Fixture fixture(device);
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        TextureService::Options options;
        options.worker = false;
        TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        fixture.records[32].image = 0u;
        fixture.write(32u, true);
        const std::array warm{service.Register(fixture.Registration(32u, 1u))};
        service.Serve(warm, recorder);
        recorder.Sync();
        unsigned failed = 0u;
        for (int attempt = 0; attempt < 16; ++attempt) {
            const auto record = static_cast<std::uint32_t>(attempt);
            fixture.records[record].image = 0u;
            fixture.write(record, true);
            const auto key = fixture.Key(record);
            const std::array served{service.Register(fixture.Registration(record, 1u))};
            fixture.resolver->failAllocation = attempt;
            try {
                service.Serve(served, recorder);
            } catch (const std::bad_alloc&) {
                ++failed;
            }
            SetAllocationFailureCountdown_nid_no_patch(-1);
            Require(service.Find(key) == fixture.table->Find(key), "a failed bindless placement split host and shader keys");
            service.Serve(served, recorder);
            const auto retried = service.Find(key);
            Require(retried.has_value() && retried == fixture.table->Find(key), "a bindless entry could not retry failed placement");
            Require(retried->fault == 0u && fixture.table->Heap().Live(DescriptorHeap::Array::SampledImages, retried->slot), "a retried bindless placement did not install a live sampled image");
            recorder.Sync();
        }
        Require(failed != 0u, "the fixture did not inject a bindless placement failure");
    }
    {
        Fixture fixture(device);
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        TextureService::Options options;
        options.worker = false;
        TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        const std::array warm{service.Register(fixture.Registration(32u, 1u))};
        service.Serve(warm, recorder);
        recorder.Sync();
        auto* order = reinterpret_cast<std::uint32_t*>(fixture.indices->Bytes().data());
        unsigned failed = 0u;
        for (int attempt = 0; attempt < 32; ++attempt) {
            const auto first = 100u + 2u * static_cast<std::uint32_t>(attempt);
            const auto key = fixture.Key(first);
            const std::array served{service.Register(fixture.Registration(first, 2u))};
            fixture.resolver->failImage = fixture.records[first].image;
            fixture.resolver->failCommits = 1u;
            fixture.resolver->failAllocation = attempt;
            try {
                service.Serve(served, recorder);
            } catch (const std::bad_alloc&) {
                ++failed;
            }
            SetAllocationFailureCountdown_nid_no_patch(-1);
            fixture.resolver->failAllocation = -1;
            fixture.table->ForgetReportedMisses();
            std::fill_n(order, Fixture::Records, first);
            fixture.table->Publish(recorder);
            fixture.Dispatch(recorder, 0x840u);
            recorder.Sync();
            const auto prepares = fixture.resolver->prepares.load();
            service.Serve(served, recorder);
            Require(fixture.resolver->prepares.load() == prepares, "a queued retry was prepared again from its miss");
            const auto installed = service.Find(key);
            Require(installed.has_value() && installed->fault == 0u && fixture.table->Heap().Live(DescriptorHeap::Array::SampledImages, installed->slot), "a retried key was not installed from its queued batch");
            fixture.resolver->failCommits = 0u;
            recorder.Sync();
        }
        Require(failed != 0u, "the fixture did not inject an allocation failure while a retry was queued");
    }
#endif
    {
        Fixture fixture(device);
        BindlessTable tiny(fixture.context, DescriptorHeap::Capacities{4u, 2u, 2u});
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        TextureService::Options options;
        options.worker = false;
        TextureService service(tiny, fixture.resolver, fixture.memory, options);
        const std::array first{service.Register(fixture.Registration(0u, 1u))};
        const std::array second{service.Register(fixture.Registration(1u, 1u))};
        service.Serve(first, recorder);
        const auto firstSlot = service.Find(fixture.Key(0u));
        Require(firstSlot.has_value() && firstSlot->slot != 0u, "the initial view filled no slot");
        const std::array both{first.front(), second.front()};
        std::string refusal;
        try {
            service.Serve(both, recorder);
        } catch (const std::runtime_error& error) {
            refusal = error.what();
        }
        Require(refusal.find("no free sampled image slot") != std::string::npos, "a full active heap did not report why the draw could not proceed: " + refusal);
        Require(service.Find(fixture.Key(0u)) == firstSlot && !service.Find(fixture.Key(1u)).has_value(), "a full active heap published a replacement over a live view");
        Advance(recorder);
        service.Serve(second, recorder);
        const auto replacement = service.Find(fixture.Key(1u));
        Require(replacement.has_value() && replacement->slot != 0u && replacement->slot != firstSlot->slot, "the pending view did not reuse the completed idle slot in a new generation");
        Require(!service.Find(fixture.Key(0u)).has_value() && service.Totals().imageSlots == 1u, "the full heap kept the old idle view");
        recorder.Sync();
        recorder.FlushDeferredReleases();
    }
    {
        Fixture fixture(device);
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        TextureService service(*fixture.table, fixture.resolver, fixture.memory, TextureService::Options{});
        fixture.memory->StallNextRead();
        const auto busy = service.Register(fixture.Registration(0u, 1u));
        const bool held = fixture.memory->WaitForStalledRead();
        bool failed = false;
        std::uint64_t id = 0;
        if (held) {
            fixture.memory->FailNextRead();
            id = service.Register(fixture.Registration(1u, 1u));
            std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
            const std::array served{id};
            try {
                service.Serve(served, recorder);
            } catch (const std::runtime_error& error) {
                failed = std::string_view(error.what()) == "injected texture table read failure";
            }
        }
        fixture.memory->ResumeRead();
        Require(held, "the worker did not start reading the first table");
        Require(failed, "Serve did not propagate the foreground table read failure");
        Require(service.WaitPrimed(id, 10000u) && service.WaitPrimed(busy, 10000u), "a table whose foreground read failed was left off the worker queue");
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        const std::array served{id};
        service.Serve(served, recorder);
        Require(service.Find(fixture.Key(1u)).has_value(), "the worker's retry of a failed foreground read did not install the record");
        recorder.Sync();
        recorder.FlushDeferredReleases();
    }
    for (const bool descriptorTable : {false, true}) {
        Fixture fixture(device);
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        const auto address = descriptorTable ? fixture.Address(0u) : fixture.resolver->Surface(fixture.records[0].image);
        const auto bytes = descriptorTable ? 32u : TextureService::PageBytes;
        fixture.memory->Unmap(address, bytes);
        TextureService service(*fixture.table, fixture.resolver, fixture.memory, TextureService::Options{});
        const std::array served{service.Register(fixture.Registration(0u, 1u))};
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (service.Totals().workerPrepared == 0u && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        Require(service.Totals().workerPrepared != 0u, "the worker did not prepare before the mapping changed");
        fixture.memory->Remap();
        service.Revalidate(recorder);
        service.Serve(served, recorder);
        const auto entry = service.Find(fixture.Key(0u));
        Require(entry.has_value() && entry->fault == 0u && entry->slot != 0u, "Serve published a stale snapshot after remapping");
        recorder.Sync();
        recorder.FlushDeferredReleases();
    }
    {
        Fixture fixture(device);
        fixture.mask = 15u;
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        TextureService service(*fixture.table, fixture.resolver, fixture.memory, TextureService::Options{});
        const std::array served{service.Register(fixture.Registration(0u, 1u))};
        service.Serve(served, recorder);
        Require(service.Find(fixture.Key(0u)).has_value(), "the registered record was not served before the misses");
        constexpr std::uint32_t Missed = 15u;
        const auto mapping = fixture.memory->MappingSerial();
        fixture.resolver->UnmapAfterPrepares(Missed, fixture.resolver->Surface(1u), static_cast<std::size_t>(Missed) * TextureService::PageBytes);
        fixture.table->ForgetReportedMisses();
        fixture.Dispatch(recorder, 0xd00u);
        recorder.Submit();
        recorder.Sync();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (fixture.memory->MappingSerial() == mapping && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        Require(fixture.memory->MappingSerial() != mapping, "the worker did not prepare the missed records before the unmap");
        service.Serve(served, recorder);
        for (std::uint32_t record = 1; record <= Missed; ++record) {
            const auto entry = service.Find(fixture.Key(record));
            Require(entry.has_value() && entry->fault != 0u, "a miss prepared before its surface was unmapped was installed after the mapping check, record " + std::to_string(record));
        }
        fixture.Dispatch(recorder, 0xd01u);
        recorder.Submit();
        recorder.Sync();
        Require(fixture.Check("misses prepared before an unmap", [](std::uint32_t record) { return record == 0u; }) == 0u, "a dispatch sampled a miss prepared before its surface was unmapped");
        recorder.FlushDeferredReleases();
    }
    for (const bool lazy : {false, true}) {
        Fixture fixture(device, DeviceImageKeys::InitialBuckets, DeviceImageKeys::MaxBuckets, 64u);
        fixture.mask = 15u;
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        TextureService::Options options;
        options.lazy = lazy;
        options.worker = false;
        TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        const std::array<std::uint64_t, 1> whole{service.Register(fixture.Registration(0u, 16u))};
        const std::array<std::uint64_t, 1> upper{service.Register(fixture.Registration(8u, 8u))};
        service.Serve(whole, recorder);
        service.Serve(upper, recorder);
        fixture.Dispatch(recorder, 0xe10u);
        Present(service, recorder);
        const auto key = fixture.Key(5u);
        const auto original = service.Find(key);
        Require(original.has_value() && original->slot != 0u, "the overlapping views did not make record 5 resident");
        fixture.memory->Touch(fixture.resolver->Surface(fixture.records[5].image), TextureService::PageBytes);
        fixture.resolver->reused.insert(fixture.records[5].image);
        const auto before = service.Totals();
        service.Serve(upper, recorder);
        if (!lazy) Require(service.Totals().servedStale == before.servedStale && service.Find(key) == original, "serving the 8-15 view refreshed record 5, which only the 0-15 view holds");
        service.Serve(whole, recorder);
        const auto after = service.Totals();
        Require(after.servedStale - before.servedStale == 1u && service.Find(key) != original, "a rewritten resident image was not refreshed exactly once before the 0-15 view sampled it");
        fixture.Dispatch(recorder, 0xe11u);
        recorder.Submit();
        recorder.Sync();
        Require(fixture.Check(lazy ? "lazy overlapping views" : "overlapping views", [](std::uint32_t) { return true; }) == 0u, "record 5 served stale texels after its image was rewritten");
        recorder.FlushDeferredReleases();
    }
    {
        Fixture fixture(device);
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        TextureService service(*fixture.table, fixture.resolver, fixture.memory, TextureService::Options{});
        struct ResumeOnExit {
            HostMemory& memory;
            ~ResumeOnExit() { memory.ResumeRead(); }
        } resume{*fixture.memory};
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        fixture.memory->StallNextRead();
        const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration(0u, 1u))};
        Require(fixture.memory->WaitForStalledRead(), "the primer did not begin reading the test table");
        service.Serve(served, recorder);
        const auto resident = service.Find(fixture.Key(0u));
        Require(resident && resident->fault == 0u, "Serve did not take over a blocked primer read");
        fixture.memory->ResumeRead();
        recorder.Sync();
    }
    {
        Fixture fixture(device);
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        TextureService::Options options;
        options.worker = false;
        TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration(0u, 2u))};
        fixture.resolver->failImage = fixture.records[0].image;
        fixture.resolver->failCommits = 2u;
        service.Serve(served, recorder);
        const auto other = service.Find(fixture.Key(1u));
        Require(!service.Find(fixture.Key(0u)).has_value() && other && other->fault == 0u, "a temporary allocation error on one table record failed the draw, was cached as a texture fault or kept the other record out");
        Require(service.Totals().deferredKeys == 2u, "the record whose allocation failed was not kept for a retry: " + std::to_string(service.Totals().deferredKeys) + " deferred");
        service.Serve(served, recorder);
        const auto retried = service.Find(fixture.Key(0u));
        Require(retried && retried->fault == 0u, "allocation recovery did not retry the pending texture");
        recorder.Sync();
    }
    {
        Fixture fixture(device);
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        TextureService::Options options;
        options.worker = false;
        TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration(0u, 1u))};
        fixture.resolver->remapDuringCommit = true;
        service.Serve(served, recorder);
        const auto resolved = service.Find(fixture.Key(0u));
        Require(resolved && resolved->fault == 0u && service.Totals().deferredKeys == 1u, "a refusal made while the mapping changed failed the draw or was cached instead of resolved again");
        recorder.Sync();
    }
    {
        Fixture fixture(device);
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        TextureService::Options options;
        options.worker = false;
        TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration(0u, 1u))};
        fixture.memory->FailNextRead();
        bool failed = false;
        try {
            service.Serve(served, recorder);
        } catch (const std::runtime_error& error) {
            failed = std::string_view(error.what()) == "injected texture table read failure";
        }
        Require(failed, "the table read failure did not propagate to Serve");
        service.Serve(served, recorder);
        const auto resolved = service.Find(fixture.Key(0u));
        Require(resolved && resolved->fault == 0u, "Serve could not retry the failed table read");
        recorder.Sync();
    }
    {
        Fixture fixture(device);
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        TextureService service(*fixture.table, fixture.resolver, fixture.memory, TextureService::Options{});
        fixture.memory->FailReads(2u);
        const auto id = service.Register(fixture.Registration(0u, 1u));
        Require(service.WaitPrimed(id, 10000u), "the worker did not read a table again after both of its background reads failed");
        recorder.Sync();
    }
    {
        Fixture fixture(device);
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        TextureService::Options options;
        options.worker = false;
        TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        const std::array<std::uint64_t, 1> first{service.Register(fixture.Registration(0u, 8u))};
        const std::array<std::uint64_t, 1> second{service.Register(fixture.Registration(8u, 8u))};
        service.Serve(first, recorder);
        service.Serve(second, recorder);
        fixture.records[0] = fixture.records[8];
        fixture.write(0u, true);
        const auto targetImage = fixture.records[8].image;
        fixture.memory->delayedSurface = fixture.resolver->Surface(targetImage);
        fixture.resolver->reused.insert(targetImage);
        const auto before = service.Totals();
        service.Serve(first, recorder);
        const auto after = service.Totals();
        Require(fixture.memory->rejectedServedCollection && fixture.memory->delayedSurface == 0u,
                "Serve did not retry the sampled range after merged collection failed");
        Require(after.servedStale - before.servedStale == 1u, "rewriting a record to an already-resident key did not revalidate its surface on Serve");
        recorder.Sync();
        recorder.FlushDeferredReleases();
    }
    {
        Fixture fixture(device, DeviceImageKeys::InitialBuckets, DeviceImageKeys::MaxBuckets, 64u);
        fixture.mask = 15u;
        fixture.resolver->dcc = {3u};
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        TextureService::Options options;
        options.lazy = true;
        options.worker = false;
        TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration())};
        service.Serve(served, recorder);
        fixture.Dispatch(recorder, 0xe00u);
        Present(service, recorder);
        const auto before = service.Totals();
        service.Serve(served, recorder);
        const auto after = service.Totals();
        Require(after.refreshed - before.refreshed == 1u && after.dccRefreshed - before.dccRefreshed == 1u, "lazy mode did not refresh a resident per-use DCC entry on Serve");
        recorder.Sync();
        recorder.FlushDeferredReleases();
    }
    {
        Fixture fixture(device);
        BindlessTable tiny(fixture.context, DescriptorHeap::Capacities{4u, 2u, 2u});
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        TextureService::Options options;
        options.worker = false;
        TextureService service(tiny, fixture.resolver, fixture.memory, options);
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration(0u, 1u))};
        service.Serve(served, recorder);
        const auto key = fixture.Key(0u);
        const auto original = service.Find(key);
        Require(original.has_value() && original->slot != 0u && service.Totals().entries == 1u && service.Totals().imageSlots == 1u, "initial tiny-heap entry was not placed");
        fixture.memory->Touch(fixture.resolver->Surface(fixture.records[0].image), TextureService::PageBytes);
        fixture.resolver->reused.insert(fixture.records[0].image);
        const auto before = service.Totals();
        service.Revalidate(recorder);
        const auto after = service.Totals();
        Require(!service.Find(key).has_value() && !tiny.Find(key).has_value() && tiny.Heap().PendingReleases() == 1u && after.entries == 0u && after.imageSlots == 0u && after.pinnedBytes == 0u && after.deferredKeys == before.deferredKeys + 1u, "a replacement with no free or reclaimable slot did not retire the stale entry");
        Advance(recorder);
        recorder.Sync();
        service.Serve(served, recorder);
        const auto current = service.Find(key);
        Require(current.has_value() && Abi::SlotIndex(current->slot) == Abi::SlotIndex(original->slot) && Abi::SlotGeneration(current->slot) != Abi::SlotGeneration(original->slot) && tiny.Heap().Live(DescriptorHeap::Array::SampledImages, current->slot), "the retired stale entry was not admitted again into its completed slot");
        recorder.Sync();
        recorder.FlushDeferredReleases();
    }
    {
        Fixture fixture(device);
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        fixture.memory->Unmap(fixture.Address(0u), 8u * 32u);
        TextureService service(*fixture.table, fixture.resolver, fixture.memory, TextureService::Options{});
        const auto id = service.Register(fixture.Registration(0u, 8u));
        Require(service.WaitPrimed(id, 60000u) && !service.Find(fixture.Key(0u)).has_value(), "unmapped table did not finish initial empty read");
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        fixture.memory->Remap();
        service.Revalidate(recorder);
        const std::array<std::uint64_t, 1> served{id};
        service.Serve(served, recorder);
        for (std::uint32_t record = 0u; record < 8u; ++record) Require(service.Find(fixture.Key(record)).has_value(), "remapped table did not prime record " + std::to_string(record));
        recorder.Sync();
        recorder.FlushDeferredReleases();
    }
    {
        Fixture fixture(device);
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        TextureService service(*fixture.table, fixture.resolver, fixture.memory, TextureService::Options{});
        const auto id = service.Register(fixture.Registration(0u, 8u));
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (service.Totals().workerPrepared == 0u && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        Require(service.Totals().workerPrepared != 0u, "worker did not prepare the table before Serve");
        const auto oldKey = fixture.Key(0u);
        fixture.records[0].image = 9u;
        fixture.write(0u, true);
        const std::array<std::uint64_t, 1> served{id};
        service.Serve(served, recorder);
        Require(service.Find(fixture.Key(0u)).has_value(), "a table rewritten before its first Serve was not redecoded");
        Require(!service.Find(oldKey).has_value(), "the original descriptor reached key admission after its record was rewritten");
        recorder.Sync();
        recorder.FlushDeferredReleases();
    }
    {
        Fixture fixture(device);
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        TextureService::Options options;
        options.worker = false;
        options.idleSubmits = 1u;
        options.maxIdleTables = 2u;
        TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        for (std::uint32_t index = 0u; index < 4u; ++index) {
            const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration(index * 4u, 4u))};
            service.Serve(served, recorder);
            Advance(recorder);
        }
        service.Revalidate(recorder);
        Require(service.Registrations().size() <= options.maxIdleTables, "idle registrations exceeded maxIdleTables after Revalidate: " + std::to_string(service.Registrations().size()));
        recorder.Sync();
        recorder.FlushDeferredReleases();
    }
    {
        Fixture fixture(device);
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        fixture.memory->Unmap(fixture.resolver->Surface(0u), TextureService::PageBytes);
        TextureService service(*fixture.table, fixture.resolver, fixture.memory, TextureService::Options{});
        const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration(0u, 1u))};
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (service.Totals().workerPrepared == 0u && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        Require(service.Totals().workerPrepared != 0u, "the table was not prepared while its surface was unmapped");
        fixture.memory->Remap();
        service.Revalidate(recorder);
        service.Serve(served, recorder);
        const auto resident = service.Find(fixture.Key(0u));
        Require(resident && resident->fault == 0u, "a refusal prepared before remapping was installed after remapping");
        recorder.Sync();
    }
    {
        Fixture fixture(device);
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        TextureService::Options options;
        options.idleSubmits = 1u;
        options.maxIdleTables = 2u;
        TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
        for (std::uint32_t index = 0u; index < 4u; ++index) {
            const auto id = service.Register(fixture.Registration(index, 1u));
            Require(service.WaitPrimed(id, 10000u) && service.Primed(id), "the worker did not finish its unserved table");
        }
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        service.Revalidate(recorder);
        Require(service.Registrations().size() == 4u, "the table limit reclaimed recently primed tables");
        Advance(recorder);
        Advance(recorder);
        service.Revalidate(recorder);
        Require(service.Registrations().size() == options.maxIdleTables, "unserved primed tables could not be reclaimed");
        recorder.Sync();
    }
    {
        Fixture fixture(device);
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        TextureService::Options options;
        options.lazy = true;
        options.worker = false;
        options.idleSubmits = 1u;
        options.maxIdleTables = 2u;
        TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        for (std::uint32_t index = 0u; index < 4u; ++index) static_cast<void>(service.Register(fixture.Registration(index, 1u)));
        service.Revalidate(recorder);
        Require(service.Registrations().size() == 4u, "the table limit reclaimed recent lazy registrations");
        const auto recent = service.Register(fixture.Registration(4u, 1u));
        Advance(recorder);
        Advance(recorder);
        const std::array<std::uint64_t, 1> served{recent};
        service.Serve(served, recorder);
        service.Revalidate(recorder);
        const auto kept = service.Registrations();
        Require(kept.size() == options.maxIdleTables, "unserved lazy registrations could not be reclaimed: " + std::to_string(kept.size()) + " kept");
        Require(std::ranges::any_of(kept, [&](const AgcDriver::Graphics::BindlessTableRegistration& registration) { return registration == fixture.Registration(4u, 1u); }), "the table limit reclaimed a lazy registration served in the open batch");
        Require(service.Register(fixture.Registration(0u, 1u)) != 0u && service.Registrations().size() == options.maxIdleTables + 1u, "a reclaimed lazy registration could not register again");
        recorder.Sync();
    }
    {
        Fixture fixture(device, DeviceImageKeys::InitialBuckets, DeviceImageKeys::MaxBuckets, 64u, 2u);
        fixture.mask = 0u;
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        TextureService::Options options;
        options.lazy = true;
        options.worker = false;
        TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration(0u, 1u))};
        service.Serve(served, recorder);
        fixture.Dispatch(recorder, 0xf00u);
        Present(service, recorder);
        const auto replaced = fixture.Key(0u);
        Require(service.Find(replaced).has_value(), "a lazy miss did not make record 0 resident");
        fixture.records[0].image = (fixture.records[0].image + 1u) % DistinctImages;
        fixture.write(0u, true);
        service.Serve(served, recorder);
        fixture.Dispatch(recorder, 0xf01u);
        Advance(recorder);
        recorder.Sync();
        service.Serve(served, recorder);
        const auto current = service.Find(fixture.Key(0u));
        Require(current.has_value() && current->slot != 0u && !service.Find(replaced).has_value(), "a full heap kept the replaced texture of the served lazy table instead of the new one");
        fixture.Dispatch(recorder, 0xf02u);
        recorder.Submit();
        recorder.Sync();
        Require(fixture.Check("lazy record rewritten under a full heap", [](std::uint32_t) { return true; }) == 0u, "the served lazy table did not sample its new texture");
        recorder.FlushDeferredReleases();
    }
    {
        Fixture fixture(device, DeviceImageKeys::InitialBuckets, DeviceImageKeys::MaxBuckets, 64u, 4u);
        fixture.mask = 0u;
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        TextureService::Options options;
        options.worker = false;
        TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        const std::array<std::uint64_t, 1> drawn{service.Register(fixture.Registration(0u, 1u))};
        const std::array<std::uint64_t, 1> idle{service.Register(fixture.Registration(1u, 1u))};
        const auto rewrite = [&](std::uint32_t image, std::uint32_t pc) {
            fixture.records[0].image = image;
            fixture.write(0u, false);
            service.Serve(drawn, recorder);
            fixture.Dispatch(recorder, pc);
            Advance(recorder);
            recorder.Sync();
            service.Serve(drawn, recorder);
            return fixture.Key(0u);
        };
        service.Serve(drawn, recorder);
        const auto primed = fixture.Key(0u);
        Advance(recorder);
        const auto derived = rewrite(2u, 0xf10u);
        Require(service.Find(primed).has_value() && service.Find(derived).has_value(), "a GPU miss did not make the record the snapshot missed resident");
        Advance(recorder);
        service.Serve(idle, recorder);
        const auto other = fixture.Key(1u);
        Require(service.Find(other).has_value() && service.Totals().imageSlots == 3u, "the idle table did not fill the last image slot");
        Advance(recorder);
        const auto latest = rewrite(3u, 0xf11u);
        Require(service.Find(latest).has_value() && service.Find(derived).has_value() && !service.Find(other).has_value(), "a full heap retired a GPU-derived key of the served table while an idle table's entry could go");
        recorder.Sync();
        recorder.FlushDeferredReleases();
    }
    std::cout << "state consistency: resident-rewrite surface invalidation, lazy per-use refresh, replacement rollback, unmapped remap, misses prepared before an unmap, prepared redecode, idle table reclamation, and slot reclamation in a full heap passed\n";
}

}

void lateBindingTests(const Device& device) {
    Fixture fixture(device);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    options.lateBinding = true;
    fixture.resolver->dcc = {9u};
    fixture.resolver->follows = {40u, 41u};
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration())};
    service.Serve(served, recorder);
    const auto all = [](std::uint32_t) { return true; };
    const auto primed = service.Totals();
    const auto perImage = Fixture::Records / DistinctImages;
    Require(primed.created == Fixture::Records && fixture.memory->Arms() == primed.created + Fixture::Records / DistinctImages, "every entry, and each per-use refresh, was not armed before its resolve: " + std::to_string(fixture.memory->Arms()));
    Require(primed.followEntries == 2u * perImage && primed.snapshotEntries == Fixture::Records - 3u * perImage && primed.oldEntries == perImage, "entries were not classified as follow, snapshot and per-use old-path entries: follow " + std::to_string(primed.followEntries) + ", snapshot " + std::to_string(primed.snapshotEntries) + ", old " + std::to_string(primed.oldEntries));
    fixture.Dispatch(recorder, 0u);
    Advance(recorder);
    recorder.Sync();
    Require(fixture.Check("late binding, primed", all) == 0u, "the primed late-binding heap did not read every texture");

    const auto quiet = service.Totals();
    const auto quietCommits = fixture.resolver->commits.load();
    service.Serve(served, recorder);
    const auto afterQuiet = service.Totals();
    Require(afterQuiet.servedChecked - quiet.servedChecked == perImage && afterQuiet.oldChecked - quiet.oldChecked == perImage, "a serve with no notices checked more than the old-path entries: " + std::to_string(afterQuiet.servedChecked - quiet.servedChecked));
    Require(fixture.resolver->commits.load() - quietCommits == perImage && afterQuiet.reproved == quiet.reproved, "a serve with no notices resolved an entry other than the per-use ones");

    const auto image = 17u;
    std::array<std::uint32_t, 4> texels{1u, 2u, 3u, 4u};
    const auto beforeWrite = service.Totals();
    Require(fixture.memory->TitleWrite(fixture.resolver->Surface(image) + 64u, texels), "a title write to an armed surface did not fire");
    const auto writeCommits = fixture.resolver->commits.load();
    service.Serve(served, recorder);
    const auto afterWrite = service.Totals();
    Require(afterWrite.notices[static_cast<std::size_t>(AgcDriver::PushNotice::Store)] - beforeWrite.notices[static_cast<std::size_t>(AgcDriver::PushNotice::Store)] == 1u, "the title write's notice was not drained once");
    Require(afterWrite.reproved - beforeWrite.reproved == perImage && afterWrite.noticesDirtied - beforeWrite.noticesDirtied == perImage, "the title write did not re-prove exactly the entries over its surface: " + std::to_string(afterWrite.reproved - beforeWrite.reproved));
    Require(fixture.resolver->commits.load() - writeCommits == 2u * perImage, "the title write re-resolved entries beyond its surface and the per-use ones");
    Require(fixture.memory->Armed(fixture.resolver->Surface(image), TextureService::PageBytes), "a re-proved entry did not arm its surface again");

    const auto moved = 18u;
    const auto beforeMove = service.Totals();
    fixture.resolver->reused = {moved};
    Require(fixture.memory->TitleWrite(fixture.resolver->Surface(moved) + 64u, texels), "a title write to a surface whose re-prove views another image did not fire");
    service.Serve(served, recorder);
    const auto afterMove = service.Totals();
    Require(afterMove.reproved - beforeMove.reproved == perImage, "a title write did not re-prove the entries over a surface whose re-prove views another image");
    Require(afterMove.followEntries == beforeMove.followEntries && afterMove.snapshotEntries == beforeMove.snapshotEntries && afterMove.oldEntries == beforeMove.oldEntries, "entries replaced by a re-prove that views another image lost their late-binding class: follow " + std::to_string(afterMove.followEntries) + ", snapshot " + std::to_string(afterMove.snapshotEntries) + ", old " + std::to_string(afterMove.oldEntries));
    service.Serve(served, recorder);
    const auto afterMoveQuiet = service.Totals();
    Require(afterMoveQuiet.oldChecked - afterMove.oldChecked == perImage, "entries replaced by a re-prove that views another image fell to the per-serve old path: " + std::to_string(afterMoveQuiet.oldChecked - afterMove.oldChecked) + " old-path checks in a quiet serve");
    fixture.resolver->reused.clear();
    Require(fixture.memory->TitleWrite(fixture.resolver->Surface(moved) + 64u, texels), "a title write to a surface re-armed by a replacing re-prove did not fire");
    service.Serve(served, recorder);
    Require(service.Totals().reproved - afterMoveQuiet.reproved == perImage, "entries replaced by a re-prove that views another image were not found again by a title write over their surface");

    const auto failing = 22u;
    const auto beforeFailure = service.Totals();
    fixture.resolver->throwing = {failing};
    Require(fixture.memory->TitleWrite(fixture.resolver->Surface(failing) + 64u, texels) && fixture.memory->TitleWrite(fixture.resolver->Surface(failing + 1u) + 64u, texels), "title writes to two armed surfaces did not fire");
    bool failed = false;
    try {
        service.Serve(served, recorder);
    } catch (const std::logic_error&) {
        failed = true;
    }
    Require(failed, "a re-prove whose commit fails did not fail the serve");
    fixture.resolver->throwing.clear();
    service.Serve(served, recorder);
    const auto afterRetry = service.Totals();
    Require(afterRetry.reproved - beforeFailure.reproved == 2u * perImage + 1u, "re-proves left after a failed one were not kept for the next serve: " + std::to_string(afterRetry.reproved - beforeFailure.reproved) + " re-proves for " + std::to_string(2u * perImage) + " dirty entries and one failure");
    service.Serve(served, recorder);
    Require(service.Totals().reproved == afterRetry.reproved, "a serve after the retried re-proves re-proved entries again");

    const auto beforeFollow = service.Totals();
    AgcDriver::PushChannel::NoteProducerWrite(fixture.resolver->Surface(40u), fixture.resolver->Surface(40u) + TextureService::PageBytes, fixture.resolver->Owner(40u));
    AgcDriver::PushChannel::NoteProducerWrite(fixture.resolver->Surface(41u), fixture.resolver->Surface(41u) + TextureService::PageBytes, fixture.resolver->Owner(42u));
    AgcDriver::PushChannel::NoteProducerWrite(fixture.resolver->Surface(50u), fixture.resolver->Surface(50u) + TextureService::PageBytes, fixture.resolver->Owner(50u));
    service.Serve(served, recorder);
    const auto afterFollow = service.Totals();
    Require(afterFollow.noticesFollowed - beforeFollow.noticesFollowed == perImage, "a GPU write into the image an entry views was not followed without a re-prove");
    Require(afterFollow.reproved - beforeFollow.reproved == 2u * perImage, "a GPU write into another image, or over a snapshot entry, did not re-prove the entries over it: " + std::to_string(afterFollow.reproved - beforeFollow.reproved));

    const auto beforeStray = service.Totals();
    AgcDriver::PushChannel::Notify(fixture.resolver->Surface(DistinctImages) + 4u * AgcDriver::PushSubscription::BlockBytes, fixture.resolver->Surface(DistinctImages) + 5u * AgcDriver::PushSubscription::BlockBytes, AgcDriver::PushNotice::Store);
    service.Serve(served, recorder);
    const auto afterStray = service.Totals();
    Require(afterStray.reproved == beforeStray.reproved && afterStray.noticesDirtied == beforeStray.noticesDirtied, "a notice for memory no entry holds re-proved an entry");

    fixture.records[100].image = 60u;
    fixture.write(100u, true);
    service.Serve(served, recorder);
    const auto evicted = fixture.Key(100u);
    Require(service.Find(evicted).has_value(), "a rewritten record's new key was not resolved");

    std::uint32_t burstImage = 120u;
    while (fixture.resolver->Surface(burstImage) / AgcDriver::PushSubscription::BlockBytes != fixture.resolver->Surface(burstImage + 1u) / AgcDriver::PushSubscription::BlockBytes) ++burstImage;
    const auto beforeBurst = service.Totals();
    fixture.memory->Touch(fixture.resolver->Surface(burstImage), 16u);
    for (std::size_t notice = 0; notice < 200000u; ++notice) AgcDriver::PushChannel::Notify(fixture.resolver->Surface(burstImage), fixture.resolver->Surface(burstImage) + 16u, AgcDriver::PushNotice::Cpu);
    service.Serve(served, recorder);
    const auto afterBurst = service.Totals();
    Require(afterBurst.dirtyBlocks - beforeBurst.dirtyBlocks == 1u, "a burst of notices over one block was not coalesced into one dirty block");
    Require(afterBurst.reproved - beforeBurst.reproved == perImage, "a burst of notices over one block did not re-prove exactly the written surface's entries once: " + std::to_string(afterBurst.reproved - beforeBurst.reproved));
    Require((afterBurst.noticesFiltered - beforeBurst.noticesFiltered) + (afterBurst.noticesBeside - beforeBurst.noticesBeside) >= perImage, "a burst of notices over one block re-proved or skipped the unchanged entries of the neighbouring surface: " + std::to_string(afterBurst.noticesFiltered - beforeBurst.noticesFiltered));

    const auto beforeStore = service.Totals();
    AgcDriver::PushChannel::NoteProducerWrite(fixture.resolver->Surface(40u), fixture.resolver->Surface(40u) + TextureService::PageBytes, fixture.resolver->Owner(40u), AgcDriver::PushNotice::Driver);
    service.Serve(served, recorder);
    const auto afterStore = service.Totals();
    Require(afterStore.reproved == beforeStore.reproved && afterStore.noticesFollowed - beforeStore.noticesFollowed == perImage, "a driver store-back of the image an entry views re-proved the entry");
    const auto driverNotices = [](const TextureService::Counts& totals) { return totals.notices[static_cast<std::size_t>(AgcDriver::PushNotice::Driver)]; };
    const auto deviceNotices = [](const TextureService::Counts& totals) { return totals.notices[static_cast<std::size_t>(AgcDriver::PushNotice::Device)]; };
    Require(driverNotices(afterStore) - driverNotices(beforeStore) == 1u && deviceNotices(afterStore) == deviceNotices(beforeStore), "a driver store-back notice was not counted as a driver notice");
    fixture.memory->Touch(fixture.resolver->Surface(40u), 16u);
    AgcDriver::PushChannel::Notify(fixture.resolver->Surface(40u), fixture.resolver->Surface(40u) + TextureService::PageBytes, AgcDriver::PushNotice::Driver);
    service.Serve(served, recorder);
    Require(service.Totals().reproved - afterStore.reproved == perImage, "a driver store outside a store-back did not re-prove the entries over it");
    const auto beforeDevice = service.Totals();
    AgcDriver::PushChannel::NoteProducerWrite(fixture.resolver->Surface(41u), fixture.resolver->Surface(41u) + TextureService::PageBytes, nullptr);
    service.Serve(served, recorder);
    Require(service.Totals().reproved - beforeDevice.reproved == perImage, "a device notice without a producer over unchanged memory did not re-prove the entries over it");

    fixture.Dispatch(recorder, 1u);
    Advance(recorder);
    recorder.Sync();
    Require(fixture.Check("late binding, after notices", all) == 0u, "the heap read a wrong texture after notices and re-proves");
    gpu.unlock();
    service.NotePresent(recorder);
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        service.AfterPresentWait(recorder, 0u);
    }
    Require(service.Totals().unwaitedPresents == 1u, "a late-binding present was not counted as unwaited");
    std::cout << "late binding: entries armed before their resolve, a quiet serve checks only the per-use entries, a title write re-proves only its surface, a GPU write into the viewed image is followed, a stray notice is ignored, a burst over one block is coalesced, a store-back of the viewed image is followed\n";
}

void lateBindingProducerTests(const Device& device) {
    Fixture fixture(device);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    options.lateBinding = true;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto usable = [&](std::uint32_t record) {
        const auto value = service.Find(fixture.Key(record));
        return value.has_value() && value->fault == 0u && fixture.table->Heap().Live(DescriptorHeap::Array::SampledImages, value->slot);
    };
    const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration(0u, 2u))};
    service.Serve(served, recorder);
    Require(usable(0u) && usable(1u) && service.Totals().snapshotEntries == 2u, "both late-bound producer entries must initially resolve from notices");
    const auto control = service.Find(fixture.Key(1u));
    const auto scanned = fixture.resolver->scannedEntries;
    service.Serve(served, recorder);
    Require(fixture.resolver->scannedEntries == scanned, "a serve with no notices scanned the producers of late-bound entries");

    const auto surface = fixture.resolver->Surface(0u);
    fixture.resolver->producer = surface;
    AgcDriver::PushChannel::NoteProducerWrite(surface, surface + TextureService::PageBytes, fixture.resolver->Owner(5u));
    service.Serve(served, recorder);
    const auto withheld = service.Totals();
    Require(!usable(0u) && withheld.snapshotEntries == 1u, "a late-bound entry stayed visible under a pending producer that sent a notice");
    Require(service.Find(fixture.Key(1u)) == control, "a late-bound entry beside the pending producer changed");
    const auto commits = fixture.resolver->commits.load();
    service.Serve(served, recorder);
    service.Revalidate(recorder);
    Require(!usable(0u) && fixture.resolver->commits.load() == commits, "a withheld late-bound entry was resolved while its producer was still pending");
    fixture.resolver->producer.reset();
    service.Serve(served, recorder);
    Require(usable(0u) && service.Totals().snapshotEntries == 2u, "a withheld entry was not bound late again once its producer settled");
    std::array<std::uint32_t, 4> texels{1u, 2u, 3u, 4u};
    const auto reproved = service.Totals().reproved;
    Require(fixture.memory->TitleWrite(surface + 64u, texels), "a title write to a surface bound late again did not fire");
    service.Serve(served, recorder);
    Require(usable(0u) && service.Totals().reproved == reproved + 1u, "an entry bound late again was not re-proved by a title write");

    fixture.resolver->producer = fixture.resolver->Surface(7u);
    const std::array<std::uint64_t, 1> later{service.Register(fixture.Registration(7u, 1u))};
    service.Serve(later, recorder);
    Require(!usable(7u), "an entry created over an already pending producer was served");
    fixture.resolver->producer.reset();
    service.Serve(later, recorder);
    Require(usable(7u), "an entry withheld when it was created did not resolve once its producer settled");
    recorder.Sync();
    std::cout << "late binding: a pending producer withholds an entry, a quiet serve scans none, and the entry is bound late again afterwards\n";
}

void lateBindingEarlyWriteTests(const Device& device) {
    Fixture fixture(device);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    options.lateBinding = true;
    fixture.memory->writeBeforeArm = fixture.resolver->Surface(19u);
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto miss = [&](bool presentAfterSubmit) {
        fixture.table->ForgetReportedMisses();
        if (!presentAfterSubmit) service.NotePresent(recorder);
        fixture.table->Publish(recorder);
        fixture.Dispatch(recorder, 1u);
        recorder.Submit();
        if (presentAfterSubmit) service.NotePresent(recorder);
        recorder.Sync();
        Require(!fixture.table->TakeMisses().empty(), "a dispatch over an empty key table reported no miss");
        return fixture.table->Totals().lateMisses;
    };
    static_cast<void>(recorder.Commands());
    recorder.Submit();
    Require(miss(false) == 0u, "a miss in a batch submitted after a present was counted as repaired a present late");
    Require(miss(true) != 0u, "a miss in a batch submitted before a present was not counted as repaired a present late");
    const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration())};
    service.Serve(served, recorder);
    Require(fixture.memory->writeBeforeArm == 0u, "priming did not arm the surface that is written just before the arm");
    service.Serve(served, recorder);
    const auto settled = service.Totals().reproved;
    Require(settled == Fixture::Records / DistinctImages, "a write between an entry's prepare and its arm did not re-prove exactly the entries over it: " + std::to_string(settled));
    service.Serve(served, recorder);
    Require(service.Totals().reproved == settled, "a write between an entry's prepare and its arm re-proved the entries again in a quiet serve");
    fixture.memory->WriteUncollected(fixture.resolver->Surface(19u));
    fixture.memory->refuseCollect = true;
    service.Serve(served, recorder);
    fixture.memory->refuseCollect = false;
    Require(service.Totals().reproved > settled, "a title write into memory whose writes could not be collected left the entries over it as they were");
    std::cout << "late binding, early write: a write between the prepare and the arm re-proves the entries over it once, and a write that cannot be collected re-proves them too\n";
}

void lateBindingConvertedTests(const Device& device) {
    Fixture fixture(device);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    options.lateBinding = true;
    std::vector<std::byte> keyMemory(2u * TextureService::PageBytes, std::byte{0});
    const auto keys = (reinterpret_cast<std::uint64_t>(keyMemory.data()) + TextureService::PageBytes - 1u) & ~(TextureService::PageBytes - 1u);
    const auto image = 5u;
    fixture.resolver->converted = {image};
    fixture.resolver->inputs = {{image, keys}};
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration())};
    service.Serve(served, recorder);
    const auto perImage = Fixture::Records / DistinctImages;
    const auto primed = service.Totals();
    Require(primed.convertedEntries == perImage && primed.oldPerUse == 0u, "entries whose conversion is recorded at the source write were not classified as converted: " + std::to_string(primed.convertedEntries));
    Require(fixture.memory->Armed(keys, TextureService::PageBytes), "a converted entry's input range was not armed before its resolve");
    const auto quiet = service.Totals();
    service.Serve(served, recorder);
    const auto afterQuiet = service.Totals();
    Require(afterQuiet.refreshed == quiet.refreshed && afterQuiet.reproved == quiet.reproved, "a serve with no notices re-ran the conversion of a converted entry");
    std::array<std::uint32_t, 4> words{1u, 2u, 3u, 4u};
    Require(fixture.memory->TitleWrite(keys + 64u, words), "a title write to a converted entry's input range did not fire");
    service.Serve(served, recorder);
    const auto afterInput = service.Totals();
    Require(afterInput.reproved - afterQuiet.reproved == perImage, "a title write to a converted entry's input range did not re-run its conversion: " + std::to_string(afterInput.reproved - afterQuiet.reproved));
    Require(fixture.memory->Armed(keys, TextureService::PageBytes), "a re-run conversion did not arm its input range again");
    AgcDriver::PushChannel::NoteProducerWrite(fixture.resolver->Surface(image), fixture.resolver->Surface(image) + TextureService::PageBytes, fixture.resolver->Owner(image));
    service.Serve(served, recorder);
    const auto afterSource = service.Totals();
    Require(afterSource.reproved - afterInput.reproved == perImage && afterSource.noticesFollowed == afterInput.noticesFollowed, "a GPU write into a converted entry's source did not re-run its conversion");
    service.Serve(served, recorder);
    Require(service.Totals().reproved == afterSource.reproved, "a serve after a re-run conversion ran it again");
    fixture.Dispatch(recorder, 0u);
    Advance(recorder);
    recorder.Sync();
    Require(fixture.Check("late binding, converted", [](std::uint32_t) { return true; }) == 0u, "the heap read a wrong texture through converted entries");
    std::cout << "late binding, converted entries: armed with their inputs, not re-run by a quiet serve, re-run by a write to their input or their source\n";
}

void lateBindingOldTests(const Device& device) {
    TextureService::Options options;
    options.worker = false;
    options.lateBinding = true;
    Fixture untrapped(device);
    constexpr std::uint32_t Converted = 5u;
    constexpr std::uint32_t Followed = 40u;
    untrapped.resolver->converted = {Converted};
    untrapped.resolver->follows = {Followed};
    Recorder second(untrapped.context, device.Timeline());
    second.Activate();
    untrapped.memory->armable = false;
    TextureService old(*untrapped.table, untrapped.resolver, untrapped.memory, options);
    std::unique_lock again(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> oldServed{old.Register(untrapped.Registration())};
    old.Serve(oldServed, second);
    const auto oldTotals = old.Totals();
    Require(oldTotals.oldEntries == oldTotals.created && oldTotals.followEntries == 0u && oldTotals.snapshotEntries == 0u, "an entry whose surface could not be armed left the old per-serve check");
    std::array<std::uint32_t, 16> words{};
    untrapped.memory->Write(untrapped.resolver->Surface(3u), words);
    old.Serve(oldServed, second);
    const auto afterWrite = old.Totals();
    Require(afterWrite.oldChecked > oldTotals.oldChecked && afterWrite.servedStale > oldTotals.servedStale, "a title write to a surface that could not be armed was not found by the next serve");
    const auto perImage = Fixture::Records / DistinctImages;
    Require(afterWrite.oldPerUse == perImage && afterWrite.refreshed - oldTotals.refreshed == perImage, "converted entries whose surface could not be armed were not refreshed by every serve: " + std::to_string(afterWrite.refreshed - oldTotals.refreshed));
    const auto write = [&](std::uint32_t image, std::uint32_t producer) {
        AgcDriver::PushChannel::NoteProducerWrite(untrapped.resolver->Surface(image), untrapped.resolver->Surface(image) + TextureService::PageBytes, untrapped.resolver->Owner(producer));
    };
    write(Followed, Followed);
    write(Followed + 1u, Followed);
    old.Serve(oldServed, second);
    const auto afterDevice = old.Totals();
    Require(afterDevice.reproved - afterWrite.reproved == perImage && afterDevice.noticesFollowed - afterWrite.noticesFollowed == perImage, "a GPU write into another image over a surface that could not be armed did not re-prove its entries once: " + std::to_string(afterDevice.reproved - afterWrite.reproved));
    old.Serve(oldServed, second);
    Require(old.Totals().reproved == afterDevice.reproved, "a serve after a followed GPU write re-proved entries whose surface could not be armed");
    std::cout << "late binding: entries whose surface could not be armed keep the per-serve check, re-run their conversion every serve and are re-proved by a GPU write into another image\n";
}

void lateBindingHeldArmingTests(const Device& device) {
    Fixture fixture(device);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService::Options options;
    options.worker = false;
    options.lateBinding = true;
    TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto surface = fixture.resolver->Surface(0u);
    fixture.memory->heldArming = surface;
    const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration(0u, 2u))};
    service.Serve(served, recorder);
    const auto held = service.Totals();
    Require(held.oldEntries == 1u && held.snapshotEntries == 1u && !fixture.memory->Armed(surface, TextureService::PageBytes), "an entry whose surface may not be armed yet was armed or did not take the per-serve check");
    std::array<std::uint32_t, 4> texels{1u, 2u, 3u, 4u};
    fixture.memory->Write(surface, texels);
    service.Serve(served, recorder);
    const auto written = service.Totals();
    Require(written.servedStale == held.servedStale + 1u && written.oldEntries == 1u, "a title write to a surface whose arming is held was not found by the next serve");
    service.Serve(served, recorder);
    Require(service.Totals().reproved == written.reproved && service.Totals().oldEntries == 1u, "a serve re-proved an entry whose arming is still held");
    const auto checked = service.Totals().deferredArmChecks;
    for (int turn = 0; turn < 8; ++turn) service.Serve(served, recorder);
    Require(service.Totals().deferredArmChecks == checked, "serves checked a held entry's arming again although nothing was released");
    fixture.memory->heldArming = 0u;
    service.Serve(served, recorder);
    const auto released = service.Totals();
    Require(released.reproved == written.reproved + 1u && released.oldEntries == 0u && released.snapshotEntries == 2u && fixture.memory->Armed(surface, TextureService::PageBytes), "an entry was not armed and bound late by the first serve after its release");
    service.Serve(served, recorder);
    Require(service.Totals().reproved == released.reproved && service.Totals().oldChecked == released.oldChecked, "a quiet serve after the release checked or re-proved the entry again");
    Require(fixture.memory->TitleWrite(surface, texels), "a title write after the release did not fire");
    service.Serve(served, recorder);
    Require(service.Totals().reproved == released.reproved + 1u && service.Totals().snapshotEntries == 2u, "a title write after the release did not re-prove the entry");
    fixture.memory->heldArming = surface;
    static_cast<void>(fixture.memory->TitleWrite(surface, texels));
    service.Serve(served, recorder);
    Require(service.Totals().oldEntries == 1u && service.Totals().snapshotEntries == 1u, "a late-bound entry whose surface was opened and held did not return to the per-serve check");
    fixture.memory->heldArming = 0u;
    service.Revalidate(recorder);
    Require(service.Totals().oldEntries == 0u && service.Totals().snapshotEntries == 2u, "a present after the release did not bind the entry late again");
    fixture.memory->armable = false;
    fixture.memory->heldArming = fixture.resolver->Surface(1u);
    static_cast<void>(fixture.memory->TitleWrite(surface, texels));
    service.Serve(served, recorder);
    const auto unarmable = service.Totals();
    Require(unarmable.oldEntries == 1u, "an entry whose surface can no longer be armed did not take the per-serve check");
    fixture.memory->heldArming = 0u;
    for (int turn = 0; turn < 3; ++turn) service.Serve(served, recorder);
    Require(service.Totals().reproved == unarmable.reproved, "the release of another surface re-proved an entry whose own arming was never held");
    recorder.Sync();
    std::cout << "late binding: an entry whose surface may not be armed yet keeps the per-serve check and is bound late by the first serve after the release\n";
}

void lateBindingHandOverTests(const Device& device) {
    TextureService::Options options;
    options.worker = false;
    options.lateBinding = true;
    auto retiredFixture = std::make_unique<Fixture>(device);
    auto retiredRecorder = std::make_unique<Recorder>(retiredFixture->context, device.Timeline());
    retiredRecorder->Activate();
    auto retired = std::make_unique<TextureService>(*retiredFixture->table, retiredFixture->resolver, retiredFixture->memory, options);
    const std::array<std::uint64_t, 1> retiredServed{retired->Register(retiredFixture->Registration(0u, 256u))};
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        retired->Serve(retiredServed, *retiredRecorder);
    }
    Require(retired->Subscribed(), "a late-binding service that served entries does not take the write notices");
    const auto liveBefore = AgcDriver::PushChannel::Subscriptions();
    {
        TextureService second(*retiredFixture->table, retiredFixture->resolver, retiredFixture->memory, options);
        Require(second.Subscribed() && retired->Subscribed(), "a second live late-binding service did not take the write notices alongside the first");
        Require(AgcDriver::PushChannel::Subscriptions() == liveBefore + 1u, "a second live late-binding service did not add a push channel subscription");
    }
    Require(AgcDriver::PushChannel::Subscriptions() == liveBefore, "tearing down the second service left its push channel subscription");
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        retired->ReleaseNotices();
    }
    Require(!retired->Subscribed() && AgcDriver::PushChannel::Subscriptions() == liveBefore - 1u, "releasing the notices left the service subscribed");
    std::array<std::uint32_t, 4> texels{5u, 6u, 7u, 8u};
    static_cast<void>(retiredFixture->memory->TitleWrite(retiredFixture->resolver->Surface(3u), texels));

    Fixture fixture(device);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    TextureService current(*fixture.table, fixture.resolver, fixture.memory, options);
    Require(current.Subscribed(), "the replacement service did not take the write notices");
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint64_t, 1> served{current.Register(fixture.Registration(0u, 256u))};
    current.Serve(served, recorder);
    const auto quiet = current.Totals();
    current.Serve(served, recorder);
    Require(current.Totals().reproved == quiet.reproved, "a notice from before the hand-over re-proved an entry of the replacement service");
    const auto beforeWrite = current.Totals();
    Require(fixture.memory->TitleWrite(fixture.resolver->Surface(7u), texels), "a title write to an entry armed by the replacement service did not fire");
    current.Serve(served, recorder);
    Require(current.Totals().reproved - beforeWrite.reproved == 1u, "the replacement service did not re-prove the one entry over the written surface: " + std::to_string(current.Totals().reproved - beforeWrite.reproved));
    gpu.unlock();
    retired.reset();
    Require(current.Subscribed(), "tearing down the retired service took the notices from the replacement");
    gpu.lock();
    const auto afterTeardown = current.Totals();
    Require(fixture.memory->TitleWrite(fixture.resolver->Surface(9u), texels), "a title write after the retired service's teardown did not fire");
    current.Serve(served, recorder);
    Require(current.Totals().reproved - afterTeardown.reproved == 1u, "the replacement service stopped taking notices after the retired service's teardown");
    gpu.unlock();
    retiredRecorder.reset();
    retiredFixture.reset();
    std::cout << "late binding: a retired service hands the write notices to its replacement, and its teardown leaves the replacement's notices on\n";
}

void lateBindingLineTests(const Device& device) {
    const auto clock = [] { return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); };
    const auto serveTwice = [&](TextureService::Options options) {
        Fixture fixture(device);
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration(0u, 256u))};
        service.Serve(served, recorder);
        service.Serve(served, recorder);
        const auto serves = service.Totals().lateLines;
        const auto start = clock();
        const auto presentLine = service.TakeLateBindingLine(start + options.lateLinePeriodNanoseconds);
        const auto afterPresent = service.Totals().lateLines;
        service.Serve(served, recorder);
        const auto afterServe = service.Totals().lateLines;
        const auto early = service.TakeLateBindingLine(start + options.lateLinePeriodNanoseconds + 1u);
        return std::array<std::uint64_t, 5>{serves, presentLine.has_value() ? 1u : 0u, afterPresent, afterServe, early.has_value() ? 1u : 0u};
    };
    TextureService::Options options;
    options.worker = false;
    options.lateBinding = true;
    options.lateLines = true;
    options.lateLinePeriodNanoseconds = 0u;
    const auto unthrottled = serveTwice(options);
    Require(unthrottled[0] == 2u, "serves without a present did not print the late-binding line: " + std::to_string(unthrottled[0]));
    Require(unthrottled[1] == 1u && unthrottled[2] == 3u && unthrottled[3] == 4u, "the present path or a later serve stopped printing the late-binding line");
    options.lateLinePeriodNanoseconds = 10'000'000'000ull;
    const auto throttled = serveTwice(options);
    Require(throttled[0] == 0u, "serves printed the late-binding line before its period");
    Require(throttled[1] == 1u && throttled[2] == 1u, "the present path did not print the late-binding line once its period passed");
    Require(throttled[3] == 1u && throttled[4] == 0u, "the serve and present paths did not share the late-binding line's period");
    options.lateLines = false;
    options.lateLinePeriodNanoseconds = 0u;
    Require(serveTwice(options)[0] == 0u, "serves printed the late-binding line without the stats switch");
    std::cout << "late binding: the late-binding line prints from serves when no present comes, from the present path, and once per period across both\n";
}

void lateBindingEvictionTests(const Device& device) {
    std::array<std::uint32_t, 4> texels{5u, 6u, 7u, 8u};
    TextureService::Options options;
    options.worker = false;
    options.lateBinding = true;
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    {
        Fixture fixture(device, 64u, 64u);
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
        constexpr std::uint32_t Count = 20u;
        const std::array<std::uint64_t, 1> first{service.Register(fixture.Registration(0u, Count))};
        const std::array<std::uint64_t, 1> second{service.Register(fixture.Registration(100u, Count))};
        const auto batch = recorder.OpenSerial();
        service.Serve(first, recorder);
        service.Serve(second, recorder);
        const auto evicted = service.Totals();
        const auto gone = missingRecords(fixture, service, 0u, Count);
        Require(recorder.OpenSerial() == batch && evicted.servingEvictions != 0u && gone != 0u && missingRecords(fixture, service, 100u, Count) == 0u, "the second table of a batch did not take the room of late-bound entries of the first");
        Require(evicted.snapshotEntries == evicted.entries && evicted.oldEntries == 0u, "retired late-bound entries stayed in the binding counts: " + std::to_string(evicted.snapshotEntries) + " of " + std::to_string(evicted.entries));
        for (std::uint32_t record = 0; record < Count; ++record) static_cast<void>(fixture.memory->TitleWrite(fixture.resolver->Surface(fixture.records[record].image) + 64u, texels));
        service.Serve(second, recorder);
        const auto noticed = service.Totals();
        Require(noticed.reproved - evicted.reproved == Count - gone, "title writes over retired and kept entries re-proved " + std::to_string(noticed.reproved - evicted.reproved) + " entries, " + std::to_string(Count - gone) + " are kept");
        recorder.Sync();
        service.Serve(first, recorder);
        Require(missingRecords(fixture, service, 0u, Count) == 0u, "a table whose late-bound entries were retired was not served whole again");
        const auto again = service.Totals();
        for (std::uint32_t record = 0; record < Count; ++record) Require(fixture.memory->TitleWrite(fixture.resolver->Surface(fixture.records[record].image) + 64u, texels), "an entry installed again after its retirement was not armed");
        service.Serve(first, recorder);
        Require(service.Totals().reproved - again.reproved == Count, "title writes did not re-prove every entry installed again after its retirement: " + std::to_string(service.Totals().reproved - again.reproved));
        recorder.Sync();
        std::cout << "late binding with a full key table: " << gone << " late-bound entries retired inside a batch, notices over them ignored, installed again and re-proved\n";
    }
    {
        Fixture fixture(device, 64u, 64u, BindlessTable::DefaultRingCapacity, 6u);
        Recorder recorder(fixture.context, device.Timeline());
        recorder.Activate();
        TextureService service(*fixture.table, fixture.resolver, fixture.memory, options);
        const std::array<std::uint64_t, 1> idle{service.Register(fixture.Registration(10u, 3u))};
        const std::array<std::uint64_t, 1> served{service.Register(fixture.Registration(0u, 2u))};
        service.Serve(idle, recorder);
        Advance(recorder);
        recorder.Sync();
        service.Serve(served, recorder);
        Advance(recorder);
        recorder.Sync();
        Require(service.Totals().imageSlots == 5u, "the two tables did not fill the heap");
        std::uint32_t named = 10u;
        for (std::uint32_t record = 11u; record < 13u; ++record) {
            if (fixture.Key(record) < fixture.Key(named)) named = record;
        }
        fixture.records[1] = fixture.records[named];
        fixture.write(1u, true);
        fixture.resolver->reused = {fixture.records[0].image};
        Require(fixture.memory->TitleWrite(fixture.resolver->Surface(fixture.records[0].image) + 64u, texels), "a title write to an armed surface did not fire");
        const auto before = service.Totals();
        service.Serve(served, recorder);
        const auto after = service.Totals();
        Require(after.reproved - before.reproved == 1u && after.evicted != before.evicted, "a re-prove that views another image did not take a slot of a full heap");
        Require(service.Find(fixture.Key(named)).has_value() && after.created == before.created, "a re-prove retired an entry that the rewritten table of the same serve names");
        recorder.Sync();
        std::cout << "late binding with a full heap: a re-prove takes the slot of an entry that no served table names after its rewrite\n";
    }
}

int main(int argc, char** argv) {
    try {
        const std::string_view mode = argc >= 2 ? argv[1] : "";
        if (mode == "--flag-off") return flagTests(false);
        if (mode == "--flag-on") return flagTests(true);
        if (mode == "--full-key-table") {
            fullKeyTableTests(Device(SoftwareLookup::InstanceProc));
            Require(SoftwareLookup::StaleSlots() == 0u, "a dispatch read a live record whose slot was empty or held a destroyed view");
            return 0;
        }
        std::unique_ptr<Device> device;
        try {
            device = std::make_unique<Device>();
        } catch (const AgcDriver::VulkanUnavailable& error) {
            if (std::getenv("ANYPS5_REQUIRE_VULKAN") != nullptr) throw;
            std::cout << "skipped, no usable Vulkan device: " << error.what() << '\n';
            return Skipped;
        }
        if (mode == "--driver") {
            driverTests(*device);
            driverLateBindingTests(*device);
            driverLateBindingDepthTests(*device);
            driverComposedProducerTests(*device, false, false);
            driverComposedProducerTests(*device, false, true);
            driverComposedProducerTests(*device, true, false);
            driverComposedProducerTests(*device, true, true);
            {
                const ArmedBlocks armed;
                neighbourNoticeTests(*device);
                driverLateBindingTests(*device);
                driverLateBindingDepthTests(*device);
                driverComposedProducerTests(*device, false, false);
                driverComposedProducerTests(*device, false, true);
                driverComposedProducerTests(*device, true, false);
                driverComposedProducerTests(*device, true, true);
            }
            gpuConvertedSamplingTests(*device, true);
            gpuConvertedSamplingTests(*device, false);
            orderedRefreshTests(*device);
            composedRefreshTests(*device);
            r128Tests(*device);
            return 0;
        }
        if (mode == "--per-use-gain") {
            perUseGainTests(*device);
            return 0;
        }
        if (mode == "--ps4-tables") {
            ps4TableTests(*device);
            return 0;
        }
        if (mode == "--one-dimensional-array") {
            oneDimensionalArrayTests(*device);
            return 0;
        }
        if (mode == "--late-binding") {
            lateBindingTests(*device);
            lateBindingProducerTests(*device);
            lateBindingEarlyWriteTests(*device);
            lateBindingConvertedTests(*device);
            lateBindingOldTests(*device);
            lateBindingHeldArmingTests(*device);
            lateBindingHandOverTests(*device);
            lateBindingLineTests(*device);
            lateBindingEvictionTests(*device);
            return 0;
        }
        if (mode == "--pending-producer") {
            pendingProducerTests(*device);
            producerDuringCollectionTests(*device);
            producerSettlesDuringServeTests(*device);
            tableSamplerProducerTests(*device);
            return 0;
        }
        serviceTests(*device);
        lazyTests(*device);
        stormTests(*device);
        fullKeyTableTests(*device);
        retryTests(*device);
        perUseTests(*device);
        descriptorReuseTests(*device);
        budgetTests(*device);
        liveBudgetTests(*device);
        deviceRoomTests(*device);
        deviceRoomFloorTests(*device);
        allocationEvictionTests(*device);
        allocationRepeatTests(*device);
        allocationReachableTests(*device);
        allocationIdleTests(*device);
        allocationFloorTests(*device);
        allocationServeTests(*device);
        allocationGrowthTests(*device);
        allocationRetryTests(*device);
        workerRetirementTests(*device);
        allocationCutoffTests(*device);
        failedRetirementTests(*device);
        fixedBudgetAllocationTests(*device);
        keepRecentTests(*device);
        lazyLiveBudgetTests(*device);
        sharedBudgetTests(*device);
        rejectionCapTests(*device);
        stateConsistencyTests(*device);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "texture service test failed: " << error.what() << '\n';
        return 1;
    }
}
