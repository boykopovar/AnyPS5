#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureFormat.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "TexelFetch.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <mutex>
#include <random>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace {

using namespace AgcDriver::Graphics;

constexpr std::uint64_t Unit = 65536;
constexpr std::uint32_t Format8UNorm = 1;
constexpr std::uint32_t Format16UNorm = 7;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t Format8888UNorm = 56;
constexpr std::uint32_t Format32x4UInt = 75;
constexpr std::uint32_t FormatBc3UNorm = 173;
constexpr std::uint32_t FormatBc5UNorm = 177;
constexpr std::uint32_t FormatBc7UNorm = 181;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t TypeCube = 11;
constexpr std::uint32_t Type2DArray = 13;

struct Shape {
    const char* name;
    std::uint32_t format;
    std::uint32_t tile;
    std::uint32_t type;
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t layers;
    std::uint32_t levels;
    std::uint32_t baseLevel;
};

constexpr std::array<Shape, 9> Shapes{{
    {"BC7 64KB_S_X with mips", FormatBc7UNorm, 25, Type2D, 1024, 1024, 1, 11, 0},
    {"BC3 64KB_S", FormatBc3UNorm, 9, Type2D, 2044, 1020, 1, 1, 0},
    {"BC7 64KB_S viewed from level 2", FormatBc7UNorm, 9, Type2D, 4096, 2048, 1, 13, 2},
    {"BC5 64KB_D cube with mips", FormatBc5UNorm, 10, TypeCube, 512, 512, 6, 10, 0},
    {"RGBA8 64KB_R_X with an uneven extent", Format8888UNorm, 27, Type2D, 1000, 700, 1, 5, 0},
    {"RGBA8 64KB_S array with mips", Format8888UNorm, 9, Type2DArray, 512, 512, 4, 10, 0},
    {"R8 4KB_S with an uneven extent", Format8UNorm, 5, Type2D, 1021, 997, 1, 1, 0},
    {"R16 4KB_S_X with mips", Format16UNorm, 21, Type2D, 1022, 511, 1, 6, 0},
    {"RGBA32 64KB_D_X", Format32x4UInt, 26, Type2D, 640, 384, 1, 1, 0},
}};

std::array<std::uint32_t, 8> Descriptor(std::uint64_t address, const Shape& shape) {
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (shape.format << 20u) | (((shape.width - 1u) & 3u) << 30u),
        ((shape.width - 1u) >> 2u) | ((shape.height - 1u) << 14u),
        0xfacu | (shape.baseLevel << 12u) | ((shape.levels - 1u) << 16u) | (shape.tile << 20u) | (shape.type << 28u),
        shape.layers - 1u,
        (shape.levels - 1u) << 4u,
        0u,
        0u,
    };
}

class GuestBlock {
public:
    explicit GuestBlock(std::size_t size) : bytes((size + Unit - 1) / Unit * Unit) {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, Unit));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
#else
        void* mapped = mmap(nullptr, bytes + Unit, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + Unit - 1) & ~static_cast<std::uintptr_t>(Unit - 1);
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned != begin + Unit) munmap(reinterpret_cast<void*>(aligned + bytes), begin + Unit - aligned);
            block = reinterpret_cast<std::uint8_t*>(aligned);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
        }
#endif
        Require(block != nullptr, "cannot allocate the guest block");
        Require(AgcDriver::GuestMemory::Watched(Address(), bytes), "the guest block is not write-watched");
        GuestAllocations::Mutation().Add(block, bytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(block, bytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, bytes);
#else
        munmap(block, bytes);
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, bytes);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint64_t Address() const { return reinterpret_cast<std::uintptr_t>(block); }
    std::uint8_t* Data() const { return block; }

private:
    std::size_t bytes;
    std::uint8_t* block = nullptr;
};

PFN_vkGetDeviceProcAddr originalDeviceProc = nullptr;
VkImage madeImage = VK_NULL_HANDLE;
std::uint32_t madeImages = 0;
std::uint32_t elementBytes = 0;
std::uint32_t elementTexels = 0;
std::uint64_t uploadedBytes = 0;

