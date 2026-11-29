#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include "SceTypes.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <thread>
#ifdef __linux__
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libkernel/Pthread/include/Mutex.hpp"
#include "prx/libkernel/System/include/UserContext.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include <cerrno>
#include <cstring>
#include <dlfcn.h>
#include <pthread.h>
#include <signal.h>
#include <unistd.h>
#endif

static constexpr int SCE_OK = 0;
static constexpr int ROUNDS = 20;
static constexpr int RACE_ROUNDS = 200;
static constexpr int RACE_DELAY_STEPS = 40;
static constexpr int RACE_DELAY_SPINS = 500;
static constexpr auto RACE_WINDOW = std::chrono::milliseconds(2);
static constexpr auto STOPPED_WINDOW = std::chrono::milliseconds(10);
static constexpr auto PROGRESS_LIMIT = std::chrono::seconds(5);
static void* const FINISHED = reinterpret_cast<void*>(std::uintptr_t{7});

static void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::abort();
    }
}

template <typename TAction>
static bool Throws(TAction&& action) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

struct Worker {
    std::atomic<std::uint64_t> progress{0};
    std::atomic<bool> stop{false};
};

static void* APS5_VABI Spin(void* opaque) {
    auto* worker = static_cast<Worker*>(opaque);
    while (!worker->stop.load()) worker->progress.fetch_add(1);
    return FINISHED;
}

static void* APS5_VABI Nap(void* opaque) {
    auto* worker = static_cast<Worker*>(opaque);
    while (!worker->stop.load()) {
        sceKernelUsleep_nid_postfix(200);
        worker->progress.fetch_add(1);
    }
    return FINISHED;
}

struct SuspendRequest {
    Pthread target = nullptr;
    std::atomic<bool> go{false};
};

static void* APS5_VABI SuspendTarget(void* opaque) {
    auto* request = static_cast<SuspendRequest*>(opaque);
    while (!request->go.load()) {}
    Require(scePthreadSuspend(request->target) == SCE_OK, "a concurrent scePthreadSuspend did not return SCE_OK");
    return FINISHED;
}

static void* APS5_VABI Record(void* opaque) {
    static_cast<Worker*>(opaque)->progress.fetch_add(1);
    return FINISHED;
}

static void WaitForProgress(const Worker& worker, std::uint64_t after, const char* message) {
    const auto deadline = std::chrono::steady_clock::now() + PROGRESS_LIMIT;
    while (worker.progress.load() <= after) {
        Require(std::chrono::steady_clock::now() < deadline, message);
        std::this_thread::yield();
    }
}

static Pthread Start(PthreadEntry entry, Worker& worker, const char* name) {
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, entry, &worker, name) == SCE_OK, "scePthreadCreate failed");
    return thread;
}

static void Finish(Pthread thread, Worker& worker) {
    worker.stop.store(true);
    void* result = nullptr;
    Require(scePthreadJoin(thread, &result) == SCE_OK && result == FINISHED, "joining a worker failed");
}

template <std::size_t TCount>
static std::array<std::uint64_t, TCount> RequireStopped(const std::array<Worker, TCount>& workers, const char* message) {
    std::array<std::uint64_t, TCount> stopped{};
    for (std::size_t index = 0; index < TCount; ++index) stopped[index] = workers[index].progress.load();
    std::this_thread::sleep_for(STOPPED_WINDOW);
    for (std::size_t index = 0; index < TCount; ++index) Require(workers[index].progress.load() == stopped[index], message);
    return stopped;
}

template <std::size_t TCount>
static void RequireRunning(const std::array<Worker, TCount>& workers, const std::array<std::uint64_t, TCount>& stopped, const char* message) {
    for (std::size_t index = 0; index < TCount; ++index) WaitForProgress(workers[index], stopped[index], message);
}

