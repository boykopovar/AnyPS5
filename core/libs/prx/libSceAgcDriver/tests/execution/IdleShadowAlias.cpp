#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/UnitShadow.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "HostImportWatch.hpp"
#include "VulkanTestDevice.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

namespace Graphics = AgcDriver::Graphics;
using Graphics::Require;
using Graphics::StorageTexture;

constexpr std::size_t Unit = 0x10000;
constexpr std::uint32_t Side = 256;
constexpr std::uint32_t Slices = 2;
constexpr std::size_t SliceBytes = std::size_t{Side} * Side * 4u;
constexpr std::size_t MemoryBytes = Slices * SliceBytes;
constexpr int CpuGpuReadWrite = 0x33;
constexpr std::uint32_t Untouched = 0x29292929u;
constexpr std::uint32_t Older = 0x11223344u;
constexpr std::uint32_t Beside = 0x5afe5afeu;
constexpr std::uint32_t Newer = 0x7c7c7c7cu;

std::byte* MapView(std::int64_t physical) {
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, MemoryBytes, CpuGpuReadWrite, 0, physical, Unit) == 0, "idle shadow alias: cannot map the direct memory");
    return static_cast<std::byte*>(mapped);
}

std::uint64_t AddressOf(const std::byte* view) { return reinterpret_cast<std::uintptr_t>(view); }

std::size_t CountOther(const std::byte* begin, std::uint32_t expected, std::uint32_t* firstOther = nullptr) {
    std::size_t wrong = 0;
    for (std::size_t offset = 0; offset < SliceBytes; offset += sizeof(expected)) {
        std::uint32_t word = 0;
        std::memcpy(&word, begin + offset, sizeof(word));
        if (word != expected && wrong++ == 0 && firstOther != nullptr) *firstOther = word;
    }
    return wrong;
}

void RequireWords(const std::byte* begin, std::uint32_t expected, const std::string& what) {
    std::uint32_t first = 0;
    const auto wrong = CountOther(begin, expected, &first);
    char text[96]{};
    std::snprintf(text, sizeof(text), "%zu of %zu words, the first is 0x%08x instead of 0x%08x", wrong, SliceBytes / sizeof(first), first, expected);
    Require(wrong == 0, "idle shadow alias: " + what + ": wrong are " + text);
}

std::shared_ptr<StorageTexture> MakeImage(const Graphics::Context& context, Graphics::TextureDetiler& detiler, const std::byte* view, std::uint32_t slices) {
    Graphics::GuestTextureResource surface{};
    surface.baseAddress = AddressOf(view);
    surface.width = Side;
    surface.height = Side;
    surface.depthOrLastArray = slices - 1;
    surface.mipCount = 1;
    surface.tileMode = Graphics::TextureTileMode::kR64KBX;
    surface.dimension = slices > 1 ? Graphics::TextureDimension::k2DArray : Graphics::TextureDimension::k2D;
    surface.format = 56;
    surface.dstSelX = 4;
    surface.dstSelY = 5;
    surface.dstSelZ = 6;
    surface.dstSelW = 7;
    auto image = StorageTexture::Create(context, detiler, surface, 0);
    Require(image->GuestBytes() == slices * SliceBytes, "idle shadow alias: the image has another size in memory");
    image->Refresh();
    return image;
}

void Draw(const Graphics::Context& context, const std::shared_ptr<StorageTexture>& image, std::uint32_t slice, std::uint32_t word) {
    auto* recorder = Graphics::Recorder::Active();
    Require(recorder != nullptr, "idle shadow alias: no active recorder");
    const auto texels = std::make_shared<Graphics::DeviceBuffer>(context, SliceBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    const auto commands = recorder->Commands();
    recorder->Keep(image);
    recorder->Keep(texels, SliceBytes);
    context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(commands, texels->Handle(), 0, VK_WHOLE_SIZE, word);
    Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
    const VkBufferImageCopy region{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, slice, 1}, {0, 0, 0}, {Side, Side, 1}};
    context.Function<PFN_vkCmdCopyBufferToImage>("vkCmdCopyBufferToImage")(commands, texels->Handle(), image->Image(), VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
    image->MarkSliceDirty(slice, 1);
}

void CheckFillAfterStore(AgcDriver::VulkanDevice& device, const Graphics::Context& context, Graphics::TextureDetiler& detiler) {
    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, MemoryBytes, Unit, 0, &physical) == 0, "idle shadow alias: cannot allocate the direct memory");
    auto* view = MapView(physical);
    auto* other = MapView(physical);
    for (std::size_t offset = 0; offset < MemoryBytes; offset += sizeof(Untouched)) std::memcpy(view + offset, &Untouched, sizeof(Untouched));
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    for (const auto* mapped : {view, other}) Require(Graphics::HostImportFor(context, AddressOf(mapped), MemoryBytes, Graphics::ImportRequester::Access) != nullptr, "idle shadow alias: cannot import the memory");
    const auto array = MakeImage(context, detiler, view, Slices);
    Draw(context, array, 0, Older);
    StorageTexture::FlushPending(AddressOf(view), MemoryBytes, nullptr, "storage refresh", Graphics::PublishScope::None);
    Require(Graphics::AnyShadowedOverlaps(AddressOf(view), SliceBytes), "idle shadow alias: the stored slice does not wait in the unit shadow");
    Draw(context, array, 1, Beside);
    const std::array<std::uint32_t, 4> pattern{Newer, Newer, Newer, Newer};
    Require(device.FillBuffer(AddressOf(other), SliceBytes, pattern), "idle shadow alias: the fill was not recorded");
    Require(Graphics::AnyShadowedOverlaps(AddressOf(view), SliceBytes), "idle shadow alias: the stored slice left the unit shadow before the idle flush");
    Require(StorageTexture::FlushAllPendingUntil("idle", [] { return false; }), "idle shadow alias: the idle flush stopped early");
    Require(!Graphics::AnyShadowedOverlaps(AddressOf(view), SliceBytes), "idle shadow alias: the idle flush left the stored slice in the unit shadow");
    device.WaitIdle();
    RequireWords(view + SliceBytes, Beside, "the slice drawn beside filled memory");
    RequireWords(view, Newer, "memory filled through another address after a slice went to the unit shadow");
}

