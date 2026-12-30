#include "prx/libkernel_sys/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Atfork.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestHeap.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#ifdef _WIN32
#include <stdexcept>
#else
#include <signal.h>
#include <unistd.h>
#endif

extern "C" void APS5_Test_SetFinalThreadReleaseHook(Pthread thread, void (*hook)(Pthread));

namespace {

constexpr int ExpectedExit = 42;
constexpr int ParentSequence[4] = {2, 1, 3, 4};
constexpr int ChildSequence[4] = {2, 1, 5, 6};

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "kernel sys fork: %s\n", message);
    std::abort();
}

int sequence[8]{};
int sequenceCount = 0;
int inheritedValue = 0;

void Record(int value) {
    if (sequenceCount < static_cast<int>(sizeof(sequence) / sizeof(sequence[0]))) sequence[sequenceCount++] = value;
}

void APS5_VABI PrepareA() { Record(1); }
void APS5_VABI PrepareB() { Record(2); }
void APS5_VABI ParentA() { Record(3); *__error_nid_postfix() = 99; }
void APS5_VABI ParentB() { Record(4); }
void APS5_VABI ChildA() { Record(5); *__error_nid_postfix() = 98; }
void APS5_VABI ChildB() { Record(6); }

#ifndef _WIN32
struct ChildReport {
    int result;
    int pid;
    int parentPid;
    int error;
    int count;
    int sequence[4];
    int inheritedAfter;
};

void ReadAll(int descriptor, void* destination, std::size_t bytes) {
    auto* cursor = static_cast<std::uint8_t*>(destination);
    std::size_t done = 0;
    while (done < bytes) {
        const std::int64_t got = read_nid_postfix(descriptor, cursor + done, bytes - done);
        Require(got > 0, "reading the child report");
        done += static_cast<std::size_t>(got);
    }
}

void WriteAll(int descriptor, const void* source, std::size_t bytes) {
    Require(write_nid_postfix(descriptor, reinterpret_cast<const char*>(source), bytes) == static_cast<std::int64_t>(bytes), "writing the child report");
}

void RunFork(int iteration) {
    int descriptors[2]{-1, -1};
    Require(pipe_nid_postfix(descriptors) == 0, "creating the report pipe");
    sequenceCount = 0;
    for (auto& entry : sequence) entry = 0;
    inheritedValue = 0x1234;
    const int parentPid = getpid_nid_postfix();
    *__error_nid_postfix() = 73;
    const int child = fork_nid_postfix();
    const int forkError = *__error_nid_postfix();
    if (child == 0) {
        Require(forkError == 73, "child errno after fork");
        inheritedValue = 0x5678;
        ChildReport report{};
        report.result = child;
        report.pid = getpid_nid_postfix();
        report.parentPid = getppid_nid_postfix();
        report.error = *__error_nid_postfix();
        report.count = sequenceCount;
        for (int index = 0; index < 4; ++index) report.sequence[index] = sequence[index];
        report.inheritedAfter = inheritedValue;
        Require(write_nid_postfix(descriptors[1], reinterpret_cast<const char*>(&report), sizeof(report)) == static_cast<std::int64_t>(sizeof(report)), "child report write");
        ::_exit(ExpectedExit);
    }
    Require(child > 0, "fork returned the child pid");
    Require(forkError == 73, "parent errno after fork");
    Require(sequenceCount == 4, "parent atfork handler count");
    for (int index = 0; index < 4; ++index) Require(sequence[index] == ParentSequence[index], "parent atfork handler order");
    Require(inheritedValue == 0x1234, "parent memory unchanged by fork");
    int status = 0;
    Require(waitpid_nid_postfix(child, &status, 0) == child, "reaping the child");
    Require(status == (ExpectedExit << 8), "child exit status");
    ChildReport report{};
    ReadAll(descriptors[0], &report, sizeof(report));
    Require(report.result == 0, "child fork result");
    Require(report.pid != parentPid, "child pid differs from parent");
    Require(report.parentPid == parentPid, "child parent pid");
    Require(report.error == 73, "child errno restored after handlers");
    Require(report.count == 4, "child atfork handler count");
    for (int index = 0; index < 4; ++index) Require(report.sequence[index] == ChildSequence[index], "child atfork handler order");
    Require(report.inheritedAfter == 0x5678, "child memory isolation");
    Require(close_nid_postfix(descriptors[0]) == 0, "closing report reader");
    Require(close_nid_postfix(descriptors[1]) == 0, "closing report writer");
    static_cast<void>(iteration);
}