static void SuspendStopsOneThread() {
    std::array<Worker, 2> workers;
    const std::array<Pthread, 2> threads{Start(Spin, workers[0], "spin"), Start(Nap, workers[1], "nap")};
    for (auto& worker : workers) WaitForProgress(worker, 0, "a worker never started");
    for (int round = 0; round < ROUNDS; ++round) {
        for (std::size_t index = 0; index < threads.size(); ++index) {
            Require(scePthreadSuspend(threads[index]) == SCE_OK, "scePthreadSuspend did not return SCE_OK");
            const std::uint64_t stopped = workers[index].progress.load();
            const std::uint64_t other = workers[1 - index].progress.load();
            std::this_thread::sleep_for(STOPPED_WINDOW);
            Require(workers[index].progress.load() == stopped, "a thread kept running after scePthreadSuspend");
            WaitForProgress(workers[1 - index], other, "scePthreadSuspend stopped another thread");
            Require(scePthreadResume(threads[index]) == SCE_OK, "scePthreadResume failed");
            WaitForProgress(workers[index], stopped, "a thread did not continue after scePthreadResume");
        }
    }
    for (std::size_t index = 0; index < threads.size(); ++index) Finish(threads[index], workers[index]);
}

static void SuspendRightAfterResumeStops() {
    std::array<Worker, 2> workers;
    const std::array<Pthread, 2> threads{Start(Spin, workers[0], "spin"), Start(Nap, workers[1], "nap")};
    for (auto& worker : workers) WaitForProgress(worker, 0, "a worker never started");
    for (std::size_t index = 0; index < threads.size(); ++index) {
        Require(scePthreadSuspend(threads[index]) == SCE_OK, "scePthreadSuspend did not return SCE_OK");
        for (int round = 0; round < RACE_ROUNDS; ++round) {
            Require(scePthreadResume(threads[index]) == SCE_OK, "scePthreadResume failed");
            for (volatile int spin = 0; spin < round % RACE_DELAY_STEPS * RACE_DELAY_SPINS; spin = spin + 1) {}
            Require(scePthreadSuspend(threads[index]) == SCE_OK, "scePthreadSuspend did not return SCE_OK");
            const std::uint64_t stopped = workers[index].progress.load();
            std::this_thread::sleep_for(RACE_WINDOW);
            Require(workers[index].progress.load() == stopped, "a thread suspended right after scePthreadResume kept running");
        }
        const std::uint64_t stopped = workers[index].progress.load();
        Require(scePthreadResume(threads[index]) == SCE_OK, "scePthreadResume failed");
        WaitForProgress(workers[index], stopped, "a thread did not continue after scePthreadResume");
    }
    for (std::size_t index = 0; index < threads.size(); ++index) Finish(threads[index], workers[index]);
}

static void ConcurrentSuspendsResumeOnce() {
    std::array<Worker, 1> workers;
    const Pthread spin = Start(Spin, workers[0], "spin");
    WaitForProgress(workers[0], 0, "the spinner never started");
    for (int round = 0; round < RACE_ROUNDS; ++round) {
        SuspendRequest request;
        request.target = spin;
        std::array<Pthread, 2> suspenders{};
        for (auto& suspender : suspenders) Require(scePthreadCreate(&suspender, nullptr, SuspendTarget, &request, "suspender") == SCE_OK, "scePthreadCreate failed");
        request.go.store(true);
        for (auto suspender : suspenders) Require(scePthreadJoin(suspender, nullptr) == SCE_OK, "joining a suspending thread failed");
        const std::uint64_t stopped = workers[0].progress.load();
        std::this_thread::sleep_for(RACE_WINDOW);
        Require(workers[0].progress.load() == stopped, "a thread kept running after two concurrent scePthreadSuspend calls");
        Require(scePthreadResume(spin) == SCE_OK, "scePthreadResume failed");
        WaitForProgress(workers[0], stopped, "a thread suspended by two concurrent calls did not continue after one scePthreadResume");
    }
    Finish(spin, workers[0]);
}

#ifdef __linux__
static void SuspendStopsThreadOfParkSignalBlockingCreator() {
    sigset_t park;
    sigset_t previous;
    sigemptyset(&park);
    sigaddset(&park, SIGUSR2);
    Require(pthread_sigmask(SIG_BLOCK, &park, &previous) == 0, "blocking SIGUSR2 in the creating thread failed");
    std::array<Worker, 1> workers;
    const Pthread spin = Start(Spin, workers[0], "spin");
    Require(pthread_sigmask(SIG_SETMASK, &previous, nullptr) == 0, "restoring the creating thread's signal mask failed");
    WaitForProgress(workers[0], 0, "the spinner never started");
    Require(scePthreadSuspend(spin) == SCE_OK, "scePthreadSuspend did not return SCE_OK");
    const auto stopped = RequireStopped(workers, "a thread created with SIGUSR2 blocked kept running after scePthreadSuspend");
    Require(scePthreadResume(spin) == SCE_OK, "scePthreadResume failed");
    RequireRunning(workers, stopped, "a thread created with SIGUSR2 blocked did not continue after scePthreadResume");
    Finish(spin, workers[0]);
}

