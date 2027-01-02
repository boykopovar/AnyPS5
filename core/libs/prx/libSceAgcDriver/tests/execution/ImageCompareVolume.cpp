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
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 64;
constexpr std::uint32_t InputWords = 8;
constexpr std::uint32_t Format16UNorm = 7;
constexpr std::uint32_t Format32Float = 22;
constexpr std::uint32_t Format8888UNorm = 56;
constexpr std::uint32_t Type3D = 10;

alignas(256) std::array<std::uint32_t, Threads * InputWords> Input{};
alignas(256) std::array<float, Threads> Output{};
alignas(4096) std::array<std::uint8_t, 65536> Texels{};

alignas(256) constexpr std::array<std::uint32_t, 13> CompareLevelZero{
    0x34020085, 0xe0381000, 0x80000201, 0xe0301010, 0x80000601, 0x34020082, 0xbf8c3f70, 0xf0bc0110, 0x00820703, 0xbf8c3f70, 0xe0701000, 0x80010701, 0xbf810000,
};
alignas(256) constexpr std::array<std::uint32_t, 13> CompareLevelZeroOffset{
    0x34020085, 0xe0381000, 0x80000201, 0xe0301010, 0x80000601, 0x34020082, 0xbf8c3f70, 0xf0fc0110, 0x00820702, 0xbf8c3f70, 0xe0701000, 0x80010701, 0xbf810000,
};
alignas(256) constexpr std::array<std::uint32_t, 13> CompareImplicitLevel{
    0x34020085, 0xe0381000, 0x80000201, 0xe0301010, 0x80000601, 0x34020082, 0xbf8c3f70, 0xf0a00110, 0x00820703, 0xbf8c3f70, 0xe0701000, 0x80010701, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 16> PixelCompareLevelZero{
    0x7e000f00, 0x34020085, 0xe0381000, 0x80000201, 0xe0301010, 0x80000601, 0x34020082, 0xbf8c3f70, 0xf0bc0110, 0x00820703, 0xbf8c3f70, 0xe0701000, 0x80010701, 0xf800180f, 0x07070707, 0xbf810000,
};
alignas(256) constexpr std::array<std::uint32_t, 6> VertexCode{
    0xe0382000, 0x80000005, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xbf810000,
};
constexpr std::uint32_t TargetHeight = 2;
constexpr std::array<std::array<float, 4>, 3> Triangle{{{-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}}};
alignas(256) std::array<std::byte, Threads * TargetHeight * 4> Pixels{};

struct Volume {
    std::uint32_t format;
    int width;
    int height;
    int depth;
    std::uint32_t lastLevel = 0;
    std::uint32_t swizzle = 0xfacu;
};

struct Filter {
    std::uint32_t xy;
    std::uint32_t z;
};

struct Variant {
    std::span<const std::uint32_t> code;
    Volume volume;
    std::array<std::uint32_t, 3> clamp;
    std::uint32_t border;
    std::uint32_t function;
    Filter filter;
    std::string name;
    bool null = false;
    std::uint32_t minification = 0;
};

bool Offsets(const Variant& variant) {
    return variant.code.data() == CompareLevelZeroOffset.data();
}

std::array<std::uint32_t, 8> TextureDescriptor(const Volume& volume) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Texels.data()));
    const auto width = static_cast<std::uint32_t>(volume.width - 1);
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (volume.format << 20u) | ((width & 3u) << 30u),
        (width >> 2u) | (static_cast<std::uint32_t>(volume.height - 1) << 14u),
        volume.swizzle | (volume.lastLevel << 16u) | (Type3D << 28u),
        static_cast<std::uint32_t>(volume.depth - 1),
        volume.lastLevel << 4u,
        0u,
        0u,
    };
}

std::array<std::uint32_t, 4> SamplerDescriptor(const Variant& variant) {
    const auto& [xy, z] = variant.filter;
    return {variant.clamp[0] | (variant.clamp[1] << 3u) | (variant.clamp[2] << 6u) | (variant.function << 12u), 0xfffu << 12u, (xy << 20u) | ((xy ^ variant.minification) << 22u) | (z << 24u), variant.border << 30u};
}

std::uint32_t Code(int x, int y, int z) {
    return static_cast<std::uint32_t>(x * 7 + y * 3 + z * 11 + x * y + y * z * 5) % 5u;
}

float Stored(std::uint32_t format, std::uint32_t code) {
    const float value = static_cast<float>(code) * 0.25f;
    return format == Format32Float ? value : std::nearbyint(value * 65535.0f) / 65535.0f;
}

