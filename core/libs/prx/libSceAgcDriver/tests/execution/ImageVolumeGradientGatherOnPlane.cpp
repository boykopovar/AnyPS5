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
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Type2DArray = 13;
constexpr std::uint32_t Levels = 3;
constexpr std::uint32_t Layers = 4;
constexpr std::uint32_t AddressWords = 12;
constexpr std::uint32_t Result = 16;
constexpr std::int32_t OffsetX = 3;
constexpr std::int32_t OffsetY = -5;
constexpr std::uint32_t PackedOffsets = 0x00073b03;
alignas(256) std::array<std::uint32_t, Threads * Words> Buffer{};
alignas(256) std::array<std::uint8_t, 65536> Plane{};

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
    constexpr std::array<std::uint32_t, 4> borderedSampler{6u << 6u, 0xfffu << 12u, 1u << 26u, 2u << 30u};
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

enum class Address { Offset, Bias, Gradients, Coordinates, Clamp };

struct Access {
    const char* name;
    std::uint32_t instruction;
    std::array<Address, 5> order;
    std::uint32_t parts;
    bool gathered;
};

constexpr std::array<Access, 10> Accesses{{
    {"image_sample_d", 0xf0880110u, {Address::Gradients, Address::Coordinates}, 2u, false},
    {"image_sample_d_o", 0xf0c80110u, {Address::Offset, Address::Gradients, Address::Coordinates}, 3u, false},
    {"image_sample_cl", 0xf0840110u, {Address::Coordinates, Address::Clamp}, 2u, false},
    {"image_sample_b_cl", 0xf0980110u, {Address::Bias, Address::Coordinates, Address::Clamp}, 3u, false},
    {"image_sample_d_cl", 0xf08c0110u, {Address::Gradients, Address::Coordinates, Address::Clamp}, 3u, false},
    {"image_sample_cl_o", 0xf0c40110u, {Address::Offset, Address::Coordinates, Address::Clamp}, 3u, false},
    {"image_sample_b_cl_o", 0xf0d80110u, {Address::Offset, Address::Bias, Address::Coordinates, Address::Clamp}, 4u, false},
    {"image_sample_d_cl_o", 0xf0cc0110u, {Address::Offset, Address::Gradients, Address::Coordinates, Address::Clamp}, 4u, false},
    {"image_gather4_lz", 0xf11c0110u, {Address::Coordinates}, 1u, true},
    {"image_gather4_lz_o", 0xf15c0110u, {Address::Offset, Address::Coordinates}, 2u, true},
}};

alignas(256) constinit auto Codes = [] {
    struct alignas(256) Slot { std::array<std::uint32_t, 38> words; };
    std::array<Slot, Accesses.size()> codes{};
    for (std::size_t index = 0; index < codes.size(); ++index) codes[index].words = AccessCode(Accesses[index].instruction);
    return codes;
}();

alignas(256) constinit auto PairCode = SamplerPairCode();

constexpr std::array<float, 8> Thirds{0.0f, 1.0f, 2.0f, 3.0f, 0.4f, 7.0f, -1.0f, 2.6f};
constexpr std::array<std::uint32_t, 8> ThirdLayers{0u, 1u, 2u, 3u, 0u, 3u, 0u, 3u};
constexpr std::array<float, 4> ThirdGradients{0.0f, 8.0f, -3.0f, 0.5f};

bool Has(const Access& access, Address part) {
    return std::find(access.order.begin(), access.order.begin() + access.parts, part) != access.order.begin() + access.parts;
}

std::uint32_t TexelX(std::uint32_t tid) {
    return (tid / 4u * 7u + 3u) % Size;
}

std::uint32_t TexelY(std::uint32_t tid) {
    return (tid / 4u * 5u + 9u) % Size;
}

std::uint16_t Texel(std::uint32_t level, std::uint32_t layer, std::uint32_t x, std::uint32_t y) {
    const auto extent = Size >> level;
    return static_cast<std::uint16_t>((level << 14u | layer << 12u | (y % extent) << 8u | (x % extent) << 4u) + 9u);
}

void FillInput(const Access& access, std::uint32_t level) {
    Buffer.fill(0xdeadbeefu);
    const bool clamped = Has(access, Address::Clamp);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        auto* next = &Buffer[tid * Words];
        const auto put = [&](float value) { *next++ = std::bit_cast<std::uint32_t>(value); };
        const auto step = static_cast<float>(clamped ? 1u : 1u << level) / static_cast<float>(Size);
        for (std::uint32_t part = 0; part < access.parts; ++part) {
            switch (access.order[part]) {
                case Address::Offset: *next++ = PackedOffsets; break;
                case Address::Bias: put(0.0f); break;
                case Address::Gradients:
                    put(step);
                    put(0.0f);
                    put(ThirdGradients[tid % 4u]);
                    put(0.0f);
                    put(step);
                    put(ThirdGradients[(tid / 4u) % 4u]);
                    break;
                case Address::Coordinates:
                    put((static_cast<float>(TexelX(tid)) + 0.75f) / static_cast<float>(Size));
                    put((static_cast<float>(TexelY(tid)) + 0.75f) / static_cast<float>(Size));
                    put(Thirds[tid / 4u]);
                    break;
                case Address::Clamp: put(static_cast<float>(level)); break;
            }
        }
    }
}