PthreadMutex recursiveMutex = nullptr;

void APS5_VABI PrepareRecursive() {
    Require(pthread_mutex_lock_nid_postfix(&recursiveMutex) == 0, "locking the recursive mutex in prepare");
    Require(pthread_mutex_lock_nid_postfix(&recursiveMutex) == 0, "relocking the recursive mutex in prepare");
}

void APS5_VABI ParentRecursive() {
    Require(pthread_mutex_unlock_nid_postfix(&recursiveMutex) == 0, "unlocking the recursive mutex in parent A");
    Require(pthread_mutex_unlock_nid_postfix(&recursiveMutex) == 0, "unlocking the recursive mutex in parent B");
}

void APS5_VABI ChildRecursive() {
    Require(pthread_mutex_unlock_nid_postfix(&recursiveMutex) == 0, "unlocking the recursive mutex in child A");
    Require(pthread_mutex_unlock_nid_postfix(&recursiveMutex) == 0, "unlocking the recursive mutex in child B");
}

void RunRecursiveMutexFork() {
    PthreadMutexattr attribute = nullptr;
    Require(pthread_mutexattr_init_nid_postfix(&attribute) == 0, "initializing the recursive mutex attribute");
    Require(pthread_mutexattr_settype_nid_postfix(&attribute, 2) == 0, "setting the recursive mutex type");
    Require(pthread_mutex_init_nid_postfix(&recursiveMutex, &attribute) == 0, "initializing the recursive mutex");
    Require(pthread_mutexattr_destroy_nid_postfix(&attribute) == 0, "destroying the recursive mutex attribute");
    Require(pthread_atfork_nid_postfix(PrepareRecursive, ParentRecursive, ChildRecursive) == 0, "registering the recursive mutex atfork handlers");
    int descriptors[2]{-1, -1};
    Require(pipe_nid_postfix(descriptors) == 0, "creating the recursive mutex report pipe");
    const int child = fork_nid_postfix();
    if (child == 0) {
        int report[2]{-1, -1};
        report[0] = pthread_mutex_trylock_nid_postfix(&recursiveMutex);
        if (report[0] == 0) report[1] = pthread_mutex_unlock_nid_postfix(&recursiveMutex);
        WriteAll(descriptors[1], report, sizeof(report));
        ::_exit(ExpectedExit);
    }
    Require(child > 0, "recursive mutex fork returned the child pid");
    Require(pthread_mutex_trylock_nid_postfix(&recursiveMutex) == 0, "recursive mutex inherited locked in parent after fork");
    Require(pthread_mutex_unlock_nid_postfix(&recursiveMutex) == 0, "unlocking the recursive mutex in the parent after fork");
    int status = 0;
    Require(waitpid_nid_postfix(child, &status, 0) == child, "reaping the recursive mutex child");
    Require(status == (ExpectedExit << 8), "recursive mutex child exit status");
    int report[2]{-1, -1};
    ReadAll(descriptors[0], report, sizeof(report));
    Require(close_nid_postfix(descriptors[0]) == 0, "closing the recursive mutex report reader");
    Require(close_nid_postfix(descriptors[1]) == 0, "closing the recursive mutex report writer");
    Require(report[0] == 0 && report[1] == 0, "recursive mutex unavailable in the child after fork");
}

struct RegistryForkState {
    std::atomic<int> ready{0};
    std::atomic<int> go{0};
    int reportDescriptor = -1;
    int child = 43981;
};

void* APS5_VABI RegistryForkWorker(void* argument) {
    auto& state = *static_cast<RegistryForkState*>(argument);
    state.ready.store(1, std::memory_order_release);
    while (state.go.load(std::memory_order_acquire) == 0) std::this_thread::yield();
    const int child = fork_nid_postfix();
    if (child == 0) {
        int report = 0;
        try {
            void* block = GuestHeap::GuestHeapAllocate_nid_postfix(64);
            if (block != nullptr) {
                std::memset(block, 0x5a, 64);
                GuestHeap::GuestHeapFree_nid_postfix(block);
                report = 39713;
            }
        } catch (...) { report = 0; }
        WriteAll(state.reportDescriptor, &report, sizeof(report));
        ::_exit(ExpectedExit);
    }
    state.child = child;
    return nullptr;
}

