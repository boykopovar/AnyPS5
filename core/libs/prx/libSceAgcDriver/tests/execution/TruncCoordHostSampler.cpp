#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>
#include <spirv/unified1/spirv.hpp>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 128;
constexpr std::uint32_t GatherThreads = 32;
constexpr std::uint32_t Words = 32;
constexpr std::uint32_t ResultWord = 8;
constexpr std::uint32_t LodResultWord = 8;
constexpr std::uint32_t Format32Float = 22;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t SwizzleXYZW = 0xfacu;
constexpr std::uint32_t ClampLastTexel = 0x92u;
constexpr std::uint32_t MaxLodRange = 0xfffu;
constexpr std::uint32_t MipWidth = 1000u;
constexpr std::uint32_t MipHeight = 1000u;
constexpr std::uint32_t MipLevels = 4u;
constexpr std::uint32_t Format8888UNorm = 56u;
constexpr std::uint32_t ImplicitTargetWidth = 64u;
constexpr std::uint32_t ImplicitTargetHeight = 16u;

alignas(256) std::array<std::uint32_t, Threads * Words> Buffer{};
alignas(256) std::array<std::uint32_t, Threads * 16> LodBuffer{};
alignas(256) std::array<std::uint32_t, GatherThreads * 4> GatherInput{};
alignas(256) std::array<std::uint32_t, GatherThreads * 4> GatherOutput{};
alignas(4096) std::array<std::uint8_t, 262144> Texels{};
alignas(4096) std::array<std::uint8_t, 6u * 1024u * 1024u> MipTexels{};
alignas(256) std::array<std::byte, ImplicitTargetWidth * ImplicitTargetHeight * 4u> ImplicitPixels{};

