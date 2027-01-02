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
#ifdef __linux__
#include <fcntl.h>
#include <unistd.h>
#endif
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
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using namespace AgcDriver::Graphics;
namespace Memory = AgcDriver::GuestMemory;
constexpr std::size_t Unit = 65536;
constexpr std::size_t HalfBytes = 2 * Unit;
constexpr std::size_t BlockBytes = 2 * HalfBytes;
constexpr std::uint32_t Side = 32;
constexpr std::size_t TexelBytes = Side * Side * 4;
constexpr std::uint8_t Untouched = 0x55;
constexpr unsigned FramesRemembered = 8;
constexpr unsigned RunsRemembered = 16;
constexpr std::size_t RunsOffset = BlockBytes + Unit;
constexpr std::size_t MappedBytes = RunsOffset + 2 * (RunsRemembered + 1) * Unit;

std::string Text(const char* what) {
    return std::string("import after label trap: ") + what;
}

#ifdef __linux__
class SharedFixtureBacking {
public:
    SharedFixtureBacking() {
        descriptor = memfd_create("anyps5-import-after-label-trap", MFD_CLOEXEC | MFD_ALLOW_SEALING);
        Require(descriptor >= 0, Text("cannot allocate the shared backing"));
        if (ftruncate(descriptor, MappedBytes + BlockBytes) != 0 || fcntl(descriptor, F_ADD_SEALS, F_SEAL_SHRINK) != 0) {
            close(descriptor);
            Require(false, Text("cannot size and seal the shared backing"));
        }
        void* mapped = mmap(nullptr, MappedBytes + BlockBytes, PROT_READ | PROT_WRITE, MAP_SHARED, descriptor, 0);
        if (mapped == MAP_FAILED) {
            close(descriptor);
            Require(false, Text("cannot map the shared backing"));
        }
        const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
        const auto aligned = (begin + BlockBytes - 1) & ~std::uintptr_t{BlockBytes - 1};
        offset = aligned - begin;
        if (offset != 0) munmap(mapped, offset);
        munmap(reinterpret_cast<void*>(aligned + MappedBytes), BlockBytes - offset);
        block = reinterpret_cast<std::uint8_t*>(aligned);
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, MappedBytes);
        current = this;
        GuestArena::GuestArenaSetSharedBacking_nid_postfix(resolve);
    }

    ~SharedFixtureBacking() {
        GuestArena::GuestArenaSetSharedBacking_nid_postfix(nullptr);
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, MappedBytes);
        munmap(block, MappedBytes);
        close(descriptor);
    }
    SharedFixtureBacking(const SharedFixtureBacking&) = delete;
    SharedFixtureBacking& operator=(const SharedFixtureBacking&) = delete;
    std::uint8_t* Data() const { return block; }

private:
    static bool resolve(std::uintptr_t address, std::size_t bytes, int* file, std::uint64_t* fileOffset) {
        const auto begin = reinterpret_cast<std::uintptr_t>(current->block);
        if (address < begin || address - begin >= MappedBytes || bytes > MappedBytes - (address - begin)) return false;
        *file = fcntl(current->descriptor, F_DUPFD_CLOEXEC, 0);
        if (*file < 0) return false;
        *fileOffset = current->offset + (address - begin);
        return true;
    }
    inline static const SharedFixtureBacking* current = nullptr;
    std::uint8_t* block = nullptr;
    std::uint64_t offset = 0;
    int descriptor = -1;
};
#endif

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(MappedBytes, BlockBytes));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, MappedBytes, PAGE_READWRITE, MappedBytes);
#elif defined(__linux__)
        block = backing.Data();
#else
        void* mapped = mmap(nullptr, MappedBytes + BlockBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + BlockBytes - 1) & ~std::uintptr_t{BlockBytes - 1};
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned != begin + BlockBytes) munmap(reinterpret_cast<void*>(aligned + MappedBytes), begin + BlockBytes - aligned);
            block = reinterpret_cast<std::uint8_t*>(aligned);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, MappedBytes);
        }
#endif
        Require(block != nullptr, Text("cannot allocate the guest block"));
        std::memset(block, Untouched, MappedBytes);
        GuestAllocations::Mutation().Add(block, HalfBytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
        RemoveUpper();
        for (const auto offset : runs) GuestAllocations::Mutation().Remove(block + offset);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(block, MappedBytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, MappedBytes);
#elif !defined(__linux__)
        munmap(block, MappedBytes);
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, MappedBytes);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    void AddUpper() {
        GuestAllocations::Mutation().Add(block + HalfBytes, HalfBytes, true, true, true);
        upper = true;
    }

    GuestAllocations::Mapped Upper() const {
        GuestAllocations::Mapped ranges;
        for (const auto& range : GuestAllocations::GuestAllocationsAcquire_nid_postfix()) {
            if (range->address == Address() + HalfBytes) ranges.push_back(range);
        }
        Require(ranges.size() == 1, Text("the upper half is not registered"));
        return ranges;
    }

    void RemoveUpper() {
        if (upper) GuestAllocations::Mutation().Remove(block + HalfBytes);
        upper = false;
    }

    void AddRun(std::size_t offset) {
        GuestAllocations::Mutation().Add(block + offset, Unit, true, true, true);
        runs.push_back(offset);
    }

    std::uint8_t* Data() const { return block; }
    std::uint64_t Address() const { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(block)); }

private:
    std::uint8_t* block = nullptr;
    bool upper = false;
    std::vector<std::size_t> runs;
#ifdef __linux__
    SharedFixtureBacking backing;
#endif
};

