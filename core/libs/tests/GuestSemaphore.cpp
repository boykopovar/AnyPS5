#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Semaphore/include/Semaphore.hpp"
#include "SceTypes.hpp"
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

static constexpr int SCE_OK = 0;

static void Require(bool value) { if (!value) std::abort(); }

struct Waiter {
    KernelSema sem = nullptr;
    bool timed = false;
    int result = SCE_OK;
};

static void* APS5_VABI Wait(void* arg) {
    auto& waiter = *static_cast<Waiter*>(arg);
    KernelUseconds timeout = 5000000;
    waiter.result = sceKernelWaitSema(waiter.sem, 1, waiter.timed ? &timeout : nullptr);
    return nullptr;
}

static void RequireInvalidArguments() {
    KernelSema rejected = nullptr;
    Require(sceKernelCreateSema(&rejected, "rejected", 0, 5, 3, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelCreateSema(&rejected, "rejected", 0, 0, 0, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelCreateSema(&rejected, "rejected", 0, -1, 3, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelCreateSema(&rejected, nullptr, 0, 0, 1, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelCreateSema(&rejected, reinterpret_cast<const char*>(1), 0, 0, 1, nullptr) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelCreateSema(reinterpret_cast<KernelSema*>(1), "bad output", 0, 0, 1, nullptr) == SCE_KERNEL_ERROR_EFAULT);
    bool nullOutputFaulted = false;
    try {
        sceKernelCreateSema(nullptr, "null output", 0, 0, 1, nullptr);
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        nullOutputFaulted = std::strncmp(message, "sceKernelCreateSema", 19) == 0 && std::strstr(message, "faults on") != nullptr;
    }
    Require(nullOutputFaulted);
    Require(sceKernelCreateSema(&rejected, "rejected", 0, 0, -1, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    for (std::uint32_t attr = 3; attr <= 0x320; ++attr) {
        if (attr >= 0x100 && attr <= 0x102) continue;
        Require(sceKernelCreateSema(&rejected, "rejected", attr, 0, 1, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    }
    for (const auto& name : {std::string{}, std::string(30, 'x'), std::string(31, 'x')}) {
        KernelSema accepted = nullptr;
        Require(sceKernelCreateSema(&accepted, name.c_str(), 0, 0, 1, nullptr) == SCE_OK && accepted != nullptr);
        Require(sceKernelDeleteSema(accepted) == SCE_OK);
    }
    for (const std::size_t length : {32u, 33u, 34u, 40u, 64u, 100u}) {
        KernelSema untouched = reinterpret_cast<KernelSema>(1);
        *__error_nid_postfix() = 77;
        Require(sceKernelCreateSema(&untouched, std::string(length, 'x').c_str(), 0, 0, 1, nullptr) == SCE_KERNEL_ERROR_ENAMETOOLONG);
        Require(*__error_nid_postfix() == 63);
        Require(untouched == reinterpret_cast<KernelSema>(1));
    }
    Require(sceKernelCreateSema(&rejected, std::string(32, 'x').c_str(), 3, 0, 1, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    for (const std::uint32_t attr : {0x100u, 0x101u, 0x102u}) {
        KernelSema accepted = nullptr;
        Require(sceKernelCreateSema(&accepted, "accepted", attr, 0, 1, nullptr) == SCE_OK);
        Require(sceKernelDeleteSema(accepted) == SCE_OK);
    }
    for (const std::uint32_t attr : {0x1000u, 0x10000u, 0x80000000u, 0xffffffffu})
        Require(sceKernelCreateSema(&rejected, "rejected", attr, 0, 1, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(rejected == nullptr);

    KernelSema sem = nullptr;
    Require(sceKernelCreateSema(&sem, "limits", 0, 2, 3, nullptr) == SCE_OK);
    Require(sceKernelPollSema(sem, 0) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelPollSema(sem, -1) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelPollSema(sem, 4) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelPollSema(sem, 100) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelPollSema(sem, 3) == SCE_KERNEL_ERROR_EBUSY);
    Require(sceKernelSignalSema(sem, 0) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelSignalSema(sem, -1) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelPollSema(sem, 2) == SCE_OK);
    Require(sceKernelSignalSema(sem, 3) == SCE_OK);
    Require(sceKernelPollSema(sem, 3) == SCE_OK);
    Require(sceKernelDeleteSema(sem) == SCE_OK);
    Require(ksem_wait_nid_postfix(-1) == -1 && *__error_nid_postfix() == 22);
    Require(ksem_trywait_nid_postfix(-1) == -1 && *__error_nid_postfix() == 22);
}

static void RequireDeletedHandles() {
    KernelSema sem = nullptr;
    Require(sceKernelCreateSema(&sem, "deleted", 0, 1, 3, nullptr) == SCE_OK);
    Require(sceKernelDeleteSema(sem) == SCE_OK);
    Require(sceKernelPollSema(sem, 1) == SCE_KERNEL_ERROR_ESRCH);
    Require(sceKernelSignalSema(sem, 1) == SCE_KERNEL_ERROR_ESRCH);
    Require(sceKernelDeleteSema(sem) == SCE_KERNEL_ERROR_ESRCH);
    KernelUseconds timeout = 1000;
    int waiters = -1;
    Require(sceKernelWaitSema(sem, 1, &timeout) == SCE_KERNEL_ERROR_ESRCH && timeout == 1000);
    Require(sceKernelCancelSema(sem, 0, &waiters) == SCE_KERNEL_ERROR_ESRCH && waiters == -1);

    KernelSema live = nullptr;
    Require(sceKernelCreateSema(&live, "live", 0, 1, 3, nullptr) == SCE_OK);
    Require(sceKernelPollSema(live, 1) == SCE_OK);
    Require(sceKernelSignalSema(live, 1) == SCE_OK);
    Require(sceKernelDeleteSema(live) == SCE_OK);

    KernelSema unknown = reinterpret_cast<KernelSema>(&waiters);
    Require(sceKernelPollSema(unknown, 1) == SCE_KERNEL_ERROR_ESRCH);
    Require(sceKernelDeleteSema(unknown) == SCE_KERNEL_ERROR_ESRCH);
}

static void RequireDeletedHandleNotReused() {
    for (int round = 0; round < 64; ++round) {
        KernelSema deleted = nullptr;
        Require(sceKernelCreateSema(&deleted, "first", 0, 1, 3, nullptr) == SCE_OK);
        Require(sceKernelDeleteSema(deleted) == SCE_OK);
        KernelSema next = nullptr;
        Require(sceKernelCreateSema(&next, "second", 0, 1, 3, nullptr) == SCE_OK);
        Require(next != deleted);
        int waiters = -1;
        KernelUseconds timeout = 1000;
        Require(sceKernelPollSema(deleted, 1) == SCE_KERNEL_ERROR_ESRCH);
        Require(sceKernelSignalSema(deleted, 1) == SCE_KERNEL_ERROR_ESRCH);
        Require(sceKernelWaitSema(deleted, 1, &timeout) == SCE_KERNEL_ERROR_ESRCH && timeout == 1000);
        Require(sceKernelCancelSema(deleted, 0, &waiters) == SCE_KERNEL_ERROR_ESRCH && waiters == -1);
        Require(sceKernelDeleteSema(deleted) == SCE_KERNEL_ERROR_ESRCH);
        Require(sceKernelPollSema(next, 1) == SCE_OK);
        Require(sceKernelPollSema(next, 1) == SCE_KERNEL_ERROR_EBUSY);
        Require(sceKernelSignalSema(next, 1) == SCE_OK);
        Require(sceKernelDeleteSema(next) == SCE_OK);
    }
}

static void* APS5_VABI PollUntilDeleted(void* arg) {
    const KernelSema sem = *static_cast<KernelSema*>(arg);
    for (int round = 0; round < 1000000; ++round) {
        const int result = sceKernelPollSema(sem, 1);
        if (result == SCE_KERNEL_ERROR_ESRCH) return nullptr;
        Require(result == SCE_OK || result == SCE_KERNEL_ERROR_EBUSY);
        sceKernelSignalSema(sem, 1);
    }
    std::abort();
}

static void RequireDeleteDuringUse() {
    for (int round = 0; round < 50; ++round) {
        KernelSema sem = nullptr;
        Require(sceKernelCreateSema(&sem, "racing", 0, 1, 1, nullptr) == SCE_OK);
        Pthread poller = nullptr;
        Require(scePthreadCreate(&poller, nullptr, PollUntilDeleted, &sem, nullptr) == SCE_OK);
        Require(sceKernelDeleteSema(sem) == SCE_OK);
        Require(scePthreadJoin(poller, nullptr) == SCE_OK);
    }
}

static int WaiterCount(KernelSema sem) {
    const auto object = KernelSemaObjectForTests_nid_no_patch(sem);
    Require(object != nullptr);
    std::lock_guard<std::mutex> lock(object->mutex);
    return object->waiterCount;
}

static void RequireZeroTimeout() {
    KernelSema sem = nullptr;
    Require(sceKernelCreateSema(&sem, "zero_timeout", 0, 1, 3, nullptr) == SCE_OK);

    KernelUseconds timeout = 0;
    Require(sceKernelWaitSema(sem, 1, &timeout) == SCE_OK && timeout == 0);
    Require(sceKernelPollSema(sem, 1) == SCE_KERNEL_ERROR_EBUSY);

    timeout = 0;
    Require(sceKernelWaitSema(sem, 1, &timeout) == SCE_KERNEL_ERROR_ETIMEDOUT && timeout == 0);
    Require(WaiterCount(sem) == 0);
    Require(sceKernelSignalSema(sem, 1) == SCE_OK);
    Require(sceKernelPollSema(sem, 1) == SCE_OK);

    timeout = 0;
    Require(sceKernelWaitSema(sem, 4, &timeout) == SCE_KERNEL_ERROR_EINVAL && timeout == 0);

    Waiter blocked{sem, false};
    Pthread blockedThread = nullptr;
    Require(scePthreadCreate(&blockedThread, nullptr, Wait, &blocked, nullptr) == SCE_OK);
    for (int i = 0; i < 5000 && WaiterCount(sem) != 1; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Require(WaiterCount(sem) == 1);
    timeout = 0;
    Require(sceKernelWaitSema(sem, 1, &timeout) == SCE_KERNEL_ERROR_ETIMEDOUT && timeout == 0);
    Require(WaiterCount(sem) == 1);
    Require(sceKernelSignalSema(sem, 1) == SCE_OK);
    Require(scePthreadJoin(blockedThread, nullptr) == SCE_OK);
    Require(blocked.result == SCE_OK);
    Require(sceKernelPollSema(sem, 1) == SCE_KERNEL_ERROR_EBUSY);
    Require(sceKernelDeleteSema(sem) == SCE_OK);
}

static KernelUseconds* MapTimeout() {
#ifdef _WIN32
    void* page = VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Require(page != nullptr);
    *static_cast<KernelUseconds*>(page) = 1000;
#else
    void* page = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(page != MAP_FAILED);
    *static_cast<KernelUseconds*>(page) = 1000;
#endif
    return static_cast<KernelUseconds*>(page);
}

static void MakeReadOnly(KernelUseconds* page) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(page, 4096, PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(page, 4096, PROT_READ) == 0);
#endif
}

static void UnmapTimeout(KernelUseconds* page) {
#ifdef _WIN32
    Require(VirtualFree(page, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(page, 4096) == 0);
#endif
}

static void RequireInvalidWaitPointers() {
    KernelSema sem = nullptr;
    Require(sceKernelCreateSema(&sem, "wait_pointers", 0, 1, 2, nullptr) == SCE_OK);
    auto* bad = reinterpret_cast<KernelUseconds*>(0x10);
    Require(sceKernelWaitSema(sem, 3, bad) == SCE_KERNEL_ERROR_EFAULT);
    errno = 12345;
    Require(sceKernelWaitSema(sem, 1, bad) == SCE_KERNEL_ERROR_EFAULT);
    Require(errno == 12345);
    Require(WaiterCount(sem) == 0);

    KernelUseconds* readOnly = MapTimeout();
    MakeReadOnly(readOnly);
    errno = 12345;
    Require(sceKernelWaitSema(sem, 1, readOnly) == SCE_KERNEL_ERROR_EFAULT);
    Require(errno == 12345);
    Require(WaiterCount(sem) == 0);
    Require(sceKernelWaitSema(sem, 3, readOnly) == SCE_KERNEL_ERROR_EFAULT);
    Require(*readOnly == 1000);
    Require(sceKernelPollSema(sem, 1) == SCE_OK);
    Require(sceKernelPollSema(sem, 1) == SCE_KERNEL_ERROR_EBUSY);
    UnmapTimeout(readOnly);

    KernelUseconds* lateTimeout = MapTimeout();
    *lateTimeout = 5000000;
    int lateResult = SCE_OK;
    int lateErrno = 0;
    std::thread lateWait([&] {
        errno = 12345;
        lateResult = sceKernelWaitSema(sem, 1, lateTimeout);
        lateErrno = errno;
    });
    for (int i = 0; i < 5000 && WaiterCount(sem) != 1; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Require(WaiterCount(sem) == 1);
    MakeReadOnly(lateTimeout);
    Require(sceKernelSignalSema(sem, 1) == SCE_OK);
    lateWait.join();
    Require(lateResult == SCE_KERNEL_ERROR_EFAULT);
    Require(lateErrno == 12345);
    Require(WaiterCount(sem) == 0);
    Require(sceKernelPollSema(sem, 1) == SCE_KERNEL_ERROR_EBUSY);
    UnmapTimeout(lateTimeout);

    KernelUseconds* expiryTimeout = MapTimeout();
    *expiryTimeout = 1000000;
    int expiryResult = SCE_OK;
    int expiryErrno = 0;
    std::thread expiryWait([&] {
        errno = 12345;
        expiryResult = sceKernelWaitSema(sem, 1, expiryTimeout);
        expiryErrno = errno;
    });
    for (int i = 0; i < 5000 && WaiterCount(sem) != 1; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Require(WaiterCount(sem) == 1);
    MakeReadOnly(expiryTimeout);
    expiryWait.join();
    Require(expiryResult == SCE_KERNEL_ERROR_EFAULT);
    Require(expiryErrno == 12345);
    Require(WaiterCount(sem) == 0);
    UnmapTimeout(expiryTimeout);
    Require(sceKernelSignalSema(sem, 1) == SCE_OK);
    Require(sceKernelPollSema(sem, 1) == SCE_OK);
    Require(sceKernelDeleteSema(sem) == SCE_OK);
}

static int errnoMismatches = 0;

static void CheckErrno(const char* call, int result, int expectedResult, int expectedErrno) {
    const int actual = *__error_nid_postfix();
    *__error_nid_postfix() = 77;
    if (result == expectedResult && actual == expectedErrno) return;
    ++errnoMismatches;
    std::fprintf(stderr, "%s: result 0x%x errno %d; expected 0x%x errno %d\n", call, static_cast<unsigned>(result), actual, static_cast<unsigned>(expectedResult), expectedErrno);
    *__error_nid_postfix() = 77;
}

struct ErrnoWaiter {
    KernelSema sem = nullptr;
    int result = SCE_OK;
    int error = 0;
};

static void* APS5_VABI WaitKeepingErrno(void* arg) {
    auto& waiter = *static_cast<ErrnoWaiter*>(arg);
    KernelUseconds timeout = 5000000;
    *__error_nid_postfix() = 77;
    waiter.result = sceKernelWaitSema(waiter.sem, 1, &timeout);
    waiter.error = *__error_nid_postfix();
    return nullptr;
}

static void CheckCanceledWaitErrno(KernelSema sem) {
    ErrnoWaiter waiter{sem};
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, WaitKeepingErrno, &waiter, "canceled wait") == SCE_OK);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    int waiting = 0;
    while (waiting == 0 && std::chrono::steady_clock::now() < deadline) {
        Require(sceKernelCancelSema(sem, 0, &waiting) == SCE_OK);
        std::this_thread::yield();
    }
    Require(waiting == 1);
    Require(scePthreadJoin(thread, nullptr) == SCE_OK);
    *__error_nid_postfix() = waiter.error;
    CheckErrno("wait, canceled", waiter.result, SCE_KERNEL_ERROR_ECANCELED, 85);
}

static void RequireGuestErrno() {
    const int saved = *__error_nid_postfix();
    *__error_nid_postfix() = 77;
    KernelSema sem = nullptr;
    CheckErrno("create, initial count above the maximum", sceKernelCreateSema(&sem, "errno", 1, 2, 1, nullptr), SCE_KERNEL_ERROR_EINVAL, 22);
    CheckErrno("create, maximum 0", sceKernelCreateSema(&sem, "errno", 1, 0, 0, nullptr), SCE_KERNEL_ERROR_EINVAL, 22);
    CheckErrno("create, maximum -1", sceKernelCreateSema(&sem, "errno", 1, 0, -1, nullptr), SCE_KERNEL_ERROR_EINVAL, 22);
    CheckErrno("create, initial count -1", sceKernelCreateSema(&sem, "errno", 1, -1, 64, nullptr), SCE_KERNEL_ERROR_EINVAL, 22);
    CheckErrno("create, attribute 3", sceKernelCreateSema(&sem, "errno", 3, 0, 64, nullptr), SCE_KERNEL_ERROR_EINVAL, 22);
    CheckErrno("create, null name", sceKernelCreateSema(&sem, nullptr, 1, 0, 64, nullptr), SCE_KERNEL_ERROR_EINVAL, 22);
    CheckErrno("create, unreadable name", sceKernelCreateSema(&sem, reinterpret_cast<const char*>(1), 1, 0, 64, nullptr), SCE_KERNEL_ERROR_EFAULT, 77);
    KernelSema untouched = reinterpret_cast<KernelSema>(1);
    CheckErrno("create, 32-byte name", sceKernelCreateSema(&untouched, std::string(32, 'x').c_str(), 1, 0, 64, nullptr), SCE_KERNEL_ERROR_ENAMETOOLONG, 63);
    Require(untouched == reinterpret_cast<KernelSema>(1));
    Require(sem == nullptr);
    CheckErrno("create", sceKernelCreateSema(&sem, "errno", 1, 1, 10, nullptr), SCE_OK, 77);

    KernelUseconds timeout = 1000;
    CheckErrno("wait, no timeout", sceKernelWaitSema(sem, 1, nullptr), SCE_OK, 77);
    CheckErrno("wait, 1000 us", sceKernelWaitSema(sem, 1, &timeout), SCE_KERNEL_ERROR_ETIMEDOUT, 60);
    timeout = 0;
    CheckErrno("wait, 0 us", sceKernelWaitSema(sem, 1, &timeout), SCE_KERNEL_ERROR_ETIMEDOUT, 60);
    CheckErrno("signal", sceKernelSignalSema(sem, 1), SCE_OK, 77);
    timeout = 1000;
    CheckErrno("wait, 2 of 1", sceKernelWaitSema(sem, 2, &timeout), SCE_KERNEL_ERROR_ETIMEDOUT, 60);
    for (const int need : {0, -1, 11}) {
        timeout = 1000;
        CheckErrno("wait, need out of range", sceKernelWaitSema(sem, need, &timeout), SCE_KERNEL_ERROR_EINVAL, 22);
        Require(timeout == 1000);
    }
    CheckErrno("wait, unreadable timeout", sceKernelWaitSema(sem, 1, reinterpret_cast<KernelUseconds*>(0x10)), SCE_KERNEL_ERROR_EFAULT, 77);
    CheckErrno("poll", sceKernelPollSema(sem, 1), SCE_OK, 77);
    CheckErrno("poll, empty", sceKernelPollSema(sem, 1), SCE_KERNEL_ERROR_EBUSY, 16);
    CheckErrno("poll, need 0", sceKernelPollSema(sem, 0), SCE_KERNEL_ERROR_EINVAL, 77);
    CheckErrno("signal, above the maximum", sceKernelSignalSema(sem, 20), SCE_KERNEL_ERROR_EINVAL, 22);
    CheckErrno("signal, count 0", sceKernelSignalSema(sem, 0), SCE_KERNEL_ERROR_EINVAL, 77);

    int waiters = -7;
    CheckErrno("cancel, above the maximum", sceKernelCancelSema(sem, 11, &waiters), SCE_KERNEL_ERROR_EINVAL, 22);
    Require(waiters == -7);
    CheckErrno("cancel, null handle", sceKernelCancelSema(nullptr, 0, &waiters), SCE_KERNEL_ERROR_ESRCH, 3);
    CheckErrno("cancel, unknown handle", sceKernelCancelSema(reinterpret_cast<KernelSema>(&waiters), 0, &waiters), SCE_KERNEL_ERROR_ESRCH, 3);
    CheckErrno("cancel", sceKernelCancelSema(sem, 0, &waiters), SCE_OK, 77);
    CheckCanceledWaitErrno(sem);

    CheckErrno("delete", sceKernelDeleteSema(sem), SCE_OK, 77);
    CheckErrno("wait, deleted handle", sceKernelWaitSema(sem, 1, &timeout), SCE_KERNEL_ERROR_ESRCH, 3);
    CheckErrno("wait, null handle", sceKernelWaitSema(nullptr, 1, &timeout), SCE_KERNEL_ERROR_ESRCH, 3);
    CheckErrno("poll, deleted handle", sceKernelPollSema(sem, 1), SCE_KERNEL_ERROR_ESRCH, 77);
    CheckErrno("signal, deleted handle", sceKernelSignalSema(sem, 1), SCE_KERNEL_ERROR_ESRCH, 77);
    CheckErrno("delete, deleted handle", sceKernelDeleteSema(sem), SCE_KERNEL_ERROR_ESRCH, 77);
    Require(errnoMismatches == 0);
    *__error_nid_postfix() = saved;
}

int main() {
    KernelUseconds nullTimeout = 1000;
    int nullWaiters = -1;
    Require(sceKernelWaitSema(nullptr, 1, nullptr) == SCE_KERNEL_ERROR_ESRCH);
    Require(sceKernelWaitSema(nullptr, 1, &nullTimeout) == SCE_KERNEL_ERROR_ESRCH && nullTimeout == 1000);
    Require(sceKernelPollSema(nullptr, 1) == SCE_KERNEL_ERROR_ESRCH);
    Require(sceKernelSignalSema(nullptr, 1) == SCE_KERNEL_ERROR_ESRCH);
    Require(sceKernelCancelSema(nullptr, 0, &nullWaiters) == SCE_KERNEL_ERROR_ESRCH && nullWaiters == -1);
    Require(sceKernelDeleteSema(nullptr) == SCE_KERNEL_ERROR_ESRCH);
    KernelSema sem = nullptr;
    Require(sceKernelCreateSema(&sem, "cancel", 0, 1, 3, nullptr) == SCE_OK);

    int waiters = -1;
    Require(sceKernelCancelSema(sem, 4, &waiters) == SCE_KERNEL_ERROR_EINVAL);
    Require(waiters == -1);
    Require(sceKernelCancelSema(sem, 2, reinterpret_cast<int*>(0x10)) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelPollSema(sem, 1) == SCE_OK);
    Require(sceKernelPollSema(sem, 1) == SCE_KERNEL_ERROR_EBUSY);

    Require(sceKernelCancelSema(sem, 2, &waiters) == SCE_OK && waiters == 0);
    Require(sceKernelPollSema(sem, 2) == SCE_OK);
    Require(sceKernelPollSema(sem, 1) == SCE_KERNEL_ERROR_EBUSY);

    Require(sceKernelCancelSema(sem, -1, nullptr) == SCE_OK);
    Require(sceKernelPollSema(sem, 1) == SCE_OK);
    Require(sceKernelPollSema(sem, 1) == SCE_KERNEL_ERROR_EBUSY);

    Waiter blocked{sem, false};
    Waiter timed{sem, true};
    Pthread blockedThread = nullptr;
    Pthread timedThread = nullptr;
    Require(scePthreadCreate(&blockedThread, nullptr, Wait, &blocked, nullptr) == SCE_OK);
    Require(scePthreadCreate(&timedThread, nullptr, Wait, &timed, nullptr) == SCE_OK);

    int canceled = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    while (canceled < 2 && std::chrono::steady_clock::now() < deadline) {
        waiters = -1;
        Require(sceKernelCancelSema(sem, 0, &waiters) == SCE_OK);
        Require(waiters >= 0);
        canceled += waiters;
    }
    Require(scePthreadJoin(blockedThread, nullptr) == SCE_OK);
    Require(scePthreadJoin(timedThread, nullptr) == SCE_OK);
    Require(canceled == 2);
    Require(blocked.result == SCE_KERNEL_ERROR_ECANCELED);
    Require(timed.result == SCE_KERNEL_ERROR_ECANCELED);
    Require(sceKernelCancelSema(sem, 0, &waiters) == SCE_OK && waiters == 0);
    Require(sceKernelPollSema(sem, 1) == SCE_KERNEL_ERROR_EBUSY);

    KernelUseconds remaining = 1000;
    Require(sceKernelWaitSema(sem, 1, &remaining) == SCE_KERNEL_ERROR_ETIMEDOUT && remaining == 0);
    Require(sceKernelSignalSema(sem, 1) == SCE_OK);
    remaining = 5000000;
    Require(sceKernelWaitSema(sem, 1, &remaining) == SCE_OK && remaining > 0 && remaining <= 5000000);

    Require(sceKernelWaitSema(sem, 4, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    remaining = 1000;
    Require(sceKernelWaitSema(sem, 4, &remaining) == SCE_KERNEL_ERROR_EINVAL && remaining == 1000);
    Require(sceKernelWaitSema(sem, 0, &remaining) == SCE_KERNEL_ERROR_EINVAL && remaining == 1000);
    Require(sceKernelWaitSema(sem, -1, &remaining) == SCE_KERNEL_ERROR_EINVAL && remaining == 1000);

    Require(sceKernelSignalSema(sem, 1) == SCE_OK);
    Require(sceKernelWaitSema(sem, 1, nullptr) == SCE_OK);
    Require(sceKernelDeleteSema(sem) == SCE_OK);
    Require(ksem_wait_nid_postfix(-1) == -1 && *__error_nid_postfix() == 22);
    Require(ksem_trywait_nid_postfix(-1) == -1 && *__error_nid_postfix() == 22);

    RequireInvalidArguments();
    RequireDeletedHandles();
    RequireDeletedHandleNotReused();
    RequireDeleteDuringUse();
    RequireZeroTimeout();
    RequireInvalidWaitPointers();
    RequireGuestErrno();
}
