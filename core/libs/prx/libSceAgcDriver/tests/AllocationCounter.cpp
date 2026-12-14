#include "AllocationCounter.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include <atomic>
#include <cstdint>
#include <new>

#ifdef _WIN32
#define APS5_WRAPPED_NEW(prefix) prefix##_Znwy
#else
#define APS5_WRAPPED_NEW(prefix) prefix##_Znwm
#endif

extern "C" void* APS5_WRAPPED_NEW(__real_)(std::size_t bytes);

namespace {

std::atomic<int> armedThreads{0};

struct AllocationHooks {
    bool armed = false;
    bool counting = false;
    std::size_t counted = 0;
    std::size_t beforeFailure = SIZE_MAX;
    bool persistent = false;

    ~AllocationHooks() {
        if (armed) armedThreads.fetch_sub(1, std::memory_order_relaxed);
    }
};

struct HooksStorage;

AllocationHooks& threadHooks() {
    return HostThreadLocal<AllocationHooks, HooksStorage>();
}

void rearm(AllocationHooks& state) noexcept {
    const bool armed = state.counting || state.beforeFailure != SIZE_MAX;
    if (armed == state.armed) return;
    if (armed) {
        armedThreads.fetch_add(1, std::memory_order_relaxed);
        state.armed = true;
    } else {
        state.armed = false;
        armedThreads.fetch_sub(1, std::memory_order_relaxed);
    }
}

[[gnu::noinline]] void observe(AllocationHooks& state) {
    if (state.beforeFailure == 0) {
        if (!state.persistent) {
            state.beforeFailure = SIZE_MAX;
            rearm(state);
        }
        throw std::bad_alloc();
    }
    if (state.beforeFailure != SIZE_MAX) --state.beforeFailure;
    if (state.counting) ++state.counted;
}

}

extern "C" void BeginAllocationCount_nid_no_patch() noexcept {
    threadHooks().counted = 0;
    threadHooks().counting = true;
    rearm(threadHooks());
}

extern "C" std::size_t EndAllocationCount_nid_no_patch() noexcept {
    threadHooks().counting = false;
    rearm(threadHooks());
    return threadHooks().counted;
}

extern "C" void AllocateForCount_nid_no_patch(std::size_t bytes) {
    void* (*volatile allocate)(std::size_t) = &::operator new;
    void* allocation = allocate(bytes);
    ::operator delete(allocation);
}

extern "C" void FailAllocationsAfter_nid_no_patch(std::size_t allocations) noexcept {
    threadHooks().beforeFailure = allocations;
    threadHooks().persistent = false;
    rearm(threadHooks());
}

extern "C" void FailEveryAllocationAfter_nid_no_patch(std::size_t allocations) noexcept {
    threadHooks().beforeFailure = allocations;
    threadHooks().persistent = true;
    rearm(threadHooks());
}

extern "C" void StopAllocationFailures_nid_no_patch() noexcept {
    threadHooks().beforeFailure = SIZE_MAX;
    threadHooks().persistent = false;
    rearm(threadHooks());
}

extern "C" bool AllocationFailurePending_nid_no_patch() noexcept {
    return threadHooks().beforeFailure != SIZE_MAX;
}

extern "C" int ArmedAllocationThreads_nid_no_patch() noexcept {
    return armedThreads.load(std::memory_order_relaxed);
}

extern "C" void* APS5_WRAPPED_NEW(__wrap_)(std::size_t bytes) {
    if (armedThreads.load(std::memory_order_relaxed) == 0) [[likely]] return APS5_WRAPPED_NEW(__real_)(bytes);
    auto* state = HostThreadLocalIfPresent<AllocationHooks, HooksStorage>();
    if (state != nullptr && state->armed) [[unlikely]] observe(*state);
    return APS5_WRAPPED_NEW(__real_)(bytes);
}
