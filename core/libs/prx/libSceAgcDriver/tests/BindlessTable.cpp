#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BindlessTable.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "BindlessImageAbi.hpp"
#include "BindlessLookup_spv.h"
#include "execution/FixtureDeviceSelection.hpp"
#include <SDL_loadso.h>
#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <chrono>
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
#include <random>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::BindlessTable;
using AgcDriver::Graphics::Buffer;
using AgcDriver::Graphics::Check;
using AgcDriver::Graphics::Context;
using AgcDriver::Graphics::DescriptorHeap;
using AgcDriver::Graphics::DeviceImageKeys;
using AgcDriver::Graphics::DeviceImageValue;
using AgcDriver::Graphics::Recorder;
using AgcDriver::Graphics::Require;
namespace Abi = ShaderRecompiler::BindlessImageAbi;
namespace Table = ShaderRecompiler::DeviceImageTableAbi;

constexpr int Skipped = 77;
constexpr std::uint32_t Side = 64u;
constexpr std::uint32_t DistinctImages = 256u;
constexpr std::uint64_t InterfaceId = 0x123456789abcdef0ull;
constexpr VkBufferUsageFlags AddressUsage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;

struct Push {
    std::uint64_t header;
    std::uint64_t descriptors;
    std::uint64_t indices;
    std::uint64_t results;
    std::uint64_t slots;
    std::uint64_t samplers;
    std::uint32_t interfaceLow;
    std::uint32_t interfaceHigh;
    std::uint32_t mode;
    std::uint32_t iterations;
    std::uint32_t listMask;
    std::uint32_t pc;
};

class Device {
public:
    Device() {
#ifdef _WIN32
        library = SDL_LoadObject("vulkan-1.dll");
#elif defined(__APPLE__)
        library = SDL_LoadObject("libvulkan.1.dylib");
#else
        library = SDL_LoadObject("libvulkan.so.1");
#endif
        if (library == nullptr) throw AgcDriver::VulkanUnavailable("cannot load Vulkan");
        try {
            instanceProc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_LoadFunction(library, "vkGetInstanceProcAddr"));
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
            std::uint32_t selectedTimestampBits = 0;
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
                if (DescriptorHeap::DeviceCapacities(probeContext).sampledImages < 33003u) continue;
                std::uint32_t queueCount = 0;
                queues(physical, &queueCount, nullptr);
                std::vector<VkQueueFamilyProperties> families(queueCount);
                queues(physical, &queueCount, families.data());
                std::uint32_t candidateFamily = queueCount;
                for (std::uint32_t index = 0; index < queueCount; ++index) {
                    if ((families[index].queueFlags & VK_QUEUE_COMPUTE_BIT) == 0) continue;
                    if (candidateFamily == queueCount || (families[candidateFamily].timestampValidBits == 0u && families[index].timestampValidBits != 0u)) candidateFamily = index;
                }
                if (candidateFamily >= queueCount) continue;
                context.physical = physical;
                properties = candidate;
                available = std::move(candidateExtensions);
                supportedRobustness = robustness;
                supported12 = features12;
                supported = features;
                family = candidateFamily;
                selectedTimestampBits = families[candidateFamily].timestampValidBits;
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
            VkPhysicalDeviceFeatures enabled{};
            enabled.shaderInt64 = VK_TRUE;
            enabled.shaderSampledImageArrayDynamicIndexing = VK_TRUE;
            timestampBits = selectedTimestampBits;
            const float priority = 1;
            VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
            queue.queueFamilyIndex = family;
            queue.queueCount = 1;
            queue.pQueuePriorities = &priority;
            std::vector<const char*> extensionNames{VK_EXT_ROBUSTNESS_2_EXTENSION_NAME};
            extensionNames.push_back(VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME);
            if (enabled12.timelineSemaphore == VK_TRUE) extensionNames.push_back(VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME);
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
            std::cout << "Vulkan device [" << selectedDeviceIndex << "]: " << properties.deviceName << ", subgroup " << subgroup.subgroupSize << '\n';
        } catch (...) {
            release();
            throw;
        }
    }

    ~Device() { release(); }
    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;
    const Context& GetContext() const { return context; }
    const VkPhysicalDeviceProperties& Properties() const { return properties; }
    bool Timeline() const { return timeline; }
    std::uint32_t TimestampBits() const { return timestampBits; }
    void WaitIdle() const { Check(context.Function<PFN_vkDeviceWaitIdle>("vkDeviceWaitIdle")(context.device), "vkDeviceWaitIdle"); }

private:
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
    std::uint32_t timestampBits = 0;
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
    std::uint32_t Count() const { return static_cast<std::uint32_t>(images.size()); }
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

std::array<std::uint32_t, Table::DescriptorWords> Descriptor(std::uint32_t record) {
    std::array<std::uint32_t, Table::DescriptorWords> words{};
    for (std::uint32_t word = 0; word < words.size(); ++word) words[word] = record * 0x9e3779b9u + word * 0x85ebca6bu + 0x51ed27u;
    return words;
}

std::array<std::uint32_t, Table::DescriptorWords> WithFeedback(std::array<std::uint32_t, Table::DescriptorWords> words, std::uint32_t record) {
    words[Abi::FeedbackWord5] = (words[Abi::FeedbackWord5] & ~Abi::FeedbackMask5) | ((record * 0x2f1u) & Abi::FeedbackMask5);
    words[Abi::FeedbackWord6] = (words[Abi::FeedbackWord6] & ~Abi::FeedbackMask6) | ((record * 0x3du) & Abi::FeedbackMask6);
    return words;
}

Table::Key RecordKey(std::uint32_t record) {
    const auto words = Descriptor(record);
    return Abi::MakeKey(words, InterfaceId, 0u);
}

constexpr std::uint32_t PairSamplers = 32u;
constexpr std::uint32_t PairVariants = 2u;

std::array<std::uint32_t, Table::SamplerWords> PairSampler(std::uint32_t record) {
    return {0x92u, (record % PairSamplers) << 12u, 0u, 0u};
}

std::uint32_t PairVariant(std::uint32_t record) {
    return (record / PairSamplers) % PairVariants;
}

std::uint32_t PairSlot(std::uint32_t record) {
    return 1u + PairVariant(record) * PairSamplers + record % PairSamplers;
}

Table::Key PairImageKey(std::uint32_t record) {
    return Abi::MakeImageKey(Descriptor(record), {InterfaceId, Abi::TableSamplerClass, PairSampler(record)});
}

Table::Key JoinedKey(std::uint32_t record) {
    return Abi::MakeKey(Descriptor(record), InterfaceId, Abi::TableSamplerClass, PairSampler(record));
}

Table::Key PairSamplerKey(std::uint32_t record) {
    return Abi::MakeSamplerKey(PairVariant(record), PairSampler(record));
}

std::uint32_t RecordMode(std::uint32_t record) {
    return (record * 7u) & 0xffu;
}

