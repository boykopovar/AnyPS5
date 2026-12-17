#include "SceTypes.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/Pthread/include/Cancel.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>

static constexpr int Plain = 0x01;
static constexpr int Recursive = 0x101;
static constexpr int Success = 0;
static constexpr int TimedOut = 2;
static constexpr int Busy = 3;
static constexpr auto ParkTime = std::chrono::milliseconds(50);
static void* const Completed = reinterpret_cast<void*>(std::uintptr_t{7});

static void* mutex = nullptr;
static void* condition = nullptr;
static std::atomic<bool> entering{false};
static std::atomic<int> cleanups{0};
static std::atomic<int> lockResult{-1};

static void Require(bool value) { if (!value) std::abort(); }

static Xtime FromNow(std::int64_t seconds) {
    return {std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count() + seconds, 0};
}

static void APS5_VABI UnlockMutex(void*) {
    cleanups.fetch_add(1);
    _Mtx_unlock_nid_postfix(&mutex);
}

static void* APS5_VABI ConditionWaiter(void*) {
    Require(_Mtx_lock_nid_postfix(&mutex) == Success);
    pthread_cleanup_push_nid_postfix(UnlockMutex, nullptr);
    entering.store(true);
    for (;;) Require(_Cnd_wait_nid_postfix(&condition, &mutex) == Success);
}

static void* APS5_VABI TimedConditionWaiter(void*) {
    const Xtime deadline = FromNow(600);
    Require(_Mtx_lock_nid_postfix(&mutex) == Success);
    pthread_cleanup_push_nid_postfix(UnlockMutex, nullptr);
    entering.store(true);
    for (;;) Require(_Cnd_timedwait_nid_postfix(&condition, &mutex, &deadline) == Success);
}

static void* APS5_VABI NestedOwner(void*) {
    Require(_Mtx_lock_nid_postfix(&mutex) == Success && _Mtx_lock_nid_postfix(&mutex) == Success);
    const Xtime deadline = FromNow(600);
    Require(scePthreadCancel(scePthreadSelf()) == 0);
    Require(_Cnd_wait_nid_postfix(&condition, &mutex) == Success);
    Require(_Cnd_timedwait_nid_postfix(&condition, &mutex, &deadline) == Success);
    Require(_Mtx_unlock_nid_postfix(&mutex) == Success && _Mtx_unlock_nid_postfix(&mutex) == Success);
    return Completed;
}

static void* APS5_VABI MutexWaiter(void*) {
    entering.store(true);
    Require(_Mtx_lock_nid_postfix(&mutex) == Success);
    Require(_Mtx_unlock_nid_postfix(&mutex) == Success);
    return Completed;
}

static void* APS5_VABI TimedMutexWaiter(void*) {
    const Xtime deadline = FromNow(600);
    entering.store(true);
    Require(_Mtx_timedlock_nid_postfix(&mutex, &deadline) == Success);
    Require(_Mtx_unlock_nid_postfix(&mutex) == Success);
    return Completed;
}

static void* APS5_VABI Locker(void*) {
    const Xtime deadline = FromNow(3);
    const int result = _Mtx_timedlock_nid_postfix(&mutex, &deadline);
    if (result == Success) Require(_Mtx_unlock_nid_postfix(&mutex) == Success);
    lockResult.store(result);
    return nullptr;
}

static Pthread Start(void* (APS5_VABI* entry)(void*)) {
    Pthread thread = nullptr;
    entering.store(false);
    Require(scePthreadCreate(&thread, nullptr, entry, nullptr, "libc waiter") == 0);
    return thread;
}

static void* Join(Pthread thread) {
    void* result = nullptr;
    Require(scePthreadJoin(thread, &result) == 0);
    return result;
}

static bool MutexIsFree(const char* name) {
    Join(Start(Locker));
    if (lockResult.load() == Success) return true;
    Require(lockResult.load() == TimedOut);
    std::fprintf(stderr, "%s: the mutex stayed locked after the thread ended\n", name);
    return false;
}

static void Create(int type) {
    Require(_Mtx_init_nid_postfix(&mutex, type) == Success);
    Require(_Cnd_init_nid_postfix(&condition) == Success);
    cleanups.store(0);
}

static bool CancelConditionWaiter(const char* name, void* (APS5_VABI* entry)(void*), int type) {
    Create(type);
    const Pthread waiter = Start(entry);
    while (!entering.load()) std::this_thread::yield();
    std::this_thread::sleep_for(ParkTime);
    Require(scePthreadCancel(waiter) == 0);
    Require(Join(waiter) == GUEST_CANCELED);
    Require(cleanups.load() == 1);
    return MutexIsFree(name);
}

static bool WaitAtDepthTwo() {
    Create(Recursive);
    Require(Join(Start(NestedOwner)) == Completed);
    return MutexIsFree("condition waits at depth two");
}

static bool CancelMutexWaiter(const char* name, void* (APS5_VABI* entry)(void*)) {
    Create(Plain);
    Require(_Mtx_lock_nid_postfix(&mutex) == Success);
    const Pthread waiter = Start(entry);
    while (!entering.load()) std::this_thread::yield();
    std::this_thread::sleep_for(ParkTime);
    Require(scePthreadCancel(waiter) == 0);
    std::this_thread::sleep_for(ParkTime);
    Require(_Mtx_unlock_nid_postfix(&mutex) == Success);
    Require(Join(waiter) == Completed);
    return MutexIsFree(name);
}

static bool DeadlockResult() {
    PthreadSyncForwards_nid_no_patch fakes{};
    fakes.mutexInit = [](void**, void* const*, const char*) APS5_VABI { return 0; };
    fakes.mutexLock = [](void**) APS5_VABI { return static_cast<int>(0x8002000b); };
    fakes.mutexTimedlock = [](void**, unsigned int) APS5_VABI { return 0; };
    fakes.condTimedwait = [](void**, void**, unsigned int) APS5_VABI { return 0; };
    fakes.cleanupPush = [](void (APS5_VABI*)(void*), void*, void*) APS5_VABI {};
    fakes.cleanupPop = [](int) APS5_VABI {};
    RegisterPthreadSyncForwards_nid_no_patch(&fakes);
    void* busy = nullptr;
    Require(_Mtx_init_nid_postfix(&busy, Plain) == Success);
    const int result = _Mtx_lock_nid_postfix(&busy);
    if (result != Busy) std::fprintf(stderr, "_Mtx_lock: a kernel deadlock error returned %d\n", result);
    return result == Busy;
}

int main() {
    std::atomic<bool> done{false};
    std::thread watchdog([&done] {
        for (int i = 0; i < 25000 && !done.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if (!done.load()) std::abort();
    });
    bool passed = CancelConditionWaiter("_Cnd_wait", ConditionWaiter, Plain);
    passed = CancelConditionWaiter("_Cnd_timedwait", TimedConditionWaiter, Plain) && passed;
    passed = CancelConditionWaiter("_Cnd_wait, recursive mutex", ConditionWaiter, Recursive) && passed;
    passed = CancelConditionWaiter("_Cnd_timedwait, recursive mutex", TimedConditionWaiter, Recursive) && passed;
    passed = WaitAtDepthTwo() && passed;
    passed = CancelMutexWaiter("_Mtx_lock", MutexWaiter) && passed;
    passed = CancelMutexWaiter("_Mtx_timedlock", TimedMutexWaiter) && passed;
    passed = DeadlockResult() && passed;
    done.store(true);
    watchdog.join();
    return passed ? 0 : 1;
}
