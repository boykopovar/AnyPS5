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
#include <utility>
#include <vector>

namespace {

std::string Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08x", value);
    return text;
}

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Width = 16;
constexpr std::uint32_t Height = 4;
constexpr std::uint32_t Format8888UNorm = 56;
constexpr std::uint32_t Format8UNorm = 1;
constexpr std::uint32_t Format88UNorm = 14;
constexpr std::uint32_t IdentitySwizzle = 0xfacu;
constexpr std::uint32_t ClampBorder = 6u;
constexpr std::uint32_t MirrorOnceBorder = 7u;

struct Clamps {
    std::uint32_t x = 2u;
    std::uint32_t y = 2u;
    std::uint32_t z = 2u;
    std::uint32_t border = 0u;
};

struct Shape {
    const char* name;
    std::uint32_t dim;
    std::uint32_t type;
    std::uint32_t layers;
    std::uint32_t baseArray;
};

constexpr Shape Shape2D{"2D", 1u, 9u, 1u, 0u};
constexpr std::array<Shape, 4> Shapes{{Shape2D, {"2D array", 5u, 13u, 3u, 0u}, {"2D array from layer 1", 5u, 13u, 3u, 1u}, {"3D", 2u, 10u, 3u, 0u}}};

alignas(256) std::array<std::uint32_t, Threads * 4> Input{};
alignas(256) std::array<std::uint32_t, Threads * 4> Output{};
alignas(4096) std::array<std::uint8_t, 16384> Texels{};

alignas(256) std::array<std::uint32_t, 10> PckGather4h{
    0x34020084, 0xe0381000, 0x80000401, 0xbf8c3f70, 0xf1880f08, 0x00820804, 0xbf8c3f70, 0xe0781000,
    0x80010801, 0xbf810000,
};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::array<std::uint32_t, 8> TextureDescriptor(const Shape& shape, std::uint32_t format) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Texels.data()));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (format << 20u) | (((Width - 1u) & 3u) << 30u),
        ((Width - 1u) >> 2u) | ((Height - 1u) << 14u),
        IdentitySwizzle | (shape.type << 28u),
        (shape.layers - 1u) | (shape.baseArray << 16u), 0u, 0u, 0u,
    };
}

std::array<std::uint32_t, 4> SamplerDescriptor(const Clamps& clamps) {
    return {clamps.x | (clamps.y << 3u) | (clamps.z << 6u), 0u, 0u, clamps.border << 30u};
}

std::uint8_t TexelByte(std::uint32_t x, std::uint32_t y, std::uint32_t layer, std::uint32_t c) {
    return static_cast<std::uint8_t>(((layer * Height + y) * Width + x + 1u + c * 85u) & 0xffu);
}

void FillTexels(const Shape& shape, std::uint32_t format, std::uint32_t bytes) {
    Texels.fill(0);
    const auto descriptor = TextureDescriptor(shape, format);
    const auto surface = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(descriptor));
    const auto& mip = surface.mips.at(0);
    for (std::uint32_t layer = 0; layer < shape.layers; ++layer) {
        Require(surface.GuestOffset(layer, mip) + Height * mip.pitchBytes <= Texels.size(), "packed horizontal gather texels do not fit their buffer");
        for (std::uint32_t y = 0; y < Height; ++y) {
            for (std::uint32_t x = 0; x < Width; ++x) {
                auto* texel = Texels.data() + surface.GuestOffset(layer, mip) + static_cast<std::uint64_t>(y) * mip.pitchBytes + static_cast<std::uint64_t>(x) * bytes;
                for (std::uint32_t c = 0; c < bytes; ++c) texel[c] = TexelByte(x, y, layer, c);
            }
        }
    }
}