bool Trapped(std::uint64_t address, std::size_t bytes) {
    bool found = false;
    GuestWriteWatch::GuestWriteWatchReadTraps_nid_postfix(static_cast<std::uintptr_t>(address), bytes, +[](void* context, std::uintptr_t, std::uintptr_t) { *static_cast<bool*>(context) = true; }, &found);
    return found;
}

GuestTextureResource ImageResource(std::uint64_t address, TextureTileMode tileMode, std::uint32_t side = Side) {
    GuestTextureResource resource{};
    resource.baseAddress = address;
    resource.width = side;
    resource.height = side;
    resource.mipCount = 1;
    resource.tileMode = tileMode;
    resource.dimension = TextureDimension::k2D;
    resource.format = 56;
    resource.dstSelX = 4;
    resource.dstSelY = 5;
    resource.dstSelZ = 6;
    resource.dstSelW = 7;
    return resource;
}

void RecordClear(const Context& context, Recorder& recorder, const std::shared_ptr<StorageTexture>& image, std::uint8_t value) {
    const auto commands = recorder.Commands();
    recorder.Keep(image);
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkClearColorValue color{};
    std::fill(std::begin(color.float32), std::end(color.float32), static_cast<float>(value) / 255.0f);
    const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, VK_REMAINING_ARRAY_LAYERS};
    context.Function<PFN_vkCmdClearColorImage>("vkCmdClearColorImage")(commands, image->Image(), VK_IMAGE_LAYOUT_GENERAL, &color, 1, &range);
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
}

enum class SharedTrap { SplitHandOver, ClearedKeys, IdleStore, RecordedStore };

