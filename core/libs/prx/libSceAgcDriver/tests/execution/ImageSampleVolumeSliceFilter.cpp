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
#include <cstdlib>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 64;
constexpr std::uint32_t Side = 4;
constexpr std::uint32_t Format32Float = 22;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Type3D = 10;
constexpr std::uint32_t Point = 0;
constexpr std::uint32_t Linear = 1;
constexpr std::uint32_t AnisoLinear = 3;
constexpr std::uint32_t Truncate = 1u << 27u;
constexpr std::uint32_t MipPoint = 1u << 26u;
constexpr std::uint32_t FullLodRange = 0xfffu << 12u;
constexpr std::uint32_t TargetWidth = 32;
constexpr std::uint32_t TargetHeight = 16;
constexpr float SecondLevelTexel = 200.0f;
constexpr float Infinity = std::numeric_limits<float>::infinity();

alignas(256) std::array<std::uint32_t, Threads * 4> Input{};
alignas(256) std::array<float, Threads * 4> Output{};
alignas(4096) std::array<std::uint8_t, 65536> Texels{};
alignas(4096) std::array<std::uint8_t, 65536> MippedTexels{};
alignas(4096) std::array<std::uint8_t, 4096> PlaneTexels{};
alignas(256) std::array<std::uint32_t, 16> VolumeTable{};
alignas(256) std::array<float, TargetWidth * TargetHeight * 4> Pixels{};

alignas(256) constexpr std::array<std::uint32_t, 12> LevelZero{
    0x34020084, 0xe0381000, 0x80000201, 0xbf8c3f70, 0xf09c0110, 0x00820603, 0xbf8c3f70, 0xe0701000, 0x80010601, 0xbf810000, 0xbf810000, 0xbf810000,
};
alignas(256) constexpr std::array<std::uint32_t, 12> LevelZeroOffset{
    0x34020084, 0xe0381000, 0x80000201, 0xbf8c3f70, 0xf0dc0110, 0x00820602, 0xbf8c3f70, 0xe0701000, 0x80010601, 0xbf810000, 0xbf810000, 0xbf810000,
};
alignas(256) constexpr std::array<std::uint32_t, 17> VolumeAndPlane{
    0x34020084, 0xe0381000, 0x80000201, 0xbf8c3f70, 0x101006f6, 0x101208f6, 0xf09c0110, 0x00820603, 0xf09c0108, 0x00e50708, 0xbf8c3f70, 0xe0741000, 0x80010601, 0xbf810000, 0xbf810000, 0xbf810000, 0xbf810000,
};
alignas(256) constexpr std::array<std::uint32_t, 13> ExplicitLod{
    0x34020084, 0xe0381000, 0x80000201, 0xbf8c3f70, 0x7e0c0302, 0xf0900110, 0x00820603, 0xbf8c3f70, 0xe0701000, 0x80010601, 0xbf810000, 0xbf810000, 0xbf810000,
};
alignas(256) constexpr std::array<std::uint32_t, 12> ImplicitCompute{
    0x34020084, 0xe0381000, 0x80000201, 0xbf8c3f70, 0xf0800110, 0x00820603, 0xbf8c3f70, 0xe0701000, 0x80010601, 0xbf810000, 0xbf810000, 0xbf810000,
};
alignas(256) constexpr std::array<std::uint32_t, 13> ClampedCompute{
    0x34020084, 0xe0381000, 0x80000201, 0xbf8c3f70, 0x7e0c0302, 0xf0840110, 0x00820603, 0xbf8c3f70, 0xe0701000, 0x80010601, 0xbf810000, 0xbf810000, 0xbf810000,
};
alignas(256) constexpr std::array<std::uint32_t, 21> Derivatives{
    0x34020084, 0xe0381000, 0x80000201, 0xbf8c3f70, 0x7e140302, 0x7e160280, 0x7e180280, 0x7e1a0280, 0x7e1c0280, 0x7e1e0280, 0x7e200303, 0x7e220304, 0x7e240305,
    0xf0880110, 0x0082060a, 0xbf8c3f70, 0xe0701000, 0x80010601, 0xbf810000, 0xbf810000, 0xbf810000,
};
alignas(256) constexpr std::array<std::uint32_t, 6> VertexCode{
    0xe0382000, 0x80000005, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xbf810000,
};
alignas(256) constexpr std::array<std::uint32_t, 14> ImplicitPixel{
    0xbefe0a7e, 0x10040010, 0x10060211, 0x06080300, 0x10080813, 0x7e020212, 0xf0800f10, 0x00610402, 0xbf8c3f70, 0xf800180f, 0x07060504, 0xbf810000, 0xbf810000, 0xbf810000,
};
alignas(256) constexpr std::array<std::uint32_t, 14> BiasPixel{
    0xbefe0a7e, 0x10040010, 0x10060211, 0x06080300, 0x10080813, 0x7e020212, 0xf0940f10, 0x00610401, 0xbf8c3f70, 0xf800180f, 0x07060504, 0xbf810000, 0xbf810000, 0xbf810000,
};
alignas(256) constexpr std::array<std::uint32_t, 27> TablePixel{
    0xbefe0a7e, 0x7e100f00, 0x36101081, 0x4a101004, 0x06080300, 0x10080813, 0x10040010, 0x10060211, 0x7e020212, 0xbea8047e,
    0x7e280508, 0x7d841014, 0xbeaa246a, 0x8f158514, 0xf42c0600, 0x2a000000, 0xbf8cc07f, 0xf0940f10,
    0x00660901, 0x8afe6a2a, 0xbf89fff5, 0xbefe0428, 0xbf8c3f70, 0xf800180f, 0x0c0b0a09, 0xbf810000, 0xbf810000,
};
alignas(16) constexpr std::array<std::array<float, 4>, 3> Triangle{{{-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}}};

