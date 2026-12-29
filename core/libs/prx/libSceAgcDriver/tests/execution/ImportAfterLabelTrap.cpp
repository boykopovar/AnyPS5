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
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <mutex>
#include <span>
#include <string>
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

GuestTextureResource ImageResource(std::uint64_t address, TextureTileMode tileMode) {
    GuestTextureResource resource{};
    resource.baseAddress = address;
    resource.width = Side;
    resource.height = Side;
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
    const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    context.Function<PFN_vkCmdClearColorImage>("vkCmdClearColorImage")(commands, image->Image(), VK_IMAGE_LAYOUT_GENERAL, &color, 1, &range);
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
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

bool RunLabelAfterRefusal(AgcDriver::VulkanDevice& device, bool unrelatedMap, bool refusedAgain) {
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
    const auto labelAt = address + RunsOffset;
    std::uint32_t stamp = 0;
    const auto label = [&] {
        const auto value = ++stamp;
        static_cast<void>(device.WriteLabelOnGpu(labelAt, std::as_bytes(std::span(&value, 1)), value, 0, false));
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
