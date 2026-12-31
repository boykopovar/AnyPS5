#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#if defined(__linux__)
#include <dlfcn.h>
#include <sys/mman.h>
#include <unistd.h>
#elif defined(_WIN32)
#include <windows.h>
#endif

namespace {

constexpr int Skipped = 77;

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

#if defined(__linux__) || defined(_WIN32)
constexpr std::size_t Bytes = 64u * 1024u;
constexpr std::uint32_t ReadWrite = 0x04u;

using Runs = std::vector<std::pair<std::uint64_t, std::uint64_t>>;

std::atomic<unsigned> resolves{0};

void CountResolves(std::uintptr_t, std::uintptr_t) {
    resolves.fetch_add(1, std::memory_order_acq_rel);
}

#if defined(_WIN32)
bool RangeRejected(const std::uint8_t* pointer, std::size_t bytes) {
    try {
        AgcDriver::GuestMemory::CheckRange(pointer, bytes, 1);
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

void InaccessiblePagesBesideATrapStayRejected(std::size_t page) {
    auto* memory = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(Bytes, Bytes));
    Require(memory != nullptr, "cannot reserve the second test range in the guest arena");
    GuestArena::GuestArenaCommit_nid_postfix(memory, Bytes / 2u, ReadWrite, Bytes / 2u);
    DWORD previous = 0;
    Require(VirtualProtect(memory + 2u * page, page, PAGE_NOACCESS, &previous) != 0, "cannot make a test page inaccessible");
    const auto trapped = reinterpret_cast<std::uintptr_t>(memory) + page;
    Require(GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(trapped, page), "the page beside the inaccessible one was not trapped");
    Require(RangeRejected(memory + page, 2u * page), "a range running from a trapped page into an inaccessible one passed");
    AgcDriver::GuestMemory::CheckRange(memory + page, page, page, true);
    Require(RangeRejected(memory + 2u * page, page), "an inaccessible page beside a trapped one passed");
    Require(RangeRejected(memory + Bytes / 2u, page), "a page that is not committed passed");
    Require(RangeRejected(memory + Bytes / 2u - page, 2u * page), "a range running into pages that are not committed passed");
    const auto begin = reinterpret_cast<std::uint64_t>(memory);
    const Runs logical{{begin, begin + 2u * page}, {begin + 3u * page, begin + Bytes / 2u}};
    Require(AgcDriver::GuestMemory::DescribeCommitted(begin, Bytes, true, AgcDriver::GuestMemory::Protection::Logical).ranges == logical, "the logically committed runs around a trapped page and an inaccessible one are wrong");
    GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(trapped, page);
    Require(VirtualProtect(memory + 2u * page, page, PAGE_READWRITE, &previous) != 0, "cannot make the test page accessible again");
    GuestArena::GuestArenaReset_nid_postfix(memory, Bytes);
    GuestArena::GuestArenaRelease_nid_postfix(memory, Bytes);
}
#endif

namespace Memory = AgcDriver::GuestMemory;

std::uintptr_t racedPage = 0;
std::uintptr_t otherPage = 0;
std::size_t racedBytes = 0;
unsigned hookCalls = 0;
thread_local volatile bool bypassing = false;

void SetPageAccess(std::uintptr_t page, std::size_t bytes, bool open) {
#if defined(_WIN32)
    DWORD previous = 0;
    const bool set = VirtualProtect(reinterpret_cast<void*>(page), bytes, open ? PAGE_READWRITE : PAGE_NOACCESS, &previous) != 0;
#else
    const bool set = ::mprotect(reinterpret_cast<void*>(page), bytes, open ? PROT_READ | PROT_WRITE : PROT_NONE) == 0;
#endif
    Require(set, "cannot change the access of a test page");
}

void ReleaseRacedPage() {
    if (hookCalls++ == 0) GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(racedPage, racedBytes);
}

void ReadRacedPage() {
    if (hookCalls++ != 0) return;
    bypassing = true;
    static_cast<void>(*reinterpret_cast<const volatile std::uint8_t*>(racedPage));
    bypassing = false;
}

void ReplaceOtherTrap() {
    ++hookCalls;
    GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(otherPage, racedBytes);
    static_cast<void>(GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(otherPage, racedBytes));
}

Runs LogicalRunsDuring(void (*hook)(), std::uint64_t begin, std::size_t bytes) {
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(static_cast<std::uintptr_t>(begin), bytes);
    hookCalls = 0;
    Memory::SetClosedRunHookForTest(hook);
    auto runs = Memory::DescribeCommitted(begin, bytes, true, Memory::Protection::Logical).ranges;
    Memory::SetClosedRunHookForTest(nullptr);
    Require(hookCalls != 0, "the query met no closed page");
    return runs;
}

void TrapChangesDuringAQueryAreSeen(std::uintptr_t begin, std::size_t page) {
    const auto trap = [&](std::uintptr_t address) { Require(GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(address, page), "a page of the test range was not trapped"); };
    const Runs whole{{begin, begin + Bytes}};
    racedPage = begin + page;
    otherPage = begin + 5u * page;
    racedBytes = page;

    trap(racedPage);
    Require(LogicalRunsDuring(&ReleaseRacedPage, begin, Bytes) == whole, "a page whose trap was released after the page query counts as inaccessible");
    Require(Memory::Accessible(reinterpret_cast<const void*>(racedPage), page, true), "a page whose trap was released after the page query stays inaccessible");

#if defined(_WIN32)
    trap(racedPage);
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(begin, Bytes);
    hookCalls = 0;
    Memory::SetClosedRunHookForTest(+[] { ++hookCalls; });
    const auto hostRuns = Memory::DescribeCommitted(begin, Bytes, true).ranges;
    const bool hostAccess = Memory::Accessible(reinterpret_cast<const void*>(racedPage), page);
    Memory::SetClosedRunHookForTest(nullptr);
    Require(hostRuns == Runs{{begin, racedPage}, {racedPage + page, begin + Bytes}} && !hostAccess, "a trapped page counts as accessible to the host");
    Require(hookCalls == 0, "a query for the host's access looked for read traps");
    GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(racedPage, page);
#endif

    GuestWriteWatch::GuestWriteWatchSetReadTrapBypass_nid_postfix(+[] { return bypassing; });
    trap(racedPage);
    Require(LogicalRunsDuring(&ReadRacedPage, begin, Bytes) == whole, "a page that a bypassing thread opened after the page query counts as inaccessible");
    GuestWriteWatch::GuestWriteWatchRearmReadTraps_nid_postfix();
    Require(Memory::DescribeCommitted(begin, Bytes, true, Memory::Protection::Logical).whole, "a page that was opened after the page query and trapped again counts as inaccessible");
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(begin, Bytes);
    Require(!Memory::Accessible(reinterpret_cast<const void*>(racedPage), page), "a page that a bypassing thread opened lost its trap");
    GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(racedPage, page);

    const auto closed = racedPage + page;
    SetPageAccess(closed, page, false);
    const Runs around{{begin, closed}, {closed + page, begin + Bytes}};
    trap(racedPage);
    Require(LogicalRunsDuring(&ReleaseRacedPage, begin, Bytes) == around, "the page beside a closed one whose trap was released after the page query counts as inaccessible");

    trap(otherPage);
    Require(LogicalRunsDuring(&ReplaceOtherTrap, closed, page).empty(), "a closed page counts as accessible while another trap changes");
    Require(hookCalls == 17u, "a closed page was not queried again a limited number of times while another trap changed");
    Require(!Memory::PageStateCachedForTest(closed, page), "a closed page was cached although a trap changed during each query");
    Require(!Memory::Accessible(reinterpret_cast<const void*>(closed), page, false, Memory::Protection::Logical), "a closed page counts as accessible");
#if !defined(_WIN32)
    Require(Memory::PageStateCachedForTest(closed, page), "a closed page was not cached although no trap changed");
#endif
    GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(otherPage, page);
    SetPageAccess(closed, page, true);
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(begin, Bytes);
}

std::atomic<bool> queriesDuringTrap{false};
std::atomic<bool> queryEnded{false};
bool queriedWhole = false;
std::thread query;

void QueryWhileThePageIsClosed() {
    if (!queriesDuringTrap.exchange(false)) return;
    query = std::thread([] {
        queriedWhole = Memory::DescribeCommitted(racedPage, racedBytes, true, Memory::Protection::Logical).whole;
        queryEnded.store(true, std::memory_order_release);
    });
    const auto limit = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    while (!queryEnded.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < limit) std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

std::atomic<bool> queriesBeforeOpening{false};
std::atomic<bool> queryMayStart{false};
std::atomic<bool> closedPageMet{false};

void QueryBeforeThePageOpens() {
    if (!queriesBeforeOpening.exchange(false)) return;
    queryMayStart.store(true, std::memory_order_release);
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!closedPageMet.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < limit) std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

void OpeningIsSeen(void (*open)(), const char* message) {
    Require(GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(racedPage, racedBytes), "the page was not trapped again");
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(racedPage, racedBytes);
    closedPageMet.store(false);
    queryMayStart.store(false);
    Memory::SetClosedRunHookForTest(+[] { closedPageMet.store(true, std::memory_order_release); });
    query = std::thread([] {
        while (!queryMayStart.load(std::memory_order_acquire)) std::this_thread::yield();
        queriedWhole = Memory::DescribeCommitted(racedPage, racedBytes, true, Memory::Protection::Logical).whole;
    });
    queriesBeforeOpening.store(true);
    open();
    queriesBeforeOpening.store(false);
    queryMayStart.store(true, std::memory_order_release);
    query.join();
    Memory::SetClosedRunHookForTest(nullptr);
    Require(closedPageMet.load(std::memory_order_acquire), "no query met the page before it opened");
    Require(queriedWhole, message);
}

#if defined(_WIN32)
decltype(&VirtualProtect) hostProtect = nullptr;

BOOL WINAPI ProtectThenQuery(void* address, SIZE_T bytes, DWORD protection, DWORD* previous) {
    if (protection == PAGE_READWRITE) QueryBeforeThePageOpens();
    const auto result = hostProtect(address, bytes, protection, previous);
    if (protection == PAGE_NOACCESS) QueryWhileThePageIsClosed();
    return result;
}

void ReplaceProtectionCallsOfLibc() {
    const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleA("libc.prx"));
    hostProtect = reinterpret_cast<decltype(hostProtect)>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleA("kernel32.dll"), "VirtualProtect")));
    Require(base != 0 && hostProtect != nullptr, "cannot find libc.prx or VirtualProtect");
    const auto* headers = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const auto* imports = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
    for (; imports->Name != 0; ++imports) {
        for (auto* slot = reinterpret_cast<std::uintptr_t*>(base + imports->FirstThunk); *slot != 0; ++slot) {
            if (*slot != reinterpret_cast<std::uintptr_t>(hostProtect)) continue;
            DWORD previous = 0;
            Require(hostProtect(slot, sizeof(*slot), PAGE_READWRITE, &previous) != 0, "cannot open the imports of libc.prx");
            *slot = reinterpret_cast<std::uintptr_t>(&ProtectThenQuery);
            return;
        }
    }
    throw std::runtime_error("libc.prx does not import VirtualProtect");
}
#endif

