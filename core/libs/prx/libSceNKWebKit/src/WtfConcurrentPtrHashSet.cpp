// Derived from Sony PS5 WebKit 11.x revision 80f77e94c6, Source/WTF/wtf/ConcurrentPtrHashSet.cpp
/*
 * Copyright (C) 2017-2021 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE. 
 */

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceNKWebKit/include/WtfConcurrentPtrHashSet.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <thread>

namespace {

using Set = WTF::ConcurrentPtrHashSet;
using Table = WTF::ConcurrentPtrHashSetTable;

constexpr std::uint32_t kInitialSize = 32;
constexpr std::uint32_t kStubDefaultLoad = 10;
constexpr std::uint32_t kInlineTables = 4;
constexpr std::size_t kMinTablesCapacity = 16;
constexpr std::uint8_t kLockHeldBit = 1;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

template<typename T>
T ReadGuest(const T* source, const char* caller) {
    T value{};
    const ErrnoGuard saved;
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(value)))
        GuestFault_nid_no_patch(caller);
    return value;
}

template<typename T>
void WriteGuest(T* destination, const T& value, const char* caller) {
    const ErrnoGuard saved;
    if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(value)))
        GuestFault_nid_no_patch(caller);
}

void RequireReadable(const void* source, std::size_t size, const char* caller) {
    if (!size) return;
    const ErrnoGuard saved;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, size);
    if (!GuestReadable_nid_no_patch(source, size))
        GuestFault_nid_no_patch(caller);
}

void RequireWritable(void* destination, std::size_t size, const char* caller) {
    const ErrnoGuard saved;
    const GuestArena::HostWrite guard(destination, size);
    if (!guard.Open() || !GuestWritable_nid_no_patch(destination, size))
        GuestFault_nid_no_patch(caller);
}

template<typename T, typename Operation>
decltype(auto) WithAtomicWrite(T* target, const char* caller, Operation operation) {
    const ErrnoGuard saved;
    const GuestArena::HostWrite guard(target, sizeof(T));
    if (!guard.Open() || !GuestWritable_nid_no_patch(target, sizeof(T)))
        GuestFault_nid_no_patch(caller);
    return operation(std::atomic_ref<T>(*target));
}

template<typename T, typename Operation>
decltype(auto) WithAtomicRead(const T* target, const char* caller, Operation operation) {
    const ErrnoGuard saved;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(target, sizeof(T));
    if (!GuestReadable_nid_no_patch(target, sizeof(T)))
        GuestFault_nid_no_patch(caller);
    return operation(std::atomic_ref<T>(*const_cast<T*>(target)));
}

class SetLocker {
public:
    SetLocker(Set* set, const char* caller)
        : m_lock(&set->lock), m_caller(caller) {
        std::uint8_t expected = 0;
        for (;;) {
            const bool acquired = WithAtomicWrite(m_lock, m_caller, [&](std::atomic_ref<std::uint8_t> byte) {
                return byte.compare_exchange_weak(expected, kLockHeldBit, std::memory_order_acquire);
            });
            if (acquired) break;
            if (expected & ~kLockHeldBit)
                throw std::runtime_error("ConcurrentPtrHashSet: lock has parked threads");
            expected = 0;
            std::this_thread::yield();
        }
    }

    ~SetLocker() {
        WithAtomicWrite(m_lock, m_caller, [](std::atomic_ref<std::uint8_t> byte) {
            byte.store(0, std::memory_order_release);
        });
    }

    SetLocker(const SetLocker&) = delete;
    SetLocker& operator=(const SetLocker&) = delete;

private:
    std::uint8_t* m_lock;
    const char* m_caller;
};

Set* CheckedSet(Set* set, const char* caller) {
    if (!set) throw std::invalid_argument("ConcurrentPtrHashSet: null set");
    RequireWritable(set, sizeof(*set), caller);
    return set;
}

unsigned PtrHash(void* ptr) {
    auto key = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(ptr));
    key += ~(key << 32);
    key ^= (key >> 22);
    key += ~(key << 13);
    key ^= (key >> 8);
    key += (key << 3);
    key ^= (key >> 15);
    key += ~(key << 27);
    key ^= (key >> 31);
    return static_cast<unsigned>(key);
}

void** SlotPtr(Table* table, std::uint32_t index) {
    auto* array = reinterpret_cast<void**>(reinterpret_cast<std::byte*>(table) + offsetof(Table, array));
    return &array[index];
}

