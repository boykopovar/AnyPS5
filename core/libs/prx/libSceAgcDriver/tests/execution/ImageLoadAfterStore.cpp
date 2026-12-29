#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Inputs = 4;
constexpr std::uint32_t Results = 16;
constexpr std::uint32_t Width = 32;
constexpr std::uint32_t Height = 8;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t Format32SInt = 21;
constexpr std::uint32_t Format32Float = 22;
constexpr std::uint32_t Format16x2Float = 29;
constexpr std::uint32_t Format32x4UInt = 75;
constexpr std::uint32_t Format2_10_10_10UInt = 48;
constexpr std::uint32_t Format8x4UInt = 60;
constexpr std::uint32_t Format8x4SInt = 61;
constexpr std::uint32_t Format16x4SInt = 70;
constexpr std::uint32_t Format16x4Float = 71;
constexpr std::uint32_t Format11_11_10Float = 36;
constexpr std::uint32_t Format10_11_11Float = 43;
constexpr std::uint32_t IdentitySwizzle = 0xfacu;
constexpr std::uint32_t ReversedColorSwizzle = 0xf2eu;
constexpr std::uint32_t OneChannelSwizzle = 0x204u;
constexpr std::uint32_t TwoChannelSwizzle = 0x22cu;
constexpr std::uint32_t ThreeChannelSwizzle = 0x3acu;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Prefill = 0xababababu;
constexpr std::uint32_t Zero = 0u;
alignas(256) std::array<std::uint32_t, Threads * (Inputs + Results)> Buffer{};
constexpr std::size_t CaseCount = 16;
constexpr std::size_t CaseTexels = 32768;
alignas(4096) std::array<std::array<std::uint32_t, CaseTexels>, CaseCount> Texels{};

constexpr std::array<std::uint32_t, 19> Prologue{
    0x34020084, 0x34060086, 0xe0381000, 0x80000401, 0xbf8c3f70, 0xbe93030f, 0xbe92030e, 0xbe91030d,
    0xbe90030c, 0xbe8f030b, 0xbe8e030a, 0xbe8d0309, 0xbe8c0308, 0xbe8b0307, 0xbe8a0306, 0xbe890305,
    0xbe880304, 0x7e100300, 0x7e120280,
};

enum class Data { Marker, Negative, Half, Small, PackedFloat };

struct Case {
    const char* name;
    std::uint32_t format;
    std::uint32_t channels;
    Data data;
    std::uint32_t prefill;
    std::uint32_t swizzle = IdentitySwizzle;
    bool atomicAdd = false;
};

std::vector<std::uint32_t> Program(std::uint32_t channels, bool atomicAdd) {
    const std::uint32_t dmask = channels == 1u ? 0x100u : 0xf00u;
    std::vector<std::uint32_t> code(Prologue.begin(), Prologue.end());
    code.insert(code.end(), {0xf0000088u | dmask, 0x00020008u | ((10u + channels * 2u) << 8u)});
    code.insert(code.end(), {atomicAdd ? 0xf0440108u : 0xf0200088u | dmask, 0x00020408u, 0xbbfd0000u});
    code.insert(code.end(), {0xf0000088u | dmask, 0x00020a08u, 0x7e120281u});
    code.insert(code.end(), {0xf0000088u | dmask, 0x00020008u | ((10u + channels) << 8u), 0xbf8c3f70u});
    for (std::uint32_t j = 0; j < channels * 3u; ++j) {
        code.insert(code.end(), {0xe0701200u + j * 4u, 0x80000003u | ((10u + j) << 8u)});
    }
    code.push_back(0xbf810000u);
    return code;
}

std::uint32_t Stored(Data data, std::uint32_t tid, std::uint32_t channel) {
    switch (data) {
        case Data::Negative: return static_cast<std::uint32_t>(-static_cast<std::int32_t>(tid * 4u + channel + 1u));
        case Data::Half: return std::bit_cast<std::uint32_t>((static_cast<float>(tid) - 15.5f) * 0.25f * static_cast<float>(channel + 1u));
        case Data::Small: return 1u + (tid + channel) % 3u;
        case Data::PackedFloat: return std::bit_cast<std::uint32_t>((1.0f + static_cast<float>(tid) / 32.0f) * static_cast<float>(1u << channel));
        default: return 0x5a000000u | (tid << 8u) | (channel << 4u) | 0x3u;
    }
}

std::uint32_t Selected(const Case& test, std::uint32_t channel, std::uint32_t value) {
    const auto selector = (test.swizzle >> (channel * 3u)) & 7u;
    if (selector >= 4u) return value;
    const bool floating = test.data == Data::Half || test.data == Data::PackedFloat;
    return selector == 0u ? 0u : floating ? std::bit_cast<std::uint32_t>(1.0f) : 1u;
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::array<std::uint32_t, 8> TextureDescriptor(const void* data, std::uint32_t format, std::uint32_t swizzle) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (format << 20u) | (((Width - 1u) & 3u) << 30u),
        ((Width - 1u) >> 2u) | ((Height - 1u) << 14u),
        swizzle | (Type2D << 28u),
        0u, 0u, 0u, 0u,
    };
}

