#include "SceTypes.hpp"
#include "prx/libkernel/KernelErrors.hpp"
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

struct IdleWorker {
    Pthread thread = nullptr;
    std::atomic<bool> started{false};
    std::atomic<bool> release{false};
};

std::atomic<bool> handlerEntered{false};
std::atomic<bool> handlerMayExit{false};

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
    waiter.done.store(true);
    return nullptr;
}

void* APS5_VABI IdleThread(void* opaque) {
    auto& worker = *static_cast<IdleWorker*>(opaque);
    worker.started.store(true);
    while (!worker.release.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return nullptr;
}

void EnterAndExitFromHandler(Waiter& waiter) {
    Await(waiter.waiting, "waiter did not prepare to wait");
    Check(scePthreadMutexLock(waiter.mutex) == 0, "waiter did not release mutex in cond wait");
    Check(scePthreadMutexUnlock(waiter.mutex) == 0, "unlock after checking waiter");
    std::this_thread::sleep_for(Settle);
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
    const Pthread exitedHandle = exiting.thread;
    EnterAndExitFromHandler(exiting);

    Check(scePthreadCondSignalto(&cond, exitedHandle) == SCE_KERNEL_ERROR_ESRCH, "exited handle should return ESRCH");

    for (int attempt = 0; attempt < 64; ++attempt) {
        IdleWorker idle;
        Check(scePthreadCreate(&idle.thread, nullptr, IdleThread, &idle, "cond_idle") == 0, "create idle");
        Await(idle.started, "idle thread did not start");
        const int signalResult = scePthreadCondSignalto(&cond, idle.thread);
        idle.release.store(true);
        Check(scePthreadJoin(idle.thread, nullptr) == 0, "join idle");
        Check(signalResult == SCE_KERNEL_ERROR_EPERM, "stale waiter entry matched a live thread");
        if (idle.thread == exitedHandle) break;
    }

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
    Check(scePthreadCondSignalto(&cond, waiter.thread) == 0, "signalto failed for live waiter");
    Await(waiter.done, "live waiter did not wake");
    Check(waiter.result.load() == 0, "live waiter returned unexpected error");
    Check(scePthreadJoin(waiter.thread, nullptr) == 0, "join live waiter");
    Check(scePthreadMutexDestroy(&mutex) == 0, "mutex destroy");
    Check(scePthreadCondDestroy(&cond) == 0, "cond destroy");
}

}  // namespace

int main(int argc, char** argv) {
    Check(argc == 2, "expected one test case name");
    Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(ExitingHandler)) == 0, "install handler");
    const std::string_view testCase(argv[1]);
    if (testCase == "normal_mutex") RunCase(false);
    else if (testCase == "recursive_mutex") RunCase(true);
    else if (testCase == "live_signalto") LiveSignaltoStillWorks();
    else Check(false, "unknown test case");
    return 0;
}