void FillTexels(const Volume& volume) {
    const auto geometry = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(volume)));
    Require(geometry.guestBytes <= Texels.size(), "image compare volume: the volume does not fit the texel storage");
    Texels.fill(0);
    const auto& mip = geometry.mips.at(0);
    for (int z = 0; z < volume.depth; ++z) {
        for (int y = 0; y < volume.height; ++y) {
            for (int x = 0; x < volume.width; ++x) {
                const auto code = Code(x, y, z);
                const std::uint32_t bytes = volume.format == Format16UNorm ? 2u : 4u;
                std::array<std::uint8_t, 4> texel{};
                if (volume.format == Format32Float) {
                    const float value = Stored(volume.format, code);
                    std::memcpy(texel.data(), &value, sizeof(value));
                } else if (volume.format == Format16UNorm) {
                    const auto value = static_cast<std::uint16_t>(std::lround(static_cast<double>(code) * 0.25 * 65535.0));
                    std::memcpy(texel.data(), &value, sizeof(value));
                } else {
                    texel.fill(static_cast<std::uint8_t>(code * 63u));
                }
                std::copy_n(texel.begin(), bytes, &Texels[geometry.GuestLayerOffset(static_cast<std::uint32_t>(z)) + mip.tiledOffset + static_cast<std::uint64_t>(y) * mip.pitchBytes + static_cast<std::uint32_t>(x) * bytes]);
            }
        }
    }
}

void FillInput(const Variant& variant, std::uint32_t seed) {
    constexpr std::array<float, 8> extremes{3.0e6f, -3.0e6f, 1000.4375f, -65.3125f, -std::numeric_limits<float>::infinity(), std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN(), -0.0f};
    std::mt19937 random(seed);
    const auto unit = [&] { return static_cast<float>(random() >> 8u) * 0x1.0p-24f; };
    const std::array<int, 3> extents{variant.volume.width, variant.volume.height, variant.volume.depth};
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        auto* row = Input.data() + tid * InputWords;
        row[0] = random() & 0x3f3f3fu;
        const float reference = tid % 16u == 5u ? std::numeric_limits<float>::quiet_NaN() : tid % 2u == 0u ? Stored(variant.volume.format, random() % 5u) : unit() * 1.5f - 0.25f;
        row[1] = std::bit_cast<std::uint32_t>(tid % 4u == 0u ? std::nextafter(reference, 0.0f) : reference);
        for (std::uint32_t axis = 0; axis < 3u; ++axis) {
            float coordinate = unit() * 2.6f - 0.8f;
            if (tid % 4u == 1u) coordinate = (static_cast<float>(static_cast<int>(random() % 1024u) - 256) + 0.5f) / (256.0f * static_cast<float>(extents[axis]));
            if (tid % 8u == 6u && axis == tid / 8u % 3u) coordinate = extremes[tid / 8u];
            row[2u + axis] = std::bit_cast<std::uint32_t>(coordinate);
        }
    }
}

int Fold(int index) {
    return index < 0 ? -1 - index : index;
}

std::optional<int> Address(int index, int extent, std::uint32_t clamp, bool linear) {
    if (clamp == 0u) return ((index % extent) + extent) % extent;
    if (clamp == 1u) {
        const int phase = ((index % (2 * extent)) + 2 * extent) % (2 * extent);
        return phase < extent ? phase : 2 * extent - 1 - phase;
    }
    const int source = (clamp & 1u) != 0u ? Fold(index) : index;
    if (clamp < 4u || (clamp < 6u && !linear)) return std::clamp(source, 0, extent - 1);
    if (source < 0 || source >= extent) return std::nullopt;
    return source;
}

struct Tap {
    std::optional<int> texel;
    double weight;
};

