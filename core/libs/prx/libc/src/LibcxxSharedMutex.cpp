//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
// https://github.com/llvm/llvm-project/blob/6009708b4367171ccdbf4b5905cb6a803753fe18/libcxx/src/shared_mutex.cpp

#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <atomic>
#include <cstdint>
#include <stdexcept>

namespace {

struct GuestSharedMutex {
    PthreadMutex mutex;
    PthreadCond gate1;
    PthreadCond gate2;
    unsigned state;
    unsigned padding;
};
static_assert(sizeof(GuestSharedMutex) == 32);

struct GuestUniqueLock {
    PthreadMutex* mutex;
    bool owns;
    std::uint8_t padding[7]{};
};
static_assert(sizeof(GuestUniqueLock) == 16);

constexpr unsigned writeEntered = 1U << 31;
constexpr unsigned gate1WaiterBit = 1U << 30;
constexpr unsigned readerMask = ~(writeEntered | gate1WaiterBit);

bool TryAcquireSharedState(std::atomic_ref<unsigned> stateRef, bool clearWaiter) {
    unsigned state = stateRef.load(std::memory_order_acquire);
    while ((state & writeEntered) == 0U && (state & readerMask) < readerMask) {
        const unsigned next = (state + 1U) & (clearWaiter ? ~gate1WaiterBit : ~0U);
        if (stateRef.compare_exchange_weak(state, next, std::memory_order_acq_rel, std::memory_order_acquire))
            return true;
    }
    return false;
}

bool TryAcquireWriteState(std::atomic_ref<unsigned> stateRef, bool clearWaiter) {
    unsigned state = stateRef.load(std::memory_order_acquire);
    while ((state & writeEntered) == 0U) {
        const unsigned next = (state | writeEntered) & (clearWaiter ? ~gate1WaiterBit : ~0U);
        if (stateRef.compare_exchange_weak(state, next, std::memory_order_acq_rel, std::memory_order_acquire))
            return true;
    }
    return false;
}

GuestSharedMutex* Checked(GuestSharedMutex* self) {
    if (reinterpret_cast<std::uintptr_t>(self) % alignof(GuestSharedMutex) != 0 ||
        !GuestWritable_nid_no_patch(self, sizeof(*self)))
        throw std::invalid_argument("invalid shared mutex address");
    return self;
}

class Guard {
public:
    explicit Guard(GuestSharedMutex* self) : lock{&self->mutex, true} {
        _ZNSt3__15mutex4lockEv_nid_postfix(lock.mutex);
    }

    ~Guard() { _ZNSt3__15mutex6unlockEv_nid_postfix(lock.mutex); }

    Guard(const Guard&) = delete;
    Guard& operator=(const Guard&) = delete;

    void Wait(PthreadCond* condition) {
        _ZNSt3__118condition_variable4waitERNS_11unique_lockINS_5mutexEEE_nid_postfix(condition, &lock);
    }

private:
    GuestUniqueLock lock;
};

class Gate1Waiter {
public:
    Gate1Waiter(GuestSharedMutex* self, std::atomic_ref<unsigned> stateRef) : self(self), stateRef(stateRef) {
        ++self->padding;
        stateRef.fetch_or(gate1WaiterBit, std::memory_order_acq_rel);
    }

    ~Gate1Waiter() {
        if (!released && --self->padding == 0U) {
            stateRef.fetch_and(~gate1WaiterBit, std::memory_order_acq_rel);
        }
    }

    bool IsLast() const { return self->padding == 1U; }

    void Commit() {
        --self->padding;
        released = true;
    }

    Gate1Waiter(const Gate1Waiter&) = delete;
    Gate1Waiter& operator=(const Gate1Waiter&) = delete;

private:
    GuestSharedMutex* self;
    std::atomic_ref<unsigned> stateRef;
    bool released = false;
};

}

