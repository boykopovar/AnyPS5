#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>

static constexpr int SigUsr1 = 30;
static constexpr int Plain = 0x01;
static constexpr int Success = 0;
static constexpr int Rounds = 50;
static constexpr auto DeliveryLimit = std::chrono::seconds(3);

static void* mutex = nullptr;
static void* condition = nullptr;
static Xtime farDeadline{};
static std::atomic<int> stopped{0};
static std::atomic<int> resumed{0};
static std::atomic<bool> entering{false};
static std::atomic<bool> returned{false};
static bool signalled = false;
static std::uint64_t guard = 0;
static int onceFlag = 0;
static std::uint64_t libcxxOnceFlag = 0;
static std::atomic<int> initializations{0};
static std::atomic<bool> finishing{false};

static void Require(bool value) { if (!value) std::abort(); }

static void APS5_VABI StopHandler(int, void*) {
    const int stop = stopped.fetch_add(1) + 1;
    while (resumed.load() < stop) std::this_thread::yield();
}

static void* APS5_VABI ConditionWaiter(void*) {
    Require(_Mtx_lock_nid_postfix(&mutex) == Success);
    entering.store(true);
    while (!signalled) Require(_Cnd_wait_nid_postfix(&condition, &mutex) == Success);
    returned.store(true);
    Require(_Mtx_unlock_nid_postfix(&mutex) == Success);
    return nullptr;
}

static void* APS5_VABI TimedConditionWaiter(void*) {
    Require(_Mtx_lock_nid_postfix(&mutex) == Success);
    entering.store(true);
    while (!signalled) Require(_Cnd_timedwait_nid_postfix(&condition, &mutex, &farDeadline) == Success);
    returned.store(true);
    Require(_Mtx_unlock_nid_postfix(&mutex) == Success);
    return nullptr;
}

static void* APS5_VABI MutexWaiter(void*) {
    entering.store(true);
    Require(_Mtx_lock_nid_postfix(&mutex) == Success);
    returned.store(true);
    Require(_Mtx_unlock_nid_postfix(&mutex) == Success);
    return nullptr;
}

static void* APS5_VABI TimedMutexWaiter(void*) {
    entering.store(true);
    Require(_Mtx_timedlock_nid_postfix(&mutex, &farDeadline) == Success);
    returned.store(true);
    Require(_Mtx_unlock_nid_postfix(&mutex) == Success);
    return nullptr;
}

static bool StopAndResume(const char* wait, Pthread waiter, int round) {
    const int before = stopped.load();
    Require(sceKernelRaiseException(waiter, SigUsr1) == 0);
    const auto deadline = std::chrono::steady_clock::now() + DeliveryLimit;
    while (stopped.load() == before) {
        if (std::chrono::steady_clock::now() >= deadline) {
            std::fprintf(stderr, "%s: raise %d did not reach the waiting thread\n", wait, round);
            return false;
        }
        std::this_thread::yield();
    }
    Require(!returned.load());
    resumed.fetch_add(1);
    return true;
}

