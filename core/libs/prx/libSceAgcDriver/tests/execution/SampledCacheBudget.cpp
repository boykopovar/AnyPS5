#include "../PortabilitySubset.hpp"
#include "../WatchedBlock.hpp"
#include "prx/libSceAgcDriver/Execution/include/BdaFeatures.hpp"
#include "prx/libSceAgcDriver/Execution/include/GpuIndex.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/EpochProofCounters.hpp"
#include "prx/libSceAgcDriver/Execution/include/PageDigest.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BufferPool.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DeferredDestruction.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MemoryAccounting.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/SampleOrder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/SampleZeroColor.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureFormat.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureCache.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PlaceholderImages.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "TexelFetch.hpp"
#include "VulkanTestDevice.hpp"
#include <SDL_loadso.h>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <io.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {

using namespace AgcDriver::Graphics;
using TestSupport::FetchTexels;

constexpr std::uint32_t Side = 256;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t Format8888Srgb = 130;
constexpr std::uint32_t FormatBc5UNorm = 177;
constexpr std::uint32_t TileR64KBX = 0x1b;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Type2DArray = 13;
constexpr std::size_t SurfaceBytes = std::size_t{Side} * Side * 4u;
constexpr std::size_t Surfaces = 12;
constexpr std::size_t BlockBytes = SurfaceBytes * Surfaces;
constexpr std::size_t RegistrationGapBytes = 65536;
constexpr std::size_t AllocationBytes = BlockBytes + RegistrationGapBytes;
constexpr std::uint64_t Budget = 1ull << 20u;
constexpr std::uint64_t Ceiling = Budget + Budget / 4u;

std::optional<std::size_t> selectDevice(std::span<const VkPhysicalDeviceProperties> devices, std::string_view request, std::optional<std::size_t> requestedIndex = std::nullopt) {
    const auto rankDeviceType = [](VkPhysicalDeviceType type) {
        switch (type) {
            case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return 3;
            case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 2;
            case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return 1;
            default: return 0;
        }
    };
    std::optional<std::size_t> selected;
    int selectedRank = -1;
    for (std::size_t index = 0; index < devices.size(); ++index) {
        const auto& candidate = devices[index];
        if (candidate.apiVersion < VK_API_VERSION_1_1) continue;
        if (requestedIndex.has_value() && index != *requestedIndex) continue;
        const std::string_view name(candidate.deviceName);
        if (!request.empty() && std::search(name.begin(), name.end(), request.begin(), request.end(), [](char left, char right) {
            return std::tolower(static_cast<unsigned char>(left)) == std::tolower(static_cast<unsigned char>(right));
        }) == name.end()) continue;
        const int rank = request.empty() && !requestedIndex.has_value() ? rankDeviceType(candidate.deviceType) : 4;
        if (rank <= selectedRank) continue;
        selected = index;
        selectedRank = rank;
    }
    return selected;
}

void deviceSelectionTests() {
    const auto properties = [](const char* name, VkPhysicalDeviceType type) {
        VkPhysicalDeviceProperties result{};
        result.apiVersion = VK_API_VERSION_1_1;
        result.deviceType = type;
        std::memcpy(result.deviceName, name, std::strlen(name) + 1u);
        return result;
    };
    std::array devices{
        properties("AMD Radeon Graphics", VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU),
        properties("NVIDIA GeForce RTX 5080", VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU),
        properties("Virtual GPU", VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU),
        properties("CPU", VK_PHYSICAL_DEVICE_TYPE_CPU),
    };
    Require(!selectDevice({}, {}).has_value(), "an empty device list selected a device");
    Require(selectDevice(devices, {}, 0u) == 0u, "ANYPS5_GPU_INDEX=0 did not select the first device over the discrete GPU");
    Require(selectDevice(devices, "rtx 5080", 1u) == 1u, "ANYPS5_GPU_INDEX with a matching name did not select the device");
    Require(!selectDevice(devices, "rtx 5080", 0u).has_value(), "ANYPS5_GPU_INDEX selected a device whose name does not match ANYPS5_GPU");
    Require(!selectDevice(devices, {}, devices.size()).has_value(), "an out-of-range ANYPS5_GPU_INDEX selected a device");
    Require(selectDevice(devices, {}) == 1u, "default selection did not prefer the discrete GPU");
    Require(selectDevice(devices, "AMD") == 0u, "the AMD request did not select the integrated GPU");
    Require(selectDevice(devices, "NVIDIA") == 1u, "the NVIDIA request did not select the discrete GPU");
    Require(selectDevice(devices, "aMd rAdEoN") == 0u, "a requested integrated GPU lost to an unrelated discrete GPU");
    Require(selectDevice(devices, "rtx 5080") == 1u, "a partial GPU name did not match without regard to case");
    Require(selectDevice(devices, "Virtual") == 2u, "a requested virtual GPU was not selected");
    Require(selectDevice(devices, "cpu") == 3u, "a requested CPU device was not selected");
    Require(!selectDevice(devices, "missing").has_value(), "an unmatched request selected another GPU");
    Require(!selectDevice(devices, "NVIDIA GeForce RTX 5080 with a longer name").has_value(), "a request longer than the device name matched");
    Require(selectDevice(std::span(devices).subspan(2), {}) == 0u, "default selection did not prefer the virtual GPU to the CPU");
    devices[1].apiVersion = VK_API_VERSION_1_0;
    Require(selectDevice(devices, {}) == 0u, "default selection did not prefer the integrated GPU to the virtual GPU");
    Require(!selectDevice(devices, "NVIDIA").has_value(), "a requested device without Vulkan 1.1 was selected");
    devices[1] = devices[0];
    Require(selectDevice(devices, {}) == 0u && selectDevice(devices, "AMD") == 0u, "equally ranked matches did not retain enumeration order");
    for (auto& device : devices) device.apiVersion = VK_API_VERSION_1_0;
    Require(!selectDevice(devices, {}).has_value(), "a list without Vulkan 1.1 selected a device");
    std::puts("sampled-cache device selection CPU tests passed");
}

class Device {
public:
    explicit Device(bool enableStorageImageMultisample = true) {
#ifdef _WIN32
        library = SDL_LoadObject("vulkan-1.dll");
#elif defined(__APPLE__)
        library = SDL_LoadObject("libvulkan.1.dylib");
#else
        library = SDL_LoadObject("libvulkan.so.1");
#endif
        Require(library != nullptr, "cannot load Vulkan");
        try {
            instanceProc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_LoadFunction(library, "vkGetInstanceProcAddr"));
            Require(instanceProc != nullptr, "missing Vulkan instance resolver");
            VkApplicationInfo application{VK_STRUCTURE_TYPE_APPLICATION_INFO};
            application.apiVersion = VK_API_VERSION_1_1;
            VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
            info.pApplicationInfo = &application;
#ifdef __APPLE__
            const char* portability = VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME;
            info.flags = VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
            info.enabledExtensionCount = 1;
            info.ppEnabledExtensionNames = &portability;
#endif
            Check(function<PFN_vkCreateInstance>("vkCreateInstance")(&info, nullptr, &instance), "vkCreateInstance");
            std::uint32_t count = 0;
            const auto enumerate = function<PFN_vkEnumeratePhysicalDevices>("vkEnumeratePhysicalDevices");
            Check(enumerate(instance, &count, nullptr), "vkEnumeratePhysicalDevices");
            Require(count != 0, "no Vulkan device");
            std::vector<VkPhysicalDevice> devices(count);
            Check(enumerate(instance, &count, devices.data()), "vkEnumeratePhysicalDevices");
            const auto physicalProperties = function<PFN_vkGetPhysicalDeviceProperties>("vkGetPhysicalDeviceProperties");
            std::vector<VkPhysicalDeviceProperties> deviceProperties(devices.size());
            for (std::size_t index = 0; index < devices.size(); ++index) physicalProperties(devices[index], &deviceProperties[index]);
            const char* requestedName = std::getenv("ANYPS5_GPU");
            const auto requestedIndex = AgcDriver::RequestedGpuIndex();
            const auto selectedIndex = selectDevice(deviceProperties, requestedName != nullptr ? requestedName : "", requestedIndex);
            Require(selectedIndex.has_value() || !requestedIndex.has_value(), "no Vulkan 1.1 device at ANYPS5_GPU_INDEX=" + std::to_string(requestedIndex.value_or(0)) + (requestedName != nullptr && *requestedName != '\0' ? std::string(" matching ANYPS5_GPU=\"") + requestedName + "\"" : std::string()));
            Require(selectedIndex.has_value(), requestedName != nullptr && *requestedName != '\0' ? std::string("no Vulkan 1.1 device matching ANYPS5_GPU=\"") + requestedName + "\"" : "no Vulkan 1.1 device");
            context.physical = devices[*selectedIndex];
            const auto extensions = function<PFN_vkEnumerateDeviceExtensionProperties>("vkEnumerateDeviceExtensionProperties");
            Check(extensions(context.physical, nullptr, &count, nullptr), "vkEnumerateDeviceExtensionProperties");
            std::vector<VkExtensionProperties> available(count);
            Check(extensions(context.physical, nullptr, &count, available.data()), "vkEnumerateDeviceExtensionProperties");
            const auto hasExtension = [&](const char* name) {
                for (const auto& extension : available) {
                    if (std::strcmp(extension.extensionName, name) == 0) return true;
                }
                return false;
            };
            auto bytes = AgcDriver::QueryBdaByteFeatures(context.physical, function<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2"), available);
            auto address = AgcDriver::QueryBdaFeatures(context.physical, function<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2"), available);
            const auto queues = function<PFN_vkGetPhysicalDeviceQueueFamilyProperties>("vkGetPhysicalDeviceQueueFamilyProperties");
            queues(context.physical, &count, nullptr);
            std::vector<VkQueueFamilyProperties> families(count);
            queues(context.physical, &count, families.data());
            std::uint32_t family = 0;
            while (family < count && (families[family].queueFlags & VK_QUEUE_COMPUTE_BIT) == 0) ++family;
            Require(family < count, "no Vulkan compute queue");
            const float priority = 1;
            const float priorities[2]{1, 1};
            VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
            queue.queueFamilyIndex = family;
            queue.queueCount = 1;
            queue.pQueuePriorities = &priority;
            VkDeviceQueueCreateInfo settle{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
            settle.queueCount = 1;
            settle.pQueuePriorities = &priority;
            constexpr std::uint32_t noSettleFamily = UINT32_MAX;
            std::uint32_t settleFamily = noSettleFamily;
#ifdef _WIN32
            if (families[family].queueCount >= 2) {
                queue.queueCount = 2;
                queue.pQueuePriorities = priorities;
                settleFamily = family;
            } else {
                const auto copies = [&](std::uint32_t index) { return index != family && families[index].queueCount != 0 && (families[index].queueFlags & (VK_QUEUE_TRANSFER_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_GRAPHICS_BIT)) != 0; };
                for (std::uint32_t index = 0; index < families.size() && settleFamily == noSettleFamily; ++index) {
                    if (copies(index) && (families[index].queueFlags & (VK_QUEUE_COMPUTE_BIT | VK_QUEUE_GRAPHICS_BIT)) == 0) settleFamily = index;
                }
                for (std::uint32_t index = 0; index < families.size() && settleFamily == noSettleFamily; ++index) {
                    if (copies(index)) settleFamily = index;
                }
                settle.queueFamilyIndex = settleFamily;
            }
#endif
            VkPhysicalDeviceFeatures supported{};
            function<PFN_vkGetPhysicalDeviceFeatures>("vkGetPhysicalDeviceFeatures")(context.physical, &supported);
            VkPhysicalDeviceFeatures enabled{};
            enabled.shaderInt64 = VK_TRUE;
            enabled.shaderStorageImageMultisample = enableStorageImageMultisample && supported.shaderStorageImageMultisample;
            context.storageImageMultisample = enabled.shaderStorageImageMultisample == VK_TRUE;
            enabled.textureCompressionBC = supported.textureCompressionBC;
            context.textureCompressionBC = supported.textureCompressionBC == VK_TRUE;
            address.pNext = &bytes;
            std::vector<const char*> extensionsEnabled{VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME, VK_KHR_8BIT_STORAGE_EXTENSION_NAME};
            if (hasExtension(VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME)) {
                extensionsEnabled.push_back(VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME);
                VkPhysicalDeviceExternalMemoryHostPropertiesEXT hostProperties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_MEMORY_HOST_PROPERTIES_EXT};
                VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &hostProperties};
                function<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2")(context.physical, &properties);
                context.hostImportAlignment = hostProperties.minImportedHostPointerAlignment;
            }
            VkDeviceCreateInfo device{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &address};
            const std::array<VkDeviceQueueCreateInfo, 2> queueInfos{queue, settle};
            device.queueCreateInfoCount = settleFamily != noSettleFamily && settleFamily != family ? 2 : 1;
            device.pQueueCreateInfos = queueInfos.data();
            AgcDriver::Tests::PortabilitySubset subset;
            subset.Enable(context.physical, function<PFN_vkEnumerateDeviceExtensionProperties>("vkEnumerateDeviceExtensionProperties"),
                function<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2"), extensionsEnabled, device);
            device.pEnabledFeatures = &enabled;
            Check(function<PFN_vkCreateDevice>("vkCreateDevice")(context.physical, &device, nullptr, &context.device), "vkCreateDevice");
            context.deviceProc = function<PFN_vkGetDeviceProcAddr>("vkGetDeviceProcAddr");
            function<PFN_vkGetPhysicalDeviceMemoryProperties>("vkGetPhysicalDeviceMemoryProperties")(context.physical, &context.memory);
            VkPhysicalDeviceProperties properties{};
            function<PFN_vkGetPhysicalDeviceProperties>("vkGetPhysicalDeviceProperties")(context.physical, &properties);
            std::printf("sampled-cache fixture Vulkan device: %s vendor=0x%04x device=0x%04x\n", properties.deviceName, properties.vendorID, properties.deviceID);
            context.limits = properties.limits;
            context.bufferDeviceAddress = true;
            context.formatProperties = function<PFN_vkGetPhysicalDeviceFormatProperties>("vkGetPhysicalDeviceFormatProperties");
            context.imageFormatProperties = function<PFN_vkGetPhysicalDeviceImageFormatProperties>("vkGetPhysicalDeviceImageFormatProperties");
            if (hasExtension(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME)) context.memoryProperties2 = function<PFN_vkGetPhysicalDeviceMemoryProperties2>("vkGetPhysicalDeviceMemoryProperties2");
            context.Function<PFN_vkGetDeviceQueue>("vkGetDeviceQueue")(context.device, family, 0, &context.queue);
            context.queueFamily = family;
            VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
            pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
            pool.queueFamilyIndex = family;
            Check(context.Function<PFN_vkCreateCommandPool>("vkCreateCommandPool")(context.device, &pool, nullptr, &context.pool), "vkCreateCommandPool");
#ifdef _WIN32
            if (settleFamily != noSettleFamily) {
                context.Function<PFN_vkGetDeviceQueue>("vkGetDeviceQueue")(context.device, settleFamily, settleFamily == family ? 1 : 0, &context.settleQueue);
                pool.queueFamilyIndex = settleFamily;
                Check(context.Function<PFN_vkCreateCommandPool>("vkCreateCommandPool")(context.device, &pool, nullptr, &context.settlePool), "vkCreateCommandPool settle");
                context.settleFamily = settleFamily;
                context.settleQueueMutex = &settleMutex;
            }
#endif
        } catch (...) {
            release();
            throw;
        }
    }

    ~Device() { release(); }
    const Context& GetContext() const { return context; }

    void VerifySelection() const {
        VkPhysicalDeviceProperties properties{};
        function<PFN_vkGetPhysicalDeviceProperties>("vkGetPhysicalDeviceProperties")(context.physical, &properties);
        const char* request = std::getenv("ANYPS5_GPU");
        Require(selectDevice(std::span(&properties, 1), request != nullptr ? request : "").has_value(), "the sampled-cache fixture physical device does not match ANYPS5_GPU");
        std::puts("sampled-cache fixture physical device selection verified");
    }

private:
    template<typename TFunction>
    TFunction function(const char* name) const {
        const auto result = reinterpret_cast<TFunction>(instanceProc(instance, name));
        Require(result != nullptr, name);
        return result;
    }

    void release() noexcept {
        if (context.device != VK_NULL_HANDLE) ClearHostImports(context.device);
        if (context.settlePool != VK_NULL_HANDLE) context.Function<PFN_vkDestroyCommandPool>("vkDestroyCommandPool")(context.device, context.settlePool, nullptr);
        if (context.pool != VK_NULL_HANDLE) context.Function<PFN_vkDestroyCommandPool>("vkDestroyCommandPool")(context.device, context.pool, nullptr);
        context.bufferPool.reset();
        if (context.device != VK_NULL_HANDLE) function<PFN_vkDestroyDevice>("vkDestroyDevice")(context.device, nullptr);
        if (instance != VK_NULL_HANDLE) function<PFN_vkDestroyInstance>("vkDestroyInstance")(instance, nullptr);
        if (library != nullptr) SDL_UnloadObject(library);
    }

    void* library = nullptr;
    PFN_vkGetInstanceProcAddr instanceProc = nullptr;
    VkInstance instance = VK_NULL_HANDLE;
    Context context{};
    std::mutex settleMutex;
};

class Block {
public:
    explicit Block(const Context& context) : context(context) {
#ifdef _WIN32
        memory = VirtualAlloc(nullptr, AllocationBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
        memory = std::aligned_alloc(65536, AllocationBytes);
#endif
        Require(memory != nullptr, "cannot allocate the texture block");
        std::memset(memory, 0x5a, BlockBytes);
        GuestAllocations::Mutation().Add(memory, BlockBytes, true, true, true);
    }

    ~Block() {
        ClearCachedTextures(context.device);
        GuestAllocations::Mutation().Remove(memory);
        HostImportFor(context, Surface(0), BlockBytes);
#ifdef _WIN32
        VirtualFree(memory, 0, MEM_RELEASE);
#else
        std::free(memory);
#endif
    }

    std::uint64_t Surface(std::size_t surface) const { return reinterpret_cast<std::uint64_t>(memory) + surface * SurfaceBytes; }

private:
    const Context& context;
    void* memory = nullptr;
};

class WatchedSurface {
public:
    explicit WatchedSurface(const Context& context, std::size_t bytes = SurfaceBytes) : context(context), span(bytes) {
#ifdef _WIN32
        memory = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, 65536));
        if (memory != nullptr) GuestArena::GuestArenaCommit_nid_postfix(memory, bytes, PAGE_READWRITE, bytes);
#else
        constexpr std::uintptr_t alignment = 65536;
        void* mapped = mmap(nullptr, bytes + alignment, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + alignment - 1) & ~(alignment - 1);
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned + bytes != begin + bytes + alignment) munmap(reinterpret_cast<void*>(aligned + bytes), begin + alignment - aligned);
            memory = reinterpret_cast<std::uint8_t*>(aligned);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(memory, bytes);
        }
#endif
        Require(memory != nullptr, "cannot allocate the watched surface");
        Require(AgcDriver::GuestMemory::Watched(Address(), bytes), "the watched surface is not write-watched");
        std::memset(memory, 0x5a, bytes);
        GuestAllocations::Mutation().Add(memory, bytes, true, true, true);
        AgcDriver::GuestMemory::CollectWritesUncached(Address(), bytes);
    }

    ~WatchedSurface() {
        ClearCachedTextures(context.device);
        GuestAllocations::Mutation().Remove(memory);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(memory, span);
        GuestArena::GuestArenaRelease_nid_postfix(memory, span);
#else
        munmap(memory, span);
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(memory, span);
#endif
    }

    WatchedSurface(const WatchedSurface&) = delete;
    WatchedSurface& operator=(const WatchedSurface&) = delete;

    std::uint64_t Address() const { return reinterpret_cast<std::uint64_t>(memory); }

private:
    const Context& context;
    std::size_t span = 0;
    std::uint8_t* memory = nullptr;
};

class PartialSurface {
public:
    explicit PartialSurface(const Context& context, std::size_t bytes = SurfaceBytes, bool registered = true) : context(context), span(bytes), registered(registered) {
        memory = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, 65536));
        Require(memory != nullptr, "cannot reserve the partial surface");
        if (registered) GuestAllocations::Mutation().Add(memory, bytes, true, true, true);
    }

    ~PartialSurface() {
        ClearCachedTextures(context.device);
        if (registered) GuestAllocations::Mutation().Remove(memory);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(memory, span);
#else
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(memory, span);
        munmap(memory, span);
#endif
        GuestArena::GuestArenaRelease_nid_postfix(memory, span);
        GuestAllocations::GuestAllocationsInvalidate_nid_postfix(reinterpret_cast<std::uintptr_t>(memory), span);
    }

    PartialSurface(const PartialSurface&) = delete;
    PartialSurface& operator=(const PartialSurface&) = delete;

    void Commit(std::size_t offset, std::size_t bytes, std::uint8_t fill) {
#ifdef _WIN32
        GuestArena::GuestArenaCommit_nid_postfix(memory + offset, bytes, PAGE_READWRITE, bytes);
#else
        Require(mmap(memory + offset, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) != MAP_FAILED, "cannot commit a page of the partial surface");
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(memory + offset, bytes);
#endif
        GuestAllocations::GuestAllocationsInvalidate_nid_postfix(reinterpret_cast<std::uintptr_t>(memory + offset), bytes);
        std::memset(memory + offset, fill, bytes);
    }

    std::uint64_t Address() const { return reinterpret_cast<std::uint64_t>(memory); }

private:
    const Context& context;
    std::size_t span = 0;
    bool registered = true;
    std::uint8_t* memory = nullptr;
};

std::array<std::uint32_t, 8> Descriptor(std::uint64_t address, std::uint32_t side = Side, std::uint32_t format = Format32UInt, std::uint64_t keys = 0) {
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (format << 20u) | (((side - 1u) & 3u) << 30u),
        ((side - 1u) >> 2u) | ((side - 1u) << 14u),
        0xfacu | (TileR64KBX << 20u) | (Type2D << 28u),
        0u,
        0u,
        keys != 0 ? (1u << 21u) | (static_cast<std::uint32_t>((keys >> 8u) & 0xffu) << 24u) : 0u,
        static_cast<std::uint32_t>(keys >> 16u),
    };
}

std::shared_ptr<Texture> Sampled(const Context& context, std::uint64_t address, std::uint32_t side = Side, std::uint32_t format = Format32UInt, std::uint64_t keys = 0) {
    const auto words = Descriptor(address, side, format, keys);
    return CachedSampledTexture(context, words);
}

GuestTextureResource Resource(std::uint64_t address, std::uint32_t side = Side, std::uint32_t format = Format32UInt) {
    const auto words = Descriptor(address, side, format);
    return DecodeTextureResource(words);
}

std::shared_ptr<Texture> SampledFastCleared(const Context& context, std::uint64_t address, std::uint64_t keys, std::size_t bytes) {
    constexpr std::uint32_t side = Side * 4u;
    Require(DescribeSurface(Resource(address, side, FormatBc5UNorm)).guestBytes == bytes, "the fast-cleared BC5 surface does not take " + std::to_string(bytes) + " bytes");
    const auto words = Descriptor(address, side, FormatBc5UNorm, keys);
    const auto resource = DecodeTextureResource(words);
    Require(resource.dccAddress == keys && TextureClearKeys(resource, bytes) == DccKeys::Clear0000, "the fast-cleared BC5 surface does not name its keys or its zero keys do not read a 0000 clear");
    const auto cleared = SampledTexturesCleared();
    auto texture = Sampled(context, address, side, FormatBc5UNorm, keys);
    Require(SampledTexturesCleared() == cleared, "the fast-cleared BC5 surface was cleared on the GPU, so it kept no snapshot vector for the spare pool");
    return texture;
}

ShaderRecompiler::RecompileResult ImageProgram(const Block& block, std::size_t first, std::uint32_t count, bool sampled) {
    ShaderRecompiler::DescriptorBinding binding{};
    binding.kind = sampled ? ShaderRecompiler::DescriptorKind::SampledImage : ShaderRecompiler::DescriptorKind::StorageImage;
    binding.role = ShaderRecompiler::DescriptorRole::GuestImages;
    binding.descriptorSet = 0;
    binding.binding = (sampled ? ShaderRecompiler::RuntimeAbi::FirstImageBinding : ShaderRecompiler::RuntimeAbi::FirstStorageImageBinding) + PlaceholderDimensionsPerClass + 2u;
    binding.count = count;
    binding.imageShape = ShaderRecompiler::DescriptorImageShape::Image2D;
    binding.imageWritten.assign(count, false);
    binding.imageSamplers.assign(count, 0u);
    for (std::uint32_t element = 0; element < count; ++element) {
        const auto words = Descriptor(block.Surface(first + element));
        binding.guestDescriptor.insert(binding.guestDescriptor.end(), words.begin(), words.end());
    }
    ShaderRecompiler::RecompileResult program;
    program.bindings.push_back(std::move(binding));
    return program;
}

std::shared_ptr<ShaderResources> ImageResources(const Context& context, const Block& block, std::size_t first, std::uint32_t count, bool sampled) {
    const auto program = ImageProgram(block, first, count, sampled);
    const CompiledShader shader{ShaderRecompiler::ShaderStage::Compute, &program, 0};
    return std::make_shared<ShaderResources>(context, shader);
}

void evictedEpochTests(const Context& context, const Block& block) {
    AgcDriver::GuestMemory::MarkProofThread();
    Require(ShaderResources::EpochProofs(), "the evicted-image fixture needs epoch proofs on");
    ClearCachedTextures(context.device);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto program = ImageProgram(block, 0, 1, false);
    const CompiledShader shader{ShaderRecompiler::ShaderStage::Compute, &program, 0};
    auto held = std::make_shared<ShaderResources>(context, shader);
    const auto image = StorageTexture::FindLive(block.Surface(0), SurfaceBytes);
    Require(held->Reusable() && held->StorageImages().size() == 1 && image != nullptr && image->Cached(), "the evicted-image fixture has no reusable set over a cached storage image");
    const auto exitTaken = [&](bool& proved) {
        const auto reuses = EpochProofCounts().resourceReuses.Sum();
        proved = held->Revalidate(shader);
        return EpochProofCounts().resourceReuses.Sum() != reuses;
    };
    bool proved = false;
    bool settled = false;
    for (int round = 0; round < 3 && !settled; ++round) settled = exitTaken(proved) && proved;
    Require(settled, "a held set over a clean storage image did not take the epoch exit");
    const auto epochBefore = AgcDriver::GuestMemory::CollectEpoch();
    const auto proofBefore = AgcDriver::GuestMemory::ProofSerial();
    const auto pendingBefore = StorageTexture::PendingSerial();
    for (std::size_t surface = 1; surface < Surfaces && image->Cached(); ++surface) CachedStorageSurface(context, Resource(block.Surface(surface)));
    Require(!image->Cached(), "storage images over the entry cap did not evict the held set's image");
    const bool moved = AgcDriver::GuestMemory::CollectEpoch() != epochBefore || AgcDriver::GuestMemory::ProofSerial() != proofBefore || StorageTexture::PendingSerial() != pendingBefore;
    const bool exited = exitTaken(proved);
    std::printf("evicted epoch: a held set over a storage image its own thread evicted in the same collect epoch (epoch, proof and pending serials %s): the next proof %s the exit and %s\n", moved ? "moved" : "kept", exited ? "took" : "did not take", proved ? "proved current" : "refused");
    Require(!moved, "evicting a clean storage image moved the epoch, proof or pending serial, so the case tests nothing");
    Require(!exited && !proved, "a held set reused its proof over a storage image its own thread evicted in the same collect epoch");
    held.reset();
    ClearCachedTextures(context.device);
    std::puts("held set over a storage image evicted in the same collect epoch passed");
}

