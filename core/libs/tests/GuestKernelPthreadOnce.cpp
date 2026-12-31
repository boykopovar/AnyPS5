#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include "SceTypes.hpp"
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <stdexcept>
#include <string_view>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif
#ifdef __linux__
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#endif

static void Require(bool condition) {
    if (!condition) {
        std::abort();
    }
}

template<typename TCall>
static bool Faults(TCall call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::string_view(error.what()).find("faults on") != std::string_view::npos;
    }
    return false;
}

static constexpr unsigned THREAD_COUNT = 16;
static constexpr int POSIX_EINVAL = 22;
static constexpr int POSIX_EFAULT = 14;

class OnceFaultPages {
public:
    OnceFaultPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        memory = static_cast<char*>(VirtualAlloc(nullptr, 2 * size, MEM_RESERVE | MEM_COMMIT, PAGE_READONLY));
        Require(memory != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(memory + size, size, PAGE_NOACCESS, &previous) != 0);
#else
        const long pageSize = sysconf(_SC_PAGESIZE);
        Require(pageSize > 0);
        size = static_cast<std::size_t>(pageSize);
        memory = static_cast<char*>(mmap(nullptr, 2 * size, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        Require(memory != MAP_FAILED);
        Require(mprotect(memory + size, size, PROT_NONE) == 0);
#endif
    }

    ~OnceFaultPages() {
#ifdef _WIN32
        VirtualFree(memory, 0, MEM_RELEASE);
#else
        munmap(memory, 2 * size);
#endif
    }

    void ProtectReadOnly() {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(memory, size, PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(memory, size, PROT_READ) == 0);
#endif
    }

    void ProtectReadWrite() {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(memory, size, PAGE_READWRITE, &previous) != 0);
#else
        Require(mprotect(memory, size, PROT_READ | PROT_WRITE) == 0);
#endif
    }

    void* ReadOnly() const { return memory; }
    void* Unreadable() const { return memory + size; }

private:
    char* memory = nullptr;
    std::size_t size = 0;
};

static void APS5_VABI DummyInit() {}

static int gSinglePosixCalls = 0;
static int gSinglePosixValue = 0;
static void APS5_VABI SinglePosixInit() {
    ++gSinglePosixCalls;
    gSinglePosixValue = 42;
}

static int gSecondaryPosixCalls = 0;
static void APS5_VABI SecondaryPosixInit() {
    ++gSecondaryPosixCalls;
}

static int gSingleSceCalls = 0;
static int gSingleSceValue = 0;
static void APS5_VABI SingleSceInit() {
    ++gSingleSceCalls;
    gSingleSceValue = 84;
}

static int gSecondarySceCalls = 0;
static void APS5_VABI SecondarySceInit() {
    ++gSecondarySceCalls;
}

static GuestOnce gConcurrentPosixControl{};
static std::atomic<int> gPosixStartGate{0};
static std::atomic<int> gPosixInitCalls{0};
static std::atomic<int> gPosixWorkerCompletions{0};
static int gPosixPublishedPayload = 0;

static void APS5_VABI ConcurrentPosixInit() {
    gPosixInitCalls.fetch_add(1, std::memory_order_relaxed);
    gPosixPublishedPayload = 0x12345678;
    std::this_thread::yield();
}

static void* APS5_VABI PosixConcurrencyWorker(void*) {
    gPosixStartGate.fetch_add(1, std::memory_order_release);
    while (gPosixStartGate.load(std::memory_order_acquire) < static_cast<int>(THREAD_COUNT)) {
        std::this_thread::yield();
    }
    const int rc = pthread_once_nid_postfix(&gConcurrentPosixControl, ConcurrentPosixInit);
    Require(rc == 0);
    Require(gPosixPublishedPayload == 0x12345678);
    gPosixWorkerCompletions.fetch_add(1, std::memory_order_release);
    return nullptr;
}

static int32_t gConcurrentSceControl = 0;
static std::atomic<int> gSceStartGate{0};
static std::atomic<int> gSceInitCalls{0};
static std::atomic<int> gSceWorkerCompletions{0};
static int gScePublishedPayload = 0;

static void APS5_VABI ConcurrentSceInit() {
    gSceInitCalls.fetch_add(1, std::memory_order_relaxed);
    gScePublishedPayload = 0x87654321;
    std::this_thread::yield();
}

