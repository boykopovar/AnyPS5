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
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Words = 32;
constexpr std::uint32_t SampleWord = 8;
constexpr std::uint32_t GatherWord = 12;
constexpr std::uint32_t ArrayWord = 16;
constexpr std::uint32_t Size = 16;
constexpr std::uint32_t Faces = 6;
constexpr std::uint32_t Format8888UNorm = 56;
constexpr std::uint32_t TypeCube = 11;
alignas(256) std::array<std::uint32_t, Threads * Words> Buffer{};
alignas(256) std::array<std::uint8_t, 65536> Texels{};

alignas(256) constexpr std::array<std::uint32_t, 42> Code{
    0x34020087, 0xe0301000, 0x80000201, 0xe0301004, 0x80000301, 0xe0301008, 0x80000401, 0xe030100c,
    0x80000501, 0xbf8c3f70, 0xf0dc0f18, 0x00610602, 0xf15c0118, 0x00610a02, 0xf0dc0f28, 0x00610e02,
    0xbf8c3f70, 0xe0701020, 0x80000601, 0xe0701024, 0x80000701, 0xe0701028, 0x80000801, 0xe070102c,
    0x80000901, 0xe0701030, 0x80000a01, 0xe0701034, 0x80000b01, 0xe0701038, 0x80000c01, 0xe070103c,
    0x80000d01, 0xe0701040, 0x80000e01, 0xe0701044, 0x80000f01, 0xe0701048, 0x80001001, 0xe070104c,
    0x80001101, 0xbf810000,
};

struct Sample {
    std::uint32_t face;
    std::uint32_t x;
    std::uint32_t y;
    std::int32_t offsetX;
    std::int32_t offsetY;
};

Sample SampleOf(std::uint32_t tid) {
    return {tid % Faces, 2u + (tid * 7u) % 11u, 2u + (tid * 5u) % 11u, static_cast<std::int32_t>(tid % 5u) - 2, static_cast<std::int32_t>(tid % 3u) - 1};
}

std::uint32_t Bits(float value) {
    return std::bit_cast<std::uint32_t>(value);
}

std::array<std::uint32_t, 8> TextureDescriptor(const void* data) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format8888UNorm << 20u) | (((Size - 1u) & 3u) << 30u),
        ((Size - 1u) >> 2u) | ((Size - 1u) << 14u),
        0xfacu | (TypeCube << 28u),
        Faces - 1u,
        0u,
        0u,
        0u,
    };
}

void FillInput() {
    Buffer.fill(0xdeadbeefu);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto sample = SampleOf(tid);
        auto* words = &Buffer[tid * Words];
        words[0] = (static_cast<std::uint32_t>(sample.offsetX) & 0x3fu) | ((static_cast<std::uint32_t>(sample.offsetY) & 0x3fu) << 8u);
        words[1] = Bits(1.0f + (static_cast<float>(sample.x) + 0.5f) / static_cast<float>(Size));
        words[2] = Bits(1.0f + (static_cast<float>(sample.y) + 0.5f) / static_cast<float>(Size));
        words[3] = Bits(static_cast<float>(sample.face));
    }
}

void FillTexture() {
    Texels.fill(0xeeu);
    const auto surface = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(Texels.data())));
    Require(surface.layers == Faces && surface.mips.size() == 1u && surface.guestBytes <= Texels.size(), "image sample cube offset: the cube does not fit the texel storage");
    const auto& mip = surface.mips[0];
    for (std::uint32_t face = 0; face < Faces; ++face) {
        for (std::uint32_t y = 0; y < mip.height; ++y) {
            for (std::uint32_t x = 0; x < mip.width; ++x) {
                auto* texel = &Texels[surface.GuestLayerOffset(face) + mip.tiledOffset + static_cast<std::uint64_t>(y) * mip.pitchBytes + x * 4u];
                texel[0] = static_cast<std::uint8_t>(x);
                texel[1] = static_cast<std::uint8_t>(y);
                texel[2] = static_cast<std::uint8_t>(face);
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
    return {0u, 0xfffu << 12u, 0u, 0u};
}

void Run(AgcDriver::VulkanDevice& device, bool nativeOffsets) {
    std::vector<std::uint32_t> userData(16, 0u);
    const auto buffer = BufferDescriptor(Buffer.data(), static_cast<std::uint32_t>(Buffer.size() * 4u));
    const auto texture = TextureDescriptor(Texels.data());
    const auto sampler = SamplerDescriptor();
    std::copy(buffer.begin(), buffer.end(), userData.begin());
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    std::copy(sampler.begin(), sampler.end(), userData.begin() + 12);
    const std::span<const std::uint32_t> code(Code);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    request.target.nonConstantImageOffsets = request.target.nonConstantImageOffsets && nativeOffsets;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

long Unorm(std::uint32_t tid, std::uint32_t word) {
    return std::lround(std::bit_cast<float>(Buffer[tid * Words + word]) * 255.0f);
}

void Check() {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto sample = SampleOf(tid);
        const auto where = "thread " + std::to_string(tid) + " (face " + std::to_string(sample.face) + ", texel " + std::to_string(sample.x) + "," + std::to_string(sample.y) + ", offset " + std::to_string(sample.offsetX) + "," + std::to_string(sample.offsetY) + ")";
        const std::array<long, 4> texel{static_cast<long>(sample.x), static_cast<long>(sample.y), static_cast<long>(sample.face), 255};
        for (std::uint32_t component = 0; component < 4u; ++component) {
            Require(Unorm(tid, SampleWord + component) == texel[component], "image_sample_lz_o on a cube applied its texel offset: " + where + " component " + std::to_string(component) + " is " + std::to_string(Unorm(tid, SampleWord + component)));
            Require(Unorm(tid, ArrayWord + component) == texel[component], "image_sample_lz_o with DIM 2D_ARRAY on a cube T# applied its texel offset: " + where + " component " + std::to_string(component) + " is " + std::to_string(Unorm(tid, ArrayWord + component)));
        }
        const std::array<long, 4> gathered{static_cast<long>(sample.x), static_cast<long>(sample.x) + 1, static_cast<long>(sample.x) + 1, static_cast<long>(sample.x)};
        for (std::uint32_t component = 0; component < 4u; ++component) {
            Require(Unorm(tid, GatherWord + component) == gathered[component], "image_gather4_lz_o on a cube applied its texel offset: " + where + " texel " + std::to_string(component) + " is " + std::to_string(Unorm(tid, GatherWord + component)));
        }
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        FillTexture();
        for (const bool nativeOffsets : {true, false}) {
            try {
                FillInput();
                Run(*device, nativeOffsets);
                Check();
            } catch (const std::exception& error) {
                throw std::runtime_error(std::string(nativeOffsets ? "with the device's texel offset support: " : "without VK_KHR_maintenance8 texel offsets: ") + error.what());
            }
        }
        std::puts("image sample cube offset tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
