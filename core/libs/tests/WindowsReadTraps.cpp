#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include <windows.h>

using namespace GuestWriteWatch;

namespace {

constexpr std::size_t Page = 4096;
constexpr std::size_t Block = 65536;
constexpr std::uint8_t Stored = 0xab;

std::atomic<unsigned> resolved{0};

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void Resolve(std::uintptr_t begin, std::uintptr_t end) {
    std::memset(reinterpret_cast<void*>(begin), Stored, end - begin);
    resolved.fetch_add(1, std::memory_order_acq_rel);
}

DWORD Protection(const void* page) {
    MEMORY_BASIC_INFORMATION memory{};
    Require(VirtualQuery(page, &memory, sizeof(memory)) == sizeof(memory), "cannot query the page");
    return memory.State == MEM_COMMIT ? memory.Protect : 0;
}

struct Region {
    explicit Region(std::size_t bytes, DWORD protection = PAGE_READWRITE) : bytes(bytes) {
        base = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, Block));
        Require(base != nullptr, "cannot reserve guest memory");
        GuestArena::GuestArenaCommit_nid_postfix(base, bytes, PAGE_READWRITE, bytes);
        std::memset(base, 0x11, bytes);
        if (protection != PAGE_READWRITE) {
            DWORD previous = 0;
            Require(VirtualProtect(base, bytes, protection, &previous) != 0, "cannot protect the region");
        }
    }

    ~Region() {
        if (base == nullptr) return;
        GuestArena::GuestArenaReset_nid_postfix(base, bytes);
        GuestArena::GuestArenaRelease_nid_postfix(base, bytes);
    }

    std::uintptr_t Address(std::size_t page = 0) const {
        return reinterpret_cast<std::uintptr_t>(base) + page * Page;
    }

    std::uint8_t ReadFromThread(std::size_t offset) const {
        std::uint8_t value = 0;
        std::thread reader([&] { value = static_cast<volatile std::uint8_t*>(base)[offset]; });
        reader.join();
        return value;
    }

    std::size_t bytes;
    std::uint8_t* base = nullptr;
};

void CheckTrap() {
    Region region(Block);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), 2 * Page), "a read-write range was not trapped");
    Require(Protection(region.base) == PAGE_NOACCESS && Protection(region.base + Page) == PAGE_NOACCESS, "a trapped page stayed accessible");
    Require(Protection(region.base + 2 * Page) == PAGE_READWRITE, "a trap took a page outside its range");
    Require(region.ReadFromThread(Page + 5) == Stored, "a read of a trapped page did not see the resolver's store");
    Require(resolved.load() == 1, "the resolver did not run exactly once");
    Require(Protection(region.base) == PAGE_READWRITE && Protection(region.base + Page) == PAGE_READWRITE, "a resolved trap did not give back its pages");
    Require(region.base[0] == Stored, "the resolver did not store the whole range");
    region.base[0] = 0x22;
    Require(region.base[0] == 0x22, "a resolved page is not writable");
}

void CheckRelease() {
    Region region(Block);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), Page), "a read-write page was not trapped");
    GuestWriteWatchReleaseReads_nid_postfix(region.Address(), Page);
    Require(Protection(region.base) == PAGE_READWRITE, "a released trap kept its page");
    Require(region.base[3] == 0x11 && resolved.load() == 0, "releasing a trap ran the resolver");
}

void CheckHostWrite() {
    Region region(Block);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), Page), "a read-write page was not trapped");
    GuestWriteWatchBeginHostWrite_nid_postfix(region.base, 16);
    Require(resolved.load() == 1 && Protection(region.base) == PAGE_READWRITE, "a host write over a trapped page did not resolve it first");
    region.base[0] = 0x33;
    Require(!GuestWriteWatchTrapReads_nid_postfix(region.Address(), Page), "a page under a host write was trapped");
    GuestWriteWatchEndHostWrite_nid_postfix(region.base, 16);
    Require(region.base[0] == 0x33, "the host write was lost");
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), Page), "a page was not trapped after its host write ended");
    GuestWriteWatchReleaseReads_nid_postfix(region.Address(), Page);
}

void CheckArenaHostWrite() {
    Region region(Block);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), Page), "a read-write page was not trapped");
    {
        const GuestArena::HostWrite write(region.base, 16);
        Require(write.Open(), "a host write over read-write guest memory was refused");
        Require(resolved.load() == 1 && Protection(region.base) == PAGE_READWRITE, "an arena host write over a trapped page did not resolve it first");
        Require(!GuestWriteWatchTrapReads_nid_postfix(region.Address(), Page), "a page under an arena host write was trapped");
        region.base[0] = 0x44;
    }
    Require(region.base[0] == 0x44, "the arena host write was lost");
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), Page), "a page was not trapped after its arena host write ended");
    GuestWriteWatchReleaseReads_nid_postfix(region.Address(), Page);
}

void CheckUnknown() {
    Region region(Block, PAGE_READONLY);
    Require(!GuestWriteWatchTrapReads_nid_postfix(region.Address(), Page), "a read-only page was trapped");
    Require(Protection(region.base) == PAGE_READONLY, "a refused trap changed the page");
    auto* host = VirtualAlloc(nullptr, Page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Require(host != nullptr, "cannot allocate host memory");
    Require(!GuestWriteWatchTrapReads_nid_postfix(reinterpret_cast<std::uintptr_t>(host), Page), "memory outside the guest arena was trapped");
    Require(Protection(host) == PAGE_READWRITE, "a refused trap changed host memory");
    VirtualFree(host, 0, MEM_RELEASE);
}

void CheckReset() {
    Region region(Block);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(1), Page), "a read-write page was not trapped");
    GuestArena::GuestArenaReset_nid_postfix(region.base, region.bytes);
    Require(resolved.load() == 1, "resetting a trapped range did not resolve its trap first");
    GuestArena::GuestArenaRelease_nid_postfix(region.base, region.bytes);
    region.base = nullptr;
}

