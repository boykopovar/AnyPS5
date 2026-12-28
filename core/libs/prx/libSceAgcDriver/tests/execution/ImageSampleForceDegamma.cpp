#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Size = 4;
constexpr std::uint32_t Format8888UNorm = 56;
constexpr std::uint32_t Format8888Srgb = 130;
constexpr std::uint32_t Format32Float = 22;
constexpr std::uint32_t Format8888SNorm = 57;
constexpr std::uint32_t FormatBc4UNorm = 175;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t Format8UInt = 5;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t FilterPoint = 0;
constexpr std::uint32_t FilterBilinear = 1;
constexpr std::uint32_t FilterAnisoBilinear = 3;
constexpr std::uint32_t AnisoOverride = 1u << 29u;
constexpr std::uint32_t ForceDegamma = 1u << 20u;

alignas(256) std::array<float, Threads * 3> Input{};
alignas(256) std::array<float, Threads * 4> Output{};
alignas(4096) std::array<std::uint8_t, 4096> Texels{};

alignas(256) constexpr std::array<std::uint32_t, 13> Code{
    0x1614008c, 0xe03c1000, 0x8000010a, 0xbf8c3f70, 0xf0900f08, 0x00820401, 0xbf8c3f70,
    0x34160084, 0xe0781000, 0x8001040b, 0xbf810000, 0xbf810000, 0xbf810000,
};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::array<std::uint32_t, 8> TextureDescriptor(std::uint32_t format, const void* texels = Texels.data(), std::uint32_t rows = Size) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (format << 20u) | (((Size - 1u) & 3u) << 30u),
        ((Size - 1u) >> 2u) | ((rows - 1u) << 14u),
        0xfacu | (Type2D << 28u),
        0u,
        0u,
        0u,
        0u,
    };
}

std::array<std::uint32_t, 4> SamplerDescriptor(std::uint32_t filter, std::uint32_t forced, std::uint32_t filters) {
    return {0x92u | forced, 0x00fff000u, (filter << 20u) | (filter << 22u) | (1u << 24u) | filters, 0u};
}

std::uint8_t Code8(std::uint32_t x, std::uint32_t y, std::uint32_t channel) {
    return static_cast<std::uint8_t>((y * 61u + x * 17u + channel * 97u + 5u) % 256u);
}

void FillTexels() {
    const auto mips = AgcDriver::Graphics::ComputeMipLayout(AgcDriver::Graphics::TextureTileMode::kLinear, Format8888Srgb, Size, Size, 1);
    Require(AgcDriver::Graphics::ComputeSurfaceSize(mips, 1) <= Texels.size(), "image sample force degamma: the texture does not fit its storage");
    Texels.fill(0);
    for (std::uint32_t y = 0; y < Size; ++y) {
        for (std::uint32_t x = 0; x < Size; ++x) {
            auto* texel = &Texels[mips[0].tiledOffset + static_cast<std::uint64_t>(y) * mips[0].pitchBytes + x * 4u];
            for (std::uint32_t channel = 0; channel < 4u; ++channel) texel[channel] = Code8(x, y, channel);
        }
    }
}

void FillInput(bool centers) {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto x = tid % Size;
        const auto y = (tid / Size) % Size;
        Input[tid * 3u + 0u] = centers ? (static_cast<float>(x) + 0.5f) / static_cast<float>(Size) : (static_cast<float>((tid * 5u + 1u) % 13u) + 0.3f) / 13.0f;
        Input[tid * 3u + 1u] = centers ? (static_cast<float>(y) + 0.5f) / static_cast<float>(Size) : (static_cast<float>((tid * 7u + 3u) % 13u) + 0.6f) / 13.0f;
        Input[tid * 3u + 2u] = 0.0f;
    }
}

float SrgbToLinear(std::uint8_t code) {
    const float c = static_cast<float>(code) / 255.0f;
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

std::array<float, Threads * 4> Sample(AgcDriver::VulkanDevice& device, std::uint32_t format, std::uint32_t filter, std::uint32_t forced, std::uint32_t filters = 0u, const void* texels = Texels.data()) {
    std::vector<std::uint32_t> userData(20, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(sizeof(Input)));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
    const auto texture = TextureDescriptor(format, texels);
    const auto sampler = SamplerDescriptor(filter, forced, filters);
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    std::copy(texture.begin(), texture.end(), userData.begin() + 8);
    std::copy(sampler.begin(), sampler.end(), userData.begin() + 16);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(Code.data()), std::as_bytes(std::span(Code))}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(Code.data()), Code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    Output.fill(-1.0f);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(Code.data()));
    device.WaitIdle();
    return Output;
}

void RequireSame(const std::array<float, Threads * 4>& forced, const std::array<float, Threads * 4>& plain, const char* name, const char* first = "through FORCE_DEGAMMA", const char* second = "without it") {
    for (std::uint32_t index = 0; index < forced.size(); ++index) {
        Require(std::bit_cast<std::uint32_t>(forced[index]) == std::bit_cast<std::uint32_t>(plain[index]), std::string(name) + ": thread " + std::to_string(index / 4u) + " component " + std::to_string(index % 4u) + " sampled " + std::to_string(forced[index]) + " " + first + ", " + std::to_string(plain[index]) + " " + second);
    }
}