void recorderEvictionTests(const Context& context, const Block& block) {
    auto& cache = SharedResourceCache();
    cache.Clear();
    ClearCachedTextures(context.device);
    auto sampled = ImageResources(context, block, 0, 1, true);
    const auto images = sampled->StorageImages();
    Require(images.size() == 1, "the eviction fixture has no sampled storage image");
    const std::weak_ptr<ShaderResources> resources = sampled;
    const std::weak_ptr<Texture> view = sampled->SampledTextures().front();
    const std::weak_ptr<StorageTexture> image = sampled->SampledTextures().front()->SharedStorageSource();
    cache.Insert({1}, sampled);
    Require(cache.Find({1}) == sampled, "the recorder fixture's descriptor set was not cached");
    sampled.reset();
    Buffer readback(context, sizeof(std::uint32_t), VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    {
        Recorder recorder(context);
        recorder.Activate();
        recorder.Commands();
        for (std::size_t surface = 1; surface < Surfaces; ++surface) CachedStorageSurface(context, Resource(block.Surface(surface)));
        Require(cache.Find({1}) != nullptr, "storage admission evicted the recorded descriptor set");
        Require(image.lock() != nullptr && image.lock()->Cached(), "storage admission evicted the recorded storage image");
        Require(!resources.expired() && !view.expired() && !image.expired(), "eviction destroyed the recorder's descriptor set, view or image");
        ClearCachedTextures(context.device);
        Require(cache.Find({1}) == nullptr && !image.lock()->Cached(), "the explicit cache clear did not evict the source image");
        const auto commands = recorder.Commands();
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {1, 1, 1};
        context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(commands, images.front().first, VK_IMAGE_LAYOUT_GENERAL, readback.Handle(), 1, &copy);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        recorder.Sync();
        std::uint32_t pixel = 0;
        std::memcpy(&pixel, readback.Bytes().data(), sizeof(pixel));
        Require(pixel == 0x5a5a5a5a, "eviction changed the recorder's storage image pixel");
    }
    Require(resources.expired() && view.expired() && image.expired(), "an evicted image outlived its completed recorder");
    std::puts("storage eviction recorder lifetime and pixel readback passed");
}

bool resourceCacheTests(Context context, const std::string& mode) {
    PlaceholderImages placeholders(context);
    context.placeholderImages = &placeholders;
    TextureCache textures(context);
    context.textureCache = &textures;
    Block block(context);
    if (context.hostImportAlignment == 0 || HostImportFor(context, block.Surface(0), BlockBytes) == nullptr) {
        Require(std::getenv("ANYPS5_REQUIRE_VULKAN") == nullptr, "resource cache tests require host imports");
        std::puts("skipped, resource cache tests require host imports");
        return false;
    }
    auto& cache = SharedResourceCache();
    cache.Clear();
    try {
        if (mode == "resource-clear") {
            auto storage = ImageResources(context, block, 0, 1, false);
            auto sampled = ImageResources(context, block, 0, 1, true);
            Require(sampled->SampledTextures().front()->ViewsStorageImage(), "the sampled resource is not a storage-image view");
            const std::weak_ptr<StorageTexture> image = StorageTexture::FindLive(block.Surface(0), SurfaceBytes);
            const std::weak_ptr<ShaderResources> storageSet = storage;
            const std::weak_ptr<ShaderResources> sampledSet = sampled;
            cache.Insert({1}, storage);
            cache.Insert({2}, sampled);
            Require(cache.Size() == 2, "the resource cache did not accept the live descriptor sets");
            sampled.reset();
            ClearCachedTextures(context.device);
            Require(cache.Find({1}) == nullptr && cache.Find({2}) == nullptr && cache.Size() == 0, "clearing storage images left their resources cached");
            Require(sampledSet.expired(), "cache clear kept the sampled descriptor set alive");
            Require(!image.expired() && !storageSet.expired(), "cache clear destroyed an active caller's resources");
            storage.reset();
            Require(image.expired() && storageSet.expired(), "cleared storage image outlived its last active resource");
        } else if (mode == "resource-oversized") {
            for (const bool sampledImages : {false, true}) {
                const std::weak_ptr<StorageTexture> early = CachedStorageSurface(context, Resource(block.Surface(0)));
                auto oversized = ImageResources(context, block, 0, static_cast<std::uint32_t>(Surfaces), sampledImages);
                const std::weak_ptr<ShaderResources> rejected = oversized;
                auto image = early.lock();
                Require(oversized->Reusable(), "the oversized descriptor set is not eligible for resource caching");
                Require(image != nullptr && !image->Cached(), "the oversized descriptor set did not evict an early image while building");
                if (sampledImages) Require(oversized->SampledTextures().size() == Surfaces && oversized->SampledTextures().front()->StorageSource() == image.get(), "the oversized sampled descriptor set does not retain the early storage image");
                std::vector<std::shared_ptr<ShaderResources>> displaced;
                cache.Insert({1}, oversized, &displaced);
                Require(cache.Size() == 0 && displaced.empty(), sampledImages ? "an oversized sampled descriptor set entered the resource cache" : "an oversized storage descriptor set entered the resource cache");
                image.reset();
                oversized.reset();
                Require(rejected.expired() && early.expired(), "the rejected oversized descriptor set retained an evicted storage image");
                std::puts(sampledImages ? "resource cache oversized sampled lifetime passed" : "resource cache oversized storage lifetime passed");
                ClearCachedTextures(context.device);
            }
        } else if (mode == "resource-evicted-epoch") {
            evictedEpochTests(context, block);
        } else {
            auto storage = ImageResources(context, block, 0, 1, false);
            auto sampled = ImageResources(context, block, 0, 1, true);
            Require(storage->Reusable() && sampled->Reusable(), "the stale descriptor sets are not eligible for resource caching");
            Require(sampled->SampledTextures().front()->ViewsStorageImage(), "the sampled resource is not a storage-image view");
            auto image = StorageTexture::FindLive(block.Surface(0), SurfaceBytes);
            const std::weak_ptr<StorageTexture> staleImage = image;
            const std::weak_ptr<ShaderResources> storageSet = storage;
            const std::weak_ptr<ShaderResources> sampledSet = sampled;
            Require(image != nullptr && image->Cached(), "the resource has no cached storage image");
            for (std::size_t surface = 1; surface < Surfaces && image->Cached(); ++surface) CachedStorageSurface(context, Resource(block.Surface(surface)));
            Require(!image->Cached(), "the test never evicted the oldest storage image");
            auto live = ImageResources(context, block, Surfaces - 1, 1, false);
            cache.Insert({1}, live);
            Require(cache.Find({1}) == live, "the resource cache rejected a live descriptor set");
            std::vector<std::shared_ptr<ShaderResources>> displaced;
            for (const auto& stale : {storage, sampled}) {
                cache.Insert({2}, stale, &displaced);
                Require(cache.Find({2}) == nullptr && cache.Size() == 1 && displaced.empty(), "an uncached image was admitted to the resource cache");
                cache.Insert({1}, stale, &displaced);
                Require(cache.Find({1}) == live && cache.Size() == 1 && displaced.empty(), "an uncached image replaced a live resource-cache entry");
            }
            image.reset();
            storage.reset();
            Require(storageSet.expired() && !sampledSet.expired() && !staleImage.expired(), "stale storage release did not preserve the sampled caller's image");
            std::puts("resource cache stale storage caller release passed");
            sampled.reset();
            Require(sampledSet.expired() && staleImage.expired(), "the rejected descriptor sets retained an evicted storage image");
            std::puts("resource cache stale sampled caller release passed");
        }
        if (mode == "resource-admission") recorderEvictionTests(context, block);
    } catch (...) {
        cache.Clear();
        throw;
    }
    cache.Clear();
    return true;
}

void viewTests(const Context& context) {
    if (context.hostImportAlignment == 0) {
        std::puts("host imports unavailable: views of storage images not tested");
        return;
    }
    Block block(context);
    if (HostImportFor(context, block.Surface(0), BlockBytes) == nullptr) {
        std::puts("host import of the texture block refused: views of storage images not tested");
        return;
    }
    const auto before = TextureCacheUsage();
    auto view = Sampled(context, block.Surface(0));
    Require(view->ViewsStorageImage(), "a sampled texture in host-imported memory is not a view of its storage image");
    const std::weak_ptr<Texture> viewed = view;
    const std::weak_ptr<StorageTexture> storage = view->SharedStorageSource();
    const auto after = TextureCacheUsage();
    Require(after.sampledEntries == before.sampledEntries + 1u, "the view did not enter the sampled texture cache");
    Require(after.sampledBytes == before.sampledBytes, "a view of a cached storage image counted " + std::to_string(after.sampledBytes - before.sampledBytes) + " bytes against the sampled texture cache");
    Require(after.storageBytes > before.storageBytes, "the storage image of the view is not counted by the storage image cache");
    Require(Sampled(context, block.Surface(0)) == view, "the second lookup of the surface did not hit its view");
    view.reset();
    for (std::size_t surface = 1; surface < Surfaces; ++surface) CachedStorageSurface(context, Resource(block.Surface(surface)));
    Require(viewed.expired() && storage.expired(), "the sampled texture cache kept the view of an evicted storage image");
    const auto evicted = TextureCacheUsage();
    Require(evicted.sampledEntries == after.sampledEntries - 1u && evicted.sampledBytes == before.sampledBytes, "dropping the view of the evicted storage image changed other sampled entries");
    auto again = Sampled(context, block.Surface(0));
    Require(again->ViewsStorageImage() && again->StorageSource() != nullptr && StorageImageCached(context, again->StorageSource()), "the surface's next lookup does not view its new cached storage image");
    const std::weak_ptr<Texture> heldView = again;
    const std::weak_ptr<StorageTexture> heldStorage = again->SharedStorageSource();
    for (std::size_t surface = 1; surface < Surfaces; ++surface) CachedStorageSurface(context, Resource(block.Surface(surface)));
    Require(!StorageImageCached(context, again->StorageSource()), "the held view's source was not evicted");
    Require(!heldView.expired() && !heldStorage.expired(), "eviction destroyed an active caller's view or image");
    again.reset();
    Require(heldView.expired() && heldStorage.expired(), "the evicted image outlived its last caller without a sampled lookup");
}

ShaderRecompiler::RecompileResult SampledProgram(std::uint64_t address) {
    ShaderRecompiler::DescriptorBinding binding{};
    binding.kind = ShaderRecompiler::DescriptorKind::SampledImage;
    binding.role = ShaderRecompiler::DescriptorRole::GuestImages;
    binding.descriptorSet = 0;
    binding.binding = ShaderRecompiler::RuntimeAbi::FirstImageBinding + PlaceholderDimensionsPerClass + 2u;
    binding.count = 1;
    binding.imageShape = ShaderRecompiler::DescriptorImageShape::Image2D;
    binding.imageWritten.assign(1, false);
    binding.imageSamplers.assign(1, 0u);
    const auto words = Descriptor(address);
    binding.guestDescriptor.assign(words.begin(), words.end());
    ShaderRecompiler::RecompileResult program;
    program.bindings.push_back(std::move(binding));
    return program;
}

void replacedEntryTests(Context context) {
    PlaceholderImages placeholders(context);
    context.placeholderImages = &placeholders;
    TextureCache textures(context);
    context.textureCache = &textures;
    WatchedSurface surface(context);
    ClearCachedTextures(context.device);
    const auto program = SampledProgram(surface.Address());
    const CompiledShader shader{ShaderRecompiler::ShaderStage::Compute, &program, 0};
    auto first = std::make_shared<ShaderResources>(context, shader);
    Require(first->Reusable(), "the sampled snapshot's descriptor set is not eligible for resource caching");
    Require(first->SampledTextures().size() == 1, "the sampled descriptor set binds no texture");
    const auto bound = first->SampledTextures().front();
    Require(!bound->ViewsStorageImage(), "the replaced-entry fixture is not a snapshot");
    Require(Sampled(context, surface.Address()) == bound, "the descriptor set does not bind the cache's texture");
    ShaderResources::ProofReport report{};
    Require(first->Revalidate(shader), "a template over an unchanged, still cached texture did not prove current");
    Require(first->Revalidate(shader, &report), "a template over an unchanged, still cached texture did not prove current twice");
    Require(report.path == ShaderResources::ProofPath::Fast, "the fixture's template did not take the fast proof");
    Require(first->SampledTextures().front() == bound, "the proof changed the bound texture");
    ClearCachedTextures(context.device);
    Require(TextureCacheUsage().sampledEntries == 0, "clearing the sampled cache left entries");
    Require(!first->Revalidate(shader, &report), "a template binding a texture whose cache entry left still proved current");
    const auto replacement = Sampled(context, surface.Address());
    Require(replacement != bound, "the lookup after the clear handed back the old texture");
    Require(!first->Revalidate(shader), "a template binding the replaced texture proved current against the new entry");
    auto rebuilt = std::make_shared<ShaderResources>(context, shader);
    Require(rebuilt->SampledTextures().front() == replacement, "the rebuilt descriptor set does not bind the cache's new texture");
    Require(rebuilt->Revalidate(shader), "the rebuilt template did not prove current over its cached texture");
    first.reset();
    rebuilt.reset();
    ClearCachedTextures(context.device);
    std::puts("template over a replaced sampled cache entry passed");
}

void unwatchedEpochTests(Context context) {
    PlaceholderImages placeholders(context);
    context.placeholderImages = &placeholders;
    TextureCache textures(context);
    context.textureCache = &textures;
    WatchedSurface surface(context);
    ClearCachedTextures(context.device);
    Require(ShaderResources::EpochProofs(), "the unwatch fixture needs epoch proofs on");
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto program = SampledProgram(surface.Address());
    const CompiledShader shader{ShaderRecompiler::ShaderStage::Compute, &program, 0};
    auto resources = std::make_shared<ShaderResources>(context, shader);
    Require(resources->Reusable() && resources->SampledTextures().size() == 1, "the unwatch template is not reusable");
    ShaderResources::ProofReport report{};
    Require(resources->Revalidate(shader, &report) && report.path == ShaderResources::ProofPath::Fast, "the unwatch template did not prove current through the full proof");
    Require(resources->Revalidate(shader, &report) && report.path == ShaderResources::ProofPath::Full && report.failure == ShaderResources::ProofFailure::None, "an unchanged template in the same collect epoch did not take the epoch exit");
    const auto unwatchBefore = AgcDriver::GuestMemory::UnwatchSerial();
    const auto proofBefore = AgcDriver::GuestMemory::ProofSerial();
    AgcDriver::GuestMemory::Unwatch(surface.Address(), SurfaceBytes);
    const bool unwatched = AgcDriver::GuestMemory::UnwatchSerial() != unwatchBefore;
    auto* bytes = reinterpret_cast<std::uint8_t*>(surface.Address());
    bytes[0] = static_cast<std::uint8_t>(bytes[0] ^ 0xffu);
    const bool exitProved = resources->Revalidate(shader, &report);
    const bool proofMoved = AgcDriver::GuestMemory::ProofSerial() != proofBefore;
    AgcDriver::GuestMemory::BreakProofs();
    const bool fullProved = resources->Revalidate(shader, &report);
    std::printf("unwatch in one collect epoch: unwatched %s, proof serial %s; after a CPU write the epoch exit %s and the full proof %s\n", unwatched ? "yes" : "no", proofMoved ? "moved" : "unchanged", exitProved ? "proved current" : "refused", fullProved ? "proved current" : "refused");
    Require(unwatched, "unwatching the surface did not bump the unwatch serial");
    Require(!exitProved || fullProved, "an unwatch let the epoch exit prove current a template the full proof refuses");
    resources.reset();
    ClearCachedTextures(context.device);
    std::puts("template over an unwatched surface in the same collect epoch passed");
}

ShaderRecompiler::RecompileResult ImageProgramAt(std::uint64_t address, bool sampled, std::uint64_t keys = 0) {
    auto program = SampledProgram(address);
    auto& binding = program.bindings.front();
    const auto words = Descriptor(address, Side, Format32UInt, keys);
    binding.guestDescriptor.assign(words.begin(), words.end());
    if (!sampled) {
        binding.kind = ShaderRecompiler::DescriptorKind::StorageImage;
        binding.binding = ShaderRecompiler::RuntimeAbi::FirstStorageImageBinding + PlaceholderDimensionsPerClass + 2u;
    }
    return program;
}

void remappedEpochTests(Context context) {
    PlaceholderImages placeholders(context);
    context.placeholderImages = &placeholders;
    TextureCache textures(context);
    context.textureCache = &textures;
    WatchedSurface surface(context);
    Block elsewhere(context);
    ClearCachedTextures(context.device);
    Require(ShaderResources::EpochProofs(), "the remapped-allocation fixture needs epoch proofs on");
    const auto replaceRegistry = [](std::uint64_t address, std::size_t bytes) {
        auto* memory = reinterpret_cast<void*>(address);
        GuestAllocations::Mutation mutation;
        mutation.Remove(memory);
        mutation.Add(memory, bytes, true, true, true);
    };
    const auto replacePages = [&](std::uint64_t address) {
        auto* memory = reinterpret_cast<std::uint8_t*>(address);
        GuestAllocations::Mutation mutation;
        mutation.Remove(memory);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(memory, SurfaceBytes);
        GuestArena::GuestArenaCommit_nid_postfix(memory, SurfaceBytes, PAGE_READWRITE, SurfaceBytes);
#else
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(memory, SurfaceBytes);
        Require(mmap(memory, SurfaceBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) != MAP_FAILED, "cannot map fresh pages over the surface");
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(memory, SurfaceBytes);
#endif
        mutation.Add(memory, SurfaceBytes, true, true, true);
    };
    const auto exitInputs = [] { return std::array<std::uint64_t, 8>{AgcDriver::GuestMemory::CollectEpoch(), AgcDriver::GuestMemory::ProofSerial(), StorageTexture::PendingSerial(), ShaderResources::TextureReleases(), AgcDriver::GuestMemory::UnwatchSerial(), HostImportSetGeneration(), RetiredImportSerial(), DepthSurfacesSerial()}; };
    const auto movedInputs = [&](const std::array<std::uint64_t, 8>& before) {
        constexpr std::array<const char*, 8> names{"epoch", "proof", "pending", "releases", "unwatch", "import set", "retired imports", "surfaces"};
        const auto after = exitInputs();
        std::string moved;
        for (std::size_t input = 0; input < names.size(); ++input) {
            if (before[input] != after[input]) moved += std::string(moved.empty() ? "" : ", ") + names[input];
        }
        return moved;
    };
    const auto reused = [](ShaderResources& resources, const CompiledShader& shader, bool& proved) {
        const auto reuses = EpochProofCounts().resourceReuses.Sum();
        proved = resources.Revalidate(shader);
        return EpochProofCounts().resourceReuses.Sum() != reuses;
    };
    const auto settle = [&](ShaderResources& resources, const CompiledShader& shader) {
        bool proved = false;
        bool settled = false;
        for (int round = 0; round < 4 && !settled; ++round) settled = reused(resources, shader, proved) && proved;
        return settled;
    };
    for (const bool pages : {false, true}) {
        for (const bool sampled : {true, false}) {
            const char* kind = sampled ? "sampled" : "storage";
            ClearHostImports(context.device);
            std::memset(reinterpret_cast<void*>(surface.Address()), 0x5a, SurfaceBytes);
            AgcDriver::GuestMemory::CollectWritesUncached(surface.Address(), SurfaceBytes);
            AgcDriver::GuestMemory::BumpCollectEpoch();
            const auto program = ImageProgramAt(surface.Address(), sampled);
            const CompiledShader shader{ShaderRecompiler::ShaderStage::Compute, &program, 0};
            auto resources = std::make_shared<ShaderResources>(context, shader);
            Require(resources->Reusable() && (sampled ? resources->SampledTextures().size() == 1 : resources->StorageImages().size() == 1), std::string("the remapped-allocation ") + kind + " template is not reusable");
            Require(settle(*resources, shader), std::string("an unchanged ") + kind + " template in the same collect epoch never took the epoch exit");
            const auto bound = sampled ? resources->SampledTextures().front() : nullptr;
            const auto before = exitInputs();
            if (pages) replacePages(surface.Address());
            else replaceRegistry(surface.Address(), SurfaceBytes);
            const auto moved = movedInputs(before);
            bool exitProved = false;
            const bool exited = reused(*resources, shader, exitProved);
            AgcDriver::GuestMemory::BreakProofs();
            const bool fullProved = resources->Revalidate(shader);
            const bool relooked = sampled && Sampled(context, surface.Address()) != bound;
            std::printf("remapped allocation (%s): a %s template, exit inputs moved: %s; the next proof %s the exit and %s; the full proof %s%s\n", pages ? "fresh pages" : "registry only", kind, moved.empty() ? "none" : moved.c_str(), exited ? "took" : "did not take", exitProved ? "proved current" : "refused", fullProved ? "proved current" : "refused", sampled ? (relooked ? "; a new lookup makes another texture" : "; a new lookup hands back the bound texture") : "");
            Require(!exitProved || fullProved, std::string("a ") + kind + " template proved current through the epoch exit over an image whose guest allocation was replaced, which the full proof refuses");
            Require(!exited, std::string("a ") + kind + " template took the epoch exit over an image whose guest allocation was replaced");
            Require(!sampled || !pages || !fullProved, "the full proof kept a sampled image over fresh pages, so the case tests nothing");
            resources.reset();
            ClearCachedTextures(context.device);
        }
    }
#ifdef _WIN32
    for (const bool sampled : {true, false}) {
        const char* kind = sampled ? "sampled" : "storage";
        ClearHostImports(context.device);
        auto* memory = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(SurfaceBytes, 65536));
        Require(memory != nullptr, "cannot reserve the section-backed surface");
        struct Views {
            std::uint8_t* memory;
            std::array<HANDLE, 2> sections{};
            bool registered = false;
            ~Views() {
                if (registered) GuestAllocations::Mutation().Remove(memory);
                GuestArena::GuestArenaReset_nid_postfix(memory, SurfaceBytes);
                GuestArena::GuestArenaRelease_nid_postfix(memory, SurfaceBytes);
                for (auto* section : sections) {
                    if (section == nullptr) continue;
                    GuestArena::GuestArenaForgetSection_nid_postfix(section);
                    CloseHandle(section);
                }
            }
        } views{memory};
        for (auto& section : views.sections) section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, static_cast<DWORD>(SurfaceBytes), nullptr);
        Require(views.sections[0] != nullptr && views.sections[1] != nullptr, "cannot create the surface's section backings");
        auto* fill = MapViewOfFile(views.sections[1], FILE_MAP_WRITE, 0, 0, SurfaceBytes);
        Require(fill != nullptr, "cannot fill the replacement section");
        std::memset(fill, 0x33, SurfaceBytes);
        UnmapViewOfFile(fill);
        GuestArena::GuestArenaMap_nid_postfix(memory, SurfaceBytes, views.sections[0], 0, PAGE_READWRITE);
        std::memset(memory, 0x5a, SurfaceBytes);
        GuestAllocations::Mutation().Add(memory, SurfaceBytes, true, true, true);
        views.registered = true;
        const auto address = reinterpret_cast<std::uint64_t>(memory);
        AgcDriver::GuestMemory::CollectWritesUncached(address, SurfaceBytes);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        const auto program = ImageProgramAt(address, sampled);
        const CompiledShader shader{ShaderRecompiler::ShaderStage::Compute, &program, 0};
        auto resources = std::make_shared<ShaderResources>(context, shader);
        const bool settled = resources->Reusable() && settle(*resources, shader);
        const auto before = exitInputs();
        {
            GuestAllocations::Mutation mutation;
            mutation.Remove(memory);
            GuestArena::GuestArenaReset_nid_postfix(memory, SurfaceBytes);
            GuestArena::GuestArenaMap_nid_postfix(memory, SurfaceBytes, views.sections[1], 0, PAGE_READWRITE);
            mutation.Add(memory, SurfaceBytes, true, true, true);
        }
        const auto moved = movedInputs(before);
        bool exitProved = false;
        const bool exited = settled && reused(*resources, shader, exitProved);
        AgcDriver::GuestMemory::BreakProofs();
        const bool fullProved = resources->Revalidate(shader);
        std::printf("remapped allocation (section view replaced): a %s template %s, exit inputs moved: %s; the next proof %s the exit and %s; the full proof %s\n", kind, settled ? "on the exit" : "never on the exit", moved.empty() ? "none" : moved.c_str(), exited ? "took" : "did not take", exitProved ? "proved current" : "refused", fullProved ? "proved current" : "refused");
        Require(settled, std::string("an unchanged section-backed ") + kind + " template in the same collect epoch never took the epoch exit");
        Require(!exitProved || fullProved, std::string("a ") + kind + " template proved current through the epoch exit over a section view replaced under its image, which the full proof refuses");
        Require(!exited, std::string("a ") + kind + " template took the epoch exit over a section view replaced under its image");
        Require(!sampled || !fullProved, "the full proof kept a sampled image over a replaced section view, so the case tests nothing");
        resources.reset();
        ClearCachedTextures(context.device);
    }
#endif
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto program = ImageProgramAt(surface.Address(), true);
    const CompiledShader shader{ShaderRecompiler::ShaderStage::Compute, &program, 0};
    auto resources = std::make_shared<ShaderResources>(context, shader);
    Require(resources->Reusable() && settle(*resources, shader), "the unrelated-allocation template never took the epoch exit");
    const auto before = exitInputs();
    replaceRegistry(elsewhere.Surface(0), BlockBytes);
    const auto moved = movedInputs(before);
    bool proved = false;
    const bool exited = reused(*resources, shader, proved);
    std::printf("remapped allocation: a sampled template after an allocation outside its images was replaced in the same collect epoch (exit inputs moved: %s): the next proof %s the exit and %s\n", moved.empty() ? "none" : moved.c_str(), exited ? "took" : "did not take", proved ? "proved current" : "refused");
    Require(exited && proved, "replacing an allocation outside the template's images kept it off the epoch exit");
    resources.reset();
    ClearCachedTextures(context.device);
    constexpr std::size_t keyBytes = 65536;
    WatchedSurface keys(context, keyBytes);
    std::memset(reinterpret_cast<void*>(keys.Address()), 0, keyBytes);
    AgcDriver::GuestMemory::CollectWritesUncached(keys.Address(), keyBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto keyedProgram = ImageProgramAt(surface.Address(), true, keys.Address());
    const CompiledShader keyedShader{ShaderRecompiler::ShaderStage::Compute, &keyedProgram, 0};
    auto keyed = std::make_shared<ShaderResources>(context, keyedShader);
    Require(keyed->Reusable() && settle(*keyed, keyedShader), "the keyed template never took the epoch exit");
    const auto keysBefore = exitInputs();
    replaceRegistry(keys.Address(), keyBytes);
    const auto keysMoved = movedInputs(keysBefore);
    bool keysProved = false;
    const bool keysExited = reused(*keyed, keyedShader, keysProved);
    std::printf("remapped allocation: a sampled template after the allocation of its DCC keys was replaced in the same collect epoch (exit inputs moved: %s): the next proof %s the exit and %s\n", keysMoved.empty() ? "none" : keysMoved.c_str(), keysExited ? "took" : "did not take", keysProved ? "proved current" : "refused");
    Require(keysMoved.empty(), "replacing the allocation of a sampled template's DCC keys moved another epoch exit input, so the case tests nothing");
    Require(!keysExited, "a sampled template took the epoch exit over DCC keys whose guest allocation was replaced");
    keyed.reset();
    ClearCachedTextures(context.device);
    if (context.hostImportAlignment != 0) {
        constexpr std::size_t importBytes = std::max<std::size_t>(SurfaceBytes, 0x100000);
        WatchedSurface imported(context, importBytes);
        ClearCachedTextures(context.device);
        if (HostImportFor(context, imported.Address(), importBytes) != nullptr && AgcDriver::GuestMemory::Watched(imported.Address(), importBytes)) {
            const auto viewKeys = elsewhere.Surface(0);
            std::memset(reinterpret_cast<void*>(viewKeys), 0, keyBytes);
            const auto stored = CachedStorageSurface(context, DecodeTextureResource(Descriptor(imported.Address(), Side, Format32UInt, viewKeys)));
            AgcDriver::GuestMemory::BumpCollectEpoch();
            const auto viewProgram = ImageProgramAt(imported.Address(), true);
            const CompiledShader viewShader{ShaderRecompiler::ShaderStage::Compute, &viewProgram, 0};
            auto view = std::make_shared<ShaderResources>(context, viewShader);
            Require(stored != nullptr && view->Reusable() && view->SampledTextures().size() == 1 && view->SampledTextures().front()->StorageSource() == stored.get(), "the unkeyed sampled template does not view the keyed storage image");
            Require(settle(*view, viewShader), "the template over a keyed storage image never took the epoch exit");
            const auto viewBefore = exitInputs();
            replaceRegistry(viewKeys, BlockBytes);
            const auto viewMoved = movedInputs(viewBefore);
            bool viewProved = false;
            const bool viewExited = reused(*view, viewShader, viewProved);
            std::printf("remapped allocation: an unkeyed sampled template over a storage image with DCC keys after the allocation of those keys was replaced in the same collect epoch (exit inputs moved: %s): the next proof %s the exit and %s\n", viewMoved.empty() ? "none" : viewMoved.c_str(), viewExited ? "took" : "did not take", viewProved ? "proved current" : "refused");
            Require(viewMoved.empty(), "replacing the allocation of a storage image's DCC keys moved another epoch exit input, so the case tests nothing");
            Require(!viewExited, "a sampled template took the epoch exit over its storage image's DCC keys whose guest allocation was replaced");
            view.reset();
        } else {
            std::puts("skipped, the host import of the surface is unavailable or left the write watch: the keys of a storage image behind an unkeyed view are not tested");
        }
        ClearCachedTextures(context.device);
    }
    struct SplitAllocation {
        std::uint8_t* memory;
        std::size_t bytes;
        std::size_t head;
        SplitAllocation(std::uint64_t address, std::size_t bytes, std::size_t head) : memory(reinterpret_cast<std::uint8_t*>(address)), bytes(bytes), head(head) {
            GuestAllocations::Mutation mutation;
            mutation.Remove(memory);
            mutation.Add(memory, head, true, true, true);
            mutation.Add(memory + head, bytes - head, true, true, false);
        }
        ~SplitAllocation() {
            GuestAllocations::Mutation mutation;
            mutation.Remove(memory + head);
            mutation.Remove(memory);
            mutation.Add(memory, bytes, true, true, true);
        }
        SplitAllocation(const SplitAllocation&) = delete;
        SplitAllocation& operator=(const SplitAllocation&) = delete;
        void ReplaceTail() const {
            GuestAllocations::Mutation mutation;
            mutation.Remove(memory + head);
            mutation.Add(memory + head, bytes - head, true, true, false);
        }
    };
    const auto layeredWords = [](std::uint64_t address, std::uint64_t keys) {
        auto words = Descriptor(address, Side, Format32UInt, keys);
        words[3] = (words[3] & 0x0fffffffu) | (Type2DArray << 28u);
        words[4] = 1u;
        return words;
    };
    constexpr std::size_t keyHalf = 65536;
    const auto uncompressedKeys = [](const WatchedSurface& memory, std::size_t bytes) {
        std::memset(reinterpret_cast<void*>(memory.Address()), 0xff, bytes);
        AgcDriver::GuestMemory::CollectWritesUncached(memory.Address(), bytes);
    };
    enum class ViewKeys { None, Source, Named };
    for (const auto mode : {ViewKeys::None, ViewKeys::Source, ViewKeys::Named}) {
        const char* kind = mode == ViewKeys::None ? "an unkeyed view" : mode == ViewKeys::Source ? "a view naming its image's keys" : "a view naming other keys";
        ClearCachedTextures(context.device);
        WatchedSurface layered(context, 2 * SurfaceBytes);
        WatchedSurface tailed(context, 2 * keyHalf);
        WatchedSurface other(context, keyHalf);
        uncompressedKeys(tailed, 2 * keyHalf);
        uncompressedKeys(other, keyHalf);
        const auto viewBytes = DescribeSurface(DecodeTextureResource(Descriptor(layered.Address()))).guestBytes;
        const auto sourceBytes = DescribeSurface(DecodeTextureResource(layeredWords(layered.Address(), 0))).guestBytes;
        Require(viewBytes < sourceBytes && sourceBytes <= 2 * SurfaceBytes && DccKeyBytes(viewBytes) < DccKeyBytes(sourceBytes) && DccKeyBytes(sourceBytes) <= keyHalf, "the two-layer array does not take more keys than its first layer within the fixture");
        const auto edge = tailed.Address() + keyHalf - DccKeyBytes(viewBytes);
        SplitAllocation split(tailed.Address(), 2 * keyHalf, keyHalf);
        ClearHostImports(context.device);
        const auto stored = CachedStorageSurface(context, DecodeTextureResource(layeredWords(layered.Address(), mode == ViewKeys::Named ? other.Address() : edge)));
        Require(stored != nullptr && stored->GuestBytes() == sourceBytes && stored->UploadedKeys() == DccKeys::Uncompressed, "the array's storage image does not hold the array under uncompressed keys");
        stored->MarkDirty();
        AgcDriver::GuestMemory::BumpCollectEpoch();
        const auto viewProgram = ImageProgramAt(layered.Address(), true, mode == ViewKeys::None ? 0 : edge);
        const CompiledShader viewShader{ShaderRecompiler::ShaderStage::Compute, &viewProgram, 0};
        auto view = std::make_shared<ShaderResources>(context, viewShader);
        Require(view->Reusable() && view->SampledTextures().size() == 1 && view->SampledTextures().front()->StorageSource() == stored.get(), std::string(kind) + " of the first layer does not view the pending array's storage image");
        Require(settle(*view, viewShader), std::string(kind) + " of a pending array never took the epoch exit");
        const auto before = exitInputs();
        split.ReplaceTail();
        const auto moved = movedInputs(before);
        bool proved = false;
        const bool exited = reused(*view, viewShader, proved);
        std::printf("remapped allocation: %s of the first layer of a pending two-layer array after the allocation of the array's last keys was replaced in the same collect epoch (exit inputs moved: %s): the next proof %s the exit and %s\n", kind, moved.empty() ? "none" : moved.c_str(), exited ? "took" : "did not take", proved ? "proved current" : "refused");
        Require(moved.empty(), std::string("replacing the allocation of an array's last keys under ") + kind + " moved another epoch exit input, so the case tests nothing");
        Require(!exited, std::string(kind) + " took the epoch exit over keys of its storage image whose guest allocation was replaced");
        view.reset();
        stored->Flush();
    }
    {
        ClearCachedTextures(context.device);
        WatchedSurface image(context);
        WatchedSurface own(context, keyHalf);
        WatchedSurface named(context, 2 * keyHalf);
        uncompressedKeys(own, keyHalf);
        uncompressedKeys(named, 2 * keyHalf);
        SplitAllocation split(named.Address(), 2 * keyHalf, keyHalf);
        ClearHostImports(context.device);
        const auto stored = CachedStorageSurface(context, DecodeTextureResource(Descriptor(image.Address(), Side, Format32UInt, own.Address())));
        AgcDriver::GuestMemory::BumpCollectEpoch();
        const auto program = ImageProgramAt(image.Address(), false, named.Address() + keyHalf);
        const CompiledShader shader{ShaderRecompiler::ShaderStage::Compute, &program, 0};
        auto resources = std::make_shared<ShaderResources>(context, shader);
        Require(stored != nullptr && resources->Reusable() && resources->StorageImages().size() == 1 && resources->StorageImages().front().first == stored->Image(), "a storage binding naming other keys does not use the cached image that serves them");
        Require(settle(*resources, shader), "a storage template naming other keys never took the epoch exit");
        const auto before = exitInputs();
        split.ReplaceTail();
        const auto moved = movedInputs(before);
        bool proved = false;
        const bool exited = reused(*resources, shader, proved);
        std::printf("remapped allocation: a storage template whose binding names keys other than its image's after the allocation of the named keys was replaced in the same collect epoch (exit inputs moved: %s): the next proof %s the exit and %s\n", moved.empty() ? "none" : moved.c_str(), exited ? "took" : "did not take", proved ? "proved current" : "refused");
        Require(moved.empty(), "replacing the allocation of a storage binding's named keys moved another epoch exit input, so the case tests nothing");
        Require(!exited, "a storage template took the epoch exit over its binding's named keys whose guest allocation was replaced");
        resources.reset();
    }
    ClearCachedTextures(context.device);
    std::puts("templates over a remapped allocation in the same collect epoch passed");
}

void releasedEpochTests(Context context) {
    PlaceholderImages placeholders(context);
    context.placeholderImages = &placeholders;
    TextureCache textures(context);
    context.textureCache = &textures;
    WatchedSurface surface(context);
    ClearCachedTextures(context.device);
    Require(ShaderResources::EpochProofs(), "the released-texture fixture needs epoch proofs on");
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto program = SampledProgram(surface.Address());
    const CompiledShader shader{ShaderRecompiler::ShaderStage::Compute, &program, 0};
    auto first = std::make_shared<ShaderResources>(context, shader);
    Require(first->Reusable() && first->SampledTextures().size() == 1, "the released-texture template is not reusable");
    const auto bound = first->SampledTextures().front();
    ShaderResources::ProofReport report{};
    Require(first->Revalidate(shader, &report) && report.path == ShaderResources::ProofPath::Fast, "the released-texture template did not prove current through the full proof");
    Require(first->Revalidate(shader, &report) && report.path == ShaderResources::ProofPath::Full && report.failure == ShaderResources::ProofFailure::None, "an unchanged template in the same collect epoch did not take the epoch exit");
    ClearCachedTextures(context.device);
    Require(bound->Released(), "evicting the bound texture did not release it");
    Require(!first->Revalidate(shader, &report), "a template binding a released texture proved current through the epoch exit");
    Require(!first->Revalidate(shader, &report), "a template binding a released texture proved current on the next revalidation");
    first.reset();
    ClearCachedTextures(context.device);
    std::puts("template over a released texture in the same collect epoch passed");
}

