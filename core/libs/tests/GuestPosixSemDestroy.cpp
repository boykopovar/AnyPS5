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
constexpr int attempts = 20;
constexpr int guestCreate = 0x200;
constexpr char semaphoreName[] = "/closedwhilewaited";
constexpr std::chrono::milliseconds settle{50};
constexpr std::chrono::milliseconds waitLength{600};
constexpr std::chrono::milliseconds waitTolerance{20};
constexpr std::chrono::milliseconds destroyLimit{300};
constexpr std::chrono::seconds returnLimit{10};
void* const guestCanceled = reinterpret_cast<void*>(std::uintptr_t{1});

struct Waiter {
    std::uintptr_t sem = 0;
    std::atomic<bool> entered{false};
    std::atomic<bool> returned{false};
    int error = 0;
};

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", message);
    std::fflush(stderr);
    std::_Exit(1);
}

void WaitForEntry(const Waiter& waiter) {
    while (!waiter.entered.load()) std::this_thread::yield();
    std::this_thread::sleep_for(settle);
}

void DestroyWhileWaited(std::uintptr_t* sem) {
    auto destroy = std::async(std::launch::async, [sem] { return sem_destroy_nid_postfix(sem); });
    Require(destroy.wait_for(destroyLimit) == std::future_status::ready, "sem_destroy waited for a thread that waits on the semaphore");
    Require(destroy.get() == 0, "sem_destroy failed while a thread waits on the semaphore");
    *__error_nid_postfix() = 0;
    Require(sem_post_nid_postfix(sem) == -1 && *__error_nid_postfix() == guestEinval, "sem_post on the destroyed semaphore did not report EINVAL");
}

bool UntimedWait() {
    auto* waiter = new Waiter;
    Require(sem_init_nid_postfix(&waiter->sem, 0, 0) == 0, "the semaphore was not initialized");
    std::thread([waiter] {
        waiter->entered.store(true);
        waiter->error = sem_wait_nid_postfix(&waiter->sem) == 0 ? 0 : *__error_nid_postfix();
        waiter->returned.store(true);
    }).detach();
    WaitForEntry(*waiter);
    DestroyWhileWaited(&waiter->sem);
    std::this_thread::sleep_for(settle);
    if (!waiter->returned.load()) return true;
    Require(waiter->error == guestEinval, "sem_wait returned because its semaphore was destroyed");
    return false;
}

bool TimedWait() {
    Waiter waiter;
    Require(sem_init_nid_postfix(&waiter.sem, 0, 0) == 0, "the semaphore was not initialized");
    const auto start = std::chrono::steady_clock::now();
    auto result = std::async(std::launch::async, [&waiter] {
        waiter.entered.store(true);
        const auto usec = static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::microseconds>(waitLength).count());
        return sem_reltimedwait_np_nid_postfix(&waiter.sem, usec) == 0 ? 0 : *__error_nid_postfix();
    });
    WaitForEntry(waiter);
    DestroyWhileWaited(&waiter.sem);
    const bool destroyedInTime = std::chrono::steady_clock::now() - start < waitLength - waitTolerance;
    Require(result.wait_for(returnLimit) == std::future_status::ready, "the timed wait did not return after its semaphore was destroyed");
    const int error = result.get();
    Require(error == guestEtimedout || error == guestEinval, "the timed wait reported neither ETIMEDOUT nor EINVAL after its semaphore was destroyed");
    if (!destroyedInTime || error == guestEinval) return false;
    Require(std::chrono::steady_clock::now() - start >= waitLength - waitTolerance, "the timed wait ended before its deadline");
    return true;
}

bool NamedWait() {
    Waiter waiter;
    void* const sem = sem_open_nid_postfix(semaphoreName, guestCreate, 0777, 0);
    Require(sem != nullptr, "the named semaphore was not created");
    auto result = std::async(std::launch::async, [&waiter, sem] {
        waiter.entered.store(true);
        const auto usec = static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::microseconds>(waitLength).count());
        waiter.error = sem_reltimedwait_np_nid_postfix(sem, usec) == 0 ? 0 : *__error_nid_postfix();
        waiter.returned.store(true);
        return waiter.error;
    });
    WaitForEntry(waiter);
    Require(sem_unlink_nid_postfix(semaphoreName) == 0, "the named semaphore was not unlinked");
    auto close = std::async(std::launch::async, [sem] { return sem_close_nid_postfix(sem); });
    Require(close.wait_for(destroyLimit) == std::future_status::ready, "sem_close waited for a thread that waits on the semaphore");
    Require(close.get() == 0, "sem_close failed while a thread waits on the semaphore");
    const bool closedInTime = !waiter.returned.load();
    Require(result.wait_for(returnLimit) == std::future_status::ready, "the timed wait did not return after its semaphore was closed");
    const int error = result.get();
    if (!closedInTime || error == guestEinval) return false;
    Require(error == guestEtimedout, "the timed wait did not report ETIMEDOUT after its semaphore was closed");
    return true;
}

void* APS5_VABI WaitUntilCancelled(void* argument) {
    auto* waiter = static_cast<Waiter*>(argument);
    waiter->entered.store(true);
    waiter->error = sem_wait_nid_postfix(&waiter->sem) == 0 ? 0 : *__error_nid_postfix();
    waiter->returned.store(true);
    return nullptr;
}

bool CancelledWait() {
    Waiter waiter;
    Require(sem_init_nid_postfix(&waiter.sem, 0, 0) == 0, "the semaphore was not initialized");
    Pthread thread{};
    Require(pthread_create_nid_postfix(&thread, nullptr, WaitUntilCancelled, &waiter) == 0, "the waiting thread was not created");
    WaitForEntry(waiter);
    DestroyWhileWaited(&waiter.sem);
    std::this_thread::sleep_for(settle);
    if (waiter.returned.load()) {
        Require(waiter.error == guestEinval, "sem_wait returned because its semaphore was destroyed");
        Require(pthread_join_nid_postfix(thread, nullptr) == 0, "the thread that never waited was not joined");
        return false;
    }
    Require(pthread_cancel_nid_postfix(thread) == 0, "the waiting thread was not cancelled");
    void* value = nullptr;
    auto join = std::async(std::launch::async, [thread, &value] { return pthread_join_nid_postfix(thread, &value); });
    Require(join.wait_for(returnLimit) == std::future_status::ready, "the cancelled wait did not end after its semaphore was destroyed");
    Require(join.get() == 0 && value == guestCanceled, "the cancelled thread did not end as cancelled");
    return true;
}

}

int main(int argc, char** argv) {
    bool (*run)() = nullptr;
    if (argc == 2 && std::strcmp(argv[1], "--untimed") == 0) run = UntimedWait;
    if (argc == 2 && std::strcmp(argv[1], "--timed") == 0) run = TimedWait;
    if (argc == 2 && std::strcmp(argv[1], "--cancelled") == 0) run = CancelledWait;
    if (argc == 2 && std::strcmp(argv[1], "--named") == 0) run = NamedWait;
    Require(run != nullptr, "usage: guest_posix_sem_destroy_tests --untimed | --timed | --cancelled | --named");
    for (int attempt = 0; attempt < attempts; ++attempt) {
        if (run()) std::_Exit(0);
    }
    Require(false, "no thread waited on the semaphore before it was destroyed");
}
