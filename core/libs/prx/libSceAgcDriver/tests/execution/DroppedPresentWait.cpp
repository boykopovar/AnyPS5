#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Presentation.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <SDL_vulkan.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace AgcDriver::DriverDetail {

struct DriverTestAccess {
    static std::shared_ptr<VulkanDevice> Device() { return Driver::Get().device.Load(); }
};

}

namespace {

using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::size_t CopiedWords = 64;
constexpr std::uint32_t Written = 0x5a5a5a5au;
constexpr int WindowSide = 128;

alignas(256) constexpr std::array<std::uint32_t, 7> CopyCode{
    0x34020083, 0xe0341000, 0x80000201, 0xbf8c3f70, 0xe0741000, 0x80010201, 0xbf810000,
};

struct alignas(4096) GuestPage {
    std::array<std::uint32_t, 1024> words{};
};

GuestPage Source;
GuestPage Destination;
bool Minimized = false;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::uint64_t AddressOf(const void* data) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
}

class RegisteredPages {
public:
    RegisteredPages() {
        GuestAllocations::Mutation().Add(&Source, sizeof(Source), true, true, true);
        GuestAllocations::Mutation().Add(&Destination, sizeof(Destination), true, true, true);
    }
    ~RegisteredPages() {
        GuestAllocations::Mutation().Remove(&Destination);
        GuestAllocations::Mutation().Remove(&Source);
    }
    RegisteredPages(const RegisteredPages&) = delete;
    RegisteredPages& operator=(const RegisteredPages&) = delete;
};

void AppendDescriptor(std::vector<std::uint32_t>& userData, const GuestPage& page) {
    const auto address = AddressOf(&page);
    userData.insert(userData.end(), {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), static_cast<std::uint32_t>(CopiedWords * sizeof(std::uint32_t)), 0x31016facu});
}

ShaderRecompiler::RecompileResult CompileCopy(AgcDriver::VulkanDevice& device) {
    std::vector<std::uint32_t> userData;
    AppendDescriptor(userData, Source);
    AppendDescriptor(userData, Destination);
    userData.resize(16, 0u);
    const std::span<const std::uint32_t> code = CopyCode;
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

struct Completion {
    int calls = 0;
    bool written = false;
};

void NoteCompletion(void* context) {
    auto& completion = *static_cast<Completion*>(context);
    ++completion.calls;
    completion.written = std::all_of(Destination.words.begin(), Destination.words.begin() + CopiedWords, [](std::uint32_t word) { return word == Written; });
}

int Run() {
    SDL_SetMainReady();
    const auto noDisplay = [] {
        Require(std::getenv("ANYPS5_REQUIRE_DISPLAY") == nullptr, SDL_GetError());
        std::cout << "skipped, no display for a Vulkan window: " << SDL_GetError() << '\n';
        return VulkanTestSkipped;
    };
    if (SDL_Init(SDL_INIT_VIDEO) != 0) return noDisplay();
    AgcDriverLockVulkanLoader_nid_postfix();
    auto* window = SDL_CreateWindow("Dropped present", 0, 0, WindowSide, WindowSide, SDL_WINDOW_VULKAN | SDL_WINDOW_HIDDEN);
    AgcDriverUnlockVulkanLoader_nid_postfix();
    if (window == nullptr) return noDisplay();
    unsigned count = 0;
    Require(SDL_Vulkan_GetInstanceExtensions(window, &count, nullptr) == SDL_TRUE, SDL_GetError());
    std::vector<const char*> extensions(count);
    Require(SDL_Vulkan_GetInstanceExtensions(window, &count, extensions.data()) == SDL_TRUE, SDL_GetError());
    const AgcDriver::PresentationWindow target{window, extensions, [](void* context, VkInstance instance) {
        VkSurfaceKHR surface{};
        Require(SDL_Vulkan_CreateSurface(static_cast<SDL_Window*>(context), instance, &surface) == SDL_TRUE, SDL_GetError());
        return surface;
    }, [](void* context, std::uint32_t* width, std::uint32_t* height) {
        int drawableWidth = 0;
        int drawableHeight = 0;
        if (!Minimized) SDL_Vulkan_GetDrawableSize(static_cast<SDL_Window*>(context), &drawableWidth, &drawableHeight);
        *width = static_cast<std::uint32_t>(drawableWidth);
        *height = static_cast<std::uint32_t>(drawableHeight);
    }, WindowSide, WindowSide, {}};
    AgcDriverAttachWindow_nid_postfix(target);
    const RegisteredPages pages;
    Source.words.fill(Written);
    {
        const auto device = AgcDriver::DriverDetail::DriverTestAccess::Device();
        Require(device != nullptr, "the window has no device");
        const auto copy = CompileCopy(*device);
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        device->Dispatch(copy, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(CopyCode.data()));
        Require(Destination.words[0] == 0, "the dispatch finished before the flip");
    }
    Minimized = true;
    Completion completion;
    AgcDriverPresentClear_nid_postfix(target, false, nullptr, &NoteCompletion, &completion);
    AgcDriverWaitIdle_nid_postfix();
    AgcDriverReleaseWindow_nid_postfix(window);
    AgcDriverShutdown_nid_postfix();
    SDL_DestroyWindow(window);
    SDL_Quit();
    Require(completion.calls == 1, "the flip of a minimized window did not complete once");
    Require(completion.written, "the flip of a minimized window completed before the GPU work of its frame");
    std::cout << "dropped present wait test passed\n";
    return 0;
}

}

int main() {
    try {
        if (!OpenVulkanTestDevice()) return VulkanTestSkipped;
        return Run();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
