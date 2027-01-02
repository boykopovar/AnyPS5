#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/QueueSubmitter.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureFormat.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Optimization/ResourceMaterializer.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t LoadWidth = 2048;
constexpr std::uint32_t LoadGroups = LoadWidth / Threads;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t UnormFormat = 30;
constexpr std::uint32_t UintFormat = 34;
constexpr std::uint32_t Rgba8Format = 56;
constexpr std::uint32_t FloatFormat = 43;
constexpr std::uint32_t NativeFloatFormat = 36;
constexpr std::uint32_t AlphaFloatFormat = 131;
constexpr std::size_t FloatOffset = 40960;
constexpr std::size_t Float36Offset = 45056;
constexpr std::uint32_t SwizzleXYZ1 = 0x3acu;
constexpr std::uint32_t SwizzleXZY1 = 0x374u;
constexpr std::uint32_t SwizzleZYX1 = 0x32eu;
constexpr std::uint32_t SwizzleX011 = 0x244u;
constexpr std::uint32_t SwizzleYXZ1 = 0x3a5u;
constexpr std::uint32_t SwizzleXYZW = 0xfacu;
constexpr std::uint32_t SwizzleWZYX = 0x977u;
constexpr std::uint32_t SwizzleX01W = 0xe44u;
constexpr std::uint32_t D16 = 0x80000000u;
constexpr std::uint32_t DivisionUlps = 3;
constexpr std::size_t BlockBytes = 65536;
constexpr std::size_t RoundTripOffset = 16384;
constexpr std::size_t StoreOffset = 32768;
constexpr std::uint32_t D16Width = 1024;
constexpr std::uint32_t D16Groups = D16Width / Threads;
constexpr std::array<std::uint32_t, 4> PointSampler{0x00000092u, 0x00fff000u, 0u, 0u};
constexpr std::array<std::uint32_t, 4> MipPointSampler{0x00000092u, 0x00fff000u, 0x04000000u, 0u};
constexpr std::array<std::uint32_t, 4> BilinearSampler{0x00000092u, 0x00fff000u, 0x00500000u, 0u};
constexpr std::array<std::uint32_t, 4> WrapBilinearSampler{0x00000090u, 0x00fff000u, 0x00500000u, 0u};
constexpr std::array<std::uint32_t, 4> WrapPointSampler{0x00000090u, 0x00fff000u, 0u, 0u};
constexpr std::uint32_t SampleStep = 0x3a200000u;
constexpr std::uint32_t OffGridStep = 0x3a206000u;
constexpr std::uint32_t SampleStart = 0x39c00000u;
constexpr std::uint32_t WrappedStart = 0xbac00000u;
constexpr std::uint32_t TexelStep = 0x3a000000u;
constexpr std::uint32_t BelowEdgeStart = 0x39ffbe77u;
constexpr double SampleTolerance = 1.0e-5;

alignas(256) std::array<std::uint32_t, LoadWidth * 4> Output{};
alignas(256) std::array<std::uint32_t, Threads * 4> Input{};

constexpr std::array<std::uint32_t, 15> LoadCode(std::uint32_t dmask, std::uint32_t d16) {
    return {
        0x7e080218u, 0x343c0885u, 0x4a3c3d00u, 0x34063c84u, 0x7e3e0280u, 0x7e140280u, 0x7e160280u, 0x7e180280u,
        0x7e1a0280u, 0xf0001008u | (dmask << 8u), 0x00010a1eu | d16, 0xbf8c3f70u, 0xe0781000u, 0x80000a03u, 0xbf810000u,
    };
}

constexpr std::array<std::uint32_t, 17> LoadStoreCode(std::uint32_t dmask, std::uint32_t d16) {
    return {
        0x7e080218u, 0x343c0885u, 0x4a3c3d00u, 0x34063c84u, 0x7e3e0280u, 0x7e140280u, 0x7e160280u, 0x7e180280u,
        0x7e1a0280u, 0xf0001008u | (dmask << 8u), 0x00010a1eu | d16, 0xbf8c3f70u, 0xe0781000u, 0x80000a03u, 0xf0201008u | (dmask << 8u), 0x00010a1eu | d16,
        0xbf810000u,
    };
}

constexpr std::array<std::uint32_t, 9> StoreCode(std::uint32_t dmask, std::uint32_t d16) {
    return {
        0x34060084u, 0xe0381000u, 0x80030a03u, 0x7e3c0300u, 0x7e3e0280u, 0xbf8c3f70u, 0xf0201008u | (dmask << 8u), 0x00010a1eu | d16,
        0xbf810000u,
    };
}

constexpr std::array<std::uint32_t, 9> SamplerCode(std::uint32_t word0) {
    return {
        0x34060084u, 0x7e280280u, 0x7e2a0280u, word0, 0x00610a14u, 0xbf8c3f70u, 0xe0781000u, 0x80000a03u,
        0xbf810000u,
    };
}

constexpr std::array<std::uint32_t, 13> SampleAtCode(std::uint32_t step, std::uint32_t start, std::uint32_t opcode = 0xf09c0f08u) {
    return {
        0x34060084u, 0x7e280d00u, 0x102828ffu, step, 0x062828ffu, start, 0x7e2a0280u, opcode,
        0x00610a14u, 0xbf8c3f70u, 0xe0781000u, 0x80000a03u, 0xbf810000u,
    };
}

constexpr std::array<std::uint32_t, 19> SharedSamplerBiasCode(std::uint32_t step, std::uint32_t start) {
    return {
        0x34060084u, 0x7e280d00u, 0x102828ffu, step, 0x062828ffu, start, 0x7e2a0280u, 0x7e2602f2u, 0xf0940f08u, 0x00610a13u,
        0xf0940f08u, 0x00640e13u, 0xbf8c0000u, 0xe0781000u, 0x80000e03u, 0xbf8c0000u, 0xe0781000u, 0x80000a03u, 0xbf810000u,
    };
}

constexpr std::array<std::uint32_t, 23> LoadSampleCode() {
    std::array<std::uint32_t, 23> code{};
    const auto load = LoadCode(0xfu, 0u);
    const auto sample = SamplerCode(0xf09c0f08u);
    std::copy(load.begin(), load.end() - 1, code.begin());
    std::copy(sample.begin(), sample.end(), code.begin() + load.size() - 1u);
    return code;
}

alignas(256) constexpr std::array<std::uint32_t, 10> RoundTrip{
    0x7e080218u, 0x343c0885u, 0x4a3c3d00u, 0x7e3e0280u, 0xf0001708u, 0x00010a1eu, 0xbf8c3f70u, 0xf0201708u,
    0x00040a1eu, 0xbf810000u,
};

alignas(256) constexpr auto LoadXyzw = LoadCode(0xfu, 0u);
alignas(256) constexpr auto LoadPck = [] {
    auto code = LoadCode(0x1u, 0u);
    code[9] = 0xf0081108u;
    return code;
}();
alignas(256) constexpr auto GetLod = SamplerCode(0xf1800308u);
alignas(256) constexpr auto GatherHorizontal = SamplerCode(0xf1840108u);
alignas(256) constexpr auto AtomicAdd = [] {
    auto code = StoreCode(0x1u, 0u);
    code[6] = 0xf0440108u;
    return code;
}();
alignas(256) constexpr auto LoadXyz = LoadCode(0x7u, 0u);
alignas(256) constexpr auto LoadXy = LoadCode(0x3u, 0u);
alignas(256) constexpr auto LoadD16 = LoadCode(0xfu, D16);
alignas(256) constexpr auto LoadStoreD16 = LoadStoreCode(0x7u, D16);
alignas(256) constexpr auto StoreXyz = StoreCode(0x7u, 0u);
alignas(256) constexpr auto StoreXz = StoreCode(0x5u, 0u);
alignas(256) constexpr auto StoreD16 = StoreCode(0x7u, D16);
alignas(256) constexpr auto StoreXzD16 = StoreCode(0x5u, D16);
alignas(256) constexpr auto SampleLz = SamplerCode(0xf09c0f08u);
alignas(256) constexpr auto LoadSample = LoadSampleCode();
alignas(256) constexpr auto SampleAt = SampleAtCode(SampleStep, SampleStart);
alignas(256) constexpr auto SampleImplicit = SampleAtCode(SampleStep, SampleStart, 0xf0800f08u);
alignas(256) constexpr auto SampleBelowEdge = SampleAtCode(TexelStep, BelowEdgeStart);
alignas(256) constexpr auto SharedSamplerBiasBelowEdge = SharedSamplerBiasCode(TexelStep, BelowEdgeStart);
alignas(256) constexpr auto SampleWrapped = SampleAtCode(SampleStep, WrappedStart);
alignas(256) constexpr auto SampleOffGrid = SampleAtCode(OffGridStep, SampleStart);
alignas(256) constexpr auto SampleWrappedOffGrid = SampleAtCode(OffGridStep, WrappedStart);

constexpr std::array<std::uint32_t, 11> StoreValues{
    0x00000000u, 0x3f800000u, 0x3f000000u, 0x3eaaaaabu, 0x80000000u, 0xbf800000u,
    0x40000000u, 0x7f800000u, 0x7fc00000u, 0x000116c2u, 0x3f7fbe77u,
};

constexpr std::array<std::uint32_t, 11> HalfStoreValues{
    0x0000u, 0x3c00u, 0x3800u, 0x3555u, 0x8000u, 0xbc00u,
    0x4000u, 0x7c00u, 0x7e00u, 0x0001u, 0x3bffu,
};

std::uint32_t HalfToFloatBits(std::uint32_t half) {
    const auto sign = (half & 0x8000u) << 16u;
    const auto exponent = (half >> 10u) & 0x1fu;
    const auto mantissa = half & 0x3ffu;
    if (exponent == 31u) return sign | 0x7f800000u | (mantissa << 13u);
    if (exponent != 0u) return sign | ((exponent + 112u) << 23u) | (mantissa << 13u);
    return sign | std::bit_cast<std::uint32_t>(static_cast<float>(mantissa) * 0x1p-24f);
}

bool HalfNan(std::uint32_t half) {
    return (half & 0x7c00u) == 0x7c00u && (half & 0x3ffu) != 0u;
}

std::uint32_t ResultHalf(std::uint32_t index, std::uint32_t component) {
    return (Output[index * 4u + component / 2u] >> ((component % 2u) * 16u)) & 0xffffu;
}

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "image converted unorm: cannot allocate the guest block");
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        VirtualFree(block, 0, MEM_RELEASE);
#else
        std::free(block);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint8_t* Data() { return block; }

private:
    std::uint8_t* block = nullptr;
};

std::string Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08x", value);
    return text;
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::array<std::uint32_t, 8> TextureDescriptor(const void* data, std::uint32_t format, std::uint32_t swizzle, std::uint32_t width) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (format << 20u) | (((width - 1u) & 3u) << 30u),
        (width - 1u) >> 2u,
        swizzle | (Type2D << 28u),
        0u,
        0u,
        0u,
        0u,
    };
}

std::uint32_t LoadTexel(std::uint32_t index) {
    return index | ((2047u - index) << 11u) | ((index & 1023u) << 22u);
}

std::uint32_t Field(std::uint32_t texel, std::uint32_t component) {
    return component == 2u ? texel >> 22u : (texel >> (component * 11u)) & 2047u;
}

struct Expected {
    std::uint32_t bits;
    std::uint32_t ulps;
};

Expected Selected(std::uint32_t texel, std::uint32_t swizzle, std::uint32_t component, bool unorm) {
    const auto selector = (swizzle >> (component * 3u)) & 7u;
    if (selector == 0u) return {0u, 0u};
    if (selector == 1u) return {unorm ? 0x3f800000u : 1u, 0u};
    const auto field = Field(texel, selector - 4u);
    const auto maximum = selector == 6u ? 1023u : 2047u;
    if (!unorm) return {field, 0u};
    return {std::bit_cast<std::uint32_t>(static_cast<float>(static_cast<double>(field) / maximum)), field == 0u || field == maximum ? 0u : DivisionUlps};
}

std::uint32_t StoreField(std::uint32_t bits, std::uint32_t maximum) {
    const auto value = std::bit_cast<float>(bits);
    if (!(value > 0.0f)) return 0u;
    if (value >= 1.0f) return maximum;
    return static_cast<std::uint32_t>(std::nearbyint(static_cast<double>(value) * maximum));
}

std::uint32_t Packed16StoreField(std::uint32_t bits, std::uint32_t maximum) {
    const auto value = std::bit_cast<float>(bits);
    if (!(value > 0.0f)) return 0u;
    if (value >= 1.0f) return maximum;
    const auto product = static_cast<double>(value) * static_cast<double>(maximum);
    const auto floored = std::floor(product);
    return static_cast<std::uint32_t>(floored) + (product - floored >= 0.5 ? 1u : 0u);
}

