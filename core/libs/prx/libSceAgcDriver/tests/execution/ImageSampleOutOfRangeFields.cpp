#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestSamplerResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Inputs = 8;
constexpr std::uint32_t Results = 4;
constexpr std::uint32_t Size = 16;
constexpr std::uint32_t Levels = 5;
constexpr std::uint32_t Unorm8_8_8_8 = 56;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t ClampLastTexel = 0x92u;
constexpr std::uint32_t Point = 0u;
constexpr std::uint32_t Bilinear = 1u;
constexpr std::uint32_t AnisotropicBilinear = 3u;
constexpr std::uint32_t MipNone = 0u;
constexpr std::uint32_t MipPoint = 1u;
constexpr std::uint32_t MipLinear = 2u;
constexpr std::uint32_t MajorTexels = 8u;
constexpr std::uint32_t IsotropicLevel = 3u;

alignas(256) std::array<float, Threads * Inputs> Input{};
alignas(256) std::array<float, Threads * Results> Output{};
alignas(4096) std::array<std::uint8_t, 65536> Texels{};

alignas(256) constexpr std::array<std::uint32_t, 15> SampleGradientAndLod{
    0x34020085u, 0xe0381000u, 0x80000401u, 0xe0381010u, 0x80000801u, 0xbf8c3f70u, 0xf0880308u, 0x00820c04u,
    0xf0900308u, 0x00820e08u, 0xbf8c3f70u, 0x34020084u, 0xe0781000u, 0x80010c01u, 0xbf810000u,
};

struct SamplerFields {
    std::uint32_t magFilter;
    std::uint32_t minFilter;
    std::uint32_t mipFilter;
    std::uint32_t minLod;
    std::uint32_t maxLod;
    std::uint32_t anisotropyRatio = 0u;
};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::array<std::uint32_t, 8> TextureDescriptor() {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Texels.data()));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Unorm8_8_8_8 << 20u) | (((Size - 1u) & 3u) << 30u),
        ((Size - 1u) >> 2u) | ((Size - 1u) << 14u),
        0xfacu | ((Levels - 1u) << 16u) | (Type2D << 28u),
        0u,
        (Levels - 1u) << 4u,
        0u,
        0u,
    };
}

std::array<std::uint32_t, 4> SamplerDescriptor(const SamplerFields& fields) {
    return {
        ClampLastTexel | (fields.anisotropyRatio << 9u),
        fields.minLod | (fields.maxLod << 12u),
        (fields.magFilter << 20u) | (fields.minFilter << 22u) | (fields.mipFilter << 26u),
        0u,
    };
}

float LevelRed(std::uint32_t level) {
    return static_cast<float>(level * 40u + 10u) / 255.0f;
}

void FillTexels() {
    const auto surface = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor()));
    Require(surface.mips.size() == Levels, "the test surface has " + std::to_string(surface.mips.size()) + " mips, expected " + std::to_string(Levels));
    for (std::uint32_t level = 0; level < Levels; ++level) {
        const auto& mip = surface.mips.at(level);
        for (std::uint32_t y = 0; y < Size >> level; ++y) {
            for (std::uint32_t x = 0; x < Size >> level; ++x) {
                const auto offset = mip.tiledOffset + static_cast<std::uint64_t>(y) * mip.pitchBytes + x * 4u;
                Require(offset + 4u <= Texels.size(), "the test surface does not fit its buffer");
                Texels[offset] = static_cast<std::uint8_t>(level * 40u + 10u);
                Texels[offset + 1u] = (x & 1u) != 0u ? 0xffu : 0u;
            }
        }
    }
}

void FillInput() {
    for (std::uint32_t thread = 0; thread < Threads; ++thread) {
        auto* row = Input.data() + thread * Inputs;
        row[0] = static_cast<float>(MajorTexels) / Size;
        row[3] = 1.0f / Size;
        row[4] = 0.5f;
        row[5] = (static_cast<float>(thread % Size) + 0.5f) / Size;
        row[6] = static_cast<float>(thread) * 0.25f - 1.0f;
    }
}

std::array<float, Threads * Results> Run(AgcDriver::VulkanDevice& device, const SamplerFields& fields) {
    Output.fill(-1.0f);
    std::vector<std::uint32_t> userData(20, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(sizeof(Input)));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
    const auto texture = TextureDescriptor();
    const auto sampler = SamplerDescriptor(fields);
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    std::copy(texture.begin(), texture.end(), userData.begin() + 8);
    std::copy(sampler.begin(), sampler.end(), userData.begin() + 16);
    const std::span<const std::uint32_t> code(SampleGradientAndLod);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
    return Output;
}

