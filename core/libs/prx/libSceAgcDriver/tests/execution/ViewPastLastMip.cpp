#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureFormat.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 8;
constexpr std::uint32_t Side = 256;
constexpr std::uint32_t MaxMip = 2;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t TileR64KBX = 0x1b;
constexpr std::uint32_t Type2D = 9;
constexpr std::size_t SurfaceBytes = 0x60000;
constexpr std::size_t TailBlockBytes = 0x10000;
constexpr std::uint32_t StoredPast = 0x12345678u;
constexpr std::uint32_t StoredLast = 0x9abcdef0u;
constexpr std::uint32_t Untouched = 0xdeadbeefu;
constexpr std::array<std::size_t, Threads> PastOffsets{0x4800, 0x4804, 0x4808, 0x480c, 0x4880, 0x4884, 0x4888, 0x488c};
constexpr std::array<std::size_t, Threads> LastOffsets{0x8400, 0x8404, 0x8408, 0x840c, 0x8480, 0x8484, 0x8488, 0x848c};

alignas(256) constexpr std::array<std::uint32_t, 7> StorePastCode{
    0x7e040300, 0x7e060280, 0x7e0202ff, StoredPast, 0xf0200108, 0x00020102, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 7> StoreLastCode{
    0x7e040300, 0x7e060280, 0x7e0202ff, StoredLast, 0xf0200108, 0x00020102, 0xbf810000,
};

constexpr std::uint32_t LoadLayers = 64;
constexpr std::uint32_t WordsPerLane = 32;
constexpr std::uint32_t ResultWord = 8;
constexpr std::uint32_t WrittenMip = 5;
constexpr std::array<std::uint32_t, 4> WrittenTexel{0x52050010u, 0x52050021u, 0x52050032u, 0x52050043u};

alignas(256) constexpr std::array<std::uint32_t, 16> LoadArrayCode{
    0x34020087, 0x7e040280, 0x7e060280, 0x7e080300,
    0xf0001f28, 0x00010c02, 0xbf8c3f70,
    0xe0701020, 0x80000c01, 0xe0701024, 0x80000d01, 0xe0701028, 0x80000e01, 0xe070102c, 0x80000f01,
    0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 14> StoreArrayCode{
    0x7e040280, 0x7e060280, 0x7e080300,
    0x7e1802ff, WrittenTexel[0], 0x7e1a02ff, WrittenTexel[1],
    0x7e1c02ff, WrittenTexel[2], 0x7e1e02ff, WrittenTexel[3],
    0xf0201f28, 0x00010c02, 0xbf810000,
};

std::array<std::uint32_t, 8> TextureDescriptor(const std::uint32_t* texels, std::uint32_t level) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32UInt << 20u) | (((Side - 1u) & 3u) << 30u),
        ((Side - 1u) >> 2u) | ((Side - 1u) << 14u),
        0xfacu | (level << 12u) | (level << 16u) | (TileR64KBX << 20u) | (Type2D << 28u),
        0u,
        MaxMip << 4u,
        0u,
        0u,
    };
}

void Dispatch(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData, std::uint32_t threads) {
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{threads, 1, 1}, 0u, {false, false, false}, false, 1};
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

void Store(AgcDriver::VulkanDevice& device, const std::uint32_t* texels, std::uint32_t level, std::span<const std::uint32_t> code) {
    std::array<std::uint32_t, 16> userData{};
    const auto texture = TextureDescriptor(texels, level);
    std::copy(texture.begin(), texture.end(), userData.begin() + 8);
    Dispatch(device, code, userData, Threads);
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        AgcDriver::Graphics::FlushCachedTextures(device.Device());
    }
    device.WaitIdle();
}

void Check(const std::uint32_t* texels, bool last, const std::string& step) {
    for (const auto offset : PastOffsets) Require(texels[offset / 4u] == StoredPast, step + ": byte offset " + std::to_string(offset) + " does not hold the store through level 3, past MAX_MIP 2, at its addrlib tail slot");
    for (const auto offset : LastOffsets) Require(texels[offset / 4u] == (last ? StoredLast : Untouched), step + ": byte offset " + std::to_string(offset) + " of level 2 holds an unexpected value");
    for (auto index = TailBlockBytes / 4u; index < SurfaceBytes / 4u; ++index) Require(texels[index] == Untouched, step + ": byte offset " + std::to_string(index * 4u) + " of levels 0 and 1 changed");
}

struct Registration {
    void* data;
    Registration(void* data, std::size_t bytes) : data(data) {
        GuestAllocations::Mutation mutation;
        mutation.Add(data, bytes, true, true, true);
    }
    ~Registration() {
        GuestAllocations::Mutation mutation;
        mutation.Remove(data);
    }
    Registration(const Registration&) = delete;
    Registration& operator=(const Registration&) = delete;
};