void Run(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::array<std::uint32_t, 8>& texture, const std::array<std::uint32_t, 4>& extra, std::uint32_t groups, const std::array<std::uint32_t, 8>& target = {}) {
    Output.fill(0xdeadbeefu);
    std::vector<std::uint32_t> userData(24, 0u);
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * 4u));
    std::copy(output.begin(), output.end(), userData.begin());
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    std::copy(extra.begin(), extra.end(), userData.begin() + 12);
    std::copy(target.begin(), target.end(), userData.begin() + 16);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {true, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, groups, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

void CheckLoad(AgcDriver::VulkanDevice& device, const std::uint8_t* texels, std::span<const std::uint32_t> code, std::uint32_t dmask, std::uint32_t format, std::uint32_t swizzle, const std::string& what) {
    Run(device, code, TextureDescriptor(texels, format, swizzle, LoadWidth), {}, LoadGroups);
    for (std::uint32_t index = 0; index < LoadWidth; ++index) {
        std::uint32_t slot = 0;
        for (std::uint32_t component = 0; component < 4u; ++component) {
            if (((dmask >> component) & 1u) == 0u) continue;
            const auto expected = Selected(LoadTexel(index), swizzle, component, format == UnormFormat);
            const auto actual = Output[index * 4u + slot++];
            const auto distance = actual > expected.bits ? actual - expected.bits : expected.bits - actual;
            Require(distance <= expected.ulps, what + ": texel " + std::to_string(index) + " component " + std::to_string(component) + " is " + Hex(actual) + ", expected " + Hex(expected.bits) + " within " + std::to_string(expected.ulps) + " ULP");
        }
    }
}

void CheckRoundTrip(AgcDriver::VulkanDevice& device, std::uint8_t* texels) {
    auto* target = texels + RoundTripOffset;
    std::fill(target, target + LoadWidth * 4u, static_cast<std::uint8_t>(0xa5u));
    Run(device, RoundTrip, TextureDescriptor(texels, UnormFormat, SwizzleXYZ1, LoadWidth), {}, LoadGroups, TextureDescriptor(target, UnormFormat, SwizzleXYZ1, LoadWidth));
    AgcDriver::Graphics::StorageTexture::FlushPending(reinterpret_cast<std::uintptr_t>(target), LoadWidth * 4u, nullptr, "test");
    device.WaitIdle();
    for (std::uint32_t index = 0; index < LoadWidth; ++index) {
        std::uint32_t actual = 0;
        std::memcpy(&actual, target + index * 4u, 4u);
        Require(actual == LoadTexel(index), "image_load then image_store: texel " + std::to_string(index) + " is " + Hex(actual) + ", expected " + Hex(LoadTexel(index)));
    }
}

void CheckStore(AgcDriver::VulkanDevice& device, std::uint8_t* texels, std::span<const std::uint32_t> code, std::uint32_t dmask, const std::string& what, bool d16 = false, std::uint32_t swizzle = SwizzleXYZ1) {
    std::fill(texels, texels + Threads * 4u, static_cast<std::uint8_t>(0xa5u));
    Input.fill(0u);
    std::array<std::uint32_t, Threads> expected{};
    const auto& source = d16 ? HalfStoreValues : StoreValues;
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const std::array<std::uint32_t, 3> values{source[tid % 11u], source[(tid + 4u) % 11u], source[(tid + 8u) % 11u]};
        std::uint32_t slot = 0;
        for (std::uint32_t component = 0; component < 3u; ++component) {
            if (((dmask >> component) & 1u) == 0u) continue;
            if (d16) {
                Input[tid * 4u + slot / 2u] |= values[component] << ((slot % 2u) * 16u);
            } else {
                Input[tid * 4u + slot] = values[component];
            }
            ++slot;
            expected[tid] |= StoreField(d16 ? HalfToFloatBits(values[component]) : values[component], component == 2u ? 1023u : 2047u) << (component * 11u);
        }
    }
    Run(device, code, TextureDescriptor(texels, UnormFormat, swizzle, Threads), BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u)), 1);
    AgcDriver::Graphics::StorageTexture::FlushPending(reinterpret_cast<std::uintptr_t>(texels), Threads * 4u, nullptr, "test");
    device.WaitIdle();
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        std::uint32_t actual = 0;
        std::memcpy(&actual, texels + tid * 4u, 4u);
        Require(actual == expected[tid], what + ": texel " + std::to_string(tid) + " is " + Hex(actual) + ", expected " + Hex(expected[tid]));
    }
}

constexpr std::array<float, 11> FloatValues{0.0f, 1.0f, 0.5f, 2.0f, 0.25f, 3.0f, 1.5f, 10.0f, 0.75f, 6.5f, 0.125f};

constexpr std::array<std::array<std::uint32_t, 4>, 7> FloatStoreEdges{{
    {0xbf800000u, 0x80000000u, 0x7fc00000u, 0xfc000000u},
    {0x7f800000u, 0x7149f2cau, 0x477fff00u, 0xf7feffe0u},
    {0x3f830000u, 0x3f818000u, 0x35800000u, 0x002f01e0u},
    {0x00000001u, 0xff800000u, 0xffc00000u, 0xfc000000u},
    {0x477c0000u, 0x4788b800u, 0x33000000u, 0x001effdfu},
    {0x36400000u, 0x477e0000u, 0x3dcccccdu, 0x5cdefc01u},
    {0x7f800001u, 0x7f810000u, 0x7fa00000u, 0xfa1f07e1u},
}};

constexpr std::array<std::array<std::uint32_t, 4>, 7> Float36StoreEdges{{
    {0xbf800000u, 0x80000000u, 0x7fc00000u, 0xfc000000u},
    {0x7f800000u, 0x7149f2cau, 0x477fff00u, 0xf7fdffc0u},
    {0x3f830000u, 0x3f818000u, 0x35800000u, 0x001e03c1u},
    {0x00000001u, 0xff800000u, 0xffc00000u, 0xfc000000u},
    {0x477c0000u, 0x4788b800u, 0x33000000u, 0x003dffbeu},
    {0x36400000u, 0x477e0000u, 0x3dcccccdu, 0x5cfdf803u},
    {0x7f800001u, 0x7f810000u, 0x7fa00000u, 0xfa3e0fc1u},
}};

constexpr std::array<std::array<std::uint32_t, 4>, 3> FloatLoadEdges{{
    {0x3e0u | (0x7c0u << 10u) | (0x03fu << 21u), 0x7f800000u, 0x7f800000u, 0x387c0000u},
    {0x001u | (0x041u << 10u) | (0x7bfu << 21u), 0x36000000u, 0x38820000u, 0x477e0000u},
    {0x3dfu | (0x001u << 10u), 0x477c0000u, 0x35800000u, 0x00000000u},
}};

std::uint32_t SmallFloat(float value, std::uint32_t mantissaBits) {
    if (value == 0.0f) return 0u;
    const auto bits = std::bit_cast<std::uint32_t>(value);
    const auto exponent = ((bits >> 23u) & 0xffu) - 127u + 15u;
    return (exponent << mantissaBits) | ((bits & 0x7fffffu) >> (23u - mantissaBits));
}

std::uint32_t FloatTexel(std::uint32_t index) {
    return SmallFloat(FloatValues[index % 11u], 5u) | (SmallFloat(FloatValues[(index + 4u) % 11u], 6u) << 10u) | (SmallFloat(FloatValues[(index + 8u) % 11u], 6u) << 21u);
}

std::uint32_t Float36Texel(std::uint32_t index) {
    return SmallFloat(FloatValues[index % 11u], 6u) | (SmallFloat(FloatValues[(index + 4u) % 11u], 6u) << 11u) | (SmallFloat(FloatValues[(index + 8u) % 11u], 5u) << 22u);
}

void CheckFloatLoad(AgcDriver::VulkanDevice& device, std::uint8_t* texels) {
    for (std::uint32_t index = 0; index < LoadWidth; ++index) {
        const auto texel = index < FloatLoadEdges.size() ? FloatLoadEdges[index][0] : FloatTexel(index);
        std::memcpy(texels + index * 4u, &texel, 4u);
    }
    Run(device, LoadXyzw, TextureDescriptor(texels, FloatFormat, SwizzleXYZ1, LoadWidth), {}, LoadGroups);
    for (std::uint32_t index = 0; index < LoadWidth; ++index) {
        std::array<std::uint32_t, 4> expected{std::bit_cast<std::uint32_t>(FloatValues[index % 11u]), std::bit_cast<std::uint32_t>(FloatValues[(index + 4u) % 11u]), std::bit_cast<std::uint32_t>(FloatValues[(index + 8u) % 11u]), std::bit_cast<std::uint32_t>(1.0f)};
        if (index < FloatLoadEdges.size()) {
            expected = {FloatLoadEdges[index][1], FloatLoadEdges[index][2], FloatLoadEdges[index][3], std::bit_cast<std::uint32_t>(1.0f)};
        }
        for (std::uint32_t component = 0; component < 4u; ++component) {
            const auto actual = Output[index * 4u + component];
            Require(actual == expected[component], "image_load of R10_G11_B11_FLOAT: texel " + std::to_string(index) + " component " + std::to_string(component) + " is " + Hex(actual) + ", expected " + Hex(expected[component]));
        }
    }
}

void CheckFloatStore(AgcDriver::VulkanDevice& device, std::uint8_t* texels) {
    std::fill(texels, texels + Threads * 4u, static_cast<std::uint8_t>(0xa5u));
    Input.fill(0u);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        Input[tid * 4u + 0u] = std::bit_cast<std::uint32_t>(FloatValues[tid % 11u]);
        Input[tid * 4u + 1u] = std::bit_cast<std::uint32_t>(FloatValues[(tid + 4u) % 11u]);
        Input[tid * 4u + 2u] = std::bit_cast<std::uint32_t>(FloatValues[(tid + 8u) % 11u]);
        if (tid < FloatStoreEdges.size()) {
            for (std::uint32_t component = 0; component < 3u; ++component) {
                Input[tid * 4u + component] = FloatStoreEdges[tid][component];
            }
        }
    }
    Run(device, StoreXyz, TextureDescriptor(texels, FloatFormat, SwizzleXYZ1, Threads), BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u)), 1);
    AgcDriver::Graphics::StorageTexture::FlushPending(reinterpret_cast<std::uintptr_t>(texels), Threads * 4u, nullptr, "test");
    device.WaitIdle();
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        std::uint32_t actual = 0;
        std::memcpy(&actual, texels + tid * 4u, 4u);
        const auto expected = tid < FloatStoreEdges.size() ? FloatStoreEdges[tid][3] : FloatTexel(tid);
        Require(actual == expected, "image_store of R10_G11_B11_FLOAT: texel " + std::to_string(tid) + " is " + Hex(actual) + ", expected " + Hex(expected));
    }
}

void CheckFloat36Store(AgcDriver::VulkanDevice& device, std::uint8_t* texels) {
    std::fill(texels, texels + Threads * 4u, static_cast<std::uint8_t>(0xa5u));
    Input.fill(0u);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        Input[tid * 4u + 0u] = std::bit_cast<std::uint32_t>(FloatValues[tid % 11u]);
        Input[tid * 4u + 1u] = std::bit_cast<std::uint32_t>(FloatValues[(tid + 4u) % 11u]);
        Input[tid * 4u + 2u] = std::bit_cast<std::uint32_t>(FloatValues[(tid + 8u) % 11u]);
        if (tid < Float36StoreEdges.size()) {
            for (std::uint32_t component = 0; component < 3u; ++component) {
                Input[tid * 4u + component] = Float36StoreEdges[tid][component];
            }
        }
    }
    Run(device, StoreXyz, TextureDescriptor(texels, NativeFloatFormat, SwizzleXYZ1, Threads), BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u)), 1);
    AgcDriver::Graphics::StorageTexture::FlushPending(reinterpret_cast<std::uintptr_t>(texels), Threads * 4u, nullptr, "test");
    device.WaitIdle();
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        std::uint32_t actual = 0;
        std::memcpy(&actual, texels + tid * 4u, 4u);
        const auto expected = tid < Float36StoreEdges.size() ? Float36StoreEdges[tid][3] : Float36Texel(tid);
        Require(actual == expected, "image_store of R11_G11_B10_FLOAT: texel " + std::to_string(tid) + " is " + Hex(actual) + ", expected " + Hex(expected));
    }
}

void CheckFloatSample(AgcDriver::VulkanDevice& device, const std::uint8_t* texels, const std::array<std::uint32_t, 4>& expected, const std::string& what, std::uint32_t format = FloatFormat) {
    Run(device, SampleLz, TextureDescriptor(texels, format, SwizzleXYZ1, Threads), PointSampler, 1);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        for (std::uint32_t component = 0; component < 4u; ++component) {
            const auto actual = Output[tid * 4u + component];
            const bool nan = (expected[component] & 0x7f800000u) == 0x7f800000u && (expected[component] & 0x7fffffu) != 0u;
            Require(nan ? std::isnan(std::bit_cast<float>(actual)) : actual == expected[component], what + ": thread " + std::to_string(tid) + " component " + std::to_string(component) + " is " + Hex(actual) + ", expected " + Hex(expected[component]));
        }
    }
}

double ChannelValue(std::uint32_t texel, std::uint32_t swizzle, std::uint32_t component) {
    const auto selector = (swizzle >> (component * 3u)) & 7u;
    if (selector == 0u) return 0.0;
    if (selector == 1u) return 1.0;
    return static_cast<double>(Field(texel, selector - 4u)) / (selector == 6u ? 1023.0 : 2047.0);
}

void CheckSample(AgcDriver::VulkanDevice& device, const std::uint8_t* texels, std::span<const std::uint32_t> code, std::uint32_t step, std::uint32_t start, std::uint32_t swizzle, const std::array<std::uint32_t, 4>& sampler, bool linear, bool wrap, const std::string& what, const std::array<std::uint32_t, 8>& second = {}) {
    Run(device, code, TextureDescriptor(texels, UnormFormat, swizzle, LoadWidth), sampler, 1, second);
    const auto texelAt = [&](std::int64_t index) {
        const auto width = static_cast<std::int64_t>(LoadWidth);
        const auto addressed = wrap ? ((index % width) + width) % width : std::clamp<std::int64_t>(index, 0, width - 1);
        std::uint32_t texel = 0;
        std::memcpy(&texel, texels + addressed * 4u, 4u);
        return texel;
    };
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto x = (static_cast<double>(tid) * static_cast<double>(std::bit_cast<float>(step)) + static_cast<double>(std::bit_cast<float>(start))) * LoadWidth;
        for (std::uint32_t component = 0; component < 4u; ++component) {
            double expected = 0.0;
            if (linear) {
                const auto centre = x - 0.5;
                const auto first = static_cast<std::int64_t>(std::floor(centre));
                const auto weight = std::nearbyint((centre - std::floor(centre)) * 256.0) / 256.0;
                const auto left = ChannelValue(texelAt(first), swizzle, component);
                const auto right = ChannelValue(texelAt(first + 1), swizzle, component);
                expected = left + (right - left) * weight;
            } else {
                expected = ChannelValue(texelAt(static_cast<std::int64_t>(std::floor(x))), swizzle, component);
            }
            const auto actual = static_cast<double>(std::bit_cast<float>(Output[tid * 4u + component]));
            Require(std::fabs(actual - expected) <= SampleTolerance * std::max(1.0, std::fabs(expected)), what + ": thread " + std::to_string(tid) + " component " + std::to_string(component) + " is " + std::to_string(actual) + ", expected " + std::to_string(expected));
        }
    }
}

