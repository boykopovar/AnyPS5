#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <system_error>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

struct WorkerState {
    std::atomic<bool> release{false};
    std::atomic<bool> finished{false};
};

void* APS5_VABI Worker(void* opaque) {
    auto* state = static_cast<WorkerState*>(opaque);
    while (!state->release.load()) std::this_thread::yield();
    state->finished.store(true);
    return nullptr;
}

void CheckEmpty() {
    Pthread empty = nullptr;
    for (const auto call : {_ZNSt3__16thread4joinEv_nid_postfix, _ZNSt3__16thread6detachEv_nid_postfix}) {
        bool rejected = false;
        try {
            call(&empty);
        } catch (const std::system_error& error) {
            rejected = error.code().value() == EINVAL;
        }
        Require(rejected && empty == nullptr, "empty thread must report EINVAL");
    }
    _ZNSt3__16threadD1Ev_nid_postfix(&empty);
}

void CheckJoin() {
    Pthread self = pthread_self_nid_postfix();
    Require(self != nullptr, "find current guest thread");
    bool selfJoinRejected = false;
    try {
        _ZNSt3__16thread4joinEv_nid_postfix(&self);
    } catch (const std::system_error& error) {
        selfJoinRejected = error.code().value() != 0;
    }
    Require(selfJoinRejected && self == pthread_self_nid_postfix(), "failed join retains thread handle");

    WorkerState state;
    Pthread thread = nullptr;
    Require(pthread_create_nid_postfix(&thread, nullptr, Worker, &state) == 0, "create joinable thread");
    state.release.store(true);
    _ZNSt3__16thread4joinEv_nid_postfix(&thread);
    Require(thread == nullptr && state.finished.load(), "join waits and clears thread handle");
    _ZNSt3__16threadD1Ev_nid_postfix(&thread);
}

void CheckDetach() {
    WorkerState state;
    Pthread thread = nullptr;
    Require(pthread_create_nid_postfix(&thread, nullptr, Worker, &state) == 0, "create detachable thread");
    _ZNSt3__16thread6detachEv_nid_postfix(&thread);
    Require(thread == nullptr, "detach clears thread handle");
    state.release.store(true);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!state.finished.load() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Require(state.finished.load(), "detached thread finishes");
    _ZNSt3__16threadD1Ev_nid_postfix(&thread);
}

int g_hostWrites = 0;

void ClobberHostWrite(std::uintptr_t, std::size_t) {
    ++g_hostWrites;
    errno = 99;
}

void CheckInvalidThreadAddresses() {
#ifdef _WIN32
    SYSTEM_INFO sysInfo{};
    GetSystemInfo(&sysInfo);
    const std::size_t pageSize = sysInfo.dwPageSize;
    void* const readOnlyPage = VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Require(readOnlyPage != nullptr, "allocate read-only thread page");
    DWORD oldProtect = 0;
    Require(VirtualProtect(readOnlyPage, pageSize, PAGE_READONLY, &oldProtect) != 0, "protect thread page read-only");
#else
    const long rawPageSize = sysconf(_SC_PAGESIZE);
    Require(rawPageSize > 0, "query page size");
    const std::size_t pageSize = static_cast<std::size_t>(rawPageSize);
    void* const readOnlyPage = mmap(nullptr, pageSize, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(readOnlyPage != MAP_FAILED, "allocate read-only thread page");
#endif
    Pthread alignedStorage = nullptr;
    auto* const misaligned = reinterpret_cast<Pthread*>(reinterpret_cast<std::uintptr_t>(&alignedStorage) + 1);
    auto* const unmapped = reinterpret_cast<Pthread*>(static_cast<std::uintptr_t>(0x10));
    auto* const readOnly = static_cast<Pthread*>(readOnlyPage);

    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberHostWrite);
    for (Pthread* const bad : {misaligned, unmapped, readOnly}) {
        for (const auto call : {_ZNSt3__16thread4joinEv_nid_postfix, _ZNSt3__16thread6detachEv_nid_postfix, _ZNSt3__16threadD1Ev_nid_postfix}) {
            g_hostWrites = 0;
            errno = 71;
            bool rejected = false;
            try {
                call(bad);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            Require(rejected, "invalid thread address must throw invalid_argument");
            Require(errno == 71, "CheckedLibcxxThread must preserve errno");
            if (bad != misaligned)
                Require(g_hostWrites > 0, "CheckedLibcxxThread must open HostWrite");
        }
    }
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
#ifdef _WIN32
    Require(VirtualFree(readOnlyPage, 0, MEM_RELEASE) != 0, "free read-only thread page");
#else
    Require(munmap(readOnlyPage, pageSize) == 0, "free read-only thread page");
#endif
}

}

int main() {
    CheckEmpty();
    CheckJoin();
    CheckDetach();
    CheckInvalidThreadAddresses();
}
