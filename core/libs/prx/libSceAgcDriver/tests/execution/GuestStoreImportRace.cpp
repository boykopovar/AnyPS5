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
#include <utility>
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

void KeepsUnwrittenPagesUnwritten(const Context& context) {
    constexpr std::size_t Tracked = 65536;
    constexpr std::size_t Written = 5 * Tracked;
    constexpr std::size_t Later = 9 * Tracked;
    DirectMemory direct(1);
    const auto address = reinterpret_cast<std::uint64_t>(direct.memory);
    std::memset(direct.memory, 7, BlockBytes);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto collected = AgcDriver::GuestMemory::CollectWritesUncached(address, BlockBytes);
    Require(AgcDriver::GuestMemory::Watched(address, BlockBytes), "direct memory is outside the write watch");
    direct.memory[Written] = 8;
    const auto* import = HostImportFor(context, address, 16);
    Require(import != nullptr && import->alias != nullptr, "the import did not share the direct memory");
    AgcDriver::GuestMemory::CollectWritesUncached(address, BlockBytes);
    std::size_t wrong = 0;
    for (std::size_t at = 0; at < BlockBytes; at += Tracked) wrong += AgcDriver::GuestMemory::WrittenSince(address + at, Tracked, collected) != (at == Written);
    if (wrong != 0) std::printf("%zu of %zu pieces of 64 KiB are reported wrongly after the import shared them\n", wrong, BlockBytes / Tracked);
    Require(wrong == 0, "an import that shares direct memory changed which parts of it count as written by the CPU");
    const auto shared = AgcDriver::GuestMemory::CollectWritesUncached(address, BlockBytes);
    MEMORY_BASIC_INFORMATION later{};
    Require(VirtualQuery(direct.memory + Later, &later, sizeof(later)) == sizeof(later) && later.Protect == PAGE_READONLY, "the import left a page open that nobody had written");
    direct.memory[Later] = 9;
    AgcDriver::GuestMemory::CollectWritesUncached(address, BlockBytes);
    Require(AgcDriver::GuestMemory::WrittenSince(address + Later, Tracked, shared), "a guest store into shared direct memory was not reported");
    ClearHostImports(context.device);
}

constexpr std::uintptr_t Stored = 12288;
std::atomic<std::uintptr_t> guardedPage{0};
std::atomic<bool> queryBegun{false}, queryEnded{false}, accessesCame{false};

bool StoredPartIsGuarded(std::uintptr_t page) {
    MEMORY_BASIC_INFORMATION part{};
    return VirtualQuery(reinterpret_cast<const void*>(page + Stored), &part, sizeof(part)) == sizeof(part) && (part.Protect & PAGE_GUARD) != 0;
}

template<typename TCondition>
bool AwaitFor(std::chrono::milliseconds time, TCondition condition) {
    for (const auto limit = std::chrono::steady_clock::now() + time; !condition(); std::this_thread::yield()) {
        if (std::chrono::steady_clock::now() >= limit) return false;
    }
    return true;
}

void HoldAtGuardedPage(std::uintptr_t page) {
    if (guardedPage.load(std::memory_order_acquire) != 0 || !StoredPartIsGuarded(page)) return;
    guardedPage.store(page, std::memory_order_release);
    accessesCame.store(AwaitFor(std::chrono::seconds(10), [&] { return queryBegun.load(std::memory_order_acquire) && !StoredPartIsGuarded(page); }), std::memory_order_release);
    AwaitFor(std::chrono::milliseconds(50), [] { return queryEnded.load(std::memory_order_acquire); });
}

void AccessesWaitForTheImport(const Context& context) {
    constexpr std::size_t Tracked = 65536;
    DirectMemory direct(1);
    const auto address = reinterpret_cast<std::uint64_t>(direct.memory);
    std::memset(direct.memory, 7, BlockBytes);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto collected = AgcDriver::GuestMemory::CollectWritesUncached(address, BlockBytes);
    std::atomic<bool> imported{false};
    bool whole = false;
    const auto awaitGuard = [&] {
        while (guardedPage.load(std::memory_order_acquire) == 0 && !imported.load(std::memory_order_acquire)) std::this_thread::yield();
        return guardedPage.load(std::memory_order_acquire);
    };
    std::thread query([&] {
        if (awaitGuard() == 0) return;
        queryBegun.store(true, std::memory_order_release);
        GuestAllocations::GuestAllocationsInvalidate_nid_postfix(static_cast<std::uintptr_t>(address), BlockBytes);
        const auto ranges = AgcDriver::GuestMemory::CommittedRanges(address, BlockBytes);
        whole = ranges.size() == 1 && ranges.front() == std::pair{address, address + BlockBytes};
        queryEnded.store(true, std::memory_order_release);
    });
    std::thread store([&] {
        if (const auto page = awaitGuard(); page != 0) *reinterpret_cast<volatile std::uint8_t*>(page + Stored) = 9;
    });
    GuestArena::GuestArenaSetArmHook_nid_no_patch(HoldAtGuardedPage);
    const auto* import = HostImportFor(context, address, 16);
    GuestArena::GuestArenaSetArmHook_nid_no_patch(nullptr);
    imported.store(true, std::memory_order_release);
    query.join();
    store.join();
    Require(import != nullptr && import->alias != nullptr, "the import did not share the direct memory beside other accesses");
    const auto page = guardedPage.load(std::memory_order_acquire);
    Require(page != 0, "the import kept no page unwritten");
    Require(accessesCame.load(std::memory_order_acquire), "the query and the store did not begin while the import held a guarded page");
    Require(whole, "guest memory was missing for a query while an import shared its pages");
    AgcDriver::GuestMemory::CollectWritesUncached(address, BlockBytes);
    std::size_t wrong = 0;
    for (std::size_t at = 0; at < BlockBytes; at += Tracked) wrong += AgcDriver::GuestMemory::WrittenSince(address + at, Tracked, collected) != (at == (page - address) / Tracked * Tracked);
    Require(*reinterpret_cast<const std::uint8_t*>(page + Stored) == 9 && wrong == 0, "a guest store into a page that an import was sharing was not reported alone");
    ClearHostImports(context.device);
}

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

    KeepsUnwrittenPagesUnwritten(context);
    AccessesWaitForTheImport(context);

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
