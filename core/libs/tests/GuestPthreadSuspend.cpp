#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Mutex.hpp"
#ifdef _WIN32
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libkernel/Pthread/include/Cancel.hpp"
#include "prx/libkernel/Pthread/include/Cond.hpp"
#include <array>
#include <cstring>
#include <windows.h>
#endif
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>

static constexpr int SCE_OK = 0;
static constexpr int GUEST_ESRCH = 3;
static constexpr int GUEST_EDEADLK = 11;
static constexpr int GUEST_EINVAL = 22;
static constexpr int ROUNDS = 40;
static constexpr int GUEST_STEPS = 20000;
static constexpr auto STOPPED_WINDOW = std::chrono::milliseconds(10);
static constexpr auto PROGRESS_LIMIT = std::chrono::seconds(5);
static constexpr KernelUseconds TIMEDLOCK_USEC = 20000000;
static void* const FINISHED = reinterpret_cast<void*>(std::uintptr_t{7});
static void* const CANCELED = reinterpret_cast<void*>(std::uintptr_t{1});

static void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::abort();
    }
}

struct Worker {
    std::atomic<std::uint64_t> progress{0};
    std::atomic<bool> stop{false};
};

static void* APS5_VABI Record(void* opaque) {
    static_cast<Worker*>(opaque)->progress.fetch_add(1);
    return FINISHED;
}

static void* APS5_VABI Spin(void* opaque) {
    auto* worker = static_cast<Worker*>(opaque);
    while (!worker->stop.load()) worker->progress.fetch_add(1);
    return FINISHED;
}

static void* APS5_VABI Nap(void* opaque) {
    auto* worker = static_cast<Worker*>(opaque);
    while (!worker->stop.load()) {
        sceKernelUsleep_nid_postfix(200);
        worker->progress.fetch_add(1);
    }
    return FINISHED;
}

static void* APS5_VABI Rename(void* opaque) {
    auto* worker = static_cast<Worker*>(opaque);
    while (!worker->stop.load()) {
        Require(scePthreadRename(scePthreadSelf(), (worker->progress.load() & 1) != 0 ? "rename-a" : "rename-b") == SCE_OK, "scePthreadRename failed in the worker");
        for (int step = 0; step < GUEST_STEPS && !worker->stop.load(); ++step) worker->progress.fetch_add(1);
    }
    return FINISHED;
}

static void WaitForProgress(const Worker& worker, std::uint64_t after, const char* message) {
    const auto deadline = std::chrono::steady_clock::now() + PROGRESS_LIMIT;
    while (worker.progress.load() <= after) {
        Require(std::chrono::steady_clock::now() < deadline, message);
        std::this_thread::yield();
    }
}

static void ReportsErrors() {
    Require(pthread_suspend_np_nid_postfix(nullptr) == GUEST_EINVAL, "pthread_suspend_np accepted a null thread");
    Require(pthread_suspend_np_nid_postfix(scePthreadSelf()) == GUEST_EDEADLK, "pthread_suspend_np suspended the calling thread");
    Worker worker;
    Pthread joined = nullptr;
    Require(scePthreadCreate(&joined, nullptr, Record, &worker, "joined") == SCE_OK, "scePthreadCreate failed");
    Require(scePthreadJoin(joined, nullptr) == SCE_OK, "scePthreadJoin failed");
    Require(pthread_suspend_np_nid_postfix(joined) == GUEST_ESRCH, "pthread_suspend_np found a joined thread");
}

