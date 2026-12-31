#include "SceTypes.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string_view>
#include <thread>

namespace {

constexpr int SigUsr1 = 30;
constexpr KernelUseconds WaitUsec = 10000000;
constexpr auto Limit = std::chrono::seconds(5);
constexpr auto Settle = std::chrono::milliseconds(50);

void Check(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::fflush(stderr);
    std::_Exit(1);
}

struct Worker {
    Pthread thread = nullptr;
    PthreadSem* sem = nullptr;
    bool timed = false;
    std::atomic<bool> started{false};
    std::atomic<bool> woke{false};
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

void AwaitWaiters(PthreadSem sem, int expected, const char* what) {
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    for (;;) {
        {
            std::lock_guard lock(sem->_mutex);
            if (sem->_waiters == expected) return;
        }
        Check(std::chrono::steady_clock::now() < deadline, what);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void AwaitQueued(Worker& worker, PthreadSem sem, const char* what) {
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    for (;;) {
        {
            std::lock_guard lock(worker.thread->cancelLock);
            if (worker.thread->cancelWait == &sem->_cv) return;
        }
        Check(std::chrono::steady_clock::now() < deadline, what);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void APS5_VABI ExitingHandler(int, void*) {
    handlerEntered.store(true);
    while (!handlerMayExit.load()) std::this_thread::yield();
    scePthreadExit(nullptr);
}

void* APS5_VABI Waiter(void* opaque) {
    auto& worker = *static_cast<Worker*>(opaque);
    worker.started.store(true);
    const int result = worker.timed ? scePthreadSemTimedwait(worker.sem, WaitUsec) : scePthreadSemWait(worker.sem);
    Check(result == 0, "scePthreadSem wait");
    worker.woke.store(true);
    return nullptr;
}

void Start(Worker& worker) {
    Check(scePthreadCreate(&worker.thread, nullptr, Waiter, &worker, "psem_waiter") == 0, "create");
    Await(worker.started, "waiter did not start");
}

void EnterHandler(Worker& worker) {
    handlerEntered.store(false);
    handlerMayExit.store(false);
    Check(sceKernelRaiseException(worker.thread, SigUsr1) == 0, "raise");
    Await(handlerEntered, "handler did not run in pthread sem wait");
    Check(!worker.woke.load(), "wait ended before handler ran");
}

void ExitFromHandler(Worker& worker) {
    handlerMayExit.store(true);
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (!worker.thread->_finished.load()) {
        Check(std::chrono::steady_clock::now() < deadline, "thread did not exit from handler");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void Join(Worker& worker) {
    Check(scePthreadJoin(worker.thread, nullptr) == 0, "join");
}

int Value(PthreadSem* sem) {
    int value = -1;
    Check(scePthreadSemGetvalue(sem, &value) == 0, "getvalue");
    return value;
}

void RunQueued(bool timed) {
    PthreadSem sem = nullptr;
    Check(scePthreadSemInit(&sem, 0, 0, "psem_queued") == 0, "init");
    Worker exiting, waiting;
    exiting.sem = waiting.sem = &sem;
    exiting.timed = waiting.timed = timed;
    Start(exiting);
    AwaitQueued(exiting, sem, "exiting waiter did not enter wait");
    AwaitWaiters(sem, 1, "exiting waiter not counted");
    Start(waiting);
    AwaitQueued(waiting, sem, "live waiter did not enter wait");
    AwaitWaiters(sem, 2, "live waiter not counted");
    std::this_thread::sleep_for(Settle);
    EnterHandler(exiting);
    ExitFromHandler(exiting);
    Join(exiting);
    AwaitWaiters(sem, 1, "waiter count did not drop after exit");
    Check(scePthreadSemPost(&sem) == 0, "post");
    Await(waiting.woke, "post did not wake live waiter");
    Join(waiting);
    Check(Value(&sem) == 0, "unexpected count after live waiter");
    AwaitWaiters(sem, 0, "waiter count not zero after live waiter");
    Check(scePthreadSemDestroy(&sem) == 0, "destroy after queued exit");
}

void RunSignaled(bool timed) {
    PthreadSem sem = nullptr;
    Check(scePthreadSemInit(&sem, 0, 0, "psem_signaled") == 0, "init");
    Worker exiting, waiting;
    exiting.sem = waiting.sem = &sem;
    exiting.timed = waiting.timed = timed;
    Start(exiting);
    AwaitQueued(exiting, sem, "exiting waiter did not enter wait");
    AwaitWaiters(sem, 1, "exiting waiter not counted");
    std::this_thread::sleep_for(Settle);
    EnterHandler(exiting);
    Start(waiting);
    AwaitQueued(waiting, sem, "live waiter did not enter wait");
    AwaitWaiters(sem, 2, "live waiter not counted");
    std::this_thread::sleep_for(Settle);
    Check(scePthreadSemPost(&sem) == 0, "post");
    std::this_thread::sleep_for(Settle);
    ExitFromHandler(exiting);
    Join(exiting);
    Await(waiting.woke, "signaled wakeup did not reach live waiter");
    Join(waiting);
    Check(Value(&sem) == 0, "unexpected count after signaled exit");
    AwaitWaiters(sem, 0, "waiter count not zero after signaled exit");
    Check(scePthreadSemDestroy(&sem) == 0, "destroy after signaled exit");
}

void RunDestroyAfterExit(bool timed) {
    PthreadSem sem = nullptr;
    Check(scePthreadSemInit(&sem, 0, 0, "psem_destroy") == 0, "init");
    Worker exiting;
    exiting.sem = &sem;
    exiting.timed = timed;
    Start(exiting);
    AwaitQueued(exiting, sem, "waiter did not enter wait");
    AwaitWaiters(sem, 1, "waiter not counted");
    std::this_thread::sleep_for(Settle);
    EnterHandler(exiting);
    ExitFromHandler(exiting);
    Join(exiting);
    AwaitWaiters(sem, 0, "waiter count stayed nonzero");
    Check(scePthreadSemDestroy(&sem) == 0, "destroy after handler exit");
}

}  // namespace

int main(int argc, char** argv) {
    Check(argc == 2, "expected one test case name");
    Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(ExitingHandler)) == 0, "install handler");
    const std::string_view testCase(argv[1]);
    if (testCase == "wait_queued") RunQueued(false);
    else if (testCase == "timedwait_queued") RunQueued(true);
    else if (testCase == "wait_signaled") RunSignaled(false);
    else if (testCase == "timedwait_signaled") RunSignaled(true);
    else if (testCase == "wait_destroy") RunDestroyAfterExit(false);
    else if (testCase == "timedwait_destroy") RunDestroyAfterExit(true);
    else Check(false, "unknown test case");
    return 0;
}
