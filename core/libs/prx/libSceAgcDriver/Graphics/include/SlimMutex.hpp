#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_SLIMMUTEX_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_SLIMMUTEX_HPP

#include <atomic>
#include <cstdint>
#include "prx/libSceAgcDriver/Execution/include/Mutex.hpp"
#include "prx/libc/include/PreciseWait.hpp"

namespace AgcDriver::Graphics {

class SlimMutex {
public:
    SlimMutex() = default;
    SlimMutex(const SlimMutex&) = delete;
    SlimMutex& operator=(const SlimMutex&) = delete;

    void lock() {
        if (try_lock()) return;
        for (unsigned spins = 0; spins < 128; ++spins) {
            PreciseSpinPause();
            if (state.load(std::memory_order_relaxed) == Unlocked && try_lock()) return;
        }
        while (state.exchange(Contended, std::memory_order_acquire) != Unlocked) WaitWhile(state, Contended);
    }
    bool try_lock() {
        std::uint32_t expected = Unlocked;
        return state.load(std::memory_order_relaxed) == Unlocked && state.compare_exchange_strong(expected, Locked, std::memory_order_acquire, std::memory_order_relaxed);
    }
    void unlock() {
        if (state.exchange(Unlocked, std::memory_order_release) == Contended) WakeOne(state);
    }

private:
    static constexpr std::uint32_t Unlocked = 0;
    static constexpr std::uint32_t Locked = 1;
    static constexpr std::uint32_t Contended = 2;
    std::atomic<std::uint32_t> state{Unlocked};
};

}

#endif