alignas(256) constexpr std::array<std::uint32_t, 14> SampleCode{
    0x34020087u, 0xe0301000u, 0x80000201u, 0xe0301004u, 0x80000301u, 0xbf8c3f70u,
    0x7e280302u, 0x7e2a0303u, 0xf09c0f08u, 0x00610c14u, 0xbf8c3f70u, 0xe0781020u,
    0x80000c01u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 40> SimpleLodCode{
    0x34020086u, 0xe0301000u, 0x80000201u, 0xe0301004u, 0x80000301u, 0xbf8c3f70u, 0x7e0802ffu, 0x402ccccdu,
    0xf09c0f08u, 0x00610802u, 0xf0900f08u, 0x00610c02u, 0xf0800f08u, 0x00611002u, 0xbf8c3f70u, 0xe0701010u,
    0x80000801u, 0xe0701014u, 0x80000901u, 0xe0701018u, 0x80000a01u, 0xe070101cu, 0x80000b01u, 0xe0701020u,
    0x80000c01u, 0xe0701024u, 0x80000d01u, 0xe0701028u, 0x80000e01u, 0xe070102cu, 0x80000f01u, 0xe0701030u,
    0x80001001u, 0xe0701034u, 0x80001101u, 0xe0701038u, 0x80001201u, 0xe070103cu, 0x80001301u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 10> GatherCode{
    0x34020084u, 0xe0381000u, 0x80000201u, 0xbf8c3f70u, 0xf1100108u, 0x00820602u, 0xbf8c3f70u, 0xe0781000u,
    0x80010601u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 27> GradientCode{
    0x34020087u, 0xe0301000u, 0x80000501u, 0xe0301004u, 0x80000601u, 0xe0301008u, 0x80000701u, 0xe030100cu,
    0x80000801u, 0xe0301010u, 0x80000901u, 0xe0301014u, 0x80000a01u, 0xe0301018u, 0x80000b01u, 0xbf8c3f70u,
    0xf08c0f08u, 0x00610c05u, 0xe0701020u, 0x80000c01u, 0xe0701024u, 0x80000d01u, 0xe0701028u, 0x80000e01u,
    0xe070102cu, 0x80000f01u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 6> ImplicitVertexCode{
    0xe0382000u, 0x80000005u, 0xbf8c3f70u, 0xf80008cfu, 0x03020100u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 10> ImplicitPixelCode{
    0xbefe0a7eu, 0x10040010u, 0x06060300u, 0x10060611u, 0xf0800f08u, 0x00610402u, 0xbf8c3f70u, 0xf800180fu,
    0x07060504u, 0xbf810000u,
};

constexpr std::array<std::array<float, 4>, 3> ImplicitTriangle{{{-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}}};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::array<std::uint32_t, 8> TextureDescriptor(const void* data, std::uint32_t width, std::uint32_t levels = 1u) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32Float << 20u) | (((width - 1u) & 3u) << 30u),
        (width - 1u) >> 2u,
        SwizzleXYZW | ((levels - 1u) << 16u) | (Type2D << 28u),
        0u,
        (levels - 1u) << 4u,
        0u,
        0u,
    };
}

std::array<std::uint32_t, 4> SamplerDescriptor(bool linear, bool trunc, bool unnormalized, std::uint32_t mipFilter = 0u, std::int32_t bias = 0) {
    std::uint32_t word0 = ClampLastTexel;
    if (unnormalized) word0 |= 1u << 15u;
    if (trunc) word0 |= 1u << 27u;
    const std::uint32_t word2 = (linear ? ((1u << 20u) | (1u << 22u)) : 0u) | (mipFilter << 26u) | (static_cast<std::uint32_t>(bias) & 0x3fffu);
    return {word0, MaxLodRange << 12u, word2, 0u};
}

void FillTexture(std::uint32_t width, std::uint32_t levels = 1u) {
    const auto descriptor = TextureDescriptor(Texels.data(), width, levels);
    const auto geometry = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(descriptor));
    Require(geometry.guestBytes <= Texels.size() && geometry.mips.size() == levels, "trunc coord: the texture does not fit the texel storage");
    Texels.fill(0xee);
    for (std::uint32_t level = 0; level < levels; ++level) {
        const auto& mip = geometry.mips.at(level);
        for (std::uint32_t x = 0; x < mip.width; ++x) {
            const float value = static_cast<float>(level * 100000u + x);
            const auto offset = geometry.GuestLayerOffset(0) + mip.tiledOffset + x * 4u;
            Require(offset + 4u <= Texels.size(), "trunc coord: texel out of range");
            std::memcpy(&Texels[offset], &value, 4u);
        }
    }
}

ShaderRecompiler::RecompileResult Compile(AgcDriver::VulkanDevice& device, const std::array<std::uint32_t, 8>& texture, const std::array<std::uint32_t, 4>& sampler, std::span<const std::uint32_t> code = SampleCode, std::span<std::uint32_t> storage = Buffer) {
    std::vector<std::uint32_t> userData(16, 0u);
    const auto buffer = BufferDescriptor(storage.data(), static_cast<std::uint32_t>(storage.size() * 4u));
    std::copy(buffer.begin(), buffer.end(), userData.begin());
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    std::copy(sampler.begin(), sampler.end(), userData.begin() + 12);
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

std::vector<float> Sample(AgcDriver::VulkanDevice& device, const ShaderRecompiler::RecompileResult& result, const std::vector<float>& coordinates, std::span<const std::uint32_t> code = SampleCode) {
    std::vector<float> outputs;
    outputs.reserve(coordinates.size());
    for (std::size_t first = 0; first < coordinates.size(); first += Threads) {
        const auto count = std::min<std::size_t>(Threads, coordinates.size() - first);
        Buffer.fill(0xdeadbeefu);
        for (std::uint32_t lane = 0; lane < Threads; ++lane) {
            const float u = lane < count ? coordinates[first + lane] : 0.5f;
            Buffer[lane * Words] = std::bit_cast<std::uint32_t>(u);
            Buffer[lane * Words + 1u] = std::bit_cast<std::uint32_t>(0.5f);
            Buffer[lane * Words + 2u] = 0xffffc0c0u;
        }
        device.Dispatch(result, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        device.WaitIdle();
        for (std::uint32_t lane = 0; lane < count; ++lane) outputs.push_back(std::bit_cast<float>(Buffer[lane * Words + ResultWord]));
    }
    return outputs;
}

std::vector<float> SampleSimpleLod(AgcDriver::VulkanDevice& device, const ShaderRecompiler::RecompileResult& result, const std::vector<float>& coordinates, std::span<const std::uint32_t> code) {
    std::vector<float> outputs;
    outputs.reserve(coordinates.size());
    for (std::size_t first = 0; first < coordinates.size(); first += Threads) {
        const auto count = std::min<std::size_t>(Threads, coordinates.size() - first);
        LodBuffer.fill(0u);
        for (std::uint32_t lane = 0; lane < Threads; ++lane) {
            const float u = lane < count ? coordinates[first + lane] : 0.5f;
            LodBuffer[lane * 16u] = std::bit_cast<std::uint32_t>(u);
            LodBuffer[lane * 16u + 1u] = std::bit_cast<std::uint32_t>(0.5f);
            LodBuffer[lane * 16u + 2u] = 0xffffc0c0u;
        }
        device.Dispatch(result, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        device.WaitIdle();
        for (std::uint32_t lane = 0; lane < count; ++lane) outputs.push_back(std::bit_cast<float>(LodBuffer[lane * 16u + LodResultWord]));
    }
    return outputs;
}

double Quantize(double scaled) {
    const double x = scaled * 256.0;
    const double lower = std::floor(x);
    const double fraction = x - lower;
    double rounded = lower;
    if (fraction > 0.5) rounded = lower + 1.0;
    else if (fraction == 0.5) rounded = std::fmod(lower, 2.0) == 0.0 ? lower : lower + 1.0;
    return rounded / 256.0;
}

int ConsolePointTexel(float coordinate, std::uint32_t width, bool unnormalized) {
    const double scale = unnormalized ? 1.0 : static_cast<double>(width);
    const double scaled = std::clamp(static_cast<double>(coordinate) * scale, 0.0, static_cast<double>(width));
    const auto index = static_cast<long long>(std::floor(Quantize(scaled)));
    return static_cast<int>(std::clamp<long long>(index, 0, static_cast<long long>(width) - 1));
}

double ConsoleLinearValue(float coordinate, std::uint32_t width) {
    const double scaled = std::clamp(static_cast<double>(coordinate) * static_cast<double>(width), 0.0, static_cast<double>(width));
    const double shifted = Quantize(scaled) - 0.5;
    const auto lower = static_cast<long long>(std::floor(shifted));
    const double weight = shifted - static_cast<double>(lower);
    const auto first = std::clamp<long long>(lower, 0, static_cast<long long>(width) - 1);
    const auto second = std::clamp<long long>(lower + 1, 0, static_cast<long long>(width) - 1);
    return (1.0 - weight) * static_cast<double>(first) + weight * static_cast<double>(second);
}

std::vector<float> PointCoordinates(std::uint32_t width, bool unnormalized) {
    std::vector<float> coordinates;
    coordinates.reserve(width * 3u + 14u);
    const float fw = static_cast<float>(width);
    for (std::uint32_t k = 0; k < width; ++k) {
        const float fk = static_cast<float>(k);
        coordinates.push_back(unnormalized ? fk : fk / fw);
        coordinates.push_back(unnormalized ? fk - 1.0f / 512.0f : (fk - 1.0f / 512.0f) / fw);
        coordinates.push_back(unnormalized ? fk + 1.0f / 512.0f : (fk + 1.0f / 512.0f) / fw);
    }
    coordinates.push_back(unnormalized ? 255.5f / 256.0f : 255.5f / (256.0f * fw));
    coordinates.push_back(3.0f / 4096.0f);
    coordinates.push_back(-0.0f);
    coordinates.push_back(1024.0f);
    coordinates.push_back(-1024.0f);
    for (const std::uint32_t n : {0u, 1u, 2u, 3u, 254u, 255u, 256u, 257u}) {
        const float tie = static_cast<float>(n) + 0.5f;
        coordinates.push_back(unnormalized ? tie / 256.0f : tie / (256.0f * fw));
    }
    return coordinates;
}

void CheckPointSamples(AgcDriver::VulkanDevice& device, std::uint32_t width, bool unnormalized) {
    FillTexture(width);
    const auto texture = TextureDescriptor(Texels.data(), width);
    const auto result = Compile(device, texture, SamplerDescriptor(false, false, unnormalized));
    const auto coordinates = PointCoordinates(width, unnormalized);
    const auto outputs = Sample(device, result, coordinates);
    for (std::size_t index = 0; index < coordinates.size(); ++index) {
        const auto expected = static_cast<float>(ConsolePointTexel(coordinates[index], width, unnormalized));
        const auto actual = outputs[index];
        Require(actual == expected,
                "trunc coord point (" + std::string(unnormalized ? "unnormalized" : "normalized") + ", width " + std::to_string(width) +
                ", sample " + std::to_string(index) + ", coordinate " + std::to_string(coordinates[index]) + "): read " + std::to_string(actual) +
                ", expected " + std::to_string(expected));
    }
}

void CheckTruncSet(AgcDriver::VulkanDevice& device, std::uint32_t width, bool unnormalized) {
    FillTexture(width);
    const auto texture = TextureDescriptor(Texels.data(), width);
    const auto result = Compile(device, texture, SamplerDescriptor(false, true, unnormalized));
    std::vector<float> coordinates;
    coordinates.reserve(width * 2u);
    for (std::uint32_t k = 0; k < width; ++k) {
        coordinates.push_back(unnormalized ? static_cast<float>(k) + 0.5f : (static_cast<float>(k) + 0.5f) / static_cast<float>(width));
    }
    for (std::uint32_t k = 0; k < width; ++k) {
        coordinates.push_back(unnormalized ? static_cast<float>(k) + 0.999f : (static_cast<float>(k) + 0.999f) / static_cast<float>(width));
    }
    const auto outputs = Sample(device, result, coordinates);
    for (std::uint32_t k = 0; k < width; ++k) {
        Require(outputs[k] == static_cast<float>(k),
                "trunc coord set (" + std::string(unnormalized ? "unnormalized" : "normalized") + ", width " + std::to_string(width) +
                ", k " + std::to_string(k) + "): read " + std::to_string(outputs[k]));
        Require(outputs[width + k] == static_cast<float>(k),
                "trunc coord set near edge (" + std::string(unnormalized ? "unnormalized" : "normalized") + ", width " + std::to_string(width) +
                ", k " + std::to_string(k) + "): read " + std::to_string(outputs[width + k]));
    }
}

void CheckLinearUnchanged(AgcDriver::VulkanDevice& device) {
    constexpr std::uint32_t Width = 1000;
    FillTexture(Width);
    const auto texture = TextureDescriptor(Texels.data(), Width);
    const auto result0 = Compile(device, texture, SamplerDescriptor(true, false, false));
    const auto result1 = Compile(device, texture, SamplerDescriptor(true, true, false));
    constexpr std::array<std::uint32_t, 8> Indices{0u, 1u, 2u, 137u, 499u, 500u, 967u, 999u};
    std::vector<float> exact;
    for (const auto k : Indices) exact.push_back(static_cast<float>(k) / static_cast<float>(Width));
    const auto outputs = Sample(device, result0, exact);
    for (std::size_t index = 0; index < exact.size(); ++index) {
        const auto expected = ConsoleLinearValue(exact[index], Width);
        const auto actual = static_cast<double>(outputs[index]);
        Require(std::fabs(actual - expected) <= 0.002,
                "trunc coord linear exact at k " + std::to_string(Indices[index]) + ": read " + std::to_string(actual) + ", expected " + std::to_string(expected));
    }
    std::vector<float> below;
    below.reserve(Width);
    for (std::uint32_t k = 0; k < Width; ++k) below.push_back((static_cast<float>(k) - 1.0f / 512.0f) / static_cast<float>(Width));
    const auto below0 = Sample(device, result0, below);
    const auto below1 = Sample(device, result1, below);
    for (std::size_t index = 0; index < below.size(); ++index) {
        Require(std::bit_cast<std::uint32_t>(below0[index]) == std::bit_cast<std::uint32_t>(below1[index]),
                "trunc coord linear below edge sample " + std::to_string(index) + ": " + std::to_string(below0[index]) + " != " + std::to_string(below1[index]));
    }
}

void CheckPointMip(AgcDriver::VulkanDevice& device) {
    constexpr std::uint32_t Width = 1024;
    constexpr std::uint32_t Levels = 6;
    FillTexture(Width, Levels);
    const auto texture = TextureDescriptor(Texels.data(), Width, Levels);
    for (std::uint32_t level = 0; level < 4u; ++level) {
        auto code = SimpleLodCode;
        code[7] = std::bit_cast<std::uint32_t>(static_cast<float>(level));
        const auto result = Compile(device, texture, SamplerDescriptor(false, false, false, 1u), code, LodBuffer);
        const auto extent = Width >> level;
        const auto coordinates = PointCoordinates(extent, false);
        const auto outputs = SampleSimpleLod(device, result, coordinates, code);
        for (std::size_t index = 0; index < coordinates.size(); ++index) {
            const auto expected = static_cast<float>(level * 100000u + static_cast<std::uint32_t>(ConsolePointTexel(coordinates[index], extent, false)));
            const auto actual = outputs[index];
            Require(actual == expected,
                    "trunc coord point mip level " + std::to_string(level) + " sample " + std::to_string(index) + ", coordinate " + std::to_string(coordinates[index]) +
                    ": read " + std::to_string(actual) + ", expected " + std::to_string(expected));
        }
    }
}

void CheckPointMipBias(AgcDriver::VulkanDevice& device) {
    constexpr std::uint32_t Width = 1024;
    constexpr std::uint32_t Levels = 6;
    FillTexture(Width, Levels);
    const auto texture = TextureDescriptor(Texels.data(), Width, Levels);
    auto code = SimpleLodCode;
    code[7] = std::bit_cast<std::uint32_t>(2.0f);
    const auto result = Compile(device, texture, SamplerDescriptor(false, false, false, 1u, -192), code, LodBuffer);
    constexpr std::uint32_t Level = 1;
    constexpr std::uint32_t Extent = Width >> Level;
    const auto coordinates = PointCoordinates(Extent, false);
    const auto outputs = SampleSimpleLod(device, result, coordinates, code);
    for (std::size_t index = 0; index < coordinates.size(); ++index) {
        const auto expected = static_cast<float>(Level * 100000u + static_cast<std::uint32_t>(ConsolePointTexel(coordinates[index], Extent, false)));
        const auto actual = outputs[index];
        Require(actual == expected,
                "trunc coord point mip bias sample " + std::to_string(index) + ", coordinate " + std::to_string(coordinates[index]) +
                ": read " + std::to_string(actual) + ", expected " + std::to_string(expected));
    }
}

std::array<std::uint32_t, 8> MipTextureDescriptor() {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(MipTexels.data()));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format8888UNorm << 20u) | (((MipWidth - 1u) & 3u) << 30u),
        ((MipWidth - 1u) >> 2u) | ((MipHeight - 1u) << 14u),
        SwizzleXYZW | ((MipLevels - 1u) << 16u) | (Type2D << 28u),
        0u,
        (MipLevels - 1u) << 4u,
        0u,
        0u,
    };
}

void FillMipTexture() {
    const auto descriptor = MipTextureDescriptor();
    const auto geometry = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(descriptor));
    Require(geometry.guestBytes <= MipTexels.size() && geometry.mips.size() == MipLevels, "trunc coord: the mip texture does not fit the texel storage");
    MipTexels.fill(0xee);
    for (std::uint32_t level = 0; level < MipLevels; ++level) {
        const auto& mip = geometry.mips.at(level);
        for (std::uint32_t y = 0; y < mip.height; ++y) {
            for (std::uint32_t x = 0; x < mip.width; ++x) {
                const auto offset = geometry.GuestLayerOffset(0) + mip.tiledOffset + static_cast<std::uint64_t>(y) * mip.pitchBytes + x * 4u;
                Require(offset + 4u <= MipTexels.size(), "trunc coord: mip texel out of range");
                MipTexels[offset] = static_cast<std::uint8_t>(x & 0xffu);
                MipTexels[offset + 1u] = static_cast<std::uint8_t>((x >> 8u) & 0xffu);
                MipTexels[offset + 2u] = static_cast<std::uint8_t>(17u + level * 50u);
                MipTexels[offset + 3u] = 255u;
            }
        }
    }
}

