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
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Words = 32;
constexpr std::uint32_t Size = 16;
constexpr std::uint32_t Format8888UNorm = 56;
constexpr std::uint32_t Type1D = 8;
constexpr std::uint32_t Type3D = 10;
constexpr std::uint32_t Depth = 2;
constexpr std::uint32_t SampleResult = 8;
constexpr std::uint32_t LoadResult = 12;
constexpr std::uint32_t MipLoadResult = 16;
constexpr std::uint32_t GradientResult = 12;
constexpr std::uint32_t GradientOffsetResult = 16;
constexpr std::uint32_t ExplicitLodOffsetResult = 20;
constexpr std::uint32_t LevelZeroOffsetResult = 24;
constexpr std::uint32_t OffsetX = 3;
constexpr std::uint32_t MipLevels = 3;
alignas(256) std::array<std::uint32_t, Threads * Words> Buffer{};
alignas(256) std::array<std::uint8_t, 16384> Line{};
alignas(256) std::array<std::uint8_t, 16384> Volume{};

alignas(256) constexpr std::array<std::uint32_t, 36> Code{
    0x34020087, 0xe0301000, 0x80000201, 0xe0301004, 0x80000301, 0xe0301008, 0x80000401, 0xe030100c,
    0x80000501, 0xe0301010, 0x80000601, 0xe0301014, 0x80000701, 0xbf8c3f70, 0xf09c0f10, 0x00610c02,
    0xf0001f10, 0x00011005, 0xbf8c3f70, 0xe0701020, 0x80000c01, 0xe0701024, 0x80000d01, 0xe0701028,
    0x80000e01, 0xe070102c, 0x80000f01, 0xe0701030, 0x80001001, 0xe0701034, 0x80001101, 0xe0701038,
    0x80001201, 0xe070103c, 0x80001301, 0xbf810000,
};

constexpr std::array<std::uint32_t, 36> WithLoadWord(std::uint32_t word) {
    auto code = Code;
    code[16] = word;
    return code;
}

alignas(256) constexpr auto LayerLoadCode = WithLoadWord(0xf0001f20u);

