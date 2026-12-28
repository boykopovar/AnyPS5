#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <iostream>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using AgcDriver::Graphics::StorageTexture;
using ShaderRecompiler::ShaderStage;

constexpr std::size_t Block = 65536;
constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 32;
constexpr std::size_t ImageBytes = std::size_t{Width} * Height * 4u;
constexpr std::size_t Beside = 32768;
constexpr std::size_t FillBytes = 256;
constexpr std::uint32_t Texels = 32;
constexpr std::uint32_t Format8888UNorm = 56;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Older = 0x38003800u;
constexpr std::uint32_t Newer = 0x3c003c00u;

alignas(256) constexpr std::array<std::uint32_t, 5> StoreCode{0x7e020280, 0x7e04020c, 0xf0201108, 0x00010200, 0xbf810000};

using Row = std::array<std::uint32_t, Texels>;

std::uintptr_t AddressOf(const void* data) { return reinterpret_cast<std::uintptr_t>(data); }

std::byte* MapView(std::int64_t physical) {
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, Block, 0x33, 0, physical, Block) == 0, "cannot map the direct memory");
    return static_cast<std::byte*>(mapped);
}

void Store(AgcDriver::VulkanDevice& device, const std::byte* image, std::uint32_t value) {
    const auto address = static_cast<std::uint64_t>(AddressOf(image));
    std::vector<std::uint32_t> userData(16, 0u);
    userData[4] = static_cast<std::uint32_t>(address >> 8u);
    userData[5] = static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format8888UNorm << 20u) | (((Width - 1u) & 3u) << 30u);
    userData[6] = ((Width - 1u) >> 2u) | ((Height - 1u) << 14u);
    userData[7] = 0xfacu | (Type2D << 28u);
    userData[12] = value;
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{AddressOf(StoreCode.data()), std::as_bytes(std::span(StoreCode))}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Texels, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, AddressOf(StoreCode.data()), StoreCode, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    device.Dispatch(ShaderRecompiler::Recompile(request), 1, 1, 1, {}, AddressOf(StoreCode.data()));
    device.WaitIdle();
    Require(StorageTexture::FindPending(address, ImageBytes) != nullptr, "the storage image is not pending after its store");
}

void Fill(AgcDriver::VulkanDevice& device, std::byte* at, std::uint32_t word) {
    const std::array<std::uint32_t, 4> pattern{word, word, word, word};
    Require(device.FillBuffer(AddressOf(at), FillBytes, pattern), "the fill through the second view was not recorded");
}

Row Save(AgcDriver::VulkanDevice& device, const std::byte* image) {
    StorageTexture::FlushPending(AddressOf(image), ImageBytes, nullptr, "test");
    device.WaitIdle();
    Row row{};
    std::memcpy(row.data(), image, sizeof(row));
    return row;
}

bool Filled(const std::byte* at, std::uint32_t word) {
    std::array<std::uint32_t, FillBytes / 4u> words{};
    std::memcpy(words.data(), at, sizeof(words));
    return std::ranges::all_of(words, [word](std::uint32_t value) { return value == word; });
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        std::int64_t physical = 0;
        Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, Block, Block, 0, &physical) == 0, "cannot allocate the direct memory");
        auto* image = MapView(physical);
        auto* other = MapView(physical);
        Require(image != other, "the second view has the first one's address");
        if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(AddressOf(image), Block) || !AgcDriver::GuestMemory::Watched(AddressOf(other), Block)) {
            std::puts("skipped, direct memory is not write watched");
            return VulkanTestSkipped;
        }
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Store(*device, image, Newer);
        const auto newer = Save(*device, image);
        Store(*device, image, Older);
        const auto older = Save(*device, image);
        Require(newer != older, "the two stores left the same texels");

        Store(*device, image, Newer);
        Fill(*device, other + Beside, 0x11111111u);
        Require(Save(*device, image) == newer, "a write beside a storage image, in the same 64 KiB through another address, kept the image from being stored");
        Require(Filled(image + Beside, 0x11111111u), "saving a storage image undid a write beside it");

        if (AgcDriver::GuestMemory::Watched(AddressOf(image), Block) && AgcDriver::GuestMemory::Watched(AddressOf(other), Block)) {
            Store(*device, other, Older);
            Store(*device, image, Newer);
            static_cast<void>(Save(*device, other));
            Fill(*device, other + Beside, 0x33333333u);
            Require(Save(*device, image) == newer, "an older image saved through another address and a write beside it kept a newer image from being stored");
            Require(Filled(image + Beside, 0x33333333u), "saving a storage image undid a write beside it that followed an older image's save");
        }

        Store(*device, image, Older);
        Fill(*device, other, 0x22222222u);
        static_cast<void>(Save(*device, image));
        Require(Filled(image, 0x22222222u), "a storage image was stored over memory written since through another address");

        Store(*device, image, Older);
        std::memset(other, 0x44, FillBytes);
        static_cast<void>(Save(*device, image));
        Require(Filled(image, 0x44444444u), "a storage image was stored over memory the CPU wrote since through another address");

        std::puts("storage image alias tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
