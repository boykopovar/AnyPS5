#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/LabelDemand.hpp"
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
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

// A pending linear image that covers exactly the page of a label armed for a demand read must not
// share that page's read trap: a read of the page resolves as a label read, which submits the batch
// but does not publish the image, so a label stores such an image instead of trapping it.

namespace {

using namespace AgcDriver::Graphics;
namespace Memory = AgcDriver::GuestMemory;

#ifdef _WIN32
constexpr std::size_t Unit = 65536;
constexpr std::size_t PageBytes = 4096;
constexpr std::size_t BlockBytes = 2 * Unit;
constexpr std::size_t MappedBytes = 4 * Unit;
constexpr std::uint8_t Untouched = 0x55;

std::string Text(const char* what) {
    return std::string("label demand texture page: ") + what;
}

class GuestBlock {
public:
    GuestBlock() {
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(MappedBytes, Unit));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, MappedBytes, PAGE_READWRITE, MappedBytes);
        Require(block != nullptr, Text("cannot allocate the guest block"));
        std::memset(block, Untouched, MappedBytes);
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
        GuestArena::GuestArenaReset_nid_postfix(block, MappedBytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, MappedBytes);
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint8_t* Data() const { return block; }
    std::uint64_t Address() const { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(block)); }

private:
    std::uint8_t* block = nullptr;
};

