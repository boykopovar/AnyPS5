#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include "ExecutionHelpers.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <limits>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
std::uint32_t Width = 8;
constexpr std::uint32_t Format8888UNorm = 56;
constexpr std::uint32_t Type1D = 8;
constexpr std::uint32_t ClampWrap = 0;
constexpr std::uint32_t ClampEdge = 2;
constexpr std::uint32_t ClampBorder = 6;

alignas(256) std::array<std::uint32_t, Threads * 4> Input{};
alignas(256) std::array<float, Threads * 4> Output{};
alignas(4096) std::array<std::uint8_t, 8192> Texels{};

alignas(256) constexpr std::array<std::uint32_t, 10> Gather1D{
    0x34020084, 0xe0381000, 0x80000201, 0xbf8c3f70, 0xf11c0100, 0x00820603, 0xbf8c3f70, 0xe0781000,
    0x80010601, 0xbf810000,
};
alignas(256) constexpr std::array<std::uint32_t, 10> Gather1DOffset{
    0x34020084, 0xe0381000, 0x80000201, 0xbf8c3f70, 0xf15c0100, 0x00820602, 0xbf8c3f70, 0xe0781000,
    0x80010601, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 10> Gather2DOnLine{
    0x34020084, 0xe0381000, 0x80000201, 0xbf8c3f70, 0xf11c0108, 0x00820603, 0xbf8c3f70, 0xe0781000,
    0x80010601, 0xbf810000,
};

struct Variant {
    std::span<const std::uint32_t> code;
    bool offset;
    std::uint32_t clamp;
    const char* name;
};

std::array<std::uint32_t, 8> TextureDescriptor() {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Texels.data()));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format8888UNorm << 20u) | (((Width - 1u) & 3u) << 30u),
        (Width - 1u) >> 2u,
        0xfacu | (Type1D << 28u),
        0u, 0u, 0u, 0u,
    };
}

std::array<std::uint32_t, 4> SamplerDescriptor(std::uint32_t clamp) {
    return {clamp | (clamp << 3u) | (clamp << 6u), 0u, 0u, 0u};
}

std::uint8_t Red(std::uint32_t x) {
    return static_cast<std::uint8_t>(x * 31u + 5u);
}

void FillTexels() {
    Texels.fill(0);
    const auto descriptor = TextureDescriptor();
    const auto surface = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(descriptor));
    const auto& mip = surface.mips.at(0);
    for (std::uint32_t x = 0; x < Width; ++x) {
        auto* texel = Texels.data() + mip.tiledOffset + x * 4u;
        texel[0] = Red(x);
        texel[1] = 0x11;
        texel[2] = 0x22;
        texel[3] = 0xff;
    }
}

float EdgeCoordinate(std::uint32_t tid, std::uint32_t width) {
    const double edge = static_cast<double>(static_cast<int>(tid / 8u * 5u) - 4) + 0.5;
    const auto below = static_cast<float>((edge - 1.0 / 512.0) / width);
    switch (tid % 8u) {
        case 0u: return static_cast<float>((edge - 3.0 / 1024.0) / width);
        case 1u: return static_cast<float>((edge - 1.0 / 1024.0) / width);
        case 2u: return static_cast<float>((edge + 1.0 / 1024.0) / width);
        case 3u: return std::nextafter(below, -8.0f);
        case 4u: return below;
        case 5u: return std::nextafter(below, 8.0f);
        case 6u: return std::nextafter(std::nextafter(below, 8.0f), 8.0f);
        default: return std::nextafter(std::nextafter(below, -8.0f), -8.0f);
    }
}

float FarCoordinate(std::uint32_t tid) {
    constexpr std::array<float, 16> values{63.96875f, -63.96875f, 64.0f, -64.0f, 65.3125f, -65.3125f, 1000.4375f, -1000.4375f, 65537.75f, -65537.75f, 16777218.0f, -16777218.0f,
        std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN(), 3.0e38f};
    return values[tid % values.size()];
}

enum class Coordinates { Spread, Edges, Far };

