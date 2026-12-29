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
#include <iostream>
#include <limits>
#include <span>
#include <string>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static bool ImageViewMinLod(const VulkanDevice& device) { return device.graphicsContext().imageViewMinLod; }
};

}

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Size = 16;
constexpr std::uint32_t Levels = 5;
constexpr std::uint32_t Format8888UNorm = 56;
constexpr std::uint32_t Format8888UInt = 60;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Type2DArray = 13;
constexpr std::uint32_t Layers = 3;
constexpr std::uint32_t ClampWrap = 0;
constexpr std::uint32_t ClampMirror = 1;
constexpr std::uint32_t ClampEdge = 2;
constexpr std::uint32_t ClampHalfBorder = 4;
constexpr std::uint32_t ClampBorder = 6;
constexpr std::uint32_t FilterPoint = 0;
constexpr std::uint32_t FilterBilinear = 1;
constexpr std::uint32_t MipNone = 0;
constexpr std::uint32_t MipPoint = 1;
constexpr std::uint32_t BorderTransparentBlack = 0;
constexpr std::uint32_t BorderOpaqueBlack = 1;
constexpr std::uint32_t BorderOpaqueWhite = 2;
constexpr std::uint32_t DstSelIdentity = 0xfacu;
constexpr std::uint32_t DstSelReversed = 0x977u;
constexpr std::uint32_t DstSelOneInRed = 0xfa9u;

alignas(256) std::array<std::uint32_t, Threads * 8> Input{};
alignas(256) std::array<std::uint32_t, Threads * 4> Output{};
alignas(4096) std::array<std::uint8_t, 65536> Texels{};

alignas(256) constexpr std::array<std::uint32_t, 10> Gather2DLod{
    0x34020084, 0xe0381000, 0x80000201, 0xbf8c3f70, 0xf1100108, 0x00820602, 0xbf8c3f70, 0xe0781000,
    0x80010601, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 10> Gather2DArrayLod{
    0x34020084, 0xe0381000, 0x80000201, 0xbf8c3f70, 0xf1100128, 0x00820602, 0xbf8c3f70, 0xe0781000,
    0x80010601, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 10> Gather2DLodOffset{
    0x34020084, 0xe0381000, 0x80000201, 0xbf8c3f70, 0xf1500108, 0x00820602, 0xbf8c3f70, 0xe0781000,
    0x80010601, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 12> Gather2DArrayLodOffset{
    0x34020084, 0xe0381000, 0x80000201, 0xe0301200, 0x80000601, 0xbf8c3f70, 0xf1500128, 0x00820702,
    0xbf8c3f70, 0xe0781000, 0x80010701, 0xbf810000,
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
    std::uint32_t format;
    std::uint32_t clampX;
    std::uint32_t clampY;
    std::uint32_t xyFilter;
    std::uint32_t mipFilter;
    std::uint32_t minLodRaw;
    std::uint32_t maxLodRaw;
    std::int32_t biasRaw;
    std::uint32_t textureMinLodRaw;
    const char* name;
    std::uint32_t layers = 0u;
    std::uint32_t borderColor = BorderTransparentBlack;
    bool offset = false;
    bool centres = false;
    std::uint32_t gathered = 0u;
    std::uint32_t dstSel = DstSelIdentity;
    bool distant = false;
};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::array<std::uint32_t, 8> TextureDescriptor(std::uint32_t format, std::uint32_t minLodRaw = 0u, std::uint32_t layers = 0u, std::uint32_t dstSel = DstSelIdentity) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Texels.data()));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (minLodRaw << 8u) | (format << 20u) | (((Size - 1u) & 3u) << 30u),
        ((Size - 1u) >> 2u) | ((Size - 1u) << 14u),
        dstSel | ((Levels - 1u) << 16u) | ((layers != 0u ? Type2DArray : Type2D) << 28u),
        layers != 0u ? layers - 1u : 0u,
        (Levels - 1u) << 4u,
        0u,
        0u,
    };
}

std::array<std::uint32_t, 4> SamplerDescriptor(const Variant& variant) {
    return {
        variant.clampX | (variant.clampY << 3u) | (ClampEdge << 6u),
        variant.minLodRaw | (variant.maxLodRaw << 12u),
        (static_cast<std::uint32_t>(variant.biasRaw) & 0x3fffu) | (variant.xyFilter << 20u) | (variant.xyFilter << 22u) | (variant.mipFilter << 26u),
        variant.borderColor << 30u,
    };
}