Pthread registryForkThread = nullptr;

void RunAllocationRegistryFork() {
    int descriptors[2]{-1, -1};
    Require(pipe_nid_postfix(descriptors) == 0, "creating the registry report pipe");
    RegistryForkState state;
    state.reportDescriptor = descriptors[1];
    Require(scePthreadCreate(&registryForkThread, nullptr, RegistryForkWorker, &state, nullptr) == 0, "creating the registry fork worker");
    while (state.ready.load(std::memory_order_acquire) == 0) std::this_thread::yield();
    void* mutation = GuestAllocations::GuestAllocationsBegin_nid_postfix();
    state.go.store(1, std::memory_order_release);
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    GuestAllocations::GuestAllocationsEnd_nid_postfix(mutation);
    Require(scePthreadJoin(registryForkThread, nullptr) == 0, "joining the registry fork worker");
    Require(state.child > 0, "registry fork returned the child pid");
    int status = 0;
    Require(waitpid_nid_postfix(state.child, &status, 0) == state.child, "reaping the registry fork child");
    Require(status == (ExpectedExit << 8), "registry fork child exit status");
    int report = 0;
    ReadAll(descriptors[0], &report, sizeof(report));
    Require(close_nid_postfix(descriptors[0]) == 0, "closing the registry report reader");
    Require(close_nid_postfix(descriptors[1]) == 0, "closing the registry report writer");
    Require(report == 39713, "guest heap allocation blocked in the fork child");
}

struct PinForkState {
    std::atomic<int> ready{0};
    void* block = nullptr;
    int reportDescriptor = -1;
    int child = 43981;
};

std::atomic<bool> pinForkGate{false};

bool OpenPinForkGate(std::uintptr_t, std::size_t) {
    pinForkGate.store(true, std::memory_order_release);
    return false;
}

void* APS5_VABI PinForkWorker(void* argument) {
    auto& state = *static_cast<PinForkState*>(argument);
    state.block = GuestHeap::GuestHeapAllocate_nid_postfix(64);
    auto pin = GuestAllocations::GuestAllocationsPinReadable_nid_no_patch(reinterpret_cast<std::uintptr_t>(state.block), 64);
    Require(pin != nullptr, "pinning the guest heap allocation");
    state.ready.store(1, std::memory_order_release);
    while (!pinForkGate.load(std::memory_order_acquire)) std::this_thread::yield();
    pin.reset();
    return nullptr;
}

void RunAllocationPinFork() {
    int descriptors[2]{-1, -1};
    Require(pipe_nid_postfix(descriptors) == 0, "creating the pin fork report pipe");
    PinForkState state;
    state.reportDescriptor = descriptors[1];
    Pthread worker = nullptr;
    Require(scePthreadCreate(&worker, nullptr, PinForkWorker, &state, nullptr) == 0, "creating the pin fork worker");
    while (state.ready.load(std::memory_order_acquire) == 0) std::this_thread::yield();
    pinForkGate.store(false, std::memory_order_release);
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(&OpenPinForkGate);
    const int child = fork_nid_postfix();
    if (child == 0) {
        int report = 0;
        try {
            GuestHeap::GuestHeapFree_nid_postfix(state.block);
            report = 39714;
        } catch (...) { report = 0; }
        WriteAll(state.reportDescriptor, &report, sizeof(report));
        ::_exit(ExpectedExit);
    }
    Require(child > 0, "pin fork returned the child pid");
    state.child = child;
    Require(scePthreadJoin(worker, nullptr) == 0, "joining the pin fork worker");
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(nullptr);
    int status = 0;
    Require(waitpid_nid_postfix(state.child, &status, 0) == state.child, "reaping the pin fork child");
    Require(status == (ExpectedExit << 8), "pin fork child exit status");
    int report = 0;
    ReadAll(descriptors[0], &report, sizeof(report));
    Require(close_nid_postfix(descriptors[0]) == 0, "closing the pin fork report reader");
    Require(close_nid_postfix(descriptors[1]) == 0, "closing the pin fork report writer");
    Require(report == 39714, "guest heap allocation stayed pinned in the fork child");
    GuestHeap::GuestHeapFree_nid_postfix(state.block);
}

