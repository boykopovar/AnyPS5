#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "execution/BatchHold.hpp"
#include "Cover_vert_spv.h"
#include "Cover_frag_spv.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <array>
#include <chrono>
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
#include <thread>
#include <vector>

namespace {

using namespace AgcDriver::Graphics;

constexpr int VulkanTestSkipped = 77;
constexpr std::uint32_t Width = 61;
constexpr std::uint32_t Height = 13;
constexpr std::uint32_t Stale = 0x5a5a5a5au;
constexpr std::uint32_t Clear = 0x11223344u;
constexpr std::uint32_t Drawn = 0xffffffffu;

alignas(4096) std::array<std::byte, 3 * 65536> SurfaceStorage{};
alignas(4096) std::array<std::byte, 2 * 65536> OtherStorage{};
std::uintptr_t blockIn(std::span<const std::byte> storage) { return (reinterpret_cast<std::uintptr_t>(storage.data()) + 65535u) & ~std::uintptr_t{65535u}; }
const std::span<std::byte, 65536> Surface{reinterpret_cast<std::byte*>(blockIn(SurfaceStorage)), 65536};
alignas(4096) std::array<std::uint8_t, 4096> Cmask{};
alignas(4096) std::array<std::uint8_t, 4096> Keys{};
alignas(4096) std::array<std::uint8_t, 2 * 4096> LayerCmask{};
alignas(4096) std::array<std::uint8_t, 2 * 4096> LayerKeys{};

ColorTarget target(ColorTileMode mode, std::uint32_t slice = 0) {
    const ColorTargetLayout layout(Width, Height, mode, 4);
    ColorTarget color{};
    color.address = reinterpret_cast<std::uintptr_t>(Surface.data());
    color.extent = {Width, Height};
    color.format = VK_FORMAT_R8G8B8A8_UNORM;
    color.bytes = layout.Bytes();
    color.componentMapping = 0xe4u;
    color.tileMode = mode;
    color.elementBytes = 4;
    color.clearWords = {Clear, 0};
    color.surfaceAddress = color.address;
    color.surfaceExtent = color.extent;
    color.cmaskAddress = reinterpret_cast<std::uintptr_t>(Cmask.data());
    color.cmaskBytes = CmaskLayout(Width, Height).Bytes();
    color.cmaskSlice = slice;
    return color;
}

void prepare(const ColorTarget& color, const std::function<bool(std::uint32_t, std::uint32_t)>& cleared, std::uint8_t code = 0) {
    std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
    StorageTexture::FlushPending(color.address, Surface.size(), nullptr, "test");
    std::vector<std::byte> stale(Surface.size());
    for (std::size_t offset = 0; offset < stale.size(); offset += 4) std::memcpy(stale.data() + offset, &Stale, 4);
    AgcDriver::GuestMemory::Write(color.address, stale);
    const CmaskLayout layout(Width, Height);
    std::vector<std::byte> mask(Cmask.size(), std::byte{0xff});
    for (std::uint32_t tileY = 0; tileY < layout.TilesY(); ++tileY) {
        for (std::uint32_t tileX = 0; tileX < layout.TilesX(); ++tileX) {
            if (!cleared(tileX, tileY)) continue;
            const auto nibble = layout.Nibble(tileX, tileY, color.cmaskSlice);
            mask[nibble / 2u] &= std::byte{static_cast<std::uint8_t>((nibble % 2u) == 0 ? 0xf0u : 0x0fu)};
            mask[nibble / 2u] |= std::byte{static_cast<std::uint8_t>((nibble % 2u) == 0 ? code : code << 4u)};
        }
    }
    AgcDriver::GuestMemory::Write(color.cmaskAddress, mask);
}

void draw(AgcDriver::VulkanDevice& device, const ColorTarget& color, VkRect2D scissor, bool wait = true) {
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
    state.renderExtent = {Width, Height};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, 0, static_cast<float>(Width), static_cast<float>(Height), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = scissor;
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    state.blendConstants = {};
    std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
    device.Draw(state, {0, 3, 0, 1, 0, false}, shaders);
    if (wait) device.WaitIdle();
}

void expect(AgcDriver::VulkanDevice& device, const ColorTarget& color, const std::function<std::uint32_t(std::uint32_t, std::uint32_t)>& texel, const std::string& what) {
    std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
    StorageTexture::FlushPending(color.address, color.bytes, nullptr, "test");
    device.WaitIdle();
    const ColorTargetLayout layout(Width, Height, color.tileMode, 4);
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            std::uint32_t stored = 0;
            std::memcpy(&stored, Surface.data() + layout.Offset(x, y), 4);
            Require(stored == texel(x, y), what + ": texel (" + std::to_string(x) + ", " + std::to_string(y) + ") holds " + std::to_string(stored));
        }
    }
    Require(std::all_of(Cmask.begin(), Cmask.end(), [](std::uint8_t value) { return value == 0xffu; }), what + ": the CMASK was not left expanded");
}

