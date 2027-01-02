#ifndef CORE_LIBS_PRX_LIBKERNEL_PTHREAD_RECURSIVETIMEDMUTEX_HPP
#define CORE_LIBS_PRX_LIBKERNEL_PTHREAD_RECURSIVETIMEDMUTEX_HPP

#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>

#ifdef _LIBCPP_VERSION
class RecursiveTimedMutex {
public:
    void lock() {
        acquire([&] { native.lock(); return true; });
    }
    bool try_lock() {
        return acquire([&] { return native.try_lock(); });
    }
    bool try_lock_for(std::chrono::microseconds timeout) {
        return acquire([&] { return native.try_lock_for(timeout); });
    }
    bool try_lock_until(std::chrono::system_clock::time_point deadline) {
        return acquire([&] { return native.try_lock_until(deadline); });
    }
    void unlock() {
        if (nested != 0) {
            --nested;
            return;
        }
        owner.store(std::thread::id{}, std::memory_order_relaxed);
        native.unlock();
    }

private:
    template<class TAcquire>
    bool acquire(TAcquire take) {
        const auto self = std::this_thread::get_id();
        if (owner.load(std::memory_order_relaxed) == self) {
            ++nested;
            return true;
        }
        if (!take()) return false;
        owner.store(self, std::memory_order_relaxed);
        return true;
    }

    std::timed_mutex native;
    std::atomic<std::thread::id> owner{};
    int nested = 0;
};
#elif defined(_WIN32)
class RecursiveTimedMutex : public std::recursive_timed_mutex {
public:
    RecursiveTimedMutex() = default;
    ~RecursiveTimedMutex() { pthread_mutex_destroy(native_handle()); }
};
#else
using RecursiveTimedMutex = std::recursive_timed_mutex;
#endif

#endif