void CheckUnormLoadD16(AgcDriver::VulkanDevice& device, const std::uint8_t* texels, std::uint32_t swizzle, const std::string& what) {
    Run(device, LoadD16, TextureDescriptor(texels, UnormFormat, swizzle, LoadWidth), {}, LoadGroups);
    for (std::uint32_t index = 0; index < LoadWidth; ++index) {
        for (std::uint32_t component = 0; component < 4u; ++component) {
            const auto actual = ResultHalf(index, component);
            const auto expected = ChannelValue(LoadTexel(index), swizzle, component);
            const auto tolerance = expected == 0.0 || expected == 1.0 ? 0.0 : std::ldexp(1.0, std::ilogb(expected) - 10);
            const auto value = static_cast<double>(std::bit_cast<float>(HalfToFloatBits(actual)));
            Require((actual & 0x8000u) == 0u && std::fabs(value - expected) <= tolerance, what + ": texel " + std::to_string(index) + " component " + std::to_string(component) + " is " + Hex(actual) + ", expected " + std::to_string(expected) + " within one half ULP");
        }
        Require(Output[index * 4u + 2u] == 0u && Output[index * 4u + 3u] == 0u, what + ": texel " + std::to_string(index) + " writes more than two result dwords");
    }
}

struct FloatLayout {
    std::uint32_t format;
    std::array<std::uint32_t, 3> offsets;
    std::array<std::uint32_t, 3> mantissas;
    std::size_t loadOffset;
    std::size_t storeOffset;
    const char* name;
};

constexpr std::array<FloatLayout, 2> FloatLayouts{{
    {FloatFormat, {0u, 10u, 21u}, {5u, 6u, 6u}, 49152, 57344, "R10_G11_B11_FLOAT"},
    {NativeFloatFormat, {0u, 11u, 22u}, {6u, 6u, 5u}, 53248, 58368, "R11_G11_B10_FLOAT"},
}};

constexpr std::array<std::array<std::uint32_t, 3>, 8> HalfStoreEdges{{
    {0xbc00u, 0x8000u, 0x7e00u},
    {0x7c00u, 0x7bffu, 0xfc00u},
    {0x3c01u, 0x3c10u, 0x3c30u},
    {0x0001u, 0x03ffu, 0x0400u},
    {0xfe00u, 0x7c01u, 0x7dffu},
    {0x3bffu, 0x7800u, 0x7bf8u},
    {0x0010u, 0x0200u, 0x3c08u},
    {0x7bf0u, 0x1400u, 0x3c18u},
}};

std::uint32_t SmallFloatField(std::uint32_t index, std::uint32_t component, std::uint32_t mantissa) {
    constexpr std::array<std::uint32_t, 8> exponents{0u, 0u, 0u, 1u, 15u, 30u, 31u, 31u};
    const auto maximum = (1u << mantissa) - 1u;
    const std::array<std::uint32_t, 8> mantissas{0u, 1u, maximum, 0u, 0u, maximum, 0u, 1u};
    const auto special = (index + component * 3u) % 8u;
    if (index < 64u) return (exponents[special] << mantissa) | mantissas[special];
    return ((index * 2654435761u) >> (component * 7u + 3u)) & ((1u << (mantissa + 5u)) - 1u);
}

std::uint32_t ExactHalf(float value) {
    if (value == 0.0f) return 0u;
    const auto bits = std::bit_cast<std::uint32_t>(value);
    return ((((bits >> 23u) & 0xffu) - 112u) << 10u) | ((bits & 0x7fffffu) >> 13u);
}

void CheckFloatLoadD16(AgcDriver::VulkanDevice& device, std::uint8_t* block, const FloatLayout& layout, bool storage) {
    auto* texels = block + layout.loadOffset;
    const auto texelAt = [&](std::uint32_t index) {
        std::uint32_t texel = 0;
        for (std::uint32_t component = 0; component < 3u; ++component) texel |= SmallFloatField(index, component, layout.mantissas[component]) << layout.offsets[component];
        return texel;
    };
    for (std::uint32_t index = 0; index < D16Width; ++index) {
        const auto texel = texelAt(index);
        std::memcpy(texels + index * 4u, &texel, 4u);
    }
    const auto what = std::string(storage ? "image_load d16 then image_store d16 of " : "image_load d16 of ") + layout.name;
    Run(device, storage ? std::span<const std::uint32_t>(LoadStoreD16) : std::span<const std::uint32_t>(LoadD16), TextureDescriptor(texels, layout.format, SwizzleXYZ1, D16Width), {}, D16Groups);
    for (std::uint32_t index = 0; index < D16Width; ++index) {
        for (std::uint32_t component = 0; component < 4u; ++component) {
            const auto actual = ResultHalf(index, component);
            auto expected = storage ? 0u : 0x3c00u;
            if (component < 3u) {
                const auto mantissa = layout.mantissas[component];
                const auto field = SmallFloatField(index, component, mantissa);
                expected = ((field >> mantissa) << 10u) | ((field & ((1u << mantissa) - 1u)) << (10u - mantissa));
            }
            Require(HalfNan(expected) ? HalfNan(actual) : actual == expected, what + ": texel " + std::to_string(index) + " component " + std::to_string(component) + " is " + Hex(actual) + ", expected " + Hex(expected));
        }
        Require(Output[index * 4u + 2u] == 0u && Output[index * 4u + 3u] == 0u, what + ": texel " + std::to_string(index) + " writes more than two result dwords");
    }
    if (!storage) return;
    AgcDriver::Graphics::StorageTexture::FlushPending(reinterpret_cast<std::uintptr_t>(texels), D16Width * 4u, nullptr, "test");
    device.WaitIdle();
    for (std::uint32_t index = 0; index < D16Width; ++index) {
        std::uint32_t actual = 0;
        std::memcpy(&actual, texels + index * 4u, 4u);
        for (std::uint32_t component = 0; component < 3u; ++component) {
            const auto mantissa = layout.mantissas[component];
            const auto mask = (1u << (mantissa + 5u)) - 1u;
            const auto field = (actual >> layout.offsets[component]) & mask;
            const auto expected = SmallFloatField(index, component, mantissa);
            const auto nan = [&](std::uint32_t value) { return (value >> mantissa) == 31u && (value & ((1u << mantissa) - 1u)) != 0u; };
            Require(nan(expected) ? nan(field) : field == expected, what + ": texel " + std::to_string(index) + " is " + Hex(actual) + " after the round trip, expected " + Hex(texelAt(index)));
        }
    }
}

void CheckFloatStoreD16(AgcDriver::VulkanDevice& device, std::uint8_t* block, const FloatLayout& layout, std::uint32_t dmask) {
    auto* written = block + layout.storeOffset;
    auto* reference = written + 256u;
    std::array<std::array<std::uint32_t, 3>, Threads> halves{};
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        halves[tid] = tid < HalfStoreEdges.size() ? HalfStoreEdges[tid] : std::array<std::uint32_t, 3>{ExactHalf(FloatValues[tid % 11u]), ExactHalf(FloatValues[(tid + 4u) % 11u]), ExactHalf(FloatValues[(tid + 8u) % 11u])};
    }
    const auto store = [&](std::uint8_t* target, std::span<const std::uint32_t> code, bool d16) {
        std::fill(target, target + Threads * 4u, static_cast<std::uint8_t>(0xa5u));
        Input.fill(0u);
        for (std::uint32_t tid = 0; tid < Threads; ++tid) {
            std::uint32_t slot = 0;
            for (std::uint32_t component = 0; component < 3u; ++component) {
                if (((dmask >> component) & 1u) == 0u) continue;
                if (d16) {
                    Input[tid * 4u + slot / 2u] |= halves[tid][component] << ((slot % 2u) * 16u);
                } else {
                    Input[tid * 4u + slot] = HalfToFloatBits(halves[tid][component]);
                }
                ++slot;
            }
        }
        Run(device, code, TextureDescriptor(target, layout.format, SwizzleXYZ1, Threads), BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u)), 1);
        AgcDriver::Graphics::StorageTexture::FlushPending(reinterpret_cast<std::uintptr_t>(target), Threads * 4u, nullptr, "test");
        device.WaitIdle();
    };
    store(reference, dmask == 0x7u ? std::span<const std::uint32_t>(StoreXyz) : std::span<const std::uint32_t>(StoreXz), false);
    store(written, dmask == 0x7u ? std::span<const std::uint32_t>(StoreD16) : std::span<const std::uint32_t>(StoreXzD16), true);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        std::uint32_t actual = 0;
        std::uint32_t widened = 0;
        std::memcpy(&actual, written + tid * 4u, 4u);
        std::memcpy(&widened, reference + tid * 4u, 4u);
        const auto what = std::string("image_store d16 dmask:") + Hex(dmask) + " of " + layout.name + ": texel " + std::to_string(tid);
        if (tid >= HalfStoreEdges.size()) {
            std::uint32_t expected = 0;
            for (std::uint32_t component = 0; component < 3u; ++component) {
                if (((dmask >> component) & 1u) != 0u) expected |= SmallFloat(FloatValues[(tid + component * 4u) % 11u], layout.mantissas[component]) << layout.offsets[component];
            }
            Require(actual == expected, what + " is " + Hex(actual) + ", expected " + Hex(expected));
        }
        Require(actual == widened, what + " is " + Hex(actual) + ", but the 32-bit store of the same values wrote " + Hex(widened));
    }
}