void eliminate(AgcDriver::VulkanDevice& device, const ColorTarget& color) {
    std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
    device.ColorMetadataPass({ColorMetadataPass::Mode::EliminateFastClear, {color}});
}

void run(AgcDriver::VulkanDevice& device, ColorTileMode mode, const std::string& label, std::uint32_t slice = 0) {
    const std::string name = slice == 0 ? label : label + " slice " + std::to_string(slice);
    const auto color = target(mode, slice);
    prepare(color, [](std::uint32_t, std::uint32_t) { return true; });
    draw(device, color, {{0, 0}, {20, Height}});
    expect(device, color, [](std::uint32_t x, std::uint32_t) { return x < 20 ? Drawn : Clear; }, name + " fast-cleared target drawn over its left part");
    draw(device, color, {{40, 0}, {Width - 40, Height}});
    expect(device, color, [](std::uint32_t x, std::uint32_t) { return x < 20 || x >= 40 ? Drawn : Clear; }, name + " fast-cleared target drawn again over its right part");
    prepare(color, [](std::uint32_t tileX, std::uint32_t tileY) { return (tileX == 0 && tileY == 0) || (tileX == 7 && tileY == 1); });
    draw(device, color, {{0, 0}, {20, Height}});
    expect(device, color, [](std::uint32_t x, std::uint32_t y) { return x < 20 ? Drawn : x >= 56 && y >= 8 ? Clear : Stale; }, name + " partly fast-cleared target drawn over its left part");
    prepare(color, [](std::uint32_t, std::uint32_t) { return true; });
    eliminate(device, color);
    expect(device, color, [](std::uint32_t, std::uint32_t) { return Clear; }, name + " fast-cleared target eliminated without a draw");
    prepare(color, [](std::uint32_t tileX, std::uint32_t tileY) { return tileX == 7 && tileY == 1; });
    eliminate(device, color);
    expect(device, color, [](std::uint32_t x, std::uint32_t y) { return x >= 56 && y >= 8 ? Clear : Stale; }, name + " partly fast-cleared edge tile eliminated");
    prepare(color, [](std::uint32_t tileX, std::uint32_t tileY) { return (tileX + tileY) % 2u == 0; });
    eliminate(device, color);
    expect(device, color, [](std::uint32_t x, std::uint32_t y) { return (x / 8u + y / 8u) % 2u == 0 ? Clear : Stale; }, name + " checkerboard of fast-cleared tiles eliminated");
    prepare(color, [](std::uint32_t tileX, std::uint32_t tileY) { return tileX >= 3 && tileY == 1; });
    draw(device, color, {{0, 0}, {Width, 4}});
    expect(device, color, [](std::uint32_t x, std::uint32_t y) { return y < 4 ? Drawn : y >= 8 && x >= 24 ? Clear : Stale; }, name + " fast-cleared bottom edge tiles under a draw of the top rows");
}

void queuedClear(AgcDriver::VulkanDevice& device) {
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        const std::array<std::uint32_t, 4> pattern{Stale, Stale, Stale, Stale};
        if (!device.FillBuffer(blockIn(OtherStorage), sizeof(pattern), pattern)) {
            std::printf("the case of a clear queued between draws is left out, the device does not import guest memory\n");
            return;
        }
        device.WaitIdle();
    }
    const auto color = target(ColorTileMode::RenderTarget);
    prepare(color, [](std::uint32_t, std::uint32_t) { return false; });
    draw(device, color, {{0, 0}, {Width, Height}});
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        StorageTexture::FlushPending(color.address, color.bytes, nullptr, "test");
        device.WaitIdle();
    }
    auto other = color;
    other.address = blockIn(OtherStorage);
    other.surfaceAddress = other.address;
    other.cmaskAddress = 0;
    other.cmaskBytes = 0;
    draw(device, other, {{0, 0}, {20, Height}}, false);
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        const std::vector<std::byte> cleared(color.cmaskBytes);
        const auto stamp = AgcDriver::GuestMemory::MarkWritten(color.cmaskAddress, cleared.size());
        const int reason = device.WriteLabelOnGpu(color.cmaskAddress, cleared, AgcDriver::GuestMemory::LabelStoreWidth(color.cmaskAddress, cleared.size()), stamp, 0, false);
        Require(reason == 0, "the CMASK clear was not queued behind the draw, reason " + std::to_string(reason));
    }
    draw(device, color, {{40, 0}, {Width - 40, Height}}, false);
    draw(device, color, {{0, 0}, {Width, 4}}, false);
    expect(device, color, [](std::uint32_t x, std::uint32_t y) { return x >= 40 || y < 4 ? Drawn : Clear; }, "a target cleared by a queued store between draws");
}