void RequireNear(float value, float expected, const std::string& what) {
    Require(std::fabs(value - expected) < 0.01f, what + " is " + std::to_string(value) + ", expected " + std::to_string(expected));
}

void RequireLevel(AgcDriver::VulkanDevice& device, const SamplerFields& fields, std::uint32_t level, const std::string& name) {
    const auto results = Run(device, fields);
    for (std::uint32_t thread = 0; thread < Threads; ++thread) {
        const auto where = name + ": thread " + std::to_string(thread);
        RequireNear(results[thread * Results], LevelRed(level), where + " image_sample_d red");
        RequireNear(results[thread * Results + 2u], LevelRed(level), where + " image_sample_l red");
    }
}

void RunInvertedLodRange(AgcDriver::VulkanDevice& device) {
    RequireLevel(device, {Point, Point, MipPoint, 0x200u, 0x100u}, 2u, "MIN_LOD 2 past MAX_LOD 1, point mips");
    RequireLevel(device, {Bilinear, Bilinear, MipLinear, 0x200u, 0x100u}, 2u, "MIN_LOD 2 past MAX_LOD 1, linear mips");
    RequireLevel(device, {Point, Point, MipPoint, 0x100u, 0u}, 1u, "MIN_LOD 1 past MAX_LOD 0");
    RequireLevel(device, {Point, Point, MipPoint, 0xfffu, 0u}, Levels - 1u, "MIN_LOD 15.996 past MAX_LOD 0");
}

void RunInvertedLodRangeWithoutMips(AgcDriver::VulkanDevice& device) {
    const auto minified = Run(device, {Point, Bilinear, MipNone, 0x200u, 0x100u});
    const auto pointMinified = Run(device, {Bilinear, Point, MipNone, 0x200u, 0x100u});
    for (std::uint32_t thread = 0; thread < Threads; ++thread) {
        const auto where = "MIN_LOD 2 past MAX_LOD 1 without a mip filter: thread " + std::to_string(thread);
        RequireNear(minified[thread * Results + 2u], LevelRed(0u), where + " red");
        RequireNear(minified[thread * Results + 3u], 0.5f, where + " bilinear minification");
        const auto texel = pointMinified[thread * Results + 3u];
        Require(texel == 0.0f || texel == 1.0f, where + " point minification blended two texels into " + std::to_string(texel));
    }
}

void RunAnisotropyRatios(AgcDriver::VulkanDevice& device) {
    const auto fields = [](std::uint32_t ratio) { return SamplerFields{AnisotropicBilinear, AnisotropicBilinear, MipPoint, 0u, 0xfffu, ratio}; };
    const auto sample = [&](std::uint32_t ratio) { return Run(device, fields(ratio)); };
    const auto decoded = AgcDriver::Graphics::DecodeSamplerResource(SamplerDescriptor(fields(4u)));
    Require(decoded.anisotropyEnable && decoded.maxAnisotropy == 16.0f, "MAX_ANISO_RATIO 4 decodes to " + std::to_string(decoded.maxAnisotropy) + "x, expected 16x");
    const auto sixteen = sample(4u);
    bool separated = false;
    for (std::uint32_t thread = 0; thread < Threads; ++thread) separated = separated || std::fabs(sixteen[thread * Results] - LevelRed(IsotropicLevel)) >= 0.01f;
    std::puts(separated ? "a 16x ratio leaves the isotropic level on this device, comparing ratios 0 and 5 to 7 with it" : "a 16x ratio samples the isotropic level on this device, skipping the comparison with it");
    for (const std::uint32_t ratio : {0u, 5u, 6u, 7u}) {
        const auto results = sample(ratio);
        for (std::uint32_t thread = 0; thread < Threads; ++thread) {
            const auto where = "MAX_ANISO_RATIO " + std::to_string(ratio) + ": thread " + std::to_string(thread);
            RequireNear(results[thread * Results], LevelRed(IsotropicLevel), where + " image_sample_d red");
            Require(!separated || results[thread * Results] - sixteen[thread * Results] > 0.1f, where + " samples the level a 16x ratio does");
        }
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        FillTexels();
        FillInput();
        bool passed = true;
        for (const auto run : {RunInvertedLodRange, RunInvertedLodRangeWithoutMips, RunAnisotropyRatios}) {
            try {
                run(*device);
            } catch (const std::exception& error) {
                std::cerr << error.what() << '\n';
                passed = false;
            }
        }
        if (!passed) return 1;
        std::puts("image sample out-of-range sampler field tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
