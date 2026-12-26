#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <chrono>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

extern "C" {

int APS5_Test_GetEventFlagWaiterCount(KernelEventFlag handle);
}

static constexpr std::uint32_t EVF_ATTR_FIFO_MULTI = 0x21;
static constexpr std::uint32_t EVF_WAITMODE_OR = 0x02;
static constexpr std::uint32_t EVF_WAITMODE_CLEAR_ALL = 0x10;

struct Waiter {
    std::thread thread;
    std::atomic<bool> done{false};
    int result = -1;
    std::uint64_t pattern = UINT64_MAX;
};

static void StartWaiter(Waiter& waiter, KernelEventFlag flag, std::uint64_t bits, std::uint32_t mode) {
    waiter.thread = std::thread([&waiter, flag, bits, mode] {
        waiter.result = sceKernelWaitEventFlag(flag, bits, mode, &waiter.pattern, nullptr);
        waiter.done = true;
    });
}

static bool WaitForCompletion(Waiter& waiter, std::chrono::steady_clock::time_point deadline) {
    while (!waiter.done) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::yield();
    }
    return true;
}

static int WaitForWaiters(KernelEventFlag flag, int expected) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    int actual = APS5_Test_GetEventFlagWaiterCount(flag);
    while (actual != expected && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::yield();
        actual = APS5_Test_GetEventFlagWaiterCount(flag);
    }
    return actual;
}

static KernelUseconds* MapWritableTimeout() {
#ifdef _WIN32
    void* page = VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!page) std::abort();
    *static_cast<KernelUseconds*>(page) = 1000;
#else
    void* page = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (page == MAP_FAILED) std::abort();
    *static_cast<KernelUseconds*>(page) = 1000;
#endif
    return static_cast<KernelUseconds*>(page);
}

static void MakeReadOnly(KernelUseconds* page) {
#ifdef _WIN32
    DWORD previous = 0;
    if (!VirtualProtect(page, 4096, PAGE_READONLY, &previous)) std::abort();
#else
    if (mprotect(page, 4096, PROT_READ) != 0) std::abort();
#endif
}

static void UnmapTimeout(KernelUseconds* page) {
#ifdef _WIN32
    if (!VirtualFree(page, 0, MEM_RELEASE)) std::abort();
#else
    if (munmap(page, 4096) != 0) std::abort();
#endif
}