void CheckTrapped() {
    Region region(Block);
    std::size_t trapped = 0;
    const auto count = [&] {
        trapped = 0;
        GuestWriteWatchReadTraps_nid_postfix(region.Address(), region.bytes, +[](void* context, std::uintptr_t begin, std::uintptr_t end) { *static_cast<std::size_t*>(context) += end - begin; }, &trapped);
        return trapped;
    };
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(1), 2 * Page), "a read-write range was not trapped");
    Require(count() == 2 * Page, "the trapped range was not reported");
    Require(region.ReadFromThread(Page) == Stored, "a read of a trapped page did not see the resolver's store");
    Require(count() == 0, "a resolved range was still reported as trapped");
}

void CheckGeneration() {
    Region region(Block);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(1), Page), "a read-write page was not trapped");
    const auto held = GuestWriteWatchReadTrapGeneration_nid_postfix();
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(1), Page) && GuestWriteWatchReadTrapGeneration_nid_postfix() == held, "setting a held trap again changed the generation");
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(3), Page) && GuestWriteWatchReadTrapGeneration_nid_postfix() == held, "setting another trap changed the generation");
    GuestWriteWatchReleaseReads_nid_postfix(region.Address(3), Page);
    const auto released = GuestWriteWatchReadTrapGeneration_nid_postfix();
    Require(released != held, "releasing a trap kept the generation");
    Require(region.ReadFromThread(Page) == Stored, "a read of a trapped page did not see the resolver's store");
    Require(GuestWriteWatchReadTrapGeneration_nid_postfix() != released, "resolving a trap kept the generation");
}

void CheckUntrapped() {
    Region region(Block);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(1), Page), "a read-write page was not trapped");
    Require(!GuestWriteWatchBeginUntrappedAccess_nid_postfix(region.base, 2 * Page), "an untrapped access was granted over a trapped page");
    Require(resolved.load() == 0 && Protection(region.base + Page) == PAGE_NOACCESS, "a refused untrapped access resolved the trap");
    Require(GuestWriteWatchBeginUntrappedAccess_nid_postfix(region.base + 2 * Page, 2 * Page), "an untrapped access was refused over pages no trap covers");
    Require(!GuestWriteWatchTrapReads_nid_postfix(region.Address(3), Page), "a page under an untrapped access was trapped");
    GuestWriteWatchEndUntrappedAccess_nid_postfix(region.base + 2 * Page, 2 * Page);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(3), Page), "a page was not trapped after its untrapped access ended");
    GuestWriteWatchReleaseReads_nid_postfix(region.Address(3), Page);
    GuestWriteWatchReleaseReads_nid_postfix(region.Address(1), Page);
    Require(resolved.load() == 0, "untrapped accesses ran the resolver");
}

void CheckAlias() {
    const HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, static_cast<DWORD>(Block), nullptr);
    Require(section != nullptr, "cannot create the direct memory backing");
    auto* base = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(Block, Block));
    Require(base != nullptr, "cannot reserve guest memory");
    GuestArena::GuestArenaMapDirect_nid_postfix(base, Block, section, 0, PAGE_READWRITE);
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    std::uintptr_t start = 0;
    std::uintptr_t end = 0;
    Require(GuestArena::GuestArenaResidentSpan_nid_postfix(address, Block, &start, &end) && start == address && end == address + Block, "direct memory is not one resident run");
    std::memset(base, 0x11, Block);
    Require(GuestWriteWatchTrapReads_nid_postfix(address + Page, Page), "a resident read-write page was not trapped");
    const auto held = GuestWriteWatchReadTrapGeneration_nid_postfix();
    auto* alias = GuestArena::GuestArenaMapAlias_nid_postfix(address, Block);
    Require(alias != nullptr, "cannot alias the resident run");
    Require(GuestWriteWatchReadTrapGeneration_nid_postfix() != held, "an alias that demotes a resident run kept the generation of the trap in it");
    Require(base[Page] == 0x11 && resolved.load() == 0, "an alias that demotes a resident run resolved the trap in it");
    GuestArena::GuestArenaUnmapAlias_nid_postfix(alias);
    GuestArena::GuestArenaReset_nid_postfix(base, Block);
    GuestArena::GuestArenaRelease_nid_postfix(base, Block);
    GuestArena::GuestArenaForgetSection_nid_postfix(section);
    CloseHandle(section);
}

void CheckStore() {
    Region region(Block);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), 2 * Page), "a read-write range was not trapped");
    std::thread writer([&] { static_cast<volatile std::uint8_t*>(region.base)[Page + 5] = 0x5c; });
    writer.join();
    Require(resolved.load() == 1, "a store into a trapped page did not resolve the trap exactly once");
    Require(region.base[Page + 5] == 0x5c, "the resolver ran after the store into a trapped page and overwrote it");
    Require(region.base[0] == Stored && region.base[Page + 6] == Stored, "a store into a trapped page did not see the resolver's bytes around it");
    Require(Protection(region.base) == PAGE_READWRITE && Protection(region.base + Page) == PAGE_READWRITE, "a store into a trapped page did not give back its pages");
    Require(region.base[2 * Page] == 0x11 && Protection(region.base + 2 * Page) == PAGE_READWRITE, "resolving a trap changed the untrapped page next to it");
}