enum class ContextMove : int { Keep, Escape, EscapeIntoWait, Restore };

static constexpr int GUEST_SIGUSR1 = 30;
static constexpr auto BLOCK_WINDOW = std::chrono::milliseconds(20);
alignas(16) static unsigned char escapeStack[256 * 1024];
static UserMcontext waitContext{};
static std::atomic<ContextMove> contextMove{ContextMove::Keep};
static std::atomic<int> deliveries{0};
static std::atomic<int> escapedMarked{-1};

[[noreturn]] static void APS5_VABI EscapedFromWait() {
    escapedMarked.store(TimedWait::InSuspendSafeWait() ? 1 : 0);
    contextMove.store(ContextMove::Restore);
    sceKernelRaiseException(scePthreadSelf(), GUEST_SIGUSR1);
    std::abort();
}

static PthreadMutex secondWaitMutex = nullptr;
static std::atomic<bool> inSecondWait{false};

[[noreturn]] static void APS5_VABI EscapedIntoSecondWait() {
    escapedMarked.store(TimedWait::InSuspendSafeWait() ? 1 : 0);
    contextMove.store(ContextMove::Keep);
    inSecondWait.store(true);
    scePthreadMutexLock(&secondWaitMutex);
    std::abort();
}

static void APS5_VABI MoveContext(int, void* opaque) {
    auto& context = static_cast<UserUcontext*>(opaque)->mcontext;
    switch (contextMove.load()) {
    case ContextMove::Escape:
        waitContext = context;
        context.rip = reinterpret_cast<std::uint64_t>(&EscapedFromWait);
        context.rsp = reinterpret_cast<std::uint64_t>(escapeStack + sizeof(escapeStack)) - sizeof(std::uint64_t);
        break;
    case ContextMove::EscapeIntoWait:
        waitContext = context;
        context.rip = reinterpret_cast<std::uint64_t>(&EscapedIntoSecondWait);
        context.rsp = reinterpret_cast<std::uint64_t>(escapeStack + sizeof(escapeStack)) - sizeof(std::uint64_t);
        break;
    case ContextMove::Restore:
        context = waitContext;
        break;
    case ContextMove::Keep:
        break;
    }
    deliveries.fetch_add(1);
}

struct MutexWaiter {
    PthreadMutex mutex = nullptr;
    std::atomic<bool> started{false};
    std::atomic<int> markedAfter{-1};
};

static void* APS5_VABI LockThenReport(void* opaque) {
    auto& waiter = *static_cast<MutexWaiter*>(opaque);
    waiter.started.store(true);
    Require(scePthreadMutexLock(&waiter.mutex) == SCE_OK, "scePthreadMutexLock in the waiting thread failed");
    waiter.markedAfter.store(TimedWait::InSuspendSafeWait() ? 1 : 0);
    Require(scePthreadMutexUnlock(&waiter.mutex) == SCE_OK, "scePthreadMutexUnlock in the waiting thread failed");
    return FINISHED;
}

static void SuspendWithin(Pthread thread, const char* message) {
    std::atomic<bool> suspended{false};
    std::thread suspender([&] {
        Require(scePthreadSuspend(thread) == SCE_OK, "scePthreadSuspend did not return SCE_OK");
        suspended.store(true);
    });
    const auto deadline = std::chrono::steady_clock::now() + PROGRESS_LIMIT;
    while (!suspended.load()) {
        Require(std::chrono::steady_clock::now() < deadline, message);
        std::this_thread::yield();
    }
    suspender.join();
}

static void WaitForDeliveries(int expected, const char* message) {
    const auto deadline = std::chrono::steady_clock::now() + PROGRESS_LIMIT;
    while (deliveries.load() < expected) {
        Require(std::chrono::steady_clock::now() < deadline, message);
        std::this_thread::yield();
    }
}