bool RunSharedTrap(AgcDriver::VulkanDevice& device, SharedTrap mode) {
    const bool clearedKeys = mode == SharedTrap::ClearedKeys;
    auto context = device.graphicsContext();
    if (context.hostImportAlignment == 0) {
        std::puts("skipped, host imports are unavailable");
        return false;
    }
    if (!AgcDriver::Graphics::LabelReadTrapsReady()) {
        std::puts("skipped, read traps are unavailable");
        return false;
    }
    GuestBlock block;
    block.AddUpper();
    block.AddRun(RunsOffset);
    const auto address = block.Address();
    if (HostImportJoinedFor(context, address, BlockBytes) == nullptr || !WatchedAfterSettle(context, address, BlockBytes)) {
        std::puts("skipped, host imports are unavailable: the test block is not imported and watched");
        return false;
    }
    if (!ReadTrappableHostImportCovers(context, address, BlockBytes, 4096)) {
        std::puts("skipped, read traps are unavailable: this driver keeps label read traps off host pointer imports");
        return false;
    }
    TextureDetiler detiler(context);
    context.detiler = &detiler;
    Recorder recorder(context);
    recorder.Activate();
    constexpr std::uint32_t blockSide = 128;
    auto resource = ImageResource(clearedKeys ? address + Unit : address, clearedKeys ? TextureTileMode::kR64KBX : TextureTileMode::kLinear, blockSide);
    auto larger = resource;
    if (clearedKeys) {
        std::memset(block.Data(), 0x00, Unit / 256);
        larger.dccAddress = address;
    } else {
        resource.dimension = larger.dimension = TextureDimension::k2DArray;
        resource.depthOrLastArray = 1;
        larger.depthOrLastArray = 3;
    }
    const auto bytes = static_cast<std::size_t>(DescribeSurface(resource).guestBytes);
    Require(bytes == (clearedKeys ? Unit : 2 * Unit), Text("the trapped image has an unexpected size"));
    std::shared_ptr<StorageTexture> image;
    std::shared_ptr<StorageTexture> alias;
    struct Cleanup {
        Recorder& recorder;
        std::shared_ptr<StorageTexture>& image;
        std::shared_ptr<StorageTexture>& alias;
        ~Cleanup() {
            std::lock_guard gpu(Memory::GpuMutex());
            recorder.Sync();
            if (alias) alias->Flush("import after label trap cleanup");
            if (image) image->Flush("import after label trap cleanup");
            recorder.Sync();
            alias.reset();
            image.reset();
        }
    } cleanup{recorder, image, alias};
    std::unique_lock gpu(Memory::GpuMutex());
    std::uint32_t stamp = 0;
    const auto label = [&] {
        const auto value = ++stamp;
        static_cast<void>(device.WriteLabelOnGpu(address + RunsOffset, std::as_bytes(std::span(&value, 1)), 4, value, 0, false));
    };
    const auto trapped = [&] { return Trapped(resource.baseAddress, bytes); };
    image = StorageTexture::Create(context, detiler, resource, 0);
    image->SetCached(true);
    image->Refresh();
    RecordClear(context, recorder, image, 0x21);
    image->MarkDirty();
    label();
    Require(image->HasUnstoredResults() && trapped(), Text("a label did not trap the reads of the pending image"));
    if (mode == SharedTrap::RecordedStore) {
        recorder.Sync();
        Require(image->HasUnstoredResults(), Text("the label did not leave the results pending"));
        Require(trapped(), Text("the label did not leave the read trap in place"));
        Require(StorageTexture::FlushPending(address, bytes, nullptr, "buffer copy source"), Text("the GPU access did not store the image"));
        const bool held = trapped();
        const bool open = recorder.PendingWriteOverlaps(address, bytes);
        gpu.unlock();
        std::uint8_t read = 0;
        std::thread([&] { read = *static_cast<volatile const std::uint8_t*>(block.Data()); }).join();
        gpu.lock();
        recorder.Sync();
        const auto stored = block.Data()[0];
        std::printf("trapped after the store %d, store still pending %d, read 0x%02x, after the batch 0x%02x\n", held, open, read, stored);
        Require(stored == 0x21, Text("the results were not stored"));
        Require(read == 0x21, Text("a read after the label saw the bytes from before the recorded store"));
        RecordClear(context, recorder, image, 0x43);
        image->MarkDirty();
        label();
        recorder.Sync();
        Require(image->HasUnstoredResults() && trapped(), Text("a label did not trap the reads of the second results"));
        Require(StorageTexture::FlushPending(address, bytes, nullptr, "buffer copy source") && trapped(), Text("the read trap went away before the recorded store ran"));
        const auto failsBesideStore = [&](const auto& action, const std::string& what) {
            bool failed = false;
            try {
                action();
            } catch (const std::exception&) {
                failed = true;
            }
            Require(failed, what + " did not fail");
            Require(recorder.PendingWriteOverlaps(address, bytes), what + " finished the earlier store");
            Require(trapped(), what + " released the read trap of the earlier store");
        };
        recorder.Submit();
        Recorder::FailNextOpensForTest(1);
        failsBesideStore([&] { static_cast<void>(recorder.Commands()); }, "a batch that could not be opened");
        Recorder::FailNextOpensForTest(0);
        static_cast<void>(recorder.Commands());
        Recorder::FailNextSubmitsForTest(1);
        failsBesideStore([&] { recorder.Submit(); }, "a batch that could not be submitted");
        Recorder::FailNextSubmitsForTest(0);
        RecordClear(context, recorder, image, 0x65);
        image->MarkDirty();
        label();
        recorder.Sync();
        Require(!image->HasUnstoredResults() || trapped(), Text("the end of the earlier store released the read trap of the newer results"));
        image->Flush("import after label trap");
        recorder.Sync();
        Require(!image->HasUnstoredResults() && !trapped(), Text("a read trap stayed after the store that kept it finished"));
        Require(block.Data()[0] == 0x65, Text("the newest results were not stored"));
        return true;
    }
    const auto handOvers = StorageTexture::ClearHandOvers();
    alias = StorageTexture::Create(context, detiler, larger, 0);
    alias->Refresh();
    if (clearedKeys && StorageTexture::ClearHandOvers() == handOvers) {
        std::puts("skipped, the results were not handed over to the image with cleared keys");
        return false;
    }
    Require(image->HasUnstoredResults() && trapped(), Text("the alias took the results of the trapped image through guest memory"));
    RecordClear(context, recorder, alias, 0x43);
    if (clearedKeys) alias->MarkDirty();
    else alias->MarkSliceDirty(0, 1);
    Require(alias->HasUnstoredResults() && image->HasUnstoredResults() != clearedKeys, Text("the alias did not take over the expected results"));
    Require(trapped(), Text("the read trap went away while results it guards are pending"));
    if (mode == SharedTrap::IdleStore) {
        alias->MarkSliceDirty(2, 1);
        Require(StorageTexture::FlushPending(address + 2 * Unit, Unit, nullptr, "idle", PublishScope::None), Text("the idle store found nothing to store"));
        recorder.Sync();
        Require(!image->HasUnstoredResults() || trapped(), Text("the idle store of one array released the read trap of the other, which stayed pending"));
    } else if (!clearedKeys) {
        image->Flush("import after label trap");
        recorder.Sync();
        Require(!image->HasUnstoredResults(), Text("the results left to the smaller array were not stored"));
        Require(!alias->HasUnstoredResults() || trapped(), Text("the read trap went away before the larger array was stored"));
    }
    alias->Flush("import after label trap");
    recorder.Sync();
    Require(!alias->HasUnstoredResults() && !image->HasUnstoredResults(), Text("results stayed pending"));
    Require(!trapped(), Text("a read trap stayed after every image that shared it was stored"));
    for (unsigned frame = 0; frame < 2; ++frame) label();
    Require(!trapped(), Text("a label trapped reads although nothing is pending"));
    const auto count = [&](std::size_t from, std::uint8_t value) { return static_cast<std::size_t>(std::count(block.Data() + from, block.Data() + from + Unit, value)); };
    if (clearedKeys) Require(count(Unit, 0x43) == Unit, Text("the results of the image with cleared keys were not stored"));
    else Require(count(0, 0x43) == Unit && count(Unit, 0x21) == Unit, Text("the two arrays did not store their own layers"));
    return true;
}

#ifdef _WIN32
PFN_vkGetDeviceProcAddr resolveDeviceProc = nullptr;
bool failFenceResets = false;

VKAPI_ATTR VkResult VKAPI_CALL ResetFences(VkDevice device, std::uint32_t count, const VkFence* fences) {
    if (failFenceResets) return VK_ERROR_OUT_OF_HOST_MEMORY;
    return reinterpret_cast<PFN_vkResetFences>(resolveDeviceProc(device, "vkResetFences"))(device, count, fences);
}

PFN_vkVoidFunction VKAPI_CALL FailingDeviceProc(VkDevice device, const char* name) {
    if (std::strcmp(name, "vkResetFences") == 0) return reinterpret_cast<PFN_vkVoidFunction>(ResetFences);
    return resolveDeviceProc(device, name);
}