std::array<std::uint32_t, 8> PlaneDescriptor(bool layered) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Plane.data()));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format16UNorm << 20u) | (((Size - 1u) & 3u) << 30u),
        ((Size - 1u) >> 2u) | ((Size - 1u) << 14u),
        0xfacu | ((Levels - 1u) << 16u) | ((layered ? Type2DArray : Type2D) << 28u),
        layered ? Layers - 1u : 0u,
        (Levels - 1u) << 4u,
        0u,
        0u,
    };
}

void FillPlane(bool layered) {
    const auto geometry = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(PlaneDescriptor(layered)));
    Require(geometry.guestBytes <= Plane.size(), "image volume gradient and gather on a plane: the texture does not fit the texel storage");
    std::fill(Plane.begin(), Plane.end(), 0xeeu);
    for (std::uint32_t layer = 0; layer < (layered ? Layers : 1u); ++layer) {
        for (std::uint32_t level = 0; level < Levels; ++level) {
            const auto& mip = geometry.mips.at(level);
            for (std::uint32_t y = 0; y < (Size >> level); ++y) {
                for (std::uint32_t x = 0; x < (Size >> level); ++x) {
                    const auto value = Texel(level, layer, x, y);
                    auto* texel = &Plane[geometry.GuestLayerOffset(layer) + mip.tiledOffset + static_cast<std::uint64_t>(y) * mip.pitchBytes + x * 2u];
                    texel[0] = static_cast<std::uint8_t>(value);
                    texel[1] = static_cast<std::uint8_t>(value >> 8u);
                }
            }
        }
    }
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

void Run(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, bool layered, std::uint32_t clampZ) {
    std::vector<std::uint32_t> userData(16, 0u);
    const auto buffer = BufferDescriptor(Buffer.data(), static_cast<std::uint32_t>(Buffer.size() * 4u));
    const auto texture = PlaneDescriptor(layered);
    const std::array<std::uint32_t, 4> sampler{clampZ << 6u, 0xfffu << 12u, 1u << 26u, 2u << 30u};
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

void Check(const Access& access, bool layered, std::uint32_t clampZ, std::uint32_t level, std::uint32_t result = Result) {
    const bool offset = Has(access, Address::Offset);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto layer = layered ? ThirdLayers[tid / 4u] : 0u;
        const auto x = (TexelX(tid) >> level) + (offset ? static_cast<std::uint32_t>(OffsetX) : 0u);
        const auto y = (TexelY(tid) >> level) + (offset ? static_cast<std::uint32_t>(OffsetY) : 0u);
        std::array<std::uint32_t, 4> expected{Texel(level, layer, x, y)};
        if (access.gathered) expected = {Texel(level, layer, x, y + 1u), Texel(level, layer, x + 1u, y + 1u), Texel(level, layer, x + 1u, y), Texel(level, layer, x, y)};
        for (std::uint32_t component = 0; component < (access.gathered ? 4u : 1u); ++component) {
            const auto value = std::lround(std::bit_cast<float>(Buffer[tid * Words + result + component]) * 65535.0f);
            Require(value == static_cast<long>(expected[component]), std::string(access.name) + " 3d on a 2D " + (layered ? "array " : "") + "texture with z clamp " + std::to_string(clampZ) + " at mip " + std::to_string(level) + ": thread " + std::to_string(tid) + " component " + std::to_string(component) + " is " + std::to_string(value) + ", expected " + std::to_string(expected[component]));
        }
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const bool nonConstantOffsets = device->Target().nonConstantImageOffsets;
        if (!nonConstantOffsets) std::puts("image_sample_*_o cases skipped without VK_KHR_maintenance8");
        const auto& capabilities = device->Target().supportedCapabilities;
        const bool lodClamps = std::find(capabilities.begin(), capabilities.end(), static_cast<std::uint32_t>(spv::CapabilityMinLod)) != capabilities.end();
        if (!lodClamps) std::puts("image_sample_*_cl cases skipped without shaderResourceMinLod");
        for (const bool layered : {false, true}) {
            FillPlane(layered);
            for (std::size_t index = 0; index < Accesses.size(); ++index) {
                const auto& access = Accesses[index];
                if (!nonConstantOffsets && !access.gathered && Has(access, Address::Offset)) continue;
                if (!lodClamps && Has(access, Address::Clamp)) continue;
                for (std::uint32_t level = 0; level < (access.gathered ? 1u : Levels); ++level) {
                    for (const std::uint32_t clampZ : {0u, 2u, 6u}) {
                        FillInput(access, level);
                        Run(*device, Codes[index].words, layered, clampZ);
                        Check(access, layered, clampZ, level);
                    }
                }
            }
            const auto& gather = Accesses[8];
            FillInput(gather, 0u);
            Run(*device, PairCode, layered, 0u);
            Check(gather, layered, 0u, 0u);
            Check(gather, layered, 6u, 0u, Result + 4u);
        }
        std::puts("image volume gradient and gather on plane tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
