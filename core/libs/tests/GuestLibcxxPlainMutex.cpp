#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#ifndef _WIN32
#include "prx/libc/include/GuestWriteWatch.hpp"
#endif
#include "prx/libc/include/LibcxxPlainMutexForwards.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template <typename Fn>
bool ThrowsRuntimeError(Fn&& fn) {
    try {
        fn();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

struct PlainMutexForwardsGuard {
    static inline const LibcxxPlainMutexForwards_nid_no_patch validForwards{
        pthread_mutex_destroy_nid_postfix,
        pthread_mutex_lock_nid_postfix,
        pthread_mutex_trylock_nid_postfix,
        pthread_mutex_unlock_nid_postfix,
    };

    PlainMutexForwardsGuard() = default;
    ~PlainMutexForwardsGuard() { RegisterLibcxxPlainMutexForwards_nid_no_patch(&validForwards); }
    PlainMutexForwardsGuard(const PlainMutexForwardsGuard&) = delete;
    PlainMutexForwardsGuard& operator=(const PlainMutexForwardsGuard&) = delete;
};

class ProtectedPages {
public:
    explicit ProtectedPages(std::size_t count) : pageCount(count) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * pageCount, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr, "VirtualAlloc failed");
#else
        const long size = sysconf(_SC_PAGESIZE);
        Require(size > 0, "sysconf(_SC_PAGESIZE) failed");
        pageSize = static_cast<std::size_t>(size);
        void* mapped = mmap(nullptr, pageSize * pageCount, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED, "mmap failed");
        base = static_cast<unsigned char*>(mapped);
#endif
    }

    ~ProtectedPages() {
#ifdef _WIN32
        if (base) VirtualFree(base, 0, MEM_RELEASE);
#else
        if (base) munmap(base, pageSize * pageCount);
#endif
    }

    unsigned char* Page(std::size_t index) { return base + index * pageSize; }
    std::size_t PageSize() const { return pageSize; }

    void ProtectReadOnly(std::size_t index) {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(Page(index), pageSize, PAGE_READONLY, &previous) != 0, "VirtualProtect failed");
#else
        Require(mprotect(Page(index), pageSize, PROT_READ) == 0, "mprotect failed");
#endif
    }

private:
    unsigned char* base = nullptr;
    std::size_t pageSize = 0;
    std::size_t pageCount = 0;
};

std::uintptr_t g_hostWriteAddr = 0;
std::size_t g_hostWriteBytes = 0;
std::size_t g_hostWriteHits = 0;

void HostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_hostWriteAddr && bytes == g_hostWriteBytes) ++g_hostWriteHits;
    errno = EIO;
}

void TestHostWriteGuards() {
    auto expectRejected = [](auto&& fn, std::size_t expectedHits, const char* label) {
        g_hostWriteHits = 0;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&HostWriteHook);
        errno = EINVAL;
        bool threw = false;
        try {
            fn();
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        Require(threw, label);
        Require(errno == EINVAL, "rejected mutex op modified errno");
        Require(g_hostWriteHits == expectedHits, "unexpected HostWrite hook count for rejected mutex op");
    };

    {
        ProtectedPages pages(1);
        auto* roMutex = reinterpret_cast<PthreadMutex*>(pages.Page(0));
        *roMutex = nullptr;
        pages.ProtectReadOnly(0);

        g_hostWriteAddr = reinterpret_cast<std::uintptr_t>(roMutex);
        g_hostWriteBytes = sizeof(PthreadMutex);
        expectRejected([&] { _ZNSt3__15mutex4lockEv_nid_postfix(roMutex); }, 0, "read-only mutex lock not rejected");
        expectRejected([&] { static_cast<void>(_ZNSt3__15mutex8try_lockEv_nid_postfix(roMutex)); }, 0, "read-only mutex try_lock not rejected");
        expectRejected([&] { _ZNSt3__15mutex6unlockEv_nid_postfix(roMutex); }, 0, "read-only mutex unlock not rejected");
        expectRejected([&] { _ZNSt3__15mutexD1Ev_nid_postfix(roMutex); }, 1, "read-only mutex destructor not rejected");
        Require(*roMutex == nullptr, "read-only mutex mutated");
    }

    {
        ProtectedPages pages(1);
        auto* rwMutex = reinterpret_cast<PthreadMutex*>(pages.Page(0));
        *rwMutex = nullptr;

        g_hostWriteAddr = reinterpret_cast<std::uintptr_t>(rwMutex);
        g_hostWriteBytes = sizeof(PthreadMutex);
        g_hostWriteHits = 0;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&HostWriteHook);
        errno = EINVAL;
        _ZNSt3__15mutex4lockEv_nid_postfix(rwMutex);
        Require(errno == EINVAL && g_hostWriteHits == 0, "writable mutex lock unexpectedly invoked HostWrite");
        g_hostWriteHits = 0;
        errno = EINVAL;
        _ZNSt3__15mutex6unlockEv_nid_postfix(rwMutex);
        Require(errno == EINVAL && g_hostWriteHits == 0, "writable mutex unlock unexpectedly invoked HostWrite");
        g_hostWriteHits = 0;
        errno = EINVAL;
        Require(_ZNSt3__15mutex8try_lockEv_nid_postfix(rwMutex), "writable mutex try_lock failed");
        Require(errno == EINVAL && g_hostWriteHits == 0, "writable mutex try_lock unexpectedly invoked HostWrite");
        _ZNSt3__15mutex6unlockEv_nid_postfix(rwMutex);
        g_hostWriteHits = 0;
        errno = EINVAL;
        _ZNSt3__15mutexD1Ev_nid_postfix(rwMutex);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        Require(errno == EINVAL && g_hostWriteHits >= 1, "writable mutex destructor HostWrite/errno check failed");

#ifndef _WIN32
        if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(pages.Page(0), pages.PageSize());
            if (GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(reinterpret_cast<std::uintptr_t>(pages.Page(0)), pages.PageSize())) {
                *rwMutex = nullptr;
                _ZNSt3__15mutex4lockEv_nid_postfix(rwMutex);
                _ZNSt3__15mutex6unlockEv_nid_postfix(rwMutex);
                const PthreadMutex beforeDestroy = *rwMutex;
                Require(beforeDestroy != nullptr, "write-watched mutex lock did not initialize handle");
                const auto ignore = [](void*, std::uintptr_t, std::uintptr_t) {};
                GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(pages.Page(0)), pages.PageSize(), ignore, nullptr);
                GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(pages.Page(0)), pages.PageSize(), ignore, nullptr);
                errno = EINVAL;
                _ZNSt3__15mutexD1Ev_nid_postfix(rwMutex);
                Require(errno == EINVAL && *rwMutex != beforeDestroy, "write-watched mutex destructor failed");
            }
            GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(pages.Page(0), pages.PageSize());
        }
