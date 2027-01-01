#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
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
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 128;
constexpr std::uint32_t Words = 16;
constexpr std::uint32_t ResultWord = 4;
constexpr std::uint32_t Results = 12;
constexpr std::int32_t Width = 13;
constexpr std::int32_t Height = 7;
constexpr std::uint32_t StorageLevels = 4;
constexpr std::uint32_t Format8888UNorm = 56;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t Format32SInt = 21;
constexpr std::uint32_t Type1D = 8;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Type3D = 10;
constexpr std::uint32_t OneZeroOneZero = 0x041u;
alignas(256) std::array<std::uint32_t, Threads * Words> Buffer{};
alignas(256) std::array<std::uint8_t, 16384> SingleLevel{};
alignas(256) std::array<std::uint8_t, 16384> MultiLevel{};

alignas(256) constexpr std::array<std::uint32_t, 40> Code{
    0x34020086, 0xe0301000, 0x80000201, 0xe0301004, 0x80000301, 0xbf8c3f70, 0x7e0802ff, 0x402ccccd,
    0xf09c0f08, 0x00610802, 0xf0900f08, 0x00610c02, 0xf0800f08, 0x00611002, 0xbf8c3f70, 0xe0701010,
    0x80000801, 0xe0701014, 0x80000901, 0xe0701018, 0x80000a01, 0xe070101c, 0x80000b01, 0xe0701020,
    0x80000c01, 0xe0701024, 0x80000d01, 0xe0701028, 0x80000e01, 0xe070102c, 0x80000f01, 0xe0701030,
    0x80001001, 0xe0701034, 0x80001101, 0xe0701038, 0x80001201, 0xe070103c, 0x80001301, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 18> LevelZeroCode{
    0x34020086, 0xe0301000, 0x80000201, 0xe0301004, 0x80000301, 0xbf8c3f70, 0xf09c0f08, 0x00610802,
    0xbf8c3f70, 0xe0701010, 0x80000801, 0xe0701014, 0x80000901, 0xe0701018, 0x80000a01, 0xe070101c,
    0x80000b01, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 22> GradientCode{
    0x34020086, 0xe0301000, 0x80000601, 0xe0301004, 0x80000701, 0xbf8c3f70, 0x7e0402f6, 0x7e060280,
    0x7e080280, 0x7e0a02f6, 0xf0880f08, 0x00610802, 0xbf8c3f70, 0xe0701010, 0x80000801, 0xe0701014,
    0x80000901, 0xe0701018, 0x80000a01, 0xe070101c, 0x80000b01, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 45> OffsetCode{
    0x34020086, 0xe0301008, 0x80000201, 0xe0301000, 0x80000301, 0xe0301004, 0x80000401, 0xbf8c3f70,
    0x7e0a02ff, 0x402ccccd, 0x7e2802ff, 0x0000023d, 0xf0dc0f08, 0x00610802, 0xf0d00f08, 0x00610c02,
    0xf0dc0f0a, 0x00611014, 0x00000403, 0xbf8c3f70, 0xe0701010, 0x80000801, 0xe0701014, 0x80000901,
    0xe0701018, 0x80000a01, 0xe070101c, 0x80000b01, 0xe0701020, 0x80000c01, 0xe0701024, 0x80000d01,
    0xe0701028, 0x80000e01, 0xe070102c, 0x80000f01, 0xe0701030, 0x80001001, 0xe0701034, 0x80001101,
    0xe0701038, 0x80001201, 0xe070103c, 0x80001301, 0xbf810000,
};

alignas(256) constexpr auto ImplicitOffsetCode = [] {
    static_assert(OffsetCode[8] == 0x7e0a02ffu && OffsetCode[9] == 0x402ccccdu && OffsetCode[12] == 0xf0dc0f08u && OffsetCode[14] == 0xf0d00f08u && OffsetCode[15] == 0x00610c02u && OffsetCode[16] == 0xf0dc0f0au && OffsetCode[18] == 0x00000403u);
    std::array<std::uint32_t, OffsetCode.size() + 1u> code{};
    std::copy_n(OffsetCode.begin(), 14u, code.begin());
    code[12] = 0xf0c00f08u;
    code[14] = 0xf0d40f0au;
    code[15] = OffsetCode[15];
    code[16] = 0x00040305u;
    std::copy(OffsetCode.begin() + 16u, OffsetCode.end(), code.begin() + 17u);
    return code;
}();

alignas(256) constexpr auto ImplicitOnlyCode = [] {
    static_assert(LevelZeroCode[6] == 0xf09c0f08u);
    auto code = LevelZeroCode;
    code[6] = 0xf0800f08u;
    return code;
}();

enum class Offset { None, Lane, Constant };
constexpr std::int32_t ConstantOffsetU = -3;
constexpr std::int32_t ConstantOffsetV = 2;

struct Program {
    std::span<const std::uint32_t> code;
    std::array<const char*, 3> instructions;
    std::array<Offset, 3> offsets;
    std::size_t count = 3;
};

const Program Plain{Code, {"image_sample_lz", "image_sample_l 2.7", "image_sample"}, {Offset::None, Offset::None, Offset::None}};
const Program LevelZero{LevelZeroCode, {"image_sample_lz", "", ""}, {Offset::None, Offset::None, Offset::None}, 1};
const Program ImplicitOnly{ImplicitOnlyCode, {"image_sample", "", ""}, {Offset::None, Offset::None, Offset::None}, 1};
const Program Gradient{GradientCode, {"image_sample_d (4, 0, 0, 4)", "", ""}, {Offset::None, Offset::None, Offset::None}, 1};
const Program Offsets{OffsetCode, {"image_sample_lz_o", "image_sample_l_o 2.7", "image_sample_lz_o (-3, 2) NSA"}, {Offset::Lane, Offset::Lane, Offset::Constant}};
const Program ImplicitOffsets{ImplicitOffsetCode, {"image_sample_o", "image_sample_b_o 2.7 NSA", "image_sample_lz_o (-3, 2) NSA"}, {Offset::Lane, Offset::Lane, Offset::Constant}};

alignas(256) constexpr std::array<std::uint32_t, 34> ConstantCode{
    0x34020086, 0xe0301000, 0x80000201, 0xe0301004, 0x80000301, 0xbf8c3f70, 0xf09c0608, 0x00610802,
    0xf11c0208, 0x00610a02, 0xf11c0408, 0x00610e02, 0xbf8c3f70, 0xe0701010, 0x80000801, 0xe0701014,
    0x80000901, 0xe0701018, 0x80000a01, 0xe070101c, 0x80000b01, 0xe0701020, 0x80000c01, 0xe0701024,
    0x80000d01, 0xe0701028, 0x80000e01, 0xe070102c, 0x80000f01, 0xe0701030, 0x80001001, 0xe0701034,
    0x80001101, 0xbf810000,
};

struct SamplerCase {
    const char* name;
    std::array<std::uint32_t, 4> words;
    bool linear;
    bool atBaseLevel;
};

constexpr std::array<SamplerCase, 20> Samplers{{
    {"bilinear clamp-to-last-texel, point mips, MAX_LOD 0xfff", {0x00008092u, 0x00fff000u, 0x05500000u, 0u}, true, true},
    {"point clamp-to-last-texel, point mips", {0x00008092u, 0x00fff000u, 0x04000000u, 0u}, false, true},
    {"bilinear clamp-to-last-texel, linear mips, MIN_LOD 1, LOD bias 1.5", {0x00008092u, 0x00fff100u, 0x09500180u, 0u}, true, false},
    {"bilinear clamp-to-border, transparent black", {0x000080b6u, 0x00fff000u, 0x05500000u, 0u}, true, true},
    {"point clamp-to-border, no mips, transparent black", {0x000080b6u, 0u, 0u, 0u}, false, true},
    {"bilinear mirror on X and Y, point mips", {0x00008089u, 0x00fff000u, 0x05500000u, 0u}, true, true},
    {"point mirror-once on X, clamp-to-last-texel on Y", {0x00008093u, 0x00fff000u, 0x04000000u, 0u}, false, true},
    {"bilinear clamp-to-last-texel on X, mirror-once on Y", {0x0000809au, 0x00fff000u, 0x05500000u, 0u}, true, true},
    {"bilinear mirror-once-border on X and Y, opaque white", {0x000080bfu, 0x00fff000u, 0x05500000u, 0x80000000u}, true, true},
    {"point mirror-once-border on X, clamp-to-last-texel on Y, opaque black", {0x00008097u, 0x00fff000u, 0x04000000u, 0x40000000u}, false, true},
    {"bilinear clamp-to-border on X, mirror-once-border on Y, transparent black", {0x000080beu, 0x00fff000u, 0x05500000u, 0u}, true, true},
    {"point mirror on X, mirror-once-border on Y, opaque white", {0x000080b9u, 0x00fff000u, 0x04000000u, 0x80000000u}, false, true},
    {"bilinear clamp-half-border on X and Y, opaque white", {0x000080a4u, 0x00fff000u, 0x05500000u, 0x80000000u}, true, true},
    {"point clamp-half-border on X, mirror-once-half-border on Y, opaque white", {0x000080acu, 0x00fff000u, 0x04000000u, 0x80000000u}, false, true},
    {"bilinear mirror-once-half-border on X, clamp-half-border on Y, transparent black", {0x000080a5u, 0x00fff000u, 0x05500000u, 0u}, true, true},
    {"point mirror-once-half-border on X, clamp-half-border on Y, opaque black", {0x000080a5u, 0x00fff000u, 0x04000000u, 0x40000000u}, false, true},
    {"bilinear mirror on X, mirror-once-half-border on Y, opaque black", {0x000080a9u, 0x00fff000u, 0x05500000u, 0x40000000u}, true, true},
    {"point magnification, bilinear minification, clamp-half-border on X and Y, opaque white", {0x000080a4u, 0x00fff000u, 0x04400000u, 0x80000000u}, false, true},
    {"point magnification, bilinear minification, point mips, MIN_LOD 1/256, clamp-half-border on X and Y, opaque white", {0x000080a4u, 0x00fff001u, 0x04400000u, 0x80000000u}, true, false},
    {"bilinear magnification, point minification, no mips, MIN_LOD 1, clamp-half-border on X and Y, opaque white", {0x000080a4u, 0x00fff100u, 0x00100000u, 0x80000000u}, false, true},
}};

struct Coordinate {
    float u;
    float v;
    std::int32_t du = 0;
    std::int32_t dv = 0;
};

std::int32_t LevelWidth(std::uint32_t level) {
    return std::max(Width >> level, 1);
}

std::int32_t LevelHeight(std::uint32_t level) {
    return std::max(Height >> level, 1);
}

std::vector<Coordinate> Coordinates(std::uint32_t level) {
    const auto width = LevelWidth(level);
    const auto height = LevelHeight(level);
    std::vector<float> us;
    for (std::int32_t k = 0; k < width; ++k) {
        for (const float fraction : {0.5f, 0.0f, 0.25f, 0.75f}) us.push_back(static_cast<float>(k) + fraction);
    }
    for (const float edge : {-1.0f, -0.5f, static_cast<float>(width), static_cast<float>(width + 1), static_cast<float>(width) - 0.25f, -0.25f, -0.75f, -2.0f, -3.25f, -static_cast<float>(width) + 0.5f, -static_cast<float>(width) - 1.5f}) us.push_back(edge);
    constexpr std::array<float, 3> fractions{0.5f, 0.0f, 0.75f};
    std::vector<Coordinate> result;
    for (std::size_t index = 0; index < us.size(); ++index) {
        for (std::size_t fraction = 0; fraction < fractions.size(); ++fraction) {
            result.push_back({us[index], static_cast<float>((index * fractions.size() + fraction) % height) + fractions[fraction]});
        }
    }
    for (std::int32_t x = 0; x < width; ++x) {
        const float v = static_cast<float>(x % height) + 0.5f;
        result.push_back({static_cast<float>(x) - 1.0f, v});
        result.push_back({static_cast<float>(x) + 2.0f, v});
        result.push_back({static_cast<float>(x) + 0.5f, -v});
        result.push_back({-static_cast<float>(x) - 0.25f, -1.0f - v});
    }
    return result;
}

std::vector<Coordinate> OffsetCoordinates() {
    constexpr std::array<std::int32_t, 7> us{-32, -5, -1, 0, 1, 3, 31};
    constexpr std::array<std::int32_t, 6> vs{-2, -1, 0, 2, -32, 31};
    auto result = Coordinates(0u);
    for (std::size_t index = 0; index < result.size(); ++index) {
        result[index].du = us[index % us.size()];
        result[index].dv = vs[index % vs.size()];
    }
    return result;
}

std::array<double, 4> TexelOf(std::uint32_t level, std::int32_t x, std::int32_t y) {
    if (level == 1u) return {240.0 * ((x + y + 1) & 1), 32.0 * y + 48.0, 16.0 * x + 40.0, 200.0};
    if (level == 2u) return {16.0 * x + 80.0, 32.0 * y + 144.0, 8.0 * x + 8.0 * y + 48.0, 176.0};
    if (level >= 3u) return {8.0 * x + 120.0, 32.0 * y + 200.0, 16.0 * x + 16.0 * y + 96.0, 160.0};
    return {240.0 * ((x + y) & 1), 16.0 * x + 16.0, 32.0 * y + 32.0, 240.0};
}

void FillTexture(std::span<std::uint8_t> texels, std::uint32_t levels) {
    const auto mips = AgcDriver::Graphics::ComputeMipLayout(AgcDriver::Graphics::TextureTileMode::kLinear, Format8888UNorm, Width, Height, levels);
    Require(AgcDriver::Graphics::ComputeSurfaceSize(mips, 1) <= texels.size(), "image sample unnormalized: the mip chain does not fit the texel storage");
    std::fill(texels.begin(), texels.end(), std::uint8_t{0xeeu});
    for (std::uint32_t level = 0; level < levels; ++level) {
        const auto& mip = mips[level];
        for (std::uint32_t y = 0; y < mip.height; ++y) {
            for (std::uint32_t x = 0; x < mip.width; ++x) {
                auto* texel = &texels[mip.tiledOffset + static_cast<std::uint64_t>(y) * mip.pitchBytes + x * 4u];
                const auto value = TexelOf(level, static_cast<std::int32_t>(x), static_cast<std::int32_t>(y));
                for (std::uint32_t component = 0; component < 4u; ++component) {
                    texel[component] = static_cast<std::uint8_t>(value[component]);
                }
            }
        }
    }
}

std::string Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08x", value);
    return text;
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::array<std::uint32_t, 8> TextureDescriptor(const void* data, std::uint32_t lastLevel, std::uint32_t maxMip) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format8888UNorm << 20u) | ((static_cast<std::uint32_t>(Width - 1) & 3u) << 30u),
        (static_cast<std::uint32_t>(Width - 1) >> 2u) | (static_cast<std::uint32_t>(Height - 1) << 14u),
        0xfacu | (lastLevel << 16u) | (Type2D << 28u),
        0u,
        maxMip << 4u,
        0u,
        0u,
    };
}