void FillInput(const Shape& shape) {
    constexpr std::array<float, 12> slices{0.0f, 0.4f, 0.5f, 0.6f, 1.0f, 1.49f, 1.5f, 2.5f, 3.5f, -0.6f, -1.0f, 9.0f};
    constexpr std::array<float, 12> depths{0.0f, 0.16f, 0.17f, 0.3333f, 0.34f, 0.5f, 0.66f, 0.67f, 0.99f, 1.0f, 1.5f, -0.1f};
    constexpr std::array<std::array<float, 2>, 16> edges{{
        {0.03125f, 0.0f}, {0.09375f, 0.25f}, {0.53125f, 0.5f}, {0.96875f, 0.75f},
        {-0.25f, -0.3f}, {1.5f, 0.99f}, {0.4f, 1.0f}, {0.2f, 2.0f},
        {0.3f, 0.6f}, {0.7f, 0.1f}, {0.0f, -1.0f}, {1.0f, 0.5f},
        {0.0625f, 0.0f}, {0.15f, 0.375f}, {0.85f, 0.875f}, {-3.0f, 0.2f},
    }};
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        float u = static_cast<float>(tid % Width) / static_cast<float>(Width);
        float v = static_cast<float>(tid % Height) / static_cast<float>(Height);
        if (tid >= Width) {
            u = edges[tid - Width][0];
            v = edges[tid - Width][1];
            if (tid % 2u == 1u && tid < Width + 4u) u = std::nextafter(u, -1.0f);
        }
        const float z = shape.dim == Shape2D.dim ? 0.0f : shape.type == 10u ? depths[tid % depths.size()] : slices[(tid * 5u) % slices.size()];
        Input[tid * 4u + 0u] = std::bit_cast<std::uint32_t>(u);
        Input[tid * 4u + 1u] = std::bit_cast<std::uint32_t>(v);
        Input[tid * 4u + 2u] = std::bit_cast<std::uint32_t>(z);
        Input[tid * 4u + 3u] = 0u;
    }
}

void FillBoundaryInput(const Shape& shape) {
    constexpr float Infinity = std::numeric_limits<float>::infinity();
    constexpr float NaN = std::numeric_limits<float>::quiet_NaN();
    constexpr std::array<float, 16> steps{0.0f, 1.0f, 2.0f, 0.5f, -1.0f, 3.0f, -0.5f, 1.5f, -2.0f, 4.0f, -4.0f, 6.0f, 65.0f, -65.0f, Infinity, -Infinity};
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto coordinate = [&](std::uint32_t step, float extent, float centre) {
            if (step == 32u) return NaN;
            const float base = steps[step % steps.size()];
            if (step < steps.size()) return (base + centre) / extent;
            return (base + centre) / extent - (0.4f / 256.0f) / extent;
        };
        const float depth = shape.type == 10u ? static_cast<float>(shape.layers) : 1.0f;
        Input[tid * 4u + 0u] = std::bit_cast<std::uint32_t>(coordinate(tid + 1u, static_cast<float>(Width), 0.5f));
        Input[tid * 4u + 1u] = std::bit_cast<std::uint32_t>(coordinate((tid * 5u + 3u) % 33u, static_cast<float>(Height), 0.0f));
        Input[tid * 4u + 2u] = std::bit_cast<std::uint32_t>(shape.dim == Shape2D.dim ? 0.0f : coordinate((tid * 7u + 1u) % 33u, depth, 0.0f));
        Input[tid * 4u + 3u] = 0u;
    }
}

std::int64_t Texel(float coordinate, std::uint32_t extent, double centre) {
    if (std::isnan(coordinate)) coordinate = 0.0f;
    const double bounded = std::clamp(static_cast<double>(coordinate), -4096.0, 4096.0);
    return static_cast<std::int64_t>(std::floor(std::nearbyint(bounded * extent * 256.0) / 256.0 - centre));
}

std::int64_t VolumeSlice(float z, std::uint32_t depth, std::uint32_t mode, bool& border) {
    const auto extent = static_cast<std::int64_t>(depth);
    const auto last = extent - 1;
    if (mode < 2u && std::isinf(z)) z = 0.0f;
    auto slice = Texel(z, depth, 0.0);
    if (mode == 0u) return (slice % extent + extent) % extent;
    if (mode == 1u) {
        const auto phase = (slice % (2 * extent) + 2 * extent) % (2 * extent);
        return phase < extent ? phase : 2 * extent - 1 - phase;
    }
    if ((mode & 1u) != 0u && slice < 0) slice = -1 - slice;
    border = border || (mode >= ClampBorder && (slice < 0 || slice > last));
    return std::clamp<std::int64_t>(slice, 0, last);
}

std::uint32_t Slice(const Shape& shape, float z, const Clamps& clamps, bool& border) {
    const auto last = static_cast<std::int32_t>(shape.layers) - 1;
    if (shape.type == 10u) return static_cast<std::uint32_t>(VolumeSlice(z, shape.layers, clamps.z, border));
    if (shape.layers == 1u) return 0u;
    const auto base = static_cast<std::int32_t>(shape.baseArray);
    const float layer = std::isnan(z) ? 0.0f : std::clamp(std::nearbyint(z), 0.0f, 100.0f);
    return static_cast<std::uint32_t>(std::clamp(base + static_cast<std::int32_t>(layer), base, last));
}