constexpr unsigned OnePageReaders = 8;
std::array<std::atomic<DWORD>, OnePageReaders> onePageThreads{};
std::atomic<bool> onePageStalled{false};

void ResolveOnePage(std::uintptr_t, std::uintptr_t) {
    const auto deadline = GetTickCount64() + 5000;
    for (auto& thread : onePageThreads) {
        while (!GuestWriteWatchAwaitsReadTrap_nid_postfix(thread.load(std::memory_order_acquire))) {
            if (GetTickCount64() > deadline) {
                onePageStalled.store(true, std::memory_order_release);
                break;
            }
            SwitchToThread();
        }
    }
    resolved.fetch_add(1, std::memory_order_acq_rel);
}

void CheckOnePage() {
    constexpr unsigned Rounds = 200;
    Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(&ResolveOnePage), "cannot set the read trap resolver");
    Region region(Block);
    for (unsigned round = 0; round < Rounds; ++round) {
        for (auto& thread : onePageThreads) thread.store(0, std::memory_order_release);
        Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), 2 * Page), "a read-write range was not trapped");
        std::atomic<bool> start{false};
        std::atomic<unsigned> early{0};
        std::vector<std::thread> readers;
        for (unsigned reader = 0; reader < OnePageReaders; ++reader) {
            readers.emplace_back([&, reader] {
                onePageThreads[reader].store(GetCurrentThreadId(), std::memory_order_release);
                while (!start.load()) std::this_thread::yield();
                static_cast<void>(static_cast<volatile std::uint8_t*>(region.base)[Page + reader]);
                if (resolved.load(std::memory_order_acquire) <= round) early.fetch_add(1);
            });
        }
        start.store(true);
        for (auto& reader : readers) reader.join();
        Require(!onePageStalled.load(), "not every reader of one trapped page waited for its trap while the resolver ran");
        Require(early.load() == 0, "a concurrent read of a trapped page went on before the resolver returned");
        Require(resolved.load() == round + 1, "concurrent reads of one trapped page did not resolve its trap exactly once");
    }
}

thread_local bool bypassing = false;

void CheckBypassOnly() {
    GuestWriteWatchSetReadTrapBypass_nid_postfix(+[] { return bypassing; });
    Region region(Block);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), 2 * Page), "a read-write range was not trapped");
    std::uint8_t seen = 0;
    std::thread reader([&] {
        bypassing = true;
        seen = static_cast<volatile std::uint8_t*>(region.base)[3];
    });
    reader.join();
    Require(seen == 0x11, "a read by a bypassing thread did not see the bytes under the trap");
    Require(resolved.load() == 0, "a read by a bypassing thread ran the resolver");
    Require(Protection(region.base) == PAGE_READWRITE, "a read by a bypassing thread did not open its page");
    Require(Protection(region.base + Page) == PAGE_NOACCESS, "a read by a bypassing thread opened a trapped page it did not read");
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> trapped;
    GuestWriteWatchReadTraps_nid_postfix(region.Address(), region.bytes, +[](void* context, std::uintptr_t begin, std::uintptr_t end) { static_cast<std::vector<std::pair<std::uintptr_t, std::uintptr_t>>*>(context)->emplace_back(begin, end); }, &trapped);
    Require(trapped.size() == 1 && trapped[0].first == region.Address(1) && trapped[0].second == region.Address(2), "a read by a bypassing thread did not leave exactly the page it did not read reported as trapped");
    Require(region.ReadFromThread(Page + 1) == Stored, "a read of the page a bypass left trapped did not see the resolver's store");
    Require(resolved.load() == 1, "the trap a bypass left on a page was not resolved exactly once");
    Require(Protection(region.base + Page) == PAGE_READWRITE, "a resolved trap did not give back the page a bypass left trapped");
}

void CheckRearm() {
    GuestWriteWatchSetReadTrapBypass_nid_postfix(+[] { return bypassing; });
    Region region(Block);
    constexpr std::size_t Trapped = 6;
    const auto require = [&](const std::array<DWORD, Trapped>& expected, const char* message) {
        for (std::size_t page = 0; page < Trapped; ++page) Require(Protection(region.base + page * Page) == expected[page], message);
    };
    constexpr std::array<DWORD, Trapped> closed{PAGE_NOACCESS, PAGE_NOACCESS, PAGE_NOACCESS, PAGE_NOACCESS, PAGE_NOACCESS, PAGE_NOACCESS};
    constexpr std::array<DWORD, Trapped> opened{PAGE_READWRITE, PAGE_READWRITE, PAGE_READWRITE, PAGE_NOACCESS, PAGE_READWRITE, PAGE_NOACCESS};
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), Trapped * Page), "a read-write range was not trapped");
    GuestWriteWatchRearmReadTraps_nid_postfix();
    require(closed, "closing the traps again with nothing open changed a trapped page");
    std::thread reader([&] {
        bypassing = true;
        for (const std::size_t page : {0, 1, 2, 4}) static_cast<void>(static_cast<volatile std::uint8_t*>(region.base)[page * Page + 3]);
    });
    reader.join();
    require(opened, "a bypassing thread did not open exactly the pages it read");
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), Trapped * Page), "setting a held trap again failed");
    require(opened, "setting a held trap again changed its pages");
    GuestWriteWatchRearmReadTraps_nid_postfix();
    require(closed, "the pages a bypass opened were not closed again");
    Require(Protection(region.base + Trapped * Page) == PAGE_READWRITE, "closing the traps again changed a page outside them");
    Require(resolved.load() == 0, "closing the traps again ran the resolver");
    Require(region.ReadFromThread(Page + 3) == Stored, "a read after the trap was closed again did not see the resolver's store");
    Require(resolved.load() == 1, "the trap was not resolved exactly once");
    GuestWriteWatchRearmReadTraps_nid_postfix();
    Require(Protection(region.base) == PAGE_READWRITE && Protection(region.base + 4 * Page) == PAGE_READWRITE, "closing the traps again closed a resolved trap");

    Region failing(Block);
    Require(GuestWriteWatchTrapReads_nid_postfix(failing.Address(), 2 * Page), "a read-write range was not trapped");
    std::thread opener([&] {
        bypassing = true;
        static_cast<void>(static_cast<volatile std::uint8_t*>(failing.base)[3]);
    });
    opener.join();
    Require(VirtualFree(failing.base, Page, MEM_DECOMMIT) != 0, "cannot decommit the opened page");
    const auto generation = GuestWriteWatchReadTrapGeneration_nid_postfix();
    GuestWriteWatchRearmReadTraps_nid_postfix();
    const bool bumped = GuestWriteWatchReadTrapGeneration_nid_postfix() != generation;
    const DWORD other = Protection(failing.base + Page);
    const bool held = GuestWriteWatchTrapReads_nid_postfix(failing.Address(), 2 * Page);
    Require(VirtualAlloc(failing.base, Page, MEM_COMMIT, PAGE_READWRITE) != nullptr, "cannot commit the page again");
    Require(bumped, "a failed close kept the generation");
    Require(other == PAGE_READWRITE, "a trap that could not be closed again kept its other page closed");
    Require(!held, "a trap that could not be closed again was still held");
}