bool RunFirstUse(AgcDriver::VulkanDevice& device) {
    auto context = device.graphicsContext();
    if (context.hostImportAlignment == 0) {
        std::puts("skipped, host imports are unavailable");
        return false;
    }
    GuestBlock block;
    const auto runAt = [&](unsigned run) { return block.Address() + RunsOffset + 2 * run * Unit; };
    for (unsigned run = 0; run <= RunsRemembered; ++run) block.AddRun(runAt(run) - block.Address());
    TextureDetiler detiler(context);
    context.detiler = &detiler;
    Recorder recorder(context);
    recorder.Activate();
    std::vector<std::shared_ptr<StorageTexture>> images;
    struct Cleanup {
        Recorder& recorder;
        std::vector<std::shared_ptr<StorageTexture>>& images;
        ~Cleanup() {
            std::lock_guard gpu(Memory::GpuMutex());
            recorder.Sync();
            for (const auto& image : images) image->Flush("import after label trap cleanup");
            recorder.Sync();
            images.clear();
        }
    } cleanup{recorder, images};
    std::lock_guard gpu(Memory::GpuMutex());
    const auto probe = runAt(RunsRemembered);
    const auto* probed = HostImportFor(context, probe, Unit);
    if (probed == nullptr || !probed->unwatched || !WatchedAfterSettle(context, probe, Unit)) {
        std::puts("skipped, this device does not put off the first read of a 64 KiB host import");
        return false;
    }
    if (!ReadTrappableHostImportCovers(context, probe, Unit, 4096)) {
        std::puts("skipped, read traps are unavailable: this driver keeps label read traps off host pointer imports");
        return false;
    }
    const auto valueOf = [](unsigned run) { return static_cast<std::uint8_t>(0x21 + run); };
    const auto bytesOf = [&](unsigned run) { return static_cast<std::size_t>(images[run]->GuestBytes()); };
    const auto holds = [&](unsigned run, std::uint8_t value) {
        const auto* first = block.Data() + (runAt(run) - block.Address());
        return static_cast<std::size_t>(std::count(first, first + bytesOf(run), value)) >= TexelBytes;
    };
    auto imageContext = context;
    resolveDeviceProc = context.deviceProc;
    imageContext.deviceProc = FailingDeviceProc;
    for (unsigned run = 0; run < RunsRemembered; ++run) {
        const bool drawn = run % 2 != 0;
        const auto* import = HostImportFor(context, runAt(run), Unit);
        Require(import != nullptr && import->base == runAt(run) && import->bytes == Unit, Text("a 64 KiB run was not imported on its own"));
        const bool failing = run < 2;
        failFenceResets = failing;
        Require(!failing || !SettleOwnImports(imageContext, runAt(run), Unit), Text("a failed read of a new import was reported as done"));
        images.push_back(StorageTexture::Create(imageContext, detiler, ImageResource(runAt(run), drawn ? TextureTileMode::kLinear : TextureTileMode::kStandard4KB), 0));
        Require(bytesOf(run) <= StorageTexture::SmallStoreBytes, Text("the image is not a small storage image"));
        images[run]->Refresh();
        const auto label = [&](std::uint8_t value) {
            RecordClear(context, recorder, images[run], value);
            if (drawn) {
                static_cast<void>(images[run]->MarkDrawn(0, 1, {{0, 0}, {Side, Side}}));
                return StorageTexture::StoreDrawnLinear("label");
            }
            images[run]->MarkDirty();
            StorageTexture::StoreReadbackBeforeLabel("readback before label", context.device);
            return std::size_t{0};
        };
        if (failing) {
            const auto value = static_cast<std::uint8_t>(0x81 + run);
            const auto stored = label(value);
            failFenceResets = false;
            Require(!Trapped(runAt(run), bytesOf(run)), Text("a label trapped the reads of an image though reading its new import failed"));
            Require(stored == (drawn ? 1 : 0), Text("a label did not store the drawn linear image whose new import could not be read"));
            recorder.Sync();
            Require(holds(run, value), Text("a label did not store the image whose new import could not be read"));
        }
        Require(label(valueOf(run)) == 0, Text("a label stored a drawn linear image over a new import"));
        Require(Trapped(runAt(run), bytesOf(run)), Text("a label did not trap the reads of an image over a new import"));
        Require(!import->unwatched, Text("a label trapped the reads of an image before the GPU had read its new import"));
    }
    recorder.Sync();
    for (unsigned run = 0; run < RunsRemembered; ++run) Require(StorageTexture::FlushPending(runAt(run), bytesOf(run), nullptr, "memory access", PublishScope::None), Text("storing a trapped image over a new import stored nothing"));
    recorder.Sync();
    for (unsigned run = 0; run < RunsRemembered; ++run) {
        Require(!Trapped(runAt(run), bytesOf(run)) && holds(run, valueOf(run)), Text("storing a trapped image over a new import did not publish it"));
    }
    return true;
}
#endif