#endif
    }
}

}

int main() {
    static_assert(sizeof(PthreadMutex) == sizeof(std::uint64_t));
    PthreadMutex mutex = nullptr;
    *__error_nid_postfix() = 42;
    _ZNSt3__15mutex4lockEv_nid_postfix(&mutex);
    Require(mutex != nullptr, "libc++ mutex lock did not initialize the static pthread handle");
    Require(*__error_nid_postfix() == 42, "libc++ mutex lock changed guest errno");

    std::atomic<bool> otherAcquired{true};
    std::thread contender([&] {
        otherAcquired.store(_ZNSt3__15mutex8try_lockEv_nid_postfix(&mutex));
        if (otherAcquired.load()) _ZNSt3__15mutex6unlockEv_nid_postfix(&mutex);
    });
    contender.join();
    Require(!otherAcquired.load(), "libc++ mutex try_lock accepted another thread while held");

    std::atomic<bool> nonOwnerUnlockThrew{false};
    std::thread nonOwner([&] {
        try {
            _ZNSt3__15mutex6unlockEv_nid_postfix(&mutex);
        } catch (...) {
            nonOwnerUnlockThrew.store(true);
        }
    });
    nonOwner.join();
    Require(!nonOwnerUnlockThrew.load(), "libc++ mutex non-owner unlock threw");
    Require(mutex != nullptr, "libc++ mutex non-owner unlock changed the handle");
    bool heldDestroyThrew = false;
    try {
        _ZNSt3__15mutexD1Ev_nid_postfix(&mutex);
    } catch (...) {
        heldDestroyThrew = true;
    }
    Require(!heldDestroyThrew && mutex != nullptr, "libc++ mutex destruction while held did not ignore the pthread error");

    std::atomic<bool> attempted{false};
    std::atomic<bool> acquired{false};
    std::thread waiter([&] {
        attempted.store(true);
        _ZNSt3__15mutex4lockEv_nid_postfix(&mutex);
        acquired.store(true);
        _ZNSt3__15mutex6unlockEv_nid_postfix(&mutex);
    });
    while (!attempted.load()) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    const bool blocked = !acquired.load();
    _ZNSt3__15mutex6unlockEv_nid_postfix(&mutex);
    waiter.join();
    Require(blocked && acquired.load(), "libc++ mutex did not block then wake a waiter");

    Require(pthread_mutex_lock_nid_postfix(&mutex) == 0, "guest pthread could not lock native handle");
    std::thread other([&] { otherAcquired.store(_ZNSt3__15mutex8try_lockEv_nid_postfix(&mutex)); });
    other.join();
    Require(!otherAcquired.load(), "libc++ mutex did not share ownership with guest pthread");
    Require(pthread_mutex_unlock_nid_postfix(&mutex) == 0, "guest pthread could not unlock native handle");
    Require(_ZNSt3__15mutex8try_lockEv_nid_postfix(&mutex), "libc++ mutex try_lock failed after unlock");
    _ZNSt3__15mutex6unlockEv_nid_postfix(&mutex);
    _ZNSt3__15mutexD1Ev_nid_postfix(&mutex);

    auto throwsInvalidArgument = [](auto&& fn) {
        try {
            fn();
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    Require(throwsInvalidArgument([&] {
                _ZNSt3__15mutex4lockEv_nid_postfix(reinterpret_cast<PthreadMutex*>(std::uintptr_t{1}));
            }),
            "libc++ mutex accepted an unaligned guest address");
    for (PthreadMutex* badAddress : {
             static_cast<PthreadMutex*>(nullptr),
             reinterpret_cast<PthreadMutex*>(std::uintptr_t{0x10}),
         }) {
        Require(throwsInvalidArgument([&] { _ZNSt3__15mutex4lockEv_nid_postfix(badAddress); }),
                "libc++ mutex lock accepted an unwritable guest address");
        Require(throwsInvalidArgument([&] { static_cast<void>(_ZNSt3__15mutex8try_lockEv_nid_postfix(badAddress)); }),
                "libc++ mutex try_lock accepted an unwritable guest address");
        Require(throwsInvalidArgument([&] { _ZNSt3__15mutex6unlockEv_nid_postfix(badAddress); }),
                "libc++ mutex unlock accepted an unwritable guest address");
        Require(throwsInvalidArgument([&] { _ZNSt3__15mutexD1Ev_nid_postfix(badAddress); }),
                "libc++ mutex destructor accepted an unwritable guest address");
    }

    {
        static const LibcxxPlainMutexForwards_nid_no_patch partialForwards{
            pthread_mutex_destroy_nid_postfix,
            nullptr,
            nullptr,
            pthread_mutex_unlock_nid_postfix,
        };
        PlainMutexForwardsGuard guard;
        RegisterLibcxxPlainMutexForwards_nid_no_patch(&partialForwards);

        PthreadMutex partialMutex = nullptr;
        Require(ThrowsRuntimeError([&] { _ZNSt3__15mutex4lockEv_nid_postfix(&partialMutex); }),
                "libc++ mutex lock accepted a partial forward table");
        Require(ThrowsRuntimeError([&] { static_cast<void>(_ZNSt3__15mutex8try_lockEv_nid_postfix(&partialMutex)); }),
                "libc++ mutex try_lock accepted a partial forward table");
        Require(ThrowsRuntimeError([&] { _ZNSt3__15mutex6unlockEv_nid_postfix(&partialMutex); }),
                "libc++ mutex unlock accepted a partial forward table");
        Require(ThrowsRuntimeError([&] { _ZNSt3__15mutexD1Ev_nid_postfix(&partialMutex); }),
                "libc++ mutex destructor accepted a partial forward table");
    }

    {
        PlainMutexForwardsGuard guard;
        LibcxxPlainMutexForwards_nid_no_patch stackForwards = PlainMutexForwardsGuard::validForwards;
        RegisterLibcxxPlainMutexForwards_nid_no_patch(&stackForwards);
        stackForwards = {};

        PthreadMutex copiedMutex = nullptr;
        _ZNSt3__15mutex4lockEv_nid_postfix(&copiedMutex);
        Require(copiedMutex != nullptr, "libc++ mutex lock failed after caller forward table was zeroed");
        _ZNSt3__15mutex6unlockEv_nid_postfix(&copiedMutex);
        Require(_ZNSt3__15mutex8try_lockEv_nid_postfix(&copiedMutex),
                "libc++ mutex try_lock failed after caller forward table was zeroed");
        _ZNSt3__15mutex6unlockEv_nid_postfix(&copiedMutex);
        _ZNSt3__15mutexD1Ev_nid_postfix(&copiedMutex);

        RegisterLibcxxPlainMutexForwards_nid_no_patch(nullptr);
        PthreadMutex clearedMutex = nullptr;
        Require(ThrowsRuntimeError([&] { _ZNSt3__15mutex4lockEv_nid_postfix(&clearedMutex); }),
                "libc++ mutex lock accepted a null forward table");
        Require(ThrowsRuntimeError([&] { static_cast<void>(_ZNSt3__15mutex8try_lockEv_nid_postfix(&clearedMutex)); }),
                "libc++ mutex try_lock accepted a null forward table");
        Require(ThrowsRuntimeError([&] { _ZNSt3__15mutex6unlockEv_nid_postfix(&clearedMutex); }),
                "libc++ mutex unlock accepted a null forward table");
        Require(ThrowsRuntimeError([&] { _ZNSt3__15mutexD1Ev_nid_postfix(&clearedMutex); }),
                "libc++ mutex destructor accepted a null forward table");
    }

    PthreadMutex restoredMutex = nullptr;
    _ZNSt3__15mutex4lockEv_nid_postfix(&restoredMutex);
    Require(restoredMutex != nullptr, "libc++ mutex lock failed after forward restoration");
    _ZNSt3__15mutex6unlockEv_nid_postfix(&restoredMutex);
    Require(_ZNSt3__15mutex8try_lockEv_nid_postfix(&restoredMutex),
            "libc++ mutex try_lock failed after forward restoration");
    _ZNSt3__15mutex6unlockEv_nid_postfix(&restoredMutex);
    _ZNSt3__15mutexD1Ev_nid_postfix(&restoredMutex);
    TestHostWriteGuards();
    return 0;
}
