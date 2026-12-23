#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libc/include/Api.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <chrono>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#undef WRITE_OWNER
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static constexpr int SCE_OK = 0;
static constexpr int UMTX_OP_WAIT = 2;
static constexpr int UMTX_OP_WAKE = 3;
static constexpr int UMTX_OP_MUTEX_TRYLOCK = 4;
static constexpr int UMTX_OP_MUTEX_LOCK = 5;
static constexpr int UMTX_OP_MUTEX_UNLOCK = 6;
static constexpr int UMTX_OP_SET_CEILING = 7;
static constexpr int UMTX_OP_CV_WAIT = 8;
static constexpr int UMTX_OP_CV_SIGNAL = 9;
static constexpr int UMTX_OP_CV_BROADCAST = 10;
static constexpr int UMTX_OP_RW_RDLOCK = 12;
static constexpr int UMTX_OP_RW_WRLOCK = 13;
static constexpr int UMTX_OP_RW_UNLOCK = 14;
static constexpr int UMTX_OP_MUTEX_WAIT = 17;
static constexpr int UMTX_OP_MUTEX_WAKE = 18;
static constexpr int UMTX_OP_ROBUST_LISTS = 26;
static constexpr int UMTX_OP_WAIT_UINT = 11;
static constexpr int UMTX_OP_WAIT_UINT_PRIVATE = 15;
static constexpr int UMTX_OP_WAKE_PRIVATE = 16;
static constexpr int UMTX_OP_SEM_WAIT = 19;
static constexpr int UMTX_OP_SEM_WAKE = 20;
static constexpr int UMTX_OP_NWAKE_PRIVATE = 21;
static constexpr int UMTX_OP_SEM2_WAIT = 23;
static constexpr int UMTX_OP_SHM = 25;
static constexpr std::uint64_t UMTX_SHM_CREAT = 0x0001;
static constexpr std::uint64_t UMTX_SHM_LOOKUP = 0x0002;
static constexpr std::uint64_t UMTX_SHM_DESTROY = 0x0004;
static constexpr std::uint64_t UMTX_SHM_ALIVE = 0x0008;
static constexpr int UMTX_OP_MEASURED_NOOP = 27;
static constexpr int UMTX_OP_MAX = 27;
static constexpr std::uint32_t UMTX_ABSTIME = 1;
static constexpr int CLOCK_MONOTONIC_ID = 4;

static constexpr int GUEST_EPERM = 1;
static constexpr int GUEST_ESRCH = 3;
static constexpr int GUEST_ENOTTY = 25;
static constexpr int GUEST_EFAULT = 14;
static constexpr int GUEST_EBUSY = 16;
static constexpr int GUEST_EINVAL = 22;
static constexpr int GUEST_EOPNOTSUPP = 45;
static constexpr int GUEST_ETIMEDOUT = 60;
static constexpr int GUEST_ENOTRECOVERABLE = 95;
static constexpr int GUEST_EOWNERDEAD = 96;

static constexpr std::uint32_t CONTESTED = 0x80000000u;
static constexpr std::uint32_t PRIO_INHERIT = 0x4;
static constexpr std::uint32_t PRIO_PROTECT = 0x8;
static constexpr std::uint32_t ROBUST = 0x10;
static constexpr std::uint32_t NONCONSISTENT = 0x20;
static constexpr std::uint32_t RB_OWNERDEAD = CONTESTED | 0x10;
static constexpr std::uint32_t RB_NOTRECOV = CONTESTED | 0x11;
static constexpr std::uint32_t WRITE_OWNER = 0x80000000u;
static constexpr std::uint32_t WRITE_WAITERS = 0x40000000u;
static constexpr std::uint32_t READ_WAITERS = 0x20000000u;
static constexpr std::uint32_t PREFER_READER = 0x2;
static constexpr int UMTX_OP_MUTEX_WAKE2 = 22;
static constexpr int UMTX_OP_SEM2_WAKE = 24;
static constexpr std::uint32_t USEM_HAS_WAITERS = 0x80000000u;

struct Umutex {
    std::uint32_t owner = 0;
    std::uint32_t flags = 0;
    std::uint32_t ceilings[2]{};
    std::uintptr_t robustLink = 0;
    std::uint32_t spare[2]{};
};

struct RobustListsParams {
    std::uintptr_t list;
    std::uintptr_t privateList;
    std::uintptr_t inactive;
};

struct Ucond {
    std::uint32_t hasWaiters = 0;
    std::uint32_t flags = 0;
    std::uint32_t clockId = 0;
    std::uint32_t spare = 0;
};

struct Urwlock {
    std::uint32_t state = 0;
    std::uint32_t flags = 0;
    std::uint32_t blockedReaders = 0;
    std::uint32_t blockedWriters = 0;
    std::uint32_t spare[4]{};
};

static constexpr auto SETTLE = std::chrono::milliseconds(100);

struct UmtxTime {
    KernelTimespec timeout;
    std::uint32_t flags;
    std::uint32_t clockId;
};

static void Require(bool value) { if (!value) std::abort(); }

static KernelTimespec FailsafeTimeout() { return {10, 0}; }

static int Umtx(void* object, int operation, std::uint64_t value, void* sizeArgument = nullptr, void* timeArgument = nullptr) {
    *__error_nid_postfix() = 0;
    return _umtx_op_nid_postfix(object, operation, value, sizeArgument, timeArgument);
}

static bool FailsWith(int result, int error) {
    return result == -1 && *__error_nid_postfix() == error;
}

static void* SizeOf(std::size_t size) { return reinterpret_cast<void*>(size); }

static void AwaitCount(const std::atomic<int>& counter, int value) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (counter.load() != value) {
        Require(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

static void ReturnsWhenTheValueDiffers() {
    std::uint64_t value = 2;
    Require(Umtx(&value, UMTX_OP_WAIT, 1) == 0);
    KernelTimespec none{0, 0};
    Require(Umtx(&value, UMTX_OP_WAIT, 1, nullptr, &none) == 0);

    std::uint32_t word = 2;
    Require(Umtx(&word, UMTX_OP_WAIT_UINT, 1) == 0);
    Require(Umtx(&word, UMTX_OP_WAIT_UINT_PRIVATE, 1, nullptr, &none) == 0);
}

static void WaitComparesALongAndWaitUintAnInt() {
    std::uint64_t value = 0x100000001ULL;
    KernelTimespec none{0, 0};
    Require(Umtx(&value, UMTX_OP_WAIT, 1, nullptr, &none) == 0);
    Require(FailsWith(Umtx(&value, UMTX_OP_WAIT, 0x100000001ULL, nullptr, &none), GUEST_ETIMEDOUT));

    auto* low = reinterpret_cast<std::uint32_t*>(&value);
    Require(FailsWith(Umtx(low, UMTX_OP_WAIT_UINT, 1, nullptr, &none), GUEST_ETIMEDOUT));
    Require(Umtx(low, UMTX_OP_WAIT_UINT_PRIVATE, 0x700000001ULL, nullptr, &none) == 0);
    Require(Umtx(low, UMTX_OP_WAIT_UINT, 0x700000001ULL, nullptr, &none) == 0);
    std::uint32_t all = 0xffffffffu;
    Require(Umtx(&all, UMTX_OP_WAIT_UINT, 0xffffffffffffffffULL, nullptr, &none) == 0);
    Require(FailsWith(Umtx(&all, UMTX_OP_WAIT_UINT, 0xffffffffULL, nullptr, &none), GUEST_ETIMEDOUT));
}

static void TimesOutWhileTheValueMatches() {
    std::uint32_t word = 1;
    KernelTimespec none{0, 0};
    Require(FailsWith(Umtx(&word, UMTX_OP_WAIT_UINT, 1, nullptr, &none), GUEST_ETIMEDOUT));

    KernelTimespec relative{0, 20000000};
    auto start = std::chrono::steady_clock::now();
    Require(FailsWith(Umtx(&word, UMTX_OP_WAIT_UINT, 1, SizeOf(sizeof(relative)), &relative), GUEST_ETIMEDOUT));
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(15));

    UmtxTime time{{0, 20000000}, 0, CLOCK_MONOTONIC_ID};
    start = std::chrono::steady_clock::now();
    Require(FailsWith(Umtx(&word, UMTX_OP_WAIT_UINT, 1, SizeOf(sizeof(time)), &time), GUEST_ETIMEDOUT));
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(15));

    KernelTimespec now{};
    Require(clock_gettime_nid_postfix(CLOCK_MONOTONIC_ID, &now) == 0);
    UmtxTime absolute{{now.tv_sec, now.tv_nsec + 20000000}, UMTX_ABSTIME, CLOCK_MONOTONIC_ID};
    if (absolute.timeout.tv_nsec >= 1000000000) {
        absolute.timeout.tv_sec += 1;
        absolute.timeout.tv_nsec -= 1000000000;
    }
    start = std::chrono::steady_clock::now();
    Require(FailsWith(Umtx(&word, UMTX_OP_WAIT_UINT, 1, SizeOf(sizeof(absolute)), &absolute), GUEST_ETIMEDOUT));
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(15));

    UmtxTime past{{now.tv_sec, now.tv_nsec}, UMTX_ABSTIME, CLOCK_MONOTONIC_ID};
    start = std::chrono::steady_clock::now();
    Require(FailsWith(Umtx(&word, UMTX_OP_WAIT_UINT, 1, SizeOf(sizeof(past)), &past), GUEST_ETIMEDOUT));
    Require(std::chrono::steady_clock::now() - start < std::chrono::seconds(1));
}

static void RejectsAnInvalidTimeout() {
    std::uint32_t word = 1;
    KernelTimespec negative{-1, 0};
    KernelTimespec tooManyNanos{0, 1000000000};
    for (const int operation : {UMTX_OP_WAIT, UMTX_OP_WAIT_UINT}) {
        Require(FailsWith(Umtx(&word, operation, 1, SizeOf(sizeof(negative)), &negative), GUEST_EINVAL));
        Require(FailsWith(Umtx(&word, operation, 1, SizeOf(sizeof(tooManyNanos)), &tooManyNanos), GUEST_EINVAL));
    }
    KernelTimespec subSecond{0, 20000000};
    auto start = std::chrono::steady_clock::now();
    Require(FailsWith(Umtx(&word, UMTX_OP_WAIT_UINT, 1, nullptr, &subSecond), GUEST_ETIMEDOUT));
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(15));
    Require(std::chrono::steady_clock::now() - start < std::chrono::seconds(1));
    for (const int operation : {UMTX_OP_WAIT, UMTX_OP_WAIT_UINT}) {
        Require(FailsWith(Umtx(&word, operation, 1, nullptr, &negative), GUEST_EINVAL));
        Require(FailsWith(Umtx(&word, operation, 1, nullptr, &tooManyNanos), GUEST_EINVAL));
    }
    UmtxTime negativeNanos{{0, -1}, 0, CLOCK_MONOTONIC_ID};
    Require(FailsWith(Umtx(&word, UMTX_OP_WAIT_UINT, 1, SizeOf(sizeof(negativeNanos)), &negativeNanos), GUEST_EINVAL));
}

