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
#include <cstring>
#include <iostream>
#include <limits>
#include <optional>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 64;
constexpr std::uint32_t RowWords = 8;
constexpr std::uint32_t Format16UNorm = 7;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t Format32Float = 22;
constexpr std::uint32_t Format8888UNorm = 56;
constexpr std::uint32_t Type1D = 8;
constexpr std::uint32_t Type3D = 10;
constexpr std::uint32_t IdentitySwizzle = 0xfacu;

alignas(256) std::array<std::uint32_t, Threads * RowWords> Input{};
alignas(256) std::array<float, Threads * RowWords> Output{};
alignas(4096) std::array<std::uint8_t, 65536> Texels{};

alignas(256) constexpr std::array<std::uint32_t, 12> GatherRed{
    0x34020085, 0xe0381000, 0x80000201, 0xe0301010, 0x80000601, 0xbf8c3f70, 0xf13c0110, 0x00820703, 0xbf8c3f70, 0xe0781000, 0x80010701, 0xbf810000,
};
alignas(256) constexpr std::array<std::uint32_t, 12> GatherAlpha{
    0x34020085, 0xe0381000, 0x80000201, 0xe0301010, 0x80000601, 0xbf8c3f70, 0xf13c0810, 0x00820703, 0xbf8c3f70, 0xe0781000, 0x80010701, 0xbf810000,
};
alignas(256) constexpr std::array<std::uint32_t, 12> OffsetGatherRed{
    0x34020085, 0xe0381000, 0x80000201, 0xe0301010, 0x80000601, 0xbf8c3f70, 0xf17c0110, 0x00820702, 0xbf8c3f70, 0xe0781000, 0x80010701, 0xbf810000,
};
alignas(256) constexpr std::array<std::uint32_t, 16> GatherRedBesideSample{
    0x34020085, 0xe0381000, 0x80000201, 0xe0301010, 0x80000601, 0xbf8c3f70, 0xf13c0110, 0x00820703, 0xf0bc0110, 0x00820b03, 0xbf8c3f70, 0xe0781000, 0x80010701, 0xe0701010, 0x80010b01, 0xbf810000,
};
alignas(256) constexpr std::array<std::uint32_t, 14> VertexGatherRed{
    0x34020a85, 0xe0381000, 0x80000201, 0xe0301010, 0x80000601, 0xbf8c3f70, 0xf13c0110, 0x00820703, 0xbf8c3f70, 0xe0781000, 0x80010701, 0xf80008cf, 0x0a090807, 0xbf810000,
};
alignas(256) constexpr std::array<std::uint32_t, 14> OffsetVertexGatherRed{
    0x34020a85, 0xe0381000, 0x80000201, 0xe0301010, 0x80000601, 0xbf8c3f70, 0xf17c0110, 0x00820702, 0xbf8c3f70, 0xe0781000, 0x80010701, 0xf80008cf, 0x0a090807, 0xbf810000,
};
alignas(256) constexpr std::array<std::uint32_t, 5> PixelCode{0x7e0002f2u, 0x7e020280u, 0xf800180fu, 0x00010100u, 0xbf810000u};
constexpr std::uint32_t TargetExtent = 64u;
alignas(256) std::array<std::byte, TargetExtent * TargetExtent * 4u> Pixels{};

struct Volume {
    std::uint32_t format;
    int width;
    int height;
    int depth;
    std::uint32_t swizzle = IdentitySwizzle;
    std::uint32_t type = Type3D;
};

struct SamplerState {
    std::array<std::uint32_t, 3> clamp;
    std::uint32_t border = 0;
    std::uint32_t function = 0;
    std::uint32_t extra0 = 0;
    std::uint32_t filters = 0;
};

struct Variant {
    std::span<const std::uint32_t> code;
    Volume volume;
    SamplerState sampler;
    std::string name;
    bool null = false;
};

bool Uses(const Variant& variant, std::span<const std::uint32_t> code) {
    return variant.code.data() == code.data();
}

bool Vertex(const Variant& variant) {
    return Uses(variant, VertexGatherRed) || Uses(variant, OffsetVertexGatherRed);
}