void RequireDecoded(const std::array<float, Threads * 4>& sampled, const char* name) {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto x = tid % Size;
        const auto y = (tid / Size) % Size;
        for (std::uint32_t channel = 0; channel < 4u; ++channel) {
            const auto code = Code8(x, y, channel);
            const float expected = channel == 3u ? static_cast<float>(code) / 255.0f : SrgbToLinear(code);
            const float value = sampled[tid * 4u + channel];
            Require(std::fabs(value - expected) <= 0.005f, std::string(name) + " through FORCE_DEGAMMA: thread " + std::to_string(tid) + " component " + std::to_string(channel) + " sampled " + std::to_string(value) + ", expected " + std::to_string(expected));
        }
    }
}

void Reject(AgcDriver::VulkanDevice& device, std::uint32_t format, std::string_view reason) {
    try {
        static_cast<void>(Sample(device, format, FilterPoint, ForceDegamma));
    } catch (const std::exception& error) {
        Require(std::string_view(error.what()).find(reason) != std::string_view::npos, std::string("unexpected rejection: ") + error.what());
        return;
    }
    Require(false, std::string("expected rejection: ") + std::string(reason));
}

bool ComposedTests(AgcDriver::VulkanDevice& device) {
    using AgcDriver::Graphics::StorageTexture;
    constexpr std::size_t Bytes = 65536;
    constexpr std::uint32_t GuestReadWrite = 0x04u;
    constexpr std::uint32_t SkipDegamma = 1u << 31u;
    constexpr std::uint32_t Unstored = 0xb05a2d70u;
    auto* texels = GuestArena::GuestArenaAllocate_nid_postfix(Bytes, Bytes);
    Require(texels != nullptr, "composed SKIP_DEGAMMA: cannot reserve guest memory");
    GuestArena::GuestArenaCommit_nid_postfix(texels, Bytes, GuestReadWrite, Bytes);
    std::fill_n(static_cast<std::uint32_t*>(texels), Bytes / 4u, Unstored);
    GuestAllocations::Mutation().Add(texels, Bytes, true, true, true);
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels));
    bool watched = false;
    {
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
        const auto image = StorageTexture::Create(context, *context.detiler, AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(Format32UInt, texels, Size / 2u)), 0);
        Require(image != nullptr, "composed SKIP_DEGAMMA: no storage image");
        FillInput(true);
        watched = context.hostImportAlignment != 0u && AgcDriver::Graphics::HostImportFor(context, address, Bytes) != nullptr && AgcDriver::Graphics::WatchedAfterSettle(context, address, Bytes);
        for (const std::uint32_t stored : {0x99663311u, 0x40c08020u}) {
            if (!watched) break;
            for (const auto sampler : {0u, SkipDegamma}) {
                const char* refusal = nullptr;
                Require(image->FillClear(std::array<std::uint32_t, 4>{stored, stored, stored, stored}, StorageTexture::WholeImage, refusal), "composed SKIP_DEGAMMA: the image could not be filled");
                const auto composed = StorageTexture::GpuComposedImages();
                const auto sampled = Sample(device, Format8888Srgb, FilterPoint, sampler, 0u, texels);
                Require(StorageTexture::GpuComposedImages() != composed, "composed SKIP_DEGAMMA: the sampled texture was not composed from the pending image");
                for (std::uint32_t index = 0; index < sampled.size(); ++index) {
                    const auto channel = index % 4u;
                    const auto code = static_cast<std::uint8_t>((index / 4u / Size % Size < Size / 2u ? stored : Unstored) >> (channel * 8u));
                    const float expected = sampler == SkipDegamma || channel == 3u ? static_cast<float>(code) / 255.0f : SrgbToLinear(code);
                    Require(std::fabs(sampled[index] - expected) <= 0.005f, std::string("composed texture ") + (sampler == SkipDegamma ? "with" : "without") + " SKIP_DEGAMMA: thread " + std::to_string(index / 4u) + " component " + std::to_string(channel) + " sampled " + std::to_string(sampled[index]) + ", expected " + std::to_string(expected));
                }
            }
        }
        static_cast<void>(StorageTexture::FlushPending(address, Bytes, nullptr, "composed SKIP_DEGAMMA test"));
        device.WaitIdle();
    }
    GuestAllocations::Mutation().Remove(texels);
    std::puts(watched ? "image sample composed skip degamma tests passed" : "image sample composed skip degamma: skipped, the surface is not imported and watched");
    return watched;
}

}