void* SlotLoad(const Table* table, std::uint32_t index, std::memory_order order, const char* caller) {
    auto* slot = SlotPtr(const_cast<Table*>(table), index);
    return WithAtomicRead(slot, caller, [order](std::atomic_ref<void*> entry) { return entry.load(order); });
}

void SlotStore(Table* table, std::uint32_t index, void* value, std::memory_order order, const char* caller) {
    WithAtomicWrite(SlotPtr(table, index), caller, [value, order](std::atomic_ref<void*> entry) { entry.store(value, order); });
}

bool SlotCompareExchangeStrong(Table* table, std::uint32_t index, void*& expected, void* desired, const char* caller) {
    return WithAtomicWrite(SlotPtr(table, index), caller, [&](std::atomic_ref<void*> entry) {
        return entry.compare_exchange_strong(expected, desired);
    });
}

std::uint32_t LoadGet(const Table* table, std::memory_order order, const char* caller) {
    return WithAtomicRead(&table->load, caller, [order](std::atomic_ref<std::uint32_t> load) { return load.load(order); });
}

void LoadSet(Table* table, std::uint32_t value, std::memory_order order, const char* caller) {
    WithAtomicWrite(&table->load, caller, [value, order](std::atomic_ref<std::uint32_t> load) { load.store(value, order); });
}

std::uint32_t LoadFetchAdd(Table* table, std::uint32_t delta, const char* caller) {
    return WithAtomicWrite(&table->load, caller, [delta](std::atomic_ref<std::uint32_t> load) { return load.fetch_add(delta); });
}

Table* CurrentGet(const Set* set, std::memory_order order, const char* caller) {
    return WithAtomicRead(&set->table, caller, [order](std::atomic_ref<Table*> current) { return current.load(order); });
}

void CurrentSet(Set* set, Table* table, std::memory_order order, const char* caller) {
    WithAtomicWrite(&set->table, caller, [table, order](std::atomic_ref<Table*> current) { current.store(table, order); });
}

Table* CreateTable(std::uint32_t size, const char* caller) {
    auto* table = static_cast<Table*>(_ZN3WTF10fastMallocEm(offsetof(Table, array) + sizeof(void*) * std::size_t{size}));
    WriteGuest(&table->size, size, caller);
    WriteGuest(&table->mask, size - 1, caller);
    LoadSet(table, 0, std::memory_order_relaxed, caller);
    for (std::uint32_t i = 0; i < size; ++i) SlotStore(table, i, nullptr, std::memory_order_relaxed, caller);
    return table;
}

void InitializeStub(Table& stub, const char* caller) {
    WriteGuest(&stub.size, std::uint32_t{0}, caller);
    WriteGuest(&stub.mask, std::uint32_t{0}, caller);
    LoadSet(&stub, kStubDefaultLoad, std::memory_order_relaxed, caller);
    SlotStore(&stub, 0, nullptr, std::memory_order_relaxed, caller);
}

void InitializeTables(Set* set, const char* caller) {
    Table** const inlineTables = set->tablesInline;
    WriteGuest(&set->tablesBuffer, inlineTables, caller);
    WriteGuest(&set->tablesCapacity, kInlineTables, caller);
    WriteGuest(&set->tablesSize, std::uint32_t{0}, caller);
}

void AppendTable(Set* set, Table* table, const char* caller) {
    auto tablesSize = ReadGuest(&set->tablesSize, caller);
    const auto tablesCapacity = ReadGuest(&set->tablesCapacity, caller);
    auto* tablesBuffer = ReadGuest(&set->tablesBuffer, caller);
    if (tablesSize == tablesCapacity) {
        const std::size_t capacity = tablesCapacity;
        const auto newCapacity = std::max<std::size_t>(capacity + 1, std::max(kMinTablesCapacity, capacity + capacity / 4 + 1));
        if (newCapacity > std::numeric_limits<std::uint32_t>::max() / sizeof(Table*))
            throw std::length_error("ConcurrentPtrHashSet: table list capacity overflow");
        auto* buffer = static_cast<Table**>(_ZN3WTF10fastMallocEm(newCapacity * sizeof(Table*)));
        RequireReadable(tablesBuffer, tablesSize * sizeof(Table*), caller);
        std::memcpy(buffer, tablesBuffer, tablesSize * sizeof(Table*));
        if (tablesBuffer != set->tablesInline) _ZN3WTF8fastFreeEPv(tablesBuffer);
        tablesBuffer = buffer;
        WriteGuest(&set->tablesBuffer, tablesBuffer, caller);
        WriteGuest(&set->tablesCapacity, static_cast<std::uint32_t>(newCapacity), caller);
    }
    WriteGuest(&tablesBuffer[tablesSize], table, caller);
    WriteGuest(&set->tablesSize, static_cast<std::uint32_t>(tablesSize + 1), caller);
}

