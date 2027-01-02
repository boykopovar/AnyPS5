#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <numeric>
#include <span>
#include <stdexcept>
#include <string>

namespace {

constexpr std::uint32_t R32Uint = 20;
constexpr std::uint32_t Size = 64;
constexpr std::uint32_t RowWords = 64;
constexpr std::uint32_t Mip1Offset = RowWords * (Size / 4);
using Texture = std::array<std::uint32_t, RowWords * (Size + Size / 2 + Size / 4)>;
alignas(4096) Texture EqualBases{}, DifferentBases{};
alignas(256) constexpr std::array<std::uint32_t, 10> StoreCode{
    0x7e3c0280, 0x7e3e0281, 0x7e28029f, 0xf0201108, 0x0000141e,
    0x7e3c0281, 0x7e2802a0, 0xf0201108, 0x0002141e, 0xbf810000,
};

struct RegisteredTexture {
    Texture& words;

    explicit RegisteredTexture(Texture& texels) : words(texels) {
        GuestAllocations::Mutation().Add(words.data(), sizeof(words), true, true, true);
    }

    ~RegisteredTexture() {
        GuestAllocations::Mutation().Remove(words.data());
    }
};

void TestStorageImageMips(AgcDriver::VulkanDevice& device, Texture& texels, std::uint32_t secondBase) {
    std::iota(texels.begin(), texels.end(), 0xdead0000u);
    auto expected = texels;
    expected[Mip1Offset + RowWords] = 31;
    expected[(secondBase == 1 ? Mip1Offset : 0) + RowWords + 1] = 32;

    const auto address = reinterpret_cast<std::uintptr_t>(texels.data());
    std::array<std::uint32_t, 16> userData{};
    for (const auto offset : {0u, 8u}) {
        const auto base = offset == 0 ? 1u : secondBase;
        userData[offset] = static_cast<std::uint32_t>(address >> 8u);
        userData[offset + 1] = static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (R32Uint << 20u) | (((Size - 1u) & 3u) << 30u);
        userData[offset + 2] = ((Size - 1u) >> 2u) | ((Size - 1u) << 14u);
        userData[offset + 3] = 0x90000facu | (base << 12u) | (2u << 16u);
        userData[offset + 5] = 2u << 4u;
    }
    const std::span<const std::uint32_t> code(StoreCode);
    const auto pc = reinterpret_cast<std::uintptr_t>(code.data());
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{pc, std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{1, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderRecompiler::ShaderStage::Compute, pc, code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    const RegisteredTexture registration(texels);
    device.Dispatch(result, 1, 1, 1, {}, pc);
    device.WaitIdle();
    AgcDriver::Graphics::StorageTexture::FlushPending(address, sizeof(texels), nullptr, "test");
    device.WaitIdle();
    for (std::size_t i = 0; i < expected.size(); ++i) {
        if (texels[i] == expected[i]) continue;
        throw std::runtime_error("storage image bases 1 and " + std::to_string(secondBase) + " at word " + std::to_string(i) +
            " got " + std::to_string(texels[i]) + ", expected " + std::to_string(expected[i]));
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        TestStorageImageMips(*device, EqualBases, 1);
        TestStorageImageMips(*device, DifferentBases, 2);
        std::puts("storage image mip tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
