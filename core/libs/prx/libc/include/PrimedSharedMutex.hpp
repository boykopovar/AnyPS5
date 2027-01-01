#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_PRIMEDSHAREDMUTEX_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_PRIMEDSHAREDMUTEX_HPP

#include <shared_mutex>

#ifdef _WIN32

struct _RTL_SRWLOCK;

extern "C" {

[[gnu::dllimport]] void AcquireSRWLockExclusive(_RTL_SRWLOCK* lock);
[[gnu::dllimport]] void AcquireSRWLockShared(_RTL_SRWLOCK* lock);
[[gnu::dllimport]] void ReleaseSRWLockExclusive(_RTL_SRWLOCK* lock);
[[gnu::dllimport]] void ReleaseSRWLockShared(_RTL_SRWLOCK* lock);
[[gnu::dllimport]] unsigned char TryAcquireSRWLockExclusive(_RTL_SRWLOCK* lock);
[[gnu::dllimport]] unsigned char TryAcquireSRWLockShared(_RTL_SRWLOCK* lock);

}

class PrimedSharedMutex {
public:
    constexpr PrimedSharedMutex() noexcept = default;
    PrimedSharedMutex(const PrimedSharedMutex&) = delete;
    PrimedSharedMutex& operator=(const PrimedSharedMutex&) = delete;

    void lock() noexcept { AcquireSRWLockExclusive(Native()); }
    bool try_lock() noexcept { return TryAcquireSRWLockExclusive(Native()) != 0; }
    void unlock() noexcept { ReleaseSRWLockExclusive(Native()); }
    void lock_shared() noexcept { AcquireSRWLockShared(Native()); }
    bool try_lock_shared() noexcept { return TryAcquireSRWLockShared(Native()) != 0; }
    void unlock_shared() noexcept { ReleaseSRWLockShared(Native()); }

private:
    _RTL_SRWLOCK* Native() noexcept { return reinterpret_cast<_RTL_SRWLOCK*>(&state); }

    void* state = nullptr;
};

#else

class PrimedSharedMutex : public std::shared_mutex {
public:
    PrimedSharedMutex() {
        lock();
        unlock();
    }
};

#endif

#endif