void DestroyTables(Set* set, const char* caller) {
    const auto tablesSize = ReadGuest(&set->tablesSize, caller);
    auto* tablesBuffer = ReadGuest(&set->tablesBuffer, caller);
    if (tablesSize && !tablesBuffer) throw std::invalid_argument("ConcurrentPtrHashSet: null table list");
    for (std::uint32_t i = 0; i < tablesSize; ++i) _ZN3WTF8fastFreeEPv(ReadGuest(&tablesBuffer[i], caller));
    WriteGuest(&set->tablesSize, std::uint32_t{0}, caller);
    if (tablesBuffer != set->tablesInline) _ZN3WTF8fastFreeEPv(tablesBuffer);
    InitializeTables(set, caller);
}

void Initialize(Set* set, const char* caller) {
    auto* table = CreateTable(kInitialSize, caller);
    CurrentSet(set, table, std::memory_order_relaxed, caller);
    AppendTable(set, table, caller);
    InitializeStub(set->stubTable, caller);
}

void Construct(Set* set, const char* caller) {
    CheckedSet(set, caller);
    InitializeTables(set, caller);
    WriteGuest(&set->lock, std::uint8_t{0}, caller);
    Initialize(set, caller);
}

void Destroy(Set* set, const char* caller) {
    DestroyTables(CheckedSet(set, caller), caller);
}

void ResizeIfNecessary(Set* set, const char* caller) {
    SetLocker locker(set, caller);
    auto* table = CurrentGet(set, std::memory_order_relaxed, caller);
    if (table == &set->stubTable) throw std::runtime_error("ConcurrentPtrHashSet: stub table installed outside a resize");
    const auto tableSize = ReadGuest(&table->size, caller);
    if (LoadGet(table, std::memory_order_relaxed, caller) < tableSize / 2) return;
    if (tableSize > std::numeric_limits<std::uint32_t>::max() / 2)
        throw std::length_error("ConcurrentPtrHashSet: table size overflow");

    CurrentSet(set, &set->stubTable, std::memory_order_seq_cst, caller);

    auto* newTable = CreateTable(tableSize * 2, caller);
    const auto mask = ReadGuest(&newTable->mask, caller);
    std::uint32_t load = 0;
    for (std::uint32_t i = 0; i < tableSize; ++i) {
        auto* ptr = SlotLoad(table, i, std::memory_order_relaxed, caller);
        if (!ptr) continue;
        const auto startIndex = PtrHash(ptr) & mask;
        auto index = startIndex;
        for (;;) {
            auto* value = SlotLoad(newTable, index, std::memory_order_relaxed, caller);
            if (!value) {
                SlotStore(newTable, index, ptr, std::memory_order_relaxed, caller);
                break;
            }
            if (value == ptr) throw std::runtime_error("ConcurrentPtrHashSet: duplicate entry during resize");
            index = (index + 1) & mask;
            if (index == startIndex) throw std::runtime_error("ConcurrentPtrHashSet: resized table is full");
        }
        ++load;
    }
    LoadSet(newTable, load, std::memory_order_relaxed, caller);

    CurrentSet(set, newTable, std::memory_order_seq_cst, caller);
    LoadSet(&set->stubTable, kStubDefaultLoad, std::memory_order_seq_cst, caller);
    AppendTable(set, newTable, caller);
}

bool AddSlow(Set* set, Table* table, std::uint32_t mask, std::uint32_t startIndex, std::uint32_t index, void* ptr, const char* caller);