using Samples = std::vector<std::array<std::uint32_t, Results>>;
std::uint32_t ShaderRuns = 0;

Samples Run(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target, const Program& program, const std::array<std::uint32_t, 8>& texture, const std::array<std::uint32_t, 4>& sampler, const std::vector<Coordinate>& coordinates) {
    ++ShaderRuns;
    Samples samples;
    std::vector<std::uint32_t> userData(16, 0u);
    const auto buffer = BufferDescriptor(Buffer.data(), static_cast<std::uint32_t>(Buffer.size() * 4u));
    std::copy(buffer.begin(), buffer.end(), userData.begin());
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    std::copy(sampler.begin(), sampler.end(), userData.begin() + 12);
    const auto code = program.code;
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    for (std::size_t first = 0; first < coordinates.size(); first += Threads) {
        Buffer.fill(0xdeadbeefu);
        for (std::uint32_t lane = 0; lane < Threads; ++lane) {
            const auto coordinate = first + lane < coordinates.size() ? coordinates[first + lane] : Coordinate{0.5f, 0.5f};
            Buffer[lane * Words] = std::bit_cast<std::uint32_t>(coordinate.u);
            Buffer[lane * Words + 1u] = std::bit_cast<std::uint32_t>(coordinate.v);
            Buffer[lane * Words + 2u] = 0xffffc0c0u | (static_cast<std::uint32_t>(coordinate.du) & 0x3fu) | ((static_cast<std::uint32_t>(coordinate.dv) & 0x3fu) << 8u);
        }
        device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        device.WaitIdle();
        for (std::uint32_t lane = 0; lane < Threads && first + lane < coordinates.size(); ++lane) {
            std::array<std::uint32_t, Results> values{};
            std::copy_n(&Buffer[lane * Words + ResultWord], Results, values.begin());
            samples.push_back(values);
        }
    }
    return samples;
}

