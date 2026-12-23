#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
#include <thread>

namespace {

constexpr int guestEinval = 22;
constexpr int guestEtimedout = 60;
constexpr std::chrono::milliseconds settle{50};
constexpr std::chrono::milliseconds waitLength{600};
constexpr std::chrono::milliseconds waitTolerance{20};
constexpr std::chrono::milliseconds destroyLimit{300};
constexpr std::chrono::seconds returnLimit{10};

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", message);
    std::fflush(stderr);
    std::_Exit(1);
}

void DestroyWhileWaited(std::uintptr_t* sem) {
    auto destroy = std::async(std::launch::async, [sem] { return sem_destroy_nid_postfix(sem); });
    Require(destroy.wait_for(destroyLimit) == std::future_status::ready, "sem_destroy waited for a thread that waits on the semaphore");
    Require(destroy.get() == 0, "sem_destroy failed while a thread waits on the semaphore");
    *__error_nid_postfix() = 0;
    Require(sem_post_nid_postfix(sem) == -1 && *__error_nid_postfix() == guestEinval, "sem_post on the destroyed semaphore did not report EINVAL");
}

void UntimedWait() {
    static std::uintptr_t sem = 0;
    static std::atomic<bool> entered{false};
    static std::atomic<bool> returned{false};
    Require(sem_init_nid_postfix(&sem, 0, 0) == 0, "the semaphore was not initialized");
    std::thread([] {
        entered.store(true);
        sem_wait_nid_postfix(&sem);
        returned.store(true);
    }).detach();
    while (!entered.load()) std::this_thread::yield();
    std::this_thread::sleep_for(settle);
    DestroyWhileWaited(&sem);
    std::this_thread::sleep_for(settle);
    Require(!returned.load(), "sem_wait returned because its semaphore was destroyed");
}

void TimedWait() {
    std::uintptr_t sem = 0;
    Require(sem_init_nid_postfix(&sem, 0, 0) == 0, "the semaphore was not initialized");
    std::atomic<bool> entered{false};
    const auto start = std::chrono::steady_clock::now();
    auto waiter = std::async(std::launch::async, [&] {
        entered.store(true);
        const auto usec = static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::microseconds>(waitLength).count());
        const int result = sem_reltimedwait_np_nid_postfix(&sem, usec);
        return result == -1 ? *__error_nid_postfix() : 0;
    });
    while (!entered.load()) std::this_thread::yield();
    std::this_thread::sleep_for(settle);
    DestroyWhileWaited(&sem);
    Require(waiter.wait_for(returnLimit) == std::future_status::ready, "the timed wait did not return after its semaphore was destroyed");
    Require(waiter.get() == guestEtimedout, "the timed wait did not report ETIMEDOUT after its semaphore was destroyed");
    Require(std::chrono::steady_clock::now() - start >= waitLength - waitTolerance, "the timed wait ended before its deadline");
}

}

int main(int argc, char** argv) {
    if (argc == 2 && std::strcmp(argv[1], "--untimed") == 0) UntimedWait();
    else if (argc == 2 && std::strcmp(argv[1], "--timed") == 0) TimedWait();
    else Require(false, "usage: guest_posix_sem_destroy_tests --untimed | --timed");
    std::_Exit(0);
}