void CheckHugeCoordinate(AgcDriver::VulkanDevice& device) {
    constexpr std::uint32_t Width = 1000;
    FillTexture(Width);
    const auto texture = TextureDescriptor(Texels.data(), Width);
    const auto result = Compile(device, texture, SamplerDescriptor(false, false, false));
    constexpr float Huge = -1.0e30f;
    const auto outputs = Sample(device, result, {Huge});
    Require(outputs[0] == 0.0f, "trunc coord huge coordinate: read " + std::to_string(outputs[0]) + ", expected 0");
}

constexpr float DerivativeCoordinateU = 0.003999970853328705f;

std::array<std::uint32_t, 4> GradientOutput(AgcDriver::VulkanDevice& device, const std::array<std::uint32_t, 4>& sampler) {
    FillMipTexture();
    const auto texture = MipTextureDescriptor();
    Buffer.fill(0u);
    constexpr float Gradient = 0.0012f;
    constexpr float CoordinateU = DerivativeCoordinateU;
    constexpr float CoordinateV = 0.5f;
    for (std::uint32_t lane = 0; lane < Threads; ++lane) {
        auto* words = &Buffer[lane * Words];
        words[0] = std::bit_cast<std::uint32_t>(Gradient);
        words[1] = std::bit_cast<std::uint32_t>(Gradient);
        words[2] = std::bit_cast<std::uint32_t>(Gradient);
        words[3] = 0u;
        words[4] = std::bit_cast<std::uint32_t>(CoordinateU);
        words[5] = std::bit_cast<std::uint32_t>(CoordinateV);
        words[6] = 0u;
        words[7] = 0u;
    }
    const auto result = Compile(device, texture, sampler, GradientCode);
    device.Dispatch(result, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(GradientCode.data()));
    device.WaitIdle();
    return {Buffer[ResultWord], Buffer[ResultWord + 1u], Buffer[ResultWord + 2u], Buffer[ResultWord + 3u]};
}

