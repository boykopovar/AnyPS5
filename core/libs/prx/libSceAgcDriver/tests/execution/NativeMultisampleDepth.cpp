#include "../PortabilitySubset.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureFormat.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTextureLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RenderOverride.hpp"
#include "prx/libSceAgcDriver/Graphics/include/SampleOrder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/SynchronizationStatistics.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "SpirvBackend/SpirvModule.hpp"
#include "RdnaDecoder/RdnaDescriptorFormat.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "VulkanTestDevice.hpp"
#include "FixtureDeviceSelection.hpp"
#include <SDL_loadso.h>
#include <algorithm>
#include <array>
#include <barrier>
#include <bit>
#include <chrono>
#include <cmath>
#include <compare>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <atomic>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#ifdef __linux__
#include <fcntl.h>
#include <unistd.h>
#include <map>
#include <iterator>
#endif
#endif

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace AgcDriver::DriverDetail {

struct DriverTestAccess {
    static void UseDevice(std::shared_ptr<VulkanDevice> device) { Driver::Get().device = std::move(device); }
    static std::shared_ptr<VulkanDevice> GetDevice() { return Driver::Get().device.Load(); }
    static std::pair<std::uint64_t, std::uint64_t> SerialProgress() { return Driver::Get().SerialProgress(); }
    static void Stop() { Driver::Get().stop(); }
    static void WaitQueue() {
        auto& driver = Driver::Get();
        std::unique_lock lock(driver.mutex);
        const auto target = driver.accepted;
        ++driver.idleWaiters;
        driver.changed.wait(lock, [&] { return driver.failure != nullptr || driver.stopping || driver.completed >= target; });
        --driver.idleWaiters;
        driver.rethrowFailure();
        driver.checkStopping();
    }
};

}

namespace {

using namespace AgcDriver::Graphics;

struct DepthRasterKey {
    VkDevice device;
    VkFormat format;
    std::uint32_t samples;
    std::uint32_t width;
    std::uint32_t height;
    bool stencilPlane;
    bool stencil;
    VkCompareOp compare;
    VkStencilOp pass;
    bool perPixel;
    auto operator<=>(const DepthRasterKey&) const = default;
};

struct DepthRasterPipelines {
    DepthRasterPipelines() = default;
    DepthRasterPipelines(const DepthRasterPipelines&) = delete;
    DepthRasterPipelines& operator=(const DepthRasterPipelines&) = delete;
    ~DepthRasterPipelines() {
        for (const auto pipeline : pipelines) if (pipeline) owner.Function<PFN_vkDestroyPipeline>("vkDestroyPipeline")(owner.device, pipeline, nullptr);
        for (const auto module : modules) if (module) owner.Function<PFN_vkDestroyShaderModule>("vkDestroyShaderModule")(owner.device, module, nullptr);
        if (layout) owner.Function<PFN_vkDestroyPipelineLayout>("vkDestroyPipelineLayout")(owner.device, layout, nullptr);
        if (pass) owner.Function<PFN_vkDestroyRenderPass>("vkDestroyRenderPass")(owner.device, pass, nullptr);
    }
    Context owner{};
    VkRenderPass pass = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    std::array<VkShaderModule, 2> modules{};
    std::vector<VkPipeline> pipelines;
};

std::map<DepthRasterKey, DepthRasterPipelines> depthRasterPipelines;

void ClearDepthRasterPipelines(VkDevice device) {
    std::erase_if(depthRasterPipelines, [&](const auto& entry) { return entry.first.device == device; });
}

class Device {
public:
    explicit Device(bool importHost = false, bool sampleImport = false) {
#ifdef _WIN32
        library = SDL_LoadObject("vulkan-1.dll");
#elif defined(__APPLE__)
        library = SDL_LoadObject("libvulkan.1.dylib");
#else
        library = SDL_LoadObject("libvulkan.so.1");
#endif
        Require(library != nullptr, "cannot load Vulkan");
        proc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_LoadFunction(library, "vkGetInstanceProcAddr"));
        Require(proc != nullptr, "Vulkan instance procedure is missing");
        try {
            VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
            app.apiVersion = VK_API_VERSION_1_1;
            VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
            info.pApplicationInfo = &app;
#ifdef __APPLE__
            const char* portability = VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME;
            info.flags = VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
            info.enabledExtensionCount = 1;
            info.ppEnabledExtensionNames = &portability;
#endif
            Check(function<PFN_vkCreateInstance>("vkCreateInstance")(&info, nullptr, &instance), "vkCreateInstance");
            std::uint32_t count = 0u;
            const auto enumerate = function<PFN_vkEnumeratePhysicalDevices>("vkEnumeratePhysicalDevices");
            Check(enumerate(instance, &count, nullptr), "vkEnumeratePhysicalDevices");
            std::vector<VkPhysicalDevice> devices(count);
            Check(enumerate(instance, &count, devices.data()), "vkEnumeratePhysicalDevices");
            context.physical = SelectFixturePhysicalDevice(devices, function<PFN_vkGetPhysicalDeviceProperties>("vkGetPhysicalDeviceProperties"));
            VkPhysicalDeviceProperties selectedProperties{};
            function<PFN_vkGetPhysicalDeviceProperties>("vkGetPhysicalDeviceProperties")(context.physical, &selectedProperties);
            context.limits = selectedProperties.limits;
            std::printf("Selected GPU name=%s vendor=0x%x device=0x%x driver=%u\n", selectedProperties.deviceName, selectedProperties.vendorID, selectedProperties.deviceID, selectedProperties.driverVersion);
            const auto queues = function<PFN_vkGetPhysicalDeviceQueueFamilyProperties>("vkGetPhysicalDeviceQueueFamilyProperties");
            queues(context.physical, &count, nullptr);
            std::vector<VkQueueFamilyProperties> families(count);
            queues(context.physical, &count, families.data());
            std::uint32_t family = 0u;
            constexpr auto queueFlags = VK_QUEUE_COMPUTE_BIT | VK_QUEUE_GRAPHICS_BIT;
            while (family < count && (families[family].queueFlags & queueFlags) != queueFlags) ++family;
            Require(family < count, "no graphics and compute queue");
            VkPhysicalDeviceFeatures available{};
            function<PFN_vkGetPhysicalDeviceFeatures>("vkGetPhysicalDeviceFeatures")(context.physical, &available);
            VkPhysicalDeviceFeatures enabled{};
            enabled.shaderStorageImageReadWithoutFormat = available.shaderStorageImageReadWithoutFormat;
            if (sampleImport) {
                enabled.sampleRateShading = available.sampleRateShading;
                enabled.shaderStorageImageMultisample = available.shaderStorageImageMultisample;
                enabled.shaderStorageImageWriteWithoutFormat = available.shaderStorageImageWriteWithoutFormat;
            }
            context.sampleRateShading = enabled.sampleRateShading == VK_TRUE;
            context.storageImageMultisample = enabled.shaderStorageImageMultisample == VK_TRUE;
            context.storageImageWriteWithoutFormat = enabled.shaderStorageImageWriteWithoutFormat == VK_TRUE;
            const float priority = 1.0f;
            VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
            queue.queueFamilyIndex = family;
            queue.queueCount = 1u;
            queue.pQueuePriorities = &priority;
            std::vector<VkExtensionProperties> extensions;
            if (importHost || sampleImport) {
                const auto enumerateExtensions = function<PFN_vkEnumerateDeviceExtensionProperties>("vkEnumerateDeviceExtensionProperties");
                Check(enumerateExtensions(context.physical, nullptr, &count, nullptr), "vkEnumerateDeviceExtensionProperties");
                extensions.resize(count);
                Check(enumerateExtensions(context.physical, nullptr, &count, extensions.data()), "vkEnumerateDeviceExtensionProperties");
            }
            const auto supported = [&](const char* name) { return std::any_of(extensions.begin(), extensions.end(), [&](const auto& item) { return std::strcmp(item.extensionName, name) == 0; }); };
            const bool externalHostExtensions = importHost && supported(VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME) && supported(VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME);
            const std::array<const char*, 2> externalHostNames{VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME, VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME};
            VkPhysicalDeviceBufferDeviceAddressFeatures address{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES};
            if (externalHostExtensions) {
                VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &address};
                function<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(context.physical, &features);
            }
            const bool externalHost = externalHostExtensions && address.bufferDeviceAddress == VK_TRUE;
            address.pNext = nullptr;
            address.bufferDeviceAddressCaptureReplay = VK_FALSE;
            address.bufferDeviceAddressMultiDevice = VK_FALSE;
            std::vector<const char*> enabledExtensions;
            if (externalHost) enabledExtensions.insert(enabledExtensions.end(), externalHostNames.begin(), externalHostNames.end());
            bool dmaBufImport = false;
#ifndef _WIN32
            if (externalHost) {
                VkDriverId driverId{};
                if (supported(VK_KHR_DRIVER_PROPERTIES_EXTENSION_NAME)) {
                    VkPhysicalDeviceDriverProperties driver{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
                    VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &driver};
                    function<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2")(context.physical, &properties);
                    driverId = driver.driverID;
                }
                dmaBufImport = driverId != VK_DRIVER_ID_NVIDIA_PROPRIETARY && supported(VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME) && supported(VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME);
                if (dmaBufImport) {
                    enabledExtensions.push_back(VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME);
                    enabledExtensions.push_back(VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME);
                }
            }
#endif
            VkPhysicalDeviceMaintenance8FeaturesKHR maintenance8{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_8_FEATURES_KHR};
            if (sampleImport && supported(VK_KHR_MAINTENANCE_8_EXTENSION_NAME)) {
                VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &maintenance8};
                function<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2")(context.physical, &features);
                context.maintenance8 = maintenance8.maintenance8 == VK_TRUE;
            }
            if (context.maintenance8) enabledExtensions.push_back(VK_KHR_MAINTENANCE_8_EXTENSION_NAME);
            context.depthRangeUnrestricted = sampleImport && supported(VK_EXT_DEPTH_RANGE_UNRESTRICTED_EXTENSION_NAME);
            if (context.depthRangeUnrestricted) enabledExtensions.push_back(VK_EXT_DEPTH_RANGE_UNRESTRICTED_EXTENSION_NAME);
            maintenance8 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_8_FEATURES_KHR, externalHost ? &address : nullptr, VK_TRUE};
            VkDeviceCreateInfo device{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, context.maintenance8 ? static_cast<const void*>(&maintenance8) : externalHost ? static_cast<const void*>(&address) : nullptr};
            device.queueCreateInfoCount = 1u;
            device.pQueueCreateInfos = &queue;
            device.pEnabledFeatures = &enabled;
            AgcDriver::Tests::PortabilitySubset subset;
            subset.Enable(context.physical, function<PFN_vkEnumerateDeviceExtensionProperties>("vkEnumerateDeviceExtensionProperties"),
                function<PFN_vkGetPhysicalDeviceFeatures2>("vkGetPhysicalDeviceFeatures2"), enabledExtensions, device);
            Check(function<PFN_vkCreateDevice>("vkCreateDevice")(context.physical, &device, nullptr, &context.device), "vkCreateDevice");
            if (externalHost) {
                VkPhysicalDeviceExternalMemoryHostPropertiesEXT host{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_MEMORY_HOST_PROPERTIES_EXT};
                VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &host};
                function<PFN_vkGetPhysicalDeviceProperties2>("vkGetPhysicalDeviceProperties2")(context.physical, &properties);
                context.hostImportAlignment = host.minImportedHostPointerAlignment;
                context.bufferDeviceAddress = true;
            }
            context.dmaBufImport = dmaBufImport;
            context.deviceProc = function<PFN_vkGetDeviceProcAddr>("vkGetDeviceProcAddr");
            context.formatProperties = function<PFN_vkGetPhysicalDeviceFormatProperties>("vkGetPhysicalDeviceFormatProperties");
            context.imageFormatProperties = function<PFN_vkGetPhysicalDeviceImageFormatProperties>("vkGetPhysicalDeviceImageFormatProperties");
            function<PFN_vkGetPhysicalDeviceMemoryProperties>("vkGetPhysicalDeviceMemoryProperties")(context.physical, &context.memory);
            context.Function<PFN_vkGetDeviceQueue>("vkGetDeviceQueue")(context.device, family, 0u, &context.queue);
            VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
            pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
            pool.queueFamilyIndex = family;
            Check(context.Function<PFN_vkCreateCommandPool>("vkCreateCommandPool")(context.device, &pool, nullptr, &context.pool), "vkCreateCommandPool");
        } catch (...) { release(); throw; }
    }
    ~Device() { release(); }
    Context GetContext() const { return context; }
private:
    template<typename TFunction> TFunction function(const char* name) const {
        const auto result = reinterpret_cast<TFunction>(proc(instance, name));
        Require(result != nullptr, std::string("missing Vulkan function ") + name);
        return result;
    }
    void release() noexcept {
        if (context.device != VK_NULL_HANDLE) {
            context.Function<PFN_vkDeviceWaitIdle>("vkDeviceWaitIdle")(context.device);
            ClearCachedTextures(context.device);
            ClearDepthSurfaces(context.device);
            ClearSampleOrders(context.device);
            ClearDepthRasterPipelines(context.device);
            context.bufferPool.reset();
            if (context.pool) context.Function<PFN_vkDestroyCommandPool>("vkDestroyCommandPool")(context.device, context.pool, nullptr);
            function<PFN_vkDestroyDevice>("vkDestroyDevice")(context.device, nullptr);
        }
        if (instance) function<PFN_vkDestroyInstance>("vkDestroyInstance")(instance, nullptr);
        if (library) SDL_UnloadObject(library);
    }
    void* library = nullptr;
    PFN_vkGetInstanceProcAddr proc = nullptr;
    VkInstance instance = VK_NULL_HANDLE;
    Context context{};
};

#ifdef __linux__
struct SharedBacking {
    int file;
    std::size_t bytes;
    std::uint64_t offset;
};
std::map<std::uintptr_t, SharedBacking> sharedBlocks;

bool ResolveSharedBlock(std::uintptr_t address, std::size_t bytes, int* file, std::uint64_t* offset) {
    if (bytes == 0) return false;
    const auto next = sharedBlocks.upper_bound(address);
    if (next == sharedBlocks.begin()) return false;
    const auto entry = std::prev(next);
    const auto lead = address - entry->first;
    if (lead >= entry->second.bytes || bytes > entry->second.bytes - lead) return false;
    *file = fcntl(entry->second.file, F_DUPFD_CLOEXEC, 0);
    *offset = entry->second.offset + lead;
    return *file >= 0;
}

struct SharedBackingScope {
    SharedBackingScope() { GuestArena::GuestArenaSetSharedBacking_nid_postfix(ResolveSharedBlock); }
    ~SharedBackingScope() { GuestArena::GuestArenaSetSharedBacking_nid_postfix(nullptr); }
};
#endif

constexpr std::uint64_t GcnAddressLimit = std::uint64_t{1} << 40u;
#if !defined(_WIN32) && defined(MAP_FIXED_NOREPLACE)
#ifdef ANYPS5_ENABLE_ASAN
constexpr std::uintptr_t FirstLowHint = 0x60000000;
constexpr std::uintptr_t LowHintStep = std::uintptr_t{1} << 24u;
#else
constexpr std::uintptr_t FirstLowHint = std::uintptr_t{1} << 32u;
constexpr std::uintptr_t LowHintStep = std::uintptr_t{1} << 32u;
#endif
#endif

class TargetMemory {
public:
    explicit TargetMemory(std::size_t bytes, bool registerAllocation = false, bool initialise = true, bool gcnAddressable = false, [[maybe_unused]] std::size_t commitGranule = 0u) : bytes(bytes), registered(registerAllocation) {
#ifdef _WIN32
        pointer = GuestArena::GuestArenaAllocate_nid_postfix(bytes, 65536u);
        GuestArena::GuestArenaCommit_nid_postfix(pointer, bytes, PAGE_READWRITE, commitGranule != 0u ? commitGranule : bytes);
#else
#ifdef __linux__
        backing = memfd_create("native-depth-htile-clear", MFD_CLOEXEC | MFD_ALLOW_SEALING);
        Require(backing >= 0, "cannot create the native HTILE backing");
        if (ftruncate(backing, bytes + 65536u) != 0 || fcntl(backing, F_ADD_SEALS, F_SEAL_SHRINK) != 0) {
            close(backing);
            Require(false, "cannot size or seal the native HTILE backing");
        }
        const auto map = [&](void* at, int flags) { return mmap(at, bytes + 65536u, PROT_READ | PROT_WRITE, MAP_SHARED | flags, backing, 0); };
#else
        const auto map = [&](void* at, int flags) { return mmap(at, bytes + 65536u, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | flags, -1, 0); };
#endif
        void* raw = MAP_FAILED;
#ifdef MAP_FIXED_NOREPLACE
        for (std::uintptr_t hint = FirstLowHint; gcnAddressable && raw == MAP_FAILED && hint + bytes + 65536u <= GcnAddressLimit; hint += LowHintStep) raw = map(reinterpret_cast<void*>(hint), MAP_FIXED_NOREPLACE);
#endif
        if (raw == MAP_FAILED) raw = map(nullptr, 0);
#ifdef __linux__
        if (raw == MAP_FAILED) close(backing);
#endif
        Require(raw != MAP_FAILED, "cannot allocate multisample target fixture");
        const auto begin = reinterpret_cast<std::uintptr_t>(raw);
        const auto aligned = (begin + 65535u) & ~std::uintptr_t{65535u};
        if (aligned != begin) munmap(raw, aligned - begin);
        if (aligned + bytes != begin + bytes + 65536u) munmap(reinterpret_cast<void*>(aligned + bytes), begin + 65536u - aligned);
        pointer = reinterpret_cast<void*>(aligned);
#ifdef __linux__
        sharedBlocks.emplace(aligned, SharedBacking{backing, bytes, aligned - begin});
#endif
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(pointer, bytes);
#endif
        Require(pointer != nullptr, "multisample target fixture allocation failed");
        Require(!gcnAddressable || Address() + bytes <= GcnAddressLimit, "cannot place a PS4 depth fixture below 2^40");
        if (initialise) std::memset(pointer, 0xa5, bytes);
        if (registered) GuestAllocations::Mutation().Add(pointer, bytes, true, true, true);
    }
    ~TargetMemory() {
        if (registered) {
            GuestAllocations::Mutation mutation;
            if (mutation.Overlaps(pointer, bytes)) mutation.Unmap(pointer, bytes, [](const void*, std::size_t, const void*, bool) {});
        }
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(pointer, bytes);
        GuestArena::GuestArenaRelease_nid_postfix(pointer, bytes);
#else
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(pointer, bytes);
#ifdef __linux__
        sharedBlocks.erase(reinterpret_cast<std::uintptr_t>(pointer));
        close(backing);
#endif
        munmap(pointer, bytes);
#endif
    }
    std::byte* Data() const { return static_cast<std::byte*>(pointer); }
    std::uint64_t Address() const { return reinterpret_cast<std::uint64_t>(pointer); }
private:
    void* pointer = nullptr;
    std::size_t bytes;
    bool registered = false;
#ifdef __linux__
    int backing = -1;
#endif
};

alignas(256) constexpr std::array<std::uint32_t, 17> HtileMaskKernel{
    0xd7460000u, 0x04010c06u, 0x34000084u, 0xdc388000u, 0x04020000u, 0xbf8c3f70u, 0xd7710008u, 0x00120805u,
    0xd7710009u, 0x00120a05u, 0xd771000au, 0x00120c05u, 0xd771000bu, 0x00120e05u, 0xdc788000u, 0x00020800u,
    0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 16> HtileBufferMaskKernel{
    0xd7460004u, 0x04010c0cu, 0xe00c2000u, 0x80000004u, 0xbf8c3f70u, 0xd7710000u, 0x00120008u, 0xd7710001u,
    0x00160209u, 0xd7710002u, 0x001a040au, 0xd7710003u, 0x001e060bu, 0xe01c2000u, 0x80000004u, 0xbf810000u,
};

std::vector<std::uint32_t> DriverPm4Packet(std::uint32_t opcode, std::initializer_list<std::uint32_t> body) {
    std::vector<std::uint32_t> words{0xc0000000u | (static_cast<std::uint32_t>(body.size() - 1u) << 16u) | (opcode << 8u)};
    words.insert(words.end(), body);
    return words;
}

Context SubmitDriverHtileClear(std::uint64_t address, std::unique_lock<AgcDriver::GuestMemory::GpuMutexType>& gpuLock, bool buffer) {
    const auto shader = buffer ? reinterpret_cast<std::uintptr_t>(HtileBufferMaskKernel.data()) : reinterpret_cast<std::uintptr_t>(HtileMaskKernel.data());
    std::vector<std::uint32_t> commands;
    const auto append = [&commands](std::vector<std::uint32_t> packet) { commands.insert(commands.end(), packet.begin(), packet.end()); };
    append(DriverPm4Packet(0x76u, {0x20cu, static_cast<std::uint32_t>(shader >> 8u)}));
    append(DriverPm4Packet(0x76u, {0x20du, static_cast<std::uint32_t>(shader >> 40u) & 0xffu}));
    append(DriverPm4Packet(0x76u, {0x207u, 64u}));
    append(DriverPm4Packet(0x76u, {0x208u, 1u}));
    append(DriverPm4Packet(0x76u, {0x209u, 1u}));
    if (buffer) {
        append(DriverPm4Packet(0x76u, {0x213u, (12u << 1u) | 0x80u}));
        append(DriverPm4Packet(0x76u, {0x240u, static_cast<std::uint32_t>(address), (16u << 16u) | (static_cast<std::uint32_t>(address >> 32u) & 0xffffu), 2048u, 0x0004bfacu}));
        append(DriverPm4Packet(0x76u, {0x244u, 0xfffc00f0u, 0xfffc00f0u, 0xfffc00f0u, 0xfffc00f0u, 0u, 0u, 0u, 0u}));
    } else {
        append(DriverPm4Packet(0x76u, {0x213u, (6u << 1u) | 0x80u}));
        append(DriverPm4Packet(0x76u, {0x240u, 0u}));
        append(DriverPm4Packet(0x76u, {0x241u, 0u}));
        append(DriverPm4Packet(0x76u, {0x242u, static_cast<std::uint32_t>(address)}));
        append(DriverPm4Packet(0x76u, {0x243u, static_cast<std::uint32_t>(address >> 32u)}));
        append(DriverPm4Packet(0x76u, {0x244u, 0xfffc00f0u}));
        append(DriverPm4Packet(0x76u, {0x245u, 0u}));
    }
    append(DriverPm4Packet(0x15u, {32u, 1u, 1u, 0x41u}));
    Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0u, {}};
    Require(sceAgcDriverSubmitDcb(&packet) == 0, "native depth HTILE clear: PM4 submission failed");
    gpuLock.unlock();
    try { AgcDriverWaitIdle_nid_postfix(); }
    catch (...) { gpuLock.lock(); throw; }
    gpuLock.lock();
    const auto driverDevice = AgcDriver::DriverDetail::DriverTestAccess::GetDevice();
    Require(driverDevice != nullptr, "HTILE clear driver device is missing");
    return driverDevice->graphicsContext();
}

template<typename Action>
void TargetRefuses(Action action, std::string_view expected) {
    std::string message;
    try { action(); }
    catch (const std::exception& error) { message = error.what(); }
    Require(message.find(expected) != std::string::npos, "multisample target refusal did not match " + std::string(expected) + ": " + message);
}

template<typename Action>
void PublicationRefuses(VkFormat format, Action action) {
    if (format == VK_FORMAT_D16_UNORM) return;
    TargetRefuses(action, "sample-preserving guest publication");
}

void QueueTargetByteWrite(const Context& context, Recorder& recorder, std::uint64_t address, std::byte value) {
    auto buffer = std::make_shared<Buffer>(context, 4u, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    const auto commands = recorder.Commands();
    const auto byte = std::to_integer<std::uint32_t>(value);
    context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(commands, buffer->Handle(), 0u, 4u, byte * 0x01010101u);
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
    recorder.OnComplete([buffer, address] {
        buffer->Invalidate();
        AgcDriver::GuestMemory::StoreOwnBytes(address, buffer->Bytes().first(1u));
    });
    recorder.Keep(buffer);
    recorder.NotePendingWrite(address, 1u);
}

void QueueTargetFill(const Context& context, Recorder& recorder, std::uint64_t address, std::size_t bytes, std::uint32_t pattern) {
    auto buffer = std::make_shared<Buffer>(context, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(recorder.Commands(), buffer->Handle(), 0u, bytes, pattern);
    recorder.Keep(buffer);
    AgcDriver::GuestMemory::MarkWritten(address, bytes);
    recorder.NotePendingWrite(address, bytes);
}

void QueueTargetWordFill(const Context& context, Recorder& recorder, std::uint64_t address, std::size_t bytes, std::uint32_t word) {
    AgcDriver::GuestMemory::StoreOwnBytes(address, bytes, [&] { for (std::size_t offset = 0u; offset < bytes; offset += 4u) std::memcpy(reinterpret_cast<void*>(address + offset), &word, 4u); });
    auto buffer = std::make_shared<Buffer>(context, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(recorder.Commands(), buffer->Handle(), 0u, bytes, word);
    recorder.Keep(buffer);
    recorder.NotePendingWordFill(address, bytes, word);
    AgcDriver::GuestMemory::MarkWritten(address, bytes);
}

std::uint32_t FetchGroupIndex(ShaderRecompiler::SpirvModule& module, std::uint32_t u32, std::uint32_t v3, std::uint32_t group) {
    const auto block = module.Type(spv::OpTypeStruct, u32);
    module.AddAnnotation(spv::OpDecorate, block, spv::DecorationBlock);
    module.AddAnnotation(spv::OpMemberDecorate, block, 0u, spv::DecorationOffset, 0u);
    const auto push = module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassPushConstant, block), spv::StorageClassPushConstant);
    const auto loaded = module.AllocateId();
    module.AddFunction(spv::OpLoad, v3, loaded, group);
    const auto groupX = module.AllocateId();
    module.AddFunction(spv::OpCompositeExtract, u32, groupX, loaded, 0u);
    const auto pointer = module.AllocateId();
    module.AddFunction(spv::OpAccessChain, module.Type(spv::OpTypePointer, spv::StorageClassPushConstant, u32), pointer, push, module.Constant(spv::OpConstant, u32, 0u));
    const auto base = module.AllocateId();
    module.AddFunction(spv::OpLoad, u32, base, pointer);
    const auto index = module.AllocateId();
    module.AddFunction(spv::OpIAdd, u32, index, base, groupX);
    return index;
}

std::vector<std::uint32_t> FetchShader(std::uint32_t width, std::uint32_t height, std::uint32_t fragments, bool arrayed, bool floating) {
    ShaderRecompiler::SpirvModule module;
    module.EmitCapability(spv::CapabilityShader);
    module.AddMemoryModel(spv::AddressingModelLogical, spv::MemoryModelGLSL450);
    const auto u32 = module.Type(spv::OpTypeInt, 32u, 0u);
    const auto i32 = module.Type(spv::OpTypeInt, 32u, 1u);
    const auto scalar = floating ? module.Type(spv::OpTypeFloat, 32u) : u32;
    const auto v4 = module.Type(spv::OpTypeVector, scalar, 4u);
    const auto v3 = module.Type(spv::OpTypeVector, u32, 3u);
    const auto coordinateType = module.Type(spv::OpTypeVector, i32, arrayed ? 3u : 2u);
    const auto voidType = module.Type(spv::OpTypeVoid);
    const auto constant = [&](std::uint32_t value) { return module.Constant(spv::OpConstant, u32, value); };
    const auto array = module.Type(spv::OpTypeRuntimeArray, v4);
    module.AddAnnotation(spv::OpDecorate, array, spv::DecorationArrayStride, 16u);
    const auto block = module.Type(spv::OpTypeStruct, array);
    module.AddAnnotation(spv::OpDecorate, block, spv::DecorationBlock);
    module.AddAnnotation(spv::OpMemberDecorate, block, 0u, spv::DecorationOffset, 0u);
    const auto buffer = module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassStorageBuffer, block), spv::StorageClassStorageBuffer);
    module.AddAnnotation(spv::OpDecorate, buffer, spv::DecorationDescriptorSet, 0u);
    module.AddAnnotation(spv::OpDecorate, buffer, spv::DecorationBinding, 1u);
    const auto imageType = module.Type(spv::OpTypeImage, scalar, spv::Dim2D, 0u, arrayed ? 1u : 0u, 1u, 1u, spv::ImageFormatUnknown);
    const auto image = module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassUniformConstant, imageType), spv::StorageClassUniformConstant);
    module.AddAnnotation(spv::OpDecorate, image, spv::DecorationDescriptorSet, 0u);
    module.AddAnnotation(spv::OpDecorate, image, spv::DecorationBinding, 0u);
    const auto group = module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassInput, v3), spv::StorageClassInput);
    module.AddAnnotation(spv::OpDecorate, group, spv::DecorationBuiltIn, spv::BuiltInWorkgroupId);
    const auto main = module.AllocateId();
    module.AddFunction(spv::OpFunction, voidType, main, spv::FunctionControlMaskNone, module.Type(spv::OpTypeFunction, voidType));
    module.AddFunction(spv::OpLabel, module.AllocateId());
    const auto index = FetchGroupIndex(module, u32, v3, group);
    const auto binary = [&](spv::Op op, std::uint32_t a, std::uint32_t b) {
        const auto result = module.AllocateId();
        module.AddFunction(op, u32, result, a, b);
        return result;
    };
    const auto pixel = binary(spv::OpUDiv, index, constant(fragments));
    const auto x = binary(spv::OpUMod, pixel, constant(width));
    const auto y = binary(spv::OpUMod, binary(spv::OpUDiv, pixel, constant(width)), constant(height));
    const auto z = binary(spv::OpUDiv, pixel, constant(width * height));
    const auto signedValue = [&](std::uint32_t value) {
        const auto result = module.AllocateId();
        module.AddFunction(spv::OpBitcast, i32, result, value);
        return result;
    };
    const auto coordinate = module.AllocateId();
    if (arrayed) module.AddFunction(spv::OpCompositeConstruct, coordinateType, coordinate, signedValue(x), signedValue(y), signedValue(z));
    else module.AddFunction(spv::OpCompositeConstruct, coordinateType, coordinate, signedValue(x), signedValue(y));
    const auto object = module.AllocateId();
    module.AddFunction(spv::OpLoad, imageType, object, image);
    const auto value = module.AllocateId();
    module.AddFunction(spv::OpImageFetch, v4, value, object, coordinate, spv::ImageOperandsSampleMask, binary(spv::OpUMod, index, constant(fragments)));
    const auto pointer = module.AllocateId();
    module.AddFunction(spv::OpAccessChain, module.Type(spv::OpTypePointer, spv::StorageClassStorageBuffer, v4), pointer, buffer, constant(0u), binary(spv::OpIAdd, index, constant(1u)));
    module.AddFunction(spv::OpStore, pointer, value);
    module.AddFunction(spv::OpReturn);
    module.AddFunction(spv::OpFunctionEnd);
    module.EmitEntryPoint(spv::ExecutionModelGLCompute, main, "main", {group});
    module.AddExecutionMode(main, spv::ExecutionModeLocalSize, 1u, 1u, 1u);
    return module.Finalize();
}

class Fetch {
public:
    Fetch(const Context& context, const Texture& texture, Buffer& output, std::span<const std::uint32_t> code, bool firstLayer = false) : Fetch(context, std::array{VkDescriptorImageInfo{VK_NULL_HANDLE, firstLayer ? texture.FirstLayerView() : texture.View(), texture.Layout()}}, output, code) {}
    Fetch(const Context& context, std::span<const VkDescriptorImageInfo> images, Buffer& output, std::span<const std::uint32_t> code) : context(context) {
        try {
            const auto imageBinding = [](std::size_t index) { return index == 0u ? 0u : static_cast<std::uint32_t>(index) + 1u; };
            std::vector<VkDescriptorSetLayoutBinding> bindings{{1u, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1u, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}};
            for (std::size_t index = 0u; index < images.size(); ++index) bindings.push_back({imageBinding(index), VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1u, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
            VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
            info.bindingCount = static_cast<std::uint32_t>(bindings.size());
            info.pBindings = bindings.data();
            Check(context.Function<PFN_vkCreateDescriptorSetLayout>("vkCreateDescriptorSetLayout")(context.device, &info, nullptr, &setLayout), "fetch descriptor layout");
            const std::array<VkDescriptorPoolSize, 2> sizes{{{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, static_cast<std::uint32_t>(images.size())}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1u}}};
            VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
            poolInfo.maxSets = 1u;
            poolInfo.poolSizeCount = 2u;
            poolInfo.pPoolSizes = sizes.data();
            Check(context.Function<PFN_vkCreateDescriptorPool>("vkCreateDescriptorPool")(context.device, &poolInfo, nullptr, &pool), "fetch descriptor pool");
            const VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, pool, 1u, &setLayout};
            Check(context.Function<PFN_vkAllocateDescriptorSets>("vkAllocateDescriptorSets")(context.device, &allocate, &set), "fetch descriptor set");
            const VkDescriptorBufferInfo buffer{output.Handle(), 0u, output.Bytes().size()};
            std::vector<VkWriteDescriptorSet> writes{{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 1u, 0u, 1u, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &buffer, nullptr}};
            for (std::size_t index = 0u; index < images.size(); ++index) writes.push_back({VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, imageBinding(index), 0u, 1u, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &images[index], nullptr, nullptr});
            context.Function<PFN_vkUpdateDescriptorSets>("vkUpdateDescriptorSets")(context.device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0u, nullptr);
            const VkPushConstantRange base{VK_SHADER_STAGE_COMPUTE_BIT, 0u, sizeof(std::uint32_t)};
            VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
            layoutInfo.setLayoutCount = 1u;
            layoutInfo.pSetLayouts = &setLayout;
            layoutInfo.pushConstantRangeCount = 1u;
            layoutInfo.pPushConstantRanges = &base;
            Check(context.Function<PFN_vkCreatePipelineLayout>("vkCreatePipelineLayout")(context.device, &layoutInfo, nullptr, &layout), "fetch pipeline layout");
            VkShaderModuleCreateInfo shaderInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            shaderInfo.codeSize = code.size_bytes();
            shaderInfo.pCode = code.data();
            Check(context.Function<PFN_vkCreateShaderModule>("vkCreateShaderModule")(context.device, &shaderInfo, nullptr, &module), "fetch shader module");
            VkComputePipelineCreateInfo pipelineInfo{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
            pipelineInfo.layout = layout;
            pipelineInfo.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0u, VK_SHADER_STAGE_COMPUTE_BIT, module, "main", nullptr};
            Check(context.Function<PFN_vkCreateComputePipelines>("vkCreateComputePipelines")(context.device, VK_NULL_HANDLE, 1u, &pipelineInfo, nullptr, &pipeline), "fetch pipeline");
        } catch (...) { release(); throw; }
    }
    ~Fetch() { release(); }
    void Run(VkCommandBuffer commands, std::uint32_t groups) const {
        context.BindComputePipeline(commands, pipeline);
        context.Function<PFN_vkCmdBindDescriptorSets>("vkCmdBindDescriptorSets")(commands, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0u, 1u, &set, 0u, nullptr);
        const auto push = context.Function<PFN_vkCmdPushConstants>("vkCmdPushConstants");
        const auto dispatch = context.Function<PFN_vkCmdDispatch>("vkCmdDispatch");
        const auto limit = context.limits.maxComputeWorkGroupCount[0];
        for (std::uint32_t base = 0u; base < groups;) {
            const auto count = std::min(limit, groups - base);
            push(commands, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0u, sizeof(base), &base);
            dispatch(commands, count, 1u, 1u);
            base += count;
        }
    }
private:
    void release() noexcept {
        if (pipeline) context.Function<PFN_vkDestroyPipeline>("vkDestroyPipeline")(context.device, pipeline, nullptr);
        if (module) context.Function<PFN_vkDestroyShaderModule>("vkDestroyShaderModule")(context.device, module, nullptr);
        if (layout) context.Function<PFN_vkDestroyPipelineLayout>("vkDestroyPipelineLayout")(context.device, layout, nullptr);
        if (pool) context.Function<PFN_vkDestroyDescriptorPool>("vkDestroyDescriptorPool")(context.device, pool, nullptr);
        if (setLayout) context.Function<PFN_vkDestroyDescriptorSetLayout>("vkDestroyDescriptorSetLayout")(context.device, setLayout, nullptr);
    }
    Context context;
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkShaderModule module = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
};

std::vector<std::uint32_t> DepthStencilFetchShader(std::uint32_t width, std::uint32_t height, std::uint32_t fragments) {
    ShaderRecompiler::SpirvModule module;
    module.EmitCapability(spv::CapabilityShader);
    module.AddMemoryModel(spv::AddressingModelLogical, spv::MemoryModelGLSL450);
    const auto u32 = module.Type(spv::OpTypeInt, 32u, 0u);
    const auto i32 = module.Type(spv::OpTypeInt, 32u, 1u);
    const auto f32 = module.Type(spv::OpTypeFloat, 32u);
    const auto u4 = module.Type(spv::OpTypeVector, u32, 4u);
    const auto f4 = module.Type(spv::OpTypeVector, f32, 4u);
    const auto v3 = module.Type(spv::OpTypeVector, u32, 3u);
    const auto v2 = module.Type(spv::OpTypeVector, i32, 2u);
    const auto voidType = module.Type(spv::OpTypeVoid);
    const auto constant = [&](std::uint32_t value) { return module.Constant(spv::OpConstant, u32, value); };
    const auto array = module.Type(spv::OpTypeRuntimeArray, u4);
    module.AddAnnotation(spv::OpDecorate, array, spv::DecorationArrayStride, 16u);
    const auto block = module.Type(spv::OpTypeStruct, array);
    module.AddAnnotation(spv::OpDecorate, block, spv::DecorationBlock);
    module.AddAnnotation(spv::OpMemberDecorate, block, 0u, spv::DecorationOffset, 0u);
    const auto buffer = module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassStorageBuffer, block), spv::StorageClassStorageBuffer);
    module.AddAnnotation(spv::OpDecorate, buffer, spv::DecorationDescriptorSet, 0u);
    module.AddAnnotation(spv::OpDecorate, buffer, spv::DecorationBinding, 1u);
    const auto depthType = module.Type(spv::OpTypeImage, f32, spv::Dim2D, 0u, 0u, 1u, 1u, spv::ImageFormatUnknown);
    const auto stencilType = module.Type(spv::OpTypeImage, u32, spv::Dim2D, 0u, 0u, 1u, 1u, spv::ImageFormatUnknown);
    const auto depth = module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassUniformConstant, depthType), spv::StorageClassUniformConstant);
    module.AddAnnotation(spv::OpDecorate, depth, spv::DecorationDescriptorSet, 0u);
    module.AddAnnotation(spv::OpDecorate, depth, spv::DecorationBinding, 0u);
    const auto stencil = module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassUniformConstant, stencilType), spv::StorageClassUniformConstant);
    module.AddAnnotation(spv::OpDecorate, stencil, spv::DecorationDescriptorSet, 0u);
    module.AddAnnotation(spv::OpDecorate, stencil, spv::DecorationBinding, 2u);
    const auto group = module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassInput, v3), spv::StorageClassInput);
    module.AddAnnotation(spv::OpDecorate, group, spv::DecorationBuiltIn, spv::BuiltInWorkgroupId);
    const auto main = module.AllocateId();
    module.AddFunction(spv::OpFunction, voidType, main, spv::FunctionControlMaskNone, module.Type(spv::OpTypeFunction, voidType));
    module.AddFunction(spv::OpLabel, module.AllocateId());
    const auto index = FetchGroupIndex(module, u32, v3, group);
    const auto operation = [&](spv::Op op, std::uint32_t type, auto... operands) {
        const auto result = module.AllocateId();
        module.AddFunction(op, type, result, operands...);
        return result;
    };
    const auto pixel = operation(spv::OpUDiv, u32, index, constant(fragments));
    const auto sample = operation(spv::OpUMod, u32, index, constant(fragments));
    const auto x = operation(spv::OpBitcast, i32, operation(spv::OpUMod, u32, pixel, constant(width)));
    const auto y = operation(spv::OpBitcast, i32, operation(spv::OpUMod, u32, operation(spv::OpUDiv, u32, pixel, constant(width)), constant(height)));
    const auto coordinate = operation(spv::OpCompositeConstruct, v2, x, y);
    const auto depthValue = operation(spv::OpImageFetch, f4, operation(spv::OpLoad, depthType, depth), coordinate, spv::ImageOperandsSampleMask, sample);
    const auto stencilValue = operation(spv::OpImageFetch, u4, operation(spv::OpLoad, stencilType, stencil), coordinate, spv::ImageOperandsSampleMask, sample);
    const auto depthBits = operation(spv::OpBitcast, u32, operation(spv::OpCompositeExtract, f32, depthValue, 0u));
    const auto value = operation(spv::OpCompositeConstruct, u4, depthBits, operation(spv::OpCompositeExtract, u32, stencilValue, 0u), operation(spv::OpCompositeExtract, u32, stencilValue, 1u), operation(spv::OpCompositeExtract, u32, stencilValue, 3u));
    const auto pointer = operation(spv::OpAccessChain, module.Type(spv::OpTypePointer, spv::StorageClassStorageBuffer, u4), buffer, constant(0u), operation(spv::OpIAdd, u32, index, constant(1u)));
    module.AddFunction(spv::OpStore, pointer, value);
    module.AddFunction(spv::OpReturn);
    module.AddFunction(spv::OpFunctionEnd);
    module.EmitEntryPoint(spv::ExecutionModelGLCompute, main, "main", {group});
    module.AddExecutionMode(main, spv::ExecutionModeLocalSize, 1u, 1u, 1u);
    return module.Finalize();
}

std::vector<std::uint32_t> DepthVertexShader() {
    ShaderRecompiler::SpirvModule module;
    module.EmitCapability(spv::CapabilityShader);
    module.AddMemoryModel(spv::AddressingModelLogical, spv::MemoryModelGLSL450);
    const auto f32 = module.Type(spv::OpTypeFloat, 32u);
    const auto i32 = module.Type(spv::OpTypeInt, 32u, 1u);
    const auto boolean = module.Type(spv::OpTypeBool);
    const auto v4 = module.Type(spv::OpTypeVector, f32, 4u);
    const auto voidType = module.Type(spv::OpTypeVoid);
    const auto index = module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassInput, i32), spv::StorageClassInput);
    const auto position = module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassOutput, v4), spv::StorageClassOutput);
    module.AddAnnotation(spv::OpDecorate, index, spv::DecorationBuiltIn, spv::BuiltInVertexIndex);
    module.AddAnnotation(spv::OpDecorate, position, spv::DecorationBuiltIn, spv::BuiltInPosition);
    const auto main = module.AllocateId();
    module.AddFunction(spv::OpFunction, voidType, main, spv::FunctionControlMaskNone, module.Type(spv::OpTypeFunction, voidType));
    module.AddFunction(spv::OpLabel, module.AllocateId());
    const auto loaded = module.AllocateId();
    module.AddFunction(spv::OpLoad, i32, loaded, index);
    const auto coordinate = [&](std::uint32_t vertex) {
        const auto equal = module.AllocateId(), value = module.AllocateId();
        module.AddFunction(spv::OpIEqual, boolean, equal, loaded, module.Constant(spv::OpConstant, i32, vertex));
        module.AddFunction(spv::OpSelect, f32, value, equal, module.Constant(spv::OpConstant, f32, std::bit_cast<std::uint32_t>(3.0f)), module.Constant(spv::OpConstant, f32, std::bit_cast<std::uint32_t>(-1.0f)));
        return value;
    };
    const auto value = module.AllocateId();
    module.AddFunction(spv::OpCompositeConstruct, v4, value, coordinate(1u), coordinate(2u), module.Constant(spv::OpConstant, f32, 0u), module.Constant(spv::OpConstant, f32, std::bit_cast<std::uint32_t>(1.0f)));
    module.AddFunction(spv::OpStore, position, value);
    module.AddFunction(spv::OpReturn);
    module.AddFunction(spv::OpFunctionEnd);
    module.EmitEntryPoint(spv::ExecutionModelVertex, main, "main", {index, position});
    return module.Finalize();
}

std::vector<std::uint32_t> DepthFragmentShader() {
    ShaderRecompiler::SpirvModule module;
    module.EmitCapability(spv::CapabilityShader);
    module.AddMemoryModel(spv::AddressingModelLogical, spv::MemoryModelGLSL450);
    const auto f32 = module.Type(spv::OpTypeFloat, 32u);
    const auto u32 = module.Type(spv::OpTypeInt, 32u, 0u);
    const auto voidType = module.Type(spv::OpTypeVoid);
    const auto block = module.Type(spv::OpTypeStruct, f32);
    module.AddAnnotation(spv::OpDecorate, block, spv::DecorationBlock);
    module.AddAnnotation(spv::OpMemberDecorate, block, 0u, spv::DecorationOffset, 0u);
    const auto push = module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassPushConstant, block), spv::StorageClassPushConstant);
    const auto depth = module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassOutput, f32), spv::StorageClassOutput);
    module.AddAnnotation(spv::OpDecorate, depth, spv::DecorationBuiltIn, spv::BuiltInFragDepth);
    const auto main = module.AllocateId();
    module.AddFunction(spv::OpFunction, voidType, main, spv::FunctionControlMaskNone, module.Type(spv::OpTypeFunction, voidType));
    module.AddFunction(spv::OpLabel, module.AllocateId());
    const auto pointer = module.AllocateId(), value = module.AllocateId();
    module.AddFunction(spv::OpAccessChain, module.Type(spv::OpTypePointer, spv::StorageClassPushConstant, f32), pointer, push, module.Constant(spv::OpConstant, u32, 0u));
    module.AddFunction(spv::OpLoad, f32, value, pointer);
    module.AddFunction(spv::OpStore, depth, value);
    module.AddFunction(spv::OpReturn);
    module.AddFunction(spv::OpFunctionEnd);
    module.EmitEntryPoint(spv::ExecutionModelFragment, main, "main", {depth});
    module.AddExecutionMode(main, spv::ExecutionModeOriginUpperLeft);
    module.AddExecutionMode(main, spv::ExecutionModeDepthReplacing);
    return module.Finalize();
}

std::vector<std::uint32_t> DepthFeedbackFragmentShader(std::uint32_t binding, bool sampling, float constantDepth = 0.0f, std::uint32_t width = 0u) {
    ShaderRecompiler::SpirvModule module;
    module.EmitCapability(spv::CapabilityShader);
    module.AddMemoryModel(spv::AddressingModelLogical, spv::MemoryModelGLSL450);
    const auto f32 = module.Type(spv::OpTypeFloat, 32u);
    const auto i32 = module.Type(spv::OpTypeInt, 32u, 1u);
    const auto v4 = module.Type(spv::OpTypeVector, f32, 4u);
    const auto v2 = module.Type(spv::OpTypeVector, i32, 2u);
    const auto voidType = module.Type(spv::OpTypeVoid);
    const auto imageType = module.Type(spv::OpTypeImage, f32, spv::Dim2D, 0u, 0u, 1u, 1u, spv::ImageFormatUnknown);
    const auto imageArray = module.Type(spv::OpTypeArray, imageType, module.Constant(spv::OpConstant, i32, 1u));
    const auto image = sampling ? module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassUniformConstant, imageArray), spv::StorageClassUniformConstant) : 0u;
    const auto u32 = module.Type(spv::OpTypeInt, 32u, 0u);
    std::uint32_t output = 0u;
    if (sampling) {
        module.AddAnnotation(spv::OpDecorate, image, spv::DecorationDescriptorSet, ShaderRecompiler::RuntimeAbi::DescriptorSet);
        module.AddAnnotation(spv::OpDecorate, image, spv::DecorationBinding, binding);
        const auto values = module.Type(spv::OpTypeRuntimeArray, u32);
        module.AddAnnotation(spv::OpDecorate, values, spv::DecorationArrayStride, 4u);
        const auto block = module.Type(spv::OpTypeStruct, values);
        module.AddAnnotation(spv::OpDecorate, block, spv::DecorationBlock);
        module.AddAnnotation(spv::OpMemberDecorate, block, 0u, spv::DecorationOffset, 0u);
        const auto blocks = module.Type(spv::OpTypeArray, block, module.Constant(spv::OpConstant, i32, 1u));
        output = module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassStorageBuffer, blocks), spv::StorageClassStorageBuffer);
        module.AddAnnotation(spv::OpDecorate, output, spv::DecorationDescriptorSet, ShaderRecompiler::RuntimeAbi::DescriptorSet);
        module.AddAnnotation(spv::OpDecorate, output, spv::DecorationBinding, 0u);
    }
    const auto depth = module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassOutput, f32), spv::StorageClassOutput);
    module.AddAnnotation(spv::OpDecorate, depth, spv::DecorationBuiltIn, spv::BuiltInFragDepth);
    std::vector<std::uint32_t> interfaces{depth};
    std::uint32_t position = 0u;
    if (sampling) {
        position = module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassInput, v4), spv::StorageClassInput);
        module.AddAnnotation(spv::OpDecorate, position, spv::DecorationBuiltIn, spv::BuiltInFragCoord);
        interfaces.push_back(position);
    }
    const auto zero = module.Constant(spv::OpConstant, i32, 0u);
    const auto main = module.AllocateId();
    module.AddFunction(spv::OpFunction, voidType, main, spv::FunctionControlMaskNone, module.Type(spv::OpTypeFunction, voidType));
    module.AddFunction(spv::OpLabel, module.AllocateId());
    auto value = module.Constant(spv::OpConstant, f32, std::bit_cast<std::uint32_t>(constantDepth));
    if (sampling) {
        const auto pixel = module.AllocateId(), x = module.AllocateId(), y = module.AllocateId();
        const auto column = module.AllocateId(), row = module.AllocateId(), coordinate = module.AllocateId();
        module.AddFunction(spv::OpLoad, v4, pixel, position);
        module.AddFunction(spv::OpCompositeExtract, f32, x, pixel, 0u);
        module.AddFunction(spv::OpCompositeExtract, f32, y, pixel, 1u);
        module.AddFunction(spv::OpConvertFToS, i32, column, x);
        module.AddFunction(spv::OpConvertFToS, i32, row, y);
        module.AddFunction(spv::OpCompositeConstruct, v2, coordinate, column, row);
        const auto element = module.AllocateId(), object = module.AllocateId(), fetched = module.AllocateId();
        value = module.AllocateId();
        module.AddFunction(spv::OpAccessChain, module.Type(spv::OpTypePointer, spv::StorageClassUniformConstant, imageType), element, image, zero);
        module.AddFunction(spv::OpLoad, imageType, object, element);
        module.AddFunction(spv::OpImageFetch, v4, fetched, object, coordinate, spv::ImageOperandsSampleMask, zero);
        module.AddFunction(spv::OpCompositeExtract, f32, value, fetched, 0u);
        const auto rowStart = module.AllocateId(), index = module.AllocateId(), pointer = module.AllocateId(), bits = module.AllocateId();
        module.AddFunction(spv::OpIMul, i32, rowStart, row, module.Constant(spv::OpConstant, i32, width));
        module.AddFunction(spv::OpIAdd, i32, index, rowStart, column);
        module.AddFunction(spv::OpBitcast, u32, bits, value);
        module.AddFunction(spv::OpAccessChain, module.Type(spv::OpTypePointer, spv::StorageClassStorageBuffer, u32), pointer, output, zero, zero, index);
        module.AddFunction(spv::OpStore, pointer, bits);
    }
    module.AddFunction(spv::OpStore, depth, value);
    module.AddFunction(spv::OpReturn);
    module.AddFunction(spv::OpFunctionEnd);
    module.EmitEntryPoint(spv::ExecutionModelFragment, main, "main", interfaces);
    module.AddExecutionMode(main, spv::ExecutionModeOriginUpperLeft);
    module.AddExecutionMode(main, spv::ExecutionModeDepthReplacing);
    return module.Finalize();
}

struct StencilUse {
    VkCompareOp compare;
    VkStencilOp pass;
    std::uint8_t reference;
};

class DepthRaster {
public:
    DepthRaster(const Context& context, const DepthTarget& target, VkImageView view, std::optional<StencilUse> stencil = std::nullopt, bool perPixel = false, bool perSampleStencil = false) : context(context), extent(target.extent), samples(target.samples), stencil(stencil), perSampleStencil(perSampleStencil), shared(&Pipelines(context, target, stencil, perPixel)) {
        VkFramebufferCreateInfo framebufferInfo{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        framebufferInfo.renderPass = shared->pass;
        framebufferInfo.attachmentCount = 1u;
        framebufferInfo.pAttachments = &view;
        framebufferInfo.width = extent.width;
        framebufferInfo.height = extent.height;
        framebufferInfo.layers = 1u;
        Check(context.Function<PFN_vkCreateFramebuffer>("vkCreateFramebuffer")(context.device, &framebufferInfo, nullptr, &framebuffer), "depth sample framebuffer");
    }
    DepthRaster(const DepthRaster&) = delete;
    DepthRaster& operator=(const DepthRaster&) = delete;
    ~DepthRaster() { context.Function<PFN_vkDestroyFramebuffer>("vkDestroyFramebuffer")(context.device, framebuffer, nullptr); }
    void Run(VkCommandBuffer commands, float offset) const {
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
        VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        begin.renderPass = shared->pass;
        begin.framebuffer = framebuffer;
        begin.renderArea = {{0, 0}, extent};
        context.Function<PFN_vkCmdBeginRenderPass>("vkCmdBeginRenderPass")(commands, &begin, VK_SUBPASS_CONTENTS_INLINE);
        CommandState state;
        state.Begin(commands, false);
        for (std::uint32_t sample = 0u; sample < samples; ++sample) {
            const auto value = offset + static_cast<float>(sample + 1u) / 16.0f;
            state.BindPipeline(context, shared->pipelines[sample], 0);
            state.SetStencilReference(context, VK_STENCIL_FACE_FRONT_AND_BACK, stencil ? stencil->reference + (perSampleStencil ? sample : 0u) : 0u);
            context.Function<PFN_vkCmdPushConstants>("vkCmdPushConstants")(commands, shared->layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0u, 4u, &value);
            context.Function<PFN_vkCmdDraw>("vkCmdDraw")(commands, 3u, 1u, 0u, 0u);
        }
        context.Function<PFN_vkCmdEndRenderPass>("vkCmdEndRenderPass")(commands);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    }
    template<typename Depth, typename Reference>
    void RunPixels(VkCommandBuffer commands, Depth depth, Reference reference) const {
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
        VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        begin.renderPass = shared->pass;
        begin.framebuffer = framebuffer;
        begin.renderArea = {{0, 0}, extent};
        context.Function<PFN_vkCmdBeginRenderPass>("vkCmdBeginRenderPass")(commands, &begin, VK_SUBPASS_CONTENTS_INLINE);
        CommandState state;
        state.Begin(commands, false);
        for (std::uint32_t sample = 0u; sample < samples; ++sample) {
            state.BindPipeline(context, shared->pipelines[sample], 0);
            for (std::uint32_t y = 0u; y < extent.height; ++y) {
                for (std::uint32_t x = 0u; x < extent.width; ++x) {
                    const float value = depth(x, y, sample);
                    context.Function<PFN_vkCmdPushConstants>("vkCmdPushConstants")(commands, shared->layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0u, 4u, &value);
                    const VkViewport viewport{static_cast<float>(x), static_cast<float>(y), 1.0f, 1.0f, 0.0f, 1.0f};
                    state.SetViewport(context, viewport);
                    state.SetScissor(context, VkRect2D{{0, 0}, extent});
                    state.SetStencilReference(context, VK_STENCIL_FACE_FRONT_AND_BACK, reference(x, y, sample));
                    context.Function<PFN_vkCmdDraw>("vkCmdDraw")(commands, 3u, 1u, 0u, 0u);
                }
            }
        }
        context.Function<PFN_vkCmdEndRenderPass>("vkCmdEndRenderPass")(commands);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    }
    template<typename Reference>
    void RunPerPixel(VkCommandBuffer commands, float offset, Reference reference) const {
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
        VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        begin.renderPass = shared->pass;
        begin.framebuffer = framebuffer;
        begin.renderArea = {{0, 0}, extent};
        context.Function<PFN_vkCmdBeginRenderPass>("vkCmdBeginRenderPass")(commands, &begin, VK_SUBPASS_CONTENTS_INLINE);
        CommandState state;
        state.Begin(commands, false);
        for (std::uint32_t sample = 0u; sample < samples; ++sample) {
            const auto value = offset + static_cast<float>(sample + 1u) / 16.0f;
            state.BindPipeline(context, shared->pipelines[sample], 0);
            context.Function<PFN_vkCmdPushConstants>("vkCmdPushConstants")(commands, shared->layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0u, 4u, &value);
            for (std::uint32_t row = extent.height; row-- > 0u;) {
                for (std::uint32_t column = extent.width; column-- > 0u;) {
                    const auto x = column, y = row;
                    const VkViewport viewport{static_cast<float>(column), static_cast<float>(row), 1.0f, 1.0f, 0.0f, 1.0f};
                    state.SetViewport(context, viewport);
                    state.SetScissor(context, VkRect2D{{0, 0}, extent});
                    state.SetStencilReference(context, VK_STENCIL_FACE_FRONT_AND_BACK, reference(x, y, sample));
                    context.Function<PFN_vkCmdDraw>("vkCmdDraw")(commands, 3u, 1u, 0u, 0u);
                }
            }
        }
        context.Function<PFN_vkCmdEndRenderPass>("vkCmdEndRenderPass")(commands);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    }
private:
    static const DepthRasterPipelines& Pipelines(const Context& context, const DepthTarget& target, const std::optional<StencilUse>& stencil, bool perPixel) {
        const DepthRasterKey key{context.device, target.format, target.samples, target.extent.width, target.extent.height, target.stencilAddress != 0u, stencil.has_value(), stencil ? stencil->compare : VK_COMPARE_OP_NEVER, stencil ? stencil->pass : VK_STENCIL_OP_KEEP, perPixel};
        if (const auto found = depthRasterPipelines.find(key); found != depthRasterPipelines.end()) return found->second;
        auto& entry = depthRasterPipelines.try_emplace(key).first->second;
        entry.owner.device = context.device;
        entry.owner.deviceProc = context.deviceProc;
        try {
            const auto stencilLoad = target.stencilAddress != 0u ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            const auto stencilStore = target.stencilAddress != 0u ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
            const VkAttachmentDescription attachment{0u, target.format, static_cast<VkSampleCountFlagBits>(target.samples), VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE, stencilLoad, stencilStore, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL};
            const VkAttachmentReference reference{0u, VK_IMAGE_LAYOUT_GENERAL};
            VkSubpassDescription subpass{};
            subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
            subpass.pDepthStencilAttachment = &reference;
            VkRenderPassCreateInfo passInfo{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
            passInfo.attachmentCount = 1u;
            passInfo.pAttachments = &attachment;
            passInfo.subpassCount = 1u;
            passInfo.pSubpasses = &subpass;
            Check(context.Function<PFN_vkCreateRenderPass>("vkCreateRenderPass")(context.device, &passInfo, nullptr, &entry.pass), "depth sample render pass");
            const VkPushConstantRange push{VK_SHADER_STAGE_FRAGMENT_BIT, 0u, 4u};
            VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
            layoutInfo.pushConstantRangeCount = 1u;
            layoutInfo.pPushConstantRanges = &push;
            Check(context.Function<PFN_vkCreatePipelineLayout>("vkCreatePipelineLayout")(context.device, &layoutInfo, nullptr, &entry.layout), "depth sample pipeline layout");
            std::array<VkPipelineShaderStageCreateInfo, 2> stages{};
            const std::array codes{DepthVertexShader(), DepthFragmentShader()};
            for (std::uint32_t i = 0u; i < 2u; ++i) {
                VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
                info.codeSize = codes[i].size() * 4u;
                info.pCode = codes[i].data();
                Check(context.Function<PFN_vkCreateShaderModule>("vkCreateShaderModule")(context.device, &info, nullptr, &entry.modules[i]), "depth sample shader");
                stages[i] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0u, i == 0u ? VK_SHADER_STAGE_VERTEX_BIT : VK_SHADER_STAGE_FRAGMENT_BIT, entry.modules[i], "main", nullptr};
            }
            VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
            VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
            assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            const VkViewport viewport{0.0f, 0.0f, static_cast<float>(target.extent.width), static_cast<float>(target.extent.height), 0.0f, 1.0f};
            const VkRect2D scissor{{0, 0}, target.extent};
            VkPipelineViewportStateCreateInfo viewportInfo{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
            viewportInfo.viewportCount = viewportInfo.scissorCount = 1u;
            viewportInfo.pViewports = &viewport;
            viewportInfo.pScissors = &scissor;
            VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
            raster.polygonMode = VK_POLYGON_MODE_FILL;
            raster.cullMode = VK_CULL_MODE_NONE;
            raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
            raster.lineWidth = 1.0f;
            VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
            multisample.rasterizationSamples = static_cast<VkSampleCountFlagBits>(target.samples);
            VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
            depth.depthTestEnable = depth.depthWriteEnable = VK_TRUE;
            depth.depthCompareOp = VK_COMPARE_OP_ALWAYS;
            if (stencil) {
                depth.stencilTestEnable = VK_TRUE;
                depth.front = depth.back = {VK_STENCIL_OP_KEEP, stencil->pass, VK_STENCIL_OP_KEEP, stencil->compare, 0xffu, 0xffu, 0u};
            }
            VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
            constexpr std::array<VkDynamicState, 3> dynamicStates{VK_DYNAMIC_STATE_STENCIL_REFERENCE, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_VIEWPORT};
            VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
            dynamic.dynamicStateCount = perPixel ? 3u : 1u;
            dynamic.pDynamicStates = dynamicStates.data();
            VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
            info.pDynamicState = &dynamic;
            info.stageCount = 2u;
            info.pStages = stages.data();
            info.pVertexInputState = &input;
            info.pInputAssemblyState = &assembly;
            info.pViewportState = &viewportInfo;
            info.pRasterizationState = &raster;
            info.pMultisampleState = &multisample;
            info.pDepthStencilState = &depth;
            info.pColorBlendState = &blend;
            info.layout = entry.layout;
            info.renderPass = entry.pass;
            entry.pipelines.resize(target.samples, VK_NULL_HANDLE);
            for (std::uint32_t sample = 0u; sample < target.samples; ++sample) {
                const auto mask = 1u << sample;
                multisample.pSampleMask = &mask;
                Check(context.Function<PFN_vkCreateGraphicsPipelines>("vkCreateGraphicsPipelines")(context.device, VK_NULL_HANDLE, 1u, &info, nullptr, &entry.pipelines[sample]), "depth sample pipeline");
            }
        } catch (...) { depthRasterPipelines.erase(key); throw; }
        return entry;
    }
    Context context;
    VkExtent2D extent;
    std::uint32_t samples;
    std::optional<StencilUse> stencil;
    bool perSampleStencil;
    const DepthRasterPipelines* shared;
    VkFramebuffer framebuffer = VK_NULL_HANDLE;
};

std::vector<std::uint32_t> SingleSampleFetchShader(std::uint32_t width, std::uint32_t height) {
    auto code = FetchShader(width, height, 1u, false, true);
    for (std::size_t word = 5u; word < code.size();) {
        const auto count = code[word] >> 16u;
        const auto opcode = code[word] & 0xffffu;
        if (opcode == spv::OpTypeImage && count > 6u) code[word + 6u] = 0u;
        if (opcode == spv::OpImageFetch && count > 5u && code[word + 5u] == spv::ImageOperandsSampleMask) code[word + 5u] = spv::ImageOperandsLodMask;
        word += count != 0u ? count : 1u;
    }
    return code;
}

std::array<std::uint32_t, 8> DepthSampleWords(const DepthTarget& target) {
    const auto base = (target.address | target.pipeBankXor) >> 8u;
    const auto metadata = target.htileAddress >> 8u;
    const auto format = target.format == VK_FORMAT_D16_UNORM ? 7u : 22u;
    const auto count = static_cast<std::uint32_t>(std::countr_zero(target.samples));
    const auto width = target.extent.width - 1u, height = target.extent.height - 1u;
    return {static_cast<std::uint32_t>(base), static_cast<std::uint32_t>((base >> 32u) & 255u) | (format << 20u) | ((width & 3u) << 30u), (width >> 2u) | (height << 14u), (14u << 28u) | (24u << 20u) | (count << 16u) | 0x204u, 0u, count << 4u, (target.iterate256 ? 1u << 10u : 0u) | (target.htilePipeAligned ? 1u << 19u : 0u) | (1u << 21u) | (static_cast<std::uint32_t>(metadata & 255u) << 24u), static_cast<std::uint32_t>(metadata >> 8u)};
}

enum class PublicationWrite { None, Pages, Queued, PaddingSameValue, Completion, Concurrent, CopyRace, LateStore, PlaneStore, TargetsHeld, Retired, ColorAcquisition, DrawAlias, DrawPending, AliasImported, AliasDrawnAfterImport, StencilAliasImported, StencilAliasRefilled, StencilAliasDrawnAfterImport, Reuse, DccAcquisition, ImportBeforeDraw, ImportDuringClear, StoreBeforeDraw, ImportThenStoreBeforeDraw, StoreInCapture, DriverSameDepth, DriverSameStencil, DriverSameHtile, SameDepth, SameStencil, SameHtile, ChangedHull, Possible, ImportSameValue, ImportThenSameDepth };
void CheckGuardedWrite() {
    TargetMemory memory(65536u, true);
    for (const std::size_t head : {0u, 1u, 3u, 8u}) {
        for (const std::size_t size : {32u, 29u, 16u, 5u, 1u}) {
            for (const auto scenario : {0u, 1u, 2u}) {
                std::vector<std::byte> snapshot(size), host(size);
                for (std::size_t index = 0u; index < size; ++index) snapshot[index] = static_cast<std::byte>(0x11u + index);
                host = snapshot;
                const std::array<std::size_t, 3> changed{0u, size / 2u, size - 1u};
                for (const auto index : changed) host[index] = static_cast<std::byte>(0x22u + index);
                auto* destination = memory.Data() + head;
                std::memcpy(destination, snapshot.data(), size);
                const std::size_t late = scenario == 1u ? changed[1] : size > 3u ? 1u : 0u;
                const bool lateChanged = std::ranges::find(changed, late) != changed.end();
                if (scenario != 0u) destination[late] = std::byte{0x7e};
                const auto lost = AgcDriver::GuestMemory::WriteChangedIfHeld(reinterpret_cast<std::uint64_t>(destination), host, snapshot, 0u);
                if (scenario == 0u) {
                    Require(lost == 0u && std::equal(host.begin(), host.end(), destination), "a guarded publication store of untouched bytes was refused or incomplete");
                } else {
                    Require(destination[late] == std::byte{0x7e}, "a guarded publication store overwrote a guest byte stored after the snapshot");
                    Require(lateChanged ? lost != 0u : lost == 0u, "a guarded publication store miscounted a guest byte stored after the snapshot");
                    if (!lateChanged) {
                        for (std::size_t index = 0u; index < size; ++index) Require(destination[index] == (index == late ? std::byte{0x7e} : host[index]), "a guarded publication store missed a byte next to a guest byte it kept");
                    }
                }
            }
        }
    }
}

enum class PublicationUnmap { None, Middle, Head, Tail, EmptyDepth, EmptyStencil, EmptyHtile, Remap, Inaccessible };
enum class PublicationClear { None, Clear, Redraw, Different, Stencil, StencilRedraw, StencilSameRedraw, QueuedStencilRedraw };
enum class PublicationClearTiming { Eager, Deferred, DeferredQueued };
std::barrier<>* publicationReadBarrier = nullptr;
volatile std::byte* captureStoreTarget = nullptr;
int captureStoreWalk = 0;
int captureWalks = 0;
std::string captureRefusal;
std::function<void(DepthPublicationStage)> publicationAction;

struct PublicationHookScope {
    explicit PublicationHookScope(std::function<void(DepthPublicationStage)> action) {
        publicationAction = std::move(action);
        SetDepthPublicationHookForTest(+[](DepthPublicationStage stage) { publicationAction(stage); });
    }
    ~PublicationHookScope() { SetDepthPublicationHookForTest(nullptr); publicationAction = {}; }
};

class PublicationTimeout {
public:
    PublicationTimeout() : watcher([this] {
        std::unique_lock lock(mutex);
        if (!condition.wait_for(lock, std::chrono::seconds(5), [this] { return finished; })) std::_Exit(1);
    }) {}
    ~PublicationTimeout() {
        std::lock_guard lock(mutex);
        finished = true;
        condition.notify_one();
    }
private:
    std::mutex mutex;
    std::condition_variable condition;
    bool finished = false;
    std::jthread watcher;
};

constexpr std::size_t HtileBlockBytes(bool pipeAligned) {
    return pipeAligned ? 32768u : 4096u;
}

void CheckDepthPublication(Context context, std::uint32_t samples, PublicationWrite write, bool depthOnly, PublicationUnmap unmap = PublicationUnmap::None, PublicationClear clear = PublicationClear::None, std::unique_lock<AgcDriver::GuestMemory::GpuMutexType>* gpuLock = nullptr, PublicationClearTiming timing = PublicationClearTiming::Eager, bool pipeAligned = true) {
    constexpr VkExtent2D extent{129u, 3u};
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, samples));
    const auto metadataBytes = HtileBlockBytes(pipeAligned);
    TargetMemory memory(depthBytes, true), stencil(stencilBytes, true), metadata(65536u, true);
    std::memset(stencil.Data(), 0x5a, stencilBytes);
    std::memset(metadata.Data(), 0, 65536u);
    DepthTarget target{memory.Address(), stencil.Address(), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 0.0f, 0x5au, metadata.Address(), !depthOnly, samples};
    target.depthSwizzle = 24u;
    target.pipeBankXor = samples == 2u ? 0u : 0x8c00u;
    target.iterate256 = samples != 8u;
    target.htilePipeAligned = pipeAligned;
    target.htileDepthOnly = depthOnly;
    const MultisampleTextureLayout depthLayout(TextureTileMode::kZ64KBX, 4u, samples, extent.width, extent.height, 1u, target.pipeBankXor);
    const MultisampleTextureLayout stencilLayout(TextureTileMode::kZ64KBX, 1u, samples, extent.width, extent.height, 1u, target.pipeBankXor);
    Recorder recorder(context);
    recorder.Activate();
    std::unique_ptr<DepthRaster> raster;
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); ClearMultisampleTargets(context.device); }
    } cleanup{recorder, context};
    const bool stencilAlias = write == PublicationWrite::StencilAliasImported || write == PublicationWrite::StencilAliasRefilled || write == PublicationWrite::StencilAliasDrawnAfterImport;
    const bool importedAlias = stencilAlias || write == PublicationWrite::AliasImported || write == PublicationWrite::AliasDrawnAfterImport;
    const bool aliasDrawn = write == PublicationWrite::AliasDrawnAfterImport || write == PublicationWrite::StencilAliasDrawnAfterImport;
    ColorTarget alias{};
    alias.address = alias.surfaceAddress = stencilAlias ? target.stencilAddress : target.address;
    alias.extent = alias.surfaceExtent = extent;
    alias.format = stencilAlias ? VK_FORMAT_R8_UNORM : VK_FORMAT_R32_SFLOAT;
    alias.elementBytes = stencilAlias ? 1u : 4u;
    alias.tileMode = ColorTileMode::RenderTarget;
    alias.samples = samples;
    alias.bytes = extent.width * extent.height * alias.elementBytes;
    const auto aliasBytes = stencilAlias ? stencilBytes : depthBytes;
    const auto fillStencilAlias = [&] {
        Require(MultisampledColorFillAbsorbs(alias.address, stencilBytes, 0x5a5a5a5au), "the R8 colour target over the stencil plane did not absorb its fill");
        NoteDepthMetadataFill(alias.address, stencilBytes, 0x5a5a5a5au);
        NoteColorMetadataFill(alias.address, stencilBytes, 0x5a5a5a5au);
    };
    if (importedAlias) MultisampleTargetView(context, alias);
    if (stencilAlias) fillStencilAlias();
    const auto view = DepthSurfaceView(context, target);
    Require(RepeatDepthSurfaceView(context, target, false, false) == VK_NULL_HANDLE, "native multisample depth unexpectedly acquired a repeat certificate");
    if (importedAlias) Require(MultisampleColorTargetOver(alias.address, aliasBytes).has_value(), "the colour target over the depth or stencil plane was retired by the depth import");
    if (write == PublicationWrite::StencilAliasRefilled) {
        fillStencilAlias();
        Require(DepthSurfaceView(context, target) == view, "a stencil plane fill through its colour alias replaced the native attachment");
    }
    if (aliasDrawn) MultisampleTargetView(context, alias);
    if (write == PublicationWrite::DrawAlias) {
        ColorTarget color{};
        color.address = color.surfaceAddress = target.address;
        color.extent = color.surfaceExtent = extent;
        color.format = VK_FORMAT_R8_UNORM;
        color.elementBytes = 1u;
        color.tileMode = ColorTileMode::RenderTarget;
        color.samples = samples;
        color.bytes = extent.width * extent.height;
        MultisampleTargetView(context, color);
    }
    if (write == PublicationWrite::DrawPending) QueueTargetByteWrite(context, recorder, target.address + depthBytes - 1u, std::byte{0x7e});
    const auto firstSample = depthLayout.Offset(0u, 0u, 0u, 0u);
    auto* const firstByte = reinterpret_cast<volatile std::byte*>(target.address + firstSample);
    const auto touchByImport = [&](std::initializer_list<std::pair<std::uint64_t, std::size_t>> planes) {
        for (const auto& [address, bytes] : planes) {
            Require(AgcDriver::GuestMemory::ImportWatched(address, bytes, [&] {
                for (std::size_t offset = 0u; offset < bytes; offset += 4096u) {
                    auto* const byte = reinterpret_cast<volatile std::byte*>(address + offset);
                    *byte = static_cast<std::byte>(*byte);
                }
                return true;
            }), "native depth capture import-window simulation failed");
        }
    };
    if (write == PublicationWrite::ImportBeforeDraw || write == PublicationWrite::ImportThenStoreBeforeDraw) touchByImport({{target.address, depthBytes}, {target.htileAddress, metadataBytes}, {target.stencilAddress, stencilBytes}});
    if (write == PublicationWrite::StoreBeforeDraw || write == PublicationWrite::ImportThenStoreBeforeDraw) *firstByte = std::byte{0x7e};
    if (write == PublicationWrite::StoreInCapture) {
        struct ResetHook {
            ~ResetHook() { AgcDriver::GuestMemory::SetObservationHookForTest(nullptr); captureStoreTarget = nullptr; }
        } reset;
        captureStoreTarget = firstByte;
        captureWalks = 0;
        AgcDriver::GuestMemory::SetObservationHookForTest(+[](int point) {
            if (point == 1 && ++captureWalks == captureStoreWalk) *captureStoreTarget = std::byte{0x7e};
        });
        NoteDepthSurfaceWrite(context, target);
    } else {
        NoteDepthSurfaceWrite(context, target);
    }
    raster = std::make_unique<DepthRaster>(context, target, view, StencilUse{VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x20u}, false, true);
    raster->Run(recorder.Commands(), 0.25f);
    const bool stencilFill = clear >= PublicationClear::Stencil;
    const bool redraw = clear == PublicationClear::Redraw || clear == PublicationClear::Different || clear >= PublicationClear::StencilRedraw;
    if (clear != PublicationClear::None) {
        target.clearStencil = 0x33u;
        if (clear == PublicationClear::StencilSameRedraw) target.clearStencil = 0x5au;
        if (clear == PublicationClear::Different) target.clearDepth = 1.0f;
        Require(DepthSurfaceView(context, target) == view, "publication clear replaced its native attachment");
        if (stencilFill) {
            NoteDepthMetadataFill(target.stencilAddress, stencilBytes, target.clearStencil * 0x01010101u);
            if (clear == PublicationClear::QueuedStencilRedraw || timing == PublicationClearTiming::DeferredQueued) QueueTargetWordFill(context, recorder, target.stencilAddress, stencilBytes, target.clearStencil * 0x01010101u);
            else AgcDriver::GuestMemory::StoreOwnBytes(target.stencilAddress, stencilBytes, [&] { std::memset(stencil.Data(), target.clearStencil, stencilBytes); });
        } else {
            const std::uint32_t word = clear == PublicationClear::Different ? (depthOnly ? 0xfffffff0u : 0xfffc0000u) : 0u;
            NoteDepthMetadataFill(target.htileAddress, metadataBytes, word);
            if (timing == PublicationClearTiming::DeferredQueued) QueueTargetWordFill(context, recorder, target.htileAddress, metadataBytes, word);
            else AgcDriver::GuestMemory::StoreOwnBytes(target.htileAddress, metadataBytes, [&] { for (std::size_t offset = 0u; offset < metadataBytes; offset += 4u) std::memcpy(metadata.Data() + offset, &word, 4u); });
        }
        if (write == PublicationWrite::ImportDuringClear) touchByImport({{target.address, depthBytes}, {target.stencilAddress, stencilBytes}});
        if (timing == PublicationClearTiming::Eager) {
            Require(DepthSurfaceView(context, target) == view, "publication did not apply its native clear in place");
        }
        if (redraw) {
            NoteDepthSurfaceWrite(context, target);
            raster->Run(recorder.Commands(), 0.5f);
        }
    }
    std::array<std::vector<std::byte>, 3> expected{
        std::vector<std::byte>(depthBytes, std::byte{0xa5}),
        std::vector<std::byte>(metadataBytes),
        std::vector<std::byte>(stencilBytes, static_cast<std::byte>(stencilFill ? target.clearStencil : 0x5a))
    };
    for (std::uint32_t y = 0u; y < extent.height; ++y) {
        for (std::uint32_t x = 0u; x < extent.width; ++x) {
            for (std::uint32_t sample = 0u; sample < samples; ++sample) {
                const auto value = clear == PublicationClear::Clear ? target.clearDepth : (redraw ? 0.5f : 0.25f) + static_cast<float>(sample + 1u) / 16.0f;
                std::memcpy(expected[0].data() + depthLayout.Offset(x, y, 0u, sample), &value, 4u);
                expected[2][stencilLayout.Offset(x, y, 0u, sample)] = static_cast<std::byte>((clear == PublicationClear::Clear && !depthOnly) || clear == PublicationClear::Stencil ? target.clearStencil : 0x20u + sample);
            }
        }
    }
    const std::uint32_t expanded = depthOnly ? 0xfffc000fu : 0xfffff3ffu;
    for (std::size_t offset = 0u; offset < metadataBytes; offset += 4u) std::memcpy(expected[1].data() + offset, &expanded, 4u);
    const std::array addresses{target.address, target.htileAddress, target.stencilAddress};
    const std::array sizes{depthBytes, metadataBytes, stencilBytes};
    if (write == PublicationWrite::Pages) {
        for (std::size_t index = 0u; index < addresses.size(); ++index) {
            const auto first = index == 1u ? 0u : 4096u;
            const auto bytes = std::min<std::size_t>(4096u, sizes[index] - first);
            auto* guest = reinterpret_cast<std::byte*>(addresses[index] + first);
            for (std::size_t offset = 0u; offset < bytes; ++offset) {
                guest[offset] ^= std::byte{0xff};
                expected[index][first + offset] = guest[offset];
            }
        }
    }
    if (write == PublicationWrite::Queued) {
        QueueTargetByteWrite(context, recorder, target.address + depthBytes - 1u, std::byte{0x7e});
        expected[0].back() = std::byte{0x7e};
    }
    if (write == PublicationWrite::PaddingSameValue) {
        std::size_t padding = 0u;
        while (padding < depthBytes && !std::all_of(expected[0].begin() + padding, expected[0].begin() + padding + 4096u, [](std::byte value) { return value == std::byte{0xa5}; })) padding += 4096u;
        Require(padding < depthBytes, "native depth publication fixture needs a padding-only page");
        *reinterpret_cast<volatile std::byte*>(target.address + padding) = std::byte{0xa5};
    }
    const auto guestBytes = [&] {
        std::array<std::vector<std::byte>, 3> bytes;
        for (std::size_t index = 0u; index < addresses.size(); ++index) bytes[index].assign(reinterpret_cast<const std::byte*>(addresses[index]), reinterpret_cast<const std::byte*>(addresses[index]) + sizes[index]);
        return bytes;
    };
    const auto keepsGuest = [&](const std::function<void()>& action, const std::vector<std::pair<std::size_t, std::size_t>>& stored = {}, bool ends = false) {
        const auto held = guestBytes();
        bool refused = false;
        try {
            action();
        } catch (const std::runtime_error&) {
            refused = true;
        }
        const auto now = guestBytes();
        Require(ends || DepthSurfaceAt(target.address), "a native depth publication attempt retired its owner");
        Require(!ends || (!refused && !DepthSurfaceAt(target.address)), "a native depth publication over a page the guest rewrote refused or kept its owner");
        if (refused) {
            Require(held == now, "a refused native depth publication changed guest bytes");
            return;
        }
        for (std::size_t index = 0u; index < now.size(); ++index) {
            for (std::size_t offset = 0u; offset < now[index].size(); ++offset) {
                const bool guestStored = std::ranges::find(stored, std::pair<std::size_t, std::size_t>{index, offset}) != stored.end();
                if (guestStored) Require(now[index][offset] == held[index][offset], "a native depth publication overwrote a byte the guest stored");
                else Require(now[index][offset] == held[index][offset] || now[index][offset] == expected[index][offset], "a native depth publication wrote a byte that is neither the guest's nor the host's");
            }
        }
    };
    if (write == PublicationWrite::Completion) {
        bool ran = false;
        recorder.OnComplete([&] {
            std::array<std::byte, 1> probe;
            keepsGuest([&] { AgcDriver::GuestMemory::Read(target.address, probe); });
            ran = true;
        });
        recorder.Sync();
        Require(ran && DepthSurfaceAt(target.address), "the completion publication check did not run or retired the owner");
    }
    const auto sampleOffset = depthLayout.Offset(0u, 0u, 0u, 0u);
    if (write >= PublicationWrite::DriverSameDepth && write <= PublicationWrite::DriverSameHtile) {
        const auto index = write == PublicationWrite::DriverSameDepth ? 0u : write == PublicationWrite::DriverSameStencil ? 2u : 1u;
        const auto offset = index == 0u ? sampleOffset : index == 2u ? stencilLayout.Offset(0u, 0u, 0u, 0u) : 0u;
        const auto address = addresses[index] + offset;
        const auto value = *reinterpret_cast<const std::byte*>(address);
        AgcDriver::GuestMemory::StoreOwnBytes(address, std::span(&value, 1u));
        expected[index][offset] = value;
    }
    if (write == PublicationWrite::SameDepth) *reinterpret_cast<volatile std::byte*>(target.address + sampleOffset) = std::byte{0xa5};
    if (write == PublicationWrite::SameStencil) *reinterpret_cast<volatile std::byte*>(target.stencilAddress + stencilLayout.Offset(0u, 0u, 0u, 0u)) = std::byte{0x5a};
    if (write == PublicationWrite::SameHtile) *reinterpret_cast<volatile std::byte*>(target.htileAddress) = std::byte{0};
    if (write == PublicationWrite::ChangedHull) {
        const auto page = target.address + (sampleOffset & ~std::uint64_t{4095u});
        std::vector<std::byte> original(4096u, std::byte{0xa5}), changed = original;
        changed.front() ^= std::byte{1};
        changed.back() ^= std::byte{1};
        Require(AgcDriver::GuestMemory::WriteChangedIfHeld(page, changed, original, 0u) == 0u, "the changed-hull fixture store was refused");
    }
    if (write == PublicationWrite::Possible) AgcDriver::GuestMemory::MarkPossiblyWritten(target.address, depthBytes);
    if (write == PublicationWrite::ImportSameValue || write == PublicationWrite::ImportThenSameDepth) {
        Require(AgcDriver::GuestMemory::ImportWatched(target.address, depthBytes, [&] {
            *reinterpret_cast<volatile std::byte*>(target.address + sampleOffset) = std::byte{0xa5};
            return true;
        }), "native depth publication import-window simulation failed");
    }
    if (write == PublicationWrite::ImportThenSameDepth) *reinterpret_cast<volatile std::byte*>(target.address + sampleOffset) = std::byte{0xa5};
    std::array<std::pair<std::size_t, std::size_t>, 3> holes{};
    std::array<std::vector<std::byte>, 3> excluded;
    struct ProtectedHoles {
        std::vector<std::pair<void*, std::size_t>> ranges;
        void Restore() {
            for (const auto& [pointer, bytes] : ranges) {
#ifdef _WIN32
                DWORD previous = 0u;
                Require(VirtualProtect(pointer, bytes, PAGE_READWRITE, &previous) != 0, "cannot restore publication fixture pages");
#else
                Require(mprotect(pointer, bytes, PROT_READ | PROT_WRITE) == 0, "cannot restore publication fixture pages");
#endif
            }
            ranges.clear();
        }
        ~ProtectedHoles() { Restore(); }
    } protectedHoles;
    if (unmap != PublicationUnmap::None) {
        recorder.Sync();
        for (std::size_t index = 0u; index < addresses.size(); ++index) {
            const bool empty = (unmap == PublicationUnmap::EmptyDepth && index == 0u) || (unmap == PublicationUnmap::EmptyHtile && index == 1u) || (unmap == PublicationUnmap::EmptyStencil && index == 2u);
            if (unmap >= PublicationUnmap::EmptyDepth && unmap <= PublicationUnmap::EmptyHtile && !empty) continue;
            if ((unmap == PublicationUnmap::Remap || unmap == PublicationUnmap::Inaccessible) && index == 1u) continue;
            const auto sample = index == 0u ? sampleOffset : index == 2u ? static_cast<std::size_t>(stencilLayout.Offset(0u, 0u, 0u, 0u)) : sizes[index] / 2u;
            auto first = sample == 0u ? 0u : sample - 1u;
            auto last = std::min<std::size_t>(sample + 16u, sizes[index]);
            if (unmap == PublicationUnmap::Head || empty) first = 0u;
            if (unmap == PublicationUnmap::Tail || empty) last = sizes[index];
            if (unmap == PublicationUnmap::Remap || unmap == PublicationUnmap::Inaccessible) {
                first = sample & ~std::size_t{4095u};
                last = first + 4096u;
            }
            holes[index] = {first, last};
            auto* guest = reinterpret_cast<std::byte*>(addresses[index]);
            Require(!std::equal(expected[index].begin() + first, expected[index].begin() + last, guest + first), "publication unmap fixture must discard host-written bytes");
            excluded[index].assign(guest + first, guest + last);
            {
                GuestAllocations::Mutation mutation;
                mutation.Unmap(guest + first, last - first, [&](const void* pointer, std::size_t bytes, const void*, bool) {
                    if (unmap != PublicationUnmap::Inaccessible) return;
#ifdef _WIN32
                    DWORD previous = 0u;
                    Require(VirtualProtect(const_cast<void*>(pointer), bytes, PAGE_NOACCESS, &previous) != 0, "cannot protect publication fixture hole");
#else
                    Require(mprotect(const_cast<void*>(pointer), bytes, PROT_NONE) == 0, "cannot protect publication fixture hole");
#endif
                    protectedHoles.ranges.emplace_back(const_cast<void*>(pointer), bytes);
                });
                Require(!mutation.Overlaps(guest + first, last - first), "publication fixture did not unmap its hole");
                if (unmap == PublicationUnmap::Remap) mutation.Add(guest + first, last - first, true, true, true);
            }
            if (unmap == PublicationUnmap::Remap) {
                std::memset(guest + first, 0x69, last - first);
                excluded[index].assign(guest + first, guest + last);
            }
        }
        Require(DepthSurfaceAt(target.address), "partial unmap prematurely retired the native depth owner");
    }
    if (write == PublicationWrite::CopyRace) {
        const PublicationHookScope hook([&](DepthPublicationStage stage) {
            if (stage == DepthPublicationStage::GuestCopied) *reinterpret_cast<volatile std::byte*>(target.address + sampleOffset) = std::byte{0x7e};
        });
        std::array<std::byte, 1> probe;
        TargetRefuses([&] { AgcDriver::GuestMemory::Read(target.address, probe); }, "guest writes raced native multisample depth publication");
        Require(*reinterpret_cast<const std::byte*>(target.address + sampleOffset) == std::byte{0x7e} && DepthSurfaceAt(target.address), "a CPU store during publication was overwritten or its owner retired");
    } else if (write == PublicationWrite::LateStore || write == PublicationWrite::PlaneStore) {
        const bool betweenPlanes = write == PublicationWrite::PlaneStore;
        const auto late = betweenPlanes ? target.stencilAddress + stencilLayout.Offset(0u, 0u, 0u, 0u) : target.address + sampleOffset;
        bool stored = false;
        const PublicationHookScope hook([&](DepthPublicationStage stage) {
            if (stage != (betweenPlanes ? DepthPublicationStage::PlaneCommitted : DepthPublicationStage::BeforeCommit) || stored) return;
            stored = true;
            *reinterpret_cast<volatile std::byte*>(late) = std::byte{0x7e};
        });
        std::array<std::byte, 1> probe;
        TargetRefuses([&] { AgcDriver::GuestMemory::Read(target.address, probe); }, "guest writes raced native multisample depth publication");
        Require(stored && *reinterpret_cast<const std::byte*>(late) == std::byte{0x7e} && DepthSurfaceAt(target.address), "a CPU store between the last publication check and its commit was overwritten or its owner retired");
    } else if (write == PublicationWrite::TargetsHeld) {
        Require(gpuLock != nullptr && gpuLock->owns_lock(), "the target list publication check needs the fixture GPU lock");
        recorder.Sync();
        TargetMemory colorMemory(65536u, true);
        ColorTarget color{};
        color.address = color.surfaceAddress = colorMemory.Address();
        color.extent = color.surfaceExtent = extent;
        color.format = VK_FORMAT_R8_UNORM;
        color.elementBytes = 1u;
        color.tileMode = ColorTileMode::RenderTarget;
        color.samples = samples;
        color.bytes = extent.width * extent.height;
        MultisampleTargetView(context, color);
        gpuLock->unlock();
        const PublicationTimeout timeout;
        std::atomic<bool> holding{false}, reading{false}, release{false};
        std::array<std::exception_ptr, 2> failures;
        {
            std::jthread holder([&] {
                try {
                    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                    WithMultisampleTargetsLockForTest([&] {
                        holding.store(true, std::memory_order_release);
                        while (!release.load(std::memory_order_acquire)) std::this_thread::yield();
                    });
                } catch (...) {
                    failures[0] = std::current_exception();
                    holding.store(true, std::memory_order_release);
                }
            });
            while (!holding.load(std::memory_order_acquire)) std::this_thread::yield();
            std::jthread reader([&] {
                try {
                    reading.store(true, std::memory_order_release);
                    std::array<std::byte, 1> observed;
                    AgcDriver::GuestMemory::Read(addresses[0], observed);
                    Require(observed[0] == expected[0][0], "a publication that waited for a multisample acquisition returned stale data");
                } catch (...) { failures[1] = std::current_exception(); }
            });
            while (!reading.load(std::memory_order_acquire)) std::this_thread::yield();
            struct Release {
                std::atomic<bool>& flag;
                ~Release() { flag.store(true, std::memory_order_release); }
            } guard{release};
        }
        gpuLock->lock();
        for (const auto& failure : failures) if (failure) std::rethrow_exception(failure);
        ClearMultisampleTargets(context.device);
        Require(DepthSurfaceAt(target.address), "a publication that waited for a multisample acquisition retired the owner");
    } else if (write == PublicationWrite::Retired) {
        const PublicationHookScope hook([&](DepthPublicationStage stage) {
            if (stage != DepthPublicationStage::ReadCaptured) return;
            for (std::size_t index = 0u; index < addresses.size(); ++index) RetireUnmappedDepth_nid_no_patch(addresses[index], sizes[index]);
        });
        RequireNoResidentDepthRead_nid_no_patch(target.address, 1u);
        Require(!DepthSurfaceAt(target.address), "an unmapped publication owner remained resident");
    } else if (write == PublicationWrite::ColorAcquisition) {
        TargetMemory colorMemory(65536u, true);
        ColorTarget color{};
        color.address = color.surfaceAddress = colorMemory.Address();
        color.extent = color.surfaceExtent = extent;
        color.format = VK_FORMAT_R8_UNORM;
        color.elementBytes = 1u;
        color.tileMode = ColorTileMode::RenderTarget;
        color.samples = samples;
        color.bytes = extent.width * extent.height;
        MultisampleTargetView(context, color);
        const auto resource = DecodeTextureResource(DepthSampleWords(target));
        const PublicationTimeout timeout;
        keepsGuest([&] { MultisampleTargetTexture(context, resource, {}); });
        keepsGuest([&] { MultisampleTargetFirstSample(context, resource, {}); });
        keepsGuest([&] { MultisampleTargetStorageView(context, resource); });
        ClearMultisampleTargets(context.device);
    } else if (write == PublicationWrite::DccAcquisition) {
        TargetMemory colorMemory(262144u, true), dccMemory(262144u, true);
        ColorTarget other{};
        other.address = other.surfaceAddress = colorMemory.Address();
        other.extent = other.surfaceExtent = extent;
        other.format = VK_FORMAT_R8_UNORM;
        other.elementBytes = 1u;
        other.tileMode = ColorTileMode::RenderTarget;
        other.samples = samples;
        other.bytes = extent.width * extent.height;
        MultisampleTargetView(context, other);
        TargetMemory dccColor(262144u, true);
        ColorTarget color = other;
        color.address = color.surfaceAddress = dccColor.Address();
        color.dccAddress = dccMemory.Address();
        color.dccPipeAligned = true;
        color.cmaskAddress = target.htileAddress;
        color.cmaskBytes = CmaskBytes(extent.width, extent.height);
        const PublicationTimeout timeout;
        keepsGuest([&] { MultisampleTargetView(context, color); });
        Require(DepthSurfaceAt(target.address), "a refused colour target acquisition retired the written depth owner");
        ClearMultisampleTargets(context.device);
    } else if (write == PublicationWrite::Reuse) {
        std::array<std::byte, 1> probe;
        AgcDriver::GuestMemory::Read(target.address, probe);
        Require(DepthSurfaceAt(target.address) && DepthSurfaceView(context, target) == view, "a published native D32S8 owner was retired by its own publication");
        auto bareWords = DepthSampleWords(target);
        bareWords[6] &= ~((0xffu << 24u) | (1u << 21u) | (1u << 19u));
        bareWords[7] = 0u;
        Require(CachedSampledTexture(context, bareWords) != nullptr, "a native D32S8 owner published whole with expanded HTILE was not sampled without metadata");
        const auto sampledSamples = [&](float base) {
            const auto words = DepthSampleWords(target);
            const auto texture = CachedSampledTexture(context, words);
            recorder.Sync();
            const auto count = extent.width * extent.height * samples;
            Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
            const Fetch fetch(context, *texture, output, FetchShader(extent.width, extent.height, samples, false, true));
            CommandBatch batch(context);
            fetch.Run(batch.Handle(), count);
            RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
            batch.SubmitAndWait();
            output.Invalidate();
            for (std::uint32_t index = 0u; index < count; ++index) {
                float value;
                std::memcpy(&value, output.Bytes().data() + (index + 1u) * 16u, 4u);
                Require(value == base + static_cast<float>(index % samples + 1u) / 16.0f, "a native depth owner after its publication did not show the published samples");
            }
        };
        sampledSamples(0.25f);
        NoteDepthSurfaceWrite(context, target);
        raster->Run(recorder.Commands(), 0.5f);
        sampledSamples(0.5f);
        std::vector<std::byte> republished(depthBytes);
        AgcDriver::GuestMemory::Read(target.address, republished);
        for (std::uint32_t y = 0u; y < extent.height; ++y) {
            for (std::uint32_t x = 0u; x < extent.width; ++x) {
                for (std::uint32_t sample = 0u; sample < samples; ++sample) {
                    const float value = 0.5f + static_cast<float>(sample + 1u) / 16.0f;
                    Require(std::memcmp(republished.data() + depthLayout.Offset(x, y, 0u, sample), &value, 4u) == 0, "a draw after a publication was not published again");
                }
            }
        }
        Require(DepthSurfaceAt(target.address), "the second publication retired the native depth owner");
    } else if (write == PublicationWrite::StoreBeforeDraw || write == PublicationWrite::ImportThenStoreBeforeDraw || write == PublicationWrite::StoreInCapture) {
        recorder.Sync();
        const bool stored = write != PublicationWrite::StoreInCapture || captureWalks >= captureStoreWalk;
        std::array<std::byte, 1> probe;
        captureRefusal.clear();
        try {
            AgcDriver::GuestMemory::Read(target.address, probe);
        } catch (const std::runtime_error& error) {
            captureRefusal = error.what();
        }
        if (write != PublicationWrite::StoreInCapture) Require(captureRefusal.find("guest writes over native multisample depth") != std::string::npos, "a CPU store before the first draw was not refused: " + captureRefusal);
        if (stored) Require(static_cast<std::byte>(*firstByte) == std::byte{0x7e}, "a CPU store around the publication capture was overwritten");
        Require(captureRefusal.empty() || DepthSurfaceAt(target.address), "a refused publication capture retired the native depth owner");
    } else if (write == PublicationWrite::DrawAlias || write == PublicationWrite::DrawPending) {
        recorder.Sync();
        std::array<std::byte, 1> probe;
        keepsGuest([&] { AgcDriver::GuestMemory::Read(target.address, probe); });
        Require(DepthSurfaceAt(target.address), "a failed publication capture stopped attachment rendering");
        if (write == PublicationWrite::DrawAlias) {
            ClearMultisampleTargets(context.device);
            const auto words = DepthSampleWords(target);
            const auto texture = CachedSampledTexture(context, words);
            recorder.Sync();
            const auto count = extent.width * extent.height * samples;
            Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
            const Fetch fetch(context, *texture, output, FetchShader(extent.width, extent.height, samples, false, true));
            CommandBatch batch(context);
            fetch.Run(batch.Handle(), count);
            RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
            batch.SubmitAndWait();
            output.Invalidate();
            for (std::uint32_t index = 0u; index < count; ++index) {
                float value;
                std::memcpy(&value, output.Bytes().data() + (index + 1u) * 16u, 4u);
                Require(value == 0.25f + static_cast<float>(index % samples + 1u) / 16.0f, "an unavailable publication capture prevented a depth sample from rendering");
            }
        }
    } else if (aliasDrawn) {
        recorder.Sync();
        const auto held = guestBytes();
        std::array<std::byte, 1> probe;
        TargetRefuses([&] { AgcDriver::GuestMemory::Read(target.address, probe); }, "aliases a multisampled colour target whose samples are only on the host");
        Require(held == guestBytes() && MultisampleColorTargetOver(alias.address, aliasBytes).has_value() && DepthSurfaceAt(target.address), "a refused publication over a colour target drawn after the depth import changed guest bytes or retired a target");
    } else if (write >= PublicationWrite::SameDepth) {
        std::array<std::byte, 1> probe;
        keepsGuest([&] { AgcDriver::GuestMemory::Read(target.address, probe); }, {}, write == PublicationWrite::ChangedHull);
        if (write == PublicationWrite::ChangedHull) {
            const auto* guest = reinterpret_cast<const std::byte*>(target.address + (sampleOffset & ~std::size_t{4095u}));
            Require(guest[0] == (std::byte{0xa5} ^ std::byte{1}) && guest[4095] == (std::byte{0xa5} ^ std::byte{1}) && std::all_of(guest + 1, guest + 4095, [](std::byte value) { return value == std::byte{0xa5}; }), "a native depth publication over a page whose hull the guest changed did not leave the whole page to the guest");
        }
        if (write == PublicationWrite::ImportSameValue) {
            const auto* guest = reinterpret_cast<const std::byte*>(target.address);
            Require(expected[0][sampleOffset] != std::byte{0xa5} && std::equal(expected[0].begin(), expected[0].end(), guest), "a page an import window resolved without changing its bytes was not published with the host's depth");
        }
    } else {
        const auto trigger = unmap == PublicationUnmap::EmptyDepth ? 2u : 0u;
        const auto [first, last] = holes[trigger];
        std::array<std::byte, 1> probe;
        if (write == PublicationWrite::Concurrent) {
            Require(gpuLock != nullptr && gpuLock->owns_lock(), "concurrent publication needs the fixture GPU lock");
            recorder.Sync();
            std::barrier<> reads(2);
            publicationReadBarrier = &reads;
            SetDepthPublicationHookForTest(+[](DepthPublicationStage stage) { if (stage == DepthPublicationStage::ReadCaptured) publicationReadBarrier->arrive_and_wait(); });
            struct ResetHook {
                ~ResetHook() { SetDepthPublicationHookForTest(nullptr); publicationReadBarrier = nullptr; }
            } resetHook;
            std::array<std::exception_ptr, 2> failures;
            gpuLock->unlock();
            {
                std::array<std::jthread, 2> readers;
                for (std::size_t index = 0u; index < readers.size(); ++index) {
                    readers[index] = std::jthread([&, index] {
                        try {
                            std::array<std::byte, 1> observed;
                            AgcDriver::GuestMemory::Read(addresses[index], observed);
                            Require(observed[0] == expected[index][0], "concurrent native depth publication returned stale data");
                        } catch (...) { failures[index] = std::current_exception(); }
                    });
                }
            }
            gpuLock->lock();
            for (const auto& failure : failures) if (failure) std::rethrow_exception(failure);
        } else AgcDriver::GuestMemory::Read(addresses[trigger] + (first == 0u ? last : 0u), probe);
        Require(DepthSurfaceAt(target.address), "a published native D32S8 owner was retired");
        if (importedAlias) Require(!MultisampleColorTargetOver(alias.address, aliasBytes).has_value(), "a publication over a colour target the depth surface had taken in kept that colour target resident");
        if (write == PublicationWrite::Pages || write == PublicationWrite::Queued || (write >= PublicationWrite::DriverSameDepth && write <= PublicationWrite::DriverSameHtile)) {
            const auto before = DepthSurfacesSerial();
            Require(DepthSurfaceView(context, target) != view && DepthSurfacesSerial() == before + 2u, "a published native D32S8 owner whose planes the guest wrote since was not retired and imported again");
        }
        else if (unmap == PublicationUnmap::None) Require(DepthSurfaceView(context, target) == view, "a published native D32S8 owner was not reused");
        protectedHoles.Restore();
        for (std::size_t index = 0u; index < addresses.size(); ++index) {
            const auto [begin, end] = holes[index];
            for (const auto& [start, finish] : {std::pair<std::size_t, std::size_t>{0u, begin}, std::pair{end, sizes[index]}}) {
                if (start == finish) continue;
                std::vector<std::byte> observed(finish - start);
                AgcDriver::GuestMemory::Read(addresses[index] + start, observed);
                Require(std::equal(observed.begin(), observed.end(), expected[index].begin() + start), "native D32S8 publication lost live samples, HTILE, padding or guest writes");
            }
            Require(std::equal(excluded[index].begin(), excluded[index].end(), reinterpret_cast<const std::byte*>(addresses[index] + begin)), "native D32S8 publication wrote an unmapped or remapped hole");
        }
    }
    Require(std::all_of(metadata.Data() + metadataBytes, metadata.Data() + 65536u, [](auto value) { return value == std::byte{0}; }), "native D32S8 publication wrote behind the HTILE");
    std::printf("Native D32S8 publication samples=%u write=%u depthOnly=%u unmap=%u clear=%u clearTiming=%u checked\n", samples, static_cast<std::uint32_t>(write), depthOnly, static_cast<std::uint32_t>(unmap), static_cast<std::uint32_t>(clear), static_cast<std::uint32_t>(timing));
}

std::array<std::uint32_t, 8> StencilSampleWords(const DepthTarget& target) {
    auto words = DepthSampleWords(target);
    const auto base = (target.stencilAddress | target.pipeBankXor) >> 8u;
    words[0] = static_cast<std::uint32_t>(base);
    words[1] = static_cast<std::uint32_t>((base >> 32u) & 255u) | (5u << 20u) | (words[1] & (3u << 30u));
    words[6] = 0u;
    words[7] = 0u;
    return words;
}

void NoteRenderControl(const DepthTarget& target, std::uint32_t control) {
    AgcDriver::QueueState queue;
    queue.context[0x000] = control;
    queue.context[0x010] = (target.format == VK_FORMAT_D16_UNORM ? 1u : 3u) | (static_cast<std::uint32_t>(std::countr_zero(target.samples)) << 2u);
    queue.context[0x011] = target.stencilAddress != 0u ? 1u : 0u;
    queue.context[0x012] = static_cast<std::uint32_t>((target.address | target.pipeBankXor) >> 8u);
    queue.context[0x01a] = static_cast<std::uint32_t>((target.address >> 40u) & 0xffu);
    const auto decoded = DecodeDepthRenderControl(queue);
    Require(decoded.has_value() && decoded->address == target.address && decoded->samples == target.samples && decoded->control == control, "a DB_RENDER_CONTROL draw over the native depth target was not decoded");
    NoteDepthRenderControl(*decoded);
}

bool DepthSupported(const Context& context, VkFormat format, std::uint32_t fragments) {
    VkImageFormatProperties properties{};
    const auto result = context.imageFormatProperties(context.physical, format, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, 0u, &properties);
    return result == VK_SUCCESS && (properties.sampleCounts & fragments) != 0u && (context.limits.framebufferDepthSampleCounts & fragments) != 0u;
}

void LoadRenderOverride(AgcDriver::VulkanDevice& device, const char* settings) {
    static std::uint32_t loads = 0u;
    const auto root = std::filesystem::temp_directory_path() / ("anyps5-native-depth-override-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(root / "hotreload");
    const auto file = root / "hotreload" / "render_state.txt";
    {
        std::ofstream out(file, std::ios::trunc);
        Require(static_cast<bool>(out), "cannot write the render override file " + file.string());
        out << settings;
    }
    std::filesystem::last_write_time(file, std::filesystem::file_time_type::clock::now() + std::chrono::seconds(++loads));
    const auto previous = std::filesystem::current_path();
    std::filesystem::current_path(root);
    const bool loaded = PollRenderOverride();
    std::filesystem::current_path(previous);
    std::error_code ignored;
    std::filesystem::remove_all(root, ignored);
    Require(loaded, std::string("the render override was not loaded: ") + settings);
    const std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    device.DropGraphicsPipelines();
}

void CheckReorderedFeedback(const Context& context, State state, const AgcDriver::Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders) {
    constexpr std::array<std::uint8_t, 4> kept{0xaeu, 0xe6u, 0x2au, 0x62u}, swapped{0xe6u, 0xaeu, 0x62u, 0x2au};
    state.customSampleLocations = state.sampleLocationGrid = true;
    for (std::size_t pixel = 0u; pixel < 4u; ++pixel) std::ranges::copy(pixel == 0u || pixel == 3u ? kept : swapped, state.sampleLocations.begin() + pixel * 8u);
    auto ungridded = context;
    ungridded.sampleLocationGridSampleCounts &= ~state.samples;
    const bool located = (context.sampleLocationSampleCounts & state.samples) != 0u && SampleLocationsCompatibleDepth(context, state.depth->format, state.samples);
    const auto refusal = located ? SampleOrderRefusal(ungridded, state) : std::string("the device has no custom sample locations for the depth target");
    if (!refusal.empty()) {
        std::printf("Native depth sampled by draws that reorder its samples not checked: %s\n", refusal.c_str());
        return;
    }
    Require(ReordersSamples(HostSampleLocationsFor(ungridded, state).order), "sample locations that vary between pixels did not reorder the samples");
    TargetRefuses([&] { AgcDriver::Graphics::Draw(ungridded, state, draw, shaders); }, "sampling a native multisampled depth target the draw attaches on a device that puts the guest's samples in order is not implemented");
}

void CheckRecipeFeedback(AgcDriver::VulkanDevice& device, const State& state, const AgcDriver::Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders) {
    std::shared_ptr<const AgcDriver::DrawRecipe> recipe;
    {
        const std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        AgcDriver::Graphics::Draw(device.graphicsContext(), state, draw, shaders, {}, &recipe);
    }
    device.WaitIdle();
    Require(recipe == nullptr, "a draw that samples the multisampled depth target it attaches built a recipe");
}

void CheckDrawFeedback() {
    const auto device = OpenVulkanTestDevice();
    Require(device != nullptr, "native depth draw feedback requires Vulkan");
    constexpr VkExtent2D extent{5u, 3u};
    constexpr std::size_t pixels = std::size_t{extent.width} * extent.height;
    constexpr std::uint32_t samples = 4u;
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    TargetMemory memory(depthBytes), metadata(65536u);
    std::memset(metadata.Data(), 0, 65536u);
    DepthTarget depth{memory.Address(), 0u, extent, VK_FORMAT_D32_SFLOAT, 0.0f, 0u, metadata.Address(), false, samples};
    depth.depthSwizzle = 24u;
    depth.iterate256 = depth.htilePipeAligned = true;
    struct Cleanup {
        AgcDriver::VulkanDevice& device;
        ~Cleanup() { device.WaitIdle(); ClearCachedTextures(device.Device()); ClearDepthSurfaces(device.Device()); }
    } cleanup{*device};
    State state{};
    state.stages = {ShaderPath::Vertex, 0u, 32u, 32u, std::nullopt, std::nullopt};
    state.depth = depth;
    state.depthTest = state.depthWrite = true;
    state.depthCompare = VK_COMPARE_OP_ALWAYS;
    state.renderExtent = extent;
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0.0f, 0.0f, static_cast<float>(extent.width), static_cast<float>(extent.height), 0.0f, 1.0f};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, extent};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.samples = samples;
    ShaderRecompiler::RecompileResult vertex, producer, reader;
    vertex.spirv = DepthVertexShader();
    vertex.variantId = 1u;
    constexpr auto binding = ShaderRecompiler::RuntimeAbi::FirstImageBinding;
    constexpr float drawn = 0.375f, redrawn = 0.625f;
    producer.spirv = DepthFeedbackFragmentShader(binding, false, drawn);
    producer.variantId = 2u;
    const auto pixelOffset = PixelPushOffset(0u, device->Target());
    const AgcDriver::Pm4::DrawParameters draw{0u, 3u, 0u, 1u, 0u, false};
    const std::array<CompiledShader, 2> initial{{{ShaderRecompiler::ShaderStage::Vertex, &vertex, 0u}, {ShaderRecompiler::ShaderStage::Fragment, &producer, pixelOffset}}};
    device->Draw(state, draw, initial);
    device->WaitIdle();
    std::array<std::byte, 1> probe{};
    Require(DepthSurfaceAt(depth.address), "a draw left no resident native depth surface");
    reader.spirv = DepthFeedbackFragmentShader(binding, true, 0.0f, extent.width);
    reader.variantId = 3u;
    const auto words = DepthSampleWords(depth);
    ShaderRecompiler::DescriptorBinding image{};
    image.kind = ShaderRecompiler::DescriptorKind::SampledImage;
    image.role = ShaderRecompiler::DescriptorRole::GuestImages;
    image.descriptorSet = ShaderRecompiler::RuntimeAbi::DescriptorSet;
    image.binding = binding;
    image.count = 1u;
    image.guestDescriptor.assign(words.begin(), words.end());
    image.imageShape = ShaderRecompiler::DescriptorImageShape::Image2DMultisample;
    image.imageSamplers = {0u};
    reader.bindings.push_back(std::move(image));
    TargetMemory output(65536u, true);
    ShaderRecompiler::DescriptorBinding stored{};
    stored.kind = ShaderRecompiler::DescriptorKind::StorageBuffer;
    stored.role = ShaderRecompiler::DescriptorRole::GuestBuffers;
    stored.descriptorSet = ShaderRecompiler::RuntimeAbi::DescriptorSet;
    stored.count = 1u;
    stored.guestDescriptor = {static_cast<std::uint32_t>(output.Address()), static_cast<std::uint32_t>((output.Address() >> 32u) & 0xffffu), static_cast<std::uint32_t>(pixels * sizeof(float)), 0x31016facu};
    stored.bufferWritten = {true};
    reader.bindings.push_back(std::move(stored));
    const std::array<CompiledShader, 2> shaders{{{ShaderRecompiler::ShaderStage::Vertex, &vertex, 0u}, {ShaderRecompiler::ShaderStage::Fragment, &reader, pixelOffset}}};
    const auto requireSampled = [&](float expected, const char* what) {
        std::array<float, pixels> values{};
        std::memset(output.Data(), 0xa5, sizeof(values));
        state.depthWrite = false;
        if (!device->GraphicsPipelineLibraries()) {
            TargetRefuses([&] { device->Draw(state, draw, shaders); }, "sampling a native multisampled depth target the draw attaches requires dynamic rendering");
            state.depthWrite = true;
            return;
        }
        for (std::uint32_t repeat = 0u; repeat < 2u; ++repeat) device->Draw(state, draw, shaders);
        state.depthWrite = true;
        device->WaitIdle();
        std::memcpy(values.data(), output.Data(), sizeof(values));
        for (std::size_t pixel = 0u; pixel < pixels; ++pixel) Require(values[pixel] == expected, std::string("a draw that samples the depth target it attaches read ") + std::to_string(values[pixel]) + " instead of " + std::to_string(expected) + " at pixel " + std::to_string(pixel) + " after " + what);
    };
    const auto refuseWritten = [&] { TargetRefuses([&] { device->Draw(state, draw, shaders); }, "sampling a native multisampled depth target the draw attaches is not implemented while the draw writes it"); };
    refuseWritten();
    requireSampled(drawn, "the first draw");
    state.depthWrite = false;
    if (device->GraphicsPipelineLibraries()) CheckRecipeFeedback(*device, state, draw, shaders);
    LoadRenderOverride(*device, "force_depth_write=1\n");
    refuseWritten();
    LoadRenderOverride(*device, "force_depth_write=0\n");
    if (device->GraphicsPipelineLibraries()) CheckReorderedFeedback(device->graphicsContext(), state, draw, shaders);
    state.depthWrite = true;
    ShaderRecompiler::RecompileResult second;
    second.spirv = DepthFeedbackFragmentShader(binding, false, redrawn);
    second.variantId = 4u;
    const std::array<CompiledShader, 2> rewriting{{{ShaderRecompiler::ShaderStage::Vertex, &vertex, 0u}, {ShaderRecompiler::ShaderStage::Fragment, &second, pixelOffset}}};
    device->Draw(state, draw, rewriting);
    requireSampled(redrawn, "a draw that wrote it again");
    AgcDriver::GuestMemory::Read(depth.address, probe);
    const MultisampleTextureLayout layout(TextureTileMode::kZ64KBX, 4u, samples, extent.width, extent.height, 1u, depth.pipeBankXor);
    for (std::uint32_t y = 0u; y < extent.height; ++y) {
        for (std::uint32_t x = 0u; x < extent.width; ++x) {
            for (std::uint32_t sample = 0u; sample < samples; ++sample) {
                float value = 0.0f;
                std::memcpy(&value, memory.Data() + layout.Offset(x, y, 0u, sample), sizeof(value));
                Require(value == redrawn, "a depth target a draw sampled while it attached it lost a drawn sample");
            }
        }
    }
    TargetMemory testedMemory(depthBytes), testedMetadata(65536u);
    std::memset(testedMetadata.Data(), 0, 65536u);
    const auto guestByte = [](std::size_t offset) { return static_cast<std::byte>(offset * 7u + 3u); };
    for (std::size_t offset = 0u; offset < depthBytes; ++offset) testedMemory.Data()[offset] = guestByte(offset);
    auto tested = depth;
    tested.address = testedMemory.Address();
    tested.htileAddress = testedMetadata.Address();
    state.depth = tested;
    state.depthWrite = false;
    device->Draw(state, draw, initial);
    device->WaitIdle();
    Require(DepthSurfaceAt(tested.address), "a depth-test-only draw left no resident native depth surface");
    AgcDriver::GuestMemory::Read(tested.address + depthBytes - 1u, probe);
    Require(probe[0] == guestByte(depthBytes - 1u), "a guest read after a depth-test-only draw did not return its guest bytes");
    Require(!DepthSurfaceAt(tested.address), "a guest read left a native depth surface only depth-tested resident");
    std::puts(device->GraphicsPipelineLibraries() ? "Native depth sampled by draws that attach it read-only and kept; refused while the draw writes it; a depth-tested surface retired on guest read" : "Native depth sampled by draws that attach it refused without graphics pipeline libraries; a depth-tested surface retired on guest read");
}

void CheckWrittenPublication(std::uint32_t samples, VkExtent2D extent, bool depthOnly, std::uint32_t pipeBankXor) {
    const auto device = OpenVulkanTestDevice();
    Require(device != nullptr, "native depth publication requires Vulkan");
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    const auto metadataBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    TargetMemory memory(depthBytes), metadata(65536u);
    std::memset(metadata.Data(), 0, 65536u);
    const auto guestByte = [](std::size_t offset) { return static_cast<std::byte>(offset * 7u + 3u); };
    for (std::size_t offset = 0u; offset < depthBytes; ++offset) memory.Data()[offset] = guestByte(offset);
    DepthTarget depth{memory.Address(), 0u, extent, VK_FORMAT_D32_SFLOAT, 0.0f, 0u, metadata.Address(), false, samples};
    depth.depthSwizzle = 24u;
    depth.pipeBankXor = pipeBankXor;
    depth.htileDepthOnly = depthOnly;
    depth.iterate256 = depth.htilePipeAligned = true;
    struct Cleanup {
        AgcDriver::VulkanDevice& device;
        ~Cleanup() { device.WaitIdle(); ClearCachedTextures(device.Device()); ClearDepthSurfaces(device.Device()); }
    } cleanup{*device};
    State state{};
    state.stages = {ShaderPath::Vertex, 0u, 32u, 32u, std::nullopt, std::nullopt};
    state.depth = depth;
    state.depthTest = state.depthWrite = true;
    state.depthCompare = VK_COMPARE_OP_ALWAYS;
    state.renderExtent = extent;
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0.0f, 0.0f, static_cast<float>(extent.width), static_cast<float>(extent.height), 0.0f, 1.0f};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, extent};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.samples = samples;
    ShaderRecompiler::RecompileResult vertex, producer;
    vertex.spirv = DepthVertexShader();
    vertex.variantId = 1u;
    constexpr float written = 0.375f;
    producer.spirv = DepthFeedbackFragmentShader(ShaderRecompiler::RuntimeAbi::FirstImageBinding, false, written);
    producer.variantId = 2u;
    const AgcDriver::Pm4::DrawParameters draw{0u, 3u, 0u, 1u, 0u, false};
    const std::array<CompiledShader, 2> shaders{{{ShaderRecompiler::ShaderStage::Vertex, &vertex, 0u}, {ShaderRecompiler::ShaderStage::Fragment, &producer, PixelPushOffset(0u, device->Target())}}};
    device->Draw(state, draw, shaders);
    device->WaitIdle();
    Require(DepthSurfaceAt(depth.address), "a draw left no resident native depth surface");
    std::array<std::byte, 1> probe{};
    AgcDriver::GuestMemory::Read(depth.address, probe);
    const MultisampleTextureLayout layout(TextureTileMode::kZ64KBX, 4u, samples, extent.width, extent.height, 1u, pipeBankXor);
    Require(layout.Bytes() == depthBytes, "published native depth layout differs from its guarded range");
    std::vector<bool> covered(depthBytes);
    const auto expected = std::bit_cast<std::uint32_t>(written);
    for (std::uint32_t y = 0u; y < extent.height; ++y) {
        for (std::uint32_t x = 0u; x < extent.width; ++x) {
            for (std::uint32_t sample = 0u; sample < samples; ++sample) {
                const auto offset = static_cast<std::size_t>(layout.Offset(x, y, 0u, sample));
                std::uint32_t value = 0u;
                std::memcpy(&value, memory.Data() + offset, sizeof(value));
                Require(value == expected, "a published native depth sample lost its drawn value");
                for (std::size_t byte = 0u; byte < sizeof(value); ++byte) covered[offset + byte] = true;
            }
        }
    }
    for (std::size_t offset = 0u; offset < depthBytes; ++offset) Require(covered[offset] || memory.Data()[offset] == guestByte(offset), "publishing native depth changed guest bytes outside its samples");
    const std::uint32_t htile = depthOnly ? 0xfffc000fu : 0xfffff00fu;
    for (std::size_t offset = 0u; offset < metadataBytes; offset += 4u) {
        std::uint32_t word = 0u;
        std::memcpy(&word, metadata.Data() + offset, sizeof(word));
        Require(word == htile, "publishing native depth did not expand its HTILE");
    }
    std::printf("Native depth publication samples=%u extent=%ux%u depthOnly=%u xor=0x%x: samples, HTILE and padding checked\n", samples, extent.width, extent.height, depthOnly, pipeBankXor);
}

std::array<std::uint32_t, 8> SingleSampleWords(std::uint64_t address, std::uint32_t pipeBankXor, std::uint32_t format, VkExtent2D extent) {
    const auto base = (address | pipeBankXor) >> 8u;
    const auto width = extent.width - 1u, height = extent.height - 1u;
    return {static_cast<std::uint32_t>(base), static_cast<std::uint32_t>((base >> 32u) & 255u) | (format << 20u) | ((width & 3u) << 30u), (width >> 2u) | (height << 14u), (9u << 28u) | (24u << 20u) | 0xfacu, 0u, 0u, 0u, 0u};
}

std::vector<std::array<std::uint32_t, 4>> FetchTexels(const Context& context, const Texture& texture, VkExtent2D extent, std::uint32_t fragments) {
    const auto count = extent.width * extent.height * fragments;
    if (auto* recorder = Recorder::Active()) recorder->Sync();
    Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
    {
        const Fetch fetch(context, texture, output, fragments == 1u ? SingleSampleFetchShader(extent.width, extent.height) : FetchShader(extent.width, extent.height, fragments, false, true));
        CommandBatch batch(context);
        fetch.Run(batch.Handle(), count);
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
    }
    output.Invalidate();
    Require(std::all_of(output.Bytes().begin(), output.Bytes().begin() + 16u, [](auto byte) { return byte == std::byte{0xa5}; }) && std::all_of(output.Bytes().end() - 16u, output.Bytes().end(), [](auto byte) { return byte == std::byte{0xa5}; }), "a texel fetch changed its output guards");
    std::vector<std::array<std::uint32_t, 4>> texels(count);
    for (std::uint32_t index = 0u; index < count; ++index) std::memcpy(texels[index].data(), output.Bytes().data() + (index + 1u) * 16u, 16u);
    return texels;
}

void CheckSingleSampleRead(AgcDriver::VulkanDevice& device, std::uint32_t samples, VkExtent2D extent, std::uint32_t pipeBankXor) {
    const auto context = device.graphicsContext();
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    const auto spanBytes = depthBytes + 4u * 65536u;
    TargetMemory memory(spanBytes, true), metadata(65536u, true), guestCopy(spanBytes, true);
    std::memset(metadata.Data(), 0, 65536u);
    const auto guestByte = [](std::size_t offset) { return static_cast<std::byte>(offset * 7u + 3u); };
    for (std::size_t offset = 0u; offset < spanBytes; ++offset) memory.Data()[offset] = guestByte(offset);
    DepthTarget depth{memory.Address(), 0u, extent, VK_FORMAT_D32_SFLOAT, 0.0f, 0u, metadata.Address(), false, samples};
    depth.depthSwizzle = 24u;
    depth.pipeBankXor = pipeBankXor;
    depth.htileDepthOnly = true;
    depth.iterate256 = depth.htilePipeAligned = true;
    struct Cleanup {
        AgcDriver::VulkanDevice& device;
        ~Cleanup() { device.WaitIdle(); ClearCachedTextures(device.Device()); ClearDepthSurfaces(device.Device()); }
    } cleanup{device};
    State state{};
    state.stages = {ShaderPath::Vertex, 0u, 32u, 32u, std::nullopt, std::nullopt};
    state.depth = depth;
    state.depthTest = state.depthWrite = true;
    state.depthCompare = VK_COMPARE_OP_ALWAYS;
    state.renderExtent = extent;
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0.0f, 0.0f, static_cast<float>(extent.width), static_cast<float>(extent.height), 0.0f, 1.0f};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, extent};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.samples = samples;
    ShaderRecompiler::RecompileResult vertex;
    vertex.spirv = DepthVertexShader();
    vertex.variantId = 1u;
    const AgcDriver::Pm4::DrawParameters draw{0u, 3u, 0u, 1u, 0u, false};
    const VkExtent2D unfolded{extent.width * (samples == 8u ? 4u : 2u), extent.height * (samples == 2u ? 1u : 2u)};
    std::optional<std::uint32_t> previous;
    for (const auto& [written, variant] : std::array{std::pair{0.375f, 6u}, std::pair{0.625f, 7u}}) {
        ShaderRecompiler::RecompileResult producer;
        producer.spirv = DepthFeedbackFragmentShader(ShaderRecompiler::RuntimeAbi::FirstImageBinding, false, written);
        producer.variantId = variant;
        const std::array<CompiledShader, 2> shaders{{{ShaderRecompiler::ShaderStage::Vertex, &vertex, 0u}, {ShaderRecompiler::ShaderStage::Fragment, &producer, PixelPushOffset(0u, device.Target())}}};
        device.Draw(state, draw, shaders);
        device.WaitIdle();
        Require(DepthSurfaceAt(depth.address), "a draw left no resident native depth surface");
        const auto drawn = std::bit_cast<std::uint32_t>(written);
        for (const auto& [format, extentRead] : std::array{std::pair{22u, unfolded}, std::pair{1u, unfolded}, std::pair{22u, VkExtent2D{extent.width, extent.height}}}) {
            const std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            const auto words = SingleSampleWords(depth.address, pipeBankXor, format, extentRead);
            const auto foreign = CachedSampledTexture(context, words);
            Require(foreign != nullptr, "a single-sample read of a written native depth surface returned no texture");
            Require(DepthSurfaceAt(depth.address), "a single-sample read of a written native depth surface retired its owner");
            Require(!DepthSurfaceHolds(context, DecodeTextureResource(words), foreign.get()), "a single-sample read of a native depth surface was served from its host samples");
            const auto texels = FetchTexels(context, *foreign, extentRead, 1u);
            std::memcpy(guestCopy.Data(), memory.Data(), spanBytes);
            const auto reference = CachedSampledTexture(context, SingleSampleWords(guestCopy.Address(), pipeBankXor, format, extentRead));
            Require(reference != nullptr, "the single-sample read of the copied guest bytes returned no texture");
            Require(texels == FetchTexels(context, *reference, extentRead, 1u), "a single-sample read of a written native depth surface differs from the same read of its guest bytes");
            if (format != 22u) continue;
            Require(texels[0][0] == drawn, "a single-sample read of a written native depth surface did not see the drawn depth in its first texel");
            Require(!previous || std::none_of(texels.begin(), texels.end(), [&](const auto& texel) { return texel[0] == *previous; }), "a single-sample read after a second draw still saw the first draw's depth");
        }
        previous = drawn;
        const std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        const auto nativeWords = DepthSampleWords(depth);
        const auto native = CachedSampledTexture(context, nativeWords);
        Require(native != nullptr && DepthSurfaceHolds(context, DecodeTextureResource(nativeWords), native.get()), "the native depth owner did not serve its own descriptor after a single-sample read");
        for (const auto& texel : FetchTexels(context, *native, extent, samples)) Require(texel == std::array<std::uint32_t, 4>{drawn, 0u, 0u, std::bit_cast<std::uint32_t>(1.0f)}, "the native depth owner lost a drawn sample after a single-sample read");
        auto otherXor = DecodeTextureResource(nativeWords);
        otherXor.pipeBankXor ^= 0x100u;
        TargetRefuses([&] { DepthSurfaceTexture(context, nativeWords, otherXor, VkComponentMapping{}); }, "native multisample depth sampled metadata or XOR mismatch (T# 0x");
        auto otherFormat = DecodeTextureResource(nativeWords);
        otherFormat.format = 20u;
        TargetRefuses([&] { DepthSurfaceTexture(context, nativeWords, otherFormat, VkComponentMapping{}); }, "native multisample depth sampled identity or format mismatch (T# 0x");
    }
    std::printf("Native depth single-sample reads through the driver samples=%u extent=%ux%u xor=0x%x: guest bytes read as 32-bit float and 8-bit unorm at %ux%u and %ux%u after two draws, owner kept, other multisampled descriptors refused\n", samples, extent.width, extent.height, pipeBankXor, unfolded.width, unfolded.height, extent.width, extent.height);
}

void CheckDepthAttachmentAlias() {
    const auto device = OpenVulkanTestDevice();
    Require(device != nullptr, "native depth attachment alias requires Vulkan");
    const auto context = device->graphicsContext();
    constexpr VkExtent2D extent{5u, 3u};
    constexpr std::uint32_t samples = 4u;
    const auto bytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    TargetMemory memory(bytes), firstMetadata(65536u), secondMetadata(65536u);
    std::memset(memory.Data(), 0x3c, bytes);
    std::memset(firstMetadata.Data(), 0, 65536u);
    std::memset(secondMetadata.Data(), 0, 65536u);
    struct Cleanup {
        AgcDriver::VulkanDevice& device;
        ~Cleanup() { device.WaitIdle(); ClearCachedTextures(device.Device()); ClearDepthSurfaces(device.Device()); }
    } cleanup{*device};
    DepthTarget first{memory.Address(), 0u, extent, VK_FORMAT_D32_SFLOAT, 0.0f, 0u, firstMetadata.Address(), false, samples};
    first.depthSwizzle = 24u;
    first.iterate256 = first.htilePipeAligned = first.htileDepthOnly = true;
    const auto firstView = DepthSurfaceView(context, first);
    const auto words = DepthSampleWords(first);
    auto kept = DepthSurfaceTexture(context, words, DecodeTextureResource(words), VkComponentMapping{});
    Require(kept != nullptr, "attachment alias fixture has no held native depth view");
    auto second = first;
    second.extent.width = 6u;
    second.htileAddress = secondMetadata.Address();
    Require(MultisampledDepthBytes_nid_no_patch(second.extent, 4u, samples) <= bytes, "attachment alias fixture exceeds its backing");
    const auto secondView = DepthSurfaceView(context, second);
    Require(secondView != VK_NULL_HANDLE && secondView != firstView, "an aliased depth attachment reused the previous layout's view");
    Require(DepthSurfaceView(context, second) == secondView, "an unchanged native depth attachment was not reused");
    for (std::size_t offset = 0u; offset < bytes; ++offset) Require(memory.Data()[offset] == std::byte{0x3c}, "retiring an unwritten attachment alias changed guest bytes");
    std::puts("native depth attachment alias changes layout while retaining held GPU views");
}

void CheckStorageAliasRetirement() {
    const auto device = OpenVulkanTestDevice();
    Require(device != nullptr, "native depth storage alias requires Vulkan");
    const auto context = device->graphicsContext();
    constexpr VkExtent2D extent{5u, 3u};
    constexpr std::uint32_t samples = 4u;
    constexpr std::size_t prefix = 65536u;
    const auto bytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    TargetMemory memory(prefix + bytes), metadata(65536u);
    std::memset(memory.Data(), 0x3c, prefix + bytes);
    std::memset(metadata.Data(), 0, 65536u);
    struct Cleanup {
        AgcDriver::VulkanDevice& device;
        ~Cleanup() { device.WaitIdle(); ClearCachedTextures(device.Device()); ClearDepthSurfaces(device.Device()); }
    } cleanup{*device};
    GuestTextureResource alias{};
    alias.baseAddress = memory.Address();
    alias.width = 256u;
    alias.height = static_cast<std::uint32_t>((prefix + bytes) / 1024u);
    alias.mipCount = alias.allocatedMipCount = 1u;
    alias.dimension = TextureDimension::k2D;
    alias.tileMode = TextureTileMode::kLinear;
    alias.format = 22u;
    alias.dstSelX = 0u;
    alias.dstSelY = alias.dstSelZ = 4u;
    alias.dstSelW = 5u;
    auto cached = CachedStorageSurface(context, alias);
    Require(cached != nullptr, "storage alias was not cached before native depth creation");
    DepthTarget depth{memory.Address() + prefix, 0u, extent, VK_FORMAT_D32_SFLOAT, 0.0f, 0u, metadata.Address(), false, samples};
    depth.depthSwizzle = 24u;
    depth.iterate256 = depth.htilePipeAligned = depth.htileDepthOnly = true;
    Require(DepthSurfaceView(context, depth) != VK_NULL_HANDLE && DepthSurfaceAt(depth.address), "storage alias fixture has no native depth owner");
    auto disjoint = alias;
    disjoint.height = static_cast<std::uint32_t>(prefix / 1024u);
    Require(CachedStorageSurface(context, disjoint) != nullptr, "disjoint storage alias was not created");
    Require(DepthSurfaceAt(depth.address), "storage access ending at native depth retired a disjoint owner");
    Require(CachedStorageSurface(context, alias) != nullptr, "overlapping cached storage alias was not returned");
    Require(!DepthSurfaceAt(depth.address), "a cached storage view kept a native depth owner inside its range");
    for (std::size_t offset = 0u; offset < prefix + bytes; ++offset) Require(memory.Data()[offset] == std::byte{0x3c}, "retiring unwritten native depth changed guest bytes");
    std::puts("cached storage span retires only intersecting native depth owners");
}

enum class ClearFault { None, PartialStore, CpuWrite, DepthWrite, BadMetadata, UnprovenDispatch, PendingWrite, Overlap, PossibleStore, CompletedPossibleStore, DriverDispatch, ImportWindowWrite, FillDuringClear, DriverBufferDispatch, DiscardedDispatch, DiscardedArm, SupersededClear };
enum class ClearSource { HtileDispatch, Fill, QueuedFill };

void CheckClearDispatch() {
    const std::array<std::uint32_t, 17> code{
        0xd7460000, 0x04010c06, 0x34000084, 0xdc388000, 0x04020000,
        0xbf8c3f70, 0xd7710008, 0x00120805, 0xd7710009, 0x00120a05,
        0xd771000a, 0x00120c05, 0xd771000b, 0x00120e05,
        0xdc788000, 0x00020800, 0xbf810000,
    };
    const std::array<std::uint32_t, 6> userData{0u, 0u, 65536u, 0u, 0xfffc00f0u, 0u};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{64u, 1u, 1u}, 0u, {true, false, false}, false, 1u};
    const std::array<std::uint32_t, 5> packet{0u, 32u, 1u, 1u, 1u};
    Require(HtileDepthClearBytes_nid_no_patch(code, userData, compute, packet, 0u) == 32768u, "complete HTILE mask dispatch was not recognized");
    for (const auto groups : {0x3fffffu, 0x400000u, 0x400001u}) {
        auto boundary = packet;
        boundary[1] = groups;
        const auto expected = groups > 0x400000u ? 0u : static_cast<std::uint64_t>(groups) * 1024u;
        Require(HtileDepthClearBytes_nid_no_patch(code, userData, compute, boundary, 0u) == expected, "HTILE mask extent crossed its 32-bit byte-offset bound");
    }
    Require(HtileDepthClearBytes_nid_no_patch(code, userData, compute, packet, 65536u) == 0u, "indirect HTILE clear was accepted");
    Require(HtileDepthClearBytes_nid_no_patch(code, userData, compute, std::span(packet).first(4u), 0u) == 0u, "short HTILE dispatch packet was accepted");
    Require(HtileDepthClearBytes_nid_no_patch(code, std::span(userData).first(5u), compute, packet, 0u) == 0u, "short HTILE user data was accepted");
    auto changedCode = code;
    changedCode[0] ^= 1u;
    Require(HtileDepthClearBytes_nid_no_patch(changedCode, userData, compute, packet, 0u) == 0u, "another HTILE producer was accepted");
    for (std::uint32_t fault = 0u; fault < 14u; ++fault) {
        auto changedCompute = compute;
        auto changedPacket = packet;
        auto changedUserData = userData;
        switch (fault) {
            case 0u: changedCompute.partialThreads[0] = 1u; break;
            case 1u: changedCompute.groupIdEnable[0] = false; break;
            case 2u: changedCompute.threadIdComponentCount = 0u; break;
            case 3u: changedCompute.threadIdComponentCount = 4u; break;
            case 4u: changedCompute.numThreads[0] = 32u; break;
            case 5u: changedCompute.numThreads[1] = 2u; break;
            case 6u: changedPacket[1] = 0u; break;
            case 7u: changedPacket[2] = 2u; break;
            case 8u: changedPacket[3] = 2u; break;
            case 9u: changedPacket[4] = 0u; break;
            case 10u: changedPacket[4] = 0x21u; break;
            case 11u: changedUserData[2] = 65537u; break;
            case 12u: changedUserData[4] = 1u; break;
            case 13u: changedUserData[2] = 0xfffffff0u; changedUserData[3] = 0xffffffffu; break;
        }
        Require(HtileDepthClearBytes_nid_no_patch(code, changedUserData, changedCompute, changedPacket, 0u) == 0u, "unproven HTILE mask dispatch was accepted");
    }
}

bool driverClearUnavailable = false;

bool DriverClearNeedsImports(std::string_view failure, std::uint64_t htileAddress, std::size_t bytes) {
    if (!failure.ends_with("sample-preserving guest publication of native multisample depth is not implemented for this owner")) return false;
    const auto driverDevice = AgcDriver::DriverDetail::DriverTestAccess::GetDevice();
    if (driverDevice == nullptr || HostImportFor(driverDevice->graphicsContext(), htileAddress, bytes) != nullptr) return false;
    std::puts("skipped, host imports are unavailable: the driver cannot import the HTILE metadata for its HTILE clear dispatch, and publishing native multisample depth through a copy is not implemented");
    driverClearUnavailable = true;
    return true;
}

void CheckDepthTarget(Context context, VkFormat format, std::uint32_t fragments, bool one, bool clearing, std::optional<bool> depthOnlyOverride, ClearFault fault, ClearSource source, std::unique_lock<AgcDriver::GuestMemory::GpuMutexType>& gpuLock, bool iterate256 = true) {
    const bool filling = source != ClearSource::HtileDispatch;
    const VkExtent2D extent{5u, 3u};
    const auto bytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, format == VK_FORMAT_D16_UNORM ? 2u : 4u, fragments));
    TargetMemory memory(bytes), metadata(65536u, fault == ClearFault::DriverDispatch || fault == ClearFault::DriverBufferDispatch || fault == ClearFault::DiscardedDispatch);
    const auto metadataBytes = HtileMetadataBytes(extent);
    const bool depthOnly = depthOnlyOverride.value_or(one);
    const std::uint32_t pattern = one ? (depthOnly ? 0xfffffff0u : 0xfffc00f0u) : 0u;
    for (std::size_t i = 0u; i < metadataBytes / 4u; ++i) std::memcpy(metadata.Data() + i * 4u, &pattern, 4u);
    DepthTarget target{memory.Address(), 0u, extent, format, one ? 1.0f : 0.0f, 0u, metadata.Address(), false, fragments};
    target.depthSwizzle = 24u;
    target.pipeBankXor = one ? 0x8c00u : 0u;
    target.htileDepthOnly = depthOnly;
    target.iterate256 = iterate256;
    target.htilePipeAligned = true;
    TargetMemory otherMemory(static_cast<std::size_t>(DepthSliceBytes(extent, 4u)));
    DepthTarget otherTarget{otherMemory.Address(), 0u, extent, VK_FORMAT_D32_SFLOAT, 0.0f, 0u, 0u, false, 1u};
    Recorder recorder(context);
    recorder.Activate();
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); }
    } cleanup{recorder, context};
    if (!one) {
        metadata.Data()[metadataBytes - 1u] = std::byte{0x7f};
        QueueTargetByteWrite(context, recorder, target.htileAddress + metadataBytes - 1u, std::byte{0});
        Require(recorder.PendingWriteOverlaps(target.htileAddress, metadataBytes), "initial depth producer was not registered");
    }
    const auto view = DepthSurfaceView(context, target);
    Require(DepthSurfaceView(context, target) == view, "native depth attachment did not reuse its image");
    NoteDepthSurfaceWrite(context, target);
    std::array<std::byte, 1> beforeSampling{};
    PublicationRefuses(format, [&] { AgcDriver::GuestMemory::Read(target.address + bytes - 1u, beforeSampling); });
    PublicationRefuses(format, [&] { RequireNoMultisampleTarget(target.htileAddress + metadataBytes - 1u, 1u, "a DMA copy"); });
    const auto words = DepthSampleWords(target);
    auto texture = CachedSampledTexture(context, words);
    auto arrayTexture = CachedSampledTexture(context, words, VK_IMAGE_VIEW_TYPE_2D_ARRAY);
    Require(texture != nullptr && CachedSampledTexture(context, words) == texture && texture->SampledViewRange(false).type == VK_IMAGE_VIEW_TYPE_2D, "native depth sampled view was not reused");
    Require(arrayTexture != nullptr && arrayTexture != texture && CachedSampledTexture(context, words, VK_IMAGE_VIEW_TYPE_2D_ARRAY) == arrayTexture && arrayTexture->SampledViewRange(false).type == VK_IMAGE_VIEW_TYPE_2D_ARRAY, "native depth arrayed sampled view was not created as VK_IMAGE_VIEW_TYPE_2D_ARRAY or reused");
    Require(DepthSurfaceHolds(context, DecodeTextureResource(words), texture.get()) && DepthSurfaceHolds(context, DecodeTextureResource(words), arrayTexture.get()), "native depth sampled view is not held by its attachment");
    const std::array<std::shared_ptr<Texture>, 1> sampled{texture};
    Require(SamplesNativeDepthTarget_nid_no_patch(context, target, sampled), "a sampled view of the attached native depth target was not recognized");
    const std::array<std::shared_ptr<Texture>, 1> unused{};
    Require(!SamplesNativeDepthTarget_nid_no_patch(context, target, unused), "an unrelated depth target or texture was taken for depth feedback");
    auto unattached = target;
    unattached.address += bytes;
    Require(!SamplesNativeDepthTarget_nid_no_patch(context, unattached, sampled), "an unrelated depth target or texture was taken for depth feedback");
    auto singleSampled = target;
    singleSampled.samples = 1u;
    Require(!SamplesNativeDepthTarget_nid_no_patch(context, singleSampled, sampled), "an unrelated depth target or texture was taken for depth feedback");
    auto otherDevice = context;
    otherDevice.device = VK_NULL_HANDLE;
    Require(!SamplesNativeDepthTarget_nid_no_patch(otherDevice, target, sampled), "an unrelated depth target or texture was taken for depth feedback");
    recorder.Sync();
    const auto count = extent.width * extent.height * fragments;
    Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    const Fetch fetch(context, *texture, output, FetchShader(extent.width, extent.height, fragments, false, true));
    const Fetch arrayFetch(context, *arrayTexture, output, FetchShader(extent.width, extent.height, fragments, true, true));
    const auto check = [&](bool rendered, float offset) {
        output.Invalidate();
        for (std::uint32_t index = 0u; index < count; ++index) {
            std::array<float, 4> result{};
            std::memcpy(result.data(), output.Bytes().data() + (index + 1u) * 16u, 16u);
            const auto expected = rendered ? offset + static_cast<float>(index % fragments + 1u) / 16.0f : target.clearDepth;
            const auto tolerance = format == VK_FORMAT_D16_UNORM && rendered ? 1.0f / 65535.0f : 0.0f;
            Require(std::isfinite(result[0]) && std::abs(result[0] - expected) <= tolerance && result[1] == 0.0f && result[2] == 0.0f && result[3] == 1.0f, "native depth sampled fetch lost a raster sample or its component mapping");
        }
        Require(std::all_of(output.Bytes().begin(), output.Bytes().begin() + 16u, [](auto byte) { return byte == std::byte{0xa5}; }) && std::all_of(output.Bytes().end() - 16u, output.Bytes().end(), [](auto byte) { return byte == std::byte{0xa5}; }), "native depth sampled fetch changed output guards");
    };
    std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
    {
        CommandBatch batch(context);
        fetch.Run(batch.Handle(), count);
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
        check(false, 0.0f);
    }
    std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
    {
        CommandBatch batch(context);
        arrayFetch.Run(batch.Handle(), count);
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
        check(false, 0.0f);
    }
    {
        const DepthRaster raster(context, target, view);
        for (const auto offset : {0.0f, 0.25f}) {
            Require(DepthSurfaceView(context, target) == view, "rebinding the native depth attachment replaced its image");
            Require(CachedSampledTexture(context, words) == texture && CachedSampledTexture(context, words, VK_IMAGE_VIEW_TYPE_2D_ARRAY) == arrayTexture, "native sampled view changed between raster writes");
            std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
            {
                CommandBatch batch(context);
                raster.Run(batch.Handle(), offset);
                batch.SubmitAndWait();
            }
            if (offset == 0.0f) DepthSurfaceView(context, otherTarget);
            Require(CachedSampledTexture(context, words) == texture, "native depth shadow view changed after a raster write");
            recorder.Sync();
            CommandBatch batch(context);
            fetch.Run(batch.Handle(), count);
            RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
            batch.SubmitAndWait();
            check(true, offset);
            std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
            CommandBatch arrayBatch(context);
            arrayFetch.Run(arrayBatch.Handle(), count);
            RecordMemoryBarrier(context, arrayBatch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
            arrayBatch.SubmitAndWait();
            check(true, offset);
            const auto firstSample = DepthSurfaceFirstSample(context, words, DecodeTextureResource(words), VkComponentMapping{});
            Require(firstSample != nullptr && DepthSurfaceFirstSample(context, words, DecodeTextureResource(words), VkComponentMapping{}) == firstSample, "sample 0 of the native depth target was not read into one reused 2D image");
            recorder.Sync();
            std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
            {
                const Fetch firstFetch(context, *firstSample, output, SingleSampleFetchShader(extent.width, extent.height));
                CommandBatch firstBatch(context);
                firstFetch.Run(firstBatch.Handle(), extent.width * extent.height);
                RecordMemoryBarrier(context, firstBatch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
                firstBatch.SubmitAndWait();
            }
            output.Invalidate();
            for (std::uint32_t index = 0u; index < extent.width * extent.height; ++index) {
                std::array<float, 4> result{};
                std::memcpy(result.data(), output.Bytes().data() + (index + 1u) * 16u, 16u);
                const auto expected = offset + 1.0f / 16.0f;
                const auto tolerance = format == VK_FORMAT_D16_UNORM ? 1.0f / 65535.0f : 0.0f;
                Require(std::abs(result[0] - expected) <= tolerance && result[1] == 0.0f && result[2] == 0.0f && result[3] == 1.0f, "a 2D read of the native depth target did not return its sample 0 at pixel " + std::to_string(index) + ": " + std::to_string(result[0]) + ", expected " + std::to_string(expected));
            }
        }
        if (clearing) {
            for (std::uint32_t iteration = 0u; iteration < 3u; ++iteration) {
                {
                    CommandBatch batch(context);
                    raster.Run(batch.Handle(), static_cast<float>(iteration) / 16.0f);
                    batch.SubmitAndWait();
                }
                const bool clearOne = iteration == 1u ? !one : one;
                target.clearDepth = clearOne ? 1.0f : 0.0f;
                Require(DepthSurfaceView(context, target) == view, "updating the native clear value replaced its attachment");
                const std::uint32_t clearPattern = clearOne ? (depthOnly ? 0xfffffff0u : 0xfffc00f0u) : 0u;
                if (source == ClearSource::HtileDispatch) {
                    if (fault == ClearFault::DiscardedDispatch && clearOne) {
                        struct ShutdownDriver {
                            ~ShutdownDriver() {
                                Recorder::FailNextSubmitsForTest(0u);
                                try { AgcDriverShutdown_nid_postfix(); } catch (...) {}
                            }
                        } shutdownDriver;
                        gpuLock.unlock();
                        AgcDriverWaitForPipelineJournal_nid_postfix();
                        AgcDriverWaitIdle_nid_postfix();
                        gpuLock.lock();
                        const auto armedClears = ArmedHtileDepthClearCount();
                        const auto discardedClears = DiscardedHtileDepthClearCount();
                        const auto pendingClears = PendingHtileDepthClearDispatches(target.htileAddress);
                        Recorder::FailNextSubmitsForTest(1u);
                        std::string failure;
                        try { static_cast<void>(SubmitDriverHtileClear(target.htileAddress, gpuLock, false)); }
                        catch (const std::exception& error) { failure = error.what(); }
                        Recorder::FailNextSubmitsForTest(0u);
                        recorder.Activate();
                        if (DriverClearNeedsImports(failure, target.htileAddress, metadataBytes)) return;
                        Require(ArmedHtileDepthClearCount() == armedClears + 1u, "the HTILE clear dispatch was not armed exactly once before its batch failed (" + std::to_string(ArmedHtileDepthClearCount() - armedClears) + " armed; failure '" + failure + "')");
                        if (failure.find("injected failure") == std::string::npos) {
                            const auto [accepted, completed] = AgcDriver::DriverDetail::DriverTestAccess::SerialProgress();
                            std::string late = "none";
                            gpuLock.unlock();
                            try { AgcDriverWaitIdle_nid_postfix(); }
                            catch (const std::exception& error) { late = error.what(); }
                            gpuLock.lock();
                            Require(false, "the HTILE clear dispatch's batch was not discarded by the wait ('" + failure + "'; serials accepted " + std::to_string(accepted) + " completed " + std::to_string(completed) + ", failure latched after the wait: '" + late + "')");
                        }
                        Require(DiscardedHtileDepthClearCount() == discardedClears + 1u, "the discarded HTILE clear dispatch did not undo its clear exactly once (" + std::to_string(DiscardedHtileDepthClearCount() - discardedClears) + " undone)");
                        Require(PendingHtileDepthClearDispatches(target.htileAddress) == pendingClears, "the discarded HTILE clear dispatch left " + std::to_string(PendingHtileDepthClearDispatches(target.htileAddress) - pendingClears) + " dispatches pending on its surface");
                        if (!AgcDriver::GuestMemory::Watched(target.htileAddress, metadataBytes)) {
                            std::puts("Native HTILE clear dispatch discarded and undone; its refusal not checked: the write tracker does not cover the imported metadata range, so the clear was never armed");
                            return;
                        }
                        TargetRefuses([&] { CachedSampledTexture(context, words); }, "native multisample depth clear dispatch was discarded before it ran");
                        std::puts("Native HTILE clear dispatch discarded and refused");
                        return;
                    }
                    if ((fault == ClearFault::DriverDispatch || fault == ClearFault::DriverBufferDispatch) && clearOne) {
                        struct ShutdownDriver {
                            ~ShutdownDriver() {
                                try { AgcDriverShutdown_nid_postfix(); } catch (...) {}
                            }
                        } shutdownDriver;
                        const auto generation = AgcDriver::GuestMemory::TrackerGeneration();
                        std::optional<Context> submitted;
                        try { submitted = SubmitDriverHtileClear(target.htileAddress, gpuLock, fault == ClearFault::DriverBufferDispatch); }
                        catch (const std::exception& error) {
                            if (!DriverClearNeedsImports(error.what(), target.htileAddress, metadataBytes)) throw;
                            return;
                        }
                        const auto driverContext = *submitted;
                        recorder.Activate();
                        Require(Recorder::Active() == &recorder, "driver idle did not restore the native depth fixture recorder");
                        if (!AgcDriver::GuestMemory::Watched(target.htileAddress, metadataBytes)) {
                            Require(PrepareImportWatch(driverContext) == ImportWatch::Unwatch,
                                    "the HTILE metadata range lost write-watch coverage on a device whose host imports stay watched");
                            std::puts("skipped native HTILE write-coverage assertion: the write tracker does not cover the imported metadata range; the production depth-sampling path may still decline this clear");
                            TargetRefuses([&] { Require(DepthSurfaceHolds(context, DecodeTextureResource(words), texture.get()), "native depth owner was not retained"); },
                                          "native multisample depth clear requires tracked HTILE generations");
                            return;
                        } else {
                            const bool storedAll = AgcDriver::GuestMemory::StoredAllSince_nid_no_patch(target.htileAddress, metadataBytes, generation);
                            Require(storedAll, "driver idle returned before recording the completed HTILE dispatch");
                            std::puts("Native HTILE tracked dispatch completed");
                        }
                    } else {
                        const auto nativeBytes = fault == ClearFault::UnprovenDispatch ? 0u : static_cast<std::size_t>(metadataBytes);
                        if (fault == ClearFault::PartialStore || fault == ClearFault::PossibleStore || fault == ClearFault::CompletedPossibleStore) {
                            for (std::size_t i = 0u; i < metadataBytes / 4u; ++i) std::memcpy(metadata.Data() + i * 4u, &clearPattern, 4u);
                        }
                        const bool completionCandidate = NoteHtileDepthClear(target.htileAddress, static_cast<std::size_t>(metadataBytes), nativeBytes);
                        if (fault == ClearFault::FillDuringClear) NoteDepthMetadataFill(target.htileAddress, static_cast<std::size_t>(metadataBytes), clearPattern);
                        if (fault == ClearFault::ImportWindowWrite) {
                            const auto beforeImport = AgcDriver::GuestMemory::TrackerGeneration();
                            Require(AgcDriver::GuestMemory::ImportWatched(target.htileAddress, static_cast<std::size_t>(metadataBytes), [&] {
                                metadata.Data()[0] ^= std::byte{0x01};
                                return true;
                            }), "HTILE host import simulation failed");
                            Require(AgcDriver::GuestMemory::CollectWritesUncached(target.htileAddress, static_cast<std::size_t>(metadataBytes)) > beforeImport, "HTILE import window did not stamp its changed page");
                        }
                        if (completionCandidate && fault == ClearFault::None) {
                            TargetRefuses([&] {
                                auto uploadContext = context;
                                uploadContext.hostImportAlignment = 0;
                                GuestBufferMemory buffer(uploadContext);
                                buffer.AddWritable(target.htileAddress, metadataBytes);
                                buffer.Upload(false);
                            }, "sample-preserving guest publication");
                            const auto accepted = std::pair{target.htileAddress, static_cast<std::size_t>(metadataBytes)};
                            RequireNoResidentDepthRead_nid_no_patch(target.htileAddress, metadataBytes, accepted);
                            TargetRefuses([&] { RequireNoResidentDepthRead_nid_no_patch(target.address, bytes, accepted); }, "sample-preserving guest publication");
                            TargetRefuses([&] { RequireNoResidentDepthRead_nid_no_patch(target.htileAddress, metadataBytes + 1u, accepted); }, "sample-preserving guest publication");
                            Require(DepthSurfaceAt(target.address), "an accepted HTILE buffer access retired its native depth owner");
                        }
                        if (completionCandidate) ArmHtileDepthClear(target.htileAddress, static_cast<std::size_t>(metadataBytes));
                        if (fault == ClearFault::DiscardedArm) {
                            Require(completionCandidate, "a full HTILE mask clear was not a completion candidate");
                            const auto htileClear = std::pair{target.htileAddress, static_cast<std::size_t>(metadataBytes)};
                            const auto pendingBefore = PendingHtileDepthClearDispatches(htileClear.first);
                            HtileClearDispatch earlier;
                            QueueHtileDepthClear(earlier, htileClear.first, htileClear.second);
                            static_cast<void>(recorder.Commands());
                            const auto discarded = std::make_shared<HtileClearDispatch>();
                            recorder.OnDiscard([htileClear, discarded] { DiscardHtileDepthClear(*discarded, htileClear.first, htileClear.second); });
                            QueueHtileDepthClear(*discarded, htileClear.first, htileClear.second);
                            recorder.NotePendingWrite(htileClear.first, htileClear.second);
                            Require(PendingHtileDepthClearDispatches(htileClear.first) == pendingBefore + 2u, "two queued HTILE clear dispatches were not both pending");
                            Recorder::FailNextSubmitsForTest(1u);
                            std::string failure;
                            try { recorder.Submit(); }
                            catch (const std::exception& error) { failure = error.what(); }
                            Recorder::FailNextSubmitsForTest(0u);
                            Require(failure.find("injected failure") != std::string::npos, "the armed HTILE clear's batch was not discarded ('" + failure + "')");
                            Require(!recorder.PendingWriteOverlaps(htileClear.first, htileClear.second), "a discarded HTILE clear left its write pending");
                            Require(PendingHtileDepthClearDispatches(htileClear.first) == pendingBefore + 1u, "the discarded HTILE clear batch did not undo exactly its own pending dispatch (" + std::to_string(PendingHtileDepthClearDispatches(htileClear.first)) + " pending)");
                            DiscardHtileDepthClear(HtileClearDispatch{}, htileClear.first, htileClear.second);
                            Require(PendingHtileDepthClearDispatches(htileClear.first) == pendingBefore + 1u, "discarding a batch that never queued its HTILE clear undid another batch's pending dispatch");
                            CompleteHtileDepthClear(earlier, htileClear.first, htileClear.second);
                            Require(PendingHtileDepthClearDispatches(htileClear.first) == pendingBefore, "the completed HTILE clear dispatch was still pending");
                            TargetRefuses([&] { CachedSampledTexture(context, words); }, "native multisample depth clear dispatch was discarded before it ran");
                            std::puts("Native HTILE clear armed in a discarded batch refused");
                            return;
                        }
                        if (completionCandidate && fault == ClearFault::None) {
                            TargetRefuses([&] { RequireNoResidentDepthRead_nid_no_patch(target.htileAddress, metadataBytes, std::pair{target.htileAddress, static_cast<std::size_t>(metadataBytes)}); }, "sample-preserving guest publication");
                        }
                        if (fault == ClearFault::Overlap) NoteHtileDepthClear(target.htileAddress, static_cast<std::size_t>(metadataBytes), nativeBytes);
                        if (fault == ClearFault::SupersededClear) {
                            HtileClearDispatch superseded;
                            QueueHtileDepthClear(superseded, target.htileAddress, static_cast<std::size_t>(metadataBytes));
                            recorder.NotePendingWrite(target.htileAddress, static_cast<std::size_t>(metadataBytes));
                            Require(NoteHtileDepthClear(target.htileAddress, static_cast<std::size_t>(metadataBytes), nativeBytes), "a superseding native HTILE clear dispatch was not noted");
                            ArmHtileDepthClear(target.htileAddress, static_cast<std::size_t>(metadataBytes));
                            HtileClearDispatch superseding;
                            QueueHtileDepthClear(superseding, target.htileAddress, static_cast<std::size_t>(metadataBytes));
                            recorder.NotePendingWrite(target.htileAddress, static_cast<std::size_t>(metadataBytes));
                            CompleteHtileDepthClear(superseding, target.htileAddress, static_cast<std::size_t>(metadataBytes));
                        }
                        const auto storedBytes = fault == ClearFault::PartialStore ? 4u : static_cast<std::size_t>(metadataBytes);
                        if (fault == ClearFault::PossibleStore || fault == ClearFault::CompletedPossibleStore) {
                            const auto generation = AgcDriver::GuestMemory::TrackerGeneration();
                            AgcDriver::GuestMemory::MarkPossiblyWritten(target.htileAddress, metadataBytes);
                            Require(!AgcDriver::GuestMemory::StoredAllSince_nid_no_patch(target.htileAddress, metadataBytes, generation), "a possible HTILE range proved complete coverage");
                            if (fault == ClearFault::CompletedPossibleStore) CompleteHtileDepthClear(HtileClearDispatch{}, target.htileAddress, static_cast<std::size_t>(metadataBytes));
                        } else AgcDriver::GuestMemory::StoreOwnBytes(target.htileAddress, storedBytes, [&] {
                            for (std::size_t i = 0u; i < storedBytes / 4u; ++i) std::memcpy(metadata.Data() + i * 4u, &clearPattern, 4u);
                            if (fault == ClearFault::BadMetadata) metadata.Data()[0] = std::byte{0x0f};
                        });
                        if (fault == ClearFault::CpuWrite) metadata.Data()[metadataBytes - 1u] ^= std::byte{0x01};
                        if (fault == ClearFault::DepthWrite) memory.Data()[bytes - 1u] ^= std::byte{0x01};
                        if (fault == ClearFault::PendingWrite) QueueTargetByteWrite(context, recorder, target.htileAddress, std::byte{0});
                    }
                } else {
                    const auto nativeBytes = fault == ClearFault::UnprovenDispatch ? 0u : static_cast<std::size_t>(metadataBytes);
                    const auto storedBytes = fault == ClearFault::PartialStore ? 4u : static_cast<std::size_t>(metadataBytes);
                    if (source == ClearSource::QueuedFill) {
                        const std::uint32_t queuedPattern = fault == ClearFault::BadMetadata ? 0x0fu : clearPattern;
                        AgcDriver::GuestMemory::StoreOwnBytes(target.htileAddress, static_cast<std::size_t>(metadataBytes), [&] {
                            for (std::size_t i = 0u; i < metadataBytes / 4u; ++i) std::memcpy(metadata.Data() + i * 4u, &queuedPattern, 4u);
                        });
                        QueueTargetWordFill(context, recorder, target.htileAddress, static_cast<std::size_t>(metadataBytes), queuedPattern);
                        NoteDepthMetadataFill(target.htileAddress, static_cast<std::size_t>(metadataBytes), queuedPattern);
                    } else {
                        NoteDepthMetadataFill(target.htileAddress, static_cast<std::size_t>(metadataBytes), clearPattern);
                        if (fault == ClearFault::Overlap) NoteHtileDepthClear(target.htileAddress, static_cast<std::size_t>(metadataBytes), nativeBytes);
                        AgcDriver::GuestMemory::StoreOwnBytes(target.htileAddress, storedBytes, [&] {
                            for (std::size_t i = 0u; i < storedBytes / 4u; ++i) std::memcpy(metadata.Data() + i * 4u, &clearPattern, 4u);
                            if (fault == ClearFault::BadMetadata) metadata.Data()[0] = std::byte{0x0f};
                        });
                    }
                    if (fault == ClearFault::CpuWrite) metadata.Data()[metadataBytes - 1u] ^= std::byte{0x01};
                    if (fault == ClearFault::DepthWrite) memory.Data()[bytes - 1u] ^= std::byte{0x01};
                    if (fault == ClearFault::PendingWrite) {
                        QueueTargetByteWrite(context, recorder, target.htileAddress, std::byte{0});
                        std::string pendingRefusal;
                        try { CachedSampledTexture(context, words); }
                        catch (const std::exception& error) { pendingRefusal = error.what(); }
                        const bool refused = pendingRefusal.find("external GPU writes") != std::string::npos;
                        if (!refused) std::fprintf(stderr, "Pending HTILE texture refusal: %s\n", pendingRefusal.c_str());
                        Require(refused, "an unrecognized pending HTILE write was accepted or refused for another reason");
                    }
                }
                Require(DepthSurfaceHolds(context, DecodeTextureResource(words), texture.get()), "completed native depth clear lost its sampled view");
                recorder.Sync();
                Require(DepthSurfaceView(context, target) == view && CachedSampledTexture(context, words) == texture, "completed native depth clear replaced an attachment or cached view");
                std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
                CommandBatch batch(context);
                fetch.Run(batch.Handle(), count);
                RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
                batch.SubmitAndWait();
                check(false, 0.0f);
            }
            std::printf("Native depth completed %s format=%d samples=%u depthOnly=%u value=%u cycles=3\n", source == ClearSource::QueuedFill ? "queued metadata fill" : filling ? "metadata fill" : "clear", format, fragments, depthOnly, one);
        }
    }
    Require(std::all_of(memory.Data(), memory.Data() + bytes, [](auto value) { return value == std::byte{0xa5}; }), "native depth sampling silently published guest memory");
    std::array<std::byte, 1> probe{};
    for (const auto address : {target.address, target.address + bytes - 1u, target.htileAddress, target.htileAddress + metadataBytes - 1u}) {
        PublicationRefuses(format, [&] { RequireNoResidentDepthRead_nid_no_patch(address, 1u); });
        PublicationRefuses(format, [&] { AgcDriver::GuestMemory::Read(address, probe); });
        PublicationRefuses(format, [&] { RequireNoMultisampleTarget(address, 1u, "a DMA copy"); });
    }
    TargetMemory unrelated(65536u);
    AgcDriver::GuestMemory::Read(unrelated.Address(), probe);
    Require(probe[0] == std::byte{0xa5}, "resident depth guard blocked an unrelated read");
    auto alias = target;
    alias.htileAddress += 65536u;
    PublicationRefuses(format, [&] { DepthSurfaceView(context, alias); });
    alias = target;
    alias.htileDepthOnly = !target.htileDepthOnly;
    PublicationRefuses(format, [&] { DepthSurfaceView(context, alias); });
    auto resource = DecodeTextureResource(words);
    for (std::uint32_t field = 0u; field < 18u; ++field) {
        auto changed = resource;
        switch (field) {
            case 0u: changed.samples = fragments == 2u ? 4u : 2u; break;
            case 1u: ++changed.width; break;
            case 2u: ++changed.height; break;
            case 3u: changed.format = 20u; break;
            case 4u: changed.dimension = TextureDimension::k2DArray; break;
            case 5u: changed.depthOrLastArray = 1u; break;
            case 6u: changed.baseArray = 1u; break;
            case 7u: changed.minLod = 1u; break;
            case 8u: changed.pipeBankXor ^= 0x100u; break;
            case 9u: changed.dccAddress += 256u; break;
            case 10u: changed.dccPipeAligned = false; break;
            case 11u: changed.iterate256 = !changed.iterate256; break;
            case 12u: changed.allocatedMipCount = 2u; break;
            case 13u: changed.mipCount = 2u; break;
            case 14u: changed.baseLevel = 1u; break;
            case 15u: changed.lastLevel = 1u; break;
            case 16u: changed.dccAlphaOnMsb = true; break;
            case 17u: changed.tileMode = TextureTileMode::kR64KBX; break;
        }
        TargetRefuses([&] { DepthSurfaceTexture(context, words, changed, VkComponentMapping{}); }, field == 4u ? "sample-preserving guest publication" : "native multisample depth sampled");
    }
    memory.Data()[bytes - 1u] = std::byte{0x5a};
    TargetRefuses([&] { CachedSampledTexture(context, words); }, "guest writes");
    TargetRefuses([&] { DepthSurfaceHolds(context, resource, texture.get()); }, "guest writes");
    texture.reset();
    arrayTexture.reset();
    std::printf("Native depth format=%u samples=%u clear=%u iterate256=%u: imported, rasterized twice, sampled and refused conflicts\n", static_cast<std::uint32_t>(format), fragments, one, iterate256);
}

void CheckUnwrittenGuestAccess(Context context, VkFormat format, std::uint32_t fragments) {
    const VkExtent2D extent{5u, 3u};
    const auto bytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, format == VK_FORMAT_D16_UNORM ? 2u : 4u, fragments));
    const auto metadataBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    TargetMemory memory(bytes), metadata(65536u), unrelated(65536u);
    const auto guestByte = [](std::size_t offset) { return static_cast<std::byte>(offset * 7u + 3u); };
    for (std::size_t offset = 0u; offset < bytes; ++offset) memory.Data()[offset] = guestByte(offset);
    std::memset(metadata.Data(), 0, metadataBytes);
    DepthTarget target{memory.Address(), 0u, extent, format, 0.0f, 0u, metadata.Address(), false, fragments};
    target.depthSwizzle = 24u;
    target.iterate256 = target.htilePipeAligned = target.htileDepthOnly = true;
    Recorder recorder(context);
    recorder.Activate();
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); }
    } cleanup{recorder, context};
    const auto resident = [&] { return HasResidentDepthGuards_nid_no_patch() && DepthSurfaceAt(target.address); };
    auto view = DepthSurfaceView(context, target);
    Require(view != VK_NULL_HANDLE && resident(), "unwritten native depth fixture has no resident owner");
    auto otherDevice = context;
    otherDevice.device = VK_NULL_HANDLE;
    TargetRefuses([&] { NoteDepthSurfaceWrite(otherDevice, target); }, "retired while its draw resolved resources");
    auto unattached = target;
    unattached.address += 65536u;
    TargetRefuses([&] { NoteDepthSurfaceWrite(context, unattached); }, "retired while its draw resolved resources");
    std::array<std::byte, 1> probe{};
    AgcDriver::GuestMemory::Read(unrelated.Address(), probe);
    Require(resident(), "an unrelated guest read retired a native depth surface");
    for (const bool readMetadata : {false, true}) {
        if (readMetadata) RequireNoMultisampleTarget(target.htileAddress + metadataBytes - 1u, 1u, "a DMA copy");
        else {
            AgcDriver::GuestMemory::Read(target.address + bytes - 1u, probe);
            Require(probe[0] == guestByte(bytes - 1u), "a guest read over an unwritten native depth surface did not return its guest bytes");
        }
        Require(!resident(), "a guest access left an unwritten native depth surface resident");
        TargetRefuses([&] { NoteDepthSurfaceWrite(context, target); }, "retired while its draw resolved resources");
        RequireNoResidentDepthRead_nid_no_patch(target.address, bytes);
        RequireNoResidentDepthRead_nid_no_patch(target.htileAddress, metadataBytes);
        recorder.Sync();
        const auto rebound = DepthSurfaceView(context, target);
        Require(rebound != VK_NULL_HANDLE && rebound != view && resident(), "rebinding after a guest access did not import a new native depth surface");
        view = rebound;
    }
    NoteDepthSurfaceWrite(context, target);
    PublicationRefuses(format, [&] { AgcDriver::GuestMemory::Read(target.address, probe); });
    PublicationRefuses(format, [&] { RequireNoMultisampleTarget(target.htileAddress, 1u, "a DMA copy"); });
    Require(resident(), "a refused guest access retired a written native depth surface");
    for (std::size_t offset = 0u; offset < bytes; ++offset) Require(memory.Data()[offset] == guestByte(offset), "retiring an unwritten native depth surface changed its guest bytes");
    Require(std::all_of(metadata.Data(), metadata.Data() + metadataBytes, [](std::byte value) { return value == std::byte{0}; }), "retiring an unwritten native depth surface changed its HTILE");
    std::printf("Native depth format=%u samples=%u: guest access retired the unwritten surface and refused the written one\n", static_cast<std::uint32_t>(format), fragments);
}

enum class BufferWrite { DepthPlane, Htile };

bool FixtureImportsInPlace() {
    if (SharedMemoryReachableByGpuStores()) return true;
    const Device importing(true);
    const auto context = importing.GetContext();
    TargetMemory probe(65536u, true);
    Recorder recorder(context);
    recorder.Activate();
    GuestBufferMemory buffer(context);
    buffer.AddWritable(probe.Address(), 65536u);
    buffer.Upload(false);
    const bool imported = HostImportCovers(context, probe.Address(), 65536u);
    buffer.WriteBack();
    recorder.Sync();
    return imported;
}

void CheckBufferWrite(Context context, VkFormat format, std::uint32_t fragments, BufferWrite write) {
    const VkExtent2D extent{5u, 3u};
    const auto bytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, format == VK_FORMAT_D16_UNORM ? 2u : 4u, fragments));
    const auto metadataBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    TargetMemory memory(bytes, true), metadata(65536u, true), unrelated(65536u, true);
    const auto guestByte = [](std::size_t offset) { return static_cast<std::byte>(offset * 5u + 1u); };
    for (std::size_t offset = 0u; offset < bytes; ++offset) memory.Data()[offset] = guestByte(offset);
    std::memset(metadata.Data(), 0, metadataBytes);
    DepthTarget target{memory.Address(), 0u, extent, format, 0.0f, 0u, metadata.Address(), false, fragments};
    target.depthSwizzle = 24u;
    target.iterate256 = target.htilePipeAligned = target.htileDepthOnly = true;
    Recorder recorder(context);
    recorder.Activate();
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); }
    } cleanup{recorder, context};
    const auto resident = [&] { return HasResidentDepthGuards_nid_no_patch() && DepthSurfaceAt(target.address); };
    const auto upload = [&](std::uint64_t address, std::size_t length) {
        GuestBufferMemory buffer(context);
        buffer.AddWritable(address, length);
        buffer.Upload(false);
        Require(HostImportCovers(context, address, length), "the native depth buffer-write fixture was not bound as a host import");
        buffer.WriteBack();
    };
    Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE && resident(), "native depth buffer-write fixture has no resident owner");
    upload(unrelated.Address(), 256u);
    Require(resident(), "an unrelated buffer write retired a native depth surface");
    if (write == BufferWrite::DepthPlane) upload(target.address + bytes - 256u, 256u);
    else upload(target.htileAddress, metadataBytes);
    Require(!resident(), "a buffer the GPU may write left an unwritten native depth surface resident over it");
    for (std::size_t offset = 0u; offset < bytes; ++offset) Require(memory.Data()[offset] == guestByte(offset), "releasing an unwritten native depth surface for a buffer write changed its guest bytes");
    Require(std::all_of(metadata.Data(), metadata.Data() + metadataBytes, [](std::byte value) { return value == std::byte{0}; }), "releasing an unwritten native depth surface for a buffer write changed its HTILE");
}

void CheckBufferWrites(Context context, VkFormat format, std::uint32_t fragments) {
    if (context.hostImportAlignment == 0u) {
        std::printf("skipped native depth buffer writes: the device lacks VK_EXT_external_memory_host, VK_KHR_buffer_device_address or the bufferDeviceAddress feature\n");
        return;
    }
    if (!FixtureImportsInPlace()) {
        std::printf("skipped native depth buffer writes: /dev/udmabuf cannot be opened and the fixture is not imported in place without it\n");
        return;
    }
    for (const auto write : {BufferWrite::DepthPlane, BufferWrite::Htile}) CheckBufferWrite(context, format, fragments, write);
    std::printf("Native depth format=%u samples=%u: a GPU buffer write over the depth or HTILE released the unwritten surface\n", static_cast<std::uint32_t>(format), fragments);
}

void CheckHtileRouting(Context context, VkFormat format, std::uint32_t fragments) {
    const VkExtent2D extent{5u, 3u};
    const auto bytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, format == VK_FORMAT_D16_UNORM ? 2u : 4u, fragments));
    TargetMemory memory(bytes), metadata(65536u), single(65536u);
    const auto metadataBytes = HtileMetadataBytes(extent);
    std::memset(metadata.Data(), 0, metadataBytes);
    const std::vector<std::byte> cleared(metadata.Data(), metadata.Data() + metadataBytes);
    const auto untouched = [&] { return std::equal(cleared.begin(), cleared.end(), metadata.Data()); };
    DepthTarget target{memory.Address(), 0u, extent, format, 0.0f, 0u, metadata.Address(), false, fragments};
    target.depthSwizzle = 24u;
    target.iterate256 = target.htilePipeAligned = true;
    Recorder recorder(context);
    recorder.Activate();
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); }
    } cleanup{recorder, context};
    const auto view = DepthSurfaceView(context, target);
    Require(HasResidentDepthGuards_nid_no_patch(), "the native depth owner installed no guest guard");
    Require(untouched(), "the first bind of a native depth target stored expanded HTILE words back");
    Require(DepthSurfaceView(context, target) == view && untouched(), "rebinding a native-owned depth target went through the generic HTILE store-back");
    auto alias = target;
    alias.samples = 1u;
    alias.address = single.Address();
    Require(DepthSurfaceView(context, alias) != VK_NULL_HANDLE, "a single-sample bind could not retire an unwritten native HTILE owner");
    Require(untouched(), "a single-sample bind over a native owner's HTILE stored expanded words into it");
    std::printf("Native depth format=%u samples=%u: binds over the owner's HTILE left its words alone\n", static_cast<std::uint32_t>(format), fragments);
}

void CheckSampleBesideHtileOwner(Context context, VkFormat format, std::uint32_t fragments) {
    const VkExtent2D extent{5u, 3u};
    const auto bytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, format == VK_FORMAT_D16_UNORM ? 2u : 4u, fragments));
    TargetMemory memory(bytes), metadata(65536u), single(65536u);
    std::memset(metadata.Data(), 0xff, HtileMetadataBytes(extent));
    TextureDetiler detiler(context);
    context.detiler = &detiler;
    Recorder recorder(context);
    recorder.Activate();
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); }
    } cleanup{recorder, context};
    DepthTarget sampled{single.Address(), 0u, extent, format, 1.0f, 0u, metadata.Address(), false, 1u};
    sampled.depthSwizzle = XorSwizzleMode(TextureTileMode::kZ64KBX);
    sampled.htilePipeAligned = true;
    Require(DepthSurfaceView(context, sampled) != VK_NULL_HANDLE, "the single-sample target beside a native owner could not be bound");
    std::memset(metadata.Data(), 0, HtileMetadataBytes(extent));
    AgcDriver::GuestMemory::BumpCollectEpoch();
    DepthTarget owner{memory.Address(), 0u, extent, format, 0.0f, 0u, metadata.Address(), false, fragments};
    owner.depthSwizzle = 24u;
    owner.iterate256 = owner.htilePipeAligned = true;
    Require(DepthSurfaceView(context, owner) != VK_NULL_HANDLE, "a native depth target with another target's HTILE could not be bound");
    NoteDepthSurfaceWrite(context, owner);
    Require(HasResidentDepthGuards_nid_no_patch(), "the native depth owner with another target's HTILE installed no guest guard");
    GuestTextureResource resource{};
    resource.baseAddress = sampled.address;
    resource.width = extent.width;
    resource.height = extent.height;
    resource.format = format == VK_FORMAT_D16_UNORM ? 7u : 22u;
    resource.dimension = TextureDimension::k2D;
    resource.tileMode = TextureTileMode::kZ64KBX;
    resource.mipCount = resource.allocatedMipCount = 1u;
    resource.dccAddress = sampled.htileAddress;
    resource.dccPipeAligned = true;
    resource.dstSelX = 4u; resource.dstSelY = 5u; resource.dstSelZ = 6u; resource.dstSelW = 7u;
    const std::array<std::uint32_t, 8> descriptor{};
    Require(DepthSurfaceTexture(context, descriptor, resource, {}) != nullptr, "a depth surface whose HTILE a native depth target uses could not be sampled");
    const std::span words(reinterpret_cast<const std::uint32_t*>(metadata.Data()), HtileMetadataBytes(extent) / sizeof(std::uint32_t));
    Require(HasResidentDepthGuards_nid_no_patch() && std::ranges::all_of(words, [](std::uint32_t word) { return word == 0u; }), "sampling a depth surface published the native depth owner that has its HTILE");
    std::printf("Native depth format=%u samples=%u: a sample beside the owner left its guard and its HTILE alone\n", static_cast<std::uint32_t>(format), fragments);
}

enum class StencilFault { None, DepthWord, StencilWord, PartialStencil, MixedDepth, UnwatchedStencil, StencilWrite, StencilQueued, FillPartial, FillDepthWord, FillStencilWord, FillPartialStore, FillCpuWrite, FillStencilWrite, FillOverlap, MaskClear, HtileWord, HtileNeighbour };

void CheckStencilTarget(Context context, std::uint32_t fragments, bool one, bool filling, StencilFault fault = StencilFault::None, bool pipeAligned = true) {
    const VkExtent2D extent{5u, 3u};
    const auto bytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, fragments));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, fragments));
    TargetMemory memory(bytes), stencil(stencilBytes), metadata(65536u);
    const auto metadataBytes = HtileBlockBytes(pipeAligned);
    const auto clearWord = [](bool value) { return value ? 0xfffc00f0u : 0u; };
    const auto setWord = [&](std::size_t offset, std::uint32_t word) { std::memcpy(metadata.Data() + offset, &word, 4u); };
    const auto setWords = [&](std::uint32_t word, std::size_t count) { for (std::size_t offset = 0u; offset + 4u <= count; offset += 4u) setWord(offset, word); };
    setWords(clearWord(one), fault == StencilFault::HtileNeighbour ? metadataBytes : 65536u);
    if (fault == StencilFault::DepthWord) setWord(0u, clearWord(one) | 0xfu);
    if (fault == StencilFault::StencilWord) setWord(0u, clearWord(one) | 0x300u);
    if (fault == StencilFault::PartialStencil) setWord(metadataBytes - 4u, clearWord(one) | 0x100u);
    if (fault == StencilFault::MixedDepth) setWord(metadataBytes - 4u, clearWord(!one));
    if (fault == StencilFault::HtileWord) setWord(metadataBytes - 4u, clearWord(one) ^ 0x10u);
    if (fault == StencilFault::UnwatchedStencil) AgcDriver::GuestMemory::Unwatch(stencil.Address(), stencilBytes);
    DepthTarget target{memory.Address(), stencil.Address(), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, one ? 1.0f : 0.0f, 0x5au, metadata.Address(), true, fragments};
    target.depthSwizzle = 24u;
    target.pipeBankXor = one ? 0x8c00u : 0u;
    target.iterate256 = target.htilePipeAligned = pipeAligned;
    Recorder recorder(context);
    recorder.Activate();
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); }
    } cleanup{recorder, context};
    const auto view = DepthSurfaceView(context, target);
    NoteDepthSurfaceWrite(context, target);
    const auto words = DepthSampleWords(target);
    auto texture = CachedSampledTexture(context, words);
    Require(texture != nullptr && CachedSampledTexture(context, words) == texture, "native depth-stencil sampled view was not reused");
    std::array<std::byte, 1> probe{};
    for (const auto address : {target.stencilAddress, target.stencilAddress + stencilBytes - 1u}) TargetRefuses([&] { AgcDriver::GuestMemory::Read(address, probe); }, "sample-preserving guest publication");
    if (fault == StencilFault::StencilWrite) stencil.Data()[stencilBytes - 1u] ^= std::byte{0x01};
    if (fault == StencilFault::StencilQueued) QueueTargetByteWrite(context, recorder, target.stencilAddress + stencilBytes - 1u, std::byte{0x5a});
    if (fault == StencilFault::StencilWrite || fault == StencilFault::StencilQueued) CachedSampledTexture(context, words);
    recorder.Sync();
    const auto count = extent.width * extent.height * fragments;
    Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    const Fetch fetch(context, *texture, output, FetchShader(extent.width, extent.height, fragments, false, true));
    const auto sample = [&](const DepthRaster* raster, float offset, std::optional<float> drawn) {
        std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
        if (raster != nullptr) {
            CommandBatch rasterBatch(context);
            raster->Run(rasterBatch.Handle(), offset);
            rasterBatch.SubmitAndWait();
            Require(CachedSampledTexture(context, words) == texture, "native depth-stencil sampled view changed after a raster write");
            recorder.Sync();
        }
        CommandBatch batch(context);
        fetch.Run(batch.Handle(), count);
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
        output.Invalidate();
        for (std::uint32_t index = 0u; index < count; ++index) {
            std::array<float, 4> result{};
            std::memcpy(result.data(), output.Bytes().data() + (index + 1u) * 16u, 16u);
            const auto expected = drawn ? *drawn + static_cast<float>(index % fragments + 1u) / 16.0f : target.clearDepth;
            Require(result == std::array<float, 4>{expected, 0.0f, 0.0f, 1.0f}, "native depth-stencil sampled fetch lost a depth sample or a stencil test outcome");
        }
    };
    const auto checkCleared = [&] {
        sample(nullptr, 0.0f, std::nullopt);
        const DepthRaster miss(context, target, view, StencilUse{VK_COMPARE_OP_EQUAL, VK_STENCIL_OP_KEEP, static_cast<std::uint8_t>(target.clearStencil + 1u)});
        sample(&miss, 0.375f, std::nullopt);
        const DepthRaster hit(context, target, view, StencilUse{VK_COMPARE_OP_EQUAL, VK_STENCIL_OP_KEEP, target.clearStencil});
        sample(&hit, 0.25f, 0.25f);
    };
    checkCleared();
    if (filling) {
        const DepthRaster replace(context, target, view, StencilUse{VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0xc3u});
        for (std::uint32_t iteration = 0u; iteration < 3u; ++iteration) {
            const auto offset = static_cast<float>(iteration) / 16.0f;
            sample(&replace, offset, offset);
            {
                const DepthRaster stale(context, target, view, StencilUse{VK_COMPARE_OP_EQUAL, VK_STENCIL_OP_KEEP, target.clearStencil});
                sample(&stale, 0.375f, offset);
            }
            const bool clearOne = iteration == 1u ? !one : one;
            target.clearDepth = clearOne ? 1.0f : 0.0f;
            target.clearStencil = iteration == 1u ? 0x33u : 0x5au;
            Require(DepthSurfaceView(context, target) == view, "updating the native depth-stencil clear values replaced its attachment");
            const auto fillBytes = fault == StencilFault::FillPartial ? metadataBytes - 4u : metadataBytes;
            if (fault == StencilFault::MaskClear) NoteHtileDepthClear(target.htileAddress, metadataBytes, metadataBytes);
            else NoteDepthMetadataFill(target.htileAddress, fillBytes, clearWord(clearOne));
            if (fault == StencilFault::FillOverlap) NoteDepthMetadataFill(target.htileAddress, fillBytes, clearWord(clearOne));
            const auto storedBytes = fault == StencilFault::FillPartialStore ? 4u : fillBytes;
            AgcDriver::GuestMemory::StoreOwnBytes(target.htileAddress, storedBytes, [&] {
                setWords(clearWord(clearOne), storedBytes);
                if (fault == StencilFault::FillDepthWord) setWord(0u, clearWord(clearOne) | 0xfu);
                if (fault == StencilFault::FillStencilWord) setWord(0u, clearWord(clearOne) | 0x300u);
            });
            if (fault == StencilFault::FillCpuWrite) metadata.Data()[metadataBytes - 1u] ^= std::byte{0x01};
            if (fault == StencilFault::FillStencilWrite) stencil.Data()[0] ^= std::byte{0x01};
            Require(CachedSampledTexture(context, words) == texture, "completed native depth-stencil fill replaced its sampled view");
            recorder.Sync();
            checkCleared();
        }
    }
    Require(std::all_of(stencil.Data(), stencil.Data() + stencilBytes, [](auto value) { return value == std::byte{0xa5}; }), "native depth-stencil sampling silently published the stencil plane");
    texture.reset();
    std::printf("Native depth-stencil samples=%u clear=%u fill=%u: imported, stencil-tested, sampled%s\n", fragments, one, filling, filling ? " and refilled three times" : "");
}

enum class PlaneFault { None, StencilWrite, UnwatchedStencil, HtileWord, PartialStencilFill, UnmappedPartialStencilFill, StencilFillPattern, StencilFillUnstored, StencilFillCpuWrite, StencilFillStoredFirst, StencilSameValueStore, StencilOtherValueStore, UnmappedPartialHtileFill, ReleasedStencil };
enum class PlaneFill { None, Htile, Stencil, Both };

void CheckSeparateStencilTarget(Context context, std::uint32_t fragments, bool one, PlaneFill fill, PlaneFault fault = PlaneFault::None, bool pipeAligned = true) {
    const VkExtent2D extent{5u, 3u};
    const auto bytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, fragments));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, fragments));
    TargetMemory memory(bytes), stencil(stencilBytes), metadata(65536u);
    const auto metadataBytes = HtileBlockBytes(pipeAligned);
    const std::uint32_t clearWord = one ? 0xfffffff0u : 0u;
    const auto setWords = [&] { for (std::size_t offset = 0u; offset + 4u <= metadataBytes; offset += 4u) std::memcpy(metadata.Data() + offset, &clearWord, 4u); };
    setWords();
    if (fault == PlaneFault::HtileWord) metadata.Data()[metadataBytes - 4u] ^= std::byte{0x10};
    const std::uint8_t clearStencil = one ? 0x5au : 0u;
    std::memset(stencil.Data(), clearStencil, stencilBytes);
    if (fault == PlaneFault::UnwatchedStencil) AgcDriver::GuestMemory::Unwatch(stencil.Address(), stencilBytes);
    const std::vector<std::byte> imported(stencil.Data(), stencil.Data() + stencilBytes);
    DepthTarget target{memory.Address(), stencil.Address(), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, one ? 1.0f : 0.0f, clearStencil, metadata.Address(), false, fragments};
    target.depthSwizzle = 24u;
    target.pipeBankXor = one ? 0x8c00u : 0u;
    target.iterate256 = target.htilePipeAligned = pipeAligned;
    target.htileDepthOnly = true;
    Recorder recorder(context);
    recorder.Activate();
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); }
    } cleanup{recorder, context};
    std::optional<PublicationHookScope> storeDuringImport;
    if (fault == PlaneFault::StencilSameValueStore || fault == PlaneFault::StencilOtherValueStore) {
        const auto value = static_cast<std::uint8_t>(fault == PlaneFault::StencilSameValueStore ? clearStencil : clearStencil ^ 0x01u);
        storeDuringImport.emplace([&, value](DepthPublicationStage stage) {
            if (stage == DepthPublicationStage::StencilPlaneRead) *reinterpret_cast<volatile std::uint8_t*>(stencil.Data() + stencilBytes - 1u) = value;
        });
    }
    const auto view = DepthSurfaceView(context, target);
    storeDuringImport.reset();
    const auto words = DepthSampleWords(target);
    auto texture = CachedSampledTexture(context, words);
    Require(texture != nullptr && CachedSampledTexture(context, words) == texture, "native depth with a separate stencil plane: sampled view was not reused");
    if (fault == PlaneFault::StencilWrite) {
        stencil.Data()[stencilBytes - 1u] ^= std::byte{0x01};
        CachedSampledTexture(context, words);
    }
    recorder.Sync();
    const auto count = extent.width * extent.height * fragments;
    Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    const Fetch fetch(context, *texture, output, FetchShader(extent.width, extent.height, fragments, false, true));
    auto bareWords = words;
    bareWords[6] &= ~((0xffu << 24u) | (1u << 21u) | (1u << 19u));
    bareWords[7] = 0u;
    NoteRenderControl(target, 0x60u);
    auto bare = CachedSampledTexture(context, bareWords);
    Require(bare != nullptr && bare != texture && CachedSampledTexture(context, bareWords) == bare, "native depth sampled through a descriptor without HTILE was not given its own reused view");
    const Fetch bareFetch(context, *bare, output, FetchShader(extent.width, extent.height, fragments, false, true));
    auto xorWords = bareWords;
    xorWords[0] ^= 0x04u;
    TargetRefuses([&] { CachedSampledTexture(context, xorWords); }, "native multisample depth sampled metadata or XOR mismatch");
    auto otherWords = words;
    otherWords[7] += 1u;
    TargetRefuses([&] { CachedSampledTexture(context, otherWords); }, "native multisample depth sampled metadata or XOR mismatch");
    const auto sample = [&](const Fetch& reader, const DepthRaster* raster, float offset, std::optional<float> drawn) {
        std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
        if (raster != nullptr) {
            CommandBatch rasterBatch(context);
            raster->Run(rasterBatch.Handle(), offset);
            rasterBatch.SubmitAndWait();
            Require(CachedSampledTexture(context, words) == texture, "native depth with a separate stencil plane: sampled view changed after a raster write");
            recorder.Sync();
        }
        CommandBatch batch(context);
        reader.Run(batch.Handle(), count);
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
        output.Invalidate();
        for (std::uint32_t index = 0u; index < count; ++index) {
            std::array<float, 4> result{};
            std::memcpy(result.data(), output.Bytes().data() + (index + 1u) * 16u, 16u);
            const auto expected = drawn ? *drawn + static_cast<float>(index % fragments + 1u) / 16.0f : target.clearDepth;
            Require(result == std::array<float, 4>{expected, 0.0f, 0.0f, 1.0f}, "native depth with a separate stencil plane: a sampled fetch lost a depth sample or a stencil test outcome");
        }
    };
    sample(fetch, nullptr, 0.0f, std::nullopt);
    sample(bareFetch, nullptr, 0.0f, std::nullopt);
    {
        const DepthRaster miss(context, target, view, StencilUse{VK_COMPARE_OP_EQUAL, VK_STENCIL_OP_KEEP, static_cast<std::uint8_t>(clearStencil + 1u)});
        sample(fetch, &miss, 0.375f, std::nullopt);
        const DepthRaster hit(context, target, view, StencilUse{VK_COMPARE_OP_EQUAL, VK_STENCIL_OP_KEEP, clearStencil});
        sample(fetch, &hit, 0.25f, 0.25f);
        sample(bareFetch, nullptr, 0.0f, 0.25f);
    }
    if (fault == PlaneFault::UnmappedPartialHtileFill) {
        RetireUnmappedDepth_nid_no_patch(target.htileAddress, metadataBytes);
        NoteDepthMetadataFill(target.htileAddress, metadataBytes - 4u, clearWord);
        Require(CachedSampledTexture(context, words) == texture, "a fill over an unmapped HTILE plane replaced the sampled view");
        sample(fetch, nullptr, 0.0f, 0.25f);
        NoteDepthMetadataFill(target.htileAddress, metadataBytes, clearWord);
        Require(CachedSampledTexture(context, words) == texture, "a whole fill over an unmapped HTILE plane replaced the sampled view");
        sample(fetch, nullptr, 0.0f, 0.25f);
        sample(bareFetch, nullptr, 0.0f, 0.25f);
    }
    if (fault == PlaneFault::ReleasedStencil) {
        struct Released {
            void* pointer;
            std::size_t bytes;
            Released(void* pointer, std::size_t bytes) : pointer(pointer), bytes(bytes) {
#ifdef _WIN32
                DWORD previous = 0u;
                Require(VirtualProtect(pointer, bytes, PAGE_NOACCESS, &previous) != 0, "cannot protect the released stencil plane");
#else
                Require(mprotect(pointer, bytes, PROT_NONE) == 0, "cannot protect the released stencil plane");
#endif
                GuestAllocations::GuestAllocationsInvalidate_nid_postfix(reinterpret_cast<std::uintptr_t>(pointer), bytes);
            }
            ~Released() {
#ifdef _WIN32
                DWORD previous = 0u;
                VirtualProtect(pointer, bytes, PAGE_READWRITE, &previous);
#else
                mprotect(pointer, bytes, PROT_READ | PROT_WRITE);
#endif
                GuestAllocations::GuestAllocationsInvalidate_nid_postfix(reinterpret_cast<std::uintptr_t>(pointer), bytes);
            }
        };
        RetireUnmappedDepth_nid_no_patch(stencil.Address(), stencilBytes);
        const Released released(stencil.Data(), stencilBytes);
        Require(!AgcDriver::GuestMemory::Accessible(stencil.Data(), stencilBytes) && AgcDriver::GuestMemory::Watched(stencil.Address(), stencilBytes), "a released stencil plane fixture must stay watched and become inaccessible");
        Require(DepthSurfaceAt(target.address), "a released stencil plane retired the native depth owner");
        Require(CachedSampledTexture(context, words) == texture, "a released stencil plane replaced the sampled view");
        sample(fetch, nullptr, 0.0f, 0.25f);
        sample(bareFetch, nullptr, 0.0f, 0.25f);
    }
    const bool htileFill = fill == PlaneFill::Htile || fill == PlaneFill::Both;
    const bool stencilFill = fill == PlaneFill::Stencil || fill == PlaneFill::Both;
    const std::uint8_t stencilValue = one ? 0x11u : 0u;
    const auto pendingAt = [&](std::uint64_t address) {
        std::array<DepthResultsQuery, 1> query{{{address, address + 4u, texture.get()}}};
        DepthSurfacesPendingResultsOverlap(query);
        Require(query[0].over == DepthSurfacePendingResultsOverlap(address, 4u), "the batched and single depth producer queries disagree over a native multisample plane");
        return query[0].over;
    };
    const auto outside = metadata.Address() + 32768u;
    if (fill != PlaneFill::None) {
        const DepthRaster replace(context, target, view, StencilUse{VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0xc3u});
        sample(fetch, &replace, 0.125f, 0.125f);
        const auto serial = DepthProducerSerial();
        if (fault == PlaneFault::None) Require(!pendingAt(memory.Address()) && !pendingAt(stencil.Address()) && !pendingAt(outside), "a settled native multisample target reported pending plane results");
        if (htileFill) {
            NoteDepthMetadataFill(target.htileAddress, metadataBytes, clearWord);
            AgcDriver::GuestMemory::StoreOwnBytes(target.htileAddress, metadataBytes, setWords);
        }
        if (stencilFill) {
            const auto fillBytes = fault == PlaneFault::PartialStencilFill || fault == PlaneFault::UnmappedPartialStencilFill ? stencilBytes / 2u : stencilBytes;
            const std::uint32_t pattern = fault == PlaneFault::StencilFillPattern ? 0x00010001u : stencilValue * 0x01010101u;
            const auto storeStencil = [&] { AgcDriver::GuestMemory::StoreOwnBytes(stencil.Address(), fillBytes, [&] { std::memset(stencil.Data(), stencilValue, fillBytes); }); };
            if (fault == PlaneFault::StencilFillStoredFirst) storeStencil();
            if (fault == PlaneFault::UnmappedPartialStencilFill) RetireUnmappedDepth_nid_no_patch(stencil.Address(), stencilBytes);
            NoteDepthMetadataFill(stencil.Address(), fillBytes, pattern);
            if (fault != PlaneFault::StencilFillUnstored && fault != PlaneFault::StencilFillStoredFirst && fault != PlaneFault::UnmappedPartialStencilFill) storeStencil();
            if (fault == PlaneFault::StencilFillCpuWrite) stencil.Data()[stencilBytes - 1u] ^= std::byte{0x01};
        }
        if (fault == PlaneFault::None) {
            Require(DepthProducerSerial() != serial, "a tracked HTILE or stencil plane fill did not move the depth producer serial");
            Require(pendingAt(memory.Address()) == htileFill, "a tracked HTILE fill was not pending over the depth plane, or a stencil plane fill alone was");
            Require(pendingAt(stencil.Address()) == stencilFill, "a tracked stencil plane fill was not pending over the stencil plane, or an HTILE fill alone was");
            Require(!pendingAt(outside), "a tracked HTILE or stencil plane fill was pending outside its planes");
        }
        Require(CachedSampledTexture(context, words) == texture, "a whole-plane fill replaced the sampled view of a target with a separate stencil plane");
        if (fault == PlaneFault::None) Require(!pendingAt(memory.Address()) && !pendingAt(stencil.Address()), "a settled HTILE or stencil plane fill stayed pending");
        recorder.Sync();
        if (htileFill) sample(fetch, nullptr, 0.0f, std::nullopt);
        else sample(fetch, nullptr, 0.0f, 0.125f);
        const std::uint8_t expected = stencilFill && fault != PlaneFault::UnmappedPartialStencilFill ? stencilValue : 0xc3u;
        const DepthRaster kept(context, target, view, StencilUse{VK_COMPARE_OP_EQUAL, VK_STENCIL_OP_KEEP, expected});
        sample(fetch, &kept, 0.25f, 0.25f);
        const DepthRaster other(context, target, view, StencilUse{VK_COMPARE_OP_EQUAL, VK_STENCIL_OP_KEEP, static_cast<std::uint8_t>(expected == 0xc3u ? clearStencil : 0xc3u)});
        sample(fetch, &other, 0.375f, 0.25f);
        sample(bareFetch, nullptr, 0.0f, 0.25f);
    }
    if (stencilFill && fault == PlaneFault::UnmappedPartialStencilFill) Require(std::equal(imported.begin(), imported.end(), stencil.Data()), "a fill over an unmapped stencil plane changed the guest stencil bytes");
    else if (stencilFill) Require(std::all_of(stencil.Data(), stencil.Data() + stencilBytes, [&](auto value) { return value == std::byte{stencilValue}; }), "native depth sampling with a separate stencil plane changed the filled guest stencil plane");
    else Require(std::equal(imported.begin(), imported.end(), stencil.Data()), "native depth sampling with a separate stencil plane changed the guest stencil plane");
    bare.reset();
    texture.reset();
    std::printf("Native depth with a separate stencil plane samples=%u clear=%u fill=%u pipeAligned=%u: imported, stencil-tested and sampled with and without HTILE; other metadata and XOR refused\n", fragments, one, static_cast<std::uint32_t>(fill), pipeAligned);
}

void CheckStencilFillKeepsRenderedLocations(Context context, std::uint32_t fragments) {
    const VkExtent2D extent{5u, 3u};
    const auto bytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, fragments));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, fragments));
    TargetMemory memory(bytes), stencil(stencilBytes), metadata(65536u);
    const auto metadataBytes = HtileBlockBytes(false);
    const std::uint32_t clearWord = 0xfffffff0u;
    for (std::size_t offset = 0u; offset + 4u <= metadataBytes; offset += 4u) std::memcpy(metadata.Data() + offset, &clearWord, 4u);
    std::memset(stencil.Data(), 0x5a, stencilBytes);
    DepthTarget target{memory.Address(), stencil.Address(), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0x5au, metadata.Address(), false, fragments};
    target.depthSwizzle = 24u;
    target.pipeBankXor = 0x8c00u;
    target.iterate256 = target.htilePipeAligned = false;
    target.htileDepthOnly = true;
    context.stencilShadowCopyProbes.emplace_back(std::pair{HostDepthFormat(context, target.format), fragments}, false);
    Recorder recorder(context);
    recorder.Activate();
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); }
    } cleanup{recorder, context};
    DepthSurfaceView(context, target);
    auto texture = CachedSampledTexture(context, DepthSampleWords(target));
    Require(texture != nullptr, "a native depth target with a separate stencil plane was not sampled");
    RenderedSampleLocations drawn{fragments, true};
    for (std::uint32_t sample = 0u; sample < fragments; ++sample) drawn.locations[sample] = {0.125f + 0.75f * static_cast<float>(sample % 2u), 0.875f - 0.75f * static_cast<float>(sample % 2u)};
    const auto fill = [&](std::uint8_t value) {
        NoteDepthMetadataFill(stencil.Address(), stencilBytes, value * 0x01010101u);
        AgcDriver::GuestMemory::StoreOwnBytes(stencil.Address(), stencilBytes, [&] { std::memset(stencil.Data(), value, stencilBytes); });
        Require(CachedSampledTexture(context, DepthSampleWords(target)) == texture, "a stencil plane fill replaced the sampled view of a target with a separate stencil plane");
        recorder.Sync();
        std::optional<RenderedSampleLocations> rendered;
        DepthSurfaceAnchorSource(context, target, rendered);
        return rendered;
    };
    NoteDepthSurfaceWrite(context, target);
    NoteDepthSurfaceRendered(context, target, drawn);
    const auto kept = fill(0x11u);
    Require(kept.has_value() && kept->samples == drawn.samples && kept->located && std::ranges::equal(kept->locations, drawn.locations, [](const VkSampleLocationEXT& a, const VkSampleLocationEXT& b) { return a.x == b.x && a.y == b.y; }), "a stencil plane fill replaced the sample locations the stored depth samples were drawn at");
    NoteDepthSurfaceWrite(context, target);
    Require(!fill(0x22u).has_value(), "a stencil plane fill recorded sample locations for stored depth samples no draw had recorded them for");
    texture.reset();
    std::printf("Native depth with a separate stencil plane samples=%u: a stencil plane fill kept the recorded sample locations of the stored depth and left unknown ones unknown\n", fragments);
}

enum class GhostFill { Stored, QueuedAfterNote, QueuedBeforeNote, QueuedNotedTwice };
enum class GhostFault { None, LaterStencilWrite, OtherHtileWord, PartialHtileFill, CreationRefused, RepeatedStencilNote, UnwrittenReach, WrittenReach };

void CheckGhostSequence(Context context, std::uint32_t fragments, GhostFill path, GhostFault fault = GhostFault::None) {
    const VkExtent2D extent{5u, 3u};
    const auto bytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, fragments));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, fragments));
    TargetMemory memory(bytes), stencil(stencilBytes), metadata(65536u);
    const auto metadataBytes = HtileBlockBytes(false);
    std::memset(memory.Data(), 0x5c, bytes);
    std::memset(metadata.Data(), 0, metadataBytes);
    if (fault == GhostFault::CreationRefused) metadata.Data()[metadataBytes - 4u] = std::byte{0x10};
    std::memset(stencil.Data(), 0, stencilBytes);
    DepthTarget target{memory.Address(), stencil.Address(), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 0.0f, 0u, metadata.Address(), false, fragments};
    target.depthSwizzle = 24u;
    target.htileDepthOnly = true;
    Recorder recorder(context);
    recorder.Activate();
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); }
    } cleanup{recorder, context};
    const auto view = DepthSurfaceView(context, target);
    for (const auto& range : {std::pair{target.htileAddress, metadataBytes}, std::pair{target.stencilAddress, stencilBytes}}) {
        const auto address = range.first;
        const auto size = range.second;
        const bool htile = address == target.htileAddress;
        if (path == GhostFill::QueuedBeforeNote) QueueTargetWordFill(context, recorder, address, size, 0u);
        NoteDepthMetadataFill(address, size, 0u);
        if (!htile && fault == GhostFault::RepeatedStencilNote) NoteDepthMetadataFill(address, size, 0u);
        if (path == GhostFill::QueuedNotedTwice) {
            QueueTargetWordFill(context, recorder, address, size, 0u);
            NoteDepthMetadataFill(address, size, 0u);
        }
        if (path == GhostFill::QueuedAfterNote) QueueTargetWordFill(context, recorder, address, htile && fault == GhostFault::PartialHtileFill ? size - 4u : size, htile && fault == GhostFault::OtherHtileWord ? 0xfffffff0u : 0u);
        if (path == GhostFill::Stored) AgcDriver::GuestMemory::StoreOwnBytes(address, size, [&] { std::memset(reinterpret_cast<void*>(address), 0, size); });
    }
    if (fault == GhostFault::LaterStencilWrite) QueueTargetByteWrite(context, recorder, target.stencilAddress + stencilBytes - 1u, std::byte{0});
    if (fault == GhostFault::UnwrittenReach || fault == GhostFault::WrittenReach) {
        const std::array<std::pair<std::uint64_t, std::uint64_t>, 3> reach{{{target.address, target.address + bytes}, {target.htileAddress, target.htileAddress + metadataBytes}, {target.stencilAddress, target.stencilAddress + stencilBytes}}};
        recorder.NotePendingReach(reach);
        if (fault == GhostFault::WrittenReach) recorder.OnComplete([address = target.address] { AgcDriver::GuestMemory::MarkPossiblyWritten(address, 4u); });
    }
    const auto words = DepthSampleWords(target);
    auto texture = CachedSampledTexture(context, words);
    Require(texture != nullptr, "native depth sampled after the HTILE and stencil plane fills was not imported");
    recorder.Sync();
    const auto count = extent.width * extent.height * fragments;
    Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    const Fetch fetch(context, *texture, output, FetchShader(extent.width, extent.height, fragments, false, true));
    const auto sample = [&](const DepthRaster* raster, float offset, std::optional<float> drawn) {
        std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
        if (raster != nullptr) {
            CommandBatch rasterBatch(context);
            raster->Run(rasterBatch.Handle(), offset);
            rasterBatch.SubmitAndWait();
            Require(CachedSampledTexture(context, words) == texture, "native depth sampled after the HTILE and stencil plane fills changed its view after a raster write");
            recorder.Sync();
        }
        CommandBatch batch(context);
        fetch.Run(batch.Handle(), count);
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
        output.Invalidate();
        for (std::uint32_t index = 0u; index < count; ++index) {
            std::array<float, 4> result{};
            std::memcpy(result.data(), output.Bytes().data() + (index + 1u) * 16u, 16u);
            const auto expected = drawn ? *drawn + static_cast<float>(index % fragments + 1u) / 16.0f : target.clearDepth;
            Require(result == std::array<float, 4>{expected, 0.0f, 0.0f, 1.0f}, "native depth sampled after the HTILE and stencil plane fills lost a depth sample or a stencil test outcome");
        }
    };
    sample(nullptr, 0.0f, std::nullopt);
    const DepthRaster miss(context, target, view, StencilUse{VK_COMPARE_OP_EQUAL, VK_STENCIL_OP_KEEP, 1u});
    sample(&miss, 0.375f, std::nullopt);
    const DepthRaster hit(context, target, view, StencilUse{VK_COMPARE_OP_EQUAL, VK_STENCIL_OP_KEEP, 0u});
    sample(&hit, 0.25f, 0.25f);
    Require(std::all_of(stencil.Data(), stencil.Data() + stencilBytes, [](auto value) { return value == std::byte{0}; }), "native depth sampling after the stencil plane fill changed the guest stencil plane");
    texture.reset();
    std::printf("Native depth after HTILE and stencil plane fills samples=%u path=%u: imported, sampled the cleared depth and stencil-tested the filled stencil\n", fragments, static_cast<std::uint32_t>(path));
}

enum class AliasCase { Cleared, DrawnAfterClear, OtherFormat, OtherSamples, Drawn, SecondTarget, SecondTargetAfterImport };

constexpr std::string_view stencilAliasRefusal = "native multisample stencil plane aliases a multisampled colour target whose samples are only on the host";

void CheckAliasedStencil(Context context, std::uint32_t fragments, AliasCase which, std::uint32_t colorFragments = 0u, bool filled = true) {
    const VkExtent2D extent{5u, 3u};
    const auto bytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, fragments));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, fragments));
    TargetMemory memory(bytes), stencil(stencilBytes), metadata(65536u);
    const auto metadataBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::memset(metadata.Data(), 0, metadataBytes);
    DepthTarget target{memory.Address(), stencil.Address(), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 0.0f, 0u, metadata.Address(), false, fragments};
    target.depthSwizzle = 24u;
    target.iterate256 = target.htilePipeAligned = true;
    target.htileDepthOnly = true;
    ColorTarget color{};
    color.address = color.surfaceAddress = stencil.Address();
    color.extent = color.surfaceExtent = extent;
    color.format = which == AliasCase::OtherFormat ? VK_FORMAT_R8G8_UNORM : VK_FORMAT_R8_UNORM;
    color.elementBytes = which == AliasCase::OtherFormat ? 2u : 1u;
    color.tileMode = ColorTileMode::RenderTarget;
    color.samples = which == AliasCase::OtherSamples ? colorFragments : fragments;
    color.bytes = static_cast<std::size_t>(extent.width) * extent.height * color.elementBytes;
    Recorder recorder(context);
    recorder.Activate();
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); ClearMultisampleTargets(context.device); }
    } cleanup{recorder, context};
    const auto absorb = [&](std::uint8_t value) {
        const std::uint32_t pattern = value * 0x01010101u;
        Require(MultisampledColorFillAbsorbs(color.address, stencilBytes, pattern), "the colour target over the stencil plane did not absorb its fill");
        NoteDepthMetadataFill(color.address, stencilBytes, pattern);
        NoteColorMetadataFill(color.address, stencilBytes, pattern);
    };
    constexpr std::uint8_t cleared = 0x5au, refilled = 0x33u;
    MultisampleTargetView(context, color);
    if (which != AliasCase::Drawn) absorb(cleared);
    if (which == AliasCase::DrawnAfterClear) MultisampleTargetView(context, color);
    const auto drawSecond = [&] {
        auto second = color;
        second.format = VK_FORMAT_R8_UINT;
        MultisampleTargetView(context, second);
        const auto owners = MultisampleColorTargetsOver(stencil.Address(), stencilBytes);
        Require(owners.size() == 2u && owners.front().byte == cleared, "the stencil plane does not lie under two colour targets of which the first holds its fill");
    };
    if (which == AliasCase::SecondTarget) drawSecond();
    const auto view = DepthSurfaceView(context, target);
    const auto words = DepthSampleWords(target);
    auto texture = CachedSampledTexture(context, words);
    Require(texture != nullptr, "native depth over a stencil plane aliased by a colour target was not imported");
    recorder.Sync();
    const auto count = extent.width * extent.height * fragments;
    Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    const Fetch fetch(context, *texture, output, FetchShader(extent.width, extent.height, fragments, false, true));
    const auto read = [&](std::optional<float> drawn) {
        CommandBatch batch(context);
        fetch.Run(batch.Handle(), count);
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
        output.Invalidate();
        for (std::uint32_t index = 0u; index < count; ++index) {
            std::array<float, 4> result{};
            std::memcpy(result.data(), output.Bytes().data() + (index + 1u) * 16u, 16u);
            const auto expected = drawn ? *drawn + static_cast<float>(index % fragments + 1u) / 16.0f : target.clearDepth;
            Require(result == std::array<float, 4>{expected, 0.0f, 0.0f, 1.0f}, "native depth over an aliased stencil plane lost a depth sample or a stencil test outcome");
        }
    };
    const auto sample = [&](const DepthRaster& raster, float offset, std::optional<float> drawn) {
        std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
        CommandBatch rasterBatch(context);
        raster.Run(rasterBatch.Handle(), offset);
        rasterBatch.SubmitAndWait();
        Require(CachedSampledTexture(context, words) == texture, "native depth over an aliased stencil plane changed its view after a raster write");
        recorder.Sync();
        read(drawn);
    };
    const auto untouched = [&] { return std::all_of(stencil.Data(), stencil.Data() + stencilBytes, [](auto value) { return value == std::byte{0xa5}; }); };
    if (which == AliasCase::SecondTargetAfterImport) {
        std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
        read(std::nullopt);
        drawSecond();
        TargetRefuses([&] { CachedSampledTexture(context, words); }, stencilAliasRefusal);
        texture.reset();
        std::printf("Native depth over a stencil plane aliased by an R8 colour target samples=%u: imported from its clear, refused once a second colour target covered the plane\n", fragments);
        return;
    }
    if (which != AliasCase::Cleared) {
        std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
        read(std::nullopt);
        const auto stencilWords = StencilSampleWords(target);
        TargetRefuses([&] { DepthSurfaceView(context, target, true, true); }, stencilAliasRefusal);
        TargetRefuses([&] { DepthSurfaceViewWithStencilWriteIntent(context, target, true, true, false); }, stencilAliasRefusal);
        TargetRefuses([&] { CachedSampledTexture(context, stencilWords); }, stencilAliasRefusal);
        Require(DepthSurfaceView(context, target) == view && CachedSampledTexture(context, words) == texture, "a depth-only use of a target whose stencil plane is unproven was refused or replaced its view");
        Require(DepthSurfaceViewWithStencilWriteIntent(context, target, true, false, false) == view, "a depth-only bind of an unproven stencil plane was refused or replaced its view");
        if (!filled) {
            recorder.Sync();
            std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
            read(std::nullopt);
            Require(untouched(), "native depth over an unproven aliased stencil plane read or wrote the guest stencil plane");
            texture.reset();
            std::printf("Native depth over a stencil plane aliased by a colour target samples=%u case=%u: imported with the plane unproven, depth sampled, a stencil-tested bind and a stencil plane sample refused\n", fragments, static_cast<std::uint32_t>(which));
            return;
        }
        absorb(cleared);
        Require(DepthSurfaceView(context, target, true, true) == view, "a stencil-tested bind after a whole stencil plane fill replaced its attachment");
        recorder.Sync();
    }
    sample(DepthRaster(context, target, view, StencilUse{VK_COMPARE_OP_EQUAL, VK_STENCIL_OP_KEEP, static_cast<std::uint8_t>(cleared + 1u)}), 0.375f, std::nullopt);
    sample(DepthRaster(context, target, view, StencilUse{VK_COMPARE_OP_EQUAL, VK_STENCIL_OP_KEEP, cleared}), 0.25f, 0.25f);
    absorb(refilled);
    Require(CachedSampledTexture(context, words) == texture, "a fill of the colour target over an aliased stencil plane replaced the sampled view");
    recorder.Sync();
    sample(DepthRaster(context, target, view, StencilUse{VK_COMPARE_OP_EQUAL, VK_STENCIL_OP_KEEP, cleared}), 0.375f, 0.25f);
    sample(DepthRaster(context, target, view, StencilUse{VK_COMPARE_OP_EQUAL, VK_STENCIL_OP_KEEP, refilled}), 0.125f, 0.125f);
    MultisampleTargetView(context, color);
    TargetRefuses([&] { CachedSampledTexture(context, words); }, "native multisample stencil plane aliases a multisampled colour target whose samples are only on the host");
    Require(untouched(), "native depth over an aliased stencil plane read or wrote the guest stencil plane");
    texture.reset();
    std::printf("Native depth over a stencil plane aliased by an R8 colour target samples=%u case=%u: %s, refilled from its fill, refused once the colour target drew\n", fragments, static_cast<std::uint32_t>(which), which == AliasCase::Cleared ? "imported from the colour target's clear" : "imported unproven and proven by a whole-plane fill the colour target absorbed");
}

void CheckStencilView(Context context, std::uint32_t fragments) {
    const VkExtent2D extent{5u, 3u};
    const auto bytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, fragments));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, fragments));
    TargetMemory memory(bytes), stencil(stencilBytes), metadata(65536u);
    const auto metadataBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::memset(metadata.Data(), 0, metadataBytes);
    std::memset(stencil.Data(), 0, stencilBytes);
    DepthTarget target{memory.Address(), stencil.Address(), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 0.0f, 0u, metadata.Address(), false, fragments};
    target.depthSwizzle = 24u;
    target.pipeBankXor = 0x8c00u;
    target.iterate256 = target.htilePipeAligned = true;
    target.htileDepthOnly = true;
    Recorder recorder(context);
    recorder.Activate();
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); }
    } cleanup{recorder, context};
    const auto view = DepthSurfaceView(context, target);
    const auto depthWords = DepthSampleWords(target);
    const auto stencilWords = StencilSampleWords(target);
    auto depth = CachedSampledTexture(context, depthWords);
    auto stencilTexture = CachedSampledTexture(context, stencilWords);
    Require(depth != nullptr && stencilTexture != nullptr && stencilTexture != depth && CachedSampledTexture(context, stencilWords) == stencilTexture, "the stencil plane of a native D32S8 target was not given its own reused sampled view");
    Require(DepthSurfaceHolds(context, DecodeTextureResource(stencilWords), stencilTexture.get()), "the native stencil view is not held by its attachment");
    recorder.Sync();
    const auto count = extent.width * extent.height * fragments;
    Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    const std::array images{VkDescriptorImageInfo{VK_NULL_HANDLE, depth->View(), depth->Layout()}, VkDescriptorImageInfo{VK_NULL_HANDLE, stencilTexture->View(), stencilTexture->Layout()}};
    const Fetch fetch(context, images, output, DepthStencilFetchShader(extent.width, extent.height, fragments));
    const DepthRaster raster(context, target, view, StencilUse{VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0u}, true);
    const auto check = [&](std::optional<float> drawn, auto reference) {
        std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
        CommandBatch batch(context);
        fetch.Run(batch.Handle(), count);
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
        output.Invalidate();
        for (std::uint32_t index = 0u; index < count; ++index) {
            std::array<std::uint32_t, 4> result{};
            std::memcpy(result.data(), output.Bytes().data() + (index + 1u) * 16u, 16u);
            const auto sample = index % fragments, pixel = index / fragments;
            const auto expected = drawn ? *drawn + static_cast<float>(sample + 1u) / 16.0f : target.clearDepth;
            const auto stencilExpected = drawn ? reference(pixel % extent.width, pixel / extent.width, sample) : target.clearStencil;
            Require(result == std::array<std::uint32_t, 4>{std::bit_cast<std::uint32_t>(expected), stencilExpected, 0u, 1u}, "a native D32S8 sample read through the depth and stencil views in one dispatch lost its depth, its stencil or the stencil view's component mapping");
        }
        Require(std::all_of(output.Bytes().begin(), output.Bytes().begin() + 16u, [](auto byte) { return byte == std::byte{0xa5}; }), "the depth and stencil fetch changed its output guard");
    };
    check(std::nullopt, [](std::uint32_t, std::uint32_t, std::uint32_t) { return 0u; });
    for (const auto round : {0u, 1u}) {
        const auto reference = [&](std::uint32_t x, std::uint32_t y, std::uint32_t sample) { return 0x10u + round * 0x78u + (y * extent.width + x) * fragments + sample; };
        const auto offset = static_cast<float>(round) / 8.0f;
        {
            CommandBatch rasterBatch(context);
            raster.RunPerPixel(rasterBatch.Handle(), offset, reference);
            rasterBatch.SubmitAndWait();
        }
        Require(CachedSampledTexture(context, stencilWords) == stencilTexture && CachedSampledTexture(context, depthWords) == depth, "a raster write replaced the native depth or stencil view");
        recorder.Sync();
        check(offset, reference);
    }
    auto resource = DecodeTextureResource(stencilWords);
    for (const auto& [field, expected] : std::array{
             std::pair{0u, "native multisample depth sampled identity or format mismatch"},
             std::pair{1u, "native multisample depth sampled identity or format mismatch"},
             std::pair{2u, "native multisample depth sampled identity or format mismatch"},
             std::pair{3u, "native multisample depth sampled array, mip or layout is not implemented"},
             std::pair{4u, "native multisample depth sampled metadata or XOR mismatch"},
             std::pair{5u, "native multisample depth sampled metadata or XOR mismatch"}}) {
        auto changed = resource;
        switch (field) {
            case 0u: changed.format = 1u; break;
            case 1u: changed.samples = fragments == 2u ? 4u : 2u; break;
            case 2u: ++changed.width; break;
            case 3u: changed.tileMode = TextureTileMode::kR64KBX; break;
            case 4u: changed.pipeBankXor ^= 0x100u; break;
            case 5u: changed.dccAddress = target.htileAddress; break;
        }
        TargetRefuses([&] { DepthSurfaceTexture(context, stencilWords, changed, VkComponentMapping{}); }, expected);
    }
    Require(std::all_of(stencil.Data(), stencil.Data() + stencilBytes, [](auto value) { return value == std::byte{0}; }), "sampling the native stencil view read or wrote the guest stencil plane");
    stencilTexture.reset();
    depth.reset();
    std::printf("Native D32S8 stencil view samples=%u: per-pixel, per-sample stencil and depth read in one dispatch through an R8_UINT and a D32 2D MSAA T#, twice after raster writes; other stencil descriptors refused\n", fragments);
}

enum class DepthAliasCase { Mismatched, Matching, Partial, UnprovenWord, OtherClearWord, OtherSamples, DrawnAfterImport, NewTargetAfterImport, Unchanged, DrawnBeforeImport, StencilWord, AliasedStencilPlane, SameFillAfterImport, OtherFillAfterImport, PartialFillAfterImport, DrawnThenSameFill, HtileWordThenSameFill, NegativeZeroFill, NanFill, FillShortOfAlias, PartialThenSameFill, OtherThenSameFill, DoubleSameFill, TripleSameFill, SameOtherSameFill, SamePartialSameFill, SameDrawSameFill, UnknownThenPartialFill };

constexpr std::string_view depthAliasRefusal = "native multisample depth or HTILE aliases a multisampled colour target whose samples are only on the host";
constexpr std::string_view unprovenHtileRefusal = "native multisample depth initial HTILE does not prove its clear value";
constexpr std::string_view unprovenStencilHtileRefusal = "native multisample stencil initial HTILE does not prove its clear value";
constexpr std::string_view guestDepthWriteRefusal = "guest writes over native multisample depth are not implemented";

enum class HtileLayout { DepthOnly, Stencil, NoStencil };

struct AliasedDepthHtile {
    HtileLayout layout;
    bool one;
    std::uint32_t word;
};

constexpr std::array aliasedDepthHtiles{AliasedDepthHtile{HtileLayout::DepthOnly, false, 0u}, AliasedDepthHtile{HtileLayout::DepthOnly, true, 0xfffffff0u}, AliasedDepthHtile{HtileLayout::Stencil, false, 0xf0u}, AliasedDepthHtile{HtileLayout::Stencil, false, 0u}, AliasedDepthHtile{HtileLayout::Stencil, true, 0xfffc00f0u}, AliasedDepthHtile{HtileLayout::NoStencil, false, 0xf0u}, AliasedDepthHtile{HtileLayout::NoStencil, false, 0u}, AliasedDepthHtile{HtileLayout::NoStencil, true, 0xfffc00f0u}};

void CheckAliasedDepth(Context context, std::uint32_t fragments, const AliasedDepthHtile& htile, DepthAliasCase which, std::uint32_t colorFragments = 0u) {
    const VkExtent2D extent{5u, 3u};
    const auto bytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, fragments));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, fragments));
    TargetMemory memory(bytes), stencil(stencilBytes), metadata(65536u);
    const auto metadataBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    const bool one = htile.one;
    const bool depthOnly = htile.layout == HtileLayout::DepthOnly;
    const bool stencilFormat = htile.layout != HtileLayout::NoStencil;
    const std::uint32_t proving = htile.word;
    const auto storeWords = [](std::uint64_t address, std::size_t size, std::uint32_t word) { std::fill_n(reinterpret_cast<std::uint32_t*>(address), size / sizeof(std::uint32_t), word); };
    std::memset(memory.Data(), 0x5c, bytes);
    std::memset(stencil.Data(), 0, stencilBytes);
    storeWords(metadata.Address(), metadataBytes, which == DepthAliasCase::OtherClearWord ? proving ^ (depthOnly ? 0xfffffff0u : 0xfffc0000u) : proving);
    if (which == DepthAliasCase::UnprovenWord) storeWords(metadata.Address() + metadataBytes - sizeof(std::uint32_t), sizeof(std::uint32_t), proving | 15u);
    if (which == DepthAliasCase::StencilWord) storeWords(metadata.Address() + metadataBytes - sizeof(std::uint32_t), sizeof(std::uint32_t), proving | 0x100u);
    DepthTarget target{memory.Address(), stencilFormat ? stencil.Address() : 0u, extent, stencilFormat ? VK_FORMAT_D32_SFLOAT_S8_UINT : VK_FORMAT_D32_SFLOAT, one ? 1.0f : 0.0f, 0u, metadata.Address(), htile.layout == HtileLayout::Stencil, fragments};
    target.depthSwizzle = 24u;
    target.iterate256 = target.htilePipeAligned = true;
    target.htileDepthOnly = depthOnly;
    ColorTarget color{};
    color.address = color.surfaceAddress = memory.Address();
    color.extent = color.surfaceExtent = extent;
    color.format = VK_FORMAT_R32_SFLOAT;
    color.elementBytes = 4u;
    color.tileMode = which == DepthAliasCase::Partial || which == DepthAliasCase::FillShortOfAlias ? ColorTileMode::Standard4KB : ColorTileMode::RenderTarget;
    color.samples = which == DepthAliasCase::OtherSamples ? colorFragments : fragments;
    color.bytes = static_cast<std::size_t>(extent.width) * extent.height * color.elementBytes;
    const auto colorBytes = static_cast<std::size_t>(MultisampledColorBytes(color));
    if (which == DepthAliasCase::FillShortOfAlias) color.bytes = colorBytes * 2u / color.samples;
    Recorder recorder(context);
    recorder.Activate();
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); ClearMultisampleTargets(context.device); }
    } cleanup{recorder, context};
    const auto fill = [&](std::uint64_t address, std::size_t size, std::uint32_t word) {
        NoteDepthMetadataFill(address, size, word);
        NoteColorMetadataFill(address, size, word);
        AgcDriver::GuestMemory::StoreOwnBytes(address, size, [&] { storeWords(address, size, word); });
    };
    const float aliasValue = which == DepthAliasCase::Matching ? target.clearDepth : which == DepthAliasCase::NegativeZeroFill ? 0.0f : 0.25f;
    const auto aliasPattern = std::bit_cast<std::uint32_t>(aliasValue);
    MaterializeMultisampleTargetClear(context, color);
    Require(MultisampledColorFillAbsorbs(color.address, colorBytes, aliasPattern), "the colour target over the depth plane did not absorb its clear");
    NoteDepthMetadataFill(color.address, colorBytes, aliasPattern);
    NoteColorMetadataFill(color.address, colorBytes, aliasPattern);
    MaterializeMultisampleTargetClear(context, color);
    const auto alias = MultisampleColorTargetOver(memory.Address(), bytes);
    Require(alias && alias->newest == MultisampleColorContent::Clear && alias->value && alias->value->float32[0] == aliasValue && alias->address == memory.Address() && alias->samples == color.samples && (which == DepthAliasCase::Partial ? alias->bytes < bytes : which == DepthAliasCase::FillShortOfAlias ? alias->bytes == colorBytes * 2u : alias->bytes == bytes), "the R32F colour target over the depth plane does not hold its clear over the range the case needs");
    const auto noteAliasFill = [&](std::size_t size, std::uint32_t pattern, bool absorbed) {
        Require(MultisampledColorFillAbsorbs(color.address, size, pattern) == absorbed, "the colour target over the depth plane absorbed a fill it cannot hold or refused one it can");
        NoteDepthMetadataFill(color.address, size, pattern);
        NoteColorMetadataFill(color.address, size, pattern);
    };
    if (which == DepthAliasCase::UnknownThenPartialFill) {
        noteAliasFill(colorBytes / 2u, aliasPattern, false);
        const auto unknown = MultisampleColorTargetOver(memory.Address(), bytes);
        Require(unknown && unknown->newest == MultisampleColorContent::Unknown, "the colour target over the depth plane does not hold unknown contents after a fill of half its range");
    }
    if (which == DepthAliasCase::DrawnBeforeImport) MultisampleTargetView(context, color);
    if (which == DepthAliasCase::AliasedStencilPlane) {
        auto plane = color;
        plane.address = plane.surfaceAddress = stencil.Address();
        plane.format = VK_FORMAT_R8_UNORM;
        plane.elementBytes = 1u;
        plane.bytes = static_cast<std::size_t>(extent.width) * extent.height;
        MultisampleTargetView(context, plane);
    }
    DepthSurfaceView(context, target);
    fill(target.htileAddress, metadataBytes, proving);
    if (depthOnly) fill(target.stencilAddress, stencilBytes, 0u);
    const auto words = DepthSampleWords(target);
    auto texture = CachedSampledTexture(context, words);
    Require(texture != nullptr, "native depth over a depth plane aliased by a colour target was not imported");
    recorder.Sync();
    const auto count = extent.width * extent.height * fragments;
    Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    const Fetch fetch(context, *texture, output, FetchShader(extent.width, extent.height, fragments, false, true));
    const auto read = [&] {
        std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
        CommandBatch batch(context);
        fetch.Run(batch.Handle(), count);
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
        output.Invalidate();
        for (std::uint32_t index = 0u; index < count; ++index) {
            std::array<float, 4> result{};
            std::memcpy(result.data(), output.Bytes().data() + (index + 1u) * 16u, 16u);
            Require(result == std::array<float, 4>{target.clearDepth, 0.0f, 0.0f, 1.0f}, "native depth over an aliased depth plane did not read DB_DEPTH_CLEAR in every sample");
        }
    };
    read();
    if (which == DepthAliasCase::Unchanged) {
        Require(CachedSampledTexture(context, words) == texture, "a second sample of native depth over an unchanged aliased depth plane replaced its view");
        recorder.Sync();
        read();
    }
    if (which == DepthAliasCase::DrawnAfterImport || which == DepthAliasCase::DrawnThenSameFill) MultisampleTargetView(context, color);
    if (which == DepthAliasCase::HtileWordThenSameFill) reinterpret_cast<std::uint32_t*>(metadata.Data())[0] = proving | 15u;
    const bool sameFirst = which == DepthAliasCase::DoubleSameFill || which == DepthAliasCase::TripleSameFill || which == DepthAliasCase::SameOtherSameFill || which == DepthAliasCase::SamePartialSameFill || which == DepthAliasCase::SameDrawSameFill;
    const bool partialRefill = which == DepthAliasCase::PartialFillAfterImport || which == DepthAliasCase::UnknownThenPartialFill;
    const bool refilled = sameFirst || partialRefill || which == DepthAliasCase::SameFillAfterImport || which == DepthAliasCase::OtherFillAfterImport || which == DepthAliasCase::DrawnThenSameFill || which == DepthAliasCase::HtileWordThenSameFill || which == DepthAliasCase::NegativeZeroFill || which == DepthAliasCase::NanFill || which == DepthAliasCase::FillShortOfAlias || which == DepthAliasCase::PartialThenSameFill || which == DepthAliasCase::OtherThenSameFill;
    const bool kept = which == DepthAliasCase::SameFillAfterImport || which == DepthAliasCase::DoubleSameFill || which == DepthAliasCase::TripleSameFill;
    const auto otherPattern = std::bit_cast<std::uint32_t>(aliasValue + 0.5f);
    if (which == DepthAliasCase::PartialThenSameFill) noteAliasFill(colorBytes / 2u, aliasPattern, false);
    if (which == DepthAliasCase::OtherThenSameFill) noteAliasFill(colorBytes, otherPattern, true);
    if (sameFirst) noteAliasFill(colorBytes, aliasPattern, true);
    if (which == DepthAliasCase::TripleSameFill) noteAliasFill(colorBytes, aliasPattern, true);
    if (which == DepthAliasCase::SameOtherSameFill) noteAliasFill(colorBytes, otherPattern, true);
    if (which == DepthAliasCase::SamePartialSameFill) noteAliasFill(colorBytes / 2u, aliasPattern, false);
    if (which == DepthAliasCase::SameDrawSameFill) MultisampleTargetView(context, color);
    if (refilled) {
        const auto refillBytes = partialRefill ? colorBytes / 2u : colorBytes;
        const auto refill = which == DepthAliasCase::OtherFillAfterImport ? otherPattern : which == DepthAliasCase::NegativeZeroFill ? 0x80000000u : which == DepthAliasCase::NanFill ? 0x7fc00000u : aliasPattern;
        const bool absorbed = !partialRefill && which != DepthAliasCase::NanFill;
        noteAliasFill(refillBytes, refill, absorbed);
        const auto filled = MultisampleColorTargetOver(memory.Address(), bytes);
        Require(filled && filled->newest == (absorbed ? MultisampleColorContent::Fill : MultisampleColorContent::Unknown), "the colour target over the depth plane does not hold the fill the case needs as its newest content");
    }
    if (kept) {
        Require(CachedSampledTexture(context, words) == texture, "a sample of native depth after a fill rewrote its colour alias's clear value replaced its view");
        recorder.Sync();
        read();
    }
    if (refilled && !kept) TargetRefuses([&] { CachedSampledTexture(context, words); }, which == DepthAliasCase::HtileWordThenSameFill ? guestDepthWriteRefusal : depthAliasRefusal);
    if (which == DepthAliasCase::NewTargetAfterImport) {
        auto other = color;
        other.format = VK_FORMAT_R16G16_SFLOAT;
        TargetRefuses([&] { PrepareMultisampleTargetForDraw_nid_no_patch(context, other); }, "initial multisample color contents overlap another native owner");
        Require(DepthSurfaceAt(target.address) && CachedSampledTexture(context, words) == texture, "refused color initialization released the resident depth owner");
        recorder.Sync();
        read();
        MultisampleTargetView(context, other);
    }
    if (which == DepthAliasCase::DrawnAfterImport || which == DepthAliasCase::NewTargetAfterImport) TargetRefuses([&] { CachedSampledTexture(context, words); }, depthAliasRefusal);
    Require(std::all_of(memory.Data(), memory.Data() + bytes, [](auto value) { return value == std::byte{0x5c}; }), "native depth over an aliased depth plane read or wrote the guest depth plane");
    Require(std::all_of(stencil.Data(), stencil.Data() + stencilBytes, [](auto value) { return value == std::byte{0}; }), "native depth over an aliased depth plane changed the guest stencil plane");
    texture.reset();
    const char* after = which == DepthAliasCase::Unchanged ? ", sampled again unchanged" : which == DepthAliasCase::DrawnAfterImport ? ", refused once the colour target drew" : which == DepthAliasCase::NewTargetAfterImport ? ", refused once a second colour target covered the plane" : which == DepthAliasCase::SameFillAfterImport ? ", sampled again after a whole fill of the colour target's clear value" : which == DepthAliasCase::OtherFillAfterImport ? ", refused once the colour target took a whole fill of another value" : which == DepthAliasCase::PartialFillAfterImport ? ", refused once half the colour target took a fill of its clear value" : which == DepthAliasCase::DrawnThenSameFill ? ", refused once the colour target drew and took a whole fill of its clear value" : which == DepthAliasCase::HtileWordThenSameFill ? ", refused once a guest write changed an HTILE word before a whole fill of the colour target's clear value" : which == DepthAliasCase::NegativeZeroFill ? ", refused once the colour target cleared to 0.0 took a whole fill of -0.0" : which == DepthAliasCase::NanFill ? ", refused once the colour target took a whole fill of a NaN" : which == DepthAliasCase::FillShortOfAlias ? ", refused once the colour target took a fill of its clear value over its footprint but not its whole guarded range" : which == DepthAliasCase::PartialThenSameFill ? ", refused once the colour target took a fill of half its range and then a whole fill of its clear value" : which == DepthAliasCase::OtherThenSameFill ? ", refused once the colour target took a whole fill of another value and then one of its clear value" : which == DepthAliasCase::DoubleSameFill ? ", sampled again after two whole fills of the colour target's clear value" : which == DepthAliasCase::TripleSameFill ? ", sampled again after three whole fills of the colour target's clear value" : which == DepthAliasCase::SameOtherSameFill ? ", refused once whole fills of its clear value, another value and its clear value followed" : which == DepthAliasCase::SamePartialSameFill ? ", refused once a whole fill of its clear value, a fill of half its range and a whole fill of its clear value followed" : which == DepthAliasCase::SameDrawSameFill ? ", refused once a whole fill of its clear value, a draw and a whole fill of its clear value followed" : which == DepthAliasCase::UnknownThenPartialFill ? ", imported while a fill of half the colour target left it unknown, refused once it took a second such fill" : "";
    std::printf("Native depth over a depth plane aliased by an R32F colour target holding %g samples=%u clear=%u htile=%u word=0x%08x case=%u: imported with every HTILE word proving the clear, read DB_DEPTH_CLEAR in every sample%s\n", aliasValue, fragments, one, static_cast<std::uint32_t>(htile.layout), proving, static_cast<std::uint32_t>(which), after);
}

void CheckExpandGate(Context context, std::uint32_t fragments, bool stencilPlane) {
    const VkExtent2D extent{5u, 3u};
    const auto bytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, fragments));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, fragments));
    TargetMemory memory(bytes), stencil(stencilBytes), metadata(65536u);
    const auto metadataBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::memset(metadata.Data(), 0, metadataBytes);
    std::memset(stencil.Data(), 0, stencilBytes);
    DepthTarget target{memory.Address(), stencilPlane ? stencil.Address() : 0u, extent, stencilPlane ? VK_FORMAT_D32_SFLOAT_S8_UINT : VK_FORMAT_D32_SFLOAT, 0.0f, 0u, metadata.Address(), false, fragments};
    target.depthSwizzle = 24u;
    target.iterate256 = target.htilePipeAligned = true;
    target.htileDepthOnly = true;
    Recorder recorder(context);
    recorder.Activate();
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); }
    } cleanup{recorder, context};
    const auto view = DepthSurfaceView(context, target);
    const auto words = DepthSampleWords(target);
    auto texture = CachedSampledTexture(context, words);
    Require(texture != nullptr, "native depth for the in-place expand gate was not imported");
    auto bareWords = words;
    bareWords[6] &= ~((0xffu << 24u) | (1u << 21u) | (1u << 19u));
    bareWords[7] = 0u;
    const auto refused = [&] { TargetRefuses([&] { CachedSampledTexture(context, bareWords); }, "native multisample depth sampled metadata or XOR mismatch"); };
    const std::uint32_t expand = stencilPlane ? 0x60u : 0x40u;
    Require(DepthRenderControlDrains({target.address, target.samples, 1u}), "a depth clear over the native multisample target does not drain");
    Require(DepthRenderControlDrains({target.address + 65536u, target.samples, expand}), "an expand without a registered surface does not drain");
    Require(!DepthRenderControlDrains({target.address, 1u, 1u}), "a single-sample depth clear at the native target's address drains");
    Require(!DepthRenderControlDrains({target.address, 1u, 0x60u}), "a single-sample expand drains");
    Require(!DepthRenderControlDrains({target.address + 65536u, target.samples, 1u}), "a depth clear at another address drains");
    Require(!DepthRenderControlDrains({target.address, target.samples, 0x20u}), "a stencil-only expand without a clear over the native target drains");
    Require(DepthRenderControlDrains({target.address, target.samples, 0x21u}), "a depth clear with a stencil-only expand over the native target does not drain");
    Require(DepthRenderControlDrains({target.address + 65536u, target.samples, 0x40u}), "a depth expand without a registered surface does not drain");
    refused();
    NoteRenderControl(target, 0x20u);
    refused();
    if (stencilPlane) {
        NoteRenderControl(target, 0x40u);
        refused();
    }
    NoteRenderControl(target, expand);
    auto bare = CachedSampledTexture(context, bareWords);
    Require(bare != nullptr && bare != texture && CachedSampledTexture(context, bareWords) == bare, "native depth sampled without metadata after an in-place expand was not given its own reused view");
    recorder.Sync();
    const auto count = extent.width * extent.height * fragments;
    Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    const Fetch fetch(context, *bare, output, FetchShader(extent.width, extent.height, fragments, false, true));
    const auto sample = [&](const DepthRaster* raster, float offset, std::optional<float> drawn) {
        std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
        if (raster != nullptr) {
            CommandBatch rasterBatch(context);
            raster->Run(rasterBatch.Handle(), offset);
            rasterBatch.SubmitAndWait();
            Require(CachedSampledTexture(context, bareWords) == bare, "native depth sampled without metadata changed its view after a raster write");
            recorder.Sync();
        }
        CommandBatch batch(context);
        fetch.Run(batch.Handle(), count);
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
        output.Invalidate();
        for (std::uint32_t index = 0u; index < count; ++index) {
            std::array<float, 4> result{};
            std::memcpy(result.data(), output.Bytes().data() + (index + 1u) * 16u, 16u);
            const auto expected = drawn ? *drawn + static_cast<float>(index % fragments + 1u) / 16.0f : target.clearDepth;
            Require(result == std::array<float, 4>{expected, 0.0f, 0.0f, 1.0f}, "native depth sampled without metadata after an in-place expand lost a depth sample");
        }
    };
    sample(nullptr, 0.0f, std::nullopt);
    const DepthRaster raster(context, target, view);
    sample(&raster, 0.25f, 0.25f);
    NoteDepthMetadataFill(target.htileAddress, metadataBytes, 0u);
    AgcDriver::GuestMemory::StoreOwnBytes(target.htileAddress, metadataBytes, [&] { std::memset(metadata.Data(), 0, metadataBytes); });
    refused();
    NoteRenderControl(target, expand);
    Require(CachedSampledTexture(context, bareWords) == bare, "native depth sampled without metadata was not accepted again after another in-place expand");
    NoteRenderControl(target, 0x1u);
    refused();
    NoteRenderControl(target, expand);
    Require(CachedSampledTexture(context, bareWords) == bare, "native depth sampled without metadata was not accepted again after another in-place expand");
    if (stencilPlane) {
        NoteDepthMetadataFill(stencil.Address(), stencilBytes, 0u);
        AgcDriver::GuestMemory::StoreOwnBytes(stencil.Address(), stencilBytes, [&] { std::memset(stencil.Data(), 0, stencilBytes); });
    } else {
        if (NoteHtileDepthClear(target.htileAddress, metadataBytes, metadataBytes)) ArmHtileDepthClear(target.htileAddress, metadataBytes);
        AgcDriver::GuestMemory::StoreOwnBytes(target.htileAddress, metadataBytes, [&] { std::memset(metadata.Data(), 0, metadataBytes); });
    }
    refused();
    bare.reset();
    texture.reset();
    std::printf("Native depth in-place expand gate samples=%u stencil=%u: sampled without metadata only after an expand draw, refused again after an HTILE fill, a clear draw and %s\n", fragments, stencilPlane, stencilPlane ? "a stencil plane fill" : "an HTILE mask clear");
}

void CheckStencilInHtileExpandGate(Context context, std::uint32_t fragments) {
    const VkExtent2D extent{5u, 3u};
    const auto bytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, fragments));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, fragments));
    TargetMemory memory(bytes), stencil(stencilBytes), metadata(65536u);
    const auto metadataBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::memset(metadata.Data(), 0, metadataBytes);
    DepthTarget target{memory.Address(), stencil.Address(), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 0.0f, 0x5au, metadata.Address(), true, fragments};
    target.depthSwizzle = 24u;
    target.iterate256 = target.htilePipeAligned = true;
    Recorder recorder(context);
    recorder.Activate();
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); }
    } cleanup{recorder, context};
    DepthSurfaceView(context, target);
    Require(CachedSampledTexture(context, DepthSampleWords(target)) != nullptr, "native depth with the stencil in HTILE for the stencil expand gate was not imported");
    NoteDepthSurfaceWrite(context, target);
    const auto stencilWords = StencilSampleWords(target);
    const auto refused = [&] { TargetRefuses([&] { CachedSampledTexture(context, stencilWords); }, "native multisample depth sampled metadata or XOR mismatch"); };
    refused();
    NoteRenderControl(target, 0x40u);
    refused();
    NoteRenderControl(target, 0x60u);
    const auto bare = CachedSampledTexture(context, stencilWords);
    Require(bare != nullptr && CachedSampledTexture(context, stencilWords) == bare, "a stencil kept in HTILE was not sampled without metadata after an in-place expand of depth and stencil");
    NoteDepthMetadataFill(target.htileAddress, metadataBytes, 0u);
    AgcDriver::GuestMemory::StoreOwnBytes(target.htileAddress, metadataBytes, [&] { std::memset(metadata.Data(), 0, metadataBytes); });
    refused();
    std::printf("Native stencil in HTILE expand gate samples=%u: after a host write, the stencil plane is sampled without metadata only after an expand of depth and stencil, and refused again after an HTILE fill\n", fragments);
}

void CheckEligibility(Context context) {
    constexpr VkExtent2D extent{129u, 67u};
    constexpr std::uint32_t samples = 4u;
    const auto bytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    TargetMemory memory(bytes), metadata(65536u), stencil(bytes);
    std::memset(metadata.Data(), 0, 65536u);
    DepthTarget target{memory.Address(), 0u, extent, VK_FORMAT_D32_SFLOAT, 0.0f, 0u, metadata.Address(), false, samples};
    target.depthSwizzle = 24u;
    target.iterate256 = target.htilePipeAligned = true;
    Recorder recorder(context);
    recorder.Activate();
    const auto lookup = [&](const DepthTarget& use) {
        const auto words = DepthSampleWords(use);
        return DepthSurfaceTexture(context, words, DecodeTextureResource(words), VkComponentMapping{});
    };
    const auto clear = [&] {
        recorder.Sync();
        ClearCachedTextures(context.device);
        ClearDepthSurfaces(context.device);
    };
    struct Cleanup {
        decltype(clear)& action;
        ~Cleanup() { action(); }
    } cleanup{clear};
    for (std::uint32_t field = 0u; field < 20u; ++field) {
        auto invalid = target;
        std::string_view reason;
        switch (field) {
            case 0u: invalid.depthSwizzle = 0u; reason = "non-Z_X"; break;
            case 1u: invalid.firstSlice = 1u; reason = "arrays"; break;
            case 2u: invalid.lastSlice = 1u; reason = "arrays"; break;
            case 3u: invalid.pipeBankXor = 0x10u; reason = "XOR"; break;
            case 4u: invalid.htileAddress = 0u; reason = "HTILE"; break;
            case 5u: invalid.htileAddress += 16u; reason = "HTILE"; break;
            case 6u: invalid.htilePipeAligned = false; metadata.Data()[0] = std::byte{0x10}; reason = "holds more than one word"; break;
            case 7u: invalid.htileVrsEncoding = 2u; reason = "VRS"; break;
            case 8u: invalid.clearDepth = 0.5f; reason = "clear value"; break;
            case 9u: invalid.htileAddress = invalid.address; reason = "overlap"; break;
            case 10u: metadata.Data()[HtileMetadataBytes(extent) - 1u] = std::byte{0x40}; reason = "clear value"; break;
            case 11u: invalid.format = VK_FORMAT_D32_SFLOAT_S8_UINT; invalid.stencilAddress = stencil.Address(); reason = "requires HTILE stencil metadata"; break;
            case 12u: invalid.htileDepthOnly = true; metadata.Data()[0] = std::byte{0x30}; reason = "clear value"; break;
            case 13u: invalid.clearDepth = 1.0f; { const std::uint32_t word = 0xfffffff0u; for (std::size_t offset = 0u; offset < HtileMetadataBytes(extent); offset += 4u) std::memcpy(metadata.Data() + offset, &word, 4u); } reason = "clear value"; break;
            case 14u: metadata.Data()[0] = std::byte{0xf}; reason = "clear value"; break;
            case 15u: invalid.clearDepth = 1.0f; reason = "clear value"; break;
            case 16u: invalid.clearDepth = 1.0f; invalid.htileDepthOnly = true; reason = "clear value"; break;
            case 17u: { const std::uint32_t word = 0xfffc0000u; for (std::size_t offset = 0u; offset < HtileMetadataBytes(extent); offset += 4u) std::memcpy(metadata.Data() + offset, &word, 4u); } reason = "clear value"; break;
            case 18u: invalid.htileDepthOnly = true; { const std::uint32_t word = 0xfffffff0u; for (std::size_t offset = 0u; offset < HtileMetadataBytes(extent); offset += 4u) std::memcpy(metadata.Data() + offset, &word, 4u); } reason = "clear value"; break;
            case 19u: invalid.htileVrsEncoding = 1u; invalid.htileDepthOnly = true; reason = "VRS"; break;
        }
        Require(DepthSurfaceView(context, invalid) != VK_NULL_HANDLE, "sampling ineligibility must preserve attachment rendering");
        TargetRefuses([&] { lookup(invalid); }, reason);
        if (field == 11u) {
            GuestTextureResource alias{};
            alias.baseAddress = invalid.stencilAddress;
            alias.width = extent.width;
            alias.height = extent.height;
            alias.dimension = TextureDimension::k2D;
            alias.samples = 1u;
            alias.format = 36u;
            Require(DepthSurfaceTexture(context, {}, alias, VkComponentMapping{}) == nullptr, "single-sample color at a native stencil address must not be claimed as a depth reader");
            alias.format = 5u;
            TargetRefuses([&] { DepthSurfaceTexture(context, {}, alias, VkComponentMapping{}); }, "stencil");
        }
        if (field == 10u) {
            std::memset(metadata.Data(), 0, 65536u);
            TargetRefuses([&] { lookup(invalid); }, reason);
        }
        clear();
        std::memset(metadata.Data(), 0, 65536u);
    }
    {
        auto vrs = target;
        vrs.htileVrsEncoding = 1u;
        const std::uint32_t word = 0x00000c00u;
        for (std::size_t offset = 0u; offset < HtileMetadataBytes(extent); offset += 4u) std::memcpy(metadata.Data() + offset, &word, 4u);
        DepthSurfaceView(context, vrs);
        Require(lookup(vrs) != nullptr, "native depth whose HTILE keeps the two-bit VRS rate in bits 10 and 11 was not sampled");
        clear();
        std::memset(metadata.Data(), 0, 65536u);
    }
    {
        TargetMemory unwatched(bytes);
        AgcDriver::GuestMemory::Unwatch(unwatched.Address(), bytes);
        auto invalid = target;
        invalid.address = unwatched.Address();
        Require(DepthSurfaceView(context, invalid) != VK_NULL_HANDLE, "unwatched sampling memory must preserve attachment rendering");
        TargetRefuses([&] { lookup(invalid); }, "watched accessible guest memory");
        NoteDepthMetadataFill(invalid.htileAddress, HtileMetadataBytes(extent), 0u);
        TargetRefuses([&] { lookup(invalid); }, "watched accessible guest memory");
        clear();
    }
    DepthSurfaceView(context, target);
    metadata.Data()[HtileMetadataBytes(extent) - 1u] = std::byte{0x40};
    TargetRefuses([&] { lookup(target); }, "guest writes");
    clear();
    std::memset(metadata.Data(), 0, 65536u);
    DepthSurfaceView(context, target);
    QueueTargetByteWrite(context, recorder, target.address + bytes - 1u, std::byte{0x5a});
    TargetRefuses([&] { lookup(target); }, "external GPU writes");
    clear();
    DepthSurfaceView(context, target);
    NoteDepthMetadataFill(target.htileAddress, HtileMetadataBytes(extent) - 4u, 0u);
    TargetRefuses([&] { lookup(target); }, "metadata fill transition");
    clear();
    {
        constexpr VkExtent2D wideExtent{1025u, 67u};
        const auto wideBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(wideExtent, 4u, samples));
        TargetMemory wideMemory(wideBytes), apartMetadata(65536u);
        std::memset(apartMetadata.Data(), 0, 65536u);
        auto wide = target;
        wide.address = wideMemory.Address();
        wide.extent = wideExtent;
        auto reused = target;
        reused.address = stencil.Address();
        reused.samples = 1u;
        const auto reusedBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
        Require(reusedBytes < HtileMetadataBytes(wideExtent) && HtileMetadataBytes(wideExtent) <= 65536u, "the HTILE reuse cases need a smaller HTILE inside the older one");
        DepthSurfaceView(context, wide);
        Require(lookup(wide) != nullptr, "a fresh native depth target was not sampled");
        NoteDepthMetadataFill(wide.htileAddress, reusedBytes, 0u);
        TargetRefuses([&] { lookup(wide); }, "metadata fill transition");
        auto apart = reused;
        apart.htileAddress = apartMetadata.Address();
        Require(DepthSurfaceView(context, apart) != VK_NULL_HANDLE, "a depth target with its own HTILE was not bound");
        TargetRefuses([&] { lookup(wide); }, "metadata fill transition");
        Require(DepthSurfaceView(context, reused) != VK_NULL_HANDLE, "a depth target bound over the partly filled HTILE of a native depth surface was refused");
        Require(ResidentDepthOwnersOver(wide.address, wideBytes, false) == 0u, "a native depth surface outlived a different target bound over its partly filled HTILE");
        clear();
        DepthSurfaceView(context, wide);
        Require(lookup(wide) != nullptr, "a native depth target bound again after its HTILE was reused kept the older surface's refusal");
        clear();
    }
    DepthSurfaceView(context, target);
    NoteDepthMetadataFill(target.htileAddress, HtileMetadataBytes(extent), 0u);
    TargetRefuses([&] { lookup(target); }, "no complete tracked HTILE store");
    clear();
    const auto storeHtile = [&] { AgcDriver::GuestMemory::StoreOwnBytes(target.htileAddress, HtileMetadataBytes(extent), [&] { std::memset(metadata.Data(), 0, HtileMetadataBytes(extent)); }); };
    storeHtile();
    DepthSurfaceView(context, target);
    NoteDepthMetadataFill(target.htileAddress, HtileMetadataBytes(extent), 0u);
    TargetRefuses([&] { lookup(target); }, "no complete tracked HTILE store");
    clear();
    DepthSurfaceView(context, target);
    storeHtile();
    NoteDepthMetadataFill(target.htileAddress, HtileMetadataBytes(extent), 0u);
    Require(lookup(target) != nullptr, "a native depth clear whose HTILE fill was stored before its note was refused");
    clear();
    DepthSurfaceView(context, target);
    QueueTargetWordFill(context, recorder, target.htileAddress, HtileMetadataBytes(extent), 0u);
    recorder.Submit();
    NoteDepthMetadataFill(target.htileAddress, HtileMetadataBytes(extent), 0u);
    recorder.Sync();
    Require(lookup(target) != nullptr, "a native depth clear whose HTILE fill retired unseen by its note was refused");
    clear();
    DepthSurfaceView(context, target);
    QueueTargetWordFill(context, recorder, target.htileAddress, HtileMetadataBytes(extent), 0u);
    NoteDepthMetadataFill(target.htileAddress, HtileMetadataBytes(extent), 0u);
    recorder.Sync();
    Require(lookup(target) != nullptr, "a native depth clear whose noted HTILE fill retired before the first check was refused");
    clear();
    DepthSurfaceView(context, target);
    storeHtile();
    NoteDepthMetadataFill(target.htileAddress, HtileMetadataBytes(extent), 0u);
    metadata.Data()[0] = std::byte{0x01};
    TargetRefuses([&] { lookup(target); }, "CPU writes raced");
    clear();
    std::memset(metadata.Data(), 0, 65536u);
    const auto initialView = DepthSurfaceView(context, target);
    auto changedClearRegister = target;
    changedClearRegister.clearDepth = 1.0f;
    Require(DepthSurfaceView(context, changedClearRegister) == initialView, "changing only DB_DEPTH_CLEAR must reuse the native attachment without recertifying its initial contents");
    auto texture = lookup(target);
    recorder.Sync();
    ClearDepthSurfaces(context.device);
    Require(texture != nullptr && texture->View() != VK_NULL_HANDLE, "a held depth view lost its native image owner");
    Buffer output(context, (extent.width * extent.height * samples + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
    {
        const Fetch fetch(context, *texture, output, FetchShader(extent.width, extent.height, samples, false, true));
        CommandBatch batch(context);
        fetch.Run(batch.Handle(), extent.width * extent.height * samples);
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
        output.Invalidate();
        for (std::uint32_t i = 0u; i < extent.width * extent.height * samples; ++i) {
            std::array<float, 4> value{};
            std::memcpy(value.data(), output.Bytes().data() + (i + 1u) * 16u, 16u);
            Require(value == std::array<float, 4>{0.0f, 0.0f, 0.0f, 1.0f}, "a held native depth view lost its image contents when the surface cache was cleared");
        }
    }
    texture.reset();
    std::puts("Native depth eligibility, guest writes, queued writes, metadata transitions and held views checked");
}

void CheckClearSupersedesPlaneWrites(Context context, std::uint32_t fragments, bool queued) {
    const VkExtent2D extent{5u, 3u};
    const auto bytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, fragments));
    TargetMemory memory(bytes), metadata(65536u);
    const auto metadataBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::memset(metadata.Data(), 0, metadataBytes);
    DepthTarget target{memory.Address(), 0u, extent, VK_FORMAT_D32_SFLOAT, 0.0f, 0u, metadata.Address(), false, fragments};
    target.depthSwizzle = 24u;
    target.iterate256 = target.htilePipeAligned = true;
    target.htileDepthOnly = true;
    Recorder recorder(context);
    recorder.Activate();
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); }
    } cleanup{recorder, context};
    DepthSurfaceView(context, target);
    const auto words = DepthSampleWords(target);
    Require(CachedSampledTexture(context, words) != nullptr, "native depth for the superseded plane write check was not imported");
    QueueTargetByteWrite(context, recorder, target.address, std::byte{0x3f});
    if (!queued) recorder.Sync();
    NoteDepthMetadataFill(target.htileAddress, metadataBytes, 0u);
    AgcDriver::GuestMemory::StoreOwnBytes(target.htileAddress, metadataBytes, [&] { std::memset(metadata.Data(), 0, metadataBytes); });
    Require(CachedSampledTexture(context, words) != nullptr, "native depth after a full HTILE clear was not sampled");
    QueueTargetByteWrite(context, recorder, target.address + 4u, std::byte{0x40});
    recorder.Sync();
    TargetRefuses([&] { CachedSampledTexture(context, words); }, "writes over native multisample depth are not implemented");
    std::printf("Native depth samples=%u: a %s write to the depth plane before a full HTILE clear is superseded by it, and one after it still refuses\n", fragments, queued ? "queued" : "landed");
}

void CheckClearDispatchSupersedesPlaneWrites(Context context, std::uint32_t fragments, bool queued) {
    const VkExtent2D extent{5u, 3u};
    const auto bytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, fragments));
    TargetMemory memory(bytes), metadata(65536u);
    const auto metadataBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::memset(metadata.Data(), 0, metadataBytes);
    DepthTarget target{memory.Address(), 0u, extent, VK_FORMAT_D32_SFLOAT, 0.0f, 0u, metadata.Address(), false, fragments};
    target.depthSwizzle = 24u;
    target.iterate256 = target.htilePipeAligned = true;
    target.htileDepthOnly = true;
    Recorder recorder(context);
    recorder.Activate();
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); }
    } cleanup{recorder, context};
    DepthSurfaceView(context, target);
    const auto words = DepthSampleWords(target);
    Require(CachedSampledTexture(context, words) != nullptr, "native depth for the superseded clear-dispatch plane write check was not imported");
    QueueTargetByteWrite(context, recorder, target.address, std::byte{0x3f});
    if (!queued) recorder.Sync();
    Require(NoteHtileDepthClear(target.htileAddress, metadataBytes, metadataBytes), "a full HTILE clear dispatch was not a completion candidate");
    ArmHtileDepthClear(target.htileAddress, metadataBytes);
    AgcDriver::GuestMemory::StoreOwnBytes(target.htileAddress, metadataBytes, [&] { std::memset(metadata.Data(), 0, metadataBytes); });
    Require(CachedSampledTexture(context, words) != nullptr, "native depth after a full HTILE clear dispatch was not sampled");
    QueueTargetByteWrite(context, recorder, target.address + 4u, std::byte{0x40});
    recorder.Sync();
    TargetRefuses([&] { CachedSampledTexture(context, words); }, "writes over native multisample depth are not implemented");
    std::printf("Native depth samples=%u: a %s write to the depth plane before a full HTILE clear dispatch is superseded by it, and one after it still refuses\n", fragments, queued ? "queued" : "landed");
}

void CheckClearOverReleasedDepthPlane(Context context, std::uint32_t fragments) {
    const VkExtent2D extent{129u, 3u};
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, fragments));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, fragments));
    const auto metadataBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
#ifdef _WIN32
    constexpr std::size_t ReleaseGranule = 16384u;
#else
    constexpr std::size_t ReleaseGranule = 4096u;
#endif
    for (const bool middle : {false, true}) {
        TargetMemory memory(depthBytes, true, true, false, ReleaseGranule), stencil(stencilBytes, true), metadata(65536u, true);
        std::memset(stencil.Data(), 0x5a, stencilBytes);
        const std::uint32_t htileWord = 0xfffffff0u;
        for (std::size_t offset = 0u; offset < metadataBytes; offset += 4u) std::memcpy(metadata.Data() + offset, &htileWord, 4u);
        DepthTarget target{memory.Address(), stencil.Address(), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0x5au, metadata.Address(), false, fragments};
        target.depthSwizzle = 24u;
        target.pipeBankXor = fragments == 2u ? 0u : 0x8c00u;
        target.iterate256 = fragments != 8u;
        target.htilePipeAligned = true;
        target.htileDepthOnly = true;
        Recorder recorder(context);
        recorder.Activate();
        struct Cleanup {
            Recorder& recorder;
            Context context;
            ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); ClearMultisampleTargets(context.device); }
        } cleanup{recorder, context};
        DepthSurfaceView(context, target);
        const auto words = DepthSampleWords(target);
        Require(CachedSampledTexture(context, words) != nullptr, "native depth for the released depth plane clear check was not imported");
        const auto unmapOffset = middle ? ((depthBytes / 2u) & ~(ReleaseGranule - 1u)) : 0u;
        const auto unmapBytes = middle ? ReleaseGranule : depthBytes;
        struct Restore {
            void* pointer;
            std::size_t bytes;
            ~Restore() {
#ifdef _WIN32
                GuestArena::GuestArenaCommit_nid_postfix(pointer, bytes, PAGE_READWRITE, ReleaseGranule);
#else
                mprotect(pointer, bytes, PROT_READ | PROT_WRITE);
                GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(pointer, bytes);
#endif
            }
        } restore{memory.Data() + unmapOffset, unmapBytes};
#ifndef _WIN32
        Require(GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(memory.Data() + unmapOffset, unmapBytes), "cannot release the native depth plane watch");
#endif
        {
            GuestAllocations::Mutation mutation;
            mutation.Unmap(memory.Data() + unmapOffset, unmapBytes, [&](const void* pointer, std::size_t bytes, const void*, bool) {
#ifdef _WIN32
                GuestArena::GuestArenaReset_nid_postfix(const_cast<void*>(pointer), bytes);
#else
                Require(mprotect(const_cast<void*>(pointer), bytes, PROT_NONE) == 0, "cannot release the native depth plane pages");
#endif
            });
        }
        RetireUnmappedDepth_nid_no_patch(memory.Address() + unmapOffset, unmapBytes);
#ifndef _WIN32
        Require(!AgcDriver::GuestMemory::Watched(memory.Address() + unmapOffset, unmapBytes), "released depth plane fixture is still watched");
#endif
        Require(!AgcDriver::GuestMemory::Accessible(memory.Data() + unmapOffset, unmapBytes), "released depth plane fixture is still accessible");
        Require(DepthSurfaceAt(target.address), "releasing part of the depth plane retired the whole native depth owner");
        NoteDepthSurfaceWrite(context, target);
        std::array<std::byte, 1> stored{};
        Require(ResidentDepthOwnersOver(target.stencilAddress, stencilBytes, true) != 0u, "the released depth plane fixture has no unpublished stencil");
        AgcDriver::GuestMemory::Read(target.stencilAddress, stored);
        Require(ResidentDepthOwnersOver(target.stencilAddress, stencilBytes, true) == 0u, "a guest read beside a released depth plane did not publish the stencil plane");
        Require(stored[0] == std::byte{0x5a} && DepthSurfaceAt(target.address), "a guest read beside a released depth plane returned stale stencil or retired the native depth owner");
        std::printf("Native depth samples=%u: a guest read beside a %s released depth plane publishes the stencil plane\n", fragments, middle ? "partly" : "fully");
        NoteDepthSurfaceWrite(context, target);
        NoteDepthMetadataFill(target.htileAddress, metadataBytes, htileWord);
        AgcDriver::GuestMemory::StoreOwnBytes(target.htileAddress, metadataBytes, [&] { for (std::size_t offset = 0u; offset < metadataBytes; offset += 4u) std::memcpy(metadata.Data() + offset, &htileWord, 4u); });
        const auto clearedTexture = CachedSampledTexture(context, words);
        Require(clearedTexture != nullptr, "native depth with a released depth plane and a clear was not sampled");
        for (const auto& texel : FetchTexels(context, *clearedTexture, extent, fragments)) Require(texel[0] == std::bit_cast<std::uint32_t>(1.0f), "native depth with a released depth plane did not take the new HTILE clear value");
        if (middle) {
            *reinterpret_cast<volatile std::byte*>(memory.Data() + depthBytes - 1u) = std::byte{0x3f};
            TargetRefuses([&] { CachedSampledTexture(context, words); }, "writes over native multisample depth are not implemented");
        }
        std::printf("Native depth samples=%u: a %s released depth plane keeps its host capture, clear value and remaining-page write refusal\n", fragments, middle ? "partly" : "fully");
    }
}

void CheckInitialOwner(Context context, VkFormat format, std::uint32_t samples, bool one, bool depthOnly) {
    constexpr VkExtent2D extent{5u, 3u};
    const auto bytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, format == VK_FORMAT_D16_UNORM ? 2u : 4u, samples));
    const auto metadataBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    TargetMemory memory(bytes), metadata(65536u);
    const std::uint32_t pattern = one ? (depthOnly ? 0xfffffff0u : 0xfffc00f0u) : 0u;
    for (std::size_t offset = 0u; offset < metadataBytes; offset += 4u) std::memcpy(metadata.Data() + offset, &pattern, 4u);
    DepthTarget target{memory.Address(), 0u, extent, format, one ? 1.0f : 0.0f, 0u, metadata.Address(), false, samples};
    target.depthSwizzle = 24u;
    target.iterate256 = target.htilePipeAligned = true;
    target.htileDepthOnly = depthOnly;
    Recorder recorder(context);
    recorder.Activate();
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); }
    } cleanup{recorder, context};
    auto owner = target;
    owner.samples = 1u;
    owner.htileAddress = 0u;
    owner.clearDepth = 0.75f;
    const auto previous = DepthSurfaceView(context, owner);
    Require(previous != VK_NULL_HANDLE, "initial depth owner was not created");
    Require(!NoteHtileDepthClear(target.htileAddress, metadataBytes, metadataBytes), "unbound initial HTILE clear became a completion candidate");
    const auto view = DepthSurfaceView(context, target);
    Require(view != previous && DepthSurfaceView(context, target) == view, "fresh native depth did not replace and reuse its attachment");
    const auto words = DepthSampleWords(target);
    const auto texture = CachedSampledTexture(context, words);
    const auto count = extent.width * extent.height * samples;
    Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    const Fetch fetch(context, *texture, output, FetchShader(extent.width, extent.height, samples, false, true));
    const auto check = [&](bool rendered, float offset) {
        std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
        CommandBatch batch(context);
        fetch.Run(batch.Handle(), count);
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
        output.Invalidate();
        for (std::uint32_t index = 0u; index < count; ++index) {
            std::array<float, 4> result{};
            std::memcpy(result.data(), output.Bytes().data() + (index + 1u) * 16u, 16u);
            const auto expected = rendered ? offset + static_cast<float>(index % samples + 1u) / 16.0f : target.clearDepth;
            const auto tolerance = format == VK_FORMAT_D16_UNORM && rendered ? 1.0f / 65535.0f : 0.0f;
            Require(std::isfinite(result[0]) && std::abs(result[0] - expected) <= tolerance && result[1] == 0.0f && result[2] == 0.0f && result[3] == 1.0f, "fresh native depth lost its initial clear or a later raster sample");
        }
        Require(std::all_of(output.Bytes().begin(), output.Bytes().begin() + 16u, [](auto byte) { return byte == std::byte{0xa5}; }) && std::all_of(output.Bytes().end() - 16u, output.Bytes().end(), [](auto byte) { return byte == std::byte{0xa5}; }), "fresh native depth fetch changed output guards");
    };
    check(false, 0.0f);
    const DepthRaster raster(context, target, view);
    for (const auto offset : {0.0f, 0.25f}) {
        {
            CommandBatch batch(context);
            raster.Run(batch.Handle(), offset);
            batch.SubmitAndWait();
        }
        NoteDepthSurfaceWrite(context, target);
        Require(DepthSurfaceView(context, target) == view && CachedSampledTexture(context, words) == texture, "fresh native depth lost its attachment or sampled view after drawing");
        recorder.Sync();
        check(true, offset);
    }
}

void CheckStencilPlaneMemoryRead(Context context, std::uint32_t fragments) {
    const VkExtent2D extent{5u, 3u};
    const auto bytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, fragments));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, fragments));
    TargetMemory memory(bytes), stencil(stencilBytes), metadata(65536u);
    const auto metadataBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::memset(metadata.Data(), 0, metadataBytes);
    std::memset(stencil.Data(), 0x33, stencilBytes);
    DepthTarget target{memory.Address(), stencil.Address(), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 0.0f, 0x5au, metadata.Address(), true, fragments};
    target.depthSwizzle = 24u;
    target.iterate256 = target.htilePipeAligned = true;
    Recorder recorder(context);
    recorder.Activate();
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearMultisampleTargets(context.device); ClearDepthSurfaces(context.device); }
    } cleanup{recorder, context};
    DepthSurfaceView(context, target);
    const auto depthWords = DepthSampleWords(target);
    const auto stencilWords = StencilSampleWords(target);
    auto depth = CachedSampledTexture(context, depthWords);
    auto plane = CachedSampledTexture(context, stencilWords);
    Require(depth != nullptr && plane != nullptr && plane != depth, "a stencil read without metadata of an unwritten native target with the stencil in HTILE was not served");
    Require(!DepthSurfaceHolds(context, DecodeTextureResource(stencilWords), plane.get()), "a stencil read without metadata before any expand was served from the host stencil");
    recorder.Sync();
    const auto count = extent.width * extent.height * fragments;
    Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    const std::array images{VkDescriptorImageInfo{VK_NULL_HANDLE, depth->View(), depth->Layout()}, VkDescriptorImageInfo{VK_NULL_HANDLE, plane->View(), plane->Layout()}};
    const Fetch fetch(context, images, output, DepthStencilFetchShader(extent.width, extent.height, fragments));
    std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
    {
        CommandBatch batch(context);
        fetch.Run(batch.Handle(), count);
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
    }
    output.Invalidate();
    for (std::uint32_t index = 0u; index < count; ++index) {
        std::array<std::uint32_t, 4> result{};
        std::memcpy(result.data(), output.Bytes().data() + (index + 1u) * 16u, 16u);
        Require(result[1] == 0x33u, "a stencil read without metadata did not return the plane bytes in memory: " + std::to_string(result[1]));
    }
    plane.reset();
    depth.reset();
    recorder.Sync();
    ClearCachedTextures(context.device);
    ClearMultisampleTargets(context.device);
    ClearDepthSurfaces(context.device);
    DepthSurfaceView(context, target);
    Require(CachedSampledTexture(context, depthWords) != nullptr, "the second native target for the stencil plane memory read check was not imported");
    NoteDepthSurfaceWrite(context, target);
    TargetRefuses([&] { CachedSampledTexture(context, stencilWords); }, "native multisample depth sampled metadata or XOR mismatch");
    std::printf("Native stencil in HTILE samples=%u: a read without metadata of an unwritten target returns the plane bytes in memory, and one after a host write still refuses\n", fragments);
}

void CheckRetirement(Context context, VkFormat format, std::uint32_t samples, std::uint32_t mode) {
    constexpr VkExtent2D extent{5u, 3u};
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, format == VK_FORMAT_D16_UNORM ? 2u : 4u, samples));
    const auto metadataBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    const auto allocationBytes = depthBytes + 65536u;
    TargetMemory memory(allocationBytes), colorMemory(65536u);
    const auto release = [](const void*, std::size_t, const void*, bool) {};
    const auto add = [&](TargetMemory& allocation, std::size_t bytes) {
        GuestAllocations::Mutation mutation;
        mutation.Add(allocation.Data(), bytes, true, true, true);
    };
    const auto remove = [&](TargetMemory& allocation, std::size_t bytes) {
        GuestAllocations::Mutation mutation;
        if (mutation.Overlaps(allocation.Data(), bytes)) mutation.Unmap(allocation.Data(), bytes, release);
    };
    Recorder recorder(context);
    recorder.Activate();
    const auto cleanup = [&] {
        recorder.Sync();
        ClearCachedTextures(context.device);
        ClearDepthSurfaces(context.device);
        ClearMultisampleTargets(context.device);
        remove(memory, allocationBytes);
        remove(colorMemory, 65536u);
    };
    struct Cleanup {
        decltype(cleanup)& action;
        ~Cleanup() { action(); }
    } cleanupScope{cleanup};
    add(memory, allocationBytes);
    add(colorMemory, 65536u);
    std::memset(memory.Data() + depthBytes, 0, metadataBytes);
    DepthTarget target{memory.Address(), 0u, extent, format, 0.0f, 0u, memory.Address() + depthBytes, false, samples};
    target.depthSwizzle = 24u;
    target.iterate256 = target.htilePipeAligned = target.htileDepthOnly = true;
    const auto words = DepthSampleWords(target);
    const auto resource = DecodeTextureResource(words);
    const auto firstView = DepthSurfaceView(context, target);
    NoteDepthSurfaceWrite(context, target);
    auto firstTexture = DepthSurfaceTexture(context, words, resource, VkComponentMapping{});
    Require(firstTexture != nullptr, "retirement fixture has no native sampled view");
    ColorTarget color{colorMemory.Address(), extent, VK_FORMAT_R8G8B8A8_UNORM, extent.width * extent.height * 4u, 0u};
    color.tileMode = ColorTileMode::RenderTarget;
    color.samples = 4u;
    color.surfaceAddress = color.address;
    Require(MultisampleTargetView(context, color) != VK_NULL_HANDLE, "retirement fixture has no color attachment");
    recorder.Sync();
    const auto guarded = [&] {
        PublicationRefuses(format, [&] { RequireNoResidentDepthRead_nid_no_patch(target.address, 1u); });
    };
    {
        GuestAllocations::Mutation mutation;
        mutation.Protect(memory.Data(), allocationBytes, true, true, true, [] {});
    }
    guarded();
    {
        GuestAllocations::Mutation mutation;
        TargetRefuses([&] { mutation.Unmap(memory.Data(), allocationBytes, [](const void*, std::size_t, const void*, bool) { throw std::runtime_error("retirement fixture failed host release"); }); }, "failed host release");
        Require(mutation.Covers(memory.Data(), allocationBytes), "failed host release changed registry coverage");
    }
    guarded();
    if ((mode & 1u) == 0u) ClearMultisampleTargets(context.device);
    const auto unmap = [&](std::size_t offset, std::size_t bytes) {
        GuestAllocations::Mutation mutation;
        mutation.Unmap(memory.Data() + offset, bytes, release);
    };
    if (mode == 0u) {
        GuestAllocations::Mutation mutation;
        mutation.Remove(memory.Data());
    } else if (mode == 1u) unmap(0u, allocationBytes);
    else if (mode == 2u) {
        unmap(0u, depthBytes / 2u);
        guarded();
        unmap(depthBytes / 2u, depthBytes / 2u);
        guarded();
        unmap(depthBytes, metadataBytes / 2u);
        guarded();
        unmap(depthBytes + metadataBytes / 2u, metadataBytes / 2u);
    } else if (mode == 3u) {
        unmap(depthBytes / 2u, depthBytes / 2u + metadataBytes / 2u);
        guarded();
        unmap(0u, depthBytes / 2u);
        guarded();
        unmap(depthBytes + metadataBytes / 2u, metadataBytes / 2u);
    } else if (mode == 4u) {
        RetireResidentImagesOver_nid_no_patch(memory.Address(), 4096u);
    } else if (mode == 5u) {
        RetireResidentImagesOver_nid_no_patch(memory.Address() + depthBytes, metadataBytes);
    } else {
        RetireResidentImagesOver_nid_no_patch(memory.Address() + depthBytes / 2u, depthBytes / 2u + metadataBytes / 2u);
    }
    RequireNoResidentDepthRead_nid_no_patch(target.address, 1u);
    RequireNoResidentDepthRead_nid_no_patch(target.htileAddress, metadataBytes);
    Require(!DepthSurfaceHolds(context, resource, firstTexture.get()) && !DepthSurfaceAt(target.address), "a fully released depth owner remains discoverable");
    if ((mode & 1u) != 0u) {
        ClearDepthSurfaces(context.device);
        TargetRefuses([&] { RequireNoMultisampleTarget(color.address, 1u, "a CPU read"); }, "multisampled");
        remove(colorMemory, 65536u);
        RequireNoMultisampleTarget(color.address, 1u, "a CPU read");
    }
    remove(memory, allocationBytes);
    add(memory, allocationBytes);
    target.clearDepth = 1.0f;
    const std::uint32_t one = 0xfffffff0u;
    for (std::size_t offset = 0u; offset < metadataBytes; offset += 4u) std::memcpy(memory.Data() + depthBytes + offset, &one, 4u);
    const auto remappedView = DepthSurfaceView(context, target);
    Require(remappedView != VK_NULL_HANDLE && ((mode & 1u) != 0u || remappedView != firstView), "a remapped allocation reused its old native depth attachment");
    auto fresh = DepthSurfaceTexture(context, words, resource, VkComponentMapping{});
    Require(fresh != nullptr && fresh->View() != firstTexture->View(), "a remapped allocation reused its old sampled view");
    recorder.Sync();
    const auto count = extent.width * extent.height * samples;
    Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    for (const auto& [texture, expected] : {std::pair{firstTexture, 0.0f}, std::pair{fresh, 1.0f}}) {
        std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
        const Fetch fetch(context, *texture, output, FetchShader(extent.width, extent.height, samples, false, true));
        CommandBatch batch(context);
        fetch.Run(batch.Handle(), count);
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
        output.Invalidate();
        for (std::uint32_t i = 0u; i < count; ++i) {
            std::array<float, 4> value{};
            std::memcpy(value.data(), output.Bytes().data() + (i + 1u) * 16u, 16u);
            if (value != std::array<float, 4>{expected, 0.0f, 0.0f, 1.0f}) std::printf("Retirement sample format=%d samples=%u mode=%u index=%u expected=%g actual=(%g,%g,%g,%g)\n", format, samples, mode, i, expected, value[0], value[1], value[2], value[3]);
            Require(value == std::array<float, 4>{expected, 0.0f, 0.0f, 1.0f}, "retired or remapped depth image lost its exact contents");
        }
        Require(std::all_of(output.Bytes().begin(), output.Bytes().begin() + 16u, [](std::byte value) { return value == std::byte{0xa5}; }) && std::all_of(output.Bytes().end() - 16u, output.Bytes().end(), [](std::byte value) { return value == std::byte{0xa5}; }), "retirement fetch wrote beyond its output");
    }
    if ((mode & 1u) != 0u) return;
    firstTexture.reset();
    recorder.Sync();
    ClearCachedTextures(context.device);
    const auto released = DepthSurfacesReleased();
    Require(DepthSurfaceView(context, DepthTarget{colorMemory.Address(), 0u, extent, VK_FORMAT_D32_SFLOAT, 0.0f, 0u}) != VK_NULL_HANDLE, "retirement fixture has no later depth attachment");
    Require(DepthSurfacesReleased() == released + 1u, "a written native depth owner whose memory was released stayed cached after its views were released");
}

constexpr std::size_t DriverMetadataSpan = 131072u;

void SubmitDriverDmaFill(std::uint64_t address, std::uint32_t bytes, std::uint32_t pattern) {
    std::array<std::uint32_t, 7> words{0xc0055000u, 0x40000000u, pattern, 0u, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), bytes};
    Packet dcb{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&dcb) == 0, "the driver refused a DMA_DATA fill over a native depth target's HTILE");
    AgcDriver::DriverDetail::DriverTestAccess::WaitQueue();
    const auto start = std::chrono::steady_clock::now();
    while (AgcDriver::DriverDetail::DrawPipeline::Queue0().Outstanding() != 0u) {
        Require(std::chrono::steady_clock::now() - start < std::chrono::seconds(20), "the draw pipeline kept an item after a DMA_DATA fill over a native depth target's HTILE");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

enum class DriverFill { Whole, Partial, Queued };

class DriverDepthTarget {
public:
    DriverDepthTarget(const Context& context, Recorder& recorder, std::uint32_t fragments, bool one, VkExtent2D size)
        : context(context), recorder(recorder), extent(size), fragments(fragments),
          memory(static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, fragments))),
          stencil(static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, fragments))),
          metadata(DriverMetadataSpan),
          htileBytes(static_cast<std::size_t>(HtileMetadataBytes(extent))),
          clearWord(one ? 0xfffffff0u : 0u),
          clearStencil(one ? 0x5au : 0u),
          target{memory.Address(), stencil.Address(), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, one ? 1.0f : 0.0f, clearStencil, metadata.Address(), false, fragments} {
        for (std::size_t offset = 0u; offset < htileBytes; offset += 4u) std::memcpy(metadata.Data() + offset, &clearWord, 4u);
        std::memset(stencil.Data(), clearStencil, MultisampledDepthBytes_nid_no_patch(extent, 1u, fragments));
        target.depthSwizzle = 24u;
        target.pipeBankXor = one ? 0x8c00u : 0u;
        target.iterate256 = target.htilePipeAligned = true;
        target.htileDepthOnly = true;
        words = DepthSampleWords(target);
        {
            GuestAllocations::Mutation mutation;
            mutation.Add(metadata.Data(), DriverMetadataSpan, true, true, true);
        }
        const std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        view = DepthSurfaceView(context, target);
        texture = CachedSampledTexture(context, words);
        Require(texture != nullptr, "the native depth target on the driver's device was not imported for sampling");
        recorder.Sync();
        output = std::make_unique<Buffer>(context, (Count() + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        fetch = std::make_unique<Fetch>(context, *texture, *output, FetchShader(extent.width, extent.height, fragments, false, true));
    }
    ~DriverDepthTarget() {
        {
            const std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            fetch.reset();
            texture.reset();
            recorder.Sync();
            ClearCachedTextures(context.device);
            ClearDepthSurfaces(context.device);
        }
        GuestAllocations::Mutation mutation;
        mutation.Remove(metadata.Data());
    }
    DriverDepthTarget(const DriverDepthTarget&) = delete;
    DriverDepthTarget& operator=(const DriverDepthTarget&) = delete;

    void Fill(std::size_t bytes) const { SubmitDriverDmaFill(target.htileAddress, static_cast<std::uint32_t>(bytes), clearWord); }
    std::shared_ptr<Texture> Sampled() const {
        const std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        return CachedSampledTexture(context, words);
    }
    void Sample(std::optional<float> drawn, std::optional<float> offset, std::string_view what) const {
        const std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        std::memset(output->Bytes().data(), 0xa5, output->Bytes().size());
        if (offset) {
            const DepthRaster raster(context, target, view, StencilUse{VK_COMPARE_OP_EQUAL, VK_STENCIL_OP_KEEP, clearStencil});
            CommandBatch batch(context);
            raster.Run(batch.Handle(), *offset);
            batch.SubmitAndWait();
        }
        Require(CachedSampledTexture(context, words) == texture, std::string(what) + ": the sampled view of the native depth target on the driver's device changed");
        recorder.Sync();
        CommandBatch batch(context);
        fetch->Run(batch.Handle(), Count());
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
        output->Invalidate();
        for (std::uint32_t index = 0u; index < Count(); ++index) {
            std::array<float, 4> result{};
            std::memcpy(result.data(), output->Bytes().data() + (index + 1u) * 16u, 16u);
            const auto expected = drawn ? *drawn + static_cast<float>(index % fragments + 1u) / 16.0f : target.clearDepth;
            Require(result == std::array<float, 4>{expected, 0.0f, 0.0f, 1.0f}, std::string(what) + ": a sampled depth on the driver's device is not " + std::to_string(expected));
        }
    }
    std::size_t HtileBytes() const { return htileBytes; }

private:
    std::uint32_t Count() const { return extent.width * extent.height * fragments; }

    Context context;
    Recorder& recorder;
    VkExtent2D extent;
    std::uint32_t fragments;
    TargetMemory memory;
    TargetMemory stencil;
    TargetMemory metadata;
    std::size_t htileBytes;
    std::uint32_t clearWord;
    std::uint8_t clearStencil;
    DepthTarget target;
    std::array<std::uint32_t, 8> words{};
    VkImageView view = VK_NULL_HANDLE;
    std::shared_ptr<Texture> texture;
    std::unique_ptr<Buffer> output;
    std::unique_ptr<Fetch> fetch;
};

void CheckDriverPathTarget(const Context& context, Recorder& recorder, std::uint32_t fragments, bool one, DriverFill fill, VkExtent2D size = {5u, 3u}) {
    const DriverDepthTarget target(context, recorder, fragments, one, size);
    target.Sample(std::nullopt, std::nullopt, "native depth imported on the driver's device");
    target.Sample(0.25f, 0.25f, "native depth drawn on the driver's device");
    const auto fillsBefore = AgcDriver::DriverDetail::dmaFills.load();
    if (fill == DriverFill::Partial) {
        target.Fill(target.HtileBytes() / 2u);
        TargetRefuses([&] { target.Sampled(); }, "native multisample depth metadata fill transition is not implemented");
        std::printf("Native depth on the driver's device samples=%u clear=%u: a DMA_DATA fill over half its HTILE refused\n", fragments, one);
        return;
    }
    if (fill == DriverFill::Queued) {
        target.Fill(DriverMetadataSpan);
        Require(AgcDriver::DriverDetail::dmaFills.load() == fillsBefore + 1u, "a DMA_DATA fill of 128 KiB from the HTILE was not queued as a buffer fill");
        target.Sample(std::nullopt, std::nullopt, "a queued DMA_DATA fill of 128 KiB from the HTILE through the driver");
        std::printf("Native depth on the driver's device samples=%u clear=%u: cleared by a queued DMA_DATA fill of 128 KiB from its HTILE through the driver and sampled\n", fragments, one);
        return;
    }
    target.Fill(target.HtileBytes());
    Require(AgcDriver::DriverDetail::dmaFills.load() == fillsBefore, "a whole-HTILE DMA_DATA fill of 64 KiB or less was stored as a queued buffer fill");
    target.Sample(std::nullopt, std::nullopt, "a whole-HTILE DMA_DATA fill through the driver");
    target.Sample(0.125f, 0.125f, "native depth drawn after a DMA_DATA clear through the driver");
    std::printf("Native depth on the driver's device samples=%u clear=%u %ux%u: drawn, cleared by a DMA_DATA fill of its HTILE through the driver and sampled\n", fragments, one, size.width, size.height);
}

int CheckDriverPath(bool queued) {
#ifdef _WIN32
    _putenv_s("APS5_PIPELINED_DRAWS", "1");
    _putenv_s("APS5_PIPELINE_DMA", "1");
#else
    setenv("APS5_PIPELINED_DRAWS", "1", 1);
    setenv("APS5_PIPELINE_DMA", "1", 1);
#endif
    std::shared_ptr<AgcDriver::VulkanDevice> device = OpenVulkanTestDevice();
    if (device == nullptr) return VulkanTestSkipped;
    AgcDriver::DriverDetail::DriverTestAccess::UseDevice(device);
    const int result = [&] {
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
        struct ReleaseRasters {
            VkDevice device;
            ~ReleaseRasters() { ClearDepthRasterPipelines(device); }
        } releaseRasters{context.device};
        auto* recorder = Recorder::Active();
        Require(recorder != nullptr && recorder->Device() == context.device, "the driver's device did not activate its recorder");
#ifdef _WIN32
        if (queued && PrepareImportWatch(context) == ImportWatch::Unwatch) {
            std::printf("skipped, host imports are compared here, not write-watched, and a queued fill's HTILE proof needs a write-watched import\n");
            return VulkanTestSkipped;
        }
#else
        SetImportWatch(context, ImportWatch::Watch);
#endif
        const auto supported = [&](std::uint32_t samples) { return DepthSupported(context, VK_FORMAT_D32_SFLOAT_S8_UINT, samples) && (context.limits.framebufferStencilSampleCounts & samples) != 0u; };
        Require(supported(4u), "the native depth driver-path regression requires sampled D32S8 with four samples");
        std::uint32_t checked = 0u, unavailable = 0u;
        for (const auto samples : {2u, 4u, 8u}) {
            if (!supported(samples)) { unavailable += queued ? 2u : 3u; continue; }
            for (const bool one : {false, true}) { CheckDriverPathTarget(context, *recorder, samples, one, queued ? DriverFill::Queued : DriverFill::Whole); ++checked; }
            if (!queued) { CheckDriverPathTarget(context, *recorder, samples, false, DriverFill::Whole, {64u, 32u}); ++checked; }
        }
        if (!queued) CheckDriverPathTarget(context, *recorder, 4u, false, DriverFill::Partial);
        AgcDriverWaitIdle_nid_postfix();
        std::printf("Native depth on the driver's device cases checked=%u unavailable=%u\n", checked, unavailable);
        return 0;
    }();
    device.reset();
    AgcDriver::DriverDetail::DriverTestAccess::Stop();
    return result;
}

}

void CheckUniformPlanesWithoutHtile(Context context, std::uint32_t samples) {
    constexpr VkExtent2D extent{129u, 67u};
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, samples));
    TargetMemory memory(depthBytes), stencil(stencilBytes);
    const auto fill = [&](float depth, std::uint8_t value) {
        const auto word = std::bit_cast<std::uint32_t>(depth);
        for (std::size_t offset = 0u; offset < depthBytes; offset += 4u) std::memcpy(memory.Data() + offset, &word, 4u);
        std::memset(stencil.Data(), value, stencilBytes);
    };
    DepthTarget target{memory.Address(), stencil.Address(), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0u, 0u, false, samples};
    target.depthSwizzle = 24u;
    Recorder recorder(context);
    recorder.Activate();
    auto words = DepthSampleWords(target);
    words[6] &= ~((1u << 19u) | (1u << 21u));
    auto stencilTarget = target;
    stencilTarget.address = target.stencilAddress;
    auto stencilWords = DepthSampleWords(stencilTarget);
    stencilWords[1] = (stencilWords[1] & ~(0x1ffu << 20u)) | (5u << 20u);
    stencilWords[6] &= ~((1u << 19u) | (1u << 21u));
    const auto lookup = [&] { return DepthSurfaceTexture(context, words, DecodeTextureResource(words), VkComponentMapping{}); };
    const auto clear = [&] {
        recorder.Sync();
        ClearCachedTextures(context.device);
        ClearDepthSurfaces(context.device);
    };
    struct Cleanup {
        decltype(clear)& action;
        ~Cleanup() { action(); }
    } cleanup{clear};
    for (std::uint32_t field = 0u; field < 5u; ++field) {
        fill(0.25f, 0x5au);
        auto invalid = target;
        std::string_view reason;
        switch (field) {
            case 0u: memory.Data()[MultisampleTextureLayout(TextureTileMode::kZ64KBX, 4u, samples, extent.width, extent.height, 1u, 0u).Offset(extent.width - 1u, extent.height - 1u, 0u, samples - 1u) + 3u] = std::byte{0x3f}; reason = "importing an uneven native multisample depth plane requires"; break;
            case 1u: fill(2.0f, 0x5au); reason = "holds a sample other than +0 or a normal depth in (0, 1]"; break;
            case 2u: stencil.Data()[MultisampleTextureLayout(TextureTileMode::kZ64KBX, 1u, samples, extent.width, extent.height, 1u, 0u).Offset(extent.width - 1u, extent.height - 1u, 0u, samples - 1u)] = std::byte{0x5b}; reason = "importing an uneven native multisample stencil plane requires"; break;
            case 3u: invalid.htileStencil = true; reason = "stencil import"; break;
            case 4u: invalid.stencilAddress = memory.Address() + 65536u; reason = "overlap"; break;
        }
        Require(DepthSurfaceView(context, invalid) != VK_NULL_HANDLE, "a refused uniform-plane import must preserve attachment rendering");
        TargetRefuses([&] { DepthSurfaceTexture(context, words, DecodeTextureResource(words), VkComponentMapping{}); }, reason);
        clear();
    }
    for (const auto& [depth, value] : std::array{std::pair{0.0f, std::uint8_t{0xc3u}}, std::pair{0.25f, std::uint8_t{0x5au}}}) {
        fill(depth, value);
        Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE, "a uniform-plane D32S8 target without HTILE has no attachment view");
        auto texture = lookup();
        Require(texture != nullptr && texture->View() != VK_NULL_HANDLE, "a uniform-plane D32S8 target without HTILE was not sampled natively");
        Buffer output(context, (extent.width * extent.height * samples + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
        {
            const Fetch fetch(context, *texture, output, FetchShader(extent.width, extent.height, samples, false, true));
            CommandBatch batch(context);
            fetch.Run(batch.Handle(), extent.width * extent.height * samples);
            RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
            batch.SubmitAndWait();
            output.Invalidate();
            for (std::uint32_t i = 0u; i < extent.width * extent.height * samples; ++i) {
                std::array<float, 4> sampled{};
                std::memcpy(sampled.data(), output.Bytes().data() + (i + 1u) * 16u, 16u);
                Require(sampled == std::array<float, 4>{depth, 0.0f, 0.0f, 1.0f}, "a uniform depth plane without HTILE was not imported into every sample");
            }
        }
        auto stencilTexture = DepthSurfaceTexture(context, stencilWords, DecodeTextureResource(stencilWords), VkComponentMapping{});
        Require(stencilTexture != nullptr && stencilTexture->View() != VK_NULL_HANDLE, "the stencil plane of a uniform-plane D32S8 target without HTILE was not sampled natively");
        {
            std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
            const Fetch fetch(context, *stencilTexture, output, FetchShader(extent.width, extent.height, samples, false, false));
            CommandBatch batch(context);
            fetch.Run(batch.Handle(), extent.width * extent.height * samples);
            RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
            batch.SubmitAndWait();
            output.Invalidate();
            for (std::uint32_t i = 0u; i < extent.width * extent.height * samples; ++i) {
                std::array<std::uint32_t, 4> sampled{};
                std::memcpy(sampled.data(), output.Bytes().data() + (i + 1u) * 16u, 16u);
                Require(sampled[0] == value, "a uniform stencil plane without HTILE was not imported into every sample: sample " + std::to_string(i) + " holds " + std::to_string(sampled[0]) + ", the plane " + std::to_string(value));
            }
        }
        stencilTexture.reset();
        texture.reset();
        stencil.Data()[0] = std::byte{static_cast<std::uint8_t>(value + 1u)};
        TargetRefuses([&] { lookup(); }, "guest writes");
        clear();
    }
    std::printf("Native D32S8 without HTILE, samples=%u: uniform planes imported and sampled, other planes refused\n", samples);
}

void CheckDemandZeroPlanes(Context context, std::uint32_t samples, bool withStencil, bool race) {
    constexpr VkExtent2D extent{129u, 67u};
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, samples));
    TargetMemory depth(depthBytes, false, false);
    std::unique_ptr<TargetMemory> stencil;
    if (withStencil) stencil = std::make_unique<TargetMemory>(stencilBytes, false, false);
    DepthTarget target{depth.Address(), 0u, extent, withStencil ? VK_FORMAT_D32_SFLOAT_S8_UINT : VK_FORMAT_D32_SFLOAT, 0.0f, 0u, 0u, false, samples};
    target.depthSwizzle = 24u;
    target.stencilAddress = stencil ? stencil->Address() : 0u;
    Recorder recorder(context);
    recorder.Activate();
    auto words = DepthSampleWords(target);
    words[6] &= ~((1u << 19u) | (1u << 21u));
    const auto lookup = [&] { return DepthSurfaceTexture(context, words, DecodeTextureResource(words), VkComponentMapping{}); };
    const auto clear = [&] {
        recorder.Sync();
        ClearCachedTextures(context.device);
        ClearDepthSurfaces(context.device);
    };
    struct Cleanup {
        decltype(clear)& action;
        ~Cleanup() {
            AgcDriver::GuestMemory::SetReadGuard(nullptr);
            action();
        }
    } cleanup{clear};
    static std::uintptr_t racedAddress = 0u;
    static std::uint32_t racedReads = 0u;
    racedAddress = withStencil ? stencil->Address() : depth.Address();
    racedReads = 0u;
    if (race) AgcDriver::GuestMemory::SetReadGuard([](std::uint64_t address, std::size_t bytes) {
        if (racedAddress < address || racedAddress - address >= bytes) return;
        *reinterpret_cast<volatile std::byte*>(racedAddress) = std::byte{0};
        ++racedReads;
    });
    Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE, "a demand-zero depth target has no attachment view");
    if (race) {
        TargetRefuses([&] { lookup(); }, "guest writes raced native multisample depth import");
        Require(racedReads != 0u, "the depth import did not exercise its racing zero store");
        std::printf("Zero store during depth import refused: samples=%u stencil=%d\n", samples, withStencil);
        return;
    }
    auto texture = lookup();
    Require(texture != nullptr && texture->View() != VK_NULL_HANDLE, "a demand-zero depth plane was not imported");
    const auto count = extent.width * extent.height * samples;
    Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    const Fetch fetch(context, *texture, output, FetchShader(extent.width, extent.height, samples, false, true));
    CommandBatch batch(context);
    fetch.Run(batch.Handle(), count);
    RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
    batch.SubmitAndWait();
    output.Invalidate();
    for (std::uint32_t index = 0u; index < count; ++index) {
        std::array<float, 4> sampled{};
        std::memcpy(sampled.data(), output.Bytes().data() + (index + 1u) * 16u, 16u);
        Require(sampled == std::array<float, 4>{0.0f, 0.0f, 0.0f, 1.0f}, "a demand-zero plane did not initialise every depth sample to zero");
    }
    auto* written = stencil ? stencil->Data() : depth.Data();
    *reinterpret_cast<volatile std::byte*>(written) = std::byte{0};
    TargetRefuses([&] { lookup(); }, "guest writes");
    std::printf("Demand-zero depth imported and sampled, later zero store refused: samples=%u stencil=%d\n", samples, withStencil);
}

void CheckUnevenPlaneWithoutHtile(Context context, std::uint32_t samples) {
    constexpr VkExtent2D extent{129u, 67u};
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    TargetMemory memory(depthBytes);
    const MultisampleTextureLayout layout(TextureTileMode::kZ64KBX, 4u, samples, extent.width, extent.height, 1u, 0u);
    Require(layout.Bytes() == depthBytes, "the uneven D32 plane layout differs from its target range");
    const auto count = static_cast<std::size_t>(extent.width) * extent.height * samples;
    std::vector<float> linear(count);
    for (std::size_t index = 0u; index < count; ++index) linear[index] = static_cast<float>(index + 1u) / static_cast<float>(count + 1u);
    DepthTarget target{memory.Address(), 0u, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0u, 0u, false, samples};
    target.depthSwizzle = 24u;
    Recorder recorder(context);
    recorder.Activate();
    auto words = DepthSampleWords(target);
    words[6] &= ~((1u << 19u) | (1u << 21u));
    const auto lookup = [&] { return DepthSurfaceTexture(context, words, DecodeTextureResource(words), VkComponentMapping{}); };
    const auto clear = [&] {
        recorder.Sync();
        ClearCachedTextures(context.device);
        ClearDepthSurfaces(context.device);
    };
    struct Cleanup {
        decltype(clear)& action;
        ~Cleanup() { action(); }
    } cleanup{clear};
    const auto store = [&](const std::vector<float>& plane) {
        layout.Tile(std::as_bytes(std::span(plane)), std::span(memory.Data(), depthBytes));
        Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE, "a D32 target without stencil or HTILE has no attachment view");
    };
    const auto fetched = [&](const std::string& what) {
        auto texture = lookup();
        Require(texture != nullptr && texture->View() != VK_NULL_HANDLE, what + " was not sampled natively");
        Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
        const Fetch fetch(context, *texture, output, FetchShader(extent.width, extent.height, samples, false, true));
        CommandBatch batch(context);
        fetch.Run(batch.Handle(), static_cast<std::uint32_t>(count));
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
        output.Invalidate();
        std::vector<std::array<std::uint32_t, 4>> read(count);
        for (std::size_t index = 0u; index < count; ++index) std::memcpy(read[index].data(), output.Bytes().data() + (index + 1u) * 16u, 16u);
        return read;
    };
    const auto one = std::bit_cast<std::uint32_t>(1.0f);
    const auto requireSample = [&](const std::array<std::uint32_t, 4>& read, float expected, std::size_t index, const std::string& what) {
        const auto word = std::bit_cast<std::uint32_t>(expected);
        char text[96];
        std::snprintf(text, sizeof(text), ": sample %zu holds 0x%08x, the plane 0x%08x", index, read[0], word);
        Require(read == std::array<std::uint32_t, 4>{word, 0u, 0u, one}, what + " was not imported sample by sample" + text);
    };
    const auto requireSamples = [&](const std::vector<float>& plane, const std::string& what) {
        const auto read = fetched(what);
        for (std::size_t index = 0u; index < count; ++index) requireSample(read[index], plane[index], index, what);
    };
    const std::vector<float> uniform(count, 0.25f);
    store(uniform);
    requireSamples(uniform, "a uniform D32 plane without stencil or HTILE");
    clear();
    constexpr std::size_t definedOutside = 2u;
    constexpr std::array<std::uint32_t, 11> outsideWords{0x40000000u, 0xbf000000u, 0x80000000u, 0x00000001u, 0x007fffffu, 0x7f800000u, 0xff800000u, 0x7fc00000u, 0x7f800001u, 0x7fff7fffu, 0xffffffffu};
    auto outside = linear;
    const auto firstOutside = count / 2u;
    for (std::size_t index = 0u; index < outsideWords.size(); ++index) outside[firstOutside + index] = std::bit_cast<float>(outsideWords[index]);
    store(outside);
    const bool detiles = context.storageImageMultisample && context.storageImageWriteWithoutFormat;
    const bool copies = detiles && context.depthRangeUnrestricted && DirectDepthCopy(context, VK_FORMAT_D32_SFLOAT, VK_IMAGE_ASPECT_DEPTH_BIT, VK_FORMAT_R32_SFLOAT) && MultisampleDepthCopyWorks(context, VK_FORMAT_D32_SFLOAT, samples);
    const bool draws = detiles && context.sampleRateShading;
    std::string outsideResult = "refused";
    if (!copies) {
        TargetRefuses([&] { lookup(); }, "holds a sample other than +0 or a normal depth");
    } else {
        const std::string what = "a D32 plane with samples outside (0, 1]";
        const auto read = fetched(what);
        std::string changed;
        for (std::size_t index = 0u; index < count; ++index) {
            const bool reported = index >= firstOutside + definedOutside && index < firstOutside + outsideWords.size();
            if (!reported) {
                requireSample(read[index], outside[index], index, what);
                continue;
            }
            const auto word = std::bit_cast<std::uint32_t>(outside[index]);
            if (read[index][0] == word) continue;
            char text[32];
            std::snprintf(text, sizeof(text), " 0x%08x->0x%08x", word, read[index][0]);
            changed += text;
        }
        outsideResult = changed.empty() ? std::string("copied bit for bit") : "copied (words the copy and the sampled read changed:" + changed + ")";
    }
    clear();
    store(linear);
    if (!draws && !copies) {
        TargetRefuses([&] { lookup(); }, "requires multisampled storage image writes without format");
        std::printf("Native D32 without stencil or HTILE, samples=%u: uniform plane cleared, plane outside [0, 1] %s, uneven plane refused without the import features\n", samples, outsideResult.c_str());
        return;
    }
    requireSamples(linear, "an uneven D32 plane without stencil or HTILE");
    memory.Data()[0] = std::byte{0x3f};
    TargetRefuses([&] { lookup(); }, "guest writes");
    clear();
    std::printf("Native D32 without stencil or HTILE, samples=%u: uniform plane cleared, plane outside [0, 1] %s, uneven plane imported sample by sample, later guest writes refused\n", samples, outsideResult.c_str());
}

struct UnevenPlaneImport {
    bool copies = false;
    bool depth = false;
    bool stencil = false;
};

UnevenPlaneImport UnevenPlaneImports(const Context& context, VkExtent2D extent, std::uint32_t samples) {
    const auto offers = [&](VkFormat format, VkImageUsageFlags usage, VkImageCreateFlags flags) {
        VkImageFormatProperties properties{};
        return context.imageFormatProperties != nullptr && context.imageFormatProperties(context.physical, format, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, usage, flags, &properties) == VK_SUCCESS && (properties.sampleCounts & samples) != 0u && extent.width <= properties.maxExtent.width && extent.height <= properties.maxExtent.height;
    };
    constexpr VkImageCreateFlags sampleFlags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | VK_IMAGE_CREATE_EXTENDED_USAGE_BIT;
    const bool writes = context.storageImageMultisample && context.storageImageWriteWithoutFormat;
    const bool detiles = writes && offers(VK_FORMAT_R32_UINT, VK_IMAGE_USAGE_STORAGE_BIT, 0u);
    UnevenPlaneImport imports;
    imports.copies = detiles && context.depthRangeUnrestricted && DirectDepthCopy(context, VK_FORMAT_D32_SFLOAT_S8_UINT, VK_IMAGE_ASPECT_DEPTH_BIT, VK_FORMAT_R32_SFLOAT) && offers(VK_FORMAT_R32_SFLOAT, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, sampleFlags) && MultisampleDepthCopyWorks(context, VK_FORMAT_D32_SFLOAT_S8_UINT, samples);
    imports.depth = imports.copies || (detiles && context.sampleRateShading && offers(VK_FORMAT_R32_SFLOAT, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, sampleFlags));
    imports.stencil = writes && context.sampleRateShading && offers(VK_FORMAT_R8_UINT, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, 0u) && (context.limits.framebufferStencilSampleCounts & samples) != 0u;
    return imports;
}

void CheckUnevenPlanesWithStencil(Context context, std::uint32_t samples) {
    constexpr VkExtent2D extent{129u, 67u};
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, samples));
    TargetMemory memory(depthBytes), stencil(stencilBytes);
    DepthTarget target{memory.Address(), stencil.Address(), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0u, 0u, false, samples};
    target.depthSwizzle = 24u;
    target.pipeBankXor = samples == 2u ? 0u : 0x8c00u;
    const MultisampleTextureLayout depthLayout(TextureTileMode::kZ64KBX, 4u, samples, extent.width, extent.height, 1u, target.pipeBankXor);
    const MultisampleTextureLayout stencilLayout(TextureTileMode::kZ64KBX, 1u, samples, extent.width, extent.height, 1u, target.pipeBankXor);
    Require(depthLayout.Bytes() == depthBytes && stencilLayout.Bytes() == stencilBytes, "the uneven D32S8 plane layouts differ from their target ranges");
    const auto count = static_cast<std::size_t>(extent.width) * extent.height * samples;
    Recorder recorder(context);
    recorder.Activate();
    auto words = DepthSampleWords(target);
    words[6] &= ~((1u << 19u) | (1u << 21u));
    auto stencilTarget = target;
    stencilTarget.address = target.stencilAddress;
    auto stencilWords = DepthSampleWords(stencilTarget);
    stencilWords[1] = (stencilWords[1] & ~(0x1ffu << 20u)) | (5u << 20u);
    stencilWords[6] &= ~((1u << 19u) | (1u << 21u));
    const auto lookup = [&] { return DepthSurfaceTexture(context, words, DecodeTextureResource(words), VkComponentMapping{}); };
    const auto clear = [&] {
        recorder.Sync();
        ClearCachedTextures(context.device);
        ClearDepthSurfaces(context.device);
    };
    struct Cleanup {
        decltype(clear)& action;
        ~Cleanup() { action(); }
    } cleanup{clear};
    const auto store = [&](const std::vector<float>& depth, const std::vector<std::uint8_t>& values, std::uint8_t padding = 0xa5u) {
        std::memset(memory.Data(), 0xa5, depthBytes);
        std::memset(stencil.Data(), padding, stencilBytes);
        depthLayout.Tile(std::as_bytes(std::span(depth)), std::span(memory.Data(), depthBytes));
        stencilLayout.Tile(std::as_bytes(std::span(values)), std::span(stencil.Data(), stencilBytes));
        Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE, "a D32S8 target without HTILE over uneven planes has no attachment view");
    };
    const auto fetched = [&](const auto& descriptor, bool floating, const std::string& what) {
        auto texture = DepthSurfaceTexture(context, descriptor, DecodeTextureResource(descriptor), VkComponentMapping{});
        Require(texture != nullptr && texture->View() != VK_NULL_HANDLE, what + " was not sampled natively");
        Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
        const Fetch fetch(context, *texture, output, FetchShader(extent.width, extent.height, samples, false, floating));
        CommandBatch batch(context);
        fetch.Run(batch.Handle(), static_cast<std::uint32_t>(count));
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
        output.Invalidate();
        std::vector<std::array<std::uint32_t, 4>> read(count);
        for (std::size_t index = 0u; index < count; ++index) std::memcpy(read[index].data(), output.Bytes().data() + (index + 1u) * 16u, 16u);
        return read;
    };
    const auto one = std::bit_cast<std::uint32_t>(1.0f);
    const auto requireDepth = [&](const std::vector<float>& plane, const std::string& what, std::size_t toleratedFrom = 0u, std::size_t toleratedTo = 0u) {
        const auto read = fetched(words, true, what);
        for (std::size_t index = 0u; index < count; ++index) {
            if (index >= toleratedFrom && index < toleratedTo) continue;
            const auto word = std::bit_cast<std::uint32_t>(plane[index]);
            char text[96];
            std::snprintf(text, sizeof(text), ": sample %zu holds 0x%08x, the plane 0x%08x", index, read[index][0], word);
            Require(read[index] == std::array<std::uint32_t, 4>{word, 0u, 0u, one}, what + " was not imported sample by sample" + text);
        }
    };
    const auto requireStencil = [&](const std::vector<std::uint8_t>& plane, const std::string& what) {
        const auto read = fetched(stencilWords, false, what);
        for (std::size_t index = 0u; index < count; ++index) Require(read[index][0] == plane[index], what + " was not imported sample by sample: sample " + std::to_string(index) + " holds " + std::to_string(read[index][0]) + ", the plane " + std::to_string(plane[index]));
    };
    std::vector<float> linear(count);
    for (std::size_t index = 0u; index < count; ++index) linear[index] = static_cast<float>(index + 1u) / static_cast<float>(count + 1u);
    std::vector<std::uint8_t> mixed(count), other(count);
    for (std::size_t index = 0u; index < count; ++index) {
        mixed[index] = static_cast<std::uint8_t>(index * 37u + 11u);
        other[index] = static_cast<std::uint8_t>((index / samples) * 29u + index % samples * 85u);
    }
    const std::vector<float> flat(count, 0.25f);
    const std::vector<std::uint8_t> same(count, 0xc3u);
    const auto [copies, importsDepth, draws] = UnevenPlaneImports(context, extent, samples);
    store(flat, mixed);
    if (!draws) {
        TargetRefuses([&] { lookup(); }, "importing an uneven native multisample stencil plane requires");
        clear();
        store(flat, same);
        requireDepth(flat, "the depth plane of a D32S8 target without HTILE over a stencil plane with one value in its samples");
        requireStencil(same, "a stencil plane without HTILE whose samples hold one value over other padding");
        clear();
        std::printf("Native D32S8 without HTILE, samples=%u: uneven planes refused without the import features, one stencil value over other padding accepted\n", samples);
        return;
    }
    requireDepth(flat, "the depth plane of a D32S8 target without HTILE over an uneven stencil plane");
    requireStencil(mixed, "an uneven stencil plane without HTILE");
    clear();
    store(linear, same, 0xc3u);
    if (!importsDepth) {
        TargetRefuses([&] { lookup(); }, "importing an uneven native multisample depth plane requires");
        clear();
        std::printf("Native D32S8 without HTILE, samples=%u: uneven stencil plane imported sample by sample, uneven depth planes refused without the depth import\n", samples);
        return;
    }
    requireDepth(linear, "an uneven depth plane of a D32S8 target without HTILE");
    requireStencil(same, "the stencil plane of a D32S8 target without HTILE over an uneven depth plane");
    clear();
    store(linear, other);
    requireDepth(linear, "an uneven depth plane beside an uneven stencil plane");
    requireStencil(other, "an uneven stencil plane beside an uneven depth plane");
    stencil.Data()[stencilLayout.Offset(3u, 2u, 0u, 1u)] ^= std::byte{0x10};
    TargetRefuses([&] { lookup(); }, "guest writes");
    clear();
    constexpr std::size_t definedOutside = 2u;
    constexpr std::array<std::uint32_t, 11> outsideWords{0x40000000u, 0xbf000000u, 0x80000000u, 0x00000001u, 0x007fffffu, 0x7f800000u, 0xff800000u, 0x7fc00000u, 0x7f800001u, 0x7fff7fffu, 0xffffffffu};
    auto outside = linear;
    const auto firstOutside = count / 2u;
    for (std::size_t index = 0u; index < outsideWords.size(); ++index) outside[firstOutside + index] = std::bit_cast<float>(outsideWords[index]);
    store(outside, mixed);
    if (!copies) {
        TargetRefuses([&] { lookup(); }, "holds a sample other than +0 or a normal depth in (0, 1]");
    } else {
        requireDepth(outside, "a depth plane of a D32S8 target with samples outside (0, 1]", firstOutside + definedOutside, firstOutside + outsideWords.size());
        requireStencil(mixed, "an uneven stencil plane beside a depth plane with samples outside (0, 1]");
    }
    clear();
    std::printf("Native D32S8 without HTILE, samples=%u: uneven depth and stencil planes imported sample by sample, a depth plane outside [0, 1] %s, later guest writes refused\n", samples, copies ? "copied" : "refused");
}

void CheckSeparateStencilValues(Context context, std::uint32_t samples) {
    constexpr VkExtent2D extent{129u, 67u};
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, samples));
    const auto metadataBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    TargetMemory memory(depthBytes), stencil(stencilBytes), metadata(metadataBytes);
    std::memset(memory.Data(), 0xa5, depthBytes);
    constexpr std::uint32_t clearWord = 0xfffffff0u;
    for (std::size_t offset = 0u; offset + 4u <= metadataBytes; offset += 4u) std::memcpy(metadata.Data() + offset, &clearWord, 4u);
    DepthTarget target{memory.Address(), stencil.Address(), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0x11u, metadata.Address(), false, samples};
    target.depthSwizzle = 24u;
    target.pipeBankXor = samples == 2u ? 0u : 0x8c00u;
    target.iterate256 = target.htilePipeAligned = target.htileDepthOnly = true;
    const MultisampleTextureLayout layout(TextureTileMode::kZ64KBX, 1u, samples, extent.width, extent.height, 1u, target.pipeBankXor);
    Require(layout.Bytes() == stencilBytes, "the separate stencil plane layout differs from its target range");
    const auto count = static_cast<std::size_t>(extent.width) * extent.height * samples;
    Recorder recorder(context);
    recorder.Activate();
    const auto clear = [&] {
        recorder.Sync();
        ClearCachedTextures(context.device);
        ClearDepthSurfaces(context.device);
    };
    struct Cleanup {
        const decltype(clear)& action;
        ~Cleanup() { action(); }
    } cleanup{clear};
    const auto depthWords = DepthSampleWords(target);
    const auto stencilWords = StencilSampleWords(target);
    const auto store = [&](const std::vector<std::uint8_t>& values, std::uint8_t padding) {
        std::memset(stencil.Data(), padding, stencilBytes);
        layout.Tile(std::as_bytes(std::span(values)), std::span(stencil.Data(), stencilBytes));
        Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE, "a D32S8 target with a separate stencil plane has no attachment view");
    };
    const auto fetched = [&](const auto& descriptor, bool floating) {
        auto texture = CachedSampledTexture(context, descriptor);
        Require(texture != nullptr, "a D32S8 target with a separate stencil plane was not sampled natively");
        recorder.Sync();
        Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
        const Fetch fetch(context, *texture, output, FetchShader(extent.width, extent.height, samples, false, floating));
        CommandBatch batch(context);
        fetch.Run(batch.Handle(), static_cast<std::uint32_t>(count));
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
        output.Invalidate();
        std::vector<std::uint32_t> read(count);
        for (std::size_t index = 0u; index < count; ++index) std::memcpy(&read[index], output.Bytes().data() + (index + 1u) * 16u, 4u);
        return read;
    };
    const auto check = [&](const std::vector<std::uint8_t>& values, std::uint8_t padding, const std::string& what) {
        store(values, padding);
        const std::vector<std::byte> guest(stencil.Data(), stencil.Data() + stencilBytes);
        const auto depth = fetched(depthWords, true);
        Require(std::ranges::all_of(depth, [](std::uint32_t word) { return word == std::bit_cast<std::uint32_t>(1.0f); }), what + ": the depth did not start at its HTILE clear value");
        const auto read = fetched(stencilWords, false);
        for (std::size_t index = 0u; index < count; ++index) Require(read[index] == values[index], what + ": sample " + std::to_string(index) + " holds " + std::to_string(read[index]) + ", the plane " + std::to_string(values[index]));
        Require(std::equal(guest.begin(), guest.end(), stencil.Data()), what + ": sampling changed the guest stencil plane");
        stencil.Data()[layout.Offset(3u, 2u, 0u, 1u)] ^= std::byte{0x10};
        TargetRefuses([&] { CachedSampledTexture(context, stencilWords); }, "guest writes over native multisample depth");
        clear();
    };
    const std::vector<std::uint8_t> same(count, 0xc3u);
    std::vector<std::uint8_t> mixed(count);
    for (std::size_t index = 0u; index < count; ++index) mixed[index] = static_cast<std::uint8_t>((index / samples) * 29u + index % samples * 85u);
    check(same, 0xc3u, "a separate stencil plane of one byte other than DB_STENCIL_CLEAR");
    const bool imports = UnevenPlaneImports(context, extent, samples).stencil;
    check(same, 0xa5u, "a separate stencil plane whose samples hold one value over other padding");
    if (imports) {
        check(mixed, 0xa5u, "an uneven separate stencil plane");
    } else {
        store(mixed, 0xa5u);
        TargetRefuses([&] { CachedSampledTexture(context, stencilWords); }, "importing an uneven native multisample stencil plane requires");
        clear();
    }
    std::printf("Native D32S8 with a separate stencil plane, samples=%u: one value other than DB_STENCIL_CLEAR imported, uneven plane %s, later guest writes refused\n", samples, imports ? "imported sample by sample" : "refused without the import features");
}

enum class UniformPublication { Read, Pages, SameValue, Undecided, StencilRace, PlaneStore };

void CheckSeparateStencilPublication(Context context) {
    constexpr VkExtent2D extent{129u, 3u};
    constexpr std::uint32_t samples = 4u;
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, samples));
    const auto metadataBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    TargetMemory memory(depthBytes, true), stencil(stencilBytes, true), metadata(metadataBytes, true);
    const auto clearMetadata = [&] { std::memset(metadata.Data(), 0, metadataBytes); };
    clearMetadata();
    std::memset(stencil.Data(), 0x5a, stencilBytes);
    DepthTarget target{memory.Address(), stencil.Address(), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 0.0f, 0u, metadata.Address(), false, samples};
    target.depthSwizzle = 24u;
    target.pipeBankXor = 0x8c00u;
    target.iterate256 = target.htilePipeAligned = target.htileDepthOnly = true;
    const MultisampleTextureLayout layout(TextureTileMode::kZ64KBX, 1u, samples, extent.width, extent.height, 1u, target.pipeBankXor);
    Recorder recorder(context);
    recorder.Activate();
    std::unique_ptr<DepthRaster> raster;
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); }
    } cleanup{recorder, context};
    const auto view = DepthSurfaceView(context, target);
    raster = std::make_unique<DepthRaster>(context, target, view, StencilUse{VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x20u}, false, true);
    NoteDepthSurfaceWrite(context, target);
    raster->Run(recorder.Commands(), 0.25f);
    std::vector<std::byte> expected(stencil.Data(), stencil.Data() + stencilBytes);
    for (std::uint32_t y = 0u; y < extent.height; ++y) {
        for (std::uint32_t x = 0u; x < extent.width; ++x) {
            for (std::uint32_t sample = 0u; sample < samples; ++sample) expected[layout.Offset(x, y, 0u, sample)] = static_cast<std::byte>(0x20u + sample);
        }
    }
    AgcDriver::GuestMemory::StoreOwnBytes(target.htileAddress, metadataBytes, clearMetadata);
    const auto guestSample = static_cast<std::size_t>(layout.Offset(0u, 0u, 0u, 0u));
    *reinterpret_cast<volatile std::byte*>(target.stencilAddress + guestSample) = std::byte{0x77};
    expected[guestSample] = std::byte{0x77};
    std::array<std::byte, 1> probe;
    AgcDriver::GuestMemory::Read(target.stencilAddress, probe);
    Require(std::all_of(metadata.Data(), metadata.Data() + metadataBytes, [](std::byte value) { return value == std::byte{0}; }), "a publication overwrote the HTILE the guest cleared");
    Require(std::equal(expected.begin(), expected.end(), stencil.Data()), "a publication beside an undecided byte lost stencil samples its next import reads");
    const auto before = DepthSurfacesSerial();
    Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE && DepthSurfacesSerial() == before + 2u, "a published target with a separate stencil plane was not retired and imported again");
    Require(CachedSampledTexture(context, StencilSampleWords(target)) != nullptr, "the published uneven separate stencil plane was not sampled natively");
    std::puts("Native D32S8 with a separate stencil plane published beside an undecided byte and imported again");
}

void CheckUniformPlanePublication(Context context, std::uint32_t samples, UniformPublication mode) {
    constexpr VkExtent2D extent{129u, 3u};
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, samples));
    TargetMemory memory(depthBytes, true), stencil(stencilBytes, true);
    const auto one = std::bit_cast<std::uint32_t>(1.0f);
    for (std::size_t offset = 0u; offset < depthBytes; offset += 4u) std::memcpy(memory.Data() + offset, &one, 4u);
    std::memset(stencil.Data(), 0x5a, stencilBytes);
    DepthTarget target{memory.Address(), stencil.Address(), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0u, 0u, false, samples};
    target.depthSwizzle = 24u;
    target.pipeBankXor = samples == 2u ? 0u : 0x8c00u;
    const MultisampleTextureLayout depthLayout(TextureTileMode::kZ64KBX, 4u, samples, extent.width, extent.height, 1u, target.pipeBankXor);
    const MultisampleTextureLayout stencilLayout(TextureTileMode::kZ64KBX, 1u, samples, extent.width, extent.height, 1u, target.pipeBankXor);
    Recorder recorder(context);
    recorder.Activate();
    std::unique_ptr<DepthRaster> raster;
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); ClearMultisampleTargets(context.device); }
    } cleanup{recorder, context};
    const auto view = DepthSurfaceView(context, target);
    Require(view != VK_NULL_HANDLE && DepthSurfaceAt(target.address), "a uniform-plane D32S8 target without HTILE was not imported");
    raster = std::make_unique<DepthRaster>(context, target, view, StencilUse{VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x20u}, false, true);
    std::array<std::vector<std::byte>, 2> expected{std::vector<std::byte>(memory.Data(), memory.Data() + depthBytes), std::vector<std::byte>(stencil.Data(), stencil.Data() + stencilBytes)};
    const std::array addresses{target.address, target.stencilAddress};
    const auto draw = [&](float base) {
        NoteDepthSurfaceWrite(context, target);
        raster->Run(recorder.Commands(), base);
        for (std::uint32_t y = 0u; y < extent.height; ++y) {
            for (std::uint32_t x = 0u; x < extent.width; ++x) {
                for (std::uint32_t sample = 0u; sample < samples; ++sample) {
                    const float value = base + static_cast<float>(sample + 1u) / 16.0f;
                    std::memcpy(expected[0].data() + depthLayout.Offset(x, y, 0u, sample), &value, 4u);
                    expected[1][stencilLayout.Offset(x, y, 0u, sample)] = static_cast<std::byte>(0x20u + sample);
                }
            }
        }
    };
    const auto published = [&] {
        Require(std::equal(expected[0].begin(), expected[0].end(), memory.Data()), "a written D32S8 owner without HTILE did not publish its depth samples and padding");
        Require(std::equal(expected[1].begin(), expected[1].end(), stencil.Data()), "a written D32S8 owner without HTILE did not publish its stencil samples and padding");
    };
    draw(0.25f);
    std::array<std::byte, 1> probe;
    const auto stencilSample = static_cast<std::size_t>(stencilLayout.Offset(0u, 0u, 0u, 0u));
    if (mode == UniformPublication::Read) {
        AgcDriver::GuestMemory::Read(target.stencilAddress, probe);
        published();
        Require(DepthSurfaceAt(target.address) && DepthSurfaceView(context, target) == view, "a published D32S8 owner without HTILE was not reused");
        draw(0.5f);
        AgcDriver::GuestMemory::Read(target.address, probe);
        published();
    } else if (mode == UniformPublication::Pages) {
        for (std::size_t index = 0u; index < addresses.size(); ++index) {
            auto* guest = reinterpret_cast<std::byte*>(addresses[index] + 4096u);
            for (std::size_t offset = 0u; offset < 4096u; ++offset) {
                guest[offset] ^= std::byte{0xff};
                expected[index][4096u + offset] = guest[offset];
            }
        }
        AgcDriver::GuestMemory::Read(target.address, probe);
        published();
        Require(DepthSurfaceAt(target.address), "a D32S8 owner without HTILE that took guest bytes was retired");
    } else if (mode == UniformPublication::SameValue) {
        *reinterpret_cast<volatile std::byte*>(target.stencilAddress + stencilSample) = std::byte{0x5a};
        AgcDriver::GuestMemory::Read(target.stencilAddress, probe);
        published();
        Require(DepthSurfaceAt(target.address), "a D32S8 owner without HTILE that published over a same-value store was retired");
    } else if (mode == UniformPublication::Undecided) {
        *reinterpret_cast<volatile std::byte*>(target.stencilAddress + stencilSample) = std::byte{0x77};
        const auto imports = UnevenPlaneImports(context, extent, samples);
        if (imports.depth && imports.stencil) {
            expected[1][stencilSample] = std::byte{0x77};
            AgcDriver::GuestMemory::Read(target.stencilAddress, probe);
            published();
            const auto before = DepthSurfacesSerial();
            Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE && DepthSurfacesSerial() == before + 2u && DepthSurfaceAt(target.address), "the uneven planes a D32S8 owner without HTILE published beside an undecided byte were not retired and imported again");
            std::puts("Native D32S8 without HTILE publication beside an undecided byte: uneven planes published and imported again");
        } else {
            const auto page = stencilSample & ~std::size_t{4095u};
            std::fill_n(expected[1].begin() + page, std::min<std::size_t>(4096u, stencilBytes - page), std::byte{0x5a});
            expected[1][stencilSample] = std::byte{0x77};
            AgcDriver::GuestMemory::Read(target.stencilAddress, probe);
            published();
            Require(!DepthSurfaceAt(target.address), "a D32S8 owner without HTILE that left its undecided bytes to the guest stayed resident");
            std::puts("Native D32S8 without HTILE publication beside an undecided byte: the page left to the guest and the owner ended without the import features");
        }
    } else {
        const bool betweenPlanes = mode == UniformPublication::PlaneStore;
        bool stored = false;
        const PublicationHookScope hook([&](DepthPublicationStage stage) {
            if (stored || stage != (betweenPlanes ? DepthPublicationStage::PlaneCommitted : DepthPublicationStage::GuestCopied)) return;
            stored = true;
            *reinterpret_cast<volatile std::byte*>(target.stencilAddress + stencilSample) = std::byte{0x7e};
        });
        TargetRefuses([&] { AgcDriver::GuestMemory::Read(target.address, probe); }, "guest writes raced native multisample depth publication");
        Require(stored && stencil.Data()[stencilSample] == std::byte{0x7e} && DepthSurfaceAt(target.address), "a CPU store to the stencil plane of a D32S8 owner without HTILE was overwritten or its owner retired");
        if (betweenPlanes) Require(std::equal(expected[0].begin(), expected[0].end(), memory.Data()), "the depth plane of a D32S8 owner without HTILE was not committed before its stencil plane");
    }
    std::printf("Native D32S8 without HTILE publication samples=%u mode=%u checked\n", samples, static_cast<std::uint32_t>(mode));
}

enum class BarePublication { Uniform, Uneven, Pages };

void CheckBarePlanePublication(Context context, std::uint32_t samples, BarePublication mode) {
    constexpr VkExtent2D extent{129u, 3u};
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    TargetMemory memory(depthBytes, true);
    DepthTarget target{memory.Address(), 0u, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0u, 0u, false, samples};
    target.depthSwizzle = 24u;
    target.pipeBankXor = samples == 2u ? 0u : 0x8c00u;
    const MultisampleTextureLayout layout(TextureTileMode::kZ64KBX, 4u, samples, extent.width, extent.height, 1u, target.pipeBankXor);
    Require(layout.Bytes() == depthBytes, "the D32 publication plane layout differs from its target range");
    if (mode == BarePublication::Uneven) {
        const auto count = static_cast<std::size_t>(extent.width) * extent.height * samples;
        std::vector<float> linear(count);
        for (std::size_t index = 0u; index < count; ++index) linear[index] = static_cast<float>(index + 1u) / static_cast<float>(count + 1u);
        layout.Tile(std::as_bytes(std::span(linear)), std::span(memory.Data(), depthBytes));
    } else {
        const auto one = std::bit_cast<std::uint32_t>(1.0f);
        for (std::size_t offset = 0u; offset < depthBytes; offset += 4u) std::memcpy(memory.Data() + offset, &one, 4u);
    }
    Recorder recorder(context);
    recorder.Activate();
    std::unique_ptr<DepthRaster> raster;
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); ClearMultisampleTargets(context.device); }
    } cleanup{recorder, context};
    const auto view = DepthSurfaceView(context, target);
    Require(view != VK_NULL_HANDLE && DepthSurfaceAt(target.address), "a D32 target without stencil or HTILE was not imported");
    raster = std::make_unique<DepthRaster>(context, target, view);
    std::vector<std::byte> expected(memory.Data(), memory.Data() + depthBytes);
    const auto draw = [&](float base) {
        NoteDepthSurfaceWrite(context, target);
        raster->Run(recorder.Commands(), base);
        for (std::uint32_t y = 0u; y < extent.height; ++y) {
            for (std::uint32_t x = 0u; x < extent.width; ++x) {
                for (std::uint32_t sample = 0u; sample < samples; ++sample) {
                    const float value = base + static_cast<float>(sample + 1u) / 16.0f;
                    std::memcpy(expected.data() + layout.Offset(x, y, 0u, sample), &value, 4u);
                }
            }
        }
    };
    const auto published = [&](const std::string& what) {
        Require(std::equal(expected.begin(), expected.end(), memory.Data()), "a written D32 owner without stencil or HTILE did not publish " + what);
    };
    std::array<std::byte, 1> probe;
    draw(0.25f);
    if (mode == BarePublication::Pages) {
        auto* guest = reinterpret_cast<std::byte*>(target.address + 4096u);
        for (std::size_t offset = 0u; offset < 4096u; ++offset) {
            guest[offset] ^= std::byte{0xff};
            expected[4096u + offset] = guest[offset];
        }
        AgcDriver::GuestMemory::Read(target.address, probe);
        published("its samples around a page the guest stored");
        Require(DepthSurfaceAt(target.address), "a D32 owner without stencil or HTILE that took guest bytes was retired");
    } else {
        AgcDriver::GuestMemory::Read(target.address, probe);
        published("its samples and padding");
        Require(DepthSurfaceAt(target.address) && DepthSurfaceView(context, target) == view, "a published D32 owner without stencil or HTILE was not reused");
        draw(0.5f);
        AgcDriver::GuestMemory::Read(target.address + depthBytes - 1u, probe);
        published("its samples after a second draw");
    }
    std::printf("Native D32 without stencil or HTILE publication samples=%u mode=%u checked\n", samples, static_cast<std::uint32_t>(mode));
}

bool CheckFillOverPendingImport(Context context, Recorder& recorder, std::uint32_t fragments) {
    const VkExtent2D extent{5u, 3u};
    const auto bytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, fragments));
    TargetMemory memory(bytes), metadata(65536u, true);
    const auto metadataBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::memset(metadata.Data(), 0, 65536u);
    DepthTarget target{memory.Address(), 0u, extent, VK_FORMAT_D32_SFLOAT, 0.0f, 0u, metadata.Address(), false, fragments};
    target.depthSwizzle = 24u;
    target.iterate256 = target.htilePipeAligned = true;
    target.htileDepthOnly = true;
    struct Cleanup {
        Recorder& recorder;
        Context context;
        std::uint64_t htile;
        ImportWatch decided;
        ~Cleanup() {
            recorder.Sync();
            ClearCachedTextures(context.device);
            ClearDepthSurfaces(context.device);
            {
                std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                static_cast<void>(WatchedAfterSettle(context, htile, 65536u));
            }
            SetImportWatch(context, decided);
            ClearHostImports(context.device);
        }
    } cleanup{recorder, context, metadata.Address(), PrepareImportWatch(context)};
    DepthSurfaceView(context, target);
    const auto words = DepthSampleWords(target);
    Require(CachedSampledTexture(context, words) != nullptr, "native depth for the fill over a pending import was not imported");
    SetImportWatch(context, ImportWatch::Unwatch);
    const auto* import = HostImportFor(context, metadata.Address(), 65536u);
    SetImportWatch(context, cleanup.decided);
    if (import == nullptr || !import->unwatched || AgcDriver::GuestMemory::Watched(metadata.Address(), metadataBytes)) return false;
    NoteDepthMetadataFill(target.htileAddress, metadataBytes, 0u);
    AgcDriver::GuestMemory::StoreOwnBytes(target.htileAddress, metadataBytes, [&] { std::memset(metadata.Data(), 0, metadataBytes); });
    std::string error;
    std::shared_ptr<Texture> sampled;
    try {
        sampled = CachedSampledTexture(context, words);
    } catch (const std::runtime_error& refusal) {
        error = refusal.what();
    }
    Require(error.empty(), "native depth sampled after a whole HTILE fill over a pending import refused: " + error);
    Require(sampled != nullptr, "native depth sampled after a whole HTILE fill over a pending import gave no texture");
    std::printf("Native depth HTILE fill over a pending import samples=%u: the import is settled before the fill's watch check and sampling continues\n", fragments);
    return true;
}

bool CheckSettleKeepsImportOwner(Context owner, Context other) {
    TargetMemory metadata(65536u, true);
    std::memset(metadata.Data(), 0, 65536u);
    struct Cleanup {
        Context owner;
        Context other;
        std::uint64_t htile;
        ImportWatch decided;
        ~Cleanup() {
            {
                std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                static_cast<void>(WatchedAfterSettle(owner, htile, 65536u));
            }
            SetImportWatch(owner, decided);
            ClearHostImports(owner.device);
            ClearHostImports(other.device);
        }
    } cleanup{owner, other, metadata.Address(), PrepareImportWatch(owner)};
    SetImportWatch(owner, ImportWatch::Unwatch);
    const auto* import = HostImportFor(owner, metadata.Address(), 65536u);
    SetImportWatch(owner, cleanup.decided);
    if (import == nullptr || !import->unwatched || AgcDriver::GuestMemory::Watched(metadata.Address(), 65536u)) return false;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        SettleOwnImports(other, metadata.Address(), 65536u);
        SettleOwnImports(owner, metadata.Address(), 65536u);
    }
    Require(AgcDriver::GuestMemory::Watched(metadata.Address(), 65536u), "a pending host import did not settle when another device settled the same range first");
    std::printf("A settle for a device that does not own the host imports leaves the owner's pending import, which then settles\n");
    return true;
}

void CheckExpandedHtilePlanes(Context context, std::uint32_t samples, bool withStencil) {
    constexpr VkExtent2D extent{129u, 67u};
    constexpr std::uint8_t stencilValue = 0xc3u;
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, samples));
    const auto metadataBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    TargetMemory memory(depthBytes, true), stencil(stencilBytes, true), metadata(65536u, true);
    DepthTarget target{memory.Address(), withStencil ? stencil.Address() : 0u, extent, withStencil ? VK_FORMAT_D32_SFLOAT_S8_UINT : VK_FORMAT_D32_SFLOAT, 1.0f, stencilValue, metadata.Address(), false, samples};
    target.depthSwizzle = 24u;
    target.pipeBankXor = samples == 2u ? 0u : 0x8c00u;
    target.iterate256 = target.htilePipeAligned = target.htileDepthOnly = true;
    const MultisampleTextureLayout layout(TextureTileMode::kZ64KBX, 4u, samples, extent.width, extent.height, 1u, target.pipeBankXor);
    const auto count = static_cast<std::size_t>(extent.width) * extent.height * samples;
    std::memset(memory.Data(), 0xa5, depthBytes);
    std::memset(stencil.Data(), stencilValue, stencilBytes);
    const auto htile = [&](std::size_t index) -> std::uint32_t& { return reinterpret_cast<std::uint32_t*>(metadata.Data())[index]; };
    const auto wordCount = metadataBytes / sizeof(std::uint32_t);
    for (std::size_t index = 0u; index < wordCount; ++index) htile(index) = 0xfffffff0u;
    Recorder recorder(context);
    recorder.Activate();
    const auto clear = [&] {
        recorder.Sync();
        ClearCachedTextures(context.device);
        ClearDepthSurfaces(context.device);
    };
    struct Cleanup {
        const decltype(clear)& action;
        ~Cleanup() { action(); }
    } cleanup{clear};
    const auto words = DepthSampleWords(target);
    const auto requireDepth = [&](const auto& expected, const std::string& what) {
        auto texture = CachedSampledTexture(context, words);
        Require(texture != nullptr && texture->View() != VK_NULL_HANDLE, what + " was not sampled natively");
        recorder.Sync();
        Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
        const Fetch fetch(context, *texture, output, FetchShader(extent.width, extent.height, samples, false, true));
        CommandBatch batch(context);
        fetch.Run(batch.Handle(), static_cast<std::uint32_t>(count));
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
        output.Invalidate();
        for (std::size_t index = 0u; index < count; ++index) {
            std::array<float, 4> read{};
            std::memcpy(read.data(), output.Bytes().data() + (index + 1u) * 16u, sizeof(read));
            Require(read == std::array<float, 4>{expected(index), 0.0f, 0.0f, 1.0f}, what + " lost sample " + std::to_string(index) + ": read " + std::to_string(read[0]) + ", expected " + std::to_string(expected(index)));
        }
    };
    const auto view = DepthSurfaceView(context, target);
    requireDepth([](std::size_t) { return 1.0f; }, "a depth target with cleared HTILE");
    {
        const DepthRaster raster(context, target, view);
        CommandBatch batch(context);
        raster.Run(batch.Handle(), 0.25f);
        batch.SubmitAndWait();
    }
    NoteDepthSurfaceWrite(context, target);
    std::array<std::byte, 4> probe{};
    AgcDriver::GuestMemory::Read(target.address, probe);
    for (std::size_t index = 0u; index < wordCount; ++index) Require(htile(index) == 0xfffc000fu, "writing a drawn native depth surface back did not leave its HTILE expanded");
    constexpr float stored = 0.875f;
    if (withStencil) {
        target.clearStencil = stencilValue ^ 0xffu;
        std::memset(stencil.Data(), target.clearStencil, stencilBytes);
    } else std::memcpy(memory.Data() + layout.Offset(0u, 0u, 0u, 0u), &stored, sizeof(stored));
    Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE, "a depth target over its written-back planes has no attachment view");
    requireDepth([&](std::size_t index) { return index == 0u && !withStencil ? stored : 0.25f + static_cast<float>(index % samples + 1u) / 16.0f; }, "a drawn depth target bound again after a store into one of its written-back planes");
    clear();
    std::vector<float> linear(count);
    for (std::size_t index = 0u; index < count; ++index) linear[index] = static_cast<float>(index + 1u) / static_cast<float>(count + 1u);
    layout.Tile(std::as_bytes(std::span(linear)), std::span(memory.Data(), depthBytes));
    for (std::size_t index = 0u; index < wordCount; ++index) htile(index) = index % 2u == 0u ? 0xfffc000fu : 0x0000000fu;
    Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE, "a depth target over a guest depth plane with expanded HTILE has no attachment view");
    requireDepth([&](std::size_t index) { return linear[index]; }, "a guest depth plane with expanded HTILE");
    clear();
    htile(wordCount - 1u) = 0xfffffff0u;
    DepthSurfaceView(context, target);
    TargetRefuses([&] { CachedSampledTexture(context, words); }, unprovenHtileRefusal);
    std::printf("Native depth samples=%u stencil=%u: planes with expanded HTILE imported sample by sample, after a write-back and from guest memory; partly expanded HTILE refused\n", samples, withStencil);
}

void CheckExpandedHtileUnderColorTargets(Context context, std::uint32_t samples, std::size_t colorTargets) {
    constexpr VkExtent2D extent{5u, 3u};
    constexpr float planeValue = 0.5f, colorValue = 0.25f;
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    TargetMemory memory(depthBytes), metadata(65536u);
    const auto storeWords = [](std::byte* data, std::size_t bytes, std::uint32_t word) { std::fill_n(reinterpret_cast<std::uint32_t*>(data), bytes / sizeof(word), word); };
    storeWords(memory.Data(), depthBytes, std::bit_cast<std::uint32_t>(planeValue));
    storeWords(metadata.Data(), static_cast<std::size_t>(HtileMetadataBytes(extent)), 0xfffc000fu);
    DepthTarget target{memory.Address(), 0u, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0u, metadata.Address(), false, samples};
    target.depthSwizzle = 24u;
    target.iterate256 = target.htilePipeAligned = target.htileDepthOnly = true;
    ColorTarget color{};
    color.address = color.surfaceAddress = memory.Address();
    color.extent = color.surfaceExtent = extent;
    color.format = VK_FORMAT_R32_SFLOAT;
    color.elementBytes = 4u;
    color.tileMode = ColorTileMode::RenderTarget;
    color.samples = samples;
    color.bytes = static_cast<std::size_t>(extent.width) * extent.height * color.elementBytes;
    const auto colorBytes = static_cast<std::size_t>(MultisampledColorBytes(color));
    Recorder recorder(context);
    recorder.Activate();
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); ClearMultisampleTargets(context.device); }
    } cleanup{recorder, context};
    MaterializeMultisampleTargetClear(context, color);
    const auto pattern = std::bit_cast<std::uint32_t>(colorValue);
    Require(MultisampledColorFillAbsorbs(color.address, colorBytes, pattern), "the colour target over the expanded depth plane did not absorb its clear");
    NoteDepthMetadataFill(color.address, colorBytes, pattern);
    NoteColorMetadataFill(color.address, colorBytes, pattern);
    MaterializeMultisampleTargetClear(context, color);
    if (colorTargets == 2u) {
        auto other = color;
        other.format = VK_FORMAT_R16G16_SFLOAT;
        MultisampleTargetView(context, other);
    }
    const auto aliases = MultisampleColorTargetsOver(memory.Address(), depthBytes);
    Require(aliases.size() == colorTargets && aliases.front().bytes == depthBytes && aliases.front().value && aliases.front().value->float32[0] == colorValue, "the colour targets over the expanded depth plane are not the ones the case needs");
    DepthSurfaceView(context, target);
    TargetRefuses([&] { CachedSampledTexture(context, DepthSampleWords(target)); }, unprovenHtileRefusal);
    std::printf("Native depth samples=%u: a depth plane with expanded HTILE under %zu colour target(s) refused\n", samples, colorTargets);
}

enum class UnderColorTargets { Imported, NextFrame, PublishedNextFrame, ResidentNextFrame, DrawnAfterClear, Published, HtileUnstored, HtilePartlyStored, OtherSamples, DrawnAfterImport, NewTargetAfterImport, FillOverPlaneAfterImport };

void CheckDepthUnderColorTargets(Context context, VkFormat format, std::uint32_t samples, UnderColorTargets which) {
    constexpr std::size_t block = 65536u;
    constexpr std::uint32_t clearWord = 0xfffffff0u;
    const bool d16 = format == VK_FORMAT_D16_UNORM;
    const auto depthElementBytes = d16 ? 2u : 4u;
    VkExtent2D extent{1u, 3u};
    while (MultisampledDepthBytes_nid_no_patch(extent, depthElementBytes, samples) < 2u * block) ++extent.width;
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, depthElementBytes, samples));
    const auto metadataBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    Require(depthBytes == 2u * block && metadataBytes < block, "the depth planes under colour targets do not have the footprint the case needs");
    TargetMemory memory(5u * block, true), metadata(block, true);
    const auto storeWords = [](std::uint64_t address, std::size_t bytes, std::uint32_t word) { std::fill_n(reinterpret_cast<std::uint32_t*>(address), bytes / sizeof(word), word); };
    std::memset(memory.Data(), 0x5c, 5u * block);
    storeWords(memory.Address() + 2u * block, metadataBytes, clearWord);
    storeWords(metadata.Address(), metadataBytes, clearWord);
    const auto depthTarget = [&](std::uint64_t address, std::uint64_t htile) {
        DepthTarget target{address, 0u, extent, format, 1.0f, 0u, htile, false, samples};
        target.depthSwizzle = 24u;
        target.iterate256 = target.htilePipeAligned = target.htileDepthOnly = true;
        return target;
    };
    const auto inside = depthTarget(memory.Address(), memory.Address() + 2u * block), outside = depthTarget(memory.Address() + 3u * block, metadata.Address());
    const auto colorTarget = [&](VkFormat colorFormat, std::uint32_t colorSamples, std::size_t dccOffset) {
        ColorTarget color{};
        color.address = color.surfaceAddress = memory.Address();
        color.extent = color.surfaceExtent = {colorSamples == 2u ? 256u : 128u, colorSamples == 8u ? 64u : 128u};
        color.format = colorFormat;
        color.elementBytes = 4u;
        color.tileMode = ColorTileMode::RenderTarget;
        color.samples = colorSamples;
        color.bytes = static_cast<std::size_t>(color.extent.width) * color.extent.height * color.elementBytes;
        Require(MultisampledColorBytes(color) == 4u * block, "the colour targets over the depth planes do not have the footprint the case needs");
        if (dccOffset != 0u) {
            color.dccAddress = memory.Address() + dccOffset;
            color.dccPipeAligned = true;
            Require(MultisampledDccBytes(color) <= block / 2u, "the DCC of a colour target over the depth planes reaches past its half of a block");
            std::memset(reinterpret_cast<void*>(color.dccAddress), 0xc0, MultisampledDccBytes(color));
        }
        return color;
    };
    Recorder recorder(context);
    recorder.Activate();
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); ClearMultisampleTargets(context.device); }
    } cleanup{recorder, context};
    const auto fill = [&](std::uint64_t address, std::size_t bytes, std::uint32_t word) {
        NoteDepthMetadataFill(address, bytes, word);
        NoteColorMetadataFill(address, bytes, word);
        AgcDriver::GuestMemory::StoreOwnBytes(address, bytes, [&] { storeWords(address, bytes, word); });
    };
    const auto read = [&](const DepthTarget& target, const std::function<float(std::uint32_t)>& expected, const char* what) {
        auto texture = CachedSampledTexture(context, DepthSampleWords(target));
        Require(texture != nullptr, std::string(what) + " was not sampled natively");
        recorder.Sync();
        const auto count = extent.width * extent.height * samples;
        Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
        const Fetch fetch(context, *texture, output, FetchShader(extent.width, extent.height, samples, false, true));
        CommandBatch batch(context);
        fetch.Run(batch.Handle(), count);
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
        output.Invalidate();
        for (std::uint32_t index = 0u; index < count; ++index) {
            std::array<float, 4> value{};
            std::memcpy(value.data(), output.Bytes().data() + (index + 1u) * 16u, sizeof(value));
            Require(std::abs(value[0] - expected(index % samples)) <= (d16 ? 1.0f / 65535.0f : 0.0f) && value[3] == 1.0f, std::string(what) + " lost sample " + std::to_string(index) + ": read " + std::to_string(value[0]) + ", expected " + std::to_string(expected(index % samples)));
        }
    };
    const auto cleared = [](std::uint32_t) { return 1.0f; };
    const auto drawn = [&](const DepthTarget& target, float base) {
        const auto view = DepthSurfaceView(context, target);
        const DepthRaster raster(context, target, view);
        CommandBatch batch(context);
        raster.Run(batch.Handle(), base);
        batch.SubmitAndWait();
        NoteDepthSurfaceWrite(context, target);
        read(target, [&](std::uint32_t sample) { return base + static_cast<float>(sample + 1u) / 16.0f; }, "a drawn depth plane under two colour targets");
    };
    const auto colorTargets = [&](const DepthTarget& target) { return MultisampleColorTargetsOver(target.address, depthBytes).size(); };
    const auto refused = [&](const DepthTarget& target) { TargetRefuses([&] { CachedSampledTexture(context, DepthSampleWords(target)); }, depthAliasRefusal); };
    const bool resident = which == UnderColorTargets::ResidentNextFrame || which == UnderColorTargets::DrawnAfterClear;
    const bool bothDcc = resident || which == UnderColorTargets::PublishedNextFrame;
    const auto first = colorTarget(bothDcc ? VK_FORMAT_R16G16_SFLOAT : VK_FORMAT_R32_UINT, samples, bothDcc ? 4u * block + block / 2u : 0u), second = colorTarget(VK_FORMAT_R8G8B8A8_UNORM, which == UnderColorTargets::OtherSamples ? (samples == 4u ? 2u : 4u) : samples, 4u * block);
    std::vector<MultisampleColorAlias> earlier;
    for (std::uint32_t frame = 0u; frame < (which == UnderColorTargets::NextFrame || bothDcc ? 2u : 1u); ++frame) {
        if (frame != 0u) {
            if (which == UnderColorTargets::PublishedNextFrame) {
                std::array<std::byte, 4> probe{};
                for (const auto& target : {inside, outside}) AgcDriver::GuestMemory::Read(target.address, probe);
            }
            if (bothDcc) fill(first.dccAddress, MultisampledDccBytes(first), 0xc0c0c0c0u);
            else PrepareMultisampleTargetForDraw_nid_no_patch(context, first);
            fill(second.dccAddress, MultisampledDccBytes(second), 0xc0c0c0c0u);
        }
        MultisampleTargetView(context, first);
        MultisampleTargetView(context, second);
        Require(colorTargets(inside) == 2u && colorTargets(outside) == 2u, "the depth planes do not lie under two colour targets");
        Require(frame == 0u || which != UnderColorTargets::PublishedNextFrame || (DepthSurfaceAt(inside.address) && DepthSurfaceAt(outside.address)), "the published depth planes did not stay resident under the colour targets of the next frame");
        if (resident) {
            const auto owners = MultisampleColorTargetsOver(outside.address, depthBytes);
            Require(frame == 0u || std::ranges::equal(owners, earlier, [](const auto& now, const auto& before) { return now.active == before.active && now.contents != before.contents; }), "the two DCC colour targets did not stay resident or were not drawn again in the next frame");
            earlier = owners;
        }
        fill(outside.htileAddress, metadataBytes, clearWord);
        if (which == UnderColorTargets::DrawnAfterClear && frame != 0u) {
            const auto clear = [&](bool dispatched) {
                if (!dispatched) return fill(outside.htileAddress, metadataBytes, clearWord);
                Require(NoteHtileDepthClear(outside.htileAddress, metadataBytes, metadataBytes), "an HTILE clear dispatch of a depth plane under two colour targets was not a completion candidate");
                ArmHtileDepthClear(outside.htileAddress, metadataBytes);
                AgcDriver::GuestMemory::StoreOwnBytes(outside.htileAddress, metadataBytes, [&] { storeWords(outside.htileAddress, metadataBytes, clearWord); });
            };
            for (const bool dispatched : {false, true}) {
                clear(dispatched);
                read(outside, cleared, "a depth plane cleared after its two colour targets drew, sampled before it is bound");
                clear(dispatched);
                MultisampleTargetView(context, second);
                refused(outside);
            }
        }
        if (which == UnderColorTargets::HtileUnstored || which == UnderColorTargets::HtilePartlyStored) {
            if (which == UnderColorTargets::HtilePartlyStored) fill(inside.htileAddress, metadataBytes / 2u, clearWord);
            DepthSurfaceView(context, inside);
            refused(inside);
            continue;
        }
        DepthSurfaceView(context, outside);
        if (which == UnderColorTargets::OtherSamples) {
            refused(outside);
            continue;
        }
        read(outside, cleared, "a cleared depth plane under two drawn colour targets");
        Require(colorTargets(outside) == 2u, "a depth plane whose HTILE proves its clear retired the colour targets over it");
        if (resident) {
            drawn(outside, 0.5f);
            if (frame == 0u) continue;
            MultisampleTargetView(context, second);
            refused(outside);
            continue;
        }
        if (which == UnderColorTargets::DrawnAfterImport) {
            MultisampleTargetView(context, first);
            refused(outside);
            continue;
        }
        fill(memory.Address() + 2u * block + metadataBytes, block - metadataBytes, 0x12345678u);
        read(outside, cleared, "a cleared depth plane after a fill of other bytes of its colour targets");
        if (which == UnderColorTargets::NewTargetAfterImport || which == UnderColorTargets::FillOverPlaneAfterImport) {
            if (which == UnderColorTargets::NewTargetAfterImport) MultisampleTargetView(context, colorTarget(VK_FORMAT_R16G16_SFLOAT, samples, 0u));
            else NoteColorMetadataFill(outside.address, block / 2u, 0u);
            refused(outside);
            continue;
        }
        if (which == UnderColorTargets::Published) {
            drawn(outside, 0.5f);
            std::array<std::byte, 4> probe{};
            AgcDriver::GuestMemory::Read(outside.address, probe);
            Require(MultisampleColorTargetsOver(memory.Address(), 4u * block).empty(), "a published depth plane kept a colour target it replaced");
            Require(*reinterpret_cast<const std::uint32_t*>(outside.htileAddress) == 0xfffc000fu, "a depth plane published under two colour targets did not leave its HTILE expanded");
            float published = 0.0f;
            const MultisampleTextureLayout layout(TextureTileMode::kZ64KBX, 4u, samples, extent.width, extent.height, 1u, 0u);
            std::memcpy(&published, reinterpret_cast<const std::byte*>(outside.address) + layout.Offset(0u, 0u, 0u, 0u), sizeof(published));
            Require(published == 0.5f + 1.0f / 16.0f, "a depth plane published under two colour targets did not store its samples");
            continue;
        }
        fill(inside.htileAddress, metadataBytes, clearWord);
        DepthSurfaceView(context, inside);
        read(inside, cleared, "a cleared depth plane whose HTILE a fill stored over two drawn colour targets");
        Require(MultisampleColorTargetsOver(memory.Address(), 4u * block).empty(), "reading the HTILE a fill stored over two colour targets kept them");
        read(outside, cleared, "a cleared depth plane whose colour targets ended");
        drawn(inside, 0.25f);
        drawn(outside, 0.5f);
    }
    std::printf("Native depth format=%d samples=%u under two colour targets: case %u passed\n", static_cast<int>(format), samples, static_cast<std::uint32_t>(which));
}

void CheckFillsUnderColorTargets(Context context, std::uint32_t samples) {
    constexpr std::size_t block = 65536u;
    const VkExtent2D extent{5u, 3u};
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    const auto metadataBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    Require(depthBytes == block, "the depth plane does not take one block of its colour targets");
    TargetMemory memory(4u * block, true), metadata(block, true);
    DepthTarget target{memory.Address() + block, 0u, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0u, metadata.Address(), false, samples};
    target.depthSwizzle = 24u;
    target.iterate256 = target.htilePipeAligned = target.htileDepthOnly = true;
    const auto colorTarget = [&](VkFormat format, VkExtent2D colorExtent, ColorTileMode mode, std::uint64_t address) {
        ColorTarget color{};
        color.address = color.surfaceAddress = address;
        color.extent = color.surfaceExtent = colorExtent;
        color.format = format;
        color.elementBytes = 4u;
        color.tileMode = mode;
        color.samples = samples;
        color.bytes = mode == ColorTileMode::Standard4KB ? 4096u : static_cast<std::size_t>(colorExtent.width) * colorExtent.height * color.elementBytes;
        return color;
    };
    const VkExtent2D fourBlocks{samples == 2u ? 256u : 128u, samples == 8u ? 64u : 128u};
    const std::array colors{colorTarget(VK_FORMAT_R32_UINT, fourBlocks, ColorTileMode::RenderTarget, memory.Address()), colorTarget(VK_FORMAT_R8G8B8A8_UNORM, fourBlocks, ColorTileMode::RenderTarget, memory.Address())};
    Require(MultisampledColorBytes(colors.front()) == 4u * block, "the colour targets do not take four blocks");
    Recorder recorder(context);
    recorder.Activate();
    const auto words = DepthSampleWords(target);
    const auto cleared = [&] {
        recorder.Sync();
        ClearCachedTextures(context.device);
        ClearDepthSurfaces(context.device);
        ClearMultisampleTargets(context.device);
    };
    struct Cleanup {
        const std::function<void()> action;
        ~Cleanup() { action(); }
    } cleanup{cleared};
    const auto clearDepth = [&](bool dispatched) {
        if (dispatched) {
            Require(NoteHtileDepthClear(target.htileAddress, metadataBytes, metadataBytes), "an HTILE clear dispatch of a depth plane under two cleared colour targets was not a completion candidate");
            ArmHtileDepthClear(target.htileAddress, metadataBytes);
        } else {
            NoteDepthMetadataFill(target.htileAddress, metadataBytes, 0xfffffff0u);
        }
        AgcDriver::GuestMemory::StoreOwnBytes(target.htileAddress, metadataBytes, [&] { std::fill_n(reinterpret_cast<std::uint32_t*>(target.htileAddress), metadataBytes / sizeof(std::uint32_t), 0xfffffff0u); });
    };
    enum class Step { Whole, Before, After, Over, Other, ClearByFill, ClearByDispatch, Sample, Draw, Depth };
    std::optional<float> drawn;
    const auto start = [&](std::initializer_list<Step> steps, const char* what) {
        cleared();
        drawn.reset();
        std::fill_n(reinterpret_cast<std::uint32_t*>(metadata.Address()), metadataBytes / sizeof(std::uint32_t), 0xfffffff0u);
        for (const auto& color : colors) MaterializeMultisampleTargetClear(context, color);
        NoteColorMetadataFill(memory.Address(), 4u * block, 0u);
        for (const auto& color : colors) MaterializeMultisampleTargetClear(context, color);
        const auto owners = MultisampleColorTargetsOver(target.address, depthBytes);
        Require(owners.size() == 2u && std::ranges::all_of(owners, [](const auto& owner) { return owner.newest == MultisampleColorContent::Clear && !owner.drawn; }), "the depth plane does not lie under two cleared colour targets");
        DepthSurfaceView(context, target);
        const auto texture = CachedSampledTexture(context, words);
        Require(texture != nullptr, "a depth plane under two cleared colour targets was not imported");
        for (const auto step : steps) {
            if (step == Step::Before) NoteColorMetadataFill(memory.Address(), block, 7u);
            else if (step == Step::After) NoteColorMetadataFill(memory.Address() + 2u * block, block / 2u, 7u);
            else if (step == Step::Over) NoteColorMetadataFill(memory.Address() + block + block / 2u, block, 0u);
            else if (step == Step::ClearByFill || step == Step::ClearByDispatch) {
                clearDepth(step == Step::ClearByDispatch);
                drawn.reset();
            } else if (step == Step::Depth) {
                drawn = drawn.value_or(0.125f) + 0.125f;
                const DepthRaster raster(context, target, DepthSurfaceView(context, target));
                recorder.Sync();
                CommandBatch batch(context);
                raster.Run(batch.Handle(), *drawn);
                batch.SubmitAndWait();
                NoteDepthSurfaceWrite(context, target);
            } else if (step == Step::Sample) Require(CachedSampledTexture(context, words) == texture, std::string(what) + " refused the depth plane at the first use after its clear or replaced its view");
            else if (step == Step::Draw) MultisampleTargetView(context, colors.front());
            else NoteColorMetadataFill(memory.Address(), 4u * block, step == Step::Whole ? 0u : 7u);
        }
        return texture;
    };
    const auto run = [&](std::initializer_list<Step> steps, bool kept, const char* what) {
        const auto texture = start(steps, what);
        if (kept) Require(CachedSampledTexture(context, words) == texture, std::string(what) + " refused the depth plane or replaced its view");
        else TargetRefuses([&] { CachedSampledTexture(context, words); }, depthAliasRefusal);
    };
    const auto publish = [&](std::initializer_list<Step> steps, bool published, const char* what) {
        start(steps, what);
        std::array<std::byte, 4> probe{};
        const auto readPlane = [&] { AgcDriver::GuestMemory::Read(target.address, probe); };
        if (!published) return TargetRefuses(readPlane, "native multisample depth publication over a resident colour target is not implemented");
        readPlane();
        const MultisampleTextureLayout layout(TextureTileMode::kZ64KBX, 4u, samples, extent.width, extent.height, 1u, 0u);
        for (std::uint32_t y = 0u; y < extent.height; ++y) {
            for (std::uint32_t x = 0u; x < extent.width; ++x) {
                for (std::uint32_t sample = 0u; sample < samples; ++sample) {
                    float stored = 0.0f;
                    std::memcpy(&stored, reinterpret_cast<const std::byte*>(target.address) + layout.Offset(x, y, 0u, sample), sizeof(stored));
                    Require(stored == (drawn ? *drawn + static_cast<float>(sample + 1u) / 16.0f : 1.0f), std::string(what) + " published other samples than the depth plane holds");
                }
            }
        }
        Require(*reinterpret_cast<const std::uint32_t*>(target.htileAddress) == 0xfffc000fu && MultisampleColorTargetsOver(target.address, depthBytes).empty(), std::string(what) + " did not expand the HTILE or kept a colour target the depth plane replaced");
    };
    for (const auto beside : {Step::Before, Step::After}) {
        run({Step::Whole, beside}, true, "a fill beside the plane after a fill that repeats the clear of both colour targets");
        run({beside, Step::Whole}, true, "a fill that repeats the clear of both colour targets after a fill beside the plane");
        run({Step::Whole, beside, Step::Whole}, true, "a fill beside the plane between fills that repeat the clear of both colour targets");
    }
    run({Step::Before, Step::After, Step::Whole}, true, "a fill that repeats the clear of both colour targets after fills on both sides of the plane");
    run({Step::Whole, Step::After, Step::Before, Step::Whole}, true, "fills on both sides of the plane between fills that repeat the clear of both colour targets");
    for (const auto clear : {Step::ClearByFill, Step::ClearByDispatch}) {
        run({clear, Step::Sample, Step::Whole, Step::Sample}, true, "a fill that repeats the clear of both colour targets after a proven depth clear");
        run({clear, Step::Whole, Step::Sample}, true, "a fill that repeats the clear of both colour targets between a depth clear and the check that proves it");
        run({clear, Step::Whole, Step::Sample, Step::Whole, Step::Sample, clear, Step::Whole, Step::Sample}, true, "fills that repeat the clear of both colour targets around a second depth clear");
        run({Step::Whole, clear, Step::Sample, Step::Whole, Step::Sample}, true, "fills that repeat the clear of both colour targets before a depth clear and after the check that proves it");
        run({Step::Whole, clear, Step::Sample, Step::Whole, Step::Sample, Step::Draw}, false, "a draw to a colour target after fills on both sides of a depth clear");
        run({Step::Whole, clear, Step::Sample, Step::Over}, false, "a fill over part of the plane after a fill and a proven depth clear");
        run({Step::Whole, clear, Step::Sample, Step::Other}, false, "a fill of another value after a fill and a proven depth clear");
        run({clear, Step::Whole, Step::Sample, Step::Draw}, false, "a draw to a colour target after a fill between a depth clear and the check that proves it");
        run({clear, Step::Whole, Step::Sample, Step::Other}, false, "a fill of another value after a fill between a depth clear and the check that proves it");
        run({clear, Step::Other}, false, "a fill of another value between a depth clear and the check that proves it");
        publish({clear, Step::Sample, Step::Depth}, true, "a depth draw after a proven depth clear");
        publish({Step::Whole, clear, Step::Sample, Step::Depth}, true, "a depth draw after a fill of both colour targets and a proven depth clear");
        publish({Step::Whole, clear, Step::Depth}, true, "a depth draw that proves the depth clear after a fill of both colour targets");
        publish({clear, Step::Whole, Step::Sample, Step::Depth}, true, "a depth draw after a fill of both colour targets between a depth clear and the sample that proves it");
        publish({clear, Step::Whole, Step::Depth}, true, "a fill of both colour targets between a depth clear and the depth draw that proves it");
        publish({clear, Step::Sample, Step::Whole, Step::Depth}, true, "a depth draw after a proven depth clear and a fill of both colour targets");
        publish({clear, Step::Depth, Step::Whole, clear, Step::Sample, Step::Depth}, true, "a depth draw after a second depth clear behind a fill over the drawn plane");
        publish({clear, Step::Depth, Step::Whole, clear}, true, "a second depth clear behind a fill over the drawn plane");
        publish({clear, Step::Sample, Step::Draw, clear, Step::Sample, Step::Depth}, true, "a depth draw after a second depth clear behind a draw to a colour target");
        publish({clear, Step::Sample, Step::Draw, clear, Step::Depth}, true, "a depth draw that proves a second depth clear behind a draw to a colour target");
        publish({clear, Step::Depth, Step::Draw, clear, Step::Sample, Step::Depth}, true, "a depth draw after a second depth clear behind a draw to a colour target over the drawn plane");
        publish({clear, Step::Depth, Step::Draw, clear, Step::Depth}, true, "a depth draw that proves a second depth clear behind a draw to a colour target over the drawn plane");
        publish({clear, Step::Depth, Step::Draw, clear}, true, "a second depth clear behind a draw to a colour target over the drawn plane");
        publish({clear, Step::Depth, clear, Step::Draw, Step::Depth}, true, "a draw to a colour target between a second depth clear and the depth draw that proves it");
        publish({clear, Step::Depth, Step::Draw, clear, Step::Depth, Step::Draw}, false, "a draw to a colour target after the depth draw behind a second depth clear");
        publish({clear, Step::Depth, Step::Whole}, false, "a fill of both colour targets after a depth draw");
        publish({clear, Step::Depth, Step::Whole, Step::Depth}, false, "a fill of both colour targets between two depth draws");
        publish({clear, Step::Depth, Step::Draw}, false, "a draw to a colour target after a depth draw");
    }
    publish({Step::Whole, Step::Depth}, true, "a depth draw after the import and a fill of both colour targets");
    publish({Step::Depth, Step::Whole, Step::Depth}, false, "a fill of both colour targets between two depth draws after the import");
    run({Step::Before, Step::Over, Step::After, Step::Whole}, false, "a fill over part of the plane between fills on both its sides");
    run({Step::Over, Step::Whole}, false, "a fill over part of the plane before a fill of both colour targets");
    run({Step::Whole, Step::Over, Step::Whole}, false, "a fill over part of the plane between fills of both colour targets");
    run({Step::Whole, Step::Other, Step::Whole}, false, "a fill of another value between fills of both colour targets");
    cleared();
    const auto small = colorTarget(VK_FORMAT_R32_UINT, {1u, 1u}, ColorTileMode::Standard4KB, memory.Address());
    const std::size_t guardedBytes = small.bytes * samples;
    Require(MultisampledColorBytes(small) == 4096u, "the small colour target does not take one 4 KiB block");
    MultisampleTargetView(context, small);
    const auto storedOver = [&] {
        const auto owners = MultisampleColorTargetsOver(memory.Address() + 2048u, block);
        Require(owners.size() == 1u && owners.front().bytes == guardedBytes, "the small colour target does not guard one 4 KiB block per sample");
        return owners.front().stored;
    };
    NoteColorMetadataFill(memory.Address() + 2048u, 2048u, 0u);
    Require(!storedOver(), "a fill up to the end of the modeled footprint counts as stored over the rest of the guarded range");
    NoteColorMetadataFill(memory.Address() + 2048u, guardedBytes - 2048u, 0u);
    Require(storedOver(), "a fill over the whole guarded overlap does not count as stored");
    Require(MultisampledColorFillAbsorbs(memory.Address(), 4096u, 0u), "the small colour target does not absorb a fill of its footprint");
    NoteColorMetadataFill(memory.Address(), 4096u, 0u);
    Require(!storedOver(), "a fill the colour target absorbs, which never reaches guest memory, counts as stored");
    std::printf("Native depth samples=%u under two cleared colour targets: fills on either side of the plane kept it, fills over it refused it, publication took them only before the depth draws, stored coverage follows the guarded range and leaves out an absorbed fill\n", samples);
}

void CheckPlainDepthUnderColorTargets(Context context, std::uint32_t samples, bool stencilPlane) {
    const VkExtent2D extent{5u, 3u};
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, samples));
    TargetMemory memory(depthBytes), stencil(stencilBytes);
    std::memset(memory.Data(), 0, depthBytes);
    std::memset(stencil.Data(), 0x5a, stencilBytes);
    DepthTarget target{memory.Address(), stencilPlane ? stencil.Address() : 0u, extent, stencilPlane ? VK_FORMAT_D32_SFLOAT_S8_UINT : VK_FORMAT_D32_SFLOAT, 0.0f, 0u, 0u, false, samples};
    target.depthSwizzle = 24u;
    ColorTarget color{};
    color.address = color.surfaceAddress = memory.Address();
    color.extent = color.surfaceExtent = extent;
    color.format = VK_FORMAT_R32_SFLOAT;
    color.elementBytes = 4u;
    color.tileMode = ColorTileMode::RenderTarget;
    color.samples = samples;
    color.bytes = static_cast<std::size_t>(extent.width) * extent.height * color.elementBytes;
    Recorder recorder(context);
    recorder.Activate();
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); ClearMultisampleTargets(context.device); }
    } cleanup{recorder, context};
    MultisampleTargetView(context, color);
    NoteColorMetadataFill(color.address, depthBytes, std::bit_cast<std::uint32_t>(1.0f));
    auto second = color;
    second.format = VK_FORMAT_R8G8B8A8_UNORM;
    MultisampleTargetView(context, second);
    const auto owners = MultisampleColorTargetsOver(target.address, depthBytes);
    Require(owners.size() == 2u && owners.front().newest == MultisampleColorContent::Fill && owners.front().value && owners.front().value->float32[0] == 1.0f, "the plain depth plane does not lie under two colour targets of which the first holds a depth value");
    for (std::uint32_t use = 0u; use < 2u; ++use) {
        Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE, "a plain depth plane under two colour targets has no attachment view");
        TargetRefuses([&] { CachedSampledTexture(context, DepthSampleWords(target)); }, depthAliasRefusal);
    }
    std::printf("Native depth without HTILE samples=%u stencil=%u under two colour targets: bound twice, refused to sample\n", samples, stencilPlane);
}

int CheckFillOverPendingImports() {
    std::shared_ptr<AgcDriver::VulkanDevice> device = OpenVulkanTestDevice();
    if (device == nullptr) return VulkanTestSkipped;
    AgcDriver::DriverDetail::DriverTestAccess::UseDevice(device);
    const int result = [&] {
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
        auto* recorder = Recorder::Active();
        Require(recorder != nullptr && recorder->Device() == context.device, "the driver's device did not activate its recorder");
        if (context.settleQueue == VK_NULL_HANDLE || context.settleQueueMutex == nullptr) {
            std::printf("skipped, the device has no queue to settle host imports on, so they are compared and never wait for a settle: an HTILE fill over a pending import not tested\n");
            return VulkanTestSkipped;
        }
#ifdef _WIN32
        {
            constexpr std::size_t settledBytes = std::size_t{1} << 20u;
            TargetMemory probe(settledBytes, true);
            const auto* settled = HostImportFor(context, probe.Address(), settledBytes);
            const bool compared = settled == nullptr || settled->unwatched;
            ClearHostImports(context.device);
            if (compared) {
                std::printf("skipped, a 1 MiB private host import is compared here, not settled into the write watch, so no import waits for a settle: an HTILE fill over a pending import not tested\n");
                return VulkanTestSkipped;
            }
        }
#endif
        std::uint32_t checked = 0u, unavailable = 0u;
        for (const auto samples : {2u, 4u, 8u}) {
            if (!DepthSupported(context, VK_FORMAT_D32_SFLOAT, samples)) { ++unavailable; continue; }
            if (CheckFillOverPendingImport(context, *recorder, samples)) ++checked;
            else ++unavailable;
        }
        if (const auto otherDevice = OpenVulkanTestDevice()) {
            recorder->Activate();
            if (CheckSettleKeepsImportOwner(context, AgcDriver::VulkanDeviceTestAccess::ContextOf(*otherDevice))) ++checked;
            else ++unavailable;
        }
        recorder->Activate();
        AgcDriverWaitIdle_nid_postfix();
        if (checked == 0u) {
            std::printf("skipped, the device does not defer the settle of a small host import: an HTILE fill over a pending import not tested\n");
            return VulkanTestSkipped;
        }
        std::printf("Native depth HTILE fill over a pending import cases checked=%u unavailable=%u\n", checked, unavailable);
        return 0;
    }();
    device.reset();
    AgcDriver::DriverDetail::DriverTestAccess::Stop();
    return result;
}

void CheckSmallerExtent(Context context, std::uint32_t samples) {
    constexpr VkExtent2D extent{104u, 67u}, smaller{97u, 66u};
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, samples));
    Require(depthBytes == MultisampledDepthBytes_nid_no_patch(smaller, 4u, samples) && stencilBytes == MultisampledDepthBytes_nid_no_patch(smaller, 1u, samples), "the smaller-extent fixture must keep the plane footprints");
    TargetMemory memory(depthBytes, true), stencil(stencilBytes, true);
    const auto one = std::bit_cast<std::uint32_t>(1.0f);
    for (std::size_t offset = 0u; offset < depthBytes; offset += 4u) std::memcpy(memory.Data() + offset, &one, 4u);
    std::memset(stencil.Data(), 0x5a, stencilBytes);
    DepthTarget target{memory.Address(), stencil.Address(), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0u, 0u, false, samples};
    target.depthSwizzle = 24u;
    target.pipeBankXor = samples == 2u ? 0u : 0x8c00u;
    auto inner = target;
    inner.extent = smaller;
    Recorder recorder(context);
    recorder.Activate();
    std::unique_ptr<DepthRaster> outer, within;
    std::shared_ptr<Texture> texture;
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); ClearMultisampleTargets(context.device); }
    } cleanup{recorder, context};
    const auto view = DepthSurfaceView(context, target);
    Require(view != VK_NULL_HANDLE && DepthSurfaceAt(target.address), "the smaller-extent owner was not imported");
    outer = std::make_unique<DepthRaster>(context, target, view, StencilUse{VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x20u}, false, true);
    NoteDepthSurfaceWrite(context, target);
    outer->Run(recorder.Commands(), 0.25f);
    Require(DepthSurfaceView(context, inner) == view, "a smaller extent with the same Z_X layout was not attached to its owner");
    within = std::make_unique<DepthRaster>(context, inner, view, StencilUse{VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x40u}, false, true);
    NoteDepthSurfaceWrite(context, inner);
    within->Run(recorder.Commands(), 0.5f);
    recorder.Sync();
    auto words = DepthSampleWords(target);
    words[6] &= ~((1u << 19u) | (1u << 21u));
    texture = DepthSurfaceTexture(context, words, DecodeTextureResource(words), VkComponentMapping{});
    Require(texture != nullptr && texture->View() != VK_NULL_HANDLE, "the owner of a smaller extent was not sampled natively");
    const auto count = extent.width * extent.height * samples;
    Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
    {
        const Fetch fetch(context, *texture, output, FetchShader(extent.width, extent.height, samples, false, true));
        CommandBatch batch(context);
        fetch.Run(batch.Handle(), count);
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
    }
    output.Invalidate();
    for (std::uint32_t index = 0u; index < count; ++index) {
        const auto sample = index % samples;
        const auto x = index / samples % extent.width;
        const auto y = index / samples / extent.width;
        const float base = x < smaller.width && y < smaller.height ? 0.5f : 0.25f;
        float sampled = 0.0f;
        std::memcpy(&sampled, output.Bytes().data() + (index + 1u) * 16u, 4u);
        Require(sampled == base + static_cast<float>(sample + 1u) / 16.0f, "a draw at the smaller extent did not land in, or did not stay within, its owner's samples at " + std::to_string(x) + "," + std::to_string(y) + " sample " + std::to_string(sample));
    }
    texture.reset();
    std::printf("Native depth smaller extent samples=%u: attached to its owner and drawn within it\n", samples);
}

enum class CoveredOwner { SameExtent, OtherIdentity, Uncovered };

void CheckCoveredOwner(Context context, std::uint32_t samples, CoveredOwner mode) {
    constexpr VkExtent2D extent{200u, 130u}, inner{193u, 129u}, other{120u, 130u};
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, samples));
    const auto bytes = depthBytes + stencilBytes;
    TargetMemory memory(bytes, true);
    const auto one = std::bit_cast<std::uint32_t>(1.0f);
    for (std::size_t offset = 0u; offset < depthBytes; offset += 4u) std::memcpy(memory.Data() + offset, &one, 4u);
    std::memset(memory.Data() + depthBytes, 0x5a, stencilBytes);
    DepthTarget target{memory.Address(), memory.Address() + depthBytes, extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0u, 0u, false, samples};
    target.depthSwizzle = 24u;
    target.pipeBankXor = samples == 2u ? 0u : 0x8c00u;
    Recorder recorder(context);
    recorder.Activate();
    std::shared_ptr<StorageTexture> image;
    std::unique_ptr<DepthRaster> first, second;
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); ClearMultisampleTargets(context.device); }
    } cleanup{recorder, context};
    const auto view = DepthSurfaceView(context, target);
    Require(view != VK_NULL_HANDLE && DepthSurfaceAt(target.address), "the covered-owner fixture was not imported");
    first = std::make_unique<DepthRaster>(context, target, view, StencilUse{VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x20u}, false, true);
    NoteDepthSurfaceWrite(context, target);
    first->Run(recorder.Commands(), 0.25f);
    const std::size_t skipped = mode == CoveredOwner::Uncovered ? 65536u : 0u;
    const std::size_t covered = mode == CoveredOwner::Uncovered ? depthBytes - skipped : bytes;
    GuestTextureResource storage{};
    storage.baseAddress = memory.Address() + skipped;
    storage.width = 256u;
    storage.height = static_cast<std::uint32_t>(covered / 1024u);
    storage.mipCount = storage.allocatedMipCount = 1u;
    storage.dimension = TextureDimension::k2D;
    storage.tileMode = TextureTileMode::kLinear;
    storage.format = 22u;
    storage.dstSelX = 4u;
    storage.dstSelY = storage.dstSelZ = 0u;
    storage.dstSelW = 1u;
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> written{{{storage.baseAddress, storage.baseAddress + covered}}};
    RequireNoMultisampleTarget(storage.baseAddress, covered, "a storage image access");
    RetireCoveredDepthSurfaces(context.device, written, {});
    constexpr std::uint32_t pattern = 0x3c3c3c3cu;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        image = StorageTexture::Create(context, *context.detiler, storage, 0u);
        const auto commands = recorder.Commands();
        recorder.Keep(image);
        const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0u, 1u, 0u, 1u};
        VkClearColorValue value{};
        value.float32[0] = std::bit_cast<float>(pattern);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        context.Function<PFN_vkCmdClearColorImage>("vkCmdClearColorImage")(commands, image->Image(), VK_IMAGE_LAYOUT_GENERAL, &value, 1u, &range);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        image->MarkWholeWritten();
    }
    recorder.Sync();
    Require(StorageTexture::AnyPendingOverlaps(written), "the storage results over the owner's planes were not left pending");
    std::array<std::byte, 1> probe;
    if (mode == CoveredOwner::Uncovered) {
        Require(DepthSurfaceView(context, target) == view, "an owner a storage view did not cover was not reused");
        second = std::make_unique<DepthRaster>(context, target, view, StencilUse{VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x40u}, false, true);
        NoteDepthSurfaceWrite(context, target);
        second->Run(recorder.Commands(), 0.5f);
        recorder.Sync();
        Require(StorageTexture::AnyPendingOverlaps(written), "storage results over part of an owner's plane were dropped when the owner was drawn again");
        std::printf("Native depth covered owner samples=%u: storage results over part of a plane keep the owner\n", samples);
        return;
    }
    auto bound = target;
    if (mode == CoveredOwner::OtherIdentity) bound.extent = other;
    const auto drawn = mode == CoveredOwner::OtherIdentity ? other : inner;
    auto drawnTarget = bound;
    drawnTarget.extent = drawn;
    const auto boundView = DepthSurfaceView(context, bound);
    Require(boundView != VK_NULL_HANDLE && DepthSurfaceAt(bound.address), "the target bound over storage results that covered its owner was not imported");
    second = std::make_unique<DepthRaster>(context, drawnTarget, boundView, StencilUse{VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x40u}, false, true);
    NoteDepthSurfaceWrite(context, drawnTarget);
    second->Run(recorder.Commands(), 0.5f);
    std::vector<std::byte> expected(bytes, std::byte{0x3c});
    const MultisampleTextureLayout depthLayout(TextureTileMode::kZ64KBX, 4u, samples, bound.extent.width, bound.extent.height, 1u, bound.pipeBankXor);
    const MultisampleTextureLayout stencilLayout(TextureTileMode::kZ64KBX, 1u, samples, bound.extent.width, bound.extent.height, 1u, bound.pipeBankXor);
    for (std::uint32_t y = 0u; y < drawn.height; ++y) {
        for (std::uint32_t x = 0u; x < drawn.width; ++x) {
            for (std::uint32_t sample = 0u; sample < samples; ++sample) {
                const float value = 0.5f + static_cast<float>(sample + 1u) / 16.0f;
                std::memcpy(expected.data() + depthLayout.Offset(x, y, 0u, sample), &value, 4u);
                expected[depthBytes + stencilLayout.Offset(x, y, 0u, sample)] = static_cast<std::byte>(0x40u + sample);
            }
        }
    }
    AgcDriver::GuestMemory::Read(bound.stencilAddress, probe);
    Require(!StorageTexture::AnyPendingOverlaps(written), "storage results under a native depth target were still pending after its publication");
    for (std::size_t offset = 0u; offset < bytes; ++offset) {
        if (memory.Data()[offset] != expected[offset]) Require(false, "a native depth target drawn over stored storage results did not publish its samples over them at byte " + std::to_string(offset) + (offset < depthBytes ? " of the depth plane" : " of the stencil plane"));
    }
    std::printf("Native depth covered owner samples=%u mode=%u: storage results under the next attachment, its samples published over them\n", samples, static_cast<std::uint32_t>(mode));
}

enum class OverwrittenPlanes { NextDraw, SampledFirst, GuestAccess, Partial, OtherValue, GuestWrite, PendingStorage };

void CheckOverwrittenPlanes(Context context, std::uint32_t samples, OverwrittenPlanes mode) {
    constexpr VkExtent2D extent{200u, 130u}, inner{193u, 129u};
    constexpr std::uint8_t reference = 0x21u;
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, samples));
    TargetMemory memory(depthBytes, true), stencil(stencilBytes, true);
    for (std::size_t offset = 0u; offset < depthBytes; offset += 4u) {
        const std::uint32_t word = offset % 12u == 0u ? 0x4c531a62u : offset % 12u == 4u ? 0xffffff00u : static_cast<std::uint32_t>(offset * 2654435761u);
        std::memcpy(memory.Data() + offset, &word, 4u);
    }
    for (std::size_t offset = 0u; offset < stencilBytes; ++offset) stencil.Data()[offset] = static_cast<std::byte>(offset * 37u);
    std::array<std::vector<std::byte>, 2> expected{std::vector<std::byte>(memory.Data(), memory.Data() + depthBytes), std::vector<std::byte>(stencil.Data(), stencil.Data() + stencilBytes)};
    DepthTarget target{memory.Address(), stencil.Address(), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0u, 0u, false, samples};
    target.depthSwizzle = 24u;
    target.pipeBankXor = samples == 2u ? 0u : 0x8c00u;
    auto partial = target;
    partial.extent = inner;
    const MultisampleTextureLayout depthLayout(TextureTileMode::kZ64KBX, 4u, samples, extent.width, extent.height, 1u, target.pipeBankXor);
    const MultisampleTextureLayout stencilLayout(TextureTileMode::kZ64KBX, 1u, samples, extent.width, extent.height, 1u, target.pipeBankXor);
    Recorder recorder(context);
    recorder.Activate();
    std::unique_ptr<DepthRaster> first, second;
    std::shared_ptr<Texture> texture;
    std::shared_ptr<StorageTexture> image;
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); ClearMultisampleTargets(context.device); }
    } cleanup{recorder, context};
    auto words = DepthSampleWords(target);
    words[6] &= ~((1u << 19u) | (1u << 21u));
    const auto lookup = [&] { return DepthSurfaceTexture(context, words, DecodeTextureResource(words), VkComponentMapping{}); };
    const auto view = DepthSurfaceViewWithStencilWriteIntent(context, target, true, true, true, reference);
    Require(view != VK_NULL_HANDLE && DepthSurfaceAt(target.address), "a target over uneven planes whose first draw overwrites them has no attachment");
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> written{{{memory.Address(), memory.Address() + depthBytes}}};
    if (mode == OverwrittenPlanes::PendingStorage) {
        GuestTextureResource storage{};
        storage.baseAddress = memory.Address();
        storage.width = 256u;
        storage.height = static_cast<std::uint32_t>(depthBytes / 1024u);
        storage.mipCount = storage.allocatedMipCount = 1u;
        storage.dimension = TextureDimension::k2D;
        storage.tileMode = TextureTileMode::kLinear;
        storage.format = 22u;
        storage.dstSelX = 4u;
        storage.dstSelY = storage.dstSelZ = 0u;
        storage.dstSelW = 1u;
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        image = StorageTexture::Create(context, *context.detiler, storage, 0u);
        const auto commands = recorder.Commands();
        recorder.Keep(image);
        const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0u, 1u, 0u, 1u};
        VkClearColorValue value{};
        value.uint32[0] = 0x3c3c3c3cu;
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        context.Function<PFN_vkCmdClearColorImage>("vkCmdClearColorImage")(commands, image->Image(), VK_IMAGE_LAYOUT_GENERAL, &value, 1u, &range);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        image->MarkWholeWritten();
    }
    const auto& drawn = mode == OverwrittenPlanes::Partial ? partial : target;
    first = std::make_unique<DepthRaster>(context, drawn, view, StencilUse{VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, mode == OverwrittenPlanes::OtherValue ? static_cast<std::uint8_t>(reference + 1u) : reference}, false, false);
    NoteDepthSurfaceWrite(context, target);
    first->Run(recorder.Commands(), 0.25f);
    const auto record = [&](VkExtent2D area, float base, std::uint8_t value) {
        for (std::uint32_t y = 0u; y < area.height; ++y) {
            for (std::uint32_t x = 0u; x < area.width; ++x) {
                for (std::uint32_t sample = 0u; sample < samples; ++sample) {
                    const float depth = base + static_cast<float>(sample + 1u) / 16.0f;
                    std::memcpy(expected[0].data() + depthLayout.Offset(x, y, 0u, sample), &depth, 4u);
                    expected[1][stencilLayout.Offset(x, y, 0u, sample)] = static_cast<std::byte>(value);
                }
            }
        }
    };
    record(extent, 0.25f, reference);
    if (mode == OverwrittenPlanes::GuestWrite) memory.Data()[depthLayout.Offset(3u, 2u, 0u, 0u)] ^= std::byte{0x10};
    if (mode == OverwrittenPlanes::Partial || mode == OverwrittenPlanes::OtherValue || mode == OverwrittenPlanes::GuestWrite || mode == OverwrittenPlanes::PendingStorage) {
        Require(DepthSurfaceView(context, target) == view, "a refused owner over uneven planes was not reused by its next draw");
        TargetRefuses([&] { lookup(); }, "holds a sample other than +0 or a normal depth in (0, 1]");
        if (mode == OverwrittenPlanes::PendingStorage) Require(!StorageTexture::AnyPendingOverlaps(written) && std::all_of(memory.Data(), memory.Data() + depthBytes, [](std::byte value) { return value == std::byte{0x3c}; }), "storage results recorded over the planes before the proof were not stored to them");
        std::printf("Native depth overwritten planes samples=%u mode=%u: the import stays refused\n", samples, static_cast<std::uint32_t>(mode));
        return;
    }
    if (mode == OverwrittenPlanes::NextDraw) {
        Require(DepthSurfaceView(context, target) == view, "the owner over overwritten planes was not reused by its next draw");
        second = std::make_unique<DepthRaster>(context, partial, view, StencilUse{VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x40u}, false, false);
        NoteDepthSurfaceWrite(context, target);
        second->Run(recorder.Commands(), 0.5f);
        record(inner, 0.5f, 0x40u);
    }
    recorder.Sync();
    if (mode == OverwrittenPlanes::GuestAccess) {
        RequireNoMultisampleTarget(memory.Address(), depthBytes, "a storage image access");
        for (std::size_t plane = 0u; plane < 2u; ++plane) {
            const auto* guest = plane == 0u ? memory.Data() : stencil.Data();
            Require(std::equal(expected[plane].begin(), expected[plane].end(), guest), std::string("a guest access over an overwritten owner did not publish its samples over the ") + (plane == 0u ? "depth plane" : "stencil plane"));
        }
        std::printf("Native depth overwritten planes samples=%u mode=%u: imported and published by a guest access after its first draw\n", samples, static_cast<std::uint32_t>(mode));
        return;
    }
    texture = lookup();
    Require(texture != nullptr && texture->View() != VK_NULL_HANDLE, "an owner whose first draw overwrote its uneven planes was not sampled natively");
    const auto count = extent.width * extent.height * samples;
    Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
    {
        const Fetch fetch(context, *texture, output, FetchShader(extent.width, extent.height, samples, false, true));
        CommandBatch batch(context);
        fetch.Run(batch.Handle(), count);
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
    }
    output.Invalidate();
    for (std::uint32_t index = 0u; index < count; ++index) {
        const auto sample = index % samples;
        const auto x = index / samples % extent.width;
        const auto y = index / samples / extent.width;
        const float base = mode == OverwrittenPlanes::NextDraw && x < inner.width && y < inner.height ? 0.5f : 0.25f;
        float sampled = 0.0f;
        std::memcpy(&sampled, output.Bytes().data() + (index + 1u) * 16u, 4u);
        Require(sampled == base + static_cast<float>(sample + 1u) / 16.0f, "an overwritten owner does not hold its drawn sample at " + std::to_string(x) + "," + std::to_string(y) + " sample " + std::to_string(sample));
    }
    texture.reset();
    std::array<std::byte, 1> probe;
    AgcDriver::GuestMemory::Read(target.stencilAddress, probe);
    for (std::size_t plane = 0u; plane < 2u; ++plane) {
        const auto* guest = plane == 0u ? memory.Data() : stencil.Data();
        for (std::size_t offset = 0u; offset < expected[plane].size(); ++offset) {
            if (guest[offset] != expected[plane][offset]) Require(false, std::string("an overwritten owner did not publish its samples over its uneven guest bytes, keeping the padding, at byte ") + std::to_string(offset) + (plane == 0u ? " of the depth plane" : " of the stencil plane"));
        }
    }
    std::printf("Native depth overwritten planes samples=%u mode=%u: imported after its first draw wrote every sample, sampled and published\n", samples, static_cast<std::uint32_t>(mode));
}

void CheckOverwriteOverStorage(Context context, std::uint32_t samples, bool overwrites) {
    constexpr VkExtent2D extent{200u, 130u};
    constexpr std::uint8_t reference = 0x21u;
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, samples));
    TargetMemory memory(depthBytes, true), stencil(stencilBytes, true);
    const auto one = std::bit_cast<std::uint32_t>(1.0f);
    for (std::size_t offset = 0u; offset < depthBytes; offset += 4u) std::memcpy(memory.Data() + offset, &one, 4u);
    std::memset(stencil.Data(), 0x5a, stencilBytes);
    DepthTarget target{memory.Address(), stencil.Address(), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0u, 0u, false, samples};
    target.depthSwizzle = 24u;
    target.pipeBankXor = samples == 2u ? 0u : 0x8c00u;
    Recorder recorder(context);
    recorder.Activate();
    std::unique_ptr<DepthRaster> first, second;
    std::shared_ptr<StorageTexture> image;
    std::shared_ptr<Texture> texture;
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); ClearMultisampleTargets(context.device); }
    } cleanup{recorder, context};
    const auto view = DepthSurfaceView(context, target);
    Require(view != VK_NULL_HANDLE && DepthSurfaceAt(target.address), "the published-owner fixture was not imported");
    first = std::make_unique<DepthRaster>(context, target, view, StencilUse{VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, reference}, false, false);
    NoteDepthSurfaceWrite(context, target);
    first->Run(recorder.Commands(), 0.25f);
    std::array<std::byte, 1> probe;
    AgcDriver::GuestMemory::Read(target.stencilAddress, probe);
    constexpr std::size_t skipped = 65536u;
    GuestTextureResource storage{};
    storage.baseAddress = memory.Address() + skipped;
    storage.width = 256u;
    storage.height = static_cast<std::uint32_t>((depthBytes - skipped) / 1024u);
    storage.mipCount = storage.allocatedMipCount = 1u;
    storage.dimension = TextureDimension::k2D;
    storage.tileMode = TextureTileMode::kLinear;
    storage.format = 22u;
    storage.dstSelX = 4u;
    storage.dstSelY = storage.dstSelZ = 0u;
    storage.dstSelW = 1u;
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> written{{{storage.baseAddress, storage.baseAddress + depthBytes - skipped}}};
    RequireNoMultisampleTarget(storage.baseAddress, depthBytes - skipped, "a storage image access");
    RetireCoveredDepthSurfaces(context.device, written, {});
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        image = StorageTexture::Create(context, *context.detiler, storage, 0u);
        const auto commands = recorder.Commands();
        recorder.Keep(image);
        const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0u, 1u, 0u, 1u};
        VkClearColorValue value{};
        value.uint32[0] = 0x3c3c3c3cu;
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        context.Function<PFN_vkCmdClearColorImage>("vkCmdClearColorImage")(commands, image->Image(), VK_IMAGE_LAYOUT_GENERAL, &value, 1u, &range);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        image->MarkWholeWritten();
    }
    recorder.Sync();
    Require(StorageTexture::AnyPendingOverlaps(written), "the storage results over the published owner were not left pending");
    if (!overwrites) {
        Require(DepthSurfaceView(context, target) == view, "a published owner under storage results was not reused by a draw that does not overwrite it");
        second = std::make_unique<DepthRaster>(context, target, view, StencilUse{VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, reference}, false, false);
        NoteDepthSurfaceWrite(context, target);
        second->Run(recorder.Commands(), 0.5f);
        TargetRefuses([&] { AgcDriver::GuestMemory::Read(target.stencilAddress, probe); }, "native multisample depth publication over pending storage image writes is not implemented");
        std::printf("Native depth published owner under storage results samples=%u: a draw that does not prove an overwrite still refuses its publication\n", samples);
        return;
    }
    const auto fresh = DepthSurfaceViewWithStencilWriteIntent(context, target, true, true, true, reference);
    Require(fresh != VK_NULL_HANDLE && fresh != view && DepthSurfaceAt(target.address), "an overwriting draw over a published owner under storage results did not start a new owner");
    Require(!StorageTexture::AnyPendingOverlaps(written), "the storage results under the new owner were not stored before its import");
    second = std::make_unique<DepthRaster>(context, target, fresh, StencilUse{VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, reference}, false, false);
    NoteDepthSurfaceWrite(context, target);
    second->Run(recorder.Commands(), 0.5f);
    recorder.Sync();
    auto words = DepthSampleWords(target);
    words[6] &= ~((1u << 19u) | (1u << 21u));
    texture = DepthSurfaceTexture(context, words, DecodeTextureResource(words), VkComponentMapping{});
    Require(texture != nullptr && texture->View() != VK_NULL_HANDLE, "the new owner over stored storage results was not sampled natively after its overwriting draw");
    const auto count = extent.width * extent.height * samples;
    Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    {
        const Fetch fetch(context, *texture, output, FetchShader(extent.width, extent.height, samples, false, true));
        CommandBatch batch(context);
        fetch.Run(batch.Handle(), count);
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
    }
    output.Invalidate();
    for (std::uint32_t index = 0u; index < count; ++index) {
        float sampled = 0.0f;
        std::memcpy(&sampled, output.Bytes().data() + (index + 1u) * 16u, 4u);
        Require(sampled == 0.5f + static_cast<float>(index % samples + 1u) / 16.0f, "the new owner does not hold the samples of its overwriting draw at element " + std::to_string(index));
    }
    texture.reset();
    AgcDriver::GuestMemory::Read(target.stencilAddress, probe);
    std::printf("Native depth published owner under storage results samples=%u: an overwriting draw started a new owner over the stored results\n", samples);
}

void CheckSingleSampleView(Context context, std::uint32_t samples) {
    constexpr VkExtent2D extent{200u, 130u};
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, samples));
    TargetMemory memory(depthBytes, true), stencil(stencilBytes, true);
    const auto one = std::bit_cast<std::uint32_t>(1.0f);
    for (std::size_t offset = 0u; offset < depthBytes; offset += 4u) std::memcpy(memory.Data() + offset, &one, 4u);
    std::memset(stencil.Data(), 0x5a, stencilBytes);
    DepthTarget target{memory.Address(), stencil.Address(), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0u, 0u, false, samples};
    target.depthSwizzle = 24u;
    target.pipeBankXor = samples == 2u ? 0u : 0x8c00u;
    const MultisampleTextureLayout depthLayout(TextureTileMode::kZ64KBX, 4u, samples, extent.width, extent.height, 1u, target.pipeBankXor);
    Recorder recorder(context);
    recorder.Activate();
    std::unique_ptr<DepthRaster> raster;
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); ClearMultisampleTargets(context.device); }
    } cleanup{recorder, context};
    auto words = DepthSampleWords(target);
    words[6] &= ~((1u << 19u) | (1u << 21u));
    const auto lookup = [&] { return DepthSurfaceTexture(context, words, DecodeTextureResource(words), VkComponentMapping{}); };
    GuestTextureResource color{};
    color.baseAddress = target.address;
    color.width = extent.width * 2u;
    color.height = extent.height * 2u;
    color.mipCount = color.allocatedMipCount = 1u;
    color.dimension = TextureDimension::k2D;
    color.tileMode = TextureTileMode::kStandard64KB;
    color.format = 36u;
    color.dstSelX = 4u;
    color.dstSelY = 5u;
    color.dstSelZ = 6u;
    color.dstSelW = 7u;
    const auto colorLookup = [&] { return DepthSurfaceTexture(context, {}, color, VkComponentMapping{}); };
    const auto view = DepthSurfaceView(context, target);
    Require(view != VK_NULL_HANDLE && DepthSurfaceAt(target.address), "a uniform-plane D32S8 target without HTILE was not imported");
    Require(colorLookup() == nullptr && DepthSurfaceAt(target.address), "a single-sample view over an unwritten owner was not left to guest memory");
    raster = std::make_unique<DepthRaster>(context, target, view, StencilUse{VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x20u}, false, true);
    const auto draw = [&](float base) {
        NoteDepthSurfaceWrite(context, target);
        raster->Run(recorder.Commands(), base);
        recorder.Sync();
    };
    draw(0.25f);
    Require(colorLookup() == nullptr && DepthSurfaceAt(target.address), "a single-sample view over a host-written owner was not left to guest memory");
    for (std::uint32_t sample = 0u; sample < samples; ++sample) {
        float published = 0.0f;
        std::memcpy(&published, memory.Data() + depthLayout.Offset(extent.width - 1u, extent.height - 1u, 0u, sample), 4u);
        Require(published == 0.25f + static_cast<float>(sample + 1u) / 16.0f, "the owner did not publish its samples before the single-sample view");
    }
    Require(colorLookup() == nullptr && DepthSurfaceAt(target.address), "a single-sample view over a published owner was not left to guest memory");
    const auto texture = lookup();
    Require(texture != nullptr && texture->View() != VK_NULL_HANDLE, "a multisampled view over a published owner was not sampled from the owner");
    draw(0.5f);
    Require(colorLookup() == nullptr && DepthSurfaceAt(target.address), "a single-sample view after a second draw was not left to guest memory");
    std::printf("Native depth single-sample view samples=%u: guest memory before the first draw and after each draw, which the view publishes first\n", samples);
}

void CheckPendingUnitsBeyondPlanes(Context context, std::uint32_t samples) {
    constexpr VkExtent2D extent{200u, 130u};
    constexpr std::size_t beyond = 2u << 20u;
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, samples));
    const auto metadataBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    TargetMemory memory(depthBytes + stencilBytes + beyond, true), metadata(65536u, true);
    std::memset(memory.Data() + depthBytes, 0x5a, stencilBytes);
    std::memset(metadata.Data(), 0, metadataBytes);
    DepthTarget target{memory.Address(), memory.Address() + depthBytes, extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 0.0f, 0x5au, metadata.Address(), false, samples};
    target.depthSwizzle = 24u;
    target.pipeBankXor = samples == 2u ? 0u : 0x8c00u;
    target.iterate256 = samples != 8u;
    target.htilePipeAligned = true;
    target.htileDepthOnly = true;
    Recorder recorder(context);
    recorder.Activate();
    std::unique_ptr<DepthRaster> raster;
    std::shared_ptr<StorageTexture> image;
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); ClearMultisampleTargets(context.device); }
    } cleanup{recorder, context};
    GuestTextureResource storage{};
    storage.baseAddress = target.stencilAddress + stencilBytes - 65536u;
    storage.width = 256u;
    storage.height = 1152u;
    storage.mipCount = storage.allocatedMipCount = 1u;
    storage.dimension = TextureDimension::k2D;
    storage.tileMode = TextureTileMode::kStandard64KB;
    storage.format = 22u;
    storage.dstSelX = 4u;
    storage.dstSelY = storage.dstSelZ = 0u;
    storage.dstSelW = 1u;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        image = StorageTexture::Create(context, *context.detiler, storage, 0u);
        const auto commands = recorder.Commands();
        recorder.Keep(image);
        const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0u, 1u, 0u, 1u};
        VkClearColorValue value{};
        value.uint32[0] = 0x5a5a5a5au;
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        context.Function<PFN_vkCmdClearColorImage>("vkCmdClearColorImage")(commands, image->Image(), VK_IMAGE_LAYOUT_GENERAL, &value, 1u, &range);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        image->MarkWholeWritten();
    }
    recorder.Sync();
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> past{{{target.stencilAddress + stencilBytes, storage.baseAddress + image->GuestBytes()}}};
    const auto view = DepthSurfaceView(context, target);
    Require(view != VK_NULL_HANDLE && DepthSurfaceAt(target.address), "the target next to a pending storage image has no attachment");
    Require(StorageTexture::AnyPendingOverlaps(past), "the storage units past the planes were stored by the import");
    NoteDepthSurfaceWrite(context, target);
    raster = std::make_unique<DepthRaster>(context, target, view, StencilUse{VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x20u}, false, false);
    raster->Run(recorder.Commands(), 0.25f);
    recorder.Sync();
    std::array<std::byte, 1> probe;
    AgcDriver::GuestMemory::Read(target.address, probe);
    const MultisampleTextureLayout depthLayout(TextureTileMode::kZ64KBX, 4u, samples, extent.width, extent.height, 1u, target.pipeBankXor);
    const MultisampleTextureLayout stencilLayout(TextureTileMode::kZ64KBX, 1u, samples, extent.width, extent.height, 1u, target.pipeBankXor);
    for (std::uint32_t y = 0u; y < extent.height; ++y) {
        for (std::uint32_t x = 0u; x < extent.width; ++x) {
            for (std::uint32_t sample = 0u; sample < samples; ++sample) {
                float published = 0.0f;
                std::memcpy(&published, memory.Data() + depthLayout.Offset(x, y, 0u, sample), 4u);
                Require(published == 0.25f + static_cast<float>(sample + 1u) / 16.0f && memory.Data()[depthBytes + stencilLayout.Offset(x, y, 0u, sample)] == std::byte{0x20}, "an owner next to pending storage units did not publish its sample at " + std::to_string(x) + "," + std::to_string(y) + " sample " + std::to_string(sample));
            }
        }
    }
    Require(StorageTexture::AnyPendingOverlaps(past), "the storage units past the planes were stored by the owner's publication");
    std::printf("Native depth owner next to pending storage units samples=%u: published while the units past its planes stay pending\n", samples);
}


enum class OtherIdentity { Published, KeptByReuse, HeldView, RoundTrip, StoredOver, PendingStorage };

void CheckOtherIdentity(Context context, std::uint32_t samples, OtherIdentity mode) {
    constexpr VkExtent2D first{120u, 68u}, second{208u, 117u};
    constexpr std::uint8_t reference = 0x21u, back = 0x31u;
    const auto planeBytes = [&](VkExtent2D extent, std::uint32_t texel) { return static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, texel, samples)); };
    const auto bytes = planeBytes(second, 4u) + planeBytes(second, 1u);
    TargetMemory memory(bytes, true);
    DepthTarget target{memory.Address(), memory.Address() + planeBytes(first, 4u), first, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0u, 0u, false, samples};
    target.depthSwizzle = 24u;
    target.pipeBankXor = samples == 2u ? 0u : 0x8c00u;
    auto bound = target;
    bound.extent = second;
    bound.stencilAddress = memory.Address() + planeBytes(second, 4u);
    Require(target.stencilAddress + planeBytes(first, 1u) <= bound.stencilAddress, "the other-identity fixture does not put the first stencil plane inside the second depth plane");
    const auto one = std::bit_cast<std::uint32_t>(1.0f);
    for (std::size_t offset = 0u; offset < planeBytes(first, 4u); offset += 4u) std::memcpy(memory.Data() + offset, &one, 4u);
    std::memset(memory.Data() + planeBytes(first, 4u), 0x5a, planeBytes(first, 1u));
    std::vector<std::byte> expected(memory.Data(), memory.Data() + bytes);
    const auto record = [&](const DepthTarget& drawn, float base, std::uint8_t value, bool perSample) {
        const MultisampleTextureLayout depthLayout(TextureTileMode::kZ64KBX, 4u, samples, drawn.extent.width, drawn.extent.height, 1u, drawn.pipeBankXor);
        const MultisampleTextureLayout stencilLayout(TextureTileMode::kZ64KBX, 1u, samples, drawn.extent.width, drawn.extent.height, 1u, drawn.pipeBankXor);
        const auto depthPlane = static_cast<std::size_t>(drawn.address - memory.Address());
        const auto stencilPlane = static_cast<std::size_t>(drawn.stencilAddress - memory.Address());
        for (std::uint32_t y = 0u; y < drawn.extent.height; ++y) {
            for (std::uint32_t x = 0u; x < drawn.extent.width; ++x) {
                for (std::uint32_t sample = 0u; sample < samples; ++sample) {
                    const float depth = base + static_cast<float>(sample + 1u) / 16.0f;
                    std::memcpy(expected.data() + depthPlane + depthLayout.Offset(x, y, 0u, sample), &depth, 4u);
                    expected[stencilPlane + stencilLayout.Offset(x, y, 0u, sample)] = static_cast<std::byte>(value + (perSample ? sample : 0u));
                }
            }
        }
    };
    const auto guestHolds = [&](const std::string& what) {
        for (std::size_t offset = 0u; offset < bytes; ++offset) {
            if (memory.Data()[offset] != expected[offset]) Require(false, what + " at byte " + std::to_string(offset));
        }
    };
    Recorder recorder(context);
    recorder.Activate();
    std::unique_ptr<DepthRaster> drawFirst, drawSecond, drawBack;
    std::shared_ptr<Texture> texture;
    std::shared_ptr<StorageTexture> image;
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); ClearMultisampleTargets(context.device); }
    } cleanup{recorder, context};
    auto words = DepthSampleWords(target);
    words[6] &= ~((1u << 19u) | (1u << 21u));
    const auto storeOver = [&] {
        GuestTextureResource storage{};
        storage.baseAddress = target.address;
        storage.width = 256u;
        storage.height = static_cast<std::uint32_t>(planeBytes(first, 4u) / 1024u);
        storage.mipCount = storage.allocatedMipCount = 1u;
        storage.dimension = TextureDimension::k2D;
        storage.tileMode = TextureTileMode::kLinear;
        storage.format = 22u;
        storage.dstSelX = 4u;
        storage.dstSelY = storage.dstSelZ = 0u;
        storage.dstSelW = 1u;
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        image = StorageTexture::Create(context, *context.detiler, storage, 0u);
        const auto commands = recorder.Commands();
        recorder.Keep(image);
        const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0u, 1u, 0u, 1u};
        VkClearColorValue value{};
        value.uint32[0] = 0x3c3c3c3cu;
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        context.Function<PFN_vkCmdClearColorImage>("vkCmdClearColorImage")(commands, image->Image(), VK_IMAGE_LAYOUT_GENERAL, &value, 1u, &range);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        image->MarkWholeWritten();
    };
    const auto view = DepthSurfaceView(context, target);
    Require(view != VK_NULL_HANDLE && DepthSurfaceAt(target.address), "the first identity over uniform planes was not imported");
    drawFirst = std::make_unique<DepthRaster>(context, target, view, StencilUse{VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x40u}, false, true);
    NoteDepthSurfaceWrite(context, target);
    drawFirst->Run(recorder.Commands(), 0.25f);
    recorder.Sync();
    record(target, 0.25f, 0x40u, true);
    const auto imported = DepthSurfacesSerial();
    if (mode == OtherIdentity::StoredOver || mode == OtherIdentity::PendingStorage) {
        storeOver();
        guestHolds("a storage image over the first identity's planes did not publish its samples");
    }
    if (mode == OtherIdentity::StoredOver) std::fill(expected.begin(), expected.begin() + static_cast<std::ptrdiff_t>(planeBytes(first, 4u)), std::byte{0x3c});
    if (mode == OtherIdentity::PendingStorage) {
        Require(DepthSurfaceView(context, target) == view, "the first identity was not kept under pending storage results");
        NoteDepthSurfaceWrite(context, target);
        drawFirst->Run(recorder.Commands(), 0.25f);
        recorder.Sync();
    }
    if (mode == OtherIdentity::Published) {
        std::array<std::byte, 1> probe;
        AgcDriver::GuestMemory::Read(target.stencilAddress, probe);
    }
    if (mode == OtherIdentity::KeptByReuse) RequireNoMultisampleTarget(target.stencilAddress, 4096u, "a vertex buffer read", DepthReadCause::Reuse);
    if (mode == OtherIdentity::Published || mode == OtherIdentity::KeptByReuse) {
        guestHolds("a read of the first identity did not publish its samples");
        Require(DepthSurfaceView(context, target) == view && DepthSurfacesSerial() == imported, "a read that took no guest byte retired the first identity");
    }
    if (mode == OtherIdentity::HeldView) {
        texture = DepthSurfaceTexture(context, words, DecodeTextureResource(words), VkComponentMapping{});
        Require(texture != nullptr && DepthSurfaceHolds(context, DecodeTextureResource(words), texture.get()), "the first identity was not sampled natively");
    }
    const auto released = DepthSurfacesReleased();
    if (mode == OtherIdentity::PendingStorage) {
        TargetRefuses([&] { DepthSurfaceViewWithStencilWriteIntent(context, bound, true, true, true, reference); }, "native multisample depth publication over pending storage image writes is not implemented");
        Require(DepthSurfaceAt(target.address) && DepthSurfaceView(context, target) == view && DepthSurfacesSerial() == imported, "a depth target of another identity whose owner's publication was refused retired the owner");
        std::printf("Native depth other identity samples=%u mode=%u: the owner's publication was refused and it stays resident\n", samples, static_cast<std::uint32_t>(mode));
        return;
    }
    const auto boundView = DepthSurfaceViewWithStencilWriteIntent(context, bound, true, true, true, reference);
    Require(boundView != VK_NULL_HANDLE && boundView != view && DepthSurfacesSerial() == imported + (mode == OtherIdentity::HeldView ? 1u : 2u) && DepthSurfaceAt(bound.address), "a depth target of another identity over a written owner's planes did not retire the owner and import");
    guestHolds("a depth target of another identity did not find the first identity's samples in guest memory");
    Require(DepthSurfacesReleased() == released + (mode == OtherIdentity::HeldView ? 0u : 1u), mode == OtherIdentity::HeldView ? "a retired owner whose sampled view is held was released" : "the owner of another identity was not retired and released");
    if (mode == OtherIdentity::HeldView) {
        Require(!DepthSurfaceHolds(context, DecodeTextureResource(words), texture.get()), "a retired owner still serves its held sampled view");
        const auto count = first.width * first.height * samples;
        Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
        {
            const Fetch fetch(context, *texture, output, FetchShader(first.width, first.height, samples, false, true));
            CommandBatch batch(context);
            fetch.Run(batch.Handle(), count);
            RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
            batch.SubmitAndWait();
        }
        output.Invalidate();
        for (std::uint32_t index = 0u; index < count; ++index) {
            float sampled = 0.0f;
            std::memcpy(&sampled, output.Bytes().data() + (index + 1u) * 16u, 4u);
            Require(sampled == 0.25f + static_cast<float>(index % samples + 1u) / 16.0f, "a held view of a retired owner does not hold its samples at element " + std::to_string(index));
        }
        texture.reset();
    }
    drawSecond = std::make_unique<DepthRaster>(context, bound, boundView, StencilUse{VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, reference}, false, false);
    NoteDepthSurfaceWrite(context, bound);
    drawSecond->Run(recorder.Commands(), 0.5f);
    recorder.Sync();
    record(bound, 0.5f, reference, false);
    if (mode == OtherIdentity::RoundTrip || mode == OtherIdentity::HeldView) {
        const auto serial = DepthSurfacesSerial();
        const auto backView = DepthSurfaceViewWithStencilWriteIntent(context, target, true, true, true, back);
        Require(backView != VK_NULL_HANDLE && backView != view && DepthSurfacesSerial() == serial + (mode == OtherIdentity::HeldView ? 3u : 2u) && DepthSurfaceAt(target.address), "the first identity bound again over the second's planes was not imported afresh");
        guestHolds("the first identity bound again did not find the second identity's samples in guest memory");
        drawBack = std::make_unique<DepthRaster>(context, target, backView, StencilUse{VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, back}, false, false);
        NoteDepthSurfaceWrite(context, target);
        drawBack->Run(recorder.Commands(), 0.375f);
        recorder.Sync();
        record(target, 0.375f, back, false);
        Require(DepthSurfacesReleased() == released + 2u, "the two retired identities were not released once no view held them");
    }
    RequireNoMultisampleTarget(memory.Address(), bytes, "a storage image access");
    guestHolds("the last identity over the shared planes did not publish its samples over them");
    std::printf("Native depth other identity samples=%u mode=%u: the owner of another identity retired, the new identity imported, drawn and published\n", samples, static_cast<std::uint32_t>(mode));
}

enum class ColourOver { DepthPlane, StencilPlane, Written, Unwritten, HeldView, StoredOver, PendingStorage, ColourOwner, Unpublishable, UnmappedTail };

void CheckColourOverOwner(Context context, std::uint32_t samples, ColourOver mode) {
    constexpr VkExtent2D extent{120u, 68u};
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, samples));
    const bool overStencil = mode == ColourOver::StencilPlane;
    ColorTarget color{};
    color.extent = color.surfaceExtent = extent;
    color.format = overStencil ? VK_FORMAT_R8_UNORM : VK_FORMAT_R32_SFLOAT;
    color.elementBytes = overStencil ? 1u : 4u;
    color.tileMode = ColorTileMode::RenderTarget;
    color.samples = samples;
    color.pipeBankXor = samples == 2u ? 0u : 0x8c00u;
    color.bytes = static_cast<std::size_t>(extent.width) * extent.height * color.elementBytes;
    if (mode == ColourOver::UnmappedTail) {
        color.extent = color.surfaceExtent = VkExtent2D{extent.width, extent.height * 2u};
        color.bytes *= 2u;
    }
    const auto colorBytes = static_cast<std::size_t>(MultisampledColorBytes(color));
    const auto colorOffset = overStencil ? depthBytes : std::size_t{0u};
    const auto bytes = std::max(depthBytes + stencilBytes, colorOffset + colorBytes);
    TargetMemory memory(bytes, true), metadata(65536u, true);
    color.address = color.surfaceAddress = memory.Address() + colorOffset;
    Recorder recorder(context);
    recorder.Activate();
    std::unique_ptr<DepthRaster> raster;
    std::shared_ptr<Texture> texture;
    std::shared_ptr<StorageTexture> image;
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); ClearMultisampleTargets(context.device); }
    } cleanup{recorder, context};
    if (mode == ColourOver::Unpublishable) {
        std::memset(metadata.Data(), 0, static_cast<std::size_t>(HtileMetadataBytes(extent)));
        DepthTarget plain{memory.Address(), 0u, extent, VK_FORMAT_D16_UNORM, 0.0f, 0u, metadata.Address(), false, samples};
        plain.depthSwizzle = 24u;
        plain.pipeBankXor = color.pipeBankXor;
        plain.iterate256 = plain.htilePipeAligned = plain.htileDepthOnly = true;
        const auto view = DepthSurfaceView(context, plain);
        Require(view != VK_NULL_HANDLE && ResidentDepthGuardOverlaps_nid_no_patch(color.address, colorBytes), "the D16 owner under the colour target has no resident depth guard");
        NoteDepthSurfaceWrite(context, plain);
        const auto serial = DepthSurfacesSerial();
        const std::vector<std::byte> before(memory.Data(), memory.Data() + bytes);
        TargetRefuses([&] { PrepareMultisampleTargetForDraw_nid_no_patch(context, color); }, "sample-preserving guest publication of native multisample depth is not implemented for this owner");
        Require(DepthSurfaceAt(plain.address) && DepthSurfaceView(context, plain) == view && DepthSurfacesSerial() == serial && !MultisampleColorTargetOver(color.address, colorBytes) && std::equal(before.begin(), before.end(), memory.Data()), "a colour import refused over a written D32 owner retired it, imported or changed guest memory");
        std::printf("Native depth under an initial colour import samples=%u mode=%u: a written D16 owner the publication cannot handle refuses the import and stays resident\n", samples, static_cast<std::uint32_t>(mode));
        return;
    }
    DepthTarget target{memory.Address(), memory.Address() + depthBytes, extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0u, 0u, false, samples};
    target.depthSwizzle = 24u;
    target.pipeBankXor = color.pipeBankXor;
    const auto one = std::bit_cast<std::uint32_t>(1.0f);
    for (std::size_t offset = 0u; offset < depthBytes; offset += 4u) std::memcpy(memory.Data() + offset, &one, 4u);
    std::memset(memory.Data() + depthBytes, 0x5a, stencilBytes);
    std::vector<std::byte> expected(memory.Data(), memory.Data() + bytes);
    const auto guestHolds = [&](const std::string& what) {
        for (std::size_t offset = 0u; offset < bytes; ++offset) {
            if (memory.Data()[offset] != expected[offset]) Require(false, what + " at byte " + std::to_string(offset));
        }
    };
    auto words = DepthSampleWords(target);
    words[6] &= ~((1u << 19u) | (1u << 21u));
    const auto view = DepthSurfaceView(context, target);
    Require(view != VK_NULL_HANDLE && DepthSurfaceAt(target.address), "the native depth owner over uniform planes was not imported");
    if (mode != ColourOver::Unwritten) {
        raster = std::make_unique<DepthRaster>(context, target, view, StencilUse{VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x40u}, false, true);
        NoteDepthSurfaceWrite(context, target);
        raster->Run(recorder.Commands(), 0.25f);
        recorder.Sync();
        const MultisampleTextureLayout depthLayout(TextureTileMode::kZ64KBX, 4u, samples, extent.width, extent.height, 1u, target.pipeBankXor);
        const MultisampleTextureLayout stencilLayout(TextureTileMode::kZ64KBX, 1u, samples, extent.width, extent.height, 1u, target.pipeBankXor);
        for (std::uint32_t y = 0u; y < extent.height; ++y) {
            for (std::uint32_t x = 0u; x < extent.width; ++x) {
                for (std::uint32_t sample = 0u; sample < samples; ++sample) {
                    const float depth = 0.25f + static_cast<float>(sample + 1u) / 16.0f;
                    std::memcpy(expected.data() + depthLayout.Offset(x, y, 0u, sample), &depth, 4u);
                    expected[depthBytes + stencilLayout.Offset(x, y, 0u, sample)] = static_cast<std::byte>(0x40u + sample);
                }
            }
        }
    }
    const auto serial = DepthSurfacesSerial();
    if (mode == ColourOver::StoredOver || mode == ColourOver::PendingStorage) {
        GuestTextureResource storage{};
        storage.baseAddress = target.address;
        storage.width = 256u;
        storage.height = static_cast<std::uint32_t>(depthBytes / 1024u);
        storage.mipCount = storage.allocatedMipCount = 1u;
        storage.dimension = TextureDimension::k2D;
        storage.tileMode = TextureTileMode::kLinear;
        storage.format = 22u;
        storage.dstSelX = 4u;
        storage.dstSelY = storage.dstSelZ = 0u;
        storage.dstSelW = 1u;
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            image = StorageTexture::Create(context, *context.detiler, storage, 0u);
            const auto commands = recorder.Commands();
            recorder.Keep(image);
            const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0u, 1u, 0u, 1u};
            VkClearColorValue value{};
            value.uint32[0] = 0x3c3c3c3cu;
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
            context.Function<PFN_vkCmdClearColorImage>("vkCmdClearColorImage")(commands, image->Image(), VK_IMAGE_LAYOUT_GENERAL, &value, 1u, &range);
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
            image->MarkWholeWritten();
        }
        guestHolds("a storage image over the owner's depth plane did not publish its samples");
    }
    if (mode == ColourOver::StoredOver) std::fill(expected.begin(), expected.begin() + static_cast<std::ptrdiff_t>(depthBytes), std::byte{0x3c});
    if (mode == ColourOver::PendingStorage) {
        Require(DepthSurfaceView(context, target) == view, "the owner was not kept under pending storage results");
        NoteDepthSurfaceWrite(context, target);
        raster->Run(recorder.Commands(), 0.25f);
        recorder.Sync();
        TargetRefuses([&] { PrepareMultisampleTargetForDraw_nid_no_patch(context, color); }, "native multisample depth publication over pending storage image writes is not implemented");
        Require(DepthSurfaceAt(target.address) && DepthSurfaceView(context, target) == view && DepthSurfacesSerial() == serial && !MultisampleColorTargetOver(color.address, colorBytes), "a colour import whose depth owner's publication was refused retired the owner or imported");
        std::printf("Native depth under an initial colour import samples=%u mode=%u: the owner's publication was refused and it stays resident\n", samples, static_cast<std::uint32_t>(mode));
        return;
    }
    if (mode == ColourOver::DepthPlane || mode == ColourOver::StencilPlane || mode == ColourOver::HeldView || mode == ColourOver::ColourOwner || mode == ColourOver::UnmappedTail) {
        std::array<std::byte, 1> probe;
        AgcDriver::GuestMemory::Read(target.stencilAddress, probe);
        guestHolds("a CPU read did not publish the owner's samples");
        Require(DepthSurfaceView(context, target) == view && DepthSurfacesSerial() == serial, "a CPU read that took no guest byte retired the owner");
    }
    if (mode == ColourOver::HeldView) {
        texture = DepthSurfaceTexture(context, words, DecodeTextureResource(words), VkComponentMapping{});
        Require(texture != nullptr && DepthSurfaceHolds(context, DecodeTextureResource(words), texture.get()), "the owner was not sampled natively");
    }
    if (mode == ColourOver::ColourOwner) {
        auto other = color;
        other.format = VK_FORMAT_R16G16_SFLOAT;
        MultisampleTargetView(context, other);
        TargetRefuses([&] { PrepareMultisampleTargetForDraw_nid_no_patch(context, color); }, "initial multisample color contents overlap another native owner");
        Require(DepthSurfaceAt(target.address) && ResidentDepthGuardOverlaps_nid_no_patch(target.address, depthBytes) && DepthSurfacesSerial() == serial, "a colour import refused over another colour owner retired the depth owner");
        guestHolds("a colour import refused over another colour owner changed guest memory");
        std::printf("Native depth under an initial colour import samples=%u mode=%u: another colour owner refuses the import before the depth owner is touched\n", samples, static_cast<std::uint32_t>(mode));
        return;
    }
    if (mode == ColourOver::UnmappedTail) {
        const auto mapped = (depthBytes + stencilBytes + 65535u) & ~std::size_t{65535u};
        Require(mapped < colorBytes, "the colour footprint does not run past the owner's planes");
        struct ProtectedTail {
            std::vector<std::pair<void*, std::size_t>> ranges;
            ~ProtectedTail() {
                for (const auto& [pointer, size] : ranges) {
#ifdef _WIN32
                    DWORD previous = 0u;
                    Require(VirtualProtect(pointer, size, PAGE_READWRITE, &previous) != 0, "cannot restore the colour footprint's tail");
#else
                    Require(mprotect(pointer, size, PROT_READ | PROT_WRITE) == 0, "cannot restore the colour footprint's tail");
#endif
                }
            }
        } tail;
        {
            GuestAllocations::Mutation mutation;
            mutation.Unmap(memory.Data() + mapped, colorBytes - mapped, [&](const void* pointer, std::size_t size, const void*, bool) {
#ifdef _WIN32
                DWORD previous = 0u;
                Require(VirtualProtect(const_cast<void*>(pointer), size, PAGE_NOACCESS, &previous) != 0, "cannot protect the colour footprint's tail");
#else
                Require(mprotect(const_cast<void*>(pointer), size, PROT_NONE) == 0, "cannot protect the colour footprint's tail");
#endif
                tail.ranges.emplace_back(const_cast<void*>(pointer), size);
            });
            Require(!mutation.Overlaps(memory.Data() + mapped, colorBytes - mapped), "the colour footprint's tail is still mapped");
        }
        Require(DepthSurfaceAt(target.address), "unmapping the colour footprint's tail retired the depth owner");
        TargetRefuses([&] { PrepareMultisampleTargetForDraw_nid_no_patch(context, color); }, "initial multisample color contents are not fully mapped");
        Require(DepthSurfaceAt(target.address) && ResidentDepthGuardOverlaps_nid_no_patch(target.address, depthBytes) && DepthSurfaceView(context, target) == view && DepthSurfacesSerial() == serial && !MultisampleColorTargetOver(color.address, colorBytes), "a colour import refused over an unmapped tail retired the kept depth owner or imported");
        Require(std::equal(expected.begin(), expected.begin() + static_cast<std::ptrdiff_t>(mapped), memory.Data()), "a colour import refused over an unmapped tail changed guest memory");
        std::printf("Native depth under an initial colour import samples=%u mode=%u: a footprint running into unmapped memory refuses the import before the kept depth owner is touched\n", samples, static_cast<std::uint32_t>(mode));
        return;
    }
    const auto released = DepthSurfacesReleased();
    PrepareMultisampleTargetForDraw_nid_no_patch(context, color);
    Require(!DepthSurfaceAt(target.address) && !ResidentDepthGuardOverlaps_nid_no_patch(memory.Address(), bytes), "an initial multisampled colour import over a native depth owner left it resident");
    Require(MultisampleColorTargetOver(color.address, colorBytes).has_value(), "an initial multisampled colour import over a native depth owner created no colour target");
    guestHolds(mode == ColourOver::Written ? "an initial colour import did not publish the written owner's samples first" : "an initial colour import changed the owner's guest bytes");
    const std::vector<std::byte> guest(memory.Data() + colorOffset, memory.Data() + colorOffset + colorBytes);
    const auto colorView = MultisampleTargetView(context, color);
    recorder.Sync();
    const auto fetchSamples = [&](VkImageView source, VkImageLayout layout) {
        const auto count = extent.width * extent.height * samples;
        Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
        {
            const std::array<VkDescriptorImageInfo, 1> images{{{VK_NULL_HANDLE, source, layout}}};
            const Fetch fetch(context, images, output, FetchShader(extent.width, extent.height, samples, false, true));
            CommandBatch batch(context);
            fetch.Run(batch.Handle(), count);
            RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
            batch.SubmitAndWait();
        }
        output.Invalidate();
        std::vector<float> values(count);
        for (std::uint32_t index = 0u; index < count; ++index) std::memcpy(&values[index], output.Bytes().data() + (index + 1u) * 16u, 4u);
        return values;
    };
    const auto colored = fetchSamples(colorView, VK_IMAGE_LAYOUT_GENERAL);
    const MultisampleTextureLayout colorLayout(TextureTileMode::kR64KBX, color.elementBytes, samples, extent.width, extent.height, 1u, color.pipeBankXor);
    for (std::uint32_t index = 0u; index < colored.size(); ++index) {
        const auto sample = index % samples;
        const auto x = index / samples % extent.width;
        const auto y = index / samples / extent.width;
        const auto offset = colorLayout.Offset(x, y, 0u, sample);
        std::uint32_t word = 0u;
        std::memcpy(&word, guest.data() + offset, color.elementBytes);
        const bool held = overStencil ? std::lround(colored[index] * 255.0f) == static_cast<long>(word) : std::bit_cast<std::uint32_t>(colored[index]) == word;
        if (!held) Require(false, "an initial colour import over a retired depth owner does not hold the guest's bytes at " + std::to_string(x) + "," + std::to_string(y) + " sample " + std::to_string(sample));
    }
    if (mode == ColourOver::HeldView) {
        Require(DepthSurfacesReleased() == released && !DepthSurfaceHolds(context, DecodeTextureResource(words), texture.get()), "a retired owner whose sampled view is held was released or still serves the view");
        const auto held = fetchSamples(texture->View(), texture->Layout());
        for (std::uint32_t index = 0u; index < held.size(); ++index) Require(held[index] == 0.25f + static_cast<float>(index % samples + 1u) / 16.0f, "a held view of a retired owner does not hold its samples at element " + std::to_string(index));
        texture.reset();
    }
    constexpr VkExtent2D spareExtent{16u, 16u};
    const auto spareDepth = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(spareExtent, 4u, samples));
    const auto spareStencil = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(spareExtent, 1u, samples));
    TargetMemory spare(spareDepth + spareStencil, true);
    for (std::size_t offset = 0u; offset < spareDepth; offset += 4u) std::memcpy(spare.Data() + offset, &one, 4u);
    std::memset(spare.Data() + spareDepth, 0x5a, spareStencil);
    DepthTarget unrelated{spare.Address(), spare.Address() + spareDepth, spareExtent, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0u, 0u, false, samples};
    unrelated.depthSwizzle = 24u;
    Require(DepthSurfaceView(context, unrelated) != VK_NULL_HANDLE && DepthSurfacesReleased() == released + 1u, "the owner retired by an initial colour import was not released at the next depth creation");
    std::printf("Native depth under an initial colour import samples=%u mode=%u: the owner published and retired, the colour target imported its bytes from guest memory\n", samples, static_cast<std::uint32_t>(mode));
}

void CheckUniformPlaneAliasedDepth(Context context, std::uint32_t samples) {
    constexpr VkExtent2D extent{5u, 3u};
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, samples));
    TargetMemory memory(depthBytes), stencil(stencilBytes);
    DepthTarget target{memory.Address(), stencil.Address(), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 0.0f, 0u, 0u, false, samples};
    target.depthSwizzle = 24u;
    ColorTarget color{};
    color.address = color.surfaceAddress = memory.Address();
    color.extent = color.surfaceExtent = extent;
    color.format = VK_FORMAT_R32_SFLOAT;
    color.elementBytes = 4u;
    color.tileMode = ColorTileMode::RenderTarget;
    color.samples = samples;
    color.bytes = static_cast<std::size_t>(extent.width) * extent.height * 4u;
    Recorder recorder(context);
    recorder.Activate();
    const auto clear = [&] {
        recorder.Sync();
        ClearCachedTextures(context.device);
        ClearDepthSurfaces(context.device);
        ClearMultisampleTargets(context.device);
    };
    struct Cleanup {
        decltype(clear)& action;
        ~Cleanup() { action(); }
    } cleanup{clear};
    const auto fill = [&](float depth, std::uint32_t pattern) {
        const auto word = std::bit_cast<std::uint32_t>(depth);
        for (std::size_t offset = 0u; offset < depthBytes; offset += 4u) std::memcpy(memory.Data() + offset, &word, 4u);
        std::memset(stencil.Data(), 0x5a, stencilBytes);
        Require(MultisampleTargetView(context, color) != VK_NULL_HANDLE, "the colour target over the uniform depth plane has no attachment");
        Require(MultisampledColorFillAbsorbs(color.address, depthBytes, pattern), "the colour target over the uniform depth plane did not absorb its fill");
        NoteColorMetadataFill(color.address, depthBytes, pattern);
    };
    const auto words = DepthSampleWords(target);
    const auto sample = [&](float expected) {
        Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE, "a uniform depth plane aliased by a colour target has no attachment view");
        auto texture = CachedSampledTexture(context, words);
        Require(texture != nullptr, "a uniform depth plane aliased by a cleared colour target was not imported");
        recorder.Sync();
        const auto count = extent.width * extent.height * samples;
        Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        const Fetch fetch(context, *texture, output, FetchShader(extent.width, extent.height, samples, false, true));
        CommandBatch batch(context);
        fetch.Run(batch.Handle(), count);
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
        output.Invalidate();
        for (std::uint32_t index = 0u; index < count; ++index) {
            std::array<float, 4> sampled{};
            std::memcpy(sampled.data(), output.Bytes().data() + (index + 1u) * 16u, 16u);
            Require(sampled == std::array<float, 4>{expected, 0.0f, 0.0f, 1.0f}, "a uniform depth plane aliased by a colour target did not take the colour clear");
        }
        Require(std::all_of(stencil.Data(), stencil.Data() + stencilBytes, [](auto value) { return value == std::byte{0x5a}; }), "a uniform depth plane aliased by a colour target wrote its guest stencil plane");
        texture.reset();
    };
    fill(0.5f, 0u);
    sample(0.0f);
    clear();
    fill(0.25f, std::bit_cast<std::uint32_t>(1.0f));
    sample(1.0f);
    clear();
    fill(0.0f, std::bit_cast<std::uint32_t>(2.0f));
    Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE, "a refused aliased uniform depth plane has no attachment view");
    TargetRefuses([&] { CachedSampledTexture(context, words); }, depthAliasRefusal);
    std::printf("Native D32S8 without HTILE, samples=%u: uniform depth aliased by an R32F colour target took its clear and refused an out-of-range one\n", samples);
}


void CheckHtileAliasedDepth(Context context, std::uint32_t samples) {
    constexpr VkExtent2D extent{5u, 3u};
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, samples));
    const auto metadataBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    TargetMemory memory(depthBytes), stencil(stencilBytes), metadata(65536u);
    DepthTarget target{memory.Address(), stencil.Address(), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 0.0f, 0u, metadata.Address(), false, samples};
    target.depthSwizzle = 24u;
    target.iterate256 = target.htilePipeAligned = true;
    target.htileDepthOnly = true;
    target.clearStencil = 0x5a;
    ColorTarget color{};
    color.address = color.surfaceAddress = memory.Address();
    color.extent = color.surfaceExtent = extent;
    color.format = VK_FORMAT_R32_SFLOAT;
    color.elementBytes = 4u;
    color.tileMode = ColorTileMode::RenderTarget;
    color.samples = samples;
    color.bytes = static_cast<std::size_t>(extent.width) * extent.height * 4u;
    Recorder recorder(context);
    recorder.Activate();
    const auto clear = [&] {
        recorder.Sync();
        ClearCachedTextures(context.device);
        ClearDepthSurfaces(context.device);
        ClearMultisampleTargets(context.device);
    };
    struct Cleanup {
        decltype(clear)& action;
        ~Cleanup() { action(); }
    } cleanup{clear};
    const auto fill = [&](float depth, std::uint32_t pattern, std::uint32_t htileWord = 0u) {
        const auto word = std::bit_cast<std::uint32_t>(depth);
        for (std::size_t offset = 0u; offset < depthBytes; offset += 4u) std::memcpy(memory.Data() + offset, &word, 4u);
        std::memset(stencil.Data(), 0x5a, stencilBytes);
        for (std::size_t offset = 0u; offset < metadataBytes; offset += 4u) std::memcpy(metadata.Data() + offset, &htileWord, 4u);
        Require(MultisampleTargetView(context, color) != VK_NULL_HANDLE, "the colour target over the HTILE depth plane has no attachment");
        Require(MultisampledColorFillAbsorbs(color.address, depthBytes, pattern), "the colour target over the HTILE depth plane did not absorb its fill");
        NoteColorMetadataFill(color.address, depthBytes, pattern);
    };
    const auto words = DepthSampleWords(target);
    const auto sample = [&](float expected, bool checkStencil = true) {
        Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE, "an HTILE depth plane aliased by a colour target has no attachment view");
        auto texture = CachedSampledTexture(context, words);
        Require(texture != nullptr, "an HTILE depth plane aliased by a cleared colour target was not imported");
        recorder.Sync();
        const auto count = extent.width * extent.height * samples;
        Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        const Fetch fetch(context, *texture, output, FetchShader(extent.width, extent.height, samples, false, true));
        CommandBatch batch(context);
        fetch.Run(batch.Handle(), count);
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
        output.Invalidate();
        for (std::uint32_t index = 0u; index < count; ++index) {
            std::array<float, 4> sampled{};
            std::memcpy(sampled.data(), output.Bytes().data() + (index + 1u) * 16u, 16u);
            Require(sampled == std::array<float, 4>{expected, 0.0f, 0.0f, 1.0f}, "an HTILE depth plane aliased by a colour target did not take the colour clear");
        }
        if (checkStencil) Require(std::all_of(stencil.Data(), stencil.Data() + stencilBytes, [](auto value) { return value == std::byte{0x5a}; }), "an HTILE depth plane aliased by a colour target wrote its guest stencil plane");
        texture.reset();
    };
    fill(0.5f, 0u);
    sample(0.0f);
    clear();
    fill(0.25f, std::bit_cast<std::uint32_t>(1.0f), 0xfffffff0u);
    sample(1.0f);
    clear();
    fill(0.25f, std::bit_cast<std::uint32_t>(1.0f));
    sample(0.0f);
    clear();
    fill(0.5f, 0u);
    Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE, "the unstored stencil fill fixture has no depth attachment");
    NoteDepthMetadataFill(target.stencilAddress, stencilBytes, 0x33333333u);
    TargetRefuses([&] { CachedSampledTexture(context, words); }, "native multisample stencil plane fill has no complete tracked store");
    clear();
    fill(0.5f, 0u);
    Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE, "the stored stencil fill fixture has no depth attachment");
    NoteDepthMetadataFill(target.stencilAddress, stencilBytes, 0x33333333u);
    AgcDriver::GuestMemory::StoreOwnBytes(target.stencilAddress, stencilBytes, [&] { std::memset(stencil.Data(), 0x33, stencilBytes); });
    sample(0.0f, false);
    std::printf("Native D32S8 with HTILE, samples=%u: a depth plane aliased by an R32F colour target took a matching clear, read DB_DEPTH_CLEAR under a different fill, kept a depth alias separate from a stored stencil fill and refused an unstored one\n", samples);
}


void CheckStoredRepeatFill(Context context, std::uint32_t samples) {
    constexpr VkExtent2D extent{5u, 3u};
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, samples));
    const auto metadataBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    TargetMemory memory(depthBytes), stencil(stencilBytes), metadata(65536u);
    std::memset(memory.Data(), 0, depthBytes);
    std::memset(stencil.Data(), 0, stencilBytes);
    std::memset(metadata.Data(), 0, metadataBytes);
    DepthTarget target{memory.Address(), stencil.Address(), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 0.0f, 0u, metadata.Address(), false, samples};
    target.depthSwizzle = 24u;
    target.iterate256 = target.htilePipeAligned = true;
    target.htileDepthOnly = true;
    Recorder recorder(context);
    recorder.Activate();
    const auto clear = [&] {
        recorder.Sync();
        ClearCachedTextures(context.device);
        ClearDepthSurfaces(context.device);
    };
    struct Cleanup {
        decltype(clear)& action;
        ~Cleanup() { action(); }
    } cleanup{clear};
    const auto words = DepthSampleWords(target);
    const auto store = [&](std::uint32_t word, std::size_t bytes) {
        AgcDriver::GuestMemory::StoreOwnBytes(target.htileAddress, bytes, [&] {
            for (std::size_t offset = 0u; offset + 4u <= bytes; offset += 4u) std::memcpy(metadata.Data() + offset, &word, 4u);
        });
    };
    const auto sample = [&](float expected, std::uint64_t pendingFill = 0u) {
        Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE, "a native HTILE depth target with a repeated fill has no attachment view");
        auto texture = CachedSampledTexture(context, words);
        Require(texture != nullptr, "a native HTILE depth target with a repeated fill was not imported");
        if (pendingFill != 0u) {
            Require(CachedSampledTexture(context, words) == texture, "sampling again after a recorded fill did not keep the native attachment");
            Require(recorder.OpenWriteOverlaps(pendingFill, 4u), "sampling a recorded fill submitted its previously queued write");
        }
        recorder.Sync();
        const auto count = extent.width * extent.height * samples;
        Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        const Fetch fetch(context, *texture, output, FetchShader(extent.width, extent.height, samples, false, true));
        CommandBatch batch(context);
        fetch.Run(batch.Handle(), count);
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
        output.Invalidate();
        for (std::uint32_t index = 0u; index < count; ++index) {
            std::array<float, 4> sampled{};
            std::memcpy(sampled.data(), output.Bytes().data() + (index + 1u) * 16u, 16u);
            Require(sampled == std::array<float, 4>{expected, 0.0f, 0.0f, 1.0f}, "a repeated native HTILE fill lost the depth clear");
        }
        texture.reset();
    };
    const auto reset = [&](float expected) {
        clear();
        std::memset(metadata.Data(), 0, metadataBytes);
        target.clearDepth = expected;
        sample(expected);
    };
    sample(0.0f);
    const std::uint32_t one = 0xfffffff0u;
    target.clearDepth = 1.0f;
    NoteDepthMetadataFill(target.htileAddress, metadataBytes, one);
    store(one, metadataBytes);
    NoteDepthMetadataFill(target.htileAddress, metadataBytes, one);
    sample(1.0f);

    reset(0.0f);
    NoteDepthMetadataFill(target.htileAddress, metadataBytes, 0u);
    NoteDepthMetadataFill(target.htileAddress, metadataBytes, 0u);
    TargetRefuses([&] { CachedSampledTexture(context, words); }, "native multisample depth clear has no complete tracked HTILE store");

    reset(0.0f);
    target.clearDepth = 1.0f;
    NoteDepthMetadataFill(target.htileAddress, metadataBytes, one);
    store(one, 4u);
    NoteDepthMetadataFill(target.htileAddress, metadataBytes, one);
    TargetRefuses([&] { CachedSampledTexture(context, words); }, "native multisample depth clear has no complete tracked HTILE store");

    reset(0.0f);
    target.clearDepth = 1.0f;
    {
        const auto view = DepthSurfaceView(context, target);
        Require(view != VK_NULL_HANDLE, "the repeated fill fixture after a draw has no attachment view");
        DepthRaster raster(context, target, view);
        CommandBatch batch(context);
        raster.Run(batch.Handle(), 0.0f);
        batch.SubmitAndWait();
        recorder.Sync();
    }
    NoteDepthMetadataFill(target.htileAddress, metadataBytes, one);
    store(one, metadataBytes);
    NoteDepthMetadataFill(target.htileAddress, metadataBytes, one);
    sample(1.0f);

    reset(0.0f);
    target.clearDepth = 1.0f;
    NoteDepthMetadataFill(target.htileAddress, metadataBytes, 0u);
    NoteDepthMetadataFill(target.htileAddress, metadataBytes, one);
    store(one, metadataBytes);
    sample(1.0f);

    reset(0.0f);
    target.clearDepth = 1.0f;
    QueueTargetWordFill(context, recorder, target.htileAddress, metadataBytes, one);
    NoteDepthMetadataFill(target.htileAddress, metadataBytes, one);
    QueueTargetWordFill(context, recorder, target.htileAddress, metadataBytes, one);
    NoteDepthMetadataFill(target.htileAddress, metadataBytes, one);
    sample(1.0f, target.htileAddress);

    reset(0.0f);
    QueueTargetWordFill(context, recorder, stencil.Address(), stencilBytes, 0u);
    NoteDepthMetadataFill(stencil.Address(), stencilBytes, 0u);
    QueueTargetWordFill(context, recorder, stencil.Address(), stencilBytes, 0u);
    NoteDepthMetadataFill(stencil.Address(), stencilBytes, 0u);
    sample(0.0f, stencil.Address());
    std::printf("Native D32S8 with HTILE, samples=%u: a stored whole-HTILE fill was accepted, an unstored or partially stored one was refused, a stored refill after a draw was accepted, a superseding fill was applied and repeated recorded HTILE and stencil fills were consumed before a sync\n", samples);
}

void CheckElidedFillOverArmedClear(Context context, std::uint32_t samples) {
    constexpr VkExtent2D extent{5u, 3u};
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    const auto metadataBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    TargetMemory memory(depthBytes), metadata(65536u);
    std::memset(memory.Data(), 0, depthBytes);
    const std::uint32_t pattern = 0xfffffff0u;
    for (std::size_t offset = 0u; offset + 4u <= metadataBytes; offset += 4u) std::memcpy(metadata.Data() + offset, &pattern, 4u);
    DepthTarget target{memory.Address(), 0u, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0u, metadata.Address(), false, samples};
    target.depthSwizzle = 24u;
    target.iterate256 = target.htilePipeAligned = target.htileDepthOnly = true;
    Recorder recorder(context);
    recorder.Activate();
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); }
    } cleanup{recorder, context};
    const auto words = DepthSampleWords(target);
    Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE, "the elided fill over an armed clear fixture has no attachment view");
    auto texture = CachedSampledTexture(context, words);
    Require(texture != nullptr, "the elided fill over an armed clear fixture was not imported");
    recorder.Sync();
    Require(NoteHtileDepthClear(target.htileAddress, metadataBytes, metadataBytes), "a native HTILE clear dispatch over a stored plane was not noted");
    ArmHtileDepthClear(target.htileAddress, metadataBytes);
    recorder.NotePendingWrite(target.htileAddress, metadataBytes);
    CompleteHtileDepthClear(HtileClearDispatch{}, target.htileAddress, metadataBytes);
    QueueTargetWordFill(context, recorder, target.htileAddress, metadataBytes, pattern);
    NoteDepthMetadataFill(target.htileAddress, metadataBytes, pattern);
    Require(CachedSampledTexture(context, words) != nullptr, "a recorded fill over an armed native HTILE clear dispatch was not consumed");
    recorder.Sync();
    Require(NoteHtileDepthClear(target.htileAddress, metadataBytes, metadataBytes), "a second native HTILE clear dispatch was not noted");
    ArmHtileDepthClear(target.htileAddress, metadataBytes);
    recorder.NotePendingWrite(target.htileAddress, metadataBytes);
    CompleteHtileDepthClear(HtileClearDispatch{}, target.htileAddress, metadataBytes);
    NoteDepthMetadataFill(target.htileAddress, metadataBytes, pattern);
    TargetRefuses([&] { CachedSampledTexture(context, words); }, "external GPU writes over native multisample depth are not implemented");
    std::printf("Native D32 with HTILE, samples=%u: a recorded fill superseded an armed clear dispatch while an elided fill kept its pending-write refusal\n", samples);
}

int CheckD32ClearPublication() {
    std::unique_ptr<Device> device;
    try { device = std::make_unique<Device>(false, true); }
    catch (const std::exception& error) {
        if (std::getenv("ANYPS5_REQUIRE_VULKAN") != nullptr) throw;
        std::printf("skipped, no usable Vulkan device: %s\n", error.what());
        return VulkanTestSkipped;
    }
    const auto context = device->GetContext();
    TextureDetiler detiler(context);
    auto publishing = context;
    publishing.detiler = &detiler;
    std::unique_lock lock(AgcDriver::GuestMemory::GpuMutex());
    constexpr VkExtent2D extent{129u, 3u};
    const auto metadataBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    enum class ClearConsumer { CpuRead, DepthAttachment, ColorTarget, SingleSampleRead };
    std::uint32_t vrsEncoding = 0u;
    const auto runD32 = [&](std::uint32_t samples, bool depthOnly, float clearDepth, bool queuedFill, bool htileDispatch, ClearConsumer consumer) {
        const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
        TargetMemory memory(depthBytes, true), metadata(65536u, true);
        std::memset(memory.Data(), 0xa5, depthBytes);
        std::memset(metadata.Data(), 0, metadataBytes);
        DepthTarget target{memory.Address(), 0u, extent, VK_FORMAT_D32_SFLOAT, 0.0f, 0u, metadata.Address(), false, samples};
        target.depthSwizzle = 24u;
        target.pipeBankXor = samples == 2u ? 0u : 0x8c00u;
        target.iterate256 = samples != 8u;
        target.htilePipeAligned = true;
        target.htileDepthOnly = depthOnly;
        target.htileVrsEncoding = vrsEncoding;
        const MultisampleTextureLayout depthLayout(TextureTileMode::kZ64KBX, 4u, samples, extent.width, extent.height, 1u, target.pipeBankXor);
        std::vector<bool> sampleMask(depthBytes, false);
        for (std::uint32_t y = 0u; y < extent.height; ++y) {
            for (std::uint32_t x = 0u; x < extent.width; ++x) {
                for (std::uint32_t sample = 0u; sample < samples; ++sample) {
                    const auto offset = depthLayout.Offset(x, y, 0u, sample);
                    for (std::size_t b = 0u; b < 4u; ++b) sampleMask[offset + b] = true;
                }
            }
        }
        Recorder recorder(publishing);
        recorder.Activate();
        std::unique_ptr<DepthRaster> raster;
        struct Cleanup {
            Recorder& recorder;
            Context context;
            ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); ClearMultisampleTargets(context.device); }
        } cleanup{recorder, publishing};
        const auto view = DepthSurfaceView(publishing, target);
        Require(view != VK_NULL_HANDLE, "D32 clear publication fixture failed to create native attachment view");
        NoteDepthSurfaceWrite(publishing, target);
        raster = std::make_unique<DepthRaster>(publishing, target, view, StencilUse{}, false, true);
        raster->Run(recorder.Commands(), 0.25f);
        if (clearDepth != 0.0f) {
            target.clearDepth = clearDepth;
            Require(DepthSurfaceView(publishing, target) == view, "updating D32 clearDepth replaced its native attachment");
        }
        const std::uint32_t extraHtileBits = ((!depthOnly && clearDepth == 1.0f) ? 0x330u : 0u) | ((!depthOnly && vrsEncoding == 1u) ? 0xc00u : 0u);
        const std::uint32_t word = (clearDepth == 0.0f ? 0u : (depthOnly ? 0xfffffff0u : 0xfffc0000u)) | extraHtileBits;
        if (htileDispatch) {
            Require(NoteHtileDepthClear(target.htileAddress, metadataBytes, metadataBytes), "D32 HTILE mask clear dispatch was not accepted as completion candidate");
            ArmHtileDepthClear(target.htileAddress, metadataBytes);
            const auto dispatch = std::make_shared<HtileClearDispatch>();
            QueueHtileDepthClear(*dispatch, target.htileAddress, metadataBytes);
            recorder.OnComplete([dispatch, &target, &metadata, metadataBytes, word] {
                CompleteHtileDepthClear(*dispatch, target.htileAddress, metadataBytes);
                AgcDriver::GuestMemory::StoreOwnBytes(target.htileAddress, metadataBytes, [&] {
                    for (std::size_t off = 0u; off < metadataBytes; off += 4u) std::memcpy(metadata.Data() + off, &word, 4u);
                });
            });
            recorder.OnDiscard([dispatch, &target, metadataBytes] { DiscardHtileDepthClear(*dispatch, target.htileAddress, metadataBytes); });
            recorder.NotePendingWrite(target.htileAddress, metadataBytes);
        } else {
            NoteDepthMetadataFill(target.htileAddress, metadataBytes, word);
            if (queuedFill) QueueTargetWordFill(publishing, recorder, target.htileAddress, metadataBytes, word);
            else {
                AgcDriver::GuestMemory::StoreOwnBytes(target.htileAddress, metadataBytes, [&] {
                    for (std::size_t off = 0u; off < metadataBytes; off += 4u) std::memcpy(metadata.Data() + off, &word, 4u);
                });
            }
        }
        if (consumer == ClearConsumer::CpuRead) {
            std::array<std::byte, 1> probe{};
            AgcDriver::GuestMemory::Read(target.address, probe);
            Require(DepthSurfaceAt(target.address), "CPU read publication of cleared D32 retired its native owner");
            Require(DepthSurfaceView(publishing, target) == view, "CPU read publication of cleared D32 did not retain its native attachment");
        } else if (consumer == ClearConsumer::DepthAttachment) {
            DepthTarget other{target.address, 0u, {5u, 3u}, VK_FORMAT_D32_SFLOAT, 0.0f, 0u, 0u, false, 1u};
            const auto serial = DepthSurfacesSerial();
            const auto replacement = DepthSurfaceView(publishing, other);
            Require(replacement != VK_NULL_HANDLE && replacement != view && DepthSurfacesSerial() == serial + 2u,
                    "overlapping depth attachment over cleared D32 did not retire the owner and import a new one");
        } else if (consumer == ClearConsumer::ColorTarget) {
            ColorTarget color{};
            color.address = color.surfaceAddress = target.address;
            color.extent = color.surfaceExtent = extent;
            color.format = VK_FORMAT_R32_SFLOAT;
            color.elementBytes = 4u;
            color.tileMode = ColorTileMode::RenderTarget;
            color.samples = samples;
            color.bytes = extent.width * extent.height * 4u;
            PrepareMultisampleTargetForDraw_nid_no_patch(publishing, color);
        } else {
            const auto words = SingleSampleWords(target.address, target.pipeBankXor, 22u, extent);
            const auto foreign = CachedSampledTexture(publishing, words);
            Require(foreign != nullptr && DepthSurfaceAt(target.address), "single-sample texture read of cleared D32 failed or retired its owner");
            Require(!DepthSurfaceHolds(publishing, DecodeTextureResource(words), foreign.get()), "single-sample read of cleared D32 used the host MSAA image instead of guest memory");
        }
        const auto* publishedDepth = reinterpret_cast<const std::byte*>(target.address);
        for (std::uint32_t y = 0u; y < extent.height; ++y) {
            for (std::uint32_t x = 0u; x < extent.width; ++x) {
                for (std::uint32_t sample = 0u; sample < samples; ++sample) {
                    const auto offset = depthLayout.Offset(x, y, 0u, sample);
                    float value = -1.0f;
                    std::memcpy(&value, publishedDepth + offset, sizeof(value));
                    Require(std::bit_cast<std::uint32_t>(value) == std::bit_cast<std::uint32_t>(clearDepth), "cleared D32 guest sample mismatch");
                }
            }
        }
        for (std::size_t offset = 0u; offset < depthBytes; ++offset) {
            if (!sampleMask[offset]) Require(publishedDepth[offset] == std::byte{0xa5}, "cleared D32 publication overwrote untouched padding byte");
        }
        const std::uint32_t expanded = depthOnly ? 0xfffc000fu : (0xfffff00fu | (word & (vrsEncoding == 1u ? 0xff0u : 0x3f0u)));
        for (std::size_t offset = 0u; offset < metadataBytes; offset += 4u) {
            std::uint32_t actual = 0u;
            std::memcpy(&actual, reinterpret_cast<const void*>(target.htileAddress + offset), sizeof(actual));
            Require(actual == expanded, "cleared D32 publication did not write expected expanded HTILE");
        }
        if (consumer == ClearConsumer::CpuRead) {
            const auto native = CachedSampledTexture(publishing, DepthSampleWords(target));
            Require(native != nullptr, "native cleared D32 owner could not be sampled after publication");
            for (const auto& texel : FetchTexels(publishing, *native, extent, samples)) {
                Require(texel[0] == std::bit_cast<std::uint32_t>(clearDepth), "retained cleared D32 native owner lost its cleared depth");
            }
        }
    };
    std::uint32_t checked = 0u;
    for (const auto samples : {2u, 4u, 8u}) {
        if (!DepthSupported(publishing, VK_FORMAT_D32_SFLOAT, samples)) continue;
        for (const bool depthOnly : {false, true}) {
            for (const float clearDepth : {0.0f, 1.0f}) {
                runD32(samples, depthOnly, clearDepth, false, false, ClearConsumer::CpuRead);
                runD32(samples, depthOnly, clearDepth, true, false, ClearConsumer::CpuRead);
                runD32(samples, depthOnly, clearDepth, false, true, ClearConsumer::CpuRead);
                checked += 3u;
            }
        }
        runD32(samples, true, 1.0f, true, false, ClearConsumer::DepthAttachment);
        runD32(samples, true, 1.0f, false, true, ClearConsumer::DepthAttachment);
        runD32(samples, false, 1.0f, true, false, ClearConsumer::SingleSampleRead);
        checked += 3u;
        const bool colorImport = publishing.sampleRateShading ||
            (publishing.storageImageMultisample && publishing.storageImageWriteWithoutFormat);
        if (colorImport && (context.limits.framebufferColorSampleCounts & samples) != 0u) {
            runD32(samples, true, 0.0f, true, false, ClearConsumer::ColorTarget);
            runD32(samples, false, 1.0f, false, true, ClearConsumer::ColorTarget);
            checked += 2u;
        }
    }
    Require(checked > 0u, "D32 clear publication regression requires at least one supported sampled D32 mode");
    vrsEncoding = 1u;
    for (const auto samples : {2u, 4u, 8u}) {
        if (!DepthSupported(publishing, VK_FORMAT_D32_SFLOAT, samples)) continue;
        for (const float clearDepth : {0.0f, 1.0f}) {
            runD32(samples, false, clearDepth, false, false, ClearConsumer::CpuRead);
            runD32(samples, false, clearDepth, true, false, ClearConsumer::CpuRead);
        }
    }
    vrsEncoding = 0u;
    if (DepthSupported(publishing, VK_FORMAT_D32_SFLOAT_S8_UINT, 4u) && (context.limits.framebufferStencilSampleCounts & 4u) != 0u) {
        constexpr std::uint32_t samples = 4u;
        const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
        const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, samples));
        const MultisampleTextureLayout depthLayout(TextureTileMode::kZ64KBX, 4u, samples, extent.width, extent.height, 1u, 0x8c00u);
        const MultisampleTextureLayout stencilLayout(TextureTileMode::kZ64KBX, 1u, samples, extent.width, extent.height, 1u, 0x8c00u);
        std::vector<bool> depthMask(depthBytes, false), stencilMask(stencilBytes, false);
        for (std::uint32_t y = 0u; y < extent.height; ++y) {
            for (std::uint32_t x = 0u; x < extent.width; ++x) {
                for (std::uint32_t sample = 0u; sample < samples; ++sample) {
                    const auto doff = depthLayout.Offset(x, y, 0u, sample);
                    for (std::size_t b = 0u; b < 4u; ++b) depthMask[doff + b] = true;
                    stencilMask[stencilLayout.Offset(x, y, 0u, sample)] = true;
                }
            }
        }
        for (const int mode : {0, 1, 2}) {
            TargetMemory memory(depthBytes, true), stencil(stencilBytes, true), metadata(65536u, true);
            std::memset(memory.Data(), 0xa5, depthBytes);
            std::memset(stencil.Data(), 0x5a, stencilBytes);
            std::memset(metadata.Data(), 0, metadataBytes);
            DepthTarget target{memory.Address(), stencil.Address(), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 0.0f, 0x5au, metadata.Address(), false, samples};
            target.depthSwizzle = 24u;
            target.pipeBankXor = 0x8c00u;
            target.iterate256 = target.htilePipeAligned = target.htileDepthOnly = true;
            Recorder recorder(publishing);
            recorder.Activate();
            std::unique_ptr<DepthRaster> raster;
            struct Cleanup {
                Recorder& recorder;
                Context context;
                ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); ClearMultisampleTargets(context.device); }
            } cleanup{recorder, publishing};
            const auto view = DepthSurfaceView(publishing, target);
            Require(view != VK_NULL_HANDLE, "D32S8 depthOnly clear publication failed initial view");
            NoteDepthSurfaceWrite(publishing, target);
            raster = std::make_unique<DepthRaster>(publishing, target, view, StencilUse{VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x20u}, false, true);
            raster->Run(recorder.Commands(), 0.25f);
            if (mode != 2) {
                target.clearDepth = 1.0f;
                Require(DepthSurfaceView(publishing, target) == view, "D32S8 depthOnly clearDepth update replaced attachment");
                constexpr std::uint32_t word = 0xfffffff0u;
                NoteDepthMetadataFill(target.htileAddress, metadataBytes, word);
                QueueTargetWordFill(publishing, recorder, target.htileAddress, metadataBytes, word);
            }
            if (mode != 1) {
                NoteDepthMetadataFill(target.stencilAddress, stencilBytes, 0x44444444u);
                QueueTargetWordFill(publishing, recorder, target.stencilAddress, stencilBytes, 0x44444444u);
            }
            std::array<std::byte, 1> probe{};
            AgcDriver::GuestMemory::Read(target.address, probe);
            const auto* publishedDepth = reinterpret_cast<const std::byte*>(target.address);
            const auto* publishedStencil = reinterpret_cast<const std::byte*>(target.stencilAddress);
            for (std::uint32_t y = 0u; y < extent.height; ++y) {
                for (std::uint32_t x = 0u; x < extent.width; ++x) {
                    for (std::uint32_t sample = 0u; sample < samples; ++sample) {
                        const float expectedDepth = mode != 2 ? 1.0f : (0.25f + static_cast<float>(sample + 1u) / 16.0f);
                        const std::uint8_t expectedStencil = mode != 1 ? 0x44u : static_cast<std::uint8_t>(0x20u + sample);
                        float actualDepth = -1.0f;
                        std::memcpy(&actualDepth, publishedDepth + depthLayout.Offset(x, y, 0u, sample), sizeof(actualDepth));
                        Require(std::bit_cast<std::uint32_t>(actualDepth) == std::bit_cast<std::uint32_t>(expectedDepth), "D32S8 depthOnly independence depth sample mismatch");
                        Require(std::to_integer<std::uint8_t>(publishedStencil[stencilLayout.Offset(x, y, 0u, sample)]) == expectedStencil, "D32S8 depthOnly independence stencil sample mismatch");
                    }
                }
            }
            for (std::size_t off = 0u; off < depthBytes; ++off) {
                if (!depthMask[off]) Require(publishedDepth[off] == std::byte{0xa5}, "D32S8 depthOnly independence overwrote depth padding");
            }
            const auto stencilPadding = mode != 1 ? std::byte{0x44} : std::byte{0x5a};
            for (std::size_t off = 0u; off < stencilBytes; ++off) {
                if (!stencilMask[off]) Require(publishedStencil[off] == stencilPadding, "D32S8 publication changed stencil padding after the guest fill");
            }
            ++checked;
        }
    }
    if (DepthSupported(publishing, VK_FORMAT_D32_SFLOAT, 4u)) {
        constexpr std::uint32_t samples = 4u;
        const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
        {
            TargetMemory memory(depthBytes, true), metadata(65536u, true);
            std::memset(memory.Data(), 0xa5, depthBytes);
            std::memset(metadata.Data(), 0, metadataBytes);
            DepthTarget target{memory.Address(), 0u, extent, VK_FORMAT_D32_SFLOAT, 0.0f, 0u, metadata.Address(), false, samples};
            target.depthSwizzle = 24u;
            target.pipeBankXor = 0x8c00u;
            target.iterate256 = target.htilePipeAligned = target.htileDepthOnly = true;
            Recorder recorder(publishing);
            recorder.Activate();
            std::unique_ptr<DepthRaster> raster;
            struct Cleanup {
                Recorder& recorder;
                Context context;
                ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); ClearMultisampleTargets(context.device); }
            } cleanup{recorder, publishing};
            const auto view = DepthSurfaceView(publishing, target);
            NoteDepthSurfaceWrite(publishing, target);
            raster = std::make_unique<DepthRaster>(publishing, target, view, StencilUse{}, false, true);
            raster->Run(recorder.Commands(), 0.25f);
            Require(NoteHtileDepthClear(target.htileAddress, metadataBytes, metadataBytes), "unarmed HTILE clear refusal test expected completion candidate");
            std::array<std::byte, 1> probe{};
            TargetRefuses([&] { AgcDriver::GuestMemory::Read(target.address, probe); }, "native multisample depth publication with an unapplied clear is not implemented");
            Require(DepthSurfaceAt(target.address) && *reinterpret_cast<const std::byte*>(target.address) == std::byte{0xa5}, "refused unapplied clear publication mutated guest bytes or retired owner");
        }
        {
            TargetMemory memory(depthBytes, true), metadata(65536u, true);
            std::memset(memory.Data(), 0xa5, depthBytes);
            std::memset(metadata.Data(), 0, metadataBytes);
            DepthTarget target{memory.Address(), 0u, extent, VK_FORMAT_D32_SFLOAT, 0.0f, 0u, metadata.Address(), false, samples};
            target.depthSwizzle = 24u;
            target.pipeBankXor = 0x8c00u;
            target.iterate256 = target.htilePipeAligned = target.htileDepthOnly = true;
            Recorder recorder(publishing);
            recorder.Activate();
            std::unique_ptr<DepthRaster> raster;
            struct Cleanup {
                Recorder& recorder;
                Context context;
                ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); ClearMultisampleTargets(context.device); }
            } cleanup{recorder, publishing};
            const auto view = DepthSurfaceView(publishing, target);
            NoteDepthSurfaceWrite(publishing, target);
            raster = std::make_unique<DepthRaster>(publishing, target, view, StencilUse{}, false, true);
            raster->Run(recorder.Commands(), 0.25f);
            recorder.Sync();
            Require(NoteHtileDepthClear(target.htileAddress, metadataBytes, metadataBytes), "discarded HTILE clear refusal test expected completion candidate");
            ArmHtileDepthClear(target.htileAddress, metadataBytes);
            const auto dispatch = std::make_shared<HtileClearDispatch>();
            QueueHtileDepthClear(*dispatch, target.htileAddress, metadataBytes);
            static_cast<void>(recorder.Commands());
            recorder.OnDiscard([dispatch, &target, metadataBytes] { DiscardHtileDepthClear(*dispatch, target.htileAddress, metadataBytes); });
            recorder.NotePendingWrite(target.htileAddress, metadataBytes);
            Recorder::FailNextSubmitsForTest(1u);
            TargetRefuses([&] { recorder.Submit(); }, "vkQueueSubmit recorder: injected failure");
            Recorder::FailNextSubmitsForTest(0u);
            std::array<std::byte, 1> probe{};
            TargetRefuses([&] { AgcDriver::GuestMemory::Read(target.address, probe); }, "native multisample depth clear dispatch was discarded before it ran");
        }
        {
            TargetMemory memory(depthBytes, true), metadata(65536u, true);
            std::memset(memory.Data(), 0xa5, depthBytes);
            std::memset(metadata.Data(), 0, metadataBytes);
            DepthTarget target{memory.Address(), 0u, extent, VK_FORMAT_D32_SFLOAT, 0.0f, 0u, metadata.Address(), false, samples};
            target.depthSwizzle = 24u;
            target.pipeBankXor = 0x8c00u;
            target.iterate256 = target.htilePipeAligned = target.htileDepthOnly = true;
            Recorder recorder(publishing);
            recorder.Activate();
            std::unique_ptr<DepthRaster> raster;
            struct Cleanup {
                Recorder& recorder;
                Context context;
                ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); ClearMultisampleTargets(context.device); }
            } cleanup{recorder, publishing};
            const auto view = DepthSurfaceView(publishing, target);
            NoteDepthSurfaceWrite(publishing, target);
            raster = std::make_unique<DepthRaster>(publishing, target, view, StencilUse{}, false, true);
            raster->Run(recorder.Commands(), 0.25f);
            NoteDepthMetadataFill(target.htileAddress, metadataBytes, 0u);
            AgcDriver::GuestMemory::StoreOwnBytes(target.htileAddress, metadataBytes, [&] { std::memset(metadata.Data(), 0, metadataBytes); });
            *reinterpret_cast<volatile std::byte*>(target.address) = std::byte{0x7eu};
            std::array<std::byte, 1> probe{};
            TargetRefuses([&] { AgcDriver::GuestMemory::Read(target.address, probe); }, "guest writes over native multisample depth");
        }
    }
    if (DepthSupported(publishing, VK_FORMAT_D16_UNORM, 4u)) {
        constexpr std::uint32_t samples = 4u;
        const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 2u, samples));
        TargetMemory memory(depthBytes, true), metadata(65536u, true);
        std::memset(memory.Data(), 0xa5, depthBytes);
        std::memset(metadata.Data(), 0, metadataBytes);
        DepthTarget target{memory.Address(), 0u, extent, VK_FORMAT_D16_UNORM, 0.0f, 0u, metadata.Address(), false, samples};
        target.depthSwizzle = 24u;
        target.pipeBankXor = 0x8c00u;
        target.iterate256 = target.htilePipeAligned = target.htileDepthOnly = true;
        Recorder recorder(publishing);
        recorder.Activate();
        std::unique_ptr<DepthRaster> raster;
        struct Cleanup {
            Recorder& recorder;
            Context context;
            ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); ClearMultisampleTargets(context.device); }
        } cleanup{recorder, publishing};
        const auto view = DepthSurfaceView(publishing, target);
        NoteDepthSurfaceWrite(publishing, target);
        raster = std::make_unique<DepthRaster>(publishing, target, view, StencilUse{}, false, true);
        raster->Run(recorder.Commands(), 0.25f);
        NoteDepthMetadataFill(target.htileAddress, metadataBytes, 0u);
        AgcDriver::GuestMemory::StoreOwnBytes(target.htileAddress, metadataBytes, [&] { std::memset(metadata.Data(), 0, metadataBytes); });
        std::array<std::byte, 1> probe{};
        TargetRefuses([&] { AgcDriver::GuestMemory::Read(target.address, probe); }, "sample-preserving guest publication of native multisample depth is not implemented for this owner");
    }
    std::printf("Native D32 clear publication cases checked=%u\n", checked);
    return 0;
}

enum class ReuseCase { VertexRead, IndexRead, StorageTexture, NewDepthTarget, CpuRead, DmaCopy, Rebind, ShaderBufferRead, ShaderBufferWrite, GuestWriteAfterRead, UndecidedShaderBufferWrite, SameValueShaderBufferWrite, TextureRead, DecidedVertexRead, DecidedNewDepthTarget, ClearedNewDepthTarget, FailedNewDepthTarget, FailedRewrittenDepthTarget, FailedPartiallyRewrittenDepthTarget, FailedDroppedFillDepthTarget, RewrittenPlanes };
void CheckReusePublication(Context context, ReuseCase use) {
    constexpr std::uint32_t samples = 4u;
    constexpr VkExtent2D extent{256u, 64u};
    const auto depthBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 4u, samples));
    const auto stencilBytes = static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(extent, 1u, samples));
    const auto metadataBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    TargetMemory memory(depthBytes, true), stencil(stencilBytes, true), metadata(65536u, true);
    std::memset(stencil.Data(), 0x5a, stencilBytes);
    std::memset(metadata.Data(), 0, metadataBytes);
    DepthTarget target{memory.Address(), stencil.Address(), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 0.0f, 0x5au, metadata.Address(), false, samples};
    target.depthSwizzle = 24u;
    target.pipeBankXor = 0x8c00u;
    target.iterate256 = true;
    target.htilePipeAligned = true;
    target.htileDepthOnly = true;
    const MultisampleTextureLayout depthLayout(TextureTileMode::kZ64KBX, 4u, samples, extent.width, extent.height, 1u, target.pipeBankXor);
    const MultisampleTextureLayout stencilLayout(TextureTileMode::kZ64KBX, 1u, samples, extent.width, extent.height, 1u, target.pipeBankXor);
    std::vector<std::byte> host(stencilBytes, std::byte{0x5a});
    for (std::uint32_t y = 0u; y < extent.height; ++y) {
        for (std::uint32_t x = 0u; x < extent.width; ++x) {
            for (std::uint32_t sample = 0u; sample < samples; ++sample) host[stencilLayout.Offset(x, y, 0u, sample)] = static_cast<std::byte>(0x20u + sample);
        }
    }
    Require(std::none_of(host.begin(), host.begin() + 4096, [](std::byte value) { return value == std::byte{0x5a}; }), "the reuse publication fixture does not draw its first stencil page whole");
    Recorder recorder(context);
    recorder.Activate();
    std::unique_ptr<DepthRaster> raster;
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); ClearMultisampleTargets(context.device); }
    } cleanup{recorder, context};
    const auto view = DepthSurfaceView(context, target);
    NoteDepthSurfaceWrite(context, target);
    raster = std::make_unique<DepthRaster>(context, target, view, StencilUse{VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x20u}, false, true);
    raster->Run(recorder.Commands(), 0.25f);
    constexpr std::size_t stored = 0x64u;
    const auto guestStencil = [&] { return std::vector<std::byte>(reinterpret_cast<const std::byte*>(target.stencilAddress), reinterpret_cast<const std::byte*>(target.stencilAddress) + stencilBytes); };
    const auto drawn = guestStencil();
    const auto serial = DepthSurfacesSerial();
    if (use == ReuseCase::Rebind) Require(DepthSurfaceView(context, target) == view && DepthSurfacesSerial() == serial && guestStencil() == drawn, "rebinding the same native depth identity imported or published it");
    if (use == ReuseCase::ClearedNewDepthTarget || use == ReuseCase::FailedNewDepthTarget || use == ReuseCase::FailedRewrittenDepthTarget || use == ReuseCase::FailedPartiallyRewrittenDepthTarget || use == ReuseCase::FailedDroppedFillDepthTarget) {
        const bool fails = use != ReuseCase::ClearedNewDepthTarget;
        const bool partial = use == ReuseCase::FailedPartiallyRewrittenDepthTarget;
        const bool rewritten = use == ReuseCase::FailedRewrittenDepthTarget || partial;
        TargetMemory cleared(65536u, true);
        TargetMemory unrelated(65536u, true);
        std::memset(cleared.Data(), 0, 65536u);
        std::memset(unrelated.Data(), 0, 65536u);
        DepthTarget other{target.address, 0u, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0u, cleared.Address()};
        other.depthSwizzle = 24u;
        const auto records = RegisteredHtileFillCount();
        NoteHtileDepthClear(other.htileAddress, metadataBytes);
        Require(RegisteredHtileFillCount() == records + 1u, "the replacement fixture did not record its HTILE clear");
        HtileFillNote dropped;
        if (use == ReuseCase::FailedDroppedFillDepthTarget) NoteHtileDepthClear(other.htileAddress, metadataBytes, metadataBytes, dropped);
        bool captured = false;
        {
            const PublicationHookScope hook([&](DepthPublicationStage stage) {
                if (stage != DepthPublicationStage::ReadCaptured || captured) return;
                captured = true;
                DropHtileFill(dropped);
                if (!fails) {
                    NoteHtileDepthClear(other.htileAddress, metadataBytes);
                    return;
                }
                if (rewritten) static_cast<void>(RetireReplacedDepth_nid_no_patch(other.htileAddress + (partial ? metadataBytes - 4096u : 0u), partial ? 4096u : metadataBytes));
                NoteHtileDepthClear(unrelated.Address(), metadataBytes);
                throw std::runtime_error("replacement failed");
            });
            if (fails) TargetRefuses([&] { DepthSurfaceView(context, other); }, "replacement failed");
            else Require(DepthSurfaceView(context, other) != VK_NULL_HANDLE, "a cleared depth target over a written owner's planes was not created");
        }
        Require(captured, "a cleared depth target over a written owner's planes did not publish the owner");
        if (fails) {
            Require(RegisteredHtileFillCount() == records + (rewritten ? 1u : 2u), rewritten ? "a depth target that could not be created restored an HTILE clear that was rewritten meanwhile" : "a depth target that could not be created lost its HTILE clear to an unrelated one");
            static_cast<void>(RetireReplacedDepth_nid_no_patch(unrelated.Address(), metadataBytes));
        }
        Require(RegisteredHtileFillCount() == records + (rewritten ? 0u : 1u), "a depth target consumed an HTILE clear noted while it was being created");
        Require(DepthSurfaceView(context, other) != VK_NULL_HANDLE && RegisteredHtileFillCount() == records, "the next bind of a depth target did not consume its HTILE clear");
        return;
    }
    if (use == ReuseCase::ShaderBufferRead || use == ReuseCase::ShaderBufferWrite || use == ReuseCase::GuestWriteAfterRead || use == ReuseCase::TextureRead || use == ReuseCase::DecidedVertexRead || use == ReuseCase::DecidedNewDepthTarget) {
        if (use == ReuseCase::ShaderBufferWrite) {
            RequireNoResidentDepthRead_nid_no_patch(target.address, depthBytes, std::nullopt, true, DepthReadCause::Write);
            RequireNoMultisampleColorTarget(target.address, depthBytes, "a shader buffer write");
        } else if (use == ReuseCase::ShaderBufferRead || use == ReuseCase::GuestWriteAfterRead) {
            RequireNoResidentDepthRead_nid_no_patch(target.address, depthBytes, std::nullopt);
            RequireNoMultisampleColorTarget(target.address, depthBytes, "a shader buffer access");
        } else if (use == ReuseCase::TextureRead) RequireNoMultisampleTarget(target.address, depthBytes, "a texture read");
        else if (use == ReuseCase::DecidedVertexRead) RequireNoMultisampleTarget(target.stencilAddress, 4096u, "a vertex buffer read", DepthReadCause::Reuse);
        else {
            auto other = target;
            other.extent = {128u, 64u};
            const auto otherView = DepthSurfaceView(context, other);
            Require(otherView != VK_NULL_HANDLE && otherView != view && DepthSurfacesSerial() == serial + 2u && DepthSurfaceAt(other.address), "a new native depth attachment over a written owner's planes with nothing undecided did not retire the owner and import");
        }
        Require(guestStencil() == host, "a depth read of a host-written native owner did not publish the host's stencil bytes");
        for (std::uint32_t y = 0u; y < extent.height; ++y) {
            for (std::uint32_t x = 0u; x < extent.width; ++x) {
                for (std::uint32_t sample = 0u; sample < samples; ++sample) {
                    const float value = 0.25f + static_cast<float>(sample + 1u) / 16.0f;
                    Require(std::memcmp(reinterpret_cast<const void*>(target.address + depthLayout.Offset(x, y, 0u, sample)), &value, 4u) == 0, "a depth read of a host-written native owner did not publish the host's depth samples");
                }
            }
        }
        if (use == ReuseCase::ShaderBufferWrite) {
            Require(!DepthSurfaceAt(target.address), "a shader buffer write over a published native depth owner left it resident");
            const float written = 0.5f;
            std::memcpy(reinterpret_cast<void*>(target.address + depthLayout.Offset(0u, 0u, 0u, 0u)), &written, sizeof(written));
            const auto before = DepthSurfacesSerial();
            Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE && DepthSurfacesSerial() == before + 2u, "binding a native depth target after a shader buffer write over its planes did not retire the owner and import the guest bytes");
            return;
        }
        if (use == ReuseCase::GuestWriteAfterRead) {
            Require(DepthSurfaceAt(target.address), "a shader buffer read retired the published native depth owner");
            const float written = 0.5f;
            std::memcpy(reinterpret_cast<void*>(target.address + depthLayout.Offset(0u, 0u, 0u, 0u)), &written, sizeof(written));
            const auto before = DepthSurfacesSerial();
            const auto rebound = DepthSurfaceView(context, target);
            Require(rebound != VK_NULL_HANDLE && rebound != view && DepthSurfacesSerial() == before + 2u, "binding a published native depth owner after a guest write over its planes did not retire it and import the guest bytes");
            return;
        }
        if (use == ReuseCase::DecidedNewDepthTarget) {
            const auto before = DepthSurfacesSerial();
            Require(DepthSurfaceView(context, target) != view && DepthSurfacesSerial() == before + 1u, "a new native depth attachment over the planes of a kept owner of another identity left it resident");
            return;
        }
        Require(DepthSurfaceAt(target.address) && DepthSurfaceView(context, target) == view && DepthSurfacesSerial() == serial, "a depth read of a host-written native owner retired or re-imported it");
        if (use == ReuseCase::DecidedVertexRead) Require(CachedSampledTexture(context, DepthSampleWords(target)) != nullptr, "a native depth owner kept by a reuse that took no guest byte could not be sampled");
        return;
    }
    if (use == ReuseCase::RewrittenPlanes) {
        std::vector<std::byte> fill(4096u);
        std::memcpy(fill.data(), reinterpret_cast<const void*>(target.address), fill.size());
        for (std::size_t offset = 0u; offset < fill.size(); ++offset) *reinterpret_cast<volatile std::byte*>(target.address + offset) = fill[offset];
        constexpr std::uint32_t word = 0x36e17fc8u;
        std::memcpy(reinterpret_cast<void*>(target.htileAddress + 8u), &word, sizeof(word));
        std::vector<std::byte> read(4096u, std::byte{0xff});
        AgcDriver::GuestMemory::Read(target.address, read);
        Require(read == fill, "a CPU read of a depth page the guest refilled with its old bytes under a host-written native owner did not return the guest's page");
        Require(!DepthSurfaceAt(target.address), "a publication over planes the guest rewrote left its native depth owner resident");
        Require(std::memcmp(reinterpret_cast<const void*>(target.htileAddress + 8u), &word, sizeof(word)) == 0, "a publication over planes the guest rewrote did not keep the guest's HTILE word");
        Require(guestStencil() == host, "a publication over planes the guest rewrote did not publish the host's bytes of the stencil plane it left alone");
        std::size_t hostSamples = 0u;
        for (std::uint32_t y = 0u; y < extent.height; ++y) {
            for (std::uint32_t x = 0u; x < extent.width; ++x) {
                for (std::uint32_t sample = 0u; sample < samples; ++sample) {
                    const auto offset = depthLayout.Offset(x, y, 0u, sample);
                    if (offset < fill.size()) continue;
                    const float value = 0.25f + static_cast<float>(sample + 1u) / 16.0f;
                    Require(std::memcmp(reinterpret_cast<const void*>(target.address + offset), &value, 4u) == 0, "a publication over planes the guest rewrote did not publish the host's depth samples outside the guest's page");
                    ++hostSamples;
                }
            }
        }
        Require(hostSamples != 0u && std::memcmp(reinterpret_cast<const void*>(target.address), fill.data(), fill.size()) == 0, "a publication over planes the guest rewrote did not leave the guest's depth page whole");
        const auto before = DepthSurfacesSerial();
        Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE && DepthSurfacesSerial() == before + 2u, "binding a native depth target ended by a publication over rewritten planes did not retire the owner and import the guest bytes");
        return;
    }
    const bool sameValue = use == ReuseCase::SameValueShaderBufferWrite;
    *reinterpret_cast<volatile std::byte*>(target.stencilAddress + stored) = sameValue ? std::byte{0x5a} : std::byte{0x77};
    const auto held = guestStencil();
    std::vector<std::byte> page(4096u);
    if (use == ReuseCase::CpuRead || use == ReuseCase::DmaCopy || use == ReuseCase::Rebind || use == ReuseCase::UndecidedShaderBufferWrite) {
        if (use == ReuseCase::DmaCopy) RequireNoMultisampleTarget(target.stencilAddress, page.size(), "a DMA copy");
        else if (use == ReuseCase::UndecidedShaderBufferWrite) RequireNoResidentDepthRead_nid_no_patch(target.stencilAddress, page.size(), std::nullopt, true, DepthReadCause::Write);
        else {
            AgcDriver::GuestMemory::Read(target.stencilAddress, page);
            Require(std::equal(page.begin(), page.end(), held.begin()), "a CPU read of a stencil page the guest stored to under a host-written native owner did not return the guest's page");
        }
        Require(!DepthSurfaceAt(target.address), "a publication that left undecided bytes to the guest kept its native depth owner resident");
    }
    if (use == ReuseCase::SameValueShaderBufferWrite) RequireNoResidentDepthRead_nid_no_patch(target.stencilAddress, page.size(), std::nullopt, true, DepthReadCause::Write);
    if (use == ReuseCase::VertexRead) RequireNoMultisampleTarget(target.stencilAddress, page.size(), "a vertex buffer read", DepthReadCause::Reuse);
    if (use == ReuseCase::IndexRead) RequireNoMultisampleTarget(target.stencilAddress, page.size(), "an index buffer read", DepthReadCause::Reuse);
    if (use == ReuseCase::StorageTexture) {
        GuestTextureResource alias{};
        alias.baseAddress = target.stencilAddress;
        alias.width = 256u;
        alias.height = 4u;
        alias.mipCount = alias.allocatedMipCount = 1u;
        alias.dimension = TextureDimension::k2D;
        alias.tileMode = TextureTileMode::kLinear;
        alias.format = 22u;
        alias.dstSelX = 0u;
        alias.dstSelY = alias.dstSelZ = 4u;
        alias.dstSelW = 5u;
        Require(CachedStorageSurface(context, alias) != nullptr, "a storage texture over a reused native depth owner's stencil page was not created");
    }
    if (use == ReuseCase::NewDepthTarget) {
        auto other = target;
        other.extent = {128u, 64u};
        const auto otherView = DepthSurfaceView(context, other);
        Require(otherView != VK_NULL_HANDLE && otherView != view && DepthSurfacesSerial() == serial + 2u, "a new native depth attachment over a reused owner's planes did not retire the owner and import");
        Require(DepthSurfaceAt(other.address), "a new native depth attachment over a reused owner's planes is not resident");
    }
    const auto published = guestStencil();
    for (std::size_t offset = 0u; offset < stencilBytes; ++offset) {
        std::byte expectedByte = host[offset];
        if (offset < 4096u && !sameValue) expectedByte = held[offset];
        Require(published[offset] == expectedByte, "a reuse publication did not keep the guest's undecided stencil bytes and the host's decided ones");
    }
    for (std::uint32_t y = 0u; y < extent.height; ++y) {
        for (std::uint32_t x = 0u; x < extent.width; ++x) {
            for (std::uint32_t sample = 0u; sample < samples; ++sample) {
                const float value = 0.25f + static_cast<float>(sample + 1u) / 16.0f;
                Require(std::memcmp(reinterpret_cast<const void*>(target.address + depthLayout.Offset(x, y, 0u, sample)), &value, 4u) == 0, "a reuse publication did not publish the host's depth samples");
            }
        }
    }
    if (use != ReuseCase::NewDepthTarget) {
        const auto before = DepthSurfacesSerial();
        Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE && DepthSurfacesSerial() == before + 2u, "a reuse publication left its native depth owner resident");
    }
}

std::vector<std::uint32_t> SizeQueryShader() {
    ShaderRecompiler::SpirvModule module;
    module.EmitCapability(spv::CapabilityShader);
    module.EmitCapability(spv::CapabilityImageQuery);
    module.AddMemoryModel(spv::AddressingModelLogical, spv::MemoryModelGLSL450);
    const auto u32 = module.Type(spv::OpTypeInt, 32u, 0u);
    const auto i32 = module.Type(spv::OpTypeInt, 32u, 1u);
    const auto f32 = module.Type(spv::OpTypeFloat, 32u);
    const auto v4 = module.Type(spv::OpTypeVector, u32, 4u);
    const auto v2 = module.Type(spv::OpTypeVector, i32, 2u);
    const auto voidType = module.Type(spv::OpTypeVoid);
    const auto array = module.Type(spv::OpTypeRuntimeArray, v4);
    module.AddAnnotation(spv::OpDecorate, array, spv::DecorationArrayStride, 16u);
    const auto block = module.Type(spv::OpTypeStruct, array);
    module.AddAnnotation(spv::OpDecorate, block, spv::DecorationBlock);
    module.AddAnnotation(spv::OpMemberDecorate, block, 0u, spv::DecorationOffset, 0u);
    const auto buffer = module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassStorageBuffer, block), spv::StorageClassStorageBuffer);
    module.AddAnnotation(spv::OpDecorate, buffer, spv::DecorationDescriptorSet, 0u);
    module.AddAnnotation(spv::OpDecorate, buffer, spv::DecorationBinding, 1u);
    const auto imageType = module.Type(spv::OpTypeImage, f32, spv::Dim2D, 0u, 0u, 1u, 1u, spv::ImageFormatUnknown);
    const auto image = module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassUniformConstant, imageType), spv::StorageClassUniformConstant);
    module.AddAnnotation(spv::OpDecorate, image, spv::DecorationDescriptorSet, 0u);
    module.AddAnnotation(spv::OpDecorate, image, spv::DecorationBinding, 0u);
    const auto main = module.AllocateId();
    module.AddFunction(spv::OpFunction, voidType, main, spv::FunctionControlMaskNone, module.Type(spv::OpTypeFunction, voidType));
    module.AddFunction(spv::OpLabel, module.AllocateId());
    const auto object = module.AllocateId();
    module.AddFunction(spv::OpLoad, imageType, object, image);
    const auto size = module.AllocateId();
    module.AddFunction(spv::OpImageQuerySize, v2, size, object);
    std::array<std::uint32_t, 2> components{};
    for (std::uint32_t index = 0u; index < 2u; ++index) {
        const auto component = module.AllocateId();
        module.AddFunction(spv::OpCompositeExtract, i32, component, size, index);
        components[index] = module.AllocateId();
        module.AddFunction(spv::OpBitcast, u32, components[index], component);
    }
    const auto zero = module.Constant(spv::OpConstant, u32, 0u);
    const auto value = module.AllocateId();
    module.AddFunction(spv::OpCompositeConstruct, v4, value, components[0], components[1], zero, zero);
    const auto pointer = module.AllocateId();
    module.AddFunction(spv::OpAccessChain, module.Type(spv::OpTypePointer, spv::StorageClassStorageBuffer, v4), pointer, buffer, zero, module.Constant(spv::OpConstant, u32, 1u));
    module.AddFunction(spv::OpStore, pointer, value);
    module.AddFunction(spv::OpReturn);
    module.AddFunction(spv::OpFunctionEnd);
    module.EmitEntryPoint(spv::ExecutionModelGLCompute, main, "main", {});
    module.AddExecutionMode(main, spv::ExecutionModeLocalSize, 1u, 1u, 1u);
    return module.Finalize();
}

std::array<std::uint32_t, 8> Ps4SampleWords(std::uint64_t address, VkExtent2D viewed, std::uint32_t pitch, std::uint32_t samples, std::uint32_t dataFormat, std::uint32_t numberFormat, std::uint32_t tileIndex = 1u, std::uint32_t type = 14u) {
    const std::array<std::uint32_t, 8> gcn{
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (dataFormat << 20u) | (numberFormat << 26u),
        (viewed.width - 1u) | ((viewed.height - 1u) << 14u),
        0x204u | (static_cast<std::uint32_t>(std::countr_zero(samples)) << 16u) | (tileIndex << 20u) | (type << 28u),
        (pitch - 1u) << 13u,
        0u, 0u, 0u};
    return ShaderRecompiler::GcnImageWords(std::span<const std::uint32_t, 8>(gcn));
}

struct Ps4Planes {
    std::uint32_t depthIndex = 1u;
    std::uint32_t stencilIndex = 1u;
    bool depthOnly = false;
    VkFormat format = VK_FORMAT_D32_SFLOAT_S8_UINT;
};

DepthTarget Ps4Target(std::uint64_t address, std::uint64_t stencil, std::uint64_t htile, VkExtent2D extent, std::uint32_t samples, Ps4Planes planes = {}) {
    DepthTarget target{address, stencil, extent, planes.format, 0.0f, 0x5au, htile, htile != 0u && stencil != 0u && !planes.depthOnly, samples};
    target.gcn = true;
    target.htileDepthOnly = planes.depthOnly;
    target.gcnSliceTiles = extent.width * extent.height / 64u;
    target.gcnDepthTileIndex = planes.depthIndex;
    target.gcnStencilTileIndex = planes.stencilIndex;
    const auto split = [](std::uint32_t index) { return index == 6u ? 2u : index == 7u ? 4u : index; };
    target.gcnDepthTileSplit = split(planes.depthIndex);
    target.gcnStencilTileSplit = split(planes.stencilIndex);
    return target;
}

float Ps4Depth(std::uint32_t x, std::uint32_t y, std::uint32_t sample) {
    return static_cast<float>(1u + x + y * 128u + sample * 16384u) / 131072.0f;
}

std::uint8_t Ps4Stencil(std::uint32_t x, std::uint32_t y, std::uint32_t sample) {
    return static_cast<std::uint8_t>(x * 3u + y * 5u + sample * 7u + 1u);
}

void CheckPs4Target(Context context, std::uint32_t samples, bool depthOnly) {
    constexpr VkExtent2D extent{128u, 128u};
    constexpr VkExtent2D viewed{96u, 112u};
    const Ps4Planes planes = samples == 8u ? Ps4Planes{3u, 2u, depthOnly} : Ps4Planes{1u, samples == 2u ? 2u : 1u, depthOnly};
    const GcnMultisampleTextureLayout depthLayout(GcnTileMode(planes.depthIndex), 4u, samples, extent.width, extent.height);
    const GcnMultisampleTextureLayout stencilLayout(GcnTileMode(planes.stencilIndex), 1u, samples, extent.width, extent.height);
    const auto depthBytes = static_cast<std::size_t>(depthLayout.Bytes());
    const auto stencilBytes = static_cast<std::size_t>(stencilLayout.Bytes());
    const auto metadataBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    Require(depthBytes == extent.width * extent.height * 4u * samples && stencilBytes == extent.width * extent.height * samples && metadataBytes == 16384u, "the PS4 depth fixture is not one 128x128 macro tile with one 16 KiB HTILE block");
    TargetMemory memory(depthBytes, true, true, true), stencil(stencilBytes, true, true, true), metadata(65536u, true, true, true);
    std::memset(stencil.Data(), 0x5a, stencilBytes);
    std::memset(metadata.Data(), 0, metadataBytes);
    const auto target = Ps4Target(memory.Address(), stencil.Address(), metadata.Address(), extent, samples, planes);
    Recorder recorder(context);
    recorder.Activate();
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); ClearMultisampleTargets(context.device); }
    } cleanup{recorder, context};
    const auto view = DepthSurfaceView(context, target);
    NoteDepthSurfaceWrite(context, target);
    const auto words = Ps4SampleWords(target.address, viewed, extent.width, samples, 4u, 7u, planes.depthIndex);
    const auto resource = DecodeTextureResource(words);
    Require(resource.format == 22u && resource.samples == samples && resource.tileMode == GcnTileMode(planes.depthIndex) && resource.gcnPitch == extent.width && resource.width == viewed.width, "the PS4 depth fixture's T# does not decode to a 2D MSAA R32 float view in the target's depth tile mode");
    const auto texture = CachedSampledTexture(context, words);
    Require(texture != nullptr && CachedSampledTexture(context, words) == texture && DepthSurfaceHolds(context, resource, texture.get()), "a PS4 depth target sampled through a smaller T# did not keep one view its attachment holds");
    const auto count = viewed.width * viewed.height * samples;
    Buffer output(context, (count + 2u) * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    const Fetch fetch(context, *texture, output, FetchShader(viewed.width, viewed.height, samples, false, true));
    const Fetch query(context, *texture, output, SizeQueryShader());
    const auto run = [&](const Fetch& shader, std::uint32_t groups) {
        Require(CachedSampledTexture(context, words) == texture, "a PS4 depth target sampled again through the same smaller T# did not reuse its view");
        recorder.Sync();
        std::memset(output.Bytes().data(), 0xa5, output.Bytes().size());
        CommandBatch batch(context);
        shader.Run(batch.Handle(), groups);
        RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
        output.Invalidate();
    };
    const auto checkSamples = [&](bool drawn) {
        run(fetch, count);
        for (std::uint32_t index = 0u; index < count; ++index) {
            std::array<float, 4> result{};
            std::memcpy(result.data(), output.Bytes().data() + (index + 1u) * 16u, 16u);
            const auto pixel = index / samples, sample = index % samples;
            const auto expected = drawn ? Ps4Depth(pixel % viewed.width, pixel / viewed.width, sample) : target.clearDepth;
            if (result[0] != expected || result[1] != 0.0f || result[2] != 0.0f || result[3] != 1.0f) Require(false, "a PS4 depth target sampled through a smaller T# read " + std::to_string(result[0]) + " at sample " + std::to_string(sample) + " of texel " + std::to_string(pixel % viewed.width) + "," + std::to_string(pixel / viewed.width) + ", expected " + std::to_string(expected) + " with the components (x, 0, 0, 1)");
        }
    };
    run(query, 1u);
    std::array<std::uint32_t, 4> size{};
    std::memcpy(size.data(), output.Bytes().data() + 16u, 16u);
    Require(size[0] == viewed.width && size[1] == viewed.height, "a PS4 depth target sampled through a 96x112 T# reports the size " + std::to_string(size[0]) + "x" + std::to_string(size[1]));
    checkSamples(false);
    DepthRaster raster(context, target, view, StencilUse{VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0u}, true);
    raster.RunPixels(recorder.Commands(), Ps4Depth, Ps4Stencil);
    checkSamples(true);
    if (depthOnly) RequireNoMultisampleTarget(target.htileAddress, metadataBytes, "a DMA copy");
    else {
        const auto single = Ps4SampleWords(target.address, extent, extent.width, 1u, 4u, 7u, planes.depthIndex, 9u);
        Require(DepthSurfaceTexture(context, single, DecodeTextureResource(single), VkComponentMapping{}) == nullptr, "a single-sample T# over a PS4 depth target did not leave the read to guest memory");
        const auto guestRead = CachedSampledTexture(context, single);
        Require(guestRead != nullptr && !DepthSurfaceHolds(context, DecodeTextureResource(single), guestRead.get()), "a single-sample T# over a PS4 depth target was not read from guest memory");
    }
    Require(DepthSurfaceAt(target.address) && DepthSurfaceView(context, target) == view, "publishing a PS4 depth target to guest memory retired or replaced its native attachment");
    for (std::uint32_t y = 0u; y < extent.height; ++y) {
        for (std::uint32_t x = 0u; x < extent.width; ++x) {
            for (std::uint32_t sample = 0u; sample < samples; ++sample) {
                float depth = 0.0f;
                std::memcpy(&depth, memory.Data() + depthLayout.Offset(x, y, sample), 4u);
                const auto stencilValue = static_cast<std::uint8_t>(stencil.Data()[stencilLayout.Offset(x, y, sample)]);
                if (depth != Ps4Depth(x, y, sample) || stencilValue != Ps4Stencil(x, y, sample)) Require(false, "PS4 depth publication placed sample " + std::to_string(sample) + " of " + std::to_string(x) + "," + std::to_string(y) + " where the PS4 layout does not");
            }
        }
    }
    const std::uint32_t expanded = depthOnly ? 0xfffc000fu : 0xfffff3ffu;
    for (std::size_t offset = 0u; offset < metadataBytes; offset += 4u) {
        std::uint32_t word = 0u;
        std::memcpy(&word, metadata.Data() + offset, 4u);
        Require(word == expanded, "PS4 depth publication did not expand the HTILE of the target");
    }
    checkSamples(true);
    for (const auto other : {VkExtent2D{64u, 72u}, VkExtent2D{32u, 120u}, VkExtent2D{16u, 80u}, VkExtent2D{128u, 96u}}) Require(CachedSampledTexture(context, Ps4SampleWords(target.address, other, extent.width, samples, 4u, 7u, planes.depthIndex)) != nullptr, "a PS4 depth target was not sampled through another smaller T#");
    Require(!DepthSurfaceHolds(context, resource, texture.get()), "a PS4 depth target kept the copy of the oldest of five T# sizes");
    const auto depthTiles = GcnTiling(GcnTileMode(planes.depthIndex), 4u, samples);
    if (depthTiles.splitSlices > 1u && depthTiles.blockHeight < extent.height) TargetRefuses([&] { CachedSampledTexture(context, Ps4SampleWords(target.address, {64u, depthTiles.blockHeight}, extent.width, samples, 4u, 7u, planes.depthIndex)); }, "whose split slices lie at another stride than its target's is not implemented");
    if (planes.stencilIndex == 2u) {
        auto other = target;
        other.gcnStencilTileIndex = 1u;
        other.gcnStencilTileSplit = 1u;
        Require(DepthSurfaceView(context, other) != view, "a PS4 depth target rebound with another stencil tile mode kept its native attachment");
    }
    std::printf("PS4 native depth samples=%u depthOnly=%u sampled through a 96x112 T#, published in the PS4 layout\n", samples, depthOnly ? 1u : 0u);
}

enum class Ps4SharedWrite { None, Import, Store };

void CheckPs4SharedBlockClear(Context context, Ps4SharedWrite write) {
    constexpr VkExtent2D extent{128u, 128u};
    constexpr std::uint32_t samples = 2u;
    constexpr std::size_t stencilBytes = 32768u, metadataBytes = 16384u;
    const Ps4Planes planes{1u, 2u, false};
    Require(GcnMultisampleTextureLayout(GcnTileMode(planes.stencilIndex), 1u, samples, extent.width, extent.height).Bytes() == stencilBytes && HtileMetadataBytes(extent) == metadataBytes, "the PS4 shared block fixture does not hold its stencil plane and HTILE");
    TargetMemory memory(extent.width * extent.height * 4u * samples, true, true, true), shared(65536u, true, true, true);
    std::memset(shared.Data(), 0x5a, stencilBytes);
    std::memset(shared.Data() + stencilBytes, 0, metadataBytes);
    const auto target = Ps4Target(memory.Address(), shared.Address(), shared.Address() + stencilBytes, extent, samples, planes);
    Recorder recorder(context);
    recorder.Activate();
    std::optional<DepthRaster> raster;
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); ClearMultisampleTargets(context.device); }
    } cleanup{recorder, context};
    const auto view = DepthSurfaceView(context, target);
    NoteDepthSurfaceWrite(context, target);
    raster.emplace(context, target, view, StencilUse{VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0u}, true);
    raster->RunPixels(recorder.Commands(), Ps4Depth, Ps4Stencil);
    NoteDepthMetadataFill(target.htileAddress, metadataBytes, 0u);
    AgcDriver::GuestMemory::StoreOwnBytes(target.htileAddress, metadataBytes, [&] { std::memset(shared.Data() + stencilBytes, 0, metadataBytes); });
    auto* const byte = reinterpret_cast<volatile std::byte*>(target.stencilAddress);
    if (write == Ps4SharedWrite::Import) {
        Require(AgcDriver::GuestMemory::ImportWatched(target.stencilAddress, stencilBytes, [&] {
            *byte = static_cast<std::byte>(*byte);
            return true;
        }), "PS4 shared block import-window simulation failed");
    }
    if (write == Ps4SharedWrite::Store) {
        *byte = std::byte{0x7e};
        TargetRefuses([&] { DepthSurfaceView(context, target); }, "guest writes over native multisample depth");
        Require(static_cast<std::byte>(*byte) == std::byte{0x7e}, "a refused PS4 depth clear overwrote a CPU store to its stencil plane");
        return;
    }
    Require(DepthSurfaceView(context, target) == view, "a PS4 depth clear over HTILE in the block of the stencil plane replaced its native attachment");
}

void CheckPs4Refusals(Context context, std::uint32_t samples) {
    constexpr VkExtent2D extent{128u, 128u};
    TargetMemory memory(extent.width * extent.height * 4u * samples, true, true, true), stencil(extent.width * extent.height * samples, true, true, true), metadata(65536u, true, true, true);
    std::memset(metadata.Data(), 0, 16384u);
    Recorder recorder(context);
    recorder.Activate();
    struct Cleanup {
        Recorder& recorder;
        Context context;
        ~Cleanup() { recorder.Sync(); ClearCachedTextures(context.device); ClearDepthSurfaces(context.device); }
    } cleanup{recorder, context};
    const auto sampled = [&](const DepthTarget& target, std::uint32_t pitch, std::uint32_t tileIndex) {
        DepthSurfaceView(context, target);
        NoteDepthSurfaceWrite(context, target);
        return CachedSampledTexture(context, Ps4SampleWords(target.address, extent, pitch, samples, 4u, 7u, tileIndex));
    };
    const auto refuses = [&](DepthTarget target, std::string_view reason, std::uint32_t pitch = 128u, std::uint32_t tileIndex = 1u) {
        TargetRefuses([&] { sampled(target, pitch, tileIndex); }, reason);
        ClearDepthSurfaces(context.device);
    };
    auto layered = Ps4Target(memory.Address(), stencil.Address(), metadata.Address(), extent, samples);
    layered.lastSlice = 1u;
    refuses(layered, "PS4 native multisample depth arrays are not implemented");
    refuses(Ps4Target(memory.Address(), stencil.Address(), 0u, extent, samples), "PS4 native multisample depth without HTILE is not implemented");
    refuses(Ps4Target(memory.Address(), 0u, 0u, extent, samples, {1u, 1u, false, VK_FORMAT_D32_SFLOAT}), "PS4 native multisample depth without HTILE is not implemented");
    refuses(Ps4Target(memory.Address(), 0u, metadata.Address(), extent, samples, {1u, 1u, true, VK_FORMAT_D16_UNORM}), "only implemented for D32 S8 targets with HTILE");
    refuses(Ps4Target(memory.Address(), 0u, metadata.Address(), extent, samples, {1u, 1u, true, VK_FORMAT_D32_SFLOAT}), "only implemented for D32 S8 targets with HTILE");
    refuses(Ps4Target(memory.Address(), stencil.Address(), metadata.Address(), extent, samples, {5u, 5u}), "outside the 2D and PRT depth tile modes");
    auto split = Ps4Target(memory.Address(), stencil.Address(), metadata.Address(), extent, samples);
    split.gcnStencilTileSplit = 0u;
    refuses(split, "disagrees with its TILE_SPLIT");
    refuses(Ps4Target(memory.Address(), stencil.Address(), metadata.Address(), extent, samples, samples == 2u ? Ps4Planes{2u, 2u} : Ps4Planes{1u, 2u}), "planes in different macro tile modes");
    auto tall = Ps4Target(memory.Address(), stencil.Address(), metadata.Address(), extent, samples);
    tall.gcnSliceTiles += 1u;
    refuses(tall, "slice size differs from its tile layout");
    refuses(Ps4Target(memory.Address(), stencil.Address(), metadata.Address(), extent, samples), "native multisample depth sampled identity or format mismatch", 256u);
    refuses(Ps4Target(memory.Address(), stencil.Address(), metadata.Address(), extent, samples), "native multisample depth sampled array, mip or layout is not implemented", 128u, 2u);
    const auto target = Ps4Target(memory.Address(), stencil.Address(), metadata.Address(), extent, samples);
    DepthSurfaceView(context, target);
    NoteDepthSurfaceWrite(context, target);
    const auto smaller = Ps4SampleWords(target.address, {96u, 112u}, extent.width, samples, 4u, 7u);
    TargetRefuses([&] { DepthSurfaceFirstSample(context, smaller, DecodeTextureResource(smaller), {}); }, "through a T# smaller than the target is not implemented");
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D tallExtent{128u, 256u};
    TargetMemory tallMemory(tallExtent.width * tallExtent.height * 4u * samples, true, true, true), tallStencil(tallExtent.width * tallExtent.height * samples, true, true, true);
    std::memset(metadata.Data(), 0, 65536u);
    const auto twoRows = Ps4Target(tallMemory.Address(), tallStencil.Address(), metadata.Address(), tallExtent, samples);
    Require(GcnTiling(GcnTileMode(twoRows.gcnDepthTileIndex), 4u, samples).splitSlices > 1u && GcnTiling(GcnTileMode(twoRows.gcnDepthTileIndex), 4u, samples).blockHeight == 128u, "the tall PS4 depth fixture does not split its micro tiles over two macro tile rows");
    DepthSurfaceView(context, twoRows);
    NoteDepthSurfaceWrite(context, twoRows);
    TargetRefuses([&] { CachedSampledTexture(context, Ps4SampleWords(twoRows.address, {128u, 128u}, tallExtent.width, samples, 4u, 7u)); }, "whose split slices lie at another stride than its target's is not implemented");
    ClearDepthSurfaces(context.device);
    std::printf("PS4 native depth refusals checked at %u samples\n", samples);
}

int main(int argc, char** argv) {
    try {
#ifdef __linux__
        const SharedBackingScope sharedBacking;
#endif
        if (argc == 2 && std::string_view(argv[1]) == "--driver-path") return CheckDriverPath(false);
        if (argc == 2 && std::string_view(argv[1]) == "--fill-over-pending-import") return CheckFillOverPendingImports();
        if (argc == 2 && std::string_view(argv[1]) == "--driver-queued-fill") return CheckDriverPath(true);
        if (argc == 2 && std::string_view(argv[1]) == "--d32-clear-publication") return CheckD32ClearPublication();
#ifdef _WIN32
        _putenv_s("APS5_HOT_RELOAD", "1");
#else
        setenv("APS5_HOT_RELOAD", "1", 1);
#endif
        std::unique_ptr<Device> device;
        try { device = std::make_unique<Device>(false, argc == 2 && std::string_view(argv[1]) == "--colour-over-owner"); }
        catch (const std::exception& error) {
            if (std::getenv("ANYPS5_REQUIRE_VULKAN") != nullptr) throw;
            std::printf("skipped, no usable Vulkan device: %s\n", error.what());
            return VulkanTestSkipped;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--initial-owner") {
            auto initialContext = device->GetContext();
            std::unique_lock lock(AgcDriver::GuestMemory::GpuMutex());
            TextureDetiler detiler(initialContext);
            initialContext.detiler = &detiler;
            std::uint32_t checked = 0u, unavailable = 0u;
            for (const auto format : {VK_FORMAT_D16_UNORM, VK_FORMAT_D32_SFLOAT}) {
                for (const auto samples : {2u, 4u, 8u}) {
                    if (!DepthSupported(initialContext, format, samples)) { unavailable += 4u; continue; }
                    for (const bool depthOnly : {false, true}) {
                        for (const bool one : {false, true}) { CheckInitialOwner(initialContext, format, samples, one, depthOnly); ++checked; }
                    }
                }
            }
            std::printf("Native depth initial owner cases checked=%u unavailable=%u\n", checked, unavailable);
            return checked == 0u ? VulkanTestSkipped : 0;
        }
        const auto context = device->GetContext();
        if (argc == 2 && std::string_view(argv[1]) == "--single-sample-reads") {
            std::uint32_t checked = 0u, unavailable = 0u;
            const auto driver = OpenVulkanTestDevice();
            Require(driver != nullptr, "single-sample reads of native depth through the driver require Vulkan");
            Require(DepthSupported(driver->graphicsContext(), VK_FORMAT_D32_SFLOAT, 4u), "single-sample reads of native depth through the driver require sampled D32 with four samples");
            for (const auto samples : {2u, 4u, 8u}) {
                if (!DepthSupported(driver->graphicsContext(), VK_FORMAT_D32_SFLOAT, samples)) {
                    ++unavailable;
                    continue;
                }
                CheckSingleSampleRead(*driver, samples, {5u, 3u}, 0u);
                CheckSingleSampleRead(*driver, samples, {70u, 67u}, 0x8c00u);
                checked += 2u;
            }
            std::printf("Native depth single-sample read cases checked=%u unavailable=%u\n", checked, unavailable);
            return 0;
        }
        if (argc == 1) {
            for (const auto samples : {2u, 4u, 8u}) {
                if (!DepthSupported(context, VK_FORMAT_D32_SFLOAT, samples)) continue;
                CheckWrittenPublication(samples, {5u, 3u}, false, 0u);
                CheckWrittenPublication(samples, {70u, 67u}, true, 0x8c00u);
            }
        }
        if ((argc == 3 || argc == 4) && std::string_view(argv[1]) == "--demand-zero-planes") {
            const bool withStencil = std::string_view(argv[2]) == "stencil";
            Require(withStencil || std::string_view(argv[2]) == "depth", "unknown demand-zero plane mode");
            const bool race = argc == 4 && std::string_view(argv[3]) == "race";
            Require(argc == 3 || race, "unknown demand-zero import mode");
            std::unique_lock lock(AgcDriver::GuestMemory::GpuMutex());
            std::uint32_t checked = 0u;
            for (const auto samples : {2u, 4u, 8u}) {
                if (!DepthSupported(context, HostDepthFormat(context, withStencil ? VK_FORMAT_D32_SFLOAT_S8_UINT : VK_FORMAT_D32_SFLOAT), samples)) continue;
                CheckDemandZeroPlanes(context, samples, withStencil, race);
                ++checked;
            }
            return checked != 0u ? 0 : VulkanTestSkipped;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--ps4") {
            std::unique_lock lock(AgcDriver::GuestMemory::GpuMutex());
            TextureDetiler detiler(context);
            auto publishing = context;
            publishing.detiler = &detiler;
            ShaderRecompiler::SetGcnGuestShaders(true);
            struct Restore {
                ~Restore() { ShaderRecompiler::SetGcnGuestShaders(false); }
            } restore;
            std::uint32_t checked = 0u, refused = 0u;
            for (const auto samples : {2u, 4u, 8u}) {
                if (!DepthSupported(publishing, VK_FORMAT_D32_SFLOAT_S8_UINT, samples) || (publishing.limits.framebufferStencilSampleCounts & samples) == 0u) continue;
                for (const bool depthOnly : {false, true}) {
                    try {
                        CheckPs4Target(publishing, samples, depthOnly);
                    } catch (const std::runtime_error& error) {
                        if (std::string_view(error.what()).find("needs a sampled depth shadow on this device") == std::string_view::npos) throw;
                        std::printf("skipped, the device samples native depth directly: %s\n", error.what());
                        return VulkanTestSkipped;
                    }
                    ++checked;
                }
                if (samples == 2u) {
                    for (const auto write : {Ps4SharedWrite::None, Ps4SharedWrite::Store, Ps4SharedWrite::Import}) {
                        std::printf("PS4 shared block clear, write %d\n", static_cast<int>(write));
                        std::fflush(stdout);
                        CheckPs4SharedBlockClear(publishing, write);
                    }
                }
                if (refused == 0u) {
                    CheckPs4Refusals(publishing, samples);
                    ++refused;
                }
            }
            return checked == 0u ? VulkanTestSkipped : 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--publication") {
            std::unique_lock lock(AgcDriver::GuestMemory::GpuMutex());
            TextureDetiler detiler(context);
            auto publishing = context;
            publishing.detiler = &detiler;
            const auto supported = [&](std::uint32_t samples) { return DepthSupported(context, VK_FORMAT_D32_SFLOAT_S8_UINT, samples) && (context.limits.framebufferStencilSampleCounts & samples) != 0u; };
            Require(supported(4u), "native depth publication requires sampled D32S8 with four samples");
            for (const auto samples : {2u, 4u, 8u}) {
                if (!supported(samples)) continue;
                for (const auto write : {PublicationWrite::None, PublicationWrite::Pages, PublicationWrite::Queued, PublicationWrite::PaddingSameValue}) CheckDepthPublication(publishing, samples, write, samples != 4u);
                CheckDepthPublication(publishing, samples, PublicationWrite::None, samples != 4u, PublicationUnmap::Middle);
                for (const bool depthOnly : {false, true}) {
                    CheckDepthPublication(publishing, samples, PublicationWrite::None, depthOnly, PublicationUnmap::None, PublicationClear::None, nullptr, PublicationClearTiming::Eager, false);
                    for (const auto clear : {PublicationClear::Clear, PublicationClear::Redraw}) CheckDepthPublication(publishing, samples, PublicationWrite::Pages, depthOnly, PublicationUnmap::None, clear);
                    for (const auto clear : {PublicationClear::Clear, PublicationClear::Redraw, PublicationClear::Different}) CheckDepthPublication(publishing, samples, PublicationWrite::None, depthOnly, PublicationUnmap::None, clear);
                    for (const auto timing : {PublicationClearTiming::Deferred, PublicationClearTiming::DeferredQueued}) {
                        CheckDepthPublication(publishing, samples, PublicationWrite::None, depthOnly, PublicationUnmap::None, PublicationClear::Clear, nullptr, timing);
                    }
                }
                CheckDepthPublication(publishing, samples, PublicationWrite::None, true, PublicationUnmap::None, PublicationClear::StencilRedraw);
                for (const auto timing : {PublicationClearTiming::Deferred, PublicationClearTiming::DeferredQueued}) {
                    CheckDepthPublication(publishing, samples, PublicationWrite::None, true, PublicationUnmap::None, PublicationClear::Stencil, nullptr, timing);
                }
            }
            TargetRefuses([&] { CheckDepthPublication(publishing, 4u, PublicationWrite::Pages, false, PublicationUnmap::None, PublicationClear::Clear, nullptr, PublicationClearTiming::Deferred); }, "guest writes over native multisample depth");
            for (const auto clear : {PublicationClear::Stencil, PublicationClear::StencilSameRedraw, PublicationClear::QueuedStencilRedraw}) CheckDepthPublication(publishing, 4u, PublicationWrite::None, true, PublicationUnmap::None, clear);
            {
                int refusedWalks = 0, refusedByCapture = 0;
                bool accepted = false;
                for (captureStoreWalk = 1;; ++captureStoreWalk) {
                    CheckDepthPublication(publishing, 4u, PublicationWrite::StoreInCapture, false);
                    if (captureWalks < captureStoreWalk) break;
                    const bool refused = captureRefusal.find("guest writes") != std::string::npos;
                    Require(refused || captureRefusal.empty(), "a CPU store during the publication capture failed for another reason: " + captureRefusal);
                    Require(!refused || !accepted, "a CPU store during the publication capture was accepted before a later one was refused");
                    accepted |= !refused;
                    refusedWalks += refused;
                    refusedByCapture += captureRefusal.find("guest writes raced native multisample depth publication capture") != std::string::npos;
                }
                std::printf("CPU stores during a publication capture: %d walks, %d refused, %d by the capture\n", captureStoreWalk - 1, refusedWalks, refusedByCapture);
                Require(refusedByCapture != 0, "no CPU store during the publication capture was refused by the capture");
            }
            for (const auto write : {PublicationWrite::StoreBeforeDraw, PublicationWrite::ImportThenStoreBeforeDraw}) CheckDepthPublication(publishing, 4u, write, false);
            for (const auto samples : {2u, 4u, 8u}) {
                if (supported(samples)) CheckDepthPublication(publishing, samples, PublicationWrite::ImportBeforeDraw, samples != 4u);
            }
            for (const bool depthOnly : {false, true}) {
                for (const auto timing : {PublicationClearTiming::Eager, PublicationClearTiming::Deferred}) CheckDepthPublication(publishing, 4u, PublicationWrite::ImportDuringClear, depthOnly, PublicationUnmap::None, PublicationClear::Clear, nullptr, timing);
            }
            CheckGuardedWrite();
            for (const auto write : {PublicationWrite::CopyRace, PublicationWrite::Retired, PublicationWrite::ColorAcquisition, PublicationWrite::DrawAlias, PublicationWrite::DrawPending, PublicationWrite::DriverSameDepth, PublicationWrite::DriverSameStencil, PublicationWrite::DriverSameHtile}) CheckDepthPublication(publishing, 4u, write, true);
            for (const auto write : {PublicationWrite::LateStore, PublicationWrite::PlaneStore}) CheckDepthPublication(publishing, 4u, write, false);
            CheckDepthPublication(publishing, 4u, PublicationWrite::TargetsHeld, false, PublicationUnmap::None, PublicationClear::None, &lock);
            for (const auto samples : {2u, 4u, 8u}) {
                if (supported(samples)) CheckDepthPublication(publishing, samples, PublicationWrite::Reuse, samples != 4u);
            }
            CheckDepthPublication(publishing, 4u, PublicationWrite::Concurrent, false, PublicationUnmap::None, PublicationClear::None, &lock);
            CheckDepthPublication(publishing, 4u, PublicationWrite::SameHtile, false, PublicationUnmap::None, PublicationClear::Clear);
            CheckDepthPublication(publishing, 4u, PublicationWrite::SameDepth, true, PublicationUnmap::None, PublicationClear::Redraw);
            for (const auto unmap : {PublicationUnmap::Head, PublicationUnmap::Tail, PublicationUnmap::EmptyDepth, PublicationUnmap::EmptyStencil, PublicationUnmap::EmptyHtile, PublicationUnmap::Remap, PublicationUnmap::Inaccessible}) CheckDepthPublication(publishing, 4u, PublicationWrite::None, true, unmap);
            CheckDepthPublication(publishing, 4u, PublicationWrite::Completion, true);
            for (const auto write : {PublicationWrite::SameDepth, PublicationWrite::SameStencil, PublicationWrite::SameHtile, PublicationWrite::ChangedHull, PublicationWrite::Possible, PublicationWrite::ImportSameValue, PublicationWrite::ImportThenSameDepth}) CheckDepthPublication(publishing, 4u, write, true);
            CheckDepthPublication(publishing, 4u, PublicationWrite::DccAcquisition, true);
            for (const auto samples : {2u, 4u, 8u}) {
                if (!supported(samples) || (context.limits.framebufferColorSampleCounts & samples) == 0u) continue;
                for (const auto write : {PublicationWrite::AliasImported, PublicationWrite::AliasDrawnAfterImport, PublicationWrite::StencilAliasImported, PublicationWrite::StencilAliasRefilled, PublicationWrite::StencilAliasDrawnAfterImport}) CheckDepthPublication(publishing, samples, write, true);
            }
            for (const auto use : {ReuseCase::VertexRead, ReuseCase::IndexRead, ReuseCase::StorageTexture, ReuseCase::NewDepthTarget, ReuseCase::CpuRead, ReuseCase::DmaCopy, ReuseCase::Rebind, ReuseCase::ShaderBufferRead, ReuseCase::ShaderBufferWrite, ReuseCase::GuestWriteAfterRead, ReuseCase::UndecidedShaderBufferWrite, ReuseCase::SameValueShaderBufferWrite, ReuseCase::TextureRead, ReuseCase::DecidedVertexRead, ReuseCase::DecidedNewDepthTarget, ReuseCase::ClearedNewDepthTarget, ReuseCase::FailedNewDepthTarget, ReuseCase::FailedRewrittenDepthTarget, ReuseCase::FailedPartiallyRewrittenDepthTarget, ReuseCase::FailedDroppedFillDepthTarget, ReuseCase::RewrittenPlanes}) CheckReusePublication(publishing, use);
            return 0;
        }
        CheckDrawFeedback();
        if (argc == 2 && std::string_view(argv[1]) == "--draw-feedback") return 0;
        if (argc == 1) CheckDepthAttachmentAlias();
        if (argc == 1) CheckStorageAliasRetirement();
        std::unique_lock lock(AgcDriver::GuestMemory::GpuMutex());
        Require(DepthSupported(context, VK_FORMAT_D32_SFLOAT, 4u), "the native depth regression requires sampled D32 with four samples");
        if (argc == 2 && std::string_view(argv[1]) == "--clear-refusals") {
            for (const auto& [fault, expected] : std::array{
                     std::pair{ClearFault::PartialStore, "no complete tracked HTILE store"},
                     std::pair{ClearFault::CpuWrite, "CPU writes raced"},
                     std::pair{ClearFault::DepthWrite, "guest writes"},
                     std::pair{ClearFault::BadMetadata, "does not prove its clear value"},
                     std::pair{ClearFault::PossibleStore, "no complete tracked HTILE store"},
                     std::pair{ClearFault::UnprovenDispatch, "incomplete or unproven"},
                     std::pair{ClearFault::PendingWrite, "external GPU writes"},
                     std::pair{ClearFault::Overlap, "native multisample depth clear has not been recorded"}}) {
                TargetRefuses([&] { CheckDepthTarget(context, VK_FORMAT_D32_SFLOAT, 4u, false, true, false, fault, ClearSource::HtileDispatch, lock); }, expected);
                std::printf("Native depth clear fault=%u refused: %s\n", static_cast<std::uint32_t>(fault), expected);
            }
            CheckDepthTarget(context, VK_FORMAT_D32_SFLOAT, 4u, false, true, false, ClearFault::FillDuringClear, ClearSource::HtileDispatch, lock);
            std::puts("Native depth clear superseded by a metadata fill before arming was accepted");
            for (const auto& [fault, expected] : std::array{
                     std::pair{ClearFault::CpuWrite, "CPU writes raced"},
                     std::pair{ClearFault::DepthWrite, "guest writes"},
                     std::pair{ClearFault::BadMetadata, "does not prove its clear value"},
                     std::pair{ClearFault::PendingWrite, "external GPU writes"}}) {
                TargetRefuses([&] { CheckDepthTarget(context, VK_FORMAT_D32_SFLOAT, 4u, false, true, false, fault, ClearSource::QueuedFill, lock); }, expected);
                std::printf("Native depth queued fill fault=%u refused: %s\n", static_cast<std::uint32_t>(fault), expected);
            }
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--publication-without-htile") {
            TextureDetiler detiler(context);
            auto publishing = context;
            publishing.detiler = &detiler;
            const auto supported = [&](std::uint32_t samples) { return DepthSupported(context, VK_FORMAT_D32_SFLOAT_S8_UINT, samples) && (context.limits.framebufferStencilSampleCounts & samples) != 0u; };
            Require(supported(4u), "native depth publication without HTILE requires sampled D32S8 with four samples");
            for (const auto samples : {2u, 4u, 8u}) {
                if (supported(samples)) CheckUniformPlanePublication(publishing, samples, UniformPublication::Read);
            }
            for (const auto mode : {UniformPublication::Pages, UniformPublication::SameValue, UniformPublication::Undecided, UniformPublication::StencilRace, UniformPublication::PlaneStore}) CheckUniformPlanePublication(publishing, 4u, mode);
            const Device sampleDevice(false, true);
            auto importing = sampleDevice.GetContext();
            TextureDetiler sampleDetiler(importing);
            importing.detiler = &sampleDetiler;
            if (DepthSupported(importing, VK_FORMAT_D32_SFLOAT_S8_UINT, 4u) && (importing.limits.framebufferStencilSampleCounts & 4u) != 0u) CheckUniformPlanePublication(importing, 4u, UniformPublication::Undecided);
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--bare-depth-publication") {
            const Device sampleDevice(false, true);
            auto publishing = sampleDevice.GetContext();
            TextureDetiler detiler(publishing);
            publishing.detiler = &detiler;
            Require(DepthSupported(publishing, VK_FORMAT_D32_SFLOAT, 4u), "native D32 publication without stencil or HTILE requires sampled D32 with four samples");
            const bool uneven = publishing.sampleRateShading && publishing.storageImageMultisample && publishing.storageImageWriteWithoutFormat;
            for (const auto samples : {2u, 4u, 8u}) {
                if (!DepthSupported(publishing, VK_FORMAT_D32_SFLOAT, samples)) continue;
                CheckBarePlanePublication(publishing, samples, BarePublication::Uniform);
                if (uneven) CheckBarePlanePublication(publishing, samples, BarePublication::Uneven);
            }
            CheckBarePlanePublication(publishing, 4u, BarePublication::Pages);
            if (!uneven) std::printf("Native D32 without stencil or HTILE publication of uneven planes not checked: the device lacks the import features\n");
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--covered-owner") {
            TextureDetiler detiler(context);
            auto publishing = context;
            publishing.detiler = &detiler;
            std::uint32_t checked = 0u;
            for (const auto samples : {2u, 4u, 8u}) {
                if (!DepthSupported(context, VK_FORMAT_D32_SFLOAT_S8_UINT, samples) || (context.limits.framebufferStencilSampleCounts & samples) == 0u) continue;
                for (const auto mode : {CoveredOwner::SameExtent, CoveredOwner::OtherIdentity, CoveredOwner::Uncovered}) CheckCoveredOwner(publishing, samples, mode);
                ++checked;
            }
            return checked != 0u ? 0 : VulkanTestSkipped;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--smaller-extent") {
            TextureDetiler detiler(context);
            auto publishing = context;
            publishing.detiler = &detiler;
            std::uint32_t checked = 0u;
            for (const auto samples : {2u, 4u, 8u}) {
                if (!DepthSupported(context, VK_FORMAT_D32_SFLOAT_S8_UINT, samples) || (context.limits.framebufferStencilSampleCounts & samples) == 0u) continue;
                CheckSmallerExtent(publishing, samples);
                ++checked;
            }
            return checked != 0u ? 0 : VulkanTestSkipped;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--other-identity") {
            TextureDetiler detiler(context);
            auto publishing = context;
            publishing.detiler = &detiler;
            std::uint32_t checked = 0u;
            for (const auto samples : {2u, 4u, 8u}) {
                if (!DepthSupported(context, VK_FORMAT_D32_SFLOAT_S8_UINT, samples) || (context.limits.framebufferStencilSampleCounts & samples) == 0u) continue;
                for (const auto mode : {OtherIdentity::Published, OtherIdentity::KeptByReuse, OtherIdentity::HeldView, OtherIdentity::RoundTrip, OtherIdentity::StoredOver, OtherIdentity::PendingStorage}) CheckOtherIdentity(publishing, samples, mode);
                ++checked;
            }
            return checked != 0u ? 0 : VulkanTestSkipped;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--colour-over-owner") {
            if (!context.storageImageMultisample || !context.storageImageWriteWithoutFormat) {
                std::puts("native depth under an initial colour import skipped, the device does not enable multisampled formatless storage writes");
                return VulkanTestSkipped;
            }
            TextureDetiler detiler(context);
            auto publishing = context;
            publishing.detiler = &detiler;
            std::uint32_t checked = 0u;
            for (const auto samples : {2u, 4u, 8u}) {
                if (!DepthSupported(context, VK_FORMAT_D32_SFLOAT_S8_UINT, samples) || (context.limits.framebufferStencilSampleCounts & samples) == 0u) continue;
                for (const auto mode : {ColourOver::DepthPlane, ColourOver::StencilPlane, ColourOver::Written, ColourOver::Unwritten, ColourOver::HeldView, ColourOver::StoredOver, ColourOver::PendingStorage, ColourOver::ColourOwner, ColourOver::Unpublishable, ColourOver::UnmappedTail}) CheckColourOverOwner(publishing, samples, mode);
                ++checked;
            }
            return checked != 0u ? 0 : VulkanTestSkipped;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--overwritten-planes") {
            TextureDetiler detiler(context);
            auto publishing = context;
            publishing.detiler = &detiler;
            std::uint32_t checked = 0u;
            for (const auto samples : {2u, 4u, 8u}) {
                if (!DepthSupported(context, VK_FORMAT_D32_SFLOAT_S8_UINT, samples) || (context.limits.framebufferStencilSampleCounts & samples) == 0u) continue;
                for (const auto mode : {OverwrittenPlanes::NextDraw, OverwrittenPlanes::SampledFirst, OverwrittenPlanes::GuestAccess, OverwrittenPlanes::Partial, OverwrittenPlanes::OtherValue, OverwrittenPlanes::GuestWrite, OverwrittenPlanes::PendingStorage}) CheckOverwrittenPlanes(publishing, samples, mode);
                ++checked;
            }
            return checked != 0u ? 0 : VulkanTestSkipped;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--overwritten-published") {
            TextureDetiler detiler(context);
            auto publishing = context;
            publishing.detiler = &detiler;
            std::uint32_t checked = 0u;
            for (const auto samples : {2u, 4u, 8u}) {
                if (!DepthSupported(context, VK_FORMAT_D32_SFLOAT_S8_UINT, samples) || (context.limits.framebufferStencilSampleCounts & samples) == 0u) continue;
                CheckOverwriteOverStorage(publishing, samples, false);
                CheckOverwriteOverStorage(publishing, samples, true);
                ++checked;
            }
            return checked != 0u ? 0 : VulkanTestSkipped;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--single-sample-view") {
            TextureDetiler detiler(context);
            auto publishing = context;
            publishing.detiler = &detiler;
            std::uint32_t checked = 0u;
            for (const auto samples : {2u, 4u, 8u}) {
                if (!DepthSupported(context, VK_FORMAT_D32_SFLOAT_S8_UINT, samples) || (context.limits.framebufferStencilSampleCounts & samples) == 0u) continue;
                CheckSingleSampleView(publishing, samples);
                ++checked;
            }
            return checked != 0u ? 0 : VulkanTestSkipped;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--pending-units") {
            TextureDetiler detiler(context);
            auto publishing = context;
            publishing.detiler = &detiler;
            std::uint32_t checked = 0u;
            for (const auto samples : {2u, 4u, 8u}) {
                if (!DepthSupported(context, VK_FORMAT_D32_SFLOAT_S8_UINT, samples) || (context.limits.framebufferStencilSampleCounts & samples) == 0u) continue;
                CheckPendingUnitsBeyondPlanes(publishing, samples);
                ++checked;
            }
            return checked != 0u ? 0 : VulkanTestSkipped;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--stored-repeat-fill") {
            const auto supported = [&](std::uint32_t samples) { return DepthSupported(context, HostDepthFormat(context, VK_FORMAT_D32_SFLOAT_S8_UINT), samples) && (context.limits.framebufferStencilSampleCounts & samples) != 0u; };
            Require(supported(4u), "the stored repeated HTILE fill regression requires sampled D32S8 with four samples");
            std::uint32_t checked = 0u, unavailable = 0u;
            for (const auto samples : {2u, 4u, 8u}) {
                if (!supported(samples)) { ++unavailable; continue; }
                CheckStoredRepeatFill(context, samples);
                if (DepthSupported(context, VK_FORMAT_D32_SFLOAT, samples)) CheckElidedFillOverArmedClear(context, samples);
                ++checked;
            }
            std::printf("Native depth stored repeated HTILE fill cases checked=%u unavailable=%u\n", checked, unavailable);
            return checked != 0u ? 0 : VulkanTestSkipped;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--uniform-planes") {
            std::uint32_t checked = 0u, unavailable = 0u;
            for (const auto samples : {2u, 4u, 8u}) {
                if (!DepthSupported(context, HostDepthFormat(context, VK_FORMAT_D32_SFLOAT_S8_UINT), samples)) { ++unavailable; continue; }
                CheckUniformPlanesWithoutHtile(context, samples);
                ++checked;
            }
            std::printf("Native depth uniform-plane cases checked=%u unavailable=%u\n", checked, unavailable);
            return checked != 0u ? 0 : VulkanTestSkipped;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--uneven-plane") {
            const Device sampleDevice(false, true);
            auto importing = sampleDevice.GetContext();
            std::unique_lock lock(AgcDriver::GuestMemory::GpuMutex());
            TextureDetiler detiler(importing);
            importing.detiler = &detiler;
            std::uint32_t checked = 0u, unavailable = 0u;
            for (const auto samples : {2u, 4u, 8u}) {
                if (!DepthSupported(importing, HostDepthFormat(importing, VK_FORMAT_D32_SFLOAT), samples)) { ++unavailable; continue; }
                CheckUnevenPlaneWithoutHtile(importing, samples);
                ++checked;
            }
            std::printf("Native depth uneven-plane cases checked=%u unavailable=%u\n", checked, unavailable);
            return checked != 0u ? 0 : VulkanTestSkipped;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--uneven-planes") {
            const Device sampleDevice(false, true);
            auto importing = sampleDevice.GetContext();
            std::unique_lock lock(AgcDriver::GuestMemory::GpuMutex());
            TextureDetiler detiler(importing);
            importing.detiler = &detiler;
            std::uint32_t checked = 0u, unavailable = 0u;
            for (const auto samples : {2u, 4u, 8u}) {
                if (!DepthSupported(importing, HostDepthFormat(importing, VK_FORMAT_D32_SFLOAT_S8_UINT), samples)) { ++unavailable; continue; }
                CheckUnevenPlanesWithStencil(importing, samples);
                auto unshaded = importing;
                unshaded.sampleRateShading = false;
                CheckUnevenPlanesWithStencil(unshaded, samples);
                auto uncounted = importing;
                uncounted.limits.framebufferStencilSampleCounts = 0u;
                CheckUnevenPlanesWithStencil(uncounted, samples);
                ++checked;
            }
            std::printf("Native depth uneven-planes cases checked=%u unavailable=%u\n", checked, unavailable);
            return checked != 0u ? 0 : VulkanTestSkipped;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--expanded-htile") {
            const Device sampleDevice(false, true);
            auto importing = sampleDevice.GetContext();
            std::unique_lock lock(AgcDriver::GuestMemory::GpuMutex());
            TextureDetiler detiler(importing);
            importing.detiler = &detiler;
            std::uint32_t checked = 0u, unavailable = 0u;
            for (const auto samples : {2u, 4u, 8u}) {
                for (const bool withStencil : {false, true}) {
                    const auto format = withStencil ? VK_FORMAT_D32_SFLOAT_S8_UINT : VK_FORMAT_D32_SFLOAT;
                    if (HostDepthFormat(importing, format) != format || !DepthSupported(importing, format, samples) || !UnevenPlaneImports(importing, {129u, 67u}, samples).depth) { ++unavailable; continue; }
                    CheckExpandedHtilePlanes(importing, samples, withStencil);
                    ++checked;
                }
                if (!DepthSupported(importing, VK_FORMAT_D32_SFLOAT, samples) || (importing.limits.framebufferColorSampleCounts & samples) == 0u) { ++unavailable; continue; }
                for (const std::size_t colorTargets : {1u, 2u}) {
                    CheckExpandedHtileUnderColorTargets(importing, samples, colorTargets);
                    ++checked;
                }
            }
            std::printf("Native depth expanded-HTILE cases checked=%u unavailable=%u\n", checked, unavailable);
            return checked != 0u ? 0 : VulkanTestSkipped;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--under-color-targets") {
            const Device sampleDevice(false, true);
            auto importing = sampleDevice.GetContext();
            std::unique_lock lock(AgcDriver::GuestMemory::GpuMutex());
            TextureDetiler detiler(importing);
            importing.detiler = &detiler;
            std::uint32_t checked = 0u, unavailable = 0u;
            for (const auto format : {VK_FORMAT_D16_UNORM, VK_FORMAT_D32_SFLOAT}) {
                for (const auto samples : {2u, 4u, 8u}) {
                    if (HostDepthFormat(importing, format) != format || !DepthSupported(importing, format, samples) || (importing.limits.framebufferColorSampleCounts & samples) == 0u) { ++unavailable; continue; }
                    for (const auto which : {UnderColorTargets::Imported, UnderColorTargets::NextFrame, UnderColorTargets::PublishedNextFrame, UnderColorTargets::ResidentNextFrame, UnderColorTargets::DrawnAfterClear, UnderColorTargets::Published, UnderColorTargets::HtileUnstored, UnderColorTargets::HtilePartlyStored, UnderColorTargets::OtherSamples, UnderColorTargets::DrawnAfterImport, UnderColorTargets::NewTargetAfterImport, UnderColorTargets::FillOverPlaneAfterImport}) {
                        if ((which == UnderColorTargets::Published || which == UnderColorTargets::NextFrame || which == UnderColorTargets::PublishedNextFrame) && format == VK_FORMAT_D16_UNORM) continue;
                        if (which == UnderColorTargets::OtherSamples && (importing.limits.framebufferColorSampleCounts & (samples == 4u ? 2u : 4u)) == 0u) { ++unavailable; continue; }
                        CheckDepthUnderColorTargets(importing, format, samples, which);
                        ++checked;
                    }
                }
            }
            for (const auto samples : {2u, 4u, 8u}) {
                if ((importing.limits.framebufferColorSampleCounts & samples) == 0u || !DepthSupported(importing, VK_FORMAT_D32_SFLOAT, samples)) { unavailable += 3u; continue; }
                CheckFillsUnderColorTargets(importing, samples);
                CheckPlainDepthUnderColorTargets(importing, samples, false);
                checked += 2u;
                if (HostDepthFormat(importing, VK_FORMAT_D32_SFLOAT_S8_UINT) != VK_FORMAT_D32_SFLOAT_S8_UINT || !DepthSupported(importing, VK_FORMAT_D32_SFLOAT_S8_UINT, samples) || (importing.limits.framebufferStencilSampleCounts & samples) == 0u) { ++unavailable; continue; }
                CheckPlainDepthUnderColorTargets(importing, samples, true);
                ++checked;
            }
            std::printf("Native depth under two colour targets cases checked=%u unavailable=%u\n", checked, unavailable);
            return checked != 0u ? 0 : VulkanTestSkipped;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--htile-plane-alias") {
            const auto supported = [&](std::uint32_t samples) { return DepthSupported(context, HostDepthFormat(context, VK_FORMAT_D32_SFLOAT_S8_UINT), samples) && (context.limits.framebufferStencilSampleCounts & samples) != 0u && (context.limits.framebufferColorSampleCounts & samples) != 0u; };
            Require(supported(4u), "the aliased HTILE depth-plane regression requires sampled D32S8 and multisampled colour with four samples");
            std::uint32_t checked = 0u, unavailable = 0u;
            for (const auto samples : {2u, 4u, 8u}) {
                if (!supported(samples)) { ++unavailable; continue; }
                CheckHtileAliasedDepth(context, samples);
                ++checked;
            }
            std::printf("Native depth HTILE-plane alias cases checked=%u unavailable=%u\n", checked, unavailable);
            return checked != 0u ? 0 : VulkanTestSkipped;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--uniform-plane-alias") {
            const auto supported = [&](std::uint32_t samples) { return DepthSupported(context, HostDepthFormat(context, VK_FORMAT_D32_SFLOAT_S8_UINT), samples) && (context.limits.framebufferColorSampleCounts & samples) != 0u; };
            Require(supported(4u), "the aliased uniform depth-plane regression requires sampled D32S8 and multisampled colour with four samples");
            std::uint32_t checked = 0u, unavailable = 0u;
            for (const auto samples : {2u, 4u, 8u}) {
                if (!supported(samples)) { ++unavailable; continue; }
                CheckUniformPlaneAliasedDepth(context, samples);
                ++checked;
            }
            std::printf("Native depth uniform-plane alias cases checked=%u unavailable=%u\n", checked, unavailable);
            return checked != 0u ? 0 : VulkanTestSkipped;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--clears") {
            CheckClearDispatch();
            std::uint32_t checked = 0u, unavailable = 0u;
            for (const auto format : {VK_FORMAT_D16_UNORM, VK_FORMAT_D32_SFLOAT}) {
                for (const auto samples : {2u, 4u, 8u}) {
                    if (!DepthSupported(context, format, samples)) { unavailable += 12u; continue; }
                    for (const bool depthOnly : {false, true}) {
                        for (const bool one : {false, true}) {
                            for (const auto source : {ClearSource::HtileDispatch, ClearSource::Fill, ClearSource::QueuedFill}) { CheckDepthTarget(context, format, samples, one, true, depthOnly, ClearFault::None, source, lock); ++checked; }
                        }
                    }
                }
            }
            CheckDepthTarget(context, VK_FORMAT_D32_SFLOAT, 4u, false, true, false, ClearFault::CompletedPossibleStore, ClearSource::HtileDispatch, lock);
            CheckDepthTarget(context, VK_FORMAT_D32_SFLOAT, 4u, false, true, false, ClearFault::SupersededClear, ClearSource::HtileDispatch, lock);
            ++checked;
            CheckDepthTarget(context, VK_FORMAT_D32_SFLOAT, 4u, false, true, false, ClearFault::ImportWindowWrite, ClearSource::HtileDispatch, lock);
            ++checked;
            if (FixtureImportsInPlace()) {
                CheckDepthTarget(context, VK_FORMAT_D32_SFLOAT, 4u, false, true, false, ClearFault::DriverDispatch, ClearSource::HtileDispatch, lock);
                if (driverClearUnavailable) ++unavailable;
                else ++checked;
            } else {
                std::puts("skipped native depth clear through the driver: /dev/udmabuf cannot be opened and the fixture is not imported in place without it");
            }
            std::printf("Native depth completed clear cases checked=%u unavailable=%u\n", checked, unavailable);
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--stencil") {
            const auto supported = [&](std::uint32_t samples) { return DepthSupported(context, VK_FORMAT_D32_SFLOAT_S8_UINT, samples) && (context.limits.framebufferStencilSampleCounts & samples) != 0u; };
            Require(supported(4u), "the native depth-stencil regression requires sampled D32S8 with four samples");
            std::uint32_t checked = 0u, unavailable = 0u;
            for (const auto samples : {2u, 4u, 8u}) {
                if (!supported(samples)) { unavailable += 8u; continue; }
                for (const bool one : {false, true}) {
                    for (const bool filling : {false, true}) {
                        for (const bool pipeAligned : {true, false}) { CheckStencilTarget(context, samples, one, filling, StencilFault::None, pipeAligned); ++checked; }
                    }
                }
            }
            for (const auto& [fault, filling, expected] : std::array{
                     std::tuple{StencilFault::DepthWord, false, "native multisample depth initial HTILE does not prove its clear value"},
                     std::tuple{StencilFault::MixedDepth, false, "native multisample depth initial HTILE does not prove its clear value"},
                     std::tuple{StencilFault::StencilWord, false, "native multisample stencil initial HTILE does not prove its clear value"},
                     std::tuple{StencilFault::PartialStencil, false, "native multisample stencil initial HTILE does not prove its clear value"},
                     std::tuple{StencilFault::UnwatchedStencil, false, "watched accessible guest memory"},
                     std::tuple{StencilFault::StencilWrite, false, "guest writes over native multisample depth"},
                     std::tuple{StencilFault::StencilQueued, false, "external GPU writes"},
                     std::tuple{StencilFault::FillPartial, true, "metadata fill transition"},
                     std::tuple{StencilFault::FillDepthWord, true, "native multisample depth completed HTILE does not prove its clear value"},
                     std::tuple{StencilFault::FillStencilWord, true, "native multisample stencil completed HTILE does not prove its clear value"},
                     std::tuple{StencilFault::FillPartialStore, true, "no complete tracked HTILE store"},
                     std::tuple{StencilFault::FillCpuWrite, true, "CPU writes raced"},
                     std::tuple{StencilFault::FillStencilWrite, true, "guest writes over native multisample depth"},
                     std::tuple{StencilFault::MaskClear, true, "HTILE mask clear of a stencil surface"}}) {
                TargetRefuses([&] { CheckStencilTarget(context, 4u, false, filling, fault); }, expected);
                std::printf("Native depth-stencil fault=%u refused: %s\n", static_cast<std::uint32_t>(fault), expected);
            }
            TargetRefuses([&] { CheckStencilTarget(context, 4u, false, false, StencilFault::HtileWord, false); }, "native multisample depth HTILE that is not pipe-aligned holds more than one word");
            CheckStencilTarget(context, 4u, false, true, StencilFault::HtileWord);
            CheckStencilTarget(context, 4u, false, true, StencilFault::HtileNeighbour, false);
            CheckStencilTarget(context, 4u, false, true, StencilFault::FillOverlap);
            std::puts("Native depth-stencil superseding repeated HTILE fill was accepted");
            std::printf("Native depth-stencil cases checked=%u unavailable=%u\n", checked, unavailable);
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--separate-stencil") {
            const auto supported = [&](std::uint32_t samples) { return DepthSupported(context, VK_FORMAT_D32_SFLOAT_S8_UINT, samples) && (context.limits.framebufferStencilSampleCounts & samples) != 0u; };
            Require(supported(4u), "the native separate stencil regression requires sampled D32S8 with four samples");
            std::uint32_t checked = 0u, unavailable = 0u;
            for (const auto samples : {2u, 4u, 8u}) {
                if (!supported(samples)) { unavailable += 16u; continue; }
                for (const bool one : {false, true}) {
                    for (const auto fill : {PlaneFill::None, PlaneFill::Htile, PlaneFill::Stencil, PlaneFill::Both}) {
                        for (const bool pipeAligned : {true, false}) { CheckSeparateStencilTarget(context, samples, one, fill, PlaneFault::None, pipeAligned); ++checked; }
                    }
                }
            }
            for (const auto& [fault, expected] : std::array{
                     std::pair{PlaneFault::StencilWrite, "guest writes over native multisample depth"},
                     std::pair{PlaneFault::UnwatchedStencil, "watched accessible guest memory"}}) {
                TargetRefuses([&] { CheckSeparateStencilTarget(context, 4u, false, PlaneFill::None, fault); }, expected);
                std::printf("Native depth with a separate stencil plane fault=%u refused: %s\n", static_cast<std::uint32_t>(fault), expected);
            }
            for (const auto samples : {2u, 4u, 8u}) {
                if (!supported(samples)) { unavailable += 1u; continue; }
                CheckSeparateStencilTarget(context, samples, true, PlaneFill::None, PlaneFault::StencilSameValueStore);
                ++checked;
            }
            TargetRefuses([&] { CheckSeparateStencilTarget(context, 4u, true, PlaneFill::None, PlaneFault::StencilOtherValueStore); }, "guest writes raced native multisample depth import");
            std::printf("Native depth with a separate stencil plane stored the clear value again during import: imported; stored another value: refused\n");
            for (const auto& [fault, expected] : std::array{
                     std::pair{PlaneFault::HtileWord, "native multisample depth HTILE that is not pipe-aligned holds more than one word"}}) {
                TargetRefuses([&] { CheckSeparateStencilTarget(context, 4u, false, PlaneFill::None, fault, false); }, expected);
                std::printf("Native depth with a separate stencil plane fault=%u refused: %s\n", static_cast<std::uint32_t>(fault), expected);
            }
            for (const auto& [fault, expected] : std::array{
                     std::pair{PlaneFault::PartialStencilFill, "native multisample stencil plane partial fill transition is not implemented"},
                     std::pair{PlaneFault::StencilFillPattern, "native multisample stencil plane fill of more than one byte value is not implemented"},
                     std::pair{PlaneFault::StencilFillUnstored, "native multisample stencil plane fill has no complete tracked store"},
                     std::pair{PlaneFault::StencilFillCpuWrite, "CPU writes raced native multisample stencil plane fill"}}) {
                TargetRefuses([&] { CheckSeparateStencilTarget(context, 4u, true, PlaneFill::Stencil, fault, false); }, expected);
                std::printf("Native depth with a separate stencil plane fill fault=%u refused: %s\n", static_cast<std::uint32_t>(fault), expected);
            }
            CheckSeparateStencilTarget(context, 4u, true, PlaneFill::Stencil, PlaneFault::StencilFillStoredFirst, false);
            std::puts("Native depth with a separate stencil plane accepted a fill stored before its note");
            CheckSeparateStencilTarget(context, 4u, true, PlaneFill::Stencil, PlaneFault::UnmappedPartialStencilFill, false);
            std::puts("Native depth with a separate stencil plane ignored a partial fill over its unmapped stencil plane");
            CheckSeparateStencilTarget(context, 4u, true, PlaneFill::None, PlaneFault::UnmappedPartialHtileFill, false);
            std::puts("Native depth with a separate stencil plane ignored a partial fill over its unmapped HTILE");
            for (const auto samples : {2u, 4u}) {
                if (supported(samples)) CheckStencilFillKeepsRenderedLocations(context, samples);
            }
            for (const bool pipeAligned : {true, false}) CheckSeparateStencilTarget(context, 4u, true, PlaneFill::None, PlaneFault::ReleasedStencil, pipeAligned);
            std::puts("Native depth with a separate stencil plane stayed sampled after the guest released its stencil plane");
            for (const auto samples : {2u, 4u, 8u}) {
                if (!supported(samples)) { unavailable += 4u; continue; }
                for (const auto path : {GhostFill::Stored, GhostFill::QueuedAfterNote, GhostFill::QueuedBeforeNote, GhostFill::QueuedNotedTwice}) { CheckGhostSequence(context, samples, path); ++checked; }
            }
            for (const auto fault : {GhostFault::LaterStencilWrite, GhostFault::OtherHtileWord, GhostFault::PartialHtileFill}) {
                TargetRefuses([&] { CheckGhostSequence(context, 4u, GhostFill::QueuedAfterNote, fault); }, "external GPU writes over native multisample depth are not implemented");
                std::printf("Native depth after HTILE and stencil plane fills fault=%u refused: external GPU writes over native multisample depth are not implemented\n", static_cast<std::uint32_t>(fault));
            }
            for (const auto path : {GhostFill::Stored, GhostFill::QueuedAfterNote}) {
                CheckGhostSequence(context, 4u, path, GhostFault::UnwrittenReach);
                std::printf("Native depth after HTILE and stencil plane fills path=%u waited for a pending raw-pointer reach over the target that stored nothing there and sampled it\n", static_cast<std::uint32_t>(path));
            }
            TargetRefuses([&] { CheckGhostSequence(context, 4u, GhostFill::Stored, GhostFault::WrittenReach); }, "external GPU writes over native multisample depth are not implemented");
            std::puts("Native depth after HTILE and stencil plane fills refused a pending raw-pointer reach whose use stored into the depth plane: external GPU writes over native multisample depth are not implemented");
            for (const auto path : {GhostFill::Stored, GhostFill::QueuedNotedTwice}) {
                CheckGhostSequence(context, 4u, path, GhostFault::RepeatedStencilNote);
                std::printf("Native depth after HTILE and stencil plane fills path=%u superseded a stencil plane fill noted twice without a write between\n", static_cast<std::uint32_t>(path));
            }
            for (const auto path : {GhostFill::Stored, GhostFill::QueuedAfterNote}) {
                TargetRefuses([&] { CheckGhostSequence(context, 4u, path, GhostFault::CreationRefused); }, "native multisample depth HTILE that is not pipe-aligned holds more than one word");
                std::printf("Native depth after HTILE and stencil plane fills path=%u kept its creation refusal: native multisample depth HTILE that is not pipe-aligned holds more than one word\n", static_cast<std::uint32_t>(path));
            }
            std::printf("Native depth with a separate stencil plane cases checked=%u unavailable=%u\n", checked, unavailable);
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--separate-stencil-values") {
            const Device sampleDevice(false, true);
            auto importing = sampleDevice.GetContext();
            std::unique_lock lock(AgcDriver::GuestMemory::GpuMutex());
            TextureDetiler detiler(importing);
            importing.detiler = &detiler;
            std::uint32_t checked = 0u, unavailable = 0u;
            for (const auto samples : {2u, 4u, 8u}) {
                if (!DepthSupported(importing, VK_FORMAT_D32_SFLOAT_S8_UINT, samples) || (importing.limits.framebufferStencilSampleCounts & importing.limits.sampledImageStencilSampleCounts & samples) == 0u) { ++unavailable; continue; }
                CheckSeparateStencilValues(importing, samples);
                auto unshaded = importing;
                unshaded.sampleRateShading = false;
                CheckSeparateStencilValues(unshaded, samples);
                if (samples == 4u && UnevenPlaneImports(importing, {129u, 3u}, samples).stencil) CheckSeparateStencilPublication(importing);
                ++checked;
            }
            std::printf("Native depth separate stencil value cases checked=%u unavailable=%u\n", checked, unavailable);
            return checked != 0u ? 0 : VulkanTestSkipped;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--aliased-stencil") {
            const auto supported = [&](std::uint32_t samples) { return DepthSupported(context, VK_FORMAT_D32_SFLOAT_S8_UINT, samples) && (context.limits.framebufferStencilSampleCounts & samples) != 0u && (context.limits.framebufferColorSampleCounts & samples) != 0u; };
            Require(supported(4u), "the aliased stencil plane regression requires sampled D32S8 and multisampled colour with four samples");
            const auto refusal = stencilAliasRefusal;
            std::uint32_t checked = 0u, unavailable = 0u;
            for (const auto samples : {2u, 4u, 8u}) {
                if (!supported(samples)) { unavailable += 13u; continue; }
                CheckAliasedStencil(context, samples, AliasCase::Cleared);
                CheckAliasedStencil(context, samples, AliasCase::SecondTarget, 0u, false);
                CheckAliasedStencil(context, samples, AliasCase::SecondTargetAfterImport);
                checked += 3u;
                for (const auto which : {AliasCase::Drawn, AliasCase::DrawnAfterClear}) {
                    for (const bool filled : {true, false}) { CheckAliasedStencil(context, samples, which, 0u, filled); ++checked; }
                }
                CheckAliasedStencil(context, samples, AliasCase::OtherFormat, 0u, false);
                TargetRefuses([&] { CheckAliasedStencil(context, samples, AliasCase::OtherFormat); }, refusal);
                std::printf("Native depth with an aliased stencil plane samples=%u case=%u refused the whole-plane fill its colour target cannot confirm: %s\n", samples, static_cast<std::uint32_t>(AliasCase::OtherFormat), refusal.data());
                checked += 2u;
                for (const auto colorSamples : {2u, 4u, 8u}) {
                    if (colorSamples == samples) continue;
                    if ((context.limits.framebufferColorSampleCounts & colorSamples) == 0u) { unavailable += 2u; continue; }
                    CheckAliasedStencil(context, samples, AliasCase::OtherSamples, colorSamples, false);
                    TargetRefuses([&] { CheckAliasedStencil(context, samples, AliasCase::OtherSamples, colorSamples); }, refusal);
                    std::printf("Native depth with an aliased stencil plane samples=%u colour samples=%u refused the whole-plane fill its colour target cannot confirm: %s\n", samples, colorSamples, refusal.data());
                    checked += 2u;
                }
            }
            std::printf("Native depth with an aliased stencil plane cases checked=%u unavailable=%u\n", checked, unavailable);
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--stencil-plane-memory-read") {
            std::uint32_t checked = 0u;
            for (const auto samples : {2u, 4u, 8u}) {
                if (!DepthSupported(context, VK_FORMAT_D32_SFLOAT_S8_UINT, samples) || (context.limits.framebufferStencilSampleCounts & samples) == 0u) continue;
                CheckStencilPlaneMemoryRead(context, samples);
                ++checked;
            }
            Require(checked != 0u, "no sampled multisampled D32S8 for the stencil plane memory read check");
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--stencil-view") {
            const auto supported = [&](std::uint32_t samples) { return DepthSupported(context, VK_FORMAT_D32_SFLOAT_S8_UINT, samples) && (context.limits.framebufferStencilSampleCounts & samples) != 0u && (context.limits.sampledImageStencilSampleCounts & samples) != 0u; };
            Require(supported(4u), "the native stencil view regression requires sampled D32S8 depth and stencil with four samples");
            std::uint32_t checked = 0u, unavailable = 0u;
            for (const auto samples : {2u, 4u, 8u}) {
                if (!supported(samples)) { ++unavailable; continue; }
                CheckStencilView(context, samples);
                ++checked;
            }
            std::printf("Native D32S8 stencil view cases checked=%u unavailable=%u\n", checked, unavailable);
            return 0;
        }
        if (argc == 3 && std::string_view(argv[1]) == "--aliased-depth") {
            const std::string_view layoutName(argv[2]);
            Require(layoutName == "depth-only" || layoutName == "stencil" || layoutName == "no-stencil", "--aliased-depth takes depth-only, stencil or no-stencil");
            const auto wanted = layoutName == "depth-only" ? HtileLayout::DepthOnly : layoutName == "stencil" ? HtileLayout::Stencil : HtileLayout::NoStencil;
            const auto supported = [&](std::uint32_t samples, HtileLayout layout) { return DepthSupported(context, layout == HtileLayout::NoStencil ? VK_FORMAT_D32_SFLOAT : VK_FORMAT_D32_SFLOAT_S8_UINT, samples) && (layout == HtileLayout::NoStencil || (context.limits.framebufferStencilSampleCounts & samples) != 0u) && (context.limits.framebufferColorSampleCounts & samples) != 0u; };
            Require(supported(4u, HtileLayout::DepthOnly), "the aliased depth plane regression requires sampled D32S8 and multisampled colour with four samples");
            std::uint32_t checked = 0u, unavailable = 0u;
            for (const auto samples : {2u, 4u, 8u}) {
                for (const auto& htile : aliasedDepthHtiles) {
                    if (htile.layout != wanted) continue;
                    const bool stencilInHtile = htile.layout == HtileLayout::Stencil;
                    if (!supported(samples, htile.layout)) { unavailable += stencilInHtile ? 29u : 27u; continue; }
                    for (const auto which : {DepthAliasCase::Mismatched, DepthAliasCase::Matching, DepthAliasCase::Partial, DepthAliasCase::Unchanged, DepthAliasCase::DrawnBeforeImport, DepthAliasCase::DrawnAfterImport, DepthAliasCase::NewTargetAfterImport, DepthAliasCase::SameFillAfterImport, DepthAliasCase::OtherFillAfterImport, DepthAliasCase::PartialFillAfterImport, DepthAliasCase::DrawnThenSameFill, DepthAliasCase::HtileWordThenSameFill, DepthAliasCase::NegativeZeroFill, DepthAliasCase::NanFill, DepthAliasCase::FillShortOfAlias, DepthAliasCase::PartialThenSameFill, DepthAliasCase::OtherThenSameFill, DepthAliasCase::DoubleSameFill, DepthAliasCase::TripleSameFill, DepthAliasCase::SameOtherSameFill, DepthAliasCase::SamePartialSameFill, DepthAliasCase::SameDrawSameFill, DepthAliasCase::UnknownThenPartialFill}) { CheckAliasedDepth(context, samples, htile, which); ++checked; }
                    for (const auto which : {DepthAliasCase::UnprovenWord, DepthAliasCase::OtherClearWord}) {
                        TargetRefuses([&] { CheckAliasedDepth(context, samples, htile, which); }, unprovenHtileRefusal);
                        std::printf("Native depth with an aliased depth plane samples=%u clear=%u htile=%u word=0x%08x case=%u refused: %s\n", samples, htile.one, static_cast<std::uint32_t>(htile.layout), htile.word, static_cast<std::uint32_t>(which), unprovenHtileRefusal.data());
                        ++checked;
                    }
                    if (stencilInHtile) {
                        for (const auto& [which, refusal] : {std::pair{DepthAliasCase::StencilWord, unprovenStencilHtileRefusal}, std::pair{DepthAliasCase::AliasedStencilPlane, stencilAliasRefusal}}) {
                            TargetRefuses([&] { CheckAliasedDepth(context, samples, htile, which); }, refusal);
                            std::printf("Native depth with an aliased depth plane samples=%u clear=%u htile=%u word=0x%08x case=%u refused: %s\n", samples, htile.one, static_cast<std::uint32_t>(htile.layout), htile.word, static_cast<std::uint32_t>(which), refusal.data());
                            ++checked;
                        }
                    }
                    for (const auto colorSamples : {2u, 4u, 8u}) {
                        if (colorSamples == samples) continue;
                        if ((context.limits.framebufferColorSampleCounts & colorSamples) == 0u) { ++unavailable; continue; }
                        TargetRefuses([&] { CheckAliasedDepth(context, samples, htile, DepthAliasCase::OtherSamples, colorSamples); }, depthAliasRefusal);
                        std::printf("Native depth with an aliased depth plane samples=%u colour samples=%u clear=%u htile=%u word=0x%08x refused: %s\n", samples, colorSamples, htile.one, static_cast<std::uint32_t>(htile.layout), htile.word, depthAliasRefusal.data());
                        ++checked;
                    }
                }
            }
            std::printf("Native depth with an aliased depth plane, %s HTILE, cases checked=%u unavailable=%u\n", argv[2], checked, unavailable);
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--clear-supersedes-plane-writes") {
            std::uint32_t checked = 0u;
            for (const auto samples : {2u, 4u, 8u}) {
                if (!DepthSupported(context, VK_FORMAT_D32_SFLOAT, samples)) continue;
                for (const bool queued : {true, false}) CheckClearSupersedesPlaneWrites(context, samples, queued);
                for (const bool queued : {true, false}) CheckClearDispatchSupersedesPlaneWrites(context, samples, queued);
                ++checked;
            }
            Require(checked != 0u, "no sampled multisampled D32 depth for the superseded plane write check");
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--released-depth-plane-clear") {
            std::unique_lock lock(AgcDriver::GuestMemory::GpuMutex());
            TextureDetiler detiler(context);
            auto publishing = context;
            publishing.detiler = &detiler;
            std::uint32_t checked = 0u;
            for (const auto samples : {2u, 4u, 8u}) {
                if (!DepthSupported(publishing, VK_FORMAT_D32_SFLOAT_S8_UINT, samples)) continue;
                CheckClearOverReleasedDepthPlane(publishing, samples);
                ++checked;
            }
            Require(checked != 0u, "no sampled multisampled D32S8 depth for the released depth plane clear check");
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--expand-gate") {
            const auto supported = [&](std::uint32_t samples, bool stencilPlane) { return DepthSupported(context, stencilPlane ? VK_FORMAT_D32_SFLOAT_S8_UINT : VK_FORMAT_D32_SFLOAT, samples) && (!stencilPlane || (context.limits.framebufferStencilSampleCounts & samples) != 0u); };
            Require(supported(4u, true), "the in-place expand gate regression requires sampled D32S8 with four samples");
            std::uint32_t checked = 0u, unavailable = 0u;
            for (const auto samples : {2u, 4u, 8u}) {
                for (const bool stencilPlane : {false, true}) {
                    if (!supported(samples, stencilPlane)) { ++unavailable; continue; }
                    CheckExpandGate(context, samples, stencilPlane);
                    if (stencilPlane) CheckStencilInHtileExpandGate(context, samples);
                    ++checked;
                }
            }
            std::printf("Native depth in-place expand gate cases checked=%u unavailable=%u\n", checked, unavailable);
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--discarded-clear") {
            CheckDepthTarget(context, VK_FORMAT_D32_SFLOAT, 4u, false, true, false, ClearFault::DiscardedArm, ClearSource::HtileDispatch, lock);
            CheckDepthTarget(context, VK_FORMAT_D32_SFLOAT, 4u, false, true, false, ClearFault::DiscardedDispatch, ClearSource::HtileDispatch, lock);
            if (driverClearUnavailable) return VulkanTestSkipped;
            std::puts("Native depth clear dispatch in a discarded batch checked");
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--buffer-clear") {
            if (!FixtureImportsInPlace()) {
                std::puts("skipped, /dev/udmabuf cannot be opened and the fixture is not imported in place without it");
                return VulkanTestSkipped;
            }
            CheckDepthTarget(context, VK_FORMAT_D32_SFLOAT, 4u, false, true, false, ClearFault::DriverBufferDispatch, ClearSource::HtileDispatch, lock);
            if (driverClearUnavailable) return VulkanTestSkipped;
            std::puts("Native depth clear by the buffer HTILE mask kernel through PM4 checked");
            return 0;
        }
        Require(argc == 1 || (argc == 2 && std::string_view(argv[1]) == "--retirement"), "invalid native depth fixture arguments");
        if (argc == 2) {
            std::uint32_t checked = 0u, unavailable = 0u;
            for (const auto format : {VK_FORMAT_D16_UNORM, VK_FORMAT_D32_SFLOAT}) {
                for (const auto samples : {2u, 4u, 8u}) {
                    if (!DepthSupported(context, format, samples)) { unavailable += 7u; continue; }
                    for (std::uint32_t mode = 0u; mode < 7u; ++mode) { CheckRetirement(context, format, samples, mode); ++checked; }
                }
            }
            std::printf("Native depth retirement cases checked=%u unavailable=%u\n", checked, unavailable);
            return 0;
        }
        std::uint32_t checked = 0u, unavailable = 0u;
        for (const auto format : {VK_FORMAT_D16_UNORM, VK_FORMAT_D32_SFLOAT}) {
            for (const auto samples : {2u, 4u, 8u}) {
                if (!DepthSupported(context, format, samples)) { unavailable += 4u; continue; }
                for (const bool one : {false, true}) {
                    for (const bool iterate256 : {true, false}) { CheckDepthTarget(context, format, samples, one, false, std::nullopt, ClearFault::None, ClearSource::HtileDispatch, lock, iterate256); ++checked; }
                }
                CheckHtileRouting(context, format, samples);
                CheckSampleBesideHtileOwner(context, format, samples);
                CheckUnwrittenGuestAccess(context, format, samples);
            }
        }
        {
            const Device importing(true);
            const auto importContext = importing.GetContext();
            for (const auto format : {VK_FORMAT_D16_UNORM, VK_FORMAT_D32_SFLOAT}) {
                for (const auto samples : {2u, 4u, 8u}) {
                    if (DepthSupported(importContext, format, samples)) CheckBufferWrites(importContext, format, samples);
                }
            }
        }
        CheckEligibility(context);
        std::printf("Native multisampled depth cases checked=%u unavailable=%u\n", checked, unavailable);
        return 0;
    } catch (const std::exception& error) { std::fprintf(stderr, "%s\n", error.what()); return 1; }
}