std::vector<std::uintptr_t> Written(const Region& region, std::size_t pages) {
    std::vector<void*> written(pages);
    ULONG_PTR count = written.size();
    DWORD granularity = 0;
    Require(GetWriteWatch(0, region.base, pages * Page, written.data(), &count, &granularity) == 0, "cannot read the write watch");
    std::vector<std::uintptr_t> found;
    for (ULONG_PTR index = 0; index < count; ++index) found.push_back((reinterpret_cast<std::uintptr_t>(written[index]) - region.Address()) / Page);
    return found;
}

void CheckReleaseWatch() {
    Region region(Block);
    Require(ResetWriteWatch(region.base, region.bytes) == 0, "cannot reset the write watch");
    region.base[0] = 0x55;
    Require(Written(region, 2) == std::vector<std::uintptr_t>{0}, "a store before the trap was not recorded by the write watch");
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), 2 * Page), "a read-write range was not trapped");
    GuestWriteWatchReleaseReads_nid_postfix(region.Address(), 2 * Page);
    Require(Protection(region.base) == PAGE_READWRITE && Protection(region.base + Page) == PAGE_READWRITE, "a released trap did not give back its pages");
    Require(resolved.load() == 0, "releasing a trap ran the resolver");
    Require(Written(region, 2) == std::vector<std::uintptr_t>{0}, "releasing a trap changed the write watch of its pages");
    region.base[Page] = 0x66;
    Require(Written(region, 3) == std::vector<std::uintptr_t>({0, 1}), "a store after a trap was released was not recorded by the write watch, or the untrapped page next to it was marked written");
    Require(region.base[0] == 0x55 && region.base[Page] == 0x66, "a released trap lost the bytes stored around it");
}

std::atomic<bool> resolving{false};
SRWLOCK holderLock = SRWLOCK_INIT;
thread_local bool holding = false;

void ResolveHeld(std::uintptr_t begin, std::uintptr_t end) {
    resolving.store(true, std::memory_order_release);
    AcquireSRWLockExclusive(&holderLock);
    Resolve(begin, end);
    ReleaseSRWLockExclusive(&holderLock);
}

void CheckHolder() {
    Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(&ResolveHeld), "cannot set the read trap resolver");
    GuestWriteWatchSetReadTrapBypass_nid_postfix(+[] { return holding; });
    Region region(Block);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), Page), "a read-write page was not trapped");
    AcquireSRWLockExclusive(&holderLock);
    holding = true;
    std::uint8_t seen = 0;
    std::thread reader([&] { seen = static_cast<volatile std::uint8_t*>(region.base)[0]; });
    while (!resolving.load(std::memory_order_acquire)) std::this_thread::yield();
    Require(static_cast<volatile std::uint8_t*>(region.base)[1] == 0x11, "a read by the holder of the resolver's lock saw bytes the resolver had not stored");
    holding = false;
    ReleaseSRWLockExclusive(&holderLock);
    reader.join();
    Require(seen == Stored, "a read of a trapped page did not wait for the resolver");
    Require(resolved.load() == 1, "the trap was not resolved exactly once");
}

void CheckUnmapLock() {
    Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(&ResolveHeld), "cannot set the read trap resolver");
    Region region(Block);
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(region.base, region.bytes, true, true, false);
    }
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(1), Page), "a read-write page was not trapped");
    std::atomic<bool> held{false};
    std::atomic<bool> mutating{false};
    std::atomic<bool> leased{false};
    std::atomic<bool> finished{false};
    std::thread device([&] {
        AcquireSRWLockExclusive(&holderLock);
        held.store(true, std::memory_order_release);
        while (!mutating.load(std::memory_order_acquire)) std::this_thread::yield();
        static_cast<void>(GuestAllocations::GuestAllocationsAcquire_nid_postfix());
        leased.store(true, std::memory_order_release);
        ReleaseSRWLockExclusive(&holderLock);
    });
    std::thread watchdog([&] {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!finished.load(std::memory_order_acquire)) {
            if (std::chrono::steady_clock::now() >= deadline) {
                std::fprintf(stderr, "an unmap over a trapped range waited for the resolver's lock inside the allocations lock\n");
                std::fflush(stderr);
                TerminateProcess(GetCurrentProcess(), 1);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    });
    while (!held.load(std::memory_order_acquire)) std::this_thread::yield();
    {
        GuestAllocations::Mutation mutation;
        mutating.store(true, std::memory_order_release);
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        mutation.Unmap(region.base, region.bytes, [&](const void* piece, std::size_t bytes, const void*, bool) {
            GuestArena::GuestArenaReset_nid_postfix(const_cast<void*>(piece), bytes);
        });
    }
    finished.store(true, std::memory_order_release);
    device.join();
    watchdog.join();
    Require(leased.load() && resolved.load() == 1, "the unmap did not resolve the trap before the range went away");
    GuestArena::GuestArenaCommit_nid_postfix(region.base, region.bytes, PAGE_READWRITE, region.bytes);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(1), Page), "the unmap left its host write open");
    GuestWriteWatchReleaseReads_nid_postfix(region.Address(1), Page);
    GuestArena::GuestArenaRelease_nid_postfix(region.base, region.bytes);
    region.base = nullptr;
}