static void ExceptionHandlerContextMoveDropsSuspendSafeMarker() {
    Require(sceKernelInstallExceptionHandler(GUEST_SIGUSR1, reinterpret_cast<void*>(&MoveContext)) == SCE_OK, "sceKernelInstallExceptionHandler failed");
    MutexWaiter waiter;
    Require(scePthreadMutexInit(&waiter.mutex, nullptr, nullptr) == SCE_OK, "scePthreadMutexInit failed");
    Require(scePthreadMutexLock(&waiter.mutex) == SCE_OK, "scePthreadMutexLock in the holding thread failed");
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, LockThenReport, &waiter, "mutex waiter") == SCE_OK, "scePthreadCreate failed");
    while (!waiter.started.load()) std::this_thread::yield();
    std::this_thread::sleep_for(BLOCK_WINDOW);
    contextMove.store(ContextMove::Keep);
    Require(sceKernelRaiseException(thread, GUEST_SIGUSR1) == SCE_OK, "sceKernelRaiseException failed");
    WaitForDeliveries(1, "the exception handler never ran in the mutex wait");
    Require(scePthreadSuspend(thread) == SCE_OK, "scePthreadSuspend of a thread back in its mutex wait after an exception handler did not return SCE_OK");
    Require(scePthreadResume(thread) == SCE_OK, "scePthreadResume failed");
    contextMove.store(ContextMove::Escape);
    Require(sceKernelRaiseException(thread, GUEST_SIGUSR1) == SCE_OK, "sceKernelRaiseException failed");
    WaitForDeliveries(3, "the thread moved out of its mutex wait never moved back");
    Require(escapedMarked.load() == 0, "a thread an exception handler moved out of its mutex wait kept the wait's suspend-safe marker");
    std::this_thread::sleep_for(BLOCK_WINDOW);
    SuspendWithin(thread, "scePthreadSuspend of a thread an exception handler moved back into its mutex wait did not return");
    Require(scePthreadResume(thread) == SCE_OK, "scePthreadResume failed");
    Require(scePthreadMutexUnlock(&waiter.mutex) == SCE_OK, "scePthreadMutexUnlock in the holding thread failed");
    void* result = nullptr;
    Require(scePthreadJoin(thread, &result) == SCE_OK && result == FINISHED, "joining the mutex waiter failed");
    Require(waiter.markedAfter.load() == 0, "a mutex wait an exception handler moved back into left the suspend-safe marker set after it returned");
    Require(scePthreadMutexDestroy(&waiter.mutex) == SCE_OK, "scePthreadMutexDestroy failed");
    Require(sceKernelRemoveExceptionHandler(GUEST_SIGUSR1) == SCE_OK, "sceKernelRemoveExceptionHandler failed");
}