std::uint8_t Red(std::uint32_t level, std::uint32_t x, std::uint32_t y, std::uint32_t layer = 0u) {
    return static_cast<std::uint8_t>(level * 61u + x * 13u + y * 7u + layer * 37u + 3u);
}

void FillTexels(std::uint32_t layers = 0u) {
    Texels.fill(0);
    const auto surface = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(Format8888UNorm, 0u, layers)));
    Require(surface.mips.size() == Levels, "the test surface has " + std::to_string(surface.mips.size()) + " mips, expected " + std::to_string(Levels));
    for (std::uint32_t layer = 0; layer < std::max(layers, 1u); ++layer) {
        for (std::uint32_t level = 0; level < Levels; ++level) {
            const auto& mip = surface.mips.at(level);
            const auto extent = Size >> level;
            for (std::uint32_t y = 0; y < extent; ++y) {
                for (std::uint32_t x = 0; x < extent; ++x) {
                    const auto offset = surface.GuestOffset(layer, mip) + static_cast<std::uint64_t>(y) * mip.pitchBytes + x * 4u;
                    Require(offset + 4u <= Texels.size(), "the test surface does not fit its buffer");
                    auto* texel = Texels.data() + offset;
                    texel[0] = Red(level, x, y, layer);
                    texel[1] = 0x11;
                    texel[2] = 0x22;
                    texel[3] = 0xff;
                }
            }
        }
    }
}

struct Lane {
    float u;
    float v;
    float slice;
    float lod;
    std::uint32_t offset;
};

Lane LaneOf(std::uint32_t tid, const Variant& variant) {
    const auto offset = variant.offset ? Offsets[tid % Offsets.size()] : 0u;
    const auto slice = variant.layers != 0u ? Slices[tid % Slices.size()] : 0.0f;
    if (variant.distant) {
        const auto level = tid % 4u;
        const auto step = static_cast<float>(tid / 4u) * 256.0f;
        const auto across = tid % 2u == 0u ? 8388735.0f + step : -8388737.0f - step;
        const auto down = tid % 2u == 0u ? -8388737.0f - step : 8388735.0f + step;
        const auto scale = static_cast<float>(256u * (Size >> level));
        return {across / scale, down / scale, slice, static_cast<float>(level), offset};
    }
    if (!variant.centres) return {-0.37f + 0.077f * static_cast<float>(tid), 1.31f - 0.053f * static_cast<float>(tid), slice, Lods[tid], offset};
    const auto level = tid % 4u;
    const auto extent = static_cast<float>(Size >> level);
    const auto x = static_cast<float>(tid % (Size >> level));
    const auto y = static_cast<float>((tid / 4u) % (Size >> level));
    return {std::nextafter((x + 0.5f) / extent, 0.0f), std::nextafter((y + 0.5f) / extent, 0.0f), slice, static_cast<float>(level), offset};
}

void FillInput(const Variant& variant) {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto lane = LaneOf(tid, variant);
        const auto bits = [](float value) { return std::bit_cast<std::uint32_t>(value); };
        const std::array<std::uint32_t, 4> words = variant.offset
            ? std::array<std::uint32_t, 4>{lane.offset, bits(lane.u), bits(lane.v), bits(variant.layers != 0u ? lane.slice : lane.lod)}
            : variant.layers != 0u
                ? std::array<std::uint32_t, 4>{bits(lane.u), bits(lane.v), bits(lane.slice), bits(lane.lod)}
                : std::array<std::uint32_t, 4>{bits(lane.u), bits(lane.v), bits(lane.lod), 0u};
        std::copy(words.begin(), words.end(), Input.begin() + tid * 4u);
        Input[(Threads + tid) * 4u] = bits(lane.lod);
    }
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

bool Fallback(const Variant& variant) {
    return variant.clampX == ClampHalfBorder || variant.clampY == ClampHalfBorder;
}

std::uint32_t One(const Variant& variant) {
    return variant.format == Format8888UNorm ? 255u : 1u;
}

std::uint32_t Border(const Variant& variant, std::uint32_t channel) {
    return variant.borderColor == BorderOpaqueWhite || (variant.borderColor == BorderOpaqueBlack && channel == 3u) ? One(variant) : 0u;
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
    if (Fallback(variant)) return 0u;
    if (variant.mipFilter == MipNone) return std::min(variant.textureMinLodRaw / 256u, Levels - 1u);
    const auto clamp = [](float value, float low, float high) { return std::isnan(value) ? low : std::min(std::max(value, low), high); };
    const float biased = lod + static_cast<float>(variant.biasRaw) / 256.0f;
    const float sampled = std::min(std::isnan(biased) ? static_cast<float>(variant.minLodRaw) / 256.0f : std::max(biased, static_cast<float>(variant.minLodRaw) / 256.0f), static_cast<float>(std::max(variant.maxLodRaw, variant.minLodRaw)) / 256.0f);
    const float limited = clamp(std::max(sampled, static_cast<float>(variant.textureMinLodRaw) / 256.0f), 0.0f, static_cast<float>(Levels - 1u));
    return static_cast<std::uint32_t>(std::clamp(std::floor(limited + 0.501953125f), 0.0f, static_cast<float>(Levels - 1u)));
}

