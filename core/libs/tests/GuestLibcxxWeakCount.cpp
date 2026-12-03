#include "prx/libc/include/LibcxxWeakCount.hpp"
#include <array>
#include <atomic>
#include <barrier>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

struct GuestControl {
    virtual ~GuestControl() = default;
    virtual void APS5_VABI OnZeroShared() { wrongSlot = true; }
    virtual const void* APS5_VABI GetDeleter(const void*) { wrongSlot = true; return nullptr; }
    virtual void APS5_VABI OnZeroSharedWeak() { ++cleanups; }

    std::uint64_t shared = 0;
    std::int64_t weak = 0;
    std::atomic<unsigned> cleanups{0};
    std::atomic<bool> wrongSlot{false};
};

LibcxxWeakCount* Guest(GuestControl& control) {
    return reinterpret_cast<LibcxxWeakCount*>(&control);
}

constexpr auto Lock = _ZNSt3__119__shared_weak_count4lockEv_nid_postfix;
constexpr auto Release = _ZNSt3__119__shared_weak_count14__release_weakEv_nid_postfix;

bool CountsAndCallback() {
    GuestControl control;
    control.weak = 1;
    if (Lock(Guest(control)) != Guest(control) || control.shared != 1 || control.weak != 1) return false;
    constexpr auto wideCount = UINT64_C(1) << 32;
    control.shared = wideCount;
    if (Lock(Guest(control)) != Guest(control) || control.shared != wideCount + 1) return false;
    control.shared = UINT64_MAX;
    if (Lock(Guest(control)) || control.shared != UINT64_MAX) return false;
    Release(Guest(control));
    if (control.weak != 0 || control.cleanups != 0) return false;
    Release(Guest(control));
    return control.cleanups == 1 && !control.wrongSlot && control.weak == -1 && control.shared == UINT64_MAX;
}

template <std::size_t OwnerCount>
bool ConcurrentOwners() {
    GuestControl live;
    GuestControl expired;
    std::array<std::thread, OwnerCount> workers;
    expired.shared = UINT64_MAX;
    expired.weak = workers.size() - 1;
    std::atomic<unsigned> acquired{0};
    std::barrier releaseTogether(OwnerCount);
    for (auto& worker : workers) {
        worker = std::thread([&] {
            if (Lock(Guest(live)) == Guest(live)) ++acquired;
            releaseTogether.arrive_and_wait();
            Release(Guest(expired));
        });
    }
    for (auto& worker : workers) worker.join();
    return acquired == workers.size() && live.shared == workers.size() && expired.weak == -1
        && expired.cleanups == 1 && !expired.wrongSlot;
}

template <typename TAction>
bool RejectsInvalidArgument(TAction action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

struct GuardedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 4096;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        if (!base) std::abort();
        DWORD previous = 0;
        if (VirtualProtect(base, pageSize, PAGE_READONLY, &previous) == 0 ||
            VirtualProtect(base + pageSize * 2, pageSize, PAGE_NOACCESS, &previous) == 0)
            std::abort();
#else
        const long size = sysconf(_SC_PAGESIZE);
        pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096;
        void* mapped = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped == MAP_FAILED) std::abort();
        base = static_cast<unsigned char*>(mapped);
        if (mprotect(base, pageSize, PROT_READ) != 0 ||
            mprotect(base + pageSize * 2, pageSize, PROT_NONE) != 0)
            std::abort();
#endif
    }

    ~GuardedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 3);
#endif
    }

    unsigned char* ReadOnly() const { return base; }
    unsigned char* Guard() const { return base + pageSize * 2; }
};

bool GuardedPointersAndCallbacks() {
    GuardedPages pages;
    alignas(LibcxxWeakCount) std::array<unsigned char, sizeof(LibcxxWeakCount) * 2> alignedStorage{};
    auto* unaligned = reinterpret_cast<LibcxxWeakCount*>(alignedStorage.data() + 1);
    auto* guardControl = reinterpret_cast<LibcxxWeakCount*>(pages.Guard());
    auto* roControl = reinterpret_cast<LibcxxWeakCount*>(pages.ReadOnly());
    auto* straddlingControl = reinterpret_cast<LibcxxWeakCount*>(pages.Guard() - alignof(LibcxxWeakCount));

    errno = EAGAIN;
    std::array<const void*, 5> nonExecVtable{nullptr, nullptr, nullptr, nullptr, pages.ReadOnly()};
    LibcxxWeakCount badVtableControl{};
    badVtableControl.vtable = nonExecVtable.data();
    badVtableControl.sharedOwners = UINT64_MAX;
    badVtableControl.weakOwners = 0;
    if (!RejectsInvalidArgument([&] { _ZNSt3__119__shared_weak_count14__release_weakEv_nid_postfix(&badVtableControl); }) ||
        errno != EAGAIN || badVtableControl.weakOwners != 0)
        return false;

    for (LibcxxWeakCount* invalid : {static_cast<LibcxxWeakCount*>(nullptr), unaligned, guardControl, roControl, straddlingControl}) {
        if (!RejectsInvalidArgument([&] { (void)_ZNSt3__119__shared_weak_count4lockEv_nid_postfix(invalid); }) || errno != EAGAIN) return false;
        if (!RejectsInvalidArgument([&] { _ZNSt3__119__shared_weak_count14__release_weakEv_nid_postfix(invalid); }) || errno != EAGAIN) return false;
    }

    badVtableControl.vtable = pages.Guard();
    if (!RejectsInvalidArgument([&] { _ZNSt3__119__shared_weak_count14__release_weakEv_nid_postfix(&badVtableControl); }) ||
        errno != EAGAIN || badVtableControl.weakOwners != 0)
        return false;

    badVtableControl.vtable = pages.Guard() - sizeof(void*);
    if (!RejectsInvalidArgument([&] { _ZNSt3__119__shared_weak_count14__release_weakEv_nid_postfix(&badVtableControl); }) ||
        errno != EAGAIN || badVtableControl.weakOwners != 0)
        return false;

    std::array<const void*, 5> nullSlotVtable{};
    badVtableControl.vtable = nullSlotVtable.data();
    if (!RejectsInvalidArgument([&] { _ZNSt3__119__shared_weak_count14__release_weakEv_nid_postfix(&badVtableControl); }) ||
        errno != EAGAIN || badVtableControl.weakOwners != 0)
        return false;

    badVtableControl.vtable = nonExecVtable.data();
    badVtableControl.weakOwners = 1;
    _ZNSt3__119__shared_weak_count14__release_weakEv_nid_postfix(&badVtableControl);
    if (badVtableControl.weakOwners != 0 || errno != EAGAIN) return false;
    if (!RejectsInvalidArgument([&] { _ZNSt3__119__shared_weak_count14__release_weakEv_nid_postfix(&badVtableControl); }) ||
        errno != EAGAIN || badVtableControl.weakOwners != 0)
        return false;

    return true;
}

}

int main() {
    if (!CountsAndCallback()) {
        std::fputs("weak reference count or cleanup slot mismatch\n", stderr);
        return 1;
    }
    if (!ConcurrentOwners<2>() || !ConcurrentOwners<8>()) {
        std::fputs("concurrent promotions or final release mismatch\n", stderr);
        return 1;
    }
    if (!GuardedPointersAndCallbacks()) {
        std::fputs("guarded weak count pointer or callback check failed\n", stderr);
        return 1;
    }
    return 0;
}
