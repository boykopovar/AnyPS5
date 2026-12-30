#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Barrier.hpp"
#include "SceTypes.hpp"
#include <array>
#include <atomic>
#include <cstdlib>
#include <mutex>
#include <stdexcept>
#include <thread>

static constexpr int GUEST_EBUSY = 16;
static constexpr int GUEST_EINVAL = 22;
static constexpr int PROCESS_PRIVATE = 0;
static constexpr int PROCESS_SHARED = 1;
static constexpr int BARRIER_SERIAL_THREAD = -1;
static constexpr unsigned WAITERS = 4;

static void Require(bool value) { if (!value) std::abort(); }

struct Context {
    PthreadBarrierPrivate* barrier = nullptr;
    std::atomic<int> serial{0};
    std::atomic<int> released{0};
};

static void* APS5_VABI Waiter(void* arg) {
    auto& context = *static_cast<Context*>(arg);
    const int result = pthread_barrier_wait_nid_postfix(&context.barrier);
    if (result == BARRIER_SERIAL_THREAD) ++context.serial;
    else if (result == 0) ++context.released;
    else std::abort();
    return nullptr;
}

static void* APS5_VABI DestroyingWaiter(void* arg) {
    auto& context = *static_cast<Context*>(arg);
    if (pthread_barrier_wait_nid_postfix(&context.barrier) == BARRIER_SERIAL_THREAD)
        context.serial = pthread_barrier_destroy_nid_postfix(&context.barrier) == 0 && context.barrier == nullptr ? 1 : -1;
    return nullptr;
}

static void RunWaiters(Context& context) {
    std::array<Pthread, WAITERS> threads{};
    for (auto& thread : threads) Require(scePthreadCreate(&thread, nullptr, Waiter, &context, nullptr) == 0);
    for (auto& thread : threads) Require(scePthreadJoin(thread, nullptr) == 0);
    Require(context.serial == 1 && context.released == static_cast<int>(WAITERS) - 1);
}

static void DestroyWhileWaiting() {
    Context context;
    Require(pthread_barrier_init_nid_postfix(&context.barrier, nullptr, 2) == 0);
    auto* const barrier = context.barrier;
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, Waiter, &context, nullptr) == 0);
    for (;;) {
        {
            std::lock_guard lock(barrier->mutex);
            if (barrier->arrived == 1) break;
        }
        std::this_thread::yield();
    }
    Require(pthread_barrier_destroy_nid_postfix(&context.barrier) == GUEST_EBUSY && context.barrier == barrier);
    Require(pthread_barrier_wait_nid_postfix(&context.barrier) == BARRIER_SERIAL_THREAD);
    Require(scePthreadJoin(thread, nullptr) == 0);
    Require(context.released == 1 && context.serial == 0);
    Require(pthread_barrier_destroy_nid_postfix(&context.barrier) == 0 && context.barrier == nullptr);
    Require(pthread_barrier_wait_nid_postfix(&context.barrier) == GUEST_EINVAL);
    Require(pthread_barrier_destroy_nid_postfix(&context.barrier) == GUEST_EINVAL);
}