bool Offsets(const Variant& variant) {
    return Uses(variant, OffsetGatherRed) || Uses(variant, OffsetVertexGatherRed);
}

std::array<std::uint32_t, 8> TextureDescriptor(const Volume& volume) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Texels.data()));
    const auto width = static_cast<std::uint32_t>(volume.width - 1);
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (volume.format << 20u) | ((width & 3u) << 30u),
        (width >> 2u) | (static_cast<std::uint32_t>(volume.height - 1) << 14u),
        volume.swizzle | (volume.type << 28u),
        static_cast<std::uint32_t>(volume.depth - 1),
        0u,
        0u,
        0u,
    };
}

std::array<std::uint32_t, 4> SamplerDescriptor(const SamplerState& sampler) {
    return {sampler.clamp[0] | (sampler.clamp[1] << 3u) | (sampler.clamp[2] << 6u) | (sampler.function << 12u) | sampler.extra0, 0xfffu << 12u, sampler.filters, sampler.border << 30u};
}

std::uint32_t Code(int x, int y, int z) {
    return static_cast<std::uint32_t>(x * 7 + y * 3 + z * 11 + x * y + y * z * 5) % 5u;
}

float Stored(std::uint32_t format, std::uint32_t code) {
    const float value = static_cast<float>(code) * 0.25f;
    return format == Format16UNorm ? std::nearbyint(value * 65535.0f) / 65535.0f : value;
}

void FillTexels(const Volume& volume) {
    const auto geometry = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(volume)));
    Require(geometry.guestBytes <= Texels.size(), "image gather compare volume: the volume does not fit the texel storage");
    Texels.fill(0);
    const auto& mip = geometry.mips.at(0);
    for (int z = 0; z < volume.depth; ++z) {
        for (int y = 0; y < volume.height; ++y) {
            for (int x = 0; x < volume.width; ++x) {
                const auto code = Code(x, y, z);
                std::uint32_t texel = code * 0x3f3f3f3fu;
                if (volume.format == Format32Float) texel = std::bit_cast<std::uint32_t>(Stored(volume.format, code));
                if (volume.format == Format16UNorm) texel = static_cast<std::uint32_t>(std::lround(static_cast<double>(code) * 0.25 * 65535.0));
                const std::uint32_t bytes = volume.format == Format16UNorm ? 2u : 4u;
                std::memcpy(&Texels[geometry.GuestLayerOffset(static_cast<std::uint32_t>(z)) + mip.tiledOffset + static_cast<std::uint64_t>(y) * mip.pitchBytes + static_cast<std::uint32_t>(x) * bytes], &texel, bytes);
            }
        }
    }
}

void FillInput(const Variant& variant, std::uint32_t seed) {
    constexpr std::array<float, 8> extremes{3.0e6f, -3.0e6f, 1.0e9f, -65.3125f, -std::numeric_limits<float>::infinity(), std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN(), -0.0f};
    std::mt19937 random(seed);
    const auto unit = [&] { return static_cast<float>(random() >> 8u) * 0x1.0p-24f; };
    const std::array<int, 3> extents{variant.volume.width, variant.volume.height, variant.volume.depth};
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        auto* row = Input.data() + tid * RowWords;
        row[0] = tid % 2u == 0u ? random() : (random() & 0x030303u) ^ 0xffc0c0c0u;
        const float reference = tid % 16u == 5u ? std::numeric_limits<float>::quiet_NaN() : tid % 2u == 0u ? Stored(variant.volume.format, random() % 5u) : unit() * 1.5f - 0.25f;
        row[1] = std::bit_cast<std::uint32_t>(tid % 4u == 0u ? std::nextafter(reference, 0.0f) : reference);
        for (std::uint32_t axis = 0; axis < 3u; ++axis) {
            const auto extent = static_cast<float>(extents[axis]);
            float coordinate = unit() * 2.6f - 0.8f;
            if (tid % 4u == 1u) coordinate = (static_cast<float>(static_cast<int>(random() % 1024u) - 256) + 0.5f) / (256.0f * extent);
            if (tid % 8u == 6u && axis == tid / 8u % 3u) coordinate = extremes[tid / 8u];
            if (Uses(variant, GatherRedBesideSample)) coordinate = (static_cast<float>(static_cast<int>(random() % static_cast<std::uint32_t>(3 * extents[axis])) - extents[axis]) + 0.5f) / extent;
            row[2u + axis] = std::bit_cast<std::uint32_t>(coordinate);
        }
    }
}