void epochReuseTests(Context context) {
    PlaceholderImages placeholders(context);
    context.placeholderImages = &placeholders;
    TextureCache textures(context);
    context.textureCache = &textures;
    WatchedSurface surface(context);
    ClearCachedTextures(context.device);
    Require(ShaderResources::EpochProofs(), "the default committer configuration does not enable epoch proofs");
    const auto program = SampledProgram(surface.Address());
    const CompiledShader shader{ShaderRecompiler::ShaderStage::Compute, &program, 0};
    auto* bytes = reinterpret_cast<std::uint8_t*>(surface.Address());
    const auto reused = [&](const char* label) {
        AgcDriver::GuestMemory::BumpCollectEpoch();
        auto resources = std::make_shared<ShaderResources>(context, shader);
        Require(resources->Reusable() && resources->SampledTextures().size() == 1, label);
        ShaderResources::ProofReport report{};
        Require(resources->Revalidate(shader, &report) && report.path == ShaderResources::ProofPath::Fast, "a fresh template did not prove current through the full proof");
        Require(resources->Revalidate(shader, &report) && report.path == ShaderResources::ProofPath::Full && report.failure == ShaderResources::ProofFailure::None, "an unchanged template in the same collect epoch did not reuse its resource proof");
        return resources;
    };
    ShaderResources::ProofReport report{};
    auto broken = reused("the proof-invalidation template is not reusable");
    bytes[0] = static_cast<std::uint8_t>(bytes[0] ^ 0xffu);
    AgcDriver::GuestMemory::CollectWritesUncached(surface.Address(), SurfaceBytes);
    AgcDriver::GuestMemory::BreakProofs();
    Require(!broken->Revalidate(shader, &report), "a template over a surface collected as written before a proof invalidation proved current");
    Require(Sampled(context, surface.Address()) != broken->SampledTextures().front(), "the lookup after the collected write handed back the stale texture");
    broken.reset();
    ClearCachedTextures(context.device);
    auto advanced = reused("the next-epoch template is not reusable");
    bytes[0] = static_cast<std::uint8_t>(bytes[0] ^ 0xffu);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(!advanced->Revalidate(shader, &report), "a template over a surface written before the next collect epoch proved current");
    const auto updated = Sampled(context, surface.Address());
    Require(updated != advanced->SampledTextures().front(), "the lookup after the write handed back the stale texture");
    advanced.reset();
    ClearCachedTextures(context.device);
    std::puts("resource proof reuse and invalidation passed");
}

void epochVerifyWorkTests(Context context) {
    PlaceholderImages placeholders(context);
    context.placeholderImages = &placeholders;
    TextureCache textures(context);
    context.textureCache = &textures;
    auto* memory = static_cast<std::uint8_t*>(AllocateWatched(SurfaceBytes, 65536));
    Require(memory != nullptr, "the verify-work fixture needs the guest write watch");
    std::memset(memory, 0x5a, SurfaceBytes);
    GuestAllocations::Mutation().Add(memory, SurfaceBytes, true, true, false);
    struct Cleanup {
        std::uint8_t* memory;
        ~Cleanup() {
            GuestAllocations::Mutation().Remove(memory);
            ReleaseWatched(memory, SurfaceBytes);
        }
    } cleanup{memory};
    const auto address = reinterpret_cast<std::uint64_t>(memory);
    ClearCachedTextures(context.device);
    Require(ShaderResources::EpochProofs(), "the verify-work fixture needs epoch proofs on");
    AgcDriver::GuestMemory::BumpCollectEpoch();
    ShaderRecompiler::DescriptorBinding binding{};
    binding.kind = ShaderRecompiler::DescriptorKind::StorageImage;
    binding.role = ShaderRecompiler::DescriptorRole::GuestImages;
    binding.descriptorSet = 0;
    binding.binding = ShaderRecompiler::RuntimeAbi::FirstStorageImageBinding + PlaceholderDimensionsPerClass + 2u;
    binding.count = 1;
    binding.imageShape = ShaderRecompiler::DescriptorImageShape::Image2D;
    binding.imageWritten.assign(1, false);
    binding.imageSamplers.assign(1, 0u);
    const auto words = Descriptor(address);
    binding.guestDescriptor.assign(words.begin(), words.end());
    ShaderRecompiler::RecompileResult program;
    program.bindings.push_back(std::move(binding));
    const CompiledShader shader{ShaderRecompiler::ShaderStage::Compute, &program, 0};
    auto resources = std::make_shared<ShaderResources>(context, shader);
    struct Release {
        std::shared_ptr<ShaderResources>& resources;
        VkDevice device;
        ~Release() {
            resources.reset();
            ClearCachedTextures(device);
        }
    } release{resources, context.device};
    Require(resources->Reusable() && resources->StorageImages().size() == 1, "the storage image template is not reusable");
    const bool tracked = AgcDriver::GuestMemory::Watched(address, SurfaceBytes);
#ifndef _WIN32
    Require(tracked, "the storage image's host import left its memory unwatched under APS5_WRITE_WATCH_IMPORTS=watch");
#endif
    ShaderResources::ProofReport report{};
    Require(resources->Revalidate(shader, &report), "the storage image template did not prove current through the full proof");
    bool settled = false;
    for (int round = 0; round < 4 && !settled; ++round) {
        const auto proofs = EpochProofCounts().resourceProofs.Sum();
        Require(resources->Revalidate(shader, &report), "an unchanged storage image template stopped proving current");
        settled = EpochProofCounts().resourceProofs.Sum() == proofs;
    }
    Require(settled, "an unchanged storage image template in the same collect epoch never took the epoch exit");
    if (tracked) {
        const auto image = CachedStorageSurface(context, DecodeTextureResource(words));
        Require(image != nullptr && image->Refresh(), "the set's storage image did not refresh in the collect epoch");
        const auto reusedBefore = EpochProofCounts().storageReuses.Sum();
        Require(image->Refresh() && EpochProofCounts().storageReuses.Sum() != reusedBefore, "the set's storage image did not take its epoch proof");
        std::puts("the set's storage image took its own epoch proof before the held store");
    } else {
        std::puts("the set's storage image cannot take its own epoch proof: its host import left the memory unwatched on this device (direct host imports use comparisons)");
    }
    const std::vector<std::byte> fill(SurfaceBytes, std::byte{0x21});
    {
        struct Held {
            Held() { AgcDriver::GuestMemory::HoldProofBreaksForTest(true); }
            ~Held() { AgcDriver::GuestMemory::HoldProofBreaksForTest(false); }
        } held;
        AgcDriver::GuestMemory::Write(address, fill, 4);
    }
    const auto proofs = EpochProofCounts().resourceProofs.Sum();
    Require(resources->Revalidate(shader, &report) && EpochProofCounts().resourceProofs.Sum() == proofs, "a storage image template whose guest store held its proof break did not take the epoch exit");
    std::puts("epoch exit over a storage image stored to with its proof break held: taken");
}

bool lookupChangedTests(Context context) {
    PlaceholderImages placeholders(context);
    context.placeholderImages = &placeholders;
    TextureCache textures(context);
    context.textureCache = &textures;
    if (context.hostImportAlignment == 0) {
        Require(std::getenv("ANYPS5_REQUIRE_VULKAN") == nullptr, "the lookup-changed test requires host imports");
        std::puts("skipped, host imports are unavailable");
        return false;
    }
    WatchedSurface surface(context);
    ClearCachedTextures(context.device);
    const auto program = SampledProgram(surface.Address());
    const CompiledShader shader{ShaderRecompiler::ShaderStage::Compute, &program, 0};
    auto first = std::make_shared<ShaderResources>(context, shader);
    Require(first->Reusable() && first->SampledTextures().size() == 1, "the lookup-changed template is not reusable");
    const auto bound = first->SampledTextures().front();
    Require(!bound->ViewsStorageImage(), "the lookup-changed fixture is not a snapshot before the import");
    ShaderResources::ProofReport report{};
    Require(first->Revalidate(shader), "the lookup-changed template did not prove current");
    Require(first->Revalidate(shader, &report) && report.path == ShaderResources::ProofPath::Fast, "the lookup-changed template did not take the fast proof");
    first->AgeLastFullWalkForTest(std::chrono::milliseconds(300));
    Require(first->Revalidate(shader, &report), "the audit refused an unchanged template");
    Require(first->SampledTextures().front() == bound, "the audit changed the bound texture");
    first->AgeLastFullWalkForTest(std::chrono::milliseconds(300));
    Require(first->Revalidate(shader, &report) && report.path == ShaderResources::ProofPath::Fast && !report.audited, "a proof past the audit interval took the full walk although no host import changed since the last one");
#ifdef _WIN32
    Require(GuestArena::GuestArenaAllocate_nid_postfix(SurfaceBytes, 65536) != nullptr, "cannot reserve the gap before the unrelated surface");
#endif
    WatchedSurface unrelated(context);
    std::memset(reinterpret_cast<void*>(unrelated.Address()), 0x33, SurfaceBytes);
    first->AgeLastFullWalkForTest(std::chrono::milliseconds(300));
    Require(first->Revalidate(shader, &report) && report.path == ShaderResources::ProofPath::Fast && !report.audited, "a guest write outside the template's surfaces made a proof past the audit interval take the full walk although no host import changed");
    const auto beforeUnrelated = HostImportSetGeneration();
    if (HostImportFor(context, unrelated.Address(), SurfaceBytes) == nullptr) {
        Require(std::getenv("ANYPS5_REQUIRE_VULKAN") == nullptr, "the host import of the unrelated surface was refused");
        std::puts("skipped, host imports are unavailable");
        return false;
    }
    Require(HostImportSetGeneration() != beforeUnrelated, "adding a host import did not move the import set generation");
    const auto* imported = HostImportFor(context, unrelated.Address(), SurfaceBytes);
    Require(imported != nullptr, "the unrelated host import vanished before the recent-import checks");
    const auto afterUnrelated = HostImportSetGeneration();
    const auto afterInsertion = HostImportsIdentity(context);
    for (unsigned hit = 0; hit < 3; ++hit) {
        Require(HostImportFor(context, unrelated.Address(), SurfaceBytes) == imported, "a repeated lookup replaced the unrelated host import");
        Require(HostImportSetGeneration() == afterUnrelated, "a recent-import hit moved the import set generation");
        Require(HostImportsIdentity(context).inserted == afterInsertion.inserted, "a recent-import hit changed insertion bookkeeping");
    }
    first->AgeLastFullWalkForTest(std::chrono::milliseconds(300));
    Require(first->Revalidate(shader, &report) && report.audited && report.path == ShaderResources::ProofPath::Full, "a proof past the audit interval after a host import was added did not audit the template");
    Require(first->SampledTextures().front() == bound, "the audit after an unrelated host import changed the bound texture");
    Require(first->Revalidate(shader, &report) && report.path == ShaderResources::ProofPath::Fast, "the proof right after an audit did not take the fast proof");
    if (HostImportFor(context, surface.Address(), SurfaceBytes) == nullptr) {
        Require(std::getenv("ANYPS5_REQUIRE_VULKAN") == nullptr, "the host import of the watched surface was refused");
        std::puts("skipped, host imports are unavailable");
        return false;
    }
    Require(!bound->Released(), "the snapshot left the cache without a lookup");
    first->AgeLastFullWalkForTest(std::chrono::milliseconds(300));
    Require(!first->Revalidate(shader, &report), "a template binding a snapshot of a surface its lookup now views through a storage image still proved current past the audit interval");
    const auto view = Sampled(context, surface.Address());
    Require(view != bound && view->ViewsStorageImage(), "the lookup of the imported surface does not view its storage image");
    auto rebuilt = std::make_shared<ShaderResources>(context, shader);
    Require(rebuilt->SampledTextures().front() == view, "the rebuilt template does not bind the storage view");
    first.reset();
    rebuilt.reset();
    ClearCachedTextures(context.device);
    std::puts("template over a changed sampled lookup passed");
    return true;
}

bool demandBudgetForTest() {
    const char* value = std::getenv("APS5_TEXTURE_BUDGET_DEMAND");
    return value == nullptr || *value != '0';
}

void reportedBudgetTests(const Context& context) {
    if (context.memoryProperties2 == nullptr) {
        std::puts("VK_EXT_memory_budget unavailable: the sampled texture cache keeps a quarter of the device-local heap");
        return;
    }
    VkPhysicalDeviceMemoryBudgetPropertiesEXT reported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    VkPhysicalDeviceMemoryProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2};
    properties.pNext = &reported;
    context.memoryProperties2(context.physical, &properties);
    const auto budget = SampledTextureBudget(context.memory, &reported, 0, 0, demandBudgetForTest());
    Require(budget >= (2048ull << 20u), "the sampled texture cache budget is below the 2 GiB floor");
    for (std::uint32_t heap = 0; heap < context.memory.memoryHeapCount; ++heap) {
        if ((context.memory.memoryHeaps[heap].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) == 0) continue;
        std::printf("device-local heap %u: %llu MiB, VK_EXT_memory_budget budget %llu MiB, usage %llu MiB\n", heap, static_cast<unsigned long long>(context.memory.memoryHeaps[heap].size >> 20u), static_cast<unsigned long long>(reported.heapBudget[heap] >> 20u), static_cast<unsigned long long>(reported.heapUsage[heap] >> 20u));
    }
    std::printf("sampled texture cache budget %llu MiB, storage image cache budget %llu MiB\n", static_cast<unsigned long long>(budget >> 20u), static_cast<unsigned long long>(TextureCacheBudget(context.memory) >> 20u));
}

void snapshotTests(const Context& context) {
    Block block(context);
    auto first = Sampled(context, block.Surface(0));
    Require(!first->ViewsStorageImage(), "a sampled texture outside host-imported memory is not a snapshot");
    const auto held = TextureCacheUsage().sampledBytes;
    Require(held == first->AllocationBytes(), "a snapshot counted " + std::to_string(held) + " bytes, not its image allocation of " + std::to_string(first->AllocationBytes()));
    const std::weak_ptr<Texture> oldest = first;
    first.reset();
    const auto capacity = static_cast<std::size_t>(Budget / held);
    Require(capacity >= 2u && capacity + 1u < Surfaces, "a snapshot of the 256 KiB surface counts " + std::to_string(held) + " bytes, which the test's 1 MiB budget does not fit as planned");
    for (std::size_t surface = 1; surface < capacity; ++surface) Sampled(context, block.Surface(surface));
    Require(!oldest.expired() && TextureCacheUsage().sampledEntries == capacity, "the sampled texture cache did not keep " + std::to_string(capacity) + " snapshots within its budget");
    Sampled(context, block.Surface(capacity));
    Require(oldest.expired(), "the least recently used snapshot was not evicted past the budget");
    Require(TextureCacheUsage().sampledBytes <= Budget, "the sampled texture cache holds more than its budget");
    ClearCachedTextures(context.device);
    constexpr std::uint32_t TinySide = 16;
    const auto tiny = Sampled(context, block.Surface(0), TinySide);
    const auto guestBytes = DescribeSurface(Resource(block.Surface(0), TinySide)).guestBytes;
    if (tiny->AllocationBytes() >= guestBytes) {
        std::printf("the 16x16 snapshot's image takes %llu bytes, not less than its %llu guest bytes: counting the allocation alone not tested\n", static_cast<unsigned long long>(tiny->AllocationBytes()), static_cast<unsigned long long>(guestBytes));
        return;
    }
    Require(TextureCacheUsage().sampledBytes == tiny->AllocationBytes(), "a snapshot whose " + std::to_string(tiny->AllocationBytes()) + "-byte image is smaller than its " + std::to_string(guestBytes) + " guest bytes counted " + std::to_string(TextureCacheUsage().sampledBytes) + " bytes, not its allocation");
}

void recycleTests(const Context& context) {
    Block block(context);
    ClearCachedTextures(context.device);
    const auto address = block.Surface(0);
    std::memset(reinterpret_cast<void*>(address), 0xa1, SurfaceBytes);
    const auto first = Sampled(context, address);
    Require(Sampled(context, address) == first, "an unchanged surface did not serve its snapshot");
    std::memset(reinterpret_cast<void*>(address), 0xb2, SurfaceBytes);
    const auto second = Sampled(context, address);
    Require(second != first, "a changed surface did not replace its snapshot");
    std::memset(reinterpret_cast<void*>(address), 0xa1, SurfaceBytes);
    const auto third = Sampled(context, address);
    Require(third != second, "the replaced snapshot's size-equal buffer was not reread from guest memory");
    Require(Sampled(context, address) == third, "an unchanged surface did not serve its remade snapshot");
    if (!context.textureCompressionBC) {
        std::puts("BC compressed textures unavailable: a big fast-cleared snapshot taking the parked spare of its size not tested");
        return;
    }
    constexpr std::uint32_t BigSide = Side * 2;
    constexpr std::size_t BigBytes = std::size_t{BigSide} * BigSide * 4u;
    const auto keys = block.Surface(Surfaces - 1);
    std::memset(reinterpret_cast<void*>(keys), 0, SurfaceBytes);
    const WatchedSurface watchedFirst(context, BigBytes);
    const WatchedSurface watchedSecond(context, BigBytes);
    const auto bigFirst = SampledFastCleared(context, watchedFirst.Address(), keys, BigBytes);
    Require(TextureCacheUsage().spareEntries == 1 && TextureCacheUsage().spareBytes == BigBytes, "the first big fast-cleared snapshot did not park its dropped " + std::to_string(BigBytes) + "-byte buffer in the spare pool");
    const auto bigSecond = SampledFastCleared(context, watchedSecond.Address(), keys, BigBytes);
    Require(TextureCacheUsage().spareEntries == 1 && TextureCacheUsage().spareBytes == BigBytes, "the second big fast-cleared snapshot did not take the parked spare of its size");
}

void digestTests(const Context& context) {
    Block block(context);
    ClearCachedTextures(context.device);
    const bool off = RuntimeSwitches::Set(RuntimeSwitch::NoSnapshotDigest);
    constexpr std::uint64_t DigestBytes = SurfaceBytes / 4096u * sizeof(std::uint64_t);
    const auto form = [](bool digests, const char* when) {
        const auto use = TextureCacheUsage();
        const std::string held = std::to_string(use.snapshotEntries) + " entries with " + std::to_string(use.snapshotBytes) + " copied bytes and " + std::to_string(use.digestEntries) + " entries with " + std::to_string(use.digestBytes) + " digest bytes";
        if (digests) Require(use.sampledEntries == 1 && use.digestEntries == 1 && use.digestBytes == DigestBytes && use.snapshotEntries == 0 && use.snapshotBytes == 0, std::string(when) + ": the snapshot does not keep page digests alone, the cache holds " + held);
        else Require(use.sampledEntries == 1 && use.digestEntries == 0 && use.digestBytes == 0 && use.snapshotEntries == 1 && use.snapshotBytes == SurfaceBytes, std::string(when) + ": the snapshot does not keep its guest bytes alone, the cache holds " + held);
        Require(use.spareEntries == 0 && use.spareBytes == 0, std::string(when) + ": a 256 KiB snapshot left a buffer in the spare pool");
    };
    const auto address = block.Surface(0);
    auto* guest = reinterpret_cast<std::uint8_t*>(address);
    const auto changes = [&](bool digests, const char* when) {
        for (const std::size_t offset : {std::size_t{0}, std::size_t{4095}, std::size_t{4096}, SurfaceBytes / 2u + 3u, SurfaceBytes - 1u}) {
            const auto before = Sampled(context, address);
            Require(Sampled(context, address) == before, std::string(when) + ": an unchanged surface did not serve its snapshot");
            guest[offset] ^= 0x40u;
            const auto after = Sampled(context, address);
            Require(after != before, std::string(when) + ": one guest byte changed at offset " + std::to_string(offset) + " still served the old snapshot");
            Require(Sampled(context, address) == after, std::string(when) + ": the remade snapshot was not served again");
            form(digests, when);
        }
    };
    std::memset(guest, 0xa1, SurfaceBytes);
    const auto first = Sampled(context, address);
    Require(!first->ViewsStorageImage(), "the digest fixture is not a snapshot");
    form(!off, "first lookup");
    changes(!off, "as started");
    RuntimeSwitches::Assign(RuntimeSwitch::NoSnapshotDigest, !off);
    const auto kept = Sampled(context, address);
    form(!off, "after the switch moved");
    Require(Sampled(context, address) == kept, "an entry made before APS5_NO_SNAPSHOT_DIGEST moved was not served unchanged");
    changes(off, "with the switch moved");
    RuntimeSwitches::Assign(RuntimeSwitch::NoSnapshotDigest, false);
    ClearCachedTextures(context.device);
    {
        const WatchedSurface watched(context);
        const auto tracked = Sampled(context, watched.Address());
        if (tracked->ViewsStorageImage() || AgcDriver::GuestMemory::CollectWrites(watched.Address(), SurfaceBytes) == 0) std::puts("the write-watched surface is viewed through a storage image or its collect is refused: watched snapshot digests not tested");
        else form(true, "write-watched snapshot");
    }
    RuntimeSwitches::Assign(RuntimeSwitch::NoSnapshotDigest, off);
    ClearCachedTextures(context.device);
}

std::array<std::uint32_t, 8> LinearDescriptor(std::uint64_t address, std::uint32_t side) {
    auto words = Descriptor(address, side);
    words[3] = 0xfacu | (Type2D << 28u);
    return words;
}

void digestSizeTests(const Context& context) {
    Block block(context);
    const bool off = RuntimeSwitches::Set(RuntimeSwitch::NoSnapshotDigest);
    RuntimeSwitches::Assign(RuntimeSwitch::NoSnapshotDigest, false);
    const auto address = block.Surface(1);
    const auto surfaceBytes = [&](std::uint32_t side) { return static_cast<std::size_t>(DescribeSurface(DecodeTextureResource(LinearDescriptor(address, side))).guestBytes); };
    std::uint32_t exact = 0;
    std::uint32_t under = 0;
    for (std::uint32_t side = 1; side <= Side; ++side) {
        const auto bytes = surfaceBytes(side);
        if (bytes == 16384u && exact == 0) exact = side;
        if (bytes < 16384u && (under == 0 || bytes > surfaceBytes(under))) under = side;
    }
    Require(exact != 0 && under != 0 && surfaceBytes(under) > 12288u, "no linear 32-bit square surface takes exactly 16 KiB, or none takes between 12 and 16 KiB");
    struct Case {
        std::uint32_t side;
        bool digested;
    };
    for (const auto [side, digested] : {Case{exact, true}, Case{under, false}}) {
        ClearCachedTextures(context.device);
        const auto bytes = surfaceBytes(side);
        const auto words = LinearDescriptor(address, side);
        const std::string what = "a " + std::to_string(bytes) + "-byte linear snapshot";
        auto* guest = reinterpret_cast<std::uint8_t*>(address);
        std::memset(guest, 0x3c, bytes);
        const auto first = CachedSampledTexture(context, words);
        Require(!first->ViewsStorageImage(), what + " is viewed through a storage image, not a snapshot");
        const auto use = TextureCacheUsage();
        const std::string held = std::to_string(use.snapshotEntries) + " entries with " + std::to_string(use.snapshotBytes) + " copied bytes and " + std::to_string(use.digestEntries) + " entries with " + std::to_string(use.digestBytes) + " digest bytes";
        if (digested) Require(use.sampledEntries == 1 && use.digestEntries == 1 && use.digestBytes == AgcDriver::GuestMemory::DigestPages(address, bytes) * sizeof(std::uint64_t) && use.snapshotEntries == 0 && use.snapshotBytes == 0, what + " (16 KiB) does not keep page digests alone, the cache holds " + held);
        else Require(use.sampledEntries == 1 && use.digestEntries == 0 && use.snapshotEntries == 1 && use.snapshotBytes == bytes, what + " (under 16 KiB) does not keep its guest bytes alone, the cache holds " + held);
        Require(CachedSampledTexture(context, words) == first, what + " that did not change was not served from its entry");
        guest[bytes - 1u] ^= 0x01u;
        const auto changed = CachedSampledTexture(context, words);
        Require(changed != first, what + " whose last byte changed still served the old snapshot");
        Require(CachedSampledTexture(context, words) == changed, what + " remade after a change was not served again");
    }
    std::printf("linear snapshots of %zu bytes keep page digests and of %zu bytes keep their guest bytes\n", surfaceBytes(exact), surfaceBytes(under));
    ClearCachedTextures(context.device);
    constexpr std::uint32_t BigSide = Side * 2u;
    const auto bigAddress = block.Surface(0);
    const auto bigBytes = static_cast<std::size_t>(DescribeSurface(Resource(bigAddress, BigSide)).guestBytes);
    Require(bigBytes > 256u * 1024u && bigBytes <= 4u * SurfaceBytes, "the big untracked surface takes " + std::to_string(bigBytes) + " bytes, not more than 256 KiB within the block");
    const auto before = TextureCacheUsage();
    const auto big = Sampled(context, bigAddress, BigSide);
    const auto parked = TextureCacheUsage();
    if (parked.digestEntries == 0) {
        Require(parked.snapshotEntries == 0, "a " + std::to_string(bigBytes) + "-byte untracked snapshot kept its guest bytes");
        std::puts("the big untracked snapshot was read into a staging buffer for its untracked hint: parking a digested snapshot's buffer not tested");
    } else {
        Require(parked.digestEntries == 1 && parked.snapshotEntries == 0 && parked.spareEntries == before.spareEntries + 1u && parked.spareBytes == before.spareBytes + bigBytes, "a digested " + std::to_string(bigBytes) + "-byte snapshot did not park its buffer in the spare pool: " + std::to_string(parked.spareEntries) + " spare buffers of " + std::to_string(parked.spareBytes) + " bytes, " + std::to_string(before.spareEntries) + " before");
        Require(Sampled(context, bigAddress, BigSide) == big, "an unchanged big untracked surface was not served from its page digests");
        reinterpret_cast<std::uint8_t*>(bigAddress)[bigBytes - 1u] ^= 0x10u;
        const auto remade = Sampled(context, bigAddress, BigSide);
        const auto again = TextureCacheUsage();
        Require(remade != big && again.digestEntries == 1 && again.snapshotEntries == 0 && again.spareEntries == parked.spareEntries && again.spareBytes == parked.spareBytes, "the big untracked surface remade after a change did not take the parked buffer and park it again");
        reinterpret_cast<std::uint8_t*>(bigAddress)[bigBytes - 1u] ^= 0x10u;
        std::printf("a digested %zu-byte snapshot parks its buffer, and its remake takes it back\n", bigBytes);
    }
    RuntimeSwitches::Assign(RuntimeSwitch::NoSnapshotDigest, off);
    ClearCachedTextures(context.device);
}

void digestEvictionTests(const Context& context) {
    Block block(context);
    const bool off = RuntimeSwitches::Set(RuntimeSwitch::NoSnapshotDigest);
    constexpr std::uint64_t SurfaceDigestBytes = SurfaceBytes / 4096u * sizeof(std::uint64_t);
    for (const bool copies : {false, true}) {
        ClearCachedTextures(context.device);
        RuntimeSwitches::Assign(RuntimeSwitch::NoSnapshotDigest, copies);
        const std::string form = copies ? "with APS5_NO_SNAPSHOT_DIGEST" : "with page digests";
        Recorder::CountPresent();
        const auto digestedBefore = SampledSnapshotsDigested();
        const auto bytes = Sampled(context, block.Surface(0))->AllocationBytes();
        const auto capacity = static_cast<std::size_t>(Budget / bytes);
        Require(capacity >= 2u && 2u * capacity + 1u <= Surfaces, "a snapshot of the 256 KiB surface holds " + std::to_string(bytes) + " bytes, which the test's 1 MiB budget does not fit as planned");
        const auto held = [&](const char* when) {
            const auto use = TextureCacheUsage();
            const auto entries = use.sampledEntries;
            const bool kept = copies ? use.snapshotEntries == entries && use.snapshotBytes == entries * SurfaceBytes && use.digestEntries == 0 && use.digestBytes == 0 : use.digestEntries == entries && use.digestBytes == entries * SurfaceDigestBytes && use.snapshotEntries == 0 && use.snapshotBytes == 0;
            Require(entries == capacity && kept && use.spareEntries == 0 && use.spareBytes == 0, form + ", " + when + ": " + std::to_string(entries) + " entries of " + std::to_string(capacity) + " hold " + std::to_string(use.snapshotBytes) + " copied bytes in " + std::to_string(use.snapshotEntries) + " entries, " + std::to_string(use.digestBytes) + " digest bytes in " + std::to_string(use.digestEntries) + " entries and " + std::to_string(use.spareBytes) + " spare bytes");
        };
        std::vector<std::weak_ptr<Texture>> first(capacity);
        for (std::size_t surface = 0; surface < capacity; ++surface) first[surface] = Sampled(context, block.Surface(surface));
        held("a frame that fills the budget");
        Require(SampledSnapshotsDigested() - digestedBefore == (copies ? 0u : capacity), form + ": " + std::to_string(SampledSnapshotsDigested() - digestedBefore) + " snapshots were counted as made with page digests for the " + std::to_string(capacity) + " entries the budget took");
        const auto digestedCached = SampledSnapshotsDigested();
        const std::weak_ptr<Texture> uncached = Sampled(context, block.Surface(2u * capacity));
        Require(!uncached.expired(), form + ": a snapshot refused by a full cache was not kept for its present");
        Require(SampledSnapshotsDigested() == digestedCached, form + ": a snapshot the cache did not keep was counted as made with page digests");
        held("after a first use the cache did not keep in its entries");
        Recorder::CountPresent();
        Recorder::CountPresent();
        for (std::size_t surface = capacity; surface < 2u * capacity; ++surface) Sampled(context, block.Surface(surface));
        for (std::size_t surface = 0; surface < capacity; ++surface) Require(first[surface].expired(), form + ": surface " + std::to_string(surface) + " of a frame two presents back was not evicted for a new one");
        held("after a later frame evicted every entry of the first");
        Recorder::CountPresent();
        Recorder::CountPresent();
        auto* guest = reinterpret_cast<std::uint8_t*>(block.Surface(0));
        guest[SurfaceBytes - 1u] ^= 0x20u;
        const auto remade = Sampled(context, block.Surface(0));
        Require(Sampled(context, block.Surface(0)) == remade, form + ": an evicted surface made again after a change was not served from its new entry");
        held("after an evicted surface was made again");
        guest[SurfaceBytes - 1u] ^= 0x20u;
    }
    RuntimeSwitches::Assign(RuntimeSwitch::NoSnapshotDigest, off);
    ClearCachedTextures(context.device);
}

void digestFootprintTests(const Context& context) {
    Block block(context);
    const bool off = RuntimeSwitches::Set(RuntimeSwitch::NoSnapshotDigest);
    constexpr std::size_t Kept = 3;
    const auto held = [&](bool copies) {
        ClearCachedTextures(context.device);
        RuntimeSwitches::Assign(RuntimeSwitch::NoSnapshotDigest, copies);
        std::vector<std::shared_ptr<Texture>> textures;
        for (std::size_t surface = 0; surface < Kept; ++surface) textures.push_back(Sampled(context, block.Surface(surface)));
        for (const auto& texture : textures) Require(!texture->ViewsStorageImage(), "a digest footprint fixture is not a snapshot");
        return TextureCacheUsage();
    };
    const auto copies = held(true);
    const auto digests = held(false);
    RuntimeSwitches::Assign(RuntimeSwitch::NoSnapshotDigest, off);
    ClearCachedTextures(context.device);
    constexpr std::uint64_t CopyBytes = Kept * SurfaceBytes;
    constexpr std::uint64_t DigestBytes = Kept * (SurfaceBytes / 4096u) * sizeof(std::uint64_t);
    Require(copies.sampledEntries == Kept && copies.snapshotEntries == Kept && copies.snapshotBytes == CopyBytes && copies.digestEntries == 0 && copies.digestBytes == 0, "with APS5_NO_SNAPSHOT_DIGEST, " + std::to_string(Kept) + " untracked snapshots kept " + std::to_string(copies.snapshotBytes) + " copied bytes in " + std::to_string(copies.snapshotEntries) + " entries and " + std::to_string(copies.digestBytes) + " digest bytes");
    Require(digests.sampledEntries == Kept && digests.digestEntries == Kept && digests.digestBytes == DigestBytes && digests.snapshotEntries == 0 && digests.snapshotBytes == 0, "without APS5_NO_SNAPSHOT_DIGEST, " + std::to_string(Kept) + " untracked snapshots kept " + std::to_string(digests.digestBytes) + " digest bytes in " + std::to_string(digests.digestEntries) + " entries and " + std::to_string(digests.snapshotBytes) + " copied bytes");
    std::printf("%zu untracked %zu KiB snapshots keep %llu bytes of guest copies with APS5_NO_SNAPSHOT_DIGEST and %llu bytes of page digests without it\n", Kept, SurfaceBytes >> 10u, static_cast<unsigned long long>(copies.snapshotBytes), static_cast<unsigned long long>(digests.digestBytes));
}