void CheckDerivativeUnsnapped(AgcDriver::VulkanDevice& device) {
    const auto clear = GradientOutput(device, SamplerDescriptor(false, false, false, 1u));
    const auto trunc = GradientOutput(device, SamplerDescriptor(false, true, false, 1u));
    Require(clear == trunc, "trunc coord explicit derivative differs from TRUNC_COORD set");
    const auto red = std::lround(std::bit_cast<float>(clear[0]) * 255.0f);
    const auto green = std::lround(std::bit_cast<float>(clear[1]) * 255.0f);
    const auto blue = std::lround(std::bit_cast<float>(clear[2]) * 255.0f);
    const auto alpha = std::lround(std::bit_cast<float>(clear[3]) * 255.0f);
    bool matched = false;
    for (std::uint32_t level = 0; level < MipLevels; ++level) {
        const auto texel = static_cast<std::uint32_t>(DerivativeCoordinateU * static_cast<float>(MipWidth >> level));
        if (red == static_cast<int>(texel & 0xffu) && green == static_cast<int>((texel >> 8u) & 0xffu) && blue == static_cast<int>(17u + level * 50u) && alpha == 255) {
            matched = true;
            break;
        }
    }
    Require(matched,
            "trunc coord explicit derivative: read " + std::to_string(red) + "," + std::to_string(green) + "," + std::to_string(blue) + "," + std::to_string(alpha) +
            ", expected a texel of levels 0 to " + std::to_string(MipLevels - 1u));
}

