#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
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
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <iostream>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

namespace Graphics = AgcDriver::Graphics;
using Graphics::Require;

constexpr std::size_t UnitBytes = 65536;
constexpr std::size_t SegmentBytes = 512 * 1024;
constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 64;
constexpr std::uint32_t Depth = 64;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t Segment0Pattern = 0x13572468u;
constexpr std::uint32_t Segment1Pattern = 0x24681357u;
constexpr std::uint32_t Segment1UpdatedPattern = 0x9abcde01u;

class SplitVolumeGuestMemory {
public:
    explicit SplitVolumeGuestMemory(std::size_t totalBytes) : bytes(totalBytes), allocationBytes(totalBytes + SegmentBytes) {
#ifdef _WIN32
        allocation = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(allocationBytes, SegmentBytes));
        if (allocation != nullptr) GuestArena::GuestArenaCommit_nid_postfix(allocation, allocationBytes, PAGE_READWRITE, allocationBytes);
#else
        void* mapped = mmap(nullptr, allocationBytes + SegmentBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + SegmentBytes - 1) & ~(static_cast<std::uintptr_t>(SegmentBytes) - 1);
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned + allocationBytes != begin + allocationBytes + SegmentBytes) {
                munmap(reinterpret_cast<void*>(aligned + allocationBytes), begin + allocationBytes + SegmentBytes - (aligned + allocationBytes));
            }
            allocation = reinterpret_cast<std::uint8_t*>(aligned);
            if (AgcDriver::GuestMemory::WriteWatched()) GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(allocation, allocationBytes);
        }
#endif
        Require(allocation != nullptr, "split volume: cannot allocate guest memory");
        const std::size_t offset = reinterpret_cast<std::uintptr_t>(allocation) % (2 * SegmentBytes) == 0 ? SegmentBytes : 0;
        block = allocation + offset;
        const auto split = bytes / 2;
        GuestAllocations::Mutation().Add(block, split, true, true, true);
        GuestAllocations::Mutation().Add(block + split, bytes - split, true, true, true);
    }

    ~SplitVolumeGuestMemory() {
        const auto split = bytes / 2;
        GuestAllocations::Mutation().Remove(block + split);
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(allocation, allocationBytes);
        GuestArena::GuestArenaRelease_nid_postfix(allocation, allocationBytes);
#else
        if (AgcDriver::GuestMemory::WriteWatched()) GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(allocation, allocationBytes);
        munmap(allocation, allocationBytes);
#endif
    }

    SplitVolumeGuestMemory(const SplitVolumeGuestMemory&) = delete;
    SplitVolumeGuestMemory& operator=(const SplitVolumeGuestMemory&) = delete;

    std::uint8_t* Data() const { return block; }
    std::uint64_t Address() const { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(block)); }

private:
    std::uint8_t* allocation = nullptr;
    std::uint8_t* block = nullptr;
    std::size_t bytes = 0;
    std::size_t allocationBytes = 0;
};

void FillWords(std::uint8_t* destination, std::size_t bytes, std::uint32_t value) {
    auto* words = reinterpret_cast<std::uint32_t*>(destination);
    const std::size_t count = bytes / sizeof(std::uint32_t);
    for (std::size_t index = 0; index < count; ++index) words[index] = value;
}

std::vector<std::uint32_t> ReadBackVolumeTexels(const Graphics::Context& context, const Graphics::StorageTexture& texture, std::uint32_t width, std::uint32_t height, std::uint32_t depth) {
    const std::size_t texelCount = std::size_t{width} * height * depth;
    Graphics::Buffer readback(context, texelCount * sizeof(std::uint32_t), VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    Graphics::CommandBatch batch(context);
    const auto commands = batch.Handle();
    VkImageMemoryBarrier toSrc{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toSrc.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    toSrc.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    toSrc.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
    toSrc.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    toSrc.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toSrc.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toSrc.image = texture.Image();
    toSrc.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0u, 1u, 0u, VK_REMAINING_ARRAY_LAYERS};
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0u, 0u, nullptr, 0u, nullptr, 1u, &toSrc);
    VkBufferImageCopy region{};
    region.bufferOffset = 0u;
    region.bufferRowLength = width;
    region.bufferImageHeight = height;
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0u, 0u, 1u};
    region.imageOffset = {0, 0, 0};
    region.imageExtent = {width, height, depth};
    context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(commands, texture.Image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.Handle(), 1u, &region);
    VkImageMemoryBarrier backToGeneral = toSrc;
    backToGeneral.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    backToGeneral.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    backToGeneral.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    backToGeneral.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    const VkMemoryBarrier hostReady{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0u, 1u, &hostReady, 0u, nullptr, 1u, &backToGeneral);
    batch.SubmitAndWait();
    std::vector<std::uint32_t> texels(texelCount);
    std::memcpy(texels.data(), readback.Bytes().data(), texelCount * sizeof(std::uint32_t));
    return texels;
}

