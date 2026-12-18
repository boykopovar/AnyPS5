#include "prx/libc/include/Api.hpp"
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <thread>

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/PreciseWait.hpp"

namespace {

constexpr int MemoryOrderRelaxed = 0;
constexpr int MemoryOrderConsume = 1;
constexpr int MemoryOrderAcquire = 2;
constexpr int MemoryOrderRelease = 3;
constexpr int MemoryOrderAcqRel = 4;
constexpr int MemoryOrderSeqCst = 5;

enum class FetchOp {
    Add,
    Sub,
    And,
    Or,
    Xor
};

bool IsValidOrder(int order) {
    return order >= 0 && order <= MemoryOrderSeqCst;
}

template<typename TValue>
void Store(volatile TValue* target, TValue value, int order) {
    switch (order) {
    case MemoryOrderRelaxed:
        __atomic_store_n(target, value, __ATOMIC_RELAXED);
        return;
    case MemoryOrderRelease:
        __atomic_store_n(target, value, __ATOMIC_RELEASE);
        return;
    default:
        __atomic_store_n(target, value, __ATOMIC_SEQ_CST);
        return;
    }
}

template<typename TValue>
TValue Load(const volatile TValue* target, int order) {
    switch (order) {
    case MemoryOrderRelaxed:
        return __atomic_load_n(target, __ATOMIC_RELAXED);
    case MemoryOrderConsume:
    case MemoryOrderAcquire:
        return __atomic_load_n(target, __ATOMIC_ACQUIRE);
    default:
        return __atomic_load_n(target, __ATOMIC_SEQ_CST);
    }
}

template<typename TValue>
TValue Exchange(volatile TValue* target, TValue value, int order) {
    switch (order) {
    case MemoryOrderRelaxed:
        return __atomic_exchange_n(target, value, __ATOMIC_RELAXED);
    case MemoryOrderConsume:
    case MemoryOrderAcquire:
        return __atomic_exchange_n(target, value, __ATOMIC_ACQUIRE);
    case MemoryOrderRelease:
        return __atomic_exchange_n(target, value, __ATOMIC_RELEASE);
    case MemoryOrderAcqRel:
        return __atomic_exchange_n(target, value, __ATOMIC_ACQ_REL);
    default:
        return __atomic_exchange_n(target, value, __ATOMIC_SEQ_CST);
    }
}

template<int SuccessOrder, typename TValue>
int CompareExchangeWithSuccess(volatile TValue* target, TValue* expected, TValue desired, int failureOrder) {
    if (failureOrder == MemoryOrderRelaxed) {
        return __atomic_compare_exchange_n(target, expected, desired, false, SuccessOrder, __ATOMIC_RELAXED) ? 1 : 0;
    }
    if (failureOrder == MemoryOrderConsume || failureOrder == MemoryOrderAcquire || failureOrder == MemoryOrderAcqRel) {
        if constexpr (SuccessOrder == __ATOMIC_RELAXED || SuccessOrder == __ATOMIC_RELEASE) {
            constexpr int promoted = SuccessOrder == __ATOMIC_RELAXED ? __ATOMIC_ACQUIRE : __ATOMIC_ACQ_REL;
            return __atomic_compare_exchange_n(target, expected, desired, false, promoted, __ATOMIC_ACQUIRE) ? 1 : 0;
        } else {
            return __atomic_compare_exchange_n(target, expected, desired, false, SuccessOrder, __ATOMIC_ACQUIRE) ? 1 : 0;
        }
    }
    return __atomic_compare_exchange_n(target, expected, desired, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST) ? 1 : 0;
}

template<typename TValue>
int CompareExchange(volatile TValue* target, TValue* expected, TValue desired, int successOrder, int failureOrder) {
    switch (successOrder) {
    case MemoryOrderRelaxed:
        return CompareExchangeWithSuccess<__ATOMIC_RELAXED>(target, expected, desired, failureOrder);
    case MemoryOrderConsume:
    case MemoryOrderAcquire:
        return CompareExchangeWithSuccess<__ATOMIC_ACQUIRE>(target, expected, desired, failureOrder);
    case MemoryOrderRelease:
        return CompareExchangeWithSuccess<__ATOMIC_RELEASE>(target, expected, desired, failureOrder);
    case MemoryOrderAcqRel:
        return CompareExchangeWithSuccess<__ATOMIC_ACQ_REL>(target, expected, desired, failureOrder);
    default:
        return CompareExchangeWithSuccess<__ATOMIC_SEQ_CST>(target, expected, desired, failureOrder);
    }
}

template<FetchOp Op, int Order, typename TValue>
TValue ExecuteFetch(volatile TValue* target, TValue value) {
    if constexpr (Op == FetchOp::Add) {
        return __atomic_fetch_add(target, value, Order);
    } else if constexpr (Op == FetchOp::Sub) {
        return __atomic_fetch_sub(target, value, Order);
    } else if constexpr (Op == FetchOp::And) {
        return __atomic_fetch_and(target, value, Order);
    } else if constexpr (Op == FetchOp::Or) {
        return __atomic_fetch_or(target, value, Order);
    } else {
        return __atomic_fetch_xor(target, value, Order);
    }
}

template<FetchOp Op, typename TValue>
TValue Fetch(volatile TValue* target, TValue value, int order) {
    switch (order) {
    case MemoryOrderRelaxed:
        return ExecuteFetch<Op, __ATOMIC_RELAXED>(target, value);
    case MemoryOrderConsume:
    case MemoryOrderAcquire:
        return ExecuteFetch<Op, __ATOMIC_ACQUIRE>(target, value);
    case MemoryOrderRelease:
        return ExecuteFetch<Op, __ATOMIC_RELEASE>(target, value);
    case MemoryOrderAcqRel:
        return ExecuteFetch<Op, __ATOMIC_ACQ_REL>(target, value);
    default:
        return ExecuteFetch<Op, __ATOMIC_SEQ_CST>(target, value);
    }
}

#if defined(__GNUC__) || defined(__clang__)
[[gnu::noinline]]
#endif
void LockFlagContended(volatile unsigned char* flag) {
    for (unsigned int spin = 0;; ++spin) {
        if (__atomic_load_n(flag, __ATOMIC_RELAXED) == 0 && __atomic_exchange_n(flag, static_cast<unsigned char>(1), __ATOMIC_ACQUIRE) == 0) {
            return;
        }
        if ((spin & 63u) == 63u) {
            std::this_thread::yield();
        } else {
            PreciseSpinPause();
        }
    }
}

void LockFlag(volatile unsigned char* flag) {
    if (flag == nullptr) APS5_INVALID_ARG_EX;
    if (__atomic_exchange_n(flag, static_cast<unsigned char>(1), __ATOMIC_ACQUIRE) != 0) [[unlikely]] {
        LockFlagContended(flag);
    }
}

void UnlockFlag(volatile unsigned char* flag) {
    if (flag == nullptr) APS5_INVALID_ARG_EX;
    __atomic_store_n(flag, static_cast<unsigned char>(0), __ATOMIC_RELEASE);
}

void CopyBytes(volatile void* destination, const volatile void* source, std::size_t size) {
    if (size == 0) return;
    std::memmove(const_cast<void*>(destination), const_cast<const void*>(source), size);
}

void ExchangeBytes(volatile void* target, volatile void* value, std::size_t size) {
    auto* object = static_cast<unsigned char*>(const_cast<void*>(target));
    auto* other = static_cast<unsigned char*>(const_cast<void*>(value));
    if (object == other) return;
    for (std::size_t i = 0; i < size; ++i) {
        const unsigned char byte = object[i];
        object[i] = other[i];
        other[i] = byte;
    }
}

int LockedCompareExchange(volatile unsigned char* flag, std::size_t size, volatile void* target, void* expected, const void* desired) {
    if (flag == nullptr) APS5_INVALID_ARG_EX;
    if (size == 0) {
        LockFlag(flag);
        UnlockFlag(flag);
        return 1;
    }
    if (target == nullptr || expected == nullptr || desired == nullptr) APS5_INVALID_ARG_EX;
    LockFlag(flag);
    void* object = const_cast<void*>(target);
    const bool equal = std::memcmp(object, expected, size) == 0;
    if (equal) {
        std::memcpy(object, desired, size);
    } else {
        std::memcpy(expected, object, size);
    }
    UnlockFlag(flag);
    return equal ? 1 : 0;
}

}