std::vector<std::uint32_t> DrawImplicit(AgcDriver::VulkanDevice& device, float firstScale, float secondScale, std::uint32_t samplerMinLod = 0u, std::optional<std::array<std::uint32_t, 4>> guestSampler = std::nullopt) {
    const auto& target = device.Target();
    ImplicitPixels.fill(std::byte{0});
    std::vector<std::uint32_t> vertexUserData(4, 0u);
    const auto address = reinterpret_cast<std::uintptr_t>(ImplicitTriangle.data());
    const std::array<std::uint32_t, 4> vertexBuffer{
        static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (16u << 16u), 3u, 0x01016facu};
    std::copy(vertexBuffer.begin(), vertexBuffer.end(), vertexUserData.begin());
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(ImplicitVertexCode.data()), std::as_bytes(std::span(ImplicitVertexCode))}}};
    ShaderRecompiler::RecompileRequest vertex{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(ImplicitVertexCode.data()), ImplicitVertexCode, 0, {}},
        {64, 0, vertexUserData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
        target,
        {0, 0, 0, 64}
    };
    vertex.useCache = false;
    const auto vertexResult = ShaderRecompiler::Recompile(vertex);
    const auto vertexPush = static_cast<std::uint32_t>(vertexResult.pushConstants.size());

    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    pixel.wave32 = false;
    pixel.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionX) | ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionY);
    pixel.posX = true;
    pixel.posY = true;
    pixel.targetOutputMode[0] = 9;
    pixel.targetExportMapping.fill(0xe4u);
    std::vector<std::uint32_t> pixelUserData(18, 0u);
    const auto texture = MipTextureDescriptor();
    auto sampler = guestSampler.value_or(SamplerDescriptor(false, false, false, 1u));
    sampler[1] |= samplerMinLod;
    std::copy(texture.begin(), texture.end(), pixelUserData.begin() + 4);
    std::copy(sampler.begin(), sampler.end(), pixelUserData.begin() + 12);
    pixelUserData[16] = std::bit_cast<std::uint32_t>(firstScale);
    pixelUserData[17] = std::bit_cast<std::uint32_t>(secondScale);
    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{reinterpret_cast<std::uintptr_t>(ImplicitPixelCode.data()), std::as_bytes(std::span(ImplicitPixelCode))}}};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(ImplicitPixelCode.data()), ImplicitPixelCode, 0, {}},
        {64, 0, pixelUserData, std::nullopt, pixel, std::nullopt, pixelMemory},
        target,
        PixelPushLayout(vertexPush, target)
    };
    const auto pixelResult = ShaderRecompiler::Recompile(fragment);
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderStage::Vertex, &vertexResult, 0},
        {ShaderStage::Fragment, &pixelResult, PixelPushOffset(vertexPush, target)}
    }};

    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, 64u, 64u, std::nullopt, std::nullopt};
    state.color = {reinterpret_cast<std::uintptr_t>(ImplicitPixels.data()), {ImplicitTargetWidth, ImplicitTargetHeight}, VK_FORMAT_R8G8B8A8_UNORM, ImplicitPixels.size(), 0xe4u};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {ImplicitTargetWidth, ImplicitTargetHeight};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(ImplicitTargetHeight), static_cast<float>(ImplicitTargetWidth), -static_cast<float>(ImplicitTargetHeight), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {ImplicitTargetWidth, ImplicitTargetHeight}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    state.blendConstants = {};
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(ImplicitTriangle.size()), 0, 1, 0, false};
    device.Draw(state, draw, shaders);
    device.WaitIdle();
    return pixelResult.spirv.Copy();
}

