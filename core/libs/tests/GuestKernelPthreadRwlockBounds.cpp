#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Rwlock.hpp"
#include "prx/libkernel/Pthread/Posix/Common.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int PosixEperm = 1;
constexpr int PosixEdeadlk = 11;
constexpr int PosixEfault = 14;
constexpr int PosixEbusy = 16;
constexpr int PosixEinval = 22;
constexpr int PosixEagain = 35;
constexpr int PosixEtimedout = 60;

constexpr int SceKernelErrorEperm = static_cast<int>(0x80020001u);
constexpr int SceKernelErrorEdeadlk = static_cast<int>(0x8002000Bu);
constexpr int SceKernelErrorEfault = static_cast<int>(0x8002000Eu);
constexpr int SceKernelErrorEbusy = static_cast<int>(0x80020010u);
constexpr int SceKernelErrorEinval = static_cast<int>(0x80020016u);
constexpr int SceKernelErrorEtimedout = static_cast<int>(0x8002003Cu);

constexpr int ProcessPrivate = 0;
constexpr int RwlockTypeDefault = 1;
constexpr int RwlockTypeShared = 1;
constexpr int RwlockTypeExclusive = 2;

const auto DestroyedAttrMarker = reinterpret_cast<PthreadRwlockattr>(std::uintptr_t{1});
const auto DestroyedRwlockMarker = reinterpret_cast<PthreadRwlock>(std::uintptr_t{1});

void Require(bool condition) {
    if (!condition) {
        std::abort();
    }
}

