#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/Pthread/include/Rwlock.hpp"
#include "SceTypes.hpp"
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

using TimedLock = int (APS5_VABI *)(PthreadRwlock*, const KernelTimespec*);

static constexpr int SCE_OK = 0;
static constexpr int GUEST_EPERM = 1;
static constexpr int GUEST_EDEADLK = 11;
static constexpr int GUEST_EBUSY = 16;
static constexpr int GUEST_EFAULT = 14;
static constexpr int GUEST_EINVAL = 22;
static constexpr int GUEST_EAGAIN = 35;
static constexpr int GUEST_ETIMEDOUT = 60;
static constexpr int GUEST_REALTIME_CLOCK = 0;
static constexpr int PROCESS_PRIVATE = 0;
static constexpr std::int64_t NANOS_PER_SECOND = 1000000000;

static void Require(bool value) { if (!value) std::abort(); }

static const PthreadRwlock DestroyedRwlock = reinterpret_cast<PthreadRwlock>(std::uintptr_t{1});

static KernelTimespec After(std::int64_t millis) {
    KernelTimespec now{};
    Require(clock_gettime_nid_postfix(GUEST_REALTIME_CLOCK, &now) == 0);
    const std::int64_t nanos = now.tv_sec * NANOS_PER_SECOND + now.tv_nsec + millis * 1000000;
    return {nanos / NANOS_PER_SECOND, nanos % NANOS_PER_SECOND};
}

struct Holder {
    PthreadRwlock* rwlock;
    bool write;
    std::atomic<bool> held{false};
    std::atomic<bool> release{false};
    Pthread thread = nullptr;
};

static void* APS5_VABI Hold(void* arg) {
    auto& holder = *static_cast<Holder*>(arg);
    Require((holder.write ? pthread_rwlock_wrlock_nid_postfix(holder.rwlock) : pthread_rwlock_rdlock_nid_postfix(holder.rwlock)) == 0);
    holder.held.store(true);
    while (!holder.release.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    Require(pthread_rwlock_unlock_nid_postfix(holder.rwlock) == 0);
    return nullptr;
}

static void Start(Holder& holder) {
    Require(scePthreadCreate(&holder.thread, nullptr, Hold, &holder, nullptr) == SCE_OK);
    while (!holder.held.load()) std::this_thread::yield();
}

static void ExpectTimeout(TimedLock lock, PthreadRwlock* rwlock) {
    const KernelTimespec deadline = After(20);
    const auto start = std::chrono::steady_clock::now();
    Require(lock(rwlock, &deadline) == GUEST_ETIMEDOUT);
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(15));
    const KernelTimespec past = After(-1000);
    Require(lock(rwlock, &past) == GUEST_ETIMEDOUT);
    const KernelTimespec invalid{deadline.tv_sec, NANOS_PER_SECOND};
    Require(lock(rwlock, &invalid) == GUEST_EINVAL);
    const KernelTimespec negative{deadline.tv_sec, -1};
    Require(lock(rwlock, &negative) == GUEST_EINVAL);
}

struct FirstLockRace {
    PthreadRwlock rwlock = nullptr;
    std::atomic<int> ready{0};
    std::atomic<int> inside{0};
    std::atomic<int> overlaps{0};
};

static void* APS5_VABI FirstWrlock(void* arg) {
    auto& race = *static_cast<FirstLockRace*>(arg);
    race.ready.fetch_add(1);
    while (race.ready.load() < 2) {}
    Require(pthread_rwlock_wrlock_nid_postfix(&race.rwlock) == 0);
    if (race.inside.fetch_add(1) != 0) race.overlaps.fetch_add(1);
    for (int spin = 0; spin < 2000; ++spin) std::atomic_signal_fence(std::memory_order_seq_cst);
    race.inside.fetch_sub(1);
    Require(pthread_rwlock_unlock_nid_postfix(&race.rwlock) == 0);
    return nullptr;
}

static void CheckConcurrentFirstWrlockExcludes() {
    int overlaps = 0;
    for (int round = 0; round < 500; ++round) {
        FirstLockRace race;
        Pthread first = nullptr;
        Pthread second = nullptr;
        Require(scePthreadCreate(&first, nullptr, FirstWrlock, &race, nullptr) == SCE_OK);
        Require(scePthreadCreate(&second, nullptr, FirstWrlock, &race, nullptr) == SCE_OK);
        Require(scePthreadJoin(first, nullptr) == SCE_OK);
        Require(scePthreadJoin(second, nullptr) == SCE_OK);
        overlaps += race.overlaps.load();
        Require(pthread_rwlock_destroy_nid_postfix(&race.rwlock) == 0);
    }
    Require(overlaps == 0);
}

struct HandoffState {
    PthreadRwlock rwlock = nullptr;
    std::atomic<bool> firstHeld{false};
    std::atomic<bool> firstRelease{false};
    std::atomic<bool> secondAcquired{false};
    std::atomic<bool> secondRelease{false};
    Pthread firstThread = nullptr;
    Pthread secondThread = nullptr;
};

static void* APS5_VABI HandoffFirst(void* arg) {
    auto& state = *static_cast<HandoffState*>(arg);
    Require(pthread_rwlock_wrlock_nid_postfix(&state.rwlock) == 0);
    state.firstHeld.store(true);
    while (!state.firstRelease.load()) std::this_thread::yield();
    Require(pthread_rwlock_unlock_nid_postfix(&state.rwlock) == 0);
    return nullptr;
}

static void* APS5_VABI HandoffSecond(void* arg) {
    auto& state = *static_cast<HandoffState*>(arg);
    while (!state.firstHeld.load()) std::this_thread::yield();
    Require(pthread_rwlock_wrlock_nid_postfix(&state.rwlock) == 0);
    state.secondAcquired.store(true);
    while (!state.secondRelease.load()) std::this_thread::yield();
    Require(pthread_rwlock_unlock_nid_postfix(&state.rwlock) == 0);
    return nullptr;
}

static void CheckWriterHandoff() {
    HandoffState state;
    Require(scePthreadCreate(&state.firstThread, nullptr, HandoffFirst, &state, nullptr) == SCE_OK);
    Require(scePthreadCreate(&state.secondThread, nullptr, HandoffSecond, &state, nullptr) == SCE_OK);
    while (!state.firstHeld.load()) std::this_thread::yield();
    Require(state.rwlock != nullptr);
    state.firstRelease.store(true);
    Require(scePthreadJoin(state.firstThread, nullptr) == SCE_OK);
    while (!state.secondAcquired.load()) std::this_thread::yield();
    Require(state.rwlock != nullptr);
    state.secondRelease.store(true);
    Require(scePthreadJoin(state.secondThread, nullptr) == SCE_OK);
    Require(pthread_rwlock_destroy_nid_postfix(&state.rwlock) == 0);
    Require(state.rwlock == DestroyedRwlock);
}

static void CheckDestroyLifecycle() {
    PthreadRwlock held = nullptr;
    Require(scePthreadRwlockInit(&held, nullptr, nullptr) == SCE_OK);
    Require(scePthreadRwlockWrlock(&held) == SCE_OK);
    Require(scePthreadRwlockDestroy(&held) == SCE_OK);
    Require(held == DestroyedRwlock);
    Require(scePthreadRwlockUnlock(&held) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadRwlockRdlock(&held) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadRwlockWrlock(&held) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadRwlockTryrdlock(&held) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadRwlockTrywrlock(&held) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadRwlockDestroy(&held) == SCE_KERNEL_ERROR_EINVAL);
    Require(pthread_rwlock_rdlock_nid_postfix(&held) == GUEST_EINVAL);
    Require(held == DestroyedRwlock);
    Require(scePthreadRwlockInit(&held, nullptr, nullptr) == SCE_OK);
    Require(held != nullptr && held != DestroyedRwlock);
    Require(scePthreadRwlockRdlock(&held) == SCE_OK);
    Require(scePthreadRwlockRdlock(&held) == SCE_OK);
    Require(scePthreadRwlockDestroy(&held) == SCE_OK);
    Require(held == DestroyedRwlock);

    PthreadRwlock zero = nullptr;
    Require(scePthreadRwlockDestroy(&zero) == SCE_OK);
    Require(zero == nullptr);
    Require(scePthreadRwlockRdlock(&zero) == SCE_OK);
    Require(zero != nullptr && zero != DestroyedRwlock);
    Require(scePthreadRwlockUnlock(&zero) == SCE_OK);
    Require(scePthreadRwlockDestroy(&zero) == SCE_OK);
    Require(zero == DestroyedRwlock);
}

static void CheckFailedLockAttempts() {
    PthreadRwlock rwlock = nullptr;
    Require(pthread_rwlock_wrlock_nid_postfix(&rwlock) == 0);
    const KernelTimespec timeout = After(10);
    Require(pthread_rwlock_timedrdlock_nid_postfix(&rwlock, &timeout) == GUEST_ETIMEDOUT);
    Require(pthread_rwlock_tryrdlock_nid_postfix(&rwlock) == GUEST_EBUSY);
    Require(pthread_rwlock_unlock_nid_postfix(&rwlock) == 0);
    Require(pthread_rwlock_destroy_nid_postfix(&rwlock) == 0);
    Require(rwlock == DestroyedRwlock);
    rwlock = nullptr;

    Holder reader{&rwlock, false};
    Start(reader);
    const KernelTimespec past = After(-1000);
    Require(pthread_rwlock_timedwrlock_nid_postfix(&rwlock, &past) == GUEST_ETIMEDOUT);
    Require(pthread_rwlock_trywrlock_nid_postfix(&rwlock) == GUEST_EBUSY);
    reader.release.store(true);
    Require(scePthreadJoin(reader.thread, nullptr) == SCE_OK);
    Require(pthread_rwlock_destroy_nid_postfix(&rwlock) == 0);
    Require(rwlock == DestroyedRwlock);
}