std::array<std::uint32_t, 4> Expected(std::uint32_t tid, const Variant& variant) {
    const auto lane = LaneOf(tid, variant);
    const auto level = Level(lane.lod, variant);
    const auto layer = variant.layers == 0u ? 0u : static_cast<std::uint32_t>(std::clamp(static_cast<int>(std::nearbyint(lane.slice)), 0, static_cast<int>(variant.layers) - 1));
    const int extent = static_cast<int>(Size >> level);
    const int left = FirstTexel(lane.u, extent) + SignedOffset(lane.offset, 0u);
    const int top = FirstTexel(lane.v, extent) + SignedOffset(lane.offset, 8u);
    const auto outside = [&](int coordinate, std::uint32_t clamp) { return (clamp == ClampBorder || clamp == ClampHalfBorder) && (coordinate < 0 || coordinate >= extent); };
    const auto selector = (variant.dstSel >> (variant.gathered * 3u)) & 7u;
    const auto texel = [&](int x, int y) -> std::uint32_t {
        if (selector < 4u) return selector == 0u ? 0u : One(variant);
        const auto channel = selector - 4u;
        if (outside(x, variant.clampX) || outside(y, variant.clampY)) return Border(variant, channel);
        if (channel == 0u) return Red(level, static_cast<std::uint32_t>(Address(x, extent, variant.clampX)), static_cast<std::uint32_t>(Address(y, extent, variant.clampY)), layer);
        return channel == 1u ? 0x11u : channel == 2u ? 0x22u : 0xffu;
    };
    return {texel(left, top + 1), texel(left + 1, top + 1), texel(left + 1, top), texel(left, top)};
}

std::span<const std::uint32_t> Code(const Variant& variant) {
    alignas(256) static std::array<std::uint32_t, Gather2DLod.size()> alpha = [] {
        auto words = Gather2DLod;
        words[4] = (words[4] & ~0xf00u) | 0x800u;
        return words;
    }();
    if (variant.gathered == 3u) return alpha;
    if (variant.layers != 0u) return variant.offset ? std::span<const std::uint32_t>(Gather2DArrayLodOffset) : std::span<const std::uint32_t>(Gather2DArrayLod);
    return variant.offset ? std::span<const std::uint32_t>(Gather2DLodOffset) : std::span<const std::uint32_t>(Gather2DLod);
}