bool Add(Set* set, void* ptr, const char* caller) {
    auto* table = CurrentGet(set, std::memory_order_relaxed, caller);
    const auto mask = ReadGuest(&table->mask, caller);
    const auto startIndex = PtrHash(ptr) & mask;
    auto index = startIndex;
    for (;;) {
        auto* entry = SlotLoad(table, index, std::memory_order_relaxed, caller);
        if (!entry) return AddSlow(set, table, mask, startIndex, index, ptr, caller);
        if (entry == ptr) return false;
        index = (index + 1) & mask;
        if (index == startIndex) throw std::runtime_error("ConcurrentPtrHashSet: table is full");
    }
}

bool AddSlow(Set* set, Table* table, std::uint32_t mask, std::uint32_t startIndex, std::uint32_t index, void* ptr, const char* caller) {
    if (LoadFetchAdd(table, 1, caller) >= ReadGuest(&table->size, caller) / 2) {
        ResizeIfNecessary(set, caller);
        return Add(set, ptr, caller);
    }
    for (;;) {
        void* oldEntry = nullptr;
        SlotCompareExchangeStrong(table, index, oldEntry, ptr, caller);
        if (!oldEntry) {
            if (CurrentGet(set, std::memory_order_seq_cst, caller) != table) return Add(set, ptr, caller);
            return true;
        }
        if (oldEntry == ptr) return false;
        index = (index + 1) & mask;
        if (index == startIndex) throw std::runtime_error("ConcurrentPtrHashSet: table is full");
    }
}

}

extern "C" void APS5_VABI _ZN3WTF20ConcurrentPtrHashSetC1Ev(WTF::ConcurrentPtrHashSet* self) {
    Construct(self, __func__);
}

extern "C" void APS5_VABI _ZN3WTF20ConcurrentPtrHashSetC2Ev(WTF::ConcurrentPtrHashSet* self) {
    Construct(self, __func__);
}

extern "C" void APS5_VABI _ZN3WTF20ConcurrentPtrHashSetD1Ev(WTF::ConcurrentPtrHashSet* self) {
    Destroy(self, __func__);
}

extern "C" void APS5_VABI _ZN3WTF20ConcurrentPtrHashSetD2Ev(WTF::ConcurrentPtrHashSet* self) {
    Destroy(self, __func__);
}

extern "C" void APS5_VABI _ZN3WTF20ConcurrentPtrHashSet15deleteOldTablesEv(WTF::ConcurrentPtrHashSet* self) {
    const char* const caller = __func__;
    CheckedSet(self, caller);
    SetLocker locker(self, caller);
    auto* current = CurrentGet(self, std::memory_order_relaxed, caller);
    if (current == &self->stubTable) throw std::runtime_error("ConcurrentPtrHashSet::deleteOldTables: stub table installed");
    const auto tablesSize = ReadGuest(&self->tablesSize, caller);
    auto* tablesBuffer = ReadGuest(&self->tablesBuffer, caller);
    std::uint32_t kept = 0;
    for (std::uint32_t i = 0; i < tablesSize; ++i) {
        auto* table = ReadGuest(&tablesBuffer[i], caller);
        if (table == current)
            WriteGuest(&tablesBuffer[kept++], table, caller);
        else
            _ZN3WTF8fastFreeEPv(table);
    }
    WriteGuest(&self->tablesSize, kept, caller);
}

extern "C" void APS5_VABI _ZN3WTF20ConcurrentPtrHashSet5clearEv(WTF::ConcurrentPtrHashSet* self) {
    const char* const caller = __func__;
    CheckedSet(self, caller);
    SetLocker locker(self, caller);
    DestroyTables(self, caller);
    Initialize(self, caller);
}

extern "C" bool APS5_VABI _ZN3WTF20ConcurrentPtrHashSet7addSlowEPNS0_5TableEjjjPv(WTF::ConcurrentPtrHashSet* self,
    WTF::ConcurrentPtrHashSetTable* table, std::uint32_t mask, std::uint32_t startIndex, std::uint32_t index, void* ptr) {
    const char* const caller = __func__;
    CheckedSet(self, caller);
    if (!table) throw std::invalid_argument("ConcurrentPtrHashSet::addSlow: null table");
    if (!ptr) throw std::invalid_argument("ConcurrentPtrHashSet::addSlow: null pointer");
    if (mask != ReadGuest(&table->mask, caller) || startIndex > mask || index > mask)
        throw std::invalid_argument("ConcurrentPtrHashSet::addSlow: index outside the table");
    return AddSlow(self, table, mask, startIndex, index, ptr, caller);
}