std::array<Tap, 2> Taps(float value, int extent, std::uint32_t clamp, bool linear, int offset) {
    double coordinate = std::isnan(value) ? 0.0 : std::isinf(value) ? std::copysign(64.0, value) : value;
    if (std::abs(coordinate) > 64.0) coordinate = std::fmod(coordinate, 2.0) + std::copysign(64.0, coordinate);
    const double scaled = coordinate * extent * 256.0;
    double snapped = std::floor(scaled + 0.5);
    if (scaled + 0.5 == snapped && std::fmod(snapped, 2.0) != 0.0) snapped -= 1.0;
    int steps = static_cast<int>(snapped) + offset * 256;
    if (!linear) return {{{Address(steps >> 8, extent, clamp, false), 1.0}, {0, 0.0}}};
    if ((clamp & 6u) == 4u) steps = std::clamp(clamp == 5u ? std::abs(steps) : steps, 0, extent * 256);
    steps -= 128;
    const double fraction = static_cast<double>(steps & 255) / 256.0;
    return {{{Address(steps >> 8, extent, clamp, true), 1.0 - fraction}, {Address((steps >> 8) + 1, extent, clamp, true), fraction}}};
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

double Expected(std::uint32_t tid, const Variant& variant) {
    const auto& volume = variant.volume;
    if (!variant.null && (volume.swizzle & 7u) == 1u) return volume.format == Format8888UNorm ? std::bit_cast<float>(1u) : 1.0;
    if (variant.null || (volume.swizzle & 7u) == 0u || volume.format == Format8888UNorm) return 0.0;
    const auto* row = Input.data() + tid * InputWords;
    float reference = std::bit_cast<float>(row[1]);
    if (volume.format == Format16UNorm) {
        reference = std::isnan(reference) ? 0.0f : std::nearbyint(std::clamp(reference, 0.0f, 1.0f) * 65535.0f) / 65535.0f;
    }
    const bool linearXy = variant.filter.xy == 1u;
    const std::array<bool, 3> linear{linearXy, linearXy, variant.filter.z == 2u || (variant.filter.z == 0u && linearXy)};
    const std::array<int, 3> extents{volume.width, volume.height, volume.depth};
    std::array<std::array<Tap, 2>, 3> taps;
    for (std::uint32_t axis = 0; axis < 3u; ++axis) {
        const auto field = (row[0] >> (axis * 8u)) & 0x3fu;
        const int offset = Offsets(variant) ? static_cast<int>(field ^ 0x20u) - 0x20 : 0;
        taps[axis] = Taps(std::bit_cast<float>(row[2u + axis]), extents[axis], variant.clamp[axis], linear[axis], offset);
    }
    double result = 0.0;
    for (const auto& x : taps[0]) {
        for (const auto& y : taps[1]) {
            for (const auto& z : taps[2]) {
                const float texel = x.texel && y.texel && z.texel ? Stored(volume.format, Code(*x.texel, *y.texel, *z.texel)) : variant.border == 2u ? 1.0f : 0.0f;
                if (Passes(variant.function, reference, texel)) result += x.weight * y.weight * z.weight;
            }
        }
    }
    return result;
}

std::vector<std::uint32_t> UserData(const Variant& variant) {
    std::vector<std::uint32_t> userData(20, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(sizeof(Input)));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
    const auto texture = variant.null ? std::array<std::uint32_t, 8>{} : TextureDescriptor(variant.volume);
    const auto sampler = SamplerDescriptor(variant);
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

void RequireNoNativeComparison(std::span<const std::uint32_t> words, const std::string& name) {
    constexpr std::uint32_t OpTypeImage = 25, OpTypeSampledImage = 27, OpSampledImage = 86, OpImageSampleDrefImplicitLod = 89, OpImageSampleDrefExplicitLod = 90, Dim3D = 2;
    std::set<std::uint32_t> volumes;
    for (std::size_t offset = 5; offset < words.size();) {
        const auto count = words[offset] >> 16u;
        const auto opcode = words[offset] & 0xffffu;
        Require(count != 0u && offset + count <= words.size(), name + ": the SPIR-V module is malformed");
        if (opcode == OpTypeImage && words[offset + 3u] == Dim3D) volumes.insert(words[offset + 1u]);
        if (opcode == OpTypeSampledImage && volumes.contains(words[offset + 2u])) volumes.insert(words[offset + 1u]);
        if (opcode == OpSampledImage && volumes.contains(words[offset + 1u])) volumes.insert(words[offset + 2u]);
        Require((opcode != OpImageSampleDrefImplicitLod && opcode != OpImageSampleDrefExplicitLod) || !volumes.contains(words[offset + 3u]), name + ": the module holds a native comparison of a 3D image, which Vulkan forbids (VUID-StandaloneSpirv-OpImage-04777)");
        offset += count;
    }
}

void Draw(AgcDriver::VulkanDevice& device, const Variant& variant) {
    const auto target = device.Target();
    const auto address = reinterpret_cast<std::uintptr_t>(Triangle.data());
    const std::vector<std::uint32_t> vertexUserData{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (16u << 16u), static_cast<std::uint32_t>(Triangle.size()), 0x01016facu};
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(VertexCode.data()), std::as_bytes(std::span(VertexCode))}}};
    ShaderRecompiler::RecompileRequest vertexRequest{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexCode.data()), VertexCode, 0, {}},
        {32, 0, vertexUserData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
        target,
        {0, 0, 0, 64}
    };
    vertexRequest.useCache = false;
    const auto vertex = ShaderRecompiler::Recompile(vertexRequest);
    const auto vertexPush = static_cast<std::uint32_t>(vertex.pushConstants.size());
    ShaderRecompiler::ShaderPixelStageInfo pixelInfo{};
    pixelInfo.wave32 = true;
    pixelInfo.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionX);
    pixelInfo.posX = true;
    pixelInfo.targetOutputMode[0] = 9u;
    pixelInfo.targetExportMapping.fill(0xe4u);
    const auto userData = UserData(variant);
    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{reinterpret_cast<std::uintptr_t>(variant.code.data()), std::as_bytes(variant.code)}}};
    ShaderRecompiler::RecompileRequest pixelRequest{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(variant.code.data()), variant.code, 0, {}},
        {32, 0, userData, std::nullopt, pixelInfo, std::nullopt, pixelMemory},
        target,
        PixelPushLayout(vertexPush, target)
    };
    pixelRequest.useCache = false;
    const auto pixel = ShaderRecompiler::Recompile(pixelRequest);
    Require(pixel.registrationModule == target.registrationModules, variant.name + ": the pixel shader was not emitted in the requested form");
    RequireNoNativeComparison(pixel.spirv.Words(), variant.name);
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{{ShaderStage::Vertex, &vertex, 0u}, {ShaderStage::Fragment, &pixel, PixelPushOffset(vertexPush, target)}}};
    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, 32u, 32u, std::nullopt, std::nullopt};
    state.color = {reinterpret_cast<std::uintptr_t>(Pixels.data()), {Threads, TargetHeight}, VK_FORMAT_R8G8B8A8_UNORM, Pixels.size(), 0xe4u};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {Threads, TargetHeight};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0.0f, static_cast<float>(TargetHeight), static_cast<float>(Threads), -static_cast<float>(TargetHeight), 0.0f, 1.0f};
    state.scissor = {{0, 0}, {Threads, TargetHeight}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15u;
    state.blends = {state.blend};
    const AgcDriver::Pm4::DrawParameters draw{0u, static_cast<std::uint32_t>(Triangle.size()), 0u, 1u, 0u, false};
    device.Draw(state, draw, shaders);
}