ShaderRecompiler::RecompileResult Compile(AgcDriver::VulkanDevice& device, const Variant& variant) {
    std::vector<std::uint32_t> userData(20, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(sizeof(Input)));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
    const auto texture = TextureDescriptor(variant.format, variant.textureMinLodRaw, variant.layers, variant.dstSel);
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
    FillInput(variant);
    Output.fill(0xdeadbeefu);
    const auto result = Compile(device, variant);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(Code(variant).data()));
    device.WaitIdle();
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto expected = Expected(tid, variant);
        for (std::uint32_t component = 0; component < 4u; ++component) {
            const auto word = Output[tid * 4u + component];
            std::uint32_t actual = word;
            if (variant.format == Format8888UNorm) {
                const float scaled = std::bit_cast<float>(word) * 255.0f;
                Require(std::fabs(scaled - std::round(scaled)) < 1e-3f, std::string(variant.name) + ": thread " + std::to_string(tid) + " component " + std::to_string(component) + " is " + std::to_string(scaled) + "/255, not a whole step");
                actual = static_cast<std::uint32_t>(std::lround(scaled));
            }
            Require(actual == expected[component], std::string(variant.name) + ": thread " + std::to_string(tid) + " (LOD " + std::to_string(LaneOf(tid, variant).lod) + ", level " + std::to_string(Level(LaneOf(tid, variant).lod, variant)) + ") component " + std::to_string(component) + " is " + std::to_string(actual) + ", expected " + std::to_string(expected[component]));
        }
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        FillTexels();
        constexpr std::uint32_t AllLevels = 15u << 8u;
        Run(*device, {Format8888UNorm, ClampEdge, ClampEdge, FilterPoint, MipPoint, 0u, AllLevels, 0, 0u, "clamp to edge, point"});
        Run(*device, {Format8888UNorm, ClampWrap, ClampWrap, FilterPoint, MipPoint, 0u, AllLevels, 0, 0u, "wrap, point"});
        Run(*device, {Format8888UNorm, ClampMirror, ClampMirror, FilterPoint, MipPoint, 0u, AllLevels, 0, 0u, "mirror, point"});
        Run(*device, {Format8888UNorm, ClampEdge, ClampWrap, FilterBilinear, MipPoint, 0u, AllLevels, 0, 0u, "bilinear x/y"});
        Run(*device, {Format8888UNorm, ClampEdge, ClampEdge, FilterPoint, MipPoint, 320u, 704u, 0, 0u, "MIN_LOD 1.25, MAX_LOD 2.75"});
        Run(*device, {Format8888UNorm, ClampEdge, ClampEdge, FilterPoint, MipPoint, 512u, 512u, 0, 0u, "MIN_LOD = MAX_LOD = 2"});
        Run(*device, {Format8888UNorm, ClampEdge, ClampEdge, FilterPoint, MipPoint, 704u, 320u, 0, 0u, "MIN_LOD 2.75 past MAX_LOD 1.25"});
        Run(*device, {Format8888UNorm, ClampEdge, ClampEdge, FilterPoint, MipPoint, 0u, AllLevels, -192, 0u, "LOD_BIAS -0.75"});
        Run(*device, {Format8888UNorm, ClampEdge, ClampEdge, FilterPoint, MipNone, 0u, AllLevels, 0, 0u, "MIP_FILTER none"});
        Run(*device, {Format8888UInt, ClampEdge, ClampWrap, FilterBilinear, MipPoint, 0u, AllLevels, 0, 0u, "8_8_8_8 UINT with a bilinear sampler"});
        if (AgcDriver::VulkanDeviceTestAccess::ImageViewMinLod(*device)) {
            Run(*device, {Format8888UNorm, ClampEdge, ClampEdge, FilterPoint, MipPoint, 0u, AllLevels, 0, 640u, "T# MIN_LOD 2.5"});
            Run(*device, {Format8888UNorm, ClampEdge, ClampEdge, FilterPoint, MipNone, 0u, AllLevels, 0, 640u, "MIP_FILTER none, T# MIN_LOD 2.5"});
        } else {
            std::puts("T# MIN_LOD cases skipped, the device has no VK_EXT_image_view_min_lod");
        }
        Run(*device, {Format8888UNorm, ClampEdge, ClampEdge, FilterPoint, MipPoint, 0u, AllLevels, 0, 0u, "one step below texel centres", 0u, BorderTransparentBlack, false, true});
        Run(*device, {Format8888UNorm, ClampEdge, ClampEdge, FilterPoint, MipPoint, 0u, AllLevels, 0, 0u, "offsets, clamp to edge", 0u, BorderTransparentBlack, true});
        Run(*device, {Format8888UNorm, ClampWrap, ClampMirror, FilterPoint, MipPoint, 0u, AllLevels, 0, 0u, "offsets, wrap and mirror", 0u, BorderTransparentBlack, true});
        Run(*device, {Format8888UInt, ClampEdge, ClampWrap, FilterPoint, MipNone, 0u, AllLevels, 0, 0u, "offsets, MIP_FILTER none", 0u, BorderTransparentBlack, true});
        Run(*device, {Format8888UNorm, ClampBorder, ClampBorder, FilterPoint, MipPoint, 0u, AllLevels, 0, 0u, "border, transparent black"});
        Run(*device, {Format8888UNorm, ClampBorder, ClampEdge, FilterPoint, MipPoint, 0u, AllLevels, 0, 0u, "border on x, opaque white", 0u, BorderOpaqueWhite});
        Run(*device, {Format8888UNorm, ClampEdge, ClampBorder, FilterPoint, MipPoint, 0u, AllLevels, 0, 0u, "border on y, opaque black", 0u, BorderOpaqueBlack});
        Run(*device, {Format8888UNorm, ClampBorder, ClampBorder, FilterPoint, MipPoint, 0u, AllLevels, 0, 0u, "border, alpha of opaque black", 0u, BorderOpaqueBlack, false, false, 3u});
        Run(*device, {Format8888UInt, ClampBorder, ClampBorder, FilterPoint, MipPoint, 0u, AllLevels, 0, 0u, "border, opaque white, UINT", 0u, BorderOpaqueWhite});
        Run(*device, {Format8888UNorm, ClampBorder, ClampBorder, FilterPoint, MipPoint, 0u, AllLevels, 0, 0u, "border, opaque black, alpha moved to red", 0u, BorderOpaqueBlack, false, false, 0u, DstSelReversed});
        Run(*device, {Format8888UNorm, ClampBorder, ClampBorder, FilterPoint, MipPoint, 0u, AllLevels, 0, 0u, "border, opaque black, red moved to alpha", 0u, BorderOpaqueBlack, false, false, 3u, DstSelReversed});
        Run(*device, {Format8888UNorm, ClampBorder, ClampBorder, FilterPoint, MipPoint, 0u, AllLevels, 0, 0u, "border, constant one in red", 0u, BorderTransparentBlack, false, false, 0u, DstSelOneInRed});
        Run(*device, {Format8888UNorm, ClampBorder, ClampBorder, FilterBilinear, MipPoint, 0u, AllLevels, 0, 0u, "offsets at texel centres, border", 0u, BorderTransparentBlack, true, true});
        Run(*device, {Format8888UNorm, ClampWrap, ClampWrap, FilterPoint, MipPoint, 0u, AllLevels, 0, 0u, "far coordinates, wrap", 0u, BorderTransparentBlack, false, false, 0u, DstSelIdentity, true});
        Run(*device, {Format8888UNorm, ClampMirror, ClampWrap, FilterPoint, MipPoint, 0u, AllLevels, 0, 0u, "far coordinates, mirror", 0u, BorderTransparentBlack, false, false, 0u, DstSelIdentity, true});
        Run(*device, {Format8888UNorm, ClampBorder, ClampHalfBorder, FilterPoint, MipPoint, 0u, AllLevels, 0, 0u, "border modes 6 and 4: base-level gather"});
        FillTexels(Layers);
        Run(*device, {Format8888UNorm, ClampEdge, ClampEdge, FilterPoint, MipPoint, 0u, AllLevels, 0, 0u, "2D array, clamp to edge, point", Layers});
        Run(*device, {Format8888UNorm, ClampWrap, ClampMirror, FilterBilinear, MipPoint, 0u, AllLevels, 0, 0u, "2D array, wrap and mirror", Layers});
        Run(*device, {Format8888UNorm, ClampEdge, ClampEdge, FilterPoint, MipPoint, 320u, 704u, -192, 0u, "2D array, MIN_LOD 1.25, MAX_LOD 2.75, LOD_BIAS -0.75", Layers});
        Run(*device, {Format8888UNorm, ClampEdge, ClampEdge, FilterPoint, MipNone, 0u, AllLevels, 0, 0u, "2D array, MIP_FILTER none", Layers});
        Run(*device, {Format8888UNorm, ClampBorder, ClampBorder, FilterPoint, MipPoint, 0u, AllLevels, 0, 0u, "2D array, border, transparent black", Layers});
        Run(*device, {Format8888UNorm, ClampBorder, ClampEdge, FilterBilinear, MipPoint, 0u, AllLevels, 0, 0u, "2D array, border on x, opaque white", Layers, BorderOpaqueWhite});
        Run(*device, {Format8888UNorm, ClampEdge, ClampEdge, FilterPoint, MipPoint, 0u, AllLevels, 0, 0u, "2D array, offsets, clamp to edge", Layers, BorderTransparentBlack, true});
        Run(*device, {Format8888UNorm, ClampWrap, ClampMirror, FilterBilinear, MipPoint, 0u, AllLevels, 0, 0u, "2D array, offsets, wrap and mirror", Layers, BorderTransparentBlack, true});
        Run(*device, {Format8888UInt, ClampEdge, ClampWrap, FilterPoint, MipPoint, 320u, 704u, -192, 0u, "2D array, offsets, UINT, MIN_LOD 1.25, MAX_LOD 2.75, LOD_BIAS -0.75", Layers, BorderTransparentBlack, true});
        Run(*device, {Format8888UNorm, ClampBorder, ClampBorder, FilterPoint, MipPoint, 0u, AllLevels, 0, 0u, "2D array, offsets at texel centres, border, opaque white", Layers, BorderOpaqueWhite, true, true});
        Run(*device, {Format8888UNorm, ClampEdge, ClampEdge, FilterPoint, MipNone, 0u, AllLevels, 0, 0u, "2D array, offsets, MIP_FILTER none", Layers, BorderTransparentBlack, true});
        std::puts("image 2D explicit-LOD gather tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
