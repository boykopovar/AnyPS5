#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceJsc/libSceJsc.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <new>
#include <stdexcept>
#include <thread>
#include <unordered_set>

namespace {

std::mutex g_heapMutex;
std::unordered_set<void*> g_guestAllocations;

void* APS5_VABI HeapAllocate(std::size_t bytes) {
    void* pointer = std::malloc(bytes ? bytes : 1);
    if (pointer) {
        std::lock_guard<std::mutex> lock(g_heapMutex);
        g_guestAllocations.insert(pointer);
    }
    return pointer;
}

void APS5_VABI HeapFree(void* pointer) {
    if (!pointer) return;
    {
        std::lock_guard<std::mutex> lock(g_heapMutex);
        if (g_guestAllocations.erase(pointer) != 1) {
            std::fprintf(stderr, "WTF RunLoop freed untracked pointer\n");
            std::abort();
        }
    }
    std::free(pointer);
}

void* APS5_VABI HeapCalloc(std::size_t count, std::size_t bytes) {
    void* pointer = std::calloc(count ? count : 1, bytes ? bytes : 1);
    if (pointer) {
        std::lock_guard<std::mutex> lock(g_heapMutex);
        g_guestAllocations.insert(pointer);
    }
    return pointer;
}

void* APS5_VABI HeapReallocate(void* pointer, std::size_t bytes) {
    void* next = std::realloc(pointer, bytes ? bytes : 1);
    if (next) {
        std::lock_guard<std::mutex> lock(g_heapMutex);
        if (pointer) g_guestAllocations.erase(pointer);
        g_guestAllocations.insert(next);
    }
    return next;
}

void* APS5_VABI HeapAlign(std::size_t, std::size_t bytes) {
    return HeapAllocate(bytes);
}

void* APS5_VABI HeapRealign(void* pointer, std::size_t bytes, std::size_t) {
    return HeapReallocate(pointer, bytes);
}

int APS5_VABI HeapPosixAlign(void** pointer, std::size_t, std::size_t bytes) {
    *pointer = HeapAllocate(bytes);
    return *pointer != nullptr ? 0 : 12;
}

void InitializeHeap() {
    std::array<void*, 10> api{};
    api[0] = reinterpret_cast<void*>(&HeapAllocate);
    api[1] = reinterpret_cast<void*>(&HeapFree);
    api[2] = reinterpret_cast<void*>(&HeapCalloc);
    api[3] = reinterpret_cast<void*>(&HeapReallocate);
    api[4] = reinterpret_cast<void*>(&HeapAlign);
    api[5] = reinterpret_cast<void*>(&HeapRealign);
    api[6] = reinterpret_cast<void*>(&HeapPosixAlign);
    ApplicationHeapRegister_nid_no_patch(api.data());
}

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "WTF RunLoop check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

template<typename Function> bool ThrowsInvalidArgument(Function function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

void TestMainThreadIdentity() {
    Require(!_ZN3WTF7RunLoop6isMainEv());

    _ZN3WTF7RunLoop14initializeMainEv();
    Require(_ZN3WTF7RunLoop6isMainEv());

    std::atomic<bool> workerSawMainBefore{true};
    std::atomic<bool> workerSawMainAfterInit{true};
    std::thread worker([&] {
        workerSawMainBefore.store(_ZN3WTF7RunLoop6isMainEv());
        _ZN3WTF7RunLoop14initializeMainEv();
        workerSawMainAfterInit.store(_ZN3WTF7RunLoop6isMainEv());
        _ZN3WTF7RunLoop7iterateEv();
    });
    worker.join();

    Require(!workerSawMainBefore.load());
    Require(!workerSawMainAfterInit.load());
    Require(_ZN3WTF7RunLoop6isMainEv());
}

void TestIterateAndWakeUp() {
    _ZN3WTF7RunLoop7iterateEv();
    Require(ThrowsInvalidArgument([] { _ZN3WTF7RunLoop6wakeUpEv(nullptr); }));

    Jsc::WtfAbi::RunLoop loop{};
    _ZN3WTF7RunLoop6wakeUpEv(&loop);

    std::thread worker([&] { _ZN3WTF7RunLoop6wakeUpEv(&loop); });
    worker.join();

    for (int i = 0; i < 3; ++i) {
        std::thread ephemeral([] { _ZN3WTF7RunLoop7iterateEv(); });
        ephemeral.join();
    }

    _ZN3WTF7RunLoop7iterateEv();
}

void TestTimerBaseDeletingDestructor() {
    Require(ThrowsInvalidArgument([] { _ZN3WTF7RunLoop9TimerBaseD0Ev(nullptr); }));

    void* emptyRaw = _Znwm_nid_postfix(sizeof(Jsc::WtfAbi::RunLoopTimerBase));
    Require(emptyRaw != nullptr);
    auto* emptyTimer = new (emptyRaw) Jsc::WtfAbi::RunLoopTimerBase{nullptr, nullptr, nullptr};
    _ZN3WTF7RunLoop9TimerBaseD0Ev(emptyTimer);
    {
        std::lock_guard<std::mutex> lock(g_heapMutex);
        Require(g_guestAllocations.empty());
    }

    Jsc::WtfAbi::RunLoop loop{};
    _ZN3WTF7RunLoop6wakeUpEv(&loop);
    int taskDummy = 0;
    void* boundRaw = _Znwm_nid_postfix(sizeof(Jsc::WtfAbi::RunLoopTimerBase));
    Require(boundRaw != nullptr);
    auto* boundTimer = new (boundRaw) Jsc::WtfAbi::RunLoopTimerBase{nullptr, &loop, &taskDummy};
    _ZN3WTF7RunLoop9TimerBaseD0Ev(boundTimer);
    {
        std::lock_guard<std::mutex> lock(g_heapMutex);
        Require(g_guestAllocations.empty());
    }
}

} // namespace

int main() {
    InitializeHeap();
    TestMainThreadIdentity();
    TestIterateAndWakeUp();
    TestTimerBaseDeletingDestructor();
    return 0;
}
