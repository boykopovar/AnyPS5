#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <thread>

static constexpr int SCE_OK = 0;
static constexpr int GUEST_ESRCH = 3;
static void* const CANCELED = reinterpret_cast<void*>(std::uintptr_t{1});

static void Require(bool condition) { if (!condition) std::abort(); }

struct Target {
    std::atomic<bool> started{false};
    std::atomic<bool> release{false};
};

struct Joiner {
    Pthread target = nullptr;
    std::atomic<bool> started{false};
};

static void* APS5_VABI Wait(void* opaque) {
    auto* target = static_cast<Target*>(opaque);
    target->started.store(true);
    while (!target->release.load()) std::this_thread::yield();
    return nullptr;
}

static void* APS5_VABI Join(void* opaque) {
    auto* joiner = static_cast<Joiner*>(opaque);
    joiner->started.store(true);
    scePthreadJoin(joiner->target, nullptr);
    return nullptr;
}

static bool Released(Pthread thread) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    char name[64];
    while (pthread_getname_np_nid_postfix(thread, name) != GUEST_ESRCH) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::yield();
    }
    return true;
}

static void Round(bool waitForJoin) {
    Target target;
    Pthread targetThread = nullptr;
    Require(scePthreadCreate(&targetThread, nullptr, Wait, &target, "join target") == SCE_OK);
    while (!target.started.load()) std::this_thread::yield();

    Joiner joiner;
    joiner.target = targetThread;
    Pthread joinerThread = nullptr;
    Require(scePthreadCreate(&joinerThread, nullptr, Join, &joiner, "joiner") == SCE_OK);
    while (!joiner.started.load()) std::this_thread::yield();
    if (waitForJoin) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    Require(scePthreadCancel(joinerThread) == SCE_OK);
    void* joined = nullptr;
    Require(scePthreadJoin(joinerThread, &joined) == SCE_OK);
    Require(joined == CANCELED);

    Require(scePthreadDetach(targetThread) == SCE_OK);
    target.release.store(true);
    Require(Released(targetThread));
    Require(scePthreadJoin(targetThread, nullptr) == SCE_KERNEL_ERROR_ESRCH);
    Require(scePthreadCancel(targetThread) == SCE_KERNEL_ERROR_ESRCH);
}

int main() {
    for (int round = 0; round < 10; ++round) {
        Round(false);
        Round(true);
    }
    return 0;
}
