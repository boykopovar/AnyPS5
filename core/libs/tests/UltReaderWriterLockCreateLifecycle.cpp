#include "prx/libSceUlt/libSceUlt.hpp"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <thread>

namespace {

enum class HookAction {
    None,
    DestroyPool,
    Finalize,
};

std::atomic<bool> g_hookArmed{false};
std::thread::id g_hookThread{};
HookAction g_hookAction = HookAction::None;
void* g_hookPool = nullptr;
std::atomic<int> g_hookResult{0};
std::atomic<int> g_hookCalls{0};

void RunHookIfArmed() {
    if (!g_hookArmed.load(std::memory_order_acquire)) return;
    if (std::this_thread::get_id() != g_hookThread) return;
    bool expected = true;
    if (!g_hookArmed.compare_exchange_strong(expected, false)) return;
    g_hookCalls.fetch_add(1, std::memory_order_relaxed);
    const HookAction action = g_hookAction;
    void* const pool = g_hookPool;
    int result = ULT_ERROR_STATE;
    std::thread racer([action, pool, &result] {
        result = action == HookAction::DestroyPool
            ? sceUltWaitingQueueResourcePoolDestroy(pool)
            : sceUltFinalize();
    });
    racer.join();
    g_hookResult.store(result, std::memory_order_release);
}

void Require(bool passed, const char* message) {
    if (!passed) {
        std::fprintf(stderr, "%s\n", message);
        std::abort();
    }
}

struct alignas(8) Object {
    std::uint8_t bytes[256]{};
};

int RunHookCase(HookAction action) {
    Require(sceUltInitialize() == ULT_OK, "initialize failed");
    Object pool{};
    Object rwlock{};
    alignas(8) std::uint8_t workArea[2048]{};
    Require(sceUltWaitingQueueResourcePoolCreate(&pool, "pool", 2, 2, workArea, nullptr, 0) == ULT_OK, "pool create failed");

    g_hookAction = action;
    g_hookPool = &pool;
    g_hookResult.store(ULT_ERROR_STATE, std::memory_order_relaxed);
    g_hookCalls.store(0, std::memory_order_relaxed);
    g_hookThread = std::this_thread::get_id();
    g_hookArmed.store(true, std::memory_order_release);

    const int createResult = sceUltReaderWriterLockCreate(&rwlock, "rw", &pool, nullptr, 0);
    g_hookArmed.store(false, std::memory_order_release);

    const int hookCalls = g_hookCalls.load(std::memory_order_relaxed);
    const int raceResult = g_hookResult.load(std::memory_order_acquire);
    UltWaitingQueueResourcePoolInfo poolInfo{};
    const int poolInfoResult = sceUltGetWaitingQueueResourcePoolInfo(&pool, &poolInfo);
    UltReaderWriterLockInfo rwInfo{};
    const int rwInfoResult = sceUltGetReaderWriterLockInfo(&rwlock, &rwInfo, nullptr, 0);

    std::printf("action=%d calls=%d create=%d race=%d poolInfo=%d rwInfo=%d\n",
                static_cast<int>(action), hookCalls, createResult, raceResult, poolInfoResult, rwInfoResult);
    Require(hookCalls == 1, "allocation hook did not trigger");
    Require(raceResult == ULT_OK, "racing destroy or finalize failed");
    Require(poolInfoResult == ULT_ERROR_STATE, "pool remained registered after destroy or finalize");
    Require(createResult == ULT_ERROR_INVALID, "rwlock create accepted a destroyed or finalized pool");
    Require(rwInfoResult == ULT_ERROR_STATE, "rwlock remained registered after rejected create");
    Require(sceUltFinalize() == ULT_OK, "final cleanup failed");
    return 0;
}

int RunConcurrentStress() {
    Require(sceUltInitialize() == ULT_OK, "initialize failed");
    for (int round = 0; round < 300; ++round) {
        Object pool{};
        Object rwlock{};
        alignas(8) std::uint8_t workArea[2048]{};
        Require(sceUltWaitingQueueResourcePoolCreate(&pool, "pool", 2, 2, workArea, nullptr, 0) == ULT_OK, "pool create failed");
        int createResult = ULT_ERROR_STATE;
        int destroyResult = ULT_ERROR_STATE;
        std::atomic<bool> go{false};
        std::thread creator([&] {
            while (!go.load(std::memory_order_acquire)) {}
            createResult = sceUltReaderWriterLockCreate(&rwlock, "rw", &pool, nullptr, 0);
        });
        std::thread destroyer([&] {
            while (!go.load(std::memory_order_acquire)) {}
            destroyResult = sceUltWaitingQueueResourcePoolDestroy(&pool);
        });
        go.store(true, std::memory_order_release);
        creator.join();
        destroyer.join();
        Require(destroyResult == ULT_OK, "pool destroy failed");
        Require(createResult == ULT_OK || createResult == ULT_ERROR_INVALID, "unexpected rwlock create result");
        if (createResult == ULT_OK) {
            Require(sceUltReaderWriterLockDestroy(&rwlock) == ULT_OK, "rwlock destroy failed");
        }
    }
    for (int round = 0; round < 200; ++round) {
        Object rwlock{};
        int createResult = ULT_ERROR_STATE;
        int finalizeResult = ULT_ERROR_STATE;
        std::atomic<bool> go{false};
        std::thread creator([&] {
            while (!go.load(std::memory_order_acquire)) {}
            createResult = sceUltReaderWriterLockCreate(&rwlock, "rw", nullptr, nullptr, 0);
        });
        std::thread finalizer([&] {
            while (!go.load(std::memory_order_acquire)) {}
            finalizeResult = sceUltFinalize();
        });
        go.store(true, std::memory_order_release);
        creator.join();
        finalizer.join();
        Require(finalizeResult == ULT_OK, "finalize failed");
        Require(createResult == ULT_OK, "null-pool rwlock create failed");
        const int destroyResult = sceUltReaderWriterLockDestroy(&rwlock);
        Require(destroyResult == ULT_OK || destroyResult == ULT_ERROR_STATE, "unexpected null-pool rwlock destroy result");
    }
    Require(sceUltFinalize() == ULT_OK, "final cleanup failed");
    return 0;
}

}

void* operator new(std::size_t size) {
    RunHookIfArmed();
    if (void* memory = std::malloc(size ? size : 1)) return memory;
    throw std::bad_alloc();
}

void operator delete(void* memory) noexcept {
    std::free(memory);
}

void operator delete(void* memory, std::size_t) noexcept {
    ::operator delete(memory);
}

int main(int argc, char** argv) {
    if (argc < 2) {
        Require(false, "expected test case name");
    }
    if (std::strcmp(argv[1], "pool-destroy") == 0) {
        return RunHookCase(HookAction::DestroyPool);
    }
    if (std::strcmp(argv[1], "finalize") == 0) {
        return RunHookCase(HookAction::Finalize);
    }
    if (std::strcmp(argv[1], "concurrent-stress") == 0) {
        return RunConcurrentStress();
    }
    Require(false, "unknown test case name");
    return 1;
}
