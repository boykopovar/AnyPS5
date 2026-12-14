#include "prx/libSceAgcDriver/Execution/include/DisplayBuffer.hpp"
#include "prx/libSceAgcDriver/Execution/include/GpuIndex.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceOverlay.hpp"
#include "prx/libSceAgcDriver/Execution/include/Presentation.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "VulkanTestDevice.hpp"
#include <SDL_loadso.h>
#ifdef _WIN32
#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <SDL_vulkan.h>
#include <windows.h>
#endif
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using AgcDriver::VulkanDevice;
constexpr std::uint64_t DisplayFormat = 0x8000000000000000ull;
constexpr std::size_t PlaneOffset = 40u * 65536u;
constexpr std::size_t BlockBytes = 80u * 65536u;

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(65536, BlockBytes));
#endif
        Require(block != nullptr, "FSR with an overlay plane: cannot allocate the guest block");
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        VirtualFree(block, 0, MEM_RELEASE);
#else
        std::free(block);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint8_t* Data() { return block; }

private:
    std::uint8_t* block = nullptr;
};

std::uint64_t AddressOf(const void* data) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
}

struct Headless {
    std::uint32_t width;
    std::uint32_t height;
    PFN_vkGetInstanceProcAddr resolve;
};

VkSurfaceKHR createSurface(void* context, VkInstance instance) {
    auto* headless = static_cast<Headless*>(context);
    const auto create = reinterpret_cast<PFN_vkCreateHeadlessSurfaceEXT>(headless->resolve(instance, "vkCreateHeadlessSurfaceEXT"));
    Require(create != nullptr, "vkCreateHeadlessSurfaceEXT is unavailable");
    VkHeadlessSurfaceCreateInfoEXT info{VK_STRUCTURE_TYPE_HEADLESS_SURFACE_CREATE_INFO_EXT};
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    Require(create(instance, &info, nullptr, &surface) == VK_SUCCESS, "vkCreateHeadlessSurfaceEXT failed");
    return surface;
}

void drawableSize(void* context, std::uint32_t* width, std::uint32_t* height) {
    const auto* headless = static_cast<const Headless*>(context);
    *width = headless->width;
    *height = headless->height;
}

#ifdef _WIN32
struct HiddenWindow {
    SDL_Window* window = nullptr;
    std::vector<const char*> extensions;

    HiddenWindow(std::uint32_t width, std::uint32_t height) {
        SDL_SetMainReady();
        if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) return;
        window = SDL_CreateWindow("present upscale", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, static_cast<int>(width), static_cast<int>(height), SDL_WINDOW_VULKAN | SDL_WINDOW_HIDDEN);
        unsigned count = 0;
        if (window == nullptr || !SDL_Vulkan_GetInstanceExtensions(window, &count, nullptr)) return;
        extensions.resize(count);
        if (!SDL_Vulkan_GetInstanceExtensions(window, &count, extensions.data())) extensions.clear();
    }

    ~HiddenWindow() {
        if (window != nullptr) SDL_DestroyWindow(window);
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    }

    HiddenWindow(const HiddenWindow&) = delete;
    HiddenWindow& operator=(const HiddenWindow&) = delete;
};

VkSurfaceKHR createWindowSurface(void* context, VkInstance instance) {
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    Require(SDL_Vulkan_CreateSurface(static_cast<HiddenWindow*>(context)->window, instance, &surface) == SDL_TRUE, "SDL_Vulkan_CreateSurface failed");
    return surface;
}

void windowDrawableSize(void* context, std::uint32_t* width, std::uint32_t* height) {
    int w = 0;
    int h = 0;
    SDL_Vulkan_GetDrawableSize(static_cast<HiddenWindow*>(context)->window, &w, &h);
    *width = static_cast<std::uint32_t>(w);
    *height = static_cast<std::uint32_t>(h);
}
#endif