void CheckThreads() {
    constexpr unsigned Rounds = 200;
    constexpr unsigned Readers = 8;
    Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(+[](std::uintptr_t, std::uintptr_t) { resolved.fetch_add(1, std::memory_order_acq_rel); }), "cannot set the read trap resolver");
    Region region(Block);
    for (unsigned round = 0; round < Rounds; ++round) {
        std::memset(region.base, 0x11, Readers * Page);
        Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), Readers * Page), "a read-write range was not trapped");
        std::atomic<bool> start{false};
        std::atomic<unsigned> early{0};
        std::vector<std::thread> readers;
        for (unsigned reader = 0; reader < Readers; ++reader) {
            readers.emplace_back([&, reader] {
                while (!start.load()) std::this_thread::yield();
                static_cast<void>(static_cast<volatile std::uint8_t*>(region.base)[reader * Page + reader]);
                if (resolved.load(std::memory_order_acquire) <= round) early.fetch_add(1);
            });
        }
        start.store(true);
        for (auto& reader : readers) reader.join();
        Require(early.load() == 0, "a concurrent read of a trapped range went on before the resolver returned");
    }
    Require(resolved.load() == Rounds, "concurrent reads did not resolve each trap exactly once");
}

}

void CheckMultiGranule() {
    auto* base = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(2 * Block, Block));
    Require(base != nullptr, "cannot reserve 128 KiB guest memory");
    GuestArena::GuestArenaCommit_nid_postfix(base, 2 * Block, PAGE_READWRITE, Block);
    std::memset(base, 0x22, 2 * Block);
    const auto addr = reinterpret_cast<std::uintptr_t>(base);
    Require(GuestWriteWatchTrapReads_nid_postfix(addr, 2 * Block), "a two-granule private range was not trapped");
    Require(Protection(base) == PAGE_NOACCESS && Protection(base + Block) == PAGE_NOACCESS, "a two-granule trap left a granule accessible");
    GuestWriteWatchReleaseReads_nid_postfix(addr, 2 * Block);
    Require(resolved.load() == 0, "releasing a two-granule trap ran the resolver");
    Require(Protection(base) == PAGE_READWRITE && Protection(base + Block) == PAGE_READWRITE, "releasing a two-granule trap left a granule PAGE_NOACCESS");
    Require(base[0] == 0x22 && base[Block] == 0x22, "releasing a two-granule trap lost bytes");
    base[0] = 0x33;
    base[Block] = 0x44;
    Require(base[0] == 0x33 && base[Block] == 0x44, "released granules are not writable");
    Require(GuestWriteWatchTrapReads_nid_postfix(addr, 2 * Block), "re-trapping a two-granule private range failed");
    std::uint8_t readVal = 0;
    std::thread reader([&] { readVal = static_cast<volatile std::uint8_t*>(base)[Block + 7]; });
    reader.join();
    Require(readVal == Stored && resolved.load() == 1, "reading a trapped two-granule range did not resolve once");
    Require(Protection(base) == PAGE_READWRITE && Protection(base + Block) == PAGE_READWRITE, "resolving a two-granule trap left a granule PAGE_NOACCESS");
    Require(base[0] == Stored && base[Block] == Stored, "resolving a two-granule trap did not store both granules");
    GuestArena::GuestArenaReset_nid_postfix(base, 2 * Block);
    GuestArena::GuestArenaRelease_nid_postfix(base, 2 * Block);
}

void CheckSharedPartialReset() {
    const HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, static_cast<DWORD>(2 * Block), nullptr);
    Require(section != nullptr, "cannot create shared section");
    auto* base = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(2 * Block, Block));
    Require(base != nullptr, "cannot reserve guest memory");
    GuestArena::GuestArenaMap_nid_postfix(base, 2 * Block, section, 0, PAGE_READWRITE);
    std::memset(base, 0x11, 2 * Block);
    std::array<void*, 32> pages{};
    std::size_t count = pages.size();
    const auto addr = reinterpret_cast<std::uintptr_t>(base);
    Require(GuestArena::GuestArenaCollectWrites_nid_postfix(addr, 2 * Block, pages.data(), &count, true), "cannot arm shared mapping subpages");
    Require(GuestWriteWatchTrapReads_nid_postfix(addr, Page), "cannot trap first subpage of nonresident shared mapping");
    std::atomic<bool> done{false};
    std::thread watchdog([&] {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!done.load(std::memory_order_acquire)) {
            if (std::chrono::steady_clock::now() >= deadline) {
                std::fprintf(stderr, "partial reset of a nonresident shared mapping deadlocked on a trapped subpage\n");
                std::fflush(stderr);
                TerminateProcess(GetCurrentProcess(), 1);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    });
    GuestArena::GuestArenaReset_nid_postfix(base + Block, Block);
    done.store(true, std::memory_order_release);
    watchdog.join();
    Require(resolved.load() == 1, "partial reset did not resolve the trapped subpage outside the reset range");
    Require(base[0] == Stored, "partial reset did not leave the resolved bytes in the surviving subpage");
    GuestArena::GuestArenaReset_nid_postfix(base, Block);
    GuestArena::GuestArenaRelease_nid_postfix(base, 2 * Block);
    GuestArena::GuestArenaForgetSection_nid_postfix(section);
    CloseHandle(section);
}