void CheckConvertedPreparation(AgcDriver::VulkanDevice& device, const std::uint8_t* texels) {
    std::vector<std::uint32_t> userData(24, 0u);
    const auto texture = TextureDescriptor(texels, UnormFormat, SwizzleXYZ1, LoadWidth);
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    std::copy(PointSampler.begin(), PointSampler.end(), userData.begin() + 12);
    const std::span<const std::uint32_t> code = SampleAt;
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {true, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    auto converted = request;
    converted.context.convertedSamples = true;
    const auto convertedMode = [](const ShaderRecompiler::ImageResource& mode) { return mode.conversionFormat == ShaderRecompiler::IrBufferFormat::Format11_11_10UNorm; };
    const auto plain = ShaderRecompiler::GetResourcePlan(request);
    Require(plain->info.images.size() == 1u && std::ranges::none_of(plain->info.runtimeImageModes.at(0), convertedMode), "a sampled image is prepared with converted-sample modes before a converted descriptor was seen");
    const auto prepared = ShaderRecompiler::GetResourcePlan(converted);
    Require(prepared->info.images.size() == 1u && std::ranges::count_if(prepared->info.runtimeImageModes.at(0), convertedMode) == 1, "a sampled image is not prepared with the converted unorm sample mode once a converted descriptor was seen");
    const auto handle = ShaderRecompiler::PrepareShader(request);
    Require(!ShaderRecompiler::PreparedShaderInvocation::TryCreate(converted, handle).has_value(), "an artifact prepared without converted-sample modes matches a request that asks for them");
    const auto invocation = ShaderRecompiler::PreparedShaderInvocation::TryCreate(request, handle);
    Require(invocation.has_value(), "the prepared artifact does not match its own request");
    ShaderRecompiler::SrtRuntime runtime;
    runtime.userData = userData;
    runtime.shaderBase = request.shader.codeAddress;
    std::string reason;
    try {
        static_cast<void>(invocation->Capture(runtime));
    } catch (const ShaderRecompiler::ConvertedSampleRequired& error) {
        reason = error.what();
    }
    Require(!reason.empty(), "capturing a converted descriptor through an artifact prepared without converted-sample modes does not ask for them");
    const auto convertedHandle = ShaderRecompiler::PrepareShader(converted);
    const auto convertedInvocation = ShaderRecompiler::PreparedShaderInvocation::TryCreate(converted, convertedHandle);
    Require(convertedInvocation.has_value(), "the artifact prepared with converted-sample modes does not match its request");
    static_cast<void>(convertedInvocation->Capture(runtime));
}

void RequireRefused(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::uint8_t* texels, std::uint32_t swizzle, const std::array<std::uint32_t, 4>& extra, const std::string& reason, const std::string& what, std::uint32_t format = UnormFormat) {
    std::string refusal;
    try {
        Run(device, code, TextureDescriptor(texels, format, swizzle, LoadWidth), extra, 1);
    } catch (const std::exception& error) {
        refusal = error.what();
    }
    Require(refusal.find(reason) != std::string::npos, what + " of a converted image was not refused: " + refusal);
}

struct UnsignedPackedLayout {
    std::array<std::uint32_t, 4> widths;
    std::array<std::uint32_t, 4> offsets;
    bool unorm;
    std::uint32_t components;
};

UnsignedPackedLayout UnsignedLayout(std::uint32_t format) {
    return format == 37u || format == 41u ? UnsignedPackedLayout{{10u, 11u, 11u, 0u}, {0u, 10u, 21u, 0u}, format == 37u, 3u}
                                        : UnsignedPackedLayout{{2u, 10u, 10u, 10u}, {0u, 2u, 12u, 22u}, format == 44u, 4u};
}

std::uint32_t UnsignedTexel(std::uint32_t index, const UnsignedPackedLayout& layout) {
    if (index < 32u) return 1u << index;
    if (index == 32u) return 0u;
    if (index == 33u) return 0xffffffffu;
    std::uint32_t value = 0u;
    for (std::uint32_t channel = 0u; channel < layout.components; ++channel) {
        const auto maximum = (1u << layout.widths[channel]) - 1u;
        const std::array boundaries{0u, 1u, maximum - 1u, maximum, maximum / 2u, maximum / 2u + 1u};
        value |= boundaries[(index + channel) % boundaries.size()] << layout.offsets[channel];
    }
    return value;
}

Expected UnsignedSelected(std::uint32_t texel, const UnsignedPackedLayout& layout, std::uint32_t selector) {
    if (selector == 0u) return {0u, 0u};
    if (selector == 1u) return {layout.unorm ? 0x3f800000u : 1u, 0u};
    const auto channel = (selector - 4u) % layout.components;
    const auto maximum = (1u << layout.widths[channel]) - 1u;
    const auto field = (texel >> layout.offsets[channel]) & maximum;
    if (!layout.unorm) return {field, 0u};
    return {std::bit_cast<std::uint32_t>(static_cast<float>(static_cast<double>(field) / maximum)), field == 0u || field == maximum ? 0u : DivisionUlps};
}

void CheckUnsignedPacked32(AgcDriver::VulkanDevice& device, std::uint8_t* texels, std::uint32_t format) {
    const auto layout = UnsignedLayout(format);
    const auto identity = layout.components == 3u ? SwizzleXYZ1 : SwizzleXYZW;
    const auto reverse = layout.components == 3u ? SwizzleZYX1 : 0x977u;
    const auto label = "unsigned packed32 format " + std::to_string(format);
    alignas(256) static constexpr std::array sampleCenters{SampleAtCode(0x3a000000u, 0x39800000u), SampleAtCode(0x3a000000u, 0x3c820000u)};
    for (std::uint32_t index = 0u; index < LoadWidth; ++index) {
        const auto value = UnsignedTexel(index, layout);
        std::memcpy(texels + index * 4u, &value, 4u);
    }
    const auto check = [&](std::uint32_t swizzle, std::uint32_t mask, const std::string& operation, std::uint32_t count = LoadWidth, std::uint32_t first = 0u) {
        for (std::uint32_t index = 0u; index < count; ++index) {
            std::uint32_t slot = 0u;
            for (std::uint32_t channel = 0u; channel < 4u; ++channel) {
                if ((mask & (1u << channel)) == 0u) continue;
                const auto expected = UnsignedSelected(UnsignedTexel(index + first, layout), layout, (swizzle >> (channel * 3u)) & 7u);
                const auto actual = Output[index * 4u + slot++];
                const auto distance = actual > expected.bits ? actual - expected.bits : expected.bits - actual;
                Require(distance <= expected.ulps, label + " " + operation + " texel " + std::to_string(index) + " channel " + std::to_string(channel) + " is " + Hex(actual) + ", expected " + Hex(expected.bits));
            }
        }
    };
    for (const auto swizzle : {identity, reverse, SwizzleX011}) {
        Run(device, LoadXyzw, TextureDescriptor(texels, format, swizzle, LoadWidth), {}, LoadGroups);
        check(swizzle, 0xfu, "load");
        Run(device, LoadXy, TextureDescriptor(texels, format, swizzle, LoadWidth), {}, LoadGroups);
        check(swizzle, 0x3u, "load DMASK");
        for (std::uint32_t pass = 0u; pass < sampleCenters.size(); ++pass) {
            Run(device, sampleCenters[pass], TextureDescriptor(texels, format, swizzle, LoadWidth), PointSampler, 1u);
            check(swizzle, 0xfu, "point sample", Threads, pass * Threads);
        }
    }
    if (layout.unorm) {
        Run(device, SampleOffGrid, TextureDescriptor(texels, format, reverse, LoadWidth), BilinearSampler, 1u);
        for (std::uint32_t index = 0u; index < Threads; ++index) {
            const auto coordinate = (static_cast<double>(index) * std::bit_cast<float>(OffGridStep) + std::bit_cast<float>(SampleStart)) * LoadWidth - 0.5;
            const auto left = static_cast<std::uint32_t>(std::floor(coordinate));
            const auto weight = std::nearbyint((coordinate - std::floor(coordinate)) * 256.0) / 256.0;
            for (std::uint32_t channel = 0u; channel < 4u; ++channel) {
                const auto selector = (reverse >> (channel * 3u)) & 7u;
                const auto a = std::bit_cast<float>(UnsignedSelected(UnsignedTexel(std::min(left, LoadWidth - 1u), layout), layout, selector).bits);
                const auto b = std::bit_cast<float>(UnsignedSelected(UnsignedTexel(std::min(left + 1u, LoadWidth - 1u), layout), layout, selector).bits);
                const auto expected = a + (b - a) * weight;
                Require(std::abs(std::bit_cast<float>(Output[index * 4u + channel]) - expected) <= (expected == 0.0 || expected == 1.0 ? 0.0 : SampleTolerance), label + " bilinear sample channel " + std::to_string(channel));
            }
        }
    }
    if (layout.components == 3u) {
        Run(device, LoadXyzw, TextureDescriptor(texels, format, SwizzleXYZW, LoadWidth), {}, LoadGroups);
        check(SwizzleXYZW, 0xfu, "load of the missing W through an identity DST_SEL");
        Run(device, LoadXy, TextureDescriptor(texels, format, SwizzleXYZW, LoadWidth), {}, LoadGroups);
        check(SwizzleXYZW, 0x3u, "load DMASK through an identity DST_SEL that selects the missing W");
    }
    if (layout.unorm && layout.components == 3u) {
        RequireRefused(device, LoadXyzw, texels, 7u | (5u << 3u) | (6u << 6u) | (4u << 9u), {}, "selects a channel the converted image format does not have", label + " missing W through a DST_SEL that is not the identity", format);
        RequireRefused(device, sampleCenters[0], texels, SwizzleXYZW, PointSampler, "selects a channel the converted image format does not have", label + " sample of the missing W through an identity DST_SEL", format);
        RequireRefused(device, LoadSample, texels, SwizzleXYZW, PointSampler, "selects a channel the converted image format does not have", label + " load and sample of one image through an identity DST_SEL", format);
    }
    alignas(256) static constexpr auto storeAll = StoreCode(0xfu, 0u);
    for (std::uint32_t pass = 0u; pass < (layout.components == 3u ? 5u : 4u); ++pass) {
        const auto swizzle = pass == 2u ? reverse : pass == 4u ? SwizzleXYZW : identity;
        const auto mask = pass == 3u ? 0x5u : pass == 4u ? 0x7u : 0xfu;
        auto* target = texels + StoreOffset;
        std::fill(target - 256u, target + Threads * 4u + 256u, static_cast<std::uint8_t>(0xa5u));
        std::array<std::uint32_t, Threads> expected{};
        Input.fill(0u);
        for (std::uint32_t tid = 0u; tid < Threads; ++tid) {
            const auto raw = UnsignedTexel(pass == 0u ? tid : tid + 32u, layout);
            std::uint32_t slot = 0u;
            for (std::uint32_t channel = 0u; channel < 4u; ++channel) {
                if ((mask & (1u << channel)) == 0u) continue;
                const auto selector = (swizzle >> (channel * 3u)) & 7u;
                const auto value = UnsignedSelected(raw, layout, selector);
                Input[tid * 4u + slot++] = value.bits;
                if (selector >= 4u) {
                    const auto field = (selector - 4u) % layout.components;
                    const auto maximum = (1u << layout.widths[field]) - 1u;
                    expected[tid] |= (layout.unorm ? StoreField(value.bits, maximum) : value.bits & maximum) << layout.offsets[field];
                }
            }
        }
        Run(device, mask == 0x5u ? StoreXz : mask == 0x7u ? StoreXyz : storeAll, TextureDescriptor(target, format, swizzle, Threads), BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u)), 1u);
        AgcDriver::Graphics::StorageTexture::FlushPending(reinterpret_cast<std::uintptr_t>(target), Threads * 4u, nullptr, "test");
        device.WaitIdle();
        for (std::uint32_t tid = 0u; tid < Threads; ++tid) {
            std::uint32_t actual = 0u;
            std::memcpy(&actual, target + tid * 4u, 4u);
            Require(actual == expected[tid], label + " store pass " + std::to_string(pass) + " texel " + std::to_string(tid) + " is " + Hex(actual) + ", expected " + Hex(expected[tid]));
        }
        Require(std::all_of(target - 256u, target, [](auto byte) { return byte == 0xa5u; }) && std::all_of(target + Threads * 4u, target + Threads * 4u + 256u, [](auto byte) { return byte == 0xa5u; }), label + " store overwrote guards");
    }
    std::cout << label << " loads, samples, stores and guards passed\n";
}

struct ScaledPackedLayout {
    std::array<std::uint32_t, 4> widths;
    std::array<std::uint32_t, 4> offsets;
    std::uint32_t components;
};

ScaledPackedLayout ScaledLayout(std::uint32_t format) {
    if (format == 46u || format == 47u) return ScaledPackedLayout{{2u, 10u, 10u, 10u}, {0u, 2u, 12u, 22u}, 4u};
    if (format == 39u || format == 40u) return ScaledPackedLayout{{10u, 11u, 11u, 0u}, {0u, 10u, 21u, 0u}, 3u};
    return ScaledPackedLayout{{11u, 11u, 10u, 0u}, {0u, 11u, 22u, 0u}, 3u};
}

std::uint32_t ScaledTexel(std::uint32_t index, const ScaledPackedLayout& layout) {
    if (index < 32u) return 1u << index;
    if (index == 32u) return 0u;
    if (index == 33u) return 0xffffffffu;
    std::uint32_t value = 0u;
    for (std::uint32_t channel = 0u; channel < layout.components; ++channel) {
        const auto maximum = (1u << layout.widths[channel]) - 1u;
        const std::array boundaries{0u, 1u, maximum - 1u, maximum, maximum / 2u, maximum / 2u + 1u};
        value |= boundaries[(index + channel) % boundaries.size()] << layout.offsets[channel];
    }
    return value;
}

Expected ScaledSelected(std::uint32_t texel, const ScaledPackedLayout& layout, std::uint32_t selector, bool sscaled) {
    if (selector == 0u) return {0u, 0u};
    if (selector == 1u) return {0x3f800000u, 0u};
    const auto channel = (selector - 4u) % layout.components;
    const auto maximum = (1u << layout.widths[channel]) - 1u;
    const auto field = (texel >> layout.offsets[channel]) & maximum;
    if (!sscaled) return {std::bit_cast<std::uint32_t>(static_cast<float>(field)), 0u};
    const auto signedField = static_cast<std::int32_t>(field | ((field & (1u << (layout.widths[channel] - 1u))) != 0u ? ~maximum : 0u));
    return {std::bit_cast<std::uint32_t>(static_cast<float>(signedField)), 0u};
}

void CheckScaledPacked32(AgcDriver::VulkanDevice& device, std::uint8_t* texels, std::uint32_t format) {
    const auto layout = ScaledLayout(format);
    const bool sscaled = format == 33u || format == 40u || format == 47u;
    const auto identity = layout.components == 3u ? SwizzleXYZ1 : SwizzleXYZW;
    const auto reverse = layout.components == 3u ? SwizzleZYX1 : 0x977u;
    const auto label = "scaled packed32 format " + std::to_string(format);
    alignas(256) static constexpr std::array sampleCenters{SampleAtCode(0x3a000000u, 0x39800000u), SampleAtCode(0x3a000000u, 0x3c820000u)};
    for (std::uint32_t index = 0u; index < LoadWidth; ++index) {
        const auto value = ScaledTexel(index, layout);
        std::memcpy(texels + index * 4u, &value, 4u);
    }
    const auto check = [&](std::uint32_t swizzle, std::uint32_t mask, const std::string& operation, std::uint32_t count = LoadWidth, std::uint32_t first = 0u) {
        for (std::uint32_t index = 0u; index < count; ++index) {
            std::uint32_t slot = 0u;
            for (std::uint32_t channel = 0u; channel < 4u; ++channel) {
                if ((mask & (1u << channel)) == 0u) continue;
                const auto expected = ScaledSelected(ScaledTexel(index + first, layout), layout, (swizzle >> (channel * 3u)) & 7u, sscaled);
                const auto actual = Output[index * 4u + slot++];
                Require(actual == expected.bits, label + " " + operation + " texel " + std::to_string(index) + " channel " + std::to_string(channel) + " is " + Hex(actual) + ", expected " + Hex(expected.bits));
            }
        }
    };
    for (const auto swizzle : {identity, reverse, SwizzleX011}) {
        Run(device, LoadXyzw, TextureDescriptor(texels, format, swizzle, LoadWidth), {}, LoadGroups);
        check(swizzle, 0xfu, "load");
        Run(device, LoadXy, TextureDescriptor(texels, format, swizzle, LoadWidth), {}, LoadGroups);
        check(swizzle, 0x3u, "load DMASK");
        for (std::uint32_t pass = 0u; pass < sampleCenters.size(); ++pass) {
            Run(device, sampleCenters[pass], TextureDescriptor(texels, format, swizzle, LoadWidth), PointSampler, 1u);
            check(swizzle, 0xfu, "point sample", Threads, pass * Threads);
        }
    }
    Run(device, SampleOffGrid, TextureDescriptor(texels, format, reverse, LoadWidth), BilinearSampler, 1u);
    for (std::uint32_t index = 0u; index < Threads; ++index) {
        const auto coordinate = (static_cast<double>(index) * std::bit_cast<float>(OffGridStep) + std::bit_cast<float>(SampleStart)) * LoadWidth - 0.5;
        const auto left = static_cast<std::uint32_t>(std::floor(coordinate));
        const auto weight = std::nearbyint((coordinate - std::floor(coordinate)) * 256.0) / 256.0;
        for (std::uint32_t channel = 0u; channel < 4u; ++channel) {
            const auto selector = (reverse >> (channel * 3u)) & 7u;
            const auto a = std::bit_cast<float>(ScaledSelected(ScaledTexel(std::min(left, LoadWidth - 1u), layout), layout, selector, sscaled).bits);
            const auto b = std::bit_cast<float>(ScaledSelected(ScaledTexel(std::min(left + 1u, LoadWidth - 1u), layout), layout, selector, sscaled).bits);
            const auto expected = a + (b - a) * weight;
            const auto tolerance = a == b ? 0.0 : SampleTolerance * std::max({1.0, std::abs(static_cast<double>(a)), std::abs(static_cast<double>(b))});
            const auto actual = std::bit_cast<float>(Output[index * 4u + channel]);
            Require(std::abs(actual - expected) <= tolerance, label + " bilinear sample texel " + std::to_string(index) + " channel " + std::to_string(channel) + " is " + std::to_string(actual) + ", expected " + std::to_string(expected));
        }
    }
    if (layout.components == 3u) {
        Run(device, LoadXyzw, TextureDescriptor(texels, format, SwizzleXYZW, LoadWidth), {}, LoadGroups);
        check(SwizzleXYZW, 0xfu, "load of the missing W through an identity DST_SEL");
        Run(device, LoadXy, TextureDescriptor(texels, format, SwizzleXYZW, LoadWidth), {}, LoadGroups);
        check(SwizzleXYZW, 0x3u, "load DMASK through an identity DST_SEL that selects the missing W");
    }
    RequireRefused(device, GatherHorizontal, texels, identity, PointSampler, "horizontally gathering", label + " image_gather4h", format);
    RequireRefused(device, GetLod, texels, identity, PointSampler, "querying LOD of a converted image", label + " image_get_lod", format);
    alignas(256) static constexpr auto storeAll = StoreCode(0xfu, 0u);
    Input.fill(0u);
    RequireRefused(device, storeAll, texels + StoreOffset, SwizzleXYZW, BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u)), "converted scaled image", label + " store", format);
    std::cout << label << " loads and samples passed, stores refused\n";
}

