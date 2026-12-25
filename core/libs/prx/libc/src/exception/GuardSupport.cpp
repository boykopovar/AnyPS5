#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/exceptions/Runtime.hpp"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#include <thread>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace LibcGuard {
class ActiveStack {
    static constexpr std::size_t InlineCapacity = 64;
    std::uint64_t* inlineSlots[InlineCapacity] {};
    std::uint64_t** overflow {};
    std::size_t depth {};
    std::size_t capacity {InlineCapacity};
#ifndef _WIN32
    bool destroyed {};
#endif

    std::uint64_t** Data() { return overflow ? overflow : inlineSlots; }
    std::uint64_t* const* Data() const { return overflow ? overflow : inlineSlots; }

public:
    ActiveStack() = default;
    ActiveStack(const ActiveStack&) = delete;
    ActiveStack& operator=(const ActiveStack&) = delete;

#ifdef _WIN32
    ~ActiveStack() {
        std::free(overflow);
    }
#else
    void Teardown() {
        std::free(overflow);
        overflow = nullptr;
        capacity = InlineCapacity;
        depth = 0;
        destroyed = true;
    }

    static void ArmTeardown();
#endif

    bool Contains(const std::uint64_t* guardObject) const {
        std::uint64_t* const* items = Data();
        for (std::size_t i = 0; i < depth; ++i)
            if (items[i] == guardObject) return true;
        return false;
    }

    bool Push(std::uint64_t* guardObject) {
        if (depth == capacity) {
            if (capacity > std::numeric_limits<std::size_t>::max() / 2 / sizeof(std::uint64_t*)) return false;
            const std::size_t nextCapacity = capacity * 2;
#ifndef _WIN32
            if (!destroyed) ArmTeardown();
#endif
            auto* grown = static_cast<std::uint64_t**>(std::realloc(overflow, nextCapacity * sizeof(std::uint64_t*)));
            if (!grown) return false;
            if (!overflow) std::memcpy(grown, inlineSlots, InlineCapacity * sizeof(std::uint64_t*));
            overflow = grown;
            capacity = nextCapacity;
        }
        Data()[depth++] = guardObject;
        return true;
    }

    bool Remove(const std::uint64_t* guardObject) {
        std::uint64_t** items = Data();
        for (std::size_t i = depth; i > 0; --i) {
            const std::size_t idx = i - 1;
            if (items[idx] == guardObject) {
                if (idx != --depth) items[idx] = items[depth];
#ifndef _WIN32
                if (destroyed && depth == 0 && overflow != nullptr) {
                    std::free(overflow);
                    overflow = nullptr;
                    capacity = InlineCapacity;
                }
#endif
                return true;
            }
        }
        return false;
    }
};

#ifdef _WIN32
void WINAPI DestroyActiveStack(void* state) {
    if (!state) return;
    auto* stack = static_cast<ActiveStack*>(state);
    stack->~ActiveStack();
    std::free(stack);
}

DWORD ActiveStackFlsIndex() {
    static const DWORD index = FlsAlloc(DestroyActiveStack);
    return index;
}

ActiveStack* GetActiveStack(bool create) {
    const DWORD index = ActiveStackFlsIndex();
    if (index == FLS_OUT_OF_INDEXES) return nullptr;
    auto* stack = static_cast<ActiveStack*>(FlsGetValue(index));
    if (stack || !create) return stack;
    void* storage = std::malloc(sizeof(ActiveStack));
    if (!storage) return nullptr;
    stack = new (storage) ActiveStack();
    if (!FlsSetValue(index, stack)) {
        stack->~ActiveStack();
        std::free(stack);
        return nullptr;
    }
    return stack;
}
#else
thread_local ActiveStack stack {};

struct ActiveStackTeardown {
    ~ActiveStackTeardown() { stack.Teardown(); }
};

void ActiveStack::ArmTeardown() {
    thread_local ActiveStackTeardown teardown;
    static_cast<void>(teardown);
}

ActiveStack* GetActiveStack(bool) {
    return &stack;
}
#endif
}

extern "C" {

int APS5_VABI __cxa_guard_acquire_nid_no_patch(std::uint64_t* guardObject) {
    auto* bytes = reinterpret_cast<unsigned char*>(guardObject);
    std::atomic_ref<unsigned char> initialized(bytes[0]);
    std::atomic_ref<unsigned char> lock(bytes[1]);
    if (initialized.load(std::memory_order_acquire)) return 0;
    if (auto* stack = LibcGuard::GetActiveStack(false); stack && stack->Contains(guardObject)) LibcException::Terminate();
    for (;;) {
        unsigned char expected = 0;
        if (lock.compare_exchange_weak(expected, 1, std::memory_order_acquire)) break;
        if (initialized.load(std::memory_order_acquire)) return 0;
        ReapRaisedDeliveries_nid_no_patch();
        std::this_thread::yield();
    }
    if (initialized.load(std::memory_order_acquire)) { lock.store(0, std::memory_order_release); return 0; }
    auto* stack = LibcGuard::GetActiveStack(true);
    if (!stack || !stack->Push(guardObject)) {
        lock.store(0, std::memory_order_release);
        LibcException::Terminate();
    }
    return 1;
}

int APS5_VABI __cxa_guard_acquire_nid_postfix(std::uint64_t* guardObject) {
    return __cxa_guard_acquire_nid_no_patch(guardObject);
}

void APS5_VABI __cxa_guard_release_nid_no_patch(std::uint64_t* guardObject) {
    auto* stack = LibcGuard::GetActiveStack(false);
    if (!stack || !stack->Remove(guardObject)) LibcException::Terminate();
    auto* bytes = reinterpret_cast<unsigned char*>(guardObject);
    std::atomic_ref<unsigned char>(bytes[0]).store(1, std::memory_order_release);
    std::atomic_ref<unsigned char>(bytes[1]).store(0, std::memory_order_release);
}

void APS5_VABI __cxa_guard_release_nid_postfix(std::uint64_t* guardObject) {
    __cxa_guard_release_nid_no_patch(guardObject);
}
void APS5_VABI __cxa_guard_abort_nid_no_patch(std::uint64_t* guardObject) {
    auto* stack = LibcGuard::GetActiveStack(false);
    if (!stack || !stack->Remove(guardObject)) LibcException::Terminate();
    auto* bytes = reinterpret_cast<unsigned char*>(guardObject);
    std::atomic_ref<unsigned char>(bytes[1]).store(0, std::memory_order_release);
}

void APS5_VABI __cxa_guard_abort_nid_postfix(std::uint64_t* guardObject) {
    __cxa_guard_abort_nid_no_patch(guardObject);
}

}