static void KeepsCreatedSuspendedThreadParked() {
    Worker worker;
    PthreadAttr attr = nullptr;
    Require(pthread_attr_init_nid_postfix(&attr) == 0, "pthread_attr_init failed");
    Require(pthread_attr_setcreatesuspend_np_nid_postfix(&attr) == 0, "pthread_attr_setcreatesuspend_np failed");
    Pthread thread = nullptr;
    Require(pthread_create_nid_postfix(&thread, &attr, Record, &worker) == 0, "pthread_create of a suspended thread failed");
    Require(pthread_attr_destroy_nid_postfix(&attr) == 0, "pthread_attr_destroy failed");
    Require(pthread_suspend_np_nid_postfix(thread) == 0, "pthread_suspend_np of a thread created suspended failed");
    std::this_thread::sleep_for(STOPPED_WINDOW);
    Require(worker.progress.load() == 0, "a thread created suspended ran after pthread_suspend_np");
    Require(pthread_resume_np_nid_postfix(thread) == 0, "pthread_resume_np failed");
    void* result = nullptr;
    Require(scePthreadJoin(thread, &result) == SCE_OK && result == FINISHED && worker.progress.load() == 1, "the resumed thread did not run once");
}

static void SuspendsRunningThread(PthreadEntry entry, const char* name, bool readNameWhileSuspended) {
    Worker worker;
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, entry, &worker, name) == SCE_OK, "scePthreadCreate failed");
    WaitForProgress(worker, 0, "the worker never started");
    for (int round = 0; round < ROUNDS; ++round) {
        Require(pthread_suspend_np_nid_postfix(thread) == 0, "pthread_suspend_np of a running thread failed");
        const std::uint64_t stopped = worker.progress.load();
        if (readNameWhileSuspended) {
            char current[32]{};
            Require(scePthreadGetname(thread, current) == SCE_OK, "scePthreadGetname failed while the worker was suspended");
        }
        std::this_thread::sleep_for(STOPPED_WINDOW);
        Require(worker.progress.load() == stopped, "a suspended thread kept running");
        Require(pthread_suspend_np_nid_postfix(thread) == 0, "suspending an already suspended thread failed");
        Require(pthread_resume_np_nid_postfix(thread) == 0, "pthread_resume_np failed");
        WaitForProgress(worker, stopped, "a resumed thread did not continue");
    }
    worker.stop.store(true);
    void* result = nullptr;
    Require(scePthreadJoin(thread, &result) == SCE_OK && result == FINISHED, "joining the worker failed");
}

struct Locker {
    PthreadMutex mutex = nullptr;
    std::atomic<int> stage{0};
};

static void* APS5_VABI LockAfterRelease(void* opaque) {
    auto* locker = static_cast<Locker*>(opaque);
    locker->stage.store(1);
    Require(scePthreadMutexLock(&locker->mutex) == SCE_OK, "scePthreadMutexLock failed in the worker");
    locker->stage.store(2);
    Require(scePthreadMutexUnlock(&locker->mutex) == SCE_OK, "scePthreadMutexUnlock failed in the worker");
    return FINISHED;
}

static void* APS5_VABI SpinUntilCanceled(void* opaque) {
    auto* worker = static_cast<Worker*>(opaque);
    for (;;) {
        worker->progress.fetch_add(1);
        scePthreadTestcancel();
    }
}

static void KeepsBlockedThreadAfterItsWaitEnds() {
    Locker locker;
    Require(scePthreadMutexInit(&locker.mutex, nullptr, "suspend") == SCE_OK, "scePthreadMutexInit failed");
    Require(scePthreadMutexLock(&locker.mutex) == SCE_OK, "scePthreadMutexLock failed");
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, LockAfterRelease, &locker, "locker") == SCE_OK, "scePthreadCreate failed");
    while (locker.stage.load() == 0) std::this_thread::yield();
    std::this_thread::sleep_for(STOPPED_WINDOW);
    Require(pthread_suspend_np_nid_postfix(thread) == 0, "pthread_suspend_np of a thread blocked on a mutex failed");
    Require(scePthreadMutexUnlock(&locker.mutex) == SCE_OK, "scePthreadMutexUnlock failed");
    std::this_thread::sleep_for(STOPPED_WINDOW);
    Require(locker.stage.load() == 1, "a suspended thread took the mutex released while it was suspended");
    Require(pthread_resume_np_nid_postfix(thread) == 0, "pthread_resume_np failed");
    void* result = nullptr;
    Require(scePthreadJoin(thread, &result) == SCE_OK && result == FINISHED && locker.stage.load() == 2, "the resumed thread did not take the mutex");
    Require(scePthreadMutexDestroy(&locker.mutex) == SCE_OK, "scePthreadMutexDestroy failed");
}

