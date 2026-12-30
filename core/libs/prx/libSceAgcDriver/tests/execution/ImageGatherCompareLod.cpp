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
#include <limits>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Size = 16;
constexpr std::uint32_t Levels = 5;
constexpr std::uint32_t Layers = 3;
constexpr std::uint32_t Format16UNorm = 7;
constexpr std::uint32_t Format32Float = 22;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Type2DArray = 13;
constexpr std::uint32_t ClampWrap = 0;
constexpr std::uint32_t ClampMirror = 1;
constexpr std::uint32_t ClampEdge = 2;
constexpr std::uint32_t ClampHalfBorder = 4;
constexpr std::uint32_t ClampBorder = 6;
constexpr std::uint32_t MipNone = 0;
constexpr std::uint32_t MipPoint = 1;
constexpr std::uint32_t BorderBlack = 0;
constexpr std::uint32_t BorderWhite = 2;
constexpr std::uint32_t CompareLess = 1;
constexpr std::uint32_t CompareLessEqual = 3;
constexpr std::uint32_t CompareGreater = 4;

alignas(256) std::array<std::uint32_t, Threads * 8> Input{};
alignas(256) std::array<std::uint32_t, Threads * 4> Output{};
alignas(4096) std::array<std::uint8_t, 65536> Texels{};
constexpr std::uint32_t TargetWidth = 64;
constexpr std::uint32_t TargetHeight = 16;
alignas(256) std::array<std::uint8_t, TargetWidth * TargetHeight * 4> Pixels{};

alignas(256) constexpr std::array<std::uint32_t, 8> VertexCode{
    0xe0382000, 0x80000005, 0xbf8c3f70, 0xf800020f, 0x03020100, 0xf80008cf, 0x03020100, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 10> PixelGatherCompareLod{
    0x7e040200, 0x7e060201, 0x7e080202, 0x7e0a0203, 0xf1300108, 0x00820602, 0xbf8c3f70, 0xf800180f,
    0x09080706, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 10> GatherCompareLod{
    0x34020084, 0xe0381000, 0x80000201, 0xbf8c3f70, 0xf1300108, 0x00820602, 0xbf8c3f70, 0xe0781000,
    0x80010601, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 12> GatherCompareLodArray{
    0x34020084, 0xe0381000, 0x80000201, 0xe0301200, 0x80000601, 0xbf8c3f70, 0xf1300128, 0x00820702,
    0xbf8c3f70, 0xe0781000, 0x80010701, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 12> GatherCompareLodOffset{
    0x34020084, 0xe0381000, 0x80000201, 0xe0301200, 0x80000601, 0xbf8c3f70, 0xf1700108, 0x00820702,
    0xbf8c3f70, 0xe0781000, 0x80010701, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 12> GatherCompareLodArrayOffset{
    0x34020084, 0xe0381000, 0x80000201, 0xe0341200, 0x80000601, 0xbf8c3f70, 0xf1700128, 0x00820802,
    0xbf8c3f70, 0xe0781000, 0x80010801, 0xbf810000,
};

constexpr std::array<std::uint32_t, 8> Offsets{0x0000u, 0x0002u, 0x0200u, 0x0202u, 0x003fu, 0x3f00u, 0x201fu, 0x3e05u};

constexpr std::array<float, 8> Slices{0.0f, 1.0f, 2.0f, 0.5f, 1.5f, 2.6f, -1.0f, 7.0f};

constexpr std::array<float, Threads> Lods{
    0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 6.0f, 0.49f, 0.5f,
    0.51f, 1.49f, 1.5f, 2.5f, -0.7f, -3.0f, 4294967296.0f, std::numeric_limits<float>::infinity(),
    std::numeric_limits<float>::quiet_NaN(), 1.25f, 2.75f, 3.2f, 0.25f, 1.75f, -0.4f, 2.0f,
    3.5f, 0.75f, 1.0f, 2.25f, 1.498046875f, 1.498f, 1.5f, 2.6f,
};

struct Variant {
    const char* name;
    std::uint32_t format = Format32Float;
    std::uint32_t compare = CompareLess;
    std::uint32_t clampX = ClampEdge;
    std::uint32_t clampY = ClampEdge;
    std::uint32_t xyFilter = 0u;
    std::uint32_t mipFilter = MipPoint;
    std::uint32_t minLodRaw = 0u;
    std::uint32_t maxLodRaw = 15u << 8u;
    std::int32_t biasRaw = 0;
    std::uint32_t layers = 0u;
    std::uint32_t borderColor = BorderBlack;
    bool offset = false;
    bool outOfRange = false;
};

struct Lane {
    float u;
    float v;
    float slice;
    float lod;
    std::uint32_t offset;
};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::array<std::uint32_t, 8> TextureDescriptor(const Variant& variant) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Texels.data()));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (variant.format << 20u) | (((Size - 1u) & 3u) << 30u),
        ((Size - 1u) >> 2u) | ((Size - 1u) << 14u),
        0xfacu | ((Levels - 1u) << 16u) | ((variant.layers != 0u ? Type2DArray : Type2D) << 28u),
        variant.layers != 0u ? variant.layers - 1u : 0u,
        (Levels - 1u) << 4u,
        0u,
        0u,
    };
}

std::array<std::uint32_t, 4> SamplerDescriptor(const Variant& variant) {
    return {
        variant.clampX | (variant.clampY << 3u) | (ClampEdge << 6u) | (variant.compare << 12u),
        variant.minLodRaw | (variant.maxLodRaw << 12u),
        (static_cast<std::uint32_t>(variant.biasRaw) & 0x3fffu) | (variant.xyFilter << 20u) | (variant.xyFilter << 22u) | (variant.mipFilter << 26u),
        variant.borderColor << 30u,
    };
}

std::uint32_t DepthCode(std::uint32_t level, std::uint32_t x, std::uint32_t y, std::uint32_t layer) {
    return (level * 15013u + x * 4099u + y * 9973u + layer * 21001u + 257u) & 0xffffu;
}

float Depth(std::uint32_t code) {
    return static_cast<float>(code) / 65535.0f;
}

void FillTexels(const Variant& variant) {
    Texels.fill(0);
    const std::uint32_t bytes = variant.format == Format16UNorm ? 2u : 4u;
    const auto surface = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(variant)));
    Require(surface.mips.size() == Levels, "the test surface has " + std::to_string(surface.mips.size()) + " mips, expected " + std::to_string(Levels));
    for (std::uint32_t layer = 0; layer < std::max(variant.layers, 1u); ++layer) {
        for (std::uint32_t level = 0; level < Levels; ++level) {
            const auto& mip = surface.mips.at(level);
            const auto extent = Size >> level;
            for (std::uint32_t y = 0; y < extent; ++y) {
                for (std::uint32_t x = 0; x < extent; ++x) {
                    const auto offset = surface.GuestOffset(layer, mip) + static_cast<std::uint64_t>(y) * mip.pitchBytes + x * bytes;
                    Require(offset + bytes <= Texels.size(), "the test surface does not fit its buffer");
                    const auto code = DepthCode(level, x, y, layer);
                    const auto word = variant.format == Format16UNorm ? code : std::bit_cast<std::uint32_t>(Depth(code));
                    std::memcpy(Texels.data() + offset, &word, bytes);
                }
            }
        }
    }
}