int Fold(int index) {
    return index < 0 ? -1 - index : index;
}

std::optional<int> Single(int index, int extent, std::uint32_t clamp) {
    if (clamp == 0u) return ((index % extent) + extent) % extent;
    if (clamp == 1u) {
        const int phase = ((index % (2 * extent)) + 2 * extent) % (2 * extent);
        return phase < extent ? phase : 2 * extent - 1 - phase;
    }
    const int source = (clamp & 1u) != 0u ? Fold(index) : index;
    if (clamp < 6u) return std::clamp(source, 0, extent - 1);
    if (source < 0 || source >= extent) return std::nullopt;
    return source;
}

std::array<std::optional<int>, 2> Footprint(int first, int extent, std::uint32_t clamp) {
    if ((clamp & 6u) != 4u) return {Single(first, extent, clamp), Single(first + 1, extent, clamp)};
    const std::array<int, 2> sources{clamp == 5u ? Fold(first) : first, clamp == 5u ? Fold(first + 1) : first + 1};
    const int low = std::min(sources[0], sources[1]);
    const int pinned = std::clamp(low, -1, extent - 1);
    std::array<std::optional<int>, 2> result;
    for (std::size_t index = 0; index < 2u; ++index) {
        const int effective = pinned == low ? sources[index] : pinned + static_cast<int>(index);
        if (effective >= 0 && effective < extent) result[index] = effective;
    }
    return result;
}

float Reduced(float coordinate, std::uint32_t clamp) {
    if (std::isnan(coordinate)) return 0.0f;
    if (std::isinf(coordinate)) coordinate = coordinate < 0.0f ? -64.0f : 64.0f;
    if (clamp == 0u) return coordinate - std::floor(coordinate);
    if (clamp == 1u) return coordinate - 2.0f * std::floor(coordinate * 0.5f);
    return std::clamp(coordinate, -64.0f, 64.0f);
}

int Snapped(float coordinate, int extent, int offset, std::uint32_t clamp) {
    const auto steps = static_cast<long long>(std::floor(static_cast<double>(Reduced(coordinate, clamp)) * extent * 256.0 + 0.5)) - offset;
    return static_cast<int>(steps >= 0 ? steps / 256 : -((-steps + 255) / 256));
}

bool Passes(std::uint32_t function, float reference, float texel) {
    switch (function) {
        case 0u: return false;
        case 1u: return reference < texel;
        case 2u: return reference == texel;
        case 3u: return reference <= texel;
        case 4u: return reference > texel;
        case 5u: return reference != texel;
        case 6u: return reference >= texel;
        default: return true;
    }
}

float Compared(const Variant& variant, float reference, const std::array<std::optional<int>, 3>& texel) {
    const auto& volume = variant.volume;
    const auto select = (volume.swizzle >> (Uses(variant, GatherAlpha) ? 9u : 0u)) & 7u;
    if (!variant.null && select == 1u) return volume.format == Format8888UNorm ? std::bit_cast<float>(1u) : 1.0f;
    if (variant.null || select == 0u || volume.format == Format8888UNorm) return 0.0f;
    if (volume.format == Format16UNorm) reference = std::isnan(reference) ? 0.0f : std::nearbyint(std::clamp(reference, 0.0f, 1.0f) * 65535.0f) / 65535.0f;
    const bool inside = texel[0] && texel[1] && texel[2];
    const float value = inside ? Stored(volume.format, Code(*texel[0], *texel[1], *texel[2])) : variant.sampler.border == 2u ? 1.0f : 0.0f;
    return Passes(variant.sampler.function, reference, value) ? 1.0f : 0.0f;
}

std::uint32_t PointMode(std::uint32_t clamp) {
    return (clamp & 6u) == 4u ? (clamp & 1u) | 2u : clamp;
}

