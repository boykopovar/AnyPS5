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
    int64_t phys = 0;
    std::size_t len = 0;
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

}  // namespace

int main(int argc, char** argv) {
    Check(argc == 2, "expected one test case name");
    Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(ExitingHandler)) == 0, "install handler");
    const std::string_view testCase(argv[1]);
    if (testCase == "claim_wait_exit") ClaimWaitExit();
    else if (testCase == "claim_wait_exit_with_live_waiter") ClaimWaitExitWithLiveWaiter();
    else Check(false, "unknown test case");
    return 0;
}