void spareAgeTests(const Context& context) {
    if (!context.textureCompressionBC) {
        std::puts("BC compressed textures unavailable: spare snapshot expiry and reuse not tested");
        return;
    }
    Block block(context);
    ClearCachedTextures(context.device);
    constexpr std::uint32_t BigSide = Side * 2;
    constexpr std::size_t BigBytes = std::size_t{BigSide} * BigSide * 4u;
    const auto keys = block.Surface(Surfaces - 1);
    std::memset(reinterpret_cast<void*>(keys), 0, SurfaceBytes);
    {
        const WatchedSurface watched(context, BigBytes);
        const auto first = SampledFastCleared(context, watched.Address(), keys, BigBytes);
        Require(TextureCacheUsage().spareEntries == 1 && TextureCacheUsage().spareBytes == BigBytes, "the big fast-cleared snapshot did not park its dropped buffer in the spare pool");
        for (std::uint64_t present = 0; present <= SpareSnapshotPresents; ++present) Recorder::CountPresent();
        const auto small = Sampled(context, block.Surface(0));
        Require(TextureCacheUsage().spareEntries == 0 && TextureCacheUsage().spareBytes == 0, "a spare idle for " + std::to_string(SpareSnapshotPresents + 1u) + " presents was not released");
    }
    ClearCachedTextures(context.device);
    {
        const WatchedSurface watchedFirst(context, BigBytes);
        const WatchedSurface watchedSecond(context, BigBytes);
        const auto second = SampledFastCleared(context, watchedFirst.Address(), keys, BigBytes);
        Require(TextureCacheUsage().spareEntries == 1 && TextureCacheUsage().spareBytes == BigBytes, "the second big fast-cleared snapshot did not park its dropped buffer in the spare pool");
        for (std::uint64_t present = 0; present < SpareSnapshotPresents; ++present) Recorder::CountPresent();
        const auto third = SampledFastCleared(context, watchedSecond.Address(), keys, BigBytes);
        Require(TextureCacheUsage().spareEntries == 1 && TextureCacheUsage().spareBytes == BigBytes, "a spare taken within " + std::to_string(SpareSnapshotPresents) + " presents was released instead of reused");
    }
}

void heldTests(const Context& context) {
    Block block(context);
    auto held = Sampled(context, block.Surface(0));
    const auto bytes = TextureCacheUsage().sampledBytes;
    const auto capacity = static_cast<std::size_t>(Budget / bytes);
    Require((capacity + 1u) * bytes <= Ceiling && capacity + 2u < Surfaces, "a snapshot of the 256 KiB surface counts " + std::to_string(bytes) + " bytes, which the test's ceiling does not fit as planned");
    std::vector<std::weak_ptr<Texture>> released;
    for (std::size_t surface = 1; surface < capacity; ++surface) released.push_back(Sampled(context, block.Surface(surface)));
    Sampled(context, block.Surface(capacity));
    Require(Sampled(context, block.Surface(0)) == held, "the sampled texture cache evicted a texture its caller still holds");
    Require(released.front().expired(), "the least recently used texture nobody holds was not evicted in place of the held one");
    held.reset();
    ClearCachedTextures(context.device);
    std::vector<std::shared_ptr<Texture>> all;
    for (std::size_t surface = 0; surface <= capacity; ++surface) all.push_back(Sampled(context, block.Surface(surface)));
    Require(TextureCacheUsage().sampledEntries == capacity + 1u && TextureCacheUsage().sampledBytes > Budget, "textures their callers hold left a cache over its budget");
    for (std::size_t surface = 0; surface < all.size(); ++surface) Require(Sampled(context, block.Surface(surface)) == all[surface], "surface " + std::to_string(surface) + " was made again while its texture was held");
    all.push_back(Sampled(context, block.Surface(capacity + 1u)));
    Require(TextureCacheUsage().sampledEntries == capacity + 1u && TextureCacheUsage().sampledBytes <= Ceiling, "held textures took the sampled texture cache past a quarter over its budget");
    for (std::size_t surface = 1; surface < all.size(); ++surface) Require(Sampled(context, block.Surface(surface)) == all[surface], "past the ceiling, surface " + std::to_string(surface) + " left in place of the least recently used held texture");
    all.clear();
    Sampled(context, block.Surface(capacity + 2u));
    Require(TextureCacheUsage().sampledEntries == capacity && TextureCacheUsage().sampledBytes <= Budget, "released textures were not evicted down to the budget");
}

void releasedTests(Context context) {
    PlaceholderImages placeholders(context);
    context.placeholderImages = &placeholders;
    TextureCache textures(context);
    context.textureCache = &textures;
    ClearCachedTextures(context.device);
    auto& cache = SharedResourceCache();
    cache.Clear();
    try {
        Block block(context);
        auto pinned = ImageResources(context, block, 0, 1, true);
        Require(pinned->SampledTextures().size() == 1 && !pinned->SampledTextures().front()->ViewsStorageImage(), "the pinned descriptor set does not hold a sampled snapshot");
        const std::weak_ptr<Texture> texture = pinned->SampledTextures().front();
        const std::weak_ptr<ShaderResources> pinnedSet = pinned;
        cache.Insert({1}, pinned);
        Require(cache.Find({1}) == pinned, "the resource cache rejected a descriptor set whose texture is cached");
        pinned.reset();
        ClearCachedTextures(context.device);
        Require(!texture.expired() && texture.lock()->Released(), "the sampled texture cache dropped a texture the resource cache holds without marking it released");
        auto live = ImageResources(context, block, 1, 1, true);
        std::vector<std::shared_ptr<ShaderResources>> displaced;
        cache.Insert({2}, live, &displaced);
        Require(cache.Find({1}) == nullptr && cache.Find({2}) == live && cache.Size() == 1, "the resource cache kept an entry holding a released texture");
        Require(displaced.size() == 1 && displaced.front() == pinnedSet.lock(), "the entry holding a released texture was not handed back to the caller");
        displaced.clear();
        Require(pinnedSet.expired() && texture.expired(), "the resource cache kept a released texture alive");
        auto stale = ImageResources(context, block, 2, 1, true);
        ClearCachedTextures(context.device);
        Require(stale->SampledTextures().front()->Released(), "a held texture the sampled cache dropped is not marked released");
        cache.Insert({3}, stale, &displaced);
        Require(cache.Find({3}) == nullptr, "a descriptor set holding a released texture entered the resource cache");
        Require(cache.Size() == 0 && displaced.size() == 1 && displaced.front() == live, "the live entry whose texture was released stayed in the resource cache");
        displaced.clear();
    } catch (...) {
        cache.Clear();
        throw;
    }
    cache.Clear();
    ClearCachedTextures(context.device);
    std::puts("resource cache released texture tests passed");
}

void resourceCacheReclaimTests(Context context) {
    PlaceholderImages placeholders(context);
    context.placeholderImages = &placeholders;
    TextureCache textures(context);
    context.textureCache = &textures;
    ClearCachedTextures(context.device);
    auto& cache = SharedResourceCache();
    cache.Clear();
    try {
        Block block(context);
        auto pinned = ImageResources(context, block, 0, 1, true);
        Require(pinned->SampledTextures().size() == 1 && !pinned->SampledTextures().front()->ViewsStorageImage(), "the resource-cache reclaim fixture does not hold a sampled snapshot");
        const auto pinnedBytes = pinned->SampledTextures().front()->AllocationBytes();
        const std::weak_ptr<Texture> pinnedTexture = pinned->SampledTextures().front();
        const std::weak_ptr<ShaderResources> pinnedSet = pinned;
        cache.Insert({1}, pinned);
        Require(cache.Find({1}) == pinned, "the resource cache rejected the sampled descriptor set before reclaim");
        pinned.reset();
        auto callerHeld = Sampled(context, block.Surface(1));
        const auto reclaimed = ReleaseTextureCaches(pinnedBytes, true);
        Require(reclaimed == pinnedBytes && pinnedSet.expired() && pinnedTexture.expired(), "ReleaseTextureCaches did not reclaim a sampled texture pinned only by the resource cache");
        Require(Sampled(context, block.Surface(1)) == callerHeld, "ReleaseTextureCaches removed a direct caller-held texture while reclaiming resource-cache entries");
        callerHeld.reset();

        ClearCachedTextures(context.device);
        cache.Clear();
        auto releasedPinned = ImageResources(context, block, 0, 1, true);
        const auto releasedBytes = releasedPinned->SampledTextures().front()->AllocationBytes();
        const std::weak_ptr<Texture> releasedTexture = releasedPinned->SampledTextures().front();
        const std::weak_ptr<ShaderResources> releasedSet = releasedPinned;
        cache.Insert({2}, releasedPinned);
        releasedPinned.reset();
        ClearCachedTextures(context.device);
        auto extra = Sampled(context, block.Surface(1));
        extra.reset();
        Require(!releasedTexture.expired() && releasedTexture.lock()->Released(), "the resource cache did not keep the released texture pinned before ReleaseTextureCaches");
        const auto droppedBytes = ReleaseTextureCaches(releasedBytes, true);
        Require(droppedBytes == releasedBytes && releasedSet.expired() && releasedTexture.expired(), "ReleaseTextureCaches did not stop after dropping released resource-cache entries");
    } catch (...) {
        cache.Clear();
        ClearCachedTextures(context.device);
        throw;
    }
    cache.Clear();
    ClearCachedTextures(context.device);
    std::puts("resource cache reclaim tests passed");
}

void rescanTests(const Context& context) {
    constexpr std::uint32_t SmallSide = 128;
    constexpr std::size_t SmallBytes = std::size_t{SmallSide} * SmallSide * 4u;
    Block block(context);
    const auto small = [&](std::size_t surface) { return Sampled(context, block.Surface(0) + surface * SmallBytes, SmallSide); };
    std::vector<std::shared_ptr<Texture>> all{small(0)};
    const auto bytes = TextureCacheUsage().sampledBytes;
    const auto capacity = static_cast<std::size_t>(Budget / bytes);
    Require((capacity + 3u) * bytes <= Ceiling && (capacity + 3u) * SmallBytes <= BlockBytes, "a snapshot of the 64 KiB surface counts " + std::to_string(bytes) + " bytes, which the test's ceiling does not fit as planned");
    for (std::size_t surface = 1; surface <= capacity; ++surface) all.push_back(small(surface));
    const std::weak_ptr<Texture> newest = all.back();
    all.pop_back();
    all.push_back(small(capacity + 1u));
    AgeSampledRescanForTest(std::chrono::milliseconds(1100));
    all.push_back(small(capacity + 2u));
    Require(newest.expired(), "a released texture behind held ones was still cached a second later");
    Require(TextureCacheUsage().sampledEntries == capacity + 2u, "the rescan left " + std::to_string(TextureCacheUsage().sampledEntries) + " entries, not the " + std::to_string(capacity + 2u) + " textures still held");
}

void viewEvictionTests(const Context& context) {
    if (context.hostImportAlignment == 0) return;
    Block snapshots(context);
    Block imported(context);
    if (HostImportFor(context, imported.Surface(0), BlockBytes) == nullptr) return;
    const std::weak_ptr<Texture> view = Sampled(context, imported.Surface(0));
    Require(!view.expired() && TextureCacheUsage().sampledBytes == 0, "the view of a cached storage image did not enter the sampled texture cache at 0 bytes");
    Sampled(context, snapshots.Surface(0));
    const auto snapshotBytes = TextureCacheUsage().sampledBytes;
    Require(snapshotBytes != 0, "the snapshot fixture unexpectedly became a view of a cached storage image");
    const auto capacity = static_cast<std::size_t>(Budget / snapshotBytes);
    for (std::size_t surface = 1; surface <= capacity; ++surface) Sampled(context, snapshots.Surface(surface));
    Require(!view.expired(), "the sampled texture cache evicted a view of a cached storage image, which frees no memory");
    const auto held = view.lock();
    ClearCachedTextures(context.device);
    Require(held != nullptr && !held->Released(), "a view that accounted for no cache bytes was marked released when its entry left the sampled cache, which frees nothing and rebuilds every descriptor set that holds it");
}

void frameTests(const Context& context) {
    Block block(context);
    ClearCachedTextures(context.device);
    Recorder::CountPresent();
    const auto bytes = Sampled(context, block.Surface(0))->AllocationBytes();
    const auto capacity = static_cast<std::size_t>(Budget / bytes);
    const auto frame = capacity + 2u;
    Require(capacity >= 2u && 2u * frame <= Surfaces && TextureCacheUsage().sampledEntries == 1u, "a snapshot of the 256 KiB surface holds " + std::to_string(bytes) + " bytes, which the test's 1 MiB budget does not fit as planned");
    std::vector<std::weak_ptr<Texture>> made(frame);
    for (std::size_t surface = 0; surface < frame; ++surface) made[surface] = Sampled(context, block.Surface(surface));
    Require(TextureCacheUsage().sampledEntries == capacity, "a frame of " + std::to_string(frame) + " textures left " + std::to_string(TextureCacheUsage().sampledEntries) + " cached, not the " + std::to_string(capacity) + " the budget holds");
    for (std::size_t surface = capacity; surface < frame; ++surface) Require(!made[surface].expired(), "surface " + std::to_string(surface) + ", refused by a cache full of this frame's textures, was not kept for the rest of the frame");
    Recorder::CountPresent();
    std::size_t hits = 0;
    for (std::size_t surface = 0; surface < frame; ++surface) {
        const auto again = Sampled(context, block.Surface(surface));
        hits += again == made[surface].lock();
    }
    Require(hits == frame, "the next frame over the same " + std::to_string(frame) + " textures found " + std::to_string(hits) + " of them, not the " + std::to_string(capacity) + " the cache kept and the " + std::to_string(frame - capacity) + " it refused in the frame before");
    auto refused = Sampled(context, block.Surface(frame - 1u));
    Require(Sampled(context, block.Surface(frame - 1u)) == refused, "a texture refused by a cache full of this frame's textures was rebuilt on its second use in the frame");
    Require(TextureCacheUsage().sampledEntries == capacity && TextureCacheUsage().sampledBytes <= Budget, "the texture used a second time left the cache over its budget");
    refused.reset();
    Recorder::CountPresent();
    std::vector<std::weak_ptr<Texture>> moved(frame);
    for (std::size_t surface = 0; surface < frame; ++surface) moved[surface] = Sampled(context, block.Surface(frame + surface));
    std::uint64_t movedKept = 0;
    for (const auto& texture : moved) {
        if (const auto held = texture.lock()) movedKept += held->AllocationBytes();
    }
    Require(!moved[0].expired(), "surface " + std::to_string(frame) + ", the first used in the frame after the cached textures were, was not kept for the rest of the frame");
    Require(movedKept <= Budget, "a frame of " + std::to_string(frame) + " textures the full cache refused kept " + std::to_string(movedKept >> 10u) + " KiB of them, past the " + std::to_string(Budget >> 10u) + " KiB budget");
    Require(TextureCacheUsage().sampledEntries == capacity, "a frame over other textures left " + std::to_string(TextureCacheUsage().sampledEntries) + " of the previous frame's textures cached");
    Recorder::CountPresent();
    for (std::size_t surface = 0; surface < frame; ++surface) moved[surface] = Sampled(context, block.Surface(frame + surface));
    for (std::size_t surface = 0; surface < capacity; ++surface) Require(!moved[surface].expired(), "surface " + std::to_string(frame + surface) + " of a second frame over other textures did not replace the textures last used two frames before");
    Require(TextureCacheUsage().sampledEntries == capacity, "a second frame over other textures left " + std::to_string(TextureCacheUsage().sampledEntries) + " entries cached");
}

void memoUseOrderTests(const Context& context) {
    std::vector<std::unique_ptr<WatchedSurface>> surfaces;
    surfaces.push_back(std::make_unique<WatchedSurface>(context));
    ClearCachedTextures(context.device);
    Recorder::CountPresent();
    const auto bytes = Sampled(context, surfaces[0]->Address())->AllocationBytes();
    const auto capacity = static_cast<std::size_t>(Budget / bytes);
    Require(capacity >= 2u, "a snapshot of the 256 KiB surface holds " + std::to_string(bytes) + " bytes, which the test's 1 MiB budget does not fit as planned");
    for (std::size_t surface = 1; surface <= capacity; ++surface) surfaces.push_back(std::make_unique<WatchedSurface>(context));
    ClearCachedTextures(context.device);
    Recorder::CountPresent();
    std::vector<std::weak_ptr<Texture>> made(capacity);
    for (std::size_t surface = 0; surface < capacity; ++surface) made[surface] = Sampled(context, surfaces[surface]->Address());
    Require(TextureCacheUsage().sampledEntries == capacity, "a frame of " + std::to_string(capacity) + " write-watched textures did not fill the cache");
    Recorder::CountPresent();
    for (std::size_t use = 0; use < 3u; ++use) Require(Sampled(context, surfaces[0]->Address()) == made[0].lock(), "a write-watched texture unchanged since the last frame was not found cached");
    Recorder::CountPresent();
    const std::weak_ptr<Texture> incoming = Sampled(context, surfaces[capacity]->Address());
    Require(!made[0].expired(), "a texture used in the last frame through the sampled lookup memo was evicted before the textures not used since the frame before");
    Require(made[1].expired(), "the least recently used texture was kept while a texture the last frame used was evicted");
    Require(!incoming.expired() && TextureCacheUsage().sampledBytes <= Budget, "the texture first used two frames after the cached ones were was not admitted in place of the least recently used one");
}

void scanTests(const Context& context) {
    Block block(context);
    ClearCachedTextures(context.device);
    Recorder::CountPresent();
    const auto bytes = Sampled(context, block.Surface(0))->AllocationBytes();
    const auto capacity = static_cast<std::size_t>(Budget / bytes);
    const auto working = 2u * capacity;
    Require(capacity >= 2u && working <= Surfaces && TextureCacheUsage().sampledEntries == 1u, "a snapshot of the 256 KiB surface holds " + std::to_string(bytes) + " bytes, which the test's 1 MiB budget does not fit as planned");
    constexpr std::size_t Presents = 6;
    constexpr std::size_t Uses = 2;
    std::vector<std::weak_ptr<Texture>> last(working);
    std::size_t hits = 0;
    std::size_t lookups = 0;
    for (std::size_t present = 0; present < Presents; ++present) {
        Recorder::CountPresent();
        for (std::size_t surface = 0; surface < working; ++surface) {
            for (std::size_t use = 0; use < Uses; ++use) {
                const auto texture = Sampled(context, block.Surface(surface));
                if (present != 0u) {
                    hits += texture == last[surface].lock();
                    ++lookups;
                }
                last[surface] = texture;
            }
        }
    }
    Require(TextureCacheUsage().sampledBytes <= Budget, "the sampled texture cache holds more than its budget after a scan");
    const auto wanted = (Presents - 1u) * Uses * capacity / 2u;
    Require(hits >= wanted, "a cyclic scan using each of " + std::to_string(working) + " textures twice in a row, twice the " + std::to_string(capacity) + " the budget holds, found " + std::to_string(hits) + " of " + std::to_string(lookups) + " lookups cached, fewer than " + std::to_string(wanted));
}

void shrinkTests(const Context& context) {
    Block block(context);
    ClearCachedTextures(context.device);
    Recorder::CountPresent();
    OverrideCacheBudgetForTest(2u * Budget);
    const auto bytes = Sampled(context, block.Surface(0))->AllocationBytes();
    const auto capacity = static_cast<std::size_t>((2u * Budget) / bytes);
    Require(capacity >= 4u && capacity + 1u <= Surfaces, "a snapshot of the 256 KiB surface holds " + std::to_string(bytes) + " bytes, which the test's 2 MiB budget does not fit as planned");
    for (std::size_t surface = 1; surface < capacity; ++surface) Sampled(context, block.Surface(surface));
    Require(TextureCacheUsage().sampledEntries == capacity, "the 2 MiB budget did not keep " + std::to_string(capacity) + " snapshots");
    Recorder::CountPresent();
    OverrideCacheBudgetForTest(Budget);
    for (std::size_t surface = 0; surface < capacity; ++surface) Sampled(context, block.Surface(surface));
    Sampled(context, block.Surface(capacity));
    Require(TextureCacheUsage().sampledBytes <= Ceiling, "after the budget fell to 1 MiB, one insert left " + std::to_string(TextureCacheUsage().sampledBytes) + " bytes cached with every entry in use this frame, past a quarter over the budget");
    OverrideCacheBudgetForTest(0);
}

void secondUseTests(const Context& context) {
    Block block(context);
    ClearCachedTextures(context.device);
    Recorder::CountPresent();
    auto warm = Sampled(context, block.Surface(0));
    const auto bytes = warm->AllocationBytes();
    const std::weak_ptr<Texture> oldest = warm;
    warm.reset();
    const auto capacity = static_cast<std::size_t>(Budget / bytes);
    Require(capacity >= 2u && capacity < Surfaces && TextureCacheUsage().sampledEntries == 1u, "a snapshot of the 256 KiB surface holds " + std::to_string(bytes) + " bytes, which the test's 1 MiB budget does not fit as planned");
    for (std::size_t surface = 1; surface < capacity; ++surface) Sampled(context, block.Surface(surface));
    const auto address = block.Surface(capacity);
    const std::array ranges{std::pair{address, address + SurfaceBytes}};
    const auto subscription = AgcDriver::GuestMemory::SubscribeWrites(ranges);
    const auto before = AgcDriver::GuestMemory::SubscriptionGeneration(*subscription);
    auto refused = Sampled(context, address);
    Require(!refused->Released(), "a texture refused by the full cache was marked released while kept for its present");
    Require(Sampled(context, address) == refused, "a refused texture looked up again in the same present was rebuilt");
    const auto notices = AgcDriver::GuestMemory::SubscriptionGeneration(*subscription) - before;
    Require(notices == 0, "two refused texture lookups sent " + std::to_string(notices) + " release notices to the surface subscriber");
    Recorder::CountPresent();
    auto first = Sampled(context, address);
    Require(first == refused, "a refused texture used again in the next frame was rebuilt");
    Require(TextureCacheUsage().sampledEntries == capacity && TextureCacheUsage().sampledBytes <= Budget, "a refused texture took the cache over its budget before its second use");
    const auto second = Sampled(context, address);
    Require(second == first, "a texture used a second time in a frame whose least recently used entry is from the last frame was rebuilt");
    Require(Sampled(context, address) == second, "a texture used a second time in a frame whose least recently used entry is from the last frame was not cached");
    Require(oldest.expired(), "a refused texture promoted on its second use did not evict the oldest main-cache entry");
    Require(TextureCacheUsage().sampledEntries == capacity && TextureCacheUsage().sampledBytes <= Budget, "the texture admitted on its second use left the cache over its budget");
    const auto admitted = AgcDriver::GuestMemory::SubscriptionGeneration(*subscription);
    ClearCachedTextures(context.device);
    Require(second->Released() && AgcDriver::GuestMemory::SubscriptionGeneration(*subscription) > admitted, "evicting the admitted texture did not notify its surface subscriber");
}

void refusedReuseTests(const Context& context) {
    Block block(context);
    ClearCachedTextures(context.device);
    Recorder::CountPresent();
    const auto bytes = Sampled(context, block.Surface(0))->AllocationBytes();
    const auto capacity = static_cast<std::size_t>(Budget / bytes);
    Require(capacity >= 2u && capacity + 1u < Surfaces && TextureCacheUsage().sampledEntries == 1u, "a snapshot of the 256 KiB surface holds " + std::to_string(bytes) + " bytes, which the test's 1 MiB budget does not fit as planned");
    for (std::size_t surface = 1; surface < capacity; ++surface) Sampled(context, block.Surface(surface));
    Recorder::CountPresent();
    for (std::size_t surface = 0; surface < capacity; ++surface) Sampled(context, block.Surface(surface));
    const auto address = block.Surface(capacity);
    const auto refused = Sampled(context, address);
    Require(TextureCacheUsage().sampledEntries == capacity && TextureCacheUsage().sampledBytes <= Budget, "a texture refused by a cache full of this frame's textures took the cache over its budget");
    for (std::size_t use = 1; use <= 4u; ++use) Require(Sampled(context, address) == refused, "use " + std::to_string(use) + " in the same frame rebuilt a texture the full cache refused");
    Require(TextureCacheUsage().sampledEntries == capacity && TextureCacheUsage().sampledBytes <= Budget, "reusing a refused texture took the cache over its budget");
    std::memset(reinterpret_cast<void*>(address), 0x3c, SurfaceBytes);
    const auto changed = Sampled(context, address);
    Require(changed != refused, "a refused texture was reused after its guest memory changed in the same frame");
    Require(Sampled(context, address) == changed, "the texture rebuilt after a guest write was not reused for the rest of the frame");
    Recorder::CountPresent();
    for (std::size_t surface = 0; surface < capacity; ++surface) Sampled(context, block.Surface(surface));
    Require(Sampled(context, address) == changed, "a refused texture the next frame used again was rebuilt");
    Require(TextureCacheUsage().sampledEntries == capacity && TextureCacheUsage().sampledBytes <= Budget, "a refused texture reused in the next frame took the cache over its budget");
    if (!RuntimeSwitches::Set(RuntimeSwitch::NoSnapshotDigest)) Require(TextureCacheUsage().digestEntries == capacity && TextureCacheUsage().snapshotBytes == 0, "a refused snapshot admitted on its second use kept its host copy instead of page digests");
    Recorder::CountPresent();
    Sampled(context, block.Surface(0));
    Require(!changed->Released(), "a refused texture used in the frame that just ended was released at its present");
    Recorder::CountPresent();
    Sampled(context, block.Surface(0));
    Require(changed->Released(), "a refused texture no frame used since was not marked released when the next frame ended");
    ClearCachedTextures(context.device);
}

void refusedBudgetTests(const Context& context) {
    Block block(context);
    ClearCachedTextures(context.device);
    Recorder::CountPresent();
    const auto bytes = Sampled(context, block.Surface(0))->AllocationBytes();
    const auto capacity = static_cast<std::size_t>(Budget / bytes);
    Require(capacity >= 2u && (Surfaces - capacity) * bytes > Budget, "a snapshot of the 256 KiB surface holds " + std::to_string(bytes) + " bytes, which the test's 1 MiB budget does not fit as planned");
    for (std::size_t surface = 1; surface < capacity; ++surface) Sampled(context, block.Surface(surface));
    Recorder::CountPresent();
    for (std::size_t surface = 0; surface < capacity; ++surface) Sampled(context, block.Surface(surface));
    std::vector<std::weak_ptr<Texture>> refused;
    for (std::size_t surface = capacity; surface < Surfaces; ++surface) refused.push_back(Sampled(context, block.Surface(surface)));
    std::uint64_t kept = 0;
    std::size_t live = 0;
    for (const auto& texture : refused) {
        if (const auto held = texture.lock()) {
            kept += held->AllocationBytes();
            ++live;
        }
    }
    Require(kept <= Budget, "a frame that refused " + std::to_string(refused.size()) + " textures kept " + std::to_string(live) + " of them alive, " + std::to_string(kept >> 10u) + " KiB, past the " + std::to_string(Budget >> 10u) + " KiB budget");
    Require(live != 0u && live < refused.size(), "a frame that refused " + std::to_string(refused.size()) + " textures over the budget kept " + std::to_string(live) + " of them, expected some but not all");
    Require(TextureCacheUsage().sampledEntries == capacity && TextureCacheUsage().sampledBytes <= Budget, "refusing a frame of textures past the kept budget took the cache over its budget");
    const auto released = ReleaseTextureCaches(~std::uint64_t{0});
    Require(released != 0 && TextureCacheUsage().sampledEntries == 0 && TextureCacheUsage().sampledBytes == 0, "a full ReleaseTextureCaches left sampled textures cached");
    for (const auto& texture : refused) Require(texture.expired(), "a full ReleaseTextureCaches did not release a texture the cache refused to admit");
    ClearCachedTextures(context.device);
}

bool staleFrameTests(const Context& context) {
    constexpr auto RecentUse = std::chrono::milliseconds(200);
    constexpr unsigned Attempts = 10;
    Block block(context);
    for (unsigned attempt = 1; attempt <= Attempts; ++attempt) {
        ClearCachedTextures(context.device);
        Recorder::CountPresent();
        const auto bytes = Sampled(context, block.Surface(0))->AllocationBytes();
        const auto capacity = static_cast<std::size_t>(Budget / bytes);
        Require(capacity >= 2u && capacity + 2u <= Surfaces && TextureCacheUsage().sampledEntries == 1u, "a snapshot of the 256 KiB surface holds " + std::to_string(bytes) + " bytes, which the test's 1 MiB budget does not fit as planned");
        std::vector<std::weak_ptr<Texture>> made(capacity);
        const auto filling = std::chrono::steady_clock::now();
        for (std::size_t surface = 0; surface < capacity; ++surface) made[surface] = Sampled(context, block.Surface(surface));
        Require(TextureCacheUsage().sampledEntries == capacity, "a frame of " + std::to_string(capacity) + " textures did not fill the cache");
        const std::weak_ptr<Texture> early = Sampled(context, block.Surface(capacity));
        const auto filled = std::chrono::steady_clock::now() - filling;
        if (filled >= RecentUse) {
            std::printf("attempt %u: filling the cache took %lld ms, so its least recently used entry may already be stale\n", attempt, static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(filled).count()));
            continue;
        }
        Require(!early.expired() && !made[0].expired(), "a texture first used in a frame whose least recently used entry was used just before was not kept for its frame, or took the cache over its budget");
        Require(TextureCacheUsage().sampledEntries == capacity, "a refused texture took the sampled cache over its budget");
        std::this_thread::sleep_for(RecentUse * 2);
        Require(Sampled(context, block.Surface(capacity - 1u)) == made[capacity - 1u].lock(), "the last texture of the frame was not found cached 400 ms later");
        const std::weak_ptr<Texture> late = Sampled(context, block.Surface(capacity + 1u));
        Require(!late.expired(), "a texture first used in the same frame 400 ms later, when the least recently used entry had not been used for longer than APS5_TEXTURE_RECENT_USE_MS (200), was not cached");
        Require(made[0].expired(), "the entry unused for 400 ms was kept in place of the texture the frame used later");
        Require(!made[capacity - 1u].expired(), "the entry used again just before the new texture was evicted in its place");
        Require(TextureCacheUsage().sampledEntries == capacity && TextureCacheUsage().sampledBytes <= Budget, "the texture cached in place of the unused entry left the cache over its budget");
        return true;
    }
    std::printf("skipped, the cache was not filled within %lld ms in %u attempts\n", static_cast<long long>(RecentUse.count()), Attempts);
    return false;
}

void earlyMissTests(const Context& context) {
    Block block(context);
    ClearCachedTextures(context.device);
    Recorder::CountPresent();
    const auto bytes = Sampled(context, block.Surface(0))->AllocationBytes();
    const auto capacity = static_cast<std::size_t>(Budget / bytes);
    Require(capacity >= 2u && capacity < Surfaces && TextureCacheUsage().sampledEntries == 1u, "a snapshot of the 256 KiB surface holds " + std::to_string(bytes) + " bytes, which the test's 1 MiB budget does not fit as planned");
    std::vector<std::weak_ptr<Texture>> cached(capacity);
    for (std::size_t surface = 0; surface < capacity; ++surface) cached[surface] = Sampled(context, block.Surface(surface));
    Recorder::CountPresent();
    for (std::size_t surface = 0; surface < capacity; ++surface) {
        const auto again = Sampled(context, block.Surface(surface));
        Require(again == cached[surface].lock(), "surface " + std::to_string(surface) + " missed in a frame over the textures the cache holds");
    }
    Recorder::CountPresent();
    Sampled(context, block.Surface(capacity));
    std::size_t hits = 0;
    for (std::size_t surface = 0; surface < capacity; ++surface) {
        const auto again = Sampled(context, block.Surface(surface));
        hits += again == cached[surface].lock();
    }
    Require(hits == capacity, "a frame that first uses a new texture before its " + std::to_string(capacity) + " cached ones found " + std::to_string(hits) + " of them cached");
}

constexpr std::uint64_t KeyHashBasis = 14695981039346656037ull;
constexpr std::uint64_t KeyHashPrime = 1099511628211ull;

std::array<std::array<std::uint32_t, 8>, 2> CollidingDescriptors(VkDevice device, std::uint64_t address) {
    const auto words = Descriptor(address);
    auto prefix = KeyHashBasis ^ reinterpret_cast<std::uintptr_t>(device);
    for (std::size_t word = 0; word < 6; ++word) prefix = (prefix ^ words[word]) * KeyHashPrime;
    std::unordered_map<std::uint32_t, std::uint32_t> word6ByHighHalf;
    for (std::uint32_t candidate = 0; candidate < 0x200u; ++candidate) {
        const auto word6 = ((candidate >> 1u) << 24u) | (candidate & 1u);
        const auto hash = (prefix ^ word6) * KeyHashPrime;
        const auto [match, added] = word6ByHighHalf.emplace(static_cast<std::uint32_t>(hash >> 32u), word6);
        if (added) continue;
        auto first = words;
        auto second = words;
        first[6] = match->second;
        second[6] = word6;
        second[7] = static_cast<std::uint32_t>(hash ^ ((prefix ^ match->second) * KeyHashPrime));
        return {first, second};
    }
    throw std::runtime_error("no two descriptors of the surface that differ only in word 6's statistics counter and the unused meta address collide in TextureKeyHash");
}

