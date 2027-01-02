#include "SceTypes.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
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
constexpr int RepeatRounds = 10;

void Check(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::fflush(stderr);
    std::_Exit(1);
}

using Initializer = void (APS5_VABI *)();

struct Worker {
    Pthread thread = nullptr;
    GuestOnce* control = nullptr;
    Initializer init = nullptr;
    std::atomic<bool> started{false};
    std::atomic<bool> done{false};
    std::atomic<int> result{99};
};

std::atomic<bool> initEntered{false};
std::atomic<bool> initMayExit{false};
std::atomic<int> initCalls{0};
std::atomic<int> secondaryCalls{0};
std::atomic<bool> handlerEntered{false};
std::atomic<bool> handlerMayExit{false};

void Await(const std::atomic<bool>& flag, const char* what) {
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (!flag.load()) {
        Check(std::chrono::steady_clock::now() < deadline, what);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void ResetGlobals() {
    initEntered.store(false);
    initMayExit.store(false);
    initCalls.store(0);
    secondaryCalls.store(0);
    handlerEntered.store(false);
    handlerMayExit.store(false);
}

void APS5_VABI ExitingHandler(int, void*) {
    handlerEntered.store(true);
    while (!handlerMayExit.load()) std::this_thread::yield();
    scePthreadExit(nullptr);
}

void APS5_VABI BlockingInit() {
    initCalls.fetch_add(1);
    initEntered.store(true);
    while (!initMayExit.load()) {
        Check(sceKernelUsleep_nid_postfix(50000) == 0, "sleep inside initializer");
    }
}

void APS5_VABI SecondaryInit() {
    secondaryCalls.fetch_add(1);
}

void* APS5_VABI OnceRunner(void* opaque) {
    auto& worker = *static_cast<Worker*>(opaque);
    worker.started.store(true);
    worker.result.store(pthread_once_nid_postfix(worker.control, worker.init));
    worker.done.store(true);
    return nullptr;
}

void Start(Worker& worker, const char* name) {
    Check(scePthreadCreate(&worker.thread, nullptr, OnceRunner, &worker, name) == 0, "create");
    Await(worker.started, "worker did not start");
}

void ExitInHandler(Worker& worker, const char* waitMessage) {
    handlerEntered.store(false);
    handlerMayExit.store(false);
    Check(sceKernelRaiseException(worker.thread, SigUsr1) == 0, "raise");
    Await(handlerEntered, waitMessage);
    Check(!worker.done.load(), "pthread_once finished before handler ran");
    handlerMayExit.store(true);
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (!worker.thread->_finished.load()) {
        Check(std::chrono::steady_clock::now() < deadline, "thread did not exit from handler");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    Check(scePthreadJoin(worker.thread, nullptr) == 0, "join exiting thread");
}

void WaiterExit() {
    ResetGlobals();
    GuestOnce control{};
    Worker initializer;
    initializer.control = &control;
    initializer.init = BlockingInit;
    Start(initializer, "once_init");
    Await(initEntered, "initializer did not start");

    Worker waiter;
    waiter.control = &control;
    waiter.init = SecondaryInit;
    Start(waiter, "once_waiter");
    std::this_thread::sleep_for(Settle);
    Check(!waiter.done.load(), "waiter finished while initializer active");

    ExitInHandler(waiter, "handler did not run in once wait");
    Check(control.state == 2, "control state changed after waiter exit");

    initMayExit.store(true);
    Await(initializer.done, "initializer did not finish after waiter exit");
    Check(initializer.result.load() == 0, "initializer returned error");
    Check(scePthreadJoin(initializer.thread, nullptr) == 0, "join initializer");
    Check(control.state == 1, "control state not 1 after initializer completed");
    Check(initCalls.load() == 1, "initializer did not run exactly once");
    Check(secondaryCalls.load() == 0, "secondary initializer unexpectedly ran");

    Check(pthread_once_nid_postfix(&control, SecondaryInit) == 0, "subsequent pthread_once failed");
    Check(control.state == 1, "control state changed on subsequent call");
    Check(initCalls.load() == 1 && secondaryCalls.load() == 0, "subsequent call re-ran initializer");
}

void InitializerExit() {
    ResetGlobals();
    GuestOnce control{};
    Worker initializer;
    initializer.control = &control;
    initializer.init = BlockingInit;
    Start(initializer, "once_init_exit");
    Await(initEntered, "initializer did not start");

    Worker waiter;
    waiter.control = &control;
    waiter.init = SecondaryInit;
    Start(waiter, "once_waiter_recover");
    std::this_thread::sleep_for(Settle);
    Check(!waiter.done.load(), "waiter finished while initializer active");

    ExitInHandler(initializer, "handler did not run in initializer");
    Await(waiter.done, "waiter did not wake after initializer exited in handler");
    Check(waiter.result.load() == 0, "waiter failed after initializer exit");
    Check(scePthreadJoin(waiter.thread, nullptr) == 0, "join waiter");
    Check(control.state == 1, "control state not 1 after recovery");
    Check(initCalls.load() == 1, "exiting initializer ran unexpected number of times");
    Check(secondaryCalls.load() == 1, "recovery initializer did not run exactly once");

    Check(pthread_once_nid_postfix(&control, BlockingInit) == 0, "subsequent pthread_once failed");
    Check(initCalls.load() == 1 && secondaryCalls.load() == 1, "subsequent call re-ran initializer");
}

void RepeatExitAndComplete() {
    for (int round = 0; round < RepeatRounds; ++round) {
        WaiterExit();
        InitializerExit();
    }
}

}  // namespace

int main(int argc, char** argv) {
    Check(argc == 2, "expected one test case name");
    Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(ExitingHandler)) == 0, "install handler");
    const std::string_view testCase(argv[1]);
    if (testCase == "waiter_exit") WaiterExit();
    else if (testCase == "initializer_exit") InitializerExit();
    else if (testCase == "repeat_exit_and_complete") RepeatExitAndComplete();
    else Check(false, "unknown test case");
    return 0;
}