bool MergeAfterLabel(AgcDriver::VulkanDevice& device) {
    auto context = device.graphicsContext();
    if (context.hostImportAlignment == 0 || Unit % context.hostImportAlignment != 0) {
        std::puts("skipped, host imports of 64 KiB are unavailable");
        return false;
    }
    struct RestoreWindow {
        ~RestoreWindow() { SetHostImportRangeWindow(std::uint64_t{64} << 20u); }
    } restoreWindow;
    SetHostImportRangeWindow(Unit);
    GuestBlock block;
    const auto address = block.Address();
    TextureDetiler detiler(context);
    context.detiler = &detiler;
    Recorder recorder(context);
    recorder.Activate();
    const auto resource = ImageResource(address + Unit, TextureTileMode::kStandard4KB);
    const auto bytes = static_cast<std::size_t>(DescribeSurface(resource).guestBytes);
    Require(bytes <= StorageTexture::SmallStoreBytes && bytes <= Unit, Text("the image is not a small storage image"));
    std::shared_ptr<StorageTexture> image;
    struct Cleanup {
        Recorder& recorder;
        std::shared_ptr<StorageTexture>& image;
        ~Cleanup() {
            std::lock_guard gpu(Memory::GpuMutex());
            recorder.Sync();
            if (image) image->Flush("merge after label cleanup");
            recorder.Sync();
            image.reset();
        }
    } cleanup{recorder, image};
    std::lock_guard gpu(Memory::GpuMutex());
    if (HostImportFor(context, address, Unit) == nullptr || HostImportFor(context, address + Unit, Unit) == nullptr || !WatchedAfterSettle(context, address, HalfBytes)) {
        std::puts("skipped, host imports are unavailable: the test block is not imported and watched");
        return false;
    }
    if (!ReadTrappableHostImportCovers(context, address + Unit, Unit, 4096)) {
        std::puts("skipped, read traps are unavailable: this driver keeps label read traps off host pointer imports");
        return false;
    }
    Memory::CollectWritesUncached(address, HalfBytes);
    const auto build = [&] {
        GuestBufferMemory memory(context);
        memory.AcquireRegistered();
        memory.Upload(true);
        memory.WriteBack();
    };
    const auto label = [&] { StorageTexture::StoreReadbackBeforeLabel("readback before label", context.device); };
    const auto merged = [&] { return ExistingHostImportFor(context, address, HalfBytes) != nullptr; };
    image = StorageTexture::Create(context, detiler, resource, 0);
    image->Refresh();
    recorder.Sync();
    RecordClear(context, recorder, image, 0x21);
    image->MarkDirty();
    label();
    Require(Trapped(resource.baseAddress, bytes) && !merged(), Text("a label did not trap the reads of an image over a piece of its range"));
    build();
    Require(!merged() && Trapped(resource.baseAddress, bytes), Text("a build imported a range whole over a read trap"));
    build();
    const auto refused = AddressSpaceCounters();
    build();
    Require(AddressSpaceCounters().hits == refused.hits + 1, Text("the address space was rebuilt while the trap that refused the range stands"));
    label();
    Require(!Trapped(resource.baseAddress, bytes) && !merged(), Text("the label after a refused build kept the trap that refused it"));
    build();
    Require(merged(), Text("the build after the label did not import the refused range whole"));
    Require(AddressSpaceCounters().rebuiltGrowth == refused.rebuiltGrowth + 1, Text("the released trap did not wake the cached address space as one growth rebuild"));
    recorder.Sync();
    const auto* first = block.Data() + (resource.baseAddress - address);
    Require(static_cast<std::size_t>(std::count(first, first + bytes, std::uint8_t{0x21})) >= TexelBytes, Text("the label after a refused build did not store the trapped image"));
    return true;
}

enum class ResultsEnd { LabelStore, FillDiscard, CoveredDiscard, KeysFill, AliasStore, AliasDiscard, AliasStoreFailure, TallerAliasLabel, PartialHandOver };