static void* APS5_VABI TimedlockAfterRelease(void* opaque) {
    auto* locker = static_cast<Locker*>(opaque);
    locker->stage.store(1);
    Require(scePthreadMutexTimedlock(&locker->mutex, TIMEDLOCK_USEC) == SCE_OK, "scePthreadMutexTimedlock failed in the worker");
    locker->stage.store(2);
    Require(scePthreadMutexUnlock(&locker->mutex) == SCE_OK, "scePthreadMutexUnlock failed in the worker");
    return FINISHED;
}

static void KeepsTimedlockThreadAfterItsWaitEnds() {
    Locker locker;
    Require(scePthreadMutexInit(&locker.mutex, nullptr, "suspend-timed") == SCE_OK, "scePthreadMutexInit failed");
    Require(scePthreadMutexLock(&locker.mutex) == SCE_OK, "scePthreadMutexLock failed");
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, TimedlockAfterRelease, &locker, "timed-locker") == SCE_OK, "scePthreadCreate failed");
    while (locker.stage.load() == 0) std::this_thread::yield();
    std::this_thread::sleep_for(STOPPED_WINDOW);
    const auto start = std::chrono::steady_clock::now();
    Require(pthread_suspend_np_nid_postfix(thread) == 0, "pthread_suspend_np of a thread blocked in scePthreadMutexTimedlock failed");
    Require(std::chrono::steady_clock::now() - start < PROGRESS_LIMIT, "pthread_suspend_np of a thread blocked in scePthreadMutexTimedlock waited for its timeout");
    Require(scePthreadMutexUnlock(&locker.mutex) == SCE_OK, "scePthreadMutexUnlock failed");
    std::this_thread::sleep_for(STOPPED_WINDOW);
    Require(locker.stage.load() == 1, "a thread suspended in scePthreadMutexTimedlock took the mutex released while it was suspended");
    Require(pthread_resume_np_nid_postfix(thread) == 0, "pthread_resume_np failed");
    void* result = nullptr;
    Require(scePthreadJoin(thread, &result) == SCE_OK && result == FINISHED && locker.stage.load() == 2, "the resumed thread did not take the mutex in scePthreadMutexTimedlock");
    Require(scePthreadMutexDestroy(&locker.mutex) == SCE_OK, "scePthreadMutexDestroy failed");
}

struct Churn {
    std::atomic<std::uint64_t> threads{0};
    std::atomic<bool> stop{false};
};

static void* APS5_VABI Finish(void*) {
    return FINISHED;
}

static void* APS5_VABI CreateAndJoin(void* opaque) {
    auto* churn = static_cast<Churn*>(opaque);
    while (!churn->stop.load()) {
        Pthread child = nullptr;
        Require(scePthreadCreate(&child, nullptr, Finish, nullptr, "churn-child") == SCE_OK, "scePthreadCreate failed in the churn");
        Require(scePthreadJoin(child, nullptr) == SCE_OK, "scePthreadJoin failed in the churn");
        churn->threads.fetch_add(1);
    }
    return FINISHED;
}

static void SuspendsWhileThreadsComeAndGo() {
    Churn churn;
    Pthread churner = nullptr;
    Require(scePthreadCreate(&churner, nullptr, CreateAndJoin, &churn, "churner") == SCE_OK, "scePthreadCreate failed");
    SuspendsRunningThread(Spin, "spin-churn", false);
    churn.stop.store(true);
    Require(scePthreadJoin(churner, nullptr) == SCE_OK, "joining the churner failed");
    Require(churn.threads.load() > 0, "no thread started and exited during the suspends");
}