void CheckPacked16(AgcDriver::VulkanDevice& device, std::uint8_t* texels, std::uint32_t format) {
    const std::array<std::uint32_t, 4> widths = format == 133u ? std::array{5u, 6u, 5u, 0u} : format == 134u ? std::array{5u, 5u, 5u, 1u} : format == 135u ? std::array{1u, 5u, 5u, 5u} : std::array{4u, 4u, 4u, 4u};
    const std::array<std::uint32_t, 4> offsets = format == 133u ? std::array{0u, 5u, 11u, 0u} : format == 134u ? std::array{0u, 5u, 10u, 15u} : format == 135u ? std::array{0u, 1u, 6u, 11u} : std::array{0u, 4u, 8u, 12u};
    for (std::uint32_t index = 0; index < LoadWidth; ++index) {
        const auto value = static_cast<std::uint16_t>(index < 16u ? 1u << index : index < 32u ? ((index & 1u) != 0u ? 0xffffu : 0u) : index * 4051u + 0x39d7u);
        std::memcpy(texels + index * 2u, &value, 2u);
    }
    Run(device, LoadXyzw, TextureDescriptor(texels, format, SwizzleXYZW, LoadWidth), {}, LoadGroups);
    for (std::uint32_t index = 0; index < LoadWidth; ++index) {
        const auto value = static_cast<std::uint16_t>(index < 16u ? 1u << index : index < 32u ? ((index & 1u) != 0u ? 0xffffu : 0u) : index * 4051u + 0x39d7u);
        for (std::uint32_t component = 0; component < 4u; ++component) {
            const auto bits = widths[component] == 0u ? widths[0] : widths[component];
            const auto maximum = (1u << bits) - 1u;
            const auto actual = Output[index * 4u + component];
            Require(std::isfinite(std::bit_cast<float>(actual)) && StoreField(actual, maximum) == ((value >> offsets[component]) & maximum), "packed image_load has the wrong channel for format " + std::to_string(format));
        }
    }
    auto* target = texels + RoundTripOffset;
    std::fill_n(target - 16, LoadWidth * 2u + 32u, std::uint8_t{0xa5});
    alignas(256) static constexpr std::array<std::uint32_t, 10> roundTrip{
        0x7e080218u, 0x343c0885u, 0x4a3c3d00u, 0x7e3e0280u, 0xf0001f08u, 0x00010a1eu, 0xbf8c3f70u, 0xf0201f08u,
        0x00040a1eu, 0xbf810000u,
    };
    Run(device, roundTrip, TextureDescriptor(texels, format, SwizzleXYZW, LoadWidth), {}, LoadGroups, TextureDescriptor(target, format, SwizzleXYZW, LoadWidth));
    AgcDriver::Graphics::StorageTexture::FlushPending(reinterpret_cast<std::uintptr_t>(target), LoadWidth * 2u, nullptr, "test");
    device.WaitIdle();
    Require(std::all_of(target - 16, target, [](auto byte) { return byte == 0xa5; }) && std::all_of(target + LoadWidth * 2u, target + LoadWidth * 2u + 16u, [](auto byte) { return byte == 0xa5; }), "packed round trip changed guard bytes");
    Require(std::memcmp(texels, target, LoadWidth * 2u) == 0, "packed image load/store changed guest bytes for format " + std::to_string(format));
    alignas(256) static constexpr auto store = StoreCode(0xfu, 0u);
    auto* written = texels + StoreOffset;
    alignas(256) static constexpr auto storeHalf = StoreCode(0xfu, D16);
    const bool tiesUp = format == 133u || format == 134u || format == 136u;
    const std::array halfwayInputs{std::nextafter(0.5f, 0.0f), 0.5f, std::nextafter(0.5f, 1.0f)};
    constexpr std::array halfValues{0x0000u, 0x3c00u, 0x3800u, 0x3400u, 0xbc00u, 0x4000u, 0x7c00u, 0x7e00u, 0x37ffu, 0x3801u};
    constexpr std::array halfFloats{0.0f, 1.0f, 0.5f, 0.25f, -1.0f, 2.0f, INFINITY, NAN, 0.499755859375f, 0.50048828125f};
    for (std::uint32_t pass = 0; pass < 5u; ++pass) {
        std::fill_n(written - 16, Threads * 2u + 32u, std::uint8_t{0xa5});
        const auto swizzle = pass == 3u ? SwizzleZYX1 : SwizzleXYZW;
        const auto dmask = pass == 4u ? 0x5u : 0xfu;
        std::array<std::uint16_t, Threads> expected{};
        Input.fill(0u);
        for (std::uint32_t tid = 0; tid < Threads; ++tid) {
            std::uint32_t slot = 0;
            for (std::uint32_t component = 0; component < 4u; ++component) {
                if (((dmask >> component) & 1u) == 0u) continue;
                auto value = StoreValues[(tid + component * 3u + pass * 4u) % StoreValues.size()];
                if (tid == 0u) value = std::bit_cast<std::uint32_t>(pass == 0u ? std::array{1.0f, 0.5f, 0.25f, 1.0f}[component] : std::array{0.25f, 1.0f, 0.5f, 0.0f}[component]);
                if (pass == 0u && tid > 0u && tid <= halfwayInputs.size() && widths[component] == 1u) {
                    value = std::bit_cast<std::uint32_t>(halfwayInputs[tid - 1u]);
                }
                if (pass == 2u) {
                    const auto index = (tid + component * 3u) % halfValues.size();
                    value = std::bit_cast<std::uint32_t>(halfFloats[index]);
                    Input[tid * 4u + slot / 2u] |= halfValues[index] << ((slot % 2u) * 16u);
                } else {
                    Input[tid * 4u + slot] = value;
                }
                ++slot;
                const auto selected = (swizzle >> (component * 3u)) & 7u;
                if (selected >= 4u && widths[selected - 4u] != 0u) {
                    const auto field = selected - 4u;
                    const auto maximum = (1u << widths[field]) - 1u;
                    const auto stored = tiesUp ? Packed16StoreField(value, maximum) : StoreField(value, maximum);
                    expected[tid] |= static_cast<std::uint16_t>(stored << offsets[field]);
                }
            }
        }
        auto* reference = texels + FloatOffset;
        std::memcpy(reference, expected.data(), Threads * 2u);
        Run(device, SampleLz, TextureDescriptor(reference, format, SwizzleXYZW, Threads), PointSampler, 1);
        std::array<std::uint32_t, 4> sampled{};
        std::copy_n(Output.begin(), 4u, sampled.begin());
        const auto descriptor = TextureDescriptor(written, format, SwizzleXYZW, Threads);
        Run(device, pass == 2u ? storeHalf : pass == 4u ? StoreXz : store, TextureDescriptor(written, format, swizzle, Threads), BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u)), 1);
        Run(device, SampleLz, descriptor, PointSampler, 1);
        for (std::uint32_t tid = 0; tid < Threads; ++tid) {
            for (std::uint32_t component = 0; component < 4u; ++component) Require(Output[tid * 4u + component] == sampled[component], "sample after packed store differs for format " + std::to_string(format));
        }
        AgcDriver::Graphics::StorageTexture::FlushPending(reinterpret_cast<std::uintptr_t>(written), Threads * 2u, nullptr, "test");
        device.WaitIdle();
        Require(std::all_of(written - 16, written, [](auto byte) { return byte == 0xa5; }) && std::all_of(written + Threads * 2u, written + Threads * 2u + 16u, [](auto byte) { return byte == 0xa5; }), "packed image_store changed guard bytes");
        for (std::uint32_t tid = 0; tid < Threads; ++tid) {
            std::uint16_t actual = 0;
            std::memcpy(&actual, written + tid * 2u, sizeof(actual));
            Require(actual == expected[tid], "packed image_store write-back differs for format " + std::to_string(format) +
                        ", pass " + std::to_string(pass) + ", lane " + std::to_string(tid) +
                        ": got " + std::to_string(actual) + ", expected " + std::to_string(expected[tid]));
        }
    }
}

AgcDriver::Graphics::GuestTextureResource PackedClearDescriptor(std::uint8_t* data, std::uint32_t format, std::uint32_t height = 128u) {
    using namespace AgcDriver::Graphics;
    GuestTextureResource descriptor{};
    descriptor.baseAddress = reinterpret_cast<std::uintptr_t>(data);
    descriptor.width = 256;
    descriptor.height = height;
    descriptor.mipCount = 1;
    descriptor.tileMode = TextureTileMode::kLinear;
    descriptor.dimension = TextureDimension::k2D;
    descriptor.format = format;
    return descriptor;
}

void CheckPacked16Clear(const AgcDriver::Graphics::Context& context, AgcDriver::Graphics::Recorder& recorder,
    AgcDriver::Graphics::StorageTexture& texture, const std::uint8_t* data, std::size_t bytes) {
    using namespace AgcDriver::Graphics;
    constexpr std::uint32_t word = 0xd543d543u;
    constexpr std::array pattern{word, word, word, word};
    const char* refusal = nullptr;
    const bool cleared = texture.FillClear(pattern, StorageTexture::WholeImage, refusal);
    Require(cleared, refusal != nullptr ? refusal : "the packed storage image could not be cleared");
    texture.WriteBack();
    recorder.Submit();
    {
        const AgcDriver::Graphics::QueueAccess access(context.queue);
        Check(context.Function<PFN_vkQueueWaitIdle>("vkQueueWaitIdle")(context.queue), "wait for packed storage clear");
    }
    for (std::size_t offset = 0; offset < bytes; offset += sizeof(word)) {
        std::uint32_t actual;
        std::memcpy(&actual, data + offset, sizeof(actual));
        Require(actual == word, "packed image clear changed the texel bytes for format " + std::to_string(texture.Descriptor().format) + " at " + std::to_string(offset));
    }
}

void CheckPacked16Clear(AgcDriver::VulkanDevice& device, std::uint32_t format) {
    using namespace AgcDriver::Graphics;
    GuestBlock block;
    std::fill_n(block.Data(), BlockBytes, std::uint8_t{0x5a});
    const auto context = device.graphicsContext();
    Recorder recorder(context);
    recorder.Activate();
    const auto texture = StorageTexture::Create(context, *context.detiler, PackedClearDescriptor(block.Data(), format), 0);
    CheckPacked16Clear(context, recorder, *texture, block.Data(), BlockBytes);
}

constexpr VkFormat PackedTestFormat = VK_FORMAT_A1R5G5B5_UNORM_PACK16;
constexpr VkImageCreateFlags PackedTestFlags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | VK_IMAGE_CREATE_EXTENDED_USAGE_BIT;
enum class PackedStorageCase { Fallback, Refuse, Portability, MipExtent, UintOnly };
struct PackedStorageCreateIntercept {};

struct PackedStorageProbe {
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    PFN_vkGetPhysicalDeviceFormatProperties features = nullptr;
    PFN_vkGetPhysicalDeviceImageFormatProperties2 query = nullptr;
    PFN_vkGetDeviceProcAddr deviceProc = nullptr;
    VkImageUsageFlags usage = 0;
    bool acceptNative = false;
    bool uintOnly = false;
    bool refuseFallback = false;
    bool refuseCreation = false;
    bool useList = false;
    std::uint32_t mipLimit = 0;
    std::uint32_t expectedInterceptedMips = 0;
    std::uint32_t nativeQueries = 0;
    std::uint32_t fallbackQueries = 0;
    std::uint32_t creations = 0;
    VkImage image = VK_NULL_HANDLE;
    std::vector<VkFormat> views;
};

PackedStorageProbe packedStorageProbe;

VKAPI_ATTR void VKAPI_CALL ProbePackedStorageFeatures(VkPhysicalDevice, VkFormat format, VkFormatProperties* properties) {
    const auto& probe = packedStorageProbe;
    probe.features(probe.physical, format, properties);
    constexpr VkFormatFeatureFlags copies = VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
    if (probe.uintOnly && format == VK_FORMAT_R5G5B5A1_UNORM_PACK16) properties->optimalTilingFeatures &= ~copies;
    if (probe.refuseFallback && format == PackedTestFormat) properties->optimalTilingFeatures |= copies | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
    if (probe.refuseFallback && format == VK_FORMAT_R16_UINT) properties->optimalTilingFeatures |= VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT;
}