bool RunLabelAfterRefusal(AgcDriver::VulkanDevice& device, bool unrelatedMap, bool refusedAgain, ResultsEnd end = ResultsEnd::LabelStore) {
    auto context = device.graphicsContext();
    if (context.hostImportAlignment == 0) {
        std::puts("skipped, host imports are unavailable");
        return false;
    }
    GuestBlock block;
    const auto address = block.Address();
    if (HostImportFor(context, address, HalfBytes) == nullptr || !Memory::Watched(address, HalfBytes)) {
        std::puts("skipped, host imports are unavailable: the test block is not imported and watched");
        return false;
    }
    if (!ReadTrappableHostImportCovers(context, address, HalfBytes, 4096)) {
        std::puts("skipped, read traps are unavailable: this driver keeps label read traps off host pointer imports");
        return false;
    }
    Memory::CollectWritesUncached(address, HalfBytes);
    TextureDetiler detiler(context);
    context.detiler = &detiler;
    Recorder recorder(context);
    recorder.Activate();
    const bool partial = end == ResultsEnd::PartialHandOver;
    const bool taller = end == ResultsEnd::TallerAliasLabel || partial;
    const bool aliased = end == ResultsEnd::AliasStore || end == ResultsEnd::AliasDiscard || end == ResultsEnd::AliasStoreFailure || taller;
    const bool keyed = end == ResultsEnd::KeysFill;
    constexpr std::uint32_t blockSide = 128;
    constexpr std::size_t keyBytes = Unit / 256;
    auto resource = aliased || keyed ? ImageResource(taller ? address : address + Unit, TextureTileMode::kR64KBX, blockSide) : ImageResource(address + Unit, TextureTileMode::kStandard4KB);
    if (keyed) {
        std::memset(block.Data(), 0xff, keyBytes);
        resource.dccAddress = address;
    }
    const auto bytes = static_cast<std::size_t>(DescribeSurface(resource).guestBytes);
    Require(bytes <= StorageTexture::SmallStoreBytes && bytes <= Unit, Text("the image is not a small storage image"));
    std::shared_ptr<StorageTexture> image;
    std::shared_ptr<StorageTexture> alias;
    struct Cleanup {
        Recorder& recorder;
        std::shared_ptr<StorageTexture>& image;
        std::shared_ptr<StorageTexture>& alias;
        ~Cleanup() {
            std::lock_guard gpu(Memory::GpuMutex());
            recorder.Sync();
            if (alias) alias->Flush("import after label trap cleanup");
            if (image) image->Flush("import after label trap cleanup");
            recorder.Sync();
            alias.reset();
            image.reset();
        }
    } cleanup{recorder, image, alias};
    std::lock_guard gpu(Memory::GpuMutex());
    image = StorageTexture::Create(context, detiler, resource, 0);
    image->Refresh();
    recorder.Sync();
    const auto labelAt = address + RunsOffset;
    std::uint32_t stamp = 0;
    const auto label = [&] {
        const auto value = ++stamp;
        static_cast<void>(device.WriteLabelOnGpu(labelAt, std::as_bytes(std::span(&value, 1)), sizeof(value), value, 0, false));
    };
    const auto trapped = [&] { return Trapped(resource.baseAddress, bytes); };
    const auto joined = [&] { return HostImportJoinedFor(context, address + HalfBytes - Unit, 2 * Unit); };
    const auto holds = [&](std::uint8_t value) {
        const auto* first = block.Data() + (resource.baseAddress - address);
        return static_cast<std::size_t>(std::count(first, first + bytes, value)) >= TexelBytes;
    };

    RecordClear(context, recorder, image, 0x21);
    image->MarkDirty();
    label();
    Require(trapped(), Text("a label did not trap the reads of the pending image"));
    block.AddUpper();
    Require(joined() == nullptr, Text("an import over a trapped image was made"));
    if (aliased) {
        image->SetCached(true);
        auto aliasResource = resource;
        if (taller) aliasResource.height = 2 * blockSide;
        alias = StorageTexture::Create(context, detiler, aliasResource, 0);
        Require(alias->GuestBytes() == (taller ? HalfBytes : bytes), Text("the alias has an unexpected size"));
        alias->Refresh();
        Require(image->HasUnstoredResults() && trapped(), Text("the alias took the results of the trapped image through guest memory"));
        RecordClear(context, recorder, alias, 0x43);
        alias->MarkDirty();
        Require(alias->HasUnstoredResults() && !image->HasUnstoredResults(), Text("the alias did not take over the results of the trapped image"));
        Require(trapped(), Text("the read trap went away while the alias holds the results it guards"));
        if (partial) {
            alias->SetCached(true);
            image->Refresh();
            Require(alias->HasUnstoredResults(), Text("the image took the results of the larger alias through guest memory"));
            RecordClear(context, recorder, image, 0x65);
            image->MarkDirty();
            Require(image->HasUnstoredResults() && alias->HasUnstoredResults(), Text("the image did not take back only the first block of the larger alias"));
            Require(StorageTexture::DiscardPendingInside(address + Unit, Unit) == 1 && !alias->HasUnstoredResults(), Text("the block left to the larger alias was not discarded"));
            Require(image->HasUnstoredResults() && trapped(), Text("the read trap went away with the block left to the larger alias"));
            Require(StorageTexture::FlushPending(resource.baseAddress, 4096, nullptr, "memory access", PublishScope::None), Text("a read of the trapped pages did not store the image"));
            recorder.Sync();
            Require(!trapped(), Text("a read trap stayed after the image that took part of it was stored"));
            Require(holds(0x65), Text("the results of the image were not stored"));
            return true;
        }
        if (end == ResultsEnd::AliasStoreFailure) {
            StorageTexture::SetStoreFailureForTest(true);
            bool failed = false;
            try {
                static_cast<void>(StorageTexture::FlushPending(resource.baseAddress, 4096, nullptr, "memory access", PublishScope::None));
            } catch (const std::runtime_error&) {
                failed = true;
            }
            StorageTexture::SetStoreFailureForTest(false);
            Require(failed && alias->HasUnstoredResults(), Text("the failed store did not leave the results of the alias pending"));
            Require(trapped(), Text("the read trap went away after a failed store of the alias that took it"));
        }
        if (taller) {
            StorageTexture::NoteFlip();
            RecordClear(context, recorder, alias, 0x43);
            alias->MarkDirty();
            label();
        }
        if (end != ResultsEnd::AliasDiscard) {
            Require(taller || StorageTexture::FlushPending(resource.baseAddress, 4096, nullptr, "memory access", PublishScope::None), Text("a read of the trapped pages did not store the alias"));
            recorder.Sync();
            Require(!trapped(), Text(taller ? "the label after a refused import did not store the larger alias that took the read trap" : "a read trap stayed after the alias that took it was stored"));
            Require(holds(0x43) && !alias->HasUnstoredResults(), Text("the results of the alias were not stored"));
            if (taller) Require(static_cast<std::size_t>(std::count(block.Data() + Unit, block.Data() + HalfBytes, std::uint8_t{0x43})) >= TexelBytes, Text("the added block of the larger alias was not stored"));
        } else {
            Require(StorageTexture::DiscardPendingInside(resource.baseAddress, bytes) == 1 && !alias->HasUnstoredResults(), Text("the results of the alias were not discarded"));
            Require(!trapped(), Text("a read trap stayed after the results of the alias that took it were discarded"));
        }
        const auto* import = joined();
        Require(import != nullptr && import->base <= address && import->base + import->bytes >= address + BlockBytes, Text("the import was refused after the read trap an alias took was released"));
        return true;
    }
    if (end != ResultsEnd::LabelStore) {
        const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> covered{{{resource.baseAddress, resource.baseAddress + bytes}}};
        const auto discarded = keyed ? StorageTexture::ClearByKeysFill(resource.dccAddress, keyBytes, 0x00) : end == ResultsEnd::FillDiscard ? StorageTexture::DiscardPendingInside(resource.baseAddress, bytes) : StorageTexture::DiscardPendingCovered(covered, nullptr);
        Require(discarded == 1 && !image->HasUnstoredResults(), Text("the results of the trapped image were not discarded"));
        for (unsigned frame = 0; frame < 2 && joined() == nullptr; ++frame) label();
        Require(!trapped(), Text("a read trap stayed after the results it guards were discarded"));
        const auto* import = joined();
        Require(import != nullptr && import->base <= address && import->base + import->bytes >= address + BlockBytes, Text("the import was refused after the results of the trapped image were discarded"));
        return true;
    }
    if (unrelatedMap) block.AddRun(RunsOffset + 2 * Unit);
    if (refusedAgain) {
        for (unsigned attempt = 0; attempt < 4; ++attempt) Require(joined() == nullptr, Text("an import over a trapped image was made"));
    }
    label();
    Require(!trapped(), Text(unrelatedMap ? "the label after a refused import kept the trap that refused it, once memory away from the run was mapped" : "the label after a refused import kept the trap that refused it"));
    recorder.Sync();
    Require(holds(0x21), Text("the label after a refused import did not store the trapped image"));
    const auto* import = joined();
    Require(import != nullptr && import->base <= address && import->base + import->bytes >= address + BlockBytes, Text("the import was refused again after the label"));
    return true;
}