void FillInput(Coordinates coordinates) {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto offset = static_cast<std::int32_t>(tid % 11u) - 5;
        Input[tid * 4u + 0u] = (static_cast<std::uint32_t>(offset) & 0x3fu) | (tid % 3u == 0u ? 0x3f00u : 0u);
        Input[tid * 4u + 1u] = std::bit_cast<std::uint32_t>(coordinates == Coordinates::Edges ? EdgeCoordinate(tid, Width) : coordinates == Coordinates::Far ? FarCoordinate(tid) : -0.3f + 0.05f * static_cast<float>(tid));
        const std::array<float, 4> v{-1.0f, 0.0f, 0.5f, 2.0f};
        Input[tid * 4u + 2u] = std::bit_cast<std::uint32_t>(v[tid % v.size()]);
        Input[tid * 4u + 3u] = 0u;
    }
}

std::uint32_t Texel(int x, std::uint32_t clamp) {
    const int size = static_cast<int>(Width);
    if (clamp == ClampBorder && (x < 0 || x >= size)) return 0;
    const int address = clamp == ClampEdge ? std::clamp(x, 0, size - 1) : ((x % size) + size) % size;
    return Red(static_cast<std::uint32_t>(address));
}

int Left(float u, std::uint32_t width) {
    double coordinate = std::isnan(u) ? 0.0 : std::isinf(u) ? std::copysign(64.0, u) : u;
    if (std::abs(coordinate) > 64.0) coordinate = std::fmod(coordinate, 2.0) + std::copysign(64.0, coordinate);
    return static_cast<int>(std::floor((std::floor(coordinate * width * 256.0 + 0.5) - 128.0) / 256.0));
}

std::array<std::uint32_t, 4> Expected(std::uint32_t tid, const Variant& variant) {
    const float u = std::bit_cast<float>(Input[tid * 4u + 1u]);
    int left = Left(u, Width);
    if (variant.offset) {
        const auto field = Input[tid * 4u] & 0x3fu;
        left += static_cast<int>(field ^ 0x20u) - 0x20;
    }
    const auto first = Texel(left, variant.clamp);
    const auto second = Texel(left + 1, variant.clamp);
    return {first, second, second, first};
}

ShaderRecompiler::RecompileResult Compile(AgcDriver::VulkanDevice& device, const Variant& variant) {
    std::vector<std::uint32_t> userData(20, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(sizeof(Input)));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
    const auto texture = TextureDescriptor();
    const auto sampler = SamplerDescriptor(variant.clamp);
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    std::copy(texture.begin(), texture.end(), userData.begin() + 8);
    std::copy(sampler.begin(), sampler.end(), userData.begin() + 16);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(variant.code.data()), std::as_bytes(variant.code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(variant.code.data()), variant.code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

void Run(AgcDriver::VulkanDevice& device, const Variant& variant) {
    Output.fill(-1.0f);
    const auto result = Compile(device, variant);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(variant.code.data()));
    device.WaitIdle();
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto expected = Expected(tid, variant);
        for (std::uint32_t component = 0; component < 4u; ++component) {
            const float actual = Output[tid * 4u + component];
            const float scaled = actual * 255.0f;
            Require(std::fabs(scaled - std::round(scaled)) < 1e-3f && static_cast<std::uint32_t>(std::lround(scaled)) == expected[component], std::string(variant.name) + ", width " + std::to_string(Width) + ", u " + std::to_string(std::bit_cast<float>(Input[tid * 4u + 1u])) + ": thread " + std::to_string(tid) + " component " + std::to_string(component) + " is " + std::to_string(scaled) + "/255, expected " + std::to_string(expected[component]) + "/255");
        }
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        for (const auto width : {8u, 37u}) {
            Width = width;
            FillTexels();
            for (const auto coordinates : {Coordinates::Spread, Coordinates::Edges, Coordinates::Far}) {
                FillInput(coordinates);
                Run(*device, {Gather1D, false, ClampEdge, "1D gather, clamp to edge"});
                Run(*device, {Gather1D, false, ClampWrap, "1D gather, wrap"});
                Run(*device, {Gather1DOffset, true, ClampEdge, "1D gather with offsets, clamp to edge"});
                Run(*device, {Gather1DOffset, true, ClampWrap, "1D gather with offsets, wrap"});
                Run(*device, {Gather1D, false, ClampBorder, "1D gather, clamp to border"});
                Run(*device, {Gather2DOnLine, false, ClampEdge, "2D gather on a 1D texture, clamp to edge"});
                Run(*device, {Gather2DOnLine, false, ClampWrap, "2D gather on a 1D texture, wrap"});
                Run(*device, {Gather2DOnLine, false, ClampBorder, "2D gather on a 1D texture, clamp to border"});
            }
        }
        std::puts("image 1D gather tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
