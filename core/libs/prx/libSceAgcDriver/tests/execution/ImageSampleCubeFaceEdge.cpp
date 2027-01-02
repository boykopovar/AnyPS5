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
#include <cstdlib>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Groups = 2;
constexpr std::uint32_t Words = 8;
constexpr std::uint32_t ResultWord = 4;
constexpr std::uint32_t Size = 8;
constexpr std::uint32_t Faces = 6;
constexpr std::uint32_t Format32Float = 22;
constexpr std::uint32_t TypeCube = 11;
constexpr std::uint32_t ClampWrap = 0;
constexpr std::uint32_t ClampEdge = 2;
constexpr double Tolerance = 1.0 / 64.0;
alignas(256) std::array<std::uint32_t, Groups * Threads * Words> Buffer{};
alignas(256) std::array<std::uint8_t, 65536> Texels{};
alignas(256) std::array<std::uint32_t, 32> Srt{};
alignas(256) std::array<std::uint32_t, Groups * 4> Table{};
alignas(256) std::array<std::uint32_t, 4> Keys{};

alignas(256) constexpr std::array<std::uint32_t, 10> DirectCode{
    0x34020085u, 0xe03c1000u, 0x80000201u, 0xbf8c3f70u, 0xf09c0f18u, 0x00610502u, 0xbf8c3f70u, 0xe0781010u, 0x80000501u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 29> TableCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080300u, 0xfa000020u, 0xf40c0400u, 0xfa000040u,
    0x8f188202u, 0xbf8cc07fu, 0xf4200644u, 0x30000000u, 0xbf8cc07fu, 0x8f1a8419u, 0xf4280706u, 0x34000000u,
    0x7e120202u, 0x34121285u, 0x4a021300u, 0x34020285u, 0xe03c1000u, 0x80010201u, 0xbf8c0070u, 0xf09c0f18u,
    0x00e40502u, 0xbf8c3f70u, 0xe0781010u, 0x80010501u, 0xbf810000u,
};

struct Sample {
    std::uint32_t face;
    double x;
    double y;
};

Sample SampleOf(std::uint32_t tid) {
    constexpr double low = 0.25;
    constexpr double high = static_cast<double>(Size) - 0.25;
    if (tid < Faces * 4u) {
        const double along = static_cast<double>((tid * 3u) % Size) + 0.5;
        switch (tid % 4u) {
            case 0u: return {tid / 4u, low, along};
            case 1u: return {tid / 4u, high, along};
            case 2u: return {tid / 4u, along, low};
            default: return {tid / 4u, along, high};
        }
    }
    if (tid < Faces * 5u) {
        const auto corner = tid % 4u;
        return {tid - Faces * 4u, (corner & 1u) != 0u ? high : low, (corner & 2u) != 0u ? high : low};
    }
    return tid % 2u == 0u ? Sample{2u, 3.5, 4.5} : Sample{5u, 4.0, 2.75};
}

double Value(std::uint32_t face, std::uint32_t x, std::uint32_t y) {
    return 1000.0 * static_cast<double>(face + 1u) + 10.0 * static_cast<double>(x) + static_cast<double>(y);
}

std::uint32_t Address(std::int32_t coordinate, std::uint32_t clamp) {
    const auto size = static_cast<std::int32_t>(Size);
    if (clamp == ClampWrap) return static_cast<std::uint32_t>(((coordinate % size) + size) % size);
    return static_cast<std::uint32_t>(std::clamp(coordinate, 0, size - 1));
}

double Expected(const Sample& sample, std::uint32_t clamp) {
    const double fx = sample.x - 0.5;
    const double fy = sample.y - 0.5;
    const auto x0 = static_cast<std::int32_t>(std::floor(fx));
    const auto y0 = static_cast<std::int32_t>(std::floor(fy));
    const double ax = fx - static_cast<double>(x0);
    const double ay = fy - static_cast<double>(y0);
    const auto texel = [&](std::int32_t dx, std::int32_t dy) { return Value(sample.face, Address(x0 + dx, clamp), Address(y0 + dy, clamp)); };
    return (1.0 - ax) * (1.0 - ay) * texel(0, 0) + ax * (1.0 - ay) * texel(1, 0) + (1.0 - ax) * ay * texel(0, 1) + ax * ay * texel(1, 1);
}

std::uint32_t Bits(float value) {
    return std::bit_cast<std::uint32_t>(value);
}

std::array<std::uint32_t, 8> TextureDescriptor() {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Texels.data()));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32Float << 20u) | (((Size - 1u) & 3u) << 30u),
        ((Size - 1u) >> 2u) | ((Size - 1u) << 14u),
        0xfacu | (TypeCube << 28u),
        Faces - 1u,
        0u,
        0u,
        0u,
    };
}

void FillTexture() {
    Texels.fill(0u);
    const auto surface = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor()));
    Require(surface.layers == Faces && surface.mips.size() == 1u && surface.guestBytes <= Texels.size(), "image sample cube face edge: the cube does not fit the texel storage");
    const auto& mip = surface.mips[0];
    for (std::uint32_t face = 0; face < Faces; ++face) {
        for (std::uint32_t y = 0; y < mip.height; ++y) {
            for (std::uint32_t x = 0; x < mip.width; ++x) {
                const auto bits = Bits(static_cast<float>(Value(face, x, y)));
                std::copy_n(reinterpret_cast<const std::uint8_t*>(&bits), 4u, &Texels[surface.GuestLayerOffset(face) + mip.tiledOffset + static_cast<std::uint64_t>(y) * mip.pitchBytes + x * 4u]);
            }
        }
    }
}

