#include "prx/libc/include/GuestErrno.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "SceTypes.hpp"
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

extern "C" {

int APS5_Test_GetEventFlagWaiterCount(KernelEventFlag handle);
}

static constexpr int SCE_OK = 0;
static constexpr std::uint32_t EVF_ATTR_MULTI = 0x20;
static constexpr std::uint32_t EVF_WAITMODE_AND = 0x01;
static constexpr std::uint32_t EVF_WAITMODE_OR = 0x02;
static constexpr std::uint32_t EVF_WAITMODE_CLEAR_ALL = 0x10;
static constexpr std::uint32_t EVF_WAITMODE_CLEAR_PAT = 0x20;
static constexpr int WAITERS = 8;

static void Require(bool value) { if (!value) std::abort(); }

static void WaitForWaiters(KernelEventFlag flag, int expected) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (APS5_Test_GetEventFlagWaiterCount(flag) != expected) {
        Require(std::chrono::steady_clock::now() < deadline);
        std::this_thread::yield();
    }
}

struct Waiter {
    std::thread thread;
    std::atomic<bool> done{false};
    int result = -1;
    std::uint64_t pattern = 0;
};

static void StartWaiter(Waiter& waiter, KernelEventFlag flag, std::uint64_t bits, std::uint32_t mode) {
    waiter.thread = std::thread([&waiter, flag, bits, mode] {
        waiter.result = sceKernelWaitEventFlag(flag, bits, mode, &waiter.pattern, nullptr);
        waiter.done = true;
    });
}

static void RequireEachSetReleasesOnlyItsWaiter() {
    KernelEventFlag flag = nullptr;
    Require(sceKernelCreateEventFlag(&flag, "one_each", EVF_ATTR_MULTI, 0, nullptr) == SCE_OK);
    std::array<Waiter, WAITERS> waiters;
    for (int i = 0; i < WAITERS; ++i) StartWaiter(waiters[i], flag, 1ull << i, EVF_WAITMODE_OR | EVF_WAITMODE_CLEAR_PAT);
    WaitForWaiters(flag, WAITERS);
    constexpr std::array<int, WAITERS> order{5, 2, 7, 0, 3, 6, 1, 4};
    for (int k = 0; k < WAITERS; ++k) {
        const int index = order[k];
        Require(sceKernelSetEventFlag(flag, 1ull << index) == SCE_OK);
        waiters[index].thread.join();
        Require(waiters[index].result == SCE_OK);
        Require(waiters[index].pattern == 1ull << index);
        WaitForWaiters(flag, WAITERS - k - 1);
        for (int j = k + 1; j < WAITERS; ++j) Require(!waiters[order[j]].done);
    }
    std::uint64_t remaining = UINT64_MAX;
    Require(sceKernelPollEventFlag(flag, 0xff, EVF_WAITMODE_OR, &remaining) == SCE_KERNEL_ERROR_EBUSY);
    Require(remaining == 0);
    Require(sceKernelDeleteEventFlag(flag) == SCE_OK);
}

static void RequireAndWaiterWaitsForEveryBit() {
    KernelEventFlag flag = nullptr;
    Require(sceKernelCreateEventFlag(&flag, "and_bits", EVF_ATTR_MULTI, 0, nullptr) == SCE_OK);
    Waiter both;
    Waiter other;
    StartWaiter(both, flag, 0x3, EVF_WAITMODE_AND | EVF_WAITMODE_CLEAR_ALL);
    StartWaiter(other, flag, 0x10, EVF_WAITMODE_OR | EVF_WAITMODE_CLEAR_PAT);
    WaitForWaiters(flag, 2);
    Require(sceKernelSetEventFlag(flag, 0x1) == SCE_OK);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    Require(!both.done && !other.done);
    Require(APS5_Test_GetEventFlagWaiterCount(flag) == 2);
    Require(sceKernelSetEventFlag(flag, 0x2) == SCE_OK);
    both.thread.join();
    Require(both.result == SCE_OK);
    Require(both.pattern == 0x3);
    WaitForWaiters(flag, 1);
    Require(!other.done);
    Require(sceKernelSetEventFlag(flag, 0x10) == SCE_OK);
    other.thread.join();
    Require(other.result == SCE_OK);
    Require(other.pattern == 0x10);
    Require(sceKernelDeleteEventFlag(flag) == SCE_OK);
}