int main(int argc, char** argv) {
    try {
        const bool composed = argc == 2 && std::string_view(argv[1]) == "--skip-composed";
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex(), std::defer_lock);
        if (composed) gpu.lock();
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (composed) {
            return ComposedTests(*device) ? 0 : VulkanTestSkipped;
        }
        FillTexels();
        if (argc == 2 && (std::string_view(argv[1]) == "--skip-point" || std::string_view(argv[1]) == "--skip-linear")) {
            constexpr std::uint32_t SkipDegamma = 1u << 31u;
            const bool linear = std::string_view(argv[1]) == "--skip-linear";
            const auto filter = linear ? FilterBilinear : FilterPoint;
            FillInput(!linear);
            const auto srgb = Sample(*device, Format8888Srgb, filter, 0u);
            if (!linear) RequireDecoded(srgb, "ordinary sRGB control");
            RequireSame(Sample(*device, Format8888Srgb, filter, 0u), srgb, "ordinary sRGB cache admission control");
            const auto unorm = Sample(*device, Format8888UNorm, filter, 0u);
            Require(srgb != unorm, "sRGB control must differ from encoded UNORM values");
            RequireSame(Sample(*device, Format8888Srgb, filter, SkipDegamma), unorm, "SKIP_DEGAMMA", "through the sRGB descriptor with SKIP_DEGAMMA", "through the UNORM descriptor");
            RequireSame(Sample(*device, Format8888Srgb, filter, SkipDegamma), unorm, "SKIP_DEGAMMA cache admission control");
            RequireSame(Sample(*device, Format8888Srgb, filter, 0u), srgb, "sRGB after SKIP_DEGAMMA", "after changing sampler mode", "before changing sampler mode");
            RequireSame(Sample(*device, Format8888UNorm, filter, SkipDegamma), unorm, "SKIP_DEGAMMA on UNORM", "with SKIP_DEGAMMA", "without SKIP_DEGAMMA");
            RequireSame(Sample(*device, Format8888Srgb, filter, SkipDegamma | ForceDegamma), srgb, "FORCE_DEGAMMA precedence", "with both sampler bits", "with neither sampler bit");
            std::puts("image sample skip degamma tests passed");
            return 0;
        }
        FillInput(true);
        const auto forcedPoint = Sample(*device, Format8888Srgb, FilterPoint, ForceDegamma);
        RequireDecoded(forcedPoint, "8_8_8_8_SRGB");
        RequireSame(forcedPoint, Sample(*device, Format8888Srgb, FilterPoint, 0u), "8_8_8_8_SRGB, point");
        FillInput(false);
        const auto forcedBilinear = Sample(*device, Format8888Srgb, FilterBilinear, ForceDegamma);
        RequireSame(forcedBilinear, Sample(*device, Format8888Srgb, FilterBilinear, 0u), "8_8_8_8_SRGB, bilinear");
        RequireSame(Sample(*device, Format8888Srgb, FilterAnisoBilinear, ForceDegamma, AnisoOverride), forcedBilinear, "8_8_8_8_SRGB, single level", "anisotropically under ANISO_OVERRIDE", "bilinearly");
        FillInput(true);
        const auto unormPoint = Sample(*device, Format8888UNorm, FilterPoint, ForceDegamma);
        RequireDecoded(unormPoint, "8_8_8_8_UNORM");
        RequireSame(unormPoint, forcedPoint, "8_8_8_8_UNORM, point", "through FORCE_DEGAMMA", "as 8_8_8_8_SRGB");
        const auto unormPlain = Sample(*device, Format8888UNorm, FilterPoint, 0u);
        Require(unormPlain[0] != unormPoint[0] || unormPlain[4] != unormPoint[4], "8_8_8_8_UNORM without FORCE_DEGAMMA sampled the decoded values");
        FillInput(false);
        RequireSame(Sample(*device, Format8888UNorm, FilterBilinear, ForceDegamma), forcedBilinear, "8_8_8_8_UNORM, bilinear", "through FORCE_DEGAMMA", "as 8_8_8_8_SRGB");
        RequireSame(Sample(*device, Format32Float, FilterPoint, ForceDegamma), Sample(*device, Format32Float, FilterPoint, 0u), "32_FLOAT, point");
        RequireSame(Sample(*device, FormatBc4UNorm, FilterPoint, ForceDegamma), Sample(*device, FormatBc4UNorm, FilterPoint, 0u), "BC4_UNORM, point");
        FillInput(true);
        RequireSame(Sample(*device, Format8888SNorm, FilterPoint, ForceDegamma), forcedPoint, "8_8_8_8_SNORM, point", "through FORCE_DEGAMMA", "as 8_8_8_8_SRGB");
        FillInput(false);
        RequireSame(Sample(*device, Format8888SNorm, FilterBilinear, ForceDegamma), forcedBilinear, "8_8_8_8_SNORM, bilinear", "through FORCE_DEGAMMA", "as 8_8_8_8_SRGB");
        RequireSame(Sample(*device, Format32UInt, FilterPoint, ForceDegamma), Sample(*device, Format32UInt, FilterPoint, 0u), "32_UINT, point");
        Reject(*device, Format8UInt, "guest format 5, which is not sRGB and has no sRGB view, is sampled through a sampler that forces sRGB decoding");
        std::puts("image sample force degamma tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
