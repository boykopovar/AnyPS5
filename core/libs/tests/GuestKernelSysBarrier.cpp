#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "SceTypes.hpp"
#include <array>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

static constexpr int PROCESS_PRIVATE = 0;
static constexpr int PROCESS_SHARED = 1;
static constexpr int BARRIER_SERIAL_THREAD = -1;
static constexpr int MS_ASYNC = 0x1;
static constexpr int MS_INVALIDATE = 0x2;
static constexpr unsigned WAITERS = 4;

static void Require(bool value) { if (!value) std::abort(); }

template <typename TCall>
static bool Faults(TCall call, const char* function) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        return std::strstr(message, function) != nullptr && std::strstr(message, "faults on") != nullptr;
    }
    return false;
}
struct Context {
    PthreadBarrierPrivate* barrier = nullptr;
    std::atomic<int> serial{0};
    std::atomic<int> released{0};
};

static void* APS5_VABI Waiter(void* arg) {
    auto& context = *static_cast<Context*>(arg);
    const int result = scePthreadBarrierWait(&context.barrier);
    if (result == BARRIER_SERIAL_THREAD) ++context.serial;
    else if (result == 0) ++context.released;
    else std::abort();
    return nullptr;
}

int main() {
    PthreadBarrierattrPrivate* attr = nullptr;
    Require(scePthreadBarrierattrDestroy(nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadBarrierattrDestroy(&attr) == SCE_KERNEL_ERROR_EINVAL);
    Require(pthread_barrierattr_destroy_nid_postfix(nullptr) == 22);
    Require(pthread_barrierattr_destroy_nid_postfix(&attr) == 22);
    int pshared = -1;
    Require(scePthreadBarrierattrGetpshared(nullptr, &pshared) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadBarrierattrGetpshared(&attr, &pshared) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadBarrierattrGetpshared(nullptr, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadBarrierattrGetpshared(&attr, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(pthread_barrierattr_getpshared_nid_postfix(nullptr, &pshared) == 22);
    Require(pthread_barrierattr_getpshared_nid_postfix(&attr, &pshared) == 22);
    Require(pthread_barrierattr_getpshared_nid_postfix(nullptr, nullptr) == 22);
    Require(pthread_barrierattr_getpshared_nid_postfix(&attr, nullptr) == 22);
    Require(pshared == -1);
    Require(scePthreadBarrierattrInit(nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadBarrierattrInit(&attr) == 0 && attr != nullptr);
    Require(scePthreadBarrierattrGetpshared(nullptr, &pshared) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadBarrierattrGetpshared(nullptr, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(pthread_barrierattr_getpshared_nid_postfix(nullptr, &pshared) == 22);
    Require(pthread_barrierattr_getpshared_nid_postfix(nullptr, nullptr) == 22);
    Require(scePthreadBarrierattrGetpshared(&attr, &pshared) == 0 && pshared == PROCESS_PRIVATE);
    Require(pthread_barrierattr_setpshared_nid_postfix(&attr, -1) == 22);
    Require(pthread_barrierattr_setpshared_nid_postfix(&attr, 2) == 22);
    Require(pthread_barrierattr_setpshared_nid_postfix(&attr, 9999) == 22);
    Require(pthread_barrierattr_setpshared_nid_postfix(&attr, PROCESS_SHARED) == 22);
    Require(scePthreadBarrierattrSetpshared(&attr, -1) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadBarrierattrSetpshared(&attr, 2) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadBarrierattrSetpshared(&attr, 9999) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadBarrierattrSetpshared(&attr, PROCESS_SHARED) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadBarrierattrSetpshared(&attr, PROCESS_PRIVATE) == 0);

    Context context;
    Require(scePthreadBarrierInit(&context.barrier, &attr, 0, "zero") == SCE_KERNEL_ERROR_EINVAL && context.barrier == nullptr);
    Require(scePthreadBarrierInit(&context.barrier, nullptr, 0, "zero") == SCE_KERNEL_ERROR_EINVAL && context.barrier == nullptr);
    Require(scePthreadBarrierInit(nullptr, &attr, 0, "null") == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadBarrierInit(nullptr, nullptr, 0, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(pthread_barrier_init_nid_postfix(&context.barrier, &attr, 0) == 22 && context.barrier == nullptr);
    Require(pthread_barrier_init_nid_postfix(&context.barrier, nullptr, 0) == 22 && context.barrier == nullptr);
    Require(pthread_barrier_init_nid_postfix(nullptr, &attr, 0) == 22);
    Require(pthread_barrier_init_nid_postfix(nullptr, nullptr, 0) == 22);
    Require(scePthreadBarrierInit(&context.barrier, &attr, 0x80000000u, "over") == SCE_KERNEL_ERROR_EINVAL && context.barrier == nullptr);
    Require(scePthreadBarrierInit(nullptr, &attr, WAITERS, "null") == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadBarrierInit(&context.barrier, &attr, WAITERS, reinterpret_cast<const char*>(0x10)) == SCE_KERNEL_ERROR_EFAULT
        && context.barrier == nullptr);
    Require(scePthreadBarrierInit(&context.barrier, &attr, WAITERS, "01234567890123456789012345678901") == SCE_KERNEL_ERROR_ENAMETOOLONG
        && context.barrier == nullptr);
    Require(scePthreadBarrierInit(&context.barrier, &attr, WAITERS, "barrier") == 0 && context.barrier != nullptr);
    Require(scePthreadBarrierattrDestroy(&attr) == 0 && attr == nullptr);
    Require(scePthreadBarrierattrDestroy(&attr) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadBarrierattrDestroy(nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(pthread_barrierattr_destroy_nid_postfix(&attr) == 22);
    Require(pthread_barrierattr_destroy_nid_postfix(nullptr) == 22);
    Require(scePthreadBarrierattrGetpshared(nullptr, &pshared) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadBarrierattrGetpshared(&attr, &pshared) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadBarrierattrGetpshared(nullptr, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadBarrierattrGetpshared(&attr, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(pthread_barrierattr_getpshared_nid_postfix(nullptr, &pshared) == 22);
    Require(pthread_barrierattr_getpshared_nid_postfix(&attr, &pshared) == 22);
    Require(pthread_barrierattr_getpshared_nid_postfix(nullptr, nullptr) == 22);
    Require(pthread_barrierattr_getpshared_nid_postfix(&attr, nullptr) == 22);

    for (int round = 0; round < 2; ++round) {
        context.serial = 0;
        context.released = 0;
        std::array<Pthread, WAITERS> threads{};
        for (auto& thread : threads) Require(scePthreadCreate(&thread, nullptr, Waiter, &context, nullptr) == 0);
        for (auto& thread : threads) Require(scePthreadJoin(thread, nullptr) == 0);
        Require(context.serial == 1 && context.released == static_cast<int>(WAITERS) - 1);
    }
    Require(scePthreadBarrierDestroy(&context.barrier) == 0 && context.barrier == nullptr);
    Require(scePthreadBarrierDestroy(&context.barrier) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadBarrierWait(nullptr) == SCE_KERNEL_ERROR_EINVAL);

    PthreadBarrierPrivate* single = nullptr;
    Require(scePthreadBarrierInit(&single, nullptr, 0, nullptr) == SCE_KERNEL_ERROR_EINVAL && single == nullptr);
    Require(pthread_barrier_init_nid_postfix(&single, nullptr, 0) == 22 && single == nullptr);
    Require(scePthreadBarrierInit(&single, nullptr, 1, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmn") == SCE_KERNEL_ERROR_ENAMETOOLONG);
    Require(scePthreadBarrierInit(&single, nullptr, 1, nullptr) == 0);
    Require(scePthreadBarrierWait(&single) == BARRIER_SERIAL_THREAD);
    Require(scePthreadBarrierDestroy(&single) == 0);

    constexpr int ClockThreadCpuTimeId = 14;
    int clock = -1;
    int posixClock = 0;
    Require(scePthreadGetcpuclockid(scePthreadSelf(), &clock) == 0 && clock == ClockThreadCpuTimeId);
    Require(pthread_getcpuclockid_nid_postfix(scePthreadSelf(), &posixClock) == 0 && posixClock != ClockThreadCpuTimeId);
    Require(scePthreadGetcpuclockid(scePthreadSelf(), nullptr) == SCE_KERNEL_ERROR_EFAULT);
    Require(scePthreadGetcpuclockid(scePthreadSelf(), reinterpret_cast<int*>(0x10)) == SCE_KERNEL_ERROR_EFAULT);
    errno = 71;
    Require(Faults([] { pthread_getcpuclockid_nid_postfix(scePthreadSelf(), reinterpret_cast<int*>(0x10)); }, "pthread_getcpuclockid"));
    Require(errno == 71);
    Require(scePthreadGetcpuclockid(nullptr, &clock) == SCE_KERNEL_ERROR_EINVAL);

    Context clockContext;
    Require(scePthreadBarrierInit(&clockContext.barrier, nullptr, 2, nullptr) == 0);
    Pthread clockThread = nullptr;
    Require(scePthreadCreate(&clockThread, nullptr, Waiter, &clockContext, nullptr) == 0);
    int otherClock = -1;
    int otherPosixClock = 0;
    Require(scePthreadGetcpuclockid(clockThread, &otherClock) == 0 && otherClock == ClockThreadCpuTimeId);
    Require(pthread_getcpuclockid_nid_postfix(clockThread, &otherPosixClock) == 0 && otherPosixClock != ClockThreadCpuTimeId);
    const int release = scePthreadBarrierWait(&clockContext.barrier);
    Require(release == 0 || release == BARRIER_SERIAL_THREAD);
    Require(scePthreadJoin(clockThread, nullptr) == 0);
    Require(scePthreadBarrierDestroy(&clockContext.barrier) == 0);

    Require(pthread_setconcurrency_nid_postfix(3) == 0 && scePthreadGetconcurrency() == static_cast<int>(0x80020003));
    Require(pthread_setconcurrency_nid_postfix(0) == 0 && scePthreadGetconcurrency() == 0);

    auto* unmapped = reinterpret_cast<void*>(static_cast<std::uintptr_t>(0x4000));
    Require(sceKernelMsync(unmapped, 0x4000, 0) == SCE_KERNEL_ERROR_ENOMEM);
    Require(sceKernelMsync(unmapped, 0x4000, MS_ASYNC | MS_INVALIDATE) == SCE_KERNEL_ERROR_EINVAL);
    return 0;
}