std::uint32_t ClampMode(const SamplerCase& sampler, std::uint32_t axis) {
    return (sampler.words[0] >> (axis * 3u)) & 7u;
}

std::array<double, 4> BorderColor(const SamplerCase& sampler) {
    switch (sampler.words[3] >> 30u) {
        case 1u: return {0.0, 0.0, 0.0, 255.0};
        case 2u: return {255.0, 255.0, 255.0, 255.0};
        default: return {0.0, 0.0, 0.0, 0.0};
    }
}

std::array<double, 4> Fetch(const SamplerCase& sampler, std::uint32_t level, std::int32_t x, std::int32_t y) {
    const std::array<std::int32_t, 2> sizes{LevelWidth(level), LevelHeight(level)};
    std::array<std::int32_t, 2> texel{x, y};
    for (std::uint32_t axis = 0; axis < 2u; ++axis) {
        const auto clamp = ClampMode(sampler, axis);
        if (clamp % 2u == 1u && texel[axis] < 0) texel[axis] = -texel[axis] - 1;
        if ((clamp >= 6u || (clamp >= 4u && sampler.linear)) && (texel[axis] < 0 || texel[axis] >= sizes[axis])) return BorderColor(sampler);
        texel[axis] = std::clamp(texel[axis], 0, sizes[axis] - 1);
    }
    return TexelOf(level, texel[0], texel[1]);
}

