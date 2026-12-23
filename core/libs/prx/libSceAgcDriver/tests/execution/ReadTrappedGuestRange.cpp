#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <stdexcept>

#if defined(__linux__)
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int Skipped = 77;

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

#if defined(__linux__)
constexpr std::size_t Bytes = 64u * 1024u;
constexpr std::uint32_t ReadWrite = 0x04u;

std::atomic<unsigned> resolves{0};

void CountResolves(std::uintptr_t, std::uintptr_t) {
    resolves.fetch_add(1, std::memory_order_acq_rel);
}

int TrappedPagesPassTheDriverChecks() {
    if (!GuestWriteWatch::GuestWriteWatchSetReadTrapResolver_nid_postfix(&CountResolves)) {
        std::cout << "skipped, the host lacks the userfaultfd write watch read traps need\n";
        return Skipped;
    }
    void* memory = GuestArena::GuestArenaAllocate_nid_postfix(Bytes, Bytes);
    if (memory == nullptr) {
        std::cout << "skipped, the guest arena has no room for the test range\n";
        return Skipped;
    }
    GuestArena::GuestArenaCommit_nid_postfix(memory, Bytes, ReadWrite, Bytes);
    std::memset(memory, 0x5a, Bytes);
    const auto page = static_cast<std::size_t>(::getpagesize());
    const auto begin = reinterpret_cast<std::uintptr_t>(memory);
    const auto trapped = begin + page;
    const auto trappedBytes = 2u * page;
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(memory, Bytes);
    Require(GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(begin, Bytes), "the test range is not watched");
    Require(GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(trapped, trappedBytes), "the middle pages of the test range were not trapped");

    std::uintptr_t runEnd = 0;
    Require(GuestWriteWatch::GuestWriteWatchProtection_nid_postfix(trapped, begin + Bytes, &runEnd) == (PROT_READ | PROT_WRITE), "a trapped page did not report read-write");
    Require(runEnd == trapped + trappedBytes, "the trapped run did not end at the last trapped page");
    Require(GuestWriteWatch::GuestWriteWatchProtection_nid_postfix(begin, begin + Bytes, &runEnd) == -1, "an untrapped page reported a read trap protection");
    Require(runEnd == trapped, "the untrapped run did not end at the first trapped page");

    const auto* trappedPointer = reinterpret_cast<const void*>(trapped);
    AgcDriver::GuestMemory::CheckRange(trappedPointer, trappedBytes, page, true);
    Require(!AgcDriver::GuestMemory::Accessible(trappedPointer, trappedBytes, true), "a trapped range passes the gate of host imports and pins");
    AgcDriver::GuestMemory::CheckRange(memory, Bytes, page, true);
    Require(!AgcDriver::GuestMemory::Accessible(memory, Bytes, true), "a range around trapped pages passes the gate of host imports and pins");
    Require(resolves.load(std::memory_order_acquire) == 0u, "checking a trapped range ran its resolver");

    GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(trapped, trappedBytes);
    AgcDriver::GuestMemory::CheckRange(memory, Bytes, page, true);
    Require(static_cast<const std::uint8_t*>(memory)[page + 1u] == 0x5au, "a released trapped page lost its bytes");
    GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(memory, Bytes);
    GuestArena::GuestArenaReset_nid_postfix(memory, Bytes);
    GuestArena::GuestArenaRelease_nid_postfix(memory, Bytes);
    std::cout << "read-trapped guest pages pass the driver's access checks\n";
    return 0;
}
#endif

}

int main() {
    try {
#if defined(__linux__)
        return TrappedPagesPassTheDriverChecks();
#else
        std::cout << "skipped, the read traps this test sets are the Linux ones\n";
        return Skipped;
#endif
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