struct Sampler {
    std::uint32_t mag;
    std::uint32_t min;
    std::uint32_t slice;
    std::uint32_t clamp = 0;
    std::uint32_t reduction = 0;
    std::uint32_t extra0 = 0;
    std::uint32_t word1 = FullLodRange;
    std::uint32_t extra2 = MipPoint;
};

struct Case {
    std::span<const std::uint32_t> code;
    Sampler sampler;
    std::uint32_t depth;
    std::string name;
    std::uint32_t first = 0;
    bool magnified = true;
    std::uint32_t levels = 1;
};

std::array<std::uint32_t, 8> TextureDescriptor(std::uint32_t depth, std::uint32_t levels, const std::uint8_t* texels = Texels.data()) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32Float << 20u) | (((Side - 1u) & 3u) << 30u),
        ((Side - 1u) >> 2u) | ((Side - 1u) << 14u),
        0xfacu | ((levels - 1u) << 16u) | (Type3D << 28u),
        depth - 1u,
        (levels - 1u) << 4u,
        0u,
        0u,
    };
}

std::array<std::uint32_t, 4> SamplerDescriptor(const Sampler& sampler) {
    return {sampler.clamp * 0x49u | (sampler.reduction << 29u) | sampler.extra0, sampler.word1, (sampler.mag << 20u) | (sampler.min << 22u) | (sampler.slice << 24u) | sampler.extra2, 0u};
}

float Texel(std::uint32_t x, std::uint32_t y, std::uint32_t z) {
    return static_cast<float>((x * 37u + y * 59u + z * 83u + x * y * z * 11u) % 127u + 1u);
}

void FillTexels(std::uint32_t depth, std::uint32_t levels, float secondLevel = -500.0f) {
    const auto geometry = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(depth, levels)));
    Require(geometry.guestBytes <= Texels.size(), "volume slice filter: the volume does not fit the texel storage");
    Texels.fill(0);
    for (std::uint32_t level = 0; level < levels; ++level) {
        const auto& mip = geometry.mips.at(level);
        for (std::uint32_t z = 0; z < std::max(depth >> level, 1u); ++z) {
            for (std::uint32_t y = 0; y < mip.height; ++y) {
                for (std::uint32_t x = 0; x < mip.width; ++x) {
                    const auto value = std::bit_cast<std::array<std::uint8_t, 4>>(level == 0u ? Texel(x, y, z) : secondLevel);
                    std::copy(value.begin(), value.end(), &Texels[geometry.GuestLayerOffset(z) + mip.tiledOffset + static_cast<std::uint64_t>(y) * mip.pitchBytes + x * 4u]);
                }
            }
        }
    }
}