void CheckGradientsScaleWithCoordinates(std::span<const std::uint32_t> spirv) {
    std::map<std::uint32_t, std::span<const std::uint32_t>> definitions;
    std::vector<std::span<const std::uint32_t>> samples;
    for (std::size_t cursor = 5; cursor < spirv.size() && (spirv[cursor] >> 16u) != 0u; cursor += spirv[cursor] >> 16u) {
        const auto instruction = spirv.subspan(cursor, spirv[cursor] >> 16u);
        const auto op = instruction[0] & 0xffffu;
        if (op == spv::OpFDiv || op == spv::OpCompositeConstruct) definitions[instruction[2]] = instruction;
        if (op == spv::OpImageSampleExplicitLod && instruction.size() >= 8u && (instruction[5] & spv::ImageOperandsGradMask) != 0u) samples.push_back(instruction);
    }
    const auto divided = [&](std::uint32_t id) {
        const auto vector = definitions.find(id);
        if (vector == definitions.end() || (vector->second[0] & 0xffffu) != spv::OpCompositeConstruct) return false;
        const auto component = definitions.find(vector->second[3]);
        return component != definitions.end() && (component->second[0] & 0xffffu) == spv::OpFDiv;
    };
    bool scaled = false;
    for (const auto& sample : samples) {
        if (!divided(sample[4])) continue;
        scaled = true;
        Require(divided(sample[6]) && divided(sample[7]), "trunc coord implicit unnormalized anisotropic point: the coordinate is divided by the image size, the gradients are not");
    }
    Require(scaled, "trunc coord implicit unnormalized anisotropic point: no sample with gradients divides the coordinate by the image size");
}