static void* APS5_VABI SceConcurrencyWorker(void*) {
    gSceStartGate.fetch_add(1, std::memory_order_release);
    while (gSceStartGate.load(std::memory_order_acquire) < static_cast<int>(THREAD_COUNT)) {
        std::this_thread::yield();
    }
    const int rc = scePthreadOnce(&gConcurrentSceControl, ConcurrentSceInit);
    Require(rc == 0);
    Require(gScePublishedPayload == 0x87654321);
    gSceWorkerCompletions.fetch_add(1, std::memory_order_release);
    return nullptr;
}

static GuestOnce gOuterControl{};
static GuestOnce gInnerControl{};
static int gOuterValue = 0;
static int gInnerValue = 0;

static void APS5_VABI InnerInit() {
    gInnerValue = 777;
}

static void APS5_VABI OuterInit() {
    gOuterValue = 333;
    const int rc = pthread_once_nid_postfix(&gInnerControl, InnerInit);
    Require(rc == 0);
}

static GuestOnce gRetryControl{};
static int gRetryAttempts = 0;
static int gRetryFinalPayload = 0;

static void APS5_VABI RetryInit() {
    ++gRetryAttempts;
    if (gRetryAttempts == 1) {
        throw 999;
    }
    gRetryFinalPayload = 555;
}