int main() {
    DestroyWhileWaiting();
    PthreadBarrierattrPrivate* missing = nullptr;
    int pshared = -1;
    PthreadBarrierPrivate* nullBarrier = nullptr;
    Require(pthread_barrier_wait_nid_postfix(nullptr) == GUEST_EINVAL);
    Require(pthread_barrier_wait_nid_postfix(&nullBarrier) == GUEST_EINVAL);
    Require(pthread_barrierattr_init_nid_postfix(nullptr) == GUEST_EINVAL);
    Require(pthread_barrierattr_destroy_nid_postfix(nullptr) == GUEST_EINVAL);
    Require(pthread_barrierattr_destroy_nid_postfix(&missing) == GUEST_EINVAL);
    Require(pthread_barrierattr_getpshared_nid_postfix(nullptr, &pshared) == GUEST_EINVAL);
    Require(pthread_barrierattr_getpshared_nid_postfix(&missing, &pshared) == GUEST_EINVAL);
    Require(pthread_barrierattr_getpshared_nid_postfix(nullptr, nullptr) == GUEST_EINVAL);
    Require(pthread_barrierattr_getpshared_nid_postfix(&missing, nullptr) == GUEST_EINVAL);
    Require(pthread_barrierattr_setpshared_nid_postfix(nullptr, PROCESS_PRIVATE) == GUEST_EINVAL);
    Require(pthread_barrierattr_setpshared_nid_postfix(&missing, PROCESS_PRIVATE) == GUEST_EINVAL);
    Require(pshared == -1);

    const auto badAttr = reinterpret_cast<PthreadBarrierattrPrivate**>(std::uintptr_t{0x10});
    Require(pthread_barrierattr_init_nid_postfix(badAttr) == 14);
    Require(pthread_barrierattr_destroy_nid_postfix(badAttr) == GUEST_EINVAL);
    Require(pthread_barrierattr_getpshared_nid_postfix(badAttr, &pshared) == GUEST_EINVAL);
    Require(pthread_barrierattr_setpshared_nid_postfix(badAttr, PROCESS_PRIVATE) == GUEST_EINVAL);

    PthreadBarrierattrPrivate* attr = nullptr;
    Require(pthread_barrierattr_init_nid_postfix(&attr) == 0 && attr != nullptr);
    Require(pthread_barrierattr_getpshared_nid_postfix(&attr, reinterpret_cast<int*>(std::uintptr_t{0x10})) == 14);
    Require(pthread_barrierattr_getpshared_nid_postfix(&attr, &pshared) == 0 && pshared == PROCESS_PRIVATE);
    Require(pthread_barrierattr_setpshared_nid_postfix(&attr, 2) == GUEST_EINVAL);
    Require(pthread_barrierattr_setpshared_nid_postfix(&attr, -1) == GUEST_EINVAL);
    Require(pthread_barrierattr_setpshared_nid_postfix(&attr, PROCESS_SHARED) == GUEST_EINVAL);
    pshared = -1;
    Require(pthread_barrierattr_getpshared_nid_postfix(&attr, &pshared) == 0 && pshared == PROCESS_PRIVATE);
    Context afterRejectedShared;
    Require(pthread_barrier_init_nid_postfix(&afterRejectedShared.barrier, &attr, WAITERS) == 0);
    RunWaiters(afterRejectedShared);
    Require(pthread_barrier_destroy_nid_postfix(&afterRejectedShared.barrier) == 0);
    Require(pthread_barrierattr_setpshared_nid_postfix(&attr, PROCESS_PRIVATE) == 0);
    pshared = -1;
    Require(pthread_barrierattr_getpshared_nid_postfix(&attr, &pshared) == 0 && pshared == PROCESS_PRIVATE);
    bool rejected = false;
    try { pthread_barrierattr_getpshared_nid_postfix(&attr, nullptr); }
    catch (const std::invalid_argument&) { rejected = true; }
    Require(rejected);

    PthreadBarrierPrivate* invalid = nullptr;
    Require(pthread_barrier_destroy_nid_postfix(nullptr) == GUEST_EINVAL);
    Require(pthread_barrier_destroy_nid_postfix(&invalid) == GUEST_EINVAL);
    Require(pthread_barrier_init_nid_postfix(nullptr, &attr, 1) == GUEST_EINVAL);
    Require(pthread_barrier_init_nid_postfix(nullptr, nullptr, 1) == GUEST_EINVAL);
    Require(pthread_barrier_init_nid_postfix(nullptr, nullptr, 0) == GUEST_EINVAL);
    Require(pthread_barrier_init_nid_postfix(&invalid, nullptr, 0) == GUEST_EINVAL && invalid == nullptr);
    Require(pthread_barrier_init_nid_postfix(&invalid, &attr, 0) == GUEST_EINVAL && invalid == nullptr);
    Require(pthread_barrier_init_nid_postfix(&invalid, &attr, 0x80000000u) == GUEST_EINVAL && invalid == nullptr);
    Require(pthread_barrier_init_nid_postfix(&invalid, &attr, 0xffffffffu) == GUEST_EINVAL && invalid == nullptr);
    Require(pthread_barrier_destroy_nid_postfix(&invalid) == GUEST_EINVAL);

    const auto badBarrier = reinterpret_cast<PthreadBarrierPrivate**>(std::uintptr_t{0x10});
    Require(pthread_barrier_init_nid_postfix(badBarrier, nullptr, 1) == 14);
    Require(pthread_barrier_wait_nid_postfix(nullptr) == GUEST_EINVAL);
    Require(pthread_barrier_wait_nid_postfix(badBarrier) == GUEST_EINVAL);
    Require(pthread_barrier_destroy_nid_postfix(nullptr) == GUEST_EINVAL);
    Require(pthread_barrier_destroy_nid_postfix(badBarrier) == GUEST_EINVAL);

    auto* barrierPage = static_cast<PthreadBarrierPrivate**>(mmap_nid_postfix(nullptr, 4096, 3, 0x1002, -1, 0));
    Require(barrierPage != reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1)));
    Require(pthread_barrier_init_nid_postfix(barrierPage, nullptr, 2) == 0 && *barrierPage != nullptr);
    Require(mprotect_nid_postfix(barrierPage, 4096, 1) == 0);
    Require(pthread_barrier_destroy_nid_postfix(barrierPage) == 14);
    Require(mprotect_nid_postfix(barrierPage, 4096, 3) == 0);
    Require(pthread_barrier_destroy_nid_postfix(barrierPage) == 0 && *barrierPage == nullptr);
    Require(munmap_nid_postfix(barrierPage, 4096) == 0);

    auto* attrPage = static_cast<PthreadBarrierattrPrivate**>(mmap_nid_postfix(nullptr, 4096, 3, 0x1002, -1, 0));
    Require(attrPage != reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1)));
    Require(pthread_barrierattr_init_nid_postfix(attrPage) == 0 && *attrPage != nullptr);
    Require(mprotect_nid_postfix(attrPage, 4096, 1) == 0);
    Require(pthread_barrierattr_destroy_nid_postfix(attrPage) == 14);
    Require(mprotect_nid_postfix(attrPage, 4096, 3) == 0);
    Require(pthread_barrierattr_destroy_nid_postfix(attrPage) == 0 && *attrPage == nullptr);
    Require(munmap_nid_postfix(attrPage, 4096) == 0);

    Context withAttr;
    Require(pthread_barrier_init_nid_postfix(&withAttr.barrier, &attr, WAITERS) == 0 && withAttr.barrier != nullptr);
    Require(pthread_barrierattr_destroy_nid_postfix(&attr) == 0 && attr == nullptr);
    Require(pthread_barrierattr_destroy_nid_postfix(&attr) == GUEST_EINVAL);
    RunWaiters(withAttr);
    Require(pthread_barrier_destroy_nid_postfix(&withAttr.barrier) == 0 && withAttr.barrier == nullptr);

    Context withEmptyAttr;
    Require(pthread_barrier_init_nid_postfix(&withEmptyAttr.barrier, &missing, WAITERS) == 0);
    RunWaiters(withEmptyAttr);
    Require(pthread_barrier_destroy_nid_postfix(&withEmptyAttr.barrier) == 0);

    Context withoutAttr;
    Require(pthread_barrier_init_nid_postfix(&withoutAttr.barrier, nullptr, WAITERS) == 0);
    RunWaiters(withoutAttr);
    Require(pthread_barrier_destroy_nid_postfix(&withoutAttr.barrier) == 0);

    for (int round = 0; round < 50; ++round) {
        Context destroyed;
        Require(pthread_barrier_init_nid_postfix(&destroyed.barrier, nullptr, WAITERS) == 0);
        std::array<Pthread, WAITERS> threads{};
        for (auto& thread : threads) Require(scePthreadCreate(&thread, nullptr, DestroyingWaiter, &destroyed, nullptr) == 0);
        for (auto& thread : threads) Require(scePthreadJoin(thread, nullptr) == 0);
        Require(destroyed.serial == 1);
    }

    PthreadBarrierPrivate* single = nullptr;
    Require(pthread_barrier_destroy_nid_postfix(nullptr) == GUEST_EINVAL);
    Require(pthread_barrierattr_init_nid_postfix(&attr) == 0);
    Require(pthread_barrier_init_nid_postfix(&single, &attr, 1) == 0);
    Require(pthread_barrier_wait_nid_postfix(nullptr) == GUEST_EINVAL);
    Require(pthread_barrier_wait_nid_postfix(&single) == BARRIER_SERIAL_THREAD);
    Require(pthread_barrier_wait_nid_postfix(&single) == BARRIER_SERIAL_THREAD);
    Require(pthread_barrier_destroy_nid_postfix(&single) == 0);
    Require(pthread_barrierattr_destroy_nid_postfix(&attr) == 0);
}
