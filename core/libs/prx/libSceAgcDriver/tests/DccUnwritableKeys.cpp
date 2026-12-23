#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Cover_vert_spv.h"
#include "Cover_frag_spv.h"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace {

using namespace AgcDriver::Graphics;

constexpr int VulkanTestSkipped = 77;
constexpr std::uint32_t Stale = 0x5a5a5a5au;
constexpr std::size_t PageBytes = 4096;

struct Case {
    const char* name;
    std::uint32_t width;
    std::uint32_t height;
    std::size_t writableKeyBytes;
    std::uint8_t key;
    bool retries;
};

constexpr std::size_t SurfaceCapacity = 6u << 20;
alignas(4096) std::array<std::byte, SurfaceCapacity + 65536> SurfaceStorage{};
std::byte* const Surface = reinterpret_cast<std::byte*>((reinterpret_cast<std::uintptr_t>(SurfaceStorage.data()) + 65535u) & ~std::uintptr_t{65535u});
constexpr std::size_t KeyCapacity = 8 * PageBytes;
std::uint8_t* Keys = nullptr;

ColorTarget target(const Case& scenario) {
    const ColorTargetLayout layout(scenario.width, scenario.height, ColorTileMode::RenderTarget, 4);
    ColorTarget color{};
    color.address = reinterpret_cast<std::uintptr_t>(Surface);
    color.extent = {scenario.width, scenario.height};
    color.format = VK_FORMAT_R8G8B8A8_UNORM;
    color.bytes = layout.Bytes();
    color.componentMapping = 0xe4u;
    color.tileMode = ColorTileMode::RenderTarget;
    color.elementBytes = 4;
    color.surfaceAddress = color.address;
    color.surfaceExtent = color.extent;
    color.dccAddress = reinterpret_cast<std::uintptr_t>(Keys);
    return color;
}

void reserveKeys(std::size_t keyBytes, std::size_t writableBytes, std::uint8_t key) {
#ifdef _WIN32
    Keys = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, KeyCapacity, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(Keys != nullptr, "allocating the DCC keys");
    std::memset(Keys, key, keyBytes);
    DWORD previous = 0;
    if (writableBytes < KeyCapacity) Require(VirtualProtect(Keys + writableBytes, KeyCapacity - writableBytes, PAGE_READONLY, &previous) != 0, "removing write access from the DCC keys");
#else
    void* mapped = mmap(nullptr, KeyCapacity, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED, "allocating the DCC keys");
    Keys = static_cast<std::uint8_t*>(mapped);
    std::memset(Keys, key, keyBytes);
    if (writableBytes < KeyCapacity) Require(mprotect(Keys + writableBytes, KeyCapacity - writableBytes, PROT_READ) == 0, "removing write access from the DCC keys");
#endif
}

void restoreKeyWrites() {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(Keys, KeyCapacity, PAGE_READWRITE, &previous) != 0, "restoring write access to the DCC keys");
#else
    Require(mprotect(Keys, KeyCapacity, PROT_READ | PROT_WRITE) == 0, "restoring write access to the DCC keys");
#endif
}

void releaseKeys() {
#ifdef _WIN32
    VirtualFree(Keys, 0, MEM_RELEASE);
#else
    munmap(Keys, KeyCapacity);
#endif
    Keys = nullptr;
}

void prepare(const ColorTarget& color) {
    std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
    StorageTexture::FlushPending(color.address, color.bytes, nullptr, "test");
    std::vector<std::byte> stale(color.bytes);
    for (std::size_t offset = 0; offset < stale.size(); offset += 4) std::memcpy(stale.data() + offset, &Stale, 4);
    AgcDriver::GuestMemory::Write(color.address, stale);
}

void draw(AgcDriver::VulkanDevice& device, const ColorTarget& color) {
    ShaderRecompiler::RecompileResult vertex;
    vertex.spirv = std::vector<std::uint32_t>(std::begin(COVER_VERT_SPV), std::end(COVER_VERT_SPV));
    ShaderRecompiler::RecompileResult fragment;
    fragment.spirv = std::vector<std::uint32_t>(std::begin(COVER_FRAG_SPV), std::end(COVER_FRAG_SPV));
    const std::array<CompiledShader, 2> shaders{{
        {ShaderRecompiler::ShaderStage::Vertex, &vertex, 0},
        {ShaderRecompiler::ShaderStage::Fragment, &fragment, 0}
    }};
    State state{};
    state.stages = {ShaderPath::Vertex, 0u, 64u, 64u, std::nullopt, std::nullopt};
    state.color = color;
    state.colors = {color};
    state.hasColorTarget = true;
    state.renderExtent = color.extent;
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, 0, static_cast<float>(color.extent.width), static_cast<float>(color.extent.height), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {20, color.extent.height}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    state.blendConstants = {};
    std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
    device.Draw(state, {0, 3, 0, 1, 0, false}, shaders);
    device.WaitIdle();
}

