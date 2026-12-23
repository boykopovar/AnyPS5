#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include "ExecutionHelpers.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <numeric>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 128;
constexpr std::uint32_t Size = 8;
constexpr std::uint32_t Levels = 2;
constexpr std::uint32_t Slices = 12;
constexpr std::uint32_t Format32Uint = 20;
constexpr std::uint32_t TypeCube = 11;
constexpr std::uint32_t FirstTexel = 0x01000000u;
constexpr std::uint32_t FirstValue = 0x40000000u;
alignas(256) std::array<std::uint32_t, Threads> Result{};
alignas(65536) std::array<std::uint32_t, 16384> Texels{};

alignas(256) constexpr std::array<std::uint32_t, 13> LoadCode{
    0x36020083, 0xd5480002, 0x02090500, 0x2c060084, 0x7e08020c, 0x4a0a000d, 0x340c0082, 0xf0001118, 0x00010501, 0xbf8c3f70, 0xe0701000, 0x80000506, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 13> LoadMipCode{
    0x36020083, 0xd5480002, 0x02090500, 0x2c060084, 0x7e08020c, 0x4a0a000d, 0x340c0082, 0xf0041128, 0x00010501, 0xbf8c3f70, 0xe0701000, 0x80000506, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 13> LoadMipPackedCode{
    0x36020083, 0xd5480002, 0x02090500, 0x2c060084, 0x7e08020c, 0x4a0a000d, 0x340c0082, 0xf0100128, 0x00010501, 0xbf8c3f70, 0xe0701000, 0x80000506, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 13> StoreCode{
    0x36020083, 0xd5480002, 0x02090500, 0x2c060084, 0x7e08020c, 0x4a0a000d, 0x340c0082, 0xf0201118, 0x00010501, 0xbf8c3f70, 0xe0701000, 0x80000506, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 13> StoreMipCode{
    0x36020083, 0xd5480002, 0x02090500, 0x2c060084, 0x7e08020c, 0x4a0a000d, 0x340c0082, 0xf0241128, 0x00010501, 0xbf8c3f70, 0xe0701000, 0x80000506, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 13> StorePackedCode{
    0x36020083, 0xd5480002, 0x02090500, 0x2c060084, 0x7e08020c, 0x4a0a000d, 0x340c0082, 0xf0280128, 0x00010501, 0xbf8c3f70, 0xe0701000, 0x80000506, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 13> AtomicAddCode{
    0x36020083, 0xd5480002, 0x02090500, 0x2c060084, 0x7e08020c, 0x4a0a000d, 0x340c0082, 0xf0443128, 0x00010501, 0xbf8c3f70, 0xe0701000, 0x80000506, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 13> AtomicSwapCode{
    0x36020083, 0xd5480002, 0x02090500, 0x2c060084, 0x7e08020c, 0x4a0a000d, 0x340c0082, 0xf03c3118, 0x00010501, 0xbf8c3f70, 0xe0701000, 0x80000506, 0xbf810000,
};

enum class Access { Load, Store, Add, Swap };

struct Operation {
    const char* name;
    std::span<const std::uint32_t> code;
    Access access;
    bool mip;
};

const std::array<Operation, 8> Operations{{
    {"image_load", LoadCode, Access::Load, false},
    {"image_load_mip", LoadMipCode, Access::Load, true},
    {"image_load_mip_pck", LoadMipPackedCode, Access::Load, true},
    {"image_store", StoreCode, Access::Store, false},
    {"image_store_mip", StoreMipCode, Access::Store, true},
    {"image_store_pck", StorePackedCode, Access::Store, false},
    {"image_atomic_add", AtomicAddCode, Access::Add, false},
    {"image_atomic_swap", AtomicSwapCode, Access::Swap, false},
}};

struct RegisteredTexels {
    RegisteredTexels() { GuestAllocations::Mutation().Add(Texels.data(), sizeof(Texels), true, true, true); }
    ~RegisteredTexels() { GuestAllocations::Mutation().Remove(Texels.data()); }
};

std::array<std::uint32_t, 8> CubeDescriptor(std::uint32_t baseArray, std::uint32_t depth) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Texels.data()));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32Uint << 20u) | (((Size - 1u) & 3u) << 30u),
        ((Size - 1u) >> 2u) | ((Size - 1u) << 14u),
        0xfacu | ((Levels - 1u) << 16u) | (TypeCube << 28u),
        depth | (baseArray << 16u),
        (Levels - 1u) << 4u,
        0u,
        0u,
    };
}

std::size_t TexelIndex(const AgcDriver::Graphics::SurfaceGeometry& geometry, std::uint32_t slice, std::uint32_t level, std::uint32_t x, std::uint32_t y) {
    const auto& mip = geometry.mips.at(level);
    return static_cast<std::size_t>((geometry.GuestLayerOffset(slice) + mip.tiledOffset + static_cast<std::uint64_t>(y) * mip.pitchBytes) / 4u + x);
}

void Dispatch(AgcDriver::VulkanDevice& device, const Operation& operation, std::uint32_t baseArray, std::uint32_t depth, std::uint32_t level) {
    std::vector<std::uint32_t> userData(16, 0u);
    const auto buffer = BufferDescriptor(Result.data(), sizeof(Result));
    const auto texture = CubeDescriptor(baseArray, depth);
    std::copy(buffer.begin(), buffer.end(), userData.begin());
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    userData[12] = level;
    userData[13] = FirstValue;
    const auto pc = reinterpret_cast<std::uintptr_t>(operation.code.data());
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{pc, std::as_bytes(operation.code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, pc, operation.code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, pc);
    device.WaitIdle();
    AgcDriver::Graphics::StorageTexture::FlushPending(reinterpret_cast<std::uintptr_t>(Texels.data()), sizeof(Texels), nullptr, "test");
    device.WaitIdle();
}

void Check(AgcDriver::VulkanDevice& device, const Operation& operation, std::uint32_t baseArray, std::uint32_t depth, std::uint32_t level) {
    const auto geometry = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(CubeDescriptor(0u, Slices - 1u)));
    Require(geometry.layers == Slices && geometry.guestBytes <= sizeof(Texels), "image access short cube: the slices do not fit the texel storage");
    std::iota(Texels.begin(), Texels.end(), FirstTexel);
    Result.fill(0xdeadbeefu);
    auto expected = Texels;
    std::array<std::uint32_t, Threads> returned{};
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto slice = baseArray + (tid >> 4u);
        const auto value = FirstValue + tid;
        const bool inside = slice <= depth;
        const auto index = TexelIndex(geometry, slice, operation.mip ? level : 0u, tid & 3u, (tid >> 2u) & 3u);
        returned[tid] = operation.access == Access::Store ? value : inside ? Texels[index] : 0u;
        if (inside && operation.access != Access::Load) expected[index] = operation.access == Access::Add ? Texels[index] + value : value;
    }
    Dispatch(device, operation, baseArray, depth, level);
    const auto where = std::string(operation.name) + " through a cube with BASE_ARRAY " + std::to_string(baseArray) + " and DEPTH " + std::to_string(depth) + " at level " + std::to_string(level) + ": ";
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        Require(Result[tid] == returned[tid], where + "face " + std::to_string(tid >> 4u) + " lane " + std::to_string(tid) + " returned " + Hex(Result[tid]) + ", expected " + Hex(returned[tid]));
    }
    for (std::size_t index = 0; index < Texels.size(); ++index) {
        Require(Texels[index] == expected[index], where + "word " + std::to_string(index) + " is " + Hex(Texels[index]) + ", expected " + Hex(expected[index]));
    }
}

constexpr std::array<std::pair<std::uint32_t, std::uint32_t>, 6> Ranges{{{0u, 1u}, {0u, 2u}, {0u, 4u}, {1u, 3u}, {2u, 6u}, {3u, 5u}}};

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const RegisteredTexels registration;
        for (const auto& operation : Operations) {
            for (const auto [baseArray, depth] : Ranges) {
                for (std::uint32_t level = 0; level < (operation.mip ? Levels : 1u); ++level) Check(*device, operation, baseArray, depth, level);
            }
        }
        std::puts("image access short cube tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