extern "C" {

void APS5_VABI _ZNSt3__119__shared_mutex_baseC1Ev_nid_postfix(void* selfAddress) {
    auto* self = Checked(static_cast<GuestSharedMutex*>(selfAddress));
    self->mutex = nullptr;
    self->gate1 = nullptr;
    self->gate2 = nullptr;
    self->state = 0;
    self->padding = 0;
}

void APS5_VABI _ZNSt3__119__shared_mutex_base4lockEv_nid_postfix(void* selfAddress) {
    auto* self = Checked(static_cast<GuestSharedMutex*>(selfAddress));
    std::atomic_ref<unsigned> stateRef(self->state);
    unsigned expected = 0U;
    if (stateRef.compare_exchange_strong(expected, writeEntered, std::memory_order_acquire, std::memory_order_relaxed))
        return;
    Guard guard(self);
    if (!TryAcquireWriteState(stateRef, false)) {
        Gate1Waiter waiter(self, stateRef);
        while (!TryAcquireWriteState(stateRef, waiter.IsLast())) guard.Wait(&self->gate1);
        waiter.Commit();
    }
    while ((stateRef.load(std::memory_order_acquire) & readerMask) != 0U) guard.Wait(&self->gate2);
}

void APS5_VABI _ZNSt3__119__shared_mutex_base6unlockEv_nid_postfix(void* selfAddress) {
    auto* self = Checked(static_cast<GuestSharedMutex*>(selfAddress));
    std::atomic_ref<unsigned> stateRef(self->state);
    unsigned expected = writeEntered;
    if (stateRef.compare_exchange_strong(expected, 0U, std::memory_order_release, std::memory_order_relaxed))
        return;
    Guard guard(self);
    stateRef.fetch_and(~writeEntered, std::memory_order_acq_rel);
    _ZNSt3__118condition_variable10notify_allEv_nid_postfix(&self->gate1);
}

void APS5_VABI _ZNSt3__119__shared_mutex_base11lock_sharedEv_nid_postfix(void* selfAddress) {
    auto* self = Checked(static_cast<GuestSharedMutex*>(selfAddress));
    std::atomic_ref<unsigned> stateRef(self->state);
    unsigned state = stateRef.load(std::memory_order_acquire);
    while ((state & (writeEntered | gate1WaiterBit)) == 0U && (state & readerMask) < readerMask) {
        if (stateRef.compare_exchange_weak(state, state + 1U, std::memory_order_acquire, std::memory_order_acquire))
            return;
    }
    Guard guard(self);
    if (TryAcquireSharedState(stateRef, false)) return;
    Gate1Waiter waiter(self, stateRef);
    while (!TryAcquireSharedState(stateRef, waiter.IsLast())) guard.Wait(&self->gate1);
    waiter.Commit();
}

void APS5_VABI _ZNSt3__119__shared_mutex_base13unlock_sharedEv_nid_postfix(void* selfAddress) {
    auto* self = Checked(static_cast<GuestSharedMutex*>(selfAddress));
    std::atomic_ref<unsigned> stateRef(self->state);
    unsigned state = stateRef.load(std::memory_order_acquire);
    while ((state & (writeEntered | gate1WaiterBit)) == 0U && (state & readerMask) > 0U && (state & readerMask) < readerMask) {
        if (stateRef.compare_exchange_weak(state, state - 1U, std::memory_order_release, std::memory_order_acquire))
            return;
    }
    Guard guard(self);
    const unsigned prev = stateRef.fetch_sub(1U, std::memory_order_acq_rel);
    const unsigned readers = (prev & readerMask) - 1U;
    if ((prev & writeEntered) != 0U) {
        if (readers == 0U) _ZNSt3__118condition_variable10notify_oneEv_nid_postfix(&self->gate2);
    } else if (readers == readerMask - 1U) {
        _ZNSt3__118condition_variable10notify_oneEv_nid_postfix(&self->gate1);
    }
}

}