void CheckSharedAlias() {
    const HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, static_cast<DWORD>(Block), nullptr);
    Require(section != nullptr, "cannot create shared section");
    auto* first = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(Block, Block));
    auto* second = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(Block, Block));
    Require(first != nullptr && second != nullptr, "cannot reserve guest memory");
    GuestArena::GuestArenaMap_nid_postfix(first, Block, section, 0, PAGE_READWRITE);
    std::memset(first, 0x11, Block);
    const auto addrFirst = reinterpret_cast<std::uintptr_t>(first);
    Require(GuestWriteWatchTrapReads_nid_postfix(addrFirst, Page), "cannot trap first subpage of nonresident shared mapping");
    GuestArena::GuestArenaMap_nid_postfix(second, Block, section, 0, PAGE_READWRITE);
    Require(resolved.load() == 1, "mapping a second alias did not resolve the pending read trap on the first alias");
    Require(second[0] == Stored && first[0] == Stored, "the second alias did not see the settled bytes");
    GuestArena::GuestArenaReset_nid_postfix(second, Block);
    GuestArena::GuestArenaReset_nid_postfix(first, Block);
    GuestArena::GuestArenaRelease_nid_postfix(second, Block);
    GuestArena::GuestArenaRelease_nid_postfix(first, Block);
    GuestArena::GuestArenaForgetSection_nid_postfix(section);
    CloseHandle(section);
}

void CheckSharedBypassCollect() {
    GuestWriteWatchSetReadTrapBypass_nid_postfix(+[] { return bypassing; });
    const HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, static_cast<DWORD>(Block), nullptr);
    Require(section != nullptr, "cannot create shared section");
    auto* base = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(Block, Block));
    Require(base != nullptr, "cannot reserve guest memory");
    GuestArena::GuestArenaMap_nid_postfix(base, Block, section, 0, PAGE_READWRITE);
    std::memset(base, 0x11, Block);
    const auto addr = reinterpret_cast<std::uintptr_t>(base);
    Require(GuestWriteWatchTrapReads_nid_postfix(addr, Page), "cannot trap first subpage of nonresident shared mapping");
    std::thread reader([&] {
        bypassing = true;
        static_cast<void>(static_cast<volatile std::uint8_t*>(base)[0]);
    });
    reader.join();
    Require(Protection(base) == PAGE_READWRITE, "bypass read did not open the trapped shared subpage");
    std::array<void*, 16> pages{};
    std::size_t count = pages.size();
    Require(GuestArena::GuestArenaCollectWrites_nid_postfix(addr, Page, pages.data(), &count, true), "clearing collect over bypass-open subpage failed");
    base[0] = 0x66;
    count = pages.size();
    Require(GuestArena::GuestArenaCollectWrites_nid_postfix(addr, Page, pages.data(), &count, true), "follow-up collect while trap is held failed");
    Require(count != 0, "a store after clearing collect on a bypass-open shared subpage while the trap is still held was missed");
    GuestWriteWatchReleaseReads_nid_postfix(addr, Page);
    base[0] = 0x77;
    count = pages.size();
    Require(GuestArena::GuestArenaCollectWrites_nid_postfix(addr, Page, pages.data(), &count, true), "follow-up collect after release failed");
    Require(count != 0, "a store after clearing collect on a bypass-open shared subpage and ReleaseReads was missed");
    GuestArena::GuestArenaReset_nid_postfix(base, Block);
    GuestArena::GuestArenaRelease_nid_postfix(base, Block);
    GuestArena::GuestArenaForgetSection_nid_postfix(section);
    CloseHandle(section);
}

void CheckSharedUnmapLock() {
    Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(&ResolveHeld), "cannot set the read trap resolver");
    const HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, static_cast<DWORD>(2 * Block), nullptr);
    Require(section != nullptr, "cannot create shared section");
    auto* base = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(2 * Block, Block));
    Require(base != nullptr, "cannot reserve guest memory");
    GuestArena::GuestArenaMap_nid_postfix(base, 2 * Block, section, 0, PAGE_READWRITE);
    std::memset(base, 0x11, 2 * Block);
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(base, 2 * Block, true, true, false);
    }
    Require(GuestWriteWatchTrapReads_nid_postfix(reinterpret_cast<std::uintptr_t>(base), Page), "cannot trap first subpage of nonresident shared mapping");
    std::atomic<bool> held{false};
    std::atomic<bool> mutating{false};
    std::atomic<bool> leased{false};
    std::atomic<bool> finished{false};
    std::thread device([&] {
        AcquireSRWLockExclusive(&holderLock);
        held.store(true, std::memory_order_release);
        while (!mutating.load(std::memory_order_acquire)) std::this_thread::yield();
        static_cast<void>(GuestAllocations::GuestAllocationsAcquire_nid_postfix());
        leased.store(true, std::memory_order_release);
        ReleaseSRWLockExclusive(&holderLock);
    });
    std::thread watchdog([&] {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!finished.load(std::memory_order_acquire)) {
            if (std::chrono::steady_clock::now() >= deadline) {
                std::fprintf(stderr, "a partial unmap of a nonresident shared view waited for the resolver's lock inside the allocations lock\n");
                std::fflush(stderr);
                TerminateProcess(GetCurrentProcess(), 1);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    });
    while (!held.load(std::memory_order_acquire)) std::this_thread::yield();
    {
        GuestAllocations::Mutation mutation;
        mutating.store(true, std::memory_order_release);
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        mutation.Unmap(base + Block, Block, [&](const void* piece, std::size_t bytes, const void*, bool) {
            GuestArena::GuestArenaReset_nid_postfix(const_cast<void*>(piece), bytes);
        });
    }
    finished.store(true, std::memory_order_release);
    device.join();
    watchdog.join();
    Require(leased.load() && resolved.load() == 1, "partial unmap did not resolve the outside trap before acquiring the lock");
    Require(base[0] == Stored, "partial unmap did not leave the resolved bytes in the surviving subpage");
    GuestArena::GuestArenaReset_nid_postfix(base, Block);
    GuestArena::GuestArenaRelease_nid_postfix(base, 2 * Block);
    GuestArena::GuestArenaForgetSection_nid_postfix(section);
    CloseHandle(section);
}

