#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <utility>
#include <vector>

#if defined(__linux__)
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

int main() {
    try {
#if defined(__linux__) || defined(_WIN32)
        return TrappedPagesPassTheDriverChecks();
#else
        std::cout << "skipped, the read traps this test sets are the Linux and Windows ones\n";
        return Skipped;
#endif
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
