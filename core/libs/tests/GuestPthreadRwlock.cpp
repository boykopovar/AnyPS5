#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/Pthread/include/Rwlock.hpp"
#include "SceTypes.hpp"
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
    Require(pthread_rwlockattr_gettype_np_nid_postfix(&attr, &type) == 0 && type == 1);
    for (const int rejected : {0, 3}) {
        type = -1;
        Require(scePthreadRwlockattrSettype(&attr, rejected) == SCE_KERNEL_ERROR_EINVAL);
        Require(scePthreadRwlockattrGettype(&attr, &type) == SCE_OK && type == 1);
    }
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

struct FastPathStress {
    PthreadRwlock rwlock = nullptr;
    std::atomic<int> ready{0};
    std::atomic<int> readers{0};
    std::atomic<int> writers{0};
    std::atomic<int> violations{0};
    std::uint64_t a = 0;
    std::uint64_t b = 0;
};

static void* APS5_VABI StressReader(void* arg) {
    auto& state = *static_cast<FastPathStress*>(arg);
    state.ready.fetch_add(1);
    while (state.ready.load() < 6) std::this_thread::yield();
    for (int i = 0; i < 4000; ++i) {
        if ((i & 7) == 0) {
            const int r = scePthreadRwlockTryrdlock(&state.rwlock);
            if (r == 0x80020010) continue;
            Require(r == SCE_OK);
        } else if ((i & 15) == 1) {
            Require(scePthreadRwlockTimedrdlock(&state.rwlock, 5000000) == SCE_OK);
        } else {
            Require(scePthreadRwlockRdlock(&state.rwlock) == SCE_OK);
        }
        state.readers.fetch_add(1);
        if (state.writers.load() != 0 || state.a != state.b) state.violations.fetch_add(1);
        state.readers.fetch_sub(1);
        Require(scePthreadRwlockUnlock(&state.rwlock) == SCE_OK);
    }
    return nullptr;
}

static void* APS5_VABI StressWriter(void* arg) {
    auto& state = *static_cast<FastPathStress*>(arg);
    state.ready.fetch_add(1);
    while (state.ready.load() < 6) std::this_thread::yield();
    for (int i = 0; i < 800; ++i) {
        if ((i & 7) == 0) {
            const int r = scePthreadRwlockTrywrlock(&state.rwlock);
            if (r == 0x80020010) continue;
            Require(r == SCE_OK);
        } else if ((i & 15) == 1) {
            Require(scePthreadRwlockTimedwrlock(&state.rwlock, 5000000) == SCE_OK);
        } else {
            Require(scePthreadRwlockWrlock(&state.rwlock) == SCE_OK);
        }
        const int prev = state.writers.fetch_add(1);
        if (prev != 0 || state.readers.load() != 0) state.violations.fetch_add(1);
        ++state.a;
        ++state.b;
        if (state.readers.load() != 0) state.violations.fetch_add(1);
        state.writers.fetch_sub(1);
        Require(scePthreadRwlockUnlock(&state.rwlock) == SCE_OK);
    }
    return nullptr;
}

static void CheckConcurrentFastPaths() {
    FastPathStress state;
    Require(scePthreadRwlockInit(&state.rwlock, nullptr, "stress") == SCE_OK);
    Pthread threads[6]{};
    for (int i = 0; i < 4; ++i) Require(scePthreadCreate(&threads[i], nullptr, StressReader, &state, nullptr) == SCE_OK);
    for (int i = 4; i < 6; ++i) Require(scePthreadCreate(&threads[i], nullptr, StressWriter, &state, nullptr) == SCE_OK);
    for (int i = 0; i < 6; ++i) Require(scePthreadJoin(threads[i], nullptr) == SCE_OK);
    Require(state.violations.load() == 0);
    Require(state.a == state.b && state.a > 0);
    Require(scePthreadRwlockDestroy(&state.rwlock) == SCE_OK);
}

static void CheckRecursiveReaderWithWaitingWriter() {
    PthreadRwlock rwlock = nullptr;
    Require(scePthreadRwlockInit(&rwlock, nullptr, "recursive") == SCE_OK);
    Require(scePthreadRwlockRdlock(&rwlock) == SCE_OK);
    WaitingWriter writer{&rwlock};
    StartWaitingWriter(writer);
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    Require(!writer.acquired.load());
    Require(scePthreadRwlockRdlock(&rwlock) == SCE_OK);
    Require(scePthreadRwlockUnlock(&rwlock) == SCE_OK);
    Require(scePthreadRwlockUnlock(&rwlock) == SCE_OK);
    Require(scePthreadJoin(writer.thread, nullptr) == SCE_OK);
    Require(writer.acquired.load());
    Require(scePthreadRwlockDestroy(&rwlock) == SCE_OK);
}