void CheckSharedAliasImport() {
    const HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, static_cast<DWORD>(2 * Block), nullptr);
    Require(section != nullptr, "cannot create shared section");
    auto* base = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(2 * Block, Block));
    Require(base != nullptr, "cannot reserve guest memory");
    GuestArena::GuestArenaMap_nid_postfix(base, 2 * Block, section, 0, PAGE_READWRITE);
    std::memset(base, 0x11, 2 * Block);
    const auto addr = reinterpret_cast<std::uintptr_t>(base);
    Require(GuestWriteWatchTrapReads_nid_postfix(addr, Page), "cannot trap first subpage of nonresident shared mapping");
    bool boundsRefused = false;
    void* alias = GuestArena::GuestArenaMapAliasForImport_nid_no_patch(addr + Block, Block, &boundsRefused);
    Require(alias != nullptr && !boundsRefused, "cannot map alias for the second window of the shared view");
    Require(resolved.load() == 0, "aliasing the second window resolved the trap on the first page");
    Require(Protection(base) == PAGE_NOACCESS, "aliasing the second window dropped the trap on the first page");
    GuestArena::GuestArenaUnmapAlias_nid_postfix(alias);
    std::uint8_t seen = 0;
    std::thread reader([&] { seen = static_cast<volatile std::uint8_t*>(base)[0]; });
    reader.join();
    Require(seen == Stored && resolved.load() == 1, "the first page trap did not resolve after the second window alias");
    GuestArena::GuestArenaReset_nid_postfix(base, 2 * Block);
    GuestArena::GuestArenaRelease_nid_postfix(base, 2 * Block);
    GuestArena::GuestArenaForgetSection_nid_postfix(section);
    CloseHandle(section);
}

void CheckSharedPin() {
    const HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, static_cast<DWORD>(Block), nullptr);
    Require(section != nullptr, "cannot create shared section");
    auto* base = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(Block, Block));
    Require(base != nullptr, "cannot reserve guest memory");
    GuestArena::GuestArenaMap_nid_postfix(base, Block, section, 0, PAGE_READWRITE);
    std::memset(base, 0x22, Block);
    const auto addr = reinterpret_cast<std::uintptr_t>(base);

    GuestArena::GuestArenaPinWritable_nid_postfix(base, Page);
    Require(!GuestWriteWatchTrapReads_nid_postfix(addr, Page), "TrapReads accepted a pinned shared page");
    Require(Protection(base) == PAGE_READWRITE, "pinned shared page is not PAGE_READWRITE");
    static_cast<volatile std::uint8_t*>(base)[0] = 0x33;
    GuestArena::GuestArenaUnpinWritable_nid_postfix(base, Page);

    resolved.store(0);
    Require(GuestWriteWatchTrapReads_nid_postfix(addr, Page), "cannot trap unpinned shared page");
    Require(Protection(base) == PAGE_NOACCESS, "trapped shared page is not PAGE_NOACCESS");
    GuestArena::GuestArenaPinWritable_nid_postfix(base, Page);
    Require(resolved.load() == 1, "Pin did not resolve the existing read trap on the shared page");
    Require(Protection(base) == PAGE_READWRITE, "shared page is not writable after Pin resolved its trap");
    static_cast<volatile std::uint8_t*>(base)[0] = 0x44;
    Require(!GuestWriteWatchTrapReads_nid_postfix(addr, Page), "TrapReads re-armed a pinned shared page");
    GuestArena::GuestArenaUnpinWritable_nid_postfix(base, Page);

    Require(GuestWriteWatchTrapReads_nid_postfix(addr, Page), "cannot trap shared page after unpin");
    GuestWriteWatchReleaseReads_nid_postfix(addr, Page);
    GuestArena::GuestArenaReset_nid_postfix(base, Block);
    GuestArena::GuestArenaRelease_nid_postfix(base, Block);
    GuestArena::GuestArenaForgetSection_nid_postfix(section);
    CloseHandle(section);
}