void collidingKeyTests(const Context& context) {
    Block block(context);
    ClearCachedTextures(context.device);
    Recorder::CountPresent();
    const auto bytes = Sampled(context, block.Surface(0))->AllocationBytes();
    const auto capacity = static_cast<std::size_t>(Budget / bytes);
    Require(capacity >= 2u && capacity < Surfaces && TextureCacheUsage().sampledEntries == 1u, "a snapshot of the 256 KiB surface holds " + std::to_string(bytes) + " bytes, which the test's 1 MiB budget does not fit as planned");
    std::vector<std::weak_ptr<Texture>> cached(capacity);
    for (std::size_t surface = 0; surface < capacity; ++surface) cached[surface] = Sampled(context, block.Surface(surface));
    Recorder::CountPresent();
    const auto [first, second] = CollidingDescriptors(context.device, block.Surface(capacity));
    CachedSampledTexture(context, first);
    CachedSampledTexture(context, second);
    std::size_t kept = 0;
    for (const auto& texture : cached) kept += !texture.expired();
    Require(kept == capacity && TextureCacheUsage().sampledEntries == capacity, "the first use of a descriptor whose cache key hash equals that of another descriptor first used in the frame left " + std::to_string(kept) + " of the " + std::to_string(capacity) + " textures the last frame used cached");
}

void allocationIdentityTests(const Context& context) {
    Block block(context);
    ClearCachedTextures(context.device);
    Recorder::CountPresent();
    const auto address = block.Surface(0);
    const auto first = Sampled(context, address);
    Require(Sampled(context, address) == first, "a second lookup of a surface whose allocation is unchanged made another texture");
    GuestAllocations::Mutation().Protect(reinterpret_cast<const void*>(address), BlockBytes, true, false, true, [] {});
    const auto reprotected = Sampled(context, address);
    Require(reprotected != first, "a lookup after the surface's allocation changed its protection reused the texture made under the old allocation identity");
    Require(Sampled(context, address) == reprotected, "a second lookup after the protection change made another texture");
    GuestAllocations::Mutation().Protect(reinterpret_cast<const void*>(address), BlockBytes, true, true, true, [] {});
    Require(Sampled(context, address) != reprotected, "a lookup after the protection was restored reused the texture made under the read-only allocation identity");
}

constexpr std::uint64_t ReportedBudget = 64ull << 30u;
constexpr std::uint64_t ReportedUsage = 12ull << 30u;

void VKAPI_PTR ReportBudget(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties2* properties) {
    auto* reported = static_cast<VkPhysicalDeviceMemoryBudgetPropertiesEXT*>(properties->pNext);
    for (std::uint32_t heap = 0; heap < VK_MAX_MEMORY_HEAPS; ++heap) {
        reported->heapBudget[heap] = ReportedBudget;
        reported->heapUsage[heap] = ReportedUsage;
    }
}

void VKAPI_PTR ReportFull(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties2* properties) {
    auto* reported = static_cast<VkPhysicalDeviceMemoryBudgetPropertiesEXT*>(properties->pNext);
    for (std::uint32_t heap = 0; heap < VK_MAX_MEMORY_HEAPS; ++heap) {
        reported->heapBudget[heap] = ReportedBudget;
        reported->heapUsage[heap] = ReportedBudget;
    }
}

void refusedPressureTests(Context context) {
    const auto unpressed = context;
    context.memoryProperties2 = &ReportFull;
    Block block(context);
    ClearCachedTextures(context.device);
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    Recorder::CountPresent();
    const auto bytes = Sampled(context, block.Surface(0))->AllocationBytes();
    const auto capacity = static_cast<std::size_t>(Budget / bytes);
    Require(capacity >= 2u && capacity < Surfaces, "a snapshot of the 256 KiB surface holds " + std::to_string(bytes) + " bytes, which the test's 1 MiB budget does not fit as planned");
    for (std::size_t surface = 1; surface < capacity; ++surface) Sampled(context, block.Surface(surface));
    Recorder::CountPresent();
    for (std::size_t surface = 0; surface < capacity; ++surface) Sampled(context, block.Surface(surface));
    std::vector<std::weak_ptr<Texture>> refused;
    for (std::size_t surface = capacity; surface < Surfaces; ++surface) refused.push_back(Sampled(context, block.Surface(surface)));
    std::size_t live = 0;
    for (const auto& texture : refused) live += !texture.expired();
    Require(live == 0u, "a device that reports its memory budget used up kept " + std::to_string(live) + " of " + std::to_string(refused.size()) + " refused textures alive past their use");
    ClearCachedTextures(context.device);
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    SampledTextureCacheBudget(unpressed);
}

struct TransientProbe {
    VkDevice device = VK_NULL_HANDLE;
    std::uint32_t heap = 0;
    std::uint64_t heapBudget = 8ull << 30u;
    std::uint64_t other = 0;
    std::uint64_t extra = 0;
    bool includeSampled = true;
} transientProbe;

void VKAPI_PTR ReportTransientProbe(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties2* properties) {
    auto* reported = static_cast<VkPhysicalDeviceMemoryBudgetPropertiesEXT*>(properties->pNext);
    const auto sampled = transientProbe.includeSampled && transientProbe.device != VK_NULL_HANDLE ? SampledTextureMemory(transientProbe.device)[transientProbe.heap] : 0u;
    const auto usage = transientProbe.other + transientProbe.extra + sampled;
    for (std::uint32_t heap = 0; heap < VK_MAX_MEMORY_HEAPS; ++heap) {
        reported->heapBudget[heap] = transientProbe.heapBudget;
        reported->heapUsage[heap] = usage;
    }
}

std::uint64_t usageBesideSampled = 0;

struct TransientTestCleanup {
    ~TransientTestCleanup() {
        transientProbe = {};
        usageBesideSampled = 0;
        OverrideSampledBudgetFloorForTest(0);
        if (device != VK_NULL_HANDLE) ClearCachedTextures(device);
    }
    VkDevice device = VK_NULL_HANDLE;
};

void refusedExpiryTests(const Context& context) {
    TransientTestCleanup cleanup{context.device};
    Block block(context);
    ClearCachedTextures(context.device);
    Recorder::CountPresent();
    const auto bytes = Sampled(context, block.Surface(0))->AllocationBytes();
    const auto capacity = static_cast<std::size_t>(Budget / bytes);
    Require(capacity >= 2u && capacity < Surfaces, "a snapshot of the 256 KiB surface holds " + std::to_string(bytes) + " bytes, which the test's 1 MiB budget does not fit as planned");
    ClearCachedTextures(context.device);
    Recorder::CountPresent();
    for (std::size_t surface = 0; surface < capacity; ++surface) Sampled(context, block.Surface(surface));
    Recorder::CountPresent();
    for (std::size_t surface = 0; surface < capacity; ++surface) Sampled(context, block.Surface(surface));
    std::weak_ptr<Texture> kept = Sampled(context, block.Surface(capacity));
    Require(!kept.expired() && !kept.lock()->Released(), "a texture refused by the full cache was not kept for its present");
    Recorder::CountPresent();
    Require(!kept.expired(), "a kept texture was released before its next present ended");
    Recorder::CountPresent();
    Require(kept.expired(), "a kept texture survived past its next present when presentation advanced without a sampled lookup");
    const auto expiryScans = SampledTransientExpiryScansForTest();
    TextureCacheUsage();
    TextureCacheUsage();
    Require(SampledTransientExpiryScansForTest() == expiryScans, "a repeated cache use in the same present walked all kept textures again");
    for (std::size_t surface = 0; surface < capacity; ++surface) Sampled(context, block.Surface(surface));
    Recorder::CountPresent();
    std::weak_ptr<Texture> gap = Sampled(context, block.Surface(capacity + 1u));
    Require(!gap.expired() && !gap.lock()->Released(), "a texture refused after a present gap was not kept for its present");
    Recorder::CountPresent();
    Recorder::CountPresent();
    const auto again = Sampled(context, block.Surface(capacity + 1u));
    Require(again != nullptr && gap.expired(), "a texture kept across an empty present was not dropped at its next present");
    ClearCachedTextures(context.device);
}

void transientRoomTests(Context context) {
    TransientTestCleanup cleanup{context.device};
    const auto heap = LargestDeviceLocalHeap(context.memory);
    Require(heap.has_value(), "the transient room fixture needs a device-local heap");
    Block block(context);
    ClearCachedTextures(context.device);
    Recorder::CountPresent();
    const auto bytes = Sampled(context, block.Surface(0))->AllocationBytes();
    const auto capacity = static_cast<std::size_t>(Budget / bytes);
    Require(capacity >= 2u && capacity + 2u <= Surfaces, "a snapshot of the 256 KiB surface holds " + std::to_string(bytes) + " bytes, which the test's 1 MiB budget does not fit as planned");
    const std::uint64_t heapBudget = 8ull << 30u;
    const std::uint64_t limit = heapBudget - heapBudget / 16u;
    transientProbe = {};
    transientProbe.device = context.device;
    transientProbe.heap = *heap;
    transientProbe.heapBudget = heapBudget;
    transientProbe.includeSampled = true;
    context.memoryProperties2 = ReportTransientProbe;
    const auto fillFrame = [&] {
        ClearCachedTextures(context.device);
        Recorder::CountPresent();
        for (std::size_t surface = 0; surface < capacity; ++surface) Sampled(context, block.Surface(surface));
        Recorder::CountPresent();
        for (std::size_t surface = 0; surface < capacity; ++surface) Sampled(context, block.Surface(surface));
        Require(TextureCacheUsage().sampledEntries == capacity && TextureCacheUsage().sampledBytes <= Budget, "the transient room fixture did not fill its main cache");
    };
    std::weak_ptr<Texture> keptWeak;
    {
        const std::uint64_t desiredRoom = bytes + bytes / 2u;
        transientProbe.extra = 0;
        transientProbe.other = limit > capacity * bytes + desiredRoom ? limit - capacity * bytes - desiredRoom : 0u;
        fillFrame();
        {
            auto first = Sampled(context, block.Surface(capacity));
            Require(!first->Released(), "a refused texture within the reported heap room was not kept");
            keptWeak = first;
        }
        auto reused = Sampled(context, block.Surface(capacity));
        Require(reused == keptWeak.lock(), "a kept texture within the reported heap room was rebuilt on reuse");
        Require(!reused->Released(), "a kept texture within the reported heap room was released on reuse");
        reused.reset();
        Require(!keptWeak.expired(), "a kept texture was dropped while it fitted the reported heap room");
        const auto roomBefore = SampledTransientRoomForTest(context);
        Require(roomBefore != 0 && roomBefore <= desiredRoom + bytes, "the reported heap room left an unexpected transient room of " + std::to_string(roomBefore) + " bytes");
        transientProbe.extra = heapBudget;
        std::this_thread::sleep_for(std::chrono::milliseconds(1100));
        auto overLimit = Sampled(context, block.Surface(capacity));
        Require(overLimit->Released(), "a kept texture reused after the heap went over the limit was not released");
        Require(SampledTransientRoomForTest(context) == 0, "a heap over the limit still left transient room");
        overLimit.reset();
        Require(keptWeak.expired(), "a kept texture was still held after reuse past the heap limit");
    }
    {
        transientProbe.extra = 0;
        transientProbe.other = limit > capacity * bytes + bytes / 2u ? limit - capacity * bytes - bytes / 2u : 0u;
        fillFrame();
        auto overRoom = Sampled(context, block.Surface(capacity));
        Require(overRoom->Released(), "a refused texture allocated past the reported heap limit was kept");
        Require(SampledTransientRoomForTest(context) == 0, "a heap allocation past the limit still left transient room");
        overRoom.reset();
    }
    transientProbe.includeSampled = false;
    transientProbe.other = limit > (1ull << 20u) ? limit - (1ull << 20u) : 0u;
    ClearCachedTextures(context.device);
    const auto roomAtEmpty = SampledTransientRoomForTest(context);
    Require(roomAtEmpty == (1ull << 20u), "the fixed reported heap did not leave 1 MiB of transient room after a clear, left " + std::to_string(roomAtEmpty));
    {
        auto grown = Sampled(context, block.Surface(0));
        const auto grownBytes = grown->AllocationBytes();
        const auto roomAfterMain = SampledTransientRoomForTest(context);
        Require(roomAfterMain < roomAtEmpty && roomAfterMain + grownBytes <= roomAtEmpty, "growing the main cache by " + std::to_string(grownBytes) + " bytes did not reduce the transient room by as much (" + std::to_string(roomAtEmpty) + " to " + std::to_string(roomAfterMain) + ")");
    }
    ClearCachedTextures(context.device);
    const auto storageRoomStart = SampledTransientRoomForTest(context);
    const auto storageBefore = TextureCacheUsage().storageBytes;
    {
        auto storage = CachedStorageSurface(context, Resource(block.Surface(0)));
        const auto storageBytes = TextureCacheUsage().storageBytes - storageBefore;
        const auto roomAfterStorage = SampledTransientRoomForTest(context);
        Require(storageBytes != 0 && roomAfterStorage < storageRoomStart && roomAfterStorage + storageBytes <= storageRoomStart, "growing the storage cache by " + std::to_string(storageBytes) + " bytes did not reduce the transient room by as much (" + std::to_string(storageRoomStart) + " to " + std::to_string(roomAfterStorage) + ")");
    }
    ClearCachedTextures(context.device);
    const auto liveStorageStart = SampledTransientRoomForTest(context);
    {
        auto uncached = StorageTexture::Create(context, *context.detiler, Resource(block.Surface(0)), 0);
        Require(uncached != nullptr, "the live storage image fixture did not create a storage image");
        const auto roomWithLive = SampledTransientRoomForTest(context);
        Require(roomWithLive < liveStorageStart, "a live storage image outside the cache did not reduce the transient room (" + std::to_string(liveStorageStart) + " to " + std::to_string(roomWithLive) + ")");
        uncached.reset();
    }
    ClearCachedTextures(context.device);
}

void transientAutomaticTests(Context context) {
    TransientTestCleanup cleanup{context.device};
    const auto heap = LargestDeviceLocalHeap(context.memory);
    Require(heap.has_value(), "the automatic transient budget fixture needs a device-local heap");
    auto staticContext = context;
    staticContext.memoryProperties2 = nullptr;
    const auto staticHeap = LargestDeviceLocalHeap(staticContext.BudgetMemory());
    Require(staticHeap.has_value(), "the automatic transient budget fixture needs a device-local heap without the memory budget extension");
    staticContext.memory.memoryHeaps[*staticHeap].size = 8ull << 30u;
    ClearCachedTextures(context.device);
    const auto staticBudget = SampledTextureCacheBudget(staticContext);
    const auto staticRoom = SampledTransientRoomForTest(staticContext);
    Require(staticBudget == (2ull << 30u), "the static sampled budget on an 8 GiB heap is " + std::to_string(staticBudget) + " bytes, not 2 GiB");
    Require(staticRoom == (256ull << 20u) && staticRoom < staticBudget, "the transient room without VK_EXT_memory_budget is " + std::to_string(staticRoom) + " bytes, expected a bounded 256 MiB below the 2 GiB budget");
    const std::uint64_t heapBudget = 8ull << 30u;
    const std::uint64_t floor = 1ull << 20u;
    const auto reserve = demandBudgetForTest() ? (256ull << 20u) + heapBudget / 16u : TextureCacheBudget(context.memory) + heapBudget / 8u;
    transientProbe = {};
    transientProbe.device = context.device;
    transientProbe.heap = *heap;
    transientProbe.heapBudget = heapBudget;
    transientProbe.includeSampled = true;
    transientProbe.other = heapBudget > reserve + floor ? heapBudget - reserve - floor : 0u;
    context.memoryProperties2 = ReportTransientProbe;
    OverrideSampledBudgetFloorForTest(floor);
    ClearCachedTextures(context.device);
    try {
        Block block(context);
        Recorder::CountPresent();
        Require(SampledTextureCacheBudget(context) == floor, "the automatic sampled budget with the reported heap is " + std::to_string(SampledTextureCacheBudget(context)) + " bytes, not the test floor of 1 MiB");
        const auto bytes = Sampled(context, block.Surface(0))->AllocationBytes();
        const auto capacity = static_cast<std::size_t>(floor / bytes);
        Require(capacity >= 2u && capacity + 1u < Surfaces, "a snapshot of the 256 KiB surface holds " + std::to_string(bytes) + " bytes, which the test's 1 MiB floor does not fit as planned");
        for (std::size_t surface = 1; surface < capacity; ++surface) Sampled(context, block.Surface(surface));
        Recorder::CountPresent();
        for (std::size_t surface = 0; surface < capacity; ++surface) Sampled(context, block.Surface(surface));
        Require(TextureCacheUsage().sampledEntries == capacity && TextureCacheUsage().sampledBytes <= floor, "the automatic budget did not fill its main cache");
        std::vector<std::weak_ptr<Texture>> refused;
        for (std::size_t surface = capacity; surface < Surfaces; ++surface) refused.push_back(Sampled(context, block.Surface(surface)));
        std::size_t live = 0;
        for (const auto& texture : refused) live += !texture.expired();
        Require(live != 0u, "with the automatic budget and an 8 GiB reported heap, a full main cache kept none of the " + std::to_string(refused.size()) + " refused textures");
        Require(live < refused.size(), "the automatic budget kept every refused texture past its 1 MiB floor");
        Require(!refused.front().expired(), "the first refused texture the automatic budget had room for was not kept");
        const auto reused = Sampled(context, block.Surface(capacity));
        Require(reused == refused.front().lock(), "a refused texture the automatic budget kept was rebuilt on reuse");
        Require(TextureCacheUsage().sampledEntries == capacity && TextureCacheUsage().sampledBytes <= floor, "reusing a refused texture with the automatic budget took the main cache over its floor");
    } catch (...) {
        transientProbe = {};
        throw;
    }
    ClearCachedTextures(context.device);
}

struct BudgetReportAgeProbe {
    std::uint64_t budget = 8ull << 30u;
    unsigned queries = 0;
} budgetReportAge;

void VKAPI_PTR ReportBudgetAge(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties2* properties) {
    ++budgetReportAge.queries;
    auto* reported = static_cast<VkPhysicalDeviceMemoryBudgetPropertiesEXT*>(properties->pNext);
    for (std::uint32_t heap = 0; heap < VK_MAX_MEMORY_HEAPS; ++heap) {
        reported->heapBudget[heap] = budgetReportAge.budget;
        reported->heapUsage[heap] = 0;
    }
}

void budgetReportAgeTests(Context context) {
    constexpr std::uint64_t GiB = 1ull << 30u;
    const auto heap = LargestDeviceLocalHeap(context.memory);
    Require(heap.has_value(), "the budget report age fixture needs a device-local heap");
    context.memory.memoryHeaps[*heap].size = std::max<VkDeviceSize>(context.memory.memoryHeaps[*heap].size, 16 * GiB);
    context.memoryProperties2 = ReportBudgetAge;
    Require(StorageTextureCacheBudget(context) == 4 * GiB, "the initial storage limit is not 4 GiB");
    const auto queries = budgetReportAge.queries;
    std::this_thread::sleep_for(std::chrono::milliseconds(25));
    budgetReportAge.budget = 2 * GiB;
    Require(SampledTextureCacheBudget(context) == 2 * GiB, "sampled did not use the reduced heap budget");
    Require(budgetReportAge.queries == queries + 1, "reporting the storage limit issued an extra memory budget query");
    Require(StorageTextureCacheBudget(context) == 4 * GiB, "reporting refreshed the still-active cached storage limit");
    VkPhysicalDeviceMemoryBudgetPropertiesEXT reported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    reported.heapBudget[*heap] = budgetReportAge.budget;
    Require(StorageTextureBudget(context.memory, &reported, 0, 0) == GiB, "the fresh storage calculation does not differ from the active cached limit");
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    Require(StorageTextureCacheBudget(context) == GiB, "storage did not refresh after its own cache interval");
    Require(budgetReportAge.queries == queries + 2, "storage did not issue exactly one query when its cache interval expired");
    std::puts("sampled budget report age tests passed");
}

std::uint64_t ExpectedBudget(const Context& context) {
    VkPhysicalDeviceMemoryBudgetPropertiesEXT reported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    VkPhysicalDeviceMemoryProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, &reported};
    ReportBudget(context.physical, &properties);
    return SampledTextureBudget(context.memory, &reported, SampledTextureMemory() + TextureCacheUsage().storageBytes, TextureCacheUsage().storageBytes, demandBudgetForTest());
}

std::uint64_t ReadBudget(const Context& context) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    return SampledTextureCacheBudget(context);
}

constexpr std::uint64_t MiB = 1ull << 20u;
constexpr std::uint64_t GiB = 1ull << 30u;
constexpr std::uint64_t IdleBufferBytes = 8 * MiB;
constexpr std::uint64_t BusyBufferBytes = 16 * MiB;
constexpr std::uint64_t SpareBufferBytes = 96 * MiB;

struct SampledBudgetProbe {
    VkDevice device = VK_NULL_HANDLE;
    std::uint32_t heap = 0;
    std::uint64_t usage = 2 * GiB;
    VkDeviceMemory idle = VK_NULL_HANDLE;
    unsigned queriesAfterReclaim = 0;
    bool zeroAfterReclaim = false;
} sampledBudgetProbe;

void VKAPI_PTR ReportSampledBudget(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties2* properties) {
    auto& probe = sampledBudgetProbe;
    auto* reported = static_cast<VkPhysicalDeviceMemoryBudgetPropertiesEXT*>(properties->pNext);
    reported->heapBudget[probe.heap] = 8 * GiB;
    reported->heapUsage[probe.heap] = probe.usage;
    if (probe.idle == VK_NULL_HANDLE) return;
    const auto recorded = MemoryAccounting::Read(probe.device);
    if (std::any_of(recorded.allocations.begin(), recorded.allocations.end(), [&](const auto& allocation) { return allocation.memory == probe.idle; })) return;
    ++probe.queriesAfterReclaim;
    if (probe.zeroAfterReclaim) {
        reported->heapBudget[probe.heap] = 0;
        return;
    }
    reported->heapBudget[probe.heap] += 64 * MiB;
    reported->heapUsage[probe.heap] -= IdleBufferBytes;
}

class StandardErrorCapture {
public:
    StandardErrorCapture() {
        std::fflush(stderr);
        file = std::tmpfile();
        Require(file != nullptr, "could not open a file for the standard error capture");
#ifdef _WIN32
        saved = _dup(_fileno(stderr));
        Require(saved >= 0 && _dup2(_fileno(file), _fileno(stderr)) == 0, "could not redirect the standard error");
#else
        saved = dup(fileno(stderr));
        Require(saved >= 0 && dup2(fileno(file), fileno(stderr)) >= 0, "could not redirect the standard error");
#endif
    }

    ~StandardErrorCapture() {
        const auto text = Finish();
        std::fputs(text.c_str(), stderr);
    }

    std::string Finish() {
        std::string text;
        if (file == nullptr) return text;
        std::fflush(stderr);
#ifdef _WIN32
        _dup2(saved, _fileno(stderr));
        _close(saved);
#else
        dup2(saved, fileno(stderr));
        close(saved);
#endif
        std::rewind(file);
        char buffer[4096];
        for (std::size_t read = 0; (read = std::fread(buffer, 1, sizeof(buffer), file)) != 0;) text.append(buffer, read);
        std::fclose(file);
        file = nullptr;
        return text;
    }

    StandardErrorCapture(const StandardErrorCapture&) = delete;
    StandardErrorCapture& operator=(const StandardErrorCapture&) = delete;

private:
    std::FILE* file = nullptr;
    int saved = -1;
};

std::optional<std::uint64_t> ReportedField(const std::string& text, std::string_view line, std::string_view field) {
    const auto start = text.find(line);
    if (start == std::string::npos) return std::nullopt;
    const auto end = text.find('\n', start);
    const auto at = text.find(std::string(" ") + std::string(field) + "=", start);
    if (at == std::string::npos || (end != std::string::npos && at > end)) return std::nullopt;
    return std::strtoull(text.c_str() + at + field.size() + 2, nullptr, 10);
}