struct TimedWriterReader {
    PthreadRwlock* rwlock;
    std::atomic<bool> acquired{false};
    Pthread thread = nullptr;
};

static void* APS5_VABI ReadAfterTimeout(void* arg) {
    auto& state = *static_cast<TimedWriterReader*>(arg);
    Require(scePthreadRwlockRdlock(state.rwlock) == SCE_OK);
    state.acquired.store(true);
    Require(scePthreadRwlockUnlock(state.rwlock) == SCE_OK);
    return nullptr;
}

static void CheckTimedWriterTimeoutWakesReaders() {
    PthreadRwlock rwlock = nullptr;
    Require(scePthreadRwlockInit(&rwlock, nullptr, "wake") == SCE_OK);
    Require(scePthreadRwlockRdlock(&rwlock) == SCE_OK);
    std::atomic<int> timedOut{-1};
    Pthread timedThread = nullptr;
    struct TimedArgs {
        PthreadRwlock* rwlock;
        std::atomic<int>* result;
    } timedArgs{&rwlock, &timedOut};
    const auto timedFn = +[](void* arg) -> void* APS5_VABI {
        auto& args = *static_cast<TimedArgs*>(arg);
        args.result->store(scePthreadRwlockTimedwrlock(args.rwlock, 20000));
        return nullptr;
    };
    Require(scePthreadCreate(&timedThread, nullptr, timedFn, &timedArgs, nullptr) == SCE_OK);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    TimedWriterReader waitingReader{&rwlock};
    Require(scePthreadCreate(&waitingReader.thread, nullptr, ReadAfterTimeout, &waitingReader, nullptr) == SCE_OK);
    Require(scePthreadJoin(timedThread, nullptr) == SCE_OK);
    Require(timedOut.load() == 0x8002003C);
    Require(scePthreadJoin(waitingReader.thread, nullptr) == SCE_OK);
    Require(waitingReader.acquired.load());
    Require(scePthreadRwlockUnlock(&rwlock) == SCE_OK);
    Require(scePthreadRwlockDestroy(&rwlock) == SCE_OK);
}

static void* APS5_VABI ReadWithoutUnlock(void* arg) {
    auto& reader = *static_cast<Holder*>(arg);
    Require(scePthreadRwlockRdlock(reader.rwlock) == SCE_OK);
    reader.held.store(true);
    while (!reader.release.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return nullptr;
}

static void StartWithoutUnlock(Holder& reader) {
    Require(scePthreadCreate(&reader.thread, nullptr, ReadWithoutUnlock, &reader, nullptr) == SCE_OK);
    while (!reader.held.load()) std::this_thread::yield();
}

static void* APS5_VABI UnlockOnce(void* arg) {
    Require(scePthreadRwlockUnlock(static_cast<PthreadRwlock*>(arg)) == SCE_OK);
    return nullptr;
}

static void UnlockFromAnotherThread(PthreadRwlock* rwlock) {
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, UnlockOnce, rwlock, nullptr) == SCE_OK);
    Require(scePthreadJoin(thread, nullptr) == SCE_OK);
}

static void Finish(Holder& reader) {
    reader.release.store(true);
    Require(scePthreadJoin(reader.thread, nullptr) == SCE_OK);
}

static void RequireNewReadersRefused(PthreadRwlock* rwlock) {
    RefusalProbe probe{rwlock};
    Pthread prober = nullptr;
    Require(scePthreadCreate(&prober, nullptr, ProbeRefusal, &probe, nullptr) == SCE_OK);
    Require(scePthreadJoin(prober, nullptr) == SCE_OK);
    Require(probe.result.load() == GUEST_EBUSY);
}