bool Run(AgcDriver::VulkanDevice& device, bool mapTime) {
    auto context = device.graphicsContext();
    if (context.hostImportAlignment == 0) {
        std::puts("skipped, host imports are unavailable");
        return false;
    }
    GuestBlock block;
    const auto address = block.Address();
    if (HostImportFor(context, address, HalfBytes) == nullptr || !Memory::Watched(address, HalfBytes)) {
        std::puts("skipped, host imports are unavailable: the test block is not imported and watched");
        return false;
    }
    if (!ReadTrappableHostImportCovers(context, address, HalfBytes, 4096)) {
        std::puts("skipped, read traps are unavailable: this driver keeps label read traps off host pointer imports");
        return false;
    }
    Memory::CollectWritesUncached(address, HalfBytes);
    TextureDetiler detiler(context);
    context.detiler = &detiler;
    Recorder recorder(context);
    recorder.Activate();
    const auto resource = ImageResource(address + Unit, TextureTileMode::kStandard4KB);
    const auto bytes = static_cast<std::size_t>(DescribeSurface(resource).guestBytes);
    Require(bytes <= StorageTexture::SmallStoreBytes && bytes <= Unit, Text("the image is not a small storage image"));
    std::shared_ptr<StorageTexture> image;
    struct Cleanup {
        Recorder& recorder;
        std::shared_ptr<StorageTexture>& image;
        ~Cleanup() {
            std::lock_guard gpu(Memory::GpuMutex());
            recorder.Sync();
            if (image) image->Flush("import after label trap cleanup");
            recorder.Sync();
            image.reset();
        }
    } cleanup{recorder, image};
    std::lock_guard gpu(Memory::GpuMutex());
    image = StorageTexture::Create(context, detiler, resource, 0);
    image->Refresh();
    recorder.Sync();
    const auto write = [&](std::uint8_t value) {
        RecordClear(context, recorder, image, value);
        image->MarkDirty();
    };
    const auto label = [&] { StorageTexture::StoreReadbackBeforeLabel("readback before label", context.device); };
    const auto trapped = [&] { return Trapped(resource.baseAddress, bytes); };
    const auto joined = [&] { return HostImportJoinedFor(context, address + HalfBytes - Unit, 2 * Unit); };
    const auto holds = [&](std::uint8_t value) {
        const auto* first = block.Data() + (resource.baseAddress - address);
        return static_cast<std::size_t>(std::count(first, first + bytes, value)) >= TexelBytes;
    };

    write(0x21);
    label();
    Require(trapped(), Text("a label did not trap the reads of the pending image"));
    if (mapTime) {
        {
            GuestBufferMemory build(context);
            build.UploadPrepare(false);
            build.UploadFinish(false);
        }
        block.AddUpper();
        const auto generation = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
        if (!device.ImportGuestMemory(block.Upper(), generation, false)) Require(device.ImportGuestMemory(block.Upper(), generation, true), Text("the map-time import pass refused"));
        const auto refused = HostImportsRefusedOverReadTraps();
        Require(std::any_of(refused.begin(), refused.end(), [&](const auto& run) { return run.first <= address && run.first + run.second >= address + BlockBytes; }), Text("an import refused at map time was not remembered for the next label"));
        label();
        Require(!trapped(), Text("the label after an import refused at map time kept the trap that refused it"));
        recorder.Sync();
        Require(holds(0x21), Text("the label after an import refused at map time did not store the trapped image"));
        const auto* import = joined();
        Require(import != nullptr && import->base <= address && import->base + import->bytes >= address + BlockBytes, Text("the import refused at map time was refused again after the label"));
        return true;
    }
    block.AddUpper();
    Require(joined() == nullptr, Text("an import over a trapped image was made"));
    for (unsigned frame = 0; frame < FramesRemembered; ++frame) NoteHostImportFrame();
    label();
    Require(trapped(), Text("a label stored an image for an import nothing asked for any more"));

    Require(joined() == nullptr, Text("a second import over a trapped image was made"));
    block.RemoveUpper();
    label();
    Require(trapped(), Text("a label stored an image for an import of memory that was unmapped"));
    Require(HostImportFor(context, address, HalfBytes) != nullptr, Text("the image's own import was lost with the memory next to it"));
    block.AddUpper();

    Require(joined() == nullptr, Text("a third import over a trapped image was made"));
    label();
    Require(!trapped(), Text("the label after a refused import kept the trap that refused it"));
    recorder.Sync();
    Require(holds(0x21), Text("the label after a refused import did not store the trapped image"));
    write(0x43);
    label();
    Require(!trapped(), Text("a label trapped the image again before the refused import was made"));
    const auto* import = joined();
    Require(import != nullptr && import->base <= address && import->base + import->bytes >= address + BlockBytes, Text("the import was refused again after the label"));
    recorder.Sync();
    Require(holds(0x43), Text("the second label did not store the image"));

    write(0x65);
    label();
    Require(trapped(), Text("a label did not trap the image once its import was made"));
    Require(joined() != nullptr, Text("the import was lost to the new trap"));
    Require(StorageTexture::FlushPending(resource.baseAddress, bytes, nullptr, "memory access", PublishScope::None), Text("storing the trapped image stored nothing"));
    recorder.Sync();
    Require(!trapped() && holds(0x65), Text("storing the trapped image did not publish it"));

    const auto runAt = [&](unsigned run) { return address + RunsOffset + 2 * run * Unit; };
    struct RunTraps {
        decltype(runAt)& at;
        unsigned held = 0;
        ~RunTraps() {
            for (unsigned run = 0; run < held; ++run) GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(static_cast<std::uintptr_t>(at(run)), TexelBytes);
        }
    } runTraps{runAt};
    for (; runTraps.held <= RunsRemembered; ++runTraps.held) Require(GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(static_cast<std::uintptr_t>(runAt(runTraps.held)), TexelBytes), Text("cannot trap the reads of a run"));
    for (unsigned run = 0; run <= RunsRemembered; ++run) block.AddRun(runAt(run) - address);
    for (unsigned run = RunsRemembered + 1; run-- > 0;) Require(HostImportFor(context, runAt(run), Unit) == nullptr, Text("an import over a trapped run was made"));
    const auto refused = HostImportsRefusedOverReadTraps();
    const auto remembered = [&](unsigned run) { return std::find(refused.begin(), refused.end(), std::pair<std::uint64_t, std::uint64_t>{runAt(run), Unit}) != refused.end(); };
    Require(refused.size() == RunsRemembered, Text("the refused runs over read traps were not all remembered"));
    Require(remembered(0), Text("the newest refused run was forgotten when the runs were refused in one frame"));
    Require(!remembered(RunsRemembered), Text("the oldest refused run was kept over the newest one"));
    return true;
}

}