float SliceCoordinate(std::uint32_t tid, std::uint32_t depth) {
    const auto extent = static_cast<float>(depth);
    const auto step = static_cast<int>(tid) - 20;
    if (tid < 20u) return static_cast<float>(static_cast<int>(tid) - 6) / extent;
    if (tid < 40u) return (static_cast<float>(step) - 4.5f + static_cast<float>((step * 97) % 256) / 256.0f) / extent;
    if (tid < 56u) return (static_cast<float>((step * 5) % 24 - 8) + (tid % 2u == 0u ? 0.0f : 0.5f) + static_cast<float>(step % 3 - 1) / 512.0f) / extent;
    constexpr std::array<float, 8> extremes{0x1.0p-30f, -0x1.0p-30f, -0.0f, 1000.3f, -1000.3f, Infinity, -Infinity, std::numeric_limits<float>::quiet_NaN()};
    return extremes[tid - 56u];
}

void FillInput(const Case& test) {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        Input[tid * 4u + 0u] = test.first;
        Input[tid * 4u + 1u] = std::bit_cast<std::uint32_t>(static_cast<float>(static_cast<int>(tid * 211u % 128u | 1u) - 32) / 64.0f);
        Input[tid * 4u + 2u] = std::bit_cast<std::uint32_t>(static_cast<float>(static_cast<int>(tid * 607u % 128u | 1u) - 32) / 64.0f);
        Input[tid * 4u + 3u] = std::bit_cast<std::uint32_t>(SliceCoordinate(tid, test.depth));
    }
}

std::optional<std::uint32_t> Address(long long index, long long extent, std::uint32_t clamp) {
    if (clamp == 0u) return static_cast<std::uint32_t>(((index % extent) + extent) % extent);
    if (clamp == 1u) {
        const auto phase = ((index % (2 * extent)) + 2 * extent) % (2 * extent);
        return static_cast<std::uint32_t>(phase < extent ? phase : 2 * extent - 1 - phase);
    }
    if (clamp == 3u && index < 0) index = -1 - index;
    if (clamp == 6u && (index < 0 || index >= extent)) return std::nullopt;
    return static_cast<std::uint32_t>(std::clamp(index, 0ll, extent - 1));
}

struct Tap {
    std::optional<std::uint32_t> index;
    double weight;
};

std::vector<Tap> Taps(float coordinate, std::uint32_t extent, std::uint32_t clamp, bool linear, bool truncate, int offset) {
    if (std::isnan(coordinate)) coordinate = 0.0f;
    if (std::isinf(coordinate)) coordinate = clamp <= 1u ? 0.0f : std::copysign(256.0f, coordinate);
    const auto scaled = static_cast<double>(coordinate) * extent * 256.0;
    auto fixed = std::floor(scaled);
    const auto rest = scaled - fixed;
    if (!truncate && (rest > 0.5 || (rest == 0.5 && std::fmod(fixed, 2.0) != 0.0))) fixed += 1.0;
    const auto position = static_cast<long long>(fixed) - (linear ? 128 : 0);
    const auto first = (position >> 8) + offset;
    if (!linear) return {{Address(first, extent, clamp), 1.0}};
    const auto fraction = static_cast<double>(position & 255) / 256.0;
    return {{Address(first, extent, clamp), 1.0 - fraction}, {Address(first + 1, extent, clamp), fraction}};
}

double Expected(float u, float v, float r, const Sampler& sampler, std::uint32_t depth, bool magnified, std::uint32_t offsets) {
    const bool linear = ((magnified ? sampler.mag : sampler.min) & 1u) != 0u;
    const bool slices = sampler.slice == 1u ? false : sampler.slice == 2u ? true : linear;
    const bool truncate = (sampler.extra0 & Truncate) != 0u;
    const auto offset = [&](std::uint32_t shift) { return static_cast<int>(((offsets >> shift) & 0x3fu) ^ 0x20u) - 0x20; };
    double sum = 0.0;
    std::optional<double> least;
    std::optional<double> most;
    for (const auto& z : Taps(r, depth, sampler.clamp, slices, truncate, offset(16u))) {
        for (const auto& y : Taps(v, Side, sampler.clamp, linear, truncate, offset(8u))) {
            for (const auto& x : Taps(u, Side, sampler.clamp, linear, truncate, offset(0u))) {
                const double value = x.index && y.index && z.index ? Texel(*x.index, *y.index, *z.index) : 0.0;
                const double weight = x.weight * y.weight * z.weight;
                if (weight == 0.0) continue;
                sum += value * weight;
                least = std::min(least.value_or(value), value);
                most = std::max(most.value_or(value), value);
            }
        }
    }
    return sampler.reduction == 0u ? sum : sampler.reduction == 1u ? least.value() : most.value();
}