static void CheckReadUnlockFromAnotherThread() {
    PthreadRwlock rwlock = nullptr;
    Require(scePthreadRwlockInit(&rwlock, nullptr, "cross") == SCE_OK);

    Holder only{&rwlock, false};
    StartWithoutUnlock(only);
    UnlockFromAnotherThread(&rwlock);
    Require(scePthreadRwlockUnlock(&rwlock) == SCE_KERNEL_ERROR_EPERM);
    Require(scePthreadRwlockTrywrlock(&rwlock) == SCE_OK);
    Require(scePthreadRwlockUnlock(&rwlock) == SCE_OK);
    Finish(only);

    Holder unlockedElsewhere{&rwlock, false};
    Holder stillReading{&rwlock, false};
    StartWithoutUnlock(unlockedElsewhere);
    Start(stillReading);
    UnlockFromAnotherThread(&rwlock);
    Require(scePthreadRwlockTrywrlock(&rwlock) == SCE_KERNEL_ERROR_EBUSY);
    WaitingWriter afterBoth{&rwlock};
    StartWaitingWriter(afterBoth);
    RequireNewReadersRefused(&rwlock);
    Require(!afterBoth.acquired.load());
    Finish(stillReading);
    Require(scePthreadJoin(afterBoth.thread, nullptr) == SCE_OK);
    Finish(unlockedElsewhere);

    Holder waitedFor{&rwlock, false};
    StartWithoutUnlock(waitedFor);
    WaitingWriter woken{&rwlock};
    StartWaitingWriter(woken);
    RequireNewReadersRefused(&rwlock);
    Require(!woken.acquired.load());
    UnlockFromAnotherThread(&rwlock);
    Require(scePthreadJoin(woken.thread, nullptr) == SCE_OK);
    Finish(waitedFor);

    Require(scePthreadRwlockDestroy(&rwlock) == SCE_OK);
}

static void CheckStrayUnlockRaceWithWaitingWriter() {
    PthreadRwlock rwlock = nullptr;
    Require(scePthreadRwlockInit(&rwlock, nullptr, "stray") == SCE_OK);
    constexpr int rounds = 200;
    std::atomic<int> phase{0};
    std::atomic<int> waiterSeen{0};
    std::atomic<int> roundDone{0};
    std::atomic<int> strayResult{0};
    std::atomic<int> writerResult{0};
    std::atomic<int> readerResult{0};

    std::thread reader([&] {
        for (int round = 0; round < rounds; ++round) {
            while (phase.load(std::memory_order_acquire) < round * 4 + 1) std::this_thread::yield();
            Require(scePthreadRwlockRdlock(&rwlock) == SCE_OK);
            phase.store(round * 4 + 2, std::memory_order_release);
            while (phase.load(std::memory_order_acquire) < round * 4 + 3) std::this_thread::yield();
            readerResult.store(scePthreadRwlockUnlock(&rwlock), std::memory_order_release);
            while (phase.load(std::memory_order_acquire) < round * 4 + 4) std::this_thread::yield();
            roundDone.fetch_add(1, std::memory_order_release);
        }
    });

    std::thread stray([&] {
        for (int round = 0; round < rounds; ++round) {
            while (phase.load(std::memory_order_acquire) < round * 4 + 2) std::this_thread::yield();
            while (scePthreadRwlockTryrdlock(&rwlock) == SCE_OK) {
                Require(scePthreadRwlockUnlock(&rwlock) == SCE_OK);
                std::this_thread::yield();
            }
            waiterSeen.store(round + 1, std::memory_order_release);
            while (phase.load(std::memory_order_acquire) < round * 4 + 3) std::this_thread::yield();
            strayResult.store(scePthreadRwlockUnlock(&rwlock), std::memory_order_release);
            while (phase.load(std::memory_order_acquire) < round * 4 + 4) std::this_thread::yield();
            roundDone.fetch_add(1, std::memory_order_release);
        }
    });

    std::thread writer([&] {
        for (int round = 0; round < rounds; ++round) {
            while (phase.load(std::memory_order_acquire) < round * 4 + 2) std::this_thread::yield();
            const int r = scePthreadRwlockTimedwrlock(&rwlock, 2000000);
            if (r == SCE_OK) Require(scePthreadRwlockUnlock(&rwlock) == SCE_OK);
            writerResult.store(r, std::memory_order_release);
            while (phase.load(std::memory_order_acquire) < round * 4 + 4) std::this_thread::yield();
            roundDone.fetch_add(1, std::memory_order_release);
        }
    });

    for (int round = 0; round < rounds; ++round) {
        readerResult.store(-1, std::memory_order_relaxed);
        strayResult.store(-1, std::memory_order_relaxed);
        writerResult.store(-1, std::memory_order_relaxed);
        phase.store(round * 4 + 1, std::memory_order_release);
        while (waiterSeen.load(std::memory_order_acquire) < round + 1) std::this_thread::yield();
        phase.store(round * 4 + 3, std::memory_order_release);
        while (readerResult.load(std::memory_order_acquire) == -1 ||
               strayResult.load(std::memory_order_acquire) == -1 ||
               writerResult.load(std::memory_order_acquire) == -1) {
            std::this_thread::yield();
        }
        const int rRead = readerResult.load(std::memory_order_acquire);
        const int rStray = strayResult.load(std::memory_order_acquire);
        const int rWrite = writerResult.load(std::memory_order_acquire);
        Require(rWrite == SCE_OK);
        Require((rRead == SCE_OK && rStray == SCE_KERNEL_ERROR_EPERM) ||
                (rRead == SCE_KERNEL_ERROR_EPERM && rStray == SCE_OK));
        Require(scePthreadRwlockTrywrlock(&rwlock) == SCE_OK);
        Require(scePthreadRwlockUnlock(&rwlock) == SCE_OK);
        phase.store(round * 4 + 4, std::memory_order_release);
        while (roundDone.load(std::memory_order_acquire) < (round + 1) * 3) std::this_thread::yield();
    }

    reader.join();
    stray.join();
    writer.join();
    Require(scePthreadRwlockDestroy(&rwlock) == SCE_OK);
}