void CheckImplicitPointMip(AgcDriver::VulkanDevice& device) {
    FillMipTexture();
    constexpr float Scale = 0.0015999883180484176f;
    DrawImplicit(device, Scale, Scale);
    for (std::uint32_t y = 0; y < ImplicitTargetHeight; ++y) {
        for (std::uint32_t x = 0; x < ImplicitTargetWidth; ++x) {
            const auto coordinate = static_cast<float>(Scale * (static_cast<float>(x) + 0.5f));
            const auto expected = static_cast<std::uint32_t>(ConsolePointTexel(coordinate, MipWidth >> 1u, false));
            const auto offset = (y * ImplicitTargetWidth + x) * 4u;
            const auto red = std::to_integer<std::uint32_t>(ImplicitPixels[offset]);
            const auto green = std::to_integer<std::uint32_t>(ImplicitPixels[offset + 1u]);
            const auto blue = std::to_integer<std::uint32_t>(ImplicitPixels[offset + 2u]);
            const auto alpha = std::to_integer<std::uint32_t>(ImplicitPixels[offset + 3u]);
            Require(red == (expected & 0xffu) && green == ((expected >> 8u) & 0xffu) && blue == 67u && alpha == 255u,
                    "trunc coord implicit point mip pixel " + std::to_string(x) + "," + std::to_string(y) + ": read " + std::to_string(red) + "," + std::to_string(green) + "," +
                    std::to_string(blue) + "," + std::to_string(alpha) + ", expected texel " + std::to_string(expected) + " of level 1");
        }
    }
}

void CheckImplicitPointMipMinLod(AgcDriver::VulkanDevice& device) {
    FillMipTexture();
    constexpr float Scale = 0.0008f;
    constexpr std::uint32_t MinLod = 192u;
    DrawImplicit(device, Scale, Scale, MinLod);
    for (std::uint32_t y = 0; y < ImplicitTargetHeight; ++y) {
        for (std::uint32_t x = 0; x < ImplicitTargetWidth; ++x) {
            const auto coordinate = static_cast<float>(Scale * (static_cast<float>(x) + 0.5f));
            const auto expected = static_cast<std::uint32_t>(ConsolePointTexel(coordinate, MipWidth >> 1u, false));
            const auto offset = (y * ImplicitTargetWidth + x) * 4u;
            const auto red = std::to_integer<std::uint32_t>(ImplicitPixels[offset]);
            const auto green = std::to_integer<std::uint32_t>(ImplicitPixels[offset + 1u]);
            const auto blue = std::to_integer<std::uint32_t>(ImplicitPixels[offset + 2u]);
            const auto alpha = std::to_integer<std::uint32_t>(ImplicitPixels[offset + 3u]);
            Require(red == (expected & 0xffu) && green == ((expected >> 8u) & 0xffu) && blue == 67u && alpha == 255u,
                    "trunc coord implicit point mip with fractional minimum LOD pixel " + std::to_string(x) + "," + std::to_string(y) + ": read " + std::to_string(red) + "," + std::to_string(green) + "," +
                    std::to_string(blue) + "," + std::to_string(alpha) + ", expected texel " + std::to_string(expected) + " of level 1");
        }
    }
}

void CheckImplicitUnnormalizedAnisotropicPoint(AgcDriver::VulkanDevice& device) {
    FillMipTexture();
    constexpr float TexelsPerPixel = 3.0f;
    auto sampler = SamplerDescriptor(false, false, true, 1u);
    sampler[0] |= 4u << 9u;
    sampler[2] |= (2u << 20u) | (2u << 22u);
    CheckGradientsScaleWithCoordinates(DrawImplicit(device, TexelsPerPixel, 1.0f, 0u, sampler));
    for (std::uint32_t y = 0; y < ImplicitTargetHeight; ++y) {
        for (std::uint32_t x = 0; x < ImplicitTargetWidth; ++x) {
            const auto coordinate = TexelsPerPixel * (static_cast<float>(x) + 0.5f);
            const auto offset = (y * ImplicitTargetWidth + x) * 4u;
            const auto red = std::to_integer<std::uint32_t>(ImplicitPixels[offset]);
            const auto green = std::to_integer<std::uint32_t>(ImplicitPixels[offset + 1u]);
            const auto blue = std::to_integer<std::uint32_t>(ImplicitPixels[offset + 2u]);
            const auto alpha = std::to_integer<std::uint32_t>(ImplicitPixels[offset + 3u]);
            Require(std::fabs(static_cast<float>(red) - coordinate) <= TexelsPerPixel && green == 0u && blue == 17u && alpha == 255u,
                    "trunc coord implicit unnormalized anisotropic point pixel " + std::to_string(x) + "," + std::to_string(y) + ": read " + std::to_string(red) + "," + std::to_string(green) + "," +
                    std::to_string(blue) + "," + std::to_string(alpha) + ", expected texels around " + std::to_string(coordinate) + " of level 0");
        }
    }
}

