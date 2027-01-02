#include "SceTypes.hpp"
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
std::atomic<int> deliveredRaises{0};

std::uint64_t NextRandom(std::uint64_t& state) {
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return state;
}

void APS5_VABI CountingHandler(int, void*) {
    deliveredRaises.fetch_add(1, std::memory_order_release);
}

void APS5_VABI ImmediateExitHandler(int, void*) {
    scePthreadExit(nullptr);
}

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

void SpinDelay(std::chrono::microseconds delay) {
    const auto until = std::chrono::steady_clock::now() + delay;
    while (std::chrono::steady_clock::now() < until) std::this_thread::yield();
}

struct DeliveryState {
    Pthread thread = nullptr;
    PthreadSem* sem = nullptr;
    bool timed = false;
    std::atomic<bool> started{false};
    std::atomic<bool> burst{false};
    std::atomic<int> enteredBurst{0};
    std::atomic<int> pausedBurst{0};
    std::atomic<bool> stop{false};
};

void* APS5_VABI DeliveryLoop(void* opaque) {
    auto& state = *static_cast<DeliveryState*>(opaque);
    int burstId = 0;
    int burstWaits = 0;
    while (!state.stop.load(std::memory_order_acquire)) {
        if (!state.burst.load(std::memory_order_acquire) || burstWaits >= 10000) {
            while (burstWaits >= 10000 && state.burst.load(std::memory_order_acquire) && !state.stop.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            state.pausedBurst.store(burstId, std::memory_order_release);
            if (burstId == 0) state.started.store(true, std::memory_order_release);
            while (!state.burst.load(std::memory_order_acquire) && !state.stop.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            if (state.stop.load(std::memory_order_acquire)) break;
            ++burstId;
            burstWaits = 0;
            state.enteredBurst.store(burstId, std::memory_order_release);
        }
        const int result = state.timed ? scePthreadSemTimedwait(state.sem, WaitUsec) : scePthreadSemWait(state.sem);
        Check(result == 0, "delivery wait");
        ++burstWaits;
    }
    return nullptr;
}

void RunDelivery(bool timed) {
    constexpr int Raises = 200;
    deliveredRaises.store(0, std::memory_order_release);
    PthreadSem sem = nullptr;
    Check(scePthreadSemInit(&sem, 0, 0x7fffffffu, "psem_delivery") == 0, "init");
    DeliveryState state{};
    state.sem = &sem;
    state.timed = timed;
    Check(scePthreadCreate(&state.thread, nullptr, DeliveryLoop, &state, "psem_delivery") == 0, "create");
    Await(state.started, "delivery worker did not start");
    int delivered = 0;
    std::uint64_t rng = timed ? 0x243f6a8885a308d3ULL : 0x13198a2e03707344ULL;
    for (int i = 1; i <= Raises; ++i) {
        const int before = deliveredRaises.load(std::memory_order_acquire);
        state.burst.store(true, std::memory_order_release);
        const auto startDeadline = std::chrono::steady_clock::now() + Limit;
        while (state.enteredBurst.load(std::memory_order_acquire) < i) {
            Check(std::chrono::steady_clock::now() < startDeadline, "delivery worker did not enter burst");
            std::this_thread::yield();
        }
        SpinDelay(std::chrono::microseconds(1 + (NextRandom(rng) % 20)));
        Check(sceKernelRaiseException(state.thread, SigUsr1) == 0, "raise");
        state.burst.store(false, std::memory_order_release);
        const auto pauseDeadline = std::chrono::steady_clock::now() + Limit;
        while (state.pausedBurst.load(std::memory_order_acquire) < i) {
            Check(std::chrono::steady_clock::now() < pauseDeadline, "delivery worker did not pause");
            std::this_thread::yield();
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
        while (deliveredRaises.load(std::memory_order_acquire) == before && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::yield();
        }
        if (deliveredRaises.load(std::memory_order_acquire) > before) ++delivered;
    }
    state.stop.store(true, std::memory_order_release);
    state.burst.store(true, std::memory_order_release);
    Check(scePthreadJoin(state.thread, nullptr) == 0, "join");
    Check(scePthreadSemDestroy(&sem) == 0, "destroy");
    if (delivered != Raises) {
        std::fprintf(stderr, "failed: %d of %d raises delivered within 50ms after returning\n", delivered, Raises);
        std::fflush(stderr);
        std::_Exit(1);
    }
}

struct StressState {
    PthreadSem* sem = nullptr;
    bool timed = false;
    bool sparse = false;
    std::atomic<bool> exitingStarted{false};
    std::atomic<bool> survivorStarted{false};
    std::atomic<bool> survivorWoke{false};
    std::atomic<bool> stopPoster{false};
};

void* APS5_VABI StressExiting(void* opaque) {
    auto& state = *static_cast<StressState*>(opaque);
    state.exitingStarted.store(true, std::memory_order_release);
    for (;;) {
        const int result = state.timed ? scePthreadSemTimedwait(state.sem, WaitUsec) : scePthreadSemWait(state.sem);
        Check(result == 0, "stress exiting wait");
    }
}

void* APS5_VABI StressSurvivor(void* opaque) {
    auto& state = *static_cast<StressState*>(opaque);
    state.survivorStarted.store(true, std::memory_order_release);
    const int result = state.timed ? scePthreadSemTimedwait(state.sem, WaitUsec) : scePthreadSemWait(state.sem);
    Check(result == 0, "stress survivor wait");
    state.survivorWoke.store(true, std::memory_order_release);
    return nullptr;
}

void* APS5_VABI StressPoster(void* opaque) {
    auto& state = *static_cast<StressState*>(opaque);
    int posted = 0;
    while (!state.stopPoster.load(std::memory_order_acquire) && posted < 200) {
        if (!state.sparse || Value(state.sem) < 2) {
            Check(scePthreadSemPost(state.sem) == 0, "stress post");
            ++posted;
        }
        std::this_thread::yield();
    }
    return nullptr;
}

void RunStress(bool timed) {
    constexpr int Rounds = 600;
    PthreadSem sem = nullptr;
    Check(scePthreadSemInit(&sem, 0, 0, "psem_stress") == 0, "init");
    std::uint64_t rng = timed ? 0x9e3779b97f4a7c15ULL : 0x517cc1b727220a95ULL;
    for (int round = 0; round < Rounds; ++round) {
        StressState state{};
        state.sem = &sem;
        state.timed = timed;
        state.sparse = (round % 2) != 0;
        Pthread exiting = nullptr;
        Pthread survivor = nullptr;
        Pthread poster = nullptr;
        Check(scePthreadCreate(&exiting, nullptr, StressExiting, &state, "psem_sexit") == 0, "create exiting");
        Check(scePthreadCreate(&survivor, nullptr, StressSurvivor, &state, "psem_ssurv") == 0, "create survivor");
        Await(state.exitingStarted, "stress exiting did not start");
        Await(state.survivorStarted, "stress survivor did not start");
        Check(scePthreadCreate(&poster, nullptr, StressPoster, &state, "psem_spost") == 0, "create poster");
        SpinDelay(std::chrono::microseconds(NextRandom(rng) % 200));
        Check(sceKernelRaiseException(exiting, SigUsr1) == 0, "stress raise");
        const auto exitDeadline = std::chrono::steady_clock::now() + Limit;
        while (!exiting->_finished.load()) {
            Check(std::chrono::steady_clock::now() < exitDeadline, "stress exiting thread did not exit from handler");
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        Check(scePthreadJoin(exiting, nullptr) == 0, "join exiting");
        state.stopPoster.store(true, std::memory_order_release);
        Check(scePthreadJoin(poster, nullptr) == 0, "join poster");
        if (!state.survivorWoke.load(std::memory_order_acquire)) {
            if (Value(&sem) == 0) Check(scePthreadSemPost(&sem) == 0, "stress wake survivor");
            Await(state.survivorWoke, "stress survivor did not consume remaining token");
        }
        Check(scePthreadJoin(survivor, nullptr) == 0, "join survivor");
        AwaitWaiters(sem, 0, "stress waiter count not zero");
        const int leftover = Value(&sem);
        for (int i = 0; i < leftover; ++i) {
            const int result = timed ? scePthreadSemTimedwait(&sem, WaitUsec) : scePthreadSemWait(&sem);
            Check(result == 0, "stress drain remaining");
        }
        Check(Value(&sem) == 0, "stress leftover count not zero");
    }
}

}  // namespace

int main(int argc, char** argv) {
    Check(argc == 2, "expected one test case name");
    const std::string_view testCase(argv[1]);
    if (testCase == "wait_delivery" || testCase == "timedwait_delivery") {
        Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(CountingHandler)) == 0, "install handler");
        if (testCase == "wait_delivery") RunDelivery(false);
        else RunDelivery(true);
        return 0;
    }
    if (testCase == "wait_stress" || testCase == "timedwait_stress") {
        Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(ImmediateExitHandler)) == 0, "install handler");
        if (testCase == "wait_stress") RunStress(false);
        else RunStress(true);
        return 0;
    }
    Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(ExitingHandler)) == 0, "install handler");
    if (testCase == "wait_queued") RunQueued(false);
    else if (testCase == "timedwait_queued") RunQueued(true);
    else if (testCase == "wait_signaled") RunSignaled(false);
    else if (testCase == "timedwait_signaled") RunSignaled(true);
    else if (testCase == "wait_destroy") RunDestroyAfterExit(false);
    else if (testCase == "timedwait_destroy") RunDestroyAfterExit(true);
    else Check(false, "unknown test case");
    return 0;
}