std::span<std::uint8_t> importableCmask(std::size_t bytes) {
    constexpr std::size_t blockBytes = 65536;
#ifdef _WIN32
    auto* block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, blockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
    auto* block = static_cast<std::uint8_t*>(std::aligned_alloc(blockBytes, blockBytes));
#endif
    Require(block != nullptr && bytes <= blockBytes, "cannot allocate a block for the CMASK");
    GuestAllocations::Mutation().Add(block, blockBytes, true, true, true);
    return {block, bytes};
}

void finish(std::uint64_t address, std::size_t bytes, bool submitted = false) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    for (bool finished = false; !finished; std::this_thread::yield()) {
        Require(std::chrono::steady_clock::now() < deadline, "the recorder never listed a finished fill of the CMASK");
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        if (!submitted) Recorder::Active()->Submit();
        submitted = true;
        finished = Recorder::Active()->FinishedWriteOverlaps(address, bytes);
    }
}

bool finishedClear(AgcDriver::VulkanDevice& device) {
    auto color = target(ColorTileMode::RenderTarget);
    const auto cmask = importableCmask(color.cmaskBytes);
    color.cmaskAddress = reinterpret_cast<std::uintptr_t>(cmask.data());
    color.dccAddress = reinterpret_cast<std::uintptr_t>(Keys.data());
    Keys.fill(0xffu);
    prepare(color, [](std::uint32_t, std::uint32_t) { return false; });
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        if (!device.FillBuffer(color.cmaskAddress, color.cmaskBytes, std::array<std::uint32_t, 4>{})) {
            std::printf("the case of a finished clear is left out, the device does not import guest memory\n");
            return false;
        }
    }
    finish(color.cmaskAddress, color.cmaskBytes);
    std::ranges::fill(cmask, std::uint8_t{0xffu});
    draw(device, color, {{0, 0}, {20, Height}});
    expect(device, color, [](std::uint32_t x, std::uint32_t) { return x < 20 ? Drawn : Stale; }, "a DCC target whose CMASK the title expanded after a finished clear");
    Require(std::ranges::all_of(cmask, [](std::uint8_t value) { return value == 0xffu; }), "a draw changed the CMASK that the title had expanded after a finished clear");

    const std::string partly = "a DCC target whose CMASK a finished clear, the title and a fill that is not finished wrote";
    const auto rest = color.cmaskAddress + color.cmaskBytes / 2u;
    prepare(color, [](std::uint32_t, std::uint32_t) { return false; });
    BatchHold hold(Recorder::Active()->Device());
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        std::array<std::uint32_t, 4> pattern{};
        Require(device.FillBuffer(color.cmaskAddress, color.cmaskBytes, pattern), partly + ": the device refused the clear");
        hold.Arm(*Recorder::Active());
        Recorder::Active()->Submit();
        pattern.fill(~0u);
        Require(device.FillBuffer(rest, color.cmaskBytes / 2u, pattern), partly + ": the device refused the fill of the second half");
    }
    Require(hold.Release() == VK_SUCCESS, partly + ": cannot release the clear");
    finish(color.cmaskAddress, color.cmaskBytes, true);
    std::ranges::fill(cmask.first(color.cmaskBytes / 2u), std::uint8_t{0xffu});
    draw(device, color, {{0, 0}, {20, Height}}, false);
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        Require(std::ranges::any_of(Recorder::Active()->PendingWritesOver(rest, color.cmaskBytes / 2u), [](const auto& write) { return write.word == 0xffffffff; }), partly + ": the draw waited for the fill");
    }
    expect(device, color, [](std::uint32_t x, std::uint32_t) { return x < 20 ? Drawn : Stale; }, partly);
    Require(std::ranges::all_of(cmask, [](std::uint8_t value) { return value == 0xffu; }), partly + ": the CMASK was not left expanded");
    return true;
}

