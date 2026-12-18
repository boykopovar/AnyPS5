#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "prx/libkernel/Pthread/include/Cancel.hpp"
#include "SceTypes.hpp"
#include <array>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static_assert(sizeof(GuestOnce) == 16 && offsetof(GuestOnce, mutex) == 8);
using Initializer = void (APS5_VABI *)();

static void Require(bool value) { if (!value) std::abort(); }
static GuestOnce control{}, nested{}, retry{};
static std::atomic<int> calls{0}, arrived{0};
static int published = 0, nestedValue = 0, attempts = 0;
static int publishPayload = 0;
static int publishTarget = 0;
static std::atomic<int> publishCalls{0};
static void APS5_VABI PublishInit() {
    publishCalls.fetch_add(1, std::memory_order_relaxed);
    publishPayload = publishTarget;
}
static void APS5_VABI Nested() { nestedValue = 17; }
static void APS5_VABI Initialize() {
    ++calls;
    while (arrived.load() != 16) std::this_thread::yield();
    Require(pthread_once_nid_postfix(&nested, Nested) == 0);
    published = 42;
}
static void APS5_VABI Retry() {
    if (++attempts == 1) throw 7;
}
static GuestOnce exited{}, cancelled{};
static std::int32_t sceExited = 0, sceCancelled = 0;
static int retried = 0;
static void APS5_VABI ExitInsideInitializer() { scePthreadExit(nullptr); }
static void APS5_VABI CancelInsideInitializer() {
    Require(scePthreadCancel(scePthreadSelf()) == 0);
    scePthreadTestcancel();

}
static void APS5_VABI CountRetry() { ++retried; }
static void APS5_VABI AbortCleanup(void*) { std::abort(); }
static void APS5_VABI PushAndThrow() {
    std::uintptr_t info[8];
    __pthread_cleanup_push_imp_nid_postfix(AbortCleanup, nullptr, info);

    throw 7;
}
static GuestOnce pushed{};
static std::int32_t scePushed = 0;
struct OnceCall { GuestOnce* control; std::int32_t* sceControl; Initializer initialize; };
static void* APS5_VABI CallOnce(void* argument) {
    const auto& call = *static_cast<const OnceCall*>(argument);
    if (call.control) pthread_once_nid_postfix(call.control, call.initialize);
    else scePthreadOnce(call.sceControl, call.initialize);
    return nullptr;
}
static void LeaveInsideInitializer(OnceCall call) {
    Pthread thread{};
    Require(scePthreadCreate(&thread, nullptr, CallOnce, &call, nullptr) == 0);
    Require(scePthreadJoin(thread, nullptr) == 0);
}
int main() {
    std::array<std::thread, 16> workers;
    for (auto& worker : workers) worker = std::thread([] {
        ++arrived;
        Require(pthread_once_nid_postfix(&control, Initialize) == 0);
        Require(published == 42 && nestedValue == 17);
    });
    for (auto& worker : workers) worker.join();
    Require(calls == 1 && control.state == 1 && control.mutex == nullptr);
    Require(pthread_once_nid_postfix(&control, Initialize) == 0 && calls == 1);
    try { pthread_once_nid_postfix(&retry, Retry); std::abort(); }
    catch (int value) { Require(value == 7 && retry.state == 0); }
    Require(pthread_once_nid_postfix(&retry, Retry) == 0 && attempts == 2);
    Require(pthread_once_nid_postfix(nullptr, Initialize) == 22);
    Require(pthread_once_nid_postfix(&control, nullptr) == 22);
    GuestOnce invalid{9, nullptr};
    Require(pthread_once_nid_postfix(&invalid, Initialize) == 22);
    LeaveInsideInitializer({&exited, nullptr, ExitInsideInitializer});
    Require(exited.state == 0);
    Require(pthread_once_nid_postfix(&exited, CountRetry) == 0 && exited.state == 1 && retried == 1);
    LeaveInsideInitializer({&cancelled, nullptr, CancelInsideInitializer});
    Require(cancelled.state == 0);
    Require(pthread_once_nid_postfix(&cancelled, CountRetry) == 0 && cancelled.state == 1 && retried == 2);
    LeaveInsideInitializer({nullptr, &sceExited, ExitInsideInitializer});
    Require(sceExited == 0);
    Require(scePthreadOnce(&sceExited, CountRetry) == 0 && sceExited == 1 && retried == 3);
    LeaveInsideInitializer({nullptr, &sceCancelled, CancelInsideInitializer});
    Require(sceCancelled == 0);
    Require(scePthreadOnce(&sceCancelled, CountRetry) == 0 && sceCancelled == 1 && retried == 4);
    try { pthread_once_nid_postfix(&pushed, PushAndThrow); std::abort(); }
    catch (int value) { Require(value == 7 && pushed.state == 0); }
    Require(pthread_once_nid_postfix(&pushed, CountRetry) == 0 && pushed.state == 1 && retried == 5);
    try { scePthreadOnce(&scePushed, PushAndThrow); std::abort(); }
    catch (int value) { Require(value == 7 && scePushed == 0); }
    Require(scePthreadOnce(&scePushed, CountRetry) == 0 && scePushed == 1 && retried == 6);

    errno = 37;
    Require(pthread_once_nid_postfix(reinterpret_cast<GuestOnce*>(static_cast<std::uintptr_t>(1)), Initialize) == 14);
    Require(errno == 37);

    GuestOnce orphan{2, nullptr};
    errno = 41;
    Require(pthread_once_nid_postfix(&orphan, Initialize) == 14);
    Require(errno == 41 && orphan.state == 2);

    GuestOnce invalidState{3, nullptr};
    errno = 43;
    Require(pthread_once_nid_postfix(&invalidState, Initialize) == 22);
    Require(errno == 43 && invalidState.state == 3);

    {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        const std::size_t pageSize = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
        auto* roSlots = static_cast<GuestOnce*>(VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(roSlots != nullptr);
#else
        const long sz = sysconf(_SC_PAGESIZE);
        const std::size_t pageSize = sz > 0 ? static_cast<std::size_t>(sz) : 4096;
        void* mapped = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        auto* roSlots = static_cast<GuestOnce*>(mapped);
#endif
        roSlots[0] = GuestOnce{0, nullptr};
        roSlots[1] = GuestOnce{1, nullptr};
#ifdef _WIN32
        DWORD oldProtect = 0;
        Require(VirtualProtect(roSlots, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
        Require(mprotect(roSlots, pageSize, PROT_READ) == 0);
#endif
        errno = 47;
        Require(pthread_once_nid_postfix(&roSlots[0], Initialize) == 14);
        Require(errno == 47 && roSlots[0].state == 0);
        Require(pthread_once_nid_postfix(&roSlots[1], Initialize) == 0);
        Require(errno == 47 && roSlots[1].state == 1);
#ifdef _WIN32
        VirtualFree(roSlots, 0, MEM_RELEASE);
#else
        munmap(roSlots, pageSize);
#endif
    }

    std::vector<std::thread> fastReaders(8);
    for (auto& reader : fastReaders) reader = std::thread([] {
        for (int i = 0; i < 20000; ++i) {
            Require(pthread_once_nid_postfix(&control, Initialize) == 0);
            Require(published == 42 && nestedValue == 17);
        }
    });
    for (auto& reader : fastReaders) reader.join();
    Require(calls == 1);

    for (int round = 1; round <= 256; ++round) {
        GuestOnce roundControl{};
        publishPayload = 0;
        publishTarget = round;
        publishCalls.store(0, std::memory_order_relaxed);
        std::atomic<int> ready{0};
        std::vector<std::thread> racers(8);
        for (auto& racer : racers) racer = std::thread([&] {
            ready.fetch_add(1, std::memory_order_acq_rel);
            while (ready.load(std::memory_order_acquire) < 8) std::this_thread::yield();
            Require(pthread_once_nid_postfix(&roundControl, PublishInit) == 0);
            Require(publishPayload == round);
        });
        for (auto& racer : racers) racer.join();
        Require(publishCalls.load(std::memory_order_relaxed) == 1 && roundControl.state == 1);
    }
}
