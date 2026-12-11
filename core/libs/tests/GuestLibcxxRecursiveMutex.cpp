#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#ifndef _WIN32
#include "prx/libc/include/GuestWriteWatch.hpp"
#endif
#include "prx/libkernel/include/Api.hpp"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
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
    if (!condition) throw std::runtime_error(message);
}

std::uintptr_t g_hostWriteAddr = 0;
std::size_t g_hostWriteBytes = 0;
std::size_t g_hostWriteHits = 0;

void HostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_hostWriteAddr && bytes == g_hostWriteBytes) ++g_hostWriteHits;
    errno = EIO;
}

class MappedPage {
public:
    MappedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        bytes = info.dwPageSize;
        data = VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(data != nullptr, "allocate mapped page");
#else
        const long pageSize = sysconf(_SC_PAGESIZE);
        Require(pageSize > 0, "query page size");
        bytes = static_cast<std::size_t>(pageSize);
        data = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(data != MAP_FAILED, "allocate mapped page");
#endif
    }
    ~MappedPage() {
#ifdef _WIN32
        VirtualFree(data, 0, MEM_RELEASE);
#else
        munmap(data, bytes);
#endif
    }
    void Protect() {
#ifdef _WIN32
        DWORD previous{};
        Require(VirtualProtect(data, bytes, PAGE_READONLY, &previous) != 0, "protect page");
#else
        Require(mprotect(data, bytes, PROT_READ) == 0, "protect page");
#endif
    }
    void* Data() const { return data; }
    std::size_t Size() const { return bytes; }

private:
    void* data = nullptr;
    std::size_t bytes = 0;
};

void TestHostWriteGuards() {
    auto expectRejected = [](auto&& fn, std::size_t expectedHits, const char* label) {
        g_hostWriteHits = 0;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&HostWriteHook);
        errno = EINVAL;
        bool rejected = false;
        try {
            fn();
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        Require(rejected, label);
        Require(errno == EINVAL, "rejected recursive mutex op modified errno");
        Require(g_hostWriteHits == expectedHits, "unexpected HostWrite hook count for rejected recursive mutex op");
    };

    MappedPage roPage;
    auto* roMutex = static_cast<PthreadMutex*>(roPage.Data());
    *roMutex = nullptr;
    roPage.Protect();
    g_hostWriteAddr = reinterpret_cast<std::uintptr_t>(roMutex);
    g_hostWriteBytes = sizeof(PthreadMutex);
    expectRejected([&] { _ZNSt3__115recursive_mutexC1Ev_nid_postfix(roMutex); }, 1, "read-only recursive mutex constructor not rejected");
    expectRejected([&] { _ZNSt3__115recursive_mutexD1Ev_nid_postfix(roMutex); }, 1, "read-only recursive mutex destructor not rejected");
    expectRejected([&] { _ZNSt3__115recursive_mutex4lockEv_nid_postfix(roMutex); }, 0, "read-only recursive mutex lock not rejected");
    expectRejected([&] { static_cast<void>(_ZNSt3__115recursive_mutex8try_lockEv_nid_postfix(roMutex)); }, 0, "read-only recursive mutex try_lock not rejected");
    expectRejected([&] { _ZNSt3__115recursive_mutex6unlockEv_nid_postfix(roMutex); }, 0, "read-only recursive mutex unlock not rejected");
    Require(*roMutex == nullptr, "read-only recursive mutex mutated");

    MappedPage rwPage;
    auto* rwMutex = static_cast<PthreadMutex*>(rwPage.Data());
    *rwMutex = nullptr;
    g_hostWriteAddr = reinterpret_cast<std::uintptr_t>(rwMutex);
    g_hostWriteBytes = sizeof(PthreadMutex);
    g_hostWriteHits = 0;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&HostWriteHook);
    errno = EINVAL;
    _ZNSt3__115recursive_mutexC1Ev_nid_postfix(rwMutex);
    Require(errno == EINVAL && g_hostWriteHits >= 1 && *rwMutex != nullptr, "writable recursive mutex constructor guarded with HostWrite and preserved errno");
    g_hostWriteHits = 0;
    errno = EINVAL;
    _ZNSt3__115recursive_mutex4lockEv_nid_postfix(rwMutex);
    Require(errno == EINVAL && g_hostWriteHits == 0, "writable recursive mutex lock unexpectedly invoked HostWrite");
    g_hostWriteHits = 0;
    errno = EINVAL;
    Require(_ZNSt3__115recursive_mutex8try_lockEv_nid_postfix(rwMutex), "writable recursive mutex try_lock failed");
    Require(errno == EINVAL && g_hostWriteHits == 0, "writable recursive mutex try_lock unexpectedly invoked HostWrite");
    g_hostWriteHits = 0;
    errno = EINVAL;
    _ZNSt3__115recursive_mutex6unlockEv_nid_postfix(rwMutex);
    _ZNSt3__115recursive_mutex6unlockEv_nid_postfix(rwMutex);
    Require(errno == EINVAL && g_hostWriteHits == 0, "writable recursive mutex unlock unexpectedly invoked HostWrite");
    g_hostWriteHits = 0;
    errno = EINVAL;
    _ZNSt3__115recursive_mutexD1Ev_nid_postfix(rwMutex);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    Require(errno == EINVAL && g_hostWriteHits >= 1, "writable recursive mutex destructor guarded with HostWrite and preserved errno");