extern "C" {

std::uint8_t APS5_VABI _Fetch_and_seq_cst_1_nid_postfix(volatile std::uint8_t* target, std::uint8_t value) { return __atomic_fetch_and(target, value, __ATOMIC_SEQ_CST); }
std::uint16_t APS5_VABI _Fetch_and_seq_cst_2_nid_postfix(volatile std::uint16_t* target, std::uint16_t value) { return __atomic_fetch_and(target, value, __ATOMIC_SEQ_CST); }
std::uint32_t APS5_VABI _Fetch_and_seq_cst_4_nid_postfix(volatile std::uint32_t* target, std::uint32_t value) { return __atomic_fetch_and(target, value, __ATOMIC_SEQ_CST); }

std::uint8_t APS5_VABI _Fetch_or_seq_cst_1_nid_postfix(volatile std::uint8_t* target, std::uint8_t value) { return __atomic_fetch_or(target, value, __ATOMIC_SEQ_CST); }
std::uint16_t APS5_VABI _Fetch_or_seq_cst_2_nid_postfix(volatile std::uint16_t* target, std::uint16_t value) { return __atomic_fetch_or(target, value, __ATOMIC_SEQ_CST); }
std::uint32_t APS5_VABI _Fetch_or_seq_cst_4_nid_postfix(volatile std::uint32_t* target, std::uint32_t value) { return __atomic_fetch_or(target, value, __ATOMIC_SEQ_CST); }

std::uint8_t APS5_VABI _Fetch_xor_seq_cst_1_nid_postfix(volatile std::uint8_t* target, std::uint8_t value) { return __atomic_fetch_xor(target, value, __ATOMIC_SEQ_CST); }
std::uint16_t APS5_VABI _Fetch_xor_seq_cst_2_nid_postfix(volatile std::uint16_t* target, std::uint16_t value) { return __atomic_fetch_xor(target, value, __ATOMIC_SEQ_CST); }
std::uint32_t APS5_VABI _Fetch_xor_seq_cst_4_nid_postfix(volatile std::uint32_t* target, std::uint32_t value) { return __atomic_fetch_xor(target, value, __ATOMIC_SEQ_CST); }

std::uint64_t APS5_VABI _Fetch_add_8_nid_postfix(volatile std::uint64_t* target, std::uint64_t value) { return __atomic_fetch_add(target, value, __ATOMIC_SEQ_CST); }
std::uint64_t APS5_VABI _Fetch_and_8_nid_postfix(volatile std::uint64_t* target, std::uint64_t value) { return __atomic_fetch_and(target, value, __ATOMIC_SEQ_CST); }
std::uint64_t APS5_VABI _Fetch_or_8_nid_postfix(volatile std::uint64_t* target, std::uint64_t value) { return __atomic_fetch_or(target, value, __ATOMIC_SEQ_CST); }
std::uint64_t APS5_VABI _Fetch_xor_8_nid_postfix(volatile std::uint64_t* target, std::uint64_t value) { return __atomic_fetch_xor(target, value, __ATOMIC_SEQ_CST); }

void APS5_VABI _Atomic_store_1_nid_postfix(volatile std::uint8_t* target, std::uint8_t value, int order) { Store(target, value, order); }
void APS5_VABI _Atomic_store_2_nid_postfix(volatile std::uint16_t* target, std::uint16_t value, int order) { Store(target, value, order); }
void APS5_VABI _Atomic_store_4_nid_postfix(volatile std::uint32_t* target, std::uint32_t value, int order) { Store(target, value, order); }
void APS5_VABI _Atomic_store_8_nid_postfix(volatile std::uint64_t* target, std::uint64_t value, int order) { Store(target, value, order); }

std::uint8_t APS5_VABI _Atomic_load_1_nid_postfix(volatile std::uint8_t* target, int order) { return Load(target, order); }
std::uint16_t APS5_VABI _Atomic_load_2_nid_postfix(volatile std::uint16_t* target, int order) { return Load(target, order); }
std::uint64_t APS5_VABI _Atomic_load_8_nid_postfix(volatile std::uint64_t* target, int order) {
    if (order == MemoryOrderRelease || order == MemoryOrderAcqRel || !IsValidOrder(order)) return 0;
    return Load(target, order);
}

std::uint8_t APS5_VABI _Atomic_exchange_1_nid_postfix(volatile std::uint8_t* target, std::uint8_t value, int order) { return Exchange(target, value, order); }
std::uint16_t APS5_VABI _Atomic_exchange_2_nid_postfix(volatile std::uint16_t* target, std::uint16_t value, int order) { return Exchange(target, value, order); }
std::uint32_t APS5_VABI _Atomic_exchange_4_nid_postfix(volatile std::uint32_t* target, std::uint32_t value, int order) { return Exchange(target, value, order); }
std::uint64_t APS5_VABI _Atomic_exchange_8_nid_postfix(volatile std::uint64_t* target, std::uint64_t value, int order) { return IsValidOrder(order) ? Exchange(target, value, order) : 0; }

int APS5_VABI _Atomic_compare_exchange_strong_1_nid_postfix(volatile std::uint8_t* target, std::uint8_t* expected, std::uint8_t desired, int successOrder, int failureOrder) {
    return CompareExchange(target, expected, desired, successOrder, failureOrder);
}

int APS5_VABI _Atomic_compare_exchange_strong_2_nid_postfix(volatile std::uint16_t* target, std::uint16_t* expected, std::uint16_t desired, int successOrder, int failureOrder) {
    return CompareExchange(target, expected, desired, successOrder, failureOrder);
}

int APS5_VABI _Atomic_compare_exchange_strong_4_nid_postfix(volatile std::uint32_t* target, std::uint32_t* expected, std::uint32_t desired, int successOrder, int failureOrder) {
    return CompareExchange(target, expected, desired, successOrder, failureOrder);
}

int APS5_VABI _Atomic_compare_exchange_strong_8_nid_postfix(volatile std::uint64_t* target, std::uint64_t* expected, std::uint64_t desired, int successOrder, int failureOrder) {
    return CompareExchange(target, expected, desired, successOrder, failureOrder);
}

int APS5_VABI _Atomic_compare_exchange_weak_1_nid_postfix(volatile std::uint8_t* target, std::uint8_t* expected, std::uint8_t desired, int successOrder, int failureOrder) {
    return CompareExchange(target, expected, desired, successOrder, failureOrder);
}

int APS5_VABI _Atomic_compare_exchange_weak_2_nid_postfix(volatile std::uint16_t* target, std::uint16_t* expected, std::uint16_t desired, int successOrder, int failureOrder) {
    return CompareExchange(target, expected, desired, successOrder, failureOrder);
}

int APS5_VABI _Atomic_compare_exchange_weak_8_nid_postfix(volatile std::uint64_t* target, std::uint64_t* expected, std::uint64_t desired, int successOrder, int failureOrder) {
    return CompareExchange(target, expected, desired, successOrder, failureOrder);
}

std::uint8_t APS5_VABI _Atomic_fetch_add_1_nid_postfix(volatile std::uint8_t* target, std::uint8_t value, int order) { return Fetch<FetchOp::Add>(target, value, order); }
std::uint16_t APS5_VABI _Atomic_fetch_add_2_nid_postfix(volatile std::uint16_t* target, std::uint16_t value, int order) { return Fetch<FetchOp::Add>(target, value, order); }
std::uint64_t APS5_VABI _Atomic_fetch_add_8_nid_postfix(volatile std::uint64_t* target, std::uint64_t value, int order) { return IsValidOrder(order) ? Fetch<FetchOp::Add>(target, value, order) : 0; }
std::uint8_t APS5_VABI _Atomic_fetch_sub_1_nid_postfix(volatile std::uint8_t* target, std::uint8_t value, int order) { return Fetch<FetchOp::Sub>(target, value, order); }
std::uint16_t APS5_VABI _Atomic_fetch_sub_2_nid_postfix(volatile std::uint16_t* target, std::uint16_t value, int order) { return Fetch<FetchOp::Sub>(target, value, order); }
std::uint64_t APS5_VABI _Atomic_fetch_sub_8_nid_postfix(volatile std::uint64_t* target, std::uint64_t value, int order) { return IsValidOrder(order) ? Fetch<FetchOp::Sub>(target, value, order) : 0; }
std::uint8_t APS5_VABI _Atomic_fetch_and_1_nid_postfix(volatile std::uint8_t* target, std::uint8_t value, int order) { return Fetch<FetchOp::And>(target, value, order); }
std::uint16_t APS5_VABI _Atomic_fetch_and_2_nid_postfix(volatile std::uint16_t* target, std::uint16_t value, int order) { return Fetch<FetchOp::And>(target, value, order); }
std::uint32_t APS5_VABI _Atomic_fetch_and_4_nid_postfix(volatile std::uint32_t* target, std::uint32_t value, int order) { return Fetch<FetchOp::And>(target, value, order); }
std::uint64_t APS5_VABI _Atomic_fetch_and_8_nid_postfix(volatile std::uint64_t* target, std::uint64_t value, int order) { return IsValidOrder(order) ? Fetch<FetchOp::And>(target, value, order) : 0; }
std::uint8_t APS5_VABI _Atomic_fetch_or_1_nid_postfix(volatile std::uint8_t* target, std::uint8_t value, int order) { return Fetch<FetchOp::Or>(target, value, order); }
std::uint16_t APS5_VABI _Atomic_fetch_or_2_nid_postfix(volatile std::uint16_t* target, std::uint16_t value, int order) { return Fetch<FetchOp::Or>(target, value, order); }
std::uint32_t APS5_VABI _Atomic_fetch_or_4_nid_postfix(volatile std::uint32_t* target, std::uint32_t value, int order) { return Fetch<FetchOp::Or>(target, value, order); }
std::uint64_t APS5_VABI _Atomic_fetch_or_8_nid_postfix(volatile std::uint64_t* target, std::uint64_t value, int order) { return IsValidOrder(order) ? Fetch<FetchOp::Or>(target, value, order) : 0; }
std::uint8_t APS5_VABI _Atomic_fetch_xor_1_nid_postfix(volatile std::uint8_t* target, std::uint8_t value, int order) { return Fetch<FetchOp::Xor>(target, value, order); }
std::uint16_t APS5_VABI _Atomic_fetch_xor_2_nid_postfix(volatile std::uint16_t* target, std::uint16_t value, int order) { return Fetch<FetchOp::Xor>(target, value, order); }
std::uint32_t APS5_VABI _Atomic_fetch_xor_4_nid_postfix(volatile std::uint32_t* target, std::uint32_t value, int order) { return Fetch<FetchOp::Xor>(target, value, order); }
std::uint64_t APS5_VABI _Atomic_fetch_xor_8_nid_postfix(volatile std::uint64_t* target, std::uint64_t value, int order) { return IsValidOrder(order) ? Fetch<FetchOp::Xor>(target, value, order) : 0; }

int APS5_VABI _Atomic_is_lock_free_1_nid_postfix() { return 1; }
int APS5_VABI _Atomic_is_lock_free_2_nid_postfix() { return 1; }
int APS5_VABI _Atomic_is_lock_free_4_nid_postfix() { return 1; }
int APS5_VABI _Atomic_is_lock_free_8_nid_postfix() { return 1; }

int APS5_VABI _Atomic_flag_test_and_set_nid_postfix(volatile unsigned char* flag, int order) {
    return Exchange(flag, static_cast<unsigned char>(1), order);
}

void APS5_VABI _Atomic_flag_clear_nid_postfix(volatile unsigned char* flag, int order) {
    Store(flag, static_cast<unsigned char>(0), order);
}

void APS5_VABI _Atomic_thread_fence_nid_postfix(int order) {
    switch (order) {
    case MemoryOrderConsume:
    case MemoryOrderAcquire:
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        return;
    case MemoryOrderRelease:
        __atomic_thread_fence(__ATOMIC_RELEASE);
        return;
    case MemoryOrderAcqRel:
        __atomic_thread_fence(__ATOMIC_ACQ_REL);
        return;
    case MemoryOrderSeqCst:
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        return;
    default:
        return;
    }
}

void APS5_VABI _Atomic_signal_fence_nid_postfix(int) {
}

alignas(64) static volatile unsigned char SharedPtrSpinLock = 0;

void APS5_VABI _Lock_shared_ptr_spin_lock_nid_postfix() { LockFlag(&SharedPtrSpinLock); }

void APS5_VABI _Unlock_shared_ptr_spin_lock_nid_postfix() { UnlockFlag(&SharedPtrSpinLock); }

void APS5_VABI _Atomic_copy_nid_postfix(volatile unsigned char* flag, std::size_t size, volatile void* target, const volatile void* source, int) {
    if (flag == nullptr) APS5_INVALID_ARG_EX;
    if (size == 0) {
        LockFlag(flag);
        UnlockFlag(flag);
        return;
    }
    if (target == nullptr || source == nullptr) APS5_INVALID_ARG_EX;
    LockFlag(flag);
    CopyBytes(target, source, size);
    UnlockFlag(flag);
}

void APS5_VABI _Atomic_exchange_nid_postfix(volatile unsigned char* flag, std::size_t size, volatile void* target, volatile void* value, int) {
    if (flag == nullptr) APS5_INVALID_ARG_EX;
    if (size == 0) {
        LockFlag(flag);
        UnlockFlag(flag);
        return;
    }
    if (target == nullptr || value == nullptr) APS5_INVALID_ARG_EX;
    LockFlag(flag);
    ExchangeBytes(target, value, size);
    UnlockFlag(flag);
}

int APS5_VABI _Atomic_compare_exchange_strong_nid_postfix(volatile unsigned char* flag, std::size_t size, volatile void* target, void* expected, const void* desired, int, int) {
    return LockedCompareExchange(flag, size, target, expected, desired);
}

int APS5_VABI _Atomic_compare_exchange_weak_nid_postfix(volatile unsigned char* flag, std::size_t size, volatile void* target, void* expected, const void* desired, int, int) {
    return LockedCompareExchange(flag, size, target, expected, desired);
}

std::uint8_t APS5_VABI __atomic_load_1_nid_postfix(const volatile std::uint8_t* target, int order) { return Load(target, order); }
std::uint16_t APS5_VABI __atomic_load_2_nid_postfix(const volatile std::uint16_t* target, int order) { return Load(target, order); }
std::uint32_t APS5_VABI __atomic_load_4_nid_postfix(const volatile std::uint32_t* target, int order) { return Load(target, order); }
std::uint64_t APS5_VABI __atomic_load_8_nid_postfix(const volatile std::uint64_t* target, int order) { return Load(target, order); }

void APS5_VABI __atomic_store_1_nid_postfix(volatile std::uint8_t* target, std::uint8_t value, int order) { Store(target, value, order); }
void APS5_VABI __atomic_store_2_nid_postfix(volatile std::uint16_t* target, std::uint16_t value, int order) { Store(target, value, order); }
void APS5_VABI __atomic_store_4_nid_postfix(volatile std::uint32_t* target, std::uint32_t value, int order) { Store(target, value, order); }
void APS5_VABI __atomic_store_8_nid_postfix(volatile std::uint64_t* target, std::uint64_t value, int order) { Store(target, value, order); }

std::uint8_t APS5_VABI __atomic_exchange_1_nid_postfix(volatile std::uint8_t* target, std::uint8_t value, int order) { return Exchange(target, value, order); }
std::uint16_t APS5_VABI __atomic_exchange_2_nid_postfix(volatile std::uint16_t* target, std::uint16_t value, int order) { return Exchange(target, value, order); }
std::uint32_t APS5_VABI __atomic_exchange_4_nid_postfix(volatile std::uint32_t* target, std::uint32_t value, int order) { return Exchange(target, value, order); }
std::uint64_t APS5_VABI __atomic_exchange_8_nid_postfix(volatile std::uint64_t* target, std::uint64_t value, int order) { return Exchange(target, value, order); }

int APS5_VABI __atomic_compare_exchange_1_nid_postfix(volatile std::uint8_t* target, std::uint8_t* expected, std::uint8_t desired, int successOrder, int failureOrder) {
    return CompareExchange(target, expected, desired, successOrder, failureOrder);
}

int APS5_VABI __atomic_compare_exchange_2_nid_postfix(volatile std::uint16_t* target, std::uint16_t* expected, std::uint16_t desired, int successOrder, int failureOrder) {
    return CompareExchange(target, expected, desired, successOrder, failureOrder);
}

int APS5_VABI __atomic_compare_exchange_4_nid_postfix(volatile std::uint32_t* target, std::uint32_t* expected, std::uint32_t desired, int successOrder, int failureOrder) {
    return CompareExchange(target, expected, desired, successOrder, failureOrder);
}

int APS5_VABI __atomic_compare_exchange_8_nid_postfix(volatile std::uint64_t* target, std::uint64_t* expected, std::uint64_t desired, int successOrder, int failureOrder) {
    return CompareExchange(target, expected, desired, successOrder, failureOrder);
}

std::uint8_t APS5_VABI __atomic_fetch_add_1_nid_postfix(volatile std::uint8_t* target, std::uint8_t value, int order) { return Fetch<FetchOp::Add>(target, value, order); }
std::uint16_t APS5_VABI __atomic_fetch_add_2_nid_postfix(volatile std::uint16_t* target, std::uint16_t value, int order) { return Fetch<FetchOp::Add>(target, value, order); }
std::uint32_t APS5_VABI __atomic_fetch_add_4_nid_postfix(volatile std::uint32_t* target, std::uint32_t value, int order) { return Fetch<FetchOp::Add>(target, value, order); }
std::uint64_t APS5_VABI __atomic_fetch_add_8_nid_postfix(volatile std::uint64_t* target, std::uint64_t value, int order) { return Fetch<FetchOp::Add>(target, value, order); }

std::uint8_t APS5_VABI __atomic_fetch_sub_1_nid_postfix(volatile std::uint8_t* target, std::uint8_t value, int order) { return Fetch<FetchOp::Sub>(target, value, order); }
std::uint16_t APS5_VABI __atomic_fetch_sub_2_nid_postfix(volatile std::uint16_t* target, std::uint16_t value, int order) { return Fetch<FetchOp::Sub>(target, value, order); }
std::uint32_t APS5_VABI __atomic_fetch_sub_4_nid_postfix(volatile std::uint32_t* target, std::uint32_t value, int order) { return Fetch<FetchOp::Sub>(target, value, order); }
std::uint64_t APS5_VABI __atomic_fetch_sub_8_nid_postfix(volatile std::uint64_t* target, std::uint64_t value, int order) { return Fetch<FetchOp::Sub>(target, value, order); }

std::uint8_t APS5_VABI __atomic_fetch_and_1_nid_postfix(volatile std::uint8_t* target, std::uint8_t value, int order) { return Fetch<FetchOp::And>(target, value, order); }
std::uint16_t APS5_VABI __atomic_fetch_and_2_nid_postfix(volatile std::uint16_t* target, std::uint16_t value, int order) { return Fetch<FetchOp::And>(target, value, order); }
std::uint32_t APS5_VABI __atomic_fetch_and_4_nid_postfix(volatile std::uint32_t* target, std::uint32_t value, int order) { return Fetch<FetchOp::And>(target, value, order); }
std::uint64_t APS5_VABI __atomic_fetch_and_8_nid_postfix(volatile std::uint64_t* target, std::uint64_t value, int order) { return Fetch<FetchOp::And>(target, value, order); }

std::uint8_t APS5_VABI __atomic_fetch_or_1_nid_postfix(volatile std::uint8_t* target, std::uint8_t value, int order) { return Fetch<FetchOp::Or>(target, value, order); }
std::uint16_t APS5_VABI __atomic_fetch_or_2_nid_postfix(volatile std::uint16_t* target, std::uint16_t value, int order) { return Fetch<FetchOp::Or>(target, value, order); }
std::uint32_t APS5_VABI __atomic_fetch_or_4_nid_postfix(volatile std::uint32_t* target, std::uint32_t value, int order) { return Fetch<FetchOp::Or>(target, value, order); }
std::uint64_t APS5_VABI __atomic_fetch_or_8_nid_postfix(volatile std::uint64_t* target, std::uint64_t value, int order) { return Fetch<FetchOp::Or>(target, value, order); }

std::uint8_t APS5_VABI __atomic_fetch_xor_1_nid_postfix(volatile std::uint8_t* target, std::uint8_t value, int order) { return Fetch<FetchOp::Xor>(target, value, order); }
std::uint16_t APS5_VABI __atomic_fetch_xor_2_nid_postfix(volatile std::uint16_t* target, std::uint16_t value, int order) { return Fetch<FetchOp::Xor>(target, value, order); }
std::uint32_t APS5_VABI __atomic_fetch_xor_4_nid_postfix(volatile std::uint32_t* target, std::uint32_t value, int order) { return Fetch<FetchOp::Xor>(target, value, order); }
std::uint64_t APS5_VABI __atomic_fetch_xor_8_nid_postfix(volatile std::uint64_t* target, std::uint64_t value, int order) { return Fetch<FetchOp::Xor>(target, value, order); }

}