std::size_t texelsOutsideDrawEqualTo(AgcDriver::VulkanDevice& device, const ColorTarget& color, std::uint32_t value) {
    std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
    StorageTexture::FlushPending(color.address, color.bytes, nullptr, "test");
    device.WaitIdle();
    const ColorTargetLayout layout(color.extent.width, color.extent.height, color.tileMode, 4);
    std::size_t equal = 0;
    for (std::uint32_t y = 0; y < color.extent.height; ++y) {
        for (std::uint32_t x = 20; x < color.extent.width; ++x) {
            std::uint32_t stored = 0;
            std::memcpy(&stored, Surface + layout.Offset(x, y), sizeof(stored));
            if (stored == value) ++equal;
        }
    }
    return equal;
}

std::size_t changedOutsideDraw(AgcDriver::VulkanDevice& device, const ColorTarget& color) {
    std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
    StorageTexture::FlushPending(color.address, color.bytes, nullptr, "test");
    device.WaitIdle();
    const ColorTargetLayout layout(color.extent.width, color.extent.height, color.tileMode, 4);
    std::size_t changed = 0;
    for (std::uint32_t y = 0; y < color.extent.height; ++y) {
        for (std::uint32_t x = 20; x < color.extent.width; ++x) {
            std::uint32_t stored = 0;
            std::memcpy(&stored, Surface + layout.Offset(x, y), sizeof(stored));
            if (stored != Stale) ++changed;
        }
    }
    return changed;
}

std::size_t unchangedKeys(const ColorTarget& color, std::uint8_t key) {
    std::size_t kept = 0;
    for (std::size_t index = 0; index < color.bytes / 256u; ++index) kept += Keys[index] == key ? 1u : 0u;
    return kept;
}

void unwritableKeys(AgcDriver::VulkanDevice& device, const Case& scenario) {
    auto color = target(scenario);
    Require(color.bytes / 256u <= KeyCapacity, std::string(scenario.name) + ": the key buffer covers the surface");
    Require(color.bytes <= SurfaceCapacity, std::string(scenario.name) + ": the surface buffer covers the surface");
    reserveKeys(color.bytes / 256u, scenario.writableKeyBytes, scenario.key);
    color.dccAddress = reinterpret_cast<std::uintptr_t>(Keys);
    prepare(color);
    const std::string what = std::string("a draw into a DCC color target whose clear keys are readable but ") + scenario.name;
    bool refused = false;
    try {
        draw(device, color);
    } catch (const std::exception& error) {
        refused = std::string(error.what()).find("is not writable over its") != std::string::npos;
        Require(refused, what + ": refused with " + error.what());
    }
    Require(refused, what + ": drew and reported success");
    const auto changed = changedOutsideDraw(device, color);
    Require(changed == 0, what + ": " + std::to_string(changed) + " texels outside the draw were written before the keys were refused");
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        Require(StorageTexture::FindPending(color.address, color.bytes) == nullptr, what + ": the refused draw left resident output pending for the target");
    }
    const auto kept = unchangedKeys(color, scenario.key);
    restoreKeyWrites();
    if (scenario.retries) {
        draw(device, color);
        const auto outside = static_cast<std::size_t>(color.extent.width - 20u) * color.extent.height;
        const auto cleared = texelsOutsideDrawEqualTo(device, color, 0u);
        Require(cleared == outside, what + ": after the refusal and a retry with writable keys only " + std::to_string(cleared) + " of " + std::to_string(outside) + " texels outside the draw hold the clear value");
    }
    releaseKeys();
    Require(kept == color.bytes / 256u, what + ": the keys changed although they are not writable");
}

}

int main() {
    try {
        std::unique_ptr<AgcDriver::VulkanDevice> device;
        try {
            device = std::make_unique<AgcDriver::VulkanDevice>();
        } catch (const std::exception& error) {
            if (std::getenv("ANYPS5_REQUIRE_VULKAN") != nullptr) throw;
            std::printf("skipped, no usable Vulkan device: %s\n", error.what());
            return VulkanTestSkipped;
        }
        {
            GuestAllocations::Mutation mutation;
            mutation.Add(SurfaceStorage.data(), SurfaceStorage.size(), true, true, true);
        }
        unwritableKeys(*device, {"entirely unwritable", 61, 13, 0, 0x00, true});
        unwritableKeys(*device, {"partly writable", 1024, 1024, PageBytes, 0x00, true});
        unwritableKeys(*device, {"a comp-to-single fast clear, entirely unwritable", 61, 13, 0, 0x10, false});
        unwritableKeys(*device, {"a comp-to-single fast clear, partly writable", 1024, 1024, PageBytes, 0x10, false});
        device->WaitIdle();
        device.reset();
        {
            GuestAllocations::Mutation mutation;
            mutation.Remove(SurfaceStorage.data());
        }
        std::cout << "unwritable DCC keys tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
