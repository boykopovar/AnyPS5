#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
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
constexpr std::uint32_t Words = 32;
constexpr std::uint32_t Size = 16;
constexpr std::uint32_t Format16UNorm = 7;
constexpr std::uint32_t Type1D = 8;
constexpr std::uint32_t Levels = 3;
constexpr std::uint32_t AddressWords = 12;
constexpr std::uint32_t Result = 16;
constexpr std::uint32_t TexelStep = 800;
constexpr std::uint32_t LevelStep = 16000;
constexpr std::uint32_t OffsetX = 3;
constexpr std::uint32_t PackedOffsets = 0x00073b03;
alignas(256) std::array<std::uint32_t, Threads * Words> Buffer{};
alignas(256) std::array<std::uint8_t, 16384> Line{};

constexpr std::array<std::uint32_t, 38> AccessCode(std::uint32_t instruction) {
    std::array<std::uint32_t, 38> code{};
    std::size_t next = 0;
    code[next++] = 0x34020087u;
    for (std::uint32_t word = 0; word < AddressWords; ++word) {
        code[next++] = 0xe0301000u | (word * 4u);
        code[next++] = 0x80000001u | ((20u + word) << 8u);
    }
    code[next++] = 0xbf8c3f70u;
    code[next++] = instruction;
    code[next++] = 0x00610c14u;
    code[next++] = 0xbf8c3f70u;
    for (std::uint32_t word = 0; word < 4u; ++word) {
        code[next++] = 0xe0701000u | ((Result + word) * 4u);
        code[next++] = 0x80000001u | ((12u + word) << 8u);
    }
    code[next++] = 0xbf810000u;
    return code;
}

constexpr std::array<std::uint32_t, 57> SamplerPairCode() {
    constexpr auto single = AccessCode(0xf11c0110u);
    constexpr std::array<std::uint32_t, 4> borderedSampler{6u << 3u | 6u << 6u, 0xfffu << 12u, 1u << 26u, 2u << 30u};
    std::array<std::uint32_t, 57> code{};
    std::size_t next = 0;
    for (std::uint32_t word = 0; word < borderedSampler.size(); ++word) {
        code[next++] = 0xbe9003ffu + (word << 16u);
        code[next++] = borderedSampler[word];
    }
    for (std::size_t word = 0; word < 28u; ++word) code[next++] = single[word];
    code[next++] = 0xf11c0110u;
    code[next++] = 0x00811014u;
    code[next++] = 0xbf8c3f70u;
    for (std::uint32_t word = 0; word < 8u; ++word) {
        code[next++] = 0xe0701000u | ((Result + word) * 4u);
        code[next++] = 0x80000001u | ((12u + word) << 8u);
    }
    code[next++] = 0xbf810000u;
    return code;
}

enum class Address { Offset, Bias, Gradients, Coordinates, Level };

struct Access {
    const char* name;
    std::uint32_t instruction;
    std::array<Address, 5> order;
    std::uint32_t parts;
    bool leveled;
    bool gathered;
};

constexpr std::array<Access, 8> Accesses{{
    {"image_sample_cl", 0xf0840110u, {Address::Coordinates, Address::Level}, 2u, true, false},
    {"image_sample_b_cl", 0xf0980110u, {Address::Bias, Address::Coordinates, Address::Level}, 3u, true, false},
    {"image_sample_d_cl", 0xf08c0110u, {Address::Gradients, Address::Coordinates, Address::Level}, 3u, true, false},
    {"image_sample_cl_o", 0xf0c40110u, {Address::Offset, Address::Coordinates, Address::Level}, 3u, true, false},
    {"image_sample_b_cl_o", 0xf0d80110u, {Address::Offset, Address::Bias, Address::Coordinates, Address::Level}, 4u, true, false},
    {"image_sample_d_cl_o", 0xf0cc0110u, {Address::Offset, Address::Gradients, Address::Coordinates, Address::Level}, 4u, true, false},
    {"image_gather4_lz_o", 0xf15c0110u, {Address::Offset, Address::Coordinates}, 2u, false, true},
    {"image_gather4_lz", 0xf11c0110u, {Address::Coordinates}, 1u, false, true},
}};