template <typename TFunc>
bool ThrowsRuntimeError(TFunc func) {
    try {
        func();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

template <typename TFunc>
bool Faults(TFunc func) {
    try {
        func();
    } catch (const std::runtime_error& error) {
        return std::strstr(error.what(), "faults on") != nullptr;
    }
    return false;
}

template <typename TFunc>
bool Faults(const char* function, TFunc func) {
    constexpr const char* suffix = " called with an input the console module faults on";
    try {
        func();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        const std::size_t functionLength = std::strlen(function);
        return std::strncmp(message, function, functionLength) == 0
            && std::strncmp(message + functionLength, suffix, std::strlen(suffix)) == 0;
    }
    return false;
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

    PthreadRwlock* ReadOnlyNullSlot() {
        auto* slot = reinterpret_cast<PthreadRwlock*>(memory);
        *slot = nullptr;
        ProtectReadOnly();
        return slot;
    }

    PthreadRwlock* WritableSlot() const { return reinterpret_cast<PthreadRwlock*>(memory); }

    void ProtectReadOnly() {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(memory, page, PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(memory, page, PROT_READ) == 0);
#endif
    }

    void ProtectReadWrite() {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(memory, page, PAGE_READWRITE, &previous) != 0);
#else
        Require(mprotect(memory, page, PROT_READ | PROT_WRITE) == 0);
#endif
    }

private:
    char* memory = nullptr;
    std::size_t page = 0;
};

struct ThreadSyncContext {
    PthreadRwlock rwlock = nullptr;
    std::atomic<bool> held{false};
    std::atomic<bool> release{false};
};

void* APS5_VABI WriterWorker(void* arg) {
    auto* ctx = static_cast<ThreadSyncContext*>(arg);
    Require(pthread_rwlock_wrlock_nid_postfix(&ctx->rwlock) == 0);
    ctx->held.store(true, std::memory_order_release);
    while (!ctx->release.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
    Require(pthread_rwlock_unlock_nid_postfix(&ctx->rwlock) == 0);
    return nullptr;
}

struct MultiReaderContext {
    PthreadRwlock rwlock = nullptr;
    std::atomic<int> readersEntered{0};
    std::atomic<bool> release{false};
};

void* APS5_VABI ReaderWorker(void* arg) {
    auto* ctx = static_cast<MultiReaderContext*>(arg);
    Require(pthread_rwlock_rdlock_nid_postfix(&ctx->rwlock) == 0);
    ctx->readersEntered.fetch_add(1, std::memory_order_release);
    while (!ctx->release.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
    Require(pthread_rwlock_unlock_nid_postfix(&ctx->rwlock) == 0);
    return nullptr;
}

void TestRwlockattrLifecycleAndDefaults() {
    PthreadRwlockattr attr = nullptr;
    Require(pthread_rwlockattr_init_nid_postfix(&attr) == 0);
    Require(attr != nullptr);

    int pshared = -1;
    Require(pthread_rwlockattr_getpshared_nid_postfix(&attr, &pshared) == 0);
    Require(pshared == ProcessPrivate);

    pshared = -1;
    Require(scePthreadRwlockattrGetpshared(&attr, &pshared) == 0);
    Require(pshared == ProcessPrivate);

    int type = -1;
    Require(pthread_rwlockattr_gettype_np_nid_postfix(&attr, &type) == 0);
    Require(type == RwlockTypeDefault);

    type = -1;
    Require(scePthreadRwlockattrGettype(&attr, &type) == 0);
    Require(type == RwlockTypeDefault);

    Require(pthread_rwlockattr_destroy_nid_postfix(&attr) == 0);
    Require(attr == DestroyedAttrMarker);

    PthreadRwlockattr sceAttr = nullptr;
    Require(scePthreadRwlockattrInit(&sceAttr) == 0);
    Require(sceAttr != nullptr);
    Require(scePthreadRwlockattrDestroy(&sceAttr) == 0);
    Require(sceAttr == nullptr);
}

void TestRwlockattrTypeValidationAndBounds() {
    PthreadRwlockattr attr = nullptr;
    Require(pthread_rwlockattr_init_nid_postfix(&attr) == 0);
    Require(attr != nullptr);

    Require(pthread_rwlockattr_settype_np_nid_postfix(&attr, RwlockTypeShared) == 0);
    int type = -1;
    Require(pthread_rwlockattr_gettype_np_nid_postfix(&attr, &type) == 0);
    Require(type == RwlockTypeShared);

    Require(pthread_rwlockattr_settype_np_nid_postfix(&attr, RwlockTypeExclusive) == 0);
    Require(pthread_rwlockattr_gettype_np_nid_postfix(&attr, &type) == 0);
    Require(type == RwlockTypeExclusive);

    Require(scePthreadRwlockattrSettype(&attr, RwlockTypeShared) == 0);
    Require(scePthreadRwlockattrGettype(&attr, &type) == 0);
    Require(type == RwlockTypeShared);

    const int invalidTypes[] = {-1000, -1, 0, 3, 4, 10, 100, 9999};
    for (const int badType : invalidTypes) {
        Require(pthread_rwlockattr_settype_np_nid_postfix(&attr, badType) == PosixEinval);
        Require(pthread_rwlockattr_gettype_np_nid_postfix(&attr, &type) == 0);
        Require(type == RwlockTypeShared);

        Require(scePthreadRwlockattrSettype(&attr, badType) == SceKernelErrorEinval);
        Require(scePthreadRwlockattrGettype(&attr, &type) == 0);
        Require(type == RwlockTypeShared);
    }

    Require(pthread_rwlockattr_destroy_nid_postfix(&attr) == 0);
}

void TestRwlockattrPsharedValidationAndBounds() {
    PthreadRwlockattr attr = nullptr;
    Require(pthread_rwlockattr_init_nid_postfix(&attr) == 0);
    Require(attr != nullptr);

    Require(pthread_rwlockattr_setpshared_nid_postfix(&attr, ProcessPrivate) == 0);
    Require(scePthreadRwlockattrSetpshared(&attr, ProcessPrivate) == 0);

    const int invalidPshared[] = {-100, -1, 1, 2, 42, 100, 9999};
    for (const int badPshared : invalidPshared) {
        Require(pthread_rwlockattr_setpshared_nid_postfix(&attr, badPshared) == PosixEinval);
        Require(scePthreadRwlockattrSetpshared(&attr, badPshared) == SceKernelErrorEinval);

        int pshared = -1;
        Require(pthread_rwlockattr_getpshared_nid_postfix(&attr, &pshared) == 0);
        Require(pshared == ProcessPrivate);
    }

    Require(pthread_rwlockattr_destroy_nid_postfix(&attr) == 0);
}

void TestRwlockattrNullAndDestroyedPrecedence() {
    Require(ThrowsRuntimeError([] { return pthread_rwlockattr_init_nid_postfix(nullptr); }));
    Require(ThrowsRuntimeError([] { return pthread_rwlockattr_destroy_nid_postfix(nullptr); }));
    Require(ThrowsRuntimeError([] { int pshared = 0; return pthread_rwlockattr_getpshared_nid_postfix(nullptr, &pshared); }));
    Require(ThrowsRuntimeError([] { int type = 0; return pthread_rwlockattr_gettype_np_nid_postfix(nullptr, &type); }));
    Require(ThrowsRuntimeError([] { return pthread_rwlockattr_setpshared_nid_postfix(nullptr, ProcessPrivate); }));
    Require(ThrowsRuntimeError([] { return scePthreadRwlockattrInit(nullptr); }));
    Require(ThrowsRuntimeError([] { return scePthreadRwlockattrDestroy(nullptr); }));

    Require(pthread_rwlockattr_settype_np_nid_postfix(nullptr, RwlockTypeShared) == PosixEinval);
    Require(scePthreadRwlockattrSettype(nullptr, RwlockTypeShared) == SceKernelErrorEinval);

    PthreadRwlockattr attr = nullptr;
    Require(pthread_rwlockattr_init_nid_postfix(&attr) == 0);
    Require(attr != nullptr);

    Require(pthread_rwlockattr_getpshared_nid_postfix(&attr, nullptr) == PosixEfault);
    Require(pthread_rwlockattr_gettype_np_nid_postfix(&attr, nullptr) == PosixEfault);
    Require(scePthreadRwlockattrGetpshared(&attr, nullptr) == SceKernelErrorEfault);
    Require(scePthreadRwlockattrGettype(&attr, nullptr) == SceKernelErrorEfault);

    Require(pthread_rwlockattr_destroy_nid_postfix(&attr) == 0);
    Require(attr == DestroyedAttrMarker);

    Require(ThrowsRuntimeError([&] { return pthread_rwlockattr_destroy_nid_postfix(&attr); }));
    Require(ThrowsRuntimeError([&] { int type = 0; return pthread_rwlockattr_gettype_np_nid_postfix(&attr, &type); }));
    Require(pthread_rwlockattr_settype_np_nid_postfix(&attr, RwlockTypeShared) == PosixEinval);
    Require(scePthreadRwlockattrSettype(&attr, RwlockTypeShared) == SceKernelErrorEinval);
}

void TestRwlockInitAndDestroyLifecycle() {
    PthreadRwlock rwlock = nullptr;
    Require(pthread_rwlock_init_nid_postfix(&rwlock, nullptr) == 0);
    Require(rwlock != nullptr);

    Require(pthread_rwlock_destroy_nid_postfix(&rwlock) == 0);
    Require(rwlock == DestroyedRwlockMarker);

    Require(pthread_rwlock_destroy_nid_postfix(&rwlock) == PosixEinval);
    Require(scePthreadRwlockDestroy(&rwlock) == SceKernelErrorEinval);

    Require(pthread_rwlock_rdlock_nid_postfix(&rwlock) == PosixEinval);
    Require(pthread_rwlock_wrlock_nid_postfix(&rwlock) == PosixEinval);
    Require(pthread_rwlock_tryrdlock_nid_postfix(&rwlock) == PosixEinval);
    Require(pthread_rwlock_trywrlock_nid_postfix(&rwlock) == PosixEinval);
    Require(pthread_rwlock_reltimedrdlock_np_nid_postfix(&rwlock, 1000) == PosixEinval);
    Require(pthread_rwlock_reltimedwrlock_np_nid_postfix(&rwlock, 1000) == PosixEinval);
    Require(pthread_rwlock_unlock_nid_postfix(&rwlock) == PosixEinval);

    Require(scePthreadRwlockRdlock(&rwlock) == SceKernelErrorEinval);
    Require(scePthreadRwlockWrlock(&rwlock) == SceKernelErrorEinval);
    Require(scePthreadRwlockTryrdlock(&rwlock) == SceKernelErrorEinval);
    Require(scePthreadRwlockTrywrlock(&rwlock) == SceKernelErrorEinval);
    Require(scePthreadRwlockTimedrdlock(&rwlock, 1000) == SceKernelErrorEinval);
    Require(scePthreadRwlockTimedwrlock(&rwlock, 1000) == SceKernelErrorEinval);
    Require(scePthreadRwlockUnlock(&rwlock) == SceKernelErrorEinval);

    Require(ThrowsRuntimeError([] { return pthread_rwlock_init_nid_postfix(nullptr, nullptr); }));
    Require(Faults([] { return pthread_rwlock_destroy_nid_postfix(nullptr); }));
    Require(Faults("pthread_rwlock_rdlock_nid_postfix", [] { return pthread_rwlock_rdlock_nid_postfix(nullptr); }));
    Require(Faults("pthread_rwlock_wrlock_nid_postfix", [] { return pthread_rwlock_wrlock_nid_postfix(nullptr); }));
    Require(Faults("pthread_rwlock_tryrdlock_nid_postfix", [] { return pthread_rwlock_tryrdlock_nid_postfix(nullptr); }));
    Require(Faults("pthread_rwlock_trywrlock_nid_postfix", [] { return pthread_rwlock_trywrlock_nid_postfix(nullptr); }));
    Require(Faults("pthread_rwlock_unlock_nid_postfix", [] { return pthread_rwlock_unlock_nid_postfix(nullptr); }));
    Require(Faults("pthread_rwlock_timedrdlock_nid_postfix", [] { return pthread_rwlock_timedrdlock_nid_postfix(nullptr, nullptr); }));
    Require(Faults("pthread_rwlock_timedwrlock_nid_postfix", [] { return pthread_rwlock_timedwrlock_nid_postfix(nullptr, nullptr); }));
    Require(Faults("pthread_rwlock_reltimedrdlock_np_nid_postfix", [] { return pthread_rwlock_reltimedrdlock_np_nid_postfix(nullptr, 1000); }));
    Require(Faults("pthread_rwlock_reltimedwrlock_np_nid_postfix", [] { return pthread_rwlock_reltimedwrlock_np_nid_postfix(nullptr, 1000); }));
    Require(ThrowsRuntimeError([] { return scePthreadRwlockInit(nullptr, nullptr, nullptr); }));
    Require(ThrowsRuntimeError([] { return scePthreadRwlockDestroy(nullptr); }));
    Require(ThrowsRuntimeError([] { return scePthreadRwlockRdlock(nullptr); }));
    Require(ThrowsRuntimeError([] { return scePthreadRwlockWrlock(nullptr); }));
    Require(ThrowsRuntimeError([] { return scePthreadRwlockTryrdlock(nullptr); }));
    Require(ThrowsRuntimeError([] { return scePthreadRwlockTrywrlock(nullptr); }));
    Require(ThrowsRuntimeError([] { return scePthreadRwlockTimedrdlock(nullptr, 1000); }));
    Require(ThrowsRuntimeError([] { return scePthreadRwlockTimedwrlock(nullptr, 1000); }));
    Require(ThrowsRuntimeError([] { return scePthreadRwlockUnlock(nullptr); }));

    auto* const unreadable = reinterpret_cast<PthreadRwlock*>(std::uintptr_t{0x10});
    Require(pthread_rwlock_destroy_nid_postfix(unreadable) == PosixEfault);
    Require(scePthreadRwlockDestroy(unreadable) == SceKernelErrorEfault);
    PthreadRwlock unset = nullptr;
    Require(pthread_rwlock_destroy_nid_postfix(&unset) == 0 && unset == nullptr);
}

void TestRwlockSetNameBounds() {
    Require(ThrowsRuntimeError([] { return pthread_rwlock_setname_np_nid_postfix(nullptr, "WorkerRwlock"); }));

    PthreadRwlock uninit = nullptr;
    Require(ThrowsRuntimeError([&] { return pthread_rwlock_setname_np_nid_postfix(&uninit, "WorkerRwlock"); }));

    PthreadRwlock rwlock = nullptr;
    Require(pthread_rwlock_init_nid_postfix(&rwlock, nullptr) == 0);
    Require(rwlock != nullptr);

    Require(pthread_rwlock_setname_np_nid_postfix(&rwlock, nullptr) == PosixEinval);
    Require(pthread_rwlock_setname_np_nid_postfix(&rwlock, "WorkerRwlock") == 0);
    Require(pthread_rwlock_setname_np_nid_postfix(&rwlock, "WorkerRwlockRenamed") == PosixEagain);

    Require(pthread_rwlock_destroy_nid_postfix(&rwlock) == 0);
    Require(ThrowsRuntimeError([&] { return pthread_rwlock_setname_np_nid_postfix(&rwlock, "AfterDestroy"); }));
}

void TestRwlockLockingRecursionAndUnlockErrors() {
    PthreadRwlock rwlock = nullptr;
    Require(pthread_rwlock_init_nid_postfix(&rwlock, nullptr) == 0);
    Require(rwlock != nullptr);

    Require(pthread_rwlock_unlock_nid_postfix(&rwlock) == PosixEperm);
    Require(scePthreadRwlockUnlock(&rwlock) == SceKernelErrorEperm);

    Require(pthread_rwlock_wrlock_nid_postfix(&rwlock) == 0);

    Require(pthread_rwlock_tryrdlock_nid_postfix(&rwlock) == PosixEbusy);
    Require(pthread_rwlock_trywrlock_nid_postfix(&rwlock) == PosixEbusy);
    Require(scePthreadRwlockTryrdlock(&rwlock) == SceKernelErrorEbusy);
    Require(scePthreadRwlockTrywrlock(&rwlock) == SceKernelErrorEbusy);

    Require(scePthreadRwlockRdlock(&rwlock) == SceKernelErrorEdeadlk);
    Require(scePthreadRwlockWrlock(&rwlock) == SceKernelErrorEdeadlk);

    Require(scePthreadRwlockTimedrdlock(&rwlock, 1000) == SceKernelErrorEtimedout);
    Require(scePthreadRwlockTimedwrlock(&rwlock, 1000) == SceKernelErrorEtimedout);
    Require(pthread_rwlock_reltimedrdlock_np_nid_postfix(&rwlock, 1000) == PosixEtimedout);
    Require(pthread_rwlock_reltimedwrlock_np_nid_postfix(&rwlock, 1000) == PosixEtimedout);

    Require(pthread_rwlock_unlock_nid_postfix(&rwlock) == 0);
    Require(pthread_rwlock_unlock_nid_postfix(&rwlock) == PosixEperm);

    Require(pthread_rwlock_destroy_nid_postfix(&rwlock) == 0);
}

void TestRwlockTimedWaitTimespecBounds() {
    PthreadRwlock rwlock = nullptr;
    Require(pthread_rwlock_init_nid_postfix(&rwlock, nullptr) == 0);
    Require(rwlock != nullptr);

    Require(pthread_rwlock_timedrdlock_nid_postfix(&rwlock, nullptr) == 0);
    Require(pthread_rwlock_unlock_nid_postfix(&rwlock) == 0);

    Require(pthread_rwlock_timedwrlock_nid_postfix(&rwlock, nullptr) == 0);

    const KernelTimespec invalidNanosNegative{0, -1};
    Require(pthread_rwlock_timedrdlock_nid_postfix(&rwlock, &invalidNanosNegative) == PosixEinval);
    Require(pthread_rwlock_timedwrlock_nid_postfix(&rwlock, &invalidNanosNegative) == PosixEinval);

    const KernelTimespec invalidNanosLimit{0, 1000000000};
    Require(pthread_rwlock_timedrdlock_nid_postfix(&rwlock, &invalidNanosLimit) == PosixEinval);
    Require(pthread_rwlock_timedwrlock_nid_postfix(&rwlock, &invalidNanosLimit) == PosixEinval);

    const KernelTimespec pastTime{1, 0};
    Require(pthread_rwlock_timedrdlock_nid_postfix(&rwlock, &pastTime) == PosixEtimedout);
    Require(pthread_rwlock_timedwrlock_nid_postfix(&rwlock, &pastTime) == PosixEtimedout);

    Require(pthread_rwlock_unlock_nid_postfix(&rwlock) == 0);

    KernelTimespec now{};
    Require(clock_gettime_nid_postfix(0, &now) == 0);
    KernelTimespec futureTime{now.tv_sec + 2, now.tv_nsec};
    Require(pthread_rwlock_timedrdlock_nid_postfix(&rwlock, &futureTime) == 0);
    Require(pthread_rwlock_unlock_nid_postfix(&rwlock) == 0);

    Require(pthread_rwlock_timedwrlock_nid_postfix(&rwlock, &futureTime) == 0);
    Require(pthread_rwlock_unlock_nid_postfix(&rwlock) == 0);

    Require(pthread_rwlock_destroy_nid_postfix(&rwlock) == 0);
}

void TestPosixThreadDeadlineHelpers() {
    const auto unreadableLow = reinterpret_cast<const KernelTimespec*>(std::uintptr_t{0x10});
    const auto unreadablePage = reinterpret_cast<const KernelTimespec*>(std::uintptr_t{0x1000});

    std::uint64_t deadline = 0xA5A5A5A5A5A5A5A5ULL;
    Require(!PosixThread::AbsoluteDeadlineNanos(0, nullptr, &deadline));
    Require(deadline == 0xA5A5A5A5A5A5A5A5ULL);
    Require(!PosixThread::AbsoluteDeadlineNanos(0, unreadableLow, &deadline));
    Require(deadline == 0xA5A5A5A5A5A5A5A5ULL);
    Require(!PosixThread::AbsoluteDeadlineNanos(0, unreadablePage, &deadline));
    Require(deadline == 0xA5A5A5A5A5A5A5A5ULL);

    const KernelTimespec negativeNsec{10, -1};
    const KernelTimespec overflowNsec{10, 1000000000};
    Require(!PosixThread::AbsoluteDeadlineNanos(0, &negativeNsec, &deadline));
    Require(deadline == 0xA5A5A5A5A5A5A5A5ULL);
    Require(!PosixThread::AbsoluteDeadlineNanos(0, &overflowNsec, &deadline));
    Require(deadline == 0xA5A5A5A5A5A5A5A5ULL);

    KernelTimespec validTime{};
    Require(clock_gettime_nid_postfix(0, &validTime) == 0);
    validTime.tv_sec += 1;

    deadline = 0x5A5A5A5A5A5A5A5AULL;
    Require(!PosixThread::AbsoluteDeadlineNanos(-1, &validTime, &deadline));
    Require(deadline == 0x5A5A5A5A5A5A5A5AULL);

    constexpr auto relativeMax = std::numeric_limits<KernelUseconds>::max();
    constexpr std::int64_t relativeMaxSeconds = static_cast<std::int64_t>(relativeMax / 1000000) + 1;
    constexpr std::uint64_t relativeMaxMicros = static_cast<std::uint64_t>(relativeMax);

    constexpr std::int64_t horizonSeconds = 365LL * 24 * 3600;
    constexpr std::uint64_t horizonMaxMicros = static_cast<std::uint64_t>(horizonSeconds) * 1000000ULL;

    const KernelTimespec baseNow{10, 0};
    Require(PosixThread::WaitMicrosecondsBetween(baseNow, KernelTimespec{10, 1}, relativeMaxSeconds, relativeMaxMicros) == 1);
    Require(PosixThread::WaitMicrosecondsBetween(baseNow, KernelTimespec{10, 999}, relativeMaxSeconds, relativeMaxMicros) == 1);
    Require(PosixThread::WaitMicrosecondsBetween(baseNow, KernelTimespec{10, 1000}, relativeMaxSeconds, relativeMaxMicros) == 1);
    Require(PosixThread::WaitMicrosecondsBetween(baseNow, KernelTimespec{10, 1001}, relativeMaxSeconds, relativeMaxMicros) == 2);
    Require(PosixThread::WaitMicrosecondsBetween(baseNow, KernelTimespec{10, 0}, relativeMaxSeconds, relativeMaxMicros) == 0);
    Require(PosixThread::WaitMicrosecondsBetween(KernelTimespec{10, 500}, KernelTimespec{10, 499}, relativeMaxSeconds, relativeMaxMicros) == 0);
    Require(PosixThread::WaitMicrosecondsBetween(baseNow, KernelTimespec{8, 999999999}, relativeMaxSeconds, relativeMaxMicros) == 0);

    const KernelTimespec wrapNow{10, 999999999};
    Require(PosixThread::WaitMicrosecondsBetween(wrapNow, KernelTimespec{11, 0}, relativeMaxSeconds, relativeMaxMicros) == 1);
    Require(PosixThread::WaitMicrosecondsBetween(wrapNow, KernelTimespec{11, 0}, horizonSeconds, horizonMaxMicros) == 1);
    Require(PosixThread::WaitMicrosecondsBetween(KernelTimespec{10, 999999500}, KernelTimespec{11, 400}, horizonSeconds, horizonMaxMicros) == 1);

    Require(PosixThread::WaitMicrosecondsBetween(baseNow, KernelTimespec{10 + relativeMaxSeconds + 1, 0}, relativeMaxSeconds, relativeMaxMicros) == relativeMaxMicros);
    Require(PosixThread::WaitMicrosecondsBetween(baseNow, KernelTimespec{10 + relativeMaxSeconds, 0}, relativeMaxSeconds, relativeMaxMicros) == relativeMaxMicros);
    Require(PosixThread::WaitMicrosecondsBetween(baseNow, KernelTimespec{10 + horizonSeconds + 1, 0}, horizonSeconds, horizonMaxMicros) == horizonMaxMicros);
    Require(PosixThread::WaitMicrosecondsBetween(baseNow, KernelTimespec{10 + horizonSeconds, 500}, horizonSeconds, horizonMaxMicros) == horizonMaxMicros);

    constexpr std::int64_t minSec = std::numeric_limits<std::int64_t>::min();
    constexpr std::int64_t maxSec = std::numeric_limits<std::int64_t>::max();
    Require(PosixThread::WaitMicrosecondsBetween(KernelTimespec{minSec, 0}, KernelTimespec{minSec, 0}, horizonSeconds, horizonMaxMicros) == 0);
    Require(PosixThread::WaitMicrosecondsBetween(KernelTimespec{minSec, 0}, KernelTimespec{minSec, 1}, horizonSeconds, horizonMaxMicros) == 1);
    Require(PosixThread::WaitMicrosecondsBetween(KernelTimespec{minSec, 999999999}, KernelTimespec{minSec, 0}, horizonSeconds, horizonMaxMicros) == 0);
    Require(PosixThread::WaitMicrosecondsBetween(KernelTimespec{minSec, 0}, KernelTimespec{maxSec, 0}, horizonSeconds, horizonMaxMicros) == horizonMaxMicros);
    Require(PosixThread::WaitMicrosecondsBetween(KernelTimespec{maxSec, 0}, KernelTimespec{minSec, 999999999}, horizonSeconds, horizonMaxMicros) == 0);
    Require(PosixThread::WaitMicrosecondsBetween(KernelTimespec{0, 0}, KernelTimespec{minSec, 999999999}, horizonSeconds, horizonMaxMicros) == 0);
    Require(PosixThread::WaitMicrosecondsBetween(KernelTimespec{-10, 0}, KernelTimespec{maxSec, 0}, relativeMaxSeconds, relativeMaxMicros) == relativeMaxMicros);

    const KernelTimespec pastDeadline{1, 0};
    const std::uint64_t pastBaseBefore = TimedWait::DeadlineNanos(0);
    std::uint64_t pastDeadlineNanos = 0;
    Require(PosixThread::AbsoluteDeadlineNanos(0, &pastDeadline, &pastDeadlineNanos));
    const std::uint64_t pastBaseAfter = TimedWait::DeadlineNanos(0);
    Require(pastDeadlineNanos >= pastBaseBefore && pastDeadlineNanos <= pastBaseAfter);

    KernelTimespec now{};
    Require(clock_gettime_nid_postfix(0, &now) == 0);
    const KernelTimespec futureDeadline{now.tv_sec + 5, now.tv_nsec};
    const std::uint64_t futureBaseBefore = TimedWait::DeadlineNanos(0);
    std::uint64_t futureDeadlineNanos = 0;
    Require(PosixThread::AbsoluteDeadlineNanos(0, &futureDeadline, &futureDeadlineNanos));
    Require(futureDeadlineNanos > futureBaseBefore);

    const KernelTimespec farFuture{now.tv_sec + horizonSeconds + 100, now.tv_nsec};
    const std::uint64_t farBaseBefore = TimedWait::DeadlineNanos(0);
    std::uint64_t clampedDeadlineNanos = 0;
    Require(PosixThread::AbsoluteDeadlineNanos(0, &farFuture, &clampedDeadlineNanos));
    Require(clampedDeadlineNanos >= farBaseBefore + horizonMaxMicros * 1000ULL);
}

void TestRwlockThreadExclusionAndContention() {
    ThreadSyncContext sync;
    Require(pthread_rwlock_init_nid_postfix(&sync.rwlock, nullptr) == 0);
    Require(sync.rwlock != nullptr);

    Pthread worker = nullptr;
    Require(scePthreadCreate(&worker, nullptr, WriterWorker, &sync, nullptr) == 0);

    while (!sync.held.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }

    Require(pthread_rwlock_tryrdlock_nid_postfix(&sync.rwlock) == PosixEbusy);
    Require(pthread_rwlock_trywrlock_nid_postfix(&sync.rwlock) == PosixEbusy);
    Require(scePthreadRwlockTryrdlock(&sync.rwlock) == SceKernelErrorEbusy);
    Require(scePthreadRwlockTrywrlock(&sync.rwlock) == SceKernelErrorEbusy);

    Require(pthread_rwlock_reltimedrdlock_np_nid_postfix(&sync.rwlock, 1000) == PosixEtimedout);
    Require(pthread_rwlock_reltimedwrlock_np_nid_postfix(&sync.rwlock, 1000) == PosixEtimedout);
    Require(scePthreadRwlockTimedrdlock(&sync.rwlock, 1000) == SceKernelErrorEtimedout);
    Require(scePthreadRwlockTimedwrlock(&sync.rwlock, 1000) == SceKernelErrorEtimedout);

    sync.release.store(true, std::memory_order_release);
    Require(scePthreadJoin(worker, nullptr) == 0);

    Require(pthread_rwlock_trywrlock_nid_postfix(&sync.rwlock) == 0);
    Require(pthread_rwlock_unlock_nid_postfix(&sync.rwlock) == 0);

    MultiReaderContext readerSync;
    readerSync.rwlock = sync.rwlock;

    Pthread r1 = nullptr;
    Pthread r2 = nullptr;
    Require(scePthreadCreate(&r1, nullptr, ReaderWorker, &readerSync, nullptr) == 0);
    Require(scePthreadCreate(&r2, nullptr, ReaderWorker, &readerSync, nullptr) == 0);

    while (readerSync.readersEntered.load(std::memory_order_acquire) < 2) {
        std::this_thread::yield();
    }

    Require(pthread_rwlock_tryrdlock_nid_postfix(&readerSync.rwlock) == 0);
    Require(pthread_rwlock_trywrlock_nid_postfix(&readerSync.rwlock) == PosixEbusy);
    Require(pthread_rwlock_unlock_nid_postfix(&readerSync.rwlock) == 0);

    readerSync.release.store(true, std::memory_order_release);
    Require(scePthreadJoin(r1, nullptr) == 0);
    Require(scePthreadJoin(r2, nullptr) == 0);

    Require(pthread_rwlock_destroy_nid_postfix(&sync.rwlock) == 0);
}

void TestRwlockLockPointerFaults() {
    GuardPage guard;
    const KernelTimespec future{4102444800LL, 0};
    const auto checkFaults = [&](PthreadRwlock* rwlock) {
        const auto check = [&](const char* function, auto call) {
            errno = 71;
            Require(Faults(function, call) && errno == 71);
        };
        check("pthread_rwlock_rdlock_nid_postfix", [&] { return pthread_rwlock_rdlock_nid_postfix(rwlock); });
        check("pthread_rwlock_wrlock_nid_postfix", [&] { return pthread_rwlock_wrlock_nid_postfix(rwlock); });
        check("pthread_rwlock_tryrdlock_nid_postfix", [&] { return pthread_rwlock_tryrdlock_nid_postfix(rwlock); });
        check("pthread_rwlock_trywrlock_nid_postfix", [&] { return pthread_rwlock_trywrlock_nid_postfix(rwlock); });
        check("pthread_rwlock_timedrdlock_nid_postfix", [&] { return pthread_rwlock_timedrdlock_nid_postfix(rwlock, &future); });
        check("pthread_rwlock_timedwrlock_nid_postfix", [&] { return pthread_rwlock_timedwrlock_nid_postfix(rwlock, &future); });
        check("pthread_rwlock_timedrdlock_nid_postfix", [&] { return pthread_rwlock_timedrdlock_nid_postfix(rwlock, nullptr); });
        check("pthread_rwlock_timedwrlock_nid_postfix", [&] { return pthread_rwlock_timedwrlock_nid_postfix(rwlock, nullptr); });
        check("pthread_rwlock_reltimedrdlock_np_nid_postfix", [&] { return pthread_rwlock_reltimedrdlock_np_nid_postfix(rwlock, 1000); });
        check("pthread_rwlock_reltimedwrlock_np_nid_postfix", [&] { return pthread_rwlock_reltimedwrlock_np_nid_postfix(rwlock, 1000); });
        check("pthread_rwlock_unlock_nid_postfix", [&] { return pthread_rwlock_unlock_nid_postfix(rwlock); });
        check("scePthreadRwlockRdlock", [&] { return scePthreadRwlockRdlock(rwlock); });
        check("scePthreadRwlockWrlock", [&] { return scePthreadRwlockWrlock(rwlock); });
        check("scePthreadRwlockTryrdlock", [&] { return scePthreadRwlockTryrdlock(rwlock); });
        check("scePthreadRwlockTrywrlock", [&] { return scePthreadRwlockTrywrlock(rwlock); });
        check("scePthreadRwlockTimedrdlock", [&] { return scePthreadRwlockTimedrdlock(rwlock, 1000); });
        check("scePthreadRwlockTimedwrlock", [&] { return scePthreadRwlockTimedwrlock(rwlock, 1000); });
        check("scePthreadRwlockUnlock", [&] { return scePthreadRwlockUnlock(rwlock); });
    };

    checkFaults(reinterpret_cast<PthreadRwlock*>(std::uintptr_t{0x10}));
    checkFaults(static_cast<PthreadRwlock*>(guard.Unreadable()));
    checkFaults(reinterpret_cast<PthreadRwlock*>(static_cast<char*>(guard.Unreadable()) - sizeof(PthreadRwlock) / 2));

    PthreadRwlock* const readOnly = guard.ReadOnlyNullSlot();
    const auto checkEfault = [&](auto call) {
        errno = 71;
        Require(call() && *readOnly == nullptr && errno == 71);
    };
    checkEfault([&] { return pthread_rwlock_rdlock_nid_postfix(readOnly) == PosixEfault; });
    checkEfault([&] { return pthread_rwlock_wrlock_nid_postfix(readOnly) == PosixEfault; });
    checkEfault([&] { return pthread_rwlock_tryrdlock_nid_postfix(readOnly) == PosixEfault; });
    checkEfault([&] { return pthread_rwlock_trywrlock_nid_postfix(readOnly) == PosixEfault; });
    checkEfault([&] { return pthread_rwlock_timedrdlock_nid_postfix(readOnly, &future) == PosixEfault; });
    checkEfault([&] { return pthread_rwlock_timedwrlock_nid_postfix(readOnly, &future) == PosixEfault; });
    checkEfault([&] { return pthread_rwlock_timedrdlock_nid_postfix(readOnly, nullptr) == PosixEfault; });
    checkEfault([&] { return pthread_rwlock_timedwrlock_nid_postfix(readOnly, nullptr) == PosixEfault; });
    checkEfault([&] { return pthread_rwlock_reltimedrdlock_np_nid_postfix(readOnly, 1000) == PosixEfault; });
    checkEfault([&] { return pthread_rwlock_reltimedwrlock_np_nid_postfix(readOnly, 1000) == PosixEfault; });
    Require(pthread_rwlock_unlock_nid_postfix(readOnly) == PosixEinval && *readOnly == nullptr && errno == 71);
    checkEfault([&] { return scePthreadRwlockRdlock(readOnly) == SceKernelErrorEfault; });
    checkEfault([&] { return scePthreadRwlockWrlock(readOnly) == SceKernelErrorEfault; });
    checkEfault([&] { return scePthreadRwlockTryrdlock(readOnly) == SceKernelErrorEfault; });
    checkEfault([&] { return scePthreadRwlockTrywrlock(readOnly) == SceKernelErrorEfault; });
    checkEfault([&] { return scePthreadRwlockTimedrdlock(readOnly, 1000) == SceKernelErrorEfault; });
    checkEfault([&] { return scePthreadRwlockTimedwrlock(readOnly, 1000) == SceKernelErrorEfault; });
    Require(scePthreadRwlockUnlock(readOnly) == SceKernelErrorEinval && *readOnly == nullptr && errno == 71);

    guard.ProtectReadWrite();
    PthreadRwlock* const initialized = guard.WritableSlot();
    Require(pthread_rwlock_init_nid_postfix(initialized, nullptr) == 0);
    Require(*initialized != nullptr);
    guard.ProtectReadOnly();
    Require(pthread_rwlock_rdlock_nid_postfix(initialized) == 0);
    Require(pthread_rwlock_unlock_nid_postfix(initialized) == 0);
    Require(scePthreadRwlockWrlock(initialized) == 0);
    Require(scePthreadRwlockUnlock(initialized) == 0);
    guard.ProtectReadWrite();
    Require(pthread_rwlock_destroy_nid_postfix(initialized) == 0);

#ifdef _WIN32
    for (std::uintptr_t address : {std::uintptr_t{0x00007FFFFFFFFFFFULL}, std::uintptr_t{0x8000000000000000ULL}, std::uintptr_t{0xFFFFFFFFFFFFFF00ULL}}) {
        checkFaults(reinterpret_cast<PthreadRwlock*>(address));
    }
#endif
}

} // namespace

int main() {
    TestRwlockattrLifecycleAndDefaults();
    TestRwlockattrTypeValidationAndBounds();
    TestRwlockattrPsharedValidationAndBounds();
    TestRwlockattrNullAndDestroyedPrecedence();
    TestRwlockInitAndDestroyLifecycle();
    TestRwlockLockPointerFaults();
    TestRwlockSetNameBounds();
    TestRwlockLockingRecursionAndUnlockErrors();
    TestRwlockTimedWaitTimespecBounds();
    TestPosixThreadDeadlineHelpers();
    TestRwlockThreadExclusionAndContention();
    return 0;
}
