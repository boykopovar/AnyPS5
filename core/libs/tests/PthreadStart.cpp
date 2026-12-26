#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include <future>
#include <iostream>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#endif

static std::atomic<std::uint32_t> workerMxcsrInDtor{0};
static std::atomic<std::uint32_t> workerMxcsrAfterReturn{0};
static std::atomic<bool> workerStackSeenInDtor{false};

struct WorkerTlsHook {
    bool active = false;
    ~WorkerTlsHook() {
        if (!active) return;
        std::uint32_t mxcsr = 0;
        asm volatile("stmxcsr %0" : "=m"(mxcsr));
        workerMxcsrAfterReturn.store(mxcsr, std::memory_order_relaxed);
    }
};
struct WorkerTlsHookTag {};
static WorkerTlsHook& workerTlsHook() { return HostThreadLocal<WorkerTlsHook, WorkerTlsHookTag>(); }

static void APS5_VABI WorkerThreadDtor() {
    std::uint32_t mxcsr = 0;
    asm volatile("stmxcsr %0" : "=m"(mxcsr));
    workerMxcsrInDtor.store(mxcsr, std::memory_order_relaxed);
    int local = 0;
    std::thread([&local] {
        void* start = nullptr;
        void* end = nullptr;
        const bool seen = sceKernelIsStack(&local, &start, &end) == 0 && start != nullptr &&
            static_cast<void*>(&local) >= start && static_cast<void*>(&local) < end;
        workerStackSeenInDtor.store(seen, std::memory_order_relaxed);
    }).join();
}
struct ThreadContext {
    Pthread thread = nullptr;
    std::promise<void> checked;
    std::size_t stackSize = 0;
    bool exitExplicitly = false;
    std::uint32_t incomingHostMxcsr = 0;
};

static void CheckLargeFrame() {
    volatile unsigned char bytes[0x9000];
    bytes[0] = 19;
    bytes[sizeof(bytes) - 1] = 37;
    if (bytes[0] != 19 || bytes[sizeof(bytes) - 1] != 37)
        throw std::runtime_error("Large guest stack frame was corrupted");
}

static void* APS5_VABI CheckThread(void* arg) {
    auto& context = *static_cast<ThreadContext*>(arg);
    if (!context.thread) throw std::runtime_error("Thread handle was not published");
    std::uint32_t threadMxcsr = 0;
    asm volatile("stmxcsr %0" : "=m"(threadMxcsr));
    if ((threadMxcsr & 0x9fc0) != 0x9fc0) throw std::runtime_error("Guest thread MXCSR does not have FTZ and DAZ bits set");
    workerTlsHook().active = true;
    context.incomingHostMxcsr = context.thread->hostMxcsr;
#ifdef _WIN32
    if (scePthreadSelf() != context.thread)
        throw std::runtime_error("Current guest thread handle is incorrect");
    if (context.thread->threadId != std::this_thread::get_id() || !context.thread->nativeHandle)
        throw std::runtime_error("Native thread was not initialized");
#else
    if (!pthread_equal(context.thread->hostThread, pthread_self())) throw std::runtime_error("Thread object was not initialized");
#endif
    PthreadAttr attr = nullptr;
    if (scePthreadAttrInit(&attr) != 0) throw std::runtime_error("Attribute initialization failed");
    if (scePthreadAttrGet(context.thread, &attr) != 0) throw std::runtime_error("Attribute query failed");
#ifdef _WIN32
    void* address = nullptr;
    std::size_t size = 0;
    if (scePthreadAttrGetstack(&attr, &address, &size) != 0 || !address || size != context.stackSize)
        throw std::runtime_error("Guest stack attributes do not match the request");
    const auto begin = reinterpret_cast<std::uintptr_t>(address);
    const auto local = reinterpret_cast<std::uintptr_t>(&size);
    if (local < begin || local >= begin + size)
        throw std::runtime_error("Callback is outside the reported stack");
    for (auto cursor = begin; cursor < begin + size;) {
        MEMORY_BASIC_INFORMATION memory{};
        if (VirtualQuery(reinterpret_cast<void*>(cursor), &memory, sizeof(memory)) != sizeof(memory) || memory.State != MEM_COMMIT || memory.Protect != PAGE_READWRITE)
            throw std::runtime_error("Guest stack contains an inaccessible page");
        cursor = reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize;
    }
#endif
    CheckLargeFrame();
    if (scePthreadAttrDestroy(&attr) != 0) throw std::runtime_error("Attribute destruction failed");
    context.checked.set_value();
    if (context.exitExplicitly)
        scePthreadExit(arg);
    return arg;
}