static void RequireTimeoutLeavesOtherWaiters() {
    KernelEventFlag flag = nullptr;
    Require(sceKernelCreateEventFlag(&flag, "timeout", EVF_ATTR_MULTI, 0, nullptr) == SCE_OK);
    Waiter blocked;
    StartWaiter(blocked, flag, 0x1, EVF_WAITMODE_OR | EVF_WAITMODE_CLEAR_PAT);
    WaitForWaiters(flag, 1);
    int timedResult = -1;
    std::thread timed([&] {
        std::uint64_t pattern = 0;
        KernelUseconds timeout = 2000;
        timedResult = sceKernelWaitEventFlag(flag, 0x2, EVF_WAITMODE_OR, &pattern, &timeout);
    });
    timed.join();
    Require(timedResult == SCE_KERNEL_ERROR_ETIMEDOUT);
    WaitForWaiters(flag, 1);
    Require(!blocked.done);
    Require(sceKernelSetEventFlag(flag, 0x1) == SCE_OK);
    blocked.thread.join();
    Require(blocked.result == SCE_OK);
    Require(sceKernelDeleteEventFlag(flag) == SCE_OK);
}

static void RequireCancelOrDeleteReleasesEveryWaiter(bool cancel) {
    KernelEventFlag flag = nullptr;
    Require(sceKernelCreateEventFlag(&flag, cancel ? "cancel_all" : "delete_all", EVF_ATTR_MULTI, 0, nullptr) == SCE_OK);
    std::array<Waiter, WAITERS> waiters;
    for (int i = 0; i < WAITERS; ++i) StartWaiter(waiters[i], flag, 0x100, EVF_WAITMODE_OR | EVF_WAITMODE_CLEAR_PAT);
    WaitForWaiters(flag, WAITERS);
    if (cancel) {
        int woken = 0;
        Require(sceKernelCancelEventFlag(flag, 0, &woken) == SCE_OK);
        Require(woken == WAITERS);
    } else {
        Require(sceKernelDeleteEventFlag(flag) == SCE_OK);
    }
    for (auto& waiter : waiters) {
        waiter.thread.join();
        Require(waiter.result == (cancel ? SCE_KERNEL_ERROR_ECANCELED : SCE_KERNEL_ERROR_EACCES));
    }
    if (cancel) Require(sceKernelDeleteEventFlag(flag) == SCE_OK);
}

class ReadOnlyTimeout {
public:
    explicit ReadOnlyTimeout(KernelUseconds value) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        memory = VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(memory != nullptr);
        std::memcpy(memory, &value, sizeof(value));
        DWORD previous = 0;
        Require(VirtualProtect(memory, size, PAGE_READONLY, &previous) != 0);
#else
        const long page = sysconf(_SC_PAGESIZE);
        Require(page > 0);
        size = static_cast<std::size_t>(page);
        memory = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(memory != MAP_FAILED);
        std::memcpy(memory, &value, sizeof(value));
        Require(mprotect(memory, size, PROT_READ) == 0);
#endif
    }

    ~ReadOnlyTimeout() {
#ifdef _WIN32
        VirtualFree(memory, 0, MEM_RELEASE);
#else
        munmap(memory, size);
#endif
    }

    ReadOnlyTimeout(const ReadOnlyTimeout&) = delete;
    ReadOnlyTimeout& operator=(const ReadOnlyTimeout&) = delete;

    KernelUseconds* Get() const { return static_cast<KernelUseconds*>(memory); }

private:
    void* memory = nullptr;
    std::size_t size = 0;
};