void VerifySplitHalfCounts(const std::vector<std::uint32_t>& texels, std::uint32_t firstExpected, std::uint32_t secondExpected, const char* stage) {
    const std::size_t half = texels.size() / 2;
    for (std::size_t index = 0; index < half; ++index) {
        Require(texels[index] == firstExpected, std::string(stage) + ": first half voxel mismatch at index " + std::to_string(index));
    }
    for (std::size_t index = half; index < texels.size(); ++index) {
        Require(texels[index] == secondExpected, std::string(stage) + ": second half voxel mismatch at index " + std::to_string(index));
    }
}

int Run() {
    auto device = OpenVulkanTestDevice();
    if (!device) return VulkanTestSkipped;
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
    if (context.hostImportAlignment == 0 || SegmentBytes % context.hostImportAlignment != 0) {
        Require(std::getenv("ANYPS5_REQUIRE_VULKAN") == nullptr, "split volume test requires host imports");
        std::puts("skipped, host imports are unavailable");
        return VulkanTestSkipped;
    }

    Graphics::GuestTextureResource resource{};
    resource.width = Width;
    resource.height = Height;
    resource.depthOrLastArray = Depth - 1u;
    resource.mipCount = 1u;
    resource.tileMode = Graphics::TextureTileMode::kS64KBX;
    resource.dimension = Graphics::TextureDimension::k3D;
    resource.format = Format32UInt;
    resource.dstSelX = 4u;
    resource.dstSelY = 5u;
    resource.dstSelZ = 6u;
    resource.dstSelW = 7u;
    const auto geometry = Graphics::DescribeSurface(resource);
    Require(geometry.thick, "split volume test expects a 3D thick layout");
    Require(geometry.guestBytes == 2 * SegmentBytes, "split volume test expects 1 MiB surface");

    const std::size_t totalBytes = static_cast<std::size_t>(geometry.guestBytes);
    SplitVolumeGuestMemory guest(totalBytes);
    resource.baseAddress = guest.Address();
    Require(resource.baseAddress % SegmentBytes == 0, "split volume test guest memory is not aligned");

    FillWords(guest.Data(), SegmentBytes, Segment0Pattern);
    FillWords(guest.Data() + SegmentBytes, SegmentBytes, Segment1Pattern);

    std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
    const std::array<std::uint32_t, 4> probePattern{0u, 0u, 0u, 0u};
    Graphics::ClearHostImports(device->Device());
    Require(Graphics::HostImportFor(context, guest.Address(), SegmentBytes) != nullptr, "split volume test could not import segment 0");
    Require(Graphics::HostImportFor(context, guest.Address() + SegmentBytes, SegmentBytes) != nullptr, "split volume test could not import segment 1");
    Require(Graphics::HostImportFor(context, guest.Address(), totalBytes) == nullptr, "split volume test unexpectedly joined both segments into one import");
    Require(Graphics::HostImportSegmentsCover(context, guest.Address(), totalBytes), "split volume test segments do not cover the surface");
    static_cast<void>(probePattern);

    Require(Graphics::StorageSegmentsServe(context, resource, geometry.guestBytes), "StorageSegmentsServe rejected multi-segment 3D resource");

    Graphics::TextureDetiler detiler(context);
    auto contextWithDetiler = context;
    contextWithDetiler.detiler = &detiler;
    Graphics::Recorder recorder(contextWithDetiler);
    recorder.Activate();

    const auto texture = Graphics::StorageTexture::Create(contextWithDetiler, detiler, resource, 0u);
    Require(!texture->BlockUnits(), "split volume test expected !BlockUnits()");
    Require(Graphics::StorageSegmentsServe(contextWithDetiler, *texture), "StorageSegmentsServe rejected multi-segment 3D storage texture");
    if (AgcDriver::GuestMemory::Watched(resource.baseAddress, totalBytes)) {
        Require(!texture->GuestSnapshotValid(), "multi-segment 3D upload fell back to CPU snapshot instead of GPU-direct gather");
    }
    Require(recorder.Recording(), "multi-segment 3D upload did not record into the active recorder");

    recorder.Sync();
    VerifySplitHalfCounts(ReadBackVolumeTexels(contextWithDetiler, *texture, Width, Height, Depth), Segment0Pattern, Segment1Pattern, "initial upload");

    FillWords(guest.Data() + SegmentBytes, SegmentBytes, Segment1UpdatedPattern);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    texture->Refresh();
    Require(recorder.Recording(), "multi-segment 3D refresh did not record into the active recorder");
    if (AgcDriver::GuestMemory::Watched(resource.baseAddress, totalBytes)) {
        Require(!texture->GuestSnapshotValid(), "multi-segment 3D refresh fell back to CPU snapshot instead of GPU-direct gather");
    }
    recorder.Sync();
    VerifySplitHalfCounts(ReadBackVolumeTexels(contextWithDetiler, *texture, Width, Height, Depth), Segment0Pattern, Segment1UpdatedPattern, "refreshed upload");
    return 0;
}

}

int main() {
    try {
        return Run();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