std::array<std::uint32_t, 4> Expected(const Shape& shape, std::uint32_t tid, std::uint32_t dmask, std::uint32_t bytes, const Clamps& clamps) {
    const float u = std::bit_cast<float>(Input[tid * 4u + 0u]);
    const float v = std::bit_cast<float>(Input[tid * 4u + 1u]);
    const float z = std::bit_cast<float>(Input[tid * 4u + 2u]);
    const auto anchor = Texel(u, Width, 0.5);
    const auto unclampedRow = Texel(v, Height, 0.0);
    const auto row = static_cast<std::uint32_t>(std::clamp<std::int64_t>(unclampedRow, 0, Height - 1u));
    bool border = clamps.y == ClampBorder && unclampedRow != row;
    const auto slice = Slice(shape, z, clamps, border);
    std::uint32_t stream[4] = {};
    for (std::uint32_t element = 0; element < 4u; ++element) {
        const auto unclampedColumn = anchor + static_cast<std::int64_t>(element) - 1;
        const auto column = static_cast<std::uint32_t>(std::clamp<std::int64_t>(unclampedColumn, 0, Width - 1u));
        if (border || (clamps.x == ClampBorder && unclampedColumn != column)) continue;
        for (std::uint32_t c = 0; c < bytes; ++c) {
            const auto bit = (element * bytes + c) * 8u;
            stream[bit / 32u] |= static_cast<std::uint32_t>(TexelByte(column, row, slice, c)) << (bit % 32u);
        }
    }
    std::array<std::uint32_t, 4> selected{};
    std::uint32_t next = 0;
    for (std::uint32_t bit = 0; bit < 4u; ++bit) {
        if (((dmask >> bit) & 1u) != 0u) selected[next++] = stream[bit];
    }
    return selected;
}

ShaderRecompiler::RecompileResult Compile(AgcDriver::VulkanDevice& device, const Shape& shape, std::span<const std::uint32_t> program, std::uint32_t format = Format8888UNorm, const Clamps& clamps = {}, const Shape* sampled = nullptr) {
    std::vector<std::uint32_t> userData(20, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(sizeof(Input)));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
    const auto texture = TextureDescriptor(shape, format);
    const auto sampler = SamplerDescriptor(clamps);
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    std::copy(texture.begin(), texture.end(), userData.begin() + 8);
    std::copy(sampler.begin(), sampler.end(), userData.begin() + 16);
    if (sampled != nullptr) {
        const auto second = TextureDescriptor(*sampled, format);
        userData.insert(userData.end(), second.begin(), second.end());
    }
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(program.data()), std::as_bytes(std::span<const std::uint32_t>(program))}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(program.data()), program, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

void RunGather4h(AgcDriver::VulkanDevice& device, const Shape& shape, std::uint32_t dmask, std::uint32_t format, std::uint32_t bytes, const Clamps& clamps = {}) {
    PckGather4h[4] = 0xf1880000u | (dmask << 8u) | (shape.dim << 3u);
    Output.fill(0xdeadbeefu);
    const auto result = Compile(device, shape, PckGather4h, format, clamps);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(PckGather4h.data()));
    device.WaitIdle();
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto expected = Expected(shape, tid, dmask, bytes, clamps);
        for (std::uint32_t component = 0; component < static_cast<std::uint32_t>(std::popcount(dmask)); ++component) {
            const std::uint32_t actual = Output[tid * 4u + component];
            Require(actual == expected[component], std::string("packed horizontal gather: ") + shape.name + " format " + std::to_string(format) + " dmask " + std::to_string(dmask) + " clamps " + std::to_string(clamps.x) + "/" + std::to_string(clamps.y) + "/" + std::to_string(clamps.z) + " border " + std::to_string(clamps.border) + " thread " + std::to_string(tid) + " register " + std::to_string(component) + " is " + Hex(actual) + ", expected " + Hex(expected[component]));
        }
    }
}

void RunClamps(AgcDriver::VulkanDevice& device, const Shape& shape) {
    std::vector<Clamps> modes{{ClampBorder, ClampBorder, ClampBorder, 1u}, {ClampBorder, ClampBorder, MirrorOnceBorder, 2u}};
    for (std::uint32_t mode = 0; mode < 8u; ++mode) {
        modes.push_back({mode, 2u, 2u, 0u});
        modes.push_back({2u, mode, 2u, 0u});
        if (shape.dim != Shape2D.dim) modes.push_back({2u, 2u, mode, 0u});
    }
    for (const auto& clamps : modes) {
        FillInput(shape);
        RunGather4h(device, shape, 0xfu, Format8888UNorm, 4u, clamps);
        FillBoundaryInput(shape);
        RunGather4h(device, shape, 0xfu, Format8888UNorm, 4u, clamps);
    }
    FillTexels(shape, Format8UNorm, 1u);
    RunGather4h(device, shape, 0x1u, Format8UNorm, 1u, {ClampBorder, ClampBorder, ClampBorder, 0u});
}