void Run(AgcDriver::VulkanDevice& device, const Variant& variant, std::uint32_t seed) {
    FillTexels(variant.volume);
    FillInput(variant, seed);
    Output.fill(-1.0f);
    if (variant.code.data() == PixelCompareLevelZero.data()) {
        Draw(device, variant);
    } else {
        const auto result = Compile(device, variant);
        RequireNoNativeComparison(result.spirv.Words(), variant.name);
        device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(variant.code.data()));
    }
    device.WaitIdle();
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto expected = Expected(tid, variant);
        if (variant.volume.format == Format8888UNorm) {
            const auto bits = std::bit_cast<std::uint32_t>(Output[tid]);
            const auto expectedBits = std::bit_cast<std::uint32_t>(static_cast<float>(expected));
            Require(bits == expectedBits, variant.name + ": thread " + std::to_string(tid) + " has the bits " + std::to_string(bits) + ", expected " + std::to_string(expectedBits));
        }
        Require(std::fabs(static_cast<double>(Output[tid]) - expected) < 1e-5, variant.name + ": thread " + std::to_string(tid) + " is " + std::to_string(Output[tid]) + ", expected " + std::to_string(expected));
    }
}

void RequireRefused(AgcDriver::VulkanDevice& device, const Variant& variant, std::string_view reason) {
    FillTexels(variant.volume);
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
        constexpr std::array<Filter, 6> filters{{{0u, 0u}, {0u, 1u}, {0u, 2u}, {1u, 0u}, {1u, 1u}, {1u, 2u}}};
        constexpr std::array<const char*, 6> filterNames{"point", "point, z point", "point, z linear", "bilinear", "bilinear, z point", "trilinear"};
        const std::array<Volume, 4> volumes{{{Format32Float, 8, 4, 4}, {Format16UNorm, 7, 5, 3}, {Format32Float, 1, 1, 1}, {Format16UNorm, 8, 4, 2}}};
        const std::array<std::span<const std::uint32_t>, 3> codes{CompareLevelZero, CompareLevelZeroOffset, CompareImplicitLevel};
        constexpr std::array<const char*, 3> codeNames{"image_sample_c_lz", "image_sample_c_lz_o", "image_sample_c"};
        std::uint32_t seed = 0;
        for (std::uint32_t clamp = 0; clamp < 8u; ++clamp) {
            for (std::uint32_t filter = 0; filter < filters.size(); ++filter) {
                for (std::uint32_t code = 0; code < 2u; ++code) {
                    ++seed;
                    const auto function = 1u + seed % 6u;
                    const auto border = clamp >= 4u ? (seed / 2u) % 3u : 0u;
                    Run(*device, {codes[code], volumes[(seed + filter) % volumes.size()], {clamp, clamp, clamp}, border, function, filters[filter], std::string(codeNames[code]) + ", " + filterNames[filter] + ", clamp mode " + std::to_string(clamp) + ", border " + std::to_string(border) + ", function " + std::to_string(function)}, seed);
                }
            }
        }
        for (std::uint32_t function = 0; function < 8u; ++function) {
            for (const auto& volume : {volumes[0], volumes[1]}) {
                ++seed;
                Run(*device, {codes[seed % 3u], volume, {seed % 8u, (seed / 3u) % 8u, (seed * 5u + 2u) % 8u}, 2u, function, filters[5], std::string(codeNames[seed % 3u]) + ", trilinear, per-axis clamp modes, function " + std::to_string(function)}, seed);
            }
        }
        for (std::uint32_t clamp = 0; clamp < 8u; ++clamp) {
            for (const std::uint32_t filter : {2u, 3u, 5u}) {
                ++seed;
                const auto function = 1u + seed % 7u;
                Run(*device, {PixelCompareLevelZero, volumes[seed % 2u], {clamp, clamp, clamp}, 2u, function, filters[filter], std::string("pixel shader image_sample_c_lz, ") + filterNames[filter] + ", clamp mode " + std::to_string(clamp) + ", function " + std::to_string(function)}, seed);
            }
        }
        Run(*device, {PixelCompareLevelZero, {Format8888UNorm, 8, 4, 4}, {0u, 2u, 6u}, 2u, 7u, filters[5], "a color format compares to 0 in a pixel shader"}, 905u);
        Run(*device, {PixelCompareLevelZero, volumes[0], {0u, 0u, 0u}, 0u, 7u, filters[5], "a null image compares to 0 in a pixel shader", true}, 906u);
        Run(*device, {CompareLevelZero, {Format8888UNorm, 8, 4, 4}, {0u, 2u, 6u}, 2u, 7u, filters[5], "a color format compares to 0"}, 900u);
        for (const std::span<const std::uint32_t> code : {std::span<const std::uint32_t>(CompareLevelZero), std::span<const std::uint32_t>(PixelCompareLevelZero)}) {
            Run(*device, {code, {Format8888UNorm, 8, 4, 4, 0u, 0x921u}, {0u, 2u, 6u}, 2u, 7u, filters[5], "a constant one in the read channel of a color format is an integer"}, 907u);
        }
        Run(*device, {CompareLevelZero, volumes[0], {0u, 0u, 0u}, 0u, 7u, filters[5], "a null image compares to 0", true}, 901u);
        Run(*device, {CompareLevelZero, {Format32Float, 8, 4, 4, 0u, 0x924u}, {0u, 1u, 2u}, 0u, 3u, filters[5], "red in every channel"}, 902u);
        Run(*device, {CompareLevelZero, {Format32Float, 8, 4, 4, 0u, 0x921u}, {0u, 1u, 2u}, 0u, 3u, filters[5], "a constant one in the read channel"}, 903u);
        Run(*device, {CompareLevelZero, {Format32Float, 8, 4, 4, 0u, 0x920u}, {0u, 1u, 2u}, 0u, 3u, filters[5], "a constant zero in the read channel"}, 904u);
        RequireRefused(*device, {CompareLevelZero, volumes[0], {0u, 0u, 0u}, 0u, 3u, filters[5], "a sampler with different minification and magnification filters", false, 1u}, "equal point or bilinear");
        RequireRefused(*device, {CompareLevelZero, volumes[0], {6u, 0u, 0u}, 3u, 3u, filters[5], "a border color table"}, "border color table");
        RequireRefused(*device, {CompareImplicitLevel, {Format32Float, 8, 4, 4, 1u}, {0u, 0u, 0u}, 0u, 3u, filters[5], "an implicit level of a volume with two levels"}, "single mip level");
        std::puts("image 3D depth comparison tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