int ChangesInProgressAreSeen() {
    if (!GuestWriteWatch::GuestWriteWatchSetReadTrapResolver_nid_postfix(&CountResolves)) {
        std::cout << "skipped, the host write watch cannot set the read traps this test needs\n";
        return Skipped;
    }
    void* memory = GuestArena::GuestArenaAllocate_nid_postfix(Bytes, Bytes);
    Require(memory != nullptr, "cannot reserve the test range in the guest arena");
    GuestArena::GuestArenaCommit_nid_postfix(memory, Bytes, ReadWrite, Bytes);
    std::memset(memory, 0x5a, Bytes);
#if defined(_WIN32)
    racedBytes = 4096;
    ReplaceProtectionCallsOfLibc();
#else
    racedBytes = static_cast<std::size_t>(::getpagesize());
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(memory, Bytes);
#endif
    racedPage = reinterpret_cast<std::uintptr_t>(memory) + racedBytes;
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(reinterpret_cast<std::uintptr_t>(memory), Bytes);
    queriesDuringTrap.store(true);
    const bool trapped = GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(racedPage, racedBytes);
    const bool queried = query.joinable();
    if (queried) query.join();
    Require(trapped, "the page was not trapped");
    Require(queried, "no query ran while the first trap was set");
    Require(queriedWhole, "a page counts as inaccessible while the first trap of the process is set on it");
    Require(Memory::Accessible(reinterpret_cast<const void*>(racedPage), racedBytes, true, Memory::Protection::Logical), "a page queried while its trap was set stays inaccessible");
    GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(racedPage, racedBytes);

    OpeningIsSeen(+[] { GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(racedPage, racedBytes); }, "a page counts as inaccessible while its trap is released");
    GuestWriteWatch::GuestWriteWatchSetReadTrapBypass_nid_postfix(+[] { return bypassing; });
    OpeningIsSeen(+[] { hookCalls = 0; ReadRacedPage(); }, "a page counts as inaccessible while a bypassing thread opens it");
    GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(racedPage, racedBytes);
    std::cout << "a read trap is seen while it is set and while it opens\n";
    return 0;
}

