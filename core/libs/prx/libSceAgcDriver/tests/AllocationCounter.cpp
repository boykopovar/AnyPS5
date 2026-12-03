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

std::atomic<int> armedThreads{0};

struct AllocationHooks {
    bool armed = false;
    bool counting = false;
    std::size_t counted = 0;
    std::size_t beforeFailure = SIZE_MAX;

    AllocationHooks() = default;
    AllocationHooks(const AllocationHooks&) = delete;
    AllocationHooks& operator=(const AllocationHooks&) = delete;

    ~AllocationHooks() {
        counting = false;
        beforeFailure = SIZE_MAX;
        if (!armed) return;
        armed = false;
        armedThreads.fetch_sub(1, std::memory_order_relaxed);
    }
};

thread_local AllocationHooks hooks;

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
        state.beforeFailure = SIZE_MAX;
        rearm(state);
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
    rearm(hooks);
}

extern "C" void StopAllocationFailures_nid_no_patch() noexcept {
    hooks.beforeFailure = SIZE_MAX;
    rearm(hooks);
}

extern "C" bool AllocationFailurePending_nid_no_patch() noexcept {
    return hooks.beforeFailure != SIZE_MAX;
}

extern "C" int ArmedAllocationThreads_nid_no_patch() noexcept {
    return armedThreads.load(std::memory_order_relaxed);
}

extern "C" void* APS5_WRAPPED_NEW(__wrap_)(std::size_t bytes) {
    if (armedThreads.load(std::memory_order_relaxed) == 0) [[likely]] return APS5_WRAPPED_NEW(__real_)(bytes);
    auto& state = hooks;
    if (state.armed) [[unlikely]] observe(state);
    return APS5_WRAPPED_NEW(__real_)(bytes);
}
