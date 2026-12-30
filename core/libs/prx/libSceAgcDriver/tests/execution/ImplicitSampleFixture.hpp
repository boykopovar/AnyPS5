#pragma once

#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <span>
#include <vector>

namespace {

// A 64x64 R32_FLOAT image whose seven mips hold 10, 50, ... 250, sampled without a LOD at (thread, 0.5):
// neighbours in a quad are one or two whole images apart, so the footprint selects the last mip.
constexpr std::uint32_t SampledSize = 64;
constexpr std::uint32_t SampledMips = 7;
alignas(256) std::array<std::uint32_t, 16384> SampledTexels{};
alignas(256) std::array<std::uint32_t, 128> SampledCode{};

float SampledMark(std::uint32_t level) {
    return static_cast<float>(10u + 40u * level);
}

std::uint32_t ExpectedImplicitSample(const ShaderRecompiler::SpirvTarget& target) {
    return std::bit_cast<std::uint32_t>(SampledMark(TargetHasCapability(target, spv::CapabilityComputeDerivativeGroupLinearKHR) ? SampledMips - 1u : 0u));
}

// Puts the sample behind the first instruction (v_lshlrev_b32 v1, n, v0) and stores it at storeOffset of the thread's output.
// Uses v7 to v9, the T# in s[12:19] and the S# in s[20:23].
std::span<const std::uint32_t> WithImplicitSample(std::span<const std::uint32_t> code, std::uint32_t storeOffset) {
    const std::array<std::uint32_t, 7> sample{0x7e100d00u, 0x7e1202f0u, 0xf0800108u, 0x00a30708u, 0xbf8c3f70u, 0xe0701000u | storeOffset, 0x80010701u};
    AgcDriver::Graphics::Require(code.size() + sample.size() <= SampledCode.size(), "implicit sample fixture: the shader does not fit");
    SampledCode.fill(0xbf810000u);
    SampledCode[0] = code[0];
    std::copy(sample.begin(), sample.end(), SampledCode.begin() + 1);
    std::copy(code.begin() + 1, code.end(), SampledCode.begin() + 1 + sample.size());
    return {SampledCode.data(), code.size() + sample.size()};
}

void AddImplicitSampleUserData(std::vector<std::uint32_t>& userData) {
    const auto address = reinterpret_cast<std::uintptr_t>(SampledTexels.data());
    const std::array<std::uint32_t, 8> texture{
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (22u << 20u) | (((SampledSize - 1u) & 3u) << 30u),
        ((SampledSize - 1u) >> 2u) | ((SampledSize - 1u) << 14u),
        0xfacu | ((SampledMips - 1u) << 16u) | (9u << 28u),
        0u,
        (SampledMips - 1u) << 4u,
        0u,
        0u,
    };
    const std::array<std::uint32_t, 4> sampler{0u, 0xfffu << 12u, 1u << 26u, 0u};
    const auto geometry = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(texture));
    AgcDriver::Graphics::Require(geometry.guestBytes <= sizeof(SampledTexels) && geometry.mips.size() == SampledMips, "implicit sample fixture: unexpected image layout");
    for (std::uint32_t level = 0; level < SampledMips; ++level) {
        const auto& mip = geometry.mips[level];
        for (std::uint32_t y = 0; y < mip.height; ++y) for (std::uint32_t x = 0; x < mip.width; ++x) {
            SampledTexels[(mip.tiledOffset + static_cast<std::uint64_t>(y) * mip.pitchBytes) / 4u + x] = std::bit_cast<std::uint32_t>(SampledMark(level));
        }
    }
    userData.resize(24, 0u);
    std::copy(texture.begin(), texture.end(), userData.begin() + 12);
    std::copy(sampler.begin(), sampler.end(), userData.begin() + 20);
}

}