void FillInput() {
    Buffer.fill(0xdeadbeefu);
    for (std::uint32_t group = 0; group < Groups; ++group) {
        for (std::uint32_t tid = 0; tid < Threads; ++tid) {
            const auto sample = SampleOf(tid);
            auto* words = &Buffer[(group * Threads + tid) * Words];
            words[0] = Bits(static_cast<float>(1.0 + sample.x / static_cast<double>(Size)));
            words[1] = Bits(static_cast<float>(1.0 + sample.y / static_cast<double>(Size)));
            words[2] = Bits(static_cast<float>(sample.face));
        }
    }
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::array<std::uint32_t, 4> SamplerDescriptor(std::uint32_t clamp) {
    return {clamp | (clamp << 3u) | (ClampEdge << 6u) | (1u << 28u), 0xfffu << 12u, (1u << 20u) | (1u << 22u) | (1u << 26u), 0u};
}

const char* ClampName(std::uint32_t clamp) {
    return clamp == ClampWrap ? "wrap" : "clamp to last texel";
}

void Dispatch(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData, std::span<const ShaderRecompiler::MemoryRegion> memory, bool groupId, std::uint32_t groups) {
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {groupId, false, false}, false, 1};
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

bool CubeViewsHonourWrap(const AgcDriver::VulkanDevice& device) {
    return !device.DeviceName().starts_with("llvmpipe") || !TargetHasCapability(device.Target(), spv::CapabilitySampledCubeArray);
}

void Check(std::uint32_t group, std::uint32_t clamp, const std::string& path) {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto sample = SampleOf(tid);
        const double value = std::bit_cast<float>(Buffer[(group * Threads + tid) * Words + ResultWord]);
        const double expected = Expected(sample, clamp);
        Require(std::fabs(value - expected) <= Tolerance, path + " cube sample with DISABLE_CUBE_WRAP and " + ClampName(clamp) + ": thread " + std::to_string(tid) + " at texel (" + std::to_string(sample.x) + ", " + std::to_string(sample.y) + ") of face " + std::to_string(sample.face) + " read " + std::to_string(value) + ", expected " + std::to_string(expected) + ", the bilinear result of that face alone with the S# addressing at its edges (each face adds 1000, so an error of hundreds is a neighbouring face filtered in across the edge, as a seamless sampler would)");
    }
}

void RunDirect(AgcDriver::VulkanDevice& device, std::uint32_t clamp) {
    FillInput();
    std::vector<std::uint32_t> userData(16, 0u);
    const auto buffer = BufferDescriptor(Buffer.data(), static_cast<std::uint32_t>(Buffer.size() * 4u));
    const auto texture = TextureDescriptor();
    const auto sampler = SamplerDescriptor(clamp);
    std::copy(buffer.begin(), buffer.end(), userData.begin());
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    std::copy(sampler.begin(), sampler.end(), userData.begin() + 12);
    const std::span<const std::uint32_t> code(DirectCode);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    Dispatch(device, code, userData, memory, false, 1);
    Check(0, clamp, "direct S#");
}

void RunTable(AgcDriver::VulkanDevice& device, std::uint32_t selected) {
    FillInput();
    constexpr std::array<std::uint32_t, Groups> entries{ClampEdge, ClampWrap};
    for (std::uint32_t entry = 0; entry < Groups; ++entry) {
        const auto sampler = SamplerDescriptor(entries[entry]);
        std::copy(sampler.begin(), sampler.end(), Table.begin() + entry * 4u);
    }
    Keys = {selected, selected, 1u - selected, 1u - selected};
    Srt.fill(0u);
    const auto buffer = BufferDescriptor(Buffer.data(), static_cast<std::uint32_t>(Buffer.size() * 4u));
    const auto keys = BufferDescriptor(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
    const auto table = BufferDescriptor(Table.data(), static_cast<std::uint32_t>(sizeof(Table)));
    const auto texture = TextureDescriptor();
    std::copy(buffer.begin(), buffer.end(), Srt.begin());
    std::copy(keys.begin(), keys.end(), Srt.begin() + 4);
    std::copy(table.begin(), table.end(), Srt.begin() + 8);
    std::copy(texture.begin(), texture.end(), Srt.begin() + 16);
    const auto root = reinterpret_cast<std::uintptr_t>(Srt.data());
    const std::array<std::uint32_t, 2> userData{static_cast<std::uint32_t>(root), static_cast<std::uint32_t>(static_cast<std::uint64_t>(root) >> 32u)};
    const std::span<const std::uint32_t> code(TableCode);
    const std::array<ShaderRecompiler::MemoryRegion, 4> memory{{
        {reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)},
        {reinterpret_cast<std::uintptr_t>(Srt.data()), std::as_bytes(std::span(Srt))},
        {reinterpret_cast<std::uintptr_t>(Table.data()), std::as_bytes(std::span(Table))},
        {reinterpret_cast<std::uintptr_t>(Keys.data()), std::as_bytes(std::span(Keys))},
    }};
    Dispatch(device, code, userData, memory, true, Groups);
    for (std::uint32_t group = 0; group < Groups; ++group) {
        if (entries[Keys[group]] == ClampWrap && !CubeViewsHonourWrap(device)) continue;
        Check(group, entries[Keys[group]], "sampler table entry " + std::to_string(Keys[group]) + " selected by group " + std::to_string(group) + ":");
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        FillTexture();
        RunDirect(*device, ClampEdge);
        if (CubeViewsHonourWrap(*device)) RunDirect(*device, ClampWrap);
        RunTable(*device, 0u);
        RunTable(*device, 1u);
        std::printf("image sample cube face edge tests passed%s\n", std::getenv("APS5_NO_NON_SEAMLESS_CUBE_MAP") != nullptr ? " with VK_EXT_non_seamless_cube_map left off" : "");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