bool headlessSurfaces(PFN_vkGetInstanceProcAddr resolve) {
    const auto enumerate = reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties>(resolve(VK_NULL_HANDLE, "vkEnumerateInstanceExtensionProperties"));
    if (enumerate == nullptr) return false;
    std::uint32_t count = 0;
    if (enumerate(nullptr, &count, nullptr) != VK_SUCCESS) return false;
    std::vector<VkExtensionProperties> extensions(count);
    if (enumerate(nullptr, &count, extensions.data()) != VK_SUCCESS) return false;
    for (const auto& extension : extensions) {
        if (std::strcmp(extension.extensionName, VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME) == 0) return true;
    }
    return false;
}

bool headlessDriver(VkDriverId driver) {
    switch (driver) {
        case VK_DRIVER_ID_MESA_RADV:
        case VK_DRIVER_ID_INTEL_OPEN_SOURCE_MESA:
        case VK_DRIVER_ID_MESA_LLVMPIPE:
        case VK_DRIVER_ID_MOLTENVK:
        case VK_DRIVER_ID_MESA_VENUS:
        case VK_DRIVER_ID_MESA_NVK:
        case VK_DRIVER_ID_MESA_HONEYKRISP:
            return true;
        default:
            return false;
    }
}

bool namesDevice(std::string_view name, std::string_view request) {
    return std::search(name.begin(), name.end(), request.begin(), request.end(), [](char left, char right) {
        return std::tolower(static_cast<unsigned char>(left)) == std::tolower(static_cast<unsigned char>(right));
    }) != name.end();
}

struct Candidate {
    std::string name;
    VkPhysicalDeviceType type;
    bool headless;
    std::size_t index;
};

