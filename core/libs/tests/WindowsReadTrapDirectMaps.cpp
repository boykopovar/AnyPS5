#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <thread>
#include <windows.h>

using namespace GuestWriteWatch;

namespace {

constexpr std::size_t Page = 4096;
constexpr std::size_t Block = 0x10000;
constexpr std::int64_t DirectMemoryEnd = 0x300000000;
constexpr int ReadWrite = 3;
constexpr std::uint8_t Fresh = 0x11;
constexpr std::uint8_t Stored = 0xab;

std::int64_t physical = 0;
std::uint8_t* firstView = nullptr;
std::uint8_t* lateView = nullptr;
std::thread lateMapper;
std::atomic<unsigned> resolved{0};
std::atomic<unsigned> resolvedUnderLock{0};
std::atomic<bool> lateMapped{false};
std::atomic<bool> lateTrapped{false};
std::atomic<bool> lateFailed{false};
std::atomic<bool> lateBlocked{false};
HANDLE lateStarted = nullptr;
HANDLE lateDone = nullptr;
GuestAllocations::Lease firstLease;
std::atomic<bool> pinWaited{false};
std::atomic<bool> trappedWhilePinned{false};

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

std::uint8_t* Map(std::int64_t start, std::size_t bytes) {
    void* address = nullptr;
    Require(sceKernelMapDirectMemory(&address, bytes, ReadWrite, 0, start, Block) == 0, "cannot map direct memory");
    return static_cast<std::uint8_t*>(address);
}

bool DirectLockFree() {
    const HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    Require(done != nullptr, "cannot create the probe event");
    std::thread([done] {
        static_cast<void>(DirectMemoryAliased_nid_postfix(reinterpret_cast<std::uintptr_t>(firstView), Page));
        SetEvent(done);
    }).detach();
    return WaitForSingleObject(done, 2000) == WAIT_OBJECT_0;
}

void Store(std::uintptr_t begin, std::uintptr_t end) {
    if (!DirectLockFree()) resolvedUnderLock.fetch_add(1);
    std::memset(reinterpret_cast<void*>(begin), Stored, end - begin);
    resolved.fetch_add(1);
}

void MapLate() {
    SetEvent(lateStarted);
    try {
        lateView = Map(physical + static_cast<std::int64_t>(Block), Block);
        std::memset(lateView, Fresh, Block);
        lateTrapped.store(GuestWriteWatchTrapReads_nid_postfix(reinterpret_cast<std::uintptr_t>(lateView), Page));
        lateMapped.store(true);
    } catch (const std::exception&) {
        lateFailed.store(true);
    }
    SetEvent(lateDone);
}

void StoreWhileMapping(std::uintptr_t begin, std::uintptr_t end) {
    if (!lateMapper.joinable()) {
        lateMapper = std::thread(&MapLate);
        Require(WaitForSingleObject(lateStarted, 5000) == WAIT_OBJECT_0, "the second thread did not start");
        lateBlocked.store(WaitForSingleObject(lateDone, 200) == WAIT_TIMEOUT);
    }
    Store(begin, end);
}

bool TrapWhilePinned(std::uintptr_t, std::size_t) {
    if (!pinWaited.exchange(true)) trappedWhilePinned.store(GuestWriteWatchTrapReads_nid_postfix(reinterpret_cast<std::uintptr_t>(firstView), Page));
    firstLease.clear();
    return true;
}

void CheckAlias() {
    Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(&Store), "cannot set the read trap resolver");
    firstView = Map(physical, 2 * Block);
    std::memset(firstView, Fresh, 2 * Block);
    Require(GuestWriteWatchTrapReads_nid_postfix(reinterpret_cast<std::uintptr_t>(firstView), Page), "a direct memory page was not trapped");
    const auto* second = Map(physical, 2 * Block);
    Require(resolved.load() == 1, "mapping direct memory again did not store the trap on its first mapping");
    Require(resolvedUnderLock.load() == 0, "mapping direct memory again ran the resolver under the direct memory lock");
    Require(firstView[0] == Stored && second[0] == Stored && second[Page] == Fresh, "the mappings of one direct memory range read different bytes");
}