static void ExceptionHandlerReturnFromSecondWaitRestoresFirstMarker() {
    Require(sceKernelInstallExceptionHandler(GUEST_SIGUSR1, reinterpret_cast<void*>(&MoveContext)) == SCE_OK, "sceKernelInstallExceptionHandler failed");
    deliveries.store(0);
    escapedMarked.store(-1);
    inSecondWait.store(false);
    MutexWaiter waiter;
    Require(scePthreadMutexInit(&waiter.mutex, nullptr, nullptr) == SCE_OK, "scePthreadMutexInit failed");
    Require(scePthreadMutexInit(&secondWaitMutex, nullptr, nullptr) == SCE_OK, "scePthreadMutexInit failed");
    Require(scePthreadMutexLock(&waiter.mutex) == SCE_OK, "scePthreadMutexLock in the holding thread failed");
    Require(scePthreadMutexLock(&secondWaitMutex) == SCE_OK, "scePthreadMutexLock of the second mutex in the holding thread failed");
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, LockThenReport, &waiter, "two waits") == SCE_OK, "scePthreadCreate failed");
    while (!waiter.started.load()) std::this_thread::yield();
    std::this_thread::sleep_for(BLOCK_WINDOW);
    contextMove.store(ContextMove::EscapeIntoWait);
    Require(sceKernelRaiseException(thread, GUEST_SIGUSR1) == SCE_OK, "sceKernelRaiseException failed");
    WaitForDeliveries(1, "the exception handler never ran in the first mutex wait");
    const auto deadline = std::chrono::steady_clock::now() + PROGRESS_LIMIT;
    while (!inSecondWait.load()) {
        Require(std::chrono::steady_clock::now() < deadline, "the thread moved out of its first mutex wait never reached the second");
        std::this_thread::yield();
    }
    Require(escapedMarked.load() == 0, "a thread an exception handler moved out of its mutex wait kept the wait's suspend-safe marker");
    std::this_thread::sleep_for(BLOCK_WINDOW);
    contextMove.store(ContextMove::Restore);
    Require(sceKernelRaiseException(thread, GUEST_SIGUSR1) == SCE_OK, "sceKernelRaiseException failed");
    WaitForDeliveries(2, "the exception handler never ran in the second mutex wait");
    std::this_thread::sleep_for(BLOCK_WINDOW);
    SuspendWithin(thread, "scePthreadSuspend of a thread an exception handler moved from a second mutex wait back into its first did not return");
    Require(scePthreadResume(thread) == SCE_OK, "scePthreadResume failed");
    Require(scePthreadMutexUnlock(&waiter.mutex) == SCE_OK, "scePthreadMutexUnlock in the holding thread failed");
    void* result = nullptr;
    Require(scePthreadJoin(thread, &result) == SCE_OK && result == FINISHED, "joining the two-wait thread failed");
    Require(waiter.markedAfter.load() == 0, "a mutex wait an exception handler moved back into from a second wait left the suspend-safe marker set after it returned");
    Require(scePthreadMutexUnlock(&secondWaitMutex) == SCE_OK, "scePthreadMutexUnlock of the second mutex failed");
    Require(scePthreadMutexDestroy(&secondWaitMutex) == SCE_OK, "scePthreadMutexDestroy of the second mutex failed");
    Require(scePthreadMutexDestroy(&waiter.mutex) == SCE_OK, "scePthreadMutexDestroy failed");
    Require(sceKernelRemoveExceptionHandler(GUEST_SIGUSR1) == SCE_OK, "sceKernelRemoveExceptionHandler failed");
}

static constexpr std::size_t JIT_BYTES = 0x10000;
static constexpr int JIT_READ = 0x1;
static constexpr int JIT_WRITE = 0x2;
static constexpr int JIT_EXECUTE = 0x4;
static constexpr std::array<unsigned char, 13> JIT_SPIN{0x8a, 0x06, 0x84, 0xc0, 0x75, 0x06, 0xf0, 0x48, 0xff, 0x07, 0xeb, 0xf4, 0xc3};
using JitSpin = void (*)(std::atomic<std::uint64_t>*, const std::atomic<bool>*);

struct JitWorker {
    JitSpin spin = nullptr;
    Worker worker;
};

static void* APS5_VABI RunJitSpin(void* opaque) {
    auto* jit = static_cast<JitWorker*>(opaque);
    jit->spin(&jit->worker.progress, &jit->worker.stop);
    return FINISHED;
}

static void SuspendStopsThreadInJitArenaCode() {
    int fd = -1;
    Require(sceKernelJitCreateSharedMemory(nullptr, JIT_BYTES, JIT_READ | JIT_WRITE | JIT_EXECUTE, &fd) == SCE_OK, "sceKernelJitCreateSharedMemory failed");
    void* code = nullptr;
    Require(sceKernelJitMapSharedMemory(fd, JIT_READ | JIT_WRITE | JIT_EXECUTE, &code) == SCE_OK, "sceKernelJitMapSharedMemory failed");
    Require(GuestArena::GuestArenaContains_nid_postfix(code, JIT_BYTES), "sceKernelJitMapSharedMemory placed the code outside the guest arena");
    std::memcpy(code, JIT_SPIN.data(), JIT_SPIN.size());
    JitWorker jit;
    std::memcpy(&jit.spin, &code, sizeof(code));
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, RunJitSpin, &jit, "jit") == SCE_OK, "scePthreadCreate failed");
    WaitForProgress(jit.worker, 0, "the JIT spinner never started");
    for (int round = 0; round < ROUNDS; ++round) {
        SuspendWithin(thread, "scePthreadSuspend did not stop a thread running code mapped by sceKernelJitMapSharedMemory");
        const std::uint64_t stopped = jit.worker.progress.load();
        std::this_thread::sleep_for(STOPPED_WINDOW);
        Require(jit.worker.progress.load() == stopped, "a thread in JIT code kept running after scePthreadSuspend");
        Require(scePthreadResume(thread) == SCE_OK, "scePthreadResume failed");
        WaitForProgress(jit.worker, stopped, "a thread in JIT code did not continue after scePthreadResume");
    }
    jit.worker.stop.store(true);
    void* result = nullptr;
    Require(scePthreadJoin(thread, &result) == SCE_OK && result == FINISHED, "joining the JIT spinner failed");
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(code), JIT_BYTES) == SCE_OK, "sceKernelMunmap of the JIT code failed");
    Require(close_nid_postfix(fd) == 0, "closing the JIT shared memory failed");
}

