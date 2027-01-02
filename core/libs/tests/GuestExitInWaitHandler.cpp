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

static constexpr int SigUsr1 = 30;
static constexpr auto Limit = std::chrono::seconds(5);
static constexpr auto Settle = std::chrono::milliseconds(100);
static constexpr int JoinedRounds = 50;

static void Check(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::fflush(stderr);
    std::_Exit(1);
}

struct Worker {
    Pthread thread = nullptr;
    std::atomic<bool> started{false};
    std::atomic<bool> woke{false};
};

static PthreadMutex mutex = nullptr;
static PthreadCond cond = nullptr;
static std::atomic<bool> handlerEntered{false};
static std::atomic<bool> handlerMayExit{false};

static void Await(const std::atomic<bool>& flag, const char* what) {
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (!flag.load()) {
        Check(std::chrono::steady_clock::now() < deadline, what);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

static void APS5_VABI ExitingHandler(int, void*) {
    handlerEntered.store(true);
    while (!handlerMayExit.load()) std::this_thread::yield();
    scePthreadExit(nullptr);
}

static void* APS5_VABI CondWaiter(void* opaque) {
    auto& worker = *static_cast<Worker*>(opaque);
    Check(scePthreadMutexLock(&mutex) == 0, "lock before the condition wait");
    worker.started.store(true);
    Check(scePthreadCondWait(&cond, &mutex) == 0, "condition wait");
    worker.woke.store(true);
    Check(scePthreadMutexUnlock(&mutex) == 0, "unlock after the condition wait");
    return nullptr;
}

static void* APS5_VABI MutexWaiter(void* opaque) {
    auto& worker = *static_cast<Worker*>(opaque);
    worker.started.store(true);
    Check(scePthreadMutexLock(&mutex) == 0, "contended lock");
    worker.woke.store(true);
    Check(scePthreadMutexUnlock(&mutex) == 0, "unlock after the contended lock");
    return nullptr;
}

static void Start(Worker& worker, void* (APS5_VABI* entry)(void*)) {
    Check(scePthreadCreate(&worker.thread, nullptr, entry, &worker, "waiter") == 0, "create");
    Await(worker.started, "the waiter did not start");
}

static void StartCondWaiter(Worker& worker) {
    Start(worker, CondWaiter);
    Check(scePthreadMutexLock(&mutex) == 0 && scePthreadMutexUnlock(&mutex) == 0, "wait for the queued waiter");
}

static void StartMutexWaiter(Worker& worker) {
    Start(worker, MutexWaiter);
    std::this_thread::sleep_for(Settle);
}

static void EnterHandler(Worker& worker) {
    Check(sceKernelRaiseException(worker.thread, SigUsr1) == 0, "raise");
    Await(handlerEntered, "the handler did not run in the wait");
    Check(!worker.woke.load(), "the wait ended before the handler ran");
}

static void ExitFromHandler(Worker& worker) {
    handlerMayExit.store(true);
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (!worker.thread->_finished.load()) {
        Check(std::chrono::steady_clock::now() < deadline, "the thread did not exit from the handler");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

static void Join(Worker& worker) { Check(scePthreadJoin(worker.thread, nullptr) == 0, "join"); }

static void CondQueued() {
    Worker exiting, waiting;
    StartCondWaiter(exiting);
    StartCondWaiter(waiting);
    EnterHandler(exiting);
    ExitFromHandler(exiting);
    Check(scePthreadCondSignal(&cond) == 0, "signal");
    Await(waiting.woke, "a signal went to a thread that had exited");
    Join(waiting);
    Join(exiting);
}

static void CondJoined() {
    for (int round = 0; round < JoinedRounds; ++round) {
        Worker exiting, waiting;
        handlerEntered.store(false);
        handlerMayExit.store(false);
        StartCondWaiter(exiting);
        EnterHandler(exiting);
        ExitFromHandler(exiting);
        Join(exiting);
        StartCondWaiter(waiting);
        Check(scePthreadCondSignal(&cond) == 0, "signal");
        Await(waiting.woke, "a signal went to a thread that had been joined");
        Join(waiting);
    }
}

static void CondSignaled() {
    Worker exiting, waiting;
    StartCondWaiter(exiting);
    StartCondWaiter(waiting);
    EnterHandler(exiting);
    Check(scePthreadCondSignal(&cond) == 0, "signal");
    std::this_thread::sleep_for(Settle);
    Check(!waiting.woke.load(), "the signal skipped the first waiter");
    ExitFromHandler(exiting);
    Await(waiting.woke, "a signal taken by an exiting thread was lost");
    Join(waiting);
    Join(exiting);
}

static void CondBroadcast() {
    Worker exiting, woken, later;
    StartCondWaiter(exiting);
    StartCondWaiter(woken);
    EnterHandler(exiting);
    Check(scePthreadCondBroadcast(&cond) == 0, "broadcast");
    Await(woken.woke, "a broadcast missed a waiter");
    StartCondWaiter(later);
    ExitFromHandler(exiting);
    std::this_thread::sleep_for(Settle);
    Check(!later.woke.load(), "an exiting thread passed on a broadcast");
    Check(scePthreadCondSignal(&cond) == 0, "signal");
    Await(later.woke, "the later waiter did not wake");
    Join(woken);
    Join(later);
    Join(exiting);
}

static void MutexQueued() {
    Worker exiting, waiting;
    Check(scePthreadMutexLock(&mutex) == 0, "lock");
    StartMutexWaiter(exiting);
    StartMutexWaiter(waiting);
    EnterHandler(exiting);
    ExitFromHandler(exiting);
    Check(scePthreadMutexUnlock(&mutex) == 0, "unlock");
    Await(waiting.woke, "an unlock woke a thread that had exited");
    Join(waiting);
    Join(exiting);
}

static void MutexSignaled() {
    Worker exiting, waiting;
    Check(scePthreadMutexLock(&mutex) == 0, "lock");
    StartMutexWaiter(exiting);
    StartMutexWaiter(waiting);
    EnterHandler(exiting);
    Check(scePthreadMutexUnlock(&mutex) == 0, "unlock");
    std::this_thread::sleep_for(Settle);
    ExitFromHandler(exiting);
    Await(waiting.woke, "an unlock taken by an exiting thread was lost");
    Join(waiting);
    Join(exiting);
}

int main(int argc, char** argv) {
    Check(argc == 2, "one case name");
    Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&ExitingHandler)) == 0, "install the handler");
    Check(scePthreadMutexInit(&mutex, nullptr, nullptr) == 0, "mutex init");
    Check(scePthreadCondInit(&cond, nullptr, nullptr) == 0, "cond init");
    const std::string_view name = argv[1];
    if (name == "cond_queued") CondQueued();
    else if (name == "cond_joined") CondJoined();
    else if (name == "cond_signaled") CondSignaled();
    else if (name == "cond_broadcast") CondBroadcast();
    else if (name == "mutex_queued") MutexQueued();
    else if (name == "mutex_signaled") MutexSignaled();
    else Check(false, "a known case name");
    return 0;
}