void Run(AgcDriver::VulkanDevice& device, const Case& test) {
    FillTexels(test.depth, test.levels);
    FillInput(test);
    Output.fill(-1.0f);
    std::vector<std::uint32_t> userData(20, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(sizeof(Input)));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
    const auto texture = TextureDescriptor(test.depth, test.levels);
    const auto sampler = SamplerDescriptor(test.sampler);
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    std::copy(texture.begin(), texture.end(), userData.begin() + 8);
    std::copy(sampler.begin(), sampler.end(), userData.begin() + 16);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(test.code.data()), std::as_bytes(test.code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(test.code.data()), test.code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    device.Dispatch(ShaderRecompiler::Recompile(request), 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(test.code.data()));
    device.WaitIdle();
    const auto offsets = test.code.data() == LevelZeroOffset.data() ? test.first : 0u;
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto coordinate = [&](std::uint32_t axis) { return std::bit_cast<float>(Input[tid * 4u + 1u + axis]); };
        const auto expected = Expected(coordinate(0), coordinate(1), coordinate(2), test.sampler, test.depth, test.magnified, offsets);
        const auto sampled = Output[tid * 4u];
        Require(std::fabs(sampled - expected) <= 2e-3, test.name + ": thread " + std::to_string(tid) + " at r " + std::to_string(coordinate(2)) + " sampled " + std::to_string(sampled) + ", expected " + std::to_string(expected));
    }
}

std::array<std::uint32_t, 8> PlaneDescriptor() {
    auto descriptor = TextureDescriptor(1, 1, PlaneTexels.data());
    descriptor[3] = 0xfacu | (Type2D << 28u);
    return descriptor;
}

float PlaneTexel(std::uint32_t x, std::uint32_t y) {
    return static_cast<float>(300u + x * 17u + y * 71u + x * y * 5u);
}

void RunVolumeAndPlane(AgcDriver::VulkanDevice& device, const Sampler& volumeSampler, const std::string& name) {
    constexpr std::uint32_t Depth = 8;
    constexpr std::array<std::uint32_t, 4> scaledAnisotropic{0x00008892u, 0x00fff000u, 0x05f00000u, 0u};
    const Sampler planeSampler{Linear, Linear, 0, 2};
    const Case test{VolumeAndPlane, volumeSampler, Depth, name};
    FillTexels(Depth, 1);
    FillInput(test);
    Output.fill(-1.0f);
    const auto geometry = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(PlaneDescriptor()));
    Require(geometry.guestBytes <= PlaneTexels.size(), name + ": the plane does not fit the texel storage");
    const auto& mip = geometry.mips.at(0);
    for (std::uint32_t y = 0; y < Side; ++y) {
        for (std::uint32_t x = 0; x < Side; ++x) {
            const auto value = std::bit_cast<std::array<std::uint8_t, 4>>(PlaneTexel(x, y));
            std::copy(value.begin(), value.end(), &PlaneTexels[mip.tiledOffset + static_cast<std::uint64_t>(y) * mip.pitchBytes + x * 4u]);
        }
    }
    std::vector<std::uint32_t> userData;
    const auto append = [&](const auto& words) { userData.insert(userData.end(), words.begin(), words.end()); };
    append(BufferDescriptor(Input.data(), static_cast<std::uint32_t>(sizeof(Input))));
    append(BufferDescriptor(Output.data(), static_cast<std::uint32_t>(sizeof(Output))));
    append(TextureDescriptor(Depth, 1));
    append(SamplerDescriptor(volumeSampler));
    append(PlaneDescriptor());
    append(scaledAnisotropic);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(VolumeAndPlane.data()), std::as_bytes(std::span(VolumeAndPlane))}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(VolumeAndPlane.data()), VolumeAndPlane, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    device.Dispatch(ShaderRecompiler::Recompile(request), 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(VolumeAndPlane.data()));
    device.WaitIdle();
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto coordinate = [&](std::uint32_t axis) { return std::bit_cast<float>(Input[tid * 4u + 1u + axis]); };
        const auto volume = Expected(coordinate(0), coordinate(1), coordinate(2), volumeSampler, Depth, true, 0u);
        double plane = 0.0;
        for (const auto& y : Taps(coordinate(1), Side, planeSampler.clamp, true, false, 0)) {
            for (const auto& x : Taps(coordinate(0), Side, planeSampler.clamp, true, false, 0)) plane += PlaneTexel(x.index.value(), y.index.value()) * x.weight * y.weight;
        }
        const auto where = name + ": thread " + std::to_string(tid);
        Require(std::fabs(Output[tid * 4u] - volume) <= 2e-3, where + " sampled " + std::to_string(Output[tid * 4u]) + " from the volume, expected " + std::to_string(volume));
        Require(std::fabs(Output[tid * 4u + 1u] - plane) <= 2e-3, where + " sampled " + std::to_string(Output[tid * 4u + 1u]) + " from the plane, expected " + std::to_string(plane));
    }
}

