#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_MUTEX_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_MUTEX_HPP

#include <atomic>
#include <cstdint>
#ifdef _WIN32
#include <thread>
#include "prx/libc/include/HostAddressWait.hpp"
#endif
#ifdef __linux__
#include <cerrno>
#include <cstdio>
#include <immintrin.h>
#include <linux/futex.h>
#include <sched.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace AgcDriver {

#ifdef _WIN32
namespace MutexDetail {

static_assert(sizeof(std::atomic<std::uint32_t>) == sizeof(std::uint32_t) && std::atomic<std::uint32_t>::is_always_lock_free);

inline volatile std::uint32_t* WordAddress(const std::atomic<std::uint32_t>& word) noexcept {
    return reinterpret_cast<volatile std::uint32_t*>(const_cast<std::atomic<std::uint32_t>*>(&word));
}

inline bool AddressWaits() noexcept {
    static const bool available = HostAddressWait::HostAddressWaitAvailable_nid_no_patch();
    return available;
}

}
#endif

#ifdef __linux__
namespace MutexDetail {

static_assert(sizeof(std::atomic<std::uint32_t>) == sizeof(std::uint32_t) && std::atomic<std::uint32_t>::is_always_lock_free);

inline long Futex(const std::atomic<std::uint32_t>& word, int operation, std::uint32_t value) noexcept {
    return ::syscall(SYS_futex, reinterpret_cast<const std::uint32_t*>(&word), operation, value, nullptr, nullptr, 0);
}

inline void ReportRefusedWait(int error) noexcept {
    static std::atomic_flag reported;
    if (!reported.test_and_set(std::memory_order_relaxed))
        std::fprintf(stderr, "[lock] the kernel refused to wait on a driver lock word (errno %d); polling it instead\n", error);
}

}
#endif

inline void WaitWhile(const std::atomic<std::uint32_t>& word, std::uint32_t value) noexcept {
#ifdef _WIN32
    if (MutexDetail::AddressWaits()) {
        while (word.load(std::memory_order_relaxed) == value) {
            if (!HostAddressWait::HostAddressWait_nid_no_patch(MutexDetail::WordAddress(word), value)) std::this_thread::yield();
        }
        return;
    }
#endif
#ifdef __linux__
    constexpr int Pauses = 12;
    constexpr int Spins = 16;
    for (int spin = 0; spin < Spins; ++spin) {
        if (word.load(std::memory_order_relaxed) != value) return;
        if (spin < Pauses) _mm_pause();
        else ::sched_yield();
    }
    while (word.load(std::memory_order_relaxed) == value) {
        if (MutexDetail::Futex(word, FUTEX_WAIT_PRIVATE, value) == 0) continue;
        const int error = errno;
        if (error == EAGAIN || error == EINTR) continue;
        MutexDetail::ReportRefusedWait(error);
        ::sched_yield();
    }
#else
    word.wait(value, std::memory_order_relaxed);
#endif
}

inline void WakeOne(std::atomic<std::uint32_t>& word) noexcept {
#ifdef _WIN32
    if (MutexDetail::AddressWaits()) {
        HostAddressWait::HostAddressWakeOne_nid_no_patch(MutexDetail::WordAddress(word));
        return;
    }
#endif
#ifdef __linux__
    MutexDetail::Futex(word, FUTEX_WAKE_PRIVATE, 1);
#else
    word.notify_one();
#endif
}

inline void WakeAll(std::atomic<std::uint32_t>& word) noexcept {
#ifdef _WIN32
    if (MutexDetail::AddressWaits()) {
        HostAddressWait::HostAddressWakeAll_nid_no_patch(MutexDetail::WordAddress(word));
        return;
    }
#endif
#ifdef __linux__
    MutexDetail::Futex(word, FUTEX_WAKE_PRIVATE, INT32_MAX);
#else
    word.notify_all();
#endif
}

class Mutex {
public:
    constexpr Mutex() noexcept = default;
    Mutex(const Mutex&) = delete;
    Mutex& operator=(const Mutex&) = delete;

    void lock() noexcept {
        if (!try_lock()) lockContended();
    }

    bool try_lock() noexcept {
        std::uint32_t expected = Unlocked;
        return state.compare_exchange_strong(expected, Locked, std::memory_order_acquire, std::memory_order_relaxed);
    }

    void unlock() noexcept {
        if (state.exchange(Unlocked, std::memory_order_release) == Contended) WakeOne(state);
    }

private:
    static constexpr std::uint32_t Unlocked = 0;
    static constexpr std::uint32_t Locked = 1;
    static constexpr std::uint32_t Contended = 2;

    [[gnu::noinline]] void lockContended() noexcept {
        while (state.exchange(Contended, std::memory_order_acquire) != Unlocked) WaitWhile(state, Contended);
    }

    std::atomic<std::uint32_t> state{Unlocked};
};

inline const void* CurrentThreadToken() noexcept {
#if defined(_WIN32) && defined(__x86_64__) && defined(__GNUC__)
    const void* block;
    __asm__("movq %%gs:0x30, %0" : "=r"(block));
    return block;
#else
    thread_local char token;
    return &token;
#endif
}

}

#endif
