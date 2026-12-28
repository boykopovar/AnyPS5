#include "../AllocationCounter.hpp"
#include "../WatchedBlock.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "VulkanTestDevice.hpp"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <vector>

#ifdef APS5_AGC_ALLOCATION_COUNT
namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using namespace AgcDriver::Graphics;

constexpr std::size_t UnitBytes = 65536;
constexpr std::size_t BlockBytes = 10 * UnitBytes;
constexpr std::uint32_t UnitSide = 128;
constexpr std::uint32_t UnitTexels = UnitSide * UnitSide;
constexpr float Results = 0.125f;

std::vector<std::string> failures;

struct Region {
    VkOffset3D offset{};
    std::uint32_t layer = 0;
};

constexpr Region FirstUnit{};
constexpr Region LastUnit{{static_cast<std::int32_t>(UnitSide), static_cast<std::int32_t>(UnitSide), 0}, 0};
constexpr Region SecondLayer{{}, 1};

void FillUnit(std::uint8_t* unit, float value) {
    for (std::size_t offset = 0; offset < UnitBytes; offset += sizeof(value)) std::memcpy(unit + offset, &value, sizeof(value));
}

std::size_t CountOther(const void* texels, float value) {
    std::size_t other = 0;
    for (std::size_t offset = 0; offset < UnitBytes; offset += sizeof(value)) other += std::memcmp(static_cast<const std::uint8_t*>(texels) + offset, &value, sizeof(value)) != 0;
    return other;
}

GuestTextureResource Resource(const std::uint8_t* memory, bool layered) {
    GuestTextureResource resource{};
    resource.baseAddress = reinterpret_cast<std::uintptr_t>(memory);
    resource.width = layered ? UnitSide : 2 * UnitSide;
    resource.height = resource.width;
    resource.depthOrLastArray = layered ? 1 : 0;
    resource.mipCount = 1;
    resource.allocatedMipCount = 1;
    resource.tileMode = layered ? TextureTileMode::kLinear : TextureTileMode::kZ64KBX;
    resource.dimension = layered ? TextureDimension::k2DArray : TextureDimension::k2D;
    resource.format = 22;
    resource.dstSelX = 4;
    resource.dstSelY = 5;
    resource.dstSelZ = 6;
    resource.dstSelW = 7;
    return resource;
}

void CopyUnit(const Context& context, const StorageTexture& texture, const Region& unit, const Buffer& buffer, bool toImage) {
    CommandBatch batch(context);
    const auto commands = batch.Handle();
    const auto barrier = context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier");
    VkMemoryBarrier all{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    all.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    all.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    constexpr VkPipelineStageFlags stages = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT;
    barrier(commands, stages, stages, 0, 1, &all, 0, nullptr, 0, nullptr);
    const VkBufferImageCopy region{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, unit.layer, 1}, unit.offset, {UnitSide, UnitSide, 1}};
    if (toImage) context.Function<PFN_vkCmdCopyBufferToImage>("vkCmdCopyBufferToImage")(commands, buffer.Handle(), texture.Image(), VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    else context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(commands, texture.Image(), VK_IMAGE_LAYOUT_GENERAL, buffer.Handle(), 1, &region);
    barrier(commands, stages, stages, 0, 1, &all, 0, nullptr, 0, nullptr);
    batch.SubmitAndWait();
}

void WriteResults(AgcDriver::VulkanDevice& device, const Context& context, StorageTexture& texture) {
    device.WaitIdle();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Buffer source(context, UnitBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    FillUnit(reinterpret_cast<std::uint8_t*>(source.Bytes().data()), Results);
    CopyUnit(context, texture, FirstUnit, source, true);
    std::vector<bool> units(texture.TrackedUnits(), false);
    units[0] = true;
    if (texture.BlockUnits()) texture.MarkUnitsWritten(units);
    else texture.MarkSliceDirty(0, 1);
}

void RequireUnit(AgcDriver::VulkanDevice& device, const Context& context, const StorageTexture& texture, const Region& unit, float value, const std::string& what) {
    device.WaitIdle();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Buffer readback(context, UnitBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    CopyUnit(context, texture, unit, readback, false);
    readback.Invalidate();
    if (const auto other = CountOther(readback.Bytes().data(), value); other != 0) failures.push_back(what + ": " + std::to_string(other) + " of " + std::to_string(UnitTexels) + " texels do not hold " + std::to_string(value));
}

void Refresh(StorageTexture& texture) {
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    static_cast<void>(texture.Refresh());
}

template <typename Prepare, typename Check>
void Sweep(StorageTexture& texture, std::uint8_t* written, const std::string& what, Prepare&& prepare, Check&& check) {
    std::size_t aborted = 0;
    for (std::size_t failAfter = 0;; ++failAfter) {
        Require(failAfter < 4096, what + ": the allocation sweep did not end");
        const float value = failAfter % 2 == 0 ? 0.75f : 0.5f;
        prepare();
        FillUnit(written, value);
        FailAllocationsAfter_nid_no_patch(failAfter);
        try {
            Refresh(texture);
        } catch (const std::bad_alloc&) {
            ++aborted;
        }
        const bool reached = !AllocationFailurePending_nid_no_patch();
        StopAllocationFailures_nid_no_patch();
        Refresh(texture);
        check(value, what + ", failing allocation " + std::to_string(failAfter));
        if (!reached) break;
    }
    if (aborted == 0) failures.push_back(what + ": no failed allocation left the refresh");
    std::printf("%s: %zu refreshes aborted\n", what.c_str(), aborted);
}

void RequireStored(AgcDriver::VulkanDevice& device, const std::uint8_t* unit, std::size_t bytes, const std::string& what) {
    StorageTexture::FlushPending(reinterpret_cast<std::uintptr_t>(unit), bytes, nullptr, "test");
    device.WaitIdle();
    AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(unit), bytes);
    if (const auto other = CountOther(unit, Results); other != 0) failures.push_back(what + ": " + std::to_string(other) + " texels of the results did not reach guest memory");
}

void PendingUnitCase(AgcDriver::VulkanDevice& device, const Context& context, std::uint8_t* memory) {
    const std::string what = "a block-unit image with results pending in unit 0";
    std::shared_ptr<StorageTexture> texture;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        texture = StorageTexture::Create(context, *context.detiler, Resource(memory, false), 0);
    }
    Require(texture->BlockUnits() && texture->TrackedUnits() == 4, what + ": the image is not tracked as four units");
    WriteResults(device, context, *texture);
    Sweep(*texture, memory + 3 * UnitBytes, what, [] {}, [&](float value, const std::string& at) {
        RequireUnit(device, context, *texture, LastUnit, value, at + ", unit 3");
        RequireUnit(device, context, *texture, FirstUnit, Results, at + ", unit 0");
    });
    RequireStored(device, memory, 4 * UnitBytes, what);
}

bool BorrowedUnitCase(AgcDriver::VulkanDevice& device, const Context& context, std::uint8_t* memory) {
    const std::string what = "an image that borrowed unit 0 from a pending image over the same memory";
    std::shared_ptr<StorageTexture> borrower;
    std::shared_ptr<StorageTexture> owner;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        borrower = StorageTexture::Create(context, *context.detiler, Resource(memory, false), 0);
        owner = StorageTexture::Create(context, *context.detiler, Resource(memory, false), 0);
        owner->SetCached(true);
    }
    WriteResults(device, context, *owner);
    FillUnit(memory + 3 * UnitBytes, 0.5f);
    Refresh(*borrower);
    if (!owner->AnyLayerPending()) {
        std::printf("%s: not run, the results were stored instead of borrowed\n", what.c_str());
        return false;
    }
    Sweep(*borrower, memory + 3 * UnitBytes, what, [] {}, [&](float value, const std::string& at) {
        RequireUnit(device, context, *borrower, LastUnit, value, at + ", unit 3");
        RequireUnit(device, context, *borrower, FirstUnit, Results, at + ", unit 0");
    });
    RequireStored(device, memory, 4 * UnitBytes, what);
    return true;
}

