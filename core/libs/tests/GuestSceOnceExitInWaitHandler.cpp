#include "SceTypes.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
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
constexpr int RepeatCount = 10;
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
    int32_t* once = nullptr;
    void (APS5_VABI* init)(void) = nullptr;
    std::atomic<bool> started{false};
    std::atomic<bool> done{false};
    std::atomic<int> result{99};
};

std::atomic<bool> handlerEntered{false};
std::atomic<bool> handlerMayExit{false};
std::atomic<bool> initEntered{false};
std::atomic<bool> initRelease{false};
std::atomic<int> initCalls{0};
std::atomic<int> recoveryCalls{0};
std::atomic<int> unexpectedCalls{0};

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

void APS5_VABI BlockingInit(void) {
    initCalls.fetch_add(1);
    initEntered.store(true);
    while (!initRelease.load()) Check(sceKernelUsleep_nid_postfix(1000) == 0, "init sleep");
}

void APS5_VABI RecoveryInit(void) {
    recoveryCalls.fetch_add(1);
}

void APS5_VABI ShouldNotRunInit(void) {
    unexpectedCalls.fetch_add(1);
}

void* APS5_VABI RunOnce(void* opaque) {
    auto& worker = *static_cast<Worker*>(opaque);
    worker.started.store(true);
    worker.result.store(scePthreadOnce(worker.once, worker.init));
    worker.done.store(true);
    return nullptr;
}

void ResetFlags() {
    handlerEntered.store(false);
    handlerMayExit.store(false);
    initEntered.store(false);
    initRelease.store(false);
    initCalls.store(0);
    recoveryCalls.store(0);
    unexpectedCalls.store(0);
}

void Start(Worker& worker, const char* name) {
    Check(scePthreadCreate(&worker.thread, nullptr, RunOnce, &worker, name) == 0, "create");
    Await(worker.started, "worker did not start");
}

void EnterHandler(Worker& worker) {
    handlerEntered.store(false);
    handlerMayExit.store(false);
    Check(sceKernelRaiseException(worker.thread, SigUsr1) == 0, "raise");
    Await(handlerEntered, "handler did not run");
    Check(!worker.done.load(), "scePthreadOnce finished before handler ran");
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

void WaiterExit() {
    ResetFlags();
    int32_t once = 0;
    Worker initializer;
    initializer.once = &once;
    initializer.init = BlockingInit;
    Start(initializer, "once_init");
    Await(initEntered, "initializer did not enter init");
    Worker waiter;
    waiter.once = &once;
    waiter.init = ShouldNotRunInit;
    Start(waiter, "once_waiter");
    std::this_thread::sleep_for(Settle);
    Check(!waiter.done.load(), "waiter returned while initializer running");
    EnterHandler(waiter);
    ExitFromHandler(waiter);
    Join(waiter);
    initRelease.store(true);
    Await(initializer.done, "initializer did not finish");
    Join(initializer);
    Check(initializer.result.load() == 0, "initializer failed");
    Check(once == 1, "once state was not Done");
    Check(initCalls.load() == 1, "initializer did not run once");
    Check(unexpectedCalls.load() == 0, "unexpected init ran after waiter exit");
    Check(scePthreadOnce(&once, ShouldNotRunInit) == 0, "subsequent call failed");
    Check(once == 1, "once state changed on subsequent call");
    Check(initCalls.load() == 1 && unexpectedCalls.load() == 0, "init re-ran after Done");
}

void InitializerExit() {
    ResetFlags();
    int32_t soloOnce = 0;
    Worker solo;
    solo.once = &soloOnce;
    solo.init = BlockingInit;
    Start(solo, "once_solo_init");
    Await(initEntered, "solo initializer did not enter init");
    std::this_thread::sleep_for(Settle);
    Check(!solo.done.load(), "solo initializer finished early");
    EnterHandler(solo);
    ExitFromHandler(solo);
    Join(solo);
    Check(soloOnce == 0, "ResetOnce did not reset state to 0");
    Check(initCalls.load() == 1, "solo initializer did not run once");

    ResetFlags();
    int32_t once = 0;
    Worker initializer;
    initializer.once = &once;
    initializer.init = BlockingInit;
    Start(initializer, "once_init");
    Await(initEntered, "initializer did not enter init");
    Worker waiter;
    waiter.once = &once;
    waiter.init = RecoveryInit;
    Start(waiter, "once_waiter");
    std::this_thread::sleep_for(Settle);
    Check(!waiter.done.load(), "waiter returned while initializer running");
    EnterHandler(initializer);
    Check(!waiter.done.load(), "waiter returned before initializer exited");
    ExitFromHandler(initializer);
    Join(initializer);
    Await(waiter.done, "waiter did not wake after initializer exit");
    Join(waiter);
    Check(waiter.result.load() == 0, "recovery waiter failed");
    Check(once == 1, "once state was not Done after recovery");
    Check(initCalls.load() == 1, "initial init count mismatch");
    Check(recoveryCalls.load() == 1, "recovery init did not run once");
    Check(scePthreadOnce(&once, ShouldNotRunInit) == 0, "subsequent call failed after recovery");
    Check(once == 1, "once state changed after recovery");
    Check(unexpectedCalls.load() == 0, "init re-ran after recovery Done");
}

void RepeatExitAndComplete() {
    for (int iteration = 0; iteration < RepeatCount; ++iteration) {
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
