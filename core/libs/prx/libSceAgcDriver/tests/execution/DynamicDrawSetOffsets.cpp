#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetTransfer.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "VulkanTestDevice.hpp"
#include "Cover_vert_spv.h"
#include "DrawRecipeBuffers_spv.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <iterator>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using namespace AgcDriver::Graphics;
constexpr std::size_t Unit = 65536;
constexpr std::uint32_t Size = 64;
constexpr std::uint32_t Columns = 8;
constexpr std::uint32_t ColumnWidth = Size / Columns;
constexpr std::array<std::size_t, Columns> Offsets{16, 48, 96, 160, 272, 400, 528, 4100};

class Block {
public:
    Block() {
#ifdef _WIN32
        data = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(Bytes, Unit));
        Require(data != nullptr, "cannot reserve dynamic offset test memory");
        GuestArena::GuestArenaCommit_nid_postfix(data, Bytes, PAGE_READWRITE, Bytes);
#else
        void* raw = mmap(nullptr, Bytes + Unit, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(raw != MAP_FAILED, "cannot map dynamic offset test memory");
        const auto begin = reinterpret_cast<std::uintptr_t>(raw);
        const auto aligned = (begin + Unit - 1) & ~(static_cast<std::uintptr_t>(Unit) - 1);
        if (aligned != begin) munmap(raw, aligned - begin);
        if (aligned + Bytes != begin + Bytes + Unit) munmap(reinterpret_cast<void*>(aligned + Bytes), begin + Unit - aligned);
        data = reinterpret_cast<std::byte*>(aligned);
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(data, Bytes);
#endif
        std::fill_n(data, Bytes, std::byte{0});
        GuestAllocations::Mutation().Add(data, Bytes, true, true, true);
    }
    ~Block() {
        GuestAllocations::Mutation().Remove(data);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(data, Bytes);
        GuestArena::GuestArenaRelease_nid_postfix(data, Bytes);
#else
        munmap(data, Bytes);
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(data, Bytes);
#endif
    }
    Block(const Block&) = delete;
    Block& operator=(const Block&) = delete;
    std::uint64_t Address(std::size_t offset = 0) const { return reinterpret_cast<std::uintptr_t>(data + offset); }

private:
    static constexpr std::size_t Bytes = 2 * Unit;
    std::byte* data = nullptr;
};

std::array<std::uint8_t, 4> ColorBytes(std::uint32_t index) {
    return {static_cast<std::uint8_t>((index & 1u) != 0u ? 255u : 0u), static_cast<std::uint8_t>((index & 2u) != 0u ? 255u : 0u), static_cast<std::uint8_t>((index & 4u) != 0u ? 255u : 0u), 255u};
}

std::array<float, 4> ColorFloats(std::uint32_t index) {
    const auto bytes = ColorBytes(index);
    return {bytes[0] / 255.0f, bytes[1] / 255.0f, bytes[2] / 255.0f, bytes[3] / 255.0f};
}

void CheckColumns(const ColorTarget& target, const std::array<std::uint32_t, Columns>& sources, const std::string& round) {
    std::vector<std::byte> pixels(Size * Size * 4);
    ReadColorTarget(target, pixels);
    for (std::uint32_t y = 0; y < Size; ++y) {
        for (std::uint32_t x = 0; x < Size; ++x) {
            const auto column = x / ColumnWidth;
            const auto expected = ColorBytes(sources[column]);
            for (std::size_t channel = 0; channel < 4; ++channel) {
                const auto actual = std::to_integer<std::uint8_t>(pixels[(y * Size + x) * 4 + channel]);
                Require(actual == expected[channel], round + ": pixel " + std::to_string(x) + "," + std::to_string(y) + " channel " + std::to_string(channel) + " is " + std::to_string(actual) + ", expected " + std::to_string(expected[channel]) + " from the storage buffer at offset " + std::to_string(Offsets[sources[column]]));
            }
        }
    }
}

int Run(AgcDriver::VulkanDevice& device, const Block& block) {
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    if (context.recorder == nullptr || context.descriptorCache == nullptr) {
        std::cout << "skipped, the device has no recorder or descriptor cache\n";
        return VulkanTestSkipped;
    }
    const auto program = [](const auto& spirv, std::uint64_t variant) {
        ShaderRecompiler::RecompileResult result;
        result.spirv = std::vector<std::uint32_t>(std::begin(spirv), std::end(spirv));
        result.variantId = variant;
        return result;
    };
    auto vertex = program(COVER_VERT_SPV, 1);
    auto fragment = program(DRAW_RECIPE_BUFFERS_SPV, 2);
    ShaderRecompiler::DescriptorBinding binding;
    binding.kind = ShaderRecompiler::DescriptorKind::StorageBuffer;
    binding.role = ShaderRecompiler::DescriptorRole::GuestBuffers;
    binding.descriptorSet = 0;
    binding.binding = 0;
    binding.count = 1;
    binding.bufferWritten = {false};
    fragment.bindings = {binding};
    const std::array shaders{CompiledShader{ShaderRecompiler::ShaderStage::Vertex, &vertex, 0}, CompiledShader{ShaderRecompiler::ShaderStage::Fragment, &fragment, 0}};
    State state{};
    state.stages.path = ShaderPath::Vertex;
    state.color = {block.Address(), {Size, Size}, VK_FORMAT_R8G8B8A8_UNORM, Unit, 0xe4u, ColorTileMode::RenderTarget, 4};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {Size, Size};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(Size), static_cast<float>(Size), -static_cast<float>(Size), 0, 1};
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    const AgcDriver::Pm4::DrawParameters triangle{0, 3, 0, 1, 0, false};
    for (std::uint32_t index = 0; index < Columns; ++index) {
        const auto color = ColorFloats(index);
        AgcDriver::GuestMemory::Write(block.Address(Unit + Offsets[index]), std::as_bytes(std::span(color)));
    }
    const auto drawColumns = [&](const std::array<std::uint32_t, Columns>& sources, const std::string& round) {
        {
            std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
            for (std::uint32_t column = 0; column < Columns; ++column) {
                const auto address = block.Address(Unit + Offsets[sources[column]]);
                fragment.bindings.front().guestDescriptor = {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u) & 0xffffu, 16u, 0x31000000u};
                state.scissor = {{static_cast<std::int32_t>(column * ColumnWidth), 0}, {ColumnWidth, Size}};
                Draw(context, state, triangle, shaders);
            }
        }
        WaitForOptimizedPipelines(context.device);
        CheckColumns(state.color, sources, round);
    };
    const std::array<std::uint32_t, Columns> forward{0, 1, 2, 3, 4, 5, 6, 7};
    const std::array<std::uint32_t, Columns> backward{7, 6, 5, 4, 3, 2, 1, 0};
    const std::array<std::uint32_t, Columns> mixed{3, 0, 6, 1, 7, 2, 5, 4};
    drawColumns(forward, "the first round");
    drawColumns(backward, "the reversed round");
    drawColumns(mixed, "the mixed round");
    drawColumns(forward, "the repeated first round");
    device.WaitIdle();
    return 0;
}

}

int main() {
    try {
        Block block;
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const int result = Run(*device, block);
        if (result != 0) return result;
        std::cout << "consecutive recorded draws with the same shaders read their own storage-buffer range at every offset\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