void CheckPackedFormatList(const void* chain, bool expected) {
    Require((chain != nullptr) == expected, "packed storage query or creation used the wrong view-list mode");
    if (chain == nullptr) return;
    const auto& list = *static_cast<const VkImageFormatListCreateInfo*>(chain);
    Require(list.sType == VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO && list.viewFormatCount == 2, "packed storage has the wrong view list");
    const std::span formats(list.pViewFormats, list.viewFormatCount);
    Require(std::ranges::find(formats, PackedTestFormat) != formats.end() && std::ranges::find(formats, VK_FORMAT_R16_UINT) != formats.end(),
        "packed storage view list lacks its original or backing format");
}

VKAPI_ATTR VkResult VKAPI_CALL ProbePackedStorageFormat(VkPhysicalDevice, const VkPhysicalDeviceImageFormatInfo2* requested,
    VkImageFormatProperties2* properties) {
    auto& probe = packedStorageProbe;
    Require(requested->type == VK_IMAGE_TYPE_2D && requested->tiling == VK_IMAGE_TILING_OPTIMAL &&
        requested->usage == probe.usage && requested->flags == PackedTestFlags, "packed storage query changed the creation parameters");
    if (requested->format == PackedTestFormat) {
        ++probe.nativeQueries;
        CheckPackedFormatList(requested->pNext, false);
        return probe.acceptNative ? probe.query(probe.physical, requested, properties) : VK_ERROR_FORMAT_NOT_SUPPORTED;
    }
    Require(requested->format == VK_FORMAT_R16_UINT, "packed storage queried an unexpected fallback");
    ++probe.fallbackQueries;
    CheckPackedFormatList(requested->pNext, probe.useList);
    if (probe.refuseFallback) return VK_ERROR_FORMAT_NOT_SUPPORTED;
    const auto result = probe.query(probe.physical, requested, properties);
    if (result == VK_SUCCESS && probe.mipLimit != 0) properties->imageFormatProperties.maxMipLevels = std::min(properties->imageFormatProperties.maxMipLevels, probe.mipLimit);
    return result;
}

VKAPI_ATTR VkResult VKAPI_CALL ProbePackedStorageCreate(VkDevice device, const VkImageCreateInfo* info, const VkAllocationCallbacks* allocator, VkImage* image) {
    auto& probe = packedStorageProbe;
    ++probe.creations;
    Require(!probe.refuseCreation && info->format == (probe.acceptNative ? PackedTestFormat : VK_FORMAT_R16_UINT) && info->usage == probe.usage && info->flags == PackedTestFlags,
        "packed storage created an image with unsupported parameters");
    CheckPackedFormatList(info->pNext, probe.useList);
    if (probe.expectedInterceptedMips != 0) {
        Require(info->mipLevels == probe.expectedInterceptedMips, "packed storage changed the requested mip count");
        throw PackedStorageCreateIntercept{};
    }
    const auto create = reinterpret_cast<PFN_vkCreateImage>(probe.deviceProc(device, "vkCreateImage"));
    const auto result = create(device, info, allocator, image);
    if (result == VK_SUCCESS) probe.image = *image;
    return result;
}

VKAPI_ATTR VkResult VKAPI_CALL ProbePackedStorageView(VkDevice device, const VkImageViewCreateInfo* info, const VkAllocationCallbacks* allocator, VkImageView* view) {
    auto& probe = packedStorageProbe;
    if (info->image == probe.image) probe.views.push_back(info->format);
    const auto create = reinterpret_cast<PFN_vkCreateImageView>(probe.deviceProc(device, "vkCreateImageView"));
    return create(device, info, allocator, view);
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL ProbePackedStorageProc(VkDevice device, const char* name) {
    if (std::strcmp(name, "vkCreateImage") == 0) return reinterpret_cast<PFN_vkVoidFunction>(ProbePackedStorageCreate);
    if (std::strcmp(name, "vkCreateImageView") == 0) return reinterpret_cast<PFN_vkVoidFunction>(ProbePackedStorageView);
    return packedStorageProbe.deviceProc(device, name);
}

void CheckPackedStorageRejection(const AgcDriver::Graphics::Context& context, const AgcDriver::Graphics::GuestTextureResource& descriptor,
    std::string_view expected) {
    auto& probe = packedStorageProbe;
    const auto creations = probe.creations;
    probe.refuseCreation = true;
    std::string error;
    try {
        static_cast<void>(AgcDriver::Graphics::StorageTexture::Create(context, *context.detiler, descriptor, 0));
    } catch (const std::runtime_error& failure) {
        error = failure.what();
    }
    Require(probe.creations == creations, "rejecting packed storage reached vkCreateImage");
    Require(error.find(expected) != std::string::npos && error.find("not implemented") != std::string::npos,
        "packed storage rejection did not report " + std::string(expected) + ": " + error);
}

int CheckPackedStorageFallback(AgcDriver::VulkanDevice& device, PackedStorageCase test) {
    using namespace AgcDriver::Graphics;
    auto context = device.graphicsContext();
    auto& probe = packedStorageProbe;
    probe.physical = context.physical;
    probe.features = context.formatProperties;
    probe.query = context.imageFormatProperties2;
    probe.deviceProc = context.deviceProc;
    probe.refuseFallback = test == PackedStorageCase::Refuse;
    probe.acceptNative = test == PackedStorageCase::Portability;
    probe.uintOnly = test == PackedStorageCase::UintOnly;
    probe.useList = context.imageFormatList && !probe.uintOnly && !probe.acceptNative;
    if (probe.refuseFallback || probe.uintOnly) {
        context.physical = reinterpret_cast<VkPhysicalDevice>(&probe);
        context.formatProperties = ProbePackedStorageFeatures;
        context.memoryProperties2 = nullptr;
        context.imageViewFormatReinterpretation = probe.refuseFallback;
    }
    if (probe.acceptNative) context.imageViewFormatReinterpretation = false;
    if (test == PackedStorageCase::MipExtent) probe.mipLimit = 2;
    const auto format = probe.uintOnly ? 135u : 134u;
    const auto storageFormat = probe.uintOnly ? VK_FORMAT_R16_UINT : PackedTestFormat;
    const auto selectedFormat = HostStorageFormat(context, ResolveTextureFormat(format));
    if (!probe.refuseFallback && !probe.uintOnly && selectedFormat != storageFormat) {
        std::puts("packed storage case skipped: needs native packed sampling and transfers and R16_UINT storage");
        return VulkanTestSkipped;
    }
    Require(selectedFormat == storageFormat, "the packed storage fixture selected the wrong storage format");
    VkFormatProperties formatProperties{};
    context.formatProperties(context.physical, storageFormat, &formatProperties);
    const bool colorAttachment = (formatProperties.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) != 0;
    probe.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT |
        (colorAttachment ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : 0u);
    if (probe.acceptNative) {
        if (!colorAttachment) {
            std::puts("packed storage portability case skipped: needs native packed color attachments");
            return VulkanTestSkipped;
        }
        probe.usage &= ~VK_IMAGE_USAGE_STORAGE_BIT;
        const VkPhysicalDeviceImageFormatInfo2 requested{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2, nullptr,
            PackedTestFormat, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, probe.usage, PackedTestFlags};
        VkImageFormatProperties2 properties{VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2};
        const auto result = probe.query(probe.physical, &requested, &properties);
        const auto& limits = properties.imageFormatProperties;
        if (result != VK_SUCCESS || limits.maxExtent.width < 256u || limits.maxExtent.height < 128u || limits.maxExtent.depth < 1u ||
            limits.maxMipLevels < 1u || limits.maxArrayLayers < 1u || (limits.sampleCounts & VK_SAMPLE_COUNT_1_BIT) == 0) {
            std::puts("packed storage portability case skipped: the exact native packed attachment image is unsupported");
            return VulkanTestSkipped;
        }
    }
    context.imageFormatProperties2 = ProbePackedStorageFormat;
    context.deviceProc = ProbePackedStorageProc;

    if (test == PackedStorageCase::Refuse) {
        GuestBlock block;
        CheckPackedStorageRejection(context, PackedClearDescriptor(block.Data(), format), "storage image format " + std::to_string(PackedTestFormat) + " with usage ");
        Require(probe.nativeQueries == 1 && probe.fallbackQueries == 1, "refusing both formats missed a query");
        return 0;
    }
    if (test == PackedStorageCase::Portability) {
        GuestBlock block;
        std::fill_n(block.Data(), BlockBytes, std::uint8_t{0x5a});
        const auto texture = StorageTexture::Create(context, *context.detiler, PackedClearDescriptor(block.Data(), format), 0);
        Require(probe.nativeQueries == 1 && probe.fallbackQueries == 0 && probe.creations == 1 && texture->ImageFormat() == PackedTestFormat,
            "the portability case did not create its native packed backing");
        Require(texture->AttachmentView(PackedTestFormat, 0, 0, 1, 0) != VK_NULL_HANDLE, "the native packed attachment view was refused");
        Require(texture->AllowsViewFormat(VK_FORMAT_R5G5B5A1_UNORM_PACK16), "matching packed components in a different order were refused");
        const auto views = probe.views.size();
        std::string reason;
        try {
            static_cast<void>(texture->StorageView(0, false, true));
        } catch (const std::runtime_error& failure) {
            reason = failure.what();
        }
        Require(probe.views.size() == views &&
            reason == "storage image view format " + std::to_string(VK_FORMAT_R16_UINT) + " for backing format " + std::to_string(PackedTestFormat) + " not implemented",
            "the packed image did not refuse the incompatible UINT view at creation");
        return 0;
    }

    const auto createAndClear = [&](std::uint32_t height) {
        GuestBlock block;
        std::fill_n(block.Data(), BlockBytes, std::uint8_t{0x5a});
        Recorder recorder(context);
        recorder.Activate();
        probe.views.clear();
        const auto texture = StorageTexture::Create(context, *context.detiler, PackedClearDescriptor(block.Data(), format, height), 0);
        Require(texture->ImageFormat() == VK_FORMAT_R16_UINT, "packed storage did not use the UINT backing");
        static_cast<void>(texture->StorageView(0, false, true));
        if (probe.uintOnly) {
            Require(!probe.views.empty() && std::ranges::all_of(probe.views, [](VkFormat view) { return view == VK_FORMAT_R16_UINT; }) && !texture->AllowsSampledFormat(format),
                "UINT-only packed storage exposed a reinterpreted view");
        } else {
            Require(std::ranges::find(probe.views, PackedTestFormat) != probe.views.end() &&
                std::ranges::find(probe.views, VK_FORMAT_R16_UINT) != probe.views.end(), "packed storage did not create its original and UINT views");
        }
        CheckPacked16Clear(context, recorder, *texture, block.Data(), 256u * height * sizeof(std::uint16_t));
    };
    createAndClear(128);
    if (probe.uintOnly) {
        Require(probe.nativeQueries == 0 && probe.fallbackQueries == 1 && probe.creations == 1, "UINT-only packed storage tried a packed backing");
        return 0;
    }
    if (test == PackedStorageCase::MipExtent) {
        GuestBlock block;
        auto descriptor = PackedClearDescriptor(block.Data(), format, 1);
        descriptor.width = 1;
        descriptor.mipCount = probe.mipLimit;
        probe.expectedInterceptedMips = descriptor.mipCount;
        try {
            static_cast<void>(StorageTexture::Create(context, *context.detiler, descriptor, 0));
            Require(false, "the over-chain mip request bypassed the creation probe");
        } catch (const PackedStorageCreateIntercept&) {
        }
        probe.expectedInterceptedMips = 0;
        Require(probe.creations == 2, "the over-chain mip request did not reach creation");
        descriptor.mipCount = probe.mipLimit + 1u;
        CheckPackedStorageRejection(context, descriptor, "storage image format " + std::to_string(PackedTestFormat) + " with usage ");
        Require(probe.nativeQueries == 1 && probe.fallbackQueries == 1, "the mip requests repeated a cached query");
        return 0;
    }
    createAndClear(64);
    Require(probe.nativeQueries == 1 && probe.fallbackQueries == 1 && probe.creations == 2, "packed storage did not reuse the queried limits across image extents");
    if (probe.useList) {
        probe.useList = false;
        context.imageFormatList = false;
        createAndClear(128);
        Require(probe.nativeQueries == 1 && probe.fallbackQueries == 2 && probe.creations == 3, "the packed fallback without a format list did not get its own cached query");
    }
    return 0;
}

void CheckDepth24(AgcDriver::VulkanDevice& device, std::uint8_t* texels) {
    const auto depthTexel = [](std::uint32_t index) {
        constexpr auto firstPower = LoadWidth / 2u;
        return index >= firstPower && index < firstPower + 24u ? 1u << (index - firstPower) : LoadTexel(index);
    };
    for (std::uint32_t index = 0; index < LoadWidth; ++index) {
        const auto texel = depthTexel(index);
        std::memcpy(texels + index * 4u, &texel, 4u);
    }
    const auto check = [&](std::uint32_t index, std::uint32_t texel, const std::string& what) {
        const auto depth = std::bit_cast<std::uint32_t>(static_cast<float>(static_cast<double>(texel & 0xffffffu) / 16777215.0));
        const auto stencil = std::bit_cast<std::uint32_t>(static_cast<float>(static_cast<double>(texel >> 24u) / 255.0));
        for (std::uint32_t component = 0; component < 4u; ++component) {
            const auto expected = (component & 1u) != 0u ? stencil : depth;
            Require(Output[index * 4u + component] == expected, what + " of 8_24_UNORM: component " + std::to_string(component) + " is " + Hex(Output[index * 4u + component]) + " for texel " + Hex(texel) + ", expected " + Hex(expected));
        }
    };
    Run(device, LoadXyzw, TextureDescriptor(texels, 141u, SwizzleXYZW, LoadWidth), {}, LoadGroups);
    for (std::uint32_t index = 0; index < LoadWidth; ++index) check(index, depthTexel(index), "image_load");
    Run(device, SampleLz, TextureDescriptor(texels, 141u, SwizzleXYZW, LoadWidth), PointSampler, 1);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) check(tid, depthTexel(0u), "image_sample_lz");
}