int main() {
    KernelEventFlag flag = nullptr;
    Waiter first;
    Waiter second;
    const auto fail = [&] {
        if (flag != nullptr) {
            const int result = sceKernelCancelEventFlag(flag, 0, nullptr);
            if (result != 0) {
                std::fprintf(stderr, "cleanup cancel: expected 0, actual 0x%x\n", static_cast<unsigned>(result));
                std::abort();
            }
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        for (Waiter* waiter : {&first, &second}) {
            if (!waiter->thread.joinable()) continue;
            if (!WaitForCompletion(*waiter, deadline)) {
                std::fprintf(stderr, "cleanup completion: expected 1, actual 0\n");
                std::abort();
            }
            waiter->thread.join();
        }
        if (flag != nullptr) {
            const int result = sceKernelDeleteEventFlag(flag);
            if (result != 0) {
                std::fprintf(stderr, "cleanup delete: expected 0, actual 0x%x\n", static_cast<unsigned>(result));
                std::abort();
            }
        }
        std::exit(EXIT_FAILURE);
    };
    const auto require = [&](const char* stage, std::uint64_t actual, std::uint64_t expected) {
        if (actual == expected) return;
        std::fprintf(stderr, "%s: expected 0x%llx, actual 0x%llx\n", stage,
                     static_cast<unsigned long long>(expected), static_cast<unsigned long long>(actual));
        fail();
    };

    require("create", sceKernelCreateEventFlag(&flag, "clear_all_queue", EVF_ATTR_FIFO_MULTI, 0, nullptr), 0);
    StartWaiter(first, flag, 1, EVF_WAITMODE_OR | EVF_WAITMODE_CLEAR_ALL);
    require("first registered", WaitForWaiters(flag, 1), 1);
    StartWaiter(second, flag, 2, EVF_WAITMODE_OR);
    require("both registered", WaitForWaiters(flag, 2), 2);

    require("set 3", sceKernelSetEventFlag(flag, 3), 0);
    require("first completion", WaitForCompletion(first, std::chrono::steady_clock::now() + std::chrono::seconds(2)), true);
    first.thread.join();
    require("first result", first.result, 0);
    require("first pattern", first.pattern, 3);

    std::uint64_t remaining = UINT64_MAX;
    require("poll result", static_cast<std::uint32_t>(sceKernelPollEventFlag(flag, 2, EVF_WAITMODE_OR, &remaining)),
            static_cast<std::uint32_t>(SCE_KERNEL_ERROR_EBUSY));
    require("poll pattern", remaining, 0);
    require("second registered", APS5_Test_GetEventFlagWaiterCount(flag), 1);

    require("set 2", sceKernelSetEventFlag(flag, 2), 0);
    require("second completion", WaitForCompletion(second, std::chrono::steady_clock::now() + std::chrono::seconds(2)), true);
    second.thread.join();
    require("second result", second.result, 0);
    require("second pattern", second.pattern, 2);

    auto* badResult = reinterpret_cast<std::uint64_t*>(0x10);
    auto* badTimeout = reinterpret_cast<KernelUseconds*>(0x10);
    const auto efault = static_cast<std::uint32_t>(SCE_KERNEL_ERROR_EFAULT);
    require("set fast timeout", sceKernelSetEventFlag(flag, 4), 0);
    errno = 12345;
    require("fast timeout", sceKernelWaitEventFlag(flag, 4, EVF_WAITMODE_OR | EVF_WAITMODE_CLEAR_ALL,
                                                   nullptr, badTimeout), 0);
    require("fast timeout errno", errno, 12345);
    require("set bad result", sceKernelSetEventFlag(flag, 4), 0);
    errno = 12345;
    require("poll bad result", static_cast<std::uint32_t>(sceKernelPollEventFlag(
                                   flag, 4, EVF_WAITMODE_OR | EVF_WAITMODE_CLEAR_ALL, badResult)), efault);
    require("poll bad result errno", errno, 12345);
    remaining = 0;
    require("poll still set", sceKernelPollEventFlag(flag, 4, EVF_WAITMODE_OR, &remaining), 0);
    require("poll still set pattern", remaining, 4);
    errno = 12345;
    require("wait bad result", static_cast<std::uint32_t>(sceKernelWaitEventFlag(
                                   flag, 4, EVF_WAITMODE_OR | EVF_WAITMODE_CLEAR_ALL, badResult, nullptr)), efault);
    require("wait bad result errno", errno, 12345);
    remaining = 0;
    require("wait still set", sceKernelPollEventFlag(flag, 4, EVF_WAITMODE_OR, &remaining), 0);
    require("wait still set pattern", remaining, 4);
    errno = 12345;
    require("wait bad timeout", static_cast<std::uint32_t>(sceKernelWaitEventFlag(
                                    flag, 8, EVF_WAITMODE_OR, nullptr, badTimeout)), efault);
    require("wait bad timeout errno", errno, 12345);
    require("bad timeout waiter count", APS5_Test_GetEventFlagWaiterCount(flag), 0);
    errno = 12345;
    require("poll busy bad result", static_cast<std::uint32_t>(sceKernelPollEventFlag(
                                        flag, 8, EVF_WAITMODE_OR, badResult)), efault);
    require("poll busy bad result errno", errno, 12345);
    KernelUseconds zeroTimeout = 0;
    errno = 12345;
    require("zero timeout bad result", static_cast<std::uint32_t>(sceKernelWaitEventFlag(
                                           flag, 8, EVF_WAITMODE_OR, badResult, &zeroTimeout)), efault);
    require("zero timeout bad result errno", errno, 12345);
    require("zero timeout unchanged", zeroTimeout, 0);
    require("zero timeout waiter count", APS5_Test_GetEventFlagWaiterCount(flag), 0);

    KernelUseconds timedTimeout = 1000;
    std::uint64_t timedPattern = UINT64_MAX;
    errno = 12345;
    require("timed wait", static_cast<std::uint32_t>(sceKernelWaitEventFlag(
                              flag, 8, EVF_WAITMODE_OR, &timedPattern, &timedTimeout)),
            static_cast<std::uint32_t>(SCE_KERNEL_ERROR_ETIMEDOUT));
    require("timed wait errno", errno, 12345);
    require("timed wait pattern", timedPattern, 4);
    require("timed wait waiter count", APS5_Test_GetEventFlagWaiterCount(flag), 0);

    KernelUseconds* readOnlyTimeout = MapWritableTimeout();
    MakeReadOnly(readOnlyTimeout);
    errno = 12345;
    require("read-only timeout", static_cast<std::uint32_t>(sceKernelWaitEventFlag(
                                     flag, 8, EVF_WAITMODE_OR, nullptr, readOnlyTimeout)), efault);
    require("read-only timeout errno", errno, 12345);
    errno = 12345;
    require("read-only result", static_cast<std::uint32_t>(sceKernelWaitEventFlag(
                                    flag, 8, EVF_WAITMODE_OR,
                                    reinterpret_cast<std::uint64_t*>(readOnlyTimeout), nullptr)), efault);
    require("read-only result errno", errno, 12345);
    require("read-only waiter count", APS5_Test_GetEventFlagWaiterCount(flag), 0);
    require("read-only immediate set", sceKernelSetEventFlag(flag, 8), 0);
    require("read-only immediate", sceKernelWaitEventFlag(flag, 8, EVF_WAITMODE_OR | EVF_WAITMODE_CLEAR_ALL,
                                                         nullptr, readOnlyTimeout), 0);
    require("read-only timeout unchanged", *readOnlyTimeout, 1000);
    UnmapTimeout(readOnlyTimeout);

    std::atomic<int> badWakeResult{0};
    std::atomic<int> badWakeErrno{0};
    KernelUseconds* wakeResult = MapWritableTimeout();
    std::thread badWake([&] {
        errno = 12345;
        badWakeResult = sceKernelWaitEventFlag(flag, 8, EVF_WAITMODE_OR | EVF_WAITMODE_CLEAR_ALL,
                                              reinterpret_cast<std::uint64_t*>(wakeResult), nullptr);
        badWakeErrno = errno;
    });
    require("bad wake registered", WaitForWaiters(flag, 1), 1);
    MakeReadOnly(wakeResult);
    require("bad wake set", sceKernelSetEventFlag(flag, 8), 0);
    badWake.join();
    require("bad wake result", static_cast<std::uint32_t>(badWakeResult.load()), efault);
    require("bad wake errno", badWakeErrno.load(), 12345);
    require("bad wake waiter count", APS5_Test_GetEventFlagWaiterCount(flag), 0);
    UnmapTimeout(wakeResult);

    std::atomic<int> badTimedWakeResult{0};
    std::atomic<int> badTimedWakeErrno{0};
    KernelUseconds* wakeTimeout = MapWritableTimeout();
    *wakeTimeout = 5'000'000;
    std::thread badTimedWake([&] {
        errno = 12345;
        badTimedWakeResult = sceKernelWaitEventFlag(flag, 8, EVF_WAITMODE_OR | EVF_WAITMODE_CLEAR_ALL,
                                                   nullptr, wakeTimeout);
        badTimedWakeErrno = errno;
    });
    require("bad timed wake registered", WaitForWaiters(flag, 1), 1);
    MakeReadOnly(wakeTimeout);
    require("bad timed wake set", sceKernelSetEventFlag(flag, 8), 0);
    badTimedWake.join();
    require("bad timed wake result", static_cast<std::uint32_t>(badTimedWakeResult.load()), efault);
    require("bad timed wake errno", badTimedWakeErrno.load(), 12345);
    require("bad timed wake waiter count", APS5_Test_GetEventFlagWaiterCount(flag), 0);
    UnmapTimeout(wakeTimeout);
    require("flag still usable set", sceKernelSetEventFlag(flag, 16), 0);
    remaining = 0;
    require("flag still usable poll", sceKernelPollEventFlag(flag, 16, EVF_WAITMODE_OR | EVF_WAITMODE_CLEAR_ALL,
                                                            &remaining), 0);
    require("flag still usable pattern", remaining, 16);

    std::atomic<int> expiredTimeoutResult{0};
    std::atomic<int> expiredTimeoutErrno{0};
    KernelUseconds* expiringTimeout = MapWritableTimeout();
    *expiringTimeout = 1'000'000;
    std::thread expiringWait([&] {
        errno = 12345;
        expiredTimeoutResult = sceKernelWaitEventFlag(flag, 32, EVF_WAITMODE_OR, nullptr, expiringTimeout);
        expiredTimeoutErrno = errno;
    });
    require("expiring timeout registered", WaitForWaiters(flag, 1), 1);
    MakeReadOnly(expiringTimeout);
    expiringWait.join();
    require("expired timeout result", static_cast<std::uint32_t>(expiredTimeoutResult.load()), efault);
    require("expired timeout errno", expiredTimeoutErrno.load(), 12345);
    require("expired timeout waiter count", APS5_Test_GetEventFlagWaiterCount(flag), 0);
    UnmapTimeout(expiringTimeout);
    require("flag usable after expiry set", sceKernelSetEventFlag(flag, 32), 0);
    remaining = 0;
    require("flag usable after expiry poll", sceKernelPollEventFlag(flag, 32, EVF_WAITMODE_OR | EVF_WAITMODE_CLEAR_ALL,
                                                                   &remaining), 0);
    require("flag usable after expiry pattern", remaining, 32);
    require("delete", sceKernelDeleteEventFlag(flag), 0);
    return 0;
}