int Run() {
    auto device = OpenVulkanTestDevice();
    if (!device) return VulkanTestSkipped;
    auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
    Graphics::TextureDetiler detiler(context);
    context.detiler = &detiler;
    if (context.hostImportAlignment == 0 || !Graphics::UnitShadowEnabled()) {
        std::puts("skipped, host imports are unavailable, or unit shadows are off");
        return VulkanTestSkipped;
    }
    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, MemoryBytes, Unit, 0, &physical) == 0, "idle shadow alias: cannot allocate the direct memory");
    auto* view = MapView(physical);
    auto* other = MapView(physical);
    Require(view != other, "idle shadow alias: the second view has the first one's address");
    for (std::size_t offset = 0; offset < MemoryBytes; offset += sizeof(Untouched)) std::memcpy(view + offset, &Untouched, sizeof(Untouched));
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        for (const auto* mapped : {view, other}) Require(Graphics::HostImportFor(context, AddressOf(mapped), MemoryBytes, Graphics::ImportRequester::Access) != nullptr, "idle shadow alias: cannot import the memory");
        if (!HostImportsKeepWriteWatch(context)) return VulkanTestSkipped;
    }
    if (!AgcDriver::GuestMemory::Watched(AddressOf(view), MemoryBytes) || !AgcDriver::GuestMemory::Watched(AddressOf(other), MemoryBytes)) {
        std::puts("skipped, the host import is compared, not write-watched: unit shadows cover write-watched memory only");
        return VulkanTestSkipped;
    }
    CheckFillAfterStore(*device, context, detiler);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        const auto array = MakeImage(context, detiler, view, Slices);
        Draw(context, array, 0, Older);
        StorageTexture::FlushPending(AddressOf(view), MemoryBytes, nullptr, "storage refresh", Graphics::PublishScope::None);
        Require(Graphics::AnyShadowedOverlaps(AddressOf(view), SliceBytes), "idle shadow alias: the stored slice does not wait in the unit shadow");
        Draw(context, array, 1, Beside);
        const auto newer = MakeImage(context, detiler, other, 1);
        Draw(context, newer, 0, Newer);
        Require(Graphics::AnyShadowedOverlaps(AddressOf(view), SliceBytes), "idle shadow alias: the stored slice left the unit shadow before the idle flush");
        Require(StorageTexture::FindPending(AddressOf(other), SliceBytes) != nullptr, "idle shadow alias: the newer image is not pending before the idle flush");
        Require(StorageTexture::FlushAllPendingUntil("idle", [] { return false; }), "idle shadow alias: the idle flush stopped early");
        Require(!Graphics::AnyShadowedOverlaps(AddressOf(view), SliceBytes), "idle shadow alias: the idle flush left the stored slice in the unit shadow");
    }
    device->WaitIdle();
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Graphics::ClearHostImports(device->Device());
    }
    RequireWords(view + SliceBytes, Beside, "the slice drawn beside the stored one");
#ifdef _WIN32
    if (CountOther(view, Older) == 0) {
        std::puts("skipped, a CPU copy through one address counts as a guest write at the other on this host: the newer image is not stored");
        return VulkanTestSkipped;
    }
#endif
    RequireWords(view, Newer, "an image drawn through another address after a slice that the idle flush published before it");
    std::puts("idle shadow alias tests passed");
    return 0;
}

}

int main() {
    int result = 1;
    try {
        result = Run();
        LibcRunShutdown_nid_postfix();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return result;
}