void CheckSharedFenceBypass() {
    GuestWriteWatchSetReadTrapBypass_nid_postfix(+[] { return bypassing; });
    const HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, static_cast<DWORD>(Block), nullptr);
    Require(section != nullptr, "cannot create shared section");
    auto* base = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(Block, Block));
    Require(base != nullptr, "cannot reserve guest memory");
    GuestArena::GuestArenaMap_nid_postfix(base, Block, section, 0, PAGE_READWRITE);
    std::memset(base, 0x22, Block);
    const auto addr = reinterpret_cast<std::uintptr_t>(base);

    resolved.store(0);
    Require(GuestWriteWatchTrapReads_nid_postfix(addr, Page), "cannot trap shared page for case A");
    Require(Protection(base) == PAGE_NOACCESS, "trapped shared page is not PAGE_NOACCESS");
    std::uint8_t seen = 0;
    std::thread readerA([&] {
        bypassing = true;
        seen = static_cast<volatile std::uint8_t*>(base)[0];
    });
    readerA.join();
    Require(seen == 0x22, ("bypass read did not see shared page bytes in case A: seen=" + std::to_string(seen) + " resolved=" + std::to_string(resolved.load())).c_str());
    Require(resolved.load() == 0, "bypass read resolved trap in case A");
    Require(Protection(base) == PAGE_READWRITE, "bypass-opened shared subpage is not PAGE_READWRITE");
    Require(GuestArena::GuestArenaBeginPointerImport_nid_no_patch(base, Block, true), "BeginPointerImport failed in case A");
    Require(Protection(base) == PAGE_READONLY, "bypass-opened shared subpage was not fenced to PAGE_READONLY");
    GuestArena::GuestArenaEndPointerImport_nid_no_patch(base, Block);
    Require(Protection(base) == PAGE_READWRITE, "bypass-opened shared subpage was not restored to PAGE_READWRITE");
    GuestWriteWatchReleaseReads_nid_postfix(addr, Page);

    resolved.store(0);
    Require(GuestWriteWatchTrapReads_nid_postfix(addr, Page), "cannot trap shared page for case B");
    Require(Protection(base) == PAGE_NOACCESS, "trapped shared page is not PAGE_NOACCESS in case B");
    Require(GuestArena::GuestArenaBeginPointerImport_nid_no_patch(base, Block, true), "BeginPointerImport failed in case B");
    Require(Protection(base) == PAGE_NOACCESS, "trapped shared subpage did not stay PAGE_NOACCESS during fence");
    Require(Protection(base + Page) == PAGE_READONLY, "neighbor shared subpage was not fenced to PAGE_READONLY");
    seen = 0;
    std::thread readerB([&] {
        bypassing = true;
        seen = static_cast<volatile std::uint8_t*>(base)[0];
    });
    readerB.join();
    Require(seen == 0x22, "bypass read did not see shared page bytes in case B");
    Require(resolved.load() == 0, "bypass read resolved trap in case B");
    Require(Protection(base) == PAGE_READONLY, "bypass read opened a fenced shared subpage to PAGE_READWRITE");
    GuestArena::GuestArenaEndPointerImport_nid_no_patch(base, Block);
    Require(Protection(base) == PAGE_READWRITE, "shared subpage was not restored to PAGE_READWRITE after EndPointerImport");
    Require(Protection(base + Page) == PAGE_READWRITE, "neighbor shared subpage was not restored after EndPointerImport");
    GuestWriteWatchReleaseReads_nid_postfix(addr, Page);

    GuestArena::GuestArenaReset_nid_postfix(base, Block);
    GuestArena::GuestArenaRelease_nid_postfix(base, Block);
    GuestArena::GuestArenaForgetSection_nid_postfix(section);
    CloseHandle(section);
}

int main(int argc, char** argv) {
    try {
        Require(argc == 2, "expected trap, release, host, arenahost, unknown, reset, alias, trapped, generation, untrapped, holder, unmaplock, threads, store, onepage, bypassonly, releasewatch, rearm, multigranule, sharedpartialreset, sharedalias, sharedbypasscollect, sharedunmaplock, sharedaliasimport, sharedpin or sharedfencebypass");
        const std::string mode = argv[1];
        if (mode == "holder") {
            CheckHolder();
            return 0;
        }
        if (mode == "unmaplock") {
            CheckUnmapLock();
            return 0;
        }
        if (mode == "sharedunmaplock") {
            CheckSharedUnmapLock();
            return 0;
        }
        if (mode == "threads") {
            CheckThreads();
            return 0;
        }
        if (mode == "onepage") {
            CheckOnePage();
            return 0;
        }
        if (mode == "releasewatch" && !GuestArena::GuestArenaWriteWatched_nid_postfix()) {
            std::fprintf(stderr, "the guest arena is not write-watched\n");
            return 77;
        }
        Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(&Resolve), "cannot set the read trap resolver");
        if (mode == "trap") CheckTrap();
        else if (mode == "release") CheckRelease();
        else if (mode == "host") CheckHostWrite();
        else if (mode == "arenahost") CheckArenaHostWrite();
        else if (mode == "unknown") CheckUnknown();
        else if (mode == "reset") CheckReset();
        else if (mode == "alias") CheckAlias();
        else if (mode == "trapped") CheckTrapped();
        else if (mode == "generation") CheckGeneration();
        else if (mode == "untrapped") CheckUntrapped();
        else if (mode == "store") CheckStore();
        else if (mode == "bypassonly") CheckBypassOnly();
        else if (mode == "releasewatch") CheckReleaseWatch();
        else if (mode == "rearm") CheckRearm();
        else if (mode == "multigranule") CheckMultiGranule();
        else if (mode == "sharedpartialreset") CheckSharedPartialReset();
        else if (mode == "sharedalias") CheckSharedAlias();
        else if (mode == "sharedbypasscollect") CheckSharedBypassCollect();
        else if (mode == "sharedaliasimport") CheckSharedAliasImport();
        else if (mode == "sharedpin") CheckSharedPin();
        else if (mode == "sharedfencebypass") CheckSharedFenceBypass();
        else throw std::runtime_error("unknown mode");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
