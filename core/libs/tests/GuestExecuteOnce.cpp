#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <thread>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <sys/mman.h>
#endif

using Callback = int (APS5_VABI *)(void*, void*, void**);

static int ExecuteOnce(int* flag, Callback callback, void* arg) {
    return _ZSt13_Execute_onceRSt9once_flagPFiPvS1_PS1_ES1__nid_postfix(flag, callback, arg);
}
static void Require(bool value) { if (!value) std::abort(); }

static std::atomic<int> calls{0}, arrived{0};
static int nullCalls = -7, unmappedCalls = -7, readOnlyCalls = -7;
static int control = 0, nested = 0, failing = 0, throwing = 0;
static int published = 0, nestedValue = 0, failures = 0, throws = 0;
static void* seenFirst = &control;
static void* seenArg = nullptr;
static void** seenThird = reinterpret_cast<void**>(&control);

static int APS5_VABI Nested(void*, void* arg, void**) {
    nestedValue = *static_cast<int*>(arg);
    return 1;
}
static int APS5_VABI Initialize(void* first, void* arg, void** third) {
    ++calls;
    seenFirst = first;
    seenArg = arg;
    seenThird = third;
    while (arrived.load() != 16) std::this_thread::yield();
    int value = 17;
    Require(ExecuteOnce(&nested, Nested, &value) == 1);
    published = 42;
    return 5;
}
static int APS5_VABI Fail(void*, void*, void**) {
    ++failures;
    return 0;
}
static int APS5_VABI Throw(void*, void*, void**) {
    if (++throws == 1) throw 7;
    return 1;
}
static int APS5_VABI Unreachable(void*, void*, void**) {
    std::abort();
}
static int APS5_VABI NullProbe(void*, void*, void**) { ++nullCalls; return 1; }
static int APS5_VABI UnmappedProbe(void*, void*, void**) { ++unmappedCalls; return 1; }
static int APS5_VABI ReadOnlyProbe(void*, void*, void**) { ++readOnlyCalls; return 1; }

static int* MapWritableZero() {
#ifdef _WIN32
    void* page = VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Require(page != nullptr);
#else
    void* page = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    Require(page != MAP_FAILED);
#endif
    return static_cast<int*>(page);
}

static int* MapReadOnlyZero() {
    int* page = MapWritableZero();
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(page, 4096, PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(page, 4096, PROT_READ) == 0);
#endif
    return page;
}

static void UnmapPage(int* page) {
#ifdef _WIN32
    Require(VirtualFree(page, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(page, 4096) == 0);
#endif
}

static int APS5_VABI UnmapThenSucceed(void*, void* arg, void**) {
    UnmapPage(static_cast<int*>(arg));
    return 1;
}

struct VanishState {
    int* flag;
    std::atomic<bool> started{false};
    std::atomic<int> arrived{0};
    std::atomic<int> attempts{0};
};

static int APS5_VABI UnmapWhileWaiting(void*, void* arg, void**) {
    auto& state = *static_cast<VanishState*>(arg);
    ++state.attempts;
    state.started = true;
    while (state.arrived.load() != 1) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    UnmapPage(state.flag);
    return 0;
}

int main() {
    int token = 0;
    std::array<std::thread, 16> workers;
    for (auto& worker : workers) worker = std::thread([&token] {
        ++arrived;
        Require(ExecuteOnce(&control, Initialize, &token) == 1);
        Require(published == 42 && nestedValue == 17);
    });
    for (auto& worker : workers) worker.join();
    Require(calls == 1 && control == 1 && nested == 1);
    Require(seenFirst == nullptr && seenArg == &token && seenThird == nullptr);
    Require(ExecuteOnce(&control, Unreachable, nullptr) == 1 && calls == 1);

    Require(ExecuteOnce(&failing, Fail, nullptr) == 0 && failing == 0 && failures == 1);
    Require(ExecuteOnce(&failing, Fail, nullptr) == 0 && failing == 0 && failures == 2);

    try { ExecuteOnce(&throwing, Throw, nullptr); std::abort(); }
    catch (int value) { Require(value == 7 && throwing == 0); }
    Require(ExecuteOnce(&throwing, Throw, nullptr) == 1 && throwing == 1 && throws == 2);

    int preset = -3;
    Require(ExecuteOnce(&preset, Unreachable, nullptr) == 1 && preset == -3);

    errno = ESRCH;
    Require(ExecuteOnce(nullptr, NullProbe, nullptr) == 1);
    Require(ExecuteOnce(reinterpret_cast<int*>(0x1), UnmappedProbe, nullptr) == 1);
    Require(nullCalls == -7 && unmappedCalls == -7 && errno == ESRCH);

    int* readOnly = MapReadOnlyZero();
    Require(ExecuteOnce(readOnly, ReadOnlyProbe, nullptr) == 1);
    Require(readOnlyCalls == -7 && *readOnly == 0 && errno == ESRCH);
    UnmapPage(readOnly);

    int* vanishing = MapWritableZero();
    Require(ExecuteOnce(vanishing, UnmapThenSucceed, vanishing) == 1);

    VanishState vanish{MapWritableZero()};
    std::thread waiter([&] {
        while (!vanish.started.load()) std::this_thread::yield();
        ++vanish.arrived;
        Require(ExecuteOnce(vanish.flag, Unreachable, nullptr) == 1);
    });
    Require(ExecuteOnce(vanish.flag, UnmapWhileWaiting, &vanish) == 0);
    waiter.join();
    Require(vanish.attempts == 1);
}