bool Run(AgcDriver::VulkanDevice& device) {
    auto context = device.graphicsContext();
    if (context.hostImportAlignment == 0) {
        std::puts("skipped, host imports are unavailable");
        return false;
    }
    GuestBlock block;
    const auto address = block.Address();
    if (HostImportFor(context, address, BlockBytes) == nullptr || !Memory::Watched(address, BlockBytes)) {
        std::puts("skipped, host imports are unavailable: the test block is not imported and watched");
        return false;
    }
    if (!ReadTrappableHostImportCovers(context, address, BlockBytes, PageBytes)) {
        std::puts("skipped, read traps are unavailable: this driver keeps label read traps off host pointer imports");
        return false;
    }
    Memory::CollectWritesUncached(address, BlockBytes);
    TextureDetiler detiler(context);
    context.detiler = &detiler;
    Recorder recorder(context);
    recorder.Activate();
    GuestTextureResource resource{};
    resource.baseAddress = address + Unit;
    resource.width = 64;
    resource.height = 16;
    resource.mipCount = 1;
    resource.tileMode = TextureTileMode::kLinear;
    resource.dimension = TextureDimension::k2D;
    resource.format = 56;
    resource.dstSelX = 4;
    resource.dstSelY = 5;
    resource.dstSelZ = 6;
    resource.dstSelW = 7;
    const auto bytes = static_cast<std::size_t>(DescribeSurface(resource).guestBytes);
    Require(bytes == PageBytes, Text("the linear image does not cover exactly one page"));
    std::shared_ptr<StorageTexture> image;
    struct Cleanup {
        Recorder& recorder;
        std::shared_ptr<StorageTexture>& image;
        ~Cleanup() {
            LabelDemand::ReleaseAll();
            std::lock_guard gpu(Memory::GpuMutex());
            recorder.Sync();
            if (image) image->Flush("label demand texture page cleanup");
            recorder.Sync();
            image.reset();
        }
    } cleanup{recorder, image};
    std::unique_lock gpu(Memory::GpuMutex());
    image = StorageTexture::Create(context, detiler, resource, 0);
    image->Refresh();
    recorder.Sync();
    const auto write = [&](std::uint8_t value) {
        const auto commands = recorder.Commands();
        recorder.Keep(image);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkClearColorValue color{};
        std::fill(std::begin(color.float32), std::end(color.float32), static_cast<float>(value) / 255.0f);
        const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        context.Function<PFN_vkCmdClearColorImage>("vkCmdClearColorImage")(commands, image->Image(), VK_IMAGE_LAYOUT_GENERAL, &color, 1, &range);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        image->MarkDirty();
    };
    const auto label = [&] { StorageTexture::StoreReadbackBeforeLabel("readback before label", context.device); };
    const auto pending = [&] { return StorageTexture::FindPending(resource.baseAddress, bytes) != nullptr; };
    const auto holds = [&](std::uint8_t value) {
        const auto* first = block.Data() + (resource.baseAddress - address);
        return static_cast<std::size_t>(std::count(first, first + bytes, value)) == bytes;
    };

    write(0x21);
    label();
    if (!pending()) {
        std::puts("skipped, a label did not trap the reads of a lone pending linear image");
        return false;
    }
    Require(StorageTexture::FlushPending(resource.baseAddress, bytes, nullptr, "memory access", PublishScope::None), Text("storing the trapped image stored nothing"));
    recorder.Sync();
    Require(holds(0x21), Text("storing the trapped image did not publish it"));

    Require(LabelDemand::Arm(context, resource.baseAddress + 16, 4), Text("the label page was not armed for a demand read"));
    Require(LabelDemand::Owns(static_cast<std::uintptr_t>(resource.baseAddress), static_cast<std::uintptr_t>(resource.baseAddress + PageBytes)), Text("the armed label page is not owned by the demand traps"));
    write(0x43);
    label();
    Require(!pending(), Text("a label shared the read trap of a demand label page with a pending image instead of storing it"));
    LabelDemand::ReleaseAll();
    recorder.Sync();
    Require(holds(0x43), Text("the label did not store the image on the demand label page"));

    Require(LabelDemand::Arm(context, resource.baseAddress + 16, 4), Text("the label page was not armed again"));
    write(0x65);
    label();
    Require(!pending(), Text("a label shared the read trap of a demand label page with a pending image"));
    LabelDemand::Resolve(static_cast<std::uintptr_t>(resource.baseAddress), static_cast<std::uintptr_t>(resource.baseAddress + PageBytes));
    GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(static_cast<std::uintptr_t>(resource.baseAddress), PageBytes);
    Require(holds(0x65), Text("a demand read returned before the image write-back reached the page"));

    const auto page = static_cast<std::uintptr_t>(resource.baseAddress);
    const auto read = [&] {
        LabelDemand::Resolve(page, page + PageBytes);
        GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(page, PageBytes);
    };
    Require(LabelDemand::Arm(context, resource.baseAddress + 16, 4), Text("the label page was not armed before a submit"));
    write(0x87);
    label();
    recorder.Submit();
    Require(LabelDemand::Owns(page, page + PageBytes), Text("a submit released a demand page whose image write-back was still in flight"));
    read();
    Require(holds(0x87), Text("a demand read after a submit returned before the image write-back"));

    Require(LabelDemand::Arm(context, resource.baseAddress + 16, 4), Text("the label page was not armed before two submits"));
    write(0x88);
    label();
    recorder.Submit();
    recorder.Sync();
    write(0x89);
    recorder.Submit();
    Require(!LabelDemand::Owns(page, page + PageBytes), Text("a submit kept a demand page with no image write-back in flight"));
    LabelDemand::ReleaseAll();

    Require(LabelDemand::Arm(context, resource.baseAddress + 16, 4), Text("the label page was not armed before a discarded batch"));
    write(0x8A);
    label();
    recorder.Submit();
    static_cast<void>(recorder.Commands());
    Recorder::FailNextSubmitsForTest(1);
    bool failed = false;
    try {
        recorder.Submit();
    } catch (const std::runtime_error&) {
        failed = true;
    }
    Require(failed, Text("the injected submit failure did not fail the submit"));
    Require(LabelDemand::Owns(page, page + PageBytes), Text("a discarded batch released a demand page whose earlier image write-back was still in flight"));
    read();
    Require(holds(0x8A), Text("a demand read after a discarded batch returned before the earlier image write-back"));
    LabelDemand::ReleaseAll();

    static std::function<void()> duringResolve;
    duringResolve = [&] {
        write(0x8B);
        label();
    };
    Require(LabelDemand::Arm(context, resource.baseAddress + 16, 4), Text("the label page was not armed before a late image"));
    LabelDemand::SetResolveHookForTest([] { duringResolve(); });
    read();
    LabelDemand::SetResolveHookForTest(nullptr);
    Require(holds(0x8B), Text("a demand read missed the write-back of an image stored while it resolved"));
    LabelDemand::ReleaseAll();

    static std::atomic<bool> resolving{false};
    std::atomic<bool> holding{false};
    std::atomic<bool> released{false};
    std::atomic<bool> stalled{false};
    Require(LabelDemand::Arm(context, resource.baseAddress + 16, 4), Text("the label page was not armed before a busy GPU mutex"));
    write(0x8D);
    label();
    Require(!pending(), Text("a label shared the read trap of a demand label page with a pending image before a busy GPU mutex"));
    gpu.unlock();
    std::thread holder([&] {
        std::lock_guard busy(Memory::GpuMutex());
        holding.store(true, std::memory_order_release);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!resolving.load(std::memory_order_acquire)) {
            if (std::chrono::steady_clock::now() >= deadline) {
                stalled.store(true, std::memory_order_release);
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        released.store(true, std::memory_order_release);
    });
    while (!holding.load(std::memory_order_acquire)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    LabelDemand::SetResolveHookForTest([] { resolving.store(true, std::memory_order_release); });
    read();
    const bool returnedAfterRelease = released.load(std::memory_order_acquire);
    LabelDemand::SetResolveHookForTest(nullptr);
    holder.join();
    gpu.lock();
    Require(!stalled.load(std::memory_order_acquire), Text("a demand read did not reach the resolver while another thread held the GPU mutex"));
    Require(returnedAfterRelease, Text("a demand read returned while another thread held the GPU mutex over a pending image write-back"));
    Require(holds(0x8D), Text("a demand read over a busy GPU mutex returned before the image write-back reached the page"));
    LabelDemand::ReleaseAll();

    Require(LabelDemand::Arm(context, resource.baseAddress + 16, 4), Text("the label page was not armed before a direct image store"));
    write(0x91);
    image->Flush("label demand texture page direct store");
    recorder.Submit();
    Require(LabelDemand::Owns(page, page + PageBytes), Text("an image stored outside a label read trap was not marked on its demand page"));
    read();
    Require(holds(0x91), Text("a demand read returned before the write-back of an image stored outside a label read trap"));
    LabelDemand::ReleaseAll();
    recorder.Sync();

    const std::array<std::byte, 4> value{std::byte{1}, std::byte{0}, std::byte{0}, std::byte{0}};
    Require(LabelDemand::Arm(context, resource.baseAddress + 16, 4), Text("the label page was not armed before an early read"));
    recorder.NoteLabel(resource.baseAddress + 16, value, 1, 0, true);
    LabelDemand::ConfirmCovered(resource.baseAddress + 16);
    Require(!Recorder::PendingUncoveredLabelSince().has_value(), Text("a label on an armed page was counted as uncovered"));
    recorder.Submit();
    recorder.Sync();
    Require(LabelDemand::Arm(context, resource.baseAddress + 16, 4), Text("the label page was not armed before a read ahead of its label"));
    read();
    recorder.NoteLabel(resource.baseAddress + 16, value, 2, 0, true);
    LabelDemand::ConfirmCovered(resource.baseAddress + 16);
    Require(Recorder::PendingUncoveredLabelSince().has_value(), Text("a label whose page was read before the label was noted stayed covered"));
    recorder.Submit();
    recorder.Sync();

    auto wide = resource;
    wide.baseAddress = address;
    wide.height = 32;
    const auto wideBytes = static_cast<std::size_t>(DescribeSurface(wide).guestBytes);
    Require(wideBytes == 2 * PageBytes, Text("the second linear image does not cover exactly two pages"));
    image->Flush("label demand texture page wide image");
    recorder.Sync();
    image = StorageTexture::Create(context, detiler, wide, 0);
    image->Refresh();
    recorder.Sync();
    const auto second = static_cast<std::uintptr_t>(wide.baseAddress + PageBytes);
    Require(LabelDemand::Arm(context, second + 16, 4), Text("the label page under part of an image was not armed"));
    write(0x9A);
    label();
    Require(StorageTexture::FindPending(wide.baseAddress, wideBytes) == nullptr, Text("a label trapped an image over part of a demand label page"));
    recorder.Submit();
    Require(LabelDemand::Owns(second, second + PageBytes), Text("a demand page under part of an image was not marked for its write-back"));
    LabelDemand::Resolve(second, second + PageBytes);
    GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(second, PageBytes);
    const auto* stored = block.Data() + PageBytes;
    Require(static_cast<std::size_t>(std::count(stored, stored + PageBytes, std::uint8_t{0x9A})) == PageBytes, Text("a demand read returned before the write-back of an image over part of the page"));
    LabelDemand::ReleaseAll();
    return true;
}
#endif

}

int main() {
#ifdef _WIN32
    try {
        if (std::getenv("APS5_NO_LABEL_READ_TRAP") != nullptr) {
            std::puts("skipped, read traps are unavailable: APS5_NO_LABEL_READ_TRAP is set");
            return VulkanTestSkipped;
        }
        _putenv_s("APS5_LABEL_DEMAND_TRAP", "1");
        _putenv_s("APS5_NO_IDLE_STORE", "1");
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (!Run(*device)) return VulkanTestSkipped;
        std::puts("label demand texture page tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
#else
    std::puts("skipped, label demand traps are Windows only");
    return VulkanTestSkipped;
#endif
}
