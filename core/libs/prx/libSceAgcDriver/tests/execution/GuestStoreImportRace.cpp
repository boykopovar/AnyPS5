#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

#ifdef _WIN32
namespace {

using namespace AgcDriver::Graphics;
constexpr std::size_t BlockBytes = std::size_t{2} << 20u;
constexpr std::size_t RacedBlocks = 8;
constexpr std::size_t Page = 4096;
constexpr std::size_t PagesPerBlock = BlockBytes / Page;
constexpr std::size_t Middle = 2048;
constexpr std::size_t ImportsPerBlock = 16;
constexpr auto Deadline = std::chrono::seconds(20);

struct DirectMemory {
    explicit DirectMemory(std::size_t blocks) : blocks(blocks) {
        memory = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(blocks * BlockBytes, BlockBytes));
        Require(memory != nullptr, "guest arena allocation failed");
        section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, static_cast<DWORD>(blocks * BlockBytes), nullptr);
        Require(section != nullptr, "cannot create the direct memory section");
        for (std::size_t block = 0; block < blocks; ++block) {
            GuestArena::GuestArenaMapDirect_nid_postfix(memory + block * BlockBytes, BlockBytes, section, block * BlockBytes, PAGE_READWRITE);
            GuestAllocations::Mutation().Add(memory + block * BlockBytes, BlockBytes, true, true, true);
            ++registered;
        }
    }

    ~DirectMemory() {
        for (std::size_t block = 0; block < registered; ++block) GuestAllocations::Mutation().Remove(memory + block * BlockBytes);
        GuestArena::GuestArenaReset_nid_postfix(memory, blocks * BlockBytes);
        GuestArena::GuestArenaRelease_nid_postfix(memory, blocks * BlockBytes);
        GuestArena::GuestArenaForgetSection_nid_postfix(section);
        CloseHandle(section);
    }

    DirectMemory(const DirectMemory&) = delete;
    DirectMemory& operator=(const DirectMemory&) = delete;

    std::size_t blocks;
    std::uint8_t* memory = nullptr;
    HANDLE section = nullptr;
    std::size_t registered = 0;
};

struct GuestStores {
    void Pass(std::uint8_t* block) {
        for (std::size_t page = 0; page < PagesPerBlock; ++page) {
            volatile std::uint8_t* bytes = block + page * Page;
            if (bytes[0] != last[page]) ++lost;
            if (bytes[Middle] != last[page]) ++lostMiddle;
            last[page] = static_cast<std::uint8_t>(last[page] + 1u);
            bytes[0] = last[page];
            bytes[Middle] = last[page];
        }
        passes.fetch_add(1, std::memory_order_release);
    }

    std::vector<std::uint8_t> last = std::vector<std::uint8_t>(PagesPerBlock, 0);
    std::atomic<std::uint64_t> passes{0};
    std::uint64_t lost = 0;
    std::uint64_t lostMiddle = 0;
};

int Run() {
    setbuf(stdout, nullptr);
    const auto device = OpenVulkanTestDevice();
    if (!device) return VulkanTestSkipped;
    const auto context = device->graphicsContext();
    if (context.hostImportAlignment == 0 || !context.hostPointerImport) {
        std::puts("host-pointer imports are unavailable on this device");
        return VulkanTestSkipped;
    }
    struct Clear {
        VkDevice device;
        ~Clear() { ClearHostImports(device); }
    } clear{context.device};

    {
        DirectMemory fresh(1);
        const auto first = reinterpret_cast<std::uint64_t>(fresh.memory);
        GuestAllocations::Mapped mapped;
        for (const auto& range : GuestAllocations::GuestAllocationsAcquire_nid_postfix()) {
            if (range->address == first) mapped.push_back(range);
        }
        Require(mapped.size() == 1, "the first block is not registered");
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            Require(device->ImportGuestMemory(mapped, GuestAllocations::GuestAllocationsGeneration_nid_postfix(), true), "the map-time import was refused");
        }
        const auto* atMap = HostImportFor(context, first, 16);
        Require(atMap != nullptr, "a block imported at its mapping has no import");
        if (atMap->alias != nullptr) std::printf("the map-time import was replaced by an aliased import of 0x%llx+0x%llx\n", static_cast<unsigned long long>(atMap->base), static_cast<unsigned long long>(atMap->bytes));
        Require(atMap->alias == nullptr, "a block imported at its mapping did not stay private");
        ClearHostImports(context.device);
    }
    DirectMemory direct(RacedBlocks);
    const Clear clearBeforeUnmapping{context.device};
    std::uint64_t lost = 0;
    std::uint64_t lostMiddle = 0;
    std::uint64_t passes = 0;
    std::size_t made = 0;
    std::size_t refused = 0;
    const auto until = std::chrono::steady_clock::now() + Deadline;
    for (std::size_t block = 0; block < RacedBlocks; ++block) {
        auto* memory = direct.memory + block * BlockBytes;
        const auto address = reinterpret_cast<std::uint64_t>(memory);
        GuestStores stores;
        std::atomic<bool> stop{false};
        std::thread guest([&] {
            while (!stop.load(std::memory_order_acquire)) stores.Pass(memory);
        });
        const auto passed = [&](std::uint64_t count) {
            while (stores.passes.load(std::memory_order_acquire) < count && std::chrono::steady_clock::now() < until) std::this_thread::yield();
        };
        passed(2);
        std::size_t imports = 0;
        bool aliased = true;
        while (imports < ImportsPerBlock && std::chrono::steady_clock::now() < until) {
            const auto* import = HostImportFor(context, address, 16);
            if (import == nullptr) {
                ++refused;
                std::this_thread::yield();
                continue;
            }
            aliased = aliased && import->alias != nullptr;
            ++imports;
            ClearHostImports(context.device);
            passed(stores.passes.load(std::memory_order_acquire) + 1);
        }
        stop.store(true, std::memory_order_release);
        guest.join();
        stores.Pass(memory);
        made += imports;
        lost += stores.lost;
        lostMiddle += stores.lostMiddle;
        passes += stores.passes.load(std::memory_order_relaxed);
        if (!aliased) std::printf("block %zu was imported without an alias\n", block);
    }
    std::printf("%zu imports made and %zu refused during %llu passes of guest stores; stores lost at byte 0: %llu, at byte %zu: %llu\n", made, refused, static_cast<unsigned long long>(passes), static_cast<unsigned long long>(lost), Middle, static_cast<unsigned long long>(lostMiddle));
    Require(lostMiddle == 0, "a guest store away from byte 0 of its page was lost");
    Require(lost == 0, "a guest store to byte 0 of a page was lost to a host-pointer import");
    Require(made == RacedBlocks * ImportsPerBlock, "the blocks were imported too rarely while the guest stores ran");
    std::puts("guest stores raced against host-pointer imports of the same direct memory lost nothing");
    return 0;
}

}
#endif

int main() {
#ifdef _WIN32
    try {
        return Run();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
#else
    std::puts("skipped: only Windows drivers were measured to write host-pointer imports back");
    return VulkanTestSkipped;
#endif
}