Lane LaneOf(std::uint32_t tid, const Variant& variant) {
    return {-0.37f + 0.077f * static_cast<float>(tid), 1.31f - 0.053f * static_cast<float>(tid), variant.layers != 0u ? Slices[tid % Slices.size()] : 0.0f, Lods[tid], variant.offset ? Offsets[tid % Offsets.size()] : 0u};
}

int Address(int coordinate, int extent, std::uint32_t clamp) {
    switch (clamp) {
        case ClampWrap: return ((coordinate % extent) + extent) % extent;
        case ClampMirror: {
            const int folded = ((coordinate % (2 * extent)) + 2 * extent) % (2 * extent);
            return folded < extent ? folded : 2 * extent - 1 - folded;
        }
        case ClampEdge: return std::clamp(coordinate, 0, extent - 1);
        default: return std::min(coordinate < 0 ? -1 - coordinate : coordinate, extent - 1);
    }
}

int FirstTexel(float coordinate, int extent) {
    const double scaled = static_cast<double>(coordinate) * extent * 256.0;
    const double whole = std::floor(scaled);
    const double fixed = whole + (scaled - whole >= 0.5 ? 1.0 : 0.0);
    return static_cast<int>(std::floor((fixed - 128.0) / 256.0));
}

int SignedOffset(std::uint32_t packed, std::uint32_t shift) {
    const auto raw = static_cast<int>((packed >> shift) & 0x3fu);
    return raw >= 32 ? raw - 64 : raw;
}

