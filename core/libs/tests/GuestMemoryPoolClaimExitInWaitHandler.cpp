#include "SceTypes.hpp"
#include "prx/libkernel/DirectMemory/DirectMemory.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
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
constexpr int ProtectReadWrite = 3;
constexpr int RaiseRounds = 500;
constexpr auto Limit = std::chrono::seconds(5);
constexpr auto RaiseLimit = std::chrono::seconds(3);
constexpr auto Settle = std::chrono::milliseconds(50);

void Check(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::fflush(stderr);
    std::_Exit(1);
}

struct Worker {
    Pthread thread = nullptr;
    int64_t phys = 0;
    std::size_t len = 0;
    std::atomic<bool> started{false};
    std::atomic<bool> done{false};
    std::atomic<int> result{99};
};

std::atomic<bool> handlerEntered{false};
std::atomic<bool> handlerMayExit{false};
std::atomic<int> deliveries{0};
std::atomic<bool> stopLoops{false};
std::atomic<unsigned long long> allocRounds{0};
std::atomic<unsigned long long> retypeRounds{0};

struct LoopContext {
    int64_t size = 0;
    std::size_t page = 0;
    int64_t mappedPhys = -1;
    void* mappedAddr = nullptr;
};

void Await(const std::atomic<bool>& flag, const char* what) {
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (!flag.load()) {
        Check(std::chrono::steady_clock::now() < deadline, what);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void AwaitWaiters(std::size_t expected, const char* what) {
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (DirectMemoryReleaseWaitersForTest() != expected) {
        Check(std::chrono::steady_clock::now() < deadline, what);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void APS5_VABI ExitingHandler(int, void*) {
    handlerEntered.store(true);
    while (!handlerMayExit.load()) std::this_thread::yield();
    scePthreadExit(nullptr);
}

void APS5_VABI ReturningHandler(int, void*) {
    deliveries.fetch_add(1);
}

void* APS5_VABI AllocLoop(void* opaque) {
    const auto& ctx = *static_cast<const LoopContext*>(opaque);
    while (!stopLoops.load()) {
        int64_t phys = -1;
        Check(sceKernelAllocateDirectMemory(0, ctx.size, ctx.page, ctx.page, 0, &phys) == 0, "alloc loop");
        Check(sceKernelReleaseDirectMemory(phys, ctx.page) == 0, "release loop");
        allocRounds.fetch_add(1);
    }
    return nullptr;
}

void* APS5_VABI RetypeLoop(void* opaque) {
    const auto& ctx = *static_cast<const LoopContext*>(opaque);
    unsigned long long round = 0;
    while (!stopLoops.load()) {
        const int type = (round & 1ULL) != 0 ? 3 : 0;
        Check(sceKernelMtypeprotect(ctx.mappedAddr, ctx.page, type, ProtectReadWrite) == 0, "mtypeprotect loop");
        ++round;
        retypeRounds.fetch_add(1);
    }
    return nullptr;
}

void RaiseRepeatedly(Pthread target, int round) {
    const int before = deliveries.load();
    Check(sceKernelRaiseException(target, SigUsr1) == 0, "raise");
    const auto deadline = std::chrono::steady_clock::now() + RaiseLimit;
    while (deliveries.load() == before) {
        if (std::chrono::steady_clock::now() >= deadline) {
            std::fprintf(stderr, "failed: raise %d was not delivered within 3s (alloc=%llu retype=%llu)\n",
                round, allocRounds.load(), retypeRounds.load());
            std::fflush(stderr);
            std::_Exit(1);
        }
        std::this_thread::yield();
    }
}

void* APS5_VABI Releaser(void* opaque) {
    auto& worker = *static_cast<Worker*>(opaque);
    worker.started.store(true);
    worker.result.store(sceKernelReleaseDirectMemory(worker.phys, worker.len));
    worker.done.store(true);
    return nullptr;
}

void Start(Worker& worker, int64_t phys, std::size_t len) {
    worker.phys = phys;
    worker.len = len;
    Check(scePthreadCreate(&worker.thread, nullptr, Releaser, &worker, "release_waiter") == 0, "create");
    Await(worker.started, "releaser did not start");
}

void EnterHandler(Worker& worker) {
    handlerEntered.store(false);
    handlerMayExit.store(false);
    Check(sceKernelRaiseException(worker.thread, SigUsr1) == 0, "raise");
    Await(handlerEntered, "handler did not run in release claim wait");
    Check(!worker.done.load(), "release claim wait ended before handler ran");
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

void CheckPoolUsable(int64_t size, std::size_t page) {
    int64_t next = -1;
    Check(sceKernelAllocateDirectMemory(0, size, page, page, 0, &next) == 0, "alloc after handler exit");
    Check(sceKernelCheckedReleaseDirectMemory(next, page) == 0, "checked release after handler exit");
}

void ClaimWaitExit() {
    constexpr std::size_t page = PS5_PAGE_SIZE;
    const auto size = static_cast<int64_t>(sceKernelGetDirectMemorySize());
    int64_t phys = -1;
    Check(sceKernelAllocateDirectMemory(0, size, page, page, 0, &phys) == 0, "alloc");
    const auto first = static_cast<std::uint64_t>(phys);
    Check(DirectMemoryTryAddReleaseClaim(first, first + page), "add competing claim");

    Worker exiting;
    Start(exiting, phys, page);
    AwaitWaiters(1, "exiting releaser did not wait on claim");
    std::this_thread::sleep_for(Settle);
    EnterHandler(exiting);
    ExitFromHandler(exiting);
    Join(exiting);
    AwaitWaiters(0, "release waiters stayed nonzero after handler exit");

    DirectMemoryRemoveReleaseClaim(first);
    DirectMemoryWakeReleaseClaims();
    Check(sceKernelReleaseDirectMemory(phys, page) == 0, "release after handler exit");
    CheckPoolUsable(size, page);
}

void ClaimWaitExitWithLiveWaiter() {
    constexpr std::size_t page = PS5_PAGE_SIZE;
    const auto size = static_cast<int64_t>(sceKernelGetDirectMemorySize());
    int64_t phys = -1;
    Check(sceKernelAllocateDirectMemory(0, size, page, page, 0, &phys) == 0, "alloc");
    const auto first = static_cast<std::uint64_t>(phys);
    Check(DirectMemoryTryAddReleaseClaim(first, first + page), "add competing claim");

    Worker exiting;
    Worker live;
    Start(exiting, phys, page);
    AwaitWaiters(1, "exiting releaser did not wait on claim");
    Start(live, phys, page);
    AwaitWaiters(2, "live releaser did not wait on claim");
    std::this_thread::sleep_for(Settle);
    EnterHandler(exiting);
    ExitFromHandler(exiting);
    Join(exiting);
    AwaitWaiters(1, "release waiters did not drop to 1 after handler exit");
    Check(!live.done.load(), "live releaser finished while claim was still held");

    DirectMemoryRemoveReleaseClaim(first);
    DirectMemoryWakeReleaseClaims();
    Await(live.done, "live releaser did not wake after claim ended");
    Join(live);
    Check(live.result.load() == 0, "live releaser failed");
    AwaitWaiters(0, "release waiters stayed nonzero after live releaser finished");
    CheckPoolUsable(size, page);
}

void RaiseDuringAllocLoop() {
    constexpr std::size_t page = PS5_PAGE_SIZE;
    const auto size = static_cast<int64_t>(sceKernelGetDirectMemorySize());
    LoopContext ctx{size, page, -1, nullptr};
    deliveries.store(0);
    stopLoops.store(false);
    allocRounds.store(0);
    retypeRounds.store(0);

    Pthread allocator = nullptr;
    Check(scePthreadCreate(&allocator, nullptr, AllocLoop, &ctx, "alloc_loop") == 0, "create allocator");
    const auto startDeadline = std::chrono::steady_clock::now() + Limit;
    while (allocRounds.load() == 0) {
        Check(std::chrono::steady_clock::now() < startDeadline, "allocator did not start");
        std::this_thread::yield();
    }

    for (int round = 0; round < RaiseRounds; ++round) RaiseRepeatedly(allocator, round);

    stopLoops.store(true);
    Check(scePthreadJoin(allocator, nullptr) == 0, "join allocator");
    Check(sceKernelRemoveExceptionHandler(SigUsr1) == 0, "remove handler");
    CheckPoolUsable(size, page);
}

void RaiseDuringAllocAndMtypeprotect() {
    constexpr std::size_t page = PS5_PAGE_SIZE;
    const auto size = static_cast<int64_t>(sceKernelGetDirectMemorySize());
    int64_t mappedPhys = -1;
    void* mappedAddr = nullptr;
    Check(sceKernelAllocateDirectMemory(0, size, page, page, 0, &mappedPhys) == 0, "alloc mapped page");
    Check(sceKernelMapDirectMemory(&mappedAddr, page, ProtectReadWrite, 0, mappedPhys, 0) == 0, "map direct page");

    LoopContext ctx{size, page, mappedPhys, mappedAddr};
    deliveries.store(0);
    stopLoops.store(false);
    allocRounds.store(0);
    retypeRounds.store(0);

    Pthread allocator = nullptr;
    Pthread retyper = nullptr;
    Check(scePthreadCreate(&allocator, nullptr, AllocLoop, &ctx, "alloc_loop") == 0, "create allocator");
    Check(scePthreadCreate(&retyper, nullptr, RetypeLoop, &ctx, "retype_loop") == 0, "create retyper");
    const auto startDeadline = std::chrono::steady_clock::now() + Limit;
    while (allocRounds.load() == 0 || retypeRounds.load() == 0) {
        Check(std::chrono::steady_clock::now() < startDeadline, "loop threads did not start");
        std::this_thread::yield();
    }

    for (int round = 0; round < RaiseRounds; ++round) {
        RaiseRepeatedly((round & 1) == 0 ? allocator : retyper, round);
    }

    stopLoops.store(true);
    Check(scePthreadJoin(allocator, nullptr) == 0, "join allocator");
    Check(scePthreadJoin(retyper, nullptr) == 0, "join retyper");
    Check(sceKernelRemoveExceptionHandler(SigUsr1) == 0, "remove handler");
    Check(sceKernelMunmap(reinterpret_cast<uint64_t>(mappedAddr), page) == 0, "unmap direct page");
    Check(sceKernelReleaseDirectMemory(mappedPhys, page) == 0, "release mapped page");
    CheckPoolUsable(size, page);
}

}  // namespace

int main(int argc, char** argv) {
    Check(argc == 2, "expected one test case name");
    const std::string_view testCase(argv[1]);
    if (testCase == "claim_wait_exit") {
        Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(ExitingHandler)) == 0, "install handler");
        ClaimWaitExit();
    } else if (testCase == "claim_wait_exit_with_live_waiter") {
        Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(ExitingHandler)) == 0, "install handler");
        ClaimWaitExitWithLiveWaiter();
    } else if (testCase == "raise_during_alloc_loop") {
        Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(ReturningHandler)) == 0, "install handler");
        RaiseDuringAllocLoop();
    } else if (testCase == "raise_during_alloc_and_mtypeprotect") {
        Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(ReturningHandler)) == 0, "install handler");
        RaiseDuringAllocAndMtypeprotect();
    } else Check(false, "unknown test case");
    return 0;
}