void CheckSampledExtraMip(AgcDriver::VulkanDevice& device) {
    using namespace AgcDriver::Graphics;
    std::array<std::uint32_t, 8> texture{0x30a72300u, 0xc4b00000u, 0x0007c007u, 0xd0966facu, 0x0000003fu, 0x00700070u, 0u, 0u};
    const auto resource = DecodeTextureResource(texture);
    const auto geometry = DescribeSurface(resource);
    Require(resource.width == 32u && resource.height == 32u && geometry.mips.size() == 8u && geometry.layers == LoadLayers, "unexpected geometry for the extra mip fixture");
    const auto surfaceBytes = static_cast<std::size_t>((geometry.guestBytes + 0xffffu) & ~std::uint64_t{0xffffu});
    std::vector<std::uint32_t> storage((surfaceBytes + 0x10000u) / sizeof(std::uint32_t), Untouched);
    const auto address = (reinterpret_cast<std::uintptr_t>(storage.data()) + 0xffffu) & ~std::uintptr_t{0xffffu};
    auto* texels = reinterpret_cast<std::uint32_t*>(address);
    Registration registration(texels, surfaceBytes);
    texture[0] = static_cast<std::uint32_t>(address >> 8u);
    texture[1] = (texture[1] & ~0xffu) | static_cast<std::uint32_t>((address >> 40u) & 0xffu);
    const auto value = [](std::uint32_t level, std::uint32_t layer, std::uint32_t channel) {
        return 0x12000000u | (level << 16u) | (layer << 8u) | channel;
    };
    const auto elementBytes = BytesPerElement(resource.format);
    const auto [blockBytes, blockWidth, blockHeight] = ThinBlockLayout(resource.tileMode, elementBytes);
    const ColorTargetLayout layout(blockWidth, blockHeight, ColorTileMode::Standard64KB, elementBytes);
    for (const auto level : {5u, 6u}) {
        const auto& mip = geometry.mips.at(level);
        const auto tailOffset = layout.Offset(mip.tailX, mip.tailY);
        Require(tailOffset + elementBytes <= blockBytes, "extra mip texel lies outside its packed block");
        for (std::uint32_t layer = 0; layer < LoadLayers; ++layer) {
            const auto offset = geometry.GuestOffset(layer, mip) + tailOffset;
            for (std::uint32_t channel = 0; channel < 4u; ++channel) texels[offset / sizeof(std::uint32_t) + channel] = value(level, layer, channel);
        }
    }
    alignas(256) std::array<std::uint32_t, LoadLayers * WordsPerLane> result{};
    const auto resultAddress = reinterpret_cast<std::uintptr_t>(result.data());
    std::array<std::uint32_t, 16> userData{
        static_cast<std::uint32_t>(resultAddress), static_cast<std::uint32_t>((resultAddress >> 32u) & 0xffffu),
        sizeof(result), 0x31016facu,
    };
    const auto bindMip = [&](std::uint32_t level) {
        texture[3] = (texture[3] & ~0xff000u) | (level << 12u) | (level << 16u);
        std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    };
    const auto checkLoad = [&](std::uint32_t level, bool afterStore) {
        bindMip(level);
        result.fill(0u);
        Dispatch(device, LoadArrayCode, userData, LoadLayers);
        for (std::uint32_t layer = 0; layer < LoadLayers; ++layer) {
            for (std::uint32_t channel = 0; channel < 4u; ++channel) {
                const auto read = result[layer * WordsPerLane + ResultWord + channel];
                const auto expected = afterStore && level == WrittenMip ? WrittenTexel[channel] : value(level, layer, channel);
                Require(read == expected, std::string(afterStore ? "image_load after storage write" : "initial image_load") +
                    " returned an unexpected value at guest mip " + std::to_string(level) + ", layer " + std::to_string(layer) +
                    ", channel " + std::to_string(channel) + ": " + std::to_string(read));
            }
        }
    };
    for (const auto level : {5u, 6u}) checkLoad(level, false);
    bindMip(WrittenMip);
    Dispatch(device, StoreArrayCode, userData, LoadLayers);
    for (const auto level : {5u, 6u}) checkLoad(level, true);
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        {
            std::vector<std::uint32_t> storage((SurfaceBytes + 0x10000u) / 4u);
            auto* texels = reinterpret_cast<std::uint32_t*>((reinterpret_cast<std::uintptr_t>(storage.data()) + 0xffffu) & ~std::uintptr_t{0xffffu});
            Registration registration(texels, SurfaceBytes);
            std::fill(texels, texels + SurfaceBytes / 4u, Untouched);
            Store(*device, texels, 3u, StorePastCode);
            Check(texels, false, "store through level 3");
            Store(*device, texels, 2u, StoreLastCode);
            Check(texels, true, "store through level 2 after level 3");
        }
        CheckSampledExtraMip(*device);
        std::puts("view past the last mip tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
