#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Mutex.hpp"
#include "SceTypes.hpp"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

namespace {

constexpr int Iterations = 20000;
constexpr int SpinsBeforeYield = 10000;

struct Round {
    PthreadMutex mutex = nullptr;
    int sceUnlock = -1;
    int posixUnlock = -1;
    PthreadMutex sceLocked = nullptr;
    PthreadMutex posixLocked = nullptr;
};

std::atomic<int> g_start{-1};
std::atomic<int> g_done{0};
std::atomic<int> g_inside{0};
std::atomic<int> g_overlaps{0};

void Require(bool value, const char* message) {
    if (!value) {
        std::fprintf(stderr, "%s\n", message);
        std::abort();
    }
}

void Hold() {
    if (g_inside.fetch_add(1, std::memory_order_acq_rel) != 0) g_overlaps.fetch_add(1, std::memory_order_relaxed);
    for (int spin = 0; spin < 200; ++spin) std::atomic_signal_fence(std::memory_order_seq_cst);
    g_inside.fetch_sub(1, std::memory_order_acq_rel);
}

template<typename Lock, typename Unlock>
void Run(std::vector<Round>& rounds, Lock lock, Unlock unlock, int Round::*result, PthreadMutex Round::*locked) {
    for (int index = 0; index < Iterations; ++index) {
        for (int spins = 0; g_start.load(std::memory_order_acquire) != index; ) {
            if (spins < SpinsBeforeYield) ++spins;
            else std::this_thread::yield();
        }
        auto& round = rounds[index];
        Require(lock(&round.mutex) == 0, "first lock of a statically initialised mutex returns 0");
        round.*locked = std::atomic_ref<PthreadMutex>(round.mutex).load(std::memory_order_acquire);
        Hold();
        round.*result = unlock(&round.mutex);
        g_done.fetch_add(1, std::memory_order_acq_rel);
    }
}

}

int main() {
    std::vector<Round> rounds(Iterations);
    std::thread sce([&] {
        Run(rounds, [](PthreadMutex* mutex) { return scePthreadMutexLock(mutex); }, [](PthreadMutex* mutex) { return scePthreadMutexUnlock(mutex); }, &Round::sceUnlock, &Round::sceLocked);
    });
    std::thread posix([&] {
        Run(rounds, [](PthreadMutex* mutex) { return pthread_mutex_lock_nid_postfix(mutex); }, [](PthreadMutex* mutex) { return pthread_mutex_unlock_nid_postfix(mutex); }, &Round::posixUnlock, &Round::posixLocked);
    });
    for (int index = 0; index < Iterations; ++index) {
        g_start.store(index, std::memory_order_release);
        while (g_done.load(std::memory_order_acquire) != 2 * (index + 1)) std::this_thread::yield();
    }
    sce.join();
    posix.join();
    int split = 0;
    int failedUnlocks = 0;
    for (const auto& round : rounds) {
        if (round.sceLocked != round.posixLocked) ++split;
        if (round.sceUnlock != 0 || round.posixUnlock != 0) ++failedUnlocks;
    }
    std::fprintf(stderr, "rounds %d split %d failed unlocks %d overlaps %d\n", Iterations, split, failedUnlocks, g_overlaps.load());
    Require(split == 0, "both entry points resolve a statically initialised mutex to the same object");
    Require(failedUnlocks == 0, "every unlock of a statically initialised mutex returns 0");
    Require(g_overlaps.load() == 0, "a statically initialised mutex excludes both entry points on first use");
    return 0;
}