void keyTests() {
    const auto plain = Descriptor(5u);
    const auto noisy = WithFeedback(plain, 77u);
    Require(plain != noisy, "the feedback test descriptor did not change");
    Require(Abi::MakeKey(plain, InterfaceId, 0u) == Abi::MakeKey(noisy, InterfaceId, 0u), "the bindless key keeps T# streaming-feedback bits");
    auto other = plain;
    other[3] ^= 1u << 12u;
    Require(Abi::MakeKey(plain, InterfaceId, 0u) != Abi::MakeKey(other, InterfaceId, 0u), "the bindless key drops a view field");
    Require(Abi::MakeKey(plain, InterfaceId, 0u) != Abi::MakeKey(plain, InterfaceId + 1u, 0u), "the bindless key drops the interface id");
    const std::array<std::uint32_t, Table::SamplerWords> sampler{1u, 2u, 3u, 4u};
    const auto withSampler = Abi::MakeKey(plain, InterfaceId, 9u, sampler);
    Require(withSampler[Table::SamplerClassWord] == 9u && withSampler[Table::SamplerWord + 3u] == 4u, "the bindless key lost its S# words");
    const std::array<std::uint32_t, Table::SamplerWords> otherSampler{1u, 2u, 3u, 5u};
    const auto imageHalf = Abi::MakeImageKey(plain, {InterfaceId, Abi::TableSamplerClass, sampler});
    Require(imageHalf == Abi::MakeImageKey(plain, {InterfaceId, Abi::TableSamplerClass, otherSampler}) && imageHalf == Abi::MakeImageKey(noisy, {InterfaceId, Abi::TableSamplerClass, sampler}), "the image half of a table sampler's key depends on the S# or the T# feedback bits");
    Require(imageHalf != Abi::MakeImageKey(other, {InterfaceId, Abi::TableSamplerClass, sampler}) && imageHalf != Abi::MakeImageKey(plain, {InterfaceId + 1u, Abi::TableSamplerClass, sampler}) && imageHalf != Abi::MakeKey(plain, InterfaceId, Abi::NoSamplerClass), "the image half of a table sampler's key drops a view field, the interface id or its class");
    auto ps4 = plain;
    ps4[5] = 2u << 13u;
    auto ps4Ignored = ps4;
    ps4Ignored[6] = 0x12345678u;
    ps4Ignored[7] = 0x9abcdef0u;
    auto ps4Layers = ps4;
    ps4Layers[5] = 5u << 13u;
    for (const auto samplerClass : {Abi::TableSamplerClass, Abi::DirectSamplerClass}) {
        const Abi::TableUse use{InterfaceId, samplerClass, sampler};
        Require(Abi::MakeImageKey(ps4, use, true) == Abi::MakeImageKey(ps4Ignored, use, true), "the image half of a PS4 T# keeps the words its translation ignores");
        Require(Abi::MakeImageKey(ps4, use, true) != Abi::MakeImageKey(ps4Layers, use, true), "the image half of a PS4 T# drops its last array layer");
    }
    Require(Abi::MakeImageKey(plain, {InterfaceId, Abi::DirectSamplerClass, sampler}) == Abi::MakeKey(plain, InterfaceId, Abi::DirectSamplerClass, sampler), "a direct sampler's key no longer holds its S#");
    std::set<Table::Key> samplerHalves;
    for (std::uint32_t variant = 0; variant < 2u * Abi::SamplerVariant::NoSampler; ++variant) {
        samplerHalves.insert(Abi::MakeSamplerKey(variant, sampler));
        samplerHalves.insert(Abi::MakeSamplerKey(variant, otherSampler));
    }
    Require(samplerHalves.size() == 4u * Abi::SamplerVariant::NoSampler && !samplerHalves.contains(imageHalf), "two sampler halves of different variants or S# words share a key");
    Require(Abi::PackSlot(5u, 3u) == (5u | (3u << Abi::SlotBits)) && Abi::SlotIndex(Abi::PackSlot(0x3ffffu, 0xfffu)) == 0x3ffffu && Abi::SlotGeneration(Abi::PackSlot(1u, 0xfffu)) == 0xfffu, "slot packing changed");
    Require(!AgcDriver::Graphics::BindlessUnsupported({true, true, true, true, true, true, true, true, true, true, Abi::HeapDescriptorSet + 1u}).has_value(), "a complete feature set was refused");
    const auto missing = AgcDriver::Graphics::BindlessUnsupported({true, true, true, true, true, true, true, false, false, true, Abi::HeapDescriptorSet + 1u});
    Require(missing.has_value() && *missing == "descriptorBindingStorageImageUpdateAfterBind, descriptorBindingUpdateUnusedWhilePending", "the missing bindless features were not named");
    const auto indexing = AgcDriver::Graphics::BindlessUnsupported({true, true, true, true, true, true, true, true, true, false, Abi::HeapDescriptorSet + 1u});
    Require(indexing && indexing->find("shaderSampledImageArrayDynamicIndexing") != std::string::npos, "the heap admitted a device without dynamically indexed sampled images");
    const auto sets = AgcDriver::Graphics::BindlessUnsupported({true, true, true, true, true, true, true, true, true, true, Abi::HeapDescriptorSet});
    Require(sets.has_value() && *sets == "maxBoundDescriptorSets " + std::to_string(Abi::HeapDescriptorSet) + " of " + std::to_string(Abi::HeapDescriptorSet + 1u), "a device without a descriptor set for the heap was not refused");
    std::cout << "bindless key tests passed\n";
}

enum class FixtureKeys { Image, Joined, Halves };

constexpr VkMemoryPropertyFlags HostInputs = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