std::vector<float> Expected(std::uint32_t tid, const Variant& variant) {
    const auto* row = Input.data() + tid * RowWords;
    const float reference = std::bit_cast<float>(row[1]);
    const std::array<int, 3> extents{variant.volume.width, variant.volume.height, variant.volume.depth};
    const auto& clamp = variant.sampler.clamp;
    std::array<int, 3> first{};
    std::array<std::optional<int>, 3> nearest;
    for (std::uint32_t axis = 0; axis < 3u; ++axis) {
        const float coordinate = std::bit_cast<float>(row[2u + axis]);
        const auto field = (row[0] >> (axis * 8u)) & 0x3fu;
        const int offset = Offsets(variant) ? static_cast<int>(field ^ 0x20u) - 0x20 : 0;
        first[axis] = Snapped(coordinate, extents[axis], axis < 2u ? 128 : 0, clamp[axis]) + offset;
        nearest[axis] = Single(Snapped(coordinate, extents[axis], 0, clamp[axis]) + offset, extents[axis], PointMode(clamp[axis]));
    }
    const auto columns = Footprint(first[0], extents[0], clamp[0]);
    const auto rows = Footprint(first[1], extents[1], clamp[1]);
    const auto slice = Single(first[2], extents[2], PointMode(clamp[2]));
    std::vector<float> result;
    for (const auto& [x, y] : std::array<std::array<std::size_t, 2>, 4>{{{0u, 1u}, {1u, 1u}, {1u, 0u}, {0u, 0u}}}) result.push_back(Compared(variant, reference, {columns[x], rows[y], slice}));
    if (Uses(variant, GatherRedBesideSample)) result.push_back(Compared(variant, reference, nearest));
    return result;
}

std::vector<std::uint32_t> UserData(const Variant& variant) {
    std::vector<std::uint32_t> userData(20, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(sizeof(Input)));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
    const auto texture = variant.null ? std::array<std::uint32_t, 8>{} : TextureDescriptor(variant.volume);
    const auto sampler = SamplerDescriptor(variant.sampler);
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    std::copy(texture.begin(), texture.end(), userData.begin() + 8);
    std::copy(sampler.begin(), sampler.end(), userData.begin() + 16);
    return userData;
}

ShaderRecompiler::RecompileResult Compile(AgcDriver::VulkanDevice& device, const Variant& variant) {
    const auto userData = UserData(variant);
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

void Draw(AgcDriver::VulkanDevice& device, const Variant& variant) {
    const auto userData = UserData(variant);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(variant.code.data()), std::as_bytes(variant.code)}}};
    auto target = device.Target();
    ShaderRecompiler::RecompileRequest vertexRequest{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(variant.code.data()), variant.code, 0, {}},
        {32, 0, userData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, memory},
        target,
        {0, 0, 0, 128}
    };
    vertexRequest.useCache = false;
    const auto vertex = ShaderRecompiler::Recompile(vertexRequest);
    if (target.registrationModules) Require(!vertex.registrationModule, variant.name + ": the vertex shader was emitted in registration form");
    const auto vertexPush = static_cast<std::uint32_t>(vertex.pushConstants.size());
    ShaderRecompiler::ShaderPixelStageInfo pixelInfo{};
    pixelInfo.wave32 = true;
    pixelInfo.targetOutputMode[0] = 9u;
    pixelInfo.targetExportMapping.fill(0xe4u);
    ShaderRecompiler::RecompileRequest pixelRequest{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(PixelCode.data()), PixelCode, 0, {}},
        {32, 0, {}, std::nullopt, pixelInfo, std::nullopt, {}},
        target,
        PixelPushLayout(vertexPush, target)
    };
    const auto pixel = ShaderRecompiler::Recompile(pixelRequest);
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{{ShaderStage::Vertex, &vertex, 0u}, {ShaderStage::Fragment, &pixel, PixelPushOffset(vertexPush, target)}}};
    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, 32u, 32u, std::nullopt, std::nullopt};
    state.color = {reinterpret_cast<std::uintptr_t>(Pixels.data()), {TargetExtent, TargetExtent}, VK_FORMAT_R8G8B8A8_UNORM, Pixels.size(), 0xe4u};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {TargetExtent, TargetExtent};
    state.topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
    state.viewport = {0.0f, static_cast<float>(TargetExtent), static_cast<float>(TargetExtent), -static_cast<float>(TargetExtent), 0.0f, 1.0f};
    state.scissor = {{0, 0}, {TargetExtent, TargetExtent}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15u;
    state.blends = {state.blend};
    const AgcDriver::Pm4::DrawParameters draw{0u, Threads, 0u, 1u, 0u, false};
    device.Draw(state, draw, shaders);
    device.WaitIdle();
}