std::uint32_t Level(float lod, const Variant& variant) {
    if (variant.mipFilter == MipNone || variant.clampX == ClampHalfBorder || variant.clampY == ClampHalfBorder) return 0u;
    const float low = static_cast<float>(variant.minLodRaw) / 256.0f;
    const float high = static_cast<float>(std::max(variant.maxLodRaw, variant.minLodRaw)) / 256.0f;
    const float biased = lod + static_cast<float>(variant.biasRaw) / 256.0f;
    const float sampled = std::min(std::isnan(biased) ? low : std::max(biased, low), high);
    const float limited = std::clamp(sampled, 0.0f, static_cast<float>(Levels - 1u));
    return static_cast<std::uint32_t>(std::clamp(std::floor(limited + 0.501953125f), 0.0f, static_cast<float>(Levels - 1u)));
}

std::array<std::uint32_t, 4> Gathered(std::uint32_t tid, const Variant& variant) {
    const auto lane = LaneOf(tid, variant);
    const auto level = Level(lane.lod, variant);
    const auto layer = variant.layers == 0u ? 0u : static_cast<std::uint32_t>(std::clamp(static_cast<int>(std::nearbyint(lane.slice)), 0, static_cast<int>(variant.layers) - 1));
    const int extent = static_cast<int>(Size >> level);
    const int left = FirstTexel(lane.u, extent) + SignedOffset(lane.offset, 0u);
    const int top = FirstTexel(lane.v, extent) + SignedOffset(lane.offset, 8u);
    const auto outside = [&](int coordinate, std::uint32_t clamp) { return (clamp == ClampBorder || clamp == ClampHalfBorder) && (coordinate < 0 || coordinate >= extent); };
    const auto texel = [&](int x, int y) -> std::uint32_t {
        if (outside(x, variant.clampX) || outside(y, variant.clampY)) return variant.borderColor == BorderWhite ? 65535u : 0u;
        return DepthCode(level, static_cast<std::uint32_t>(Address(x, extent, variant.clampX)), static_cast<std::uint32_t>(Address(y, extent, variant.clampY)), layer);
    };
    return {texel(left, top + 1), texel(left + 1, top + 1), texel(left + 1, top), texel(left, top)};
}

std::uint32_t ReferenceCode(std::uint32_t tid, const Variant& variant) {
    if (variant.outOfRange) return tid % 2u == 0u ? 0u : 65535u;
    const auto code = Gathered(tid, variant)[tid % 4u];
    return tid % 3u == 0u ? code : tid % 3u == 1u ? std::min(code + 1u, 65535u) : std::max(code, 1u) - 1u;
}

bool Passes(std::uint32_t compare, std::uint32_t reference, std::uint32_t texel) {
    const std::uint32_t relation = reference < texel ? 1u : reference == texel ? 2u : 4u;
    return (compare & relation) != 0u;
}

float Reference(std::uint32_t tid, const Variant& variant) {
    if (variant.outOfRange) return tid % 2u == 0u ? -0.5f : 1.5f;
    return Depth(ReferenceCode(tid, variant));
}

void FillInput(const Variant& variant) {
    Input.fill(0u);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto lane = LaneOf(tid, variant);
        std::vector<std::uint32_t> words;
        if (variant.offset) words.push_back(lane.offset);
        for (const auto value : {Reference(tid, variant), lane.u, lane.v}) words.push_back(std::bit_cast<std::uint32_t>(value));
        if (variant.layers != 0u) words.push_back(std::bit_cast<std::uint32_t>(lane.slice));
        words.push_back(std::bit_cast<std::uint32_t>(lane.lod));
        for (std::size_t word = 0; word < words.size(); ++word) Input[(tid + (word / 4u) * Threads) * 4u + word % 4u] = words[word];
    }
}

std::span<const std::uint32_t> Code(const Variant& variant) {
    if (variant.layers != 0u) return variant.offset ? std::span<const std::uint32_t>(GatherCompareLodArrayOffset) : std::span<const std::uint32_t>(GatherCompareLodArray);
    return variant.offset ? std::span<const std::uint32_t>(GatherCompareLodOffset) : std::span<const std::uint32_t>(GatherCompareLod);
}