Pthread joinedTarget = nullptr;
Pthread recycleThread = nullptr;
Pthread cacheForkThread = nullptr;
std::atomic<int> releaseEntered{0};
std::atomic<int> releaseGate{0};

void* APS5_VABI ImmediateEntry(void*) {
    return nullptr;
}

void BlockFinalRelease(Pthread) {
    releaseEntered.store(1, std::memory_order_release);
    while (releaseGate.load(std::memory_order_acquire) == 0) std::this_thread::yield();
}

struct RecycleForkState {
    std::atomic<int> ready{0};
    std::atomic<int> start{0};
    int reportDescriptor = -1;
    int child = 43981;
};

void* APS5_VABI RecycleJoinedWorker(void*) {
    const int created = scePthreadCreate(&joinedTarget, nullptr, ImmediateEntry, nullptr, nullptr);
    Require(created == 0, "recreating a guest thread over the retained handle failed");
    return nullptr;
}

void* APS5_VABI CacheForkWorker(void* argument) {
    auto& state = *static_cast<RecycleForkState*>(argument);
    state.ready.store(1, std::memory_order_release);
    while (state.start.load(std::memory_order_acquire) == 0) std::this_thread::yield();
    const int child = fork_nid_postfix();
    if (child == 0) {
        Pthread childThread = nullptr;
        int report[2]{-1, -1};
        report[0] = scePthreadCreate(&childThread, nullptr, ImmediateEntry, nullptr, nullptr);
        if (report[0] == 0) report[1] = scePthreadJoin(childThread, nullptr);
        WriteAll(state.reportDescriptor, report, sizeof(report));
        ::_exit(ExpectedExit);
    }
    state.child = child;
    return nullptr;
}

void RunJoinedThreadCacheFork() {
    Require(scePthreadCreate(&joinedTarget, nullptr, ImmediateEntry, nullptr, nullptr) == 0, "creating the retained thread");
    Require(scePthreadJoin(joinedTarget, nullptr) == 0, "joining the retained thread");
    APS5_Test_SetFinalThreadReleaseHook(joinedTarget, BlockFinalRelease);
    int descriptors[2]{-1, -1};
    Require(pipe_nid_postfix(descriptors) == 0, "creating the joined cache report pipe");
    RecycleForkState state;
    state.reportDescriptor = descriptors[1];
    Require(scePthreadCreate(&cacheForkThread, nullptr, CacheForkWorker, &state, nullptr) == 0, "creating the cache fork worker");
    while (state.ready.load(std::memory_order_acquire) == 0) std::this_thread::yield();
    Require(scePthreadCreate(&recycleThread, nullptr, RecycleJoinedWorker, &state, nullptr) == 0, "creating the cache recycle worker");
    while (releaseEntered.load(std::memory_order_acquire) == 0) std::this_thread::yield();
    state.start.store(1, std::memory_order_release);
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    releaseGate.store(1, std::memory_order_release);
    Require(scePthreadJoin(recycleThread, nullptr) == 0, "joining the cache recycle worker");
    Require(scePthreadJoin(cacheForkThread, nullptr) == 0, "joining the cache fork worker");
    Require(state.child > 0, "joined cache fork returned the child pid");
    int status = 0;
    Require(waitpid_nid_postfix(state.child, &status, 0) == state.child, "reaping the joined cache child");
    Require(status == (ExpectedExit << 8), "joined cache child exit status");
    int report[2]{-1, -1};
    ReadAll(descriptors[0], report, sizeof(report));
    Require(close_nid_postfix(descriptors[0]) == 0, "closing the joined cache report reader");
    Require(close_nid_postfix(descriptors[1]) == 0, "closing the joined cache report writer");
    Require(scePthreadJoin(joinedTarget, nullptr) == 0, "joining the replacement thread");
    Require(report[0] == 0 && report[1] == 0, "guest thread creation blocked in the fork child");
}

int exceptionDelivered = 0;

void APS5_VABI TermHandler(int) {}

void APS5_VABI ExceptionHandler(int, void*) {
    ++exceptionDelivered;
}

