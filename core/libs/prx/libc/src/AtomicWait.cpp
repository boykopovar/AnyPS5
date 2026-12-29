#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/AtomicWaitForwards.hpp"
#include "prx/libc/include/General.hpp"

#include <array>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace {

constexpr std::uint64_t InfiniteMilliseconds = 0xffffffff;
constexpr std::uint64_t LargestMilliseconds = 0x418938;
constexpr std::int32_t WakeAll = 0x7fffffff;
constexpr char WaitName[] = "SceLibcV2AtomicWait";

struct RegisteredForwards {
    std::atomic<decltype(AtomicWaitForwards_nid_no_patch::wait8)> wait8{nullptr};
    std::atomic<decltype(AtomicWaitForwards_nid_no_patch::wait16)> wait16{nullptr};
    std::atomic<decltype(AtomicWaitForwards_nid_no_patch::wait32)> wait32{nullptr};
    std::atomic<decltype(AtomicWaitForwards_nid_no_patch::wait64)> wait64{nullptr};
    std::atomic<decltype(AtomicWaitForwards_nid_no_patch::wake)> wake{nullptr};
};

RegisteredForwards registeredForwards;

template <typename TForward>
TForward RequireForward(const std::atomic<TForward>& slot, const char* function) {
    const TForward forward = slot.load(std::memory_order_acquire);
    if (!forward)
        throw std::runtime_error(std::string(function) + ": libkernel wait on address calls are not registered");
    return forward;
}

KernelUseconds Microseconds(std::uint64_t milliseconds) {
    return milliseconds < LargestMilliseconds ? static_cast<KernelUseconds>(milliseconds) * 1000 : 0xffffffff;
}

std::int64_t* CheckedLibcxxAtomic(const std::int64_t* storage, const char* function) {
    const auto address = reinterpret_cast<std::uintptr_t>(storage);
    if (!storage || address % alignof(std::int64_t) != 0)
        throw std::invalid_argument(std::string(function) + ": invalid 64-bit atomic address");
    std::int64_t probe = 0;
    const int savedErrno = errno;
    const bool readable = GuestCopyIn_nid_no_patch(&probe, storage, sizeof(probe));
    errno = savedErrno;
    if (!readable)
        throw std::invalid_argument(std::string(function) + ": invalid 64-bit atomic address");
    return const_cast<std::int64_t*>(storage);
}

struct alignas(64) ContentionEntry {
    std::atomic<std::int64_t> waiters{0};
    std::atomic<std::int64_t> sequence{0};
};

constexpr std::size_t ContentionEntries = 256;
std::array<ContentionEntry, ContentionEntries> contentionTable;

ContentionEntry& Contention(const void* location) {
    const auto address = reinterpret_cast<std::uintptr_t>(location);
    return contentionTable[(address ^ (address >> 8) ^ (address >> 16)) % ContentionEntries];
}

void NotifyLocation(const void* location) {
    auto& entry = Contention(location);
    entry.sequence.fetch_add(1, std::memory_order_seq_cst);
    if (entry.waiters.load(std::memory_order_seq_cst) != 0) __std_atomic_notify_all_direct_nid_postfix(&entry.sequence);
}

template<typename TValue, typename TWait>
int Wait(TWait wait, const void* storage, TValue expected, std::uint64_t milliseconds) {
    auto* address = static_cast<TValue*>(const_cast<void*>(storage));
    if (milliseconds == InfiniteMilliseconds) {
        wait(address, expected, nullptr, WaitName);
        return 1;
    }
    KernelUseconds timeout = Microseconds(milliseconds);
    wait(address, expected, &timeout, WaitName);
    return 1;
}

}