static void CheckDeadlinesBeyondTheClockRange() {
    PthreadRwlock rwlock = nullptr;
    Holder reader{&rwlock, false};
    Start(reader);
    const KernelTimespec farPast{INT64_MIN, 0};
    Require(pthread_rwlock_timedwrlock_nid_postfix(&rwlock, &farPast) == GUEST_ETIMEDOUT);
    reader.release.store(true);
    const KernelTimespec farFuture{INT64_MAX, 0};
    Require(pthread_rwlock_timedwrlock_nid_postfix(&rwlock, &farFuture) == 0);
    Require(pthread_rwlock_unlock_nid_postfix(&rwlock) == 0);
    Require(scePthreadJoin(reader.thread, nullptr) == SCE_OK);
    Require(pthread_rwlock_destroy_nid_postfix(&rwlock) == 0);
}

struct WaitingWriter {
    PthreadRwlock* rwlock;
    std::atomic<bool> started{false};
    std::atomic<bool> acquired{false};
    Pthread thread = nullptr;
};

static void* APS5_VABI WriteOnceStarted(void* arg) {
    auto& writer = *static_cast<WaitingWriter*>(arg);
    writer.started.store(true);
    Require(pthread_rwlock_wrlock_nid_postfix(writer.rwlock) == 0);
    writer.acquired.store(true);
    Require(pthread_rwlock_unlock_nid_postfix(writer.rwlock) == 0);
    return nullptr;
}

static void StartWaitingWriter(WaitingWriter& writer) {
    Require(scePthreadCreate(&writer.thread, nullptr, WriteOnceStarted, &writer, nullptr) == SCE_OK);
    while (!writer.started.load()) std::this_thread::yield();
}