bool TestSampledBudgetPressure(Context context, bool zeroReread) {
    const auto heap = LargestDeviceLocalHeap(context.memory);
    Require(heap.has_value(), "the pressure fixture needs a device-local heap");
    context.memory.memoryHeaps[*heap].size = std::max<VkDeviceSize>(context.memory.memoryHeaps[*heap].size, 16 * GiB);
    const auto* memoryTypes = context.memory.memoryTypes;
    const auto count = std::min<std::uint32_t>(context.memory.memoryTypeCount, VK_MAX_MEMORY_TYPES);
    if (std::none_of(memoryTypes, memoryTypes + count, [&](const auto& type) { return type.heapIndex == *heap && (type.propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) == 0; })) {
        std::puts("skipped, the device has no non-host-visible memory type on the largest device-local heap");
        return false;
    }
    const auto findBuffer = [&](std::uint64_t bytes, bool retained = false) {
        const auto snapshot = MemoryAccounting::Read(context.device);
        const auto found = std::find_if(snapshot.allocations.begin(), snapshot.allocations.end(), [&](const auto& allocation) {
            return allocation.heap == *heap && allocation.bytes == bytes && allocation.retained == (retained ? bytes : 0u);
        });
        return found == snapshot.allocations.end() ? VK_NULL_HANDLE : found->memory;
    };
    static_cast<void>(GetBufferPool(context));
    {
        Buffer spare(context, SpareBufferBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        Require(findBuffer(SpareBufferBytes) != VK_NULL_HANDLE, "the spare fixture buffer was not allocated on the sampled heap");
    }
    {
        Buffer idle(context, IdleBufferBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        sampledBudgetProbe.idle = findBuffer(IdleBufferBytes);
        Require(sampledBudgetProbe.idle != VK_NULL_HANDLE, "the idle fixture buffer was not allocated on the sampled heap");
    }
    auto busy = std::make_shared<Buffer>(context, BusyBufferBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    const auto busyMemory = findBuffer(BusyBufferBytes);
    Require(busyMemory != VK_NULL_HANDLE, "the busy fixture buffer was not allocated on the sampled heap");
    Recorder recorder(context);
    recorder.Activate();
    context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(recorder.Commands(), busy->Handle(), 0, VK_WHOLE_SIZE, 0);
    recorder.Keep(std::move(busy));
    sampledBudgetProbe.device = context.device;
    sampledBudgetProbe.heap = *heap;
    context.memoryProperties2 = ReportSampledBudget;
    constexpr auto healthy = 5 * GiB + 256 * MiB;
    Require(SampledTextureCacheBudget(context) == healthy, "the healthy heap changed the sampled budget");
    Require(ReadBudget(context) == healthy, "the healthy heap changed the sampled budget after polling");
    Require(findBuffer(IdleBufferBytes, true) == sampledBudgetProbe.idle, "the healthy heap reclaimed an idle buffer");
    sampledBudgetProbe.usage = healthy + 4 * MiB;
    Require(ReadBudget(context) > 2 * GiB, "one marginal report drove admission to the floor");
    Require(findBuffer(IdleBufferBytes, true) == sampledBudgetProbe.idle, "one marginal report reclaimed a buffer");
    sampledBudgetProbe.zeroAfterReclaim = zeroReread;
    std::string report;
    std::uint64_t budget = 0;
    {
        StandardErrorCapture capture;
        budget = ReadBudget(context);
        report = capture.Finish();
    }
    std::fputs(report.c_str(), stderr);
    Require(findBuffer(IdleBufferBytes, true) == VK_NULL_HANDLE, "sampled pressure reached the floor with an idle device buffer");
    if (zeroReread) {
        const auto hostBudget = ReportedField(report, "sampled-pressure=reclaim", "host_admission_budget_bytes");
        Require(sampledBudgetProbe.queriesAfterReclaim != 0 && budget == TextureCacheBudget(context.BudgetMemory()), "a zero heap report after reclaiming did not fall back to the static budget");
        Require(hostBudget == budget, "a zero heap report after reclaiming left host admission on the earlier heap report");
    } else {
        Require(sampledBudgetProbe.queriesAfterReclaim != 0 && budget == 2 * GiB + 64 * MiB, "sampled admission did not use the fresh heap report after reclaiming");
        Require(HostBackedAdmissionBudgetForTest(context) < budget, "host-backed admission did not take the host admission limit of its own budget source");
        auto moved = context;
        const auto other = moved.memory.memoryHeapCount < VK_MAX_MEMORY_HEAPS ? moved.memory.memoryHeapCount : (*heap + 1u) % VK_MAX_MEMORY_HEAPS;
        moved.memory.memoryHeapCount = std::max(moved.memory.memoryHeapCount, other + 1u);
        moved.memory.memoryHeaps[other] = {2 * moved.memory.memoryHeaps[*heap].size, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
        Require(LargestDeviceLocalHeap(moved.BudgetMemory()) == other, "the fixture did not move the largest device-local heap");
        Require(HostBackedAdmissionBudgetForTest(moved) == budget, "host-backed admission kept the host admission limit after the largest device-local heap changed");
    }
    Require(findBuffer(BusyBufferBytes) == busyMemory, "sampled pressure reclaimed a buffer with pending GPU use");
    Require(findBuffer(SpareBufferBytes, true) != VK_NULL_HANDLE, "sampled pressure reclaimed the oversized oldest buffer");
    recorder.Sync();
    return true;
}

void TestSampledBudgetHeap(Context context) {
    const auto selected = LargestDeviceLocalHeap(context.memory);
    Require(selected.has_value(), "the heap fixture needs a device-local heap");
    context.memoryProperties2 = nullptr;
    Block block(context);
    auto offHeap = context;
    const auto other = (*selected + 1u) % VK_MAX_MEMORY_HEAPS;
    offHeap.memory.memoryHeapCount = std::max(offHeap.memory.memoryHeapCount, other + 1u);
    for (auto& type : offHeap.memory.memoryTypes) type.heapIndex = other;
    offHeap.memory.memoryHeaps[other] = {GiB, 0};
    auto held = Sampled(offHeap, block.Surface(0));
    Require(held != nullptr && held->AllocationBytes() != 0, "the fixture did not create an owned sampled texture");
    sampledBudgetProbe.heap = *selected;
    context.memoryProperties2 = ReportSampledBudget;
    constexpr auto healthy = 5 * GiB + 256 * MiB;
    Require(ReadBudget(context) == healthy, "an off-heap sampled image inflated the selected heap's credit");

    auto padded = Resource(block.Surface(1));
    padded.tileMode = TextureTileMode::kLinear;
    padded.linearPitch = Side * 8u;
    const auto storage = CachedStorageSurface(context, padded);
    Require(storage != nullptr && storage->Cached() && storage->GuestBytes() > storage->AllocationBytes(), "the fixture did not cache a padded storage image");
    const auto padding = storage->GuestBytes() - storage->AllocationBytes();
    Require(ReadBudget(context) == healthy - padding, "guest padding inflated the storage image credit on the sampled heap");
}

constexpr std::uint64_t PressedUsage = ReportedBudget - 9ull * (1ull << 30u);

void VKAPI_PTR ReportPressure(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties2* properties) {
    auto* reported = static_cast<VkPhysicalDeviceMemoryBudgetPropertiesEXT*>(properties->pNext);
    for (std::uint32_t heap = 0; heap < VK_MAX_MEMORY_HEAPS; ++heap) {
        reported->heapBudget[heap] = ReportedBudget;
        reported->heapUsage[heap] = PressedUsage;
    }
}

std::uint64_t ReadStorageBudget(const Context& context) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    return StorageTextureCacheBudget(context);
}

struct StorageHeapProbe {
    std::uint32_t heap = 0;
    bool full = true;
    std::uint64_t usage = 0;
} storageHeapProbe;

void VKAPI_PTR ReportStorageHeap(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties2* properties) {
    const auto& probe = storageHeapProbe;
    auto* reported = static_cast<VkPhysicalDeviceMemoryBudgetPropertiesEXT*>(properties->pNext);
    for (std::uint32_t heap = 0; heap < VK_MAX_MEMORY_HEAPS; ++heap) {
        reported->heapBudget[heap] = ReportedBudget;
        reported->heapUsage[heap] = 0;
    }
    reported->heapUsage[probe.heap] = probe.full ? ReportedBudget : probe.usage;
}

struct PlacementSkip {
    std::string message;
};

void requireOnHeap(const std::shared_ptr<StorageTexture>& image, std::uint32_t heap, const std::string& which) {
    Require(image != nullptr, "the fixture made no " + which);
    if (image->MemoryHeap() != heap) throw PlacementSkip{"skipped, the device placed the " + which + " outside the heap the storage budget reads"};
}

void ReportStoragePlacementSkip(const Context& context) {
    if (context.memory.memoryHeapCount == 1 && (context.memory.memoryHeaps[0].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0) {
        std::puts("skipped, the device has no separate host heap for storage images");
    } else {
        std::puts("skipped, the device placed no storage image in a host heap");
    }
}

bool TestStorageBudgetHeap(Context context) {
    const auto heap = LargestDeviceLocalHeap(context.BudgetMemory());
    Require(heap.has_value(), "the storage heap fixture needs a device-local heap");
    context.memory.memoryHeaps[*heap].size = std::max<VkDeviceSize>(context.memory.memoryHeaps[*heap].size, ReportedBudget);
    context.cacheReclaim = nullptr;
    storageHeapProbe.heap = *heap;
    storageHeapProbe.full = true;
    storageHeapProbe.usage = ReportedBudget - ReportedBudget / (demandBudgetForTest() ? 16u : 8u) - GiB;
    context.memoryProperties2 = ReportStorageHeap;
    Block block(context);
    auto host = CachedStorageSurface(context, Resource(block.Surface(0)));
    Require(host != nullptr && host->Cached(), "the fixture did not cache a storage image while the device-local heap was full");
    const auto hostHeap = host->MemoryHeap();
    if (!hostHeap || *hostHeap == *heap || (context.memory.memoryHeaps[*hostHeap].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0) {
        ReportStoragePlacementSkip(context);
        return false;
    }
    storageHeapProbe.full = false;
    ClearCachedTextures(context.device);
    Require(!host->Cached() && StorageTexture::LiveBudgetBytes(context.device, *hostHeap) >= host->BudgetBytes(), "the host-heap storage image did not stay live outside the cache");
    Require(StorageTexture::LiveBudgetBytes(context.device, *heap) == 0, "the host-heap storage image was counted on the device-local heap");
    VkPhysicalDeviceMemoryBudgetPropertiesEXT reported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    VkPhysicalDeviceMemoryProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, &reported};
    ReportStorageHeap(context.physical, &properties);
    const auto expected = StorageTextureBudget(context.BudgetMemory(), &reported, SampledTextureMemory(context.device)[*heap], 0, demandBudgetForTest());
    const auto storageLimit = ReadStorageBudget(context);
    Require(storageLimit == expected, "an uncached storage image on the host heap was credited against the device-local heap's usage: storage budget " + std::to_string(storageLimit >> 10u) + " KiB, not " + std::to_string(expected >> 10u) + " KiB");

    const auto firstAddress = block.Surface(1);
    const auto secondAddress = block.Surface(2);
    std::weak_ptr<StorageTexture> first = CachedStorageSurface(context, Resource(firstAddress));
    requireOnHeap(first.lock(), *heap, "first storage image");
    OverrideCacheBudgetForTest(2u * first.lock()->BudgetBytes());
    std::weak_ptr<StorageTexture> second = CachedStorageSurface(context, Resource(secondAddress));
    requireOnHeap(second.lock(), *heap, "second storage image");
    const auto cached = [](std::uint64_t address) { return StorageTexture::FindLive(address, SurfaceBytes) != nullptr; };
    Require(cached(firstAddress) && cached(secondAddress), "the uncached host-heap storage image took the device-local storage budget, and a second device-local image evicted the first");
    for (int round = 0; round < 4; ++round) {
        Require(CachedStorageSurface(context, Resource(firstAddress)) == first.lock() && CachedStorageSurface(context, Resource(secondAddress)) == second.lock(), "alternating between two device-local storage images made one of them again");
    }
    OverrideCacheBudgetForTest(0);
    host.reset();
    std::puts("storage budget heap tests passed");
    return true;
}

std::uint32_t prepareStorageHeap(Context& context) {
    const auto heap = LargestDeviceLocalHeap(context.BudgetMemory());
    Require(heap.has_value(), "the storage heap fixture needs a device-local heap");
    context.memory.memoryHeaps[*heap].size = std::max<VkDeviceSize>(context.memory.memoryHeaps[*heap].size, ReportedBudget);
    context.cacheReclaim = nullptr;
    storageHeapProbe.heap = *heap;
    storageHeapProbe.full = false;
    storageHeapProbe.usage = ReportedBudget - ReportedBudget / (demandBudgetForTest() ? 16u : 8u) - GiB;
    context.memoryProperties2 = ReportStorageHeap;
    return *heap;
}

void reportStorageHeapFull(const Context& context, bool full) {
    storageHeapProbe.full = full;
    ReadStorageBudget(context);
}

bool inHostHeap(const Context& context, const StorageTexture& image, std::uint32_t heap) {
    const auto placed = image.MemoryHeap();
    return placed && *placed != heap && (context.memory.memoryHeaps[*placed].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) == 0;
}

std::optional<std::weak_ptr<StorageTexture>> cachedHostStorage(const Context& context, std::uint64_t address, std::uint32_t heap) {
    const auto image = CachedStorageSurface(context, Resource(address));
    Require(image != nullptr, "the fixture made no storage image while the device-local heap was full");
    if (!inHostHeap(context, *image, heap)) return std::nullopt;
    Require(image->Cached(), "a storage image placed in a host heap was not cached");
    return image;
}

std::weak_ptr<StorageTexture> nextHostStorage(const Context& context, std::uint64_t address, std::uint32_t heap) {
    const auto image = CachedStorageSurface(context, Resource(address));
    Require(image != nullptr && inHostHeap(context, *image, heap), "a storage image made while the device-local heap was full was not placed in a host heap");
    return image;
}

bool storageCached(std::uint64_t address) {
    const auto image = StorageTexture::FindLive(address, SurfaceBytes);
    return image != nullptr && image->Cached();
}

std::vector<std::shared_ptr<StorageTexture>> uncachedDeviceStorage(const Context& context, const Block& block, std::size_t first, std::size_t count, std::uint32_t heap) {
    std::vector<std::shared_ptr<StorageTexture>> held;
    for (std::size_t surface = first; surface < first + count; ++surface) {
        held.push_back(CachedStorageSurface(context, Resource(block.Surface(surface))));
        requireOnHeap(held.back(), heap, "uncached fixture storage image");
    }
    ClearCachedTextures(context.device);
    for (const auto& image : held) Require(!image->Cached(), "a fixture storage image stayed cached after the cache was cleared");
    return held;
}

bool TestStorageBudgetCachedHost(Context context) {
    const auto heap = prepareStorageHeap(context);
    Block block(context);
    auto uncached = uncachedDeviceStorage(context, block, 4, 2, heap);
    reportStorageHeapFull(context, true);
    const auto hostAddress = block.Surface(0);
    if (!cachedHostStorage(context, hostAddress, heap)) {
        ReportStoragePlacementSkip(context);
        return false;
    }
    reportStorageHeapFull(context, false);
    const auto firstAddress = block.Surface(1);
    const auto secondAddress = block.Surface(2);
    std::weak_ptr<StorageTexture> first = CachedStorageSurface(context, Resource(firstAddress));
    requireOnHeap(first.lock(), heap, "first storage image");
    const auto each = first.lock()->BudgetBytes();
    OverrideCacheBudgetForTest(3u * each);
    std::weak_ptr<StorageTexture> second = CachedStorageSurface(context, Resource(secondAddress));
    requireOnHeap(second.lock(), heap, "second storage image");
    Require(storageCached(hostAddress), "a device-local heap over its storage budget evicted the cached host-heap image, which frees nothing on that heap");
    Require(!storageCached(firstAddress) && storageCached(secondAddress), "a device-local heap over its storage budget did not evict its least recently used cached image");
    Require(StorageTexture::LiveBudgetBytes(context.device, heap) <= 3u * each, "the device-local heap stayed over its storage budget after the admission");
    OverrideCacheBudgetForTest(0);
    uncached.clear();
    std::puts("storage budget cached host-heap tests passed");
    return true;
}

bool TestStorageBudgetForcedHost(Context context) {
    const auto heap = prepareStorageHeap(context);
    Block block(context);
    reportStorageHeapFull(context, true);
    const std::array addresses{block.Surface(0), block.Surface(1), block.Surface(2)};
    const auto oldest = cachedHostStorage(context, addresses[0], heap);
    if (!oldest) {
        ReportStoragePlacementSkip(context);
        return false;
    }
    const auto each = oldest->lock()->BudgetBytes();
    OverrideCacheBudgetForTest(2u * each);
    for (std::size_t index = 1; index < addresses.size(); ++index) {
        nextHostStorage(context, addresses[index], heap);
    }
    const auto cachedCount = [&] { return std::count_if(addresses.begin(), addresses.end(), storageCached); };
    Require(cachedCount() == 2 && !storageCached(addresses[0]), "a forced storage budget of two images below the ceiling left " + std::to_string(cachedCount()) + " cached host-heap images");
    Require(StorageTextureCacheBudget(context) == 2u * each, "the forced storage budget changed");
    OverrideCacheBudgetForTest(each);
    Recorder recorder(context);
    Require(!ReclaimCompletedStorageImage(context, recorder), "the submit-time reclaim stayed over a forced storage budget with only host-heap images cached");
    Require(cachedCount() == 1 && storageCached(addresses[2]), "the submit-time reclaim left " + std::to_string(cachedCount()) + " cached host-heap images over a forced storage budget of one image");
    OverrideCacheBudgetForTest(0);
    std::puts("storage budget forced host-heap tests passed");
    return true;
}

bool TestStorageBudgetOversized(Context context) {
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    static_cast<void>(prepareStorageHeap(context));
    Block block(context);
    auto image = CachedStorageSurface(context, Resource(block.Surface(0)));
    Require(image != nullptr, "the fixture made no storage image");
    const auto each = image->BudgetBytes();
    image.reset();
    ClearCachedTextures(context.device);
    OverrideCacheBudgetForTest(each / 2u);
    Recorder own(context);
    Recorder other(context);
    const auto oversized = [&](std::uint64_t address, Recorder* atAdmission, const std::string& when) {
        if (atAdmission != nullptr) atAdmission->Activate();
        auto held = CachedStorageSurface(context, Resource(address));
        Require(held != nullptr && held->Cached(), "a storage image larger than the forced storage budget was not cached for its first use " + when);
        if (atAdmission != nullptr) atAdmission->Sync();
        gpu.unlock();
        gpu.lock();
        own.Activate();
        Require(own.ReapForSubmission() == nullptr && storageCached(address), "the submit-time reclaim evicted a storage image its caller still holds " + when);
        held.reset();
        Require(own.ReapForSubmission() == nullptr, "the submit-time reclaim failed " + when);
        Require(!storageCached(address), "an idle storage image larger than the forced storage budget stayed cached after a submission on its device's recorder " + when);
    };
    oversized(block.Surface(1), nullptr, "(admitted with no recorder active)");
    oversized(block.Surface(2), &other, "(admitted with another recorder active)");
    oversized(block.Surface(3), &own, "(admitted with the device's recorder active)");
    OverrideCacheBudgetForTest(0);
    own.Sync();
    std::puts("storage budget oversized image tests passed");
    return true;
}

struct SampleZeroColorPipelines {
    VkDevice device;
    ~SampleZeroColorPipelines() { ClearSampleZeroColors(device); }
};

std::optional<std::uint32_t> sampleCopyCount(const Context& context) {
    for (const auto count : {2u, 4u, 8u}) {
        if (SampleOrderStorageFormat(context, VK_FORMAT_R32_UINT, sizeof(std::uint32_t), count) == VK_FORMAT_R32_UINT) return count;
    }
    std::puts("skipped, the device has no multisampled R32_UINT storage images");
    return std::nullopt;
}

bool TestStorageBudgetSampleCopy(Context context) {
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto samples = sampleCopyCount(context);
    if (!samples) return false;
    const auto heap = prepareStorageHeap(context);
    const SampleZeroColorPipelines pipelines{context.device};
    Block block(context);
    Recorder recorder(context);
    recorder.Activate();
    const auto live = [&] { return StorageTexture::LiveBudgetBytes(context.device, heap); };
    const auto admit = [&](std::size_t surface) {
        const auto image = CachedStorageSurface(context, Resource(block.Surface(surface)));
        requireOnHeap(image, heap, "storage image");
        recorder.Sync();
        gpu.unlock();
        gpu.lock();
        return image->BudgetBytes();
    };
    const auto each = admit(0);
    admit(1);
    const auto beforeCopy = live();
    const auto cachedBefore = TextureCacheUsage().storageBytes;
    auto copied = StorageTexture::FindLive(block.Surface(1), SurfaceBytes);
    copied->SampleZeroAttachment(VK_FORMAT_R32_UINT, 0, 0, *samples);
    const auto withCopy = live();
    Require(withCopy > beforeCopy, "the multisampled copy of a cached storage image is missing from the live storage bytes of its heap");
    Require(TextureCacheUsage().storageBytes == cachedBefore + copied->SampleZeroBytes(), "the storage image cache does not count the multisampled copy an image got after it was cached");
    copied.reset();
    OverrideCacheBudgetForTest(withCopy - 1u);
    Require(recorder.ReapForSubmission() == nullptr, "the submit-time reclaim failed after a cached storage image gained a multisampled copy");
    Require(!storageCached(block.Surface(0)) && storageCached(block.Surface(1)), "a multisampled copy put the heap over its storage budget, and the next submission did not release the least recently used cached image");
    OverrideCacheBudgetForTest(0);
    admit(2);
    OverrideCacheBudgetForTest(2u * each);
    admit(3);
    Require(!storageCached(block.Surface(1)), "a heap over its storage budget did not evict its least recently used image, which has a multisampled copy");
    Require(storageCached(block.Surface(2)) && storageCached(block.Surface(3)), "the multisampled copy of an evicted storage image was not counted as released, and one more image was evicted");
    OverrideCacheBudgetForTest(0);
    Require(TextureCacheUsage().storageBytes == 2u * each, "the storage image cache still counts the multisampled copy of an evicted image");
    const auto uncached = StorageTexture::FindLive(block.Surface(3), SurfaceBytes);
    ClearCachedTextures(context.device);
    recorder.Sync();
    const auto kept = recorder.OpenKeptBytes();
    const std::array<std::uint32_t, 4> zero{};
    const char* refusal = "";
    Require(!uncached->Cached() && uncached->FillClear(zero, StorageTexture::WholeImage, refusal), std::string("an uncached storage image was not cleared in the open batch: ") + refusal);
    const auto charged = [&] { return recorder.OpenKeptBytes() - kept; };
    Require(charged() == uncached->BudgetBytes(), "an uncached storage image is charged " + std::to_string(charged()) + " bytes to its batch, not its " + std::to_string(uncached->BudgetBytes()));
    uncached->SampleZeroAttachment(VK_FORMAT_R32_UINT, 0, 0, *samples);
    for (const auto bytes : {uncached->HeldBytes(), uncached->HeldBytes(), uncached->BudgetBytes()}) {
        recorder.KeepBytes(uncached.get(), static_cast<std::size_t>(bytes));
        Require(charged() == uncached->BudgetBytes() + uncached->SampleZeroBytes(), "an uncached storage image that got a multisampled copy while its batch was open is charged " + std::to_string(charged()) + " bytes, not once with the copy");
    }
    recorder.Sync();
    std::puts("storage budget multisampled copy tests passed");
    return true;
}

bool TestStorageBudgetSampleCopyHost(Context context) {
    const auto samples = sampleCopyCount(context);
    if (!samples) return false;
    const auto heap = prepareStorageHeap(context);
    const SampleZeroColorPipelines pipelines{context.device};
    Block block(context);
    auto uncached = uncachedDeviceStorage(context, block, 4, 2, heap);
    reportStorageHeapFull(context, true);
    const auto oldest = cachedHostStorage(context, block.Surface(0), heap);
    if (!oldest) {
        ReportStoragePlacementSkip(context);
        return false;
    }
    reportStorageHeapFull(context, false);
    oldest->lock()->SampleZeroAttachment(VK_FORMAT_R32_UINT, 0, 0, *samples);
    Require(oldest->lock()->HeldBytesOn(heap) == oldest->lock()->SampleZeroBytes() && oldest->lock()->SampleZeroBytes() != 0, "the multisampled copy of a host-heap storage image is not on the device-local heap");
    const auto each = uncached.front()->BudgetBytes();
    requireOnHeap(CachedStorageSurface(context, Resource(block.Surface(1))), heap, "second storage image");
    OverrideCacheBudgetForTest(3u * each);
    requireOnHeap(CachedStorageSurface(context, Resource(block.Surface(2))), heap, "third storage image");
    Require(!storageCached(block.Surface(0)) && storageCached(block.Surface(2)), "a device-local heap over its storage budget did not evict its least recently used image, whose multisampled copy is on that heap");
    Require(!storageCached(block.Surface(1)) && StorageTexture::LiveBudgetBytes(context.device, heap) <= 3u * each, "the host-heap bytes of an evicted storage image were counted as released on the device-local heap, which stayed over its storage budget");
    OverrideCacheBudgetForTest(0);
    uncached.clear();
    std::puts("storage budget host-heap image with a multisampled copy tests passed");
    return true;
}

bool TestStorageEntriesHost(Context context) {
    const auto heap = prepareStorageHeap(context);
    Block block(context);
    auto uncached = uncachedDeviceStorage(context, block, 4, 4, heap);
    reportStorageHeapFull(context, true);
    const std::array addresses{block.Surface(0), block.Surface(1), block.Surface(2)};
    const auto oldest = cachedHostStorage(context, addresses[0], heap);
    if (!oldest) {
        ReportStoragePlacementSkip(context);
        return false;
    }
    const auto each = oldest->lock()->BudgetBytes();
    OverrideCacheBudgetForTest(3u * each);
    Require(StorageTexture::LiveBudgetBytes(context.device, heap) > 3u * each, "the uncached device-local images did not put the heap over its storage budget");
    for (std::size_t index = 1; index < addresses.size(); ++index) {
        nextHostStorage(context, addresses[index], heap);
    }
    const auto cachedCount = std::count_if(addresses.begin(), addresses.end(), storageCached);
    Require(cachedCount == 2 && storageCached(addresses[2]), "a storage cache entry limit of 2 held " + std::to_string(cachedCount) + " host-heap entries while the device-local heap was over its budget");
    OverrideCacheBudgetForTest(0);
    uncached.clear();
    std::puts("storage entry limit host-heap tests passed");
    return true;
}

void memoryTests(Context context) {
    context.memoryProperties2 = &ReportBudget;
    const auto before = SampledTextureMemory();
    Block block(context);
    auto held = Sampled(context, block.Surface(0));
    Require(!held->ViewsStorageImage() && held->AllocationBytes() != 0, "the test texture is not a snapshot with an image of its own");
    Require(SampledTextureMemory() == before + held->AllocationBytes(), "the sampled texture memory grew by " + std::to_string(SampledTextureMemory() - before) + " bytes, not by the snapshot's allocation of " + std::to_string(held->AllocationBytes()));
    Require(ReadBudget(context) == ExpectedBudget(context), "the sampled texture cache budget does not count its cached texture as the cache's own memory");
    ClearCachedTextures(context.device);
    Require(TextureCacheUsage().sampledEntries == 0 && SampledTextureMemory() == before + held->AllocationBytes(), "a texture its caller still holds stopped counting as sampled texture memory when it left the cache");
    const auto budget = ReadBudget(context);
    Require(budget == ExpectedBudget(context), "the sampled texture cache budget counts a texture its caller still holds as memory in use outside the texture caches");
    std::printf("reported heap budget %llu MiB with %llu MiB in use: sampled texture cache budget %llu MiB with a %llu KiB texture held outside the cache\n", static_cast<unsigned long long>(ReportedBudget >> 20u), static_cast<unsigned long long>(ReportedUsage >> 20u), static_cast<unsigned long long>(budget >> 20u), static_cast<unsigned long long>(held->AllocationBytes() >> 10u));
    held.reset();
    Require(SampledTextureMemory() == before, "a released texture still counts as sampled texture memory");
}

void storageMemoryTests(Context context) {
    constexpr std::uint64_t GiB = 1ull << 30u;
    context.memoryProperties2 = &ReportBudget;
    Block block(context);
    auto held = Sampled(context, block.Surface(0));
    const auto heap = LargestDeviceLocalHeap(context.memory);
    Require(heap.has_value(), "the device has no device-local heap");
    context.memory.memoryHeaps[*heap].size = std::max<VkDeviceSize>(context.memory.memoryHeaps[*heap].size, ReportedBudget);
    const auto half = std::min<std::uint64_t>(context.memory.memoryHeaps[*heap].size / 2u, ReportedBudget / 2u);
    Require(ReadStorageBudget(context) == half, "52 GiB free of a 64 GiB budget does not leave the storage image cache half of the heap or of the budget");
    context.memoryProperties2 = &ReportPressure;
    const auto pressed = ReadStorageBudget(context);
    const auto headroom = ReportedBudget / (demandBudgetForTest() ? 16u : 8u);
    const auto expected = ReportedBudget - PressedUsage - headroom + TextureCacheUsage().storageBytes;
    Require(pressed == expected, "55 GiB in use of a 64 GiB budget leaves the storage image cache " + std::to_string(pressed >> 20u) + " MiB, not the " + std::to_string(expected >> 20u) + " MiB left after the use outside the texture caches, the sampled textures and the selected headroom");
    std::printf("reported heap budget %llu MiB with %llu MiB in use: storage image cache budget %llu MiB\n", static_cast<unsigned long long>(ReportedBudget >> 20u), static_cast<unsigned long long>(PressedUsage >> 20u), static_cast<unsigned long long>(pressed >> 20u));
}

void VKAPI_PTR ReportSampledUse(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties2* properties) {
    auto* reported = static_cast<VkPhysicalDeviceMemoryBudgetPropertiesEXT*>(properties->pNext);
    for (std::uint32_t heap = 0; heap < VK_MAX_MEMORY_HEAPS; ++heap) {
        reported->heapBudget[heap] = ReportedBudget;
        reported->heapUsage[heap] = usageBesideSampled + SampledTextureMemory();
    }
}

void storageReclaimTests(Context context) {
    constexpr std::size_t Count = 8;
    constexpr std::uint64_t Left = (512ull << 20u) + (1ull << 20u);
    constexpr std::uint64_t MiB = 1ull << 20u;
    const auto release = [](std::uint64_t available, std::uint64_t sampled, std::uint64_t needed, bool demand) {
        StorageTextureBudgetSnapshot snapshot;
        snapshot.sampledBytes = sampled;
        snapshot.available = available;
        snapshot.ceiling = 4096 * MiB;
        snapshot.selectedBudget = std::min(snapshot.ceiling, std::max(512 * MiB, available));
        const auto amounts = SampledReleaseForStorage(snapshot, needed, demand);
        return std::pair{amounts.unmoved / MiB, amounts.whole / MiB};
    };
    Require(release(900 * MiB, 1024 * MiB, 1000 * MiB, false) == std::pair<std::uint64_t, std::uint64_t>{0, 100}, "a 100 MiB shortfall of a budget above its floor does not need 100 MiB of sampled textures released");
    Require(release(195 * MiB, 1994 * MiB, 620 * MiB, false) == std::pair<std::uint64_t, std::uint64_t>{317, 425}, "a budget on its 512 MiB floor with 195 MiB available does not need 317 MiB released before it moves and 425 MiB to reach 620 MiB");
    Require(release(1000 * MiB, 3072 * MiB, 1384 * MiB, true) == std::pair<std::uint64_t, std::uint64_t>{1024, 1408}, "with the demand budget, 1 GiB of sampled textures above the sampled floor does not count as released without effect");
    Require(release(1000 * MiB, 3072 * MiB, 1384 * MiB, false) == std::pair<std::uint64_t, std::uint64_t>{0, 384}, "without the demand budget the sampled floor changed the release");
    Require(release(900 * MiB, 0, 800 * MiB, false) == std::pair<std::uint64_t, std::uint64_t>{0, 0}, "a request inside the budget asked for a release");
    Require(release(4000 * MiB, 0, 8192 * MiB, false) == std::pair<std::uint64_t, std::uint64_t>{0, 96}, "a request past the ceiling was not cut at the ceiling");
    {
        auto memory = context.memory;
        const auto local = LargestDeviceLocalHeap(memory);
        Require(local.has_value(), "the device has no device-local heap");
        memory.memoryHeaps[*local].size = 8192 * MiB;
        VkPhysicalDeviceMemoryBudgetPropertiesEXT reported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
        for (std::uint32_t index = 0; index < VK_MAX_MEMORY_HEAPS; ++index) {
            reported.heapBudget[index] = 4096 * MiB;
            reported.heapUsage[index] = 3712 * MiB;
        }
        const auto over = CalculateStorageTextureBudget(memory, &reported, 1024 * MiB, 0);
        const auto amounts = SampledReleaseForStorage(over, 600 * MiB, false);
        Require(over.available == 0 && over.deficit == 128 * MiB && amounts.unmoved == 640 * MiB && amounts.whole == 728 * MiB, "a reservation 128 MiB over the heap budget does not need 640 MiB released before the 512 MiB floor moves and 728 MiB to reach 600 MiB, but " + std::to_string(amounts.unmoved / MiB) + " and " + std::to_string(amounts.whole / MiB) + " MiB");
    }
    ClearCachedTextures(context.device);
    const auto heap = LargestDeviceLocalHeap(context.memory);
    Require(heap.has_value(), "the device has no device-local heap");
    context.memory.memoryHeaps[*heap].size = std::max<VkDeviceSize>(context.memory.memoryHeaps[*heap].size, ReportedBudget);
    Block block(context);
    Recorder::CountPresent();
    std::vector<std::weak_ptr<Texture>> made;
    for (std::size_t surface = 0; surface < Count; ++surface) made.push_back(Sampled(context, block.Surface(surface)));
    const auto use = TextureCacheUsage();
    Require(use.sampledEntries == Count && use.sampledBytes != 0 && use.sampledBytes % Count == 0, "the eight test textures are not eight snapshots of one size in the sampled cache");
    const auto each = use.sampledBytes / Count;
    const auto alive = [&] {
        std::string text;
        for (const auto& texture : made) text += texture.expired() ? '-' : 'x';
        return text;
    };
    usageBesideSampled = ReportedBudget - ReportedBudget / (demandBudgetForTest() ? 16u : 8u) - SampledTextureMemory() - Left;
    context.memoryProperties2 = &ReportSampledUse;
    const auto before = ReadStorageBudget(context);
    Require(before == Left + use.storageBytes, "the storage image cache budget is " + std::to_string(before >> 10u) + " KiB, not the " + std::to_string((Left + use.storageBytes) >> 10u) + " KiB the reported use leaves it");
    Require(StorageTextureCacheBudget(context, before + 2u * each) == before && alive() == "xxxxxxxx", "a storage image that evicts no image of the last two presents released sampled textures (" + alive() + ")");
    Require(StorageTextureCacheBudget(context, before + 2u * each, true) == before && alive() == "xxxxxxxx", "sampled textures used in this present were released for a storage image (" + alive() + ")");
    Recorder::CountPresent();
    Recorder::CountPresent();
    const auto heldOldest = made[0].lock();
    Sampled(context, block.Surface(Count - 1u));
    const auto below = (1ull << 20u) + 6u * each;
    usageBesideSampled += below;
    const auto floored = ReadStorageBudget(context);
    Require(floored == std::max<std::uint64_t>(512ull << 20u, before - below), "the storage image cache budget is " + std::to_string(floored >> 10u) + " KiB with six textures less than its floor left");
    Require(StorageTextureCacheBudget(context, floored + each, true) == floored && alive() == "xxxxxxxx", "idle sampled textures were released although all six of them only bring the storage image cache budget back to its floor (" + alive() + ")");
    usageBesideSampled -= below;
    Require(ReadStorageBudget(context) == before, "the storage image cache budget did not return to its value above the floor");
    Require(context.bufferPool != nullptr, "the test context has no buffer pool");
    context.bufferPool->ReleaseRetainedImages(std::numeric_limits<VkDeviceSize>::max());
    const auto grown = StorageTextureCacheBudget(context, before + 2u * each, true);
    Require(context.bufferPool->RetainedImages() == 0, "the image pool kept " + std::to_string(context.bufferPool->RetainedImages()) + " allocations of the sampled textures released for a storage image");
    Require(alive() == "x--xxxxx","a storage image two textures short did not release exactly the two least recently used idle textures nobody else holds (" + alive() + ")");
    Require(grown == before + 2u * each, "the storage image cache budget is " + std::to_string(grown >> 10u) + " KiB after the release, not the " + std::to_string((before + 2u * each) >> 10u) + " KiB it was short of");
    const auto last = StorageTextureCacheBudget(context, grown + 100u * each, true);
    Require(alive() == "x------x", "a shortfall larger than the idle textures released a held texture or one used in this present, or kept an idle one (" + alive() + ")");
    Require(last == grown + 4u * each && TextureCacheUsage().sampledEntries == 2, "the storage image cache budget did not grow by the four idle textures released");
    std::printf("storage image cache budget %llu KiB: +%llu KiB for a 2-texture shortfall, +%llu KiB when every idle texture is released; held and current textures stayed\n", static_cast<unsigned long long>(before >> 10u), static_cast<unsigned long long>((grown - before) >> 10u), static_cast<unsigned long long>((last - grown) >> 10u));
}

void transientReclaimTests(Context context) {
    TransientTestCleanup cleanup{context.device};
    const auto heap = LargestDeviceLocalHeap(context.memory);
    Require(heap.has_value(), "the transient reclaim fixture needs a device-local heap");
    context.memory.memoryHeaps[*heap].size = std::max<VkDeviceSize>(context.memory.memoryHeaps[*heap].size, ReportedBudget);
    Block block(context);
    const std::uint64_t heapBudget = 8ull << 30u;
    const std::uint64_t floor = 1ull << 20u;
    const auto reserve = demandBudgetForTest() ? (256ull << 20u) + heapBudget / 16u : TextureCacheBudget(context.memory) + heapBudget / 8u;
    transientProbe = {};
    transientProbe.device = context.device;
    transientProbe.heap = *heap;
    transientProbe.heapBudget = heapBudget;
    transientProbe.includeSampled = true;
    transientProbe.other = heapBudget > reserve + floor ? heapBudget - reserve - floor : 0u;
    context.memoryProperties2 = ReportTransientProbe;
    OverrideSampledBudgetFloorForTest(floor);
    ClearCachedTextures(context.device);
    Recorder::CountPresent();
    const auto bytes = Sampled(context, block.Surface(0))->AllocationBytes();
    const auto capacity = static_cast<std::size_t>(floor / bytes);
    Require(capacity >= 2u && capacity < Surfaces, "a snapshot of the 256 KiB surface holds " + std::to_string(bytes) + " bytes, which the test's 1 MiB floor does not fit as planned");
    ClearCachedTextures(context.device);
    Recorder::CountPresent();
    for (std::size_t surface = 0; surface < capacity; ++surface) Sampled(context, block.Surface(surface));
    Recorder::CountPresent();
    for (std::size_t surface = 0; surface < capacity; ++surface) Sampled(context, block.Surface(surface));
    std::weak_ptr<Texture> kept = Sampled(context, block.Surface(capacity));
    Require(!kept.expired() && !kept.lock()->Released(), "a texture refused by the full cache was not kept for storage reclaim");
    Recorder::CountPresent();
    OverrideSampledBudgetFloorForTest(0);
    const auto liveSampled = SampledTextureMemory();
    const auto headroom = ReportedBudget / (demandBudgetForTest() ? 16u : 8u);
    const std::uint64_t left = (512ull << 20u) + (1ull << 20u);
    usageBesideSampled = ReportedBudget > headroom + liveSampled + left ? ReportedBudget - headroom - liveSampled - left : 0u;
    context.memoryProperties2 = ReportSampledUse;
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    const auto before = StorageTextureCacheBudget(context);
    const auto grown = StorageTextureCacheBudget(context, before + bytes, true);
    Require(kept.expired(), "reclaiming sampled textures for a storage image did not release an idle kept texture");
    Require(TextureCacheUsage().sampledEntries == capacity, "reclaiming an idle kept texture for a storage image evicted main cache entries used in the current or previous present");
    Require(grown == before + bytes, "reclaiming an idle kept texture for a storage image grew the budget from " + std::to_string(before) + " to " + std::to_string(grown) + " instead of by its " + std::to_string(bytes) + " bytes");
    ClearCachedTextures(context.device);
}

void transientViewTests(const Context& context) {
    if (context.hostImportAlignment == 0) {
        std::puts("host imports unavailable: transient views of storage images not tested");
        return;
    }
    TransientTestCleanup cleanup{context.device};
    Block snapshots(context);
    Block views(context);
    if (HostImportFor(context, views.Surface(0), BlockBytes) == nullptr) {
        std::puts("host import of the texture block refused: transient views of storage images not tested");
        return;
    }
    ClearCachedTextures(context.device);
    Recorder::CountPresent();
    const auto bytes = Sampled(context, snapshots.Surface(0))->AllocationBytes();
    const auto capacity = static_cast<std::size_t>(Budget / bytes);
    Require(capacity >= 2u && capacity < Surfaces, "a snapshot of the 256 KiB surface holds " + std::to_string(bytes) + " bytes, which the test's 1 MiB budget does not fit as planned");
    ClearCachedTextures(context.device);
    Recorder::CountPresent();
    for (std::size_t surface = 0; surface < capacity; ++surface) Sampled(context, snapshots.Surface(surface));
    Recorder::CountPresent();
    for (std::size_t surface = 0; surface < capacity; ++surface) Sampled(context, snapshots.Surface(surface));
    const auto repackWords = Descriptor(views.Surface(0), Side, 43);
    std::weak_ptr<Texture> kept;
    std::weak_ptr<StorageTexture> source;
    {
        auto copy = CachedSampledTexture(context, repackWords);
        Require(copy != nullptr && copy->SharedStorageSource() != nullptr, "the repacked view of the storage image did not keep its source");
        Require(copy->AllocationBytes() != 0, "the repacked view allocated no copy image for the transient test");
        Require(!copy->Released(), "a repacked view refused by the full cache was not kept for its present");
        kept = copy;
        source = copy->SharedStorageSource();
    }
    Require(StorageImageCached(context, source.lock().get()), "the kept repacked view's source is not cached");
    for (std::size_t surface = 1; surface < Surfaces; ++surface) CachedStorageSurface(context, Resource(views.Surface(surface)));
    Require(!StorageImageCached(context, source.lock().get()), "storage images over the entry cap did not evict the kept view's source");
    Require(kept.expired(), "a kept sampled view held its evicted storage image until the next present");
    {
        auto second = CachedSampledTexture(context, repackWords);
        Require(second != nullptr && second->SharedStorageSource() != nullptr, "the second repacked view of the storage image did not keep its source");
        Require(!second->Released(), "the second repacked view refused by the full cache was not kept for its present");
        std::weak_ptr<Texture> secondKept = second;
        std::weak_ptr<StorageTexture> secondSource = second->SharedStorageSource();
        second.reset();
        Require(StorageImageCached(context, secondSource.lock().get()), "the second kept view's source is not cached");
        secondSource.lock()->SetCached(false);
        auto reused = CachedSampledTexture(context, repackWords);
        Require(reused != secondKept.lock(), "a kept sampled view whose storage source is uncached was reused");
        Require(secondKept.expired(), "the kept sampled view over the uncached storage source outlived its replacement");
        reused.reset();
        secondSource.reset();
    }
    ClearCachedTextures(context.device);
}

struct RecoveryProbe {
    PFN_vkGetDeviceProcAddr deviceProc = nullptr;
    std::unordered_set<VkDeviceMemory> live;
    std::size_t peak = 0;
    std::size_t limit = 0;
    std::size_t past = 0;
    bool unmatched = false;
    std::uint64_t released = 0;
    unsigned requests = 0;
    unsigned failures = 0;
    bool pressure = false;
};

RecoveryProbe recovery;

VkDeviceSize ReclaimForTest(VkDeviceSize bytes, bool newImage) {
    Require(newImage, "an image allocation did not identify itself to the recovery callback");
    ++recovery.requests;
    Require(ReleaseTextureCaches(bytes, false) == 0, "a buffer allocation was allowed to reclaim the cache held by image creation");
    const auto released = ReleaseTextureCaches(bytes, newImage);
    recovery.released += released;
    return released;
}

VKAPI_ATTR VkResult VKAPI_CALL AllocateForTest(VkDevice device, const VkMemoryAllocateInfo* info, const VkAllocationCallbacks* allocator, VkDeviceMemory* memory) {
    if (recovery.pressure && recovery.released == 0) {
        ++recovery.failures;
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    const auto result = reinterpret_cast<PFN_vkAllocateMemory>(recovery.deviceProc(device, "vkAllocateMemory"))(device, info, allocator, memory);
    if (result == VK_SUCCESS) {
        if (recovery.limit != 0 && recovery.live.size() >= recovery.limit) ++recovery.past;
        if (!recovery.live.insert(*memory).second) recovery.unmatched = true;
        recovery.peak = std::max(recovery.peak, recovery.live.size());
    }
    return result;
}

VKAPI_ATTR void VKAPI_CALL FreeForTest(VkDevice device, VkDeviceMemory memory, const VkAllocationCallbacks* allocator) {
    reinterpret_cast<PFN_vkFreeMemory>(recovery.deviceProc(device, "vkFreeMemory"))(device, memory, allocator);
    if (memory != VK_NULL_HANDLE && recovery.live.erase(memory) == 0) recovery.unmatched = true;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL RecoveryProc(VkDevice device, const char* name) {
    if (std::strcmp(name, "vkAllocateMemory") == 0) return reinterpret_cast<PFN_vkVoidFunction>(AllocateForTest);
    if (std::strcmp(name, "vkFreeMemory") == 0) return reinterpret_cast<PFN_vkVoidFunction>(FreeForTest);
    return recovery.deviceProc(device, name);
}

void CheckAllocationLimit(Context context) {
    recovery = RecoveryProbe{};
    recovery.deviceProc = context.deviceProc;
    context.deviceProc = RecoveryProc;
    context.limits.maxMemoryAllocationCount = 1;
    VkMemoryAllocateInfo info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    info.allocationSize = 4096;
    info.memoryTypeIndex = context.MemoryType(~0u, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VkDeviceMemory memory = VK_NULL_HANDLE;
    recovery.pressure = true;
    const auto failed = MemoryAccounting::Allocate(context, info, "failed allocation", &memory);
    recovery.pressure = false;
    Require(failed == VK_ERROR_OUT_OF_DEVICE_MEMORY && recovery.failures == 1, "the failed allocation did not reach the allocator");
    Check(MemoryAccounting::Allocate(context, info, "deferred allocation", &memory), "allocate deferred memory");
    auto deferred = context;
    deferred.deviceProc = DeferDestructionToIdle(context.device, context.deviceProc);
    MemoryAccounting::Free(deferred, memory);
    const auto limited = [&] { return MemoryAccounting::Allocate(context.Function<PFN_vkAllocateMemory>("vkAllocateMemory"), context.device, 1, info, &memory); };
    const auto result = limited();
    if (result == VK_SUCCESS) MemoryAccounting::Free(context, memory);
    Check(MemoryAccounting::Allocate(context, info, "past the limit", &memory), "allocate outside the pool at the limit");
    MemoryAccounting::Free(context, memory);
    DestroyDeferredObjects(context.device);
    Require(result == VK_ERROR_TOO_MANY_OBJECTS, "a queued free returned a Vulkan allocation slot before destruction");
    Check(limited(), "reuse a slot after deferred destruction");
    MemoryAccounting::Free(context, memory);
    Require(!recovery.unmatched && recovery.live.empty(), "deferred destruction left unmatched Vulkan allocations or frees");
}

void RunAllocationLimit(Context context) {
    constexpr std::uint32_t limit = 8;
    recovery = RecoveryProbe{};
    recovery.deviceProc = context.deviceProc;
    context.deviceProc = RecoveryProc;
    context.limits.maxMemoryAllocationCount = limit;
    context.cacheReclaim = ReleaseTextureCaches;
    context.bufferPool.reset();
    Block block(context);
    std::memset(reinterpret_cast<void*>(block.Surface(1)), 0x37, SurfaceBytes);
    const auto held = Sampled(context, block.Surface(0));
    Require(held->AllocationBytes() != 0, "the held snapshot owns no memory");
    const auto before = recovery.live;
    ClearCachedTextures(context.device);
    Require(held->Released() && recovery.live == before, "eviction freed a snapshot still held outside the cache");
    const auto pinned = Sampled(context, block.Surface(1));
    const std::weak_ptr<Texture> oldest = Sampled(context, block.Surface(2));
    for (std::size_t i = 3; i < Surfaces; ++i)
        Sampled(context, block.Surface(i));
    Require(recovery.peak <= limit, "vkAllocateMemory reached " + std::to_string(recovery.peak) + " live allocations under a limit of " + std::to_string(limit));
    Require(oldest.expired(), "allocation pressure did not reclaim the idle snapshot");
    const auto texels = FetchTexels(context, *pinned, Side);
    Require(std::all_of(texels.begin(), texels.end(), [](auto value) { return value == 0x37373737u; }), "allocation pressure changed the pinned snapshot");
    Require(recovery.peak <= limit, "reading the pinned snapshot exceeded the allocation limit");
    std::printf("sampled allocation limit %u, peak %zu live Vulkan allocations\n", limit, recovery.peak);
}

void RunPinnedAllocationLimit(Context context) {
    constexpr std::uint32_t limit = 8;
    static_assert(Surfaces > limit);
    recovery = RecoveryProbe{};
    recovery.limit = limit;
    recovery.deviceProc = context.deviceProc;
    context.deviceProc = RecoveryProc;
    context.limits.maxMemoryAllocationCount = limit;
    context.cacheReclaim = ReleaseTextureCaches;
    context.bufferPool.reset();
    Block block(context);
    std::vector<std::shared_ptr<Texture>> pinned;
    for (std::size_t i = 0; i < Surfaces; ++i) {
        std::memset(reinterpret_cast<void*>(block.Surface(i)), static_cast<int>(i + 1), SurfaceBytes);
        pinned.push_back(Sampled(context, block.Surface(i)));
    }
    Require(recovery.live.size() > limit, "the pinned snapshots did not pass the allocation limit");
    for (std::size_t i = 0; i < Surfaces; ++i) {
        const auto expected = static_cast<std::uint32_t>(i + 1) * 0x01010101u;
        const auto texels = FetchTexels(context, *pinned[i], Side);
        Require(std::all_of(texels.begin(), texels.end(), [&](auto value) { return value == expected; }), "a snapshot pinned past the allocation limit has wrong texels");
    }
    const auto peak = recovery.peak;
    pinned.clear();
    ClearCachedTextures(context.device);
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    recovery.past = 0;
    for (std::size_t i = 0; i < Surfaces; ++i) Sampled(context, block.Surface(i));
    Require(recovery.past == 0, "the allocation limit was not applied again after the pinned snapshots were released: " + std::to_string(recovery.past) + " allocations past it");
    std::printf("pinned allocation limit %u, peak %zu live Vulkan allocations while pinned\n", limit, peak);
}

void RunPresentedAllocationLimit(Context context) {
    constexpr std::uint32_t limit = 8;
    constexpr unsigned presents = 4;
    static_assert(Surfaces > limit);
    recovery = RecoveryProbe{};
    recovery.limit = limit;
    recovery.deviceProc = context.deviceProc;
    context.deviceProc = RecoveryProc;
    context.limits.maxMemoryAllocationCount = limit;
    context.cacheReclaim = ReleaseTextureCaches;
    context.bufferPool.reset();
    Block block(context);
    std::vector<std::weak_ptr<Texture>> used(Surfaces);
    for (unsigned present = 0; present < presents; ++present) {
        Recorder::CountPresent();
        for (std::size_t i = 0; i < Surfaces; ++i) {
            const auto texture = Sampled(context, block.Surface(i));
            Require(present == 0 || used[i].lock() == texture, "a texture used in every present was created again at the allocation limit");
            used[i] = texture;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
    }
    Require(recovery.past != 0, "the working set did not pass the allocation limit");
    for (unsigned present = 0; present < 3; ++present) Recorder::CountPresent();
    recovery.past = 0;
    Sampled(context, block.Surface(0), Side / 2u);
    Require(std::any_of(used.begin(), used.end(), [](const auto& texture) { return texture.expired(); }), "textures unused for two presents were kept at the allocation limit");
    Require(recovery.past == 0, "an allocation went past the limit although older textures were idle");
    std::printf("presented allocation limit %u, peak %zu live Vulkan allocations over %u presents\n", limit, recovery.peak, presents);
}

void recoveryTests(Context context, const std::string& mode) {
    recovery = RecoveryProbe{};
    recovery.deviceProc = context.deviceProc;
    context.deviceProc = RecoveryProc;
    context.cacheReclaim = ReclaimForTest;
    context.bufferPool.reset();
    Block block(context);
    const bool storage = mode == "recover-storage";
    if (storage) {
        auto oldest = CachedStorageSurface(context, Resource(block.Surface(0)));
        const auto allocated = oldest->AllocationBytes();
        std::weak_ptr<StorageTexture> released = oldest;
        oldest.reset();
        auto pending = CachedStorageSurface(context, Resource(block.Surface(1)));
        pending->MarkDirty();
        recovery.pressure = true;
        auto made = CachedStorageSurface(context, Resource(block.Surface(2)));
        recovery.pressure = false;
        Require(made != nullptr && released.expired(), "storage allocation recovery did not release its own oldest clean image");
        Require(pending->Dirty() && StorageImageCached(context, pending.get()), "storage allocation recovery changed an image with pending results");
        Require(recovery.released == allocated, "storage allocation recovery counted memory still held by its caller");
        pending->Flush();
        Require(!pending->Dirty(), "pending storage results could not be stored after memory recovery");
    } else if (mode == "recover-sampled") {
        auto oldest = Sampled(context, block.Surface(0));
        Require(!oldest->ViewsStorageImage(), "the sampled recovery fixture needs a snapshot allocation");
        const auto allocated = oldest->AllocationBytes();
        std::weak_ptr<Texture> released = oldest;
        oldest.reset();
        auto held = Sampled(context, block.Surface(1));
        recovery.pressure = true;
        auto made = Sampled(context, block.Surface(2));
        recovery.pressure = false;
        Require(made != nullptr && released.expired(), "sampled allocation recovery did not release its own oldest unused texture");
        Require(Sampled(context, block.Surface(1)) == held, "sampled allocation recovery removed a texture still held by its caller");
        Require(recovery.released == allocated, "sampled allocation recovery counted memory still held by its caller");
        Require(recovery.requests == 1 && recovery.failures >= 1 && recovery.failures <= 2, "image allocation recovery was skipped or retried without a bound");
        held.reset();
        made.reset();
        ClearCachedTextures(context.device);
        SharedResourceCache().Clear();
        PlaceholderImages placeholders(context);
        context.placeholderImages = &placeholders;
        TextureCache textures(context);
        context.textureCache = &textures;
        try {
            auto pinned = ImageResources(context, block, 0, 1, true);
            Require(pinned->SampledTextures().size() == 1 && !pinned->SampledTextures().front()->ViewsStorageImage(), "the resource-cache recovery fixture does not hold a sampled snapshot");
            const auto pinnedBytes = pinned->SampledTextures().front()->AllocationBytes();
            const std::weak_ptr<Texture> pinnedTexture = pinned->SampledTextures().front();
            const std::weak_ptr<ShaderResources> pinnedSet = pinned;
            SharedResourceCache().Insert({1}, pinned);
            Require(SharedResourceCache().Find({1}) == pinned, "the resource cache rejected the sampled descriptor set before recovery");
            pinned.reset();
            auto callerHeld = Sampled(context, block.Surface(1));
            recovery.released = 0;
            recovery.requests = 0;
            recovery.failures = 0;
            recovery.pressure = true;
            auto recovered = Sampled(context, block.Surface(2));
            recovery.pressure = false;
            Require(recovered != nullptr && pinnedSet.expired() && pinnedTexture.expired(), "sampled allocation recovery did not reclaim a texture pinned only by the resource cache");
            Require(Sampled(context, block.Surface(1)) == callerHeld, "sampled allocation recovery removed a direct caller-held texture while reclaiming resource-cache entries");
            Require(recovery.released == pinnedBytes, "sampled allocation recovery did not count the reclaimed resource-cache texture memory");
            Require(recovery.requests == 1 && recovery.failures >= 1 && recovery.failures <= 2, "image allocation recovery was skipped or retried without a bound");
            callerHeld.reset();
            recovered.reset();
            ClearCachedTextures(context.device);
            SharedResourceCache().Clear();
            auto releasedPinned = ImageResources(context, block, 0, 1, true);
            const auto releasedBytes = releasedPinned->SampledTextures().front()->AllocationBytes();
            const std::weak_ptr<Texture> releasedTexture = releasedPinned->SampledTextures().front();
            const std::weak_ptr<ShaderResources> releasedSet = releasedPinned;
            SharedResourceCache().Insert({2}, releasedPinned);
            releasedPinned.reset();
            ClearCachedTextures(context.device);
            Require(!releasedTexture.expired() && releasedTexture.lock()->Released(), "the resource cache did not keep the released texture pinned before recovery");
            const auto droppedBytes = ReleaseTextureCaches(releasedBytes, true);
            Require(releasedSet.expired() && releasedTexture.expired(), "ReleaseTextureCaches did not drop a released texture pinned by the resource cache");
            Require(droppedBytes == releasedBytes, "ReleaseTextureCaches did not count memory freed by dropping released resource-cache entries");
        } catch (...) {
            SharedResourceCache().Clear();
            ClearCachedTextures(context.device);
            throw;
        }
        SharedResourceCache().Clear();
        ClearCachedTextures(context.device);
    } else {
        const bool srgb = mode == "recover-srgb";
        if (srgb) {
            context.srgbDecodeFormats = SrgbDecodeFormats(context.formatProperties, context.physical);
            context.srgbCopyFormats = SrgbCopyFormats(context.formatProperties, context.physical, context.srgbDecodeFormats);
            Require(SrgbExpandsToRgba8(context, 128u), "the device cannot serve the sRGB expansion copy fixture");
        }
        auto oldest = Sampled(context, block.Surface(0));
        Require(!oldest->ViewsStorageImage(), "the sampled recovery fixture needs a snapshot allocation");
        const auto allocated = oldest->AllocationBytes();
        std::weak_ptr<Texture> released = oldest;
        oldest.reset();
        auto held = Sampled(context, block.Surface(1));
        const auto side = srgb ? 1024u : 512u;
        const auto format = srgb ? 128u : 43u;
        const auto sourceWords = Descriptor(block.Surface(4), side, format);
        const auto sourceResource = DecodeTextureResource(sourceWords);
        auto source = CachedStorageSurface(context, sourceResource);
        source->MarkDirty();
        if (srgb) {
            Require(Texture::CanSrgbExpandFrom(context, *source, sourceResource), "the storage surface cannot serve an sRGB expansion copy");
        } else {
            Require(Texture::CanRepackCopyFrom(*source, sourceResource), "the storage surface cannot serve a repacked copy");
        }
        const auto sampledBefore = TextureCacheUsage().sampledBytes;
        recovery.pressure = true;
        auto made = CachedSampledTexture(context, sourceWords);
        recovery.pressure = false;
        Require(made != nullptr && made->SharedStorageSource() == source, "sampled copy allocation recovery did not serve the pending storage image");
        Require(released.expired(), "sampled copy allocation recovery did not release its own oldest unused texture");
        Require(source->Dirty() && StorageImageCached(context, source.get()), "sampled copy allocation recovery changed or evicted an image with pending results");
        Require(!held->Released() && held.use_count() == 2, "sampled copy allocation recovery removed a texture still held by its caller");
        const auto copyBytes = made->AllocationBytes();
        const auto sampledAfter = TextureCacheUsage().sampledBytes;
        Require(copyBytes != 0 && sampledAfter == sampledBefore - allocated + copyBytes,
                "sampled copy allocation is missing from the cache budget: " + std::to_string(copyBytes) + " copy bytes, " + std::to_string(sampledAfter) + " accounted bytes");
        const auto refreshed = Sampled(context, block.Surface(1));
        Require(refreshed != nullptr && (refreshed == held || refreshed->ViewsStorageImage()), "sampled copy cache refresh did not serve the surface");
        Require(recovery.released == allocated, "sampled copy allocation recovery counted memory still held by its caller");
        source->Flush();
        Require(!source->Dirty(), "pending storage results could not be stored after memory recovery");
    }
    Require(recovery.requests == 1 && recovery.failures >= 1 && recovery.failures <= 2, "image allocation recovery was skipped or retried without a bound");
    const char* label = storage ? "storage" : mode == "recover-srgb" ? "sRGB" : mode == "recover-repack" ? "repacked" : "sampled";
    std::printf("%s image allocation recovered after %u injected failures: %llu bytes released\n", label, recovery.failures, static_cast<unsigned long long>(recovery.released));
}

}

ShaderRecompiler::RecompileResult StorageProgram(std::uint64_t address) {
    ShaderRecompiler::DescriptorBinding binding{};
    binding.kind = ShaderRecompiler::DescriptorKind::StorageImage;
    binding.role = ShaderRecompiler::DescriptorRole::GuestImages;
    binding.descriptorSet = 0;
    binding.binding = ShaderRecompiler::RuntimeAbi::FirstStorageImageBinding + PlaceholderDimensionsPerClass + 2u;
    binding.count = 1;
    binding.imageShape = ShaderRecompiler::DescriptorImageShape::Image2D;
    binding.imageWritten.assign(1, false);
    binding.imageSamplers.assign(1, 0u);
    const auto words = Descriptor(address);
    binding.guestDescriptor.assign(words.begin(), words.end());
    ShaderRecompiler::RecompileResult program;
    program.bindings.push_back(std::move(binding));
    return program;
}

void collectRefusalTests(Context context) {
    PlaceholderImages placeholders(context);
    context.placeholderImages = &placeholders;
    TextureCache textures(context);
    context.textureCache = &textures;
    constexpr std::size_t PageBytes = 4096;
    constexpr auto collect = static_cast<std::size_t>(ShaderResources::FastFail::Collect);
    const bool extended = !RuntimeSwitches::Set(RuntimeSwitch::NoExtendedFastProofs);
    const auto partialPath = extended ? ShaderResources::ProofPath::Fast : ShaderResources::ProofPath::Full;
    PartialSurface surface(context);
    surface.Commit(0, SurfaceBytes - PageBytes, 0x5a);
    ClearCachedTextures(context.device);
    const auto program = SampledProgram(surface.Address());
    const CompiledShader shader{ShaderRecompiler::ShaderStage::Compute, &program, 0};
    auto sampled = std::make_shared<ShaderResources>(context, shader);
    Require(sampled->Reusable() && sampled->SampledTextures().size() == 1, "the template over the partial surface is not reusable");
    ShaderResources::ProofReport report{};
    Require(sampled->Revalidate(shader, &report), "a template over a surface with an uncommitted page did not prove current");
    Require(report.path == partialPath, extended ? "a template over a surface with an uncommitted page did not take the fast proof over its committed pages" : "a template over a surface with an uncommitted page took the fast proof with the extended fast proofs off");
    const auto before = ShaderResources::CollectRefusalCounts();
    const auto walksBefore = ShaderResources::FullWalkNanoseconds();
    Require(sampled->Revalidate(shader, &report) && report.path == partialPath, "the second proof over the uncommitted page took the wrong path");
    Require(sampled->Revalidate(shader, &report) && report.path == partialPath, "the third proof over the uncommitted page took the wrong path");
    const auto after = ShaderResources::CollectRefusalCounts();
    const auto walksAfter = ShaderResources::FullWalkNanoseconds();
    const std::uint64_t refusals = extended ? 0u : 2u;
    Require(after.sampled - before.sampled == refusals, "the collect refusals of a sampled surface over an uncommitted page were miscounted");
    Require(after.uncommitted - before.uncommitted == refusals, "collect refusals over an uncommitted page were not counted as uncommitted");
    Require(after.storage == before.storage && after.unwatched == before.unwatched && after.other == before.other, "a sampled surface's collect refusal was counted under another kind or cause");
    Require(after.surfaces == (extended ? 0u : 1u) && after.bytes == (extended ? 0u : SurfaceBytes), "the refusals of one surface were not counted as one surface of its bytes");
    Require(extended ? walksAfter[collect] == walksBefore[collect] : walksAfter[collect] > walksBefore[collect], "the full walks after a collect refusal were mistimed");
    const auto storageProgram = StorageProgram(surface.Address());
    const CompiledShader storageShader{ShaderRecompiler::ShaderStage::Compute, &storageProgram, 0};
    auto storage = std::make_shared<ShaderResources>(context, storageShader);
    Require(storage->Reusable() && storage->StorageImages().size() == 1, "the storage template over the partial surface is not reusable");
    Require(storage->Revalidate(storageShader, &report) && report.path == ShaderResources::ProofPath::Full, "a storage template over a surface with an uncommitted page did not take the full walk");
    const auto withStorage = ShaderResources::CollectRefusalCounts();
    Require(withStorage.storage - after.storage == 1 && withStorage.sampled == after.sampled, "a storage image's collect refusal was not counted as a storage one");
    Require(withStorage.uncommitted - after.uncommitted == 1, "a storage image's collect refusal over an uncommitted page was not counted as uncommitted");
    Require(withStorage.surfaces == 1 && withStorage.bytes == SurfaceBytes, "a storage refusal of the same surface was counted as another surface");
    Block block(context);
    const auto hostProgram = SampledProgram(block.Surface(0));
    const CompiledShader hostShader{ShaderRecompiler::ShaderStage::Compute, &hostProgram, 0};
    auto hosted = std::make_shared<ShaderResources>(context, hostShader);
    Require(hosted->Reusable() && hosted->SampledTextures().size() == 1, "the template over the host-allocated surface is not reusable");
    Require(hosted->Revalidate(hostShader, &report) && report.path == ShaderResources::ProofPath::Full, "a template over a host-allocated surface did not take the full walk");
    const auto outside = ShaderResources::CollectRefusalCounts();
    Require(outside.sampled - withStorage.sampled == 1 && outside.unwatched - withStorage.unwatched == 1, "a host-allocated surface's collect refusal was not counted as unwatched");
    Require(outside.uncommitted == withStorage.uncommitted && outside.other == withStorage.other, "a host-allocated surface's collect refusal was counted under another cause");
    Require(outside.surfaces == 2 && outside.bytes == 2 * SurfaceBytes, "the host-allocated surface was not counted as a second surface");
    hosted.reset();
    surface.Commit(SurfaceBytes - PageBytes, PageBytes, 0);
    const auto committed = ShaderResources::CollectRefusalCounts();
    Require(sampled->Revalidate(shader, &report), "the template did not prove current once the page was committed");
    Require(storage->Revalidate(storageShader, &report), "the storage template did not prove current once the page was committed");
    const auto final = ShaderResources::CollectRefusalCounts();
    Require(final.sampled == committed.sampled && final.storage == committed.storage, "a proof over a committed surface counted a collect refusal");
    sampled.reset();
    storage.reset();
    ClearCachedTextures(context.device);
    if (extended) {
        const auto beforeWrite = ShaderResources::CollectRefusalCounts();
        PartialSurface written(context);
        written.Commit(0, SurfaceBytes - PageBytes, 0x21);
        const auto writtenProgram = SampledProgram(written.Address());
        const CompiledShader writtenShader{ShaderRecompiler::ShaderStage::Compute, &writtenProgram, 0};
        auto overWritten = std::make_shared<ShaderResources>(context, writtenShader);
        Require(overWritten->Revalidate(writtenShader, &report) && report.path == ShaderResources::ProofPath::Fast, "a second template over a surface with an uncommitted page did not take the fast proof over its committed pages");
        std::memset(reinterpret_cast<void*>(written.Address()), 0x22, PageBytes);
        Require(!overWritten->Revalidate(writtenShader, &report), "a template over a surface whose committed pages were written still proved current");
        Require(report.path == ShaderResources::ProofPath::Full, "a template over a surface whose committed pages were written was not left to the full walk");
        auto rebuilt = std::make_shared<ShaderResources>(context, writtenShader);
        Require(rebuilt->SampledTextures().size() == 1 && rebuilt->SampledTextures().front() != overWritten->SampledTextures().front(), "the template rebuilt after a write into the committed pages bound the old snapshot");
        Require(rebuilt->Revalidate(writtenShader, &report) && report.path == ShaderResources::ProofPath::Fast, "the template rebuilt after a write into the committed pages did not take the fast proof");
        overWritten.reset();
        rebuilt.reset();
        const auto afterWrite = ShaderResources::CollectRefusalCounts();
        Require(afterWrite.sampled == beforeWrite.sampled && afterWrite.surfaces == beforeWrite.surfaces, "a write into the committed pages of a surface with an uncommitted page was counted as a collect refusal instead of a change");
    }
    std::puts("collect refusal counters passed");
}

bool pendingFailCountTests(Context context) {
    PlaceholderImages placeholders(context);
    context.placeholderImages = &placeholders;
    TextureCache textures(context);
    context.textureCache = &textures;
    constexpr int Rounds = 3;
    constexpr std::uint32_t ForeignSide = 16;
    if (context.hostImportAlignment == 0) {
        Require(std::getenv("ANYPS5_REQUIRE_VULKAN") == nullptr, "the pending fast-fail count test requires host imports");
        std::puts("skipped, host imports are unavailable");
        return false;
    }
    constexpr std::size_t ImportBytes = std::max<std::size_t>(SurfaceBytes, 0x100000);
    WatchedSurface surface(context, ImportBytes);
    ClearCachedTextures(context.device);
    if (HostImportFor(context, surface.Address(), ImportBytes) == nullptr) {
        Require(std::getenv("ANYPS5_REQUIRE_VULKAN") == nullptr, "the host import of the watched surface was refused");
        std::puts("skipped, host imports are unavailable");
        return false;
    }
    if (!AgcDriver::GuestMemory::Watched(surface.Address(), ImportBytes)) {
        std::puts("skipped, the host import of the surface left the write watch (on Linux APS5_WRITE_WATCH_IMPORTS=watch keeps it; on Windows the import write-protection probe decides)");
        return false;
    }
    const auto program = SampledProgram(surface.Address());
    const CompiledShader shader{ShaderRecompiler::ShaderStage::Compute, &program, 0};
    auto sampled = std::make_shared<ShaderResources>(context, shader);
    Require(sampled->Reusable() && sampled->SampledTextures().size() == 1 && sampled->SampledTextures().front()->ViewsStorageImage(), "the template over the imported surface does not bind a view of its storage image");
    ShaderResources::ProofReport report{};
    Require(sampled->Revalidate(shader, &report), "the template over the imported surface did not prove current");
    auto foreign = CachedStorageSurface(context, Resource(surface.Address(), ForeignSide));
    Require(foreign != nullptr && foreign.get() != sampled->SampledTextures().front()->StorageSource(), "no foreign storage image over the sampled surface");
    for (int round = 0; round < Rounds; ++round) {
        foreign->MarkDirty();
        const auto before = ShaderResources::PendingFailCounts();
        static_cast<void>(sampled->Revalidate(shader, &report));
        const auto after = ShaderResources::PendingFailCounts();
        std::printf("round %d: pending foreign +%llu, snapshot +%llu, T1 eligible +%llu\n", round, static_cast<unsigned long long>(after.foreign - before.foreign), static_cast<unsigned long long>(after.snapshot - before.snapshot), static_cast<unsigned long long>(after.t1Eligible - before.t1Eligible));
        Require(after.foreign - before.foreign == 1, "a proof over a foreign storage image with pending results did not count one foreign pending fast-fail");
        Require(after.t1Eligible - before.t1Eligible == 1, "a proof over a foreign storage image with pending results did not count one T1-eligible pending fast-fail");
        Require(after.snapshot == before.snapshot, "a proof over a foreign storage image counted a snapshot pending fast-fail");
    }
    foreign->Flush();
    foreign.reset();
    sampled.reset();
    ClearCachedTextures(context.device);
    std::puts("pending fast-fail counters passed");
    return true;
}

constexpr std::uint64_t JoinWindow = 1ull << 20u;
constexpr std::size_t SplitHeadBytes = JoinWindow / 2u;
constexpr std::size_t SplitTailBytes = 4u * JoinWindow;
constexpr std::size_t SplitBytes = 2u * SplitHeadBytes + SplitTailBytes;
constexpr std::size_t SplitSurfaceOffset = SplitHeadBytes / 2u;
constexpr std::uint32_t SplitSide = 1024;
constexpr std::uint32_t SplitViewSide = 512;

class SplitSurface {
public:
    explicit SplitSurface(const Context& context) : context(context) {
#ifdef _WIN32
        reserved = VirtualAlloc(nullptr, SplitBytes + JoinWindow, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(reserved != nullptr, "cannot allocate the split surface");
        base = (reinterpret_cast<std::uintptr_t>(reserved) + JoinWindow - 1u) & ~(JoinWindow - 1u);
#else
        reserved = std::aligned_alloc(JoinWindow, SplitBytes);
        Require(reserved != nullptr, "cannot allocate the split surface");
        base = reinterpret_cast<std::uintptr_t>(reserved);
#endif
        std::memset(reinterpret_cast<void*>(base), 0x5a, SplitBytes);
        for (const auto& [offset, bytes] : Pieces()) GuestAllocations::Mutation().Add(reinterpret_cast<void*>(base + offset), bytes, true, true, true);
    }

    ~SplitSurface() {
        ClearCachedTextures(context.device);
        for (const auto& [offset, bytes] : Pieces()) GuestAllocations::Mutation().Remove(reinterpret_cast<void*>(base + offset));
        HostImportFor(context, base, SplitBytes);
#ifdef _WIN32
        VirtualFree(reserved, 0, MEM_RELEASE);
#else
        std::free(reserved);
#endif
    }

    SplitSurface(const SplitSurface&) = delete;
    SplitSurface& operator=(const SplitSurface&) = delete;

    std::uint64_t Base() const { return base; }
    std::uint64_t Tail() const { return base + 2u * SplitHeadBytes; }
    std::uint64_t Surface() const { return base + SplitSurfaceOffset; }

private:
    static std::array<std::pair<std::size_t, std::size_t>, 3> Pieces() { return {{{0u, SplitHeadBytes}, {SplitHeadBytes, SplitHeadBytes}, {2u * SplitHeadBytes, SplitTailBytes}}}; }

    const Context& context;
    void* reserved = nullptr;
    std::uintptr_t base = 0;
};

bool surfaceImportTests(Context context) {
    if (context.hostImportAlignment == 0 || JoinWindow % context.hostImportAlignment != 0 || SplitSurfaceOffset % context.hostImportAlignment != 0) {
        Require(std::getenv("ANYPS5_REQUIRE_VULKAN") == nullptr, "the sampled surface import test requires host imports");
        std::puts("skipped, host imports are unavailable");
        return false;
    }
    const bool importing = std::getenv("APS5_NO_SAMPLED_SURFACE_IMPORT") == nullptr && std::getenv("APS5_NO_SAMPLED_FROM_STORAGE") == nullptr;
    const bool segmented = std::getenv("APS5_NO_IMPORT_SEGMENT_VIEWS") == nullptr && std::getenv("APS5_NO_SAMPLED_FROM_STORAGE") == nullptr;
    const auto surfaceBytes = DescribeSurface(Resource(JoinWindow, SplitSide)).guestBytes;
    const auto viewBytes = DescribeSurface(Resource(JoinWindow, SplitViewSide)).guestBytes;
    Require(SplitSurfaceOffset + surfaceBytes <= SplitBytes && SplitSurfaceOffset + surfaceBytes > 2u * SplitHeadBytes, "the split surface does not end inside the tail allocation");
    Require(SplitSurfaceOffset + viewBytes > 2u * SplitHeadBytes && SplitBytes > viewBytes + 2u * JoinWindow, "the short view does not reach the tail allocation or its allocation run is not longer than two join windows past it");
    SetHostImportWindow(JoinWindow);
    struct WindowReset {
        ~WindowReset() { SetHostImportWindow(0); }
    } windowReset;
    const auto joinedOverSurface = [&](const SplitSurface& split) {
        const auto* entry = ExistingHostImportFor(context, split.Surface(), static_cast<std::size_t>(surfaceBytes));
        return entry != nullptr && entry->joined && entry->base == split.Base() && entry->bytes == SplitBytes && entry->ranges.size() == 3u;
    };
    {
        SplitSurface split(context);
        ClearCachedTextures(context.device);
        auto snapshot = Sampled(context, split.Surface(), SplitSide);
        Require(snapshot != nullptr && !snapshot->ViewsStorageImage(), "a split surface without a GPU write or an import over it was not sampled through a snapshot");
        Require(!HostImportOverlaps(context, split.Surface(), static_cast<std::size_t>(surfaceBytes)), "sampling a split surface without a GPU write or an import over it imported some of it");
        snapshot.reset();
        Require(HostImportFor(context, split.Tail(), 16) != nullptr, "the tail allocation of the split surface was not imported");
        Require(HostImportOverlaps(context, split.Surface(), static_cast<std::size_t>(surfaceBytes)) && !HostImportCovers(context, split.Surface(), static_cast<std::size_t>(surfaceBytes)), "the tail import does not cover part of the split surface only");
        ClearCachedTextures(context.device);
        auto view = Sampled(context, split.Surface(), SplitViewSide);
        Require(view != nullptr && !view->ViewsStorageImage() && !HostImportCovers(context, split.Surface(), static_cast<std::size_t>(viewBytes)), "a short view whose allocation run is more than two join windows longer was imported");
        view.reset();
        ClearCachedTextures(context.device);
        auto whole = Sampled(context, split.Surface(), SplitSide);
        Require(whole != nullptr, "the partly imported split surface was not sampled");
        if (importing) {
            Require(whole->ViewsStorageImage(), "a split surface that an import partly covers is not a view of its storage image");
            Require(joinedOverSurface(split), "a split surface that an import partly covers was not imported as one joined run of its three allocations");
            whole.reset();
            ClearCachedTextures(context.device);
            view = Sampled(context, split.Surface(), SplitViewSide);
            Require(view != nullptr && view->ViewsStorageImage(), "a short view inside the joined import is not a view of its storage image");
        } else {
            Require(!whole->ViewsStorageImage() && !HostImportCovers(context, split.Surface(), static_cast<std::size_t>(surfaceBytes)), "a split surface was imported with the sampled surface import off");
        }
    }
    ClearCachedTextures(context.device);
    {
        SplitSurface split(context);
        Recorder recorder(context);
        recorder.Activate();
        recorder.Commands();
        recorder.NotePendingWrite(split.Surface(), static_cast<std::size_t>(surfaceBytes));
        Require(Recorder::SnapshotWriteOverlaps(split.Surface(), static_cast<std::size_t>(surfaceBytes)), "the recorded write over the split surface is not pending");
        Require(!HostImportOverlaps(context, split.Surface(), static_cast<std::size_t>(surfaceBytes)), "the second split surface started with an import over it");
        ClearCachedTextures(context.device);
        auto written = Sampled(context, split.Surface(), SplitSide);
        Require(written != nullptr, "the split surface with a pending write was not sampled");
        if (importing) Require(written->ViewsStorageImage() && joinedOverSurface(split), "a split surface with a pending GPU write was not imported as one joined run and viewed through its storage image");
        else Require(!written->ViewsStorageImage() && !HostImportCovers(context, split.Surface(), static_cast<std::size_t>(surfaceBytes)), "a split surface with a pending GPU write was imported with the sampled surface import off");
        written.reset();
        recorder.Sync();
        ClearCachedTextures(context.device);
    }
    ClearCachedTextures(context.device);
    {
        SplitSurface split(context);
        Recorder recorder(context);
        recorder.Activate();
        const auto commands = recorder.Commands();
        const auto surfaceEnd = split.Surface() + surfaceBytes;
        const std::array<std::uint64_t, 4> bounds{split.Surface(), split.Base() + SplitHeadBytes, split.Tail(), surfaceEnd};
        constexpr std::array<std::uint32_t, 3> patterns{0x11d1e1f1u, 0x22d2e2f2u, 0x33d3e3f3u};
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        for (std::size_t piece = 0; piece < patterns.size(); ++piece) {
            const auto begin = bounds[piece];
            const auto bytes = static_cast<std::size_t>(bounds[piece + 1u] - begin);
            const auto* import = HostImportFor(context, begin, bytes);
            Require(import != nullptr && import->base <= begin && import->base + import->bytes >= begin + bytes, "the part of the split surface in allocation " + std::to_string(piece) + " was not imported for the GPU producer");
            context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(commands, import->buffer, HostImportOffset(*import, begin), bytes, patterns[piece]);
            AgcDriver::GuestMemory::MarkWritten(begin, bytes);
            recorder.NotePendingWrite(begin, bytes);
        }
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_READ_BIT);
        Require(Recorder::SnapshotWriteOverlaps(split.Surface(), static_cast<std::size_t>(surfaceBytes)), "the GPU producer's writes over the split surface are not pending");
        Require(!HostImportCovers(context, split.Surface(), static_cast<std::size_t>(surfaceBytes)), "the GPU producer's imports cover the whole split surface before it is sampled");
        ClearCachedTextures(context.device);
        auto produced = Sampled(context, split.Surface(), SplitSide);
        Require(produced != nullptr, "the split surface the GPU wrote was not sampled");
        if (segmented) Require(produced->ViewsStorageImage() && !joinedOverSurface(split) && HostImportSegmentsCover(context, split.Surface(), static_cast<std::size_t>(surfaceBytes)), "a split surface the GPU wrote through its allocations' imports was not viewed through its storage image over those imports, without a joined import");
        else if (importing) Require(produced->ViewsStorageImage() && joinedOverSurface(split), "a split surface the GPU wrote through its allocations' imports was not imported as one joined run and viewed through its storage image");
        else Require(!produced->ViewsStorageImage(), "a split surface the GPU wrote was viewed through a storage image with the sampled surface import off");
        recorder.Sync();
        const auto texels = FetchTexels(context, *produced, SplitSide);
        const ColorTargetLayout layout(SplitSide, SplitSide, ColorTileMode::RenderTarget);
        Require(layout.Bytes() == surfaceBytes, "the R_X layout of the split surface does not take its guest bytes");
        std::array<std::size_t, 3> sampled{};
        for (std::uint32_t y = 0; y < SplitSide; ++y) {
            for (std::uint32_t x = 0; x < SplitSide; ++x) {
                const auto address = split.Surface() + layout.Offset(x, y);
                const auto piece = static_cast<std::size_t>(std::upper_bound(bounds.begin() + 1, bounds.end(), address) - bounds.begin() - 1);
                const auto texel = texels[std::size_t{y} * SplitSide + x];
                if (texel != patterns[piece]) {
                    char text[192];
                    std::snprintf(text, sizeof(text), "texel (%u, %u) at guest offset 0x%llx in allocation %zu sampled 0x%08x, not the 0x%08x the GPU wrote there", x, y, static_cast<unsigned long long>(address - split.Base()), piece, texel, patterns[piece]);
                    Require(false, std::string(segmented ? "through the import segments, " : importing ? "through the joined import, " : "through the snapshot, ") + text);
                }
                ++sampled[piece];
            }
        }
        for (std::size_t piece = 0; piece < patterns.size(); ++piece) Require(sampled[piece] == static_cast<std::size_t>(bounds[piece + 1u] - bounds[piece]) / sizeof(std::uint32_t), "the split surface's texels do not cover allocation " + std::to_string(piece) + " exactly");
        produced.reset();
        ClearCachedTextures(context.device);
    }
    std::puts(importing ? "sampled surface import: split surfaces imported whole from a partial import and from a pending write, short view refused, GPU-written texels sampled through the joined import" : "sampled surface import off: split surfaces stayed snapshots, GPU-written texels sampled through the snapshot");
    return true;
}

std::uint64_t FullSampledLookups() {
    const auto& counts = ThreadLookupOutcomes().counts;
    std::uint64_t total = 0;
    for (const auto kind : {LookupOutcomes::SampledFast, LookupOutcomes::SampledFastMiss, LookupOutcomes::SampledHitView, LookupOutcomes::SampledHitClearedView, LookupOutcomes::SampledHitSnapshot, LookupOutcomes::SampledMadeView, LookupOutcomes::SampledMadeSnapshot}) total += counts[kind];
    return total;
}

void lookupMemoProofTests(const Context& context, const std::string& mode) {
    Require(LookupOutcomes::Profiled(), "the lookup memo proof tests count full lookups through APS5_PROFILE_DRAW, which is not set");
    const bool memoOn = !RuntimeSwitches::Set(RuntimeSwitch::NoSampledLookupMemo);
    std::vector<std::unique_ptr<WatchedSurface>> surfaces;
    for (std::size_t surface = 0; surface < 6u; ++surface) surfaces.push_back(std::make_unique<WatchedSurface>(context));
    ClearCachedTextures(context.device);
    Recorder::CountPresent();
    const auto served = [&](std::uint64_t address, std::uint32_t side = Side) {
        const auto before = FullSampledLookups();
        auto texture = Sampled(context, address, side);
        Require(texture != nullptr, "a sampled lookup of a write-watched surface returned no texture");
        return std::pair{texture, FullSampledLookups() == before};
    };
    const auto remembered = [&](std::uint64_t address, const std::string& label) {
        ClearCachedTextures(context.device);
        Recorder::CountPresent();
        const auto [first, firstMemo] = served(address);
        Require(!firstMemo, label + ": the first lookup of the surface was not a full lookup");
        const auto [second, secondMemo] = served(address);
        Require(second == first, label + ": the second lookup of an unchanged descriptor returned another texture");
        Require(secondMemo == memoOn, label + (memoOn ? ": the second lookup of an unchanged descriptor was not served from the memo" : ": a lookup was served from the memo with APS5_NO_SAMPLED_LOOKUP_MEMO set"));
    };
    const auto dropped = [&](std::uint64_t address, const std::string& change) {
        Require(!served(address).second, "a lookup was served from the memo after " + change);
    };
    if (mode == "lookup-memo-proofs") {
        remembered(surfaces[0]->Address(), "unchanged");
        Require(served(surfaces[0]->Address()).second == memoOn, "a third lookup of an unchanged descriptor did not take the same path as the second");
        Require(!served(surfaces[0]->Address(), Side / 2u).second, "a descriptor of another size over the same bytes was served from the memo of the first");
        remembered(surfaces[1]->Address(), "guest write");
        std::memset(reinterpret_cast<void*>(surfaces[1]->Address() + 4096u), 0x21, 64);
        dropped(surfaces[1]->Address(), "a guest write to the texture's bytes");
        remembered(surfaces[2]->Address(), "unwatch");
        const auto unwatched = AgcDriver::GuestMemory::UnwatchSerial();
        AgcDriver::GuestMemory::Unwatch(surfaces[2]->Address(), 65536);
        if (AgcDriver::GuestMemory::UnwatchSerial() != unwatched) dropped(surfaces[2]->Address(), "an unwatch of the texture's first 64 KiB");
        else std::puts("unwatch case skipped: unwatching the surface did not move the unwatch serial on this host");
        remembered(surfaces[3]->Address(), "guest allocation");
        const auto allocations = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
        const auto added = std::make_unique<WatchedSurface>(context);
        Require(GuestAllocations::GuestAllocationsGeneration_nid_postfix() != allocations, "adding a guest allocation did not move the allocation generation");
        dropped(surfaces[3]->Address(), "a guest allocation was added");
    }
    if (mode == "lookup-memo-proofs-unorm-view") {
        ClearCachedTextures(context.device);
        Recorder::CountPresent();
        const auto words = Descriptor(surfaces[0]->Address(), Side, Format8888Srgb);
        const auto srgb = CachedSampledTexture(context, words);
        Require(srgb != nullptr && CachedSampledTexture(context, words) == srgb, "the second sRGB lookup of an unchanged descriptor returned another texture");
        const auto before = FullSampledLookups();
        const auto unorm = CachedSampledTexture(context, words, VK_IMAGE_VIEW_TYPE_2D, true);
        Require(unorm != nullptr && unorm != srgb, "a UNORM view lookup of an sRGB descriptor returned the sRGB texture");
        Require(FullSampledLookups() != before, "a UNORM view lookup of an sRGB descriptor was served from the memo of the sRGB lookup");
        Require(CachedSampledTexture(context, words) == srgb, "the sRGB lookup after a UNORM view lookup returned another texture");
        Require(CachedSampledTexture(context, words, VK_IMAGE_VIEW_TYPE_2D, true) == unorm, "the second UNORM view lookup returned another texture");
    }
    if (mode == "lookup-memo-proofs-import") {
        if (context.hostImportAlignment != 0) {
            remembered(surfaces[4]->Address(), "host import");
            const auto imports = HostImportSetGeneration();
            if (HostImportFor(context, surfaces[5]->Address(), SurfaceBytes) != nullptr && HostImportSetGeneration() != imports) dropped(surfaces[4]->Address(), "a host import of other memory was added");
            else std::puts("host import case skipped: the host import of the second surface was refused");
        } else {
            std::puts("host import case skipped: host imports are unavailable");
        }
    }
    if (mode == "lookup-memo-proofs-pending") {
        remembered(surfaces[0]->Address(), "pending storage");
        auto storage = CachedStorageSurface(context, Resource(surfaces[0]->Address()));
        Require(storage != nullptr, "no storage image over the sampled surface");
        storage->MarkDirty();
        dropped(surfaces[0]->Address(), "a storage image over the texture's bytes took a pending write");
        storage->Flush();
        storage.reset();
    }
    ClearCachedTextures(context.device);
}

void clampedSliceViewTests(Context context) {
    PlaceholderImages placeholders(context);
    context.placeholderImages = &placeholders;
    TextureCache textures(context);
    context.textureCache = &textures;
    constexpr std::uint32_t side = 1024;
    constexpr std::uint32_t height = 8065;
    constexpr std::uint32_t layers = 256;
    const auto column = [](std::uint64_t address) {
        auto words = Descriptor(address);
        words[1] &= 0x3fffffffu;
        words[2] = (height - 1u) << 14u;
        return words;
    };
    const auto sliceBytes = static_cast<std::size_t>(DescribeSurface(DecodeTextureResource(column(0x10000))).guestBytes);
    PartialSurface surface(context, sliceBytes * layers, false);
    surface.Commit(0, sliceBytes, 0x5a);
    auto words = column(surface.Address());
    words[3] = (words[3] & 0x0fffffffu) | (Type2DArray << 28u);
    words[4] = layers - 1u;
    auto slice = DecodeTextureResource(words);
    Require(DescribeSurface(slice).guestBytes >= (1ull << 30u), "the array fixture is smaller than the views that are read as their first slice");
    slice.depthOrLastArray = 0;
    GuestTextureResource gcn{};
    gcn.baseAddress = surface.Address();
    gcn.width = side;
    gcn.height = side;
    gcn.format = 20;
    gcn.gcnPitch = side;
    gcn.tileMode = TextureTileMode::kLinear;
    gcn.dimension = TextureDimension::k2DArray;
    gcn.depthOrLastArray = layers - 1u;
    gcn.mipCount = 1;
    Require(SurfaceGuestBytes(gcn) >= (1ull << 30u) && UnmappedArrayViewSlice(gcn).depthOrLastArray == 0u, "a huge single-level PS4 array view in no registered allocation was not read as its first slice");
    gcn.mipCount = 2;
    Require(DescribeSurface(gcn).levelMajor && UnmappedArrayViewSlice(gcn).depthOrLastArray == layers - 1u, "a huge level-major PS4 array view was clamped, which moves the levels after its first");
    gcn.mipCount = 1;
    gcn.fmaskCmaskAddress = 0x7e0100000000ull;
    Require(UnmappedArrayViewSlice(gcn).depthOrLastArray == layers - 1u, "a huge FMASK array view was clamped, which lets a multi-slice request past the FMASK array check");
    auto source = CachedStorageSurface(context, slice);
    source->MarkDirty();
    const auto clamped = CachedSampledTexture(context, words);
    Require(clamped->SharedStorageSource() == source, "an unregistered array view with one readable slice was not served by the pending image of that slice");
    const auto array = DecodeTextureResource(words);
    VkDeviceSize deviceLocal = 0;
    for (std::uint32_t heap = 0; heap < context.memory.memoryHeapCount; ++heap) {
        if ((context.memory.memoryHeaps[heap].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0) deviceLocal = std::max(deviceLocal, context.memory.memoryHeaps[heap].size);
    }
    const bool wholeFits = deviceLocal >= 4 * DescribeSurface(array).guestBytes;
    if (!wholeFits) std::puts("device-local memory below four whole arrays: the whole-array case is not tested");
    auto front = slice;
    front.depthOrLastArray = 1;
    const auto frontSlices = CachedStorageSurface(context, front);
    Require(frontSlices != nullptr, "no storage image over the first two slices");
    frontSlices->MarkDirty();
    Require(UnmappedArrayViewSlice(array).depthOrLastArray == layers - 1u, "an array view whose first layers a pending storage image holds was read as its first slice");
    frontSlices->Flush();
    Require(UnmappedArrayViewSlice(array).depthOrLastArray == 0u, "an array view was not read as its first slice once no pending image held its layers");
    auto secondSlice = slice;
    secondSlice.baseAddress += sliceBytes;
    const auto second = CachedStorageSurface(context, secondSlice);
    Require(second != nullptr, "no storage image over the second slice");
    second->MarkDirty();
    Require(UnmappedArrayViewSlice(array).depthOrLastArray == layers - 1u, "an array view whose later slice a pending storage image holds was read as its first slice");
    second->Flush();
    surface.Commit(sliceBytes, sliceBytes, 0x5a);
    Require(UnmappedArrayViewSlice(array).depthOrLastArray == layers - 1u, "an array view was read as its first slice after a second slice became readable");
    if (wholeFits) {
        const auto grown = CachedSampledTexture(context, words);
        Require(grown != clamped && !grown->ViewsStorageImage() && grown->SampledViewRange(false).layers == layers, "an array view kept its one-slice view after a second slice became readable");
    }
    source->Flush();
}

void clampedSliceGuardTests(Context context) {
    if ((context.limits.framebufferColorSampleCounts & VK_SAMPLE_COUNT_4_BIT) == 0) {
        std::puts("4x color targets unavailable: the clamped slice guard is not tested");
        return;
    }
    PlaceholderImages placeholders(context);
    context.placeholderImages = &placeholders;
    TextureCache textures(context);
    context.textureCache = &textures;
    constexpr std::uint32_t side = 1024;
    constexpr std::uint32_t layers = 256;
    constexpr std::size_t targetOffset = std::size_t{1} << 20u;
    constexpr std::size_t targetBytes = 65536u;
    const auto sliceBytes = static_cast<std::size_t>(DescribeSurface(Resource(0x10000, side)).guestBytes);
    PartialSurface surface(context, sliceBytes * layers, false);
    surface.Commit(0, sliceBytes, 0);
    auto* block = reinterpret_cast<void*>(surface.Address() + targetOffset);
    struct Unregister {
        const Context& context;
        void* block;
        ~Unregister() {
            ClearMultisampleTargets(context.device);
            ClearCachedTextures(context.device);
            GuestAllocations::Mutation().Remove(block);
        }
    };
    GuestAllocations::Mutation().Add(block, targetBytes, true, true, true);
    const Unregister unregister{context, block};
    auto words = Descriptor(surface.Address(), side);
    words[3] = (words[3] & 0x0fffffffu) | (Type2DArray << 28u);
    words[4] = layers - 1u;
    const auto resource = DecodeTextureResource(words);
    Require(UnmappedArrayViewSlice(resource).depthOrLastArray == 0u, "the guard fixture's array view was not read as its first slice");
    auto slice = resource;
    slice.depthOrLastArray = 0;
    auto source = CachedStorageSurface(context, slice);
    Require(source != nullptr, "no storage image over the first slice");
    source->MarkDirty();
    ColorTarget target{};
    target.address = surface.Address() + targetOffset;
    target.surfaceAddress = target.address;
    target.extent = {64, 64};
    target.surfaceExtent = target.extent;
    target.format = VK_FORMAT_R8G8B8A8_UNORM;
    target.bytes = targetBytes;
    target.samples = 4;
    {
        Recorder recorder(context);
        recorder.Activate();
        Require(MultisampleTargetView(context, target) != VK_NULL_HANDLE, "the multisampled target inside the first slice has no view");
        recorder.Sync();
    }
    std::string message;
    try {
        CachedTableTexture(context, words, resource, DescribeSurface(resource).guestBytes, false);
    } catch (const std::exception& error) {
        message = error.what();
    }
    Require(message.find("a texture read") != std::string::npos && message.find("multisampled color target") != std::string::npos, "a table read of an array view read as its first slice did not refuse a multisampled target inside that slice: " + message);
    message.clear();
    try {
        CachedSampledTexture(context, words);
    } catch (const std::exception& error) {
        message = error.what();
    }
    Require(message.find("a texture read") != std::string::npos && message.find("multisampled color target") != std::string::npos, "a sampled read of an array view read as its first slice did not refuse a multisampled target inside that slice: " + message);
    source->Flush();
}

int main(int argc, char** argv) {
    try {
        const std::string mode = argc > 1 ? argv[1] : "";
        const bool memory = mode == "memory";
        const bool dynamicBudget = memory || mode == "transient-auto" || mode == "budget-report-age" || mode == "budget-pressure" || mode == "budget-pressure-zero" || mode == "budget-heap" || mode == "budget-storage-heap" || mode == "budget-storage-cached-host" || mode == "budget-storage-forced-host" || mode == "budget-storage-entries-host" || mode == "budget-storage-oversized" || mode == "budget-storage-sample-copy" || mode == "budget-storage-sample-copy-host";
        if (mode == "collect-refusals" || mode == "pending-fail-count" || mode.starts_with("lookup-memo-proofs")) {
#ifdef _WIN32
            _putenv_s("APS5_PROFILE_DRAW", "1");
#else
            setenv("APS5_PROFILE_DRAW", "1", 1);
#endif
        }
        if (mode == "device-selection-cpu") {
            deviceSelectionTests();
            return 0;
        }
        const bool resources = mode == "resource-admission" || mode == "resource-oversized" || mode == "resource-clear" || mode == "resource-evicted-epoch";
        const bool disableStorageImageMultisample = mode == "without-storage-image-multisample";
        const bool recover = mode == "recover-sampled" || mode == "recover-storage" || mode == "recover-srgb" || mode == "recover-repack";
        const bool largeSurfaces = recover || mode == "surface-import" || mode == "allocation-limit";
        const char* auditInterval = mode == "collect-refusals" ? "0" : "250";
#ifdef _WIN32
        if (!dynamicBudget) _putenv_s("APS5_TEXTURE_CACHE_MIB", largeSurfaces ? "16" : "1");
        if (std::getenv("APS5_TEMPLATE_AUDIT_MS") == nullptr) _putenv_s("APS5_TEMPLATE_AUDIT_MS", auditInterval);
#else
        if (!dynamicBudget) setenv("APS5_TEXTURE_CACHE_MIB", largeSurfaces ? "16" : "1", 1);
        setenv("APS5_TEMPLATE_AUDIT_MS", auditInterval, 0);
#endif
        std::unique_ptr<Device> device;
        try {
            device = std::make_unique<Device>(!disableStorageImageMultisample);
        } catch (const std::exception& error) {
            const char* requestedName = std::getenv("ANYPS5_GPU");
            const char* requestedIndex = std::getenv("ANYPS5_GPU_INDEX");
            if (std::getenv("ANYPS5_REQUIRE_VULKAN") != nullptr || (requestedName != nullptr && *requestedName != '\0') || (requestedIndex != nullptr && *requestedIndex != '\0')) throw;
            std::printf("skipped, no usable Vulkan device: %s\n", error.what());
            return VulkanTestSkipped;
        }
        if (mode == "device-selection") {
            device->VerifySelection();
            return 0;
        }
        auto context = device->GetContext();
        if (mode == "budget-pressure" || mode == "budget-pressure-zero") {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            return TestSampledBudgetPressure(context, mode == "budget-pressure-zero") ? 0 : VulkanTestSkipped;
        }
        if (mode == "budget-report-age") {
            try {
                std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                budgetReportAgeTests(context);
                return 0;
            } catch (const std::exception& error) {
                std::fprintf(stderr, "FAIL: %s\n", error.what());
                return 1;
            }
        }
        if (disableStorageImageMultisample) {
            PlaceholderImages placeholders(context);
            for (std::uint32_t heap = ShaderRecompiler::RuntimeAbi::FirstStorageImageBinding;
                 heap < ShaderRecompiler::RuntimeAbi::FirstImageBinding + ShaderRecompiler::RuntimeAbi::ImageBindingCount; ++heap) {
                const auto shape = PlaceholderImageShapeOf(heap);
                if (shape.samples == VK_SAMPLE_COUNT_1_BIT) continue;
                bool refused = false;
                try {
                    placeholders.View(heap);
                } catch (const std::runtime_error&) {
                    refused = true;
                }
                Require(refused, "a device without storage-image MSAA returned a placeholder for typed multisample storage heap " + std::to_string(heap));
            }
        }
        TextureDetiler detiler(context);
        context.detiler = &detiler;
        if (mode == "allocation-limit") {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            RunAllocationLimit(context);
            Require(!recovery.unmatched && recovery.live.empty(), "sampled texture pressure left unmatched Vulkan allocations or frees");
            RunPinnedAllocationLimit(context);
            Require(!recovery.unmatched && recovery.live.empty(), "pinned snapshots left unmatched Vulkan allocations or frees");
            RunPresentedAllocationLimit(context);
            Require(!recovery.unmatched && recovery.live.empty(), "the presented working set left unmatched Vulkan allocations or frees");
            CheckAllocationLimit(context);
            return 0;
        }
        if (mode == "budget-heap") {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            TestSampledBudgetHeap(context);
            ClearCachedTextures(context.device);
            return 0;
        }
        if (mode == "budget-storage-heap" || mode == "budget-storage-cached-host" || mode == "budget-storage-forced-host" || mode == "budget-storage-entries-host" || mode == "budget-storage-oversized" || mode == "budget-storage-sample-copy" || mode == "budget-storage-sample-copy-host") {
            bool ran = false;
            try {
                if (mode == "budget-storage-oversized") {
                    ran = TestStorageBudgetOversized(context);
                } else if (mode == "budget-storage-sample-copy") {
                    ran = TestStorageBudgetSampleCopy(context);
                } else {
                    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                    if (mode == "budget-storage-heap") ran = TestStorageBudgetHeap(context);
                    if (mode == "budget-storage-cached-host") ran = TestStorageBudgetCachedHost(context);
                    if (mode == "budget-storage-forced-host") ran = TestStorageBudgetForcedHost(context);
                    if (mode == "budget-storage-entries-host") ran = TestStorageEntriesHost(context);
                    if (mode == "budget-storage-sample-copy-host") ran = TestStorageBudgetSampleCopyHost(context);
                }
            } catch (const PlacementSkip& skip) {
                std::puts(skip.message.c_str());
                OverrideCacheBudgetForTest(0);
            }
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            ClearCachedTextures(context.device);
            return ran ? 0 : VulkanTestSkipped;
        }
        if (resources) {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            if (!resourceCacheTests(context, mode)) return VulkanTestSkipped;
            std::puts("resource cache tests passed");
            return 0;
        }
        if (mode == "resource-replaced") {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            replacedEntryTests(context);
            std::puts("resource cache replaced entry tests passed");
            return 0;
        }
        if (mode == "resource-unwatched-epoch") {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            unwatchedEpochTests(context);
            std::puts("resource cache unwatched epoch tests passed");
            return 0;
        }
        if (mode == "resource-remapped-epoch") {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            remappedEpochTests(context);
            std::puts("resource cache remapped epoch tests passed");
            return 0;
        }
        if (mode == "resource-released-epoch") {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            releasedEpochTests(context);
            std::puts("resource cache released epoch tests passed");
            return 0;
        }
        if (mode == "resource-epoch-reuse") {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            epochReuseTests(context);
            std::puts("resource cache epoch reuse tests passed");
            return 0;
        }
        if (mode == "resource-epoch-verify-work") {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            epochVerifyWorkTests(context);
            std::puts("resource cache epoch verify work tests passed");
            return 0;
        }
        if (mode == "resource-lookup-changed") {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            if (!lookupChangedTests(context)) return VulkanTestSkipped;
            std::puts("resource cache lookup-changed tests passed");
            return 0;
        }
        if (mode == "collect-refusals") {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            collectRefusalTests(context);
            std::puts("resource cache collect refusal tests passed");
            return 0;
        }
        if (mode == "pending-fail-count") {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            if (!pendingFailCountTests(context)) return VulkanTestSkipped;
            std::puts("resource cache pending fast-fail count tests passed");
            return 0;
        }
        if (mode.starts_with("lookup-memo-proofs")) {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            lookupMemoProofTests(context, mode);
            std::puts("sampled lookup memo proof tests passed");
            return 0;
        }
        if (mode == "surface-import") {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            PlaceholderImages placeholders(context);
            context.placeholderImages = &placeholders;
            TextureCache textures(context);
            context.textureCache = &textures;
            if (!surfaceImportTests(context)) return VulkanTestSkipped;
            std::puts("sampled surface import tests passed");
            return 0;
        }
        if (mode == "clamped-slice-view") {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            clampedSliceViewTests(context);
            clampedSliceGuardTests(context);
            std::puts("sampled clamped slice view tests passed");
            return 0;
        }
        if (mode == "stale-frame") {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            if (!staleFrameTests(context)) return VulkanTestSkipped;
            std::puts("sampled texture stale frame tests passed");
            return 0;
        }
        if (memory) {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            memoryTests(context);
            storageMemoryTests(context);
            storageReclaimTests(context);
            ClearCachedTextures(context.device);
            std::puts("sampled texture memory budget tests passed");
            return 0;
        }
        if (mode == "transient-auto") {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            transientAutomaticTests(context);
            transientReclaimTests(context);
            ClearCachedTextures(context.device);
            std::puts("sampled texture automatic transient budget tests passed");
            return 0;
        }
        if (recover) {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            recoveryTests(context, mode);
            return 0;
        }
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            reportedBudgetTests(context);
            snapshotTests(context);
            recycleTests(context);
            digestTests(context);
            digestSizeTests(context);
            digestFootprintTests(context);
            heldTests(context);
            releasedTests(context);
            resourceCacheReclaimTests(context);
            rescanTests(context);
            viewEvictionTests(context);
            viewTests(context);
            scanTests(context);
            memoUseOrderTests(context);
            frameTests(context);
            shrinkTests(context);
            secondUseTests(context);
            refusedReuseTests(context);
            refusedBudgetTests(context);
            refusedPressureTests(context);
            refusedExpiryTests(context);
            transientRoomTests(context);
            transientViewTests(context);
            earlyMissTests(context);
            collidingKeyTests(context);
            allocationIdentityTests(context);
            spareAgeTests(context);
            digestEvictionTests(context);
            ClearCachedTextures(context.device);
        }
        std::puts("sampled texture cache budget tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