double HalfBorderCoordinate(const SamplerCase& sampler, std::uint32_t axis, double value, std::int32_t size) {
    const auto clamp = ClampMode(sampler, axis);
    if (!sampler.linear || (clamp != 4u && clamp != 5u)) return value;
    return std::clamp(value, clamp == 5u ? -static_cast<double>(size) : 0.0, static_cast<double>(size));
}

std::array<double, 4> Reference(const SamplerCase& sampler, std::uint32_t level, const Coordinate& coordinate) {
    if (!sampler.linear) return Fetch(sampler, level, static_cast<std::int32_t>(std::floor(coordinate.u)), static_cast<std::int32_t>(std::floor(coordinate.v)));
    const double u = HalfBorderCoordinate(sampler, 0u, coordinate.u, LevelWidth(level)) - 0.5;
    const double v = HalfBorderCoordinate(sampler, 1u, coordinate.v, LevelHeight(level)) - 0.5;
    const auto i = static_cast<std::int32_t>(std::floor(u));
    const auto j = static_cast<std::int32_t>(std::floor(v));
    const double alpha = u - i;
    const double beta = v - j;
    std::array<double, 4> result{};
    for (std::uint32_t component = 0; component < 4u; ++component) {
        result[component] = (1.0 - alpha) * (1.0 - beta) * Fetch(sampler, level, i, j)[component] + alpha * (1.0 - beta) * Fetch(sampler, level, i + 1, j)[component]
            + (1.0 - alpha) * beta * Fetch(sampler, level, i, j + 1)[component] + alpha * beta * Fetch(sampler, level, i + 1, j + 1)[component];
    }
    return result;
}

bool ScaledUnnormalized(const std::array<std::uint32_t, 4>& words) {
    const auto mirrors = [](std::uint32_t clamp) { return clamp == 1u || clamp == 3u || clamp == 5u || clamp == 7u; };
    return !mirrors(words[0] & 7u) && !mirrors((words[0] >> 3u) & 7u) && (words[2] & 0x3fffu) == 0u && ((words[2] >> 26u) & 3u) == 1u && ((words[2] >> 20u) & 3u) == ((words[2] >> 22u) & 3u) && ((words[2] >> 20u) & 3u) <= 1u && ((words[0] >> 29u) & 3u) == 0u;
}

void Check(const Program& program, const SamplerCase& sampler, const std::array<std::uint32_t, 3>& levels, const char* image, const std::vector<Coordinate>& coordinates, const Samples& samples) {
    Require(samples.size() == coordinates.size(), "image sample unnormalized: a dispatch lost samples");
    const double tolerance = sampler.linear ? 0.5 : 0.25;
    for (std::size_t index = 0; index < coordinates.size(); ++index) {
        const auto& coordinate = coordinates[index];
        for (std::uint32_t instruction = 0; instruction < program.count; ++instruction) {
            const auto offset = program.offsets[instruction];
            const std::int32_t du = offset == Offset::Lane ? coordinate.du : offset == Offset::Constant ? ConstantOffsetU : 0;
            const std::int32_t dv = offset == Offset::Lane ? coordinate.dv : offset == Offset::Constant ? ConstantOffsetV : 0;
            const auto expected = Reference(sampler, levels[instruction], {coordinate.u + static_cast<float>(du), coordinate.v + static_cast<float>(dv)});
            for (std::uint32_t component = 0; component < 4u; ++component) {
                const double value = static_cast<double>(std::bit_cast<float>(samples[index][instruction * 4u + component])) * 255.0;
                Require(std::fabs(value - expected[component]) <= tolerance, std::string(program.instructions[instruction]) + ", " + sampler.name + ", " + image + ": (" + std::to_string(coordinate.u) + ", " + std::to_string(coordinate.v) + ") offset (" + std::to_string(du) + ", " + std::to_string(dv) + ") component " + std::to_string(component) + " is " + std::to_string(value) + ", expected " + std::to_string(expected[component]));
            }
        }
    }
}

void ExpectFailure(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target, const Program& program, const std::array<std::uint32_t, 8>& texture, const std::array<std::uint32_t, 4>& sampler, std::string_view reason, const char* what) {
    const std::vector<Coordinate> one{{0.5f, 0.5f}};
    try {
        static_cast<void>(Run(device, target, program, texture, sampler, one));
    } catch (const std::exception& error) {
        Require(std::string_view(error.what()).find(reason) != std::string_view::npos, std::string(what) + ": unexpected error: " + error.what());
        return;
    }
    throw std::runtime_error(std::string(what) + " was accepted");
}

}