#ifndef _WIN32
    if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(rwPage.Data(), rwPage.Size());
        if (GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(reinterpret_cast<std::uintptr_t>(rwPage.Data()), rwPage.Size())) {
            *rwMutex = nullptr;
            const auto ignore = [](void*, std::uintptr_t, std::uintptr_t) {};
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(rwPage.Data()), rwPage.Size(), ignore, nullptr);
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(rwPage.Data()), rwPage.Size(), ignore, nullptr);
            errno = EINVAL;
            _ZNSt3__115recursive_mutexC1Ev_nid_postfix(rwMutex);
            Require(errno == EINVAL && *rwMutex != nullptr, "write-watched recursive mutex constructor failed");
            const PthreadMutex beforeDestroy = *rwMutex;
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(rwPage.Data()), rwPage.Size(), ignore, nullptr);
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(rwPage.Data()), rwPage.Size(), ignore, nullptr);
            errno = EINVAL;
            _ZNSt3__115recursive_mutexD1Ev_nid_postfix(rwMutex);
            Require(errno == EINVAL && *rwMutex != beforeDestroy, "write-watched recursive mutex destructor failed");
        }
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(rwPage.Data(), rwPage.Size());
    }
#endif
}

}

int main() {
    static_assert(sizeof(PthreadMutex) == sizeof(std::uint64_t));
    PthreadMutex mutex = nullptr;
    _ZNSt3__115recursive_mutexC1Ev_nid_postfix(&mutex);
    Require(mutex != nullptr, "libc++ recursive mutex constructor did not create a pthread mutex");

    *__error_nid_postfix() = 42;
    _ZNSt3__115recursive_mutex4lockEv_nid_postfix(&mutex);
    _ZNSt3__115recursive_mutex4lockEv_nid_postfix(&mutex);
    Require(_ZNSt3__115recursive_mutex8try_lockEv_nid_postfix(&mutex), "libc++ recursive mutex rejected a third lock by its owner");
    _ZNSt3__115recursive_mutex6unlockEv_nid_postfix(&mutex);
    _ZNSt3__115recursive_mutex6unlockEv_nid_postfix(&mutex);
    _ZNSt3__115recursive_mutex6unlockEv_nid_postfix(&mutex);
    Require(*__error_nid_postfix() == 42, "libc++ recursive mutex changed guest errno on success");

    _ZNSt3__115recursive_mutex4lockEv_nid_postfix(&mutex);
    std::atomic<bool> otherAcquired{true};
    std::thread contender([&] {
        otherAcquired.store(_ZNSt3__115recursive_mutex8try_lockEv_nid_postfix(&mutex));
        if (otherAcquired.load()) _ZNSt3__115recursive_mutex6unlockEv_nid_postfix(&mutex);
    });
    contender.join();
    Require(!otherAcquired.load(), "libc++ recursive mutex try_lock accepted a different thread");

    std::atomic<bool> nonOwnerUnlockThrew{false};
    std::thread nonOwner([&] {
        try {
            _ZNSt3__115recursive_mutex6unlockEv_nid_postfix(&mutex);
        } catch (...) {
            nonOwnerUnlockThrew.store(true);
        }
    });
    nonOwner.join();
    Require(!nonOwnerUnlockThrew.load(), "libc++ recursive mutex non-owner unlock threw");
    bool heldDestroyThrew = false;
    try {
        _ZNSt3__115recursive_mutexD1Ev_nid_postfix(&mutex);
    } catch (...) {
        heldDestroyThrew = true;
    }
    Require(!heldDestroyThrew && mutex != nullptr, "libc++ recursive mutex destruction while held did not ignore the pthread error");

    std::atomic<bool> attempted{false};
    std::atomic<bool> acquired{false};
    std::thread waiter([&] {
        attempted.store(true);
        _ZNSt3__115recursive_mutex4lockEv_nid_postfix(&mutex);
        acquired.store(true);
        _ZNSt3__115recursive_mutex6unlockEv_nid_postfix(&mutex);
    });
    while (!attempted.load()) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    const bool blocked = !acquired.load();
    _ZNSt3__115recursive_mutex6unlockEv_nid_postfix(&mutex);
    waiter.join();
    Require(blocked && acquired.load(), "libc++ recursive mutex did not block then wake a second thread");

    Require(pthread_mutex_lock_nid_postfix(&mutex) == 0, "guest pthread could not lock the libc++ native handle");
    Require(_ZNSt3__115recursive_mutex8try_lockEv_nid_postfix(&mutex), "libc++ recursive mutex could not relock its pthread native handle");
    _ZNSt3__115recursive_mutex6unlockEv_nid_postfix(&mutex);
    Require(pthread_mutex_unlock_nid_postfix(&mutex) == 0, "guest pthread could not unlock the libc++ native handle");

    _ZNSt3__115recursive_mutexD1Ev_nid_postfix(&mutex);
    bool invalidRejected = false;
    try {
        _ZNSt3__115recursive_mutexC1Ev_nid_postfix(reinterpret_cast<PthreadMutex*>(std::uintptr_t{1}));
    } catch (const std::invalid_argument&) {
        invalidRejected = true;
    }
    Require(invalidRejected, "libc++ recursive mutex accepted an unaligned guest address");
    TestHostWriteGuards();
    return 0;
}