void Run(AgcDriver::VulkanDevice& device, const Variant& variant, std::uint32_t seed) {
    FillTexels(variant.volume);
    FillInput(variant, seed);
    Output.fill(-1.0f);
    if (Vertex(variant)) {
        Draw(device, variant);
    } else {
        const auto result = Compile(device, variant);
        device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(variant.code.data()));
        device.WaitIdle();
    }
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto expected = Expected(tid, variant);
        for (std::size_t index = 0; index < expected.size(); ++index) {
            const float value = Output[tid * RowWords + index];
            Require(value == expected[index], variant.name + ": thread " + std::to_string(tid) + " value " + std::to_string(index) + " is " + std::to_string(value) + ", expected " + std::to_string(expected[index]));
        }
    }
}

void RequireRefused(AgcDriver::VulkanDevice& device, const Variant& variant, std::string_view reason) {
    FillInput(variant, 1u);
    try {
        static_cast<void>(Compile(device, variant));
    } catch (const std::exception& error) {
        Require(std::string_view(error.what()).find(reason) != std::string_view::npos, variant.name + " was refused for another reason: " + error.what());
        return;
    }
    throw std::runtime_error(variant.name + " was accepted");
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const std::array<Volume, 5> volumes{{{Format32Float, 8, 4, 4}, {Format16UNorm, 7, 5, 3}, {Format32Float, 1, 1, 1}, {Format16UNorm, 2, 2, 2}, {Format32Float, 3, 1, 5}}};
        const std::array<std::span<const std::uint32_t>, 4> codes{GatherRed, OffsetGatherRed, VertexGatherRed, OffsetVertexGatherRed};
        constexpr std::array<const char*, 4> codeNames{"image_gather4_c_lz", "image_gather4_c_lz_o", "vertex shader image_gather4_c_lz", "vertex shader image_gather4_c_lz_o"};
        std::uint32_t seed = 0;
        const auto run = [&](std::size_t code, const Volume& volume, const std::array<std::uint32_t, 3>& clamp, std::uint32_t border, std::uint32_t function) {
            ++seed;
            Run(*device, {codes[code], volume, {clamp, border, function}, std::string(codeNames[code]) + " of a " + std::to_string(volume.width) + "x" + std::to_string(volume.height) + "x" + std::to_string(volume.depth) + " volume of format " + std::to_string(volume.format) + ", clamp modes " + std::to_string(clamp[0]) + " " + std::to_string(clamp[1]) + " " + std::to_string(clamp[2]) + ", border " + std::to_string(border) + ", function " + std::to_string(function)}, seed);
        };
        for (std::uint32_t clamp = 0; clamp < 8u; ++clamp) {
            for (std::size_t index = 0; index < volumes.size(); ++index) {
                for (std::size_t code = 0; code < 2u; ++code) run(code, volumes[index], {clamp, clamp, clamp}, clamp >= 4u ? static_cast<std::uint32_t>(index + code) % 3u : 0u, 1u + seed % 6u);
            }
        }
        for (std::uint32_t function = 0; function < 8u; ++function) {
            for (std::size_t code = 0; code < codes.size(); ++code) run(code, volumes[(function + code) % 2u], {(function + 4u) % 8u, (function * 3u + 5u) % 8u, (function * 5u + 6u) % 8u}, 2u, function);
        }
        for (std::uint32_t clamp = 0; clamp < 8u; ++clamp) {
            const auto border = clamp >= 4u ? 2u : 0u;
            const auto name = "a gather and a point sample of one image and sampler, clamp mode " + std::to_string(clamp);
            Run(*device, {GatherRedBesideSample, volumes[clamp % 2u], {{clamp, clamp, clamp}, border, 1u + clamp % 6u}, name}, 700u + clamp);
        }
        const Volume cube = volumes[0];
        const std::uint32_t unequalFilters = (1u << 20u) | (2u << 24u);
        const std::uint32_t anisotropicFilters = (3u << 20u) | (3u << 22u) | (2u << 26u);
        Run(*device, {GatherRed, cube, {{0u, 4u, 5u}, 2u, 3u, 0u, unequalFilters}, "a gather ignores unequal filters"}, 800u);
        Run(*device, {GatherRed, cube, {{5u, 1u, 4u}, 2u, 4u, 4u << 9u, anisotropicFilters}, "a gather ignores anisotropic filters"}, 801u);
        Run(*device, {GatherAlpha, cube, {{0u, 1u, 6u}, 2u, 3u}, "a gather of alpha compares red"}, 802u);
        Run(*device, {GatherAlpha, {Format32Float, 8, 4, 4, 0x924u}, {{0u, 1u, 6u}, 1u, 6u}, "red in every channel"}, 803u);
        Run(*device, {GatherAlpha, {Format32Float, 8, 4, 4, 0x3acu}, {{0u, 1u, 2u}, 0u, 0u}, "a constant one in the gathered channel"}, 804u);
        Run(*device, {GatherAlpha, {Format32Float, 8, 4, 4, 0x1acu}, {{0u, 1u, 2u}, 0u, 7u}, "a constant zero in the gathered channel"}, 805u);
        Run(*device, {GatherRed, {Format8888UNorm, 8, 4, 4}, {{0u, 2u, 6u}, 2u, 7u}, "a color format compares to 0"}, 806u);
        Run(*device, {VertexGatherRed, {Format8888UNorm, 8, 4, 4}, {{0u, 2u, 6u}, 2u, 7u}, "a color format compares to 0 in a vertex shader"}, 807u);
        Run(*device, {GatherAlpha, {Format8888UNorm, 8, 4, 4, 0x3acu}, {{0u, 2u, 6u}, 2u, 7u}, "a constant one in the gathered channel of a color format is an integer"}, 810u);
        Run(*device, {VertexGatherRed, {Format8888UNorm, 8, 4, 4, 0x921u}, {{0u, 2u, 6u}, 2u, 0u}, "a constant one in the gathered channel of a color format is an integer in a vertex shader"}, 811u);
        Run(*device, {GatherRed, cube, {{0u, 0u, 0u}, 0u, 7u}, "a null image compares to 0", true}, 808u);
        Run(*device, {VertexGatherRed, cube, {{0u, 0u, 0u}, 0u, 7u}, "a null image compares to 0 in a vertex shader", true}, 809u);
        RequireRefused(*device, {GatherRed, cube, {{6u, 0u, 0u}, 3u, 3u}, "a border color table"}, "border color table");
        RequireRefused(*device, {GatherRed, cube, {{0u, 0u, 0u}, 0u, 3u, 1u << 15u}, "unnormalized coordinates"}, "unnormalized");
        RequireRefused(*device, {GatherRed, cube, {{0u, 0u, 0u}, 0u, 3u, 1u << 29u}, "a minimum reduction"}, "reduction");
        RequireRefused(*device, {GatherRedBesideSample, cube, {{0u, 0u, 0u}, 0u, 3u, 0u, unequalFilters}, "a sample through unequal filters beside a gather"}, "equal point or bilinear");
        RequireRefused(*device, {GatherRed, {Format32UInt, 8, 4, 4}, {{0u, 0u, 0u}, 0u, 3u}, "an integer format"}, "unsupported format");
        RequireRefused(*device, {GatherRed, {Format32Float, 8, 1, 1, IdentitySwizzle, Type1D}, {{0u, 0u, 0u}, 0u, 3u}, "a 1D image"}, "incompatible with the static runtime image interface");
        std::puts("image 3D depth comparison gather tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
