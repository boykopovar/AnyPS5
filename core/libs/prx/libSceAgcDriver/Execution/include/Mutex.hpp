#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_MUTEX_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_MUTEX_HPP

#include <atomic>
#include <cstdint>
#ifdef _WIN32
#include <thread>
#include "prx/libc/include/HostAddressWait.hpp"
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

inline void WaitWhile(const std::atomic<std::uint32_t>& word, std::uint32_t value) noexcept {
#ifdef _WIN32
    if (MutexDetail::AddressWaits()) {
        while (word.load(std::memory_order_relaxed) == value) {
            if (!HostAddressWait::HostAddressWait_nid_no_patch(MutexDetail::WordAddress(word), value)) std::this_thread::yield();
        }
        return;
    }
#endif
    word.wait(value, std::memory_order_relaxed);
}

inline void WakeOne(std::atomic<std::uint32_t>& word) noexcept {
#ifdef _WIN32
    if (MutexDetail::AddressWaits()) {
        HostAddressWait::HostAddressWakeOne_nid_no_patch(MutexDetail::WordAddress(word));
        return;
    }
#endif
    word.notify_one();
}

inline void WakeAll(std::atomic<std::uint32_t>& word) noexcept {
#ifdef _WIN32
    if (MutexDetail::AddressWaits()) {
        HostAddressWait::HostAddressWakeAll_nid_no_patch(MutexDetail::WordAddress(word));
        return;
    }
#endif
    word.notify_all();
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
