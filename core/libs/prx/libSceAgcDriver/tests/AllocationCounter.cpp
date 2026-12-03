#include "AllocationCounter.hpp"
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

struct AllocationHooks {
    bool armed = false;
    bool counting = false;
    std::size_t counted = 0;
    std::size_t beforeFailure = SIZE_MAX;
    bool persistent = false;
};

thread_local AllocationHooks hooks;
std::atomic<int> armedThreads{0};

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
    hooks.counted = 0;
    hooks.counting = true;
    rearm(hooks);
}

extern "C" std::size_t EndAllocationCount_nid_no_patch() noexcept {
    hooks.counting = false;
    rearm(hooks);
    return hooks.counted;
}

extern "C" void AllocateForCount_nid_no_patch(std::size_t bytes) {
    void* (*volatile allocate)(std::size_t) = &::operator new;
    void* allocation = allocate(bytes);
    ::operator delete(allocation);
}

extern "C" void FailAllocationsAfter_nid_no_patch(std::size_t allocations) noexcept {
    hooks.beforeFailure = allocations;
    hooks.persistent = false;
    rearm(hooks);
}

extern "C" void FailEveryAllocationAfter_nid_no_patch(std::size_t allocations) noexcept {
    hooks.beforeFailure = allocations;
    hooks.persistent = true;
    rearm(hooks);
}

extern "C" void StopAllocationFailures_nid_no_patch() noexcept {
    hooks.beforeFailure = SIZE_MAX;
    hooks.persistent = false;
    rearm(hooks);
}

extern "C" bool AllocationFailurePending_nid_no_patch() noexcept {
    return hooks.beforeFailure != SIZE_MAX;
}

extern "C" void* APS5_WRAPPED_NEW(__wrap_)(std::size_t bytes) {
    if (armedThreads.load(std::memory_order_relaxed) == 0) [[likely]] return APS5_WRAPPED_NEW(__real_)(bytes);
    auto& state = hooks;
    if (state.armed) [[unlikely]] observe(state);
    return APS5_WRAPPED_NEW(__real_)(bytes);
}