bool LayerCopyCase(AgcDriver::VulkanDevice& device, Context context, std::uint8_t* memory) {
    const std::string what = "a two-layer image uploaded through a linear buffer with results pending in layer 0";
    context.singlePassStorage = false;
    std::shared_ptr<StorageTexture> texture;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        texture = StorageTexture::Create(context, *context.detiler, Resource(memory, true), 0);
        if (ExistingHostImportFor(context, reinterpret_cast<std::uintptr_t>(memory), 2 * UnitBytes) == nullptr) {
            std::printf("%s: not run, the memory has no host import\n", what.c_str());
            return false;
        }
    }
    Require(!texture->BlockUnits() && texture->TrackedUnits() == 2, what + ": the image is not tracked as two layers");
    const auto prepare = [&] {
        if (!texture->AnyLayerPending()) WriteResults(device, context, *texture);
    };
    Sweep(*texture, memory + UnitBytes, what, prepare, [&](float value, const std::string& at) {
        RequireUnit(device, context, *texture, SecondLayer, value, at + ", layer 1");
        RequireUnit(device, context, *texture, FirstUnit, Results, at + ", layer 0");
    });
    RequireStored(device, memory, 2 * UnitBytes, what);
    return true;
}

}
#endif

int main() {
#ifndef APS5_AGC_ALLOCATION_COUNT
    std::puts("skipped: the driver's allocator is wrapped only in MinGW and Linux x86-64 test builds");
    return VulkanTestSkipped;
#else
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        auto* block = static_cast<std::uint8_t*>(AllocateWatched(BlockBytes, UnitBytes));
        if (block == nullptr) {
            std::puts("skipped: guest memory is not write-watched here");
            return VulkanTestSkipped;
        }
        std::memset(block, 0, BlockBytes);
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
        PendingUnitCase(*device, context, block);
        const bool borrowed = BorrowedUnitCase(*device, context, block + 4 * UnitBytes);
        const bool layered = LayerCopyCase(*device, context, block + 8 * UnitBytes);
        device->WaitIdle();
        GuestAllocations::Mutation().Remove(block);
        ReleaseWatched(block, BlockBytes);
        for (const auto& failure : failures) std::cerr << failure << '\n';
        if (!failures.empty()) return 1;
        return borrowed && layered ? 0 : VulkanTestSkipped;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
#endif
}