int main(int argc, char** argv) {
    try {
        if (std::getenv("APS5_NO_LABEL_READ_TRAP") != nullptr) {
            std::puts("skipped, read traps are unavailable: APS5_NO_LABEL_READ_TRAP is set");
            return VulkanTestSkipped;
        }
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const std::string mode = argc > 1 ? argv[1] : "";
#ifdef _WIN32
        if (mode == "--first-use") {
            if (!RunFirstUse(*device)) return VulkanTestSkipped;
            std::puts("import after label trap first use tests passed");
            return 0;
        }
#endif
        if (mode == "--label-after-refusal" || mode == "--label-after-unrelated-map" || mode == "--label-after-refused-tries") {
            if (!RunLabelAfterRefusal(*device, mode == "--label-after-unrelated-map", mode == "--label-after-refused-tries")) return VulkanTestSkipped;
            std::puts("import after label trap label tests passed");
            return 0;
        }
        const std::array<std::pair<const char*, ResultsEnd>, 8> ends{{{"--discard-by-fill", ResultsEnd::FillDiscard}, {"--discard-by-cover", ResultsEnd::CoveredDiscard}, {"--discard-by-keys-fill", ResultsEnd::KeysFill}, {"--alias-store", ResultsEnd::AliasStore}, {"--alias-discard", ResultsEnd::AliasDiscard}, {"--alias-store-failure", ResultsEnd::AliasStoreFailure}, {"--taller-alias-label", ResultsEnd::TallerAliasLabel}, {"--partial-hand-over", ResultsEnd::PartialHandOver}}};
        if (const auto found = std::find_if(ends.begin(), ends.end(), [&](const auto& entry) { return mode == entry.first; }); found != ends.end()) {
            const auto end = found->second;
#ifdef _WIN32
            if (end == ResultsEnd::KeysFill) _putenv_s("APS5_KEYS_FILL_CLEAR", "1");
#else
            if (end == ResultsEnd::KeysFill) setenv("APS5_KEYS_FILL_CLEAR", "1", 1);
#endif
            if (!RunLabelAfterRefusal(*device, false, false, end)) return VulkanTestSkipped;
            std::puts("import after label trap discard tests passed");
            return 0;
        }
        const std::array<std::pair<const char*, SharedTrap>, 4> shared{{{"--split-hand-over", SharedTrap::SplitHandOver}, {"--cleared-keys-hand-over", SharedTrap::ClearedKeys}, {"--shared-idle-store", SharedTrap::IdleStore}, {"--recorded-store", SharedTrap::RecordedStore}}};
        if (const auto found = std::find_if(shared.begin(), shared.end(), [&](const auto& entry) { return mode == entry.first; }); found != shared.end()) {
            if (!RunSharedTrap(*device, found->second)) return VulkanTestSkipped;
            std::puts("import after label trap shared trap tests passed");
            return 0;
        }
        if (mode == "--merge") {
            if (!MergeAfterLabel(*device)) return VulkanTestSkipped;
            std::puts("merge after label trap tests passed");
            return 0;
        }
        if (!Run(*device, mode == "--map-time")) return VulkanTestSkipped;
        std::puts("import after label trap tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