static void WakeReleasesAWaiterWithoutAValueChange() {
    std::uint64_t value = 1;
    std::atomic<int> finished{0};
    int result = -2;
    std::thread waiter([&] {
        KernelTimespec failsafe = FailsafeTimeout();
        result = Umtx(&value, UMTX_OP_WAIT, 1, SizeOf(sizeof(failsafe)), &failsafe);
        ++finished;
    });
    while (finished.load() == 0) {
        Require(Umtx(&value, UMTX_OP_WAKE, 1) == 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    waiter.join();
    Require(result == 0);
}

static void WakeHonoursTheCountAndTheAddress() {
    std::uint32_t word = 1;
    std::uint32_t other = 1;
    std::atomic<int> started{0};
    std::atomic<int> finished{0};
    std::atomic<int> otherFinished{0};
    std::vector<int> results(4, -2);
    int otherResult = -2;

    std::vector<std::thread> waiters;
    for (int i = 0; i < 4; ++i) {
        waiters.emplace_back([&, i] {
            KernelTimespec failsafe = FailsafeTimeout();
            ++started;
            results[i] = Umtx(&word, UMTX_OP_WAIT_UINT_PRIVATE, 1, SizeOf(sizeof(failsafe)), &failsafe);
            ++finished;
        });
    }
    std::thread otherWaiter([&] {
        KernelTimespec failsafe = FailsafeTimeout();
        ++started;
        otherResult = Umtx(&other, UMTX_OP_WAIT_UINT, 1, SizeOf(sizeof(failsafe)), &failsafe);
        ++otherFinished;
    });
    AwaitCount(started, 5);
    std::this_thread::sleep_for(SETTLE);

    Require(Umtx(&word, UMTX_OP_WAKE_PRIVATE, 1) == 0);
    AwaitCount(finished, 1);
    std::this_thread::sleep_for(SETTLE);
    Require(finished.load() == 1);

    Require(Umtx(&word, UMTX_OP_WAKE, 0) == 0);
    AwaitCount(finished, 2);
    std::this_thread::sleep_for(SETTLE);
    Require(finished.load() == 2);

    Require(Umtx(&word, UMTX_OP_WAKE, INT_MAX) == 0);
    AwaitCount(finished, 4);
    std::this_thread::sleep_for(SETTLE);
    Require(otherFinished.load() == 0);

    Require(Umtx(&other, UMTX_OP_WAKE_PRIVATE, 1) == 0);
    for (auto& waiter : waiters) waiter.join();
    otherWaiter.join();
    for (const int result : results) Require(result == 0);
    Require(otherResult == 0);
}

static void WakeWithoutWaitersSucceeds() {
    std::uint32_t word = 0;
    Require(Umtx(&word, UMTX_OP_WAKE, 1) == 0);
    Require(Umtx(&word, UMTX_OP_WAKE_PRIVATE, INT_MAX) == 0);
}

static void NwakeWakesEveryWaiterOnEachListedAddress() {
    std::uint32_t first = 1;
    std::uint64_t second = 1;
    std::uint32_t unlisted = 1;
    std::atomic<int> started{0};
    std::atomic<int> finished{0};
    std::atomic<int> unlistedFinished{0};
    std::vector<int> results(4, -2);
    int unlistedResult = -2;

    std::vector<std::thread> waiters;
    for (int i = 0; i < 3; ++i) {
        waiters.emplace_back([&, i] {
            KernelTimespec failsafe = FailsafeTimeout();
            ++started;
            results[i] = Umtx(&first, UMTX_OP_WAIT_UINT_PRIVATE, 1, SizeOf(sizeof(failsafe)), &failsafe);
            ++finished;
        });
    }
    waiters.emplace_back([&] {
        KernelTimespec failsafe = FailsafeTimeout();
        ++started;
        results[3] = Umtx(&second, UMTX_OP_WAIT, 1, SizeOf(sizeof(failsafe)), &failsafe);
        ++finished;
    });
    std::thread unlistedWaiter([&] {
        KernelTimespec failsafe = FailsafeTimeout();
        ++started;
        unlistedResult = Umtx(&unlisted, UMTX_OP_WAIT_UINT, 1, SizeOf(sizeof(failsafe)), &failsafe);
        ++unlistedFinished;
    });
    AwaitCount(started, 5);
    std::this_thread::sleep_for(SETTLE);

    void* addresses[] = {&first, nullptr, &second};
    Require(Umtx(addresses, UMTX_OP_NWAKE_PRIVATE, 3) == 0);
    AwaitCount(finished, 4);
    std::this_thread::sleep_for(SETTLE);
    Require(unlistedFinished.load() == 0);

    Require(Umtx(&unlisted, UMTX_OP_WAKE_PRIVATE, 1) == 0);
    for (auto& waiter : waiters) waiter.join();
    unlistedWaiter.join();
    for (const int result : results) Require(result == 0);
    Require(unlistedResult == 0);
}

static void NwakeReadsOnlyTheCountedEntries() {
    Require(Umtx(nullptr, UMTX_OP_NWAKE_PRIVATE, 0) == 0);
    Require(Umtx(nullptr, UMTX_OP_NWAKE_PRIVATE, 0xffffffff00000000ULL) == 0);
    Require(Umtx(nullptr, UMTX_OP_NWAKE_PRIVATE, 0xffffffffULL) == 0);
    Require(FailsWith(Umtx(nullptr, UMTX_OP_NWAKE_PRIVATE, 1), GUEST_EFAULT));
    std::uint32_t word = 0;
    void* addresses[] = {&word};
    Require(Umtx(addresses, UMTX_OP_NWAKE_PRIVATE, 1) == 0);
}

struct GuestSemaphore {
    std::uint32_t hasWaiters;
    std::uint32_t count;
    std::uint32_t flags;
};

static void AwaitRegistered(GuestSemaphore& sem) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::atomic_ref<std::uint32_t>(sem.hasWaiters).load() == 0) {
        Require(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

class GuardedPage {
public:
    GuardedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        page = info.dwPageSize;
        memory = static_cast<char*>(VirtualAlloc(nullptr, 2 * page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(memory != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(memory + page, page, PAGE_NOACCESS, &previous) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        Require(size > 0);
        page = static_cast<std::size_t>(size);
        memory = static_cast<char*>(mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        Require(memory != MAP_FAILED);
        Require(mprotect(memory + page, page, PROT_NONE) == 0);
#endif
    }

    ~GuardedPage() {
#ifdef _WIN32
        VirtualFree(memory, 0, MEM_RELEASE);
#else
        munmap(memory, 2 * page);
#endif
    }

    GuardedPage(const GuardedPage&) = delete;
    GuardedPage& operator=(const GuardedPage&) = delete;

    template <class T> T* EndingAtTheGuard(std::size_t count) const { return reinterpret_cast<T*>(memory + page - count * sizeof(T)); }
    template <class T> T* Guard() const { return reinterpret_cast<T*>(memory + page); }

private:
    char* memory = nullptr;
    std::size_t page = 0;
};

static void NwakeRejectsAnUnreadableAddressArray() {
    void* const unmapped = reinterpret_cast<void*>(static_cast<std::uintptr_t>(0x10));
    Require(FailsWith(Umtx(unmapped, UMTX_OP_NWAKE_PRIVATE, 1), GUEST_EFAULT));
    Require(FailsWith(Umtx(unmapped, UMTX_OP_NWAKE_PRIVATE, 2), GUEST_EFAULT));

    GuardedPage pages;
    Require(FailsWith(Umtx(pages.Guard<void*>(), UMTX_OP_NWAKE_PRIVATE, 1), GUEST_EFAULT));
    Require(FailsWith(Umtx(pages.Guard<void*>(), UMTX_OP_NWAKE_PRIVATE, 0x7fffffffULL), GUEST_EFAULT));
}

static void NwakeLeavesAWaiterAsleepWhenTheFirstBatchIsUnreadable() {
    GuardedPage pages;
    GuestSemaphore sem{0, 0, 0};
    std::atomic<int> finished{0};
    int result = -2;
    std::thread waiter([&] {
        KernelTimespec failsafe = FailsafeTimeout();
        result = Umtx(&sem, UMTX_OP_SEM_WAIT, 0, SizeOf(sizeof(failsafe)), &failsafe);
        ++finished;
    });
    AwaitRegistered(sem);

    void** const addresses = pages.EndingAtTheGuard<void*>(1);
    addresses[0] = &sem;
    Require(FailsWith(Umtx(addresses, UMTX_OP_NWAKE_PRIVATE, 2), GUEST_EFAULT));
    std::this_thread::sleep_for(SETTLE);
    Require(finished.load() == 0);

    Require(Umtx(addresses, UMTX_OP_NWAKE_PRIVATE, 1) == 0);
    waiter.join();
    Require(result == 0);
}

static void NwakeWakesTheEarlierBatchesBeforeAnUnreadableOne() {
    constexpr std::size_t batch = 128;
    for (const std::uint64_t count : {std::uint64_t{batch + 1}, std::uint64_t{0x7fffffff}}) {
        GuardedPage pages;
        GuestSemaphore first{0, 0, 0};
        std::uint32_t other = 1;
        std::atomic<int> finished{0};
        int result = -2;
        std::thread waiter([&] {
            KernelTimespec failsafe = FailsafeTimeout();
            result = Umtx(&first, UMTX_OP_SEM_WAIT, 0, SizeOf(sizeof(failsafe)), &failsafe);
            ++finished;
        });
        AwaitRegistered(first);

        void** const addresses = pages.EndingAtTheGuard<void*>(batch);
        addresses[0] = &first;
        for (std::size_t index = 1; index < batch; ++index) addresses[index] = &other;
        Require(FailsWith(Umtx(addresses, UMTX_OP_NWAKE_PRIVATE, count), GUEST_EFAULT));
        AwaitCount(finished, 1);
        waiter.join();
        Require(result == 0);
    }
}

static void NwakeWalksEveryBatchOfAReadableArray() {
    constexpr std::size_t batch = 128;
    for (const std::size_t entries : {batch, batch + 1}) {
        GuestSemaphore first{0, 0, 0};
        GuestSemaphore last{0, 0, 0};
        std::atomic<int> finished{0};
        int results[2] = {-2, -2};
        std::vector<void*> addresses(entries, &first);
        addresses.back() = &last;
        std::thread firstWaiter([&] {
            KernelTimespec failsafe = FailsafeTimeout();
            results[0] = Umtx(&first, UMTX_OP_SEM_WAIT, 0, SizeOf(sizeof(failsafe)), &failsafe);
            ++finished;
        });
        std::thread lastWaiter([&] {
            KernelTimespec failsafe = FailsafeTimeout();
            results[1] = Umtx(&last, UMTX_OP_SEM_WAIT, 0, SizeOf(sizeof(failsafe)), &failsafe);
            ++finished;
        });
        AwaitRegistered(first);
        AwaitRegistered(last);
        Require(Umtx(addresses.data(), UMTX_OP_NWAKE_PRIVATE, entries) == 0);
        AwaitCount(finished, 2);
        firstWaiter.join();
        lastWaiter.join();
        Require(results[0] == 0 && results[1] == 0);
    }
}

static void SetCeilingRejectsAnUnreadableMutex() {
    Require(FailsWith(Umtx(reinterpret_cast<void*>(static_cast<std::uintptr_t>(0x10)), UMTX_OP_SET_CEILING, 0), GUEST_EFAULT));
    Require(FailsWith(Umtx(nullptr, UMTX_OP_SET_CEILING, 0), GUEST_EFAULT));

    GuardedPage pages;
    Require(FailsWith(Umtx(pages.Guard<Umutex>(), UMTX_OP_SET_CEILING, 0), GUEST_EFAULT));
    Umutex* const flagsOnTheGuard = reinterpret_cast<Umutex*>(reinterpret_cast<char*>(pages.Guard<char>()) - offsetof(Umutex, flags));
    Require(FailsWith(Umtx(flagsOnTheGuard, UMTX_OP_SET_CEILING, 0), GUEST_EFAULT));

    Umutex plain;
    Require(FailsWith(Umtx(&plain, UMTX_OP_SET_CEILING, 0), GUEST_EINVAL));
}

static void SemWaitReturnsAtOnceWhileTheCountIsNonzero() {
    GuestSemaphore sem{0, 2, 0};
    KernelTimespec none{0, 0};
    Require(Umtx(&sem, UMTX_OP_SEM_WAIT, 0, SizeOf(sizeof(none)), &none) == 0);
    Require(sem.hasWaiters == 1);
    Require(sem.count == 2);
}

static void SemWaitTimesOutWhileTheCountIsZero() {
    GuestSemaphore sem{0, 0, 0};
    KernelTimespec relative{0, 20000000};
    auto start = std::chrono::steady_clock::now();
    Require(FailsWith(Umtx(&sem, UMTX_OP_SEM_WAIT, 0, SizeOf(sizeof(relative)), &relative), GUEST_ETIMEDOUT));
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(15));
    Require(sem.hasWaiters == 1);
}

static void SemWakeReleasesTheWaiterAndClearsTheFlag() {
    GuestSemaphore sem{0, 0, 0};
    std::atomic<int> finished{0};
    int result = -2;
    std::thread waiter([&] {
        KernelTimespec failsafe = FailsafeTimeout();
        result = Umtx(&sem, UMTX_OP_SEM_WAIT, 0, SizeOf(sizeof(failsafe)), &failsafe);
        ++finished;
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::atomic_ref<std::uint32_t>(sem.hasWaiters).load() == 0) {
        Require(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::this_thread::sleep_for(SETTLE);
    Require(finished.load() == 0);

    std::atomic_ref<std::uint32_t>(sem.count).store(1);
    Require(Umtx(&sem, UMTX_OP_SEM_WAKE, 0) == 0);
    waiter.join();
    Require(result == 0);
    Require(sem.hasWaiters == 0);
}

static void SemWakeWithoutWaitersSucceeds() {
    GuestSemaphore sem{0, 0, 0};
    Require(Umtx(&sem, UMTX_OP_SEM_WAKE, 0) == 0);
    Require(sem.hasWaiters == 0);
    Require(FailsWith(Umtx(nullptr, UMTX_OP_SEM_WAKE, 0), GUEST_EFAULT));
    Require(FailsWith(Umtx(nullptr, UMTX_OP_SEM_WAIT, 0), GUEST_EFAULT));
}

struct GuestSemaphore2 {
    std::uint32_t count;
    std::uint32_t flags;
};

static std::uint32_t LoadCount(GuestSemaphore2& sem) { return std::atomic_ref<std::uint32_t>(sem.count).load(); }

static void AwaitSem2Waiters(GuestSemaphore2& sem) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (LoadCount(sem) != USEM_HAS_WAITERS) {
        Require(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

static void Sem2WaitReturnsAtOnceWhileTheCountIsNonzero() {
    GuestSemaphore2 sem{2, 0};
    Require(Umtx(&sem, UMTX_OP_SEM2_WAIT, 0) == 0 && sem.count == 2);
    KernelTimespec none{0, 0};
    Require(Umtx(&sem, UMTX_OP_SEM2_WAIT, 0, SizeOf(sizeof(none)), &none) == 0 && sem.count == 2);
    sem.count = USEM_HAS_WAITERS | 1;
    Require(Umtx(&sem, UMTX_OP_SEM2_WAIT, 0, SizeOf(sizeof(none)), &none) == 0 && sem.count == (USEM_HAS_WAITERS | 1));
}

static void Sem2WaitSetsTheWaitersBitAndTimesOut() {
    GuestSemaphore2 sem{0, 0};
    KernelTimespec none{0, 0};
    Require(FailsWith(Umtx(&sem, UMTX_OP_SEM2_WAIT, 0, SizeOf(sizeof(none)), &none), GUEST_ETIMEDOUT));
    Require(sem.count == USEM_HAS_WAITERS);

    sem.count = 0;
    KernelTimespec relative{0, 20000000};
    auto start = std::chrono::steady_clock::now();
    Require(FailsWith(Umtx(&sem, UMTX_OP_SEM2_WAIT, 0, SizeOf(sizeof(relative)), &relative), GUEST_ETIMEDOUT));
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(15));
    Require(sem.count == USEM_HAS_WAITERS);

    UmtxTime time{{0, 20000000}, 0, CLOCK_MONOTONIC_ID};
    start = std::chrono::steady_clock::now();
    Require(FailsWith(Umtx(&sem, UMTX_OP_SEM2_WAIT, 0, SizeOf(sizeof(time)), &time), GUEST_ETIMEDOUT));
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(15));

    KernelTimespec now{};
    Require(clock_gettime_nid_postfix(CLOCK_MONOTONIC_ID, &now) == 0);
    UmtxTime absolute{{now.tv_sec, now.tv_nsec + 20000000}, UMTX_ABSTIME, CLOCK_MONOTONIC_ID};
    if (absolute.timeout.tv_nsec >= 1000000000) {
        absolute.timeout.tv_sec += 1;
        absolute.timeout.tv_nsec -= 1000000000;
    }
    start = std::chrono::steady_clock::now();
    Require(FailsWith(Umtx(&sem, UMTX_OP_SEM2_WAIT, 0, SizeOf(sizeof(absolute)), &absolute), GUEST_ETIMEDOUT));
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(15));

    UmtxTime past{{now.tv_sec, now.tv_nsec}, UMTX_ABSTIME, CLOCK_MONOTONIC_ID};
    start = std::chrono::steady_clock::now();
    Require(FailsWith(Umtx(&sem, UMTX_OP_SEM2_WAIT, 0, SizeOf(sizeof(past)), &past), GUEST_ETIMEDOUT));
    Require(std::chrono::steady_clock::now() - start < std::chrono::seconds(1));
    Require(sem.count == USEM_HAS_WAITERS);

    sem.count = 0;
    KernelTimespec tooManyNanos{0, 1000000000};
    Require(FailsWith(Umtx(&sem, UMTX_OP_SEM2_WAIT, 0, SizeOf(sizeof(tooManyNanos)), &tooManyNanos), GUEST_EINVAL));
    Require(sem.count == 0);
}

static void Sem2WakeReleasesOneWaiterAndClearsTheBitAfterTheLast() {
    GuestSemaphore2 sem{0, 0};
    std::atomic<int> started{0};
    std::atomic<int> finished{0};
    std::vector<int> results(2, -2);
    std::vector<std::thread> waiters;
    for (int i = 0; i < 2; ++i) {
        waiters.emplace_back([&, i] {
            KernelTimespec failsafe = FailsafeTimeout();
            ++started;
            results[i] = Umtx(&sem, UMTX_OP_SEM2_WAIT, 0, SizeOf(sizeof(failsafe)), &failsafe);
            ++finished;
        });
    }
    AwaitCount(started, 2);
    AwaitSem2Waiters(sem);
    std::this_thread::sleep_for(SETTLE);
    Require(finished.load() == 0);

    Require(Umtx(&sem, UMTX_OP_SEM2_WAKE, 0) == 0);
    AwaitCount(finished, 1);
    std::this_thread::sleep_for(SETTLE);
    Require(finished.load() == 1 && LoadCount(sem) == USEM_HAS_WAITERS);

    std::atomic_ref<std::uint32_t>(sem.count).store(USEM_HAS_WAITERS | 1);
    Require(Umtx(&sem, UMTX_OP_SEM2_WAKE, 0) == 0);
    AwaitCount(finished, 2);
    for (auto& waiter : waiters) waiter.join();
    for (const int result : results) Require(result == 0);
    Require(sem.count == 1);

    Require(Umtx(&sem, UMTX_OP_SEM2_WAKE, 0) == 0 && sem.count == 1);
    sem.count = USEM_HAS_WAITERS;
    Require(Umtx(&sem, UMTX_OP_SEM2_WAKE, 0) == 0 && sem.count == USEM_HAS_WAITERS);
}

static void SemRejectsABadPointer() {
    Require(FailsWith(Umtx(nullptr, UMTX_OP_SEM_WAIT, 0), GUEST_EFAULT));
    Require(FailsWith(Umtx(nullptr, UMTX_OP_SEM_WAKE, 0), GUEST_EFAULT));
    auto* unmapped = reinterpret_cast<GuestSemaphore*>(std::uintptr_t{0x10});
    KernelTimespec failsafe = FailsafeTimeout();
    Require(FailsWith(Umtx(unmapped, UMTX_OP_SEM_WAIT, 0, SizeOf(sizeof(failsafe)), &failsafe), GUEST_EFAULT));
    Require(FailsWith(Umtx(unmapped, UMTX_OP_SEM_WAKE, 0), GUEST_EFAULT));
}

static void Sem2RejectsABadPointer() {
    Require(FailsWith(Umtx(nullptr, UMTX_OP_SEM2_WAIT, 0), GUEST_EFAULT));
    Require(FailsWith(Umtx(nullptr, UMTX_OP_SEM2_WAKE, 0), GUEST_EFAULT));
    auto* unmapped = reinterpret_cast<GuestSemaphore2*>(std::uintptr_t{0x10});
    KernelTimespec failsafe = FailsafeTimeout();
    Require(FailsWith(Umtx(unmapped, UMTX_OP_SEM2_WAIT, 0, SizeOf(sizeof(failsafe)), &failsafe), GUEST_EFAULT));
    Require(FailsWith(Umtx(unmapped, UMTX_OP_SEM2_WAKE, 0), GUEST_EFAULT));
}

static void RejectsBadObjectsAndOperations() {
    Require(FailsWith(Umtx(nullptr, UMTX_OP_WAIT, 0), GUEST_EFAULT));
    Require(FailsWith(Umtx(nullptr, UMTX_OP_WAIT_UINT, 0), GUEST_EFAULT));
    Require(FailsWith(Umtx(nullptr, UMTX_OP_WAKE, 1), GUEST_EFAULT));
    Require(Umtx(nullptr, UMTX_OP_WAKE_PRIVATE, 1) == 0);

    std::uint64_t value = 0;
    Require(FailsWith(Umtx(&value, 0, 0), GUEST_EOPNOTSUPP));
    Require(Umtx(&value, UMTX_OP_MEASURED_NOOP, 0) == 0);
    Require(FailsWith(Umtx(&value, UMTX_OP_MEASURED_NOOP + 1, 0), GUEST_EINVAL));
    Require(FailsWith(Umtx(&value, -1, 0), GUEST_EINVAL));

    for (const std::uint64_t owner : {std::uint64_t{0}, std::uint64_t{123456}, (std::uint64_t{1} << 63) | 123456}) {
        std::uint64_t word = owner;
        Require(FailsWith(Umtx(&word, 1, 123456), GUEST_EOPNOTSUPP));
        Require(FailsWith(Umtx(&word, 0, 123456), GUEST_EOPNOTSUPP));
        Require(word == owner);
    }

    Require(FailsWith(Umtx(&value, 7, 0), GUEST_EINVAL));
}

static std::uint32_t Self() { return static_cast<std::uint32_t>(scePthreadGetthreadid()); }

static UmtxTime ShortTimeout() { return {{0, 1000000}, 0, CLOCK_MONOTONIC_ID}; }

static void MutexOwnershipFollowsTheConsole() {
    Umutex mutex;
    Require(Umtx(&mutex, UMTX_OP_MUTEX_TRYLOCK, 0) == 0 && mutex.owner == Self());
    Require(Umtx(&mutex, UMTX_OP_MUTEX_TRYLOCK, 0) == 0 && mutex.owner == Self());
    UmtxTime timeout = ShortTimeout();
    Require(Umtx(&mutex, UMTX_OP_MUTEX_LOCK, 0, SizeOf(sizeof(timeout)), &timeout) == 0 && mutex.owner == Self());
    Require(Umtx(&mutex, UMTX_OP_MUTEX_UNLOCK, 0) == 0 && mutex.owner == 0);
    Require(FailsWith(Umtx(&mutex, UMTX_OP_MUTEX_UNLOCK, 0), GUEST_EPERM) && mutex.owner == 0);
    Require(Umtx(&mutex, UMTX_OP_MUTEX_LOCK, 0) == 0 && mutex.owner == Self());
    Require(Umtx(&mutex, UMTX_OP_MUTEX_UNLOCK, 0) == 0);

    mutex.owner = 12345;
    Require(FailsWith(Umtx(&mutex, UMTX_OP_MUTEX_UNLOCK, 0), GUEST_EPERM) && mutex.owner == 12345);
    Require(FailsWith(Umtx(&mutex, UMTX_OP_MUTEX_TRYLOCK, 0), GUEST_EBUSY) && mutex.owner == 12345);
    timeout = ShortTimeout();
    Require(FailsWith(Umtx(&mutex, UMTX_OP_MUTEX_LOCK, 0, SizeOf(sizeof(timeout)), &timeout), GUEST_ETIMEDOUT) && mutex.owner == (CONTESTED | 12345));
    timeout = ShortTimeout();
    Require(FailsWith(Umtx(&mutex, UMTX_OP_MUTEX_WAIT, 0, SizeOf(sizeof(timeout)), &timeout), GUEST_ETIMEDOUT));

    mutex.owner = 0;
    Require(Umtx(&mutex, UMTX_OP_MUTEX_WAIT, 0) == 0 && mutex.owner == 0);
    mutex.owner = CONTESTED;
    Require(Umtx(&mutex, UMTX_OP_MUTEX_WAKE, 0) == 0 && mutex.owner == 0);
    mutex.owner = CONTESTED;
    Require(Umtx(&mutex, UMTX_OP_MUTEX_TRYLOCK, 0) == 0 && mutex.owner == (CONTESTED | Self()));
    Require(Umtx(&mutex, UMTX_OP_MUTEX_UNLOCK, 0) == 0 && mutex.owner == 0);

    Umutex inherit;
    inherit.flags = PRIO_INHERIT;
    Require(Umtx(&inherit, UMTX_OP_MUTEX_TRYLOCK, 0) == 0 && inherit.owner == Self());
    Require(Umtx(&inherit, UMTX_OP_MUTEX_UNLOCK, 0) == 0 && inherit.owner == 0);
    Umutex protect;
    protect.flags = PRIO_PROTECT;
    Require(FailsWith(Umtx(&protect, UMTX_OP_MUTEX_TRYLOCK, 0), GUEST_EINVAL) && protect.owner == 0);
    Require(FailsWith(Umtx(&mutex, UMTX_OP_SET_CEILING, 0), GUEST_EINVAL));
    Require(FailsWith(Umtx(nullptr, UMTX_OP_MUTEX_TRYLOCK, 0), GUEST_EFAULT));
}

static void PriorityProtectedUnlockChecksTheProtocolThenTheOwner() {
    Umutex protect;
    protect.flags = PRIO_PROTECT;
    Require(FailsWith(Umtx(&protect, UMTX_OP_MUTEX_UNLOCK, 0), GUEST_EPERM) && protect.owner == 0);
    protect.owner = 12345;
    Require(FailsWith(Umtx(&protect, UMTX_OP_MUTEX_UNLOCK, 0), GUEST_EPERM) && protect.owner == 12345);
    protect.owner = CONTESTED | 12345;
    Require(FailsWith(Umtx(&protect, UMTX_OP_MUTEX_UNLOCK, 0), GUEST_EPERM) && protect.owner == (CONTESTED | 12345));
    protect.owner = Self();
    bool threw = false;
    try { Umtx(&protect, UMTX_OP_MUTEX_UNLOCK, 0); }
    catch (const std::runtime_error&) { threw = true; }
    Require(threw && protect.owner == Self());

    for (const std::uint32_t flags : {PRIO_INHERIT | PRIO_PROTECT, ROBUST | PRIO_INHERIT | PRIO_PROTECT}) {
        Umutex both;
        both.flags = flags;
        for (const std::uint32_t owner : {0u, 12345u, Self()}) {
            both.owner = owner;
            Require(FailsWith(Umtx(&both, UMTX_OP_MUTEX_UNLOCK, 0), GUEST_EINVAL) && both.owner == owner);
        }
    }

    Umutex robustProtect;
    robustProtect.flags = ROBUST | PRIO_PROTECT;
    Require(FailsWith(Umtx(&robustProtect, UMTX_OP_MUTEX_TRYLOCK, 0), GUEST_EINVAL) && robustProtect.owner == 0);
    Require(FailsWith(Umtx(&robustProtect, UMTX_OP_MUTEX_LOCK, 0), GUEST_EINVAL) && robustProtect.owner == 0);
    robustProtect.owner = RB_OWNERDEAD;
    Require(FailsWith(Umtx(&robustProtect, UMTX_OP_MUTEX_TRYLOCK, 0), GUEST_EINVAL) && robustProtect.owner == RB_OWNERDEAD);
    Require(FailsWith(Umtx(&robustProtect, UMTX_OP_MUTEX_LOCK, 0), GUEST_EINVAL) && robustProtect.owner == RB_OWNERDEAD);
    Require(FailsWith(Umtx(&robustProtect, UMTX_OP_MUTEX_UNLOCK, 0), GUEST_EPERM) && robustProtect.owner == RB_OWNERDEAD);
}

static void PriorityInheritingMutexWaitTakesTheMutexWithoutBlocking() {
    Umutex inherit;
    inherit.flags = PRIO_INHERIT;
    Require(Umtx(&inherit, UMTX_OP_MUTEX_WAIT, 0) == 0 && inherit.owner == Self());
    Require(Umtx(&inherit, UMTX_OP_MUTEX_UNLOCK, 0) == 0 && inherit.owner == 0);
    inherit.owner = 12345;
    UmtxTime timeout = ShortTimeout();
    Require(FailsWith(Umtx(&inherit, UMTX_OP_MUTEX_WAIT, 0, SizeOf(sizeof(timeout)), &timeout), GUEST_EBUSY) && inherit.owner == 12345);
    Require(FailsWith(Umtx(&inherit, UMTX_OP_MUTEX_WAIT, 0), GUEST_EBUSY) && inherit.owner == 12345);
    inherit.owner = CONTESTED;
    Require(Umtx(&inherit, UMTX_OP_MUTEX_WAIT, 0) == 0 && inherit.owner == (CONTESTED | Self()));
    Require(Umtx(&inherit, UMTX_OP_MUTEX_UNLOCK, 0) == 0 && inherit.owner == 0);
}

static void MutexLockWaitsForTheOwnerToUnlock() {
    Umutex mutex;
    Require(Umtx(&mutex, UMTX_OP_MUTEX_LOCK, 0) == 0);
    std::atomic<int> state{0};
    std::thread waiter([&] {
        state.store(1);
        Require(Umtx(&mutex, UMTX_OP_MUTEX_LOCK, 0) == 0);
        state.store(2);
        Require(Umtx(&mutex, UMTX_OP_MUTEX_UNLOCK, 0) == 0);
    });
    AwaitCount(state, 1);
    std::this_thread::sleep_for(SETTLE);
    Require(state.load() == 1 && (std::atomic_ref<std::uint32_t>(mutex.owner).load() & CONTESTED) != 0);
    Require(Umtx(&mutex, UMTX_OP_MUTEX_UNLOCK, 0) == 0);
    AwaitCount(state, 2);
    waiter.join();
    Require(mutex.owner == 0);
}

static void MutexWake2LeavesAnUnwaitedMutexAlone() {
    Umutex mutex;
    Require(Umtx(&mutex, UMTX_OP_MUTEX_WAKE2, 0) == 0 && mutex.owner == 0);
    mutex.owner = 12345;
    Require(Umtx(&mutex, UMTX_OP_MUTEX_WAKE2, PRIO_INHERIT) == 0 && mutex.owner == 12345);
    mutex.owner = CONTESTED;
    Require(Umtx(&mutex, UMTX_OP_MUTEX_WAKE2, PRIO_PROTECT) == 0 && mutex.owner == CONTESTED);
    Require(Umtx(nullptr, UMTX_OP_MUTEX_WAKE2, 0) == 0);
    Require(FailsWith(Umtx(&mutex, UMTX_OP_MUTEX_WAKE2, PRIO_INHERIT | PRIO_PROTECT), GUEST_EINVAL) && mutex.owner == CONTESTED);
    mutex.flags = ROBUST;
    Require(Umtx(&mutex, UMTX_OP_MUTEX_WAKE2, ROBUST) == 0 && mutex.owner == CONTESTED);
    for (const std::uint32_t flags : {ROBUST | PRIO_INHERIT, ROBUST | PRIO_PROTECT}) {
        bool threw = false;
        try { Umtx(&mutex, UMTX_OP_MUTEX_WAKE2, flags); }
        catch (const std::runtime_error&) { threw = true; }
        Require(threw);
    }
}

static void MutexWake2RepairsTheContestedBitAndWakesOneWaiter(std::uint32_t flags) {
    Umutex mutex;
    mutex.flags = flags;
    mutex.owner = 12345;
    std::atomic<int> started{0};
    std::atomic<int> slot{0};
    std::atomic<int> acquired{0};
    std::atomic<bool> release{false};
    std::vector<std::uint32_t> owners(2, 0);
    std::vector<std::thread> waiters;
    for (int i = 0; i < 2; ++i) {
        waiters.emplace_back([&] {
            KernelTimespec failsafe = FailsafeTimeout();
            ++started;
            Require(Umtx(&mutex, UMTX_OP_MUTEX_LOCK, 0, SizeOf(sizeof(failsafe)), &failsafe) == 0);
            owners[slot.fetch_add(1)] = std::atomic_ref<std::uint32_t>(mutex.owner).load();
            ++acquired;
            while (!release.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            Require(Umtx(&mutex, UMTX_OP_MUTEX_UNLOCK, 0) == 0);
        });
    }
    AwaitCount(started, 2);
    std::this_thread::sleep_for(SETTLE);
    std::atomic_ref<std::uint32_t> owner(mutex.owner);
    Require(owner.load() == (CONTESTED | 12345));

    owner.store(12345);
    Require(Umtx(&mutex, UMTX_OP_MUTEX_WAKE2, flags) == 0 && owner.load() == (CONTESTED | 12345));
    std::this_thread::sleep_for(SETTLE);
    Require(acquired.load() == 0);

    owner.store(0);
    Require(Umtx(&mutex, UMTX_OP_MUTEX_WAKE2, flags) == 0);
    AwaitCount(acquired, 1);
    std::this_thread::sleep_for(SETTLE);
    Require(acquired.load() == 1 && (owners[0] & CONTESTED) != 0 && (owners[0] & ~CONTESTED) != 0);

    release.store(true);
    AwaitCount(acquired, 2);
    for (auto& waiter : waiters) waiter.join();
    Require((owners[1] & CONTESTED) == 0 && mutex.owner == 0);

    std::atomic<int> lastStarted{0};
    std::atomic<int> lastWoken{0};
    mutex.owner = 12345;
    std::thread last([&] {
        KernelTimespec failsafe = FailsafeTimeout();
        ++lastStarted;
        Require(Umtx(&mutex, UMTX_OP_MUTEX_WAIT, 0, SizeOf(sizeof(failsafe)), &failsafe) == 0);
        ++lastWoken;
    });
    AwaitCount(lastStarted, 1);
    std::this_thread::sleep_for(SETTLE);
    owner.store(12345);
    Require(Umtx(&mutex, UMTX_OP_MUTEX_WAKE2, flags) == 0 && owner.load() == (CONTESTED | 12345));
    std::this_thread::sleep_for(SETTLE);
    Require(lastWoken.load() == 0);
    owner.store(0);
    Require(Umtx(&mutex, UMTX_OP_MUTEX_WAKE2, flags) == 0);
    AwaitCount(lastWoken, 1);
    last.join();
    Require(mutex.owner == 0);
}

static void MutexLockAndWaitDoNotLoseAWakeupToAUserlandUnlock() {
    for (const int operation : {UMTX_OP_MUTEX_LOCK, UMTX_OP_MUTEX_WAIT}) {
        Umutex mutex;
        std::atomic_ref<std::uint32_t> owner(mutex.owner);
        std::atomic<int> started{0};
        std::atomic<bool> stop{false};
        std::vector<std::thread> holders;
        for (int index = 0; index < 2; ++index) {
            holders.emplace_back([&] {
                const std::uint32_t self = Self();
                started.fetch_add(1);
                while (!stop.load()) {
                    std::uint32_t unowned = 0;
                    if (!owner.compare_exchange_strong(unowned, self)) continue;
                    std::uint32_t held = self;
                    if (!owner.compare_exchange_strong(held, 0)) Require(Umtx(&mutex, UMTX_OP_MUTEX_UNLOCK, 0) == 0);
                }
            });
        }
        AwaitCount(started, 2);
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
        while (std::chrono::steady_clock::now() < until) {
            KernelTimespec failsafe = FailsafeTimeout();
            Require(Umtx(&mutex, operation, 0, SizeOf(sizeof(failsafe)), &failsafe) == 0);
            if (operation == UMTX_OP_MUTEX_LOCK) Require(Umtx(&mutex, UMTX_OP_MUTEX_UNLOCK, 0) == 0);
        }
        stop.store(true);
        for (auto& holder : holders) holder.join();
        Require(mutex.owner == 0);
    }
}

static void ConditionWaitReleasesTheMutexAndWakes() {
    Ucond condition;
    Require(Umtx(&condition, UMTX_OP_CV_SIGNAL, 0) == 0 && condition.hasWaiters == 0);
    Require(Umtx(&condition, UMTX_OP_CV_BROADCAST, 0) == 0 && condition.hasWaiters == 0);

    Umutex mutex;
    Require(Umtx(&mutex, UMTX_OP_MUTEX_TRYLOCK, 0) == 0);
    KernelTimespec timeout{0, 1000000};
    Require(FailsWith(Umtx(&condition, UMTX_OP_CV_WAIT, 0, &mutex, &timeout), GUEST_ETIMEDOUT));
    Require(condition.hasWaiters == 0 && mutex.owner == 0);
    Require(FailsWith(Umtx(&condition, UMTX_OP_CV_WAIT, 0, &mutex, &timeout), GUEST_EPERM) && condition.hasWaiters == 0);

    std::atomic<int> state{0};
    std::vector<std::thread> waiters;
    for (int index = 0; index < 2; ++index) {
        waiters.emplace_back([&] {
            Umutex own;
            Require(Umtx(&own, UMTX_OP_MUTEX_TRYLOCK, 0) == 0);
            KernelTimespec failsafe = FailsafeTimeout();
            state.fetch_add(1);
            Require(Umtx(&condition, UMTX_OP_CV_WAIT, 0, &own, &failsafe) == 0 && own.owner == 0);
            state.fetch_add(10);
        });
    }
    AwaitCount(state, 2);
    std::this_thread::sleep_for(SETTLE);
    Require(condition.hasWaiters == 1);
    Require(Umtx(&condition, UMTX_OP_CV_SIGNAL, 0) == 0);
    AwaitCount(state, 12);
    Require(condition.hasWaiters == 1);
    Require(Umtx(&condition, UMTX_OP_CV_BROADCAST, 0) == 0);
    AwaitCount(state, 22);
    for (auto& waiter : waiters) waiter.join();
    Require(condition.hasWaiters == 0);
}

static void RwlockStateFollowsTheConsole() {
    Urwlock rwlock;
    Require(Umtx(&rwlock, UMTX_OP_RW_RDLOCK, 0) == 0 && rwlock.state == 1);
    UmtxTime timeout = ShortTimeout();
    Require(FailsWith(Umtx(&rwlock, UMTX_OP_RW_WRLOCK, 0, SizeOf(sizeof(timeout)), &timeout), GUEST_ETIMEDOUT));
    Require(rwlock.state == 1 && rwlock.blockedWriters == 0);
    Require(Umtx(&rwlock, UMTX_OP_RW_RDLOCK, 0) == 0 && rwlock.state == 2);
    Require(Umtx(&rwlock, UMTX_OP_RW_UNLOCK, 0) == 0 && Umtx(&rwlock, UMTX_OP_RW_UNLOCK, 0) == 0 && rwlock.state == 0);

    Require(Umtx(&rwlock, UMTX_OP_RW_WRLOCK, 0) == 0 && rwlock.state == WRITE_OWNER);
    timeout = ShortTimeout();
    Require(FailsWith(Umtx(&rwlock, UMTX_OP_RW_RDLOCK, 0, SizeOf(sizeof(timeout)), &timeout), GUEST_ETIMEDOUT));
    Require(rwlock.state == (WRITE_OWNER | READ_WAITERS));
    Require(Umtx(&rwlock, UMTX_OP_RW_UNLOCK, 0) == 0 && rwlock.state == READ_WAITERS);
    rwlock.state = 0;
    Require(FailsWith(Umtx(&rwlock, UMTX_OP_RW_UNLOCK, 0), GUEST_EPERM) && rwlock.state == 0);
    Require(FailsWith(Umtx(nullptr, UMTX_OP_RW_RDLOCK, 0), GUEST_EFAULT));
}

static void RwlockReaderPreferenceFollowsTheConsole() {
    const auto readLock = [](std::uint32_t state, std::uint32_t flags, std::uint64_t value, std::uint32_t& after) {
        Urwlock rwlock;
        rwlock.state = state;
        rwlock.flags = flags;
        UmtxTime timeout = ShortTimeout();
        const int result = Umtx(&rwlock, UMTX_OP_RW_RDLOCK, value, SizeOf(sizeof(timeout)), &timeout);
        after = rwlock.state;
        return result;
    };
    std::uint32_t after = 0;
    Require(FailsWith(readLock(WRITE_WAITERS, 0, 0, after), GUEST_ETIMEDOUT) && after == (WRITE_WAITERS | READ_WAITERS));
    Require(readLock(WRITE_WAITERS, 0, PREFER_READER, after) == 0 && after == (WRITE_WAITERS | 1));
    Require(readLock(WRITE_WAITERS, PREFER_READER, 0, after) == 0 && after == (WRITE_WAITERS | 1));
    Require(FailsWith(readLock(WRITE_OWNER, 0, PREFER_READER, after), GUEST_ETIMEDOUT) && after == (WRITE_OWNER | READ_WAITERS));
}

static void RwlockPreferReaderWakesWriterWhenReaderBitIsStale() {
    Urwlock rwlock;
    rwlock.flags = PREFER_READER;
    Require(Umtx(&rwlock, UMTX_OP_RW_WRLOCK, 0) == 0 && rwlock.state == WRITE_OWNER);
    UmtxTime timeout = ShortTimeout();
    Require(FailsWith(Umtx(&rwlock, UMTX_OP_RW_RDLOCK, 0, SizeOf(sizeof(timeout)), &timeout), GUEST_ETIMEDOUT));
    Require(rwlock.state == (WRITE_OWNER | READ_WAITERS) && rwlock.blockedReaders == 0);
    std::atomic<int> state{0};
    std::thread writer([&] {
        state.store(1);
        Require(Umtx(&rwlock, UMTX_OP_RW_WRLOCK, 0) == 0);
        state.store(2);
        Require(Umtx(&rwlock, UMTX_OP_RW_UNLOCK, 0) == 0);
    });
    AwaitCount(state, 1);
    std::this_thread::sleep_for(SETTLE);
    Require(state.load() == 1 && (std::atomic_ref<std::uint32_t>(rwlock.state).load() & WRITE_WAITERS) != 0);
    Require(Umtx(&rwlock, UMTX_OP_RW_UNLOCK, 0) == 0);
    AwaitCount(state, 2);
    writer.join();
    Require(rwlock.state == READ_WAITERS && rwlock.blockedWriters == 0);
}

static void RwlockUnlockWakesTheBlockedWriter() {
    Urwlock rwlock;
    Require(Umtx(&rwlock, UMTX_OP_RW_RDLOCK, 0) == 0);
    std::atomic<int> state{0};
    std::thread writer([&] {
        state.store(1);
        Require(Umtx(&rwlock, UMTX_OP_RW_WRLOCK, 0) == 0);
        state.store(2);
        Require(Umtx(&rwlock, UMTX_OP_RW_UNLOCK, 0) == 0);
    });
    AwaitCount(state, 1);
    std::this_thread::sleep_for(SETTLE);
    Require(state.load() == 1 && (std::atomic_ref<std::uint32_t>(rwlock.state).load() & WRITE_WAITERS) != 0);
    Require(Umtx(&rwlock, UMTX_OP_RW_UNLOCK, 0) == 0);
    AwaitCount(state, 2);
    writer.join();
    Require(rwlock.state == 0 && rwlock.blockedWriters == 0);
}

static void RwlockWriterTimeoutWakesTheReadersItBlocked() {
    for (int attempt = 0; attempt < 3; ++attempt) {
        Urwlock rwlock;
        Require(Umtx(&rwlock, UMTX_OP_RW_RDLOCK, 0) == 0 && rwlock.state == 1);
        std::atomic_ref<std::uint32_t> state(rwlock.state);
        std::atomic<int> writerDone{0};
        std::atomic<int> readerDone{0};
        std::thread reader([&] {
            while ((state.load() & WRITE_WAITERS) == 0 && writerDone.load() == 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            KernelTimespec failsafe = FailsafeTimeout();
            Require(Umtx(&rwlock, UMTX_OP_RW_RDLOCK, 0, SizeOf(sizeof(failsafe)), &failsafe) == 0);
            Require(Umtx(&rwlock, UMTX_OP_RW_UNLOCK, 0) == 0);
            readerDone.store(1);
        });
        std::thread writer([&] {
            UmtxTime timeout{{0, 500000000}, 0, CLOCK_MONOTONIC_ID};
            Require(FailsWith(Umtx(&rwlock, UMTX_OP_RW_WRLOCK, 0, SizeOf(sizeof(timeout)), &timeout), GUEST_ETIMEDOUT));
            writerDone.store(1);
        });
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        bool readerWaited = false;
        while (readerDone.load() == 0) {
            if ((state.load() & READ_WAITERS) != 0) {
                readerWaited = true;
                break;
            }
            Require(std::chrono::steady_clock::now() < deadline);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        AwaitCount(writerDone, 1);
        writer.join();
        AwaitCount(readerDone, 1);
        reader.join();
        Require(Umtx(&rwlock, UMTX_OP_RW_UNLOCK, 0) == 0 && rwlock.blockedWriters == 0 && rwlock.blockedReaders == 0);
        if (readerWaited) return;
    }
    Require(false);
}

static void RwlockDoesNotLoseAWakeupUnderContention() {
    Urwlock rwlock;
    constexpr int threadCount = 8;
    constexpr int rounds = 6000;
    std::vector<std::thread> workers;
    for (int index = 0; index < threadCount; ++index) {
        workers.emplace_back([&, index] {
            for (int round = 0; round < rounds; ++round) {
                const bool write = (round % threadCount) == index % threadCount;
                KernelTimespec failsafe = FailsafeTimeout();
                Require(Umtx(&rwlock, write ? UMTX_OP_RW_WRLOCK : UMTX_OP_RW_RDLOCK, 0, SizeOf(sizeof(failsafe)), &failsafe) == 0);
                Require(Umtx(&rwlock, UMTX_OP_RW_UNLOCK, 0) == 0);
            }
        });
    }
    for (auto& worker : workers) worker.join();
    Require(rwlock.state == 0 && rwlock.blockedReaders == 0 && rwlock.blockedWriters == 0);
}

static void ConditionWaitRejectsPriorityProtectedMutexesWithoutLeakingAWaiter() {
    Ucond condition;
    Umutex protect;
    protect.flags = PRIO_PROTECT;
    KernelTimespec timeout{0, 1000000};
    Require(FailsWith(Umtx(&condition, UMTX_OP_CV_WAIT, 0, &protect, &timeout), GUEST_EPERM) && protect.owner == 0);
    Require(condition.hasWaiters == 0);
    protect.owner = CONTESTED | 12345;
    Require(FailsWith(Umtx(&condition, UMTX_OP_CV_WAIT, 0, &protect, &timeout), GUEST_EPERM) && protect.owner == (CONTESTED | 12345));
    Require(condition.hasWaiters == 0);
    protect.owner = Self();
    KernelTimespec invalid{0, 1000000000};
    Require(FailsWith(Umtx(&condition, UMTX_OP_CV_WAIT, 0, &protect, &invalid), GUEST_EINVAL) && protect.owner == Self());
    Require(condition.hasWaiters == 0);
    bool threw = false;
    try { Umtx(&condition, UMTX_OP_CV_WAIT, 0, &protect, &timeout); }
    catch (const std::runtime_error&) { threw = true; }
    Require(threw && condition.hasWaiters == 0 && protect.owner == Self());

    Umutex both;
    both.flags = PRIO_INHERIT | PRIO_PROTECT;
    for (const std::uint32_t owner : {0u, 12345u, Self()}) {
        both.owner = owner;
        Require(FailsWith(Umtx(&condition, UMTX_OP_CV_WAIT, 0, &both, &timeout), GUEST_EINVAL) && both.owner == owner);
        Require(condition.hasWaiters == 0);
    }

    Umutex mutex;
    Require(Umtx(&mutex, UMTX_OP_MUTEX_TRYLOCK, 0) == 0);
    Require(FailsWith(Umtx(&condition, UMTX_OP_CV_WAIT, 0, &mutex, &timeout), GUEST_ETIMEDOUT));
    Require(condition.hasWaiters == 0);
}

static constexpr std::size_t SHM_BYTES = 0x4000;

static int Shm(void* key, std::uint64_t flags) {
    return Umtx(nullptr, UMTX_OP_SHM, flags, key);
}

static unsigned char* MapShared(int descriptor) {
    void* mapped = mmap_nid_postfix(nullptr, SHM_BYTES, 0x1 | 0x2, 0x1, descriptor, 0);
    Require(mapped != reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1)));
    return static_cast<unsigned char*>(mapped);
}

static bool SameObject(int first, int second) {
    FileStat a{};
    FileStat b{};
    return _fstat_nid_postfix(first, &a) == 0 && _fstat_nid_postfix(second, &b) == 0 && a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

static bool AliveIs(void* address, int error) {
    try {
        const int result = Shm(address, UMTX_SHM_ALIVE);
        return error == 0 ? result == 0 : FailsWith(result, error);
    } catch (const std::runtime_error&) {
#ifdef _WIN32
        return true;
#else
        return false;
#endif
    }
}

static void ShmSharesAPageBetweenDescriptorsOfOneKey() {
    std::uint32_t key = 0;
    std::uint32_t other = 0;
    Require(FailsWith(Shm(&key, UMTX_SHM_LOOKUP), GUEST_ESRCH));
    Require(FailsWith(Shm(&key, UMTX_SHM_DESTROY), GUEST_ESRCH));

    const int created = Shm(&key, UMTX_SHM_CREAT);
    Require(created >= 0);
    FileStat status{};
    Require(_fstat_nid_postfix(created, &status) == 0 && status.st_size == static_cast<std::int64_t>(SHM_BYTES));
    Require(fcntl_nid_postfix(created, 1) == 1);

    unsigned char* first = MapShared(created);
    unsigned char* second = MapShared(created);
    Require(first != second && first[0] == 0 && first[SHM_BYTES - 1] == 0);
    first[7] = 0x5a;
    Require(second[7] == 0x5a);
    second[SHM_BYTES - 1] = 0xa5;
    Require(first[SHM_BYTES - 1] == 0xa5);

    const int looked = Shm(&key, UMTX_SHM_LOOKUP | 0x100);
    Require(looked >= 0 && looked != created && SameObject(created, looked));
    Require(fcntl_nid_postfix(looked, 1) == 1);
    unsigned char* third = MapShared(looked);
    Require(third[7] == 0x5a);

    const int again = Shm(&key, UMTX_SHM_CREAT);
    Require(again >= 0 && again != created && again != looked && SameObject(created, again));
    Require(FailsWith(Shm(&other, UMTX_SHM_LOOKUP), GUEST_ESRCH));
    const int separate = Shm(&other, UMTX_SHM_CREAT);
    Require(separate >= 0 && !SameObject(created, separate));

    Require(close_nid_postfix(created) == 0 && close_nid_postfix(again) == 0);
    const int reopened = Shm(&key, UMTX_SHM_LOOKUP);
    Require(reopened >= 0 && SameObject(looked, reopened));
    Require(close_nid_postfix(reopened) == 0);

    Require(Shm(&key, UMTX_SHM_ALIVE) == 0);
    Require(Shm(first, UMTX_SHM_ALIVE) == 0);
    Require(Shm(&key, UMTX_SHM_DESTROY) == 0);
    Require(FailsWith(Shm(&key, UMTX_SHM_LOOKUP), GUEST_ESRCH));
    Require(FailsWith(Shm(&key, UMTX_SHM_DESTROY), GUEST_ESRCH));
    Require(third[7] == 0x5a && first[SHM_BYTES - 1] == 0xa5);
    Require(AliveIs(first, GUEST_ENOTTY) && AliveIs(third, GUEST_ENOTTY));
    unsigned char* live = MapShared(separate);
    Require(AliveIs(live, 0) && AliveIs(&key, 0));

    const int recreated = Shm(&key, UMTX_SHM_CREAT);
    Require(recreated >= 0 && !SameObject(looked, recreated));
    unsigned char* fresh = MapShared(recreated);
    Require(fresh[7] == 0 && AliveIs(fresh, 0) && AliveIs(second, GUEST_ENOTTY));

    for (unsigned char* mapping : {first, second, third, live, fresh}) Require(munmap_nid_postfix(mapping, SHM_BYTES) == 0);
    Require(Shm(&key, UMTX_SHM_DESTROY) == 0 && Shm(&other, UMTX_SHM_DESTROY) == 0);
    for (const int descriptor : {looked, separate, recreated}) Require(close_nid_postfix(descriptor) == 0);
}

static void ShmDestroyLeavesAReusedDescriptorOpen() {
    std::uint32_t scratchKey = 0;
    std::uint32_t key = 0;
    const int scratch = Shm(&scratchKey, UMTX_SHM_CREAT);
    Require(scratch >= 0);
    const int lowest = fcntl_nid_postfix(scratch, 0, 0);
    Require(lowest >= 0 && close_nid_postfix(lowest) == 0);
    const int created = Shm(&key, UMTX_SHM_CREAT);
    Require(created >= 0 && created != lowest);
    Require(close_nid_postfix(lowest) == 0);
    const int reused = fcntl_nid_postfix(scratch, 0, lowest);
    Require(reused == lowest && SameObject(reused, scratch));
    Require(Shm(&key, UMTX_SHM_DESTROY) == 0);
    Require(fcntl_nid_postfix(reused, 1) >= 0 && SameObject(reused, scratch));
    Require(close_nid_postfix(reused) == 0 && close_nid_postfix(created) == 0);
    Require(Shm(&scratchKey, UMTX_SHM_DESTROY) == 0 && close_nid_postfix(scratch) == 0);
}

static void ShmTakesExactlyOneOperation() {
    std::uint32_t key = 0;
    for (const std::uint64_t flags : {std::uint64_t{0}, std::uint64_t{0x10}, UMTX_SHM_CREAT | UMTX_SHM_LOOKUP, UMTX_SHM_LOOKUP | UMTX_SHM_DESTROY,
                                      UMTX_SHM_CREAT | UMTX_SHM_ALIVE, std::uint64_t{0xf}, std::uint64_t{1} << 32}) {
        Require(FailsWith(Shm(&key, flags), GUEST_EINVAL));
    }
    Require(FailsWith(Shm(&key, UMTX_SHM_LOOKUP), GUEST_ESRCH));
    Require(FailsWith(Shm(nullptr, UMTX_SHM_CREAT), GUEST_EFAULT));
    Require(FailsWith(Shm(nullptr, UMTX_SHM_LOOKUP), GUEST_EFAULT));
    Require(FailsWith(Shm(nullptr, UMTX_SHM_DESTROY), GUEST_EFAULT));
    Require(FailsWith(Shm(nullptr, UMTX_SHM_ALIVE), GUEST_EFAULT));
}

struct RobustOwner {
    Umutex* linked[2]{};
    Umutex* inactive = nullptr;
    std::uintptr_t listHead = 0;
    std::uintptr_t privateListHead = 0;
    std::uintptr_t inactiveMutex = 0;
    std::atomic<int> state{0};
    std::uint32_t id = 0;
};

static void* APS5_VABI LockRobustMutexesAndExit(void* opaque) {
    auto& owner = *static_cast<RobustOwner*>(opaque);
    RobustListsParams params{reinterpret_cast<std::uintptr_t>(&owner.listHead), reinterpret_cast<std::uintptr_t>(&owner.privateListHead), reinterpret_cast<std::uintptr_t>(&owner.inactiveMutex)};
    Require(Umtx(nullptr, UMTX_OP_ROBUST_LISTS, sizeof(params), &params) == 0);
    for (Umutex* mutex : owner.linked) {
        if (mutex == nullptr) continue;
        owner.inactiveMutex = reinterpret_cast<std::uintptr_t>(mutex);
        Require(Umtx(mutex, UMTX_OP_MUTEX_LOCK, 0) == 0);
        mutex->robustLink = owner.privateListHead;
        owner.privateListHead = reinterpret_cast<std::uintptr_t>(mutex);
        owner.inactiveMutex = 0;
    }
    if (owner.inactive != nullptr) {
        owner.inactiveMutex = reinterpret_cast<std::uintptr_t>(owner.inactive);
        Require(Umtx(owner.inactive, UMTX_OP_MUTEX_LOCK, 0) == 0);
    }
    owner.id = Self();
    owner.state.store(1);
    AwaitCount(owner.state, 2);
    return nullptr;
}

static void RunRobustOwner(RobustOwner& owner) {
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, LockRobustMutexesAndExit, &owner, "robust-owner") == SCE_OK);
    AwaitCount(owner.state, 1);
    owner.state.store(2);
    void* result = nullptr;
    Require(scePthreadJoin(thread, &result) == SCE_OK);
}

static void RobustListsRejectsAnOversizedParameterBlock() {
    RobustListsParams params{};
    Require(FailsWith(Umtx(nullptr, UMTX_OP_ROBUST_LISTS, sizeof(params) + 1, &params), GUEST_EINVAL));
    Require(Umtx(nullptr, UMTX_OP_ROBUST_LISTS, 0, nullptr) == 0);
    Require(Umtx(nullptr, UMTX_OP_ROBUST_LISTS, sizeof(params), &params) == 0);
}

static void RobustMutexOfAnExitedOwnerIsRecoverable() {
    Umutex first;
    first.flags = ROBUST;
    Umutex second;
    second.flags = ROBUST;
    Umutex inactive;
    inactive.flags = ROBUST;
    RobustOwner owner;
    owner.linked[0] = &first;
    owner.linked[1] = &second;
    owner.inactive = &inactive;
    RunRobustOwner(owner);
    Require(owner.id != Self());
    Require(first.owner == RB_OWNERDEAD && second.owner == RB_OWNERDEAD && inactive.owner == RB_OWNERDEAD);

    Require(Umtx(&first, UMTX_OP_MUTEX_WAIT, 0) == 0 && first.owner == RB_OWNERDEAD);
    Require(FailsWith(Umtx(&first, UMTX_OP_MUTEX_LOCK, 0), GUEST_EOWNERDEAD) && first.owner == (CONTESTED | Self()));
    first.flags |= NONCONSISTENT;
    first.flags &= ~NONCONSISTENT;
    Require(Umtx(&first, UMTX_OP_MUTEX_UNLOCK, 0) == 0 && first.owner == 0);
    Require(Umtx(&first, UMTX_OP_MUTEX_TRYLOCK, 0) == 0 && first.owner == Self());
    Require(Umtx(&first, UMTX_OP_MUTEX_UNLOCK, 0) == 0 && first.owner == 0);

    Require(FailsWith(Umtx(&second, UMTX_OP_MUTEX_TRYLOCK, 0), GUEST_EOWNERDEAD) && second.owner == (CONTESTED | Self()));
    second.flags |= NONCONSISTENT;
    Require(Umtx(&second, UMTX_OP_MUTEX_UNLOCK, 0) == 0 && second.owner == RB_NOTRECOV);
    Require(FailsWith(Umtx(&second, UMTX_OP_MUTEX_LOCK, 0), GUEST_ENOTRECOVERABLE) && second.owner == RB_NOTRECOV);
    Require(FailsWith(Umtx(&second, UMTX_OP_MUTEX_TRYLOCK, 0), GUEST_ENOTRECOVERABLE) && second.owner == RB_NOTRECOV);
    Require(Umtx(&second, UMTX_OP_MUTEX_WAIT, 0) == 0 && second.owner == RB_NOTRECOV);
    Require(FailsWith(Umtx(&second, UMTX_OP_MUTEX_UNLOCK, 0), GUEST_EPERM) && second.owner == RB_NOTRECOV);
    Require(Umtx(&second, UMTX_OP_MUTEX_WAKE, 0) == 0 && second.owner == RB_NOTRECOV);

    Require(FailsWith(Umtx(&inactive, UMTX_OP_MUTEX_LOCK, 0), GUEST_EOWNERDEAD) && inactive.owner == (CONTESTED | Self()));
    Require(Umtx(&inactive, UMTX_OP_MUTEX_UNLOCK, 0) == 0 && inactive.owner == 0);
}

static void RobustPriorityInheritingMutexOfAnExitedOwnerIsRecoverable() {
    Umutex first;
    first.flags = ROBUST | PRIO_INHERIT;
    Umutex second;
    second.flags = ROBUST | PRIO_INHERIT;
    Umutex third;
    third.flags = ROBUST | PRIO_INHERIT;
    RobustOwner owner;
    owner.linked[0] = &first;
    owner.linked[1] = &third;
    owner.inactive = &second;
    RunRobustOwner(owner);
    Require(owner.id != Self());
    Require(first.owner == RB_OWNERDEAD && second.owner == RB_OWNERDEAD && third.owner == RB_OWNERDEAD);

    Require(FailsWith(Umtx(&first, UMTX_OP_MUTEX_WAIT, 0), GUEST_EOWNERDEAD) && first.owner == (CONTESTED | Self()));
    Require(Umtx(&first, UMTX_OP_MUTEX_UNLOCK, 0) == 0 && first.owner == 0);
    Require(Umtx(&first, UMTX_OP_MUTEX_TRYLOCK, 0) == 0 && first.owner == Self());
    Require(Umtx(&first, UMTX_OP_MUTEX_UNLOCK, 0) == 0 && first.owner == 0);

    Require(FailsWith(Umtx(&third, UMTX_OP_MUTEX_LOCK, 0), GUEST_EOWNERDEAD) && third.owner == (CONTESTED | Self()));
    Require(Umtx(&third, UMTX_OP_MUTEX_UNLOCK, 0) == 0 && third.owner == 0);

    Require(FailsWith(Umtx(&second, UMTX_OP_MUTEX_TRYLOCK, 0), GUEST_EOWNERDEAD) && second.owner == (CONTESTED | Self()));
    second.flags |= NONCONSISTENT;
    Require(Umtx(&second, UMTX_OP_MUTEX_UNLOCK, 0) == 0 && second.owner == RB_NOTRECOV);
    Require(FailsWith(Umtx(&second, UMTX_OP_MUTEX_LOCK, 0), GUEST_ENOTRECOVERABLE) && second.owner == RB_NOTRECOV);
    Require(FailsWith(Umtx(&second, UMTX_OP_MUTEX_TRYLOCK, 0), GUEST_ENOTRECOVERABLE) && second.owner == RB_NOTRECOV);
    Require(FailsWith(Umtx(&second, UMTX_OP_MUTEX_WAIT, 0), GUEST_ENOTRECOVERABLE) && second.owner == RB_NOTRECOV);
    Require(FailsWith(Umtx(&second, UMTX_OP_MUTEX_UNLOCK, 0), GUEST_EPERM) && second.owner == RB_NOTRECOV);
    Require(Umtx(&second, UMTX_OP_MUTEX_WAKE, 0) == 0 && second.owner == RB_NOTRECOV);
}

static void RobustMutexWaiterGetsOwnerDeadWhenTheOwnerExits() {
    Umutex mutex;
    mutex.flags = ROBUST;
    RobustOwner owner;
    owner.linked[0] = &mutex;
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, LockRobustMutexesAndExit, &owner, "robust-owner") == SCE_OK);
    AwaitCount(owner.state, 1);
    std::atomic<int> state{0};
    std::uint32_t waiterId = 0;
    std::thread waiter([&] {
        waiterId = Self();
        state.store(1);
        KernelTimespec failsafe = FailsafeTimeout();
        Require(FailsWith(Umtx(&mutex, UMTX_OP_MUTEX_LOCK, 0, SizeOf(sizeof(failsafe)), &failsafe), GUEST_EOWNERDEAD));
        state.store(2);
    });
    AwaitCount(state, 1);
    std::this_thread::sleep_for(SETTLE);
    Require(state.load() == 1 && std::atomic_ref<std::uint32_t>(mutex.owner).load() == (CONTESTED | owner.id));
    owner.state.store(2);
    void* result = nullptr;
    Require(scePthreadJoin(thread, &result) == SCE_OK);
    AwaitCount(state, 2);
    waiter.join();
    Require(mutex.owner == (CONTESTED | waiterId));
}

static void MutexWakeReleasesAWaiterOnAnOwnerDeadMutex() {
    Umutex mutex;
    mutex.flags = ROBUST;
    mutex.owner = 123456;
    std::atomic<int> state{0};
    std::thread waiter([&] {
        state.store(1);
        KernelTimespec failsafe = FailsafeTimeout();
        Require(FailsWith(Umtx(&mutex, UMTX_OP_MUTEX_LOCK, 0, SizeOf(sizeof(failsafe)), &failsafe), GUEST_EOWNERDEAD));
        state.store(2);
    });
    AwaitCount(state, 1);
    std::this_thread::sleep_for(SETTLE);
    Require(state.load() == 1 && std::atomic_ref<std::uint32_t>(mutex.owner).load() == (CONTESTED | 123456));
    std::atomic_ref<std::uint32_t>(mutex.owner).store(RB_OWNERDEAD);
    Require(Umtx(&mutex, UMTX_OP_MUTEX_WAKE, 0) == 0);
    AwaitCount(state, 2);
    waiter.join();
}

static void MutexWake2ReleasesAWaiterOnAnUnrecoverableOwner(std::uint32_t unlockedOwner, int error) {
    Umutex mutex;
    mutex.flags = ROBUST;
    mutex.owner = 123456;
    std::atomic<int> state{0};
    std::thread waiter([&] {
        state.store(1);
        KernelTimespec failsafe = FailsafeTimeout();
        Require(FailsWith(Umtx(&mutex, UMTX_OP_MUTEX_LOCK, 0, SizeOf(sizeof(failsafe)), &failsafe), error));
        state.store(2);
    });
    AwaitCount(state, 1);
    std::this_thread::sleep_for(SETTLE);
    Require(state.load() == 1 && std::atomic_ref<std::uint32_t>(mutex.owner).load() == (CONTESTED | 123456));
    std::atomic_ref<std::uint32_t>(mutex.owner).store(unlockedOwner);
    Require(Umtx(&mutex, UMTX_OP_MUTEX_WAKE2, ROBUST) == 0);
    AwaitCount(state, 2);
    waiter.join();
}

static void ExitDoesNotReleaseANonRobustMutex() {
    Umutex plain;
    Umutex robust;
    robust.flags = ROBUST;
    RobustOwner owner;
    owner.linked[0] = &robust;
    owner.linked[1] = &plain;
    RunRobustOwner(owner);
    Require(plain.owner == owner.id && robust.owner == owner.id);
    Require(FailsWith(Umtx(&plain, UMTX_OP_MUTEX_TRYLOCK, 0), GUEST_EBUSY) && plain.owner == owner.id);
    Require(FailsWith(Umtx(&robust, UMTX_OP_MUTEX_TRYLOCK, 0), GUEST_EBUSY));
}

struct MisalignedRobustOwner {
    Umutex robust;
    alignas(8) unsigned char bytes[sizeof(Umutex) + 1]{};
    std::uintptr_t listHead = 0;
    std::uintptr_t privateListHead = 0;
    std::uintptr_t inactiveMutex = 0;
    std::uint32_t id = 0;
};

static void* APS5_VABI ExitWithAMisalignedRobustEntry(void* opaque) {
    auto& owner = *static_cast<MisalignedRobustOwner*>(opaque);
    RobustListsParams params{reinterpret_cast<std::uintptr_t>(&owner.listHead), reinterpret_cast<std::uintptr_t>(&owner.privateListHead), reinterpret_cast<std::uintptr_t>(&owner.inactiveMutex)};
    Require(Umtx(nullptr, UMTX_OP_ROBUST_LISTS, sizeof(params), &params) == 0);
    Require(Umtx(&owner.robust, UMTX_OP_MUTEX_LOCK, 0) == 0);
    owner.id = Self();
    Umutex odd;
    odd.owner = owner.id;
    odd.flags = ROBUST;
    std::memcpy(owner.bytes + 1, &odd, sizeof(odd));
    owner.robust.robustLink = reinterpret_cast<std::uintptr_t>(owner.bytes + 1);
    owner.listHead = reinterpret_cast<std::uintptr_t>(&owner.robust);
    return nullptr;
}

static void ExitStopsAtAMisalignedRobustEntry() {
    MisalignedRobustOwner owner;
    owner.robust.flags = ROBUST;
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, ExitWithAMisalignedRobustEntry, &owner, "robust-misaligned") == SCE_OK);
    void* result = nullptr;
    Require(scePthreadJoin(thread, &result) == SCE_OK);
    Require(owner.robust.owner == RB_OWNERDEAD);
    Umutex odd;
    std::memcpy(&odd, owner.bytes + 1, sizeof(odd));
    Require(odd.owner == owner.id && odd.flags == ROBUST);
}

int main() {
    ReturnsWhenTheValueDiffers();
    WaitComparesALongAndWaitUintAnInt();
    TimesOutWhileTheValueMatches();
    RejectsAnInvalidTimeout();
    WakeReleasesAWaiterWithoutAValueChange();
    WakeHonoursTheCountAndTheAddress();
    WakeWithoutWaitersSucceeds();
    NwakeWakesEveryWaiterOnEachListedAddress();
    NwakeReadsOnlyTheCountedEntries();
    NwakeRejectsAnUnreadableAddressArray();
    NwakeLeavesAWaiterAsleepWhenTheFirstBatchIsUnreadable();
    NwakeWakesTheEarlierBatchesBeforeAnUnreadableOne();
    NwakeWalksEveryBatchOfAReadableArray();
    SetCeilingRejectsAnUnreadableMutex();
    SemWaitReturnsAtOnceWhileTheCountIsNonzero();
    SemWaitTimesOutWhileTheCountIsZero();
    SemWakeReleasesTheWaiterAndClearsTheFlag();
    SemWakeWithoutWaitersSucceeds();
    Sem2WaitReturnsAtOnceWhileTheCountIsNonzero();
    Sem2WaitSetsTheWaitersBitAndTimesOut();
    Sem2WakeReleasesOneWaiterAndClearsTheBitAfterTheLast();
    SemRejectsABadPointer();
    Sem2RejectsABadPointer();
    RejectsBadObjectsAndOperations();
    MutexOwnershipFollowsTheConsole();
    PriorityProtectedUnlockChecksTheProtocolThenTheOwner();
    PriorityInheritingMutexWaitTakesTheMutexWithoutBlocking();
    MutexLockWaitsForTheOwnerToUnlock();
    MutexWake2LeavesAnUnwaitedMutexAlone();
    MutexWake2RepairsTheContestedBitAndWakesOneWaiter(0);
    MutexWake2RepairsTheContestedBitAndWakesOneWaiter(ROBUST);
    MutexLockAndWaitDoNotLoseAWakeupToAUserlandUnlock();
    ConditionWaitReleasesTheMutexAndWakes();
    RwlockStateFollowsTheConsole();
    RwlockUnlockWakesTheBlockedWriter();
    RwlockPreferReaderWakesWriterWhenReaderBitIsStale();
    RwlockReaderPreferenceFollowsTheConsole();
    RwlockWriterTimeoutWakesTheReadersItBlocked();
    RwlockDoesNotLoseAWakeupUnderContention();
    ConditionWaitRejectsPriorityProtectedMutexesWithoutLeakingAWaiter();
    ShmTakesExactlyOneOperation();
    ShmSharesAPageBetweenDescriptorsOfOneKey();
    ShmDestroyLeavesAReusedDescriptorOpen();
    RobustListsRejectsAnOversizedParameterBlock();
    RobustMutexOfAnExitedOwnerIsRecoverable();
    RobustPriorityInheritingMutexOfAnExitedOwnerIsRecoverable();
    RobustMutexWaiterGetsOwnerDeadWhenTheOwnerExits();
    MutexWakeReleasesAWaiterOnAnOwnerDeadMutex();
    MutexWake2ReleasesAWaiterOnAnUnrecoverableOwner(RB_OWNERDEAD, GUEST_EOWNERDEAD);
    MutexWake2ReleasesAWaiterOnAnUnrecoverableOwner(RB_NOTRECOV, GUEST_ENOTRECOVERABLE);
    ExitDoesNotReleaseANonRobustMutex();
    ExitStopsAtAMisalignedRobustEntry();
}
