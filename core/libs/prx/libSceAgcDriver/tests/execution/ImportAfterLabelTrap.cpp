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
#include <string>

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

std::string Text(const char* what) {
    return std::string("import after label trap: ") + what;
}

#ifdef __linux__
class SharedFixtureBacking {
public:
    SharedFixtureBacking() {
        descriptor = memfd_create("anyps5-import-after-label-trap", MFD_CLOEXEC | MFD_ALLOW_SEALING);
        Require(descriptor >= 0, Text("cannot allocate the shared backing"));
        if (ftruncate(descriptor, BlockBytes + Unit) != 0 || fcntl(descriptor, F_ADD_SEALS, F_SEAL_SHRINK) != 0) {
            close(descriptor);
            Require(false, Text("cannot size and seal the shared backing"));
        }
        void* mapped = mmap(nullptr, BlockBytes + Unit, PROT_READ | PROT_WRITE, MAP_SHARED, descriptor, 0);
        if (mapped == MAP_FAILED) {
            close(descriptor);
            Require(false, Text("cannot map the shared backing"));
        }
        const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
        const auto aligned = (begin + Unit - 1) & ~std::uintptr_t{Unit - 1};
        offset = aligned - begin;
        if (offset != 0) munmap(mapped, offset);
        munmap(reinterpret_cast<void*>(aligned + BlockBytes), Unit - offset);
        block = reinterpret_cast<std::uint8_t*>(aligned);
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, BlockBytes);
        current = this;
        GuestArena::GuestArenaSetSharedBacking_nid_postfix(resolve);
    }

    ~SharedFixtureBacking() {
        GuestArena::GuestArenaSetSharedBacking_nid_postfix(nullptr);
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, BlockBytes);
        munmap(block, BlockBytes);
        close(descriptor);
    }
    SharedFixtureBacking(const SharedFixtureBacking&) = delete;
    SharedFixtureBacking& operator=(const SharedFixtureBacking&) = delete;
    std::uint8_t* Data() const { return block; }

private:
    static bool resolve(std::uintptr_t address, std::size_t bytes, int* file, std::uint64_t* fileOffset) {
        const auto begin = reinterpret_cast<std::uintptr_t>(current->block);
        if (address < begin || address - begin >= BlockBytes || bytes > BlockBytes - (address - begin)) return false;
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
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(BlockBytes, Unit));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, BlockBytes, PAGE_READWRITE, BlockBytes);
#elif defined(__linux__)
        block = backing.Data();
#else
        void* mapped = mmap(nullptr, BlockBytes + Unit, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + Unit - 1) & ~std::uintptr_t{Unit - 1};
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned != begin + Unit) munmap(reinterpret_cast<void*>(aligned + BlockBytes), begin + Unit - aligned);
            block = reinterpret_cast<std::uint8_t*>(aligned);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, BlockBytes);
        }
#endif
        Require(block != nullptr, Text("cannot allocate the guest block"));
        std::memset(block, Untouched, BlockBytes);
        GuestAllocations::Mutation().Add(block, HalfBytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
        RemoveUpper();
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(block, BlockBytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, BlockBytes);
#elif !defined(__linux__)
        munmap(block, BlockBytes);
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, BlockBytes);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    void AddUpper() {
        GuestAllocations::Mutation().Add(block + HalfBytes, HalfBytes, true, true, true);
        upper = true;
    }

    void RemoveUpper() {
        if (upper) GuestAllocations::Mutation().Remove(block + HalfBytes);
        upper = false;
    }

    std::uint8_t* Data() const { return block; }
    std::uint64_t Address() const { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(block)); }

private:
    std::uint8_t* block = nullptr;
    bool upper = false;
#ifdef __linux__
    SharedFixtureBacking backing;
#endif
};

bool Trapped(std::uint64_t address, std::size_t bytes) {
    bool found = false;
    GuestWriteWatch::GuestWriteWatchReadTraps_nid_postfix(static_cast<std::uintptr_t>(address), bytes, +[](void* context, std::uintptr_t, std::uintptr_t) { *static_cast<bool*>(context) = true; }, &found);
    return found;
}

bool Run(AgcDriver::VulkanDevice& device) {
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
    GuestTextureResource resource{};
    resource.baseAddress = address + Unit;
    resource.width = Side;
    resource.height = Side;
    resource.mipCount = 1;
    resource.tileMode = TextureTileMode::kStandard4KB;
    resource.dimension = TextureDimension::k2D;
    resource.format = 56;
    resource.dstSelX = 4;
    resource.dstSelY = 5;
    resource.dstSelZ = 6;
    resource.dstSelW = 7;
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
    const auto trapped = [&] { return Trapped(resource.baseAddress, bytes); };
    const auto joined = [&] { return HostImportJoinedFor(context, address + HalfBytes - Unit, 2 * Unit); };
    const auto holds = [&](std::uint8_t value) {
        const auto* first = block.Data() + (resource.baseAddress - address);
        return static_cast<std::size_t>(std::count(first, first + bytes, value)) >= TexelBytes;
    };

    write(0x21);
    label();
    Require(trapped(), Text("a label did not trap the reads of the pending image"));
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
    return true;
}

}

int main() {
    try {
        if (std::getenv("APS5_NO_LABEL_READ_TRAP") != nullptr) {
            std::puts("skipped, read traps are unavailable: APS5_NO_LABEL_READ_TRAP is set");
            return VulkanTestSkipped;
        }
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (!Run(*device)) return VulkanTestSkipped;
        std::puts("import after label trap tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