ShaderRecompiler::RecompileResult Compile(AgcDriver::VulkanDevice& device, const Variant& variant) {
    std::vector<std::uint32_t> userData(20, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(sizeof(Input)));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
    const auto texture = TextureDescriptor(variant);
    const auto sampler = SamplerDescriptor(variant);
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    std::copy(texture.begin(), texture.end(), userData.begin() + 8);
    std::copy(sampler.begin(), sampler.end(), userData.begin() + 16);
    const auto code = Code(variant);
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

void Run(AgcDriver::VulkanDevice& device, const Variant& variant) {
    const std::string name = std::string(variant.format == Format16UNorm ? "16_UNORM, " : "32_FLOAT, ") + variant.name + ", compare function " + std::to_string(variant.compare);
    FillTexels(variant);
    FillInput(variant);
    Output.fill(0xdeadbeefu);
    const auto result = Compile(device, variant);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(Code(variant).data()));
    device.WaitIdle();
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto texels = Gathered(tid, variant);
        const auto reference = ReferenceCode(tid, variant);
        for (std::uint32_t component = 0; component < 4u; ++component) {
            const auto expected = std::bit_cast<std::uint32_t>(Passes(variant.compare, reference, texels[component]) ? 1.0f : 0.0f);
            const auto actual = Output[tid * 4u + component];
            Require(actual == expected, name + ": thread " + std::to_string(tid) + " (LOD " + std::to_string(LaneOf(tid, variant).lod) + ", level " + std::to_string(Level(LaneOf(tid, variant).lod, variant)) + ") component " + std::to_string(component) + " compares " + std::to_string(reference) + " with " + std::to_string(texels[component]) + " as " + std::to_string(std::bit_cast<float>(actual)));
        }
    }
}