static bool RaiseAtWaiter(const char* wait, void* (APS5_VABI* entry)(void*), bool holdsMutex) {
    entering.store(false);
    returned.store(false);
    signalled = false;
    if (holdsMutex) Require(_Mtx_lock_nid_postfix(&mutex) == Success);
    Pthread waiter = nullptr;
    Require(scePthreadCreate(&waiter, nullptr, entry, nullptr, "libc waiter") == 0);
    while (!entering.load()) std::this_thread::yield();
    if (!holdsMutex) {
        Require(_Mtx_lock_nid_postfix(&mutex) == Success);
        Require(_Mtx_unlock_nid_postfix(&mutex) == Success);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    bool reached = true;
    for (int round = 1; round <= Rounds && reached; ++round) reached = StopAndResume(wait, waiter, round);
    if (!reached) resumed.fetch_add(1);
    if (!holdsMutex) {
        Require(_Mtx_lock_nid_postfix(&mutex) == Success);
        signalled = true;
        Require(_Cnd_signal_nid_postfix(&condition) == Success);
    }
    Require(_Mtx_unlock_nid_postfix(&mutex) == Success);
    Require(scePthreadJoin(waiter, nullptr) == 0);
    Require(returned.load());
    std::printf("%s: %s\n", wait, reached ? "every raise reached the waiting thread" : "FAILED");
    return reached;
}

static void Initialize() {
    initializations.fetch_add(1);
    while (!finishing.load()) std::this_thread::yield();
}

static int APS5_VABI InitializeOnce(void*, void*, void**) {
    Initialize();
    return 1;
}

static void APS5_VABI InitializeLibcxxOnce(void*) {
    Initialize();
}

static void EnterGuard() {
    if (__cxa_guard_acquire_nid_postfix(&guard) == 0) return;
    Initialize();
    __cxa_guard_release_nid_postfix(&guard);
}

static void EnterExecuteOnce() {
    Require(_ZSt13_Execute_onceRSt9once_flagPFiPvS1_PS1_ES1__nid_postfix(&onceFlag, InitializeOnce, nullptr) == 1);
}

static void EnterLibcxxCallOnce() {
    _ZNSt3__111__call_onceERVmPvPFvS2_E_nid_postfix(&libcxxOnceFlag, nullptr, InitializeLibcxxOnce);
}

template <void (*Enter)()>
static void* APS5_VABI Initializer(void*) {
    Enter();
    return nullptr;
}

template <void (*Enter)()>
static void* APS5_VABI InitializationWaiter(void*) {
    entering.store(true);
    Enter();
    returned.store(true);
    return nullptr;
}

template <void (*Enter)()>
static bool RaiseAtInitializationWaiter(const char* wait) {
    entering.store(false);
    returned.store(false);
    finishing.store(false);
    initializations.store(0);
    Pthread initializer = nullptr;
    Require(scePthreadCreate(&initializer, nullptr, Initializer<Enter>, nullptr, "initializer") == 0);
    while (initializations.load() == 0) std::this_thread::yield();
    Pthread waiter = nullptr;
    Require(scePthreadCreate(&waiter, nullptr, InitializationWaiter<Enter>, nullptr, "initialization waiter") == 0);
    while (!entering.load()) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    bool reached = true;
    for (int round = 1; round <= Rounds && reached; ++round) reached = StopAndResume(wait, waiter, round);
    if (!reached) resumed.fetch_add(1);
    finishing.store(true);
    Require(scePthreadJoin(initializer, nullptr) == 0);
    Require(scePthreadJoin(waiter, nullptr) == 0);
    Require(returned.load() && initializations.load() == 1);
    std::printf("%s: %s\n", wait, reached ? "every raise reached the waiting thread" : "FAILED");
    return reached;
}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::atomic<bool> done{false};
    std::thread watchdog([&done] {
        for (int i = 0; i < 25000 && !done.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if (!done.load()) std::abort();
    });
    farDeadline.sec = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count() + 600;
    Require(_Mtx_init_nid_postfix(&mutex, Plain) == Success);
    Require(_Cnd_init_nid_postfix(&condition) == Success);
    Require(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&StopHandler)) == 0);
    bool passed = RaiseAtWaiter("_Cnd_wait", ConditionWaiter, false);
    passed = RaiseAtWaiter("_Cnd_timedwait", TimedConditionWaiter, false) && passed;
    passed = RaiseAtWaiter("_Mtx_lock", MutexWaiter, true) && passed;
    passed = RaiseAtWaiter("_Mtx_timedlock", TimedMutexWaiter, true) && passed;
    passed = RaiseAtInitializationWaiter<EnterGuard>("__cxa_guard_acquire") && passed;
    passed = RaiseAtInitializationWaiter<EnterExecuteOnce>("std::_Execute_once") && passed;
    passed = RaiseAtInitializationWaiter<EnterLibcxxCallOnce>("std::__1::__call_once") && passed;
    Require(sceKernelRemoveExceptionHandler(SigUsr1) == 0);
    _Cnd_destroy_nid_postfix(&condition);
    _Mtx_destroy_nid_postfix(&mutex);
    done.store(true);
    watchdog.join();
    return passed ? 0 : 1;
}
