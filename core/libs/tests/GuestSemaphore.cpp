#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Semaphore/include/Semaphore.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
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
    KernelUseconds timeout = 30000000;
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
    Require(sceKernelCreateSema(&rejected, "rejected", 0, 0, -1, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    for (std::uint32_t attr = 3; attr <= 0x320; ++attr) {
        if (attr >= 0x100 && attr <= 0x102) continue;
        Require(sceKernelCreateSema(&rejected, "rejected", attr, 0, 1, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    }
    for (const auto& name : {std::string{}, std::string(80, 'x')}) {
        KernelSema accepted = nullptr;
        Require(sceKernelCreateSema(&accepted, name.c_str(), 0, 0, 1, nullptr) == SCE_OK && accepted != nullptr);
        Require(sceKernelDeleteSema(accepted) == SCE_OK);
    }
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

static std::size_t QueuedCount(KernelSema sem) {
    const auto object = KernelSemaObjectForTests_nid_no_patch(sem);
    Require(object != nullptr);
    std::lock_guard<std::mutex> lock(object->mutex);
    return object->queue.size();
}

static std::mutex g_deleteCopyOutMutex;
static std::condition_variable g_deleteCopyOutCv;
static std::uintptr_t g_deleteCopyOutTarget = 0;
static bool g_deleteCopyOutEntered = false;
static bool g_deleteCopyOutReleased = false;

static void PauseDeleteTimeoutWriteHook(std::uintptr_t address, std::size_t) {
    std::unique_lock<std::mutex> lock(g_deleteCopyOutMutex);
    if (address != g_deleteCopyOutTarget) return;
    g_deleteCopyOutTarget = 0;
    g_deleteCopyOutEntered = true;
    g_deleteCopyOutCv.notify_all();
    g_deleteCopyOutCv.wait(lock, [] { return g_deleteCopyOutReleased; });
}

static void RequireDeleteDuringTimeoutCopyOut() {
    KernelSema sem = nullptr;
    Require(sceKernelCreateSema(&sem, "delete_copy_out", 0, 0, 1, nullptr) == SCE_OK);
    KernelUseconds timeout = 120000000;
    {
        std::lock_guard<std::mutex> lock(g_deleteCopyOutMutex);
        g_deleteCopyOutTarget = reinterpret_cast<std::uintptr_t>(&timeout);
        g_deleteCopyOutEntered = false;
        g_deleteCopyOutReleased = false;
    }
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(PauseDeleteTimeoutWriteHook);
    int waitResult = -1;
    std::thread waiter([&] {
        waitResult = sceKernelWaitSema(sem, 1, &timeout);
    });
    const auto queueDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (QueuedCount(sem) != 1 && std::chrono::steady_clock::now() < queueDeadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    Require(QueuedCount(sem) == 1);
    Require(sceKernelDeleteSema(sem) == SCE_OK);
    Require(sceKernelDeleteSema(sem) == SCE_KERNEL_ERROR_ESRCH);
    {
        std::unique_lock<std::mutex> lock(g_deleteCopyOutMutex);
        Require(g_deleteCopyOutCv.wait_for(lock, std::chrono::milliseconds(5000), [] { return g_deleteCopyOutEntered; }));
        g_deleteCopyOutReleased = true;
    }
    g_deleteCopyOutCv.notify_all();
    waiter.join();
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    Require(waitResult == SCE_KERNEL_ERROR_EACCES);
    Require(timeout <= 120000000);
}

static void RequireDeleteDuringTimeoutCopyIn() {
    KernelSema sem = nullptr;
    Require(sceKernelCreateSema(&sem, "delete_copy_in", 0, 0, 1, nullptr) == SCE_OK);
    KernelUseconds timeout = 120000000;
    {
        std::lock_guard<std::mutex> lock(g_deleteCopyOutMutex);
        g_deleteCopyOutTarget = reinterpret_cast<std::uintptr_t>(&timeout);
        g_deleteCopyOutEntered = false;
        g_deleteCopyOutReleased = false;
    }
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(PauseDeleteTimeoutWriteHook);
    int waitResult = -1;
    std::thread waiter([&] {
        waitResult = sceKernelWaitSema(sem, 1, &timeout);
    });
    {
        std::unique_lock<std::mutex> lock(g_deleteCopyOutMutex);
        Require(g_deleteCopyOutCv.wait_for(lock, std::chrono::milliseconds(5000), [] { return g_deleteCopyOutEntered; }));
    }
    Require(WaiterCount(sem) == 0);
    Require(sceKernelDeleteSema(sem) == SCE_OK);
    Require(sceKernelDeleteSema(sem) == SCE_KERNEL_ERROR_ESRCH);
    {
        std::lock_guard<std::mutex> lock(g_deleteCopyOutMutex);
        g_deleteCopyOutReleased = true;
    }
    g_deleteCopyOutCv.notify_all();
    waiter.join();
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    Require(waitResult == SCE_KERNEL_ERROR_EACCES);
}

static void RequireCancelDuringTimeoutCopyIn() {
    KernelSema sem = nullptr;
    Require(sceKernelCreateSema(&sem, "cancel_copy_in", 0, 0, 1, nullptr) == SCE_OK);
    KernelUseconds timeout = 120000000;
    {
        std::lock_guard<std::mutex> lock(g_deleteCopyOutMutex);
        g_deleteCopyOutTarget = reinterpret_cast<std::uintptr_t>(&timeout);
        g_deleteCopyOutEntered = false;
        g_deleteCopyOutReleased = false;
    }
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(PauseDeleteTimeoutWriteHook);
    int waitResult = -1;
    std::thread waiter([&] {
        waitResult = sceKernelWaitSema(sem, 1, &timeout);
    });
    {
        std::unique_lock<std::mutex> lock(g_deleteCopyOutMutex);
        Require(g_deleteCopyOutCv.wait_for(lock, std::chrono::milliseconds(5000), [] { return g_deleteCopyOutEntered; }));
    }
    Require(sceKernelCancelSema(sem, 1, nullptr) == SCE_OK);
    {
        std::lock_guard<std::mutex> lock(g_deleteCopyOutMutex);
        g_deleteCopyOutReleased = true;
    }
    g_deleteCopyOutCv.notify_all();
    waiter.join();
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    Require(waitResult == SCE_OK);
    Require(sceKernelPollSema(sem, 1) == SCE_KERNEL_ERROR_EBUSY);
    Require(sceKernelDeleteSema(sem) == SCE_OK);
}

static void RequireCompetingDeletesIdle() {
    for (int round = 0; round < 64; ++round) {
        KernelSema sem = nullptr;
        Require(sceKernelCreateSema(&sem, "competing_delete", 0, 0, 1, nullptr) == SCE_OK);
        Require(WaiterCount(sem) == 0);
        std::atomic<int> ready{0};
        int firstResult = -1;
        int secondResult = -1;
        std::thread first([&] {
            ready.fetch_add(1, std::memory_order_acq_rel);
            while (ready.load(std::memory_order_acquire) < 2) {}
            firstResult = sceKernelDeleteSema(sem);
        });
        std::thread second([&] {
            ready.fetch_add(1, std::memory_order_acq_rel);
            while (ready.load(std::memory_order_acquire) < 2) {}
            secondResult = sceKernelDeleteSema(sem);
        });
        first.join();
        second.join();
        Require((firstResult == SCE_OK && secondResult == SCE_KERNEL_ERROR_ESRCH) ||
                (secondResult == SCE_OK && firstResult == SCE_KERNEL_ERROR_ESRCH));
    }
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

    const auto cancelQueueDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    while (QueuedCount(sem) != 2 && std::chrono::steady_clock::now() < cancelQueueDeadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    Require(QueuedCount(sem) == 2);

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

#ifdef _WIN32
    SYSTEM_INFO sysInfo{};
    GetSystemInfo(&sysInfo);
    const std::size_t pageSize = sysInfo.dwPageSize;
    auto* const guardedPage = static_cast<char*>(VirtualAlloc(nullptr, 2 * pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    Require(guardedPage != nullptr);
    DWORD oldProtect = 0;
    Require(VirtualProtect(guardedPage + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
#else
    const long rawPageSize = sysconf(_SC_PAGESIZE);
    Require(rawPageSize > 0);
    const std::size_t pageSize = static_cast<std::size_t>(rawPageSize);
    auto* const guardedPage = static_cast<char*>(mmap(nullptr, 2 * pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(guardedPage != MAP_FAILED);
    Require(mprotect(guardedPage + pageSize, pageSize, PROT_NONE) == 0);
#endif
    auto* const roTimeouts = reinterpret_cast<KernelUseconds*>(guardedPage);
    roTimeouts[0] = 1000;
    roTimeouts[1] = 120000000;
#ifdef _WIN32
    Require(VirtualProtect(guardedPage, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
    Require(mprotect(guardedPage, pageSize, PROT_READ) == 0);
#endif
    static std::atomic<int> semaReadHookHits{0};
    static std::atomic<int> semaWriteHookHits{0};
    static std::atomic<std::uintptr_t> semaLastWriteAddress{0};
    const auto semaReadHook = [](std::uintptr_t, std::size_t) {
        semaReadHookHits.fetch_add(1, std::memory_order_relaxed);
        errno = 99;
    };
    const auto semaWriteHook = [](std::uintptr_t address, std::size_t) {
        semaWriteHookHits.fetch_add(1, std::memory_order_relaxed);
        semaLastWriteAddress.store(address, std::memory_order_relaxed);
        errno = 99;
    };
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(semaReadHook);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(semaWriteHook);

    semaReadHookHits = 0;
    semaWriteHookHits = 0;
    errno = 71;
    Require(sceKernelWaitSema(sem, 1, reinterpret_cast<KernelUseconds*>(0x10)) == SCE_KERNEL_ERROR_EFAULT && semaReadHookHits > 0 && errno == 71);
    semaReadHookHits = 0;
    semaWriteHookHits = 0;
    errno = 71;
    Require(sceKernelWaitSema(sem, 1, reinterpret_cast<KernelUseconds*>(guardedPage + pageSize)) == SCE_KERNEL_ERROR_EFAULT && semaReadHookHits > 0 && errno == 71);
    semaReadHookHits = 0;
    semaWriteHookHits = 0;
    semaLastWriteAddress = 0;
    errno = 71;
    Require(sceKernelWaitSema(sem, 1, roTimeouts) == SCE_KERNEL_ERROR_EFAULT && semaReadHookHits > 0 && semaWriteHookHits > 0 && semaLastWriteAddress == reinterpret_cast<std::uintptr_t>(roTimeouts) && errno == 71);

    semaReadHookHits = 0;
    semaWriteHookHits = 0;
    semaLastWriteAddress = 0;
    int wokenResult = -1;
    std::thread roWaiter([&] {
        errno = 71;
        wokenResult = sceKernelWaitSema(sem, 1, roTimeouts + 1);
        Require(errno == 71);
    });
    const auto roQueueDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (QueuedCount(sem) != 1 && std::chrono::steady_clock::now() < roQueueDeadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    Require(QueuedCount(sem) == 1);
    Require(sceKernelSignalSema(sem, 1) == SCE_OK);
    roWaiter.join();
    Require(wokenResult == SCE_OK && semaReadHookHits > 0 && semaWriteHookHits > 0);
    Require(semaLastWriteAddress == reinterpret_cast<std::uintptr_t>(roTimeouts + 1));
    Require(sceKernelPollSema(sem, 1) == SCE_KERNEL_ERROR_EBUSY);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);

    static std::atomic<std::uintptr_t> throwTimeoutTarget{0};
    static std::atomic<int> throwTimeoutHits{0};
    const auto throwTimeoutHook = [](std::uintptr_t address, std::size_t) {
        if (address == throwTimeoutTarget.load(std::memory_order_acquire)) {
            throwTimeoutHits.fetch_add(1, std::memory_order_relaxed);
            errno = 99;
            throw std::runtime_error("injected timeout copy failure");
        }
    };
    KernelUseconds throwTimeout = 120000000;
    throwTimeoutTarget.store(reinterpret_cast<std::uintptr_t>(&throwTimeout), std::memory_order_release);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(throwTimeoutHook);
    throwTimeoutHits = 0;
    wokenResult = -1;
    std::thread throwWriteWaiter([&] {
        errno = 71;
        wokenResult = sceKernelWaitSema(sem, 1, &throwTimeout);
        Require(errno == 71);
    });
    const auto throwQueueDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (QueuedCount(sem) != 1 && std::chrono::steady_clock::now() < throwQueueDeadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    Require(QueuedCount(sem) == 1);
    Require(sceKernelSignalSema(sem, 1) == SCE_OK);
    throwWriteWaiter.join();
    Require(wokenResult == SCE_OK && throwTimeoutHits == 1);
    Require(sceKernelPollSema(sem, 1) == SCE_KERNEL_ERROR_EBUSY);

    throwTimeout = 1000;
    throwTimeoutHits = 0;
    errno = 71;
    Require(sceKernelWaitSema(sem, 1, &throwTimeout) == SCE_KERNEL_ERROR_EFAULT && throwTimeoutHits == 1 && errno == 71);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);

    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(throwTimeoutHook);
    throwTimeoutHits = 0;
    errno = 71;
    Require(sceKernelWaitSema(sem, 1, &throwTimeout) == SCE_KERNEL_ERROR_EFAULT && throwTimeoutHits == 1 && errno == 71);
    Require(sceKernelSignalSema(sem, 1) == SCE_OK);
    errno = 71;
    Require(sceKernelWaitSema(sem, 1, &throwTimeout) == SCE_KERNEL_ERROR_EFAULT && throwTimeoutHits == 2 && errno == 71);
    Require(sceKernelPollSema(sem, 1) == SCE_OK);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    throwTimeoutTarget.store(0, std::memory_order_release);

#ifdef _WIN32
    Require(VirtualFree(guardedPage, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(guardedPage, 2 * pageSize) == 0);
#endif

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
    RequireDeleteDuringTimeoutCopyOut();
    RequireDeleteDuringTimeoutCopyIn();
    RequireCancelDuringTimeoutCopyIn();
    RequireCompetingDeletesIdle();
}