std::vector<Candidate> candidates(PFN_vkGetInstanceProcAddr resolve) {
    const auto create = reinterpret_cast<PFN_vkCreateInstance>(resolve(VK_NULL_HANDLE, "vkCreateInstance"));
    Require(create != nullptr, "vkCreateInstance is unavailable");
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
    VkInstance instance = VK_NULL_HANDLE;
    Require(create(&info, nullptr, &instance) == VK_SUCCESS, "vkCreateInstance failed");
    const auto destroy = reinterpret_cast<PFN_vkDestroyInstance>(resolve(instance, "vkDestroyInstance"));
    struct Destroy { VkInstance instance; PFN_vkDestroyInstance destroy; ~Destroy() { destroy(instance, nullptr); } } release{instance, destroy};
    const auto enumerate = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(resolve(instance, "vkEnumeratePhysicalDevices"));
    const auto properties = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(resolve(instance, "vkGetPhysicalDeviceProperties"));
    const auto properties2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(resolve(instance, "vkGetPhysicalDeviceProperties2"));
    Require(enumerate != nullptr && properties != nullptr && properties2 != nullptr, "the Vulkan device queries are unavailable");
    std::uint32_t count = 0;
    Require(enumerate(instance, &count, nullptr) == VK_SUCCESS, "vkEnumeratePhysicalDevices failed");
    std::vector<VkPhysicalDevice> devices(count);
    Require(enumerate(instance, &count, devices.data()) == VK_SUCCESS, "vkEnumeratePhysicalDevices failed");
    devices.resize(count);
    std::vector<Candidate> found;
    for (std::size_t index = 0; index < devices.size(); ++index) {
        const auto physical = devices[index];
        VkPhysicalDeviceProperties device{};
        properties(physical, &device);
        if (device.apiVersion < VK_API_VERSION_1_1) continue;
        bool headless = false;
        if (device.apiVersion >= VK_API_VERSION_1_2) {
            VkPhysicalDeviceDriverProperties driver{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
            VkPhysicalDeviceProperties2 queried{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
            queried.pNext = &driver;
            properties2(physical, &queried);
            headless = headlessDriver(driver.driverID);
        }
        found.push_back({device.deviceName, device.deviceType, headless, index});
    }
    return found;
}

int rank(VkPhysicalDeviceType type) {
    switch (type) {
        case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return 3;
        case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 2;
        case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return 1;
        default: return 0;
    }
}

std::string headlessDevice(PFN_vkGetInstanceProcAddr resolve) {
    const auto found = candidates(resolve);
    const char* requested = std::getenv("ANYPS5_GPU");
    std::string name = requested != nullptr ? requested : "";
    if (const auto requestedIndex = AgcDriver::RequestedGpuIndex()) {
        const auto indexed = std::find_if(found.begin(), found.end(), [&](const Candidate& candidate) { return candidate.index == *requestedIndex; });
        if (indexed == found.end() || !indexed->headless || (!name.empty() && !namesDevice(indexed->name, name))) return std::string();
        return indexed->name;
    }
    if (name.empty()) {
        int best = -1;
        for (const auto& candidate : found) {
            if (candidate.headless && rank(candidate.type) > best) {
                best = rank(candidate.type);
                name = candidate.name;
            }
        }
        if (name.empty()) return name;
    }
    const bool unlisted = std::any_of(found.begin(), found.end(), [&](const Candidate& candidate) { return !candidate.headless && namesDevice(candidate.name, name); });
    return unlisted ? std::string() : name;
}

void setEnvironment(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value);
#else
    setenv(name, value, 1);
#endif
}

void setUpscale(const char* value) {
    setEnvironment("ANYPS5_UPSCALE", value);
}

void expectUpscaled(VulkanDevice& device, std::uint32_t width, std::uint32_t height, bool upscaled, const std::string& failure) {
    const auto before = VulkanDevice::UpscaledPresents();
    const std::vector<std::byte> pixels(static_cast<std::size_t>(width) * height * 4, std::byte{0x40});
    device.PresentPixels(width, height, pixels);
    Require(VulkanDevice::UpscaledPresents() - before == (upscaled ? 1u : 0u), failure);
}

void presentWithOverlay(const AgcDriver::PresentationWindow& window, bool fsr, bool overlay) {
    setUpscale(fsr ? "fsr" : "");
    if (overlay) AgcDriver::PerformanceOverlay::Toggle();
    Require(AgcDriver::PerformanceOverlay::Visible() == overlay, "the performance overlay did not toggle");
    {
        VulkanDevice device(&window);
        const std::string combination = std::string(fsr ? "FSR" : "no FSR") + (overlay ? " with the overlay" : " without the overlay");
        for (int frame = 0; frame < 3; ++frame) expectUpscaled(device, 960, 540, fsr, combination + ": a 960x540 display buffer in a 1084x610 window was " + (fsr ? "not upscaled" : "upscaled"));
    }
    for (int press = 0; overlay && press < 4 && AgcDriver::PerformanceOverlay::Visible(); ++press) AgcDriver::PerformanceOverlay::Toggle();
    Require(!AgcDriver::PerformanceOverlay::Visible(), "the performance overlay did not hide again");
}

void presentWithPlane(const AgcDriver::PresentationWindow& window) {
    setUpscale("fsr");
    GuestBlock block;
    const AgcDriver::DisplayBuffer main{AddressOf(block.Data()), DisplayFormat, 960, 540};
    const AgcDriver::DisplayBuffer plane{AddressOf(block.Data() + PlaneOffset), DisplayFormat, 960, 540};
    Require(AgcDriver::DisplayBufferSize(main) <= PlaneOffset && PlaneOffset + AgcDriver::DisplayBufferSize(plane) <= BlockBytes, "FSR with an overlay plane: the display buffers do not fit the guest block");
    std::memset(block.Data(), 0x40, PlaneOffset);
    std::memset(block.Data() + PlaneOffset, 0x80, AgcDriver::DisplayBufferSize(plane));
    AgcDriver::GuestMemory::BumpCollectEpoch();
    VulkanDevice device(&window);
    const auto upscaled = VulkanDevice::UpscaledPresents();
    const auto planes = VulkanDevice::PresentCounts().planes;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Require(device.PresentDisplayBuffer(main, &plane), "FSR with an overlay plane: the present was not submitted");
        device.FinishPresent();
        if (!device.PresentsOnOwnQueue()) device.QueuePresent();
    }
    if (device.PresentsOnOwnQueue()) device.QueuePresent();
    Require(VulkanDevice::UpscaledPresents() - upscaled == 1u, "FSR with an overlay plane: a 960x540 display buffer in a 1084x610 window was not upscaled");
    Require(VulkanDevice::PresentCounts().planes - planes == 1u, "FSR with an overlay plane: the plane was not composited over the upscaled output");
}

