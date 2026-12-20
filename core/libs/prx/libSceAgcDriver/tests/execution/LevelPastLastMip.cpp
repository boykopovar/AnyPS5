#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Format32_32_32_32UInt = 75;
constexpr std::uint32_t TileStandard256B = 1;
constexpr std::uint32_t Type2DArray = 13;
constexpr std::uint32_t Untouched = 0xdeadbeefu;
constexpr std::size_t BlockBytes = 0x10000;
constexpr std::size_t BlockWords = BlockBytes / 4u;
constexpr std::array<std::uint32_t, 4> Texel{0x11223344u, 0x55667788u, 0x99aabbccu, 0xddeeff00u};

alignas(256) constexpr std::array<std::uint32_t, 9> CopyCode{
    0x7e040280, 0x7e060280, 0x7e080280,
    0xf0001f28, 0x00000c02, 0xbf8c3f70,
    0xf0201f28, 0x00020c02, 0xbf810000,
};

std::array<std::uint32_t, 8> TextureDescriptor(const std::uint32_t* texels, std::uint32_t level) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32_32_32_32UInt << 20u),
        0u,
        0xfacu | (level << 12u) | (level << 16u) | (TileStandard256B << 20u) | (Type2DArray << 28u),
        0u,
        0u,
        0u,
        0u,
    };
}

void Copy(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t, 8> source, std::span<const std::uint32_t, 8> destination) {
    std::vector<std::uint32_t> userData(16, 0u);
    std::copy(source.begin(), source.end(), userData.begin());
    std::copy(destination.begin(), destination.end(), userData.begin() + 8);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(CopyCode.data()), std::as_bytes(std::span(CopyCode))}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{1, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(CopyCode.data()), CopyCode, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(CopyCode.data()));
    device.WaitIdle();
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        AgcDriver::Graphics::FlushCachedTextures(device.Device());
    }
    device.WaitIdle();
}

void Check(AgcDriver::VulkanDevice& device, std::uint32_t* texels, std::uint32_t sourceLevel, std::uint32_t destinationLevel) {
    auto* source = texels;
    auto* destination = texels + BlockWords;
    std::fill(texels, texels + 2u * BlockWords, Untouched);
    std::copy(Texel.begin(), Texel.end(), source);
    const auto from = TextureDescriptor(source, sourceLevel);
    const auto to = TextureDescriptor(destination, destinationLevel);
    Copy(device, from, to);
    const auto step = "copy from level " + std::to_string(sourceLevel) + " to level " + std::to_string(destinationLevel);
    for (std::size_t index = 0; index < 2u * BlockWords; ++index) {
        const auto channel = index % BlockWords;
        const auto expected = channel < Texel.size() ? Texel[channel] : Untouched;
        Require(texels[index] == expected, step + ": word " + std::to_string(index) + " holds " + std::to_string(texels[index]) + ", expected " + std::to_string(expected));
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        std::vector<std::uint32_t> storage(3u * BlockWords);
        auto* texels = reinterpret_cast<std::uint32_t*>((reinterpret_cast<std::uintptr_t>(storage.data()) + BlockBytes - 1u) & ~std::uintptr_t{BlockBytes - 1u});
        {
            GuestAllocations::Mutation mutation;
            mutation.Add(texels, 2u * BlockBytes, true, true, true);
        }
        Check(*device, texels, 0u, 0u);
        Check(*device, texels, 9u, 0u);
        Check(*device, texels, 0u, 9u);
        Check(*device, texels, 9u, 9u);
        {
            GuestAllocations::Mutation mutation;
            mutation.Remove(texels);
        }
        std::puts("level past the last mip tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