void CheckDepth32(AgcDriver::VulkanDevice& device, std::uint8_t* texels) {
    for (std::uint32_t index = 0; index < LoadWidth; ++index) {
        const std::uint32_t depth = 0x3f000000u | (LoadTexel(index) & 0x7fffffu);
        const std::uint32_t stencil = 0xdeada0u | (index & 0xffu);
        std::memcpy(texels + index * 8u, &depth, 4u);
        std::memcpy(texels + index * 8u + 4u, &stencil, 4u);
    }
    Run(device, LoadXyzw, TextureDescriptor(texels, 146u, SwizzleXYZW, LoadWidth), {}, LoadGroups);
    for (std::uint32_t index = 0; index < LoadWidth; ++index) {
        const std::uint32_t depth = 0x3f000000u | (LoadTexel(index) & 0x7fffffu);
        for (std::uint32_t component = 0; component < 4u; ++component) Require(Output[index * 4u + component] == depth, "image_load of X24_8_32_FLOAT must repeat the depth: component " + std::to_string(component) + " is " + Hex(Output[index * 4u + component]) + " for texel " + Hex(depth));
    }
    Run(device, SampleLz, TextureDescriptor(texels, 146u, SwizzleXYZW, LoadWidth), PointSampler, 1);
    const auto depth = 0x3f000000u | (LoadTexel(0) & 0x7fffffu);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        for (std::uint32_t component = 0; component < 4u; ++component) Require(Output[tid * 4u + component] == depth, "image_sample_lz of X24_8_32_FLOAT must repeat the depth: component " + std::to_string(component) + " is " + Hex(Output[tid * 4u + component]));
    }
}

}

std::uint32_t AlphaFloatTexel(std::uint32_t index) {
    const auto value = index & 1023u;
    const auto scrambled = (value * 37u) & 1023u;
    if (index < 1024u) return value | (((1023u - value) & 1023u) << 10u) | (scrambled << 20u) | ((value & 3u) << 30u);
    return ((1023u - value) & 1023u) | (scrambled << 10u) | (value << 20u) | ((3u - (value & 3u)) << 30u);
}

double AlphaFloatChannel(std::uint32_t bits) {
    const auto exponent = static_cast<int>(bits >> 6u);
    const auto mantissa = static_cast<int>(bits & 63u);
    return exponent == 0 ? std::ldexp(static_cast<double>(mantissa), -12) : std::ldexp(static_cast<double>(64 + mantissa), exponent - 13);
}

void CheckAlphaFloatLoad(AgcDriver::VulkanDevice& device, std::uint8_t* texels, std::uint32_t swizzle, const std::string& what) {
    for (std::uint32_t index = 0; index < LoadWidth; ++index) {
        const auto texel = AlphaFloatTexel(index);
        std::memcpy(texels + index * 4u, &texel, 4u);
    }
    Run(device, LoadXyzw, TextureDescriptor(texels, AlphaFloatFormat, swizzle, LoadWidth), {}, LoadGroups);
    std::array<std::array<bool, 1024>, 3> seen{};
    for (std::uint32_t index = 0; index < LoadWidth; ++index) {
        const auto texel = AlphaFloatTexel(index);
        std::array<std::uint32_t, 4> fields{texel & 1023u, (texel >> 10u) & 1023u, (texel >> 20u) & 1023u, texel >> 30u};
        for (std::uint32_t component = 0; component < 3u; ++component) seen[component][fields[component]] = true;
        for (std::uint32_t component = 0; component < 4u; ++component) {
            const auto selector = (swizzle >> (component * 3u)) & 7u;
            const auto actual = Output[index * 4u + component];
            if (selector == 0u || selector == 1u) {
                Require(actual == (selector == 0u ? 0u : 0x3f800000u), what + ": texel " + std::to_string(index) + " component " + std::to_string(component) + " is " + Hex(actual) + ", expected a constant");
                continue;
            }
            const auto source = selector - 4u;
            if (source < 3u) {
                const auto expected = std::bit_cast<std::uint32_t>(static_cast<float>(AlphaFloatChannel(fields[source])));
                Require(actual == expected, what + ": texel " + std::to_string(index) + " component " + std::to_string(component) + " is " + Hex(actual) + ", expected " + Hex(expected));
            } else {
                const auto expected = std::bit_cast<std::uint32_t>(static_cast<float>(static_cast<double>(fields[3]) / 3.0));
                const auto distance = actual > expected ? actual - expected : expected - actual;
                Require(distance <= (fields[3] == 0u || fields[3] == 3u ? 0u : 1u), what + ": texel " + std::to_string(index) + " alpha is " + Hex(actual) + ", expected " + Hex(expected));
            }
        }
    }
    for (const auto& channel : seen) {
        Require(std::ranges::all_of(channel, [](bool value) { return value; }), what + ": the texels do not cover every 10-bit channel value");
    }
}

void CheckAlphaFloatLoadD16(AgcDriver::VulkanDevice& device, std::uint8_t* texels) {
    for (std::uint32_t index = 0; index < LoadWidth; ++index) {
        const auto texel = AlphaFloatTexel(index);
        std::memcpy(texels + index * 4u, &texel, 4u);
    }
    Run(device, LoadD16, TextureDescriptor(texels, AlphaFloatFormat, SwizzleXYZ1, LoadWidth), {}, LoadGroups);
    for (std::uint32_t index = 0; index < LoadWidth; ++index) {
        const auto texel = AlphaFloatTexel(index);
        for (std::uint32_t component = 0; component < 4u; ++component) {
            const auto expected = component == 3u ? 1.0 : AlphaFloatChannel((texel >> (component * 10u)) & 1023u);
            const auto actual = ResultHalf(index, component);
            Require(static_cast<double>(std::bit_cast<float>(HalfToFloatBits(actual))) == expected, "image_load d16 of R10_G10_B10_A2_FLOAT: texel " + std::to_string(index) + " component " + std::to_string(component) + " is " + Hex(actual));
        }
    }
}

alignas(256) std::array<std::uint32_t, 18> PlaneCode{};
constexpr std::uint32_t PlaneWidth = 64;
constexpr std::uint32_t PlaneHeight = 4;
constexpr float PlaneStepU = 3.0f / PlaneWidth;
constexpr float PlaneStepV = 1.0f / PlaneHeight;
constexpr std::int32_t PlaneOffsetX = -5;
constexpr std::int32_t PlaneOffsetY = 2;
constexpr std::uint32_t OpSampleLz = 0xf09c0f08u;
constexpr std::uint32_t OpGatherLz = 0xf11c0008u;
constexpr std::uint32_t OpGatherLzO = 0xf15c0008u;
constexpr std::uint32_t OpGather = 0xf1000008u;

struct PlaneFormat {
    std::uint32_t format;
    std::uint32_t swizzle;
    std::array<std::uint32_t, 4> bits;
    std::array<std::uint32_t, 4> shifts;
    std::uint32_t components;
};

constexpr std::array<PlaneFormat, 11> PlaneFormats{{
    {AlphaFloatFormat, SwizzleXYZW, {10u, 10u, 10u, 2u}, {0u, 10u, 20u, 30u}, 4u},
    {AlphaFloatFormat, SwizzleWZYX, {10u, 10u, 10u, 2u}, {0u, 10u, 20u, 30u}, 4u},
    {UnormFormat, SwizzleXYZ1, {11u, 11u, 10u, 0u}, {0u, 11u, 22u, 0u}, 3u},
    {37u, SwizzleZYX1, {10u, 11u, 11u, 0u}, {0u, 10u, 21u, 0u}, 3u},
    {44u, SwizzleXYZW, {2u, 10u, 10u, 10u}, {0u, 2u, 12u, 22u}, 4u},
    {32u, SwizzleXYZ1, {11u, 11u, 10u, 0u}, {0u, 11u, 22u, 0u}, 3u},
    {33u, SwizzleZYX1, {11u, 11u, 10u, 0u}, {0u, 11u, 22u, 0u}, 3u},
    {39u, SwizzleZYX1, {10u, 11u, 11u, 0u}, {0u, 10u, 21u, 0u}, 3u},
    {40u, SwizzleXYZ1, {10u, 11u, 11u, 0u}, {0u, 10u, 21u, 0u}, 3u},
    {46u, SwizzleXYZW, {2u, 10u, 10u, 10u}, {0u, 2u, 12u, 22u}, 4u},
    {47u, SwizzleWZYX, {2u, 10u, 10u, 10u}, {0u, 2u, 12u, 22u}, 4u},
}};

struct PlaneCoordinates {
    float startU;
    float startV;
};

bool ScaledPlane(const PlaneFormat& layout) {
    return layout.format == 32u || layout.format == 33u || layout.format == 39u || layout.format == 40u || layout.format == 46u || layout.format == 47u;
}

double PlaneChannel(const PlaneFormat& layout, std::uint32_t texel, std::uint32_t component) {
    const auto selector = (layout.swizzle >> (component * 3u)) & 7u;
    if (selector < 2u) return selector;
    const auto source = selector - 4u;
    const auto maximum = (1u << layout.bits[source]) - 1u;
    const auto field = (texel >> layout.shifts[source]) & maximum;
    if (ScaledPlane(layout)) {
        const bool negative = (layout.format == 33u || layout.format == 40u || layout.format == 47u) && (field >> (layout.bits[source] - 1u)) != 0u;
        return static_cast<double>(field) - (negative ? static_cast<double>(maximum) + 1.0 : 0.0);
    }
    return layout.format == AlphaFloatFormat && source < 3u ? AlphaFloatChannel(field) : static_cast<double>(field) / maximum;
}

void CheckPlaneAccess(AgcDriver::VulkanDevice& device, std::uint8_t* texels, const PlaneFormat& layout, std::uint32_t operation, const std::array<std::uint32_t, 4>& sampler, const PlaneCoordinates& coordinates, const std::string& what) {
    const bool gather = operation != OpSampleLz;
    const bool offset = operation == OpGatherLzO;
    const bool wrap = (sampler[0] & 7u) == 0u;
    const bool linear = sampler[2] != 0u;
    std::array<std::uint32_t, PlaneWidth * PlaneHeight> plane{};
    for (std::uint32_t index = 0; index < plane.size(); ++index) plane[index] = (index + 1u) * 0x9e3779b1u ^ (index << 7u);
    std::memcpy(texels, plane.data(), sizeof(plane));
    auto texture = TextureDescriptor(texels, layout.format, layout.swizzle, PlaneWidth);
    texture[2] |= (PlaneHeight - 1u) << 14u;
    const auto texelAt = [&](std::int64_t x, std::int64_t y) {
        const auto addressX = wrap ? ((x % PlaneWidth) + PlaneWidth) % PlaneWidth : std::clamp<std::int64_t>(x, 0, PlaneWidth - 1);
        const auto addressY = std::clamp<std::int64_t>(y, 0, PlaneHeight - 1);
        return plane[static_cast<std::size_t>(addressY * PlaneWidth + addressX)];
    };
    const auto bits = [](float value) { return std::bit_cast<std::uint32_t>(value); };
    const auto packedOffset = (static_cast<std::uint32_t>(PlaneOffsetX) & 63u) | ((static_cast<std::uint32_t>(PlaneOffsetY) & 63u) << 8u);
    for (std::uint32_t channel = 0; channel < (gather ? 4u : 1u); ++channel) {
        const auto instruction = gather ? operation | (1u << (channel + 8u)) : operation;
        PlaneCode = {
            0x34060084u, 0x7e2602ffu, packedOffset, 0x7e280d00u, 0x102a28ffu, bits(PlaneStepV), 0x062a2affu, bits(coordinates.startV),
            0x102828ffu, bits(PlaneStepU), 0x062828ffu, bits(coordinates.startU), instruction, offset ? 0x00610a13u : 0x00610a14u, 0xbf8c3f70u, 0xe0781000u,
            0x80000a03u, 0xbf810000u,
        };
        Run(device, PlaneCode, texture, sampler, 1);
        for (std::uint32_t tid = 0; tid < Threads; ++tid) {
            const auto x = static_cast<double>(static_cast<float>(tid) * PlaneStepU + coordinates.startU) * PlaneWidth;
            const auto y = static_cast<double>(static_cast<float>(tid) * PlaneStepV + coordinates.startV) * PlaneHeight;
            const auto snapped = [](double value) { return std::floor((value - 0.5) * 256.0 + 0.5) / 256.0; };
            std::array<double, 4> expected{};
            if (gather) {
                const auto left = static_cast<std::int64_t>(std::floor(snapped(x))) + (offset ? PlaneOffsetX : 0);
                const auto top = static_cast<std::int64_t>(std::floor(snapped(y))) + (offset ? PlaneOffsetY : 0);
                expected = {PlaneChannel(layout, texelAt(left, top + 1), channel), PlaneChannel(layout, texelAt(left + 1, top + 1), channel), PlaneChannel(layout, texelAt(left + 1, top), channel), PlaneChannel(layout, texelAt(left, top), channel)};
            } else {
                for (std::uint32_t component = 0; component < 4u; ++component) {
                    if (!linear) {
                        expected[component] = PlaneChannel(layout, texelAt(static_cast<std::int64_t>(std::floor(x)), static_cast<std::int64_t>(std::floor(y))), component);
                        continue;
                    }
                    const auto left = static_cast<std::int64_t>(std::floor(x - 0.5));
                    const auto top = static_cast<std::int64_t>(std::floor(y - 0.5));
                    const auto weightX = std::nearbyint((x - 0.5 - static_cast<double>(left)) * 256.0) / 256.0;
                    const auto weightY = std::nearbyint((y - 0.5 - static_cast<double>(top)) * 256.0) / 256.0;
                    const auto row = [&](std::int64_t line) { return PlaneChannel(layout, texelAt(left, line), component) * (1.0 - weightX) + PlaneChannel(layout, texelAt(left + 1, line), component) * weightX; };
                    expected[component] = row(top) * (1.0 - weightY) + row(top + 1) * weightY;
                }
            }
            for (std::uint32_t component = 0; component < 4u; ++component) {
                const auto actual = static_cast<double>(std::bit_cast<float>(Output[tid * 4u + component]));
                Require(std::fabs(actual - expected[component]) <= 1.0e-6 * std::max(ScaledPlane(layout) ? 2047.0 : 1.0, std::fabs(expected[component])), what + " of format " + std::to_string(layout.format) + ": channel " + std::to_string(channel) + " thread " + std::to_string(tid) + " component " + std::to_string(component) + " is " + std::to_string(actual) + ", expected " + std::to_string(expected[component]));
            }
        }
    }
}

