#include "SceTypes.hpp"
#include "prx/libkernel/Pthread/include/Cond.hpp"
#include "prx/libkernel/Pthread/include/Mutex.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <thread>

namespace {

constexpr int SigUsr1 = 30;
constexpr auto Limit = std::chrono::seconds(5);
constexpr auto Settle = std::chrono::milliseconds(50);

void Check(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::fflush(stderr);
    std::_Exit(1);
}

struct Waiter {
    Pthread thread = nullptr;
    PthreadCond* cond = nullptr;
    PthreadMutex* mutex = nullptr;
    bool recursive = false;
    std::atomic<bool> started{false};
    std::atomic<bool> waiting{false};
    std::atomic<bool> done{false};
    std::atomic<int> result{99};
};

std::atomic<bool> handlerEntered{false};
std::atomic<bool> handlerMayExit{false};
std::atomic<bool> nonExitingHandlerRan{false};

void APS5_VABI FlagOnlyHandler(int, void*) {
    nonExitingHandlerRan.store(true);
}

void Await(const std::atomic<bool>& flag, const char* what) {
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (!flag.load()) {
        Check(std::chrono::steady_clock::now() < deadline, what);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void APS5_VABI ExitingHandler(int, void*) {
    handlerEntered.store(true);
    while (!handlerMayExit.load()) std::this_thread::yield();
    scePthreadExit(nullptr);
}

void* APS5_VABI CondWaiter(void* opaque) {
    auto& waiter = *static_cast<Waiter*>(opaque);
    waiter.started.store(true);
    Check(scePthreadMutexLock(waiter.mutex) == 0, "lock");
    if (waiter.recursive) Check(scePthreadMutexLock(waiter.mutex) == 0, "recursive lock");
    waiter.waiting.store(true);
    waiter.result.store(scePthreadCondWait(waiter.cond, waiter.mutex));
    if (waiter.recursive) Check(scePthreadMutexUnlock(waiter.mutex) == 0, "recursive unlock");
    Check(scePthreadMutexUnlock(waiter.mutex) == 0, "unlock");
    Check(scePthreadMutexUnlock(waiter.mutex) != 0, "extra unlock");
    waiter.done.store(true);
    return nullptr;
}

struct MutexProbe {
    PthreadMutex* mutex = nullptr;
    bool recursive = false;
    std::atomic<bool> done{false};
};

void* APS5_VABI ProbeMutex(void* opaque) {
    auto& probe = *static_cast<MutexProbe*>(opaque);
    Check(scePthreadMutexLock(probe.mutex) == 0, "other thread lock");
    if (probe.recursive) Check(scePthreadMutexLock(probe.mutex) == 0, "other thread recursive lock");
    if (probe.recursive) Check(scePthreadMutexUnlock(probe.mutex) == 0, "other thread recursive unlock");
    Check(scePthreadMutexUnlock(probe.mutex) == 0, "other thread unlock");
    Check(scePthreadMutexUnlock(probe.mutex) != 0, "other thread extra unlock");
    probe.done.store(true);
    return nullptr;
}

void CheckMutexUsableByOtherThread(PthreadMutex* mutex, bool recursive) {
    MutexProbe probe;
    probe.mutex = mutex;
    probe.recursive = recursive;
    Pthread thread = nullptr;
    Check(scePthreadCreate(&thread, nullptr, ProbeMutex, &probe, "cond_mutex_probe") == 0, "create probe");
    Await(probe.done, "other thread could not acquire and release mutex");
    Check(scePthreadJoin(thread, nullptr) == 0, "join probe");
}

void EnterAndExitFromHandler(Waiter& waiter) {
    Await(waiter.waiting, "waiter did not prepare to wait");
    Check(scePthreadMutexLock(waiter.mutex) == 0, "waiter did not release mutex in cond wait");
    Check(scePthreadMutexUnlock(waiter.mutex) == 0, "unlock after checking waiter");
    std::this_thread::sleep_for(Settle);
    Check(CondOperations::WaiterCount(waiter.cond) == 1, "waiter was not registered before handler exit");
    handlerEntered.store(false);
    handlerMayExit.store(false);
    Check(sceKernelRaiseException(waiter.thread, SigUsr1) == 0, "raise");
    Await(handlerEntered, "handler did not run in cond wait");
    Check(!waiter.done.load(), "cond wait ended before handler ran");
    handlerMayExit.store(true);
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (!waiter.thread->_finished.load()) {
        Check(std::chrono::steady_clock::now() < deadline, "thread did not exit from handler");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    Check(scePthreadJoin(waiter.thread, nullptr) == 0, "join exiting waiter");
}

void RunCase(bool recursive) {
    PthreadCond cond = nullptr;
    PthreadMutex mutex = nullptr;
    PthreadMutexattr attr = nullptr;
    Check(scePthreadCondInit(&cond, nullptr, "cond_exit") == 0, "cond init");
    Check(scePthreadMutexattrInit(&attr) == 0, "mutex attr init");
    if (recursive) Check(scePthreadMutexattrSettype(&attr, 2) == 0, "set recursive");
    Check(scePthreadMutexInit(&mutex, &attr, "mutex_exit") == 0, "mutex init");
    Check(scePthreadMutexattrDestroy(&attr) == 0, "mutex attr destroy");

    Waiter exiting;
    exiting.cond = &cond;
    exiting.mutex = &mutex;
    exiting.recursive = recursive;
    Check(scePthreadCreate(&exiting.thread, nullptr, CondWaiter, &exiting, "cond_exiting") == 0, "create exiting");
    Await(exiting.started, "exiting waiter did not start");
    EnterAndExitFromHandler(exiting);

    Check(CondOperations::WaiterCount(&cond) == 0, "stale waiter entry remained after handler exit");
    CheckMutexUsableByOtherThread(&mutex, recursive);

    Waiter live;
    live.cond = &cond;
    live.mutex = &mutex;
    live.recursive = recursive;
    Check(scePthreadCreate(&live.thread, nullptr, CondWaiter, &live, "cond_live_after_exit") == 0, "create live after exit");
    Await(live.waiting, "live waiter after exit did not start waiting");
    Check(scePthreadMutexLock(&mutex) == 0, "live waiter after exit did not release mutex");
    Check(scePthreadMutexUnlock(&mutex) == 0, "unlock after checking live waiter");
    std::this_thread::sleep_for(Settle);
    Check(CondOperations::WaiterCount(&cond) == 1, "live waiter after exit was not registered");
    Check(scePthreadCondSignal(&cond) == 0, "signal failed for live waiter after exit");
    Await(live.done, "live waiter after exit did not wake");
    Check(live.result.load() == 0, "live waiter after exit returned unexpected error");
    Check(scePthreadJoin(live.thread, nullptr) == 0, "join live waiter after exit");
    Check(CondOperations::WaiterCount(&cond) == 0, "live waiter entry remained after wake");
    CheckMutexUsableByOtherThread(&mutex, recursive);
    Check(scePthreadMutexDestroy(&mutex) == 0, "mutex destroy");
    Check(scePthreadCondDestroy(&cond) == 0, "cond destroy");
}

void LiveSignaltoStillWorks() {
    PthreadCond cond = nullptr;
    PthreadMutex mutex = nullptr;
    Check(scePthreadCondInit(&cond, nullptr, "cond_live") == 0, "cond init");
    Check(scePthreadMutexInit(&mutex, nullptr, "mutex_live") == 0, "mutex init");

    Waiter waiter;
    waiter.cond = &cond;
    waiter.mutex = &mutex;
    Check(scePthreadCreate(&waiter.thread, nullptr, CondWaiter, &waiter, "cond_live_waiter") == 0, "create live waiter");
    Await(waiter.waiting, "live waiter did not start waiting");
    Check(scePthreadMutexLock(&mutex) == 0, "live waiter did not release mutex");
    Check(scePthreadMutexUnlock(&mutex) == 0, "unlock live mutex");
    std::this_thread::sleep_for(Settle);
    Check(CondOperations::WaiterCount(&cond) == 1, "live waiter was not registered");
    Check(scePthreadCondSignalto(&cond, waiter.thread) == 0, "signalto failed for live waiter");
    Await(waiter.done, "live waiter did not wake");
    Check(waiter.result.load() == 0, "live waiter returned unexpected error");
    Check(scePthreadJoin(waiter.thread, nullptr) == 0, "join live waiter");
    Check(CondOperations::WaiterCount(&cond) == 0, "live waiter entry remained after wake");
    Check(scePthreadMutexDestroy(&mutex) == 0, "mutex destroy");
    Check(scePthreadCondDestroy(&cond) == 0, "cond destroy");
}

void RaiseWhileMutexHeld(bool recursive) {
    PthreadCond cond = nullptr;
    PthreadMutex mutex = nullptr;
    PthreadMutexattr attr = nullptr;
    Check(scePthreadCondInit(&cond, nullptr, "cond_held") == 0, "cond init");
    Check(scePthreadMutexattrInit(&attr) == 0, "mutex attr init");
    if (recursive) Check(scePthreadMutexattrSettype(&attr, 2) == 0, "set recursive");
    Check(scePthreadMutexInit(&mutex, &attr, "mutex_held") == 0, "mutex init");
    Check(scePthreadMutexattrDestroy(&attr) == 0, "mutex attr destroy");

    Waiter waiter;
    waiter.cond = &cond;
    waiter.mutex = &mutex;
    waiter.recursive = recursive;
    Check(scePthreadCreate(&waiter.thread, nullptr, CondWaiter, &waiter, "cond_held_waiter") == 0, "create waiter");
    Await(waiter.waiting, "waiter did not prepare to wait");
    Check(scePthreadMutexLock(&mutex) == 0, "holder lock");
    if (recursive) Check(scePthreadMutexLock(&mutex) == 0, "holder recursive lock");
    std::this_thread::sleep_for(Settle);
    Check(CondOperations::WaiterCount(&cond) == 1, "waiter was not registered before signal");
    nonExitingHandlerRan.store(false);
    Check(scePthreadCondSignal(&cond) == 0, "signal while holding mutex");
    std::this_thread::sleep_for(Settle);
    Check(sceKernelRaiseException(waiter.thread, SigUsr1) == 0, "raise while holder owns mutex");
    Await(nonExitingHandlerRan, "handler did not run on signalled waiter while mutex was held");
    Check(!waiter.done.load(), "waiter returned while holder still owned mutex");
    if (recursive) Check(scePthreadMutexUnlock(&mutex) == 0, "holder recursive unlock");
    Check(scePthreadMutexUnlock(&mutex) == 0, "holder unlock");
    Await(waiter.done, "waiter did not finish after holder unlocked");
    Check(waiter.result.load() == 0, "waiter returned unexpected error");
    Check(scePthreadJoin(waiter.thread, nullptr) == 0, "join waiter");
    Check(scePthreadMutexDestroy(&mutex) == 0, "mutex destroy");
    Check(scePthreadCondDestroy(&cond) == 0, "cond destroy");
}

}  // namespace

int main(int argc, char** argv) {
    Check(argc == 2, "expected one test case name");
    const std::string_view testCase(argv[1]);
    if (testCase == "normal_mutex") {
        Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(ExitingHandler)) == 0, "install handler");
        RunCase(false);
    } else if (testCase == "recursive_mutex") {
        Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(ExitingHandler)) == 0, "install handler");
        RunCase(true);
    } else if (testCase == "live_signalto") {
        Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(ExitingHandler)) == 0, "install handler");
        LiveSignaltoStillWorks();
    } else if (testCase == "raise_while_held_normal") {
        Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(FlagOnlyHandler)) == 0, "install flag handler");
        RaiseWhileMutexHeld(false);
    } else if (testCase == "raise_while_held_recursive") {
        Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(FlagOnlyHandler)) == 0, "install flag handler");
        RaiseWhileMutexHeld(true);
    } else Check(false, "unknown test case");
    return 0;
}