void runChecks(const AgcDriver::PresentationWindow& window) {
    setEnvironment("ANYPS5_OVERLAY", "");
    setEnvironment("ANYPS5_OVERLAY_POS", "");
    for (const bool fsr : {false, true}) {
        for (const bool overlay : {false, true}) presentWithOverlay(window, fsr, overlay);
    }
    setUpscale("fsr");
    {
        VulkanDevice device(&window);
        expectUpscaled(device, 3840, 2160, false, "FSR ran on a 3840x2160 display buffer in a 1084x610 window, where it cannot upscale");
        expectUpscaled(device, 1084, 610, false, "FSR ran on a display buffer the size of its window");
        expectUpscaled(device, 960, 540, true, "FSR did not upscale a 960x540 display buffer into a 1084x610 window");
        expectUpscaled(device, 1920, 1080, false, "FSR ran again once the display buffer was larger than the window");
    }
    presentWithPlane(window);
    setUpscale("");
    {
        VulkanDevice device(&window);
        expectUpscaled(device, 960, 540, false, "FSR ran with ANYPS5_UPSCALE empty");
    }
}

}

int main() {
    try {
#ifdef _WIN32
        void* library = SDL_LoadObject("vulkan-1.dll");
#elif defined(__APPLE__)
        void* library = SDL_LoadObject("libvulkan.1.dylib");
#else
        void* library = SDL_LoadObject("libvulkan.so.1");
#endif
        const auto resolve = library != nullptr ? reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_LoadFunction(library, "vkGetInstanceProcAddr")) : nullptr;
        if (resolve == nullptr) {
            std::printf("skipped, no usable Vulkan device\n");
            return VulkanTestSkipped;
        }
        const auto device = headlessSurfaces(resolve) ? headlessDevice(resolve) : std::string();
        if (!device.empty()) {
            setEnvironment("ANYPS5_GPU", device.c_str());
            Headless headless{1084, 610, resolve};
            const char* extensions[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME};
            runChecks(AgcDriver::PresentationWindow{&headless, extensions, createSurface, drawableSize, 3840, 2160, nullptr});
        } else {
#ifdef _WIN32
            const auto residentDevice = OpenVulkanTestDevice();
            if (!residentDevice) return VulkanTestSkipped;
            HiddenWindow hidden(1084, 610);
            std::uint32_t width = 0;
            std::uint32_t height = 0;
            if (hidden.window != nullptr) windowDrawableSize(&hidden, &width, &height);
            if (hidden.extensions.empty() || width != 1084 || height != 610) {
                std::printf("skipped, the device lacks %s and no hidden 1084x610 window surface is available (drawable %ux%u)\n", VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME, width, height);
                return VulkanTestSkipped;
            }
            runChecks(AgcDriver::PresentationWindow{&hidden, hidden.extensions, createWindowSurface, windowDrawableSize, 3840, 2160, nullptr});
#else
            std::printf("skipped, the device lacks %s\n", VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME);
            return VulkanTestSkipped;
#endif
        }
        std::cout << "FSR presents only where it upscales, with and without the performance overlay, and an overlay plane is composited over its output\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