void CheckPlanes(AgcDriver::VulkanDevice& device, std::uint8_t* texels, std::uint32_t scaledFormat = 0u) {
    constexpr PlaneCoordinates inside{0.3f / PlaneWidth, 0.7f / PlaneHeight};
    constexpr PlaneCoordinates outside{-7.7f / PlaneWidth, -1.2f / PlaneHeight};
    constexpr PlaneCoordinates distant{(32769.0f + 127.0f / 256.0f) / PlaneWidth, 0.7f / PlaneHeight};
    constexpr PlaneCoordinates belowCentre{2.499f / PlaneWidth, 1.499f / PlaneHeight};
    for (const auto& layout : PlaneFormats) {
        if ((ScaledPlane(layout) ? layout.format : 0u) != scaledFormat) continue;
        CheckPlaneAccess(device, texels, layout, OpGatherLz, PointSampler, inside, "image_gather4_lz");
        CheckPlaneAccess(device, texels, layout, OpGatherLz, WrapBilinearSampler, outside, "wrapped image_gather4_lz");
        CheckPlaneAccess(device, texels, layout, OpGatherLz, BilinearSampler, belowCentre, "image_gather4_lz just below a texel centre");
        CheckPlaneAccess(device, texels, layout, OpGatherLz, WrapBilinearSampler, distant, "image_gather4_lz past 32768 texels");
        CheckPlaneAccess(device, texels, layout, OpGatherLzO, BilinearSampler, inside, "image_gather4_lz_o");
        CheckPlaneAccess(device, texels, layout, OpGather, BilinearSampler, inside, "image_gather4 of one level");
        CheckPlaneAccess(device, texels, layout, OpSampleLz, PointSampler, inside, "point image_sample_lz");
        CheckPlaneAccess(device, texels, layout, OpSampleLz, BilinearSampler, inside, "bilinear image_sample_lz");
        CheckPlaneAccess(device, texels, layout, OpSampleLz, WrapBilinearSampler, outside, "wrapped bilinear image_sample_lz");
        RequireRefused(device, GatherHorizontal, texels, layout.swizzle, PointSampler, "horizontally gathering", "image_gather4h", layout.format);
    }
}

void CheckAlphaFloat(AgcDriver::VulkanDevice& device, std::uint8_t* texels) {
    CheckAlphaFloatLoadD16(device, texels);
    CheckAlphaFloatLoad(device, texels, SwizzleXYZW, "image_load of R10_G10_B10_A2_FLOAT X Y Z W");
    CheckAlphaFloatLoad(device, texels, SwizzleWZYX, "image_load of R10_G10_B10_A2_FLOAT W Z Y X");
    CheckAlphaFloatLoad(device, texels, SwizzleX01W, "image_load of R10_G10_B10_A2_FLOAT X 0 1 W");
    RequireRefused(device, StoreXyz, texels, SwizzleXYZW, BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u)), "writes or packs a 10_10_10_2 float image", "image_store", AlphaFloatFormat);
    RequireRefused(device, GetLod, texels, SwizzleXYZW, PointSampler, "querying LOD of a converted image", "image_get_lod", AlphaFloatFormat);
    RequireRefused(device, LoadPck, texels, SwizzleXYZW, {}, "writes or packs a 10_10_10_2 float image", "image_load_pck", AlphaFloatFormat);
    RequireRefused(device, AtomicAdd, texels + StoreOffset, SwizzleXYZW, BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u)), "atomic image descriptor uses an unsupported format 131", "image_atomic_add", AlphaFloatFormat);
}

int main(int argc, char** argv) {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        GuestBlock block;
        auto* texels = block.Data();
        if (argc == 3 && std::string(argv[1]) == "--unsigned-packed32") {
            const auto format = static_cast<std::uint32_t>(std::stoul(argv[2]));
            Require(format == 37u || format == 41u || format == 44u || format == 48u, "unsupported unsigned packed32 test format");
            CheckUnsignedPacked32(*device, texels, format);
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--scaled-packed32") {
            const auto format = static_cast<std::uint32_t>(std::stoul(argv[2]));
            Require(format == 32u || format == 33u || format == 39u || format == 40u || format == 46u || format == 47u, "unsupported scaled packed32 test format");
            CheckScaledPacked32(*device, texels, format);
            return 0;
        }
        const std::array packedCases{
            std::pair{"--packed16-fallback", PackedStorageCase::Fallback},
            std::pair{"--packed16-refuse", PackedStorageCase::Refuse},
            std::pair{"--packed16-portability", PackedStorageCase::Portability},
            std::pair{"--packed16-mip-extent", PackedStorageCase::MipExtent},
            std::pair{"--packed16-uint-only", PackedStorageCase::UintOnly},
        };
        for (const auto& [flag, test] : packedCases) {
            if (argc != 2 || std::string_view(argv[1]) != flag) continue;
            if ((test == PackedStorageCase::Fallback || test == PackedStorageCase::MipExtent) && !device->graphicsContext().imageViewFormatReinterpretation) {
                std::puts("packed storage case skipped: needs imageViewFormatReinterpretation");
                return VulkanTestSkipped;
            }
            return CheckPackedStorageFallback(*device, test);
        }
        if (argc == 3 && std::string(argv[1]) == "--packed16") {
            const auto format = static_cast<std::uint32_t>(std::stoul(argv[2]));
            Require(format == 133u || format == 134u || format == 135u || format == 136u, "unsupported packed storage test format");
            const auto context = device->graphicsContext();
            const auto native = AgcDriver::Graphics::ResolveTextureFormat(format);
            if (!context.imageViewFormatReinterpretation && AgcDriver::Graphics::HostStorageFormat(context, native) == native) {
                std::puts("native packed storage case skipped: needs imageViewFormatReinterpretation");
                return VulkanTestSkipped;
            }
            CheckPacked16(*device, texels, format);
            CheckPacked16Clear(*device, format);
            std::cout << "Packed 16-bit storage image tests passed\n";
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--alpha-float") {
            CheckAlphaFloat(*device, texels);
            std::cout << "R10_G10_B10_A2_FLOAT image tests passed\n";
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--scaled-planes") {
            const auto format = static_cast<std::uint32_t>(std::stoul(argv[2]));
            Require(format == 32u || format == 33u || format == 39u || format == 40u || format == 46u || format == 47u, "unsupported scaled plane test format");
            CheckPlanes(*device, texels, format);
            std::cout << "scaled image sample and gather tests of format " << format << " passed\n";
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--planes") {
            CheckPlanes(*device, texels);
            std::puts("converted image sample and gather tests passed");
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--depth24") {
            CheckDepth24(*device, texels);
            std::cout << "Depth-stencil format tests passed\n";
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--depth32") {
            CheckDepth32(*device, texels);
            std::cout << "Depth-stencil format tests passed\n";
            return 0;
        }
        for (std::uint32_t index = 0; index < LoadWidth; ++index) {
            const auto texel = LoadTexel(index);
            std::memcpy(texels + index * 4u, &texel, 4u);
        }
        CheckLoad(*device, texels, LoadXyzw, 0xfu, UnormFormat, SwizzleXYZ1, "image_load dmask:0xf X Y Z 1");
        CheckLoad(*device, texels, LoadXy, 0x3u, UnormFormat, SwizzleXZY1, "image_load dmask:0x3 X Z Y 1");
        CheckLoad(*device, texels, LoadXyzw, 0xfu, UnormFormat, SwizzleZYX1, "image_load dmask:0xf Z Y X 1");
        CheckLoad(*device, texels, LoadXyzw, 0xfu, UnormFormat, SwizzleX011, "image_load dmask:0xf X 0 1 1");
        CheckLoad(*device, texels, LoadXyz, 0x7u, UintFormat, SwizzleYXZ1, "image_load of 10_11_11_UINT dmask:0x7 Y X Z 1");
        CheckRoundTrip(*device, texels);
        CheckStore(*device, texels + StoreOffset, StoreXyz, 0x7u, "image_store dmask:0x7");
        CheckStore(*device, texels + StoreOffset, StoreXz, 0x5u, "image_store dmask:0x5");
        CheckFloatStore(*device, texels + FloatOffset);
        Run(*device, StoreXyz, TextureDescriptor(texels + FloatOffset, FloatFormat, SwizzleXYZ1, Threads), BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u)), 1);
        CheckFloatSample(*device, texels + FloatOffset, {0u, 0u, 0x7fc00000u, 0x3f800000u}, "image_sample_lz of R10_G11_B11_FLOAT results still on the GPU");
        CheckFloatLoad(*device, texels + FloatOffset);
        CheckFloatSample(*device, texels + FloatOffset, {0x7f800000u, 0x7f800000u, 0x387c0000u, 0x3f800000u}, "image_sample_lz of R10_G11_B11_FLOAT");
        CheckFloat36Store(*device, texels + Float36Offset);
        Run(*device, StoreXyz, TextureDescriptor(texels + Float36Offset, NativeFloatFormat, SwizzleXYZ1, Threads), BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u)), 1);
        CheckFloatSample(*device, texels + Float36Offset, {0u, 0u, 0x7fc00000u, 0x3f800000u}, "image_sample_lz of R11_G11_B10_FLOAT results still on the GPU", NativeFloatFormat);
        CheckSample(*device, texels, SampleAt, SampleStep, SampleStart, SwizzleXYZ1, PointSampler, false, false, "point image_sample_lz X Y Z 1");
        CheckSample(*device, texels, SampleImplicit, SampleStep, SampleStart, SwizzleXYZ1, PointSampler, false, false, "point single-level converted image_sample X Y Z 1");
        CheckSample(*device, texels, SampleBelowEdge, TexelStep, TexelStep, SwizzleXYZ1, MipPointSampler, false, false, "point image_sample_lz just below a texel edge");
        auto mipped = TextureDescriptor(texels, Rgba8Format, SwizzleXYZW, 64u);
        mipped[3] |= 1u << 16u;
        mipped[5] |= 1u << 4u;
        CheckSample(*device, texels, SharedSamplerBiasBelowEdge, TexelStep, TexelStep, SwizzleXYZ1, MipPointSampler, false, false, "point converted image_sample_b just below a texel edge, sampler shared with a mipped image", mipped);
        CheckSample(*device, texels, SampleImplicit, SampleStep, SampleStart, SwizzleZYX1, BilinearSampler, true, false, "bilinear single-level converted image_sample Z Y X 1");
        CheckSample(*device, texels, SampleAt, SampleStep, SampleStart, SwizzleZYX1, BilinearSampler, true, false, "bilinear image_sample_lz Z Y X 1");
        CheckSample(*device, texels, SampleWrapped, SampleStep, WrappedStart, SwizzleX011, WrapPointSampler, false, true, "wrapped point image_sample_lz X 0 1 1");
        CheckSample(*device, texels, SampleWrapped, SampleStep, WrappedStart, SwizzleXYZ1, WrapBilinearSampler, true, true, "wrapped bilinear image_sample_lz X Y Z 1");
        CheckSample(*device, texels, SampleOffGrid, OffGridStep, SampleStart, SwizzleZYX1, BilinearSampler, true, false, "off-grid bilinear image_sample_lz Z Y X 1");
        CheckSample(*device, texels, SampleWrappedOffGrid, OffGridStep, WrappedStart, SwizzleXYZ1, WrapBilinearSampler, true, true, "off-grid wrapped bilinear image_sample_lz X Y Z 1");
        CheckConvertedPreparation(*device, texels);
        for (const auto& layout : FloatLayouts) {
            CheckFloatStoreD16(*device, texels, layout, 0x7u);
            CheckFloatStoreD16(*device, texels, layout, 0x5u);
            CheckFloatLoadD16(*device, texels, layout, true);
            CheckFloatLoadD16(*device, texels, layout, false);
        }
        CheckUnormLoadD16(*device, texels, SwizzleXYZ1, "image_load d16 X Y Z 1");
        CheckUnormLoadD16(*device, texels, SwizzleZYX1, "image_load d16 Z Y X 1");
        CheckStore(*device, texels + StoreOffset, StoreD16, 0x7u, "image_store d16 dmask:0x7", true);
        CheckStore(*device, texels + StoreOffset, StoreXzD16, 0x5u, "image_store d16 dmask:0x5", true);
        RequireRefused(*device, LoadXyzw, texels, SwizzleXYZW, {}, "selects a channel the converted image format does not have", "image_load with DST_SEL X Y Z W");
        CheckStore(*device, texels + StoreOffset, StoreXyz, 0x7u, "image_store dmask:0x7 with DST_SEL X Y Z W", false, SwizzleXYZW);
        std::puts("image converted unorm tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