alignas(256) constexpr std::array<std::uint32_t, 26> ImplicitLodCode{
    0x34020087, 0xe0301000, 0x80000201, 0xe0301004, 0x80000301, 0xe0301008, 0x80000401, 0xe030100c,
    0x80000501, 0xe0301010, 0x80000601, 0xe0301014, 0x80000701, 0xbf8c3f70, 0xf0800f10, 0x00610c02,
    0xbf8c3f70, 0xe0701020, 0x80000c01, 0xe0701024, 0x80000d01, 0xe0701028, 0x80000e01, 0xe070102c,
    0x80000f01, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 22> ExplicitLodCode{
    0x34020087, 0xe0301000, 0x80000201, 0xe0301004, 0x80000301, 0xe0301008, 0x80000401, 0xe030100c,
    0x80000501, 0xbf8c3f70, 0xf0900f10, 0x00610c02, 0xbf8c3f70, 0xe0701020, 0x80000c01, 0xe0701024,
    0x80000d01, 0xe0701028, 0x80000e01, 0xe070102c, 0x80000f01, 0xbf810000,
};

alignas(256) constexpr auto BiasCode = [] {
    auto code = ExplicitLodCode;
    code[10] = 0xf0940f10u;
    return code;
}();

alignas(256) constexpr std::array<std::uint32_t, 22> MipLoadCode{
    0x34020087, 0xe0301000, 0x80000201, 0xe0301004, 0x80000301, 0xe0301008, 0x80000401, 0xe030100c,
    0x80000501, 0xbf8c3f70, 0xf0041f10, 0x00011402, 0xbf8c3f70, 0xe0701040, 0x80001401, 0xe0701044,
    0x80001501, 0xe0701048, 0x80001601, 0xe070104c, 0x80001701, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 74> GradientOffsetCode{
    0x34020087, 0xe0301000, 0x80000301, 0xe0301004, 0x80000401, 0xe0301008, 0x80000501, 0xe030100c,
    0x80000601, 0xe0301010, 0x80000701, 0xe0301014, 0x80000801, 0xe0301018, 0x80000901, 0xe030101c,
    0x80000a01, 0xe0301020, 0x80000b01, 0xe0301018, 0x80000d01, 0xe030101c, 0x80000e01, 0xe0301020,
    0x80000f01, 0xe0301024, 0x80001001, 0xbf8c3f70, 0x7e0402ff, 0x00073b03, 0x7e1802ff, 0x00073b03,
    0xf0880f10, 0x00611403, 0xf0c80f10, 0x00611802, 0xf0d00f10, 0x00611c0c, 0xf0dc0f10, 0x0061200c,
    0xbf8c3f70, 0xe0701030, 0x80001401, 0xe0701034, 0x80001501, 0xe0701038, 0x80001601, 0xe070103c,
    0x80001701, 0xe0701040, 0x80001801, 0xe0701044, 0x80001901, 0xe0701048, 0x80001a01, 0xe070104c,
    0x80001b01, 0xe0701050, 0x80001c01, 0xe0701054, 0x80001d01, 0xe0701058, 0x80001e01, 0xe070105c,
    0x80001f01, 0xe0701060, 0x80002001, 0xe0701064, 0x80002101, 0xe0701068, 0x80002201, 0xe070106c,
    0x80002301, 0xbf810000,
};

constexpr std::array<float, 8> LineV{0.0f, 0.5f, 1.0f, 1.5f, -0.25f, 3.0f, 0.25f, 0.75f};
constexpr std::array<float, 8> LineR{0.0f, 0.5f, 1.0f, 1.5f, -0.25f, 3.0f, 0.25f, 0.75f};
constexpr std::array<std::uint32_t, 5> LineY{0u, 1u, 2u, 3u, 0xffffffffu};
constexpr std::array<std::uint32_t, 7> LineZ{0u, 1u, 0u, 2u, 3u, 0u, 0xffffffffu};

struct Lane {
    std::uint32_t x;
    std::uint32_t y;
};

Lane LaneOf(std::uint32_t tid) {
    return {(tid * 7u + 3u) % Size, (tid * 5u + 1u) % Size};
}

std::uint32_t Bits(float value) {
    return std::bit_cast<std::uint32_t>(value);
}

void FillInput(bool volume) {
    Buffer.fill(0xdeadbeefu);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto lane = LaneOf(tid);
        const auto u = Bits((static_cast<float>(lane.x) + 0.5f) / static_cast<float>(Size));
        const auto v = volume ? Bits((static_cast<float>(lane.y) + 0.5f) / static_cast<float>(Size)) : Bits(LineV[tid % LineV.size()]);
        const auto r = volume ? Bits((static_cast<float>(tid % Depth) + 0.5f) / static_cast<float>(Depth)) : Bits(LineR[(tid + 3u) % LineR.size()]);
        const auto y = volume ? lane.y : LineY[tid % LineY.size()];
        const auto z = volume ? tid % Depth : LineZ[tid % LineZ.size()];
        const std::array<std::uint32_t, 6> words{u, v, r, lane.x, y, z};
        std::copy(words.begin(), words.end(), &Buffer[tid * Words]);
    }
}

std::uint8_t SliceMarker(std::uint32_t z) {
    return static_cast<std::uint8_t>(z * 100u + 7u);
}

std::array<std::uint32_t, 8> LineDescriptor() {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Line.data()));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format8888UNorm << 20u) | (((Size - 1u) & 3u) << 30u),
        (Size - 1u) >> 2u,
        0xfacu | (Type1D << 28u),
        0u,
        0u,
        0u,
        0u,
    };
}

std::array<std::uint32_t, 8> VolumeDescriptor() {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Volume.data()));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format8888UNorm << 20u) | (((Size - 1u) & 3u) << 30u),
        ((Size - 1u) >> 2u) | ((Size - 1u) << 14u),
        0xfacu | (Type3D << 28u),
        Depth - 1u,
        0u,
        0u,
        0u,
    };
}

void FillTexture(std::span<std::uint8_t> storage, const std::array<std::uint32_t, 8>& descriptor, std::uint32_t slices, std::uint32_t rows) {
    const auto geometry = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(descriptor));
    Require(geometry.guestBytes <= storage.size(), "image volume address on a line: the texture does not fit the texel storage");
    const auto& mip = geometry.mips.at(0);
    std::fill(storage.begin(), storage.end(), 0xeeu);
    for (std::uint32_t z = 0; z < slices; ++z) {
        for (std::uint32_t y = 0; y < rows; ++y) {
            for (std::uint32_t x = 0; x < Size; ++x) {
                auto* texel = &storage[geometry.GuestLayerOffset(z) + mip.tiledOffset + static_cast<std::uint64_t>(y) * mip.pitchBytes + x * 4u];
                texel[0] = SliceMarker(z);
                texel[1] = static_cast<std::uint8_t>(x);
                texel[2] = static_cast<std::uint8_t>(y);
                texel[3] = 255u;
            }
        }
    }
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::array<std::uint32_t, 4> SamplerDescriptor() {
    return {0u, 0xfffu << 12u, 1u << 26u, 0u};
}