VKAPI_ATTR VkResult VKAPI_CALL MakeReadable(VkDevice device, const VkImageCreateInfo* info, const VkAllocationCallbacks* allocator, VkImage* image) {
    auto readable = *info;
    if ((info->usage & VK_IMAGE_USAGE_SAMPLED_BIT) != 0) readable.usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    const auto result = reinterpret_cast<PFN_vkCreateImage>(originalDeviceProc(device, "vkCreateImage"))(device, &readable, allocator, image);
    if (result == VK_SUCCESS) {
        madeImage = *image;
        ++madeImages;
    }
    return result;
}

PFN_vkCmdCopyBufferToImage originalCopyToImage = nullptr;

VKAPI_ATTR void VKAPI_CALL CountCopy(VkCommandBuffer commands, VkBuffer buffer, VkImage image, VkImageLayout layout, std::uint32_t regionCount, const VkBufferImageCopy* regions) {
    for (const auto& region : std::span(regions, regionCount)) {
        const auto elements = [](std::uint32_t texels) { return static_cast<std::uint64_t>((texels + elementTexels - 1u) / elementTexels); };
        uploadedBytes += elements(region.imageExtent.width) * elements(region.imageExtent.height) * region.imageExtent.depth * region.imageSubresource.layerCount * elementBytes;
    }
    originalCopyToImage(commands, buffer, image, layout, regionCount, regions);
}

Context Observed(Context context) {
    originalDeviceProc = context.deviceProc;
    originalCopyToImage = context.Function<PFN_vkCmdCopyBufferToImage>("vkCmdCopyBufferToImage");
    context.deviceProc = +[](VkDevice device, const char* name) -> PFN_vkVoidFunction {
        if (std::string_view(name) == "vkCreateImage") return reinterpret_cast<PFN_vkVoidFunction>(MakeReadable);
        if (std::string_view(name) == "vkCmdCopyBufferToImage") return reinterpret_cast<PFN_vkVoidFunction>(CountCopy);
        return originalDeviceProc(device, name);
    };
    return context;
}