static void DefersCancelUntilResume() {
    Worker worker;
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, SpinUntilCanceled, &worker, "cancel") == SCE_OK, "scePthreadCreate failed");
    WaitForProgress(worker, 0, "the worker never started");
    Require(pthread_suspend_np_nid_postfix(thread) == 0, "pthread_suspend_np failed");
    const std::uint64_t stopped = worker.progress.load();
    Require(scePthreadCancel(thread) == SCE_OK, "scePthreadCancel of a suspended thread failed");
    std::this_thread::sleep_for(STOPPED_WINDOW);
    Require(worker.progress.load() == stopped, "a cancel woke a suspended thread");
    Require(pthread_resume_np_nid_postfix(thread) == 0, "pthread_resume_np failed");
    void* result = nullptr;
    Require(scePthreadJoin(thread, &result) == SCE_OK && result == CANCELED, "a cancel requested while suspended did not take effect after resume");
}

#ifdef _WIN32
struct CondWaiter {
    PthreadMutex mutex = nullptr;
    PthreadCond cond = nullptr;
    std::atomic<int> stage{0};
};

static void APS5_VABI UnlockCondMutex(void* opaque) {
    Require(scePthreadMutexUnlock(&static_cast<CondWaiter*>(opaque)->mutex) == SCE_OK, "scePthreadMutexUnlock failed in the cleanup handler");
}

static void* APS5_VABI WaitUntilCanceled(void* opaque) {
    auto* waiter = static_cast<CondWaiter*>(opaque);
    Require(scePthreadMutexLock(&waiter->mutex) == SCE_OK, "scePthreadMutexLock failed in the waiter");
    pthread_cleanup_push_nid_postfix(UnlockCondMutex, waiter);
    waiter->stage.store(1);
    for (;;) Require(scePthreadCondWait(&waiter->cond, &waiter->mutex) == SCE_OK, "scePthreadCondWait failed in the waiter");
}

static void CancelReturnsForThreadSuspendedInWait() {
    CondWaiter waiter;
    Require(scePthreadMutexInit(&waiter.mutex, nullptr, "cancel-wait") == SCE_OK, "scePthreadMutexInit failed");
    Require(scePthreadCondInit(&waiter.cond, nullptr, "cancel-wait") == SCE_OK, "scePthreadCondInit failed");
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, WaitUntilCanceled, &waiter, "cancel-wait") == SCE_OK, "scePthreadCreate failed");
    while (waiter.stage.load() == 0) std::this_thread::yield();
    std::this_thread::sleep_for(STOPPED_WINDOW);
    Require(pthread_suspend_np_nid_postfix(thread) == 0, "pthread_suspend_np of a thread in scePthreadCondWait failed");
    std::atomic<bool> canceled{false};
    std::thread canceler([&] {
        Require(scePthreadCancel(thread) == SCE_OK, "scePthreadCancel of a thread suspended in scePthreadCondWait failed");
        canceled.store(true);
    });
    const auto deadline = std::chrono::steady_clock::now() + PROGRESS_LIMIT;
    while (!canceled.load()) {
        Require(std::chrono::steady_clock::now() < deadline, "scePthreadCancel of a thread suspended in scePthreadCondWait did not return while the thread stayed suspended");
        std::this_thread::yield();
    }
    canceler.join();
    Require(pthread_resume_np_nid_postfix(thread) == 0, "pthread_resume_np failed");
    void* result = nullptr;
    Require(scePthreadJoin(thread, &result) == SCE_OK && result == CANCELED, "a cancel requested while the thread was suspended in scePthreadCondWait did not take effect after resume");
    Require(scePthreadCondDestroy(&waiter.cond) == SCE_OK, "scePthreadCondDestroy failed");
    Require(scePthreadMutexDestroy(&waiter.mutex) == SCE_OK, "scePthreadMutexDestroy failed");
}