void Run(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target, std::span<const std::uint32_t> code, const std::array<std::uint32_t, 8>& texture) {
    std::vector<std::uint32_t> userData(16, 0u);
    const auto buffer = BufferDescriptor(Buffer.data(), static_cast<std::uint32_t>(Buffer.size() * 4u));
    const auto sampler = SamplerDescriptor();
    std::copy(buffer.begin(), buffer.end(), userData.begin());
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    std::copy(sampler.begin(), sampler.end(), userData.begin() + 12);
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
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

void Expect(std::uint32_t tid, std::uint32_t result, const std::array<std::uint32_t, 4>& expected, const std::string& name) {
    for (std::uint32_t component = 0; component < 4u; ++component) {
        const float value = std::bit_cast<float>(Buffer[tid * Words + result + component]) * 255.0f;
        Require(std::lround(value) == static_cast<long>(expected[component]), name + ": thread " + std::to_string(tid) + " component " + std::to_string(component) + " is " + std::to_string(value) + ", expected " + std::to_string(expected[component]));
    }
}

void CheckLine(const std::string& op) {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const std::array<std::uint32_t, 4> texel{SliceMarker(0), LaneOf(tid).x, 0u, 255u};
        Expect(tid, SampleResult, texel, op + " 3d on a 1D texture with v " + std::to_string(LineV[tid % LineV.size()]) + " and r " + std::to_string(LineR[(tid + 3u) % LineR.size()]));
    }
}

void CheckLineLoad() {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto z = LineZ[tid % LineZ.size()];
        const std::array<std::uint32_t, 4> texel = z == 0u ? std::array<std::uint32_t, 4>{SliceMarker(0), LaneOf(tid).x, 0u, 255u} : std::array<std::uint32_t, 4>{};
        Expect(tid, LoadResult, texel, "image_load 3d on a 1D texture with y " + std::to_string(static_cast<std::int32_t>(LineY[tid % LineY.size()])) + " and z " + std::to_string(static_cast<std::int32_t>(z)));
    }
}

void CheckLineLayerLoad() {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto layer = LineY[tid % LineY.size()];
        const std::array<std::uint32_t, 4> texel = layer == 0u ? std::array<std::uint32_t, 4>{SliceMarker(0), LaneOf(tid).x, 0u, 255u} : std::array<std::uint32_t, 4>{};
        Expect(tid, LoadResult, texel, "image_load 1d array on a 1D texture with layer " + std::to_string(static_cast<std::int32_t>(layer)));
    }
}

void CheckVolume() {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto lane = LaneOf(tid);
        const std::array<std::uint32_t, 4> texel{SliceMarker(tid % Depth), lane.x, lane.y, 255u};
        Expect(tid, SampleResult, texel, "image_sample_lz 3d on a 3D texture");
        Expect(tid, LoadResult, texel, "image_load 3d on a 3D texture");
    }
}

std::array<std::uint32_t, 8> MipChainDescriptor() {
    auto texture = LineDescriptor();
    texture[3] |= (MipLevels - 1u) << 16u;
    texture[5] = (MipLevels - 1u) << 4u;
    return texture;
}