void RunWakeRelayFork() {
    const GuestHandler previousHandler = signal_nid_postfix(15, TermHandler);
    Require(reinterpret_cast<std::uintptr_t>(previousHandler) != static_cast<std::uintptr_t>(-1), "installing the term handler");
    int descriptors[2]{-1, -1};
    Require(pipe_nid_postfix(descriptors) == 0, "creating the wake relay report pipe");
    const int child = fork_nid_postfix();
    if (child == 0) {
        GuestSignalSet blocked{};
        Require(sigaddset_nid_postfix(&blocked, 15) == 0, "building the term signal set");
        Require(_sigprocmask_nid_postfix(1, &blocked, nullptr) == 0, "blocking the term signal");
        const char ready = 1;
        WriteAll(descriptors[1], &ready, sizeof(ready));
        const KernelTimespec timeout{5, 0};
        const int received = sigtimedwait_nid_postfix(&blocked, nullptr, &timeout);
        const int error = *__error_nid_postfix();
        const int report[2]{received, received == 15 ? 0 : error};
        WriteAll(descriptors[1], report, sizeof(report));
        ::_exit(ExpectedExit);
    }
    Require(child > 0, "wake relay fork returned the child pid");
    char ready = 0;
    ReadAll(descriptors[0], &ready, sizeof(ready));
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    const auto sent = std::chrono::steady_clock::now();
    Require(::kill(child, SIGTERM) == 0, "sending SIGTERM to the fork child");
    int status = 0;
    Require(waitpid_nid_postfix(child, &status, 0) == child, "reaping the wake relay child");
    Require(status == (ExpectedExit << 8), "wake relay child exit status");
    int report[2]{-1, -1};
    ReadAll(descriptors[0], report, sizeof(report));
    Require(close_nid_postfix(descriptors[0]) == 0, "closing the wake relay report reader");
    Require(close_nid_postfix(descriptors[1]) == 0, "closing the wake relay report writer");
    Require(report[0] == 15, "the inherited term handler did not wake sigtimedwait in the child");
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - sent).count();
    Require(elapsed < 2000, "the inherited term handler woke sigtimedwait only after the timeout in the child");
    signal_nid_postfix(15, previousHandler);
}

void RunRaisedSignalFork() {
    GuestSignalSet blocked{};
    Require(sigaddset_nid_postfix(&blocked, 30) == 0, "building the raised signal set");
    Require(_sigprocmask_nid_postfix(1, &blocked, nullptr) == 0, "blocking the raised signal");
    Require(sceKernelInstallExceptionHandler(30, reinterpret_cast<void*>(&ExceptionHandler)) == 0, "installing the exception handler");
    Require(sceKernelRaiseException(scePthreadSelf(), 30) == 0, "raising the held exception");
    int descriptors[2]{-1, -1};
    Require(pipe_nid_postfix(descriptors) == 0, "creating the raised signal report pipe");
    const int child = fork_nid_postfix();
    if (child == 0) {
        Require(_sigprocmask_nid_postfix(2, &blocked, nullptr) == 0, "unblocking the raised signal in the child");
        const int report[1]{exceptionDelivered};
        WriteAll(descriptors[1], report, sizeof(report));
        ::_exit(ExpectedExit);
    }
    Require(child > 0, "raised signal fork returned the child pid");
    int status = 0;
    Require(waitpid_nid_postfix(child, &status, 0) == child, "reaping the raised signal child");
    Require(status == (ExpectedExit << 8), "raised signal child exit status");
    int report = -1;
    ReadAll(descriptors[0], &report, sizeof(report));
    Require(close_nid_postfix(descriptors[0]) == 0, "closing the raised signal report reader");
    Require(close_nid_postfix(descriptors[1]) == 0, "closing the raised signal report writer");
    Require(report == 0, "the child delivered the parent held exception");
    Require(sceKernelRemoveExceptionHandler(30) == 0, "removing the exception handler");
}
#endif

}

int main() {
#ifdef _WIN32
    bool threw = false;
    try {
        fork_nid_postfix();
    } catch (const std::runtime_error& error) {
        threw = std::strstr(error.what(), "fork") != nullptr;
    }
    Require(threw, "fork on Windows throws");
    return 0;
#else
    Require(pthread_atfork_nid_postfix(PrepareA, ParentA, ChildA) == 0, "registering atfork A");
    Require(pthread_atfork_nid_postfix(PrepareB, ParentB, ChildB) == 0, "registering atfork B");
    RunFork(0);
    RunFork(1);
    RunRecursiveMutexFork();
    RunAllocationRegistryFork();
    RunAllocationPinFork();
    RunJoinedThreadCacheFork();
    RunWakeRelayFork();
    RunRaisedSignalFork();
    return 0;
#endif
}