void unknownCode(AgcDriver::VulkanDevice& device) {
    const auto color = target(ColorTileMode::RenderTarget);
    prepare(color, [](std::uint32_t tileX, std::uint32_t tileY) { return tileX == 2 && tileY == 0; }, 3);
    eliminate(device, color);
    expect(device, color, [](std::uint32_t, std::uint32_t) { return Stale; }, "a tile with CMASK code 3 eliminated");
    prepare(color, [](std::uint32_t, std::uint32_t) { return true; });
    eliminate(device, color);
    expect(device, color, [](std::uint32_t, std::uint32_t) { return Clear; }, "fast-cleared target eliminated after a CMASK code 3");
}

void expectRefused(const std::function<void()>& action, const std::string& message, const std::string& what) {
    try {
        action();
    } catch (const std::exception& error) {
        Require(std::string(error.what()).find(message) != std::string::npos, what + ": refused with " + error.what());
        return;
    }
    throw std::runtime_error(what + ": was not refused");
}

void dccTarget(AgcDriver::VulkanDevice& device) {
    auto color = target(ColorTileMode::RenderTarget);
    color.dccAddress = reinterpret_cast<std::uintptr_t>(Keys.data());
    Keys.fill(0xffu);
    prepare(color, [](std::uint32_t tileX, std::uint32_t tileY) { return tileX == 7 && tileY == 1; });
    expectRefused([&] { eliminate(device, color); }, "CMASK fast clear of the DCC color target", "a DCC target with a fast-cleared CMASK tile");
    expectRefused([&] { eliminate(device, color); }, "1 of 16 tiles cleared, DCC keys uncompressed", "a DCC target with a fast-cleared CMASK tile");
    prepare(color, [](std::uint32_t, std::uint32_t) { return false; });
    eliminate(device, color);
    expect(device, color, [](std::uint32_t, std::uint32_t) { return Stale; }, "a DCC target with an expanded CMASK eliminated");
    Keys.fill(0x00u);
    prepare(color, [](std::uint32_t, std::uint32_t) { return true; });
    expectRefused([&] { eliminate(device, color); }, "16 of 16 tiles cleared, DCC keys 0000, clear words 0x11223344", "a DCC 0000 clear under a CMASK clear of another color");
    color.clearWords = {0, 0};
    eliminate(device, color);
    expect(device, color, [](std::uint32_t, std::uint32_t) { return 0u; }, "a DCC 0000 clear under a CMASK clear of the same color eliminated");
    color.clearWords = {Clear, 0};
    Keys.fill(0x20u);
    prepare(color, [](std::uint32_t tileX, std::uint32_t) { return tileX < 3; });
    eliminate(device, color);
    expect(device, color, [](std::uint32_t, std::uint32_t) { return Clear; }, "a DCC register clear under a partial CMASK clear eliminated");
}

void dccTargetDrawn(AgcDriver::VulkanDevice& device) {
    auto color = target(ColorTileMode::RenderTarget);
    color.dccAddress = reinterpret_cast<std::uintptr_t>(Keys.data());
    const auto all = [](std::uint32_t, std::uint32_t) { return true; };
    const auto left = [](std::uint32_t x, std::uint32_t) { return x < 20 ? Drawn : Clear; };
    for (int round = 0; round < 2; ++round) {
        Keys.fill(0x20u);
        prepare(color, all);
        draw(device, color, {{0, 0}, {20, Height}});
        expect(device, color, left, "a DCC register clear under a CMASK clear drawn over its left part, round " + std::to_string(round));
    }
    Keys.fill(0xffu);
    prepare(color, all);
    const auto mask = Cmask;
    expectRefused([&] { draw(device, color, {{0, 0}, {20, Height}}); }, "CMASK fast clear of the DCC color target", "a draw into a DCC target with a fast-cleared CMASK");
    Require(Cmask == mask, "a refused CMASK fast clear of a drawn DCC target changed the CMASK");
}

void dccTargetPipeAligned(AgcDriver::VulkanDevice& device) {
    auto color = target(ColorTileMode::RenderTarget);
    color.dccAddress = reinterpret_cast<std::uintptr_t>(Keys.data());
    color.dccPipeAligned = true;
    color.clearWords = {0, 0};
    const auto all = [](std::uint32_t, std::uint32_t) { return true; };
    Keys.fill(0xffu);
    std::fill_n(Keys.begin(), color.bytes / 256u, std::uint8_t{0});
    prepare(color, all);
    const auto mask = Cmask;
    expectRefused([&] { eliminate(device, color); }, "CMASK fast clear of the DCC color target", "a pipe-aligned DCC target whose keys past the first 256 are not cleared");
    Require(Cmask == mask, "a refused CMASK fast clear of a pipe-aligned DCC target changed the CMASK");
    Keys.fill(0x00u);
    eliminate(device, color);
    expect(device, color, [](std::uint32_t, std::uint32_t) { return 0u; }, "a pipe-aligned DCC 0000 clear under a CMASK clear of the same color eliminated");
}