void CheckExplicitLod(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target) {
    const auto texture = MipChainDescriptor();
    const auto geometry = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(texture));
    Require(geometry.guestBytes <= Line.size(), "explicit LOD mip chain exceeds line storage");
    constexpr std::array<std::array<std::uint32_t, 4>, 3> colors{{
        {0u, 0u, 255u, 255u}, {0u, 255u, 0u, 255u}, {255u, 0u, 0u, 255u},
    }};
    for (std::uint32_t level = 0; level < colors.size(); ++level) {
        const auto& mip = geometry.mips.at(level);
        for (std::uint32_t x = 0; x < (Size >> level); ++x) {
            std::copy(colors[level].begin(), colors[level].end(), &Line[mip.tiledOffset + x * 4u]);
        }
    }
    constexpr std::array<float, 5> coords{-0.25f, 0.0f, 0.5f, 1.0f, 1.5f};
    for (std::uint32_t level = 0; level < colors.size(); ++level) {
        Buffer.fill(0xdeadbeefu);
        for (std::uint32_t tid = 0; tid < Threads; ++tid) {
            const std::array words{Bits(0.375f), Bits(coords[tid % coords.size()]), Bits(coords[(tid / coords.size()) % coords.size()]), Bits(static_cast<float>(level))};
            std::copy(words.begin(), words.end(), &Buffer[tid * Words]);
        }
        Run(device, target, ExplicitLodCode, texture);
        for (std::uint32_t tid = 0; tid < Threads; ++tid) {
            Expect(tid, SampleResult, colors[level], "image_sample_l 3d on a 1D texture at mip " + std::to_string(level));
        }
    }
}

std::uint8_t LevelMarker(std::uint32_t level) {
    return static_cast<std::uint8_t>(40u + level * 100u);
}

void FillMipChain(const std::array<std::uint32_t, 8>& texture) {
    const auto geometry = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(texture));
    Require(geometry.guestBytes <= Line.size(), "mip load chain exceeds line storage");
    std::fill(Line.begin(), Line.end(), 0xeeu);
    for (std::uint32_t level = 0; level < MipLevels; ++level) {
        const auto& mip = geometry.mips.at(level);
        for (std::uint32_t x = 0; x < (Size >> level); ++x) {
            const std::array<std::uint8_t, 4> texel{LevelMarker(level), static_cast<std::uint8_t>(x * 16u), 0u, 255u};
            std::copy(texel.begin(), texel.end(), &Line[mip.tiledOffset + x * 4u]);
        }
    }
}

void CheckGradientAndOffset(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target) {
    const auto texture = MipChainDescriptor();
    FillMipChain(texture);
    constexpr std::array<float, 4> unused{0.0f, 8.0f, -3.0f, 0.5f};
    for (std::uint32_t level = 0; level < MipLevels; ++level) {
        const float step = static_cast<float>(1u << level) / static_cast<float>(Size);
        Buffer.fill(0xdeadbeefu);
        for (std::uint32_t tid = 0; tid < Threads; ++tid) {
            const bool vertical = (tid & 1u) != 0u;
            const auto u = (static_cast<float>(LaneOf(tid).x) + 0.5f) / static_cast<float>(Size);
            const std::array<float, 10> inputs{vertical ? 0.0f : step, unused[tid % 4u], unused[(tid / 4u) % 4u], vertical ? -step : 0.0f, unused[(tid / 2u) % 4u], unused[(tid / 8u) % 4u], u, LineV[tid % LineV.size()], LineR[(tid + 3u) % LineR.size()], static_cast<float>(level)};
            std::transform(inputs.begin(), inputs.end(), &Buffer[tid * Words], Bits);
        }
        Run(device, target, GradientOffsetCode, texture);
        for (std::uint32_t tid = 0; tid < Threads; ++tid) {
            const auto texel = [&](std::uint32_t mip, std::uint32_t offset) {
                const auto x = ((LaneOf(tid).x >> mip) + offset) % (Size >> mip);
                return std::array<std::uint32_t, 4>{LevelMarker(mip), x * 16u, 0u, 255u};
            };
            const auto where = " 3d on a 1D texture at mip " + std::to_string(level);
            Expect(tid, GradientResult, texel(level, 0u), "image_sample_d" + where);
            Expect(tid, GradientOffsetResult, texel(level, OffsetX), "image_sample_d_o" + where);
            Expect(tid, ExplicitLodOffsetResult, texel(level, OffsetX), "image_sample_l_o" + where);
            Expect(tid, LevelZeroOffsetResult, texel(0u, OffsetX), "image_sample_lz_o 3d on a 1D texture");
        }
    }
}