void RunBorderColorTables(AgcDriver::VulkanDevice& device, const Shape& shape) {
    constexpr std::uint32_t borderTable = 3u;
    const bool volume = shape.type == 10u;
    PckGather4h[4] = 0xf1880f00u | (shape.dim << 3u);
    for (const auto& [clamps, reads] : {std::pair{Clamps{2u, 2u, ClampBorder, borderTable}, volume}, std::pair{Clamps{2u, 2u, MirrorOnceBorder, borderTable}, volume}, std::pair{Clamps{2u, ClampBorder, 2u, borderTable}, true}, std::pair{Clamps{ClampBorder, 2u, 2u, borderTable}, true}, std::pair{Clamps{2u, 2u, 2u, borderTable}, false}}) {
        std::string refusal;
        try {
            static_cast<void>(Compile(device, shape, PckGather4h, Format8888UNorm, clamps));
        } catch (const std::exception& error) {
            refusal = error.what();
        }
        const bool refused = refusal.find("border color table") != std::string::npos;
        Require(refused == reads && (refused || refusal.empty()), std::string("packed horizontal gather: ") + shape.name + " clamps " + std::to_string(clamps.x) + "/" + std::to_string(clamps.y) + "/" + std::to_string(clamps.z) + " through a border color table " + (reads ? "compiled" : "was refused") + ": " + refusal);
    }
}

void RunBorderColorTableBesideVolumeSample(AgcDriver::VulkanDevice& device) {
    PckGather4h[4] = 0xf1880f00u | (Shape2D.dim << 3u);
    std::vector<std::uint32_t> program(PckGather4h.begin(), PckGather4h.end());
    const std::array<std::uint32_t, 2> volumeSample{0xf09c0110u, 0x00850b04u};
    program.insert(program.begin() + 6, volumeSample.begin(), volumeSample.end());
    static_cast<void>(Compile(device, Shape2D, program, Format8888UNorm, {2u, 2u, ClampBorder, 3u}, &Shapes.back()));
}

void RunGather8h(AgcDriver::VulkanDevice& device, std::uint32_t dmask) {
    std::vector<std::uint32_t> program(PckGather4h.begin(), PckGather4h.begin() + 4);
    program.insert(program.end(), {0x7e1002ffu, 0xdeadbeefu, 0x7e1202ffu, 0xdeadbeefu, 0x7e1402ffu, 0xdeadbeefu, 0x7e1602ffu, 0xdeadbeefu});
    program.push_back(0xf18c0008u | (dmask << 8u));
    program.push_back(PckGather4h[5]);
    program.push_back(PckGather4h[6]);
    program.push_back(PckGather4h[7]);
    program.push_back(PckGather4h[8]);
    program.push_back(PckGather4h[9]);
    Output.fill(0xdeadbeefu);
    const auto result = Compile(device, Shape2D, program);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(program.data()));
    device.WaitIdle();
    const std::uint32_t zeroed = static_cast<std::uint32_t>(std::popcount(dmask));
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        for (std::uint32_t component = 0; component < 4u; ++component) {
            const std::uint32_t actual = Output[tid * 4u + component];
            const std::uint32_t expected = component < zeroed ? 0u : 0xdeadbeefu;
            Require(actual == expected, std::string("packed horizontal gather 8h: dmask ") + std::to_string(dmask) + " thread " + std::to_string(tid) + " register " + std::to_string(component) + " is " + Hex(actual) + ", expected " + Hex(expected));
        }
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        for (const auto& shape : Shapes) {
            FillInput(shape);
            for (const auto [format, bytes] : {std::pair{Format8UNorm, 1u}, std::pair{Format88UNorm, 2u}, std::pair{Format8888UNorm, 4u}}) {
                FillTexels(shape, format, bytes);
                for (const std::uint32_t dmask : {0xfu, 0x1u, 0x5u, 0xau, 0x8u, 0x3u, 0x2u}) RunGather4h(*device, shape, dmask, format, bytes);
            }
            RunClamps(*device, shape);
            RunBorderColorTables(*device, shape);
        }
        RunBorderColorTableBesideVolumeSample(*device);
        FillTexels(Shape2D, Format8888UNorm, 4u);
        FillInput(Shape2D);
        for (const std::uint32_t dmask : {0xfu, 0x1u, 0x5u, 0xau, 0x8u}) RunGather8h(*device, dmask);
        std::puts("image packed horizontal gather tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}