void dccTargetLayers(AgcDriver::VulkanDevice& device) {
    auto color = target(ColorTileMode::RenderTarget);
    color.dccAddress = reinterpret_cast<std::uintptr_t>(LayerKeys.data());
    color.dccPipeAligned = true;
    color.clearWords = {0, 0};
    color.cmaskAddress = reinterpret_cast<std::uintptr_t>(LayerCmask.data());
    color.cmaskSliceBytes = LayerCmask.size() / 2;
    color.arrayLastSlice = 1;
    color.layers = 2;
    const auto keys = [](std::uint8_t first, std::uint8_t second) {
        std::fill_n(LayerKeys.begin(), LayerKeys.size() / 2, first);
        std::fill_n(LayerKeys.begin() + LayerKeys.size() / 2, LayerKeys.size() / 2, second);
        LayerCmask.fill(0u);
    };
    keys(0x00u, 0xffu);
    expectRefused([&] { eliminate(device, color); }, "DCC keys uncompressed", "a layer with a fast-cleared CMASK and uncompressed DCC keys behind a cleared layer");
    Require(std::all_of(LayerCmask.begin() + LayerCmask.size() / 2, LayerCmask.end(), [](std::uint8_t value) { return value == 0u; }), "the refused layer's CMASK was changed");
}

void oneFragment(AgcDriver::VulkanDevice& device) {
    auto color = target(ColorTileMode::RenderTarget);
    color.coverageSamples = 4;
    prepare(color, [](std::uint32_t tileX, std::uint32_t tileY) { return tileX == 2 && tileY == 0; }, 3);
    expectRefused([&] { eliminate(device, color); }, "CMASK code 0x3 of a one-fragment color target is not implemented", "a one-fragment target with CMASK code 3");
    prepare(color, [](std::uint32_t, std::uint32_t) { return true; });
    eliminate(device, color);
    expect(device, color, [](std::uint32_t, std::uint32_t) { return Clear; }, "a fast-cleared one-fragment target eliminated");
    prepare(color, [](std::uint32_t tileX, std::uint32_t tileY) { return tileX == 7 && tileY == 1; });
    eliminate(device, color);
    expect(device, color, [](std::uint32_t x, std::uint32_t y) { return x >= 56 && y >= 8 ? Clear : Stale; }, "a one-fragment target with one fast-cleared tile eliminated");
    prepare(color, [](std::uint32_t tileX, std::uint32_t) { return tileX < 4; }, 0xc);
    eliminate(device, color);
    expect(device, color, [](std::uint32_t, std::uint32_t) { return Stale; }, "a one-fragment target with CMASK codes 0xc and 0xf eliminated");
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
            mutation.Add(Cmask.data(), Cmask.size(), true, true, true);
            mutation.Add(Keys.data(), Keys.size(), true, true, true);
            mutation.Add(LayerCmask.data(), LayerCmask.size(), true, true, true);
            mutation.Add(LayerKeys.data(), LayerKeys.size(), true, true, true);
            mutation.Add(OtherStorage.data(), OtherStorage.size(), true, true, true);
        }
        run(*device, ColorTileMode::Linear, "linear");
        run(*device, ColorTileMode::RenderTarget, "SW_64KB_R_X");
        for (const std::uint32_t slice : {1u, 2u, 3u, 8u}) run(*device, ColorTileMode::RenderTarget, "SW_64KB_R_X", slice);
        queuedClear(*device);
        const bool importsMemory = finishedClear(*device);
        unknownCode(*device);
        oneFragment(*device);
        dccTarget(*device);
        dccTargetDrawn(*device);
        dccTargetPipeAligned(*device);
        dccTargetLayers(*device);
        device->WaitIdle();
        device.reset();
        {
            GuestAllocations::Mutation mutation;
            mutation.Remove(SurfaceStorage.data());
            mutation.Remove(Cmask.data());
            mutation.Remove(Keys.data());
            mutation.Remove(LayerCmask.data());
            mutation.Remove(LayerKeys.data());
            mutation.Remove(OtherStorage.data());
        }
        if (!importsMemory) return VulkanTestSkipped;
        std::cout << "CMASK fast clear draw and eliminate tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