static void RequireUnusableOutputsFault() {
    KernelEventFlag flag = nullptr;
    Require(sceKernelCreateEventFlag(&flag, "guest_copies", EVF_ATTR_MULTI, 0x5, nullptr) == SCE_OK);
    auto* const unwritable = reinterpret_cast<std::uint64_t*>(0x10);
    auto* const unreadable = reinterpret_cast<KernelUseconds*>(0x10);
    errno = 71;
    Require(sceKernelPollEventFlag(flag, 0x1, EVF_WAITMODE_OR, unwritable) == SCE_KERNEL_ERROR_EFAULT && errno == 71);
    Require(sceKernelPollEventFlag(flag, 0x2, EVF_WAITMODE_OR, unwritable) == SCE_KERNEL_ERROR_EFAULT && errno == 71);
    Require(sceKernelWaitEventFlag(flag, 0x4, EVF_WAITMODE_OR, unwritable, nullptr) == SCE_KERNEL_ERROR_EFAULT && errno == 71);
    std::uint64_t pattern = 0;
    Require(sceKernelWaitEventFlag(flag, 0x2, EVF_WAITMODE_OR, &pattern, unreadable) == SCE_KERNEL_ERROR_EFAULT && errno == 71 && pattern == 0);
    Require(APS5_Test_GetEventFlagWaiterCount(flag) == 0);
    KernelUseconds timeout = 1000;
    Require(sceKernelWaitEventFlag(flag, 0x2, EVF_WAITMODE_OR, &pattern, &timeout) == SCE_KERNEL_ERROR_ETIMEDOUT && pattern == 0x5 && timeout == 0);
    const ReadOnlyTimeout readOnly(1000);
    pattern = 0;
    errno = 71;
    Require(sceKernelWaitEventFlag(flag, 0x2, EVF_WAITMODE_OR, &pattern, readOnly.Get()) == SCE_KERNEL_ERROR_EFAULT && errno == 71 && pattern == 0 && *readOnly.Get() == 1000);
    Require(APS5_Test_GetEventFlagWaiterCount(flag) == 0);
    Require(sceKernelPollEventFlag(flag, 0x4, EVF_WAITMODE_OR | EVF_WAITMODE_CLEAR_PAT, &pattern) == SCE_OK && pattern == 0x5);
    Require(sceKernelPollEventFlag(flag, 0x4, EVF_WAITMODE_OR, &pattern) == SCE_KERNEL_ERROR_EBUSY && pattern == 0x1);
    Require(sceKernelDeleteEventFlag(flag) == SCE_OK);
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

static void RequireGuestErrno() {
    const int saved = *__error_nid_postfix();
    *__error_nid_postfix() = 77;
    KernelEventFlag flag = nullptr;
    CheckErrno("create, attribute 0x30", sceKernelCreateEventFlag(&flag, "errno", 0x30, 0, nullptr), SCE_KERNEL_ERROR_EINVAL, 22);
    CheckErrno("create, attribute 0xffffffff", sceKernelCreateEventFlag(&flag, "errno", 0xffffffffu, 0, nullptr), SCE_KERNEL_ERROR_EINVAL, 22);
    CheckErrno("create, null name", sceKernelCreateEventFlag(&flag, nullptr, 0x21, 0, nullptr), SCE_KERNEL_ERROR_EINVAL, 22);
    for (const std::size_t length : {32u, 40u})
        CheckErrno("create, long name", sceKernelCreateEventFlag(&flag, std::string(length, 'x').c_str(), 0x21, 0, nullptr), SCE_KERNEL_ERROR_ENAMETOOLONG, 63);
    CheckErrno("create, unreadable name", sceKernelCreateEventFlag(&flag, reinterpret_cast<const char*>(0x10), 0x21, 0, nullptr), SCE_KERNEL_ERROR_EFAULT, 77);
    Require(flag == nullptr);
    CheckErrno("create, 31-byte name", sceKernelCreateEventFlag(&flag, std::string(31, 'x').c_str(), 0x21, 0, nullptr), SCE_OK, 77);

    std::uint64_t pattern = 0;
    for (const KernelUseconds limit : {1000u, 20000u}) {
        KernelUseconds timeout = limit;
        CheckErrno("wait, timeout", sceKernelWaitEventFlag(flag, 1, EVF_WAITMODE_AND, &pattern, &timeout), SCE_KERNEL_ERROR_ETIMEDOUT, 60);
    }
    KernelUseconds timeout = 1000;
    CheckErrno("wait, timeout, null result", sceKernelWaitEventFlag(flag, 1, EVF_WAITMODE_AND, nullptr, &timeout), SCE_KERNEL_ERROR_ETIMEDOUT, 60);
    timeout = 1000;
    CheckErrno("wait, zero pattern", sceKernelWaitEventFlag(flag, 0, EVF_WAITMODE_AND, &pattern, &timeout), SCE_KERNEL_ERROR_EINVAL, 22);
    for (const std::uint32_t mode : {0x0u, 0x3u, 0x4u, 0x31u})
        CheckErrno("wait, invalid mode", sceKernelWaitEventFlag(flag, 1, mode, &pattern, &timeout), SCE_KERNEL_ERROR_EINVAL, 22);
    CheckErrno("poll, unsatisfied", sceKernelPollEventFlag(flag, 1, EVF_WAITMODE_AND, &pattern), SCE_KERNEL_ERROR_EBUSY, 16);
    CheckErrno("poll, unwritable result", sceKernelPollEventFlag(flag, 1, EVF_WAITMODE_AND, reinterpret_cast<std::uint64_t*>(0x10)), SCE_KERNEL_ERROR_EFAULT, 77);
    CheckErrno("poll, zero pattern", sceKernelPollEventFlag(flag, 0, EVF_WAITMODE_AND, &pattern), SCE_KERNEL_ERROR_EINVAL, 22);
    for (const std::uint32_t mode : {0x0u, 0x3u, 0x31u, 0x32u})
        CheckErrno("poll, invalid mode", sceKernelPollEventFlag(flag, 1, mode, &pattern), SCE_KERNEL_ERROR_EINVAL, 22);
    CheckErrno("set, null handle", sceKernelSetEventFlag(nullptr, 1), SCE_KERNEL_ERROR_ESRCH, 3);

    CheckErrno("set", sceKernelSetEventFlag(flag, 1), SCE_OK, 77);
    CheckErrno("wait", sceKernelWaitEventFlag(flag, 1, EVF_WAITMODE_AND, &pattern, &timeout), SCE_OK, 77);
    CheckErrno("poll", sceKernelPollEventFlag(flag, 1, EVF_WAITMODE_AND, &pattern), SCE_OK, 77);
    CheckErrno("clear", sceKernelClearEventFlag(flag, 0), SCE_OK, 77);
    CheckErrno("delete", sceKernelDeleteEventFlag(flag), SCE_OK, 77);

    CheckErrno("wait, deleted handle", sceKernelWaitEventFlag(flag, 1, EVF_WAITMODE_AND, &pattern, &timeout), SCE_KERNEL_ERROR_ESRCH, 3);
    CheckErrno("wait, null handle", sceKernelWaitEventFlag(nullptr, 1, EVF_WAITMODE_AND, &pattern, &timeout), SCE_KERNEL_ERROR_ESRCH, 3);
    CheckErrno("poll, deleted handle", sceKernelPollEventFlag(flag, 1, EVF_WAITMODE_AND, &pattern), SCE_KERNEL_ERROR_ESRCH, 3);
    CheckErrno("poll, null handle", sceKernelPollEventFlag(nullptr, 1, EVF_WAITMODE_AND, &pattern), SCE_KERNEL_ERROR_ESRCH, 3);
    CheckErrno("poll, unknown handle", sceKernelPollEventFlag(reinterpret_cast<KernelEventFlag>(0x1234), 1, EVF_WAITMODE_AND, &pattern), SCE_KERNEL_ERROR_ESRCH, 3);
    CheckErrno("set, deleted handle", sceKernelSetEventFlag(flag, 1), SCE_KERNEL_ERROR_ESRCH, 77);
    Require(errnoMismatches == 0);
    *__error_nid_postfix() = saved;
}

static void RequireRetiredFlagsStayInvalid(bool shared) {
    KernelEventFlag owner{};
    if (shared) Require(sceKernelCreateEventFlag(&owner, "reopen", 0x100, 1, nullptr) == SCE_OK);
    auto create = [&](KernelEventFlag& flag) {
        if (shared) Require(sceKernelOpenEventFlag(&flag, "reopen") == SCE_OK);
        else Require(sceKernelCreateEventFlag(&flag, "replace", 0, 1, nullptr) == SCE_OK);
    };
    auto retire = [&](KernelEventFlag flag) {
        Require((shared ? sceKernelCloseEventFlag(flag) : sceKernelDeleteEventFlag(flag)) == SCE_OK);
    };
    std::array<KernelEventFlag, 64> retired{}, live{};
    for (auto& flag : retired) create(flag);
    for (int i = 0; i < 8; ++i) {
        for (auto flag : retired) retire(flag);
        for (auto& flag : live) create(flag);
        std::uint64_t result{};
        for (auto flag : retired) {
            Require(sceKernelPollEventFlag(flag, 1, EVF_WAITMODE_AND | EVF_WAITMODE_CLEAR_ALL, &result) == SCE_KERNEL_ERROR_ESRCH);
        }
        for (auto flag : live) {
            Require(sceKernelPollEventFlag(flag, 1, EVF_WAITMODE_AND, &result) == SCE_OK);
            Require(result == 1);
        }
        retired.swap(live);
    }
    for (auto flag : retired) retire(flag);
    if (shared) Require(sceKernelDeleteEventFlag(owner) == SCE_OK);
}

int main() {
    RequireRetiredFlagsStayInvalid(false);
    RequireRetiredFlagsStayInvalid(true);
    for (int round = 0; round < 20; ++round) {
        RequireEachSetReleasesOnlyItsWaiter();
        RequireAndWaiterWaitsForEveryBit();
        RequireTimeoutLeavesOtherWaiters();
        RequireCancelOrDeleteReleasesEveryWaiter(true);
        RequireCancelOrDeleteReleasesEveryWaiter(false);
        RequireUnusableOutputsFault();
    }
    RequireGuestErrno();
    return 0;
}
