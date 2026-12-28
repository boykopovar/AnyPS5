#include "SceTypes.hpp"
#include "prx/libkernel/Pthread/include/Barrier.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string_view>
#include <thread>

namespace {

constexpr int SigUsr1 = 30;
constexpr int BarrierSerialThread = -1;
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
    PthreadBarrierPrivate** barrier = nullptr;
    std::atomic<bool> started{false};
    std::atomic<bool> done{false};
    std::atomic<int> result{99};
};

struct Destroyer {
    Pthread thread = nullptr;
    PthreadBarrierPrivate** barrier = nullptr;
    std::atomic<bool> started{false};
    std::atomic<bool> done{false};
    std::atomic<int> result{99};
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

void AwaitArrived(PthreadBarrierPrivate* barrier, unsigned expected, const char* what) {
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    for (;;) {
        {
            std::lock_guard lock(barrier->mutex);
            if (barrier->arrived == expected) return;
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
    worker.result.store(pthread_barrier_wait_nid_postfix(worker.barrier));
    worker.done.store(true);
    return nullptr;
}

void* APS5_VABI DestroyThread(void* opaque) {
    auto& destroyer = *static_cast<Destroyer*>(opaque);
    destroyer.started.store(true);
    destroyer.result.store(pthread_barrier_destroy_nid_postfix(destroyer.barrier));
    destroyer.done.store(true);
    return nullptr;
}

void Start(Worker& worker) {
    Check(scePthreadCreate(&worker.thread, nullptr, Waiter, &worker, "barrier_waiter") == 0, "create");
    Await(worker.started, "waiter did not start");
}

void EnterHandler(Worker& worker) {
    handlerEntered.store(false);
    handlerMayExit.store(false);
    Check(sceKernelRaiseException(worker.thread, SigUsr1) == 0, "raise");
    Await(handlerEntered, "handler did not run in barrier wait");
    Check(!worker.done.load(), "barrier wait ended before handler ran");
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

void QueuedDestroy() {
    PthreadBarrierPrivate* barrier = nullptr;
    Check(pthread_barrier_init_nid_postfix(&barrier, nullptr, 2) == 0, "init");
    Worker exiting;
    exiting.barrier = &barrier;
    Start(exiting);
    AwaitArrived(barrier, 1, "exiting waiter did not arrive");
    std::this_thread::sleep_for(Settle);
    EnterHandler(exiting);
    ExitFromHandler(exiting);
    Join(exiting);
    {
        std::lock_guard lock(barrier->mutex);
        Check(barrier->arrived == 0, "arrived stayed nonzero after handler exit");
        Check(barrier->active == 0, "active stayed nonzero after handler exit");
    }
    Check(pthread_barrier_destroy_nid_postfix(&barrier) == 0, "destroy after queued exit");
    Check(barrier == nullptr, "barrier pointer not cleared");
}

void QueuedReusable() {
    PthreadBarrierPrivate* barrier = nullptr;
    Check(pthread_barrier_init_nid_postfix(&barrier, nullptr, 2) == 0, "init");
    Worker exiting, first, second;
    exiting.barrier = first.barrier = second.barrier = &barrier;
    Start(exiting);
    AwaitArrived(barrier, 1, "exiting waiter did not arrive");
    std::this_thread::sleep_for(Settle);
    EnterHandler(exiting);
    ExitFromHandler(exiting);
    Join(exiting);
    Start(first);
    AwaitArrived(barrier, 1, "first live waiter did not arrive");
    std::this_thread::sleep_for(Settle);
    Check(!first.done.load(), "barrier tripped early with stale arrived count");
    Start(second);
    Await(first.done, "first live waiter did not wake");
    Await(second.done, "second live waiter did not wake");
    Join(first);
    Join(second);
    const int serial = (first.result.load() == BarrierSerialThread ? 1 : 0) + (second.result.load() == BarrierSerialThread ? 1 : 0);
    const int normal = (first.result.load() == 0 ? 1 : 0) + (second.result.load() == 0 ? 1 : 0);
    Check(serial == 1 && normal == 1, "unexpected barrier wait results");
    Check(pthread_barrier_destroy_nid_postfix(&barrier) == 0, "destroy after reuse");
}

void TrippedDestroy() {
    PthreadBarrierPrivate* barrier = nullptr;
    Check(pthread_barrier_init_nid_postfix(&barrier, nullptr, 2) == 0, "init");
    Worker exiting, partner;
    exiting.barrier = partner.barrier = &barrier;
    Start(exiting);
    AwaitArrived(barrier, 1, "exiting waiter did not arrive");
    std::this_thread::sleep_for(Settle);
    EnterHandler(exiting);
    Start(partner);
    Await(partner.done, "partner did not trip barrier");
    Check(partner.result.load() == BarrierSerialThread, "partner did not get serial thread");
    Join(partner);
    Destroyer destroyer;
    destroyer.barrier = &barrier;
    Check(scePthreadCreate(&destroyer.thread, nullptr, DestroyThread, &destroyer, "barrier_destroyer") == 0, "create destroyer");
    Await(destroyer.started, "destroyer did not start");
    std::this_thread::sleep_for(Settle);
    Check(!destroyer.done.load(), "destroy finished while exiting waiter still active");
    ExitFromHandler(exiting);
    Join(exiting);
    Await(destroyer.done, "destroy hung after tripped waiter exited in handler");
    Check(destroyer.result.load() == 0, "destroy failed after tripped waiter exit");
    Check(scePthreadJoin(destroyer.thread, nullptr) == 0, "join destroyer");
    Check(barrier == nullptr, "barrier pointer not cleared");
}

void QueuedWithLiveWaiter() {
    PthreadBarrierPrivate* barrier = nullptr;
    Check(pthread_barrier_init_nid_postfix(&barrier, nullptr, 3) == 0, "init");
    Worker exiting, liveA, liveB, liveC;
    exiting.barrier = liveA.barrier = liveB.barrier = liveC.barrier = &barrier;
    Start(exiting);
    AwaitArrived(barrier, 1, "exiting waiter did not arrive");
    Start(liveA);
    AwaitArrived(barrier, 2, "liveA did not arrive");
    std::this_thread::sleep_for(Settle);
    EnterHandler(exiting);
    ExitFromHandler(exiting);
    Join(exiting);
    AwaitArrived(barrier, 1, "arrived did not drop to 1");
    Start(liveB);
    AwaitArrived(barrier, 2, "liveB did not arrive");
    std::this_thread::sleep_for(Settle);
    Check(!liveA.done.load() && !liveB.done.load(), "count-3 barrier tripped with only 2 live waiters");
    Start(liveC);
    Await(liveA.done, "liveA did not wake");
    Await(liveB.done, "liveB did not wake");
    Await(liveC.done, "liveC did not wake");
    Join(liveA);
    Join(liveB);
    Join(liveC);
    const int serial = (liveA.result.load() == BarrierSerialThread ? 1 : 0) + (liveB.result.load() == BarrierSerialThread ? 1 : 0) + (liveC.result.load() == BarrierSerialThread ? 1 : 0);
    const int normal = (liveA.result.load() == 0 ? 1 : 0) + (liveB.result.load() == 0 ? 1 : 0) + (liveC.result.load() == 0 ? 1 : 0);
    Check(serial == 1 && normal == 2, "unexpected count-3 barrier results");
    Check(pthread_barrier_destroy_nid_postfix(&barrier) == 0, "destroy count-3 barrier");
}

}  // namespace

int main(int argc, char** argv) {
    Check(argc == 2, "expected one test case name");
    Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(ExitingHandler)) == 0, "install handler");
    const std::string_view testCase(argv[1]);
    if (testCase == "queued_destroy") QueuedDestroy();
    else if (testCase == "queued_reusable") QueuedReusable();
    else if (testCase == "tripped_destroy") TrippedDestroy();
    else if (testCase == "queued_with_live_waiter") QueuedWithLiveWaiter();
    else Check(false, "unknown test case");
    return 0;
}