extern "C" {

void RegisterAtomicWaitForwards_nid_no_patch(const AtomicWaitForwards_nid_no_patch* forwards) {
    registeredForwards.wait8.store(forwards ? forwards->wait8 : nullptr, std::memory_order_release);
    registeredForwards.wait16.store(forwards ? forwards->wait16 : nullptr, std::memory_order_release);
    registeredForwards.wait32.store(forwards ? forwards->wait32 : nullptr, std::memory_order_release);
    registeredForwards.wait64.store(forwards ? forwards->wait64 : nullptr, std::memory_order_release);
    registeredForwards.wake.store(forwards ? forwards->wake : nullptr, std::memory_order_release);
}

int APS5_VABI __std_atomic_wait_direct_8_nid_postfix(const void* storage, std::uint8_t expected, std::uint64_t milliseconds) {
    return Wait(RequireForward(registeredForwards.wait8, __func__), storage, expected, milliseconds);
}

int APS5_VABI __std_atomic_wait_direct_16_nid_postfix(const void* storage, std::uint16_t expected, std::uint64_t milliseconds) {
    return Wait(RequireForward(registeredForwards.wait16, __func__), storage, expected, milliseconds);
}

int APS5_VABI __std_atomic_wait_direct_32_nid_postfix(const void* storage, std::uint32_t expected, std::uint64_t milliseconds) {
    return Wait(RequireForward(registeredForwards.wait32, __func__), storage, expected, milliseconds);
}

int APS5_VABI __std_atomic_wait_direct_64_nid_postfix(const void* storage, std::uint64_t expected, std::uint64_t milliseconds) {
    return Wait(RequireForward(registeredForwards.wait64, __func__), storage, expected, milliseconds);
}

void APS5_VABI __std_atomic_notify_one_direct_nid_postfix(const void* storage) {
    RequireForward(registeredForwards.wake, __func__)(const_cast<void*>(storage), 1);
}

void APS5_VABI __std_atomic_notify_all_direct_nid_postfix(const void* storage) {
    RequireForward(registeredForwards.wake, __func__)(const_cast<void*>(storage), WakeAll);
}

std::int64_t APS5_VABI _ZNSt3__123__libcpp_atomic_monitorEPVKNS_17__cxx_atomic_implIlNS_22__cxx_atomic_base_implIlEEEE_nid_postfix(const std::int64_t* storage) {
    return std::atomic_ref<std::int64_t>(*CheckedLibcxxAtomic(storage, __func__)).load(std::memory_order_acquire);
}

void APS5_VABI _ZNSt3__120__libcpp_atomic_waitEPVKNS_17__cxx_atomic_implIlNS_22__cxx_atomic_base_implIlEEEEl_nid_postfix(const std::int64_t* storage, std::int64_t expected) {
    __std_atomic_wait_direct_64_nid_postfix(CheckedLibcxxAtomic(storage, __func__), static_cast<std::uint64_t>(expected), InfiniteMilliseconds);
}

void APS5_VABI _ZNSt3__123__cxx_atomic_notify_oneEPVKNS_17__cxx_atomic_implIlNS_22__cxx_atomic_base_implIlEEEE_nid_postfix(const std::int64_t* storage) {
    __std_atomic_notify_one_direct_nid_postfix(CheckedLibcxxAtomic(storage, __func__));
}

std::int64_t APS5_VABI _ZNSt3__123__libcpp_atomic_monitorEPVKv_nid_postfix(const void* location) {
    return Contention(location).sequence.load(std::memory_order_acquire);
}

void APS5_VABI _ZNSt3__120__libcpp_atomic_waitEPVKvl_nid_postfix(const void* location, std::int64_t expected) {
    auto& entry = Contention(location);
    entry.waiters.fetch_add(1, std::memory_order_seq_cst);
    try {
        __std_atomic_wait_direct_64_nid_postfix(&entry.sequence, static_cast<std::uint64_t>(expected), InfiniteMilliseconds);
    } catch (...) {
        entry.waiters.fetch_sub(1, std::memory_order_release);
        throw;
    }
    entry.waiters.fetch_sub(1, std::memory_order_release);
}

void APS5_VABI _ZNSt3__123__cxx_atomic_notify_oneEPVKv_nid_postfix(const void* location) {
    NotifyLocation(location);
}

void APS5_VABI _ZNSt3__123__cxx_atomic_notify_allEPVKv_nid_postfix(const void* location) {
    NotifyLocation(location);
}

}