static constexpr std::array<unsigned char, 10> STUB_SPIN{0xf0, 0x48, 0xff, 0x07, 0x80, 0x3e, 0x00, 0x74, 0xf7, 0xc3};
using StubSpin = void(APS5_VABI*)(std::atomic<std::uint64_t>*, const std::atomic<bool>*);

struct StubWorker {
    StubSpin stub = nullptr;
    std::atomic<std::uint64_t> inStub{0};
    std::atomic<bool> leave{false};
    Worker worker;
};

static void* APS5_VABI SpinThroughStub(void* opaque) {
    auto* stub = static_cast<StubWorker*>(opaque);
    stub->stub(&stub->inStub, &stub->leave);
    while (!stub->worker.stop.load()) stub->worker.progress.fetch_add(1);
    return FINISHED;
}

static void KeepsThreadRunningInHostCodeOutsideImages() {
    void* code = VirtualAlloc(nullptr, STUB_SPIN.size(), MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    Require(code != nullptr, "VirtualAlloc of the host stub failed");
    Require(!GuestArena::GuestArenaContains_nid_postfix(code, STUB_SPIN.size()), "the host stub was placed in the guest arena");
    std::memcpy(code, STUB_SPIN.data(), STUB_SPIN.size());
    Require(FlushInstructionCache(GetCurrentProcess(), code, STUB_SPIN.size()) != 0, "FlushInstructionCache failed");
    StubWorker stub;
    std::memcpy(&stub.stub, &code, sizeof(code));
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, SpinThroughStub, &stub, "host-stub") == SCE_OK, "scePthreadCreate failed");
    const auto entered = std::chrono::steady_clock::now() + PROGRESS_LIMIT;
    while (stub.inStub.load() == 0) {
        Require(std::chrono::steady_clock::now() < entered, "the worker never entered the host stub");
        std::this_thread::yield();
    }
    std::atomic<bool> suspended{false};
    std::thread suspender([&] {
        Require(pthread_suspend_np_nid_postfix(thread) == 0, "pthread_suspend_np of a thread in a host stub failed");
        suspended.store(true);
    });
    std::this_thread::sleep_for(STOPPED_WINDOW);
    const std::uint64_t before = stub.inStub.load();
    const auto running = std::chrono::steady_clock::now() + PROGRESS_LIMIT;
    while (stub.inStub.load() == before) {
        Require(std::chrono::steady_clock::now() < running, "pthread_suspend_np stopped a thread in host code outside any image or the guest arena");
        std::this_thread::yield();
    }
    Require(!suspended.load(), "pthread_suspend_np returned while the thread was still in host code outside any image or the guest arena");
    stub.leave.store(true);
    const auto deadline = std::chrono::steady_clock::now() + PROGRESS_LIMIT;
    while (!suspended.load()) {
        Require(std::chrono::steady_clock::now() < deadline, "pthread_suspend_np did not stop the thread after it left the host stub");
        std::this_thread::yield();
    }
    suspender.join();
    const std::uint64_t stopped = stub.worker.progress.load();
    std::this_thread::sleep_for(STOPPED_WINDOW);
    Require(stub.worker.progress.load() == stopped, "a thread that left the host stub kept running after pthread_suspend_np");
    Require(pthread_resume_np_nid_postfix(thread) == 0, "pthread_resume_np failed");
    WaitForProgress(stub.worker, stopped, "a thread suspended after leaving the host stub did not continue");
    stub.worker.stop.store(true);
    void* result = nullptr;
    Require(scePthreadJoin(thread, &result) == SCE_OK && result == FINISHED, "joining the host stub worker failed");
    Require(VirtualFree(code, 0, MEM_RELEASE) != 0, "VirtualFree of the host stub failed");
}
#endif