alignas(256) constinit auto Codes = [] {
    struct alignas(256) Slot { std::array<std::uint32_t, 38> words; };
    std::array<Slot, Accesses.size()> codes{};
    for (std::size_t index = 0; index < codes.size(); ++index) codes[index].words = AccessCode(Accesses[index].instruction);
    return codes;
}();

alignas(256) constinit auto PairCode = SamplerPairCode();

constexpr std::array<float, 8> LineV{0.0f, 0.5f, 1.0f, 1.5f, -0.25f, 3.0f, 0.25f, 0.75f};
constexpr std::array<float, 4> OtherGradients{0.0f, 8.0f, -3.0f, 0.5f};

std::uint32_t TexelOf(std::uint32_t tid) {
    return (tid / 4u * 7u + 3u) % Size;
}

std::uint32_t Bits(float value) {
    return std::bit_cast<std::uint32_t>(value);
}

float TexelValue(std::uint32_t level, std::uint32_t x) {
    return static_cast<float>(level * LevelStep + (x % (Size >> level) + 1u) * TexelStep) / 65535.0f;
}

bool HasOffset(const Access& access) {
    return access.order[0] == Address::Offset;
}

std::uint32_t AddressedTexel(const Access& access, std::uint32_t tid, std::uint32_t level) {
    return (TexelOf(tid) >> level) + (HasOffset(access) ? OffsetX : 0u);
}

void FillInput(const Access& access, std::uint32_t level) {
    Buffer.fill(0xdeadbeefu);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        auto* next = &Buffer[tid * Words];
        const auto put = [&](float value) { *next++ = Bits(value); };
        for (std::uint32_t part = 0; part < access.parts; ++part) {
            switch (access.order[part]) {
                case Address::Offset: *next++ = PackedOffsets; break;
                case Address::Bias: put(0.0f); break;
                case Address::Gradients:
                    put(1.0f / static_cast<float>(Size));
                    put(OtherGradients[tid % 4u]);
                    put(OtherGradients[(tid / 4u) % 4u]);
                    put(0.0f);
                    put(OtherGradients[(tid / 2u) % 4u]);
                    put(OtherGradients[(tid / 8u) % 4u]);
                    break;
                case Address::Coordinates:
                    put((static_cast<float>(TexelOf(tid)) + 0.5f) / static_cast<float>(Size));
                    put(LineV[tid % LineV.size()]);
                    put(LineV[(tid + 3u) % LineV.size()]);
                    break;
                case Address::Level: put(static_cast<float>(level)); break;
            }
        }
    }
}

std::array<std::uint32_t, 8> LineDescriptor() {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Line.data()));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format16UNorm << 20u) | (((Size - 1u) & 3u) << 30u),
        (Size - 1u) >> 2u,
        0xfacu | ((Levels - 1u) << 16u) | (Type1D << 28u),
        0u,
        (Levels - 1u) << 4u,
        0u,
        0u,
    };
}

void FillLine() {
    const auto geometry = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(LineDescriptor()));
    Require(geometry.guestBytes <= Line.size(), "image volume clamp and gather on a line: the texture does not fit the texel storage");
    std::fill(Line.begin(), Line.end(), 0xeeu);
    for (std::uint32_t level = 0; level < Levels; ++level) {
        for (std::uint32_t x = 0; x < (Size >> level); ++x) {
            const auto value = static_cast<std::uint16_t>(level * LevelStep + (x + 1u) * TexelStep);
            auto* texel = &Line[geometry.mips.at(level).tiledOffset + x * 2u];
            texel[0] = static_cast<std::uint8_t>(value);
            texel[1] = static_cast<std::uint8_t>(value >> 8u);
        }
    }
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