int main(int argc, char** argv) {
    try {
        bool forced = false;
        std::string_view coverage = "anisotropic";
        std::uint32_t part = 1u;
        std::uint32_t parts = 1u;
        bool selected = false;
        bool implicitComputedOffset = false;
        const bool mc = argc > 1 && std::string_view(argv[1]) == "--mc";
        for (int index = 1; !mc && index < argc; ++index) {
            const std::string_view argument(argv[index]);
            if (argument == "--without-compute-derivatives") {
                forced = true;
            } else if (argument.starts_with("--part=")) {
                char rest = 0;
                Require(std::sscanf(argv[index], "--part=%u/%u%c", &part, &parts, &rest) == 2 && part >= 1u && part <= parts, "image sample unnormalized: invalid part");
            } else {
                Require(!selected, "image sample unnormalized: multiple coverage modes");
                selected = true;
                if (argument == "--implicit-computed-offset") implicitComputedOffset = true;
                else if (argument == "--bilinear") coverage = "bilinear";
                else if (argument == "--point") coverage = "point";
                else if (argument == "--mirrored") coverage = "mirrored";
                else if (argument == "--descriptor-controls") coverage = "descriptor-controls";
                else if (argument == "--anisotropic") coverage = "anisotropic";
                else Require(false, "image sample unnormalized: unexpected argument");
            }
        }
        std::uint32_t cases = 0;
        std::uint32_t ran = 0;
        const auto take = [&] {
            const bool mine = cases++ % parts == part - 1u;
            ran += mine ? 1u : 0u;
            return mine;
        };
        const auto finish = [&](std::string_view name) {
            Require(ran != 0u, "image sample unnormalized: the part has no cases");
            std::printf("image sample unnormalized %.*s part %u/%u passed: %u of %u cases, %u shader runs\n", static_cast<int>(name.size()), name.data(), part, parts, ran, cases, ShaderRuns);
            return 0;
        };
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        auto target = device->Target();
        std::vector<std::uint32_t> capabilities(target.supportedCapabilities.begin(), target.supportedCapabilities.end());
        std::vector<std::string_view> extensions(target.supportedExtensions.begin(), target.supportedExtensions.end());
        if (forced) {
            std::erase(capabilities, static_cast<std::uint32_t>(spv::CapabilityComputeDerivativeGroupLinearKHR));
            std::erase(extensions, std::string_view("SPV_KHR_compute_shader_derivatives"));
            std::erase(extensions, std::string_view("SPV_NV_compute_shader_derivatives"));
        }
        target.supportedCapabilities = capabilities;
        target.supportedExtensions = extensions;
        if (mc) {
            Require(argc >= 5 && argc <= 7, "invalid MC test arguments");
            const auto clamp = static_cast<std::uint32_t>(std::stoul(argv[2]));
            const bool oneD = argc >= 6 && std::string_view(argv[5]) == "1d";
            Require(argc == 5 || oneD || std::string_view(argv[5]) == "2d", "invalid MC image dimension");
            const std::string_view filter(argv[3]);
            const bool minified = filter == "min-point" || filter == "min-linear";
            const bool linear = filter == "linear" || filter == "min-linear";
            const bool trunc = std::string_view(argv[4]) == "1";
            const auto reduction = argc == 7 ? static_cast<std::uint32_t>(std::stoul(argv[6])) : 0u;
            Require(reduction <= 2u, "invalid MC reduction mode");
            Require((clamp <= 3u || clamp == 6u) && (linear || minified || filter == "point") && (trunc || std::string_view(argv[4]) == "0"), "invalid MC test mode");
            alignas(256) std::array<std::uint8_t, 16384> texels{};
            for (std::uint32_t y = 0; y < 4u; ++y) {
                for (std::uint32_t x = 0; x < 64u; ++x) {
                    const auto offset = (y * 64u + x) * 4u;
                    texels[offset] = static_cast<std::uint8_t>(x * 4u);
                    texels[offset + 1u] = static_cast<std::uint8_t>(y * 80u);
                    texels[offset + 2u] = static_cast<std::uint8_t>(((x * 37u + y * 53u + 11u) & 63u) * 4u);
                    texels[offset + 3u] = 252u;
                }
            }
            const auto address = reinterpret_cast<std::uintptr_t>(texels.data());
            std::array<std::uint32_t, 8> texture{static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (56u << 20u) | (3u << 30u), 15u | (3u << 14u), 0xfacu | (9u << 28u), 0u, 0u, 0u, 0u};
            const std::array<std::uint32_t, 4> sampler{clamp | (clamp << 3u) | (2u << 6u) | (1u << 15u) | (1u << 19u) | (trunc ? 1u << 27u : 0u) | (reduction << 29u), minified ? 0x100100u : 0u, minified ? (linear ? 0x400000u : 0x100000u) : linear ? 0x500000u : 0u, 0u};
            constexpr std::array<float, 8> xs{-0.25f, 0.5f - 1.0f / 1024.0f, 0.5f, 1.0f - 1.0f / 65536.0f, 1.0f + 1.0f / 512.0f, 31.75f, 63.75f, 64.25f};
            constexpr std::array<float, 8> ys{-0.25f, 0.5f - 1.0f / 1024.0f, 0.5f, 1.0f - 1.0f / 65536.0f, 1.0f + 1.0f / 512.0f, 2.75f, 3.75f, 4.25f};
            std::vector<Coordinate> coordinates;
            for (const auto x : xs) for (const auto y : ys) coordinates.push_back({x, y});
            constexpr std::array<float, 8> mirrorXs{-64.25f, -1.0f - 1.0f / 65536.0f, -1.0f, -1.0f + 1.0f / 65536.0f, -0.5f, -1.0f / 512.0f, 0.5f, 64.25f};
            constexpr std::array<float, 8> mirrorYs{-4.25f, -1.0f - 1.0f / 65536.0f, -1.0f, -1.0f + 1.0f / 65536.0f, -0.5f, -1.0f / 512.0f, 0.5f, 4.25f};
            for (const auto x : mirrorXs) for (const auto y : mirrorYs) coordinates.push_back({x, y});
            constexpr std::array<float, 4> precisionBoundaries{1.0f - 3.0f / 1024.0f, 0.5f - 3.0f / 1024.0f, 1.0f - 3.0f / 2048.0f, 0.5f - 3.0f / 2048.0f};
            for (const auto value : precisionBoundaries) coordinates.push_back({value, value});
            constexpr std::array<float, 8> centerXs{0.5f, 1.5f, 2.5f, 5.5f, 6.5f, 7.5f, 8.5f, 63.5f};
            constexpr std::array<float, 8> centerYs{0.5f, 1.5f, 2.5f, 3.5f, -0.5f, -1.5f, -2.5f, 4.5f};
            for (const auto x : centerXs) for (const auto y : centerYs) coordinates.push_back({x, y});
            constexpr std::array<float, 8> transitionXs{6.25f, 6.5f - 1.0f / 65536.0f, 6.5f, 6.5f + 1.0f / 65536.0f, 6.75f, 7.25f, 7.5f, 7.75f};
            constexpr std::array<float, 8> transitionYs{0.25f, 0.5f - 1.0f / 65536.0f, 0.5f, 0.5f + 1.0f / 65536.0f, 0.75f, 1.25f, 1.5f, 1.75f};
            for (const auto x : transitionXs) for (const auto y : transitionYs) coordinates.push_back({x, y});
            auto program = LevelZero;
            alignas(256) std::array<std::uint32_t, 18> oneDCode = LevelZeroCode;
            if (oneD) {
                texture[2] = 15u;
                texture[3] = 0xfacu | (8u << 28u);
                oneDCode[6] &= ~0x38u;
                program.code = oneDCode;
            }
            const auto samples = Run(*device, target, program, texture, sampler, coordinates);
            const auto quantize = [&](double value) {
                const auto scaled = value * 256.0;
                const auto down = std::floor(scaled);
                const auto fraction = scaled - down;
                const auto rounded = down + (fraction > 0.5 || (fraction == 0.5 && std::fmod(down, 2.0) != 0.0) ? 1.0 : 0.0);
                const auto fixed = (trunc ? down : rounded) / 256.0;
                return linear ? std::floor(fixed * 2.0) / 2.0 : fixed;
            };
            const auto fetch = [&](double x, double y, std::uint32_t component) {
                if (clamp == 1u || clamp == 3u) {
                    if (x < 0.0) x = -x - 1.0;
                    if (y < 0.0) y = -y - 1.0;
                }
                if (clamp == 6u && (x < 0.0 || x >= 64.0 || y < 0.0 || y >= 4.0)) return 0.0;
                const auto i = static_cast<std::uint32_t>(std::clamp(x, 0.0, 63.0));
                const auto j = static_cast<std::uint32_t>(std::clamp(y, 0.0, 3.0));
                return static_cast<double>(texels[(j * 64u + i) * 4u + component]) / 255.0;
            };
            Require(samples.size() == coordinates.size(), "MC sample dispatch lost coordinates");
            for (std::size_t lane = 0; lane < coordinates.size(); ++lane) {
                const auto x = quantize(coordinates[lane].u) - (linear ? 0.5 : 0.0);
                const auto y = oneD ? 0.0 : quantize(coordinates[lane].v) - (linear ? 0.5 : 0.0);
                const auto i = std::floor(x), j = std::floor(y);
                const auto a = linear ? x - i : 0.0, b = linear && !oneD ? y - j : 0.0;
                for (std::uint32_t component = 0; component < 4u; ++component) {
                    const std::array<double, 4> values{fetch(i, j, component), fetch(i + 1.0, j, component), fetch(i, j + 1.0, component), fetch(i + 1.0, j + 1.0, component)};
                    const std::array<double, 4> weights{(1.0 - a) * (1.0 - b), a * (1.0 - b), (1.0 - a) * b, a * b};
                    auto expected = 0.0;
                    for (std::size_t tap = 0; tap < values.size(); ++tap) expected += values[tap] * weights[tap];
                    if (reduction != 0u) {
                        expected = values[0];
                        for (std::size_t tap = 1; tap < values.size(); ++tap) {
                            if (weights[tap] > 0.0) expected = reduction == 1u ? std::min(expected, values[tap]) : std::max(expected, values[tap]);
                        }
                    }
                    const auto actual = std::bit_cast<float>(samples[lane][component]);
                    Require(std::isfinite(actual) && std::fabs(static_cast<double>(actual) - expected) <= 1e-4, "MC sampler differs from the native gfx1032 model at lane " + std::to_string(lane) + " component " + std::to_string(component) + ": got " + std::to_string(actual) + ", expected " + std::to_string(expected));
                }
            }
            std::cout << "MC_COORD_TRUNC oracle model passed " << coordinates.size() << " coordinate pairs\n";
            return 0;
        }
        FillTexture(SingleLevel, 1);
        if (implicitComputedOffset) {
            target.nonConstantImageOffsets = false;
            const auto texture = TextureDescriptor(SingleLevel.data(), 0u, 0u);
            const auto coordinates = OffsetCoordinates();
            for (const auto& sampler : Samplers) {
                if (!take()) continue;
                Check(ImplicitOffsets, sampler, {0u}, "1-level image without native computed offsets", coordinates, Run(*device, target, ImplicitOffsets, texture, sampler.words, coordinates));
            }
            return finish("implicit-computed-offset");
        }
        FillTexture(MultiLevel, StorageLevels);
        const auto coordinates = Coordinates(0u);
        const auto levelOneCoordinates = Coordinates(1u);
        const auto single = TextureDescriptor(SingleLevel.data(), 0u, 0u);
        const auto multi = TextureDescriptor(MultiLevel.data(), 0u, StorageLevels - 1u);
        const auto chain = TextureDescriptor(MultiLevel.data(), StorageLevels - 1u, StorageLevels - 1u);
        auto fromLevelOne = chain;
        fromLevelOne[3] |= 1u << 12u;
        const bool driverSamplesUnnormalizedAboveMipZero = device->DeviceName().find("llvmpipe") == std::string::npos;
        const auto offsetCoordinates = OffsetCoordinates();
        if (coverage != "descriptor-controls" && coverage != "anisotropic") for (const auto& sampler : Samplers) {
            const bool mirrored = ((ClampMode(sampler, 0u) | ClampMode(sampler, 1u)) & 1u) != 0u;
            if (coverage == "mirrored" ? !mirrored : mirrored || sampler.linear != (coverage == "bilinear")) continue;
            if (!take()) continue;
            const auto singleSamples = Run(*device, target, Plain, single, sampler.words, coordinates);
            Check(Plain, sampler, {0u}, "1-level image", coordinates, singleSamples);
            const auto multiSamples = Run(*device, target, Plain, multi, sampler.words, coordinates);
            Check(Plain, sampler, {0u}, "first level of a 4-level image", coordinates, multiSamples);
            Require(multiSamples == singleSamples, std::string(sampler.name) + ": the first level of a 4-level image does not sample like a 1-level image");
            if (ScaledUnnormalized(sampler.words)) {
                Check(Plain, sampler, {0u, 3u, 0u}, "4-level view through a point-mip S#", coordinates, Run(*device, target, Plain, chain, sampler.words, coordinates));
                auto lodOneCode = std::vector<std::uint32_t>(Plain.code.begin(), Plain.code.end());
                lodOneCode[7] = std::bit_cast<std::uint32_t>(1.0f);
                const Program lodOne{lodOneCode, {"image_sample_lz", "image_sample_l 1.0", "image_sample"}, Plain.offsets};
                Check(lodOne, sampler, {0u, 1u, 0u}, "4-level view through a point-mip S# at LOD 1", levelOneCoordinates, Run(*device, target, lodOne, chain, sampler.words, levelOneCoordinates));
                Check(ImplicitOnly, sampler, {0u}, "4-level view read only by image_sample", coordinates, Run(*device, target, ImplicitOnly, chain, sampler.words, coordinates));
                Check(ImplicitOffsets, sampler, {0u, 0u, 0u}, "4-level view read by image_sample_o", offsetCoordinates, Run(*device, target, ImplicitOffsets, chain, sampler.words, offsetCoordinates));
            }
            Check(Offsets, sampler, {0u}, "1-level image", offsetCoordinates, Run(*device, target, Offsets, single, sampler.words, offsetCoordinates));
            Check(Gradient, sampler, {0u}, "1-level image", coordinates, Run(*device, target, Gradient, single, sampler.words, coordinates));
            Check(Gradient, sampler, {0u}, "first level of a 4-level image", coordinates, Run(*device, target, Gradient, multi, sampler.words, coordinates));
            if (!sampler.atBaseLevel) continue;
            const auto levelZeroSingle = Run(*device, target, LevelZero, single, sampler.words, coordinates);
            const auto levelZeroChain = Run(*device, target, LevelZero, chain, sampler.words, coordinates);
            Check(LevelZero, sampler, {0u}, "4-level view", coordinates, levelZeroChain);
            Require(levelZeroChain == levelZeroSingle, std::string(sampler.name) + ": a 4-level view read by image_sample_lz does not sample its base level like a 1-level image");
            if (driverSamplesUnnormalizedAboveMipZero) Check(LevelZero, sampler, {1u}, "3-level view starting at mip 1", levelOneCoordinates, Run(*device, target, LevelZero, fromLevelOne, sampler.words, levelOneCoordinates));
        }
        constexpr std::array<SamplerCase, 6> AnisotropicSamplers{{
            {"16x anisotropic linear clamp-to-last-texel, point mips", {0x00008892u, 0x00fff000u, 0x05f00000u, 0u}, true, true},
            {"4x anisotropic linear mirror on X and Y, point mips", {0x00008489u, 0x00fff000u, 0x05f00000u, 0u}, true, true},
            {"2x anisotropic linear clamp-to-border, transparent black", {0x000082b6u, 0x00fff000u, 0x05f00000u, 0u}, true, true},
            {"16x anisotropic point clamp-to-last-texel, point mips", {0x00008892u, 0x00fff000u, 0x04a00000u, 0u}, false, true},
            {"4x anisotropic point mirror on X and Y, point mips", {0x00008489u, 0x00fff000u, 0x04a00000u, 0u}, false, true},
            {"2x anisotropic point clamp-to-border, transparent black", {0x000082b6u, 0x00fff000u, 0x04a00000u, 0u}, false, true},
        }};
        if (coverage == "anisotropic") for (const auto& sampler : AnisotropicSamplers) {
            if (!take()) continue;
            Check(LevelZero, sampler, {0u}, "1-level image", coordinates, Run(*device, target, LevelZero, single, sampler.words, coordinates));
            Check(LevelZero, sampler, {0u}, "4-level view", coordinates, Run(*device, target, LevelZero, chain, sampler.words, coordinates));
            Check(Offsets, sampler, {0u}, "1-level image", offsetCoordinates, Run(*device, target, Offsets, single, sampler.words, offsetCoordinates));
        }
        if (coverage == "descriptor-controls") {
            if (take()) Check(Plain, Samplers[0], {0u, 2u, 0u}, "3-level view read by a selected LOD", coordinates, Run(*device, target, Plain, TextureDescriptor(MultiLevel.data(), 2u, StorageLevels - 1u), Samplers[0].words, coordinates));
            if (take()) Check(Plain, Samplers[0], {0u, 3u, 0u}, "4-level view read by image_sample_l and image_sample", coordinates, Run(*device, target, Plain, chain, Samplers[0].words, coordinates));
            if (take()) Check(Offsets, Samplers[0], {0u, 3u, 0u}, "4-level view read with texel offsets", offsetCoordinates, Run(*device, target, Offsets, chain, Samplers[0].words, offsetCoordinates));
            for (const auto& entry : std::initializer_list<std::pair<float, std::uint32_t>>{{0.49f, 0u}, {0.5f, 1u}, {1.5f, 2u}, {2.7f, 3u}}) {
                if (!take()) continue;
                auto code = std::vector<std::uint32_t>(Plain.code.begin(), Plain.code.end());
                code[7] = std::bit_cast<std::uint32_t>(entry.first);
                const Program program{code, {"image_sample_lz", "image_sample_l (fractional)", "image_sample"}, Plain.offsets};
                Check(program, Samplers[0], {0u, entry.second, 0u}, "4-level view read by a fractional LOD", coordinates, Run(*device, target, program, chain, Samplers[0].words, coordinates));
            }
            auto maxLodWords = Samplers[0].words;
            maxLodWords[1] = 0x00100000u;
            if (take()) Check(Plain, Samplers[0], {0u, 1u, 0u}, "4-level view read by a LOD clamped by MAX_LOD", coordinates, Run(*device, target, Plain, chain, maxLodWords, coordinates));
            if (take()) ExpectFailure(*device, target, Plain, fromLevelOne, Samplers[0].words, "single-level", "a view starting at mip 1 read by image_sample_l and image_sample");
            if (take()) ExpectFailure(*device, target, Gradient, chain, Samplers[0].words, "single-level", "a 4-level view read by image_sample_d");
            if (take()) ExpectFailure(*device, target, Plain, chain, Samplers[2].words, "single-level", "a 4-level view through an S# with linear mip filtering");
            if (take()) Check(Plain, Samplers[4], {0u, 0u, 0u}, "4-level view through an S# without mip filtering", coordinates, Run(*device, target, Plain, chain, Samplers[4].words, coordinates));
            if (take()) ExpectFailure(*device, target, Plain, chain, Samplers[5].words, "single-level", "a 4-level view through a mirrored S#");
            if (take()) Check(Plain, {"bilinear wrap on X, clamp-to-last-texel on Y, point mips", {0x00008090u, 0x00fff000u, 0x05500000u, 0u}, true, true}, {0u, 3u, 0u}, "4-level view through an S# with wrap addressing on X", coordinates, Run(*device, target, Plain, chain, {0x00008090u, 0x00fff000u, 0x05500000u, 0u}, coordinates));
            if (take()) ExpectFailure(*device, target, Plain, chain, {0x00008092u, 0x00fff000u, 0x05500180u, 0u}, "single-level", "a 4-level view through an S# with a LOD bias");
            if (take()) ExpectFailure(*device, target, LevelZero, chain, Samplers[2].words, "single-level", "a 4-level view through an S# with a minimum LOD and a LOD bias");
            if (take()) {
                const auto magFilterReference = Run(*device, target, Plain, single, {0x00008092u, 0x00fff000u, 0x01500000u, 0u}, coordinates);
                const auto unequalFilterSamples = Run(*device, target, Plain, single, {0x00008092u, 0x00fff000u, 0x05100000u, 0u}, coordinates);
                Require(unequalFilterSamples == magFilterReference, "unnormalized sampler with unequal filters does not sample with its magnification filter");
                const auto clampModeZeroSamples = Run(*device, target, Plain, single, {0x00008090u, 0x00fff000u, 0x01500000u, 0u}, coordinates);
                Require(clampModeZeroSamples == magFilterReference, "unnormalized sampler with clamp mode 0 does not sample with clamp mode 2");
            }
            for (const std::size_t index : {std::size_t{0}, std::size_t{1}, std::size_t{4}}) {
                if (!take()) continue;
                auto truncated = Samplers[index].words;
                truncated[0] |= 1u << 27u;
                const auto truncatedSamples = Run(*device, target, Plain, single, truncated, coordinates);
                Check(Plain, Samplers[index], {0u}, "1-level image through an S# with TRUNC_COORD", coordinates, truncatedSamples);
                Require(truncatedSamples == Run(*device, target, Plain, single, Samplers[index].words, coordinates), std::string(Samplers[index].name) + ": TRUNC_COORD changed the samples");
            }
            const auto constantView = [&](std::uint32_t type, std::uint32_t format, std::uint32_t swizzle) {
                auto descriptor = TextureDescriptor(SingleLevel.data(), 0u, 0u);
                descriptor[1] = (descriptor[1] & ~(0x1ffu << 20u)) | (format << 20u);
                descriptor[3] = swizzle | (type << 28u);
                return descriptor;
            };
            for (const auto& sampler : Samplers) {
                if (!take()) continue;
                for (const auto& sample : Run(*device, target, Plain, constantView(Type3D, Format8888UNorm, OneZeroOneZero), sampler.words, coordinates)) {
                    for (std::uint32_t index = 0; index < Results; ++index) {
                        const std::uint32_t expected = index % 2u == 0u ? 0x3f800000u : 0u;
                        Require(sample[index] == expected, std::string(sampler.name) + ": a 3D view whose channels select (1, 0, 1, 0) returned " + Hex(sample[index]) + " for result " + std::to_string(index));
                    }
                }
            }
            struct ConstantCase {
                const char* name;
                std::array<std::uint32_t, 8> texture;
                std::uint32_t one;
            };
            const std::array<ConstantCase, 4> constants{{
                {"a 3D UNORM view selecting (1, 0, 1, 0)", constantView(Type3D, Format8888UNorm, OneZeroOneZero), 0x3f800000u},
                {"a 32_UINT view selecting (1, 0, 1, 0)", constantView(Type2D, Format32UInt, OneZeroOneZero), 1u},
                {"a 32_SINT view selecting (1, 0, 1, 0)", constantView(Type2D, Format32SInt, OneZeroOneZero), 1u},
                {"a 1D view selecting (0, 0, 0, 0)", constantView(Type1D, Format8888UNorm, 0u), 0u},
            }};
            const std::array<const char*, 3> constantInstructions{"image_sample_lz dmask 0x6", "image_gather4_lz dmask 0x2", "image_gather4_lz dmask 0x4"};
            const Program constantProgram{ConstantCode, constantInstructions, Plain.offsets};
            for (const auto& constant : constants) {
                if (!take()) continue;
                auto normalized = Samplers[0].words;
                normalized[0] &= ~0x8000u;
                for (const auto& sample : Run(*device, target, constantProgram, constant.texture, normalized, coordinates)) {
                    const std::array<std::uint32_t, 10> expected{0u, constant.one, 0u, 0u, 0u, 0u, constant.one, constant.one, constant.one, constant.one};
                    for (std::uint32_t index = 0; index < expected.size(); ++index) {
                        const auto instruction = constantInstructions[index < 2u ? 0u : index < 6u ? 1u : 2u];
                        Require(sample[index] == expected[index], std::string(instruction) + ", " + constant.name + ": result " + std::to_string(index) + " is " + Hex(sample[index]) + ", expected " + Hex(expected[index]));
                    }
                }
            }
        }
        return finish(coverage);
    } catch (const std::exception& error) {
        if (std::string_view(error.what()).find("does not support min/max filtering") != std::string_view::npos) {
            std::puts("skipped, the device does not support min/max filtering for the texture format the test samples");
            return VulkanTestSkipped;
        }
        std::cerr << error.what() << '\n';
        return 1;
    }
}