struct LockCycle {
    PthreadRwlock first = nullptr;
    PthreadRwlock second = nullptr;
    std::atomic<int> holding{0};
    std::atomic<bool> start{false};
    std::atomic<int> done{0};
};

static void* APS5_VABI ReadFirstThenWriteSecond(void* arg) {
    auto& cycle = *static_cast<LockCycle*>(arg);
    Require(scePthreadRwlockRdlock(&cycle.first) == SCE_OK);
    cycle.holding.fetch_add(1);
    while (!cycle.start.load()) std::this_thread::yield();
    Require(scePthreadRwlockWrlock(&cycle.second) == SCE_OK);
    Require(scePthreadRwlockUnlock(&cycle.second) == SCE_OK);
    Require(scePthreadRwlockUnlock(&cycle.first) == SCE_OK);
    cycle.done.fetch_add(1);
    return nullptr;
}

static void* APS5_VABI ReadSecondThenFirst(void* arg) {
    auto& cycle = *static_cast<LockCycle*>(arg);
    Require(scePthreadRwlockRdlock(&cycle.second) == SCE_OK);
    cycle.holding.fetch_add(1);
    while (!cycle.start.load()) std::this_thread::yield();
    Require(scePthreadRwlockRdlock(&cycle.first) == SCE_OK);
    Require(scePthreadRwlockUnlock(&cycle.first) == SCE_OK);
    Require(scePthreadRwlockTimedrdlock(&cycle.first, 1000000) == SCE_OK);
    Require(scePthreadRwlockUnlock(&cycle.first) == SCE_OK);
    Require(scePthreadRwlockTryrdlock(&cycle.first) == SCE_OK);
    Require(scePthreadRwlockUnlock(&cycle.first) == SCE_OK);
    Require(scePthreadRwlockUnlock(&cycle.second) == SCE_OK);
    cycle.done.fetch_add(1);
    return nullptr;
}

static void CheckReaderOfAnotherLockPassesWaitingWriter() {
    LockCycle cycle;
    Require(scePthreadRwlockInit(&cycle.first, nullptr, "cycle_a") == SCE_OK);
    Require(scePthreadRwlockInit(&cycle.second, nullptr, "cycle_b") == SCE_OK);
    Pthread threads[2]{};
    Require(scePthreadCreate(&threads[0], nullptr, ReadFirstThenWriteSecond, &cycle, nullptr) == SCE_OK);
    Require(scePthreadCreate(&threads[1], nullptr, ReadSecondThenFirst, &cycle, nullptr) == SCE_OK);
    while (cycle.holding.load() != 2) std::this_thread::yield();
    WaitingWriter writer{&cycle.first};
    StartWaitingWriter(writer);
    RequireNewReadersRefused(&cycle.first);
    cycle.start.store(true);
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (cycle.done.load() != 2 || !writer.acquired.load()) {
        Require(std::chrono::steady_clock::now() < limit);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    for (auto* thread : {threads[0], threads[1], writer.thread}) Require(scePthreadJoin(thread, nullptr) == SCE_OK);
    Require(scePthreadRwlockDestroy(&cycle.first) == SCE_OK);
    Require(scePthreadRwlockDestroy(&cycle.second) == SCE_OK);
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
    CheckConcurrentFastPaths();
    CheckRecursiveReaderWithWaitingWriter();
    CheckTimedWriterTimeoutWakesReaders();
    CheckReadUnlockFromAnotherThread();
    CheckStrayUnlockRaceWithWaitingWriter();
    CheckReaderOfAnotherLockPassesWaitingWriter();
}