int TrappedPagesPassTheDriverChecks() {
    if (!GuestWriteWatch::GuestWriteWatchSetReadTrapResolver_nid_postfix(&CountResolves)) {
        std::cout << "skipped, the host write watch cannot set the read traps this test needs\n";
        return Skipped;
    }
    void* memory = GuestArena::GuestArenaAllocate_nid_postfix(Bytes, Bytes);
    if (memory == nullptr) {
        std::cout << "skipped, the guest arena has no room for the test range\n";
        return Skipped;
    }
    GuestArena::GuestArenaCommit_nid_postfix(memory, Bytes, ReadWrite, Bytes);
    std::memset(memory, 0x5a, Bytes);
#if defined(_WIN32)
    constexpr std::size_t page = 4096;
#else
    const auto page = static_cast<std::size_t>(::getpagesize());
#endif
    const auto begin = reinterpret_cast<std::uintptr_t>(memory);
    const auto trapped = begin + page;
    const auto trappedBytes = 2u * page;
#if !defined(_WIN32)
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(memory, Bytes);
    Require(GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(begin, Bytes), "the test range is not watched");
#endif
    Require(GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(trapped, trappedBytes), "the middle pages of the test range were not trapped");

#if !defined(_WIN32)
    std::uintptr_t runEnd = 0;
    Require(GuestWriteWatch::GuestWriteWatchProtection_nid_postfix(trapped, begin + Bytes, &runEnd) == (PROT_READ | PROT_WRITE), "a trapped page did not report read-write");
    Require(runEnd == trapped + trappedBytes, "the trapped run did not end at the last trapped page");
    Require(GuestWriteWatch::GuestWriteWatchProtection_nid_postfix(begin, begin + Bytes, &runEnd) == -1, "an untrapped page reported a read trap protection");
    Require(runEnd == trapped, "the untrapped run did not end at the first trapped page");
#endif

    const auto* trappedPointer = reinterpret_cast<const void*>(trapped);
    AgcDriver::GuestMemory::CheckRange(trappedPointer, trappedBytes, page, true);
    Require(!AgcDriver::GuestMemory::Accessible(trappedPointer, trappedBytes, true), "a trapped range passes the gate of host imports and pins");
    AgcDriver::GuestMemory::CheckRange(memory, Bytes, page, true);
    Require(!AgcDriver::GuestMemory::Accessible(memory, Bytes, true), "a range around trapped pages passes the gate of host imports and pins");
    const Runs around{{begin, trapped}, {trapped + trappedBytes, begin + Bytes}};
    Require(AgcDriver::GuestMemory::DescribeCommitted(begin, Bytes, true).ranges == around, "a trapped range counts as committed for host imports");
    Require(AgcDriver::GuestMemory::Accessible(memory, Bytes, true, AgcDriver::GuestMemory::Protection::Logical), "a range around trapped pages is not logically accessible");
    Require(AgcDriver::GuestMemory::DescribeCommitted(begin, Bytes, true, AgcDriver::GuestMemory::Protection::Logical).whole, "a range around trapped pages is not logically committed");
    Require(resolves.load(std::memory_order_acquire) == 0u, "checking a trapped range ran its resolver");

    GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(trapped, trappedBytes);
    AgcDriver::GuestMemory::CheckRange(memory, Bytes, page, true);
    Require(AgcDriver::GuestMemory::Accessible(trappedPointer, trappedBytes, true), "a released trapped range stays inaccessible");
    Require(AgcDriver::GuestMemory::Accessible(memory, Bytes, true), "a range around released pages stays inaccessible");
    Require(static_cast<const std::uint8_t*>(memory)[page + 1u] == 0x5au, "a released trapped page lost its bytes");
    TrapChangesDuringAQueryAreSeen(begin, page);
#if defined(_WIN32)
    InaccessiblePagesBesideATrapStayRejected(page);
#endif
#if !defined(_WIN32)
    GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(memory, Bytes);
#endif
    GuestArena::GuestArenaReset_nid_postfix(memory, Bytes);
    GuestArena::GuestArenaRelease_nid_postfix(memory, Bytes);
    std::cout << "read-trapped guest pages pass the driver's access checks\n";
    return 0;
}
#endif

}

#if defined(__linux__)
extern "C" int mprotect(void* address, std::size_t bytes, int protection) noexcept {
    static const auto next = reinterpret_cast<decltype(&mprotect)>(dlsym(RTLD_NEXT, "mprotect"));
    if (protection == (PROT_READ | PROT_WRITE)) QueryBeforeThePageOpens();
    const int result = next(address, bytes, protection);
    if (protection == PROT_NONE) QueryWhileThePageIsClosed();
    return result;
}
#endif

int main([[maybe_unused]] int argc, [[maybe_unused]] char** argv) {
    try {
#if defined(__linux__) || defined(_WIN32)
        return argc == 2 && std::string_view(argv[1]) == "--changes-in-progress" ? ChangesInProgressAreSeen() : TrappedPagesPassTheDriverChecks();
#else
        std::cout << "skipped, the read traps this test sets are the Linux and Windows ones\n";
        return Skipped;
#endif
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