void Run(AgcDriver::VulkanDevice& device, const Case& test, std::array<std::uint32_t, CaseTexels>& texels) {
    Buffer.fill(0xdeadbeefu);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        for (std::uint32_t channel = 0; channel < Inputs; ++channel) Buffer[tid * Inputs + channel] = Stored(test.data, tid, channel);
    }
    texels.fill(test.prefill);
    std::vector<std::uint32_t> userData(16, 0u);
    const auto buffer = BufferDescriptor(Buffer.data(), static_cast<std::uint32_t>(Buffer.size() * 4u));
    const auto texture = TextureDescriptor(texels.data(), test.format, test.swizzle);
    std::copy(buffer.begin(), buffer.end(), userData.begin());
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    const auto code = Program(test.channels, test.atomicAdd);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(std::span(code))}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        for (std::uint32_t channel = 0; channel < test.channels; ++channel) {
            const auto* result = &Buffer[Threads * Inputs + tid * Results + channel];
            const auto stored = Selected(test, channel, Stored(test.data, tid, channel) + (test.atomicAdd ? test.prefill : 0u));
            const auto before = Selected(test, channel, test.prefill);
            char message[200];
            std::snprintf(message, sizeof(message), "%s: thread %u channel %u loaded 0x%08x after storing 0x%08x", test.name, tid, channel, result[0], stored);
            Require(result[0] == stored, message);
            std::snprintf(message, sizeof(message), "%s: thread %u channel %u read 0x%08x from a texel the dispatch did not store, expected 0x%08x", test.name, tid, channel, result[test.channels], before);
            Require(result[test.channels] == before, message);
            std::snprintf(message, sizeof(message), "%s: thread %u channel %u loaded 0x%08x before its store, expected 0x%08x", test.name, tid, channel, result[test.channels * 2u], before);
            Require(result[test.channels * 2u] == before, message);
        }
    }
}

bool StorageReadable(const ShaderRecompiler::SpirvTarget& target, std::uint32_t format) {
    return TargetHasCapability(target, spv::CapabilityStorageImageReadWithoutFormat) && ((target.storageReadFormats[format / 64u] >> (format % 64u)) & 1u) != 0u;
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        constexpr std::array<Case, CaseCount> cases{{
            {"32_UINT", Format32UInt, 1u, Data::Marker, Prefill},
            {"32_32_32_32_UINT", Format32x4UInt, 4u, Data::Marker, Prefill},
            {"8_8_8_8_SINT", Format8x4SInt, 4u, Data::Negative, Zero},
            {"16_16_16_16_SINT", Format16x4SInt, 4u, Data::Negative, Zero},
            {"16_16_16_16_FLOAT", Format16x4Float, 4u, Data::Half, Zero},
            {"2_10_10_10_UINT", Format2_10_10_10UInt, 4u, Data::Small, Zero},
            {"32_UINT X,0,0,1", Format32UInt, 4u, Data::Marker, Prefill, OneChannelSwizzle},
            {"32_FLOAT X,0,0,1", Format32Float, 4u, Data::Half, Zero, OneChannelSwizzle},
            {"32_UINT atomic add", Format32UInt, 4u, Data::Marker, Prefill, OneChannelSwizzle, true},
            {"32_SINT atomic add", Format32SInt, 4u, Data::Marker, Prefill, OneChannelSwizzle, true},
            {"32_FLOAT atomic add", Format32Float, 4u, Data::Half, Zero, OneChannelSwizzle, true},
            {"16_16_FLOAT X,Y,0,1", Format16x2Float, 4u, Data::Half, Zero, TwoChannelSwizzle},
            {"8_8_8_8_UINT Z,Y,X,W", Format8x4UInt, 4u, Data::Small, Zero, ReversedColorSwizzle},
            {"16_16_16_16_FLOAT X,Y,Z,1", Format16x4Float, 4u, Data::Half, Zero, ThreeChannelSwizzle},
            {"11_11_10_FLOAT X,Y,Z,1", Format11_11_10Float, 4u, Data::PackedFloat, Zero, ThreeChannelSwizzle},
            {"10_11_11_FLOAT X,Y,Z,1", Format10_11_11Float, 4u, Data::PackedFloat, Zero, ThreeChannelSwizzle},
        }};
        const auto target = device->Target();
        std::size_t ran = 0;
        for (std::size_t index = 0; index < cases.size(); ++index) {
            const auto& test = cases[index];
            if (!test.atomicAdd && !StorageReadable(target, test.format)) {
                std::printf("skipped %s, the device does not read it through a storage image without a format\n", test.name);
                continue;
            }
            Run(*device, test, Texels[index]);
            ++ran;
        }
        if (ran == 0) return VulkanTestSkipped;
        std::puts("image load after store tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