static int TryReadUntilRefused(PthreadRwlock* rwlock) {
    for (int attempt = 0; attempt < 2000; ++attempt) {
        const int result = pthread_rwlock_tryrdlock_nid_postfix(rwlock);
        if (result != 0) return result;
        Require(pthread_rwlock_unlock_nid_postfix(rwlock) == 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return 0;
}

struct RefusalProbe {
    PthreadRwlock* rwlock;
    std::atomic<int> result{-1};
};

static void* APS5_VABI ProbeRefusal(void* arg) {
    auto& probe = *static_cast<RefusalProbe*>(arg);
    probe.result.store(TryReadUntilRefused(probe.rwlock));
    return nullptr;
}

static void CheckWaitingWriterHoldsBackNewReaders() {
    PthreadRwlock rwlock = nullptr;
    Holder reader{&rwlock, false};
    Start(reader);
    WaitingWriter writer{&rwlock};
    StartWaitingWriter(writer);
    Require(TryReadUntilRefused(&rwlock) == GUEST_EBUSY);
    const KernelTimespec soon = After(20);
    Require(pthread_rwlock_timedrdlock_nid_postfix(&rwlock, &soon) == GUEST_ETIMEDOUT);
    Require(!writer.acquired.load());
    reader.release.store(true);
    Require(scePthreadJoin(reader.thread, nullptr) == SCE_OK);
    Require(scePthreadJoin(writer.thread, nullptr) == SCE_OK);
    Require(writer.acquired.load());
    Require(pthread_rwlock_destroy_nid_postfix(&rwlock) == 0);

    PthreadRwlock recursive = nullptr;
    Require(pthread_rwlock_rdlock_nid_postfix(&recursive) == 0);
    WaitingWriter queued{&recursive};
    StartWaitingWriter(queued);
    RefusalProbe probe{&recursive};
    Pthread prober = nullptr;
    Require(scePthreadCreate(&prober, nullptr, ProbeRefusal, &probe, nullptr) == SCE_OK);
    Require(scePthreadJoin(prober, nullptr) == SCE_OK);
    Require(probe.result.load() == GUEST_EBUSY);
    Require(pthread_rwlock_rdlock_nid_postfix(&recursive) == 0);
    Require(pthread_rwlock_unlock_nid_postfix(&recursive) == 0);
    Require(!queued.acquired.load());
    Require(pthread_rwlock_unlock_nid_postfix(&recursive) == 0);
    Require(scePthreadJoin(queued.thread, nullptr) == SCE_OK);
    Require(queued.acquired.load());
    Require(pthread_rwlock_destroy_nid_postfix(&recursive) == 0);
}

using RelativeLock = int (APS5_VABI *)(PthreadRwlock*, KernelUseconds);

static void ExpectRelativeTimeout(RelativeLock lock, PthreadRwlock* rwlock) {
    const auto start = std::chrono::steady_clock::now();
    Require(lock(rwlock, 20000) == GUEST_ETIMEDOUT);
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(15));
    Require(lock(rwlock, 0) == GUEST_ETIMEDOUT);
}

static void CheckRelativeTimeouts() {
    PthreadRwlock fresh[2] = {};
    Require(pthread_rwlock_reltimedrdlock_np_nid_postfix(&fresh[0], 0) == 0);
    Require(pthread_rwlock_reltimedwrlock_np_nid_postfix(&fresh[1], 0) == 0);
    for (auto& lock : fresh) {
        Require(lock != nullptr && lock != DestroyedRwlock);
        Require(pthread_rwlock_unlock_nid_postfix(&lock) == 0);
        Require(pthread_rwlock_destroy_nid_postfix(&lock) == 0);
        Require(pthread_rwlock_reltimedrdlock_np_nid_postfix(&lock, 0) == GUEST_EINVAL);
        Require(pthread_rwlock_reltimedwrlock_np_nid_postfix(&lock, 0) == GUEST_EINVAL);
    }

    PthreadRwlock rwlock = nullptr;
    Require(pthread_rwlock_reltimedwrlock_np_nid_postfix(&rwlock, 5000000) == 0);
    Require(pthread_rwlock_unlock_nid_postfix(&rwlock) == 0);

    Holder reader{&rwlock, false};
    Start(reader);
    Require(pthread_rwlock_reltimedrdlock_np_nid_postfix(&rwlock, 0) == 0);
    Require(pthread_rwlock_unlock_nid_postfix(&rwlock) == 0);
    ExpectRelativeTimeout(pthread_rwlock_reltimedwrlock_np_nid_postfix, &rwlock);
    reader.release.store(true);
    Require(pthread_rwlock_reltimedwrlock_np_nid_postfix(&rwlock, 5000000) == 0);
    Require(scePthreadJoin(reader.thread, nullptr) == SCE_OK);
    Require(pthread_rwlock_unlock_nid_postfix(&rwlock) == 0);

    Holder writer{&rwlock, true};
    Start(writer);
    ExpectRelativeTimeout(pthread_rwlock_reltimedrdlock_np_nid_postfix, &rwlock);
    ExpectRelativeTimeout(pthread_rwlock_reltimedwrlock_np_nid_postfix, &rwlock);
    writer.release.store(true);
    Require(pthread_rwlock_reltimedrdlock_np_nid_postfix(&rwlock, 5000000) == 0);
    Require(scePthreadJoin(writer.thread, nullptr) == SCE_OK);
    Require(pthread_rwlock_unlock_nid_postfix(&rwlock) == 0);
    Require(pthread_rwlock_destroy_nid_postfix(&rwlock) == 0);
}

template <typename Call>
static bool Throws(Call call) {
    try {
        call();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

static void CheckAttrProcessSharing() {
    PthreadRwlockattr attr = nullptr;
    Require(pthread_rwlockattr_init_nid_postfix(&attr) == 0);
    int pshared = -1;
    Require(pthread_rwlockattr_getpshared_nid_postfix(&attr, &pshared) == 0 && pshared == PROCESS_PRIVATE);
    for (const int invalid : {1, 2, -1}) {
        Require(pthread_rwlockattr_setpshared_nid_postfix(&attr, invalid) == GUEST_EINVAL);
        pshared = -1;
        Require(pthread_rwlockattr_getpshared_nid_postfix(&attr, &pshared) == 0 && pshared == PROCESS_PRIVATE);
    }
    Require(pthread_rwlockattr_setpshared_nid_postfix(&attr, PROCESS_PRIVATE) == 0);
    pshared = -1;
    Require(pthread_rwlockattr_getpshared_nid_postfix(&attr, &pshared) == 0 && pshared == PROCESS_PRIVATE);
    Require(pthread_rwlockattr_getpshared_nid_postfix(&attr, nullptr) == GUEST_EFAULT);

    PthreadRwlockattr unset = nullptr;
    for (const int invalid : {1, 2, -1}) {
        Require(pthread_rwlockattr_setpshared_nid_postfix(nullptr, invalid) == GUEST_EINVAL);
        Require(pthread_rwlockattr_setpshared_nid_postfix(&unset, invalid) == GUEST_EINVAL);
    }
    Require(Throws([&] { pthread_rwlockattr_setpshared_nid_postfix(nullptr, PROCESS_PRIVATE); }));
    Require(Throws([&] { pthread_rwlockattr_setpshared_nid_postfix(&unset, PROCESS_PRIVATE); }));
    Require(Throws([&] { pthread_rwlockattr_getpshared_nid_postfix(nullptr, &pshared); }));
    Require(Throws([&] { pthread_rwlockattr_getpshared_nid_postfix(&unset, &pshared); }));
    Require(pthread_rwlockattr_destroy_nid_postfix(&attr) == 0);
    Require(attr != nullptr);
    pshared = -1;
    Require(pthread_rwlockattr_getpshared_nid_postfix(&attr, &pshared) == 0 && pshared == PROCESS_PRIVATE);
    Require(pthread_rwlockattr_setpshared_nid_postfix(&attr, PROCESS_PRIVATE) == 0);
    Require(Throws([&] { scePthreadRwlockattrDestroy(&attr); }));
}

static void CheckAttrSettype() {
    PthreadRwlockattr attr = nullptr;
    Require(pthread_rwlockattr_init_nid_postfix(&attr) == 0);
    for (const int type : {1, 2}) {
        Require(scePthreadRwlockattrSettype(&attr, type) == SCE_OK);
        PthreadRwlock rwlock = nullptr;
        Require(pthread_rwlock_init_nid_postfix(&rwlock, &attr) == 0);
        Require(pthread_rwlock_wrlock_nid_postfix(&rwlock) == 0 && pthread_rwlock_unlock_nid_postfix(&rwlock) == 0);
        Require(pthread_rwlock_destroy_nid_postfix(&rwlock) == 0);
    }
    for (const int type : {0, 3, -1, static_cast<int>(0x80000000u)}) Require(scePthreadRwlockattrSettype(&attr, type) == SCE_KERNEL_ERROR_EINVAL);
    Require(pthread_rwlockattr_destroy_nid_postfix(&attr) == 0);
    for (const int type : {1, 2}) Require(scePthreadRwlockattrSettype(&attr, type) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadRwlockattrSettype(nullptr, 1) == SCE_KERNEL_ERROR_EINVAL);
}

static void CheckAttrType() {
    PthreadRwlockattr attr = nullptr;
    Require(pthread_rwlockattr_init_nid_postfix(&attr) == 0);
    int type = -1;
    Require(pthread_rwlockattr_gettype_np_nid_postfix(&attr, &type) == 0 && type == 0);
    Require(scePthreadRwlockattrGettype(&attr, &type) == SCE_OK && type == 0);
    for (const int set : {1, 2}) {
        Require(scePthreadRwlockattrSettype(&attr, set) == SCE_OK);
        Require(pthread_rwlockattr_gettype_np_nid_postfix(&attr, &type) == 0 && type == set);
        Require(scePthreadRwlockattrGettype(&attr, &type) == SCE_OK && type == set);
    }
    Require(pthread_rwlockattr_gettype_np_nid_postfix(&attr, nullptr) == GUEST_EFAULT);
    int pshared = -1;
    Require(scePthreadRwlockattrGetpshared(&attr, &pshared) == SCE_OK && pshared == PROCESS_PRIVATE);
    Require(scePthreadRwlockattrSetpshared(&attr, 1) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadRwlockattrSetpshared(&attr, PROCESS_PRIVATE) == SCE_OK);
    Require(pthread_rwlockattr_destroy_nid_postfix(&attr) == 0);
    type = -1;
    Require(Throws([&] { pthread_rwlockattr_gettype_np_nid_postfix(&attr, &type); }) && type == -1);
    Require(Throws([&] { scePthreadRwlockattrGettype(&attr, &type); }) && type == -1);
    PthreadRwlockattr unset = nullptr;
    Require(Throws([&] { pthread_rwlockattr_gettype_np_nid_postfix(nullptr, &type); }));
    Require(Throws([&] { pthread_rwlockattr_gettype_np_nid_postfix(&unset, &type); }));
    Require(Throws([&] { scePthreadRwlockattrGettype(&unset, &type); }));
}

static void CheckSceAttrLifecycle() {
    PthreadRwlockattr attr = nullptr;
    Require(scePthreadRwlockattrInit(&attr) == SCE_OK && attr != nullptr);
    PthreadRwlock lock = nullptr;
    Require(scePthreadRwlockInit(&lock, &attr, "sce attr") == SCE_OK && lock != nullptr);
    Require(pthread_rwlock_wrlock_nid_postfix(&lock) == 0);
    Require(pthread_rwlock_tryrdlock_nid_postfix(&lock) == GUEST_EBUSY);
    Require(pthread_rwlock_unlock_nid_postfix(&lock) == 0);
    Require(pthread_rwlock_destroy_nid_postfix(&lock) == 0);
    Require(scePthreadRwlockattrDestroy(&attr) == SCE_OK && attr == nullptr);
    const auto throws = [](auto&& call) {
        try {
            call();
        } catch (const std::runtime_error&) {
            return true;
        }
        return false;
    };
    Require(throws([&] { scePthreadRwlockattrDestroy(&attr); }));
    Require(throws([] { scePthreadRwlockattrDestroy(nullptr); }));
    Require(throws([] { scePthreadRwlockattrInit(nullptr); }));
}

class GuardPage {
public:
    GuardPage() {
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

    ~GuardPage() {
#ifdef _WIN32
        VirtualFree(memory, 0, MEM_RELEASE);
#else
        munmap(memory, 2 * page);
#endif
    }

    GuardPage(const GuardPage&) = delete;
    GuardPage& operator=(const GuardPage&) = delete;

    void* Unreadable() const { return memory + page; }

private:
    char* memory = nullptr;
    std::size_t page = 0;
};

static void CheckBadPointers() {
    GuardPage guard;
    void* const bad[] = {reinterpret_cast<void*>(0x10), guard.Unreadable()};
    for (void* pointer : bad) {
        auto* attrs = static_cast<PthreadRwlockattr*>(pointer);
        int value = -1;
        Require(pthread_rwlockattr_getpshared_nid_postfix(attrs, &value) == GUEST_EFAULT && value == -1);
        Require(pthread_rwlockattr_setpshared_nid_postfix(attrs, PROCESS_PRIVATE) == GUEST_EFAULT);
        Require(pthread_rwlockattr_gettype_np_nid_postfix(attrs, &value) == GUEST_EFAULT && value == -1);
        Require(pthread_rwlockattr_settype_np_nid_postfix(attrs, 1) == GUEST_EFAULT);
        Require(scePthreadRwlockattrSettype(attrs, 1) == SCE_KERNEL_ERROR_EFAULT);
        Require(scePthreadRwlockattrGettype(attrs, &value) == SCE_KERNEL_ERROR_EFAULT && value == -1);
        Require(scePthreadRwlockattrSetpshared(attrs, PROCESS_PRIVATE) == SCE_KERNEL_ERROR_EFAULT);
        Require(scePthreadRwlockattrGetpshared(attrs, &value) == SCE_KERNEL_ERROR_EFAULT && value == -1);
        Require(scePthreadRwlockattrDestroy(attrs) == SCE_KERNEL_ERROR_EFAULT);
        Require(pthread_rwlockattr_destroy_nid_postfix(attrs) == GUEST_EFAULT);
        Require(scePthreadRwlockattrInit(attrs) == SCE_KERNEL_ERROR_EFAULT);
        Require(scePthreadRwlockInit(static_cast<PthreadRwlock*>(pointer), nullptr, nullptr) == SCE_KERNEL_ERROR_EFAULT);
        Require(pthread_rwlockattr_init_nid_postfix(attrs) == GUEST_EFAULT);
    }
    void* const badOut[] = {nullptr, reinterpret_cast<void*>(0x10), guard.Unreadable()};
    PthreadRwlockattr attr = nullptr;
    Require(pthread_rwlockattr_init_nid_postfix(&attr) == 0);
    Require(scePthreadRwlockattrSettype(nullptr, 1) == SCE_KERNEL_ERROR_EINVAL);
    for (void* pointer : badOut) {
        auto* out = static_cast<int*>(pointer);
        Require(pthread_rwlockattr_getpshared_nid_postfix(&attr, out) == GUEST_EFAULT);
        Require(pthread_rwlockattr_gettype_np_nid_postfix(&attr, out) == GUEST_EFAULT);
        Require(scePthreadRwlockattrGetpshared(&attr, out) == SCE_KERNEL_ERROR_EFAULT);
        Require(scePthreadRwlockattrGettype(&attr, out) == SCE_KERNEL_ERROR_EFAULT);
    }
    Require(pthread_rwlockattr_destroy_nid_postfix(&attr) == 0);
}

static void CheckDestroyGuestSlots() {
    GuardPage guard;
    void* const bad[] = {reinterpret_cast<void*>(0x10), guard.Unreadable()};
    for (void* pointer : bad) {
        errno = 71;
        Require(scePthreadRwlockDestroy(static_cast<PthreadRwlock*>(pointer)) == SCE_KERNEL_ERROR_EFAULT && errno == 71);
    }
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t page = info.dwPageSize;
    auto* memory = static_cast<char*>(VirtualAlloc(nullptr, page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(memory != nullptr);
#else
    const std::size_t page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    auto* memory = static_cast<char*>(mmap(nullptr, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(memory != MAP_FAILED);
#endif
    auto* slots = reinterpret_cast<PthreadRwlock*>(memory);
    Require(scePthreadRwlockInit(&slots[0], nullptr, "read-only") == SCE_OK && slots[0] != nullptr);
    const PthreadRwlock live = slots[0];
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(memory, page, PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(memory, page, PROT_READ) == 0);
#endif
    errno = 71;
    Require(scePthreadRwlockDestroy(&slots[0]) == SCE_KERNEL_ERROR_EFAULT && errno == 71);
    Require(slots[0] == live);
    Require(scePthreadRwlockDestroy(&slots[1]) == SCE_OK && errno == 71);
#ifdef _WIN32
    Require(VirtualProtect(memory, page, PAGE_READWRITE, &previous) != 0);
#else
    Require(mprotect(memory, page, PROT_READ | PROT_WRITE) == 0);
#endif
    Require(scePthreadRwlockTrywrlock(&slots[0]) == SCE_OK);
    Require(scePthreadRwlockUnlock(&slots[0]) == SCE_OK);
    Require(scePthreadRwlockDestroy(&slots[0]) == SCE_OK);
#ifdef _WIN32
    VirtualFree(memory, 0, MEM_RELEASE);
#else
    munmap(memory, page);
#endif
}

static void CheckSceTryLocks() {
    PthreadRwlock lock = nullptr;
    Require(scePthreadRwlockInit(&lock, nullptr, "sce try") == SCE_OK && lock != nullptr);
    Require(scePthreadRwlockTryrdlock(&lock) == SCE_OK);
    Require(scePthreadRwlockTryrdlock(&lock) == SCE_OK);
    Require(scePthreadRwlockTrywrlock(&lock) == SCE_KERNEL_ERROR_EBUSY);
    Require(scePthreadRwlockUnlock(&lock) == SCE_OK);
    Require(scePthreadRwlockTrywrlock(&lock) == SCE_KERNEL_ERROR_EBUSY);
    Require(scePthreadRwlockUnlock(&lock) == SCE_OK);
    Require(scePthreadRwlockTrywrlock(&lock) == SCE_OK);
    Require(scePthreadRwlockTryrdlock(&lock) == SCE_KERNEL_ERROR_EBUSY);
    Require(scePthreadRwlockUnlock(&lock) == SCE_OK);
    Require(scePthreadRwlockTryrdlock(&lock) == SCE_OK);
    Require(scePthreadRwlockUnlock(&lock) == SCE_OK);
    Require(scePthreadRwlockDestroy(&lock) == SCE_OK);
}

template <typename Predicate>
static bool WaitForState(PthreadRwlock* rwlock, Predicate predicate) {
    auto* const priv = std::atomic_ref<PthreadRwlock>(*rwlock).load(std::memory_order_acquire);
    Require(priv != nullptr);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (std::chrono::steady_clock::now() < deadline) {
        if (predicate(priv->_state.load(std::memory_order_acquire))) return true;
        std::this_thread::yield();
    }
    return predicate(priv->_state.load(std::memory_order_acquire));
}

static void WarmBias(PthreadRwlock* rwlock) {
    for (int i = 0; i < 300; ++i) {
        Require(scePthreadRwlockRdlock(rwlock) == SCE_OK);
        Require(scePthreadRwlockUnlock(rwlock) == SCE_OK);
    }
    auto* const priv = std::atomic_ref<PthreadRwlock>(*rwlock).load(std::memory_order_acquire);
    Require(priv != nullptr);
    Require((priv->_state.load(std::memory_order_acquire) & PthreadRwlockPrivate::RBIAS_BIT) != 0);
}

struct BiasedStressState {
    PthreadRwlock rwlock = nullptr;
    std::atomic<int> activeReaders{0};
    std::atomic<int> activeWriters{0};
    std::atomic<int> violations{0};
    std::uint64_t writes = 0;
};

static void* APS5_VABI BiasedStressReader(void* arg) {
    auto& state = *static_cast<BiasedStressState*>(arg);
    for (int i = 0; i < 4000; ++i) {
        Require(scePthreadRwlockRdlock(&state.rwlock) == SCE_OK);
        state.activeReaders.fetch_add(1, std::memory_order_acq_rel);
        if (state.activeWriters.load(std::memory_order_acquire) != 0) state.violations.fetch_add(1);
        if ((i & 31) == 0) {
            Require(scePthreadRwlockRdlock(&state.rwlock) == SCE_OK);
            if (state.activeWriters.load(std::memory_order_acquire) != 0) state.violations.fetch_add(1);
            Require(scePthreadRwlockUnlock(&state.rwlock) == SCE_OK);
        }
        state.activeReaders.fetch_sub(1, std::memory_order_acq_rel);
        Require(scePthreadRwlockUnlock(&state.rwlock) == SCE_OK);
    }
    return nullptr;
}

static void* APS5_VABI BiasedStressWriter(void* arg) {
    auto& state = *static_cast<BiasedStressState*>(arg);
    for (int i = 0; i < 400; ++i) {
        if ((i & 7) == 0) {
            const int rc = scePthreadRwlockTrywrlock(&state.rwlock);
            if (rc == SCE_KERNEL_ERROR_EBUSY) continue;
            Require(rc == SCE_OK);
        } else {
            Require(scePthreadRwlockWrlock(&state.rwlock) == SCE_OK);
        }
        if (state.activeWriters.fetch_add(1, std::memory_order_acq_rel) != 0) state.violations.fetch_add(1);
        if (state.activeReaders.load(std::memory_order_acquire) != 0) state.violations.fetch_add(1);
        ++state.writes;
        if (state.activeReaders.load(std::memory_order_acquire) != 0) state.violations.fetch_add(1);
        state.activeWriters.fetch_sub(1, std::memory_order_acq_rel);
        Require(scePthreadRwlockUnlock(&state.rwlock) == SCE_OK);
    }
    return nullptr;
}

struct TimedWaitWakeState {
    PthreadRwlock* rwlock = nullptr;
    KernelUseconds timeoutUsec = 150000;
    std::atomic<bool> started{false};
    std::atomic<bool> acquired{false};
    std::atomic<int> result{-1};
};

static void* APS5_VABI TimedWriterWorker(void* arg) {
    auto& state = *static_cast<TimedWaitWakeState*>(arg);
    state.started.store(true, std::memory_order_release);
    state.result.store(scePthreadRwlockTimedwrlock(state.rwlock, state.timeoutUsec), std::memory_order_release);
    return nullptr;
}

static void* APS5_VABI BlockedReaderWorker(void* arg) {
    auto& state = *static_cast<TimedWaitWakeState*>(arg);
    state.started.store(true, std::memory_order_release);
    Require(scePthreadRwlockRdlock(state.rwlock) == SCE_OK);
    state.acquired.store(true, std::memory_order_release);
    Require(scePthreadRwlockUnlock(state.rwlock) == SCE_OK);
    return nullptr;
}

static void* APS5_VABI BlockedWriterWorker(void* arg) {
    auto& state = *static_cast<TimedWaitWakeState*>(arg);
    state.started.store(true, std::memory_order_release);
    Require(scePthreadRwlockWrlock(state.rwlock) == SCE_OK);
    state.acquired.store(true, std::memory_order_release);
    Require(scePthreadRwlockUnlock(state.rwlock) == SCE_OK);
    return nullptr;
}

static void CheckBiasedReadWriteExclusion() {
    PthreadRwlock rwlock = nullptr;
    Require(scePthreadRwlockInit(&rwlock, nullptr, "biased") == SCE_OK);
    WarmBias(&rwlock);

    Holder reader{&rwlock, false};
    Start(reader);
    Require(scePthreadRwlockTrywrlock(&rwlock) == SCE_KERNEL_ERROR_EBUSY);
    Require(scePthreadRwlockTrywrlock(&rwlock) == SCE_KERNEL_ERROR_EBUSY);
    Require(scePthreadRwlockTimedwrlock(&rwlock, 0) == SCE_KERNEL_ERROR_ETIMEDOUT);
    Require(scePthreadRwlockTrywrlock(&rwlock) == SCE_KERNEL_ERROR_EBUSY);
    Require(scePthreadRwlockTimedwrlock(&rwlock, 10000) == SCE_KERNEL_ERROR_ETIMEDOUT);
    Require(scePthreadRwlockTrywrlock(&rwlock) == SCE_KERNEL_ERROR_EBUSY);
    reader.release.store(true);
    Require(scePthreadJoin(reader.thread, nullptr) == SCE_OK);
    Require(scePthreadRwlockTrywrlock(&rwlock) == SCE_OK);
    Require(scePthreadRwlockUnlock(&rwlock) == SCE_OK);

    WarmBias(&rwlock);
    Require(scePthreadRwlockRdlock(&rwlock) == SCE_OK);
    WaitingWriter queued{&rwlock};
    StartWaitingWriter(queued);
    RefusalProbe probe{&rwlock};
    Pthread prober = nullptr;
    Require(scePthreadCreate(&prober, nullptr, ProbeRefusal, &probe, nullptr) == SCE_OK);
    Require(scePthreadJoin(prober, nullptr) == SCE_OK);
    Require(probe.result.load() == GUEST_EBUSY);
    Require(scePthreadRwlockRdlock(&rwlock) == SCE_OK);
    Require(scePthreadRwlockUnlock(&rwlock) == SCE_OK);
    Require(!queued.acquired.load());
    Require(scePthreadRwlockUnlock(&rwlock) == SCE_OK);
    Require(scePthreadJoin(queued.thread, nullptr) == SCE_OK);
    Require(queued.acquired.load());
    Require(scePthreadRwlockDestroy(&rwlock) == SCE_OK);

    PthreadRwlock biasedFree = nullptr;
    Require(scePthreadRwlockInit(&biasedFree, nullptr, "biased_free") == SCE_OK);
    WarmBias(&biasedFree);
    Require(scePthreadRwlockDestroy(&biasedFree) == SCE_OK);
    Require(biasedFree == DestroyedRwlock);

    BiasedStressState stress;
    Require(scePthreadRwlockInit(&stress.rwlock, nullptr, "stress") == SCE_OK);
    WarmBias(&stress.rwlock);
    Pthread readers[6] = {};
    Pthread writers[2] = {};
    for (auto& t : readers) Require(scePthreadCreate(&t, nullptr, BiasedStressReader, &stress, nullptr) == SCE_OK);
    for (auto& t : writers) Require(scePthreadCreate(&t, nullptr, BiasedStressWriter, &stress, nullptr) == SCE_OK);
    for (auto t : readers) Require(scePthreadJoin(t, nullptr) == SCE_OK);
    for (auto t : writers) Require(scePthreadJoin(t, nullptr) == SCE_OK);
    Require(stress.violations.load() == 0);
    Require(stress.writes >= 700);
    Require(scePthreadRwlockDestroy(&stress.rwlock) == SCE_OK);
}

struct ExemptWaiterContext {
    PthreadRwlock* lockA;
    PthreadRwlock* lockB;
    std::atomic<bool> ready{false};
    std::atomic<bool> acquiredA{false};
    std::atomic<bool> releaseA{false};
};

static void* APS5_VABI ExemptWaiterWorker(void* arg) {
    auto& ctx = *static_cast<ExemptWaiterContext*>(arg);
    Require(scePthreadRwlockRdlock(ctx.lockB) == SCE_OK);
    ctx.ready.store(true, std::memory_order_release);
    Require(scePthreadRwlockRdlock(ctx.lockA) == SCE_OK);
    ctx.acquiredA.store(true, std::memory_order_release);
    while (!ctx.releaseA.load(std::memory_order_acquire)) std::this_thread::yield();
    Require(scePthreadRwlockUnlock(ctx.lockA) == SCE_OK);
    Require(scePthreadRwlockUnlock(ctx.lockB) == SCE_OK);
    return nullptr;
}

struct ExemptBlockerContext {
    PthreadRwlock* lockA = nullptr;
    PthreadRwlock* lockC = nullptr;
    std::atomic<bool> ready{false};
    std::atomic<bool> go{false};
    std::atomic<bool> acquired{false};
    std::atomic<bool> stop{false};
    std::atomic<bool> release{false};
};

static void* APS5_VABI ExemptBlockerWorker(void* arg) {
    auto& ctx = *static_cast<ExemptBlockerContext*>(arg);
    Require(scePthreadRwlockRdlock(ctx.lockC) == SCE_OK);
    ctx.ready.store(true, std::memory_order_release);
    while (!ctx.go.load(std::memory_order_acquire)) std::this_thread::yield();
    while (!ctx.stop.load(std::memory_order_acquire)) {
        if (scePthreadRwlockTryrdlock(ctx.lockA) == SCE_OK) {
            ctx.acquired.store(true, std::memory_order_release);
            while (!ctx.release.load(std::memory_order_acquire)) std::this_thread::yield();
            Require(scePthreadRwlockUnlock(ctx.lockA) == SCE_OK);
            break;
        }
    }
    Require(scePthreadRwlockUnlock(ctx.lockC) == SCE_OK);
    return nullptr;
}

static void CheckExemptReaderDuringBiasDrainAndWriterQueue() {
    PthreadRwlock lockA = nullptr;
    PthreadRwlock lockB = nullptr;
    PthreadRwlock lockC = nullptr;
    Require(scePthreadRwlockInit(&lockA, nullptr, "exempt_a") == SCE_OK);
    Require(scePthreadRwlockInit(&lockB, nullptr, "exempt_b") == SCE_OK);
    Require(scePthreadRwlockInit(&lockC, nullptr, "exempt_c") == SCE_OK);
    WarmBias(&lockA);
    WarmBias(&lockB);

    Holder biasedReaderA{&lockA, false};
    Start(biasedReaderA);

    WaitingWriter drainingWriter{&lockA};
    StartWaitingWriter(drainingWriter);
    Require(WaitForState(&lockA, [](std::uint64_t s) {
        return (s & PthreadRwlockPrivate::DRAINING_BIT) != 0;
    }));

    RefusalProbe probe{&lockA};
    Pthread prober = nullptr;
    Require(scePthreadCreate(&prober, nullptr, ProbeRefusal, &probe, nullptr) == SCE_OK);
    Require(scePthreadJoin(prober, nullptr) == SCE_OK);
    Require(probe.result.load() == GUEST_EBUSY);

    Require(scePthreadRwlockRdlock(&lockB) == SCE_OK);
    Require(scePthreadRwlockRdlock(&lockA) == SCE_OK);
    Require(!drainingWriter.acquired.load(std::memory_order_acquire));
    biasedReaderA.release.store(true, std::memory_order_release);
    Require(scePthreadJoin(biasedReaderA.thread, nullptr) == SCE_OK);
    Require(WaitForState(&lockA, [](std::uint64_t s) {
        return (s & PthreadRwlockPrivate::DRAINING_BIT) == 0 && (s & PthreadRwlockPrivate::WWAIT_MASK) == PthreadRwlockPrivate::WWAIT_ONE;
    }));
    Require(!drainingWriter.acquired.load(std::memory_order_acquire));
    Require(scePthreadRwlockUnlock(&lockA) == SCE_OK);
    Require(scePthreadJoin(drainingWriter.thread, nullptr) == SCE_OK);
    Require(drainingWriter.acquired.load(std::memory_order_acquire));
    Require(scePthreadRwlockUnlock(&lockB) == SCE_OK);

    bool verifiedDirectWake = false;
    for (int attempt = 0; attempt < 32 && !verifiedDirectWake; ++attempt) {
        Require(scePthreadRwlockWrlock(&lockA) == SCE_OK);
        ExemptWaiterContext exempt{&lockA, &lockB};
        Pthread exemptThread = nullptr;
        Require(scePthreadCreate(&exemptThread, nullptr, ExemptWaiterWorker, &exempt, nullptr) == SCE_OK);
        Require(WaitForState(&lockA, [](std::uint64_t s) {
            return (s & PthreadRwlockPrivate::RWAIT_MASK) == PthreadRwlockPrivate::RWAIT_ONE;
        }));

        WaitingWriter queuedWriter{&lockA};
        StartWaitingWriter(queuedWriter);
        Require(WaitForState(&lockA, [](std::uint64_t s) {
            return (s & PthreadRwlockPrivate::RWAIT_MASK) == PthreadRwlockPrivate::RWAIT_ONE &&
                   (s & PthreadRwlockPrivate::WWAIT_MASK) == PthreadRwlockPrivate::WWAIT_ONE;
        }));

        ExemptBlockerContext blocker{&lockA, &lockC};
        Pthread blockerThread = nullptr;
        Require(scePthreadCreate(&blockerThread, nullptr, ExemptBlockerWorker, &blocker, nullptr) == SCE_OK);
        while (!blocker.ready.load(std::memory_order_acquire)) std::this_thread::yield();
        blocker.go.store(true, std::memory_order_release);

        Require(scePthreadRwlockUnlock(&lockA) == SCE_OK);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!blocker.acquired.load(std::memory_order_acquire) &&
               !queuedWriter.acquired.load(std::memory_order_acquire) &&
               std::chrono::steady_clock::now() < deadline) {
            std::this_thread::yield();
        }
        if (blocker.acquired.load(std::memory_order_acquire) && !queuedWriter.acquired.load(std::memory_order_acquire)) {
            while (!exempt.acquiredA.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline) {
                std::this_thread::yield();
            }
            Require(exempt.acquiredA.load(std::memory_order_acquire));
            Require(!queuedWriter.acquired.load(std::memory_order_acquire));
            auto* const privA = std::atomic_ref<PthreadRwlock>(lockA).load(std::memory_order_acquire);
            Require(privA != nullptr);
            Require((privA->_state.load(std::memory_order_acquire) & PthreadRwlockPrivate::WWAIT_MASK) == PthreadRwlockPrivate::WWAIT_ONE);
            verifiedDirectWake = true;
        }
        blocker.stop.store(true, std::memory_order_release);
        blocker.release.store(true, std::memory_order_release);
        exempt.releaseA.store(true, std::memory_order_release);
        Require(scePthreadJoin(blockerThread, nullptr) == SCE_OK);
        Require(scePthreadJoin(exemptThread, nullptr) == SCE_OK);
        Require(exempt.acquiredA.load(std::memory_order_acquire));
        Require(scePthreadJoin(queuedWriter.thread, nullptr) == SCE_OK);
        Require(queuedWriter.acquired.load(std::memory_order_acquire));
    }
    Require(verifiedDirectWake);

    Require(scePthreadRwlockDestroy(&lockA) == SCE_OK);
    Require(scePthreadRwlockDestroy(&lockB) == SCE_OK);
    Require(scePthreadRwlockDestroy(&lockC) == SCE_OK);
}

static void CheckTimedWriterTimeoutWakesWaiters() {
    PthreadRwlock rwlock = nullptr;
    Require(scePthreadRwlockInit(&rwlock, nullptr, "timed_wake") == SCE_OK);
    Require(scePthreadRwlockRdlock(&rwlock) == SCE_OK);
    TimedWaitWakeState timedWriter{&rwlock, 300000};
    Pthread wt = nullptr;
    Require(scePthreadCreate(&wt, nullptr, TimedWriterWorker, &timedWriter, nullptr) == SCE_OK);
    Require(WaitForState(&rwlock, [](std::uint64_t s) {
        return (s & PthreadRwlockPrivate::WWAIT_MASK) == PthreadRwlockPrivate::WWAIT_ONE;
    }));
    RefusalProbe probe{&rwlock};
    Pthread prober = nullptr;
    Require(scePthreadCreate(&prober, nullptr, ProbeRefusal, &probe, nullptr) == SCE_OK);
    Require(scePthreadJoin(prober, nullptr) == SCE_OK);
    Require(probe.result.load() == GUEST_EBUSY);
    TimedWaitWakeState blockedReader{&rwlock};
    Pthread rt = nullptr;
    Require(scePthreadCreate(&rt, nullptr, BlockedReaderWorker, &blockedReader, nullptr) == SCE_OK);
    Require(WaitForState(&rwlock, [](std::uint64_t s) {
        return (s & PthreadRwlockPrivate::WWAIT_MASK) == PthreadRwlockPrivate::WWAIT_ONE &&
               (s & PthreadRwlockPrivate::RWAIT_MASK) == PthreadRwlockPrivate::RWAIT_ONE;
    }));
    Require(scePthreadJoin(wt, nullptr) == SCE_OK);
    Require(timedWriter.result.load(std::memory_order_acquire) == SCE_KERNEL_ERROR_ETIMEDOUT);
    Require(scePthreadJoin(rt, nullptr) == SCE_OK);
    Require(blockedReader.acquired.load(std::memory_order_acquire));
    Require(scePthreadRwlockUnlock(&rwlock) == SCE_OK);

    Require(scePthreadRwlockWrlock(&rwlock) == SCE_OK);
    TimedWaitWakeState timedWriter2{&rwlock, 200000};
    TimedWaitWakeState blockedWriter{&rwlock};
    Pthread wt2 = nullptr;
    Pthread bw = nullptr;
    Require(scePthreadCreate(&wt2, nullptr, TimedWriterWorker, &timedWriter2, nullptr) == SCE_OK);
    Require(scePthreadCreate(&bw, nullptr, BlockedWriterWorker, &blockedWriter, nullptr) == SCE_OK);
    Require(WaitForState(&rwlock, [](std::uint64_t s) {
        return (s & PthreadRwlockPrivate::WWAIT_MASK) == 2 * PthreadRwlockPrivate::WWAIT_ONE;
    }));
    Require(scePthreadJoin(wt2, nullptr) == SCE_OK);
    Require(timedWriter2.result.load(std::memory_order_acquire) == SCE_KERNEL_ERROR_ETIMEDOUT);
    Require(WaitForState(&rwlock, [](std::uint64_t s) {
        return (s & PthreadRwlockPrivate::WWAIT_MASK) == PthreadRwlockPrivate::WWAIT_ONE;
    }));
    Require(!blockedWriter.acquired.load(std::memory_order_acquire));
    Require(scePthreadRwlockUnlock(&rwlock) == SCE_OK);
    Require(scePthreadJoin(bw, nullptr) == SCE_OK);
    Require(blockedWriter.acquired.load(std::memory_order_acquire));
    Require(scePthreadRwlockDestroy(&rwlock) == SCE_OK);
}

struct CrossThreadUnlockContext {
    PthreadRwlock* lockA = nullptr;
    PthreadRwlock* lockOther = nullptr;
    std::atomic<bool> acquired{false};
    std::atomic<bool> release{false};
};

static void* APS5_VABI AcquireBiasedOnly(void* arg) {
    auto& ctx = *static_cast<CrossThreadUnlockContext*>(arg);
    Require(scePthreadRwlockRdlock(ctx.lockA) == SCE_OK);
    ctx.acquired.store(true, std::memory_order_release);
    while (!ctx.release.load(std::memory_order_acquire)) std::this_thread::yield();
    return nullptr;
}

static void* APS5_VABI HoldCountedRead(void* arg) {
    auto& ctx = *static_cast<CrossThreadUnlockContext*>(arg);
    Require(scePthreadRwlockRdlock(ctx.lockOther) == SCE_OK);
    Require(scePthreadRwlockRdlock(ctx.lockA) == SCE_OK);
    ctx.acquired.store(true, std::memory_order_release);
    while (!ctx.release.load(std::memory_order_acquire)) std::this_thread::yield();
    Require(scePthreadRwlockUnlock(ctx.lockA) == SCE_OK);
    Require(scePthreadRwlockUnlock(ctx.lockOther) == SCE_OK);
    return nullptr;
}

static void* APS5_VABI UnlockFromOtherThread(void* arg) {
    auto* rwlock = static_cast<PthreadRwlock*>(arg);
    Require(scePthreadRwlockUnlock(rwlock) == SCE_OK);
    return nullptr;
}

static void CheckCrossThreadBiasedUnlock() {
    PthreadRwlock lockA = nullptr;
    PthreadRwlock lockOther = nullptr;
    Require(scePthreadRwlockInit(&lockA, nullptr, "cross_a") == SCE_OK);
    Require(scePthreadRwlockInit(&lockOther, nullptr, "cross_other") == SCE_OK);
    WarmBias(&lockA);
    WarmBias(&lockOther);

    CrossThreadUnlockContext t1Ctx{&lockA, nullptr};
    Pthread t1 = nullptr;
    Require(scePthreadCreate(&t1, nullptr, AcquireBiasedOnly, &t1Ctx, nullptr) == SCE_OK);
    while (!t1Ctx.acquired.load(std::memory_order_acquire)) std::this_thread::yield();
    Pthread t2 = nullptr;
    Require(scePthreadCreate(&t2, nullptr, UnlockFromOtherThread, &lockA, nullptr) == SCE_OK);
    Require(scePthreadJoin(t2, nullptr) == SCE_OK);
    t1Ctx.release.store(true, std::memory_order_release);
    Require(scePthreadJoin(t1, nullptr) == SCE_OK);
    Require(scePthreadRwlockWrlock(&lockA) == SCE_OK);
    Require(scePthreadRwlockUnlock(&lockA) == SCE_OK);
    Require(scePthreadRwlockUnlock(&lockA) == SCE_KERNEL_ERROR_EPERM);

    WarmBias(&lockA);
    WarmBias(&lockOther);
    auto* const privA = std::atomic_ref<PthreadRwlock>(lockA).load(std::memory_order_acquire);
    Require(privA != nullptr);
    CrossThreadUnlockContext biasedCtx{&lockA, nullptr};
    CrossThreadUnlockContext countedCtx{&lockA, &lockOther};
    Pthread biasedThread = nullptr;
    Pthread countedThread = nullptr;
    Require(scePthreadCreate(&biasedThread, nullptr, AcquireBiasedOnly, &biasedCtx, nullptr) == SCE_OK);
    while (!biasedCtx.acquired.load(std::memory_order_acquire)) std::this_thread::yield();
    Require((privA->_state.load(std::memory_order_acquire) & PthreadRwlockPrivate::RBIAS_BIT) != 0);
    Require((privA->_state.load(std::memory_order_acquire) & PthreadRwlockPrivate::READER_MASK) == 0);
    Require(scePthreadCreate(&countedThread, nullptr, HoldCountedRead, &countedCtx, nullptr) == SCE_OK);
    while (!countedCtx.acquired.load(std::memory_order_acquire)) std::this_thread::yield();
    Require((privA->_state.load(std::memory_order_acquire) & PthreadRwlockPrivate::READER_MASK) == PthreadRwlockPrivate::READER_ONE);

    Pthread remoteUnlocker = nullptr;
    Require(scePthreadCreate(&remoteUnlocker, nullptr, UnlockFromOtherThread, &lockA, nullptr) == SCE_OK);
    Require(scePthreadJoin(remoteUnlocker, nullptr) == SCE_OK);
    Require((privA->_state.load(std::memory_order_acquire) & PthreadRwlockPrivate::READER_MASK) == PthreadRwlockPrivate::READER_ONE);
    Require(scePthreadRwlockTrywrlock(&lockA) == SCE_KERNEL_ERROR_EBUSY);

    WaitingWriter writer{&lockA};
    StartWaitingWriter(writer);
    Require(WaitForState(&lockA, [](std::uint64_t s) {
        return (s & PthreadRwlockPrivate::WWAIT_MASK) == PthreadRwlockPrivate::WWAIT_ONE;
    }));
    Require(!writer.acquired.load(std::memory_order_acquire));

    countedCtx.release.store(true, std::memory_order_release);
    Require(scePthreadJoin(countedThread, nullptr) == SCE_OK);
    Require(scePthreadJoin(writer.thread, nullptr) == SCE_OK);
    Require(writer.acquired.load(std::memory_order_acquire));

    biasedCtx.release.store(true, std::memory_order_release);
    Require(scePthreadJoin(biasedThread, nullptr) == SCE_OK);

    WarmBias(&lockA);
    CrossThreadUnlockContext drainBiasedCtx{&lockA, nullptr};
    Pthread drainBiasedThread = nullptr;
    Require(scePthreadCreate(&drainBiasedThread, nullptr, AcquireBiasedOnly, &drainBiasedCtx, nullptr) == SCE_OK);
    while (!drainBiasedCtx.acquired.load(std::memory_order_acquire)) std::this_thread::yield();
    WaitingWriter drainer{&lockA};
    StartWaitingWriter(drainer);
    Require(WaitForState(&lockA, [](std::uint64_t s) {
        return (s & PthreadRwlockPrivate::DRAINING_BIT) != 0;
    }));
    Pthread drainRemoteUnlocker = nullptr;
    Require(scePthreadCreate(&drainRemoteUnlocker, nullptr, UnlockFromOtherThread, &lockA, nullptr) == SCE_OK);
    Require(scePthreadJoin(drainRemoteUnlocker, nullptr) == SCE_OK);
    Require(scePthreadJoin(drainer.thread, nullptr) == SCE_OK);
    Require(drainer.acquired.load(std::memory_order_acquire));
    drainBiasedCtx.release.store(true, std::memory_order_release);
    Require(scePthreadJoin(drainBiasedThread, nullptr) == SCE_OK);

    Require(scePthreadRwlockDestroy(&lockA) == SCE_OK);
    Require(scePthreadRwlockDestroy(&lockOther) == SCE_OK);
}

struct SharedBucketContext {
    PthreadRwlock* lockA = nullptr;
    PthreadRwlock* lockB = nullptr;
    std::atomic<bool> holdingA{false};
    std::atomic<bool> holdingB{false};
    std::atomic<bool> releaseA{false};
    std::atomic<bool> startB{false};
};

static void* APS5_VABI SharedBucketReaderA(void* arg) {
    auto& ctx = *static_cast<SharedBucketContext*>(arg);
    Require(scePthreadRwlockRdlock(ctx.lockA) == SCE_OK);
    ctx.holdingA.store(true, std::memory_order_release);
    while (!ctx.releaseA.load(std::memory_order_acquire)) std::this_thread::yield();
    Require(scePthreadRwlockUnlock(ctx.lockA) == SCE_OK);
    return nullptr;
}

static void* APS5_VABI SharedBucketReaderB(void* arg) {
    auto& ctx = *static_cast<SharedBucketContext*>(arg);
    Require(scePthreadRwlockRdlock(ctx.lockB) == SCE_OK);
    ctx.holdingB.store(true, std::memory_order_release);
    while (!ctx.startB.load(std::memory_order_acquire)) std::this_thread::yield();
    Require(scePthreadRwlockWrlock(ctx.lockA) == SCE_OK);
    Require(scePthreadRwlockUnlock(ctx.lockA) == SCE_OK);
    Require(scePthreadRwlockUnlock(ctx.lockB) == SCE_OK);
    return nullptr;
}

static void CheckSharedDrainBucketConcurrentDrain() {
    std::array<PthreadRwlock, 64> pool{};
    for (auto& lock : pool) {
        Require(scePthreadRwlockInit(&lock, nullptr, "bucket") == SCE_OK);
    }
    auto bucketIndex = [](PthreadRwlock lock) {
        return static_cast<std::size_t>(((reinterpret_cast<std::uintptr_t>(lock) * 0x9E3779B97F4A7C15ULL) >> 59) & 31ULL);
    };
    PthreadRwlock* lockA = nullptr;
    PthreadRwlock* lockB = nullptr;
    for (std::size_t i = 0; i < pool.size() && lockA == nullptr; ++i) {
        for (std::size_t j = i + 1; j < pool.size(); ++j) {
            if (bucketIndex(pool[i]) == bucketIndex(pool[j])) {
                lockA = &pool[i];
                lockB = &pool[j];
                break;
            }
        }
    }
    Require(lockA != nullptr && lockB != nullptr);

    for (int iter = 0; iter < 32; ++iter) {
        WarmBias(lockA);
        WarmBias(lockB);
        SharedBucketContext ctx{lockA, lockB};
        Pthread ra = nullptr;
        Pthread rb = nullptr;
        Require(scePthreadCreate(&ra, nullptr, SharedBucketReaderA, &ctx, nullptr) == SCE_OK);
        Require(scePthreadCreate(&rb, nullptr, SharedBucketReaderB, &ctx, nullptr) == SCE_OK);
        while (!ctx.holdingA.load(std::memory_order_acquire) || !ctx.holdingB.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        WaitingWriter drainerA{lockA};
        StartWaitingWriter(drainerA);
        Require(WaitForState(lockA, [](std::uint64_t s) {
            return (s & PthreadRwlockPrivate::DRAINING_BIT) != 0;
        }));
        WaitingWriter drainerB{lockB};
        if ((iter & 1) == 0) {
            StartWaitingWriter(drainerB);
            Require(WaitForState(lockB, [](std::uint64_t s) {
                return (s & PthreadRwlockPrivate::DRAINING_BIT) != 0;
            }));
            ctx.startB.store(true, std::memory_order_release);
            ctx.releaseA.store(true, std::memory_order_release);
        } else {
            ctx.startB.store(true, std::memory_order_release);
            ctx.releaseA.store(true, std::memory_order_release);
            StartWaitingWriter(drainerB);
        }
        Require(scePthreadJoin(ra, nullptr) == SCE_OK);
        Require(scePthreadJoin(drainerA.thread, nullptr) == SCE_OK);
        Require(scePthreadJoin(rb, nullptr) == SCE_OK);
        Require(scePthreadJoin(drainerB.thread, nullptr) == SCE_OK);
        Require(drainerA.acquired.load(std::memory_order_acquire));
        Require(drainerB.acquired.load(std::memory_order_acquire));
    }

    for (auto& lock : pool) {
        Require(scePthreadRwlockDestroy(&lock) == SCE_OK);
    }
}

static void* APS5_VABI RdlockResultWorker(void* arg) {
    auto& state = *static_cast<TimedWaitWakeState*>(arg);
    state.started.store(true, std::memory_order_release);
    state.result.store(scePthreadRwlockRdlock(state.rwlock), std::memory_order_release);
    return nullptr;
}

static void CheckReaderCapacityLimit() {
    PthreadRwlock rwlock = nullptr;
    Require(scePthreadRwlockInit(&rwlock, nullptr, "cap") == SCE_OK);
    Require(scePthreadRwlockRdlock(&rwlock) == SCE_OK);
    auto* const priv = std::atomic_ref<PthreadRwlock>(rwlock).load(std::memory_order_acquire);
    Require(priv != nullptr);
    const std::uint64_t before = priv->_state.load(std::memory_order_acquire);
    Require((before & PthreadRwlockPrivate::READER_MASK) == PthreadRwlockPrivate::READER_ONE);
    priv->_state.store((before & ~PthreadRwlockPrivate::READER_MASK) | PthreadRwlockPrivate::READER_MASK, std::memory_order_seq_cst);

    Require(scePthreadRwlockTryrdlock(&rwlock) == SCE_KERNEL_ERROR_EAGAIN);
    Require(scePthreadRwlockRdlock(&rwlock) == SCE_KERNEL_ERROR_EAGAIN);
    Require(scePthreadRwlockTimedrdlock(&rwlock, 50000) == SCE_KERNEL_ERROR_EAGAIN);
    Require(pthread_rwlock_tryrdlock_nid_postfix(&rwlock) == GUEST_EAGAIN);
    Require(pthread_rwlock_rdlock_nid_postfix(&rwlock) == GUEST_EAGAIN);
    const KernelTimespec deadline = After(50);
    Require(pthread_rwlock_timedrdlock_nid_postfix(&rwlock, &deadline) == GUEST_EAGAIN);

    priv->_state.store(before, std::memory_order_seq_cst);

    TimedWaitWakeState timedWriter{&rwlock, 150000};
    Pthread wt = nullptr;
    Require(scePthreadCreate(&wt, nullptr, TimedWriterWorker, &timedWriter, nullptr) == SCE_OK);
    Require(WaitForState(&rwlock, [](std::uint64_t s) {
        return (s & PthreadRwlockPrivate::WWAIT_MASK) == PthreadRwlockPrivate::WWAIT_ONE;
    }));
    TimedWaitWakeState parkedReader{&rwlock};
    Pthread rt = nullptr;
    Require(scePthreadCreate(&rt, nullptr, RdlockResultWorker, &parkedReader, nullptr) == SCE_OK);
    Require(WaitForState(&rwlock, [](std::uint64_t s) {
        return (s & PthreadRwlockPrivate::WWAIT_MASK) == PthreadRwlockPrivate::WWAIT_ONE &&
               (s & PthreadRwlockPrivate::RWAIT_MASK) == PthreadRwlockPrivate::RWAIT_ONE;
    }));
    std::uint64_t cur = priv->_state.load(std::memory_order_acquire);
    while (!priv->_state.compare_exchange_weak(cur, (cur & ~PthreadRwlockPrivate::READER_MASK) | PthreadRwlockPrivate::READER_MASK,
                                               std::memory_order_seq_cst, std::memory_order_acquire)) {}
    Require(scePthreadJoin(wt, nullptr) == SCE_OK);
    Require(timedWriter.result.load(std::memory_order_acquire) == SCE_KERNEL_ERROR_ETIMEDOUT);
    Require(scePthreadJoin(rt, nullptr) == SCE_OK);
    Require(parkedReader.result.load(std::memory_order_acquire) == SCE_KERNEL_ERROR_EAGAIN);
    Require((priv->_state.load(std::memory_order_acquire) & PthreadRwlockPrivate::RWAIT_MASK) == 0);
    cur = priv->_state.load(std::memory_order_acquire);
    while (!priv->_state.compare_exchange_weak(cur, (cur & ~PthreadRwlockPrivate::READER_MASK) | PthreadRwlockPrivate::READER_ONE,
                                               std::memory_order_seq_cst, std::memory_order_acquire)) {}

    Require(scePthreadRwlockUnlock(&rwlock) == SCE_OK);
    Require(scePthreadRwlockDestroy(&rwlock) == SCE_OK);
}

struct DrainCycleContext {
    PthreadRwlock* lockA = nullptr;
    PthreadRwlock* lockB = nullptr;
    std::atomic<bool> holdingA{false};
    std::atomic<bool> holdingB{false};
    std::atomic<bool> startCycle{false};
    std::atomic<bool> t1Done{false};
    std::atomic<bool> t2Done{false};
};

static void* APS5_VABI DrainCycleT1(void* arg) {
    auto& ctx = *static_cast<DrainCycleContext*>(arg);
    Require(scePthreadRwlockRdlock(ctx.lockA) == SCE_OK);
    ctx.holdingA.store(true, std::memory_order_release);
    while (!ctx.startCycle.load(std::memory_order_acquire)) std::this_thread::yield();
    Require(scePthreadRwlockWrlock(ctx.lockB) == SCE_OK);
    Require(scePthreadRwlockUnlock(ctx.lockB) == SCE_OK);
    Require(scePthreadRwlockUnlock(ctx.lockA) == SCE_OK);
    ctx.t1Done.store(true, std::memory_order_release);
    return nullptr;
}

static void* APS5_VABI DrainCycleT2(void* arg) {
    auto& ctx = *static_cast<DrainCycleContext*>(arg);
    Require(scePthreadRwlockRdlock(ctx.lockB) == SCE_OK);
    ctx.holdingB.store(true, std::memory_order_release);
    while (!ctx.startCycle.load(std::memory_order_acquire)) std::this_thread::yield();
    Require(scePthreadRwlockRdlock(ctx.lockA) == SCE_OK);
    Require(scePthreadRwlockUnlock(ctx.lockA) == SCE_OK);
    Require(scePthreadRwlockUnlock(ctx.lockB) == SCE_OK);
    ctx.t2Done.store(true, std::memory_order_release);
    return nullptr;
}

static void CheckDrainCycleNoDeadlock() {
    PthreadRwlock lockA = nullptr;
    PthreadRwlock lockB = nullptr;
    Require(scePthreadRwlockInit(&lockA, nullptr, "cycle_a") == SCE_OK);
    Require(scePthreadRwlockInit(&lockB, nullptr, "cycle_b") == SCE_OK);
    WarmBias(&lockA);
    WarmBias(&lockB);

    DrainCycleContext ctx{&lockA, &lockB};
    Pthread t1 = nullptr;
    Pthread t2 = nullptr;
    Require(scePthreadCreate(&t1, nullptr, DrainCycleT1, &ctx, nullptr) == SCE_OK);
    Require(scePthreadCreate(&t2, nullptr, DrainCycleT2, &ctx, nullptr) == SCE_OK);
    while (!ctx.holdingA.load(std::memory_order_acquire) || !ctx.holdingB.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }

    WaitingWriter writer{&lockA};
    StartWaitingWriter(writer);
    RefusalProbe probe{&lockA};
    Pthread prober = nullptr;
    Require(scePthreadCreate(&prober, nullptr, ProbeRefusal, &probe, nullptr) == SCE_OK);
    Require(scePthreadJoin(prober, nullptr) == SCE_OK);
    Require(probe.result.load() == GUEST_EBUSY);

    ctx.startCycle.store(true, std::memory_order_release);
    Require(scePthreadJoin(t2, nullptr) == SCE_OK);
    Require(scePthreadJoin(t1, nullptr) == SCE_OK);
    Require(scePthreadJoin(writer.thread, nullptr) == SCE_OK);
    Require(ctx.t1Done.load(std::memory_order_acquire));
    Require(ctx.t2Done.load(std::memory_order_acquire));
    Require(writer.acquired.load(std::memory_order_acquire));

    Require(scePthreadRwlockDestroy(&lockA) == SCE_OK);
    Require(scePthreadRwlockDestroy(&lockB) == SCE_OK);
}

int main() {
    CheckBadPointers();
    CheckDestroyGuestSlots();
    CheckSceAttrLifecycle();
    CheckSceTryLocks();
    CheckAttrSettype();
    CheckAttrProcessSharing();
    CheckAttrType();
    CheckWaitingWriterHoldsBackNewReaders();
    CheckBiasedReadWriteExclusion();
    CheckExemptReaderDuringBiasDrainAndWriterQueue();
    CheckCrossThreadBiasedUnlock();
    CheckDrainCycleNoDeadlock();
    CheckSharedDrainBucketConcurrentDrain();
    CheckReaderCapacityLimit();
    CheckTimedWriterTimeoutWakesWaiters();
    CheckConcurrentFirstWrlockExcludes();
    CheckDeadlinesBeyondTheClockRange();
    CheckRelativeTimeouts();
    const KernelTimespec invalid{0, NANOS_PER_SECOND};
    PthreadRwlock fresh[4] = {};
    Require(pthread_rwlock_tryrdlock_nid_postfix(&fresh[0]) == 0);
    Require(pthread_rwlock_trywrlock_nid_postfix(&fresh[1]) == 0);
    Require(pthread_rwlock_timedrdlock_nid_postfix(&fresh[2], &invalid) == 0);
    Require(pthread_rwlock_timedwrlock_nid_postfix(&fresh[3], &invalid) == 0);
    for (auto& lock : fresh) {
        Require(lock != nullptr);
        Require(pthread_rwlock_unlock_nid_postfix(&lock) == 0);
        Require(pthread_rwlock_destroy_nid_postfix(&lock) == 0);
    }

    PthreadRwlockattr attr = nullptr;
    Require(pthread_rwlockattr_init_nid_postfix(&attr) == 0);
    Require(attr != nullptr);
    PthreadRwlock withAttr = nullptr;
    Require(pthread_rwlock_init_nid_postfix(&withAttr, &attr) == 0);
    Require(pthread_rwlock_wrlock_nid_postfix(&withAttr) == 0);
    Require(pthread_rwlock_tryrdlock_nid_postfix(&withAttr) == GUEST_EBUSY);
    Require(pthread_rwlock_unlock_nid_postfix(&withAttr) == 0);
    Require(pthread_rwlock_destroy_nid_postfix(&withAttr) == 0);
    Require(pthread_rwlockattr_destroy_nid_postfix(&attr) == 0);

    PthreadRwlock rwlock = nullptr;
    Require(pthread_rwlock_trywrlock_nid_postfix(&rwlock) == 0);
    Require(pthread_rwlock_tryrdlock_nid_postfix(&rwlock) == GUEST_EBUSY);
    Require(pthread_rwlock_trywrlock_nid_postfix(&rwlock) == GUEST_EBUSY);
    KernelTimespec deadline = After(20);
    Require(pthread_rwlock_timedrdlock_nid_postfix(&rwlock, &deadline) == GUEST_ETIMEDOUT);
    deadline = After(20);
    Require(pthread_rwlock_timedwrlock_nid_postfix(&rwlock, &deadline) == GUEST_ETIMEDOUT);
    Require(pthread_rwlock_unlock_nid_postfix(&rwlock) == 0);
    Require(pthread_rwlock_unlock_nid_postfix(&rwlock) == GUEST_EPERM);
    Require(pthread_rwlock_tryrdlock_nid_postfix(&rwlock) == 0);
    Require(pthread_rwlock_unlock_nid_postfix(&rwlock) == 0);
    Require(pthread_rwlock_unlock_nid_postfix(&rwlock) == GUEST_EPERM);
    Require(pthread_rwlock_trywrlock_nid_postfix(&rwlock) == 0);
    Require(pthread_rwlock_unlock_nid_postfix(&rwlock) == 0);

    Holder reader{&rwlock, false};
    Start(reader);
    Require(pthread_rwlock_tryrdlock_nid_postfix(&rwlock) == 0);
    Require(pthread_rwlock_unlock_nid_postfix(&rwlock) == 0);
    Require(pthread_rwlock_timedrdlock_nid_postfix(&rwlock, &invalid) == 0);
    Require(pthread_rwlock_unlock_nid_postfix(&rwlock) == 0);
    Require(pthread_rwlock_trywrlock_nid_postfix(&rwlock) == GUEST_EBUSY);
    ExpectTimeout(pthread_rwlock_timedwrlock_nid_postfix, &rwlock);
    deadline = After(5000);
    reader.release.store(true);
    Require(pthread_rwlock_timedwrlock_nid_postfix(&rwlock, &deadline) == 0);
    Require(scePthreadJoin(reader.thread, nullptr) == SCE_OK);
    Require(pthread_rwlock_unlock_nid_postfix(&rwlock) == 0);

    Holder writer{&rwlock, true};
    Start(writer);
    Require(pthread_rwlock_unlock_nid_postfix(&rwlock) == GUEST_EPERM);
    Require(pthread_rwlock_tryrdlock_nid_postfix(&rwlock) == GUEST_EBUSY);
    Require(pthread_rwlock_trywrlock_nid_postfix(&rwlock) == GUEST_EBUSY);
    ExpectTimeout(pthread_rwlock_timedrdlock_nid_postfix, &rwlock);
    ExpectTimeout(pthread_rwlock_timedwrlock_nid_postfix, &rwlock);
    deadline = After(5000);
    writer.release.store(true);
    Require(pthread_rwlock_timedrdlock_nid_postfix(&rwlock, &deadline) == 0);
    Require(scePthreadJoin(writer.thread, nullptr) == SCE_OK);
    Require(pthread_rwlock_unlock_nid_postfix(&rwlock) == 0);
    Require(pthread_rwlock_unlock_nid_postfix(&rwlock) == GUEST_EPERM);

    Require(pthread_rwlock_timedrdlock_nid_postfix(&rwlock, nullptr) == 0);
    Require(pthread_rwlock_unlock_nid_postfix(&rwlock) == 0);
    Require(pthread_rwlock_destroy_nid_postfix(&rwlock) == 0);
    Require(rwlock == DestroyedRwlock);

    PthreadRwlock unheld = nullptr;
    Require(scePthreadRwlockInit(&unheld, nullptr, nullptr) == SCE_OK);
    Require(unheld != nullptr);
    Require(pthread_rwlock_destroy_nid_postfix(&unheld) == 0);
    Require(unheld == DestroyedRwlock);

    PthreadRwlock rd = nullptr;
    Require(pthread_rwlock_rdlock_nid_postfix(&rd) == 0);
    Require(pthread_rwlock_destroy_nid_postfix(&rd) == 0);
    Require(rd == DestroyedRwlock);
    Require(pthread_rwlock_unlock_nid_postfix(&rd) == GUEST_EINVAL);
    Require(pthread_rwlock_tryrdlock_nid_postfix(&rd) == GUEST_EINVAL);
    Require(pthread_rwlock_destroy_nid_postfix(&rd) == GUEST_EINVAL);
    Require(rd == DestroyedRwlock);

    PthreadRwlock wr = nullptr;
    Require(pthread_rwlock_wrlock_nid_postfix(&wr) == 0);
    Require(pthread_rwlock_destroy_nid_postfix(&wr) == 0);
    Require(wr == DestroyedRwlock);
    Require(pthread_rwlock_unlock_nid_postfix(&wr) == GUEST_EINVAL);
    Require(pthread_rwlock_trywrlock_nid_postfix(&wr) == GUEST_EINVAL);
    Require(pthread_rwlock_destroy_nid_postfix(&wr) == GUEST_EINVAL);
    Require(wr == DestroyedRwlock);

    PthreadRwlock remoteRd = nullptr;
    Holder bgReader{&remoteRd, false};
    Start(bgReader);
    Require(remoteRd != nullptr);
    bgReader.release.store(true);
    Require(scePthreadJoin(bgReader.thread, nullptr) == SCE_OK);
    Require(pthread_rwlock_destroy_nid_postfix(&remoteRd) == 0);
    Require(remoteRd == DestroyedRwlock);

    PthreadRwlock remoteWr = nullptr;
    Holder bgWriter{&remoteWr, true};
    Start(bgWriter);
    Require(remoteWr != nullptr);
    bgWriter.release.store(true);
    Require(scePthreadJoin(bgWriter.thread, nullptr) == SCE_OK);
    Require(pthread_rwlock_destroy_nid_postfix(&remoteWr) == 0);
    Require(remoteWr == DestroyedRwlock);

    CheckWriterHandoff();
    CheckFailedLockAttempts();
    CheckDestroyLifecycle();
}