void CheckBias(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target) {
    const auto texture = MipChainDescriptor();
    FillMipChain(texture);
    const bool derivatives = std::ranges::find(target.supportedCapabilities, static_cast<std::uint32_t>(spv::CapabilityComputeDerivativeGroupLinearKHR)) != target.supportedCapabilities.end();
    constexpr std::array<std::int32_t, 4> biases{0, 1, -1, 1};
    const auto texelStep = [](std::uint32_t tid) { return 1u << (tid / 16u); };
    const auto advance = [&](std::uint32_t tid) { return ((tid / 8u) & 1u) != 0u ? (tid >> 1u) & 1u : tid & 1u; };
    Buffer.fill(0xdeadbeefu);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto u = (static_cast<float>(advance(tid) * texelStep(tid)) + 0.5f) / static_cast<float>(Size);
        const std::array<float, 4> inputs{static_cast<float>(biases[(tid / 4u) % biases.size()]), u, static_cast<float>(tid & 1u) * 8.0f, static_cast<float>((tid >> 1u) & 1u) * -4.0f};
        std::transform(inputs.begin(), inputs.end(), &Buffer[tid * Words], Bits);
    }
    Run(device, target, BiasCode, texture);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto bias = biases[(tid / 4u) % biases.size()];
        const auto level = derivatives ? static_cast<std::uint32_t>(std::clamp(std::countr_zero(texelStep(tid)) + bias, 0, static_cast<std::int32_t>(MipLevels) - 1)) : 0u;
        const std::array<std::uint32_t, 4> texel{LevelMarker(level), ((advance(tid) * texelStep(tid)) >> level) * 16u, 0u, 255u};
        Expect(tid, SampleResult, texel, "image_sample_b 3d on a 1D texture with bias " + std::to_string(bias) + " and u advancing " + std::to_string(texelStep(tid)) + " texels in the quad");
    }
}

void CheckMipLoad(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target) {
    const auto texture = MipChainDescriptor();
    FillMipChain(texture);
    constexpr std::array<std::uint32_t, 8> xs{0u, 3u, 4u, 7u, 8u, 15u, 16u, 0xffffffffu};
    constexpr std::array<std::uint32_t, 4> ys{0u, 7u, 0xffffffffu, 1u};
    constexpr std::array<std::uint32_t, 4> zs{0u, 1u, 0u, 0xffffffffu};
    for (std::uint32_t level = 0; level <= MipLevels; ++level) {
        Buffer.fill(0xdeadbeefu);
        for (std::uint32_t tid = 0; tid < Threads; ++tid) {
            const std::array<std::uint32_t, 4> words{xs[tid % xs.size()], ys[tid / xs.size()], zs[tid / xs.size()], level};
            std::copy(words.begin(), words.end(), &Buffer[tid * Words]);
        }
        Run(device, target, MipLoadCode, texture);
        for (std::uint32_t tid = 0; tid < Threads; ++tid) {
            const auto x = xs[tid % xs.size()];
            const auto y = ys[tid / xs.size()];
            const auto z = zs[tid / xs.size()];
            const bool inside = z == 0u && level < MipLevels && x < (Size >> level);
            const std::array<std::uint32_t, 4> texel = inside ? std::array<std::uint32_t, 4>{LevelMarker(level), x * 16u, 0u, 255u} : std::array<std::uint32_t, 4>{};
            Expect(tid, MipLoadResult, texel, "image_load_mip 3d on a 1D texture at mip " + std::to_string(level) + " with x " + std::to_string(static_cast<std::int32_t>(x)) + ", y " + std::to_string(static_cast<std::int32_t>(y)) + " and z " + std::to_string(static_cast<std::int32_t>(z)));
        }
    }
}

}

int main(int argc, char** argv) {
    try {
        const bool forced = argc == 2 && std::string_view(argv[1]) == "--without-compute-derivatives";
        Require(argc == 1 || forced, "image volume address on line: unexpected arguments");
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
        FillTexture(Line, LineDescriptor(), 1u, 1u);
        FillInput(false);
        Run(*device, target, Code, LineDescriptor());
        CheckLine("image_sample_lz");
        CheckLineLoad();
        Run(*device, target, LayerLoadCode, LineDescriptor());
        CheckLine("image_sample_lz");
        CheckLineLayerLoad();
        FillInput(false);
        Run(*device, target, ImplicitLodCode, LineDescriptor());
        CheckLine("image_sample");
        FillTexture(Volume, VolumeDescriptor(), Depth, Size);
        FillInput(true);
        Run(*device, target, Code, VolumeDescriptor());
        CheckVolume();
        CheckExplicitLod(*device, target);
        CheckMipLoad(*device, target);
        CheckGradientAndOffset(*device, target);
        CheckBias(*device, target);
        std::puts("image volume address on line tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