static void TestInvalidArguments() {
    Require(pthread_once_nid_postfix(nullptr, DummyInit) == POSIX_EINVAL);
    GuestOnce validCtrl{};
    Require(pthread_once_nid_postfix(&validCtrl, nullptr) == POSIX_EINVAL);
    Require(pthread_once_nid_postfix(nullptr, nullptr) == POSIX_EINVAL);

    GuestOnce invalidState3{3, nullptr};
    Require(pthread_once_nid_postfix(&invalidState3, DummyInit) == POSIX_EINVAL);

    for (const int state : {-1000, -50, -1, 3, 4, 10, 42, 100, 9999}) {
        GuestOnce badOnce{state, nullptr};
        Require(pthread_once_nid_postfix(&badOnce, DummyInit) == POSIX_EINVAL);
    }

    Require(scePthreadOnce(nullptr, DummyInit) == SCE_KERNEL_ERROR_EINVAL);
    int32_t validSce = 0;
    Require(scePthreadOnce(&validSce, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadOnce(nullptr, nullptr) == SCE_KERNEL_ERROR_EINVAL);
}

static void TestSingleThreadExecution() {
    GuestOnce posixCtrl{};
    Require(posixCtrl.state == 0);
    Require(pthread_once_nid_postfix(&posixCtrl, SinglePosixInit) == 0);
    Require(gSinglePosixCalls == 1);
    Require(gSinglePosixValue == 42);
    Require(posixCtrl.state == 1);

    Require(pthread_once_nid_postfix(&posixCtrl, SinglePosixInit) == 0);
    Require(gSinglePosixCalls == 1);

    Require(pthread_once_nid_postfix(&posixCtrl, SecondaryPosixInit) == 0);
    Require(gSecondaryPosixCalls == 0);

    int32_t sceCtrl = 0;
    Require(scePthreadOnce(&sceCtrl, SingleSceInit) == 0);
    Require(gSingleSceCalls == 1);
    Require(gSingleSceValue == 84);
    Require(sceCtrl == 1);

    Require(scePthreadOnce(&sceCtrl, SingleSceInit) == 0);
    Require(gSingleSceCalls == 1);

    Require(scePthreadOnce(&sceCtrl, SecondarySceInit) == 0);
    Require(gSecondarySceCalls == 0);
}

static void TestPosixConcurrency() {
    std::array<Pthread, THREAD_COUNT> threads{};
    for (auto& thread : threads) {
        Require(scePthreadCreate(&thread, nullptr, PosixConcurrencyWorker, nullptr, "posix_once") == 0);
    }
    for (auto& thread : threads) {
        Require(scePthreadJoin(thread, nullptr) == 0);
    }
    Require(gPosixInitCalls.load(std::memory_order_acquire) == 1);
    Require(gPosixWorkerCompletions.load(std::memory_order_acquire) == static_cast<int>(THREAD_COUNT));
    Require(gConcurrentPosixControl.state == 1);
    Require(pthread_once_nid_postfix(&gConcurrentPosixControl, ConcurrentPosixInit) == 0);
    Require(gPosixInitCalls.load(std::memory_order_acquire) == 1);
}

static void TestSceConcurrency() {
    std::array<Pthread, THREAD_COUNT> threads{};
    for (auto& thread : threads) {
        Require(scePthreadCreate(&thread, nullptr, SceConcurrencyWorker, nullptr, "sce_once") == 0);
    }
    for (auto& thread : threads) {
        Require(scePthreadJoin(thread, nullptr) == 0);
    }
    Require(gSceInitCalls.load(std::memory_order_acquire) == 1);
    Require(gSceWorkerCompletions.load(std::memory_order_acquire) == static_cast<int>(THREAD_COUNT));
    Require(gConcurrentSceControl == 1);
    Require(scePthreadOnce(&gConcurrentSceControl, ConcurrentSceInit) == 0);
    Require(gSceInitCalls.load(std::memory_order_acquire) == 1);
}

static void TestNestedOnce() {
    Require(pthread_once_nid_postfix(&gOuterControl, OuterInit) == 0);
    Require(gOuterValue == 333);
    Require(gInnerValue == 777);
    Require(gOuterControl.state == 1);
    Require(gInnerControl.state == 1);
}

static void TestExceptionRetry() {
    Require(gRetryControl.state == 0);
    bool caughtException = false;
    try {
        pthread_once_nid_postfix(&gRetryControl, RetryInit);
    } catch (int val) {
        caughtException = (val == 999);
    }
    Require(caughtException);
    Require(gRetryAttempts == 1);
    Require(gRetryControl.state == 0);

    Require(pthread_once_nid_postfix(&gRetryControl, RetryInit) == 0);
    Require(gRetryAttempts == 2);
    Require(gRetryFinalPayload == 555);
    Require(gRetryControl.state == 1);
}

static int gFaultInitCalls = 0;
static void APS5_VABI FaultInit() {
    ++gFaultInitCalls;
}

static OnceFaultPages* gFreezeDuringInitPages = nullptr;
static int gFreezeDuringInitCalls = 0;
static std::atomic<bool> gFreezeEntered{false};
static std::atomic<bool> gFreezeRelease{false};
static void APS5_VABI FreezeDuringInit() {
    ++gFreezeDuringInitCalls;
    gFreezeEntered.store(true, std::memory_order_release);
    while (!gFreezeRelease.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
    gFreezeDuringInitPages->ProtectReadOnly();
}

template<typename TCall>
static void TestCompletionFailure(OnceFaultPages& pages, TCall call, int expected) {
    gFreezeDuringInitPages = &pages;
    gFreezeDuringInitCalls = 0;
    gFreezeEntered.store(false, std::memory_order_relaxed);
    gFreezeRelease.store(false, std::memory_order_relaxed);
    int waiterResult = 0;
    std::thread waiter([&] {
        while (!gFreezeEntered.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        std::thread releaser([] {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            gFreezeRelease.store(true, std::memory_order_release);
        });
        waiterResult = call(FaultInit);
        releaser.join();
    });
    errno = 71;
    Require(call(FreezeDuringInit) == expected);
    Require(errno == 71);
    waiter.join();
    Require(waiterResult == expected);
    Require(gFreezeDuringInitCalls == 1);
    Require(gFaultInitCalls == 1);
    errno = 71;
    Require(call(FaultInit) == expected);
    Require(errno == 71);
    Require(gFaultInitCalls == 1);
    gFreezeDuringInitPages = nullptr;
    pages.ProtectReadWrite();
}

static void TestFaultArguments() {
    OnceFaultPages pages;
    Require(Faults([] { pthread_once_nid_postfix(reinterpret_cast<GuestOnce*>(0x10), FaultInit); }));
    Require(Faults([&] { pthread_once_nid_postfix(static_cast<GuestOnce*>(pages.Unreadable()), FaultInit); }));

    auto* const control = static_cast<GuestOnce*>(pages.ReadOnly());
    Require(Faults([&] { pthread_once_nid_postfix(control, FaultInit); }));
    Require(gFaultInitCalls == 0);

    pages.ProtectReadWrite();
    Require(pthread_once_nid_postfix(control, FaultInit) == 0);
    Require(gFaultInitCalls == 1);
    Require(control->state == 1);

    pages.ProtectReadOnly();
    errno = 71;
    Require(pthread_once_nid_postfix(control, FaultInit) == 0);
    Require(errno == 71);
    Require(gFaultInitCalls == 1);
    pages.ProtectReadWrite();

    control->state = 0;
    TestCompletionFailure(pages, [&](auto init) { return pthread_once_nid_postfix(control, init); }, POSIX_EFAULT);
    Require(control->state == 2);

    OnceFaultPages scePages;
    gFaultInitCalls = 0;
    errno = 71;
    Require(scePthreadOnce(reinterpret_cast<int32_t*>(0x10), FaultInit) == SCE_KERNEL_ERROR_EFAULT);
    Require(errno == 71);

    errno = 71;
    Require(scePthreadOnce(static_cast<int32_t*>(scePages.Unreadable()), FaultInit) == SCE_KERNEL_ERROR_EFAULT);
    Require(errno == 71);

    auto* const sceControl = static_cast<int32_t*>(scePages.ReadOnly());
    errno = 71;
    Require(scePthreadOnce(sceControl, FaultInit) == SCE_KERNEL_ERROR_EFAULT);
    Require(errno == 71);
    Require(gFaultInitCalls == 0);

    scePages.ProtectReadWrite();
    errno = 71;
    Require(scePthreadOnce(sceControl, FaultInit) == 0);
    Require(errno == 71);
    Require(gFaultInitCalls == 1);
    Require(*sceControl == 1);

    scePages.ProtectReadOnly();
    errno = 71;
    Require(scePthreadOnce(sceControl, FaultInit) == 0);
    Require(errno == 71);
    Require(gFaultInitCalls == 1);

    scePages.ProtectReadWrite();
    *sceControl = 0;
    TestCompletionFailure(scePages, [&](auto init) { return scePthreadOnce(sceControl, init); }, SCE_KERNEL_ERROR_EFAULT);
    Require(*sceControl == 2);
}

#ifdef __linux__
static void RefuseGuestWrites() {
    sock_filter filter[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_process_vm_writev, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
    sock_fprog program{static_cast<unsigned short>(sizeof(filter) / sizeof(filter[0])), filter};
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0 || syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, SECCOMP_FILTER_FLAG_TSYNC, &program) != 0) _exit(2);
}

static void APS5_VABI RefuseWritesDuringInit() {
    gFreezeEntered.store(true, std::memory_order_release);
    while (!gFreezeRelease.load(std::memory_order_acquire)) std::this_thread::yield();
    RefuseGuestWrites();
}

static void APS5_VABI RefuseWritesAndThrowDuringInit() {
    RefuseWritesDuringInit();
    throw 999;
}

static bool WriteThrows(GuestOnce* control, void (APS5_VABI *init)()) {
    try {
        pthread_once_nid_postfix(control, init);
    } catch (const std::runtime_error& error) {
        return std::string_view(error.what()).find("process_vm_writev") != std::string_view::npos;
    }
    return false;
}

template<typename TBody>
static void InChild(TBody body) {
    const pid_t child = fork();
    Require(child >= 0);
    if (child == 0) {
        alarm(10);
        body();
        _exit(0);
    }
    int status = 0;
    Require(waitpid(child, &status, 0) == child);
    Require(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

static void TestThrowingWriteReleasesWaiter(void (APS5_VABI *init)()) {
    GuestOnce control{};
    int waiterResult = 0;
    std::thread waiter([&] {
        while (!gFreezeEntered.load(std::memory_order_acquire)) std::this_thread::yield();
        std::thread releaser([] {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            gFreezeRelease.store(true, std::memory_order_release);
        });
        waiterResult = pthread_once_nid_postfix(&control, FaultInit);
        releaser.join();
    });
    Require(WriteThrows(&control, init));
    waiter.join();
    Require(waiterResult == POSIX_EFAULT);
    Require(pthread_once_nid_postfix(&control, FaultInit) == POSIX_EFAULT);
    Require(gFaultInitCalls == 0 && control.state == 2);
}

static void TestThrowingWrites() {
    InChild([] {
        RefuseGuestWrites();
        GuestOnce control{};
        Require(WriteThrows(&control, FaultInit));
        Require(WriteThrows(&control, FaultInit));
        Require(gFaultInitCalls == 0 && control.state == 0);
    });
    InChild([] { TestThrowingWriteReleasesWaiter(RefuseWritesDuringInit); });
    InChild([] { TestThrowingWriteReleasesWaiter(RefuseWritesAndThrowDuringInit); });
}
#endif

int main() {
#ifdef __linux__
    if (std::getenv("APS5_GUEST_COPY_SYSCALL") != nullptr) TestThrowingWrites();
#endif
    TestInvalidArguments();
    TestFaultArguments();
    TestSingleThreadExecution();
    TestPosixConcurrency();
    TestSceConcurrency();
    TestNestedOnce();
    TestExceptionRetry();
    return 0;
}