int main() {
    std::uint32_t hostMxcsrBefore = 0;
    asm volatile("stmxcsr %0" : "=m"(hostMxcsrBefore));
    sceKernelSetThreadDtors(WorkerThreadDtor);
    for (int iteration = 0; iteration < 10000; ++iteration) {
        ThreadContext context;
        context.stackSize = (iteration % 2 + 1) * (1u << 20);
        context.exitExplicitly = iteration % 3 == 0;
        PthreadAttr attr = nullptr;
        if (scePthreadAttrInit(&attr) != 0 || scePthreadAttrSetstacksize(&attr, context.stackSize) != 0)
            throw std::runtime_error("Requested stack setup failed");
        if (scePthreadCreate(&context.thread, &attr, CheckThread, &context, nullptr) != 0) throw std::runtime_error("Thread creation failed");
        if (scePthreadAttrDestroy(&attr) != 0)
            throw std::runtime_error("Requested stack cleanup failed");
        context.checked.get_future().get();
        void* result = nullptr;
        if (scePthreadJoin(context.thread, &result) != 0) throw std::runtime_error("Thread join failed");
        if (result != &context) throw std::runtime_error("Thread return value was lost");
        if ((workerMxcsrInDtor.load() & 0x9fc0) != 0x9fc0)
            throw std::runtime_error("Guest thread MXCSR was not active during thread cleanup");
        if (!workerStackSeenInDtor.exchange(false))
            throw std::runtime_error("Guest thread stack was no longer registered during thread cleanup");
#ifndef __APPLE__
        if (context.incomingHostMxcsr != hostMxcsrBefore)
            throw std::runtime_error("Worker thread did not start with the creator's host MXCSR");
#endif
        if (workerMxcsrAfterReturn.load() != context.incomingHostMxcsr)
            throw std::runtime_error("Worker thread host MXCSR was not restored upon guest return");
    }
#ifdef _WIN32
    for (int iteration = 0; iteration < 100; ++iteration) {
        ThreadContext context;
        context.stackSize = 1u << 20;
        if (scePthreadCreate(&context.thread, nullptr, CheckThread, &context, nullptr) != 0)
            throw std::runtime_error("Detach test creation failed");
        HANDLE handle = nullptr;
        if (!DuplicateHandle(GetCurrentProcess(), context.thread->nativeHandle, GetCurrentProcess(), &handle, SYNCHRONIZE, FALSE, 0))
            throw std::runtime_error("Detach test handle duplication failed");
        if (scePthreadDetach(context.thread) != 0 || WaitForSingleObject(handle, 30000) != WAIT_OBJECT_0 || !CloseHandle(handle))
            throw std::runtime_error("Detached thread did not finish correctly");
        context.checked.get_future().get();
    }
#endif
    {
        const std::uint32_t guestMxcsr = 0x9fc0;
        asm volatile("ldmxcsr %0" : : "m"(guestMxcsr));
        ThreadContext context;
        context.stackSize = 1u << 20;
        if (scePthreadCreate(&context.thread, nullptr, CheckThread, &context, nullptr) != 0)
            throw std::runtime_error("Thread creation from a guest-MXCSR creator failed");
        context.checked.get_future().get();
        void* result = nullptr;
        if (scePthreadJoin(context.thread, &result) != 0) throw std::runtime_error("Thread join failed");
        asm volatile("ldmxcsr %0" : : "m"(hostMxcsrBefore));
#if !defined(_WIN32) && !defined(__APPLE__)
        if (context.incomingHostMxcsr != guestMxcsr)
            throw std::runtime_error("Worker incoming MXCSR did not match creator MXCSR on POSIX");
#endif
        if (workerMxcsrAfterReturn.load() != context.incomingHostMxcsr)
            throw std::runtime_error("Worker host MXCSR was not preserved from captured incoming state");
    }
    {
        const std::uint32_t guestMxcsr = 0x9fc0;
        asm volatile("ldmxcsr %0" : : "m"(guestMxcsr));
        ThreadContext context;
        context.stackSize = 1u << 20;
        context.exitExplicitly = true;
        if (scePthreadCreate(&context.thread, nullptr, CheckThread, &context, nullptr) != 0)
            throw std::runtime_error("Thread creation from a guest-MXCSR creator failed");
        context.checked.get_future().get();
        void* result = nullptr;
        if (scePthreadJoin(context.thread, &result) != 0) throw std::runtime_error("Thread join failed");
        asm volatile("ldmxcsr %0" : : "m"(hostMxcsrBefore));
#if !defined(_WIN32) && !defined(__APPLE__)
        if (context.incomingHostMxcsr != guestMxcsr)
            throw std::runtime_error("Worker incoming MXCSR did not match creator MXCSR on POSIX");
#endif
        if (workerMxcsrAfterReturn.load() != context.incomingHostMxcsr)
            throw std::runtime_error("Worker host MXCSR was not preserved from captured incoming state upon explicit exit");
    }
    std::uint32_t hostMxcsrAfter = 0;
    asm volatile("stmxcsr %0" : "=m"(hostMxcsrAfter));
    if (hostMxcsrAfter != hostMxcsrBefore)
        throw std::runtime_error("Host MXCSR was modified by guest execution");
    std::atomic<bool> adoptedCompleted{false};
    std::thread nativeWorker([&] {
        workerTlsHook().active = true;
        const std::uint32_t adoptedMxcsr = 0x1fc0;
        asm volatile("ldmxcsr %0" : : "m"(adoptedMxcsr));
        Pthread adoptedSelf = scePthreadSelf();
        if (!adoptedSelf) throw std::runtime_error("Thread adoption failed");
        adoptedCompleted.store(true);
        scePthreadExit(nullptr);
    });
    nativeWorker.join();
    if (!adoptedCompleted.load())
        throw std::runtime_error("Adopted thread failed to execute");
    if (workerMxcsrAfterReturn.load() != 0x1fc0)
        throw std::runtime_error("Adopted thread host MXCSR was corrupted upon scePthreadExit");
    std::cout << "PASS: 10000 thread starts, committed stacks, large frames, explicit exits and joins; 100 detach checks; adopted thread exit\n";
}