static constexpr int GUEST_SIGINT = 2;
static std::atomic<int> interrupts{0};

static void APS5_VABI CountInterrupt(int) {
    interrupts.fetch_add(1);
}

struct HostWorker {
    std::atomic<std::uint64_t> progress{0};
    std::atomic<bool> stop{false};
    std::atomic<bool> started{false};
    pthread_t host{};
};

static void* APS5_VABI SpinWithHostThread(void* opaque) {
    auto* worker = static_cast<HostWorker*>(opaque);
    worker->host = pthread_self();
    worker->started.store(true);
    while (!worker->stop.load()) worker->progress.fetch_add(1);
    return FINISHED;
}

static void SuspendDefersHostSignalHandlers() {
    GuestSigaction action{reinterpret_cast<std::uintptr_t>(&CountInterrupt), 0, {}};
    GuestSigaction previous{};
    Require(sigaction_nid_postfix(GUEST_SIGINT, &action, &previous) == 0, "installing a guest SIGINT handler failed");
    HostWorker worker;
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, SpinWithHostThread, &worker, "sigint") == SCE_OK, "scePthreadCreate failed");
    while (!worker.started.load()) std::this_thread::yield();
    Require(scePthreadSuspend(thread) == SCE_OK, "scePthreadSuspend did not return SCE_OK");
    const std::uint64_t stopped = worker.progress.load();
    Require(pthread_kill(worker.host, SIGINT) == 0, "sending SIGINT to the suspended thread failed");
    std::this_thread::sleep_for(STOPPED_WINDOW);
    Require(interrupts.load() == 0, "a guest SIGINT handler ran on a thread suspended by scePthreadSuspend");
    Require(worker.progress.load() == stopped, "a thread suspended by scePthreadSuspend kept running after a host SIGINT");
    Require(scePthreadResume(thread) == SCE_OK, "scePthreadResume failed");
    const auto deadline = std::chrono::steady_clock::now() + PROGRESS_LIMIT;
    while (interrupts.load() == 0) {
        Require(std::chrono::steady_clock::now() < deadline, "a SIGINT sent to a suspended thread was not delivered after scePthreadResume");
        std::this_thread::yield();
    }
    Require(interrupts.load() == 1, "a SIGINT sent to a suspended thread was delivered more than once");
    worker.stop.store(true);
    void* result = nullptr;
    Require(scePthreadJoin(thread, &result) == SCE_OK && result == FINISHED, "joining the SIGINT worker failed");
    Require(sigaction_nid_postfix(GUEST_SIGINT, &previous, nullptr) == 0, "restoring the guest SIGINT disposition failed");
}

static constexpr int LATE_ROUNDS = 5;
using LateSpin = void (*)(std::atomic<std::uint64_t>*, const std::atomic<bool>*);

extern "C" int LateHostRunEntry(int descriptor, std::atomic<bool>* waiting, std::atomic<std::uint64_t>* interrupted, std::atomic<std::uint64_t>* progress, const std::atomic<bool>* stop);

struct LateWorker {
    int pipe[2]{-1, -1};
    std::atomic<std::uint64_t> progress{0};
    std::atomic<bool> stop{false};
    std::atomic<bool> waiting{false};
    std::atomic<std::uint64_t> interrupted{0};
    std::atomic<int> rounds{0};
};