enum class Border { None, White, Table, TableAlongX };

std::array<std::uint32_t, 4> SamplerDescriptor(Border border) {
    const auto clamp = border == Border::None ? 0u : 6u << 3u | 6u << 6u | (border == Border::TableAlongX ? 6u : 0u);
    const auto type = border == Border::None ? 0u : border == Border::White ? 2u : 3u;
    return {clamp, 0xfffu << 12u, 1u << 26u, type << 30u};
}

void Run(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, Border border) {
    std::vector<std::uint32_t> userData(16, 0u);
    const auto buffer = BufferDescriptor(Buffer.data(), static_cast<std::uint32_t>(Buffer.size() * 4u));
    const auto texture = LineDescriptor();
    const auto sampler = SamplerDescriptor(border);
    std::copy(buffer.begin(), buffer.end(), userData.begin());
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    std::copy(sampler.begin(), sampler.end(), userData.begin() + 12);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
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
}

void Check(const Access& access, std::uint32_t level, std::uint32_t result = Result) {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto x = AddressedTexel(access, tid, level);
        std::array<float, 4> expected{TexelValue(level, x)};
        if (access.gathered) expected = {TexelValue(level, x), TexelValue(level, x + 1u), TexelValue(level, x + 1u), TexelValue(level, x)};
        for (std::uint32_t component = 0; component < (access.gathered ? 4u : 1u); ++component) {
            const float value = std::bit_cast<float>(Buffer[tid * Words + result + component]);
            Require(std::fabs(value - expected[component]) <= 1.0e-6f, std::string(access.name) + " 3d on a 1D texture at mip " + std::to_string(level) + ": thread " + std::to_string(tid) + " component " + std::to_string(component) + " is " + std::to_string(value) + ", expected " + std::to_string(expected[component]));
        }
    }
}

void RequireTableRead(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::string& name) {
    try {
        Run(device, code, Border::TableAlongX);
    } catch (const std::exception& error) {
        Require(std::string(error.what()).find("table base register was never written") != std::string::npos, name + " with a table border along x: unexpected error: " + error.what());
        return;
    }
    Require(false, name + " with a table border along x ran without a table base");
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const bool nonConstantOffsets = device->Target().nonConstantImageOffsets;
        if (!nonConstantOffsets) std::puts("image_sample_*_cl_o cases skipped without VK_KHR_maintenance8");
        const auto& capabilities = device->Target().supportedCapabilities;
        const bool lodClamps = std::find(capabilities.begin(), capabilities.end(), static_cast<std::uint32_t>(spv::CapabilityMinLod)) != capabilities.end();
        if (!lodClamps) std::puts("image_sample_*_cl cases skipped without shaderResourceMinLod");
        const auto runs = [&](const Access& access) { return (nonConstantOffsets || access.gathered || !HasOffset(access)) && (lodClamps || !access.leveled); };
        FillLine();
        for (std::size_t index = 0; index < Accesses.size(); ++index) {
            const auto& access = Accesses[index];
            if (!runs(access)) continue;
            for (std::uint32_t level = 0; level < (access.leveled ? Levels : 1u); ++level) {
                for (const auto border : {Border::None, Border::White, Border::Table}) {
                    FillInput(access, level);
                    Run(*device, Codes[index].words, border);
                    Check(access, level);
                }
            }
        }
        const auto& gather = Accesses.back();
        FillInput(gather, 0u);
        Run(*device, PairCode, Border::None);
        Check(gather, 0u);
        Check(gather, 0u, Result + 4u);
        for (const auto& access : Accesses) {
            if (!runs(access)) continue;
            FillInput(access, 0u);
            RequireTableRead(*device, Codes[static_cast<std::size_t>(&access - Accesses.data())].words, access.name);
        }
        std::puts("image volume clamp and gather on line tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