void FillVolumeTable(std::uint32_t depth) {
    FillTexels(depth, 2, SecondLevelTexel);
    MippedTexels = Texels;
    const auto mipped = TextureDescriptor(depth, 2, MippedTexels.data());
    FillTexels(depth, 1);
    const auto single = TextureDescriptor(depth, 1);
    std::copy(single.begin(), single.end(), VolumeTable.begin());
    std::copy(mipped.begin(), mipped.end(), VolumeTable.begin() + 8);
}

void DrawPixels(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const Sampler& sampler, float bias, bool magnified, const std::string& name) {
    constexpr std::uint32_t Depth = 8;
    const bool filtersSlices = code.data() == ImplicitPixel.data();
    const float scaleU = filtersSlices ? 1.0f / 16.0f : 1.0f / 32.0f;
    const float scaleV = filtersSlices ? 3.0f / 16.0f : 1.0f / 32.0f;
    const float scaleR = filtersSlices ? 1.0f / 32.0f : 1.0f / 64.0f;
    const bool table = code.data() == TablePixel.data();
    if (table) FillVolumeTable(Depth);
    else FillTexels(Depth, 1);
    Pixels.fill(-1.0f);
    const auto& target = device.Target();
    std::vector<std::uint32_t> vertexUserData(4, 0u);
    const auto address = reinterpret_cast<std::uintptr_t>(Triangle.data());
    const std::array<std::uint32_t, 4> vertexBuffer{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (16u << 16u), 3u, 0x01016facu};
    std::copy(vertexBuffer.begin(), vertexBuffer.end(), vertexUserData.begin());
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(VertexCode.data()), std::as_bytes(std::span(VertexCode))}}};
    ShaderRecompiler::RecompileRequest vertex{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexCode.data()), VertexCode, 0, {}},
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
    std::vector<std::uint32_t> pixelUserData(20, 0u);
    const auto texture = TextureDescriptor(Depth, 1);
    const auto samplerWords = SamplerDescriptor(sampler);
    if (table) {
        const auto tableBuffer = BufferDescriptor(VolumeTable.data(), static_cast<std::uint32_t>(sizeof(VolumeTable)));
        std::copy(tableBuffer.begin(), tableBuffer.end(), pixelUserData.begin());
    } else {
        std::copy(texture.begin(), texture.end(), pixelUserData.begin() + 4);
    }
    std::copy(samplerWords.begin(), samplerWords.end(), pixelUserData.begin() + 12);
    pixelUserData[16] = std::bit_cast<std::uint32_t>(scaleU);
    pixelUserData[17] = std::bit_cast<std::uint32_t>(scaleV);
    pixelUserData[18] = std::bit_cast<std::uint32_t>(bias);
    pixelUserData[19] = std::bit_cast<std::uint32_t>(scaleR);
    const std::array<ShaderRecompiler::MemoryRegion, 2> pixelMemory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}, {reinterpret_cast<std::uintptr_t>(VolumeTable.data()), std::as_bytes(std::span(VolumeTable))}}};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {64, 0, pixelUserData, std::nullopt, pixel, std::nullopt, pixelMemory},
        target,
        PixelPushLayout(vertexPush, target)
    };
    fragment.useCache = false;
    const auto pixelResult = ShaderRecompiler::Recompile(fragment);
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{{ShaderStage::Vertex, &vertexResult, 0}, {ShaderStage::Fragment, &pixelResult, PixelPushOffset(vertexPush, target)}}};
    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, 64u, 64u, std::nullopt, std::nullopt};
    state.color = {reinterpret_cast<std::uintptr_t>(Pixels.data()), {TargetWidth, TargetHeight}, VK_FORMAT_R32G32B32A32_SFLOAT, sizeof(Pixels), 0xe4u, AgcDriver::Graphics::ColorTileMode::Linear, 16u};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {TargetWidth, TargetHeight};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(TargetHeight), static_cast<float>(TargetWidth), -static_cast<float>(TargetHeight), 0, 1};
    state.scissor = {{0, 0}, {TargetWidth, TargetHeight}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    const AgcDriver::Pm4::DrawParameters draw{0, 3, 0, 1, 0, false};
    const char* lazy = std::getenv("APS5_BINDLESS_LAZY");
    if (pixelResult.bindlessHeap && lazy != nullptr && std::string_view(lazy) == "1") {
        device.BindlessPresentWait();
        device.Draw(state, draw, shaders);
        device.WaitIdle();
    }
    device.Draw(state, draw, shaders);
    device.WaitIdle();
    for (std::uint32_t y = 0; y < TargetHeight; ++y) {
        for (std::uint32_t x = 0; x < TargetWidth; ++x) {
            const auto px = static_cast<float>(x) + 0.5f;
            const auto py = static_cast<float>(y) + 0.5f;
            const auto expected = table && (x & 1u) != 0u ? SecondLevelTexel : Expected(px * scaleU, py * scaleV, (px + py) * scaleR, sampler, Depth, magnified, 0u);
            const auto sampled = Pixels[(y * TargetWidth + x) * 4u];
            Require(std::fabs(sampled - expected) <= 2e-3, name + ": pixel " + std::to_string(x) + "," + std::to_string(y) + " sampled " + std::to_string(sampled) + ", expected " + std::to_string(expected));
        }
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const char* sliceNames[4] = {"no slice filter", "point slices", "linear slices", "aniso slices"};
        std::uint32_t failures = 0;
        const auto check = [&](const auto& run) {
            try {
                run();
            } catch (const std::exception& error) {
                std::cerr << error.what() << '\n';
                ++failures;
            }
        };
        for (std::uint32_t slice = 0; slice < 4u; ++slice) {
            for (const auto filter : {Point, Linear}) {
                const auto suffix = std::string(filter == Point ? "point" : "bilinear") + " texels, " + sliceNames[slice];
                const bool native = slice == 0u || slice == 3u || (slice == 1u) == (filter == Point);
                if (native) {
                    check([&] { DrawPixels(*device, ImplicitPixel, {filter, filter, slice}, 0.0f, true, "pixel image_sample, " + suffix); });
                    continue;
                }
                for (const std::uint32_t clamp : {0u, 1u, 2u, 3u, 6u}) {
                    for (const std::uint32_t depth : {8u, 7u, 1u}) {
                        const auto where = suffix + ", clamp " + std::to_string(clamp) + ", depth " + std::to_string(depth);
                        check([&] { Run(*device, {LevelZero, {filter, filter, slice, clamp}, depth, "image_sample_lz, " + where}); });
                    }
                }
                check([&] { Run(*device, {LevelZeroOffset, {filter, filter, slice, 2}, 7, "image_sample_lz_o, " + suffix, 0x003e01u}); });
                check([&] { Run(*device, {LevelZeroOffset, {filter, filter, slice, 0}, 8, "image_sample_lz_o along z, " + suffix, 0x023f01u}); });
                check([&] { Run(*device, {LevelZero, {filter, filter, slice, 0, 0, 0, 0u, 0u}, 8, "image_sample_lz without mip filter on two levels, " + suffix, 0, true, 2}); });
                check([&] { Run(*device, {LevelZero, {filter, filter, slice, 0}, 8, "image_sample_lz on two levels, " + suffix, 0, true, 2}); });
                check([&] { Run(*device, {Derivatives, {filter, filter, slice, 0}, 8, "image_sample_d, " + suffix, std::bit_cast<std::uint32_t>(0.01f)}); });
                check([&] { Run(*device, {ImplicitCompute, {filter, filter, slice, 0}, 8, "compute image_sample, " + suffix}); });
                check([&] { Run(*device, {ClampedCompute, {filter, filter, slice, 2}, 7, "compute image_sample_cl, " + suffix}); });
                check([&] { DrawPixels(*device, ImplicitPixel, {filter, filter, slice}, 0.0f, true, "pixel image_sample, " + suffix); });
                check([&] { DrawPixels(*device, BiasPixel, {filter, filter, slice, 6}, 2.0f, true, "pixel image_sample_b, " + suffix); });
                if (!device->SamplerFilterMinmax()) continue;
                check([&] { Run(*device, {LevelZero, {filter, filter, slice, 2, 1}, 7, "image_sample_lz with min reduction, " + suffix}); });
                check([&] { Run(*device, {LevelZero, {filter, filter, slice, 0, 2}, 8, "image_sample_lz with max reduction, " + suffix}); });
            }
            if (slice != 1u && slice != 2u) continue;
            for (const auto mag : {Point, Linear}) {
                const Sampler mixed{mag, 1u - mag, slice};
                const auto suffix = std::string(mag == Point ? "point magnification, " : "linear magnification, ") + sliceNames[slice];
                for (const bool magnified : {true, false}) {
                    const auto side = magnified ? ", magnified" : ", minified";
                    check([&] { Run(*device, {ExplicitLod, mixed, 8, "image_sample_l, " + suffix + side, std::bit_cast<std::uint32_t>(magnified ? -1.0f : 1.0f), magnified}); });
                    check([&] { Run(*device, {Derivatives, mixed, 8, "image_sample_d, " + suffix + side, std::bit_cast<std::uint32_t>(magnified ? 0.01f : 1.0f), magnified}); });
                    if (!magnified) check([&] { DrawPixels(*device, TablePixel, mixed, 4.0f, false, "pixel image_sample_b through a table, " + suffix); });
                    auto biased = mixed;
                    if (magnified) biased.extra2 = MipPoint | (0x4000u - 14u * 256u);
                    check([&] { DrawPixels(*device, BiasPixel, biased, magnified ? 20.0f : 8.0f, magnified, "pixel image_sample_b with a bias past its range, " + suffix + side); });
                    auto raised = mixed;
                    raised.extra2 = MipPoint | 19u * 256u;
                    if (!magnified) check([&] { DrawPixels(*device, BiasPixel, raised, -20.0f, false, "pixel image_sample_b with a sampler bias past the host's limit, " + suffix); });
                    auto unbiased = mixed;
                    if (!magnified) unbiased.extra2 = MipPoint | 8u * 256u;
                    check([&] { DrawPixels(*device, BiasPixel, unbiased, std::numeric_limits<float>::quiet_NaN(), magnified, "pixel image_sample_b with a NaN bias, " + suffix + side); });
                    check([&] { DrawPixels(*device, BiasPixel, mixed, magnified ? -8.0f : 8.0f, magnified, "pixel image_sample_b, " + suffix + side); });
                }
            }
        }
        check([&] { Run(*device, {LevelZero, {AnisoLinear, AnisoLinear, 1, 0, 0, 1u << 9u}, 8, "image_sample_lz, anisotropic texels, point slices"}); });
        check([&] { Run(*device, {LevelZero, {Point, Point, 2, 0, 0, Truncate}, 7, "image_sample_lz with TRUNC_COORD, point texels, linear slices"}); });
        check([&] { Run(*device, {LevelZero, {Linear, Linear, 1, 0, 0, Truncate}, 7, "image_sample_lz with TRUNC_COORD, bilinear texels, point slices"}); });
        check([&] { RunVolumeAndPlane(*device, {Linear, Linear, 1}, "point slices beside an unnormalized anisotropic 2D sample"); });
        check([&] { RunVolumeAndPlane(*device, {Point, Point, 2}, "linear slices beside an unnormalized anisotropic 2D sample"); });
        if (failures != 0u) throw std::runtime_error(std::to_string(failures) + " volume slice filter cases failed");
        std::puts("volume slice filter tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