static void* APS5_VABI RunLateSpins(void* opaque) {
    auto* worker = static_cast<LateWorker*>(opaque);
    for (;;) {
        const int ran = LateHostRunEntry(worker->pipe[0], &worker->waiting, &worker->interrupted, &worker->progress, &worker->stop);
        Require(ran >= 0, "reading the late module entry failed");
        if (ran == 0) return FINISHED;
        worker->rounds.fetch_add(1);
    }
}

static void SuspendStopsThreadInModuleLoadedDuringSuspend() {
    LateWorker worker;
    Require(pipe(worker.pipe) == 0, "creating the late module pipe failed");
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, RunLateSpins, &worker, "late") == SCE_OK, "scePthreadCreate failed");
    for (int round = 0; round < LATE_ROUNDS; ++round) {
        const auto waitingDeadline = std::chrono::steady_clock::now() + PROGRESS_LIMIT;
        while (!worker.waiting.load()) {
            Require(std::chrono::steady_clock::now() < waitingDeadline, "the worker never waited in host code for the late module entry");
            std::this_thread::yield();
        }
        worker.stop.store(false);
        const std::uint64_t interrupted = worker.interrupted.load();
        std::atomic<bool> suspended{false};
        std::thread suspender([&] {
            Require(scePthreadSuspend(thread) == SCE_OK, "scePthreadSuspend did not return SCE_OK");
            suspended.store(true);
        });
        const auto signalDeadline = std::chrono::steady_clock::now() + PROGRESS_LIMIT;
        while (worker.interrupted.load() == interrupted) {
            Require(std::chrono::steady_clock::now() < signalDeadline, "scePthreadSuspend never signalled the worker waiting in host code");
            std::this_thread::yield();
        }
        void* module = dlopen(LATE_GUEST_MODULE, RTLD_NOW | RTLD_LOCAL);
        Require(module != nullptr, "loading the late guest module failed");
        auto spin = reinterpret_cast<LateSpin>(dlsym(module, "LateGuestSpin"));
        Require(spin != nullptr, "the late guest module has no LateGuestSpin");
        Require(write(worker.pipe[1], &spin, sizeof(spin)) == static_cast<ssize_t>(sizeof(spin)), "handing the late module entry to the worker failed");
        const auto deadline = std::chrono::steady_clock::now() + PROGRESS_LIMIT;
        while (!suspended.load()) {
            Require(std::chrono::steady_clock::now() < deadline, "scePthreadSuspend did not stop a thread running in a guest module loaded while the suspend waited");
            std::this_thread::yield();
        }
        suspender.join();
        Require(!worker.waiting.load(), "scePthreadSuspend returned before the worker left host code for the late guest module");
        const std::uint64_t stopped = worker.progress.load();
        std::this_thread::sleep_for(STOPPED_WINDOW);
        Require(worker.progress.load() == stopped, "a thread in a late guest module kept running after scePthreadSuspend");
        Require(scePthreadResume(thread) == SCE_OK, "scePthreadResume failed");
        const auto progressDeadline = std::chrono::steady_clock::now() + PROGRESS_LIMIT;
        while (worker.progress.load() <= stopped) {
            Require(std::chrono::steady_clock::now() < progressDeadline, "a thread in a late guest module did not continue after scePthreadResume");
            std::this_thread::yield();
        }
        worker.stop.store(true);
        const auto roundDeadline = std::chrono::steady_clock::now() + PROGRESS_LIMIT;
        while (worker.rounds.load() <= round) {
            Require(std::chrono::steady_clock::now() < roundDeadline, "the worker did not leave the late guest module");
            std::this_thread::yield();
        }
        Require(dlclose(module) == 0, "unloading the late guest module failed");
    }
    const LateSpin finish = nullptr;
    Require(write(worker.pipe[1], &finish, sizeof(finish)) == static_cast<ssize_t>(sizeof(finish)), "stopping the late module worker failed");
    void* result = nullptr;
    Require(scePthreadJoin(thread, &result) == SCE_OK && result == FINISHED, "joining the late module worker failed");
    close(worker.pipe[0]);
    close(worker.pipe[1]);
}
#endif