void CheckConcurrent() {
    lateStarted = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    Require(lateStarted != nullptr, "cannot create the mapper start event");
    lateDone = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    Require(lateDone != nullptr, "cannot create the mapper event");
    Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(&StoreWhileMapping), "cannot set the read trap resolver");
    firstView = Map(physical, Block);
    std::memset(firstView, Fresh, Block);
    Require(GuestWriteWatchTrapReads_nid_postfix(reinterpret_cast<std::uintptr_t>(firstView), Page), "a direct memory page was not trapped");
    const auto* both = Map(physical, 2 * Block);
    Require(lateMapper.joinable(), "mapping direct memory again did not store the trap on its first mapping");
    lateMapper.join();
    Require(lateBlocked.load(), "a mapping of overlapping direct memory completed while a trap on it was being stored");
    Require(lateMapped.load() && !lateFailed.load(), "the second thread could not map direct memory");
    Require(resolvedUnderLock.load() == 0, "a mapping made during a trap resolution ran the resolver under the direct memory lock");
    Require(!lateTrapped.load() || resolved.load() == 2, "a trap on a mapping made during a trap resolution was not stored");
    Require(firstView[0] == Stored && both[0] == Stored, "the first mapping lost the stored bytes");
    Require(std::memcmp(lateView, both + Block, Block) == 0, "the mappings of one direct memory range read different bytes");
}

void CheckPinned() {
    Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(&Store), "cannot set the read trap resolver");
    firstView = Map(physical, Block);
    std::memset(firstView, Fresh, Block);
    firstLease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(&TrapWhilePinned);
    const auto* second = Map(physical, Block);
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(nullptr);
    Require(pinWaited.load(), "mapping direct memory again did not wait for its pinned first mapping");
    Require(resolvedUnderLock.load() == 0, "a trap set while a direct memory map waited for its first mapping was stored under the direct memory lock");
    Require(!trappedWhilePinned.load() && resolved.load() == 0, "a trap was set on a direct memory mapping after its traps were stored for a second mapping");
    Require(firstView[0] == Fresh && second[0] == Fresh, "the mappings of one direct memory range read different bytes");
}

void CheckSharedAliasLock() {
    SRWLOCK holderLock = SRWLOCK_INIT;
    std::atomic<bool> held{false};
    std::atomic<bool> mutating{false};
    static SRWLOCK* activeHolder = nullptr;
    static std::atomic<bool>* activeMutating = nullptr;
    activeHolder = &holderLock;
    activeMutating = &mutating;
    Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(+[](std::uintptr_t begin, std::uintptr_t end) {
        activeMutating->store(true, std::memory_order_release);
        AcquireSRWLockExclusive(activeHolder);
        Store(begin, end);
        ReleaseSRWLockExclusive(activeHolder);
    }), "cannot set the read trap resolver");
    firstView = Map(physical, 2 * Block);
    std::memset(firstView, Fresh, 2 * Block);
    Require(GuestWriteWatchTrapReads_nid_postfix(reinterpret_cast<std::uintptr_t>(firstView + Block), Page), "a direct memory page in the second block was not trapped");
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
                std::fprintf(stderr, "mapping a second direct memory alias waited for the resolver's lock inside the allocations lock\n");
                std::fflush(stderr);
                TerminateProcess(GetCurrentProcess(), 1);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    });
    while (!held.load(std::memory_order_acquire)) std::this_thread::yield();
    const auto* second = Map(physical, Block);
    finished.store(true, std::memory_order_release);
    device.join();
    watchdog.join();
    Require(leased.load() && resolved.load() == 1, "mapping a second alias did not resolve the outside trap before acquiring the lock");
    Require(resolvedUnderLock.load() == 0, "mapping a second alias ran the resolver under the direct memory lock");
    Require(firstView[Block] == Stored && second[0] == Fresh, "the mappings of one direct memory range read unexpected bytes");
}

}

int main(int argc, char** argv) {
    try {
        Require(argc == 2, "expected alias, concurrent, pinned or sharedaliaslock");
        const std::string mode = argv[1];
        Require(mode == "alias" || mode == "concurrent" || mode == "pinned" || mode == "sharedaliaslock", "expected alias, concurrent, pinned or sharedaliaslock");
        Require(sceKernelAllocateDirectMemory(0, DirectMemoryEnd, 2 * Block, Block, 0, &physical) == 0, "cannot allocate direct memory");
        if (mode == "alias") CheckAlias();
        else if (mode == "concurrent") CheckConcurrent();
        else if (mode == "sharedaliaslock") CheckSharedAliasLock();
        else CheckPinned();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        std::fflush(stderr);
        TerminateProcess(GetCurrentProcess(), 1);
    }
    return 0;
}
