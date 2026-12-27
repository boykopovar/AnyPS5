#include "SceTypes.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "prx/libkernel/Semaphore/include/Ksem.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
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

KernelTimespec FutureDeadline(std::chrono::seconds delay) {
    KernelTimespec now{};
    Check(clock_gettime_nid_postfix(0, &now) == 0, "clock_gettime");
    now.tv_sec += delay.count();
    return now;
}

struct Worker {
    Pthread thread = nullptr;
    std::intptr_t id = -1;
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

void AwaitWaiters(std::intptr_t id, unsigned expected, const char* what) {
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (KsemWaiterCountForTests_nid_no_patch(id) != expected) {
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
    if (worker.timed) {
        const auto abstime = FutureDeadline(std::chrono::seconds(10));
        Check(ksem_timedwait_nid_postfix(worker.id, &abstime) == 0, "ksem_timedwait");
    } else {
        Check(ksem_wait_nid_postfix(worker.id) == 0, "ksem_wait");
    }
    worker.woke.store(true);
    return nullptr;
}

void Start(Worker& worker) {
    Check(scePthreadCreate(&worker.thread, nullptr, Waiter, &worker, "ksem_waiter") == 0, "create");
    Await(worker.started, "waiter did not start");
}

void EnterHandler(Worker& worker) {
    handlerEntered.store(false);
    handlerMayExit.store(false);
    Check(sceKernelRaiseException(worker.thread, SigUsr1) == 0, "raise");
    Await(handlerEntered, "handler did not run in ksem wait");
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

void RunQueued(bool timed) {
    std::intptr_t id = -1;
    Check(ksem_init_nid_postfix(&id, 0) == 0, "ksem_init");
    Worker exiting, waiting;
    exiting.id = waiting.id = id;
    exiting.timed = waiting.timed = timed;
    Start(exiting);
    AwaitWaiters(id, 1, "exiting waiter did not enter wait");
    Start(waiting);
    AwaitWaiters(id, 2, "live waiter did not enter wait");
    std::this_thread::sleep_for(Settle);
    EnterHandler(exiting);
    ExitFromHandler(exiting);
    Join(exiting);
    AwaitWaiters(id, 1, "waiter count did not drop after exit");
    Check(ksem_post_nid_postfix(id) == 0, "ksem_post");
    Await(waiting.woke, "ksem_post did not wake live waiter");
    Join(waiting);
    Check(KsemWaiterCountForTests_nid_no_patch(id) == 0, "waiter count not zero after live waiter");
    Check(ksem_destroy_nid_postfix(id) == 0, "ksem_destroy after queued exit");
}

void RunSignaled(bool timed) {
    std::intptr_t id = -1;
    Check(ksem_init_nid_postfix(&id, 0) == 0, "ksem_init");
    Worker exiting, waiting;
    exiting.id = waiting.id = id;
    exiting.timed = waiting.timed = timed;
    Start(exiting);
    AwaitWaiters(id, 1, "exiting waiter did not enter wait");
    std::this_thread::sleep_for(Settle);
    EnterHandler(exiting);
    Start(waiting);
    AwaitWaiters(id, 2, "live waiter did not enter wait");
    std::this_thread::sleep_for(Settle);
    Check(ksem_post_nid_postfix(id) == 0, "ksem_post");
    std::this_thread::sleep_for(Settle);
    ExitFromHandler(exiting);
    Join(exiting);
    Await(waiting.woke, "signaled ksem wakeup did not reach live waiter");
    Join(waiting);
    Check(KsemWaiterCountForTests_nid_no_patch(id) == 0, "waiter count not zero after signaled exit");
    Check(ksem_destroy_nid_postfix(id) == 0, "ksem_destroy after signaled exit");
}

void RunDestroyAfterExit(bool timed) {
    std::intptr_t id = -1;
    Check(ksem_init_nid_postfix(&id, 0) == 0, "ksem_init");
    Worker exiting;
    exiting.id = id;
    exiting.timed = timed;
    Start(exiting);
    AwaitWaiters(id, 1, "waiter did not enter wait");
    std::this_thread::sleep_for(Settle);
    EnterHandler(exiting);
    ExitFromHandler(exiting);
    Join(exiting);
    Check(KsemWaiterCountForTests_nid_no_patch(id) == 0, "waiter count stayed nonzero");
    Check(ksem_destroy_nid_postfix(id) == 0, "ksem_destroy returned EBUSY after handler exit");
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