static void SuspendErrorsThrow() {
    Worker recorded;
    const Pthread joined = Start(Record, recorded, "joined");
    Require(scePthreadJoin(joined, nullptr) == SCE_OK, "scePthreadJoin failed");
    Require(Throws([joined] { scePthreadSuspend(joined); }), "scePthreadSuspend of a joined thread did not throw");
    std::array<Worker, 1> workers;
    const Pthread spin = Start(Spin, workers[0], "spin");
    WaitForProgress(workers[0], 0, "the spinner never started");
    Require(Throws([] { scePthreadSuspend(nullptr); }), "scePthreadSuspend of a null thread did not throw");
    Require(Throws([] { scePthreadSuspend(scePthreadSelf()); }), "scePthreadSuspend of the calling thread did not throw");
    const std::uint64_t before = workers[0].progress.load();
    WaitForProgress(workers[0], before, "a failed scePthreadSuspend stopped another thread");
    Finish(spin, workers[0]);
}

static void SuspendAllStopsEveryOtherThread() {
    std::array<Worker, 2> workers;
    const std::array<Pthread, 2> threads{Start(Spin, workers[0], "spin"), Start(Nap, workers[1], "nap")};
    for (auto& worker : workers) WaitForProgress(worker, 0, "a worker never started");
    for (int round = 0; round < ROUNDS; ++round) {
        scePthreadSuspendAll();
        const auto stopped = RequireStopped(workers, "a thread kept running after scePthreadSuspendAll");
        scePthreadResumeAll();
        RequireRunning(workers, stopped, "a thread did not continue after scePthreadResumeAll");
    }
    for (std::size_t index = 0; index < threads.size(); ++index) Finish(threads[index], workers[index]);
}

static void SingleStopsEveryOtherThread() {
    std::array<Worker, 2> workers;
    const std::array<Pthread, 2> threads{Start(Spin, workers[0], "spin"), Start(Nap, workers[1], "nap")};
    for (auto& worker : workers) WaitForProgress(worker, 0, "a worker never started");
    for (int round = 0; round < ROUNDS; ++round) {
        Require(scePthreadSingle() == SCE_OK, "scePthreadSingle did not return SCE_OK");
        const auto stopped = RequireStopped(workers, "a thread kept running after scePthreadSingle");
        Require(scePthreadMulti() == SCE_OK, "scePthreadMulti failed");
        RequireRunning(workers, stopped, "a thread did not continue after scePthreadMulti");
    }
    for (std::size_t index = 0; index < threads.size(); ++index) Finish(threads[index], workers[index]);
}

static void SuspendedThreadStaysStoppedThroughSuspendAll() {
    std::array<Worker, 2> workers;
    const std::array<Pthread, 2> threads{Start(Spin, workers[0], "early"), Start(Spin, workers[1], "late")};
    for (auto& worker : workers) WaitForProgress(worker, 0, "a worker never started");
    Require(scePthreadSuspend(threads[0]) == SCE_OK, "scePthreadSuspend did not return SCE_OK");
    scePthreadSuspendAll();
    const auto stopped = RequireStopped(workers, "a thread kept running after scePthreadSuspendAll");
    scePthreadResumeAll();
    RequireRunning(workers, stopped, "a thread did not continue after scePthreadResumeAll");
    for (std::size_t index = 0; index < threads.size(); ++index) Finish(threads[index], workers[index]);
}

int main() {
    SuspendStopsOneThread();
    SuspendRightAfterResumeStops();
    ConcurrentSuspendsResumeOnce();
#ifdef __linux__
    SuspendStopsThreadOfParkSignalBlockingCreator();
    ExceptionHandlerContextMoveDropsSuspendSafeMarker();
    ExceptionHandlerReturnFromSecondWaitRestoresFirstMarker();
    SuspendStopsThreadInJitArenaCode();
    SuspendDefersHostSignalHandlers();
    SuspendStopsThreadInModuleLoadedDuringSuspend();
#endif
    SuspendErrorsThrow();
    SuspendAllStopsEveryOtherThread();
    SingleStopsEveryOtherThread();
    SuspendedThreadStaysStoppedThroughSuspendAll();
    std::puts("guest_sce_pthread_suspend: ok");
    return 0;
}