void Draw(AgcDriver::VulkanDevice& device, const Variant& variant, std::uint32_t wave, std::uint32_t tid) {
    static constexpr std::array<std::array<float, 4>, 3> Triangle{{{-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}}};
    FillTexels(variant);
    Pixels.fill(0x55u);
    const auto target = device.Target();
    const auto vertices = reinterpret_cast<std::uintptr_t>(Triangle.data());
    const std::vector<std::uint32_t> vertexUserData{static_cast<std::uint32_t>(vertices), static_cast<std::uint32_t>((vertices >> 32u) & 0xffffu) | (16u << 16u), 3u, 0x01016facu};
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(VertexCode.data()), std::as_bytes(std::span(VertexCode))}}};
    ShaderRecompiler::RecompileRequest vertex{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexCode.data()), VertexCode, 0, {}},
        {wave, 0, vertexUserData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory}, target, {0, 0, 0, 64}
    };
    vertex.useCache = false;
    const auto vertexResult = ShaderRecompiler::Recompile(vertex);
    const auto vertexPush = static_cast<std::uint32_t>(vertexResult.pushConstants.size());

    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    pixel.wave32 = wave == 32u;
    pixel.interpolatorCount = 1;
    pixel.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PerspectiveCenter);
    pixel.hasPerspectiveCenterVgpr = true;
    pixel.targetOutputMode[0] = 9;
    pixel.targetExportMapping.fill(0xe4u);
    const auto lane = LaneOf(tid, variant);
    const auto texture = TextureDescriptor(variant);
    const auto sampler = SamplerDescriptor(variant);
    std::vector<std::uint32_t> pixelUserData(20, 0u);
    pixelUserData[0] = std::bit_cast<std::uint32_t>(Reference(tid, variant));
    pixelUserData[1] = std::bit_cast<std::uint32_t>(lane.u);
    pixelUserData[2] = std::bit_cast<std::uint32_t>(lane.v);
    pixelUserData[3] = std::bit_cast<std::uint32_t>(lane.lod);
    std::copy(texture.begin(), texture.end(), pixelUserData.begin() + 8);
    std::copy(sampler.begin(), sampler.end(), pixelUserData.begin() + 16);
    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{reinterpret_cast<std::uintptr_t>(PixelGatherCompareLod.data()), std::as_bytes(std::span(PixelGatherCompareLod))}}};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(PixelGatherCompareLod.data()), PixelGatherCompareLod, 0, {}},
        {wave, 0, pixelUserData, std::nullopt, pixel, std::nullopt, pixelMemory}, target, PixelPushLayout(vertexPush, target)
    };
    fragment.useCache = false;
    const auto pixelResult = ShaderRecompiler::Recompile(fragment);
    const std::vector<AgcDriver::Graphics::CompiledShader> shaders{{ShaderStage::Vertex, &vertexResult, 0}, {ShaderStage::Fragment, &pixelResult, PixelPushOffset(vertexPush, target)}};
    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, wave, wave, std::nullopt, std::nullopt};
    state.color = {reinterpret_cast<std::uintptr_t>(Pixels.data()), {TargetWidth, TargetHeight}, VK_FORMAT_R8G8B8A8_UNORM, Pixels.size(), 0xe4u};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {TargetWidth, TargetHeight};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(TargetHeight), static_cast<float>(TargetWidth), -static_cast<float>(TargetHeight), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {TargetWidth, TargetHeight}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    device.Draw(state, {0, 3, 0, 1, 0, false}, shaders);
    device.WaitIdle();
    const auto texels = Gathered(tid, variant);
    const auto reference = ReferenceCode(tid, variant);
    for (std::uint32_t index = 0; index < Pixels.size(); ++index) {
        const std::uint32_t expected = Passes(variant.compare, reference, texels[index % 4u]) ? 255u : 0u;
        Require(Pixels[index] == expected, std::string("pixel shader, ") + (variant.format == Format16UNorm ? "16_UNORM, " : "32_FLOAT, ") + variant.name + ", wave" + std::to_string(wave) + ", lane " + std::to_string(tid) + ": pixel " + std::to_string(index / 4u) + " component " + std::to_string(index % 4u) + " compares " + std::to_string(reference) + " with " + std::to_string(texels[index % 4u]) + " as " + std::to_string(Pixels[index]));
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Run(*device, {.name = "references outside 0 to 1, white border", .format = Format16UNorm, .compare = CompareLessEqual, .clampX = ClampBorder, .clampY = ClampBorder, .mipFilter = MipNone, .borderColor = BorderWhite, .outOfRange = true});
        Run(*device, {.name = "references outside 0 to 1, black border", .format = Format16UNorm, .compare = 6u, .clampX = ClampBorder, .clampY = ClampBorder, .mipFilter = MipNone, .outOfRange = true});
        for (const auto format : {Format32Float, Format16UNorm}) {
            for (std::uint32_t compare = 0; compare < 8u; ++compare) Run(*device, {.name = "clamp to edge", .format = format, .compare = compare});
            Run(*device, {.name = "wrap and mirror, bilinear", .format = format, .clampX = ClampWrap, .clampY = ClampMirror, .xyFilter = 1u});
            Run(*device, {.name = "MIN_LOD 1.25, MAX_LOD 2.75, LOD_BIAS -0.75", .format = format, .compare = CompareLessEqual, .minLodRaw = 320u, .maxLodRaw = 704u, .biasRaw = -192});
            Run(*device, {.name = "MIP_FILTER none", .format = format, .mipFilter = MipNone});
            Run(*device, {.name = "black border", .format = format, .compare = CompareGreater, .clampX = ClampBorder, .clampY = ClampBorder});
            Run(*device, {.name = "white border on x", .format = format, .clampX = ClampBorder, .borderColor = BorderWhite});
            Run(*device, {.name = "offsets", .format = format, .offset = true});
            Run(*device, {.name = "offsets, white border", .format = format, .compare = CompareLessEqual, .clampX = ClampBorder, .clampY = ClampBorder, .borderColor = BorderWhite, .offset = true});
            Run(*device, {.name = "2D array", .format = format, .layers = Layers});
            Run(*device, {.name = "2D array, black border", .format = format, .compare = CompareGreater, .clampX = ClampBorder, .clampY = ClampBorder, .layers = Layers});
            Run(*device, {.name = "2D array, offsets, wrap and mirror", .format = format, .clampX = ClampWrap, .clampY = ClampMirror, .xyFilter = 1u, .layers = Layers, .offset = true});
        }
        for (const auto wave : {32u, 64u}) {
            for (const auto tid : {1u, 2u, 3u, 9u}) {
                for (const auto format : {Format32Float, Format16UNorm}) Draw(*device, {.name = "clamp to edge", .format = format, .compare = CompareLessEqual}, wave, tid);
            }
            for (const auto tid : {0u, 1u}) {
                Draw(*device, {.name = "references outside 0 to 1, white border", .format = Format16UNorm, .compare = CompareLessEqual, .clampX = ClampBorder, .clampY = ClampBorder, .mipFilter = MipNone, .borderColor = BorderWhite, .outOfRange = true}, wave, tid);
                Draw(*device, {.name = "references outside 0 to 1, black border", .format = Format16UNorm, .compare = 6u, .clampX = ClampBorder, .clampY = ClampBorder, .mipFilter = MipNone, .outOfRange = true}, wave, tid);
            }
        }
        std::puts("image explicit-LOD comparison gather tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