static void SuspendsAdoptedThread() {
    Worker worker;
    std::atomic<Pthread> adopted{nullptr};
    std::thread host([&] {
        adopted.store(scePthreadSelf());
        while (!worker.stop.load()) worker.progress.fetch_add(1);
    });
    while (adopted.load() == nullptr) std::this_thread::yield();
    WaitForProgress(worker, 0, "the adopted thread never started");
    for (int round = 0; round < ROUNDS; ++round) {
        Require(pthread_suspend_np_nid_postfix(adopted.load()) == 0, "pthread_suspend_np of an adopted thread failed");
        const std::uint64_t stopped = worker.progress.load();
        std::this_thread::sleep_for(STOPPED_WINDOW);
        Require(worker.progress.load() == stopped, "a suspended adopted thread kept running");
        Require(pthread_resume_np_nid_postfix(adopted.load()) == 0, "pthread_resume_np of an adopted thread failed");
        WaitForProgress(worker, stopped, "a resumed adopted thread did not continue");
    }
    worker.stop.store(true);
    host.join();
}

static void SuspendsAdoptedThreadThatExits() {
    constexpr int EXIT_ROUNDS = 200;
    constexpr auto HOST_CALL = std::chrono::milliseconds(2);
    for (int round = 0; round < EXIT_ROUNDS; ++round) {
        std::atomic<Pthread> adopted{nullptr};
        std::thread host([&] {
            adopted.store(scePthreadSelf());
            std::this_thread::sleep_for(HOST_CALL);
        });
        while (adopted.load() == nullptr) std::this_thread::yield();
        const int result = pthread_suspend_np_nid_postfix(adopted.load());
        Require(result == 0 || result == GUEST_ESRCH, "pthread_suspend_np of an exiting adopted thread failed");
        if (result == 0) {
            const int resumed = pthread_resume_np_nid_postfix(adopted.load());
            Require(resumed == 0 || resumed == GUEST_ESRCH, "pthread_resume_np of an exiting adopted thread failed");
        }
        host.join();
    }
}

static void* APS5_VABI SleepInHostThenFinish(void* opaque) {
    static_cast<std::atomic<bool>*>(opaque)->store(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    return FINISHED;
}

static void SuspendsThreadThatFinishes() {
    for (int round = 0; round < ROUNDS; ++round) {
        std::atomic<bool> running{false};
        Pthread thread = nullptr;
        Require(scePthreadCreate(&thread, nullptr, SleepInHostThenFinish, &running, "finishing") == SCE_OK, "scePthreadCreate failed");
        while (!running.load()) std::this_thread::yield();
        const int result = pthread_suspend_np_nid_postfix(thread);
        Require(result == 0 || result == GUEST_ESRCH, "pthread_suspend_np of a finishing thread failed");
        const int resumed = pthread_resume_np_nid_postfix(thread);
        Require(resumed == 0 || resumed == GUEST_ESRCH, "pthread_resume_np of a finishing thread failed");
        void* value = nullptr;
        Require(scePthreadJoin(thread, &value) == SCE_OK && value == FINISHED, "joining a thread that finished during pthread_suspend_np failed");
    }
}

int main() {
    ReportsErrors();
    KeepsCreatedSuspendedThreadParked();
    SuspendsRunningThread(Spin, "spin", false);
    SuspendsRunningThread(Nap, "nap", false);
    SuspendsRunningThread(Rename, "rename", true);
    KeepsBlockedThreadAfterItsWaitEnds();
    KeepsTimedlockThreadAfterItsWaitEnds();
    SuspendsWhileThreadsComeAndGo();
    DefersCancelUntilResume();
#ifdef _WIN32
    CancelReturnsForThreadSuspendedInWait();
    KeepsThreadRunningInHostCodeOutsideImages();
#endif
    SuspendsAdoptedThread();
    SuspendsAdoptedThreadThatExits();
    SuspendsThreadThatFinishes();
    std::puts("guest_pthread_suspend: ok");
    return 0;
}