std::vector<std::byte> ReadImage(const Context& context, VkImage image, const Shape& shape) {
    std::vector<VkBufferImageCopy> regions;
    VkDeviceSize bytes = 0;
    const auto levels = shape.levels - shape.baseLevel;
    for (std::uint32_t level = 0; level < levels; ++level) {
        const auto width = std::max(shape.width >> (level + shape.baseLevel), 1u);
        const auto height = std::max(shape.height >> (level + shape.baseLevel), 1u);
        VkBufferImageCopy region{};
        region.bufferOffset = bytes;
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, shape.layers};
        region.imageExtent = {width, height, 1u};
        regions.push_back(region);
        bytes += VkDeviceSize{(width + elementTexels - 1u) / elementTexels} * ((height + elementTexels - 1u) / elementTexels) * elementBytes * shape.layers;
        bytes = (bytes + 15u) & ~VkDeviceSize{15};
    }
    Buffer output(context, static_cast<std::size_t>(bytes), VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    std::memset(output.Bytes().data(), 0, output.Bytes().size());
    CommandBatch batch(context);
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, shape.layers};
    const auto pipelineBarrier = context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier");
    pipelineBarrier(batch.Handle(), VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
    context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(batch.Handle(), image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, output.Handle(), static_cast<std::uint32_t>(regions.size()), regions.data());
    std::swap(barrier.oldLayout, barrier.newLayout);
    barrier.srcAccessMask = 0;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    pipelineBarrier(batch.Handle(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
    RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
    batch.SubmitAndWait();
    output.Invalidate();
    return {output.Bytes().begin(), output.Bytes().end()};
}

void CheckShape(const Context& context, const Shape& shape, bool whole) {
    elementBytes = BytesPerElement(shape.format);
    elementTexels = BlockWidth(shape.format);
    const auto bytes = static_cast<std::size_t>(DescribeSurface(DecodeTextureResource(Descriptor(0x10000000ull, shape))).guestBytes);
    const auto units = (bytes + Unit - 1) / Unit;
    Require(units >= 6, std::string(shape.name) + ": the surface has too few 64 KiB blocks for this test");
    const GuestBlock guest(bytes);
    std::mt19937 random(static_cast<std::uint32_t>(shape.format * 1000u + shape.tile));
    for (std::size_t offset = 0; offset < bytes; offset += 4) {
        const auto value = static_cast<std::uint32_t>(random());
        std::memcpy(guest.Data() + offset, &value, 4);
    }
    const auto words = Descriptor(guest.Address(), shape);
    const auto lookup = [&] {
        AgcDriver::GuestMemory::BumpCollectEpoch();
        uploadedBytes = 0;
        madeImages = 0;
        return CachedSampledTexture(context, words);
    };
    const auto expected = [&] {
        const auto kept = madeImage;
        const auto counted = std::pair(madeImages, uploadedBytes);
        const Texture fresh(context, *context.detiler, DecodeTextureResource(words), {}, std::as_bytes(std::span(guest.Data(), bytes)));
        auto texels = ReadImage(context, madeImage, shape);
        madeImage = kept;
        std::tie(madeImages, uploadedBytes) = counted;
        return texels;
    };
    ClearCachedTextures(context.device);
    auto texture = lookup();
    Require(madeImages == 1 && ReadImage(context, madeImage, shape) == expected(), std::string(shape.name) + ": the first upload is wrong");
    lookup();
    Require(madeImages == 0 && uploadedBytes == 0, std::string(shape.name) + ": an unchanged surface was uploaded again");
    for (std::uint32_t round = 0; round < 24; ++round) {
        std::set<std::uint64_t> touched;
        const auto writes = round % 4 == 3 ? units : 1u + random() % 3u;
        for (std::uint32_t write = 0; write < writes; ++write) {
            const auto begin = random() % bytes;
            const auto length = std::min<std::size_t>(bytes - begin, round % 2 == 0 ? 1u + random() % 64u : 1u + random() % static_cast<std::uint32_t>(Unit + 1));
            for (std::size_t offset = begin; offset < begin + length; ++offset) guest.Data()[offset] ^= static_cast<std::uint8_t>(1u + random() % 255u);
            for (auto unit = begin / Unit; unit <= (begin + length - 1) / Unit; ++unit) touched.insert(unit);
        }
        const auto what = std::string(shape.name) + ", round " + std::to_string(round) + ", " + std::to_string(touched.size()) + " of " + std::to_string(units) + " blocks written";
        const auto before = texture;
        texture = lookup();
        if (!whole && touched.size() * Unit <= bytes / 2) {
            Require(texture == before && madeImages == 0, what + ": the texture was made again");
            Require(uploadedBytes <= touched.size() * Unit, what + ": " + std::to_string(uploadedBytes) + " bytes were uploaded");
        }
        if (whole) Require(madeImages == 1, what + ": the texture was not made again");
        Require(ReadImage(context, madeImage, shape) == expected(), what + ": the texture differs from its guest memory");
        lookup();
        Require(madeImages == 0 && uploadedBytes == 0, what + ": the surface was uploaded a second time");
    }
    ClearCachedTextures(context.device);
}

void CheckStorageRange(Context context, bool whole) {
    constexpr Shape shape{"RGBA32 64KB_D_X", Format32x4UInt, 26, Type2D, 640, 384, 1, 1, 0};
    constexpr std::size_t blocks = 60;
    elementBytes = BytesPerElement(shape.format);
    elementTexels = 1;
    context.limits.maxStorageBufferRange = 16u * Unit;
    TextureDetiler detiler(context);
    context.detiler = &detiler;
    const GuestBlock guest(blocks * Unit);
    std::memset(guest.Data(), 7, blocks * Unit);
    const auto words = Descriptor(guest.Address(), shape);
    ClearCachedTextures(context.device);
    static_cast<void>(CachedSampledTexture(context, words));
    for (const std::size_t written : {blocks / 2, std::size_t{1}}) {
        for (std::size_t offset = 0; offset < written * Unit; ++offset) guest.Data()[offset] += static_cast<std::uint8_t>(offset / 253u + 1u);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        madeImages = 0;
        static_cast<void>(CachedSampledTexture(context, words));
        const bool updates = !whole && written == 1;
        const auto updated = madeImage;
        Require(madeImages == (updates ? 0u : 1u), std::to_string(written) + " changed blocks of a device with 1 MiB storage buffers were " + (updates ? "not updated" : "updated in one piece"));
        const Texture fresh(context, detiler, DecodeTextureResource(words), {}, std::as_bytes(std::span(guest.Data(), blocks * Unit)));
        const auto expected = ReadImage(context, madeImage, shape);
        madeImage = updated;
        Require(ReadImage(context, updated, shape) == expected, std::to_string(written) + " changed blocks of a device with 1 MiB storage buffers differ from guest memory");
    }
    ClearCachedTextures(context.device);
}

void CheckOrder(const Context& context) {
    constexpr std::uint32_t side = 512;
    constexpr std::size_t bytes = std::size_t{side} * side * 4u;
    const Shape shape{"R32 64KB_S", Format32UInt, 9, Type2D, side, side, 1, 1, 0};
    elementBytes = 4;
    elementTexels = 1;
    const GuestBlock guest(bytes);
    const auto fill = [&](std::size_t begin, std::size_t end, std::uint32_t value) {
        for (auto offset = begin; offset < end; offset += 4) std::memcpy(guest.Data() + offset, &value, 4);
    };
    fill(0, bytes, 1);
    ClearCachedTextures(context.device);
    const auto words = Descriptor(guest.Address(), shape);
    const auto code = TestSupport::TexelFetchShader(side);
    std::vector<std::unique_ptr<Buffer>> outputs;
    std::vector<std::unique_ptr<TestSupport::TexelFetch>> fetches;
    std::vector<std::shared_ptr<Texture>> textures;
    {
        Recorder recorder(context);
        recorder.Activate();
        for (std::uint32_t pass = 0; pass < 3; ++pass) {
            if (pass != 0) fill(pass * Unit, (pass + 1) * Unit, pass + 1);
            AgcDriver::GuestMemory::BumpCollectEpoch();
            textures.push_back(CachedSampledTexture(context, words));
            outputs.push_back(std::make_unique<Buffer>(context, std::size_t{side} * side * 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT));
            fetches.push_back(std::make_unique<TestSupport::TexelFetch>(context, *textures.back(), *outputs.back(), code));
            fetches.back()->Run(recorder.Commands(), side, side);
        }
        RecordMemoryBarrier(context, recorder.Commands(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        recorder.Submit();
        recorder.Sync();
        for (std::uint32_t pass = 0; pass < 3; ++pass) {
            outputs[pass]->Invalidate();
            std::array<std::uint32_t, 4> counts{};
            for (std::uint32_t texel = 0; texel < side * side; ++texel) {
                std::uint32_t value = 0;
                std::memcpy(&value, outputs[pass]->Bytes().data() + std::size_t{texel} * 16u, 4);
                Require(value >= 1 && value <= 3, "a texel holds a value that was never written");
                ++counts[value];
            }
            constexpr std::uint32_t block = Unit / 4;
            const std::array<std::uint32_t, 4> wanted{0, side * side - pass * block, pass >= 1 ? block : 0, pass >= 2 ? block : 0};
            Require(counts == wanted, "reader " + std::to_string(pass) + " of one batch did not see the texels of its own time");
        }
        fetches.clear();
    }
    textures.clear();
    ClearCachedTextures(context.device);
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (!AgcDriver::GuestMemory::WriteWatched()) {
            std::puts("skipped: no guest write watch");
            return VulkanTestSkipped;
        }
        const bool whole = std::getenv("APS5_NO_TEXTURE_UPDATE") != nullptr || std::getenv("APS5_SYNC_TEXTURE_UPLOAD") != nullptr;
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        const auto context = Observed(device->graphicsContext());
        for (const auto& shape : Shapes) CheckShape(context, shape, whole);
        CheckStorageRange(context, whole);
        CheckOrder(context);
        std::printf("sampled texture update tests passed (%s)\n", whole ? "whole uploads" : "changed blocks");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