struct Fixture {
    Fixture(const Device& device, std::uint32_t records, std::uint32_t missing, std::uint32_t list, std::uint32_t workingSet = 0u, std::uint32_t ringCapacity = BindlessTable::DefaultRingCapacity, std::uint32_t peakSlots = 0u, std::uint32_t fixedBuckets = 0u, FixtureKeys keys = FixtureKeys::Image, VkMemoryPropertyFlags inputs = HostInputs) : context(device.GetContext()) {
        const auto capacities = DescriptorHeap::DeviceCapacities(context);
        const auto neededSlots = std::max(peakSlots, records + 1u);
        Require(capacities.sampledImages >= neededSlots, "the device's update-after-bind sampled image limit is below the test's peak slots (" + std::to_string(neededSlots) + "): " + std::to_string(capacities.sampledImages));
        table = std::make_unique<BindlessTable>(context, DescriptorHeap::Capacities{std::min(capacities.samplers, 64u), capacities.sampledImages, std::min(capacities.storageImages, 64u)}, fixedBuckets != 0u ? fixedBuckets : DeviceImageKeys::InitialBuckets, fixedBuckets != 0u ? fixedBuckets : DeviceImageKeys::MaxBuckets, ringCapacity);
        images = std::make_unique<Images>(context, DistinctImages);
        pipeline = std::make_unique<LookupPipeline>(context, table->Heap(), images->View(0));
        total = records + missing;
        descriptors = std::make_shared<Buffer>(context, static_cast<std::size_t>(total) * 32u, AddressUsage, inputs);
        slotList = std::make_shared<Buffer>(context, static_cast<std::size_t>(total) * 4u, AddressUsage, inputs);
        samplerWords = std::make_shared<Buffer>(context, static_cast<std::size_t>(total) * 16u, AddressUsage, inputs);
        auto* samplerDwords = reinterpret_cast<std::uint32_t*>(samplerWords->Bytes().data());
        std::memset(samplerDwords, 0, samplerWords->Bytes().size());
        indices = std::make_shared<Buffer>(context, static_cast<std::size_t>(list) * 4u, AddressUsage, inputs);
        auto* words = reinterpret_cast<std::uint32_t*>(descriptors->Bytes().data());
        auto* slotWords = reinterpret_cast<std::uint32_t*>(slotList->Bytes().data());
        slots.assign(total, 0u);
        for (std::uint32_t record = 0; record < total; ++record) {
            const auto descriptor = WithFeedback(Descriptor(record), record);
            std::copy(descriptor.begin(), descriptor.end(), words + static_cast<std::size_t>(record) * 8u);
            if (record < records) {
                slots[record] = table->Heap().AllocateImage(DescriptorHeap::Array::SampledImages, images->View(record % DistinctImages), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                if (keys == FixtureKeys::Halves) {
                    InsertPair(record);
                } else {
                    const bool joined = keys == FixtureKeys::Joined;
                    Require(table->Insert(joined ? JoinedKey(record) : RecordKey(record), DeviceImageValue{slots[record], RecordMode(record), 0u, joined ? PairSlot(record) : 0u}) == DeviceImageKeys::Insertion::Inserted, "a bindless record was not inserted");
                }
            }
            slotWords[record] = Abi::SlotIndex(slots[record]);
            std::ranges::copy(PairSampler(record), samplerDwords + static_cast<std::size_t>(record) * Table::SamplerWords);
        }
        std::mt19937 random(1234u);
        order.resize(list);
        const auto span = workingSet != 0u ? std::min(workingSet, total) : total;
        for (auto& value : order) value = std::uniform_int_distribution<std::uint32_t>(0u, span - 1u)(random) * (total / span);
        if (missing > 1u) order[0] = records + 1u;
        std::memcpy(indices->Bytes().data(), order.data(), order.size() * 4u);
        listMask = list - 1u;
        Require((list & listMask) == 0u, "the index list is not a power of two");
    }

    std::uint32_t Expected(std::uint32_t id, std::uint32_t iterations, bool direct, std::span<const std::uint32_t> imageOf, std::span<const std::uint32_t> modeOf) const {
        std::uint32_t sum = 0;
        for (std::uint32_t iteration = 0; iteration < iterations; ++iteration) {
            const auto record = order[(id * 7u + iteration * 131u) & listMask];
            const auto x = record & 63u;
            const auto y = (record >> 6u) & 63u;
            if (direct) {
                sum += Images::Texel(0u, x, y);
                continue;
            }
            if (imageOf[record] == ~0u) continue;
            sum += Images::Texel(imageOf[record], x, y) + modeOf[record];
        }
        return sum;
    }

    void InsertPair(std::uint32_t record) {
        static_cast<void>(table->Insert(PairImageKey(record), DeviceImageValue{slots[record], RecordMode(record), 0u, PairVariant(record)}));
        static_cast<void>(table->Insert(PairSamplerKey(record), DeviceImageValue{0u, 0u, 0u, PairSlot(record)}));
    }

    Push MakePush(std::uint32_t mode, std::uint32_t iterations, const Buffer& results, std::uint32_t pc) const {
        return Push{table->HeaderAddress(), descriptors->DeviceAddress(), indices->DeviceAddress(), results.DeviceAddress(), slotList->DeviceAddress(), samplerWords->DeviceAddress(), static_cast<std::uint32_t>(InterfaceId), static_cast<std::uint32_t>(InterfaceId >> 32u), mode, iterations, listMask, pc};
    }

    Context context;
    std::unique_ptr<BindlessTable> table;
    std::unique_ptr<Images> images;
    std::unique_ptr<LookupPipeline> pipeline;
    std::shared_ptr<Buffer> descriptors;
    std::shared_ptr<Buffer> slotList;
    std::shared_ptr<Buffer> samplerWords;
    std::shared_ptr<Buffer> indices;
    std::vector<std::uint32_t> slots;
    std::vector<std::uint32_t> order;
    std::uint32_t total = 0;
    std::uint32_t listMask = 0;
};

std::uint32_t Mismatches(std::span<const std::byte> bytes, std::uint32_t threads, const std::function<std::uint32_t(std::uint32_t)>& expected, std::string_view what) {
    std::uint32_t mismatches = 0;
    const auto* words = reinterpret_cast<const std::uint32_t*>(bytes.data());
    for (std::uint32_t id = 0; id < threads; ++id) {
        const auto want = expected(id);
        if (words[id] == want) continue;
        if (mismatches < 4u) std::cerr << what << ": invocation " << id << " read " << words[id] << ", expected " << want << '\n';
        ++mismatches;
    }
    return mismatches;
}

void gpuTests(const Device& device) {
    constexpr std::uint32_t Records = 33000u;
    constexpr std::uint32_t Missing = 64u;
    constexpr std::uint32_t Groups = 64u;
    constexpr std::uint32_t Threads = Groups * 64u;
    constexpr std::uint32_t Iterations = 4u;
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    Fixture fixture(device, Records, Missing, 1u << 16u, 0u, BindlessTable::DefaultRingCapacity, Records + 3u);
    const auto& context = fixture.context;
    auto& table = *fixture.table;
    std::array<std::shared_ptr<Buffer>, 4> results;
    for (auto& result : results) result = std::make_shared<Buffer>(context, Threads * 4u, AddressUsage);
    Recorder recorder(context, device.Timeline());
    recorder.Activate();
    std::vector<std::uint32_t> imageOf(fixture.total, ~0u);
    std::vector<std::uint32_t> modeOf(fixture.total, 0u);
    for (std::uint32_t record = 0; record < Records; ++record) {
        imageOf[record] = record % DistinctImages;
        modeOf[record] = RecordMode(record);
    }
    std::uint32_t distinctPerSubgroup = 0;
    const auto subgroup = std::max(1u, context.subgroup.subgroupSize);
    for (std::uint32_t first = 0; first < Threads; first += subgroup) {
        std::set<std::uint32_t> seen;
        for (std::uint32_t lane = 0; lane < subgroup; ++lane) seen.insert(fixture.slots[fixture.order[((first + lane) * 7u) & fixture.listMask]]);
        distinctPerSubgroup += static_cast<std::uint32_t>(seen.size());
    }
    std::cout << "lanes of a subgroup read " << static_cast<double>(distinctPerSubgroup) / static_cast<double>(Threads / subgroup) << " distinct heap slots on average (subgroup " << subgroup << ")\n";

    const auto updated = Records / 2u;
    const auto late = Records + 1u;
    fixture.order[7] = updated;
    fixture.order[14] = updated + 1u;
    std::memcpy(fixture.indices->Bytes().data(), fixture.order.data(), fixture.order.size() * 4u);
    const auto lateSlot = fixture.table->Heap().AllocateImage(DescriptorHeap::Array::SampledImages, fixture.images->View(3u), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    const auto keptBefore = recorder.OpenKeptBytes();
    table.Publish(recorder);
    Require(recorder.OpenKeptBytes() - keptBefore == table.Totals().buckets * ShaderRecompiler::DeviceImageTableAbi::BucketBytes,
            "the rebuilt bindless table upload was not charged to the recorder");
    fixture.pipeline->Record(recorder.Commands(), table.Heap(), fixture.MakePush(2u, Iterations, *results[0], 0x111u), Groups);
    Require(table.Insert(RecordKey(updated), DeviceImageValue{fixture.slots[updated + 1u], 0x42u, 0u, 0u}) == DeviceImageKeys::Insertion::Updated, "updating a bindless entry inserted it");
    Require(table.Insert(RecordKey(late), DeviceImageValue{lateSlot, 0x5u, 0u, 0u}) == DeviceImageKeys::Insertion::Inserted, "a late bindless entry was not inserted");
    fixture.pipeline->Record(recorder.Commands(), table.Heap(), fixture.MakePush(2u, Iterations, *results[1], 0x222u), Groups);
    table.Publish(recorder);
    fixture.pipeline->Record(recorder.Commands(), table.Heap(), fixture.MakePush(2u, Iterations, *results[2], 0x333u), Groups);
    fixture.pipeline->Record(recorder.Commands(), table.Heap(), fixture.MakePush(1u, Iterations, *results[3], 0x444u), Groups);
    const auto firstBatch = recorder.OpenSerial();
    recorder.OweHostRead();
    recorder.Submit();
    recorder.Sync();
    std::uint32_t failures = 0;
    failures += Mismatches(results[0]->Bytes(), Threads, [&](std::uint32_t id) { return fixture.Expected(id, Iterations, false, imageOf, modeOf); }, "lookup before the update");
    failures += Mismatches(results[1]->Bytes(), Threads, [&](std::uint32_t id) { return fixture.Expected(id, Iterations, false, imageOf, modeOf); }, "lookup recorded after an unpublished update");
    auto updatedImage = imageOf;
    auto updatedMode = modeOf;
    updatedImage[updated] = (updated + 1u) % DistinctImages;
    updatedMode[updated] = 0x42u;
    updatedImage[late] = 3u;
    updatedMode[late] = 0x5u;
    failures += Mismatches(results[2]->Bytes(), Threads, [&](std::uint32_t id) { return fixture.Expected(id, Iterations, false, updatedImage, updatedMode); }, "lookup after the published update");
    std::vector<std::uint32_t> slotModes(fixture.total, 0u);
    failures += Mismatches(results[3]->Bytes(), Threads, [&](std::uint32_t id) { return fixture.Expected(id, Iterations, false, imageOf, slotModes); }, "slot-indexed reads");
    Require(failures == 0u, std::to_string(failures) + " invocations read wrong bindless results");
    std::cout << "publication ordering and nonuniform lookup tests passed (batch " << firstBatch << ")\n";

    std::set<std::uint32_t> touched;
    for (std::uint32_t id = 0; id < Threads; ++id) {
        for (std::uint32_t iteration = 0; iteration < Iterations; ++iteration) touched.insert(fixture.order[(id * 7u + iteration * 131u) & fixture.listMask]);
    }
    std::set<Table::Key> wantedMisses;
    for (const auto record : touched) {
        if (record >= Records) wantedMisses.insert(RecordKey(record));
    }
    const auto misses = table.TakeMisses();
    std::set<Table::Key> gotMisses;
    std::set<std::uint32_t> pcs;
    for (const auto& miss : misses) {
        gotMisses.insert(miss.key);
        pcs.insert(miss.pc);
    }
    auto wantedWithLate = wantedMisses;
    wantedWithLate.erase(RecordKey(late));
    Require(touched.contains(late) && wantedMisses.contains(RecordKey(late)), "the test's index list never reads the late record");
    Require(gotMisses == wantedMisses, "the miss ring returned " + std::to_string(gotMisses.size()) + " distinct keys, expected " + std::to_string(wantedMisses.size()));
    Require(!pcs.empty() && std::all_of(pcs.begin(), pcs.end(), [](std::uint32_t pc) { return pc == 0x111u || pc == 0x222u; }), "the miss ring records name other program counters than the two dispatches that missed");
    const auto totals = table.Totals();
    Require(totals.drained == 1u && totals.rings == 1u && totals.dropped == 0u, "the miss ring was not drained once after its batch");
    Require(totals.misses == gotMisses.size(), "the GPU appended " + std::to_string(totals.misses) + " ring records for " + std::to_string(gotMisses.size()) + " distinct missing keys: a key missed by many invocations and two dispatches must be reported once");
    Require(table.TakeMisses().empty(), "taken misses came back");
    std::cout << "miss ring round trip passed: " << totals.misses << " records, " << gotMisses.size() << " distinct keys, " << wantedWithLate.size() << " still missing after the late insert\n";

    const auto retiredSlot = fixture.slots[updated + 1u];
    const auto retiredIndex = Abi::SlotIndex(retiredSlot);
    const auto dropped = table.Retire([&](const Table::Key&, const DeviceImageValue& value) { return value.slot == retiredSlot; });
    Require(dropped == 2u && !table.Find(RecordKey(updated)).has_value() && !table.Find(RecordKey(updated + 1u)).has_value() && table.Find(RecordKey(updated + 2u)).has_value(), "retiring a heap slot did not drop exactly its two entries");
    const auto retireSerial = recorder.OpenSerial();
    table.Heap().Release(DescriptorHeap::Array::SampledImages, retiredSlot, retireSerial);
    Require(!table.Heap().Live(DescriptorHeap::Array::SampledImages, retiredSlot) && table.Heap().PendingReleases() == 1u, "a released slot is still live");
    bool staleRefused = false;
    try {
        table.Heap().Release(DescriptorHeap::Array::SampledImages, retiredSlot, retireSerial);
    } catch (const std::runtime_error&) {
        staleRefused = true;
    }
    Require(staleRefused, "a slot was released twice");
    const auto fresh = table.Heap().AllocateImage(DescriptorHeap::Array::SampledImages, fixture.images->View(9u), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    Require(Abi::SlotIndex(fresh) != retiredIndex, "a slot was reused before its retire serial completed");
    const auto unpublished = table.Heap().AllocateImage(DescriptorHeap::Array::SampledImages, fixture.images->View(10u), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    table.Heap().Rollback(DescriptorHeap::Array::SampledImages, unpublished);
    Require(!table.Heap().Live(DescriptorHeap::Array::SampledImages, unpublished) && table.Heap().PendingReleases() == 1u, "a rolled back slot stayed live or waited for a retire serial");
    const auto rolledAgain = table.Heap().AllocateImage(DescriptorHeap::Array::SampledImages, fixture.images->View(10u), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    Require(Abi::SlotIndex(rolledAgain) == Abi::SlotIndex(unpublished) && Abi::SlotGeneration(rolledAgain) != Abi::SlotGeneration(unpublished), "a rolled back slot was not reused at once with a new generation");
    bool staleRollbackRefused = false;
    try {
        table.Heap().Rollback(DescriptorHeap::Array::SampledImages, unpublished);
    } catch (const std::runtime_error&) {
        staleRollbackRefused = true;
    }
    Require(staleRollbackRefused, "a slot was rolled back through a stale generation");
    table.Heap().Rollback(DescriptorHeap::Array::SampledImages, rolledAgain);
    table.Publish(recorder);
    Require(table.Heap().PendingReleases() == 1u, "a slot was freed while its batch was open");
    auto* slotWords = reinterpret_cast<std::uint32_t*>(fixture.slotList->Bytes().data());
    fixture.pipeline->Record(recorder.Commands(), table.Heap(), fixture.MakePush(2u, Iterations, *results[0], 0x555u), Groups);
    recorder.OweHostRead();
    recorder.Submit();
    recorder.Sync();
    auto retiredImage = updatedImage;
    auto retiredMode = updatedMode;
    retiredImage[updated] = ~0u;
    retiredImage[updated + 1u] = ~0u;
    failures = Mismatches(results[0]->Bytes(), Threads, [&](std::uint32_t id) { return fixture.Expected(id, Iterations, false, retiredImage, retiredMode); }, "lookup after a retire");
    Require(failures == 0u, std::to_string(failures) + " invocations read retired bindless entries");
    Require(table.Heap().Collect(recorder.CompletedThrough()) == 1u && table.Heap().PendingReleases() == 0u, "the retired slot was not freed after its batch completed");
    slotWords[updated + 1u] = retiredIndex;
    fixture.pipeline->Record(recorder.Commands(), table.Heap(), fixture.MakePush(1u, Iterations, *results[1], 0x666u), Groups);
    recorder.OweHostRead();
    recorder.Submit();
    recorder.Sync();
    auto nulledSlotImage = imageOf;
    nulledSlotImage[updated + 1u] = ~0u;
    failures = Mismatches(results[1]->Bytes(), Threads, [&](std::uint32_t id) { return fixture.Expected(id, Iterations, false, nulledSlotImage, slotModes); }, "slot read after its release");
    Require(failures == 0u, "a freed heap slot still held its old descriptor");
    const auto reused = table.Heap().AllocateImage(DescriptorHeap::Array::SampledImages, fixture.images->View(11u), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    Require(Abi::SlotIndex(reused) == retiredIndex && Abi::SlotGeneration(reused) == Abi::SlotGeneration(retiredSlot) + 1u, "the freed slot was not reused with the next generation");
    Require(table.Heap().Live(DescriptorHeap::Array::SampledImages, reused) && !table.Heap().Live(DescriptorHeap::Array::SampledImages, retiredSlot), "slot generations do not tell the reused slot from the retired one");
    std::cout << "retire and generation reuse tests passed\n";
    recorder.Sync();
    recorder.FlushDeferredReleases();
}

void pairedLookupTests(const Device& device) {
    constexpr std::uint32_t Records = 1024u;
    constexpr std::uint32_t Groups = 16u;
    constexpr std::uint32_t Threads = Groups * 64u;
    constexpr std::uint32_t MissingImage = 5u;
    constexpr std::uint32_t RefusedImage = 6u;
    constexpr std::uint32_t PlainImage = 7u;
    constexpr std::uint32_t MissingSampler = 11u;
    constexpr std::uint32_t RefusedSampler = 13u;
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    Fixture fixture(device, Records, 0u, Records);
    for (std::uint32_t index = 0; index < Records; ++index) fixture.order[index] = index;
    std::memcpy(fixture.indices->Bytes().data(), fixture.order.data(), fixture.order.size() * 4u);
    auto& table = *fixture.table;
    for (std::uint32_t record = 0; record < Records; ++record) {
        if (record != MissingImage && PairSamplerKey(record) != PairSamplerKey(MissingSampler)) fixture.InsertPair(record);
        else if (record != MissingImage) static_cast<void>(table.Insert(PairImageKey(record), DeviceImageValue{fixture.slots[record], RecordMode(record), 0u, PairVariant(record)}));
    }
    static_cast<void>(table.Insert(PairImageKey(RefusedImage), DeviceImageValue{0u, 0u, 3u, 0u}));
    static_cast<void>(table.Insert(PairImageKey(PlainImage), DeviceImageValue{fixture.slots[PlainImage], RecordMode(PlainImage), 0u, Abi::SamplerVariant::NoSampler}));
    static_cast<void>(table.Insert(PairSamplerKey(RefusedSampler), DeviceImageValue{0u, 0u, 4u, 0u}));
    auto results = std::make_shared<Buffer>(fixture.context, Threads * 4u, AddressUsage);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    const auto expected = [&](bool filled) {
        return [&, filled](std::uint32_t id) {
            const auto record = fixture.order[(id * 7u) & fixture.listMask];
            const auto texel = Images::Texel(record % DistinctImages, record & 63u, (record >> 6u) & 63u) + RecordMode(record);
            if (record == PlainImage) return texel;
            if (record == RefusedImage || PairSamplerKey(record) == PairSamplerKey(RefusedSampler)) return 0u;
            if (!filled && (record == MissingImage || PairSamplerKey(record) == PairSamplerKey(MissingSampler))) return 0u;
            return texel + (PairSlot(record) << 16u);
        };
    };
    const auto run = [&](std::uint32_t pc) {
        table.Publish(recorder);
        fixture.pipeline->Record(recorder.Commands(), table.Heap(), fixture.MakePush(4u, 1u, *results, pc), Groups);
        recorder.OweHostRead();
        recorder.Submit();
        recorder.Sync();
    };
    run(0x991u);
    Require(Mismatches(results->Bytes(), Threads, expected(false), "paired lookup") == 0u, "the image and sampler halves of a table sampler's lookup read wrong results");
    std::set<Table::Key> missed;
    for (const auto& miss : table.TakeMisses()) missed.insert(miss.key);
    auto missingImage = PairImageKey(MissingImage);
    std::ranges::copy(PairSampler(MissingImage), missingImage.begin() + Table::SamplerWord);
    Require(missed == std::set<Table::Key>{missingImage, PairSamplerKey(MissingSampler)}, "a paired lookup did not report exactly the missing image half and the missing sampler half: " + std::to_string(missed.size()) + " keys");
    fixture.InsertPair(MissingImage);
    fixture.InsertPair(MissingSampler);
    run(0x992u);
    Require(Mismatches(results->Bytes(), Threads, expected(true), "paired lookup after the fill") == 0u, "a paired lookup is not exact after its missing halves were inserted");
    Require(table.TakeMisses().empty(), "a filled paired lookup still missed");
    std::cout << "paired lookup passed: " << table.Totals().entries << " entries for " << Records << " images, a missing, refused and samplerless image half, a missing and refused sampler half\n";
    recorder.FlushDeferredReleases();
}

void discardTests(const Device& device) {
    constexpr std::uint32_t Records = 256u;
    constexpr std::uint32_t Missing = 16u;
    constexpr std::uint32_t Groups = 4u;
    constexpr std::uint32_t Threads = Groups * 64u;
    constexpr std::uint32_t Iterations = 4u;
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    Fixture fixture(device, Records, Missing, 1u << 10u);
    auto& table = *fixture.table;
    auto initial = std::make_shared<Buffer>(fixture.context, Threads * 4u, AddressUsage);
    std::array<std::shared_ptr<Buffer>, 2> discarded;
    for (auto& buffer : discarded) buffer = std::make_shared<Buffer>(fixture.context, Threads * 4u, AddressUsage);
    auto result = std::make_shared<Buffer>(fixture.context, Threads * 4u, AddressUsage);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    std::vector<std::uint32_t> imageOf(fixture.total, ~0u);
    std::vector<std::uint32_t> modeOf(fixture.total, 0u);
    for (std::uint32_t record = 0; record < Records; ++record) {
        imageOf[record] = record % DistinctImages;
        modeOf[record] = RecordMode(record);
    }
    table.Publish(recorder);
    fixture.pipeline->Record(recorder.Commands(), table.Heap(), fixture.MakePush(2u, Iterations, *initial, 0x775u), Groups);
    recorder.OweHostRead();
    recorder.Submit();
    recorder.Sync();
    Require(Mismatches(initial->Bytes(), Threads, [&](std::uint32_t id) { return fixture.Expected(id, Iterations, false, imageOf, modeOf); }, "initial lookup before discard") == 0u, "initial lookup before discard failed");
    Require(!table.TakeMisses().empty(), "missing keys were not reported before ForgetReportedMisses");
    table.ForgetReportedMisses();
    std::optional<std::uint32_t> changed;
    for (std::uint32_t id = 0; id < Threads && !changed; ++id) {
        for (std::uint32_t iteration = 0; iteration < Iterations && !changed; ++iteration) {
            const auto key = fixture.order[(id * 7u + iteration * 131u) & fixture.listMask];
            if (key < Records) changed = key;
        }
    }
    Require(changed.has_value(), "the discard fixture does not sample a resident key");
    const auto updated = *changed;
    ++modeOf[updated];
    Require(table.Insert(RecordKey(updated), DeviceImageValue{fixture.slots[updated], modeOf[updated], 0u, 0u}) == DeviceImageKeys::Insertion::Updated,
            "the discard fixture did not update a published key");
    std::shared_ptr<void> held;
    for (const auto& output : discarded) {
        table.Publish(recorder);
        if (output == discarded.back()) held = table.HoldRing();
        fixture.pipeline->Record(recorder.Commands(), table.Heap(), fixture.MakePush(2u, Iterations, *output, 0x777u), Groups);
        Recorder::FailNextSubmitsForTest(1u);
        bool failed = false;
        try {
            recorder.Submit();
        } catch (const std::exception&) {
            failed = true;
        }
        Recorder::FailNextSubmitsForTest(0u);
        Require(failed, "the injected submit failure did not fail the batch");
        Require(table.Totals().pendingRings == 0u, "a discarded batch left its miss ring recorded as pending");
    }
    const auto beforeRelease = table.Totals();
    table.Publish(recorder);
    fixture.pipeline->Record(recorder.Commands(), table.Heap(), fixture.MakePush(2u, Iterations, *result, 0x778u), Groups);
    recorder.OweHostRead();
    recorder.Submit();
    recorder.Sync();
    const auto failures = Mismatches(result->Bytes(), Threads, [&](std::uint32_t id) { return fixture.Expected(id, Iterations, false, imageOf, modeOf); }, "lookup after a discarded publication");
    Require(failures == 0u, std::to_string(failures) + " invocations read a key table whose publication was discarded with its batch");
    Require(!table.TakeMisses().empty(), "a pending seen-table clear was lost when its batch submission failed");
    const auto afterHeld = table.Totals();
    Require(afterHeld.pendingRings == 0u && afterHeld.drained == beforeRelease.drained + 1u, "a discarded batch whose miss ring is held was drained or left pending");
    held.reset();
    Require(table.TakeMisses().empty() && table.Totals().drained == afterHeld.drained && table.Totals().pendingRings == 0u, "releasing the held miss ring of a discarded batch drained it");
    std::cout << "discarded publication tests passed\n";
    recorder.Sync();
    recorder.FlushDeferredReleases();
}

void publishFailureTests(const Device& device) {
    constexpr std::uint32_t Records = 256u;
    constexpr std::uint32_t Missing = 16u;
    constexpr std::uint32_t Groups = 4u;
    constexpr std::uint32_t Threads = Groups * 64u;
    constexpr std::uint32_t Iterations = 4u;
    constexpr std::uint32_t Victim = 3u;
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    Fixture fixture(device, Records, Missing, 1u << 10u);
    auto& table = *fixture.table;
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    std::vector<std::uint32_t> imageOf(fixture.total, ~0u);
    std::vector<std::uint32_t> modeOf(fixture.total, 0u);
    for (std::uint32_t record = 0; record < Records; ++record) {
        imageOf[record] = record % DistinctImages;
        modeOf[record] = RecordMode(record);
    }
    auto results = std::make_shared<Buffer>(fixture.context, Threads * 4u, AddressUsage);
    table.Publish(recorder);
    fixture.pipeline->Record(recorder.Commands(), table.Heap(), fixture.MakePush(2u, Iterations, *results, 0x880u), Groups);
    recorder.OweHostRead();
    recorder.Submit();
    recorder.Sync();
    Require(Mismatches(results->Bytes(), Threads, [&](std::uint32_t id) { return fixture.Expected(id, Iterations, false, imageOf, modeOf); }, "initial lookup before a failed publication") == 0u, "initial lookup before a failed publication failed");

    const auto dropped = table.Retire([&](const Table::Key& key, const DeviceImageValue&) { return key == RecordKey(Victim); });
    Require(dropped == 1u && !table.Find(RecordKey(Victim)).has_value(), "retiring the victim key did not drop exactly its entry");
    imageOf[Victim] = ~0u;
    Recorder::FailNextOpensForTest(1u);
    bool failed = false;
    try {
        table.Publish(recorder);
    } catch (const std::exception&) {
        failed = true;
    }
    Recorder::FailNextOpensForTest(0u);
    Require(failed, "the injected batch-open failure did not fail the publication");
    table.Publish(recorder);
    fixture.pipeline->Record(recorder.Commands(), table.Heap(), fixture.MakePush(2u, Iterations, *results, 0x881u), Groups);
    recorder.OweHostRead();
    recorder.Submit();
    recorder.Sync();
    const auto failures = Mismatches(results->Bytes(), Threads, [&](std::uint32_t id) { return fixture.Expected(id, Iterations, false, imageOf, modeOf); }, "lookup after a failed publication");
    Require(failures == 0u, std::to_string(failures) + " invocations read a retired entry whose failed publication was never retried");
    std::cout << "failed publication retry tests passed\n";
    recorder.Sync();
    recorder.FlushDeferredReleases();
}

void dedupTests(const Device& device) {
    constexpr std::uint32_t Records = 256u;
    constexpr std::uint32_t Missing = 64u;
    constexpr std::uint32_t Ring = 16u;
    constexpr std::uint32_t Groups = 16u;
    constexpr std::uint32_t Threads = Groups * 64u;
    constexpr std::uint32_t Iterations = 4u;
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    Fixture fixture(device, Records, Missing, 1u << 10u, 0u, Ring);
    auto& table = *fixture.table;
    Require(table.RingCapacity() == Ring && table.SeenSlots() >= 64u, "the miss ring capacity was not taken from the constructor");
    auto result = std::make_shared<Buffer>(fixture.context, Threads * 4u, AddressUsage);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    std::vector<std::uint32_t> imageOf(fixture.total, ~0u);
    std::vector<std::uint32_t> modeOf(fixture.total, 0u);
    for (std::uint32_t record = 0; record < Records; ++record) {
        imageOf[record] = record % DistinctImages;
        modeOf[record] = RecordMode(record);
    }
    std::set<std::uint32_t> missing;
    for (std::uint32_t id = 0; id < Threads; ++id) {
        for (std::uint32_t iteration = 0; iteration < Iterations; ++iteration) {
            const auto record = fixture.order[(id * 7u + iteration * 131u) & fixture.listMask];
            if (record >= Records) missing.insert(record);
        }
    }
    Require(missing.size() > 2u * Ring, "the test's index list touches too few missing records: " + std::to_string(missing.size()));
    const auto batch = [&](std::uint32_t pc) {
        const auto before = table.Totals();
        table.Publish(recorder);
        fixture.pipeline->Record(recorder.Commands(), table.Heap(), fixture.MakePush(2u, Iterations, *result, pc), Groups);
        AgcDriver::Graphics::RecordMemoryBarrier(fixture.context, recorder.Commands(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_WRITE_BIT);
        fixture.pipeline->Record(recorder.Commands(), table.Heap(), fixture.MakePush(2u, Iterations, *result, pc + 1u), Groups);
        recorder.OweHostRead();
        recorder.Submit();
        recorder.Sync();
        const auto after = table.Totals();
        return std::pair{after.misses - before.misses, after.dropped - before.dropped};
    };
    std::map<Table::Key, std::uint32_t> recordOf;
    for (const auto record : missing) recordOf.emplace(RecordKey(record), record);
    std::uint32_t batches = 0;
    for (auto remaining = missing.size(); remaining != 0u; ++batches) {
        Require(batches < missing.size(), "the miss storm did not converge");
        const auto [written, dropped] = batch(0x900u + batches * 2u);
        Require(written == remaining, "batch " + std::to_string(batches) + ": the GPU appended " + std::to_string(written) + " ring records for " + std::to_string(remaining) + " distinct missing keys (2 dispatches, about " + std::to_string(Threads * Iterations * 2u / fixture.total) + " reads per key)");
        Require(dropped == remaining - std::min<std::uint64_t>(remaining, Ring), "batch " + std::to_string(batches) + ": " + std::to_string(dropped) + " ring records dropped, expected " + std::to_string(remaining - std::min<std::uint64_t>(remaining, Ring)));
        const auto taken = table.TakeMisses();
        Require(taken.size() == std::min<std::uint64_t>(remaining, Ring), "batch " + std::to_string(batches) + ": took " + std::to_string(taken.size()) + " distinct keys from a ring of " + std::to_string(Ring));
        for (const auto& miss : taken) {
            const auto found = recordOf.find(miss.key);
            Require(found != recordOf.end(), "the miss ring returned a key no invocation missed");
            const auto record = found->second;
            recordOf.erase(found);
            const auto slot = table.Heap().AllocateImage(DescriptorHeap::Array::SampledImages, fixture.images->View(record % DistinctImages), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            Require(table.Insert(RecordKey(record), DeviceImageValue{slot, RecordMode(record), 0u, 0u}) == DeviceImageKeys::Insertion::Inserted, "a reported key was not inserted");
            imageOf[record] = record % DistinctImages;
            modeOf[record] = RecordMode(record);
        }
        remaining -= taken.size();
    }
    Require(recordOf.empty() && batches == (missing.size() + Ring - 1u) / Ring, "every missing key was reported, but over " + std::to_string(batches) + " batches");
    const auto [quiet, quietDropped] = batch(0xa00u);
    Require(quiet == 0u && quietDropped == 0u, "a batch after the fill still missed");
    auto failures = Mismatches(result->Bytes(), Threads, [&](std::uint32_t id) { return fixture.Expected(id, Iterations, false, imageOf, modeOf); }, "lookup after the miss storm was filled");
    Require(failures == 0u, std::to_string(failures) + " invocations read wrong results after the miss storm was filled");
    const auto victim = *missing.begin();
    Require(table.Retire([&](const Table::Key& key, const DeviceImageValue&) { return key == RecordKey(victim); }) == 1u, "the victim entry was not retired");
    auto [again, againDropped] = batch(0xb00u);
    Require(again == 1u && againDropped == 0u && table.TakeMisses().size() == 1u, "a key missed after its entry was retired was not reported again (" + std::to_string(again) + " records)");
    std::tie(again, againDropped) = batch(0xc00u);
    Require(again == 0u, "a key reported since the last clear of the reported-miss set was appended again");
    table.ForgetReportedMisses();
    std::tie(again, againDropped) = batch(0xd00u);
    Require(again == 1u && table.TakeMisses().size() == 1u, "a key still missing after ForgetReportedMisses was not reported again");
    imageOf[victim] = ~0u;
    failures = Mismatches(result->Bytes(), Threads, [&](std::uint32_t id) { return fixture.Expected(id, Iterations, false, imageOf, modeOf); }, "lookup with the retired entry");
    Require(failures == 0u, std::to_string(failures) + " invocations read wrong results around the retired entry");
    std::cout << "miss dedup passed: " << missing.size() << " missing keys read about " << Threads * Iterations * 2u / fixture.total << " times per batch, each reported once per batch through a " << Ring << "-record ring over " << batches << " batches; retire and clear re-report; " << table.Totals().seenClears << " set clears\n";
    recorder.Sync();
    recorder.FlushDeferredReleases();
}

void growthTests(const Device& device) {
    constexpr std::uint32_t Present = 1000u;
    constexpr std::uint32_t Grown = 33000u;
    constexpr std::uint32_t Middle = 17000u;
    constexpr std::uint32_t Groups = 64u;
    constexpr std::uint32_t Threads = Groups * 64u;
    constexpr std::uint32_t Iterations = 4u;
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    Fixture fixture(device, Present, Grown - Present, 1u << 16u, 0u, BindlessTable::DefaultRingCapacity, Grown + 1u);
    auto& table = *fixture.table;
    std::array<std::shared_ptr<Buffer>, 3> results;
    for (auto& result : results) result = std::make_shared<Buffer>(fixture.context, Threads * 4u, AddressUsage);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    std::vector<std::uint32_t> imageOf(fixture.total, ~0u);
    std::vector<std::uint32_t> modeOf(fixture.total, 0u);
    for (std::uint32_t record = 0; record < Present; ++record) {
        imageOf[record] = record % DistinctImages;
        modeOf[record] = RecordMode(record);
    }
    table.Publish(recorder);
    const auto bucketsAtFirst = table.Totals().buckets;
    const auto publishGrowth = [&](std::uint32_t previousBuckets) {
        const auto keptBefore = recorder.OpenKeptBytes();
        table.Publish(recorder);
        const auto expected = (static_cast<std::size_t>(table.Totals().buckets) + previousBuckets) * ShaderRecompiler::DeviceImageTableAbi::BucketBytes;
        Require(recorder.OpenKeptBytes() - keptBefore == expected, "a grown bindless table publication did not charge its staging upload and the retired table to the recorder");
    };
    fixture.pipeline->Record(recorder.Commands(), table.Heap(), fixture.MakePush(2u, Iterations, *results[0], 0x711u), Groups);
    recorder.OweHostRead();
    recorder.Submit();
    auto grownImage = imageOf;
    auto grownMode = modeOf;
    std::vector<std::uint32_t> middleImage;
    std::vector<std::uint32_t> middleMode;
    std::uint32_t bucketsAtMiddle = 0;
    for (std::uint32_t record = Present; record < Grown; ++record) {
        const auto slot = table.Heap().AllocateImage(DescriptorHeap::Array::SampledImages, fixture.images->View(record % DistinctImages), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        Require(table.Insert(RecordKey(record), DeviceImageValue{slot, RecordMode(record), 0u, 0u}) == DeviceImageKeys::Insertion::Inserted, "a bindless record inserted while earlier batches were in flight was not inserted");
        grownImage[record] = record % DistinctImages;
        grownMode[record] = RecordMode(record);
        if (record + 1u != Middle) continue;
        publishGrowth(bucketsAtFirst);
        bucketsAtMiddle = table.Totals().buckets;
        fixture.pipeline->Record(recorder.Commands(), table.Heap(), fixture.MakePush(2u, Iterations, *results[1], 0x722u), Groups);
        recorder.OweHostRead();
        recorder.Submit();
        middleImage = grownImage;
        middleMode = grownMode;
    }
    publishGrowth(bucketsAtMiddle);
    const auto bucketsAtEnd = table.Totals().buckets;
    fixture.pipeline->Record(recorder.Commands(), table.Heap(), fixture.MakePush(2u, Iterations, *results[2], 0x733u), Groups);
    recorder.OweHostRead();
    recorder.Submit();
    recorder.Sync();
    Require(bucketsAtFirst < bucketsAtMiddle && bucketsAtMiddle < bucketsAtEnd, "the key table did not grow between the publications: " + std::to_string(bucketsAtFirst) + ", " + std::to_string(bucketsAtMiddle) + ", " + std::to_string(bucketsAtEnd) + " buckets");
    std::uint32_t failures = 0;
    failures += Mismatches(results[0]->Bytes(), Threads, [&](std::uint32_t id) { return fixture.Expected(id, Iterations, false, imageOf, modeOf); }, "lookup before the growth");
    failures += Mismatches(results[1]->Bytes(), Threads, [&](std::uint32_t id) { return fixture.Expected(id, Iterations, false, middleImage, middleMode); }, "lookup after a growth published while the first batch was in flight");
    failures += Mismatches(results[2]->Bytes(), Threads, [&](std::uint32_t id) { return fixture.Expected(id, Iterations, false, grownImage, grownMode); }, "lookup after a second growth");
    Require(failures == 0u, std::to_string(failures) + " invocations read wrong bindless results across key table growth");
    std::cout << "key table growth across batches in flight passed: " << bucketsAtFirst << " -> " << bucketsAtMiddle << " -> " << bucketsAtEnd << " buckets\n";
    recorder.Sync();
    recorder.FlushDeferredReleases();
}

void displacementTests(const Device& device) {
    constexpr std::uint32_t Buckets = 64u;
    constexpr std::uint32_t Records = 4096u;
    constexpr std::uint32_t List = 64u;
    constexpr std::uint32_t Groups = 1u;
    constexpr std::uint32_t Threads = Groups * 64u;
    constexpr std::uint32_t Iterations = 1u;
    constexpr std::uint32_t Home = 10u;
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    Fixture fixture(device, 0u, Records, List, 0u, BindlessTable::DefaultRingCapacity, Table::ProbeSteps + 2u, Buckets);
    auto& table = *fixture.table;
    const auto homeOf = [&](std::uint32_t record) { return Table::Hash(RecordKey(record)) & (Buckets - 1u); };
    std::vector<std::uint32_t> first;
    std::vector<std::uint32_t> pushed;
    std::vector<std::uint32_t> late;
    for (std::uint32_t record = 0; record < Records; ++record) {
        const auto home = homeOf(record);
        if (home == Home && first.empty()) {
            first.push_back(record);
        } else if (home == Home && late.empty()) {
            late.push_back(record);
        } else if (home == Home + 1u && pushed.size() + 1u < Table::ProbeSteps) {
            pushed.push_back(record);
        }
    }
    Require(first.size() == 1u && late.size() == 1u && pushed.size() + 1u == Table::ProbeSteps, "no collision fixture for the fixed-size bindless table");
    std::vector<std::uint32_t> residents = first;
    residents.insert(residents.end(), pushed.begin(), pushed.end());
    std::vector<std::uint32_t> all = residents;
    all.push_back(late[0]);
    for (std::uint32_t index = 0; index < List; ++index) fixture.order[index] = all[index % all.size()];
    std::memcpy(fixture.indices->Bytes().data(), fixture.order.data(), fixture.order.size() * 4u);
    std::array<std::shared_ptr<Buffer>, 2> results;
    for (auto& result : results) result = std::make_shared<Buffer>(fixture.context, Threads * 4u, AddressUsage);
    Recorder recorder(fixture.context, device.Timeline());
    recorder.Activate();
    std::vector<std::uint32_t> imageOf(fixture.total, ~0u);
    std::vector<std::uint32_t> modeOf(fixture.total, 0u);
    const auto insert = [&](std::uint32_t record) {
        const auto slot = table.Heap().AllocateImage(DescriptorHeap::Array::SampledImages, fixture.images->View(record % DistinctImages), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        Require(table.Insert(RecordKey(record), DeviceImageValue{slot, RecordMode(record), 0u, 0u}) == DeviceImageKeys::Insertion::Inserted, "a bindless record of the collision fixture was not inserted");
    };
    for (const auto record : residents) {
        insert(record);
        imageOf[record] = record % DistinctImages;
        modeOf[record] = RecordMode(record);
    }
    table.Publish(recorder);
    fixture.pipeline->Record(recorder.Commands(), table.Heap(), fixture.MakePush(2u, Iterations, *results[0], 0x811u), Groups);
    const auto before = table.Totals();
    Require(before.uploads == 1u && before.buckets == Buckets, "the first publication of the fixed-size table was not one full upload");
    insert(late[0]);
    auto movedImage = imageOf;
    auto movedMode = modeOf;
    movedImage[late[0]] = late[0] % DistinctImages;
    movedMode[late[0]] = RecordMode(late[0]);
    table.Publish(recorder);
    const auto after = table.Totals();
    Require(after.buckets == Buckets, "the fixed-size bindless table grew");
    Require(after.uploads == before.uploads && after.bucketUpdates >= before.bucketUpdates + 2u, "a displacing insert was not published as bucket updates of the new key's and the moved key's buckets");
    fixture.pipeline->Record(recorder.Commands(), table.Heap(), fixture.MakePush(2u, Iterations, *results[1], 0x822u), Groups);
    recorder.OweHostRead();
    recorder.Submit();
    recorder.Sync();
    std::uint32_t failures = 0;
    failures += Mismatches(results[0]->Bytes(), Threads, [&](std::uint32_t id) { return fixture.Expected(id, Iterations, false, imageOf, modeOf); }, "lookup before the displacing insert");
    failures += Mismatches(results[1]->Bytes(), Threads, [&](std::uint32_t id) { return fixture.Expected(id, Iterations, false, movedImage, movedMode); }, "lookup after an incremental publication that moved a resident key");
    Require(failures == 0u, std::to_string(failures) + " invocations read wrong bindless results after a key moved inside its probe window");
    std::cout << "probe window displacement passed: " << (after.bucketUpdates - before.bucketUpdates) << " bucket updates, " << Buckets << " buckets\n";
    recorder.Sync();
    recorder.FlushDeferredReleases();
}

double Benchmark(const Device& device, std::uint32_t records, std::uint32_t workingSet, VkMemoryPropertyFlags inputs) {
    constexpr std::uint32_t Groups = 16384u;
    constexpr std::uint32_t Threads = Groups * 64u;
    constexpr std::uint32_t Iterations = 16u;
    constexpr std::uint32_t Repeats = 7u;
    Require(records > 0u && records <= DeviceImageKeys::MaxBuckets / 2u - PairSamplers * PairVariants,
            "benchmark record count must be between 1 and the key table's maximum live entries");
    const auto context = device.GetContext();
    Require(device.TimestampBits() != 0u, "the compute queue has no timestamps");
    VkQueryPoolCreateInfo queryInfo{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    queryInfo.queryType = VK_QUERY_TYPE_TIMESTAMP;
    queryInfo.queryCount = 2;
    VkQueryPool queries = VK_NULL_HANDLE;
    Check(context.Function<PFN_vkCreateQueryPool>("vkCreateQueryPool")(context.device, &queryInfo, nullptr, &queries), "vkCreateQueryPool");
    const auto destroyQueries = [&](VkQueryPool pool) {
        context.Function<PFN_vkDestroyQueryPool>("vkDestroyQueryPool")(context.device, pool, nullptr);
    };
    const std::unique_ptr<std::remove_pointer_t<VkQueryPool>, decltype(destroyQueries)> queryOwner(queries, destroyQueries);
    auto results = std::make_shared<Buffer>(context, Threads * 4u, AddressUsage);
    VkCommandBufferAllocateInfo allocation{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocation.commandPool = context.pool;
    allocation.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocation.commandBufferCount = 1;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    Check(context.Function<PFN_vkAllocateCommandBuffers>("vkAllocateCommandBuffers")(context.device, &allocation, &commands), "vkAllocateCommandBuffers");
    const auto publish = [&](Fixture& fixture) {
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        Recorder recorder(context, device.Timeline());
        recorder.Activate();
        fixture.table->Publish(recorder);
        recorder.Submit();
        recorder.Sync();
        recorder.FlushDeferredReleases();
    };
    const std::array<const char*, 7> names{"direct binding", "nonuniform heap index (slot from a buffer)", "BDA T# load + hash + probe + nonuniform heap index", "same, key uniform per subgroup", "image half, then the sampler half of its variant", "BDA T# and S# load + one joined key", "nonuniform heap index (slot from the record)"};
    std::array<double, 7> best{};
    const auto period = static_cast<double>(device.Properties().limits.timestampPeriod);
    std::vector<std::uint32_t> imageOf(records, ~0u);
    std::vector<std::uint32_t> modeOf(records, 0u);
    std::vector<std::uint32_t> slotModes(records, 0u);
    std::vector<std::uint32_t> pairModes(records, 0u);
    for (std::uint32_t record = 0; record < records; ++record) {
        imageOf[record] = record % DistinctImages;
        modeOf[record] = RecordMode(record);
        pairModes[record] = RecordMode(record) + (PairSlot(record) << 16u);
    }
    const auto measure = [&](Fixture& fixture, std::uint32_t mode) {
        best[mode] = 1e30;
        for (std::uint32_t repeat = 0; repeat < Repeats; ++repeat) {
            VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            Check(context.Function<PFN_vkBeginCommandBuffer>("vkBeginCommandBuffer")(commands, &begin), "vkBeginCommandBuffer");
            context.Function<PFN_vkCmdResetQueryPool>("vkCmdResetQueryPool")(commands, queries, 0, 2);
            context.Function<PFN_vkCmdWriteTimestamp>("vkCmdWriteTimestamp")(commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, queries, 0);
            fixture.pipeline->Record(commands, fixture.table->Heap(), fixture.MakePush(mode, Iterations, *results, 0x777u), Groups);
            context.Function<PFN_vkCmdWriteTimestamp>("vkCmdWriteTimestamp")(commands, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, queries, 1);
            AgcDriver::Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
            Check(context.Function<PFN_vkEndCommandBuffer>("vkEndCommandBuffer")(commands), "vkEndCommandBuffer");
            VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
            submit.commandBufferCount = 1;
            submit.pCommandBuffers = &commands;
            Check(context.Function<PFN_vkQueueSubmit>("vkQueueSubmit")(context.queue, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit benchmark");
            Check(context.Function<PFN_vkQueueWaitIdle>("vkQueueWaitIdle")(context.queue), "vkQueueWaitIdle benchmark");
            std::array<std::uint64_t, 2> stamps{};
            Check(context.Function<PFN_vkGetQueryPoolResults>("vkGetQueryPoolResults")(context.device, queries, 0, 2, sizeof(stamps), stamps.data(), sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT), "vkGetQueryPoolResults");
            const auto width = device.TimestampBits();
            const auto mask = ~std::uint64_t{0} >> (64u - width);
            const auto nanoseconds = static_cast<double>((stamps[1] - stamps[0]) & mask) * period;
            best[mode] = std::min(best[mode], nanoseconds);
        }
        const auto samples = static_cast<double>(Threads) * Iterations;
        std::uint32_t mismatches = 0;
        if (mode != 3u) mismatches = Mismatches(results->Bytes(), Threads, [&](std::uint32_t id) { return fixture.Expected(id, Iterations, mode == 0u, imageOf, mode == 1u || mode == 6u ? slotModes : mode == 4u || mode == 5u ? pairModes : modeOf); }, names[mode]);
        std::printf("mode %u %-52s %9.3f ms  %7.4f ns/sample  (%u records, %u read, %s)\n", mode, names[mode], best[mode] / 1e6, best[mode] / samples, records, workingSet != 0u ? std::min(workingSet, records) : records, mode == 3u ? "not checked" : mismatches == 0u ? "results exact" : "RESULTS WRONG");
        Require(mismatches == 0u, std::string(names[mode]) + " read wrong results");
    };
    const auto pairEntries = records + std::min(records, PairSamplers * PairVariants);
    const auto sharedBuckets = std::max<std::uint32_t>(DeviceImageKeys::InitialBuckets, std::bit_ceil(2u * pairEntries));
    const auto run = [&](FixtureKeys keys, std::uint32_t entries, std::initializer_list<std::uint32_t> modes) {
        Fixture fixture(device, records, 0u, 1u << 20u, workingSet, BindlessTable::DefaultRingCapacity, 0u, sharedBuckets, keys, inputs);
        publish(fixture);
        const auto totals = fixture.table->Totals();
        const auto buckets = totals.buckets;
        Require(buckets == sharedBuckets && totals.entries == entries, "a benchmark key table does not hold its entries in the shared number of buckets");
        std::printf("key table: %u entries in %llu buckets, %.1f%% full\n", entries, static_cast<unsigned long long>(buckets), 100.0 * entries / static_cast<double>(buckets));
        for (const auto mode : modes) measure(fixture, mode);
        device.WaitIdle();
    };
    run(FixtureKeys::Image, records, {0u, 1u, 6u, 2u, 3u});
    run(FixtureKeys::Joined, records, {5u});
    run(FixtureKeys::Halves, pairEntries, {4u});
    context.Function<PFN_vkFreeCommandBuffers>("vkFreeCommandBuffers")(context.device, context.pool, 1, &commands);
    device.WaitIdle();
    return (best[2] - best[0]) / (static_cast<double>(Threads) * Iterations);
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
    Require(AgcDriver::Graphics::BindlessImagesRequested() == on, "APS5_BINDLESS_IMAGES does not match the test mode");
    if (on && !device->BindlessImagesEnabled() && !device->BindlessUnsupportedReason().empty()) {
        if (std::getenv("ANYPS5_REQUIRE_VULKAN") != nullptr) throw std::runtime_error("the device lacks " + device->BindlessUnsupportedReason() + " for the bindless heap");
        std::cout << "skipped, the device lacks " << device->BindlessUnsupportedReason() << " for the bindless heap\n";
        return Skipped;
    }
    Require(device->BindlessImagesEnabled() == on, on ? "APS5_BINDLESS_IMAGES=1 did not create the bindless table on a device that supports it" : "the bindless table exists without APS5_BINDLESS_IMAGES=1");
    std::cout << "bindless flag " << (on ? "on" : "off") << ": table " << (device->BindlessImagesEnabled() ? "created" : "absent") << " on " << device->DeviceName() << '\n';
    return 0;
}

}

void capacityTests() {
    Context context{};
    auto& indexed = context.descriptorIndexingLimits;
    indexed.maxDescriptorSetUpdateAfterBindSamplers = indexed.maxPerStageDescriptorUpdateAfterBindSamplers = 1u << 20u;
    indexed.maxDescriptorSetUpdateAfterBindSampledImages = indexed.maxPerStageDescriptorUpdateAfterBindSampledImages = 1u << 20u;
    indexed.maxDescriptorSetUpdateAfterBindStorageImages = indexed.maxPerStageDescriptorUpdateAfterBindStorageImages = 1u << 20u;
    indexed.maxPerStageUpdateAfterBindResources = ~0u;
    context.limits.maxSamplerAllocationCount = 4000u;
    const auto reserved = [](const DescriptorHeap::Capacities& capacities) { return (std::uint64_t{capacities.samplers} + capacities.storageImages + capacities.sampledImages + 1u) * DescriptorHeap::MaxViews; };
    indexed.maxUpdateAfterBindDescriptorsInAllPools = ~0u;
    const auto wide = DescriptorHeap::DeviceCapacities(context);
    Require(wide.samplers == 4000u && wide.storageImages == ShaderRecompiler::BindlessImageAbi::StorageImageSlots && wide.sampledImages == ShaderRecompiler::BindlessImageAbi::SampledImageSlots, "heap capacities shrank on a device whose pools have room");
    for (const std::uint32_t pools : {1u << 20u, 1u << 22u, 5000000u}) {
        indexed.maxUpdateAfterBindDescriptorsInAllPools = pools;
        const auto narrow = DescriptorHeap::DeviceCapacities(context);
        Require(reserved(narrow) <= pools, "the heap pool reserves " + std::to_string(reserved(narrow)) + " descriptors on a device whose update-after-bind pools hold " + std::to_string(pools));
        Require(narrow.samplers > 1u && narrow.storageImages > 1u && narrow.sampledImages > 1u, "a heap fitted to " + std::to_string(pools) + " pool descriptors lost an array");
    }
    constexpr std::uint32_t RequiredMinimum = 500000u;
    indexed.maxDescriptorSetUpdateAfterBindSamplers = indexed.maxPerStageDescriptorUpdateAfterBindSamplers = RequiredMinimum;
    indexed.maxDescriptorSetUpdateAfterBindSampledImages = indexed.maxPerStageDescriptorUpdateAfterBindSampledImages = RequiredMinimum;
    indexed.maxDescriptorSetUpdateAfterBindStorageImages = indexed.maxPerStageDescriptorUpdateAfterBindStorageImages = RequiredMinimum;
    indexed.maxPerStageUpdateAfterBindResources = RequiredMinimum;
    indexed.maxUpdateAfterBindDescriptorsInAllPools = ~0u;
    context.limits.maxPerStageDescriptorStorageImages = 1u << 20u;
    context.limits.maxSamplerAllocationCount = ~0u;
    for (const auto& [images, samplers, fits] : {std::tuple{0u, 0u, true}, std::tuple{65536u, 1024u, true}, std::tuple{131072u, 1024u, true}, std::tuple{262144u, 1024u, false}}) {
        context.imageTableCapacity = images;
        context.samplerTableCapacity = samplers;
        const auto heap = DescriptorHeap::DeviceCapacities(context);
        const auto own = DescriptorHeap::PerDrawReservation(context);
        const auto label = std::to_string(images) + "-image table";
        Require(DescriptorHeap::Unfit(heap).has_value() != fits, "a heap beside a " + label + " was " + (fits ? "refused" : "accepted") + " at the required minimum limits");
        if (!fits) continue;
        Require(heap.sampledImages + own.sampledImages <= RequiredMinimum && heap.storageImages + own.storageImages <= RequiredMinimum && heap.samplers + own.samplers <= RequiredMinimum, "a heap stage beside a " + label + " exceeds a per-stage update-after-bind limit");
        Require(heap.sampledImages + 2u * own.sampledImages <= RequiredMinimum && heap.storageImages + 2u * own.storageImages <= RequiredMinimum && heap.samplers + 2u * own.samplers <= RequiredMinimum, "a heap pipeline beside two per-draw sets with a " + label + " exceeds a per-set update-after-bind limit");
        Require(std::uint64_t{heap.sampledImages} + heap.storageImages + own.sampledImages + own.storageImages <= RequiredMinimum, "a heap stage beside a " + label + " exceeds maxPerStageUpdateAfterBindResources");
    }
    std::cout << "heap capacity tests passed\n";
}

int main(int argc, char** argv) {
    try {
        const std::string_view mode = argc >= 2 ? argv[1] : "";
        if (mode == "--flag-off") return flagTests(false);
        if (mode == "--flag-on") return flagTests(true);
        keyTests();
        capacityTests();
        std::unique_ptr<Device> device;
        try {
            device = std::make_unique<Device>();
        } catch (const AgcDriver::VulkanUnavailable& error) {
            if (std::getenv("ANYPS5_REQUIRE_VULKAN") != nullptr) throw;
            std::cout << "skipped, no usable Vulkan device: " << error.what() << '\n';
            return Skipped;
        }
        if (mode == "--benchmark") {
            const auto parse = [](std::string_view text) {
                std::uint32_t value{};
                Require(!text.empty(), "empty bindless benchmark argument");
                const auto end = text.data() + text.size();
                const auto [next, error] = std::from_chars(text.data(), end, value);
                Require(error == std::errc{} && next == end, "invalid bindless benchmark argument: " + std::string(text));
                return value;
            };
            const auto records = argc >= 3 ? parse(argv[2]) : 33000u;
            const auto workingSet = argc >= 4 ? parse(argv[3]) : 0u;
            const std::string_view placement = argc >= 5 ? argv[4] : "host";
            Require(placement == "host" || placement == "device", "the benchmark's input buffers go in host or device memory");
            const auto extra = Benchmark(*device, records, workingSet, placement == "device" ? HostInputs | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT : HostInputs);
            std::printf("lookup overhead over a direct binding: %.4f ns/sample\n", extra);
            return 0;
        }
        gpuTests(*device);
        pairedLookupTests(*device);
        dedupTests(*device);
        growthTests(*device);
        displacementTests(*device);
        discardTests(*device);
        publishFailureTests(*device);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "bindless table test failed: " << error.what() << '\n';
        return 1;
    }
}