void CheckNotSnapped(AgcDriver::VulkanDevice& device) {
    constexpr std::uint32_t Width = 1024;
    constexpr std::uint32_t Levels = 6;
    FillTexture(Width, Levels);
    const auto texture = TextureDescriptor(Texels.data(), Width, Levels);
    auto code = SimpleLodCode;
    code[7] = std::bit_cast<std::uint32_t>(2.5f);
    const auto linear0 = Compile(device, texture, SamplerDescriptor(false, false, false, 2u), code, LodBuffer);
    const auto linear1 = Compile(device, texture, SamplerDescriptor(false, true, false, 2u), code, LodBuffer);
    const auto coordinates = PointCoordinates(Width, false);
    const auto out0 = SampleSimpleLod(device, linear0, coordinates, code);
    const auto out1 = SampleSimpleLod(device, linear1, coordinates, code);
    for (std::size_t index = 0; index < coordinates.size(); ++index) {
        Require(std::bit_cast<std::uint32_t>(out0[index]) == std::bit_cast<std::uint32_t>(out1[index]),
                "trunc coord linear mip sample " + std::to_string(index) + ": " + std::to_string(out0[index]) + " != " + std::to_string(out1[index]));
    }

    FillTexture(1000);
    const auto gatherTexture = TextureDescriptor(Texels.data(), 1000);
    std::vector<float> us;
    us.push_back(1.2f / 1000.0f);
    for (std::uint32_t k = 0; k + 1u < GatherThreads; ++k) us.push_back(static_cast<float>(k) / 1000.0f);
    const auto runGather = [&](const std::array<std::uint32_t, 4>& sampler) {
        std::vector<std::uint32_t> userData(20, 0u);
        const auto input = BufferDescriptor(GatherInput.data(), static_cast<std::uint32_t>(GatherInput.size() * 4u));
        const auto output = BufferDescriptor(GatherOutput.data(), static_cast<std::uint32_t>(GatherOutput.size() * 4u));
        std::copy(input.begin(), input.end(), userData.begin());
        std::copy(output.begin(), output.end(), userData.begin() + 4);
        std::copy(gatherTexture.begin(), gatherTexture.end(), userData.begin() + 8);
        std::copy(sampler.begin(), sampler.end(), userData.begin() + 16);
        std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(GatherCode.data()), std::as_bytes(std::span(GatherCode))}}};
        ShaderRecompiler::ShaderComputeStageInfo compute{{GatherThreads, 1, 1}, 0u, {false, false, false}, false, 1};
        ShaderRecompiler::RecompileRequest request{
            {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(GatherCode.data()), GatherCode, 0, {}},
            {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
            device.Target(),
            {0, 0, 0, 128}
        };
        request.useCache = false;
        const auto result = ShaderRecompiler::Recompile(request);
        GatherInput.fill(0u);
        GatherOutput.fill(0xdeadbeefu);
        for (std::uint32_t lane = 0; lane < GatherThreads; ++lane) {
            GatherInput[lane * 4u] = std::bit_cast<std::uint32_t>(us[lane]);
            GatherInput[lane * 4u + 1u] = std::bit_cast<std::uint32_t>(0.5f);
            GatherInput[lane * 4u + 2u] = 0u;
            GatherInput[lane * 4u + 3u] = 0u;
        }
        device.Dispatch(result, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(GatherCode.data()));
        device.WaitIdle();
    };
    runGather(SamplerDescriptor(false, false, false, 1u));
    const auto output0 = GatherOutput;
    runGather(SamplerDescriptor(false, true, false, 1u));
    const auto output1 = GatherOutput;
    for (std::size_t index = 0; index < output0.size(); ++index) {
        Require(output0[index] == output1[index], "trunc coord gather output " + std::to_string(index) + " differs from TRUNC_COORD set");
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        for (const std::uint32_t width : {1000u, 333u, 16384u}) {
            CheckPointSamples(*device, width, false);
            CheckPointSamples(*device, width, true);
        }
        for (const std::uint32_t width : {1000u, 333u, 16384u}) {
            CheckTruncSet(*device, width, false);
            CheckTruncSet(*device, width, true);
        }
        CheckLinearUnchanged(*device);
        CheckHugeCoordinate(*device);
        CheckPointMip(*device);
        CheckPointMipBias(*device);
        CheckImplicitPointMip(*device);
        CheckImplicitPointMipMinLod(*device);
        CheckImplicitUnnormalizedAnisotropicPoint(*device);
        CheckDerivativeUnsnapped(*device);
        CheckNotSnapped(*device);
        std::puts("trunc coord host sampler tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